#include "settings/SettingsValidator.hpp"
#include "audio/MicrophoneGain.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace dr {
namespace {

constexpr int kMinBufferMemoryMiB = 128;
constexpr int kMaxBufferMemoryMiB = 32768;
constexpr int kMinBufferSeconds = 5;
constexpr int kMaxBufferSeconds = 1800;
constexpr int kMinCaptureDimension = 160;
constexpr int kMaxCaptureDimension = 7680;

template <typename T>
bool clampValue(T& value, T low, T high, const char* name, QStringList& warnings)
{
    if (value < low) {
        warnings.append(QStringLiteral("%1 adjusted from %2 to the minimum %3")
                            .arg(QString::fromLatin1(name))
                            .arg(value)
                            .arg(low));
        value = low;
        return true;
    }
    if (value > high) {
        warnings.append(QStringLiteral("%1 adjusted from %2 to the maximum %3")
                            .arg(QString::fromLatin1(name))
                            .arg(value)
                            .arg(high));
        value = high;
        return true;
    }
    return false;
}

bool snapFps(int& fps, QStringList& warnings)
{
    static constexpr int supported[] = {30, 60};
    if (std::find(std::begin(supported), std::end(supported), fps) == std::end(supported)) {
        const int original = fps;
        fps = (fps <= 45) ? 30 : 60;
        warnings.append(QStringLiteral("Unsupported frame rate %1 replaced with %2").arg(original).arg(fps));
        return true;
    }
    return false;
}

bool normalizePresets(QList<int>& presets, QStringList& warnings)
{
    QList<int> normalized;
    for (int value : presets) {
        value = std::clamp(value, 1, kMaxBufferSeconds);
        if (!normalized.contains(value)) {
            normalized.append(value);
        }
    }
    if (normalized.isEmpty()) {
        normalized = AppSettings{}.selectiveSave.presetsSeconds;
    }
    std::sort(normalized.begin(), normalized.end());
    if (normalized != presets) {
        presets = normalized;
        warnings.append(QStringLiteral("Replay save presets were normalized"));
        return true;
    }
    return false;
}

}  // namespace

SettingsValidator::Result SettingsValidator::validate(const AppSettings& input)
{
    Result result{input, {}, false};
    AppSettings& s = result.settings;

    auto note = [&result](bool changed) { result.changed = result.changed || changed; };

    note(clampValue(s.replayBuffer.maxDurationSeconds, kMinBufferSeconds, kMaxBufferSeconds,
                    "replayBuffer.maxDurationSeconds", result.warnings));
    note(clampValue(s.replayBuffer.memoryLimitMiB, kMinBufferMemoryMiB, kMaxBufferMemoryMiB,
                    "replayBuffer.memoryLimitMiB", result.warnings));
    note(clampValue(s.replayBuffer.gopSeconds, 1, 10, "replayBuffer.gopSeconds", result.warnings));

    note(clampValue(s.instantSave.durationSeconds, 1, kMaxBufferSeconds, "instantSave.durationSeconds",
                    result.warnings));
    note(normalizePresets(s.selectiveSave.presetsSeconds, result.warnings));
    note(clampValue(s.selectiveSave.menuTimeoutSeconds, 5, 120, "selectiveSave.menuTimeoutSeconds",
                    result.warnings));
    note(clampValue(s.selectiveSave.lastDurationSeconds, 1, kMaxBufferSeconds,
                    "selectiveSave.lastDurationSeconds", result.warnings));

    note(clampValue(s.video.width, kMinCaptureDimension, kMaxCaptureDimension, "video.width", result.warnings));
    note(clampValue(s.video.height, kMinCaptureDimension, kMaxCaptureDimension, "video.height", result.warnings));
    note(snapFps(s.video.fps, result.warnings));
    note(clampValue(s.video.bitrateMbps, 1, 200, "video.bitrateMbps", result.warnings));

    if (s.video.maxBitrateMbps != 0) {
        note(clampValue(s.video.maxBitrateMbps, s.video.bitrateMbps, 400, "video.maxBitrateMbps",
                        result.warnings));
    }
    note(clampValue(s.video.quality, 1, 51, "video.quality", result.warnings));
    note(clampValue(s.video.keyframeIntervalSeconds, 1, 10, "video.keyframeIntervalSeconds", result.warnings));

    note(clampValue(s.audio.systemVolume, 0, 100, "audio.systemVolume", result.warnings));
    note(clampValue(s.audio.microphoneVolume, 0, kMaxMicrophoneVolume, "audio.microphoneVolume", result.warnings));
    note(clampValue(s.audio.sampleRate, 8000, 192000, "audio.sampleRate", result.warnings));
    note(clampValue(s.audio.channels, 1, 2, "audio.channels", result.warnings));
    note(clampValue(s.audio.bitrateKbps, 64, 512, "audio.bitrateKbps", result.warnings));

    note(clampValue(s.storage.minFreeSpaceMiB, 0, 1024 * 1024, "storage.minFreeSpaceMiB", result.warnings));

    note(clampValue(s.notifications.durationMs, 1000, 10000, "notifications.durationMs", result.warnings));
    note(clampValue(s.notifications.soundVolume, 0, 100, "notifications.soundVolume", result.warnings));

    if (s.hotkeys.instantSave.compare(s.hotkeys.selectiveSave, Qt::CaseInsensitive) == 0) {
        s.hotkeys.selectiveSave = AppSettings{}.hotkeys.selectiveSave;
        if (s.hotkeys.instantSave.compare(s.hotkeys.selectiveSave, Qt::CaseInsensitive) == 0) {
            s.hotkeys.instantSave = AppSettings{}.hotkeys.instantSave;
        }
        result.warnings.append(QStringLiteral("Duplicate global hotkeys were reset to defaults"));
        result.changed = true;
    }

    const double estimate = estimateBufferMemoryMiB(s.replayBuffer.maxDurationSeconds, s.video.bitrateMbps,
                                                    s.audio.bitrateKbps);
    if (estimate > static_cast<double>(s.replayBuffer.memoryLimitMiB)) {
        result.warnings.append(QStringLiteral("Requested buffer needs %1 MiB but the memory limit is %2 MiB; "
                                              "the effective buffer duration will be reduced")
                                   .arg(std::llround(estimate))
                                   .arg(s.replayBuffer.memoryLimitMiB));
    }

    return result;
}

double SettingsValidator::estimateBufferMemoryMiB(int durationSeconds, int videoBitrateMbps, int audioBitrateKbps)
{
    const double totalMbps = static_cast<double>(videoBitrateMbps) + static_cast<double>(audioBitrateKbps) / 1000.0;
    return totalMbps * static_cast<double>(durationSeconds) / 8.0;
}

}  // namespace dr
