#include "replay/ReplaySelection.hpp"

extern "C" {
#include <libavcodec/packet.h>
#include <libavutil/mathematics.h>
}

#include <algorithm>
#include <cmath>

namespace dr {

double frozenReplayDuration(const ReplayExportJob& snapshot)
{
    if (snapshot.packets.empty() || snapshot.streamInfo.timeBaseNum <= 0
        || snapshot.streamInfo.timeBaseDen <= 0) return 0.0;
    const auto* last = snapshot.packets.back()->packet;
    return (last->pts + std::max<int64_t>(1, last->duration)
            - snapshot.packets.front()->packet->pts)
        * static_cast<double>(snapshot.streamInfo.timeBaseNum) / snapshot.streamInfo.timeBaseDen;
}

ReplayExportJob selectFrozenReplay(const ReplayExportJob& snapshot, double seconds,
                                   ReplayAudioChoice audio)
{
    if (!std::isfinite(seconds) || seconds <= 0 || snapshot.packets.empty()) return {};
    // Copy only the selected tail. A long frozen buffer can contain hundreds
    // of thousands of references across the three packet lists.
    ReplayExportJob result;
    result.id = snapshot.id;
    result.streamInfo = snapshot.streamInfo;
    result.audioInfo = snapshot.audioInfo;
    result.audioStartPts = snapshot.audioStartPts;
    result.outputDirectory = snapshot.outputDirectory;
    result.reservedBytes = snapshot.reservedBytes;
    result.fileNameBase = snapshot.fileNameBase;
    result.extension = snapshot.extension;
    result.formatName = snapshot.formatName;
    const auto& video = snapshot.streamInfo;
    if (video.timeBaseNum <= 0 || video.timeBaseDen <= 0) return {};
    const auto* last = snapshot.packets.back()->packet;
    const int64_t endPts = last->pts + std::max<int64_t>(1, last->duration);
    const double cutoff = endPts - std::min(seconds, frozenReplayDuration(snapshot))
        * video.timeBaseDen / video.timeBaseNum;
    const auto start = std::find_if(snapshot.packets.rbegin(), snapshot.packets.rend(),
        [cutoff](const auto& p) { return p->keyframe && p->packet->pts <= cutoff; });
    const auto first = start == snapshot.packets.rend() ? snapshot.packets.begin() : std::prev(start.base());
    result.packets.assign(first, snapshot.packets.end());
    result.requestedSeconds = seconds;

    // Shift the audio anchor on the encoded media timeline. Delivery timestamps
    // can vary with encoder latency. Exclude complete AAC packets crossing the
    // frozen video end (up to one AAC frame of silence is preferable to future audio).
    const AVRational audioTime{snapshot.audioInfo.timeBaseNum, snapshot.audioInfo.timeBaseDen};
    const int64_t deltaPts = result.packets.front()->packet->pts
        - snapshot.packets.front()->packet->pts;
    const auto offset = av_rescale_q_rnd(deltaPts, AVRational{video.timeBaseNum, video.timeBaseDen}, AVRational{1,1000}, AV_ROUND_UP);
    for (const int ms : snapshot.markers) if (ms >= offset) result.markers.push_back(int(ms - offset));
    result.audioStartPts += av_rescale_q(deltaPts,
        AVRational{video.timeBaseNum, video.timeBaseDen}, audioTime);
    const int64_t audioEnd = result.audioStartPts + av_rescale_q(
        endPts - result.packets.front()->packet->pts,
        AVRational{video.timeBaseNum, video.timeBaseDen}, audioTime);
    const auto selectAudio = [&](const auto& source, auto& destination) {
        const auto begin = std::lower_bound(source.begin(), source.end(), result.audioStartPts,
            [](const auto& stored, int64_t pts) { return stored->packet->pts < pts; });
        for (auto it = begin; it != source.end() && (*it)->packet->pts < audioEnd; ++it) {
            const auto* packet = (*it)->packet;
            if (packet->pts + std::max<int64_t>(1, packet->duration) <= audioEnd)
                destination.push_back(*it);
        }
    };
    if (audio != ReplayAudioChoice::Silent) {
        if (audio == ReplayAudioChoice::Both || !snapshot.audioInfo.microphoneOnly)
            selectAudio(snapshot.audioPackets, result.audioPackets);
        selectAudio(snapshot.chatPackets, result.chatPackets);
        if (audio == ReplayAudioChoice::Both) selectAudio(snapshot.micPackets, result.micPackets);
    }
    return result;
}

} // namespace dr
