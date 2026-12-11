#include "replay/ReplayBuffer.hpp"

extern "C" {
#include <libavcodec/packet.h>
}

#include <algorithm>
#include <limits>

namespace dr {
namespace {

constexpr size_t kOverheadBytes = 64;

}  // namespace

ReplayPacket::~ReplayPacket()
{
    if (packet != nullptr) {
        av_packet_free(&packet);
    }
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
    stored->packet = av_packet_clone(&packet);
    if (stored->packet == nullptr) {
        return;
    }
    stored->captureTimeNs = captureTimeNs;
    stored->sessionId = sessionId;
    stored->keyframe = (stored->packet->flags & AV_PKT_FLAG_KEY) != 0;
    stored->memoryBytes = static_cast<size_t>(stored->packet->size) + sizeof(ReplayPacket)
        + kOverheadBytes;

    std::lock_guard lock(m_mutex);
    m_packets.push_back(std::move(stored));
    m_memoryBytes += m_packets.back()->memoryBytes;
}

void ReplayBuffer::clear()
{
    std::lock_guard lock(m_mutex);
    m_packets.clear();
    m_memoryBytes = 0;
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
            m_memoryBytes -= m_packets.front()->memoryBytes;
            m_packets.pop_front();
            ++m_evicted;
            continue;
        }
        if (secondKeyframeIndexLocked() == std::numeric_limits<size_t>::max()) {
            break;  // Only one GOP remains; it must stay decodable from its start.
        }
        evictFirstGopLocked();
    }
}

double ReplayBuffer::durationSecondsLocked() const
{
    if (m_packets.size() < 2) {
        return 0.0;
    }
    const int64_t first = m_packets.front()->packet->pts;
    const int64_t last = m_packets.back()->packet->pts;
    return static_cast<double>(last - first) * m_timeBaseNum / m_timeBaseDen;
}

size_t ReplayBuffer::secondKeyframeIndexLocked() const
{
    for (size_t index = 1; index < m_packets.size(); ++index) {
        if (m_packets[index]->keyframe) {
            return index;
        }
    }
    return std::numeric_limits<size_t>::max();
}

void ReplayBuffer::evictFirstGopLocked()
{
    const size_t end = secondKeyframeIndexLocked();
    if (end == std::numeric_limits<size_t>::max()) {
        return;
    }

    for (size_t index = 0; index < end; ++index) {
        m_memoryBytes -= m_packets.front()->memoryBytes;
        m_packets.pop_front();
        ++m_evicted;
    }
}

std::vector<ReplayPacketPtr> ReplayBuffer::snapshotLastSeconds(double seconds) const
{
    std::lock_guard lock(m_mutex);
    std::vector<ReplayPacketPtr> snapshot;
    if (m_packets.empty()) {
        return snapshot;
    }

    // Never mix packets from different encoder sessions: a session change can
    // alter resolution, codec parameters or extradata.
    const uint64_t session = m_packets.back()->sessionId;
    size_t sessionStart = m_packets.size();
    for (size_t index = m_packets.size(); index-- > 0;) {
        if (m_packets[index]->sessionId != session) {
            break;
        }
        sessionStart = index;
    }
    if (sessionStart >= m_packets.size()) {
        return snapshot;
    }

    const int64_t lastPts = m_packets.back()->packet->pts;
    const double ticks = seconds > 0.0 ? seconds * m_timeBaseDen / m_timeBaseNum : 0.0;
    const int64_t cutoff = lastPts - static_cast<int64_t>(ticks);

    // Prefer the newest keyframe that still covers the requested duration. If
    // the session is shorter than requested, fall back to its oldest keyframe.
    size_t start = std::numeric_limits<size_t>::max();
    for (size_t index = sessionStart; index < m_packets.size(); ++index) {
        if (!m_packets[index]->keyframe) {
            continue;
        }
        if (start == std::numeric_limits<size_t>::max()) {
            start = index;
        }
        if (m_packets[index]->packet->pts <= cutoff) {
            start = index;
        }
    }
    if (start == std::numeric_limits<size_t>::max()) {
        return snapshot;
    }

    snapshot.reserve(m_packets.size() - start);
    for (size_t index = start; index < m_packets.size(); ++index) {
        snapshot.push_back(m_packets[index]);
    }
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
        if (m_packets[index]->packet->pts >= pts) {
            start = index;
        }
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
        for (const auto& packet : m_packets) {
            if (packet->keyframe) {
                ++result.gopCount;
            }
        }
    }
    return result;
}

}  // namespace dr
