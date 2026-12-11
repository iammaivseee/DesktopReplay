#include <gtest/gtest.h>

#include "replay/ReplayBuffer.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/packet.h>
}

#include <cstring>
#include <vector>

using namespace dr;

namespace {

AVPacket* makePacket(int64_t pts, bool keyframe, int size = 256)
{
    AVPacket* packet = av_packet_alloc();
    if (packet == nullptr) {
        return nullptr;
    }
    if (av_new_packet(packet, size) < 0) {
        av_packet_free(&packet);
        return nullptr;
    }
    std::memset(packet->data, 0x5A, static_cast<size_t>(size));
    packet->pts = pts;
    packet->dts = pts;
    if (keyframe) {
        packet->flags |= AV_PKT_FLAG_KEY;
    }
    return packet;
}

// Pushes `count` packets with one keyframe every `gop` frames, starting at
// frame `first`. Every packet belongs to session `session`.
void pushFrames(ReplayBuffer& buffer, int first, int count, int gop, uint64_t session = 1)
{
    for (int index = 0; index < count; ++index) {
        const int64_t pts = first + index;
        AVPacket* packet = makePacket(pts, pts % gop == 0);
        if (packet == nullptr) {
            ADD_FAILURE() << "cannot allocate a test packet";
            return;
        }
        buffer.push(*packet, pts * 33333333LL, session);
        av_packet_free(&packet);
    }
}

}  // namespace

TEST(ReplayBuffer, PushesPacketsAndReportsStats)
{
    ReplayBuffer buffer;
    pushFrames(buffer, 0, 90, 30);

    const ReplayBufferStats stats = buffer.stats();
    EXPECT_EQ(stats.packetCount, 90u);
    EXPECT_EQ(stats.gopCount, 3u);
    EXPECT_EQ(stats.firstPts, 0);
    EXPECT_EQ(stats.lastPts, 89);
    EXPECT_NEAR(stats.durationSeconds, 89.0 / 30.0, 1e-6);
    EXPECT_GT(stats.memoryBytes, 0u);
    EXPECT_EQ(stats.evictedPackets, 0u);
}

TEST(ReplayBuffer, TrimsWholeGopsByDuration)
{
    ReplayBuffer buffer;
    pushFrames(buffer, 0, 90, 30);

    buffer.trim(1.0, 0);

    const ReplayBufferStats stats = buffer.stats();
    EXPECT_EQ(stats.packetCount, 30u);
    EXPECT_EQ(stats.gopCount, 1u);
    EXPECT_EQ(stats.firstPts, 60);
    EXPECT_EQ(stats.lastPts, 89);
    EXPECT_EQ(stats.evictedPackets, 60u);
    EXPECT_LE(stats.durationSeconds, 1.0);
}

TEST(ReplayBuffer, TrimsWholeGopsByMemory)
{
    ReplayBuffer buffer;
    pushFrames(buffer, 0, 30, 30);
    const size_t gopBytes = buffer.stats().memoryBytes;
    ASSERT_GT(gopBytes, 0u);

    pushFrames(buffer, 30, 60, 30);
    ASSERT_EQ(buffer.stats().packetCount, 90u);

    buffer.trim(0.0, gopBytes * 2 + gopBytes / 2);

    const ReplayBufferStats stats = buffer.stats();
    EXPECT_EQ(stats.packetCount, 60u);
    EXPECT_EQ(stats.gopCount, 2u);
    EXPECT_EQ(stats.evictedPackets, 30u);
    EXPECT_LE(stats.memoryBytes, gopBytes * 2 + gopBytes / 2);
}

TEST(ReplayBuffer, KeepsAtLeastOneGop)
{
    ReplayBuffer buffer;
    pushFrames(buffer, 0, 30, 30);

    buffer.trim(0.001, 1);

    const ReplayBufferStats stats = buffer.stats();
    EXPECT_EQ(stats.packetCount, 30u);
    EXPECT_EQ(stats.firstPts, 0);
    EXPECT_EQ(stats.evictedPackets, 0u);
}

TEST(ReplayBuffer, SnapshotStartsAtKeyframeCoveringRequest)
{
    ReplayBuffer buffer;
    pushFrames(buffer, 0, 90, 30);

    const std::vector<ReplayPacketPtr> snapshot = buffer.snapshotLastSeconds(1.0);

    ASSERT_EQ(snapshot.size(), 60u);
    EXPECT_TRUE(snapshot.front()->keyframe);
    EXPECT_EQ(snapshot.front()->packet->pts, 30);
    EXPECT_EQ(snapshot.back()->packet->pts, 89);
}

