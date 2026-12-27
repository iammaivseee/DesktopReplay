#pragma once

#include "replay/ReplayExporter.hpp"

namespace dr {

// Selects a GOP-aligned tail from an already frozen range, never from the live
// ring. Packet payloads stay shared; codec metadata is owned by the snapshot.
enum class ReplayAudioChoice { Both, Primary, SystemOnly, Silent };
ReplayExportJob selectFrozenReplay(const ReplayExportJob& snapshot, double seconds,
                                   ReplayAudioChoice audio = ReplayAudioChoice::Both);
double frozenReplayDuration(const ReplayExportJob& snapshot);

} // namespace dr
