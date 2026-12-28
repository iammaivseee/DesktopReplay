#include "encode/AudioEncoder.hpp"
#include "audio/AudioMixer.hpp"
#include "audio/RecoveringInput.hpp"
#include "audio/MicrophoneGain.hpp"
#include "audio/VoiceProcessor.hpp"
#include "replay/ReplayDiskSpace.hpp"
#include <cmath>
#include <random>
#include "replay/SnapshotExporter.hpp"
#include "replay/ClipTrimmer.hpp"
#include <QTemporaryDir>

#include <gtest/gtest.h>

extern "C" {
#include <libavcodec/packet.h>
#include <libavformat/avformat.h>
}

#include <vector>

namespace {
struct RecoveryEndpoint final : dr::AudioInput {
    bool start(const dr::AudioCaptureConfig& config, std::function<int64_t()>,
               dr::AudioDataCallback, QString*) override
    {
        if (++starts > 1) {
            retryId = config.deviceId;
            retryStarted.set_value();
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        running = true;
        return true;
    }
    void stop() override { running = false; }
    bool isRunning() const override { return running; }
    QString deviceName() const override { return {}; }

    std::promise<void> retryStarted;
    QString retryId;
    std::atomic<int> starts{0};
    std::atomic<bool> running{false};
};
} // namespace

TEST(AudioRecoveryTest, NeverReopensProcessCaptureByStalePid)
{
    auto endpoint = std::make_unique<RecoveryEndpoint>();
    auto* raw = endpoint.get();
    dr::RecoveringInput input(std::move(endpoint));
    dr::AudioCaptureConfig config;
    config.processId = 1234;
    ASSERT_TRUE(input.start(config, {}, {}, nullptr));
    raw->stop();
    for (int ms : {0, 2000, 60000}) EXPECT_FALSE(input.poll(ms));
    input.stop();
    EXPECT_EQ(raw->starts, 1);
}

TEST(AudioRecoveryTest, ShutdownWaitsForOutstandingDefaultDeviceOpen)
{
    auto endpoint = std::make_unique<RecoveryEndpoint>();
    auto* raw = endpoint.get();
    auto retry = raw->retryStarted.get_future();
    dr::RecoveringInput input(std::move(endpoint));
    ASSERT_TRUE(input.start({}, {}, {}, nullptr));
    EXPECT_TRUE(input.isRunning());
    raw->stop();
    EXPECT_FALSE(input.poll(0));
    EXPECT_FALSE(input.poll(1999));
    EXPECT_EQ(raw->starts, 1);
    EXPECT_FALSE(input.poll(2000));
    ASSERT_EQ(retry.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    EXPECT_FALSE(input.isRunning());
    input.stop();
    EXPECT_FALSE(input.isRunning());
    EXPECT_FALSE(raw->running);
    EXPECT_TRUE(raw->retryId.isEmpty());
    EXPECT_EQ(raw->starts, 2);
}

TEST(ReplayDiskSpaceTest, CountsAllTracksAndChecksAvailableSpace)
{
    dr::ReplayExportJob job;
    auto packet = std::make_shared<dr::ReplayPacket>();
    packet->memoryBytes = 1024 * 1024;
    job.packets.push_back(packet);
    job.audioPackets.push_back(packet);
    job.micPackets.push_back(packet);
    const quint64 required = dr::estimatedReplayBytes(job);
    EXPECT_EQ(required, 4u * 1024 * 1024);
    job.reservedBytes = 1024ull << 20;
    EXPECT_EQ(dr::estimatedReplayBytes(job), (1024ull << 20) + required);
    job.reservedBytes = std::numeric_limits<quint64>::max();
    EXPECT_EQ(dr::estimatedReplayBytes(job), std::numeric_limits<quint64>::max());
    EXPECT_TRUE(dr::insufficientReplaySpace(static_cast<qint64>(required) - 1, required));
    EXPECT_FALSE(dr::insufficientReplaySpace(static_cast<qint64>(required), required));
    EXPECT_FALSE(dr::insufficientReplaySpace(-1, required));
}

TEST(ReplayDiskSpaceTest, ResolvesExistingParentOfNewDirectory)
{
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    EXPECT_GE(dr::replayAvailableBytes(directory.filePath("new/subfolder")), 0);
}

static void verifyAudioEnd(bool adaptive)
{
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    dr::ReplayBuffer video, audio(1, 48000, false);
    dr::VideoEncoderConfig videoConfig;
    videoConfig.size = QSize(160, 120);
    videoConfig.gopSeconds = 1;
    videoConfig.preferredEncoder = QStringLiteral("libx264");
    videoConfig.onPacket = [&](const AVPacket& packet) { video.push(packet, 0, 1); };
    QString error;
    auto videoEncoder = dr::VideoEncoder::create(videoConfig, &error);
    ASSERT_NE(videoEncoder, nullptr) << error.toStdString();
    const auto videoInfo = videoEncoder->streamInfo();
    std::vector<uint8_t> pixels(160 * 120 * 4, 80);
    for (int i = 0; i < 60; i += (adaptive && i < 30) ? 3 : 1)
        ASSERT_TRUE(videoEncoder->encodeFrame(pixels.data(), 160 * 4, i, &error));
    ASSERT_TRUE(videoEncoder->finish(&error));
    dr::AudioEncoderConfig audioConfig;
    audioConfig.onPacket = [&](const AVPacket& packet) { audio.push(packet, 0, 1); };
    auto audioEncoder = dr::AudioEncoder::create(audioConfig, &error);
    ASSERT_NE(audioEncoder, nullptr) << error.toStdString();
    const auto audioInfo = audioEncoder->streamInfo();
    EXPECT_GT(audioInfo.frameSize, 0);
    std::vector<float> samples(48000 * 2 * 3, 0.1f);
    ASSERT_TRUE(audioEncoder->encode(samples.data(), 48000 * 3, 2, 48000, 0, &error));
    ASSERT_TRUE(audioEncoder->finish(&error));
    const QString path = directory.filePath("audio-end.mp4");
    ASSERT_TRUE(dr::exportSnapshot(video.snapshotLastSeconds(10), videoInfo,
        audio.snapshotFromPts(0), audioInfo, 0, path, QStringLiteral("mp4"), &error));
    AVFormatContext* format = nullptr;
    ASSERT_EQ(avformat_open_input(&format, path.toUtf8().constData(), nullptr, nullptr), 0);
    ASSERT_EQ(avformat_find_stream_info(format, nullptr), 0);
    ASSERT_EQ(format->nb_streams, 2u);
    const double videoEnd = format->streams[0]->duration * av_q2d(format->streams[0]->time_base);
    const double audioEnd = format->streams[1]->duration * av_q2d(format->streams[1]->time_base);
    EXPECT_NEAR(videoEnd, 2.0, 0.001);
    EXPECT_EQ(format->streams[0]->nb_frames, adaptive ? 40 : 60);
    EXPECT_LE(audioEnd, videoEnd);
    EXPECT_GT(audioEnd, videoEnd - 0.025);
    avformat_close_input(&format);
    const QString separatePath = directory.filePath("separate.mp4");
    auto packets = audio.snapshotFromPts(0);
    ASSERT_TRUE(dr::exportSnapshot(video.snapshotLastSeconds(10), videoInfo,
        packets, audioInfo, 0, separatePath, QStringLiteral("mp4"), &error, packets)) << error.toStdString();
    ASSERT_EQ(avformat_open_input(&format, separatePath.toUtf8().constData(), nullptr, nullptr), 0);
    ASSERT_EQ(avformat_find_stream_info(format, nullptr), 0);
    ASSERT_EQ(format->nb_streams, 3u);
    EXPECT_EQ(format->streams[2]->codecpar->codec_type, AVMEDIA_TYPE_AUDIO);
    EXPECT_GT(format->streams[2]->duration, 0);
    avformat_close_input(&format);
    for (QString ext : {"mp4", "mkv"}) {
        const auto src = directory.filePath("Тест видео." + ext);
        const auto dest = directory.filePath("Фрагмент." + ext);
        ASSERT_TRUE(dr::exportSnapshot(video.snapshotLastSeconds(10), videoInfo,
            packets, audioInfo, 0, src, ext == "mkv" ? "matroska" : "mp4", &error, packets)) << error.toStdString();
        const auto originalSize = QFileInfo(src).size();
        int progress = 0;
        const auto trim = dr::trimReplay(src, dest, 1210, 1740, {}, [&](int p) {
            EXPECT_GT(p, progress);
            progress = p;
        });
        ASSERT_TRUE(trim.saved) << ext.toStdString();
        EXPECT_NEAR(trim.startMs, 1000, 2);
        EXPECT_GT(progress, 80);
        ASSERT_EQ(avformat_open_input(&format, dest.toUtf8(), nullptr, nullptr), 0);
        ASSERT_EQ(avformat_find_stream_info(format, nullptr), 0);
        ASSERT_EQ(format->nb_streams, 3u);
        EXPECT_NEAR(format->duration / 1000000.0, 0.74, 0.04);
        int counts[3]{};
        auto* packet = av_packet_alloc();
        while (av_read_frame(format, packet) >= 0) {
            const int track = packet->stream_index;
            ASSERT_LT(track, 3);
            if (!counts[track]++) {
                if (track == 0) EXPECT_TRUE(packet->flags & AV_PKT_FLAG_KEY);
                EXPECT_NEAR(packet->pts * av_q2d(format->streams[track]->time_base), 0, 0.025);
            }
            av_packet_unref(packet);
        }
        av_packet_free(&packet);
        avformat_close_input(&format);
        for (auto count : counts) EXPECT_GT(count, 15);
        EXPECT_FALSE(dr::trimReplay(src, dest, 0, 500).saved);
        EXPECT_FALSE(dr::trimReplay(src, src, 0, 500).saved);
        const auto unused = directory.filePath("unused." + ext);
        EXPECT_FALSE(dr::trimReplay(src, unused, 2000, 500).saved);
        const auto full = dr::trimReplay(src, unused, 0, 1700, {}, {}, std::numeric_limits<quint64>::max());
        EXPECT_FALSE(full.saved);
        EXPECT_TRUE(full.outOfSpace);
        EXPECT_FALSE(QFileInfo::exists(unused));
        std::stop_source stop;
        EXPECT_FALSE(dr::trimReplay(src, unused, 0, 1700, stop.get_token(), [&](int) { stop.request_stop(); }).saved);
        EXPECT_FALSE(QFileInfo::exists(unused));
        EXPECT_TRUE(QDir(directory.path()).entryList({"*.part"}, QDir::Files).isEmpty());
        EXPECT_EQ(originalSize, QFileInfo(src).size());
    }
}

TEST(AudioExportTest, TrimsAudioAtFrozenVideoEnd) { verifyAudioEnd(false); }

TEST(AudioExportTest, IdleThenMotionKeepsAudioAndVideoAligned) { verifyAudioEnd(true); }

TEST(MicrophoneGainTest, BoostsOnlyQuietVoiceAndReportsRecordedPeak)
{
    dr::AudioMixer mixer(48000, 2);
    std::vector<float> system(960, 0.1f), mic(960, 0.25f);
    ASSERT_TRUE(mixer.push(0, system.data(), 480, 2, 48000, 0, 1.0f));
    ASSERT_TRUE(mixer.push(1, mic.data(), 480, 2, 48000, 0, 1.0f));
    const auto tracks = mixer.readSeparate(0, 480);
    for (const int percent : {-1, 0, 50, 100, 150, 200, 201}) {
        auto voice = tracks[1];
        const float expected = 0.25f * std::clamp(percent, 0, 200) / 100.0f;
        EXPECT_FLOAT_EQ(dr::applyMicrophoneVolume(voice, percent), expected);
        for (const float sample : voice) EXPECT_FLOAT_EQ(sample, expected);
    }
    EXPECT_EQ(tracks[0], system);
}

TEST(MicrophoneGainTest, SoftensBoostedPeaksAndPreservesUnity)
{
    std::vector<float> samples{-1.0f, -0.75f, -0.1f, 0.0f, 0.1f, 0.75f, 1.0f};
    auto original = samples;
    EXPECT_FLOAT_EQ(dr::applyMicrophoneVolume(samples, 100), 1.0f);
    EXPECT_EQ(samples, original);
    const auto peak = dr::applyMicrophoneVolume(samples, 200);
    EXPECT_GT(peak, 0.95f);
    EXPECT_LT(peak, 1.0f);
    EXPECT_FLOAT_EQ(samples.back(), peak);
    EXPECT_FLOAT_EQ(samples.front(), -peak);
    EXPECT_FLOAT_EQ(samples[2], -0.2f);
    EXPECT_FLOAT_EQ(samples[4], 0.2f);
    EXPECT_LT(samples[5], samples[6]);
    EXPECT_GT(samples[5], 0.9f);
}

TEST(VoiceProcessorTest, DisabledPreservesStereoSamples)
{
    dr::VoiceProcessor processor(48000, 2, 480, false, false);
    std::vector<float> reference(960, 0.2f), mic(960);
    for (int i = 0; i < 960; ++i) mic[i] = (i % 2 ? -0.1f : 0.3f);
    auto original = mic;
    processor.process(reference, mic);
    EXPECT_EQ(mic, original);
}

TEST(VoiceProcessorTest, NoiseSuppressionReducesSteadyNoise)
{
    dr::VoiceProcessor processor(48000, 2, 480, true, false);
    ASSERT_TRUE(processor.ready(true, false));
    std::mt19937 random(13);
    std::uniform_real_distribution<float> sample(-0.02f, 0.02f);
    std::vector<float> reference(960, 0.0f), mic(960);
    double inputEnergy = 0, outputEnergy = 0;
    for (int frame = 0; frame < 400; ++frame) {
        for (int i = 0; i < 480; ++i) {
            float value = sample(random);
            mic[2*i] = mic[2*i+1] = value;
            if (frame >= 300) inputEnergy += value * value;
        }
        processor.process(reference, mic);
        if (frame >= 300) for (int i = 0; i < 480; ++i) outputEnergy += mic[2*i] * mic[2*i];
    }
    EXPECT_LT(outputEnergy, inputEnergy * 0.8);
}

TEST(VoiceProcessorTest, EchoCancellationReducesSyntheticEcho)
{
    constexpr int block = 480;
    dr::VoiceProcessor processor(48000, 2, block, false, true);
    ASSERT_TRUE(processor.ready(false, true));
    std::mt19937 random(7);
    std::uniform_real_distribution<float> sample(-0.2f, 0.2f);
    std::vector<float> history(48000 * 6), reference(block * 2), mic(block * 2);
    for (auto& x : history) x = sample(random);
    double inputEnergy = 0, outputEnergy = 0;
    for (int frame = 0; frame < 500; ++frame) {
        for (int i = 0; i < block; ++i) {
            int n = frame * block + i;
            float echo = n >= 960 ? history[n - 960] * 0.6f : 0.0f;
            reference[2*i] = reference[2*i+1] = history[n];
            mic[2*i] = mic[2*i+1] = echo;
            if (frame >= 400) inputEnergy += echo * echo;
        }
        processor.process(reference, mic);
        if (frame >= 400) for (int i = 0; i < block; ++i) outputEnergy += mic[2*i] * mic[2*i];
    }
    EXPECT_LT(outputEnergy, inputEnergy * 0.5);
}

TEST(AudioMixerTest, MutedSpeechCannotLeakOnReopenAcrossSampleRates)
{
    dr::AudioMixer mixer(48000, 2);
    std::vector<float> mic(441, 0.75f);
    ASSERT_TRUE(mixer.push(1, mic.data(), 441, 1, 44100, 0, 1.0f));
    ASSERT_TRUE(mixer.push(1, mic.data(), 441, 1, 44100, 480, 0.0f));
    std::fill(mic.begin(), mic.end(), 0.0f);
    ASSERT_TRUE(mixer.push(1, mic.data(), 441, 1, 44100, 960, 1.0f));
    auto tracks = mixer.readSeparate(480, 960);
    EXPECT_EQ(tracks[1], std::vector<float>(1920, 0.0f));
}

TEST(VoiceProcessorTest, MutedBlockStaysSilentAfterSpeechAndEchoProcessing)
{
    dr::VoiceProcessor processor(48000, 2, 480, true, true);
    std::vector<float> reference(960, 0.2f), mic(960, 0.4f);
    processor.process(reference, mic);
    std::fill(mic.begin(), mic.end(), 0.0f);
    processor.process(reference, mic);
    EXPECT_EQ(mic, std::vector<float>(960, 0.0f));
}

TEST(AudioMixerTest, KeepsSourcesSeparate)
{
    dr::AudioMixer mixer(48000, 2);
    std::vector<float> system(960, 0.2f), mic(960, 0.7f);
    ASSERT_TRUE(mixer.push(0, system.data(), 480, 2, 48000, 0, 1.0f));
    ASSERT_TRUE(mixer.push(1, mic.data(), 480, 2, 48000, 0, 1.0f));
    auto tracks = mixer.readSeparate(0, 480);
    for (float value : tracks[0]) EXPECT_FLOAT_EQ(value, 0.2f);
    for (float value : tracks[1]) EXPECT_FLOAT_EQ(value, 0.7f);
}

TEST(AudioMixerTest, MixesIndependentInputsAndClips)
{
    dr::AudioMixer mixer(48000, 2);
    std::vector<float> system(960, 0.6f), mic(960, 0.8f);
    ASSERT_TRUE(mixer.push(0, system.data(), 480, 2, 48000, 0, 1.0f));
    ASSERT_TRUE(mixer.push(1, mic.data(), 480, 2, 48000, 0, 1.0f));
    auto mixed = mixer.read(0, 480);
    for (float value : mixed) EXPECT_FLOAT_EQ(value, 1.0f);
    auto silence = mixer.read(480, 480);
    for (float value : silence) EXPECT_FLOAT_EQ(value, 0.0f);
}

TEST(AudioMixerTest, ReusedOutputDoesNotRepeatOldMicrophoneSamples)
{
    dr::AudioMixer mixer(48000, 2);
    dr::AudioMixer::Tracks tracks;
    std::vector<float> mic(960, 0.5f);
    ASSERT_TRUE(mixer.push(1, mic.data(), 480, 2, 48000, 0, 1.0f));
    mixer.readSeparate(0, 480, tracks);
    ASSERT_EQ(tracks[1], mic);
    const auto* previous = tracks[1].data();
    mixer.readSeparate(480, 480, tracks);
    EXPECT_EQ(previous, tracks[1].data());
    EXPECT_EQ(tracks[1], std::vector<float>(960, 0.0f));
}

TEST(AudioEncoderTest, KeepsAllSamplesWhenFlushingPartialFrame)
{
    dr::AudioEncoderConfig config;
    std::vector<int64_t> timestamps;
    config.onPacket = [&](const AVPacket& p) { timestamps.push_back(p.pts); };
    QString error;
    auto encoder = dr::AudioEncoder::create(config, &error);
    ASSERT_TRUE(encoder) << error.toStdString();
    std::vector<float> block(960, 0.2f);
    for (int i = 0; i < 13; ++i)
        ASSERT_TRUE(encoder->encode(block.data(), 480, 2, 48000, i * 480, &error));
    ASSERT_TRUE(encoder->finish(&error)) << error.toStdString();
    ASSERT_FALSE(timestamps.empty());
    EXPECT_EQ(encoder->samplesWritten(), 7 * 1024);
    EXPECT_EQ(timestamps.back(), 6 * 1024);
    for (size_t i = 1; i < timestamps.size(); ++i)
        EXPECT_EQ(timestamps[i] - timestamps[i-1], 1024);
}

TEST(AudioMixerTest, PreservesGapsAndRejectsLateAudio)
{
    dr::AudioMixer mixer(48000, 2);
    std::vector<float> samples(960, 0.5f);
    ASSERT_TRUE(mixer.push(1, samples.data(), 480, 2, 48000, 4800, 0.5f));
    auto output = mixer.read(0, 5280);
    EXPECT_FLOAT_EQ(output[0], 0.0f);
    EXPECT_FLOAT_EQ(output[9599], 0.0f);
    EXPECT_FLOAT_EQ(output[9600], 0.25f);
    ASSERT_TRUE(mixer.push(0, samples.data(), 480, 2, 48000, 0, 1.0f));
    output = mixer.read(5280, 480);
    for (float value : output) EXPECT_FLOAT_EQ(value, 0.0f);
}

TEST(AudioMixerTest, RejectsNonFiniteSamplesInBlocksAndTails)
{
    dr::AudioMixer mixer(48000, 1);
    const auto inf = std::numeric_limits<float>::infinity();
    const float src[]{0.125f, -inf, 1.0f, std::numeric_limits<float>::quiet_NaN(), -0.003f, inf, 0.625f};
    ASSERT_TRUE(mixer.push(1,src,7,1,48000,0,1.0f));
    auto out = mixer.readSeparate(0,7);
    EXPECT_EQ(out[1],(std::vector<float>{0.125f,0,1,0,-0.003f,0,0.625f}));
}

TEST(AudioMixerTest, SwitchesBackAndForthBetweenNativeAndResampledAudio)
{
    dr::AudioMixer mixer(48000, 2);
    std::vector<float> mono(441, 0.3f);
    std::vector<float> stereo(960);
    for (size_t i=0; i<stereo.size(); ++i) stereo[i] = i%2 ? -0.5f : 0.25f;
    for (int cycle=0; cycle<3; ++cycle) {
        const int base = cycle*960;
        ASSERT_TRUE(mixer.push(1,mono.data(),441,1,44100,base,1.f));
        ASSERT_TRUE(mixer.push(1,stereo.data(),480,2,48000,base+480,0.5f));
        const auto output = mixer.readSeparate(base,960);
        EXPECT_GT(output[1][140],0.1f);
        EXPECT_FLOAT_EQ(output[1][140],output[1][141]);
        for (size_t i=0; i<stereo.size(); ++i)
            ASSERT_FLOAT_EQ(output[1][960+i],stereo[i]*0.5f);
    }
}

TEST(AudioMixerTest, ResamplesMonoMicrophoneToStereo)
{
    dr::AudioMixer mixer(48000, 2);
    std::vector<float> samples(4410, 0.5f);
    ASSERT_TRUE(mixer.push(1, samples.data(), 4410, 1, 44100, 0, 1.0f));
    auto output = mixer.read(0, 4700);
    EXPECT_GT(output[2000], 0.3f);
    EXPECT_FLOAT_EQ(output[2000], output[2001]);
    EXPECT_GT(output.back(), 0.3f);
}

TEST(AudioMixerTest, BoundsPendingSamples)
{
    dr::AudioMixer mixer(48000, 2);
    std::vector<float> samples(96000, 0.5f);
    for (int second = 0; second < 10; ++second)
        ASSERT_TRUE(mixer.push(0, samples.data(), 48000, 2, 48000, second * 48000, 1.0f));
    auto old = mixer.read(0, 480);
    for (float value : old) EXPECT_FLOAT_EQ(value, 0.0f);
    auto recent = mixer.read(9 * 48000, 480);
    EXPECT_FLOAT_EQ(recent.front(), 0.5f);
}

TEST(AudioEncoderTest, EncodesSilenceToAacPackets)
{
    int packets = 0;
    int64_t firstPts = -1;
    int64_t lastPts = -1;
    int64_t bytes = 0;

    dr::AudioEncoderConfig config;
    config.sampleRate = 48000;
    config.channels = 2;
    config.bitrateKbps = 192;
    config.onPacket = [&](const AVPacket& packet) {
        if (firstPts < 0) {
            firstPts = packet.pts;
        }
        lastPts = packet.pts;
        bytes += packet.size;
        ++packets;
    };

    QString error;
    auto encoder = dr::AudioEncoder::create(config, &error);
    ASSERT_NE(encoder, nullptr) << error.toStdString();

    std::vector<float> silence(48000 * 2, 0.0f);
    ASSERT_TRUE(encoder->encode(silence.data(), 48000, 2, 48000, 0, &error))
        << error.toStdString();
    ASSERT_TRUE(encoder->finish(&error)) << error.toStdString();

    EXPECT_GT(packets, 10);
    EXPECT_GT(bytes, 0);
    EXPECT_EQ(firstPts, 0);
    EXPECT_GT(lastPts, firstPts);
    EXPECT_GE(encoder->samplesWritten(), 48000);
}

TEST(AudioEncoderTest, ResumesAfterLongPauseWithoutEncodingMissingMinutes)
{
    dr::AudioEncoderConfig config;
    std::vector<int64_t> timestamps;
    config.onPacket = [&](const AVPacket& p) { timestamps.push_back(p.pts); };
    QString error;
    auto encoder = dr::AudioEncoder::create(config, &error);
    ASSERT_TRUE(encoder);
    std::vector<float> audio(2 * 4800, 0.1f);
    ASSERT_TRUE(encoder->encode(audio.data(), 4800, 2, 48000, 0, &error));
    EXPECT_FALSE(encoder->resumeAt(0, &error));
    constexpr int64_t resume = 48000LL * 600;
    ASSERT_TRUE(encoder->resumeAt(resume, &error));
    ASSERT_TRUE(encoder->encode(audio.data(), 4800, 2, 48000, resume, &error));
    ASSERT_TRUE(encoder->finish(&error));
    ASSERT_FALSE(timestamps.empty());
    EXPECT_LT(timestamps.size(), 15u);
    EXPECT_GE(timestamps.back(), resume + 3072);
    EXPECT_TRUE(std::is_sorted(timestamps.begin(), timestamps.end()));
    EXPECT_FALSE(encoder->resumeAt(resume * 2, &error));
}

TEST(AudioEncoderTest, PreservesFirstTimestamp)
{
    int firstPacketPts = -1;
    dr::AudioEncoderConfig config;
    config.onPacket = [&](const AVPacket& packet) {
        if (firstPacketPts < 0) {
            firstPacketPts = packet.pts;
        }
    };

    QString error;
    auto encoder = dr::AudioEncoder::create(config, &error);
    ASSERT_NE(encoder, nullptr) << error.toStdString();

    std::vector<float> samples(1024 * 2, 0.0f);
    ASSERT_TRUE(encoder->encode(samples.data(), 1024, 2, 48000, 96000, &error))
        << error.toStdString();
    ASSERT_TRUE(encoder->finish(&error)) << error.toStdString();

    // The AAC encoder has a one-frame priming delay, so the first packet PTS is
    // at most frame_size samples before the requested start.
    EXPECT_GE(firstPacketPts, 96000 - 1024);
    EXPECT_LE(firstPacketPts, 96000);
}
