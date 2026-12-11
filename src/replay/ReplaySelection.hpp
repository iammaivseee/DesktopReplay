#pragma once

#include "replay/ReplayExporter.hpp"

namespace dr {

// Selects a GOP-aligned tail from an already frozen range, never from the live
// ring. Packet payloads stay shared; codec metadata is owned by the snapshot.
ReplayExportJob selectFrozenReplay(const ReplayExportJob& snapshot, double seconds);
double frozenReplayDuration(const ReplayExportJob& snapshot);

} // namespace dr
