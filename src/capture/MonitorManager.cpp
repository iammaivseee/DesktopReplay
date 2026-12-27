#include "capture/MonitorManager.hpp"

#include "diagnostics/Win32Error.hpp"

#include <QDebug>

#include <wrl/client.h>

#include <algorithm>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace dr {
namespace {

QString friendlyNameFor(const QString& gdiDeviceName)
{
    UINT32 pathCount = 0;
    UINT32 modeCount = 0;
    if (::GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) == ERROR_SUCCESS) {
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        if (::QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(),
                                 &modeCount, modes.data(), nullptr) == ERROR_SUCCESS) {
            for (UINT32 i = 0; i < pathCount; ++i) {
                DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
                source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
                source.header.size = sizeof(source);
                source.header.adapterId = paths[i].sourceInfo.adapterId;
                source.header.id = paths[i].sourceInfo.id;
                if (::DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS
                    || QString::fromWCharArray(source.viewGdiDeviceName).compare(gdiDeviceName, Qt::CaseInsensitive) != 0)
                    continue;
                DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
                target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
                target.header.size = sizeof(target);
                target.header.adapterId = paths[i].targetInfo.adapterId;
                target.header.id = paths[i].targetInfo.id;
                if (::DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS) {
                    const QString name = QString::fromWCharArray(target.monitorFriendlyDeviceName).trimmed();
                    if (!name.isEmpty()) return name;
                }
            }
        }
    }

    DISPLAY_DEVICEW device{};
    device.cb = sizeof(device);

    const std::wstring wideName = gdiDeviceName.toStdWString();
    if (::EnumDisplayDevicesW(wideName.c_str(), 0, &device, 0) != FALSE) {
        const QString name = QString::fromWCharArray(device.DeviceString).trimmed();
        if (!name.isEmpty()) {
            return name;
        }
    }
    return gdiDeviceName;
}

}  // namespace

QList<MonitorInfo> MonitorManager::enumerate()
{
    QList<MonitorInfo> monitors;

    ComPtr<IDXGIFactory1> factory;
    const HRESULT factoryResult = ::CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    if (FAILED(factoryResult)) {
        qWarning("CreateDXGIFactory1 failed: %s", qPrintable(win32ErrorText(factoryResult)));
        return monitors;
    }

    const HMONITOR primaryHandle = ::MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);

    for (UINT adapterIndex = 0;; ++adapterIndex) {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(adapterIndex, &adapter) == DXGI_ERROR_NOT_FOUND) {
            break;
        }

        DXGI_ADAPTER_DESC1 adapterDesc{};
        if (FAILED(adapter->GetDesc1(&adapterDesc))) {
            continue;
        }

        for (UINT outputIndex = 0;; ++outputIndex) {
            ComPtr<IDXGIOutput> output;
            if (adapter->EnumOutputs(outputIndex, &output) == DXGI_ERROR_NOT_FOUND) {
                break;
            }

            DXGI_OUTPUT_DESC outputDesc{};
            if (FAILED(output->GetDesc(&outputDesc)) || outputDesc.AttachedToDesktop == FALSE) {
                continue;
            }

            MonitorInfo info;
            info.deviceName = QString::fromWCharArray(outputDesc.DeviceName);
            info.friendlyName = friendlyNameFor(info.deviceName);
            info.adapterName = QString::fromWCharArray(adapterDesc.Description);
            info.desktopRect = QRect(outputDesc.DesktopCoordinates.left, outputDesc.DesktopCoordinates.top,
                                     outputDesc.DesktopCoordinates.right - outputDesc.DesktopCoordinates.left,
                                     outputDesc.DesktopCoordinates.bottom - outputDesc.DesktopCoordinates.top);
            info.resolution = info.desktopRect.size();
            info.primary = outputDesc.Monitor == primaryHandle;
            info.adapterLuid = adapterDesc.AdapterLuid;
            info.adapterVendorId = adapterDesc.VendorId;
            info.outputIndex = outputIndex;

            DEVMODEW mode{};
            mode.dmSize = sizeof(mode);
            if (::EnumDisplaySettingsW(info.deviceName.toStdWString().c_str(), ENUM_CURRENT_SETTINGS, &mode) != FALSE) {
                info.refreshRateHz = static_cast<int>(mode.dmDisplayFrequency);
            }

            info.id = encodeMonitorId(MonitorKey{
                static_cast<quint32>(info.adapterLuid.LowPart),
                static_cast<quint32>(info.adapterLuid.HighPart),
                info.outputIndex,
                info.deviceName,
            });

            monitors.append(info);
        }
    }

    std::stable_sort(monitors.begin(), monitors.end(),
                     [](const MonitorInfo& left, const MonitorInfo& right) { return left.primary && !right.primary; });

    return monitors;
}

MonitorInfo MonitorManager::primary(const QList<MonitorInfo>& monitors)
{
    for (const MonitorInfo& monitor : monitors) {
        if (monitor.primary) {
            return monitor;
        }
    }
    return monitors.isEmpty() ? MonitorInfo{} : monitors.first();
}

bool MonitorManager::resolve(const QString& id, const QList<MonitorInfo>& monitors, MonitorInfo* result)
{
    if (result == nullptr || monitors.isEmpty()) {
        return false;
    }

    if (id.isEmpty()) {
        *result = primary(monitors);
        return true;
    }

    const std::optional<MonitorKey> key = decodeMonitorId(id);
    if (!key.has_value()) {
        return false;
    }

    for (const MonitorInfo& monitor : monitors) {
        if (monitor.deviceName == key->deviceName && monitor.outputIndex == key->outputIndex
            && static_cast<quint32>(monitor.adapterLuid.LowPart) == key->luidLow
            && static_cast<quint32>(monitor.adapterLuid.HighPart) == key->luidHigh) {
            *result = monitor;
            return true;
        }
    }

    // Device names are more stable than adapter LUIDs across driver updates, so
    // fall back to a device-name match instead of failing outright.
    for (const MonitorInfo& monitor : monitors) {
        if (monitor.deviceName == key->deviceName) {
            *result = monitor;
            return true;
        }
    }

    return false;
}

}  // namespace dr
