#include "replay/ReplaySelection.hpp"
#include "replay/SnapshotExporter.hpp"

#include <gtest/gtest.h>
#include <QFile>
#include <QTemporaryDir>

extern "C" {
#include <libavcodec/packet.h>
#include <libavformat/avformat.h>
}

#include <limits>

namespace {
void push(dr::ReplayBuffer& buffer, int64_t pts, int64_t duration, bool key,
          int64_t captureNs, uint64_t session = 1)
{
    AVPacket* packet = av_packet_alloc();
    ASSERT_NE(packet, nullptr);
    ASSERT_EQ(av_new_packet(packet, 8), 0);
    packet->pts = packet->dts = pts;
    packet->duration = duration;
    packet->flags = key ? AV_PKT_FLAG_KEY : 0;
    buffer.push(*packet, captureNs, session);
    av_packet_free(&packet);
}

void videoFrames(dr::ReplayBuffer& buffer, int first, int end, uint64_t session = 1)
{
    for (int i = first; i < end; ++i) push(buffer, i, 1, i % 30 == 0, i * 1000000000LL / 30, session);
}
}

TEST(ReplaySelection, EndSurvivesNewFramesEvictionAndSessionRestart)
{
    dr::ReplayBuffer ring;
    videoFrames(ring, 0, 300);
    dr::ReplayExportJob frozen;
    frozen.packets = ring.snapshotLastSeconds(100);
    videoFrames(ring, 300, 600);
    ring.trim(2, 0);
    ring.clear();
    videoFrames(ring, 0, 90, 2);
    const auto chosen = dr::selectFrozenReplay(frozen, 3);
    ASSERT_EQ(chosen.packets.size(), 90u);
    EXPECT_EQ(chosen.packets.front()->packet->pts, 210);
    EXPECT_EQ(chosen.packets.back()->packet->pts, 299);
    EXPECT_EQ(chosen.packets.back()->sessionId, 1u);
    EXPECT_EQ(chosen.packets.back().get(), frozen.packets.back().get());
    EXPECT_DOUBLE_EQ(dr::frozenReplayDuration(chosen), 3);
}

TEST(ReplaySelection, AlignsStartToKeyframeAndClampsLongRequest)
{
    dr::ReplayBuffer ring;
    videoFrames(ring, 0, 300);
    dr::ReplayExportJob frozen;
    frozen.packets = ring.snapshotLastSeconds(100);
    const auto shortClip = dr::selectFrozenReplay(frozen, 2.5);
    EXPECT_EQ(shortClip.packets.front()->packet->pts, 210);
    EXPECT_TRUE(shortClip.packets.front()->keyframe);
    const auto longClip = dr::selectFrozenReplay(frozen, 600);
    EXPECT_EQ(longClip.packets.size(), 300u);
    EXPECT_DOUBLE_EQ(longClip.requestedSeconds, 600);
    EXPECT_DOUBLE_EQ(dr::frozenReplayDuration(longClip), 10);
}

TEST(ReplaySelection, RejectsInvalidDurationAndEmptySnapshot)
{
    dr::ReplayBuffer ring;
    videoFrames(ring, 0, 1);
    dr::ReplayExportJob frozen;
    frozen.packets = ring.snapshotLastSeconds(10);
    EXPECT_TRUE(dr::selectFrozenReplay({}, 10).packets.empty());
    for (double value : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                         std::numeric_limits<double>::quiet_NaN()}) {
        EXPECT_TRUE(dr::selectFrozenReplay(frozen, value).packets.empty());
    }
    EXPECT_EQ(dr::selectFrozenReplay(frozen, 1).packets.size(), 1u);
}

