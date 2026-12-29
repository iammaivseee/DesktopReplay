#include <gtest/gtest.h>

#include "replay/ReplayBuffer.hpp"
#include "replay/ReplayExporter.hpp"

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

TEST(ReplayBuffer, RetentionCountsEachPayloadOnceAcrossSnapshotsAndRestart)
{
    const auto base = ReplayBuffer::retainedBytes();
    ReplayExporter exporter;
    for (int cycle = 0; cycle < 100; ++cycle) {
        ReplayExportJob save;
        size_t bytes = 0;
        {
            ReplayBuffer ring;
            pushFrames(ring, 0, 60, 10);
            bytes = ring.stats().memoryBytes;
            auto selection = ring.snapshotLastSeconds(10);
            save.packets = ring.snapshotLastSeconds(10, 70, 15);
            ASSERT_NE(save.packets.back(), selection.back());
            save.audioPackets = selection; // repeated references, including the original tail
            EXPECT_EQ(exporter.pendingRingBytes(save), bytes);
            ring.trim(0.6, 0);
            EXPECT_EQ(ReplayBuffer::retainedBytes() - base, bytes - ring.stats().memoryBytes);
            EXPECT_EQ(exporter.pendingRingBytes(save), ring.stats().memoryBytes);
            if (cycle % 2) ring.clear();
        }
        EXPECT_EQ(ReplayBuffer::retainedBytes() - base, bytes);
        EXPECT_EQ(exporter.pendingRingBytes(save), 0);
        save.audioPackets.clear();
        EXPECT_EQ(ReplayBuffer::retainedBytes() - base, bytes);
        save.packets.clear();
        ASSERT_EQ(ReplayBuffer::retainedBytes(), base);
    }
}

TEST(ReplayBuffer, StillEndSelectsGopWithoutExtendingLiveRing)
{
    ReplayBuffer buffer(1, 60);
    pushFrames(buffer, 0, 331, 120);
    const auto live = buffer.snapshotLastSeconds(2);
    ASSERT_EQ(live.front()->packet->pts, 120);
    for (const auto end : {360, 390, 9999}) {
        const auto snapshot = buffer.snapshotLastSeconds(2, end, 120);
        ASSERT_FALSE(snapshot.empty());
        EXPECT_EQ(snapshot.front()->packet->pts, 240);
        EXPECT_EQ(snapshot.back()->packet->duration, std::min(end - 330, 120));
    }
    EXPECT_EQ(buffer.snapshotLastSeconds(2, 359, 120).front()->packet->pts, 120);
    EXPECT_EQ(live.back()->packet->duration, 0);
}

TEST(ReplayBuffer, StillImageDurationIsBoundedAndPrivateToSnapshot)
{
    ReplayBuffer buffer(1, 60);
    pushFrames(buffer, 0, 60, 30);
    auto frozen = buffer.snapshotLastSeconds(2);
    auto concurrent = frozen;
    extendStillFrame(frozen, 71, 60);
    EXPECT_EQ(frozen.back()->packet->duration, 12);
    EXPECT_EQ(concurrent.back()->packet->duration, 0);
    EXPECT_EQ(frozen.back()->packet->data, concurrent.back()->packet->data);
    EXPECT_DOUBLE_EQ(buffer.stats().durationSeconds, 1.0);
    extendStillFrame(frozen, 2000, 60);
    EXPECT_EQ(frozen.back()->packet->duration, 30);
}

