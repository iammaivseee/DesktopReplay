#include "encode/VideoEncoder.hpp"

#include "diagnostics/Logger.hpp"
#include <d3d11.h>
#include <wrl/client.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <array>
#include <new>

namespace dr {
namespace {

QString avError(int code)
{
    char buffer[AV_ERROR_MAX_STRING_SIZE]{};
    if (av_strerror(code, buffer, sizeof(buffer)) < 0) {
        return QStringLiteral("FFmpeg error %1").arg(code);
    }
    return QString::fromUtf8(buffer);
}

const AVPixelFormat kPreferredPixelFormats[] = {AV_PIX_FMT_NV12, AV_PIX_FMT_YUV420P};

AVPixelFormat supportedPixelFormat(const AVCodecContext* context, const AVCodec* codec)
{
    const void* configs = nullptr;
    int count = 0;
    if (avcodec_get_supported_config(context, codec, AV_CODEC_CONFIG_PIX_FORMAT, 0, &configs,
                                     &count)
            < 0
        || configs == nullptr) {
        return AV_PIX_FMT_NONE;
    }

    const auto* formats = static_cast<const AVPixelFormat*>(configs);
    for (const AVPixelFormat wanted : kPreferredPixelFormats) {
        for (int index = 0; index < count; ++index) {
            if (formats[index] == wanted) {
                return wanted;
            }
        }
    }
    return AV_PIX_FMT_NONE;
}

QStringList encoderCandidates(const QString& preferred)
{
    // Do not silently substitute H.264 for a requested HEVC or AV1 stream.
    if (preferred.startsWith("hevc_") || preferred.startsWith("av1_")) return {preferred};
    QStringList names;
    if (!preferred.isEmpty()) {
        names.append(preferred);
    }
    for (const QString& fallback : {QStringLiteral("h264_nvenc"), QStringLiteral("h264_amf"), QStringLiteral("h264_qsv"),
                                    QStringLiteral("libx264")}) {
        if (!names.contains(fallback)) {
            names.append(fallback);
        }
    }
    return names;
}

}  // namespace

VideoEncoder::~VideoEncoder()
{
    if (!m_finished) {
        QString ignored;
        finish(&ignored);
    }
    close();
}

std::unique_ptr<VideoEncoder> VideoEncoder::create(const VideoEncoderConfig& config, QString* error)
{
    if (error != nullptr) {
        error->clear();
    }
    auto fail = [error](const QString& message) -> std::unique_ptr<VideoEncoder> {
        if (error != nullptr) {
            *error = message;
        }
        return nullptr;
    };

    if (!config.onPacket && config.outputPath.isEmpty()) {
        return fail(QStringLiteral("The output path is empty"));
    }
    if (config.size.isEmpty() || config.size.width() <= 0 || config.size.height() <= 0) {
        return fail(QStringLiteral("The video size is invalid"));
    }
    if (config.fps <= 0) {
        return fail(QStringLiteral("The frame rate must be positive"));
    }

    auto encoder = std::unique_ptr<VideoEncoder>(new VideoEncoder());
    encoder->m_size = config.size;
    encoder->m_fps = config.fps;

    if (!openEncoder(*encoder, config, error)) {
        return nullptr;
    }
    return encoder;
}

bool VideoEncoder::openEncoder(VideoEncoder& self, const VideoEncoderConfig& config, QString* error)
{
    QStringList attempts;

    const QStringList candidates = config.d3dDevice ? QStringList{config.preferredEncoder} : encoderCandidates(config.preferredEncoder);
    for (const QString& name : candidates) {
        const AVCodec* codec = avcodec_find_encoder_by_name(name.toUtf8().constData());
        if (codec == nullptr) {
            attempts.append(QStringLiteral("%1: not available in this FFmpeg build").arg(name));
            continue;
        }

        AVCodecContext* context = avcodec_alloc_context3(codec);
        if (context == nullptr) {
            attempts.append(QStringLiteral("%1: cannot allocate a codec context").arg(name));
            continue;
        }

        context->width = config.size.width();
        context->height = config.size.height();
        context->time_base = AVRational{1, config.fps};
        context->framerate = AVRational{config.fps, 1};
        context->gop_size = config.fps * std::max(1, config.gopSeconds);
        context->max_b_frames = 0;
        context->bit_rate = static_cast<int64_t>(config.bitrateKbps) * 1000;
        if (config.rateControl == 1) {
            context->rc_max_rate = static_cast<int64_t>(config.maxBitrateKbps > 0 ? config.maxBitrateKbps : config.bitrateKbps * 2) * 1000;
            context->rc_buffer_size = static_cast<int>(context->rc_max_rate);
        } else if (config.rateControl == 2) {
            context->bit_rate = 0;
            context->qmin = std::clamp(config.quality, 0, 51);
            context->qmax = context->qmin;
        } else {
            context->rc_max_rate = context->bit_rate;
            context->rc_buffer_size = static_cast<int>(context->bit_rate);
        }
        context->color_range = AVCOL_RANGE_MPEG;
        context->colorspace = AVCOL_SPC_BT709;
        context->color_primaries = AVCOL_PRI_BT709;
        context->color_trc = AVCOL_TRC_BT709;

        const bool qsv = name.endsWith("_qsv");
        const auto hwFormat = qsv ? AV_PIX_FMT_QSV : AV_PIX_FMT_D3D11;
        AVPixelFormat pixelFormat = config.d3dDevice ? hwFormat : supportedPixelFormat(context, codec);
        if (config.d3dDevice) {
            AVBufferRef* device = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
            int hr = device ? 0 : AVERROR(ENOMEM);
            if (device) {
                auto* hw = reinterpret_cast<AVHWDeviceContext*>(device->data);
                auto* d3d = reinterpret_cast<AVD3D11VADeviceContext*>(hw->hwctx);
                d3d->device = config.d3dDevice;
                d3d->device->AddRef();
                hr = av_hwdevice_ctx_init(device);
            }
            if (hr >= 0 && qsv) {
                AVBufferRef* intel = nullptr;
                hr = av_hwdevice_ctx_create_derived(&intel, AV_HWDEVICE_TYPE_QSV, device, 0);
                av_buffer_unref(&device);
                device = intel;
            }
            AVBufferRef* frames = hr >= 0 ? av_hwframe_ctx_alloc(device) : nullptr;
            if (hr >= 0 && !frames) hr = AVERROR(ENOMEM);
            if (frames) {
                auto* f = reinterpret_cast<AVHWFramesContext*>(frames->data);
                f->format = hwFormat; f->sw_format = AV_PIX_FMT_NV12;
                f->width = config.size.width();
                f->height = config.size.height();
                // QSV owns its surfaces. NVENC accepts the compositor's leases.
                f->initial_pool_size = 0;
                hr = av_hwframe_ctx_init(frames);
                if (hr >= 0 && qsv) {
                    AVFrame* probe = av_frame_alloc();
                    AVFrame* mapped = av_frame_alloc();
                    hr = probe && mapped ? av_hwframe_get_buffer(frames, probe, 0) : AVERROR(ENOMEM);
                    if (hr >= 0) {
                        mapped->format = AV_PIX_FMT_D3D11;
                        hr = av_hwframe_map(mapped, probe, AV_HWFRAME_MAP_WRITE | AV_HWFRAME_MAP_DIRECT);
                        if (hr >= 0 && !mapped->data[0]) hr = AVERROR(EINVAL);
                    }
                    av_frame_free(&mapped);
                    av_frame_free(&probe);
                }
            }
            av_buffer_unref(&device);
            if (hr < 0) {
                attempts.append(QStringLiteral("D3D11 frame setup: %1").arg(avError(hr)));
                av_buffer_unref(&frames); avcodec_free_context(&context); continue;
            }
            context->hw_frames_ctx = frames;
        }
        if (pixelFormat == AV_PIX_FMT_NONE) {
            attempts.append(QStringLiteral("%1: no supported NV12/YUV420P input format").arg(name));
            avcodec_free_context(&context);
            continue;
        }

        context->pix_fmt = pixelFormat;

        if (name.endsWith("_nvenc")) {
            av_opt_set_int(context->priv_data, "forced-idr", 1, 0);
            // P1 overshoots CBR on rapid motion, shortening the replay under memory pressure.
            av_opt_set(context->priv_data, "preset", config.economy ? "p2" : "p3", 0);
            av_opt_set(context->priv_data, "tune", "hq", 0);
            if (config.d3dDevice) {
                av_opt_set_int(context->priv_data, "surfaces", 4, 0);
                av_opt_set_int(context->priv_data, "delay", 2, 0);
            }
        } else if (name.endsWith("_amf")) {
            if (config.d3dDevice) av_opt_set_int(context->priv_data, "async_depth", 2, 0);
            if (config.economy) av_opt_set(context->priv_data, "quality", "speed", 0);
        } else if (qsv) {
            av_opt_set(context->priv_data, "preset", "veryfast", 0);
            av_opt_set_int(context->priv_data, "forced_idr", 1, 0);
            av_opt_set_int(context->priv_data, "async_depth", 2, 0);
        } else if (name == QStringLiteral("libx264")) {
            if (config.onPacket) av_opt_set(context->priv_data, "tune", "zerolatency", 0);
            av_opt_set(context->priv_data, "preset", config.economy ? "ultrafast" : "veryfast", 0);
        }

        // Select the backend's actual rate-control mode, rather than relying
        // on qmin/qmax (which do not select CQP for hardware encoders).
        int rcResult = 0;
        const auto option = [&](const char* key, const char* value) {
            const int result = av_opt_set(context->priv_data, key, value, 0);
            if (result < 0) rcResult = result;
        };
        const QByteArray qp = QByteArray::number(std::clamp(config.quality, 1, 51));
        if (name.endsWith("_nvenc")) {
            option("rc", config.rateControl == 2 ? "constqp" : config.rateControl == 1 ? "vbr" : "cbr");
            if (config.rateControl == 2) option("qp", qp.constData());
        } else if (name.endsWith("_amf")) {
            option("rc", config.rateControl == 2 ? "cqp" : config.rateControl == 1 ? "vbr_peak" : "cbr");
            if (config.rateControl == 2) {
                option("qp_i", qp.constData());
                option("qp_p", qp.constData());
            }
        } else if (qsv && config.rateControl == 2) {
            context->flags |= AV_CODEC_FLAG_QSCALE;
            context->global_quality = std::clamp(config.quality, 1, 51) * FF_QP2LAMBDA;
        } else if (name == QStringLiteral("libx264")) {
            if (config.rateControl == 2) option("qp", qp.constData());
            else if (config.rateControl == 0) option("x264-params", "nal-hrd=cbr:filler=1");
        }
        if (rcResult < 0) {
            attempts.append(QStringLiteral("%1: rate control: %2").arg(name, avError(rcResult)));
            avcodec_free_context(&context);
            continue;
        }

        if (config.onPacket) {
            // In streaming mode there is no muxer to request global headers, but
            // the later snapshot export needs SPS/PPS in AVCodecParameters.
            context->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        }

        const int openResult = avcodec_open2(context, codec, nullptr);
        if (openResult < 0) {
            attempts.append(QStringLiteral("%1: %2").arg(name, avError(openResult)));
            avcodec_free_context(&context);
            continue;
        }

        if (config.onPacket) {
            // Streaming mode: no muxer. Encoded packets are delivered to the
            // sink, typically the in-memory replay buffer.
            if (config.d3dDevice) {
                self.m_packet = av_packet_alloc();
                if (!self.m_packet) { avcodec_free_context(&context); continue; }
                self.m_codec = context;
                self.m_pixelFormat = static_cast<int>(pixelFormat);
            } else if (!setupConversion(self, config, context, static_cast<int>(pixelFormat))) {
                attempts.append(QStringLiteral("%1: cannot allocate the encoder frame").arg(name));
                avcodec_free_context(&context);
                continue;
            }
            self.m_onPacket = config.onPacket;
            self.m_encoderName = name;

            DR_LOG_INFO("Streaming video encoder opened: {} ({}x{} @ {} fps, {} kbps, {})",
                        name.toStdString(), config.size.width(), config.size.height(), config.fps,
                        config.bitrateKbps, av_get_pix_fmt_name(pixelFormat));
            return true;
        }

        AVFormatContext* format = nullptr;
        const QByteArray path = config.outputPath.toUtf8();
        int result = avformat_alloc_output_context2(&format, nullptr, nullptr, path.constData());
        if (result < 0 || format == nullptr) {
            attempts.append(QStringLiteral("%1: cannot create an MP4 muxer: %2")
                                .arg(name, avError(result)));
            avcodec_free_context(&context);
            continue;
        }

        AVStream* stream = avformat_new_stream(format, nullptr);
        if (stream == nullptr) {
            attempts.append(QStringLiteral("%1: cannot create an output stream").arg(name));
            avformat_free_context(format);
            avcodec_free_context(&context);
            continue;
        }

        result = avcodec_parameters_from_context(stream->codecpar, context);
        if (result < 0) {
            attempts.append(QStringLiteral("%1: cannot copy codec parameters: %2")
                                .arg(name, avError(result)));
            avformat_free_context(format);
            avcodec_free_context(&context);
            continue;
        }

        stream->time_base = context->time_base;
        stream->avg_frame_rate = AVRational{config.fps, 1};

        if (!(format->oformat->flags & AVFMT_NOFILE)) {
            result = avio_open(&format->pb, path.constData(), AVIO_FLAG_WRITE);
            if (result < 0) {
                attempts.append(QStringLiteral("%1: cannot open the output file: %2")
                                    .arg(name, avError(result)));
                avformat_free_context(format);
                avcodec_free_context(&context);
                continue;
            }
        }

        result = avformat_write_header(format, nullptr);
        if (result < 0) {
            attempts.append(QStringLiteral("%1: cannot write the MP4 header: %2")
                                .arg(name, avError(result)));
            if (format->pb != nullptr) {
                avio_closep(&format->pb);
            }
            avformat_free_context(format);
            avcodec_free_context(&context);
            continue;
        }

        if (!setupConversion(self, config, context, static_cast<int>(pixelFormat))) {
            attempts.append(QStringLiteral("%1: cannot allocate the encoder frame").arg(name));
            av_write_trailer(format);
            if (format->pb != nullptr) {
                avio_closep(&format->pb);
            }
            avformat_free_context(format);
            avcodec_free_context(&context);
            continue;
        }

        self.m_format = format;
        self.m_stream = stream;
        self.m_encoderName = name;
        self.m_headerWritten = true;

        DR_LOG_INFO("Video encoder opened: {} ({}x{} @ {} fps, {} kbps, {})",
                    name.toStdString(), config.size.width(), config.size.height(), config.fps,
                    config.bitrateKbps, av_get_pix_fmt_name(pixelFormat));
        return true;
    }

    if (error != nullptr) {
        *error = QStringLiteral("No compatible video encoder could be opened:\n%1").arg(attempts.join('\n'));
    }
    return false;
}

bool VideoEncoder::setupConversion(VideoEncoder& self, const VideoEncoderConfig& config,
                                   AVCodecContext* context, int pixelFormat)
{
    const auto format = static_cast<AVPixelFormat>(pixelFormat);
    SwsContext* sws = sws_getContext(config.size.width(), config.size.height(), AV_PIX_FMT_BGRA,
                                     config.size.width(), config.size.height(), format,
                                     SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (sws == nullptr) {
        return false;
    }

    // BGRA is full range; H.264 output is limited-range BT.709.
    const int* inputCoefficients = sws_getCoefficients(SWS_CS_ITU709);
    const int* outputCoefficients = sws_getCoefficients(SWS_CS_ITU709);
    sws_setColorspaceDetails(sws, inputCoefficients, 1, outputCoefficients, 0, 0, 1 << 16, 1 << 16);

    AVFrame* frame = av_frame_alloc();
    if (frame == nullptr) {
        sws_freeContext(sws);
        return false;
    }
    frame->format = format;
    frame->width = config.size.width();
    frame->height = config.size.height();
    frame->color_range = AVCOL_RANGE_MPEG;

    if (av_frame_get_buffer(frame, 32) < 0) {
        av_frame_free(&frame);
        sws_freeContext(sws);
        return false;
    }

    AVPacket* packet = av_packet_alloc();
    if (packet == nullptr) {
        av_frame_free(&frame);
        sws_freeContext(sws);
        return false;
    }

    self.m_codec = context;
    self.m_frame = frame;
    self.m_packet = packet;
    self.m_sws = sws;
    self.m_pixelFormat = pixelFormat;
    return true;
}

bool VideoEncoder::encodeFrame(const uint8_t* bgra, int stride, int64_t pts, QString* error)
{
    if (error != nullptr) {
        error->clear();
    }
    if (m_frame == nullptr || m_codec == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("The encoder is not initialised");
        }
        return false;
    }
    if (bgra == nullptr || stride < m_size.width() * 4) {
        if (error != nullptr) {
            *error = QStringLiteral("The input frame has an invalid stride");
        }
        return false;
    }

    int result = av_frame_make_writable(m_frame);
    if (result < 0) {
        if (error != nullptr) {
            *error = QStringLiteral("Cannot make the encoder frame writable: %1").arg(avError(result));
        }
        return false;
    }

    const uint8_t* source[4] = {bgra, nullptr, nullptr, nullptr};
    const int sourceStride[4] = {stride, 0, 0, 0};
    sws_scale(m_sws, source, sourceStride, 0, m_size.height(), m_frame->data, m_frame->linesize);

    return repeatFrame(pts, error);
}

bool VideoEncoder::encodeNv12(const QByteArray& pixels, int64_t pts, QString* error)
{
    const int width = m_size.width(), height = m_size.height();
    if (!m_frame || m_frame->format != AV_PIX_FMT_NV12
        || pixels.size() != qsizetype(width) * height * 3 / 2) {
        if (error) *error = QStringLiteral("Invalid NV12 frame");
        return false;
    }
    const int result = av_frame_make_writable(m_frame);
    if (result < 0) {
        if (error) *error = avError(result);
        return false;
    }
    const auto* src = reinterpret_cast<const uint8_t*>(pixels.constData());
    av_image_copy_plane(m_frame->data[0], m_frame->linesize[0], src, width, width, height);
    av_image_copy_plane(m_frame->data[1], m_frame->linesize[1], src + width * height, width, width, height / 2);
    return repeatFrame(pts, error);
}

void VideoEncoder::stampFrame(AVFrame* frame, int64_t pts)
{
    frame->pts = pts;
    // GOP length is normally counted in frames. Keep seek points equally
    // spaced in media time even when idle frames are skipped.
    const bool key = pts >= m_nextKeyPts;
    frame->pict_type = key ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
    if (key) m_nextKeyPts = pts + std::max(1, m_codec->gop_size);
}

bool VideoEncoder::repeatFrame(int64_t pts, QString* error)
{
    if (!m_frame || !m_codec) {
        if (error) *error = QStringLiteral("No host frame to encode");
        return false;
    }
    // The encoder retains buffer references, not this frame's PTS. Reuse
    // immutable YUV planes until a new image needs a writable frame.
    stampFrame(m_frame, pts);
    int result;
    while ((result = avcodec_send_frame(m_codec, m_frame)) == AVERROR(EAGAIN)) {
        if (!writeAvailablePackets(error)) {
            return false;
        }
    }
    if (result < 0) {
        if (error != nullptr) {
            *error = QStringLiteral("Cannot submit a frame to the encoder: %1").arg(avError(result));
        }
        return false;
    }

    ++m_framesWritten;
    return writeAvailablePackets(error);
}

bool VideoEncoder::encodeTexture(const std::shared_ptr<ID3D11Texture2D>& texture, int64_t pts, QString* error)
{
    if (!texture || !m_codec || !m_codec->hw_frames_ctx) {
        if (error) *error = QStringLiteral("D3D11 encoder is not initialised");
        return false;
    }
    AVFrame* frame = av_frame_alloc();
    if (!frame) { if (error) *error = QStringLiteral("Cannot allocate GPU frame"); return false; }
    if (m_pixelFormat == AV_PIX_FMT_QSV) {
        AVFrame* mapped = av_frame_alloc();
        int result = mapped ? av_hwframe_get_buffer(m_codec->hw_frames_ctx, frame, 0) : AVERROR(ENOMEM);
        if (result >= 0) {
            mapped->format = AV_PIX_FMT_D3D11;
            result = av_hwframe_map(mapped, frame, AV_HWFRAME_MAP_WRITE | AV_HWFRAME_MAP_DIRECT);
        }
        if (result >= 0 && mapped->data[0]) {
            auto* target = reinterpret_cast<ID3D11Texture2D*>(mapped->data[0]);
            Microsoft::WRL::ComPtr<ID3D11Device> device;
            Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
            texture->GetDevice(&device);
            device->GetImmediateContext(&context);
            const auto slice = static_cast<UINT>(reinterpret_cast<uintptr_t>(mapped->data[1]));
            context->CopySubresourceRegion(target, slice, 0, 0, 0, texture.get(), 0, nullptr);
        } else if (result >= 0) result = AVERROR(EINVAL);
        av_frame_free(&mapped);
        if (result >= 0) {
            frame->width = m_size.width();
            frame->height = m_size.height();
            stampFrame(frame, pts);
            while ((result = avcodec_send_frame(m_codec, frame)) == AVERROR(EAGAIN)) {
                if (!writeAvailablePackets(error)) { av_frame_free(&frame); return false; }
            }
        }
        av_frame_free(&frame);
        if (result < 0) {
            if (error) *error = QStringLiteral("QSV texture submission failed: %1").arg(avError(result));
            return false;
        }
        ++m_framesWritten;
        return writeAvailablePackets(error);
    }
    // Tie the composited surface to FFmpeg's last reference. NVENC may hold
    // several frames asynchronously, so the capture thread cannot overwrite
    // the texture until the AVBuffer release callback drops this lease.
    using Lease = std::shared_ptr<ID3D11Texture2D>;
    auto* lease = new (std::nothrow) Lease(texture);
    if (lease) {
        frame->buf[0] = av_buffer_create(reinterpret_cast<uint8_t*>(texture.get()), 1,
            [](void* opaque, uint8_t*) { delete static_cast<Lease*>(opaque); },
            lease, AV_BUFFER_FLAG_READONLY);
        if (!frame->buf[0]) delete lease;
    }
    frame->hw_frames_ctx = av_buffer_ref(m_codec->hw_frames_ctx);
    int result = AVERROR(ENOMEM);
    if (frame->buf[0] && frame->hw_frames_ctx) {
        frame->format = AV_PIX_FMT_D3D11;
        frame->width = m_size.width();
        frame->height = m_size.height();
        frame->data[0] = frame->buf[0]->data; // Non-array texture, slice 0.
        stampFrame(frame, pts);
        while ((result = avcodec_send_frame(m_codec, frame)) == AVERROR(EAGAIN)) {
            if (!writeAvailablePackets(error)) { av_frame_free(&frame); return false; }
        }
    }
    av_frame_free(&frame);
    if (result < 0) { if (error) *error = QStringLiteral("D3D11 frame submission failed: %1").arg(avError(result)); return false; }
    ++m_framesWritten;
    return writeAvailablePackets(error);
}

bool VideoEncoder::writeAvailablePackets(QString* error)
{
    while (true) {
        const int result = avcodec_receive_packet(m_codec, m_packet);
        if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) {
            return true;
        }
        if (result < 0) {
            if (error != nullptr) {
                *error = QStringLiteral("Cannot receive an encoded packet: %1").arg(avError(result));
            }
            return false;
        }

        if (m_onPacket) {
            m_packet->stream_index = 0;
            m_onPacket(*m_packet);
            av_packet_unref(m_packet);
            continue;
        }

        av_packet_rescale_ts(m_packet, m_codec->time_base, m_stream->time_base);
        m_packet->stream_index = m_stream->index;

        const int writeResult = av_interleaved_write_frame(m_format, m_packet);
        av_packet_unref(m_packet);
        if (writeResult < 0) {
            if (error != nullptr) {
                *error = QStringLiteral("Cannot write an encoded packet: %1").arg(avError(writeResult));
            }
            return false;
        }
    }
}