TEST(ReplaySelection, AudioUsesFrozenAnchorAndCannotExtendPastVideo)
{
    dr::ReplayBuffer video;
    dr::ReplayBuffer audio(1, 48000, false);
    videoFrames(video, 0, 300);
    for (int i = 0; i < 12 * 48000; i += 1024) push(audio, i, 1024, true, 0);
    dr::ReplayExportJob frozen;
    frozen.packets = video.snapshotLastSeconds(100);
    frozen.audioPackets = audio.snapshotFromPts(0);
    const auto chosen = dr::selectFrozenReplay(frozen, 3);
    EXPECT_EQ(chosen.audioStartPts, 7 * 48000);
    ASSERT_FALSE(chosen.audioPackets.empty());
    EXPECT_GE(chosen.audioPackets.front()->packet->pts, chosen.audioStartPts);
    const auto* last = chosen.audioPackets.back()->packet;
    EXPECT_LE(last->pts + last->duration, 10 * 48000);
    EXPECT_GT(last->pts + last->duration, 10 * 48000 - 1024);
    EXPECT_EQ(frozen.audioStartPts, 0);
}

TEST(ReplaySelection, AudioIgnoresVariableEncoderDeliveryLatency)
{
    dr::ReplayBuffer video;
    for (int i = 0; i < 300; ++i)
        push(video, i, 1, i % 30 == 0, i * 1000000000LL / 30 + (i > 100 ? 500000000 : 0));
    dr::ReplayExportJob frozen;
    frozen.packets = video.snapshotLastSeconds(100);
    const auto chosen = dr::selectFrozenReplay(frozen, 3);
    EXPECT_EQ(chosen.audioStartPts, 7 * 48000);
}

TEST(ReplaySelection, MatchesInstantSaveOnKeyframeBoundaryWithSkippedFrames)
{
    dr::ReplayBuffer video;
    videoFrames(video, 0, 40);
    videoFrames(video, 50, 90);
    dr::ReplayExportJob frozen;
    frozen.packets = video.snapshotLastSeconds(100);
    ASSERT_EQ(frozen.packets.size(), 80u);
    EXPECT_DOUBLE_EQ(dr::frozenReplayDuration(frozen), 3.0);
    EXPECT_DOUBLE_EQ(video.stats().durationSeconds, 3.0);
    const auto selected = dr::selectFrozenReplay(frozen, 2);
    EXPECT_EQ(selected.packets, video.snapshotLastSeconds(2));
    ASSERT_EQ(selected.packets.size(), 50u);
    EXPECT_DOUBLE_EQ(dr::frozenReplayDuration(selected), 2.0);
}

TEST(ReplaySelection, SelectsIndependentSystemAndMicrophoneTracks)
{
    dr::ReplayBuffer video, mic(1, 48000, false), system(1, 48000, false);
    videoFrames(video, 0, 60);
    for (int pts : {0, 48000, 49024, 95900}) {
        push(mic, pts, 1024, true, 0);
        push(system, pts, 1024, true, 0);
    }
    dr::ReplayExportJob frozen;
    frozen.packets = video.snapshotLastSeconds(100);
    frozen.audioPackets = system.snapshotFromPts(0);
    frozen.micPackets = mic.snapshotFromPts(0);
    const auto chosen = dr::selectFrozenReplay(frozen, 1, dr::ReplayAudioChoice::SystemOnly);
    ASSERT_EQ(chosen.audioPackets.size(), 2u);
    EXPECT_EQ(chosen.audioPackets.front(), frozen.audioPackets[1]);
    EXPECT_EQ(chosen.audioPackets.back(), frozen.audioPackets[2]);
    EXPECT_TRUE(chosen.micPackets.empty());
    const auto both = dr::selectFrozenReplay(frozen, 1, dr::ReplayAudioChoice::Both);
    ASSERT_EQ(both.audioPackets.size(), 2u);
    EXPECT_EQ(both.audioPackets.front(), frozen.audioPackets[1]);
    ASSERT_EQ(both.micPackets.size(), 2u);
    EXPECT_EQ(both.micPackets.front(), frozen.micPackets[1]);
    frozen.audioPackets.clear();
    EXPECT_TRUE(dr::selectFrozenReplay(frozen, 1, dr::ReplayAudioChoice::SystemOnly).audioPackets.empty());
    EXPECT_TRUE(dr::selectFrozenReplay(frozen, 1, dr::ReplayAudioChoice::Silent).audioPackets.empty());
}

