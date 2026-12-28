#include "replay/ClipTrimmer.hpp"
#include <QFileInfo>
#include <QScopeGuard>
#include <QStorageInfo>
#include <QTemporaryFile>
#include <algorithm>
#include <vector>
#include <limits>
extern "C" {
#include <libavformat/avformat.h>
}

namespace dr {
namespace {
int writeBytes(void* opaque, const uint8_t* data, int length)
{
    auto* file = static_cast<QFile*>(opaque);
    return file->write(reinterpret_cast<const char*>(data), length) == length ? length : AVERROR(EIO);
}
int64_t seekBytes(void* opaque, int64_t offset, int mode)
{
    auto* file = static_cast<QFile*>(opaque);
    mode &= ~AVSEEK_FORCE;
    if (mode == AVSEEK_SIZE) return file->size();
    if (mode == SEEK_CUR) offset += file->pos();
    else if (mode == SEEK_END) offset += file->size();
    else if (mode != SEEK_SET) return AVERROR(EINVAL);
    return file->seek(offset) ? file->pos() : AVERROR(EIO);
}
constexpr AVRational us{1, 1000000};
}

TrimResult trimReplay(const QString& input, const QString& output, qint64 fromMs, qint64 toMs,
                      std::stop_token cancel, const std::function<void(int)>& progress, quint64 reserve)
{
    const auto ext = QFileInfo(input).suffix().toLower();
    if ((ext != "mp4" && ext != "mkv") || ext != QFileInfo(output).suffix().toLower()
        || fromMs < 0 || fromMs >= toMs || toMs > 86400000 || QFileInfo::exists(output)
        || cancel.stop_requested()) return {};

    AVFormatContext* source = nullptr;
    AVFormatContext* dest = nullptr;
    AVIOContext* io = nullptr;
    AVPacket* packet = av_packet_alloc();
    AVDictionary* options = nullptr;
    QTemporaryFile file(output + ".XXXXXX.part");
    const auto cleanup = qScopeGuard([&] {
        av_dict_free(&options);
        av_packet_free(&packet);
        avformat_close_input(&source);
        avformat_free_context(dest);
        if (io) av_freep(&io->buffer);
        avio_context_free(&io);
    });
    av_dict_set(&options, "protocol_whitelist", "file", 0);
    const auto* demuxer = av_find_input_format(ext == "mp4" ? "mov" : "matroska");
    if (!packet || !demuxer || avformat_open_input(&source, input.toUtf8(), demuxer, &options) < 0
        || avformat_find_stream_info(source, nullptr) < 0 || source->nb_streams > 32) return {};
    const int video = av_find_best_stream(source, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (video < 0) return {};
    const auto vtb = source->streams[video]->time_base;
    const auto origin = source->start_time == AV_NOPTS_VALUE ? 0 : source->start_time;
    const auto first = origin + fromMs * 1000;
    const auto end = origin + toMs * 1000;
    if (source->duration > 0 && fromMs * 1000 >= source->duration) return {};
    if (av_seek_frame(source, video, av_rescale_q(first, us, vtb), AVSEEK_FLAG_BACKWARD) < 0) return {};
    int64_t anchor = AV_NOPTS_VALUE;
    while (!cancel.stop_requested() && av_read_frame(source, packet) >= 0) {
        const bool key = packet->stream_index == video && (packet->flags & AV_PKT_FLAG_KEY);
        if (key && packet->pts != AV_NOPTS_VALUE) anchor = av_rescale_q(packet->pts, vtb, us);
        av_packet_unref(packet);
        if (anchor != AV_NOPTS_VALUE) break;
    }
    if (anchor == AV_NOPTS_VALUE || anchor >= end || anchor > first + 50000 || cancel.stop_requested()) return {};
    // Rewind for interleaved audio that precedes the keyframe in file order.
    if (av_seek_frame(source, video, av_rescale_q(std::max<int64_t>(origin, anchor - 100000), us, vtb),
                      AVSEEK_FLAG_BACKWARD) < 0) return {};

    if (avformat_alloc_output_context2(&dest, nullptr, ext == "mp4" ? "mp4" : "matroska", nullptr) < 0
        || !dest || !file.open()) return {};
    constexpr int bufSize = 65536;
    auto* buf = static_cast<unsigned char*>(av_malloc(bufSize));
    if (!buf) return {};
    io = avio_alloc_context(buf, bufSize, 1, static_cast<QFile*>(&file), nullptr, writeBytes, seekBytes);
    if (!io) { av_free(buf); return {}; }
    dest->pb = io;
    dest->flags |= AVFMT_FLAG_CUSTOM_IO;
    std::vector<int> streams(source->nb_streams, -1);
    for (unsigned i = 0; i < source->nb_streams; ++i) {
        const auto* in = source->streams[i];
        if (int(i) != video && in->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) continue;
        auto* out = avformat_new_stream(dest, nullptr);
        if (!out || avcodec_parameters_copy(out->codecpar, in->codecpar) < 0) return {};
        out->codecpar->codec_tag = 0;
        out->time_base = in->time_base;
        out->disposition = in->disposition;
        out->avg_frame_rate = in->avg_frame_rate;
        av_dict_copy(&out->metadata, in->metadata, 0);
        streams[i] = out->index;
    }
    if (avformat_write_header(dest, nullptr) < 0) return {};
    // Do not wait until a large copy has consumed the user's entire reserve.
    const auto folder = QFileInfo(output).absolutePath();
    auto available = [&]() -> qint64 {
        const auto free = QStorageInfo(folder).bytesAvailable();
        if (free < 0) return std::numeric_limits<qint64>::max();
        return quint64(free) > reserve ? free - qint64(reserve) : 0;
    };
    qint64 allowance = 0;
    bool hasVideo = false;
    int reported = 0;
    while (!cancel.stop_requested()) {
        av_packet_unref(packet);
        const int ret = av_read_frame(source, packet);
        if (ret == AVERROR_EOF) break;
        if (ret < 0) return {};
        const int i = packet->stream_index;
        if (i < 0 || size_t(i) >= streams.size() || streams[i] < 0 || packet->pts == AV_NOPTS_VALUE) continue;
        const auto tb = source->streams[i]->time_base;
        const auto time = av_rescale_q(packet->pts, tb, us);
        if (time < anchor) continue;
        if (time >= end) {
            if (i == video && time > end + 500000) break;
            continue;
        }
        if (i == video) {
            if (!hasVideo && !(packet->flags & AV_PKT_FLAG_KEY)) return {};
            hasVideo = true;
            const int percent = int((time - anchor) * 100 / (end - anchor));
            if (progress && percent > reported) progress(reported = percent);
        }
        const auto shift = av_rescale_q(anchor, us, tb);
        packet->pts -= shift;
        if (packet->dts != AV_NOPTS_VALUE) packet->dts -= shift;
        packet->duration = std::min(packet->duration, av_rescale_q(end - time, us, tb));
        packet->stream_index = streams[i];
        packet->pos = -1;
        av_packet_rescale_ts(packet, tb, dest->streams[streams[i]]->time_base);
        if (reserve) {
            if (allowance < packet->size) {
                avio_flush(io);
                const auto budget = available();
                if (budget <= packet->size + qint64(bufSize)) return {false, 0, true};
                allowance = std::min<qint64>(budget - bufSize, 8 * 1024 * 1024);
            }
            allowance -= packet->size;
        }
        if (av_interleaved_write_frame(dest, packet) < 0) return {};
    }
    if (cancel.stop_requested() || !hasVideo || av_write_trailer(dest) < 0) return {};
    avio_flush(io);
    if (io->error < 0 || !file.flush()) return {};
    file.close();
    if (reserve && !available()) return {false, 0, true};
    if (cancel.stop_requested() || !file.rename(output)) return {};
    file.setAutoRemove(false);
    return {true, (anchor - origin) / 1000};
}
}
