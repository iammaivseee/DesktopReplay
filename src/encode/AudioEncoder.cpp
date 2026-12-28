#include "encode/AudioEncoder.hpp"

#include "diagnostics/Logger.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cmath>
#include <cstring>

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

}  // namespace

AudioEncoder::~AudioEncoder()
{
    if (!m_finished) {
        QString ignored;
        finish(&ignored);
    }
    close();
}

std::unique_ptr<AudioEncoder> AudioEncoder::create(const AudioEncoderConfig& config, QString* error)
{
    if (error != nullptr) {
        error->clear();
    }
    auto fail = [error](const QString& message) -> std::unique_ptr<AudioEncoder> {
        if (error != nullptr) {
            *error = message;
        }
        return nullptr;
    };

    if (!config.onPacket) {
        return fail(QStringLiteral("The audio packet callback is missing"));
    }
    if (config.sampleRate <= 0 || config.channels <= 0) {
        return fail(QStringLiteral("The audio format is invalid"));
    }

    auto encoder = std::unique_ptr<AudioEncoder>(new AudioEncoder());
    encoder->m_sampleRate = config.sampleRate;
    encoder->m_channels = config.channels;
    encoder->m_onPacket = config.onPacket;
    if (!encoder->openEncoder(config, error)) {
        encoder->m_finished = true; // Never flush a partially initialised codec.
        return nullptr;
    }
    return encoder;
}

bool AudioEncoder::openEncoder(const AudioEncoderConfig& config, QString* error)
{
    const AVCodec* codec = avcodec_find_encoder_by_name("aac");
    if (codec == nullptr) {
        codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
    }
    if (codec == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("The FFmpeg build has no AAC encoder");
        }
        return false;
    }

    m_codec = avcodec_alloc_context3(codec);
    if (m_codec == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("Cannot allocate the AAC codec context");
        }
        return false;
    }

    m_codec->sample_rate = config.sampleRate;
    av_channel_layout_default(&m_codec->ch_layout, config.channels);
    m_codec->sample_fmt = AV_SAMPLE_FMT_FLTP;
    m_codec->bit_rate = static_cast<int64_t>(config.bitrateKbps) * 1000;
    m_codec->time_base = AVRational{1, config.sampleRate};
    m_codec->strict_std_compliance = FF_COMPLIANCE_EXPERIMENTAL;

    int result = avcodec_open2(m_codec, codec, nullptr);
    if (result < 0) {
        if (error != nullptr) {
            *error = QStringLiteral("Cannot open the AAC encoder: %1").arg(avError(result));
        }
        return false;
    }
    m_encoderName = QString::fromUtf8(codec->name);
    DR_LOG_INFO("Audio encoder opened: {} ({} Hz, {} channel(s), {} samples/frame, fmt {})",
                m_encoderName.toStdString(), m_codec->sample_rate, m_codec->ch_layout.nb_channels,
                m_codec->frame_size, static_cast<int>(m_codec->sample_fmt));

    m_frame = av_frame_alloc();
    if (m_frame == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("Cannot allocate an audio frame");
        }
        return false;
    }
    m_frame->format = m_codec->sample_fmt;
    m_frame->sample_rate = m_codec->sample_rate;
    av_channel_layout_copy(&m_frame->ch_layout, &m_codec->ch_layout);
    m_frame->nb_samples = m_codec->frame_size > 0 ? m_codec->frame_size : 1024;
    result = av_frame_get_buffer(m_frame, 0);
    if (result < 0) {
        if (error != nullptr) {
            *error = QStringLiteral("Cannot allocate the audio frame buffer: %1")
                         .arg(avError(result));
        }
        return false;
    }
    m_frameFill = 0;

    m_packet = av_packet_alloc();
    if (m_packet == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("Cannot allocate an audio packet");
        }
        return false;
    }

    AVChannelLayout inputLayout;
    av_channel_layout_default(&inputLayout, config.channels);
    result = swr_alloc_set_opts2(&m_swr, &m_codec->ch_layout, m_codec->sample_fmt,
                                 m_codec->sample_rate, &inputLayout, AV_SAMPLE_FMT_FLT,
                                 config.sampleRate, 0, nullptr);
    av_channel_layout_uninit(&inputLayout);
    if (result < 0 || m_swr == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("Cannot create the audio resampler: %1").arg(avError(result));
        }
        return false;
    }
    result = swr_init(m_swr);
    if (result < 0) {
        if (error != nullptr) {
            *error = QStringLiteral("Cannot initialise the audio resampler: %1")
                         .arg(avError(result));
        }
        return false;
    }
    m_inputChannels = config.channels;
    m_inputSampleRate = config.sampleRate;
    return true;
}

