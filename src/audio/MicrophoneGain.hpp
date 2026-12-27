#pragma once

#include <algorithm>
#include <cmath>
#include <span>

namespace dr {

inline constexpr int kMaxMicrophoneVolume = 200;

// Apply gain to the processed microphone only, before mixing in desktop audio.
// Return the level actually sent to the mix for the recording meter.
inline float applyMicrophoneVolume(std::span<float> samples, int percent)
{
    const float gain = std::clamp(percent, 0, kMaxMicrophoneVolume) / 100.0f;
    float peak = 0.0f;
    for (float& sample : samples) {
        float value = std::isfinite(sample) ? sample * gain : 0.0f;
        // Keep quiet speech linear. Round off boosted peaks above 90% of
        // full scale instead of cutting them off abruptly at the AAC input.
        if (gain > 1.0f && std::abs(value) > 0.9f) {
            const float excess = std::abs(value) - 0.9f;
            value = std::copysign(1.0f - 0.01f / (0.1f + excess), value);
        }
        sample = value;
        peak = std::max(peak, std::abs(value));
    }
    return std::min(peak, 1.0f);
}

} // namespace dr
