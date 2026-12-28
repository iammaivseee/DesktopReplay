#pragma once

#include <QByteArray>
#include <QSize>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <functional>
#include <memory>

struct AVCodecContext;
struct AVFormatContext;
struct AVFrame;
struct AVPacket;
struct AVStream;
struct SwsContext;
struct ID3D11Device;
struct ID3D11Texture2D;

namespace dr {

struct VideoStreamInfo {
    int codecId = 0;
    QSize size;
    int pixelFormat = -1;
    int timeBaseNum = 1;
    int timeBaseDen = 30;
    QByteArray extradata;
};

struct VideoEncoderConfig {
    ID3D11Device* d3dDevice = nullptr;
    QString outputPath;
    QSize size;
    int fps = 30;
    int bitrateKbps = 12000;
    int maxBitrateKbps = 0;
    int quality = 23;
    int rateControl = 0; // 0 CBR, 1 VBR, 2 CQP
    int gopSeconds = 2;
    bool economy = false;
    // Preferred hardware encoder. If it cannot be opened, the encoder falls back
    // to h264_qsv and finally libx264.
    QString preferredEncoder = QStringLiteral("h264_nvenc");

    // When set, encoded packets are delivered to this callback instead of being
    // muxed into outputPath, which is then ignored. Packets carry timestamps in
    // the encoder time base (1 / fps) and remain valid only during the callback.
    std::function<void(const AVPacket&)> onPacket;
};

// FFmpeg encoder for BGRA/NV12 host frames or D3D11 textures. Replay mode
// sends timestamped packets to the ring without writing a temporary file.
class VideoEncoder {
public:
    ~VideoEncoder();

    VideoEncoder(const VideoEncoder&) = delete;
    VideoEncoder& operator=(const VideoEncoder&) = delete;

    static std::unique_ptr<VideoEncoder> create(const VideoEncoderConfig& config, QString* error);

    bool encodeFrame(const uint8_t* bgra, int stride, int64_t pts, QString* error);
    bool encodeNv12(const QByteArray& pixels, int64_t pts, QString* error);
    bool repeatFrame(int64_t pts, QString* error);
    void requestKeyframe() { m_nextKeyPts = 0; }
    bool encodeTexture(const std::shared_ptr<ID3D11Texture2D>& texture, int64_t pts, QString* error);
    bool finish(QString* error);

    bool streaming() const { return static_cast<bool>(m_onPacket); }
    QString encoderName() const { return m_encoderName; }
    QString pixelFormatName() const;
    QSize size() const { return m_size; }
    int fps() const { return m_fps; }
    int64_t framesWritten() const { return m_framesWritten; }

    // Codec parameters needed to remux buffered packets into a container. Only
    // meaningful while the encoder (and therefore its extradata) is alive.
    VideoStreamInfo streamInfo() const;

private:
    VideoEncoder() = default;

    static bool openEncoder(class VideoEncoder& encoder, const VideoEncoderConfig& config,
                            QString* error);
    static bool setupConversion(class VideoEncoder& encoder, const VideoEncoderConfig& config,
                                AVCodecContext* context, int pixelFormat);
    bool writeAvailablePackets(QString* error);
    void close();

    AVFormatContext* m_format = nullptr;
    AVCodecContext* m_codec = nullptr;
    AVStream* m_stream = nullptr;
    AVFrame* m_frame = nullptr;
    AVPacket* m_packet = nullptr;
    SwsContext* m_sws = nullptr;
    std::function<void(const AVPacket&)> m_onPacket;

    QSize m_size;
    int m_fps = 30;
    int m_pixelFormat = -1;
    QString m_encoderName;
    bool m_headerWritten = false;
    bool m_finished = false;
    int64_t m_framesWritten = 0;
    int64_t m_nextKeyPts = 0;
    void stampFrame(AVFrame* frame, int64_t pts);
};

}  // namespace dr
