#pragma once

#include <QString>

#include <optional>

namespace dr {

// Stable, human-readable identifier for a monitor. It is persisted in settings,
// so the format must remain parseable across releases.
struct MonitorKey {
    quint32 luidLow = 0;
    quint32 luidHigh = 0;
    quint32 outputIndex = 0;
    QString deviceName;

    bool operator==(const MonitorKey&) const = default;
};

QString encodeMonitorId(const MonitorKey& key);
std::optional<MonitorKey> decodeMonitorId(const QString& id);

}  // namespace dr
