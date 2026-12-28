#include <gtest/gtest.h>

#include "encode/VideoEncoder.hpp"
#include "replay/ReplayEngine.hpp"

TEST(ReplayEncoderChoice, AutoPrefersIntelForIntelDisplayAndPreservesExplicitSelection)
{
    dr::ReplayEngineConfig config;
    EXPECT_TRUE(config.encoderForCapture().isEmpty());
    config.captureVendorId = 0x10de;
    EXPECT_EQ(config.encoderForCapture(), QStringLiteral("h264_nvenc"));
    config.captureVendorId = 0x1002;
    EXPECT_EQ(config.encoderForCapture(), QStringLiteral("h264_amf"));
    config.captureVendorId = 0x8086;
    EXPECT_EQ(config.encoderForCapture(), QStringLiteral("h264_qsv"));
    for (const char* requested : {"h264_nvenc", "h264_amf", "h264_qsv", "libx264"}) {
        config.preferredEncoder = QString::fromLatin1(requested);
        EXPECT_EQ(config.encoderForCapture(), config.preferredEncoder);
    }
}

extern "C" {
#include <libavcodec/avcodec.h>
}

#include <QFileInfo>
#include <QTemporaryDir>
#include <QThread>

#include <cstdint>
#include <vector>

using namespace dr;

TEST(ReplayEncoderChoice, AdaptiveLoadRequiresSustainedPressureAndRecovers)
{
    LoadHysteresis state;
    EXPECT_FALSE(state.update(100));
    EXPECT_FALSE(state.update(90));
    EXPECT_FALSE(state.update(94));
    EXPECT_TRUE(state.update(96));
    EXPECT_TRUE(state.update(86));
    EXPECT_TRUE(state.update(75));
    EXPECT_TRUE(state.update(80));
    EXPECT_FALSE(state.update(82));
    EXPECT_FALSE(state.update(99));
    EXPECT_TRUE(state.update(99));
    EXPECT_FALSE(state.update(-1));
}

TEST(VideoEncoder, RateControlModesAtAllFrameRates)
{
    for (const int mode : {0, 1, 2}) {
        for (const int fps : {30, 45, 60}) {
            QTemporaryDir directory;
            VideoEncoderConfig config;
            config.outputPath = directory.filePath("rate.mp4");
            config.size = QSize(320, 180);
            config.fps = fps;
            config.bitrateKbps = 1000;
            config.maxBitrateKbps = 2000;
            config.rateControl = mode;
            config.preferredEncoder = qEnvironmentVariable("DR_TEST_ENCODER", "libx264");
            QString error;
            auto encoder = VideoEncoder::create(config, &error);
            ASSERT_NE(encoder, nullptr) << error.toStdString();
            EXPECT_EQ(encoder->encoderName(), config.preferredEncoder);
            std::vector<uint8_t> pixels(320 * 180 * 4, 127);
            for (int frame = 0; frame < fps; ++frame) {
                ASSERT_TRUE(encoder->encodeFrame(pixels.data(), 320 * 4, frame, &error))
                    << error.toStdString();
            }
            ASSERT_TRUE(encoder->finish(&error)) << error.toStdString();
            EXPECT_GT(QFileInfo(config.outputPath).size(), 0);
        }
    }
}

TEST(VideoEncoder, ReusesNv12AndPreservesGapsInTheMediaClock)
{
    VideoEncoderConfig config;
    config.size = QSize(320, 180);
    config.preferredEncoder = QStringLiteral("libx264");
    std::vector<int64_t> timestamps;
    config.onPacket = [&](const AVPacket& packet) { timestamps.push_back(packet.pts); };
    QString error;
    auto encoder = VideoEncoder::create(config, &error);
    ASSERT_NE(encoder, nullptr) << error.toStdString();
    ASSERT_EQ(encoder->pixelFormatName(), QStringLiteral("nv12"));
    QByteArray pixels(320 * 180 * 3 / 2, char(128));
    EXPECT_FALSE(encoder->encodeNv12(pixels.first(320), 0, &error));
    ASSERT_TRUE(encoder->encodeNv12(pixels, 0, &error));
    ASSERT_TRUE(encoder->repeatFrame(1, &error));
    ASSERT_TRUE(encoder->repeatFrame(12, &error));
    pixels.fill(char(80));
    ASSERT_TRUE(encoder->encodeNv12(pixels, 13, &error));
    std::vector<uint8_t> bgra(320 * 180 * 4, 200);
    ASSERT_TRUE(encoder->encodeFrame(bgra.data(), 320 * 4, 14, &error));
    ASSERT_TRUE(encoder->finish(&error)) << error.toStdString();
    EXPECT_EQ(timestamps, (std::vector<int64_t>{0, 1, 12, 13, 14}));
}

TEST(VideoEncoder, KeysFollowTimeWhenIdleFramesAreSkipped)
{
    VideoEncoderConfig config;
    config.size = QSize(320, 180);
    config.preferredEncoder = "libx264";
    config.fps = 60;
    config.gopSeconds = 2;
    std::vector<int64_t> keys;
    config.onPacket = [&](const AVPacket& p) {
        if (p.flags & AV_PKT_FLAG_KEY) keys.push_back(p.pts);
    };
    QString error;
    auto encoder = VideoEncoder::create(config, &error);
    ASSERT_NE(encoder, nullptr);
    QByteArray pixels(320 * 180 * 3 / 2, char(128));
    ASSERT_TRUE(encoder->encodeNv12(pixels, 0, &error));
    for (int pts = 6; pts <= 300; pts += 6)
        ASSERT_TRUE(encoder->repeatFrame(pts, &error));
    ASSERT_TRUE(encoder->finish(&error));
    EXPECT_EQ(keys, (std::vector<int64_t>{0, 120, 240}));
}

