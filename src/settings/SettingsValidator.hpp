#pragma once

#include "settings/AppSettings.hpp"

#include <QStringList>

namespace dr {

// Enforces ranges and cross-field constraints. Values that cannot be represented
// are clamped and reported so the caller can surface them to the user.
class SettingsValidator {
public:
    struct Result {
        AppSettings settings;
        QStringList warnings;
        bool changed = false;
    };

    static Result validate(const AppSettings& input);

    // Memory estimate in MiB for a given video+audio bitrate and buffer duration.
    // Implements the approximation documented in the specification (section 8.4).
    static double estimateBufferMemoryMiB(int durationSeconds, int videoBitrateMbps, int audioBitrateKbps);
};

}  // namespace dr
