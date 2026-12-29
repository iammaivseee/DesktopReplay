#pragma once

#include <QByteArray>
#include <QString>

#include <cstdint>
#include <functional>
#include <memory>

struct AVCodecContext;
struct AVFrame;
struct AVPacket;
struct SwrContext;

namespace dr {

struct AudioStreamInfo {
    int codecId = 0;
    int sampleRate = 48000;
    int channels = 2;
    int sampleFormat = -1;
    int frameSize = 0;
    int timeBaseNum = 1;
    int timeBaseDen = 48000;
    QByteArray extradata;
    bool microphoneOnly = false; // Source identity survives a frozen duration selection.
};

struct AudioEncoderConfig {
    int sampleRate = 48000;
    int channels = 2;
    int bitrateKbps = 192;

    // Packets use the encoder time base (1 / sampleRate) and remain valid only
    // during the callback.
    std::function<void(const AVPacket&)> onPacket;
};

// AAC encoder for WASAPI float input. Input may have any channel count and
// sample rate; it is resampled to the configured output format.
class AudioEncoder {
public:
    ~AudioEncoder();

    AudioEncoder(const AudioEncoder&) = delete;
    AudioEncoder& operator=(const AudioEncoder&) = delete;

    static std::unique_ptr<AudioEncoder> create(const AudioEncoderConfig& config, QString* error);

    // interleaved float samples. startPts is the PTS (in output samples) of the
    // first sample in the first call; later calls continue the timeline.
    bool encode(const float* interleaved, int frames, int inputChannels, int inputSampleRate,
                int64_t startPts, QString* error);

    // Discard a partial block after a long interruption. Keep output timestamps
    // aligned with video without encoding the missing time as silence.
    bool resumeAt(int64_t pts, QString* error);
    bool finish(QString* error);
    AudioStreamInfo streamInfo() const;
    QString encoderName() const { return m_encoderName; }
    int64_t samplesWritten() const { return m_samplesWritten; }

private:
    AudioEncoder() = default;

    bool openEncoder(const AudioEncoderConfig& config, QString* error);
    bool sendFrame(AVFrame* frame, QString* error);
    bool drainPackets(QString* error);
    bool writeConverted(const uint8_t* const* planes, int samples, QString* error);
    void close();

    AVCodecContext* m_codec = nullptr;
    AVFrame* m_frame = nullptr;
    AVPacket* m_packet = nullptr;
    SwrContext* m_swr = nullptr;
    uint8_t** m_converted = nullptr;
    int m_convertedCapacity = 0;
    int m_convertedLineSize = 0;

    std::function<void(const AVPacket&)> m_onPacket;
    int m_sampleRate = 48000;
    int m_channels = 2;
    int m_inputChannels = 0;
    int m_inputSampleRate = 0;
    int m_frameFill = 0;
    int64_t m_nextPts = 0;
    int64_t m_samplesWritten = 0;
    bool m_ptsInitialised = false;
    bool m_finished = false;
    bool m_loggedFirstPacket = false;
    QString m_encoderName;
};

}  // namespace dr
