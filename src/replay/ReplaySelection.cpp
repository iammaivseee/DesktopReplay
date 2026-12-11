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
    if (snapshot.packets.empty()) return 0.0;
    const auto* last = snapshot.packets.back()->packet;
    return (last->pts + std::max<int64_t>(1, last->duration)
            - snapshot.packets.front()->packet->pts)
        * static_cast<double>(snapshot.streamInfo.timeBaseNum) / snapshot.streamInfo.timeBaseDen;
}

ReplayExportJob selectFrozenReplay(const ReplayExportJob& snapshot, double seconds)
{
    if (!std::isfinite(seconds) || seconds <= 0 || snapshot.packets.empty()) return {};
    ReplayExportJob result = snapshot;
    const auto& video = snapshot.streamInfo;
    const auto* last = snapshot.packets.back()->packet;
    const int64_t endPts = last->pts + std::max<int64_t>(1, last->duration);
    const double cutoff = endPts - std::min(seconds, frozenReplayDuration(snapshot))
        * video.timeBaseDen / video.timeBaseNum;
    size_t start = 0;
    for (size_t i = 0; i < snapshot.packets.size(); ++i) {
        if (snapshot.packets[i]->keyframe && snapshot.packets[i]->packet->pts <= cutoff) start = i;
    }
    result.packets.erase(result.packets.begin(), result.packets.begin() + start);
    result.requestedSeconds = seconds;

    // Shift the audio anchor on the encoded media timeline. Delivery timestamps
    // can vary with encoder latency. Exclude complete AAC packets crossing the
    // frozen video end (up to one AAC frame of silence is preferable to future audio).
    const AVRational audioTime{snapshot.audioInfo.timeBaseNum, snapshot.audioInfo.timeBaseDen};
    const int64_t deltaPts = result.packets.front()->packet->pts
        - snapshot.packets.front()->packet->pts;
    result.audioStartPts += av_rescale_q(deltaPts,
        AVRational{video.timeBaseNum, video.timeBaseDen}, audioTime);
    const int64_t audioEnd = result.audioStartPts + av_rescale_q(
        endPts - result.packets.front()->packet->pts,
        AVRational{video.timeBaseNum, video.timeBaseDen}, audioTime);
    std::erase_if(result.audioPackets, [&](const ReplayPacketPtr& stored) {
        const auto* packet = stored->packet;
        return packet->pts < result.audioStartPts
            || packet->pts + std::max<int64_t>(1, packet->duration) > audioEnd;
    });
    std::erase_if(result.micPackets, [&](const ReplayPacketPtr& stored) {
        const auto* packet = stored->packet;
        return packet->pts < result.audioStartPts
            || packet->pts + std::max<int64_t>(1, packet->duration) > audioEnd;
    });
    return result;
}

} // namespace dr
