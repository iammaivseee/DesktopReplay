#include "settings/ReplayPresets.hpp"
#include <QRegularExpression>
#include <algorithm>

namespace dr {
int initialReplayDuration(const SelectiveSaveSettings& settings, double availableSeconds)
{
    const int remembered = settings.lastDurationSeconds;
    if (settings.rememberLastDuration && remembered >= 1 && remembered <= 1800
        && (settings.customDurationEnabled || settings.presetsSeconds.contains(remembered)))
        return remembered;
    int selected = settings.presetsSeconds.isEmpty() ? 60 : settings.presetsSeconds.first();
    for (const int seconds : settings.presetsSeconds)
        if (seconds <= availableSeconds) selected = seconds;
    return selected;
}

bool parseReplayPresets(const QString& text, QList<int>* values, QString* error)
{
    QList<int> parsed;
    const auto parts = text.split(',', Qt::KeepEmptyParts);
    if (parts.size() > 12) {
        if (error) *error = QStringLiteral("Use at most 12 presets.");
        return false;
    }
    for (const auto& part : parts) {
        bool ok = false;
        const QString token = part.trimmed();
        const int seconds = token.toInt(&ok);
        if (!ok || !QRegularExpression(QStringLiteral("^[0-9]+$")).match(token).hasMatch()
            || seconds < 1 || seconds > 1800) {
            if (error) *error = QStringLiteral("Enter whole seconds from 1 to 1800, separated by commas.");
            return false;
        }
        if (!parsed.contains(seconds)) parsed.append(seconds);
    }
    std::sort(parsed.begin(), parsed.end());
    if (values) *values = parsed;
    if (error) error->clear();
    return true;
}
}