bool AudioEncoder::encode(const float* interleaved, int frames, int inputChannels,
                          int inputSampleRate, int64_t startPts, QString* error)
{
    if (error != nullptr) {
        error->clear();
    }
    if (m_finished) {
        if (error != nullptr) {
            *error = QStringLiteral("The audio encoder is already finished");
        }
        return false;
    }
    if (interleaved == nullptr || frames <= 0 || inputChannels <= 0 || inputSampleRate <= 0) {
        return true;
    }

    if (!m_ptsInitialised) {
        m_nextPts = std::max<int64_t>(0, startPts);
        m_ptsInitialised = true;
    }

    // The capture format is normally already 48 kHz stereo float. Reconfigure
    // the resampler only if the endpoint format changes.
    if (m_inputChannels != inputChannels || m_inputSampleRate != inputSampleRate) {
        AVChannelLayout inputLayout;
        av_channel_layout_default(&inputLayout, inputChannels);
        if (m_swr != nullptr) {
            swr_free(&m_swr);
        }
        const int result =
            swr_alloc_set_opts2(&m_swr, &m_codec->ch_layout, m_codec->sample_fmt,
                                m_codec->sample_rate, &inputLayout, AV_SAMPLE_FMT_FLT,
                                inputSampleRate, 0, nullptr);
        av_channel_layout_uninit(&inputLayout);
        if (result < 0 || m_swr == nullptr || swr_init(m_swr) < 0) {
            if (error != nullptr) {
                *error = QStringLiteral("Cannot configure the audio resampler");
            }
            return false;
        }
        m_inputChannels = inputChannels;
        m_inputSampleRate = inputSampleRate;
    }

    const int maxOut = static_cast<int>(
        av_rescale_rnd(swr_get_delay(m_swr, inputSampleRate) + frames, m_sampleRate,
                       inputSampleRate, AV_ROUND_UP));
    if (maxOut <= 0) {
        return true;
    }
    if (maxOut > m_convertedCapacity) {
        if (m_converted != nullptr) {
            av_freep(&m_converted[0]);
            av_freep(&m_converted);
        }
        const int alloc = av_samples_alloc_array_and_samples(
            &m_converted, &m_convertedLineSize, m_channels, maxOut, AV_SAMPLE_FMT_FLTP, 0);
        if (alloc < 0) {
            if (error != nullptr) {
                *error = QStringLiteral("Cannot allocate the audio conversion buffer: %1")
                             .arg(avError(alloc));
            }
            return false;
        }
        m_convertedCapacity = maxOut;
    }

    const uint8_t* input[1] = {reinterpret_cast<const uint8_t*>(interleaved)};
    const int converted = swr_convert(m_swr, m_converted, m_convertedCapacity, input, frames);
    if (converted < 0) {
        if (error != nullptr) {
            *error = QStringLiteral("Audio conversion failed: %1").arg(avError(converted));
        }
        return false;
    }
    return writeConverted(m_converted, converted, error);
}

bool AudioEncoder::resumeAt(int64_t pts, QString* error)
{
    if (error) error->clear();
    if (m_finished || !m_swr || pts < m_nextPts + m_frameFill) {
        if (error) *error = QStringLiteral("Invalid AAC resume timestamp");
        return false;
    }
    swr_close(m_swr);
    const int result = swr_init(m_swr);
    if (result < 0) {
        if (error) *error = avError(result);
        return false;
    }
    m_frameFill = 0;
    m_nextPts = pts;
    m_ptsInitialised = true;
    return true;
}

bool AudioEncoder::writeConverted(const uint8_t* const* planes, int samples, QString* error)
{
    int consumed = 0;
    while (consumed < samples) {
        const int capacity = m_frame->nb_samples;
        const int take = std::min(samples - consumed, capacity - m_frameFill);
        if (take <= 0) {
            break;
        }
        if (m_frameFill == 0) {
            const int result = av_frame_make_writable(m_frame);
            if (result < 0) {
                if (error) *error = avError(result);
                return false;
            }
        }
        av_samples_copy(m_frame->extended_data, const_cast<uint8_t**>(planes), m_frameFill,
                        consumed, take, m_channels, m_codec->sample_fmt);
        m_frameFill += take;
        consumed += take;

        if (m_frameFill >= capacity) {
            m_frame->pts = m_nextPts;
            m_nextPts += capacity;
            m_samplesWritten += capacity;
            m_frameFill = 0;
            if (!sendFrame(m_frame, error)) return false;
        }
    }
    return true;
}

