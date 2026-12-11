#include <gtest/gtest.h>

#include "capture/MonitorId.hpp"
#include "capture/MonitorManager.hpp"

using namespace dr;

namespace {

MonitorInfo makeMonitor(const QString& deviceName, quint32 luidLow, UINT outputIndex, bool primary)
{
    MonitorInfo info;
    info.deviceName = deviceName;
    info.outputIndex = outputIndex;
    info.primary = primary;
    info.adapterLuid.LowPart = luidLow;
    info.adapterLuid.HighPart = 0;
    info.id = encodeMonitorId(MonitorKey{
        static_cast<quint32>(info.adapterLuid.LowPart),
        static_cast<quint32>(info.adapterLuid.HighPart),
        info.outputIndex,
        info.deviceName,
    });
    return info;
}

}  // namespace

TEST(MonitorId, RoundTripsAllFields)
{
    const MonitorKey key{0x0000ABCD, 0x00000001, 2, QStringLiteral("\\\\.\\DISPLAY2")};
    const QString id = encodeMonitorId(key);

    const std::optional<MonitorKey> decoded = decodeMonitorId(id);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->luidLow, key.luidLow);
    EXPECT_EQ(decoded->luidHigh, key.luidHigh);
    EXPECT_EQ(decoded->outputIndex, key.outputIndex);
    EXPECT_EQ(decoded->deviceName, key.deviceName);
    EXPECT_EQ(encodeMonitorId(*decoded), id);
}

TEST(MonitorId, PreservesDeviceNameContainingSpaces)
{
    const MonitorKey key{1, 2, 0, QStringLiteral("\\\\.\\DISPLAY1")};
    const std::optional<MonitorKey> decoded = decodeMonitorId(encodeMonitorId(key));
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->deviceName, key.deviceName);
}

TEST(MonitorId, RejectsMalformedIds)
{
    EXPECT_FALSE(decodeMonitorId(QString()).has_value());
    EXPECT_FALSE(decodeMonitorId(QStringLiteral("not-an-id")).has_value());
    EXPECT_FALSE(decodeMonitorId(QStringLiteral("00000001|00000000|1")).has_value());
    EXPECT_FALSE(decodeMonitorId(QStringLiteral("zzzzzzzz|00000000|1|\\\\.\\DISPLAY1")).has_value());
    EXPECT_FALSE(decodeMonitorId(QStringLiteral("00000001|00000000|1|")).has_value());
}

TEST(MonitorManagerResolve, EmptyIdSelectsPrimary)
{
    const QList<MonitorInfo> monitors{
        makeMonitor(QStringLiteral("\\\\.\\DISPLAY2"), 2, 0, false),
        makeMonitor(QStringLiteral("\\\\.\\DISPLAY1"), 1, 0, true),
    };

    MonitorInfo resolved;
    ASSERT_TRUE(MonitorManager::resolve(QString(), monitors, &resolved));
    EXPECT_EQ(resolved.deviceName, QStringLiteral("\\\\.\\DISPLAY1"));
}

TEST(MonitorManagerResolve, ExactIdWins)
{
    const QList<MonitorInfo> monitors{
        makeMonitor(QStringLiteral("\\\\.\\DISPLAY1"), 1, 0, true),
        makeMonitor(QStringLiteral("\\\\.\\DISPLAY2"), 2, 1, false),
    };

    MonitorInfo resolved;
    ASSERT_TRUE(MonitorManager::resolve(monitors.at(1).id, monitors, &resolved));
    EXPECT_EQ(resolved.deviceName, QStringLiteral("\\\\.\\DISPLAY2"));
    EXPECT_EQ(resolved.outputIndex, 1u);
}

TEST(MonitorManagerResolve, FallsBackToDeviceNameWhenAdapterChanges)
{
    const MonitorInfo original = makeMonitor(QStringLiteral("\\\\.\\DISPLAY2"), 2, 1, false);
    // Same output after a driver update: the LUID changed but the GDI name did not.
    const QList<MonitorInfo> monitors{makeMonitor(QStringLiteral("\\\\.\\DISPLAY2"), 99, 1, true)};

    MonitorInfo resolved;
    ASSERT_TRUE(MonitorManager::resolve(original.id, monitors, &resolved));
    EXPECT_EQ(resolved.deviceName, QStringLiteral("\\\\.\\DISPLAY2"));
    EXPECT_EQ(resolved.adapterLuid.LowPart, 99u);
}

TEST(MonitorManagerResolve, FailsForUnknownMonitor)
{
    const QList<MonitorInfo> monitors{makeMonitor(QStringLiteral("\\\\.\\DISPLAY1"), 1, 0, true)};
    const MonitorInfo other = makeMonitor(QStringLiteral("\\\\.\\DISPLAY3"), 3, 0, false);

    MonitorInfo resolved;
    EXPECT_FALSE(MonitorManager::resolve(other.id, monitors, &resolved));
    EXPECT_FALSE(MonitorManager::resolve(QStringLiteral("garbage"), monitors, &resolved));
    EXPECT_FALSE(MonitorManager::resolve(QString(), QList<MonitorInfo>{}, &resolved));
}
