#pragma once

#include <QString>

#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <mutex>
#include <vector>

struct AVPacket;

namespace dr {

// Immutable encoded packet kept in RAM. The AVPacket owns its data buffer and is
// freed when the last shared reference goes away.
struct ReplayPacket {
    AVPacket* packet = nullptr;
    int64_t captureTimeNs = 0;
    uint64_t sessionId = 0;
    bool keyframe = false;
    size_t memoryBytes = 0;

    // A snapshot may override the duration while sharing the original AVBuffer.
    std::shared_ptr<const ReplayPacket> owner;
    mutable std::atomic_bool retired{false};
    ReplayPacket() = default;
    ~ReplayPacket();
    ReplayPacket(const ReplayPacket&) = delete;
    ReplayPacket& operator=(const ReplayPacket&) = delete;
};

using ReplayPacketPtr = std::shared_ptr<const ReplayPacket>;

void extendStillFrame(std::vector<ReplayPacketPtr>& snapshot, int64_t endPts, int fps, int maxTicks = 0);

struct ReplayBufferStats {
    size_t packetCount = 0;
    size_t memoryBytes = 0;
    size_t gopCount = 0;
    double durationSeconds = 0.0;
    int64_t firstPts = 0;
    int64_t lastPts = 0;
    uint64_t evictedPackets = 0;
};

// Thread-safe ring of encoded packets. Packets are only evicted in complete GOPs
// so the oldest retained packet is always independently decodable. At least one
// GOP is always kept, even when it exceeds the configured limits.
class ReplayBuffer {
public:
    // timeBase is the packet time base (for example 1/30). When gopAligned is
    // false (audio), packets are evicted one by one and snapshots may start at
    // any packet, because audio packets have no keyframe dependency.
    explicit ReplayBuffer(int timeBaseNum = 1, int timeBaseDen = 30, bool gopAligned = true);

    ~ReplayBuffer();
    static size_t retainedBytes();
    void push(const AVPacket& packet, int64_t captureTimeNs, uint64_t sessionId);
    // After a live track change, ignore delayed packets from the previous GOP.
    void clear(std::optional<int64_t> firstKeyPts = std::nullopt);

    // Drops the oldest complete GOPs until both limits are satisfied. For a
    // non-GOP-aligned buffer it drops individual packets.
    void trim(double maxDurationSeconds, size_t maxMemoryBytes);
    // Share the live history budget across video, primary and optional microphone AAC.
    void trimWithAudio(double seconds, size_t bytes, ReplayBuffer* mixed, ReplayBuffer* systemOnly, ReplayBuffer* chat = nullptr);

    // Returns a decodable range covering at least the requested duration. The
    // range always starts with a keyframe and never copies packet payloads.
    std::vector<ReplayPacketPtr> snapshotLastSeconds(double seconds, int64_t stillEndPts = 0, int maxTicks = 0) const;

    // Audio variant: returns the newest session's packets whose PTS is at or
    // after the given tick.
    std::vector<ReplayPacketPtr> snapshotFromPts(int64_t pts) const;

    ReplayBufferStats stats() const;

private:
    double durationSecondsLocked() const;
    void popFrontLocked();
    void discardAudioBefore(int64_t firstVideoPts, int videoNum, int videoDen);

    mutable std::mutex m_mutex;
    std::deque<ReplayPacketPtr> m_packets;
    size_t m_memoryBytes = 0;
    std::optional<int64_t> m_firstKeyPts;
    size_t m_keyframes = 0;
    uint64_t m_evicted = 0;
    int m_timeBaseNum = 1;
    int m_timeBaseDen = 30;
    bool m_gopAligned = true;
};

}  // namespace dr
