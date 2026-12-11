#include "capture/MonitorId.hpp"

#include <QStringList>

namespace dr {

QString encodeMonitorId(const MonitorKey& key)
{
    // '|' cannot appear in a Windows GDI device name, so it is a safe separator.
    return QStringLiteral("%1|%2|%3|%4")
        .arg(static_cast<qulonglong>(key.luidLow), 8, 16, QLatin1Char('0'))
        .arg(static_cast<qulonglong>(key.luidHigh), 8, 16, QLatin1Char('0'))
        .arg(key.outputIndex)
        .arg(key.deviceName);
}

std::optional<MonitorKey> decodeMonitorId(const QString& id)
{
    const QStringList parts = id.split(QLatin1Char('|'));
    if (parts.size() != 4) {
        return std::nullopt;
    }

    bool lowOk = false;
    bool highOk = false;
    bool indexOk = false;

    MonitorKey key;
    key.luidLow = parts.at(0).toUInt(&lowOk, 16);
    key.luidHigh = parts.at(1).toUInt(&highOk, 16);
    key.outputIndex = parts.at(2).toUInt(&indexOk, 10);
    key.deviceName = parts.at(3);

    if (!lowOk || !highOk || !indexOk || key.deviceName.isEmpty()) {
        return std::nullopt;
    }
    return key;
}

}  // namespace dr
