#include "replay/ReplayBuffer.hpp"

extern "C" {
#include <libavcodec/packet.h>
#include <libavutil/mathematics.h>
#include <libavutil/buffer.h>
}

#include <algorithm>
#include <cstring>
#include <limits>

namespace dr {
namespace {

constexpr size_t kOverheadBytes = 64;
std::atomic_size_t retained{0};

// Called once under the owning ring's lock. The ring still holds a strong
// reference until the counter has been updated, even if an export ends now.
void retire(const ReplayPacketPtr& p)
{
    if (p.use_count() <= 1) return;
    retained.fetch_add(p->memoryBytes, std::memory_order_relaxed);
    p->retired.store(true, std::memory_order_release);
}

}  // namespace

ReplayPacket::~ReplayPacket()
{
    if (retired.load(std::memory_order_acquire))
        retained.fetch_sub(memoryBytes, std::memory_order_relaxed);
    if (packet != nullptr) {
        av_packet_free(&packet);
    }
}

void extendStillFrame(std::vector<ReplayPacketPtr>& snapshot, int64_t endPts, int fps, int maxTicks)
{
    if (snapshot.empty() || fps <= 0) return;
    const auto& original = snapshot.back();
    const auto duration = std::min<int64_t>(endPts - original->packet->pts, maxTicks > 0 ? maxTicks : fps / 2);
    if (duration <= std::max<int64_t>(1, original->packet->duration)) return;
    auto last = std::make_shared<ReplayPacket>();
    last->packet = av_packet_clone(original->packet);
    if (!last->packet) return;
    last->packet->duration = duration;
    last->keyframe = original->keyframe;
    last->captureTimeNs = original->captureTimeNs;
    last->sessionId = original->sessionId;
    last->memoryBytes = original->memoryBytes;
    last->owner = original->owner ? original->owner : original;
    snapshot.back() = std::move(last);
}

ReplayBuffer::ReplayBuffer(int timeBaseNum, int timeBaseDen, bool gopAligned)
    : m_timeBaseNum(timeBaseNum > 0 ? timeBaseNum : 1)
    , m_timeBaseDen(timeBaseDen > 0 ? timeBaseDen : 30)
    , m_gopAligned(gopAligned)
{
}

void ReplayBuffer::push(const AVPacket& packet, int64_t captureTimeNs, uint64_t sessionId)
{
    auto stored = std::make_shared<ReplayPacket>();
    // QSV can attach a full encoder bitstream allocation to a tiny packet.
    // Holding that allocation for minutes defeats the ring's RAM budget.
    // Compact once on ingress, then keep sharing the immutable packet.
    if (packet.buf && packet.data && packet.size > 0
        && packet.buf->size > size_t(packet.size) + 1024) {
        stored->packet = av_packet_alloc();
        if (!stored->packet || av_new_packet(stored->packet, packet.size) < 0
            || av_packet_copy_props(stored->packet, &packet) < 0) return;
        std::memcpy(stored->packet->data, packet.data, size_t(packet.size));
    } else {
        stored->packet = av_packet_clone(&packet);
    }
    if (stored->packet == nullptr) {
        return;
    }
    stored->captureTimeNs = captureTimeNs;
    stored->sessionId = sessionId;
    stored->keyframe = (stored->packet->flags & AV_PKT_FLAG_KEY) != 0;
    const auto* p = stored->packet;
    // Some encoders keep more backing storage than the compressed payload.
    stored->memoryBytes = (p->buf ? p->buf->size : size_t(p->size))
        + sizeof(ReplayPacket) + sizeof(AVPacket) + kOverheadBytes;
    for (int i = 0; i < p->side_data_elems; ++i)
        stored->memoryBytes += p->side_data[i].size + sizeof(AVPacketSideData);

    std::lock_guard lock(m_mutex);
    if (m_firstKeyPts) {
        if (!stored->keyframe || p->pts < *m_firstKeyPts) return;
        m_firstKeyPts.reset();
    }
    m_packets.push_back(std::move(stored));
    m_memoryBytes += m_packets.back()->memoryBytes;
    m_keyframes += m_packets.back()->keyframe;
}

ReplayBuffer::~ReplayBuffer() { clear(); }

size_t ReplayBuffer::retainedBytes() { return retained.load(std::memory_order_relaxed); }

void ReplayBuffer::clear(std::optional<int64_t> firstKeyPts)
{
    std::lock_guard lock(m_mutex);
    m_firstKeyPts = firstKeyPts;
    for (const auto& packet : m_packets) retire(packet);
    m_packets.clear();
    m_memoryBytes = 0;
    m_keyframes = 0;
    m_evicted = 0;
}

void ReplayBuffer::trim(double maxDurationSeconds, size_t maxMemoryBytes)
{
    std::lock_guard lock(m_mutex);

    while (!m_packets.empty()) {
        const bool overMemory = maxMemoryBytes > 0 && m_memoryBytes > maxMemoryBytes;
        const bool overDuration =
            maxDurationSeconds > 0.0 && durationSecondsLocked() > maxDurationSeconds;
        if (!overMemory && !overDuration) {
            break;
        }
        if (!m_gopAligned) {
            if (m_packets.size() <= 1) {
                break;
            }
            popFrontLocked();
            continue;
        }
        // Keep at least one complete GOP. Scan it only once during eviction.
        if (m_keyframes <= size_t(m_packets.front()->keyframe)) break;
        do { popFrontLocked(); } while (!m_packets.empty() && !m_packets.front()->keyframe);
    }
}

void ReplayBuffer::popFrontLocked()
{
    m_memoryBytes -= m_packets.front()->memoryBytes;
    m_keyframes -= m_packets.front()->keyframe;
    retire(m_packets.front());
    m_packets.pop_front();
    ++m_evicted;
}

void ReplayBuffer::discardAudioBefore(int64_t firstVideoPts, int videoNum, int videoDen)
{
    if (m_gopAligned) return;
    const auto cutoff = av_rescale_q_rnd(firstVideoPts, {videoNum, videoDen},
                                         {m_timeBaseNum, m_timeBaseDen}, AV_ROUND_DOWN);
    std::lock_guard lock(m_mutex);
    while (!m_packets.empty() && m_packets.front()->packet->pts < cutoff) popFrontLocked();
}

void ReplayBuffer::trimWithAudio(double seconds, size_t bytes, ReplayBuffer* mixed, ReplayBuffer* systemOnly, ReplayBuffer* chat)
{
    if (!mixed && !systemOnly && !chat) {
        trim(seconds, bytes);
        return;
    }
    // Never hold two ring locks simultaneously. A snapshot already in the
    // export queue keeps its own shared references, even after eviction.
    auto first = stats().firstPts;
    const auto pruneAudio = [&](int64_t pts) {
        if (mixed) mixed->discardAudioBefore(pts, m_timeBaseNum, m_timeBaseDen);
        if (chat) chat->discardAudioBefore(pts, m_timeBaseNum, m_timeBaseDen);
        if (systemOnly) systemOnly->discardAudioBefore(pts, m_timeBaseNum, m_timeBaseDen);
    };
    pruneAudio(first);
    const auto audioBytes = (mixed ? mixed->stats().memoryBytes : 0)
        + (systemOnly ? systemOnly->stats().memoryBytes : 0) + (chat ? chat->stats().memoryBytes : 0);
    trim(seconds, !bytes ? 0 : bytes > audioBytes ? bytes - audioBytes : 1);
    const auto next = stats().firstPts;
    if (first != next) pruneAudio(next);
}

double ReplayBuffer::durationSecondsLocked() const
{
    if (m_packets.empty()) {
        return 0.0;
    }
    const int64_t first = m_packets.front()->packet->pts;
    const auto* tail = m_packets.back()->packet;
    const int64_t last = tail->pts + std::max<int64_t>(m_gopAligned ? 1 : 0, tail->duration);
    return static_cast<double>(last - first) * m_timeBaseNum / m_timeBaseDen;
}

std::vector<ReplayPacketPtr> ReplayBuffer::snapshotLastSeconds(double seconds, int64_t stillEndPts, int maxTicks) const
{
    std::lock_guard lock(m_mutex);
    std::vector<ReplayPacketPtr> snapshot;
    if (m_packets.empty()) {
        return snapshot;
    }

    // Never mix packets from different encoder sessions: a session change can
    // alter resolution, codec parameters or extradata.
    const uint64_t session = m_packets.back()->sessionId;
    const auto ticks = seconds > 0 ? seconds * m_timeBaseDen / m_timeBaseNum : 0.0;
    const auto* last = m_packets.back()->packet;
    // Choose the GOP against the same bounded end that will be muxed.
    const auto duration = std::max<int64_t>(1, last->duration);
    const auto extension = maxTicks > 0 ? std::min<int64_t>(stillEndPts - last->pts, maxTicks) : 0;
    const auto cutoff = last->pts + std::max(duration, extension) - ticks;
    size_t start = std::numeric_limits<size_t>::max();
    for (size_t i = m_packets.size(); i-- > 0;) {
        const auto& packet = m_packets[i];
        if (packet->sessionId != session) break;
        if (!packet->keyframe) continue;
        start = i;
        if (packet->packet->pts <= cutoff) break;
    }
    if (start == std::numeric_limits<size_t>::max()) {
        return snapshot;
    }

    snapshot.reserve(m_packets.size() - start);
    for (size_t index = start; index < m_packets.size(); ++index) {
        snapshot.push_back(m_packets[index]);
    }
    if (extension > duration) extendStillFrame(snapshot, stillEndPts, m_timeBaseDen, maxTicks);
    return snapshot;
}

std::vector<ReplayPacketPtr> ReplayBuffer::snapshotFromPts(int64_t pts) const
{
    std::lock_guard lock(m_mutex);
    std::vector<ReplayPacketPtr> snapshot;
    if (m_packets.empty()) {
        return snapshot;
    }

    const uint64_t session = m_packets.back()->sessionId;
    size_t start = m_packets.size();
    for (size_t index = m_packets.size(); index-- > 0;) {
        if (m_packets[index]->sessionId != session) {
            break;
        }
        if (m_packets[index]->packet->pts < pts) break;
        start = index;
    }
    if (start >= m_packets.size()) {
        return snapshot;
    }
    snapshot.reserve(m_packets.size() - start);
    for (size_t index = start; index < m_packets.size(); ++index) {
        snapshot.push_back(m_packets[index]);
    }
    return snapshot;
}

ReplayBufferStats ReplayBuffer::stats() const
{
    std::lock_guard lock(m_mutex);

    ReplayBufferStats result;
    result.packetCount = m_packets.size();
    result.memoryBytes = m_memoryBytes;
    result.durationSeconds = durationSecondsLocked();
    result.evictedPackets = m_evicted;
    if (!m_packets.empty()) {
        result.firstPts = m_packets.front()->packet->pts;
        result.lastPts = m_packets.back()->packet->pts;
        result.gopCount = m_keyframes;
    }
    return result;
}

}  // namespace dr
