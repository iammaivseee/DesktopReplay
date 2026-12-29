#pragma once

#include "encode/AudioEncoder.hpp"
#include "encode/VideoEncoder.hpp"
#include "replay/ReplayBuffer.hpp"

#include <QString>

#include <cstdint>
#include <vector>

namespace dr {

// Remuxes buffered packets into a container without re-encoding. The video
// range must start with a keyframe (ReplayBuffer::snapshotLastSeconds
// guarantees this). Timestamps are normalised so the clip starts at zero.
// formatName is an FFmpeg muxer name, for example "mp4" or "matroska".
bool exportSnapshot(const std::vector<ReplayPacketPtr>& videoPackets,
                    const VideoStreamInfo& videoInfo,
                    const std::vector<ReplayPacketPtr>& audioPackets,
                    const AudioStreamInfo& audioInfo, int64_t audioStartPts,
                    const QString& outputPath, const QString& formatName, QString* error,
                    const std::vector<ReplayPacketPtr>& micPackets = {},
                    const std::vector<ReplayPacketPtr>& chatPackets = {}, const std::vector<int>& markers = {});

// Video-only convenience overload.
bool exportSnapshot(const std::vector<ReplayPacketPtr>& videoPackets,
                    const VideoStreamInfo& videoInfo, const QString& outputPath,
                    const QString& formatName, QString* error);

// Used by probes and tests.
bool exportSnapshotToMp4(const std::vector<ReplayPacketPtr>& videoPackets,
                         const VideoStreamInfo& videoInfo, const QString& outputPath,
                         QString* error);

}  // namespace dr