TEST(ReplayBuffer, PushesPacketsAndReportsStats)
{
    ReplayBuffer buffer;
    pushFrames(buffer, 0, 90, 30);

    const ReplayBufferStats stats = buffer.stats();
    EXPECT_EQ(stats.packetCount, 90u);
    EXPECT_EQ(stats.gopCount, 3u);
    EXPECT_EQ(stats.firstPts, 0);
    EXPECT_EQ(stats.lastPts, 89);
    EXPECT_NEAR(stats.durationSeconds, 90.0 / 30.0, 1e-6);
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

TEST(ReplayBuffer, TrackChangeWaitsForFreshKeyframeAndKeepsFrozenSnapshot)
{
    ReplayBuffer buffer;
    pushFrames(buffer, 0, 10, 5);
    const auto frozen = buffer.snapshotLastSeconds(2);
    buffer.clear(12);
    pushFrames(buffer, 10, 5, 5); // delayed keyframe at 10, then dependent frames
    EXPECT_EQ(buffer.stats().packetCount, 0u);
    EXPECT_TRUE(buffer.snapshotLastSeconds(2).empty());
    pushFrames(buffer, 15, 2, 5);
    EXPECT_EQ(buffer.stats().firstPts, 15);
    EXPECT_EQ(buffer.stats().packetCount, 2u);
    ASSERT_EQ(frozen.size(), 10u);
    EXPECT_EQ(frozen.front()->packet->pts, 0);
    EXPECT_EQ(frozen.back()->packet->pts, 9);
}

TEST(ReplayBuffer, SnapshotStartsAtKeyframeCoveringRequest)
{
    ReplayBuffer buffer;
    pushFrames(buffer, 0, 90, 30);

    const std::vector<ReplayPacketPtr> snapshot = buffer.snapshotLastSeconds(1.0);

    // The last frame occupies [89, 90). A one-second clip starts at 60.
    ASSERT_EQ(snapshot.size(), 30u);
    EXPECT_TRUE(snapshot.front()->keyframe);
    EXPECT_EQ(snapshot.front()->packet->pts, 60);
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

TEST(ReplayBuffer, SharesBudgetAndDropsOnlyAudioOlderThanRetainedVideo)
{
    ReplayBuffer video(1, 30), mix(1, 48000, false), system(1, 48000, false);
    pushFrames(video, 0, 90, 30);
    for (int pts : {0, 24000, 48000, 72000, 96000, 120000}) {
        AVPacket* p = makePacket(pts, true, 32);
        ASSERT_NE(p, nullptr);
        mix.push(*p, 0, 1);
        system.push(*p, 0, 1);
        av_packet_free(&p);
    }
    const auto frozen = mix.snapshotFromPts(0);
    const auto limit = video.stats().memoryBytes;
    video.trimWithAudio(60, limit, &mix, &system);
    EXPECT_EQ(video.stats().firstPts, 30);
    EXPECT_EQ(mix.stats().firstPts, 48000);
    EXPECT_EQ(system.stats().firstPts, 48000);
    EXPECT_LE(video.stats().memoryBytes + mix.stats().memoryBytes + system.stats().memoryBytes, limit);
    EXPECT_EQ(frozen.front()->packet->pts, 0);
    video.trimWithAudio(1, 0, &mix, &system);
    EXPECT_EQ(video.stats().firstPts, 60);
    EXPECT_EQ(mix.stats().firstPts, 96000);
    EXPECT_EQ(system.stats().firstPts, 96000);
    EXPECT_EQ(system.stats().gopCount, 2u);
}

TEST(ReplayBuffer, RetainsDecodableVideoWhenAudioAlreadyExceedsLimit)
{
    ReplayBuffer video, audio(1, 48000, false);
    pushFrames(video, 0, 90, 30);
    pushFrames(audio, 0, 3, 1);
    video.trimWithAudio(60, 1, &audio, nullptr);
    EXPECT_EQ(video.stats().gopCount, 1u);
    EXPECT_EQ(video.stats().firstPts, 60);
    EXPECT_EQ(audio.stats().packetCount, 0u);
    EXPECT_EQ(audio.stats().memoryBytes, 0u);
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

TEST(ReplayBuffer, CompactsOversizedBuffersWithoutLosingTimingOrSideData)
{
    ReplayBuffer buffer;
    AVPacket* packet = makePacket(120, true, 1024 * 1024);
    ASSERT_NE(packet, nullptr);
    packet->duration = 2;
    packet->data += 32;
    packet->size = 256;
    packet->data[0] = 0x31;
    auto* side = av_packet_new_side_data(packet, AV_PKT_DATA_STRINGS_METADATA, 4);
    ASSERT_NE(side, nullptr);
    side[0] = 0x42;
    buffer.push(*packet, 0, 1);
    auto frozen = buffer.snapshotLastSeconds(1);
    ASSERT_EQ(frozen.size(), 1u);
    const auto* copy = frozen.front()->packet;
    EXPECT_NE(copy->data, packet->data);
    av_packet_free(&packet);
    EXPECT_LT(buffer.stats().memoryBytes, 1024u);
    EXPECT_EQ(copy->size, 256);
    EXPECT_EQ(copy->pts, 120);
    EXPECT_EQ(copy->duration, 2);
    EXPECT_EQ(copy->data[0], 0x31);
    EXPECT_EQ(copy->data[255], 0x5a);
    ASSERT_EQ(copy->side_data_elems, 1);
    EXPECT_EQ(copy->side_data[0].data[0], 0x42);
    EXPECT_EQ(buffer.snapshotLastSeconds(1).front().get(), frozen.front().get());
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
