#pragma once
#include <QList>
#include <QString>
#include "settings/AppSettings.hpp"

namespace dr {
// Strict UI input: seconds separated by commas; sorted and deduplicated.
bool parseReplayPresets(const QString& text, QList<int>* values, QString* error);
int initialReplayDuration(const SelectiveSaveSettings& settings, double availableSeconds);
}