bool AudioEncoder::sendFrame(AVFrame* frame, QString* error)
{
    int result;
    while ((result = avcodec_send_frame(m_codec, frame)) == AVERROR(EAGAIN)) {
        // EAGAIN means the frame was not accepted. Drain and retry this frame.
        if (!drainPackets(error)) return false;
    }
    if (result < 0 && !(frame == nullptr && result == AVERROR_EOF)) {
        if (error) *error = QStringLiteral("Cannot submit AAC frame: %1").arg(avError(result));
        return false;
    }
    return drainPackets(error);
}

bool AudioEncoder::drainPackets(QString* error)
{
    for (;;) {
        const int result = avcodec_receive_packet(m_codec, m_packet);
        if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) {
            return true;
        }
        if (result < 0) {
            if (error != nullptr) {
                *error = QStringLiteral("Cannot read an AAC packet: %1").arg(avError(result));
            }
            return false;
        }
        if (m_onPacket) {
            if (!m_loggedFirstPacket) {
                m_loggedFirstPacket = true;
                DR_LOG_INFO("Audio encoder first packet: pts={}, dts={}, size={}, flags={}",
                            m_packet->pts, m_packet->dts, m_packet->size, m_packet->flags);
            }
            m_onPacket(*m_packet);
        }
        av_packet_unref(m_packet);
    }
}

bool AudioEncoder::finish(QString* error)
{
    if (error != nullptr) {
        error->clear();
    }
    if (m_finished) {
        return true;
    }
    m_finished = true;

    if (m_swr != nullptr && m_frame != nullptr) {
        // Flush resampler delay, padding the last AAC frame with silence.
        for (;;) {
            const int maxOut = 4096;
            if (maxOut > m_convertedCapacity) {
                if (m_converted != nullptr) {
                    av_freep(&m_converted[0]);
                    av_freep(&m_converted);
                }
                if (av_samples_alloc_array_and_samples(&m_converted, &m_convertedLineSize,
                                                       m_channels, maxOut, AV_SAMPLE_FMT_FLTP, 0)
                    < 0) {
                    break;
                }
                m_convertedCapacity = maxOut;
            }
            const int converted = swr_convert(m_swr, m_converted, m_convertedCapacity, nullptr, 0);
            if (converted <= 0) {
                break;
            }
            if (!writeConverted(m_converted, converted, error)) {
                return false;
            }
        }
    }

    if (m_frame != nullptr && m_frameFill > 0) {
        av_samples_set_silence(m_frame->extended_data, m_frameFill,
                               m_frame->nb_samples - m_frameFill, m_channels,
                               m_codec->sample_fmt);
        m_frame->pts = m_nextPts;
        m_nextPts += m_frame->nb_samples;
        m_samplesWritten += m_frame->nb_samples;
        m_frameFill = 0;
        if (!sendFrame(m_frame, error)) return false;
    }
    return !m_codec || sendFrame(nullptr, error);
}

AudioStreamInfo AudioEncoder::streamInfo() const
{
    AudioStreamInfo info;
    if (m_codec == nullptr) {
        return info;
    }
    info.codecId = m_codec->codec_id;
    info.sampleRate = m_codec->sample_rate;
    info.channels = m_codec->ch_layout.nb_channels;
    info.sampleFormat = m_codec->sample_fmt;
    info.frameSize = m_codec->frame_size;
    info.timeBaseNum = m_codec->time_base.num;
    info.timeBaseDen = m_codec->time_base.den;
    if (m_codec->extradata != nullptr && m_codec->extradata_size > 0) {
        info.extradata = QByteArray(reinterpret_cast<const char*>(m_codec->extradata),
                                    m_codec->extradata_size);
    }
    return info;
}

void AudioEncoder::close()
{
    if (m_converted != nullptr) {
        av_freep(&m_converted[0]);
        av_freep(&m_converted);
    }
    swr_free(&m_swr);
    av_packet_free(&m_packet);
    av_frame_free(&m_frame);
    avcodec_free_context(&m_codec);
}

}  // namespace dr