TEST(ReplayEncoderChoice, TemporaryPressureHalvesCaptureThenRecovers)
{
    ReplayEngineConfig config;
    config.size = QSize(160, 120);
    config.fps = 60;
    config.preferredEncoder = "libx264";
    ReplayEngine engine;
    QString error;
    ASSERT_TRUE(engine.start(config, &error)) << error.toStdString();
    engine.reportCapturePressure(true);
    engine.reportCapturePressure(true);
    engine.reportCapturePressure(false);
    EXPECT_EQ(engine.captureFps(), 60);
    for (int i = 0; i < 3; ++i) engine.reportCapturePressure(true);
    EXPECT_EQ(engine.captureFps(), 30);
    QThread::msleep(1550);
    EXPECT_EQ(engine.captureFps(), 60);
    engine.stop();
}

TEST(VideoEncoder, RejectsInvalidConfiguration)
{
    VideoEncoderConfig config;
    config.outputPath = QStringLiteral("unused.mp4");
    config.size = QSize(320, 240);
    config.fps = 0;

    QString error;
    EXPECT_EQ(VideoEncoder::create(config, &error), nullptr);
    EXPECT_FALSE(error.isEmpty());
}

TEST(VideoEncoder, EncodesLibx264File)
{
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());

    VideoEncoderConfig config;
    config.outputPath = directory.filePath(QStringLiteral("encoder-test.mp4"));
    config.size = QSize(320, 240);
    config.fps = 30;
    config.bitrateKbps = 2000;
    config.preferredEncoder = QStringLiteral("libx264");

    QString error;
    std::unique_ptr<VideoEncoder> encoder = VideoEncoder::create(config, &error);
    ASSERT_NE(encoder, nullptr) << error.toStdString();
    EXPECT_EQ(encoder->encoderName(), QStringLiteral("libx264"));

    const int stride = config.size.width() * 4;
    std::vector<uint8_t> bgra(static_cast<size_t>(stride) * config.size.height());

    for (int frame = 0; frame < 15; ++frame) {
        for (int y = 0; y < config.size.height(); ++y) {
            for (int x = 0; x < config.size.width(); ++x) {
                const size_t offset = static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
                bgra[offset + 0] = static_cast<uint8_t>((x + frame * 8) & 0xFF);  // blue
                bgra[offset + 1] = static_cast<uint8_t>((y + frame * 4) & 0xFF);  // green
                bgra[offset + 2] = static_cast<uint8_t>(frame * 16);              // red
                bgra[offset + 3] = 255;                                           // alpha
            }
        }

        ASSERT_TRUE(encoder->encodeFrame(bgra.data(), stride, frame, &error))
            << error.toStdString();
    }

    ASSERT_TRUE(encoder->finish(&error)) << error.toStdString();
    EXPECT_EQ(encoder->framesWritten(), 15);

    const QFileInfo file(config.outputPath);
    ASSERT_TRUE(file.exists());
    EXPECT_GT(file.size(), 1000);
}

TEST(VideoEncoder, StreamsPacketsWithoutFile)
{
    VideoEncoderConfig config;
    config.size = QSize(160, 120);
    config.fps = 30;
    config.bitrateKbps = 1000;
    config.preferredEncoder = QStringLiteral("libx264");

    struct Delivered {
        int64_t pts = 0;
        int size = 0;
        bool keyframe = false;
    };
    std::vector<Delivered> delivered;
    config.onPacket = [&delivered](const AVPacket& packet) {
        delivered.push_back(
            Delivered{packet.pts, packet.size, (packet.flags & AV_PKT_FLAG_KEY) != 0});
    };

    QString error;
    std::unique_ptr<VideoEncoder> encoder = VideoEncoder::create(config, &error);
    ASSERT_NE(encoder, nullptr) << error.toStdString();
    EXPECT_TRUE(encoder->streaming());

    const VideoStreamInfo info = encoder->streamInfo();
    EXPECT_EQ(info.codecId, AV_CODEC_ID_H264);
    EXPECT_EQ(info.size, QSize(160, 120));
    EXPECT_FALSE(info.extradata.isEmpty());
    EXPECT_EQ(info.timeBaseDen, 30);

    const int stride = config.size.width() * 4;
    std::vector<uint8_t> bgra(static_cast<size_t>(stride) * config.size.height());
    for (int frame = 0; frame < 10; ++frame) {
        for (int y = 0; y < config.size.height(); ++y) {
            for (int x = 0; x < config.size.width(); ++x) {
                const size_t offset = static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
                bgra[offset + 0] = static_cast<uint8_t>((x + frame * 8) & 0xFF);
                bgra[offset + 1] = static_cast<uint8_t>((y + frame * 4) & 0xFF);
                bgra[offset + 2] = static_cast<uint8_t>(frame * 16);
                bgra[offset + 3] = 255;
            }
        }
        ASSERT_TRUE(encoder->encodeFrame(bgra.data(), stride, frame, &error))
            << error.toStdString();
    }
    ASSERT_TRUE(encoder->finish(&error)) << error.toStdString();

    ASSERT_FALSE(delivered.empty());
    EXPECT_TRUE(delivered.front().keyframe);
    EXPECT_EQ(delivered.front().pts, 0);
    for (const Delivered& packet : delivered) {
        EXPECT_GT(packet.size, 0);
    }
}