TEST(ReplaySelection, InvalidPacketIsRejectedBeforeOpeningOutput)
{
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    QString error;
    const auto path = directory.filePath("invalid.mp4");
    EXPECT_FALSE(dr::exportSnapshotToMp4({nullptr}, {}, path, &error));
    EXPECT_FALSE(error.isEmpty());
    EXPECT_FALSE(QFile::exists(path));
}

TEST(ReplaySelection, ReferencesReleaseWhenSelectionAndExportAreGone)
{
    dr::ReplayBuffer ring;
    videoFrames(ring, 0, 90);
    dr::ReplayExportJob frozen;
    frozen.packets = ring.snapshotLastSeconds(100);
    std::weak_ptr<const dr::ReplayPacket> retained = frozen.packets.back();
    auto chosen = dr::selectFrozenReplay(frozen, 1);
    ring.clear();
    frozen = {};
    EXPECT_FALSE(retained.expired());
    chosen = {};
    EXPECT_TRUE(retained.expired());
}

TEST(ReplaySelection, ExportsFrozenVideoAfterRecordingContinues)
{
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    dr::ReplayBuffer ring;
    dr::VideoEncoderConfig config;
    config.size = QSize(160, 120);
    config.fps = 30;
    config.gopSeconds = 1;
    config.preferredEncoder = "libx264";
    config.onPacket = [&](const AVPacket& packet) {
        ring.push(packet, packet.pts * 1000000000LL / 30, 1);
    };
    QString error;
    auto encoder = dr::VideoEncoder::create(config, &error);
    ASSERT_NE(encoder, nullptr) << error.toStdString();
    std::vector<uint8_t> pixels(160 * 120 * 4, 80);
    for (int i = 0; i < 60; ++i) {
        ASSERT_TRUE(encoder->encodeFrame(pixels.data(), 160 * 4, i, &error));
    }
    dr::ReplayExportJob frozen;
    frozen.streamInfo = encoder->streamInfo();
    frozen.packets = ring.snapshotLastSeconds(100);
    ASSERT_FALSE(frozen.packets.empty());
    // Software/hardware encoders may retain lookahead frames. Freeze the
    // packets available at opening, not frames delivered later by the codec.
    const int64_t frozenEnd = frozen.packets.back()->packet->pts;
    std::fill(pixels.begin(), pixels.end(), 220);
    for (int i = 60; i < 120; ++i) {
        ASSERT_TRUE(encoder->encodeFrame(pixels.data(), 160 * 4, i, &error));
    }
    ASSERT_TRUE(encoder->finish(&error));
    EXPECT_GT(ring.stats().lastPts, frozenEnd);
    encoder.reset();
    ring.clear();
    const auto chosen = dr::selectFrozenReplay(frozen, 1);
    ASSERT_EQ(chosen.packets.back()->packet->pts, frozenEnd);
    const QString path = directory.filePath("frozen.mp4");
    ASSERT_TRUE(dr::exportSnapshotToMp4(chosen.packets, chosen.streamInfo, path, &error))
        << error.toStdString();
    AVFormatContext* format = nullptr;
    ASSERT_EQ(avformat_open_input(&format, path.toUtf8().constData(), nullptr, nullptr), 0);
    ASSERT_EQ(avformat_find_stream_info(format, nullptr), 0);
    AVPacket* packet = av_packet_alloc();
    int count = 0;
    double end = 0;
    while (av_read_frame(format, packet) >= 0) {
        EXPECT_EQ(packet->stream_index, 0);
        if (count == 0) EXPECT_EQ(packet->pts, 0);
        end = (packet->pts + packet->duration) * av_q2d(format->streams[0]->time_base);
        ++count;
        av_packet_unref(packet);
    }
    av_packet_free(&packet);
    avformat_close_input(&format);
    EXPECT_EQ(count, chosen.packets.size());
    EXPECT_NEAR(end, dr::frozenReplayDuration(chosen), 0.001);
}
