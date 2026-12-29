#include "replay/SnapshotExporter.hpp"

#include "diagnostics/Logger.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/packet.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/mathematics.h>
#include <libavutil/mem.h>
}

#include <algorithm>
#include <cstring>
#include <memory>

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

bool copyExtradata(const QByteArray& extradata, AVCodecParameters* parameters)
{
    if (extradata.isEmpty()) {
        return true;
    }
    const int size = extradata.size();
    parameters->extradata =
        static_cast<uint8_t*>(av_mallocz(static_cast<size_t>(size) + AV_INPUT_BUFFER_PADDING_SIZE));
    if (parameters->extradata == nullptr) {
        return false;
    }
    memcpy(parameters->extradata, extradata.constData(), static_cast<size_t>(size));
    parameters->extradata_size = size;
    return true;
}

int64_t packetDts(const AVPacket* packet)
{
    return packet->dts != AV_NOPTS_VALUE ? packet->dts : packet->pts;
}

}  // namespace

bool exportSnapshot(const std::vector<ReplayPacketPtr>& videoPackets,
                    const VideoStreamInfo& videoInfo,
                    const std::vector<ReplayPacketPtr>& audioPackets,
                    const AudioStreamInfo& audioInfo, int64_t audioStartPts,
                    const QString& outputPath, const QString& formatName, QString* error,
                    const std::vector<ReplayPacketPtr>& micPackets,
                    const std::vector<ReplayPacketPtr>& chatPackets, const std::vector<int>& markers)
{
    if (error != nullptr) {
        error->clear();
    }
    auto fail = [error](const QString& message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };

    if (videoPackets.empty()) {
        return fail(QStringLiteral("The replay snapshot is empty"));
    }
    if (outputPath.isEmpty()) {
        return fail(QStringLiteral("The output path is empty"));
    }
    // Each cursor used during interleaving must point to a complete packet.
    const auto invalid = [](const ReplayPacketPtr& p) { return !p || !p->packet; };
    if (std::ranges::any_of(videoPackets, invalid) || std::ranges::any_of(audioPackets, invalid)
        || std::ranges::any_of(micPackets, invalid) || std::ranges::any_of(chatPackets, invalid)) {
        return fail(QStringLiteral("The replay contains an invalid packet"));
    }
    if (!videoPackets.front()->keyframe) {
        return fail(QStringLiteral("The replay snapshot does not start with a keyframe"));
    }
    if (videoInfo.timeBaseNum <= 0 || videoInfo.timeBaseDen <= 0) {
        return fail(QStringLiteral("The video stream time base is invalid"));
    }

    const bool hasAudio = !audioPackets.empty() && audioInfo.codecId > 0
        && audioInfo.sampleRate > 0 && audioInfo.channels > 0 && audioInfo.timeBaseNum > 0
        && audioInfo.timeBaseDen > 0;

    // The muxer consumes the data reference, not the AVPacket allocation.
    // Reuse a single struct across all tracks, including on early exits.
    const auto freePacket = [](AVPacket* p) { av_packet_free(&p); };
    std::unique_ptr<AVPacket, decltype(freePacket)> scratch(av_packet_alloc(), freePacket);
    if (!scratch) return fail(QStringLiteral("Cannot allocate the export packet"));
    AVPacket* packet = scratch.get();

    AVFormatContext* format = nullptr;
    QByteArray path = outputPath.toUtf8();
    const QByteArray muxer = formatName.toUtf8();
    int result = avformat_alloc_output_context2(&format, nullptr, muxer.constData(), path.constData());
    if (result < 0 || format == nullptr) {
        return fail(QStringLiteral("Cannot create a %1 muxer: %2").arg(formatName, avError(result)));
    }

    AVStream* videoStream = avformat_new_stream(format, nullptr);
    if (videoStream == nullptr) {
        avformat_free_context(format);
        return fail(QStringLiteral("Cannot create the output video stream"));
    }

    AVCodecParameters* videoParameters = videoStream->codecpar;
    videoParameters->codec_type = AVMEDIA_TYPE_VIDEO;
    videoParameters->codec_id = static_cast<AVCodecID>(videoInfo.codecId);
    videoParameters->width = videoInfo.size.width();
    videoParameters->height = videoInfo.size.height();
    videoParameters->format = videoInfo.pixelFormat;
    videoParameters->color_range = AVCOL_RANGE_MPEG;
    videoParameters->color_space = AVCOL_SPC_BT709;
    videoParameters->color_primaries = AVCOL_PRI_BT709;
    videoParameters->color_trc = AVCOL_TRC_BT709;
    if (!copyExtradata(videoInfo.extradata, videoParameters)) {
        avformat_free_context(format);
        return fail(QStringLiteral("Cannot allocate video codec extradata"));
    }
    videoStream->time_base = AVRational{videoInfo.timeBaseNum, videoInfo.timeBaseDen};
    videoStream->avg_frame_rate = AVRational{videoInfo.timeBaseDen, videoInfo.timeBaseNum};

    AVStream* audioStream = nullptr;
    if (hasAudio) {
        audioStream = avformat_new_stream(format, nullptr);
        if (audioStream == nullptr) {
            avformat_free_context(format);
            return fail(QStringLiteral("Cannot create the output audio stream"));
        }
        AVCodecParameters* audioParameters = audioStream->codecpar;
        audioParameters->codec_type = AVMEDIA_TYPE_AUDIO;
        audioParameters->codec_id = static_cast<AVCodecID>(audioInfo.codecId);
        audioParameters->sample_rate = audioInfo.sampleRate;
        audioParameters->frame_size = audioInfo.frameSize;
        audioParameters->format = audioInfo.sampleFormat;
        av_channel_layout_default(&audioParameters->ch_layout, audioInfo.channels);
        if (!copyExtradata(audioInfo.extradata, audioParameters)) {
            avformat_free_context(format);
            return fail(QStringLiteral("Cannot allocate audio codec extradata"));
        }
        audioStream->time_base = AVRational{audioInfo.timeBaseNum, audioInfo.timeBaseDen};
    }

    struct AudioTrack {
        const std::vector<ReplayPacketPtr>& packets;
        AVStream* stream;
        size_t index = 0;
    };
    AudioTrack tracks[] = {{audioPackets, audioStream}, {chatPackets, nullptr}, {micPackets, nullptr}};
    if (hasAudio) {
        for (auto& track : tracks) {
            if (track.packets.empty()) continue;
            if (!track.stream) {
                track.stream = avformat_new_stream(format, nullptr);
                if (!track.stream || avcodec_parameters_copy(track.stream->codecpar, audioStream->codecpar) < 0) {
                    avformat_free_context(format);
                    return fail(QStringLiteral("Cannot create additional audio stream"));
                }
                track.stream->time_base = audioStream->time_base;
            }
            if (chatPackets.empty() && micPackets.empty() && !audioInfo.microphoneOnly) continue;
            const auto* name = &track == &tracks[2] || (&track == &tracks[0] && audioInfo.microphoneOnly)
                ? "Microphone" : &track == &tracks[1] ? "Voice chat"
                : chatPackets.empty() ? "System audio" : "Game";
            av_dict_set(&track.stream->metadata, "handler_name", name, 0);
            av_dict_set(&track.stream->metadata, "title", name, 0);
        }
    }

    if (!markers.empty()) {
        QByteArray data("DesktopReplay/1");
        for (int ms : markers) data += ',' + QByteArray::number(ms);
        av_dict_set(&format->metadata, "comment", data.constData(), 0);
    }
    if (!(format->oformat->flags & AVFMT_NOFILE)) {
        result = avio_open(&format->pb, path.constData(), AVIO_FLAG_WRITE);
        if (result < 0) {
            avformat_free_context(format);
            return fail(QStringLiteral("Cannot open the output file: %1").arg(avError(result)));
        }
    }

    result = avformat_write_header(format, nullptr);
    if (result < 0) {
        avio_closep(&format->pb);
        avformat_free_context(format);
        return fail(QStringLiteral("Cannot write the container header: %1").arg(avError(result)));
    }

    // The muxer may pick a finer time base (the MP4 muxer uses 1/15360 here), so
    // packet timestamps must be rescaled against the time base in effect after
    // the header has been written, not the one configured above.
    const AVRational videoEncoderTimeBase{videoInfo.timeBaseNum, videoInfo.timeBaseDen};
    const AVRational videoStreamTimeBase = videoStream->time_base;
    const AVRational audioEncoderTimeBase{audioInfo.timeBaseNum, audioInfo.timeBaseDen};
    const int64_t videoBasePts = videoPackets.front()->packet->pts;
    const AVPacket* lastVideo = videoPackets.back()->packet;
    const int64_t videoDuration = lastVideo->pts + std::max<int64_t>(1, lastVideo->duration) - videoBasePts;
    size_t videoIndex = 0;
    int64_t writtenVideo = 0;
    int64_t writtenAudio = 0;

    for (;;) {
        AudioTrack* selected = nullptr;
        for (auto& track : tracks) {
            if (!track.stream || track.index >= track.packets.size()) continue;
            if (!selected || packetDts(track.packets[track.index]->packet) <
                             packetDts(selected->packets[selected->index]->packet))
                selected = &track;
        }
        if (!selected && videoIndex == videoPackets.size()) break;
        const bool isVideo = videoIndex < videoPackets.size() && (!selected ||
            av_compare_ts(packetDts(videoPackets[videoIndex]->packet) - videoBasePts, videoEncoderTimeBase,
                packetDts(selected->packets[selected->index]->packet) - audioStartPts, audioEncoderTimeBase) <= 0);
        const auto& stored = isVideo ? videoPackets[videoIndex] : selected->packets[selected->index++];
        if (av_packet_ref(packet, stored->packet) < 0) {
            av_write_trailer(format);
            avio_closep(&format->pb);
            avformat_free_context(format);
            return fail(QStringLiteral("Cannot clone a packet for export"));
        }

        if (isVideo) {
            const int64_t originalDts = packetDts(packet);
            const int64_t base = packet->pts == AV_NOPTS_VALUE ? 0 : packet->pts - videoBasePts;
            packet->pts = std::max<int64_t>(0, base);
            packet->dts = std::max<int64_t>(0, originalDts - videoBasePts);
            // Vary packet duration, keeping the capture clock and audio aligned.
            packet->duration = videoIndex + 1 < videoPackets.size()
                ? std::max<int64_t>(1, videoPackets[videoIndex + 1]->packet->pts - stored->packet->pts)
                : std::max<int64_t>(1, packet->duration);
            av_packet_rescale_ts(packet, videoEncoderTimeBase, videoStreamTimeBase);
            packet->stream_index = videoStream->index;
            ++videoIndex;
        } else {
            const int64_t originalDts = packetDts(packet);
            const int64_t base = packet->pts == AV_NOPTS_VALUE ? 0 : packet->pts - audioStartPts;
            if (base < 0 || av_compare_ts(base + std::max<int64_t>(1, packet->duration),
                                         audioEncoderTimeBase, videoDuration, videoEncoderTimeBase) > 0) {
                // The first audio packet may start before the video keyframe;
                // dropping it keeps the audio from leading the picture.
                av_packet_unref(packet);
                continue;
            }
            packet->pts = base;
            packet->dts = std::max<int64_t>(0, originalDts - audioStartPts);
            av_packet_rescale_ts(packet, audioEncoderTimeBase, selected->stream->time_base);
            packet->stream_index = selected->stream->index;
        }

        // av_interleaved_write_frame takes ownership of the packet reference.
        result = av_interleaved_write_frame(format, packet);
        if (result < 0) {
            av_write_trailer(format);
            avio_closep(&format->pb);
            avformat_free_context(format);
            return fail(QStringLiteral("Cannot write an encoded packet: %1").arg(avError(result)));
        }
        if (isVideo) {
            ++writtenVideo;
        } else {
            ++writtenAudio;
        }
    }

    result = av_write_trailer(format);
    if (result < 0) {
        avio_closep(&format->pb);
        avformat_free_context(format);
        return fail(QStringLiteral("Cannot finalise the output file: %1").arg(avError(result)));
    }
    result = avio_closep(&format->pb);
    avformat_free_context(format);
    if (result < 0) {
        return fail(QStringLiteral("Cannot close the output file: %1").arg(avError(result)));
    }

    DR_LOG_INFO("Snapshot exported: {} video + {} audio packet(s) to {}", writtenVideo,
                writtenAudio, outputPath.toStdString());
    return true;
}

bool exportSnapshot(const std::vector<ReplayPacketPtr>& videoPackets,
                    const VideoStreamInfo& videoInfo, const QString& outputPath,
                    const QString& formatName, QString* error)
{
    return exportSnapshot(videoPackets, videoInfo, {}, AudioStreamInfo{}, 0, outputPath,
                          formatName, error);
}

bool exportSnapshotToMp4(const std::vector<ReplayPacketPtr>& videoPackets,
                         const VideoStreamInfo& videoInfo, const QString& outputPath,
                         QString* error)
{
    return exportSnapshot(videoPackets, videoInfo, outputPath, QStringLiteral("mp4"), error);
}

}  // namespace dr