bool VideoEncoder::finish(QString* error)
{
    if (error != nullptr) {
        error->clear();
    }
    if (m_finished || m_codec == nullptr) {
        m_finished = true;
        return true;
    }

    bool success = true;
    int result = avcodec_send_frame(m_codec, nullptr);
    while (result == AVERROR(EAGAIN)) {
        if (!writeAvailablePackets(error)) {
            success = false;
            break;
        }
        result = avcodec_send_frame(m_codec, nullptr);
    }
    if (success && result < 0 && result != AVERROR_EOF) {
        if (error != nullptr) {
            *error = QStringLiteral("Cannot flush the encoder: %1").arg(avError(result));
        }
        success = false;
    }
    if (success) {
        success = writeAvailablePackets(error);
    }

    if (m_headerWritten && success) {
        const int trailerResult = av_write_trailer(m_format);
        if (trailerResult < 0) {
            if (error != nullptr) {
                *error = QStringLiteral("Cannot finalise the MP4 file: %1").arg(avError(trailerResult));
            }
            success = false;
        }
    }

    if (success) {
        DR_LOG_INFO("Video encoder finished: {} frame(s) written with {}", m_framesWritten,
                    m_encoderName.toStdString());
    }

    close();
    m_finished = true;
    return success;
}

VideoStreamInfo VideoEncoder::streamInfo() const
{
    VideoStreamInfo info;
    if (m_codec == nullptr) {
        return info;
    }
    info.codecId = m_codec->codec_id;
    info.size = QSize(m_codec->width, m_codec->height);
    info.pixelFormat = m_codec->hw_frames_ctx ? AV_PIX_FMT_NV12 : static_cast<int>(m_codec->pix_fmt);
    info.timeBaseNum = m_codec->time_base.num;
    info.timeBaseDen = m_codec->time_base.den;
    if (m_codec->extradata != nullptr && m_codec->extradata_size > 0) {
        info.extradata =
            QByteArray(reinterpret_cast<const char*>(m_codec->extradata), m_codec->extradata_size);
    }
    return info;
}

QString VideoEncoder::pixelFormatName() const
{
    if (m_pixelFormat < 0) {
        return {};
    }
    const char* name = av_get_pix_fmt_name(static_cast<AVPixelFormat>(m_pixelFormat));
    return name != nullptr ? QString::fromLatin1(name) : QString();
}

void VideoEncoder::close()
{
    if (m_sws != nullptr) {
        sws_freeContext(m_sws);
        m_sws = nullptr;
    }
    if (m_packet != nullptr) {
        av_packet_free(&m_packet);
    }
    if (m_frame != nullptr) {
        av_frame_free(&m_frame);
    }
    if (m_codec != nullptr) {
        avcodec_free_context(&m_codec);
    }
    if (m_format != nullptr) {
        if (m_format->pb != nullptr) {
            avio_closep(&m_format->pb);
        }
        avformat_free_context(m_format);
        m_format = nullptr;
    }
    m_stream = nullptr;
}

}  // namespace dr
