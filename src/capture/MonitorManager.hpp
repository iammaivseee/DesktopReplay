#pragma once

#include "capture/MonitorId.hpp"

#include <QRect>
#include <QSize>
#include <QString>
#include <QList>

#include <dxgi.h>

namespace dr {

struct MonitorInfo {
    QString id;
    QString deviceName;    // GDI name, for example \\.\DISPLAY1
    QString friendlyName;  // DISPLAY_DEVICE.DeviceString
    QString adapterName;
    QSize resolution;
    int refreshRateHz = 0;
    QRect desktopRect;
    bool primary = false;
    LUID adapterLuid{};
    UINT adapterVendorId = 0;
    UINT outputIndex = 0;

    bool operator==(const MonitorInfo&) const = default;
};

class MonitorManager {
public:
    // Enumerates outputs attached to the desktop across all DXGI adapters.
    static QList<MonitorInfo> enumerate();

    // Returns the monitor Windows treats as primary, or the first available
    // monitor when the primary cannot be identified.
    static MonitorInfo primary(const QList<MonitorInfo>& monitors);

    // Resolves a persisted monitor id. An empty id selects the primary monitor.
    static bool resolve(const QString& id, const QList<MonitorInfo>& monitors, MonitorInfo* result);
};

}  // namespace dr