TEST(ReplayBuffer, SnapshotFallsBackToOldestKeyframe)
{
    ReplayBuffer buffer;
    pushFrames(buffer, 0, 90, 30);

    const std::vector<ReplayPacketPtr> snapshot = buffer.snapshotLastSeconds(10.0);

    ASSERT_EQ(snapshot.size(), 90u);
    EXPECT_EQ(snapshot.front()->packet->pts, 0);
    EXPECT_TRUE(snapshot.front()->keyframe);
}

TEST(ReplayBuffer, SnapshotReturnsEmptyWithoutKeyframes)
{
    ReplayBuffer buffer;
    pushFrames(buffer, 1, 10, 1000);

    EXPECT_TRUE(buffer.snapshotLastSeconds(5.0).empty());
}

TEST(ReplayBuffer, SnapshotSharesPacketsWithoutCopying)
{
    ReplayBuffer buffer;
    pushFrames(buffer, 0, 30, 30);

    const std::vector<ReplayPacketPtr> first = buffer.snapshotLastSeconds(5.0);
    const std::vector<ReplayPacketPtr> second = buffer.snapshotLastSeconds(5.0);

    ASSERT_EQ(first.size(), 30u);
    ASSERT_EQ(second.size(), first.size());
    for (size_t index = 0; index < first.size(); ++index) {
        EXPECT_EQ(first[index].get(), second[index].get());
    }
}

TEST(ReplayBuffer, SnapshotIgnoresPreviousSessions)
{
    ReplayBuffer buffer;
    pushFrames(buffer, 0, 30, 30, 1);
    pushFrames(buffer, 30, 30, 30, 2);

    const std::vector<ReplayPacketPtr> snapshot = buffer.snapshotLastSeconds(10.0);

    ASSERT_EQ(snapshot.size(), 30u);
    EXPECT_EQ(snapshot.front()->sessionId, 2u);
    EXPECT_EQ(snapshot.front()->packet->pts, 30);
}

TEST(ReplayBuffer, ClearResetsBuffer)
{
    ReplayBuffer buffer;
    pushFrames(buffer, 0, 90, 30);
    buffer.trim(0.5, 0);

    buffer.clear();

    const ReplayBufferStats stats = buffer.stats();
    EXPECT_EQ(stats.packetCount, 0u);
    EXPECT_EQ(stats.memoryBytes, 0u);
    EXPECT_EQ(stats.gopCount, 0u);
    EXPECT_EQ(stats.evictedPackets, 0u);
    EXPECT_TRUE(buffer.snapshotLastSeconds(5.0).empty());
}

TEST(ReplayBuffer, AudioModeEvictsIndividualPackets)
{
    ReplayBuffer buffer(1, 48000, /*gopAligned=*/false);
    for (int index = 0; index < 300; ++index) {
        AVPacket* packet = makePacket(index * 480, false, 32);
        ASSERT_NE(packet, nullptr);
        buffer.push(*packet, index * 10000000LL, 1);
        av_packet_free(&packet);
    }

    buffer.trim(1.0, 0);

    const ReplayBufferStats stats = buffer.stats();
    EXPECT_LE(stats.durationSeconds, 1.0);
    EXPECT_GE(stats.packetCount, 100u);
    EXPECT_LE(stats.packetCount, 102u);
    EXPECT_EQ(stats.evictedPackets, 199u);
}

TEST(ReplayBuffer, AudioModeSnapshotsFromTimestamp)
{
    ReplayBuffer buffer(1, 48000, /*gopAligned=*/false);
    for (int index = 0; index < 300; ++index) {
        AVPacket* packet = makePacket(index * 480, false, 32);
        ASSERT_NE(packet, nullptr);
        buffer.push(*packet, index * 10000000LL, 1);
        av_packet_free(&packet);
    }

    const std::vector<ReplayPacketPtr> snapshot = buffer.snapshotFromPts(48000);

    ASSERT_EQ(snapshot.size(), 200u);
    EXPECT_EQ(snapshot.front()->packet->pts, 48000);
    EXPECT_EQ(snapshot.back()->packet->pts, 299 * 480);
}
