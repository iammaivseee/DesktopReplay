#include "settings/ReplayPresets.hpp"

namespace dr {
int initialReplayDuration(const SelectiveSaveSettings& settings, double availableSeconds)
{
    const int remembered = settings.lastDurationSeconds;
    if (settings.rememberLastDuration && remembered >= 1 && remembered <= 1800
        && (settings.customDurationEnabled || settings.presetsSeconds.contains(remembered)))
        return remembered;
    int selected = settings.presetsSeconds.isEmpty() ? 60 : settings.presetsSeconds.first();
    for (const int seconds : settings.presetsSeconds)
        if (seconds <= availableSeconds && (selected > availableSeconds || seconds > selected)) selected = seconds;
    if (selected > availableSeconds)
        for (const int seconds : settings.presetsSeconds) selected = qMin(selected, seconds);
    return selected;
}

PresetResult changeReplayPreset(SelectiveSaveSettings& settings, int oldSeconds, int newSeconds)
{
    auto& list = settings.presetsSeconds;
    const auto index = list.indexOf(oldSeconds);
    if (newSeconds < 0 || newSeconds > 1800 || (!oldSeconds && !newSeconds))
        return PresetResult::OutOfRange;
    if (oldSeconds && index < 0) return PresetResult::Missing;
    if (newSeconds != oldSeconds && list.contains(newSeconds)) return PresetResult::Duplicate;
    if (!oldSeconds) {
        if (list.size() >= kMaxReplayPresets) return PresetResult::Full;
        list.append(newSeconds);
    } else {
        if (newSeconds) list[index] = newSeconds;
        else {
            if (list.size() == 1 && !settings.customDurationEnabled && !settings.saveEntireBufferEnabled)
                return PresetResult::LastRequired;
            list.removeAt(index);
        }
        if (settings.lastDurationSeconds == oldSeconds && !list.isEmpty())
            settings.lastDurationSeconds = list[qMin(index, list.size() - 1)];
    }
    return PresetResult::Ok;
}
} // namespace dr
