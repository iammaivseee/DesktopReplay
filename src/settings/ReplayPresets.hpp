#pragma once
#include <QList>
#include <QString>
#include "settings/AppSettings.hpp"

namespace dr {
inline constexpr int kMaxReplayPresets = 10;
enum class PresetResult { Ok, OutOfRange, Duplicate, Full, Missing, LastRequired };
// Zero identifies the empty side of an insertion or deletion.
PresetResult changeReplayPreset(SelectiveSaveSettings& settings, int oldSeconds, int newSeconds);
int initialReplayDuration(const SelectiveSaveSettings& settings, double availableSeconds);
}
