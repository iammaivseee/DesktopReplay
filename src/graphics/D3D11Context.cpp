#include "graphics/D3D11Context.hpp"

#include "diagnostics/Win32Error.hpp"

#include <QDebug>

#include <algorithm>
#include <array>

using Microsoft::WRL::ComPtr;

namespace dr {
namespace {

bool luidMatches(const LUID& left, const LUID& right)
{
    return left.LowPart == right.LowPart && left.HighPart == right.HighPart;
}

}  // namespace

D3D11Context::~D3D11Context() = default;

std::unique_ptr<D3D11Context> D3D11Context::create(const MonitorInfo& monitor, QString* error)
{
    if (error != nullptr) {
        error->clear();
    }

    auto fail = [error](const QString& message) -> std::unique_ptr<D3D11Context> {
        if (error != nullptr) {
            *error = message;
        }
        return nullptr;
    };

    ComPtr<IDXGIFactory1> factory;
    HRESULT result = ::CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    if (FAILED(result)) {
        return fail(QStringLiteral("CreateDXGIFactory1 failed: %1").arg(win32ErrorText(result)));
    }

    ComPtr<IDXGIAdapter1> selectedAdapter;
    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(index, &adapter) == DXGI_ERROR_NOT_FOUND) {
            break;
        }

        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc))) {
            continue;
        }
        if (luidMatches(desc.AdapterLuid, monitor.adapterLuid)) {
            selectedAdapter = adapter;
            break;
        }
    }

    if (!selectedAdapter) {
        return fail(QStringLiteral("The adapter for monitor %1 is no longer available").arg(monitor.deviceName));
    }

    ComPtr<IDXGIOutput> selectedOutput;
    result = selectedAdapter->EnumOutputs(monitor.outputIndex, &selectedOutput);
    if (FAILED(result) || !selectedOutput) {
        return fail(QStringLiteral("Cannot open DXGI output %1: %2")
                        .arg(monitor.outputIndex)
                        .arg(win32ErrorText(result)));
    }

    DXGI_OUTPUT_DESC outputDesc{};
    result = selectedOutput->GetDesc(&outputDesc);
    if (FAILED(result) || outputDesc.AttachedToDesktop == FALSE) {
        return fail(QStringLiteral("Monitor %1 is not attached to the desktop").arg(monitor.deviceName));
    }

    auto context = std::unique_ptr<D3D11Context>(new D3D11Context());
    context->m_monitor = monitor;
    context->m_adapter = selectedAdapter;
    context->m_output = selectedOutput;
    context->m_size = QSize(outputDesc.DesktopCoordinates.right - outputDesc.DesktopCoordinates.left,
                            outputDesc.DesktopCoordinates.bottom - outputDesc.DesktopCoordinates.top);
    context->m_format = DXGI_FORMAT_B8G8R8A8_UNORM;

    constexpr std::array featureLevels{
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,
    };

    D3D_FEATURE_LEVEL achievedLevel = D3D_FEATURE_LEVEL_11_0;
    result = ::D3D11CreateDevice(selectedAdapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                 D3D11_CREATE_DEVICE_BGRA_SUPPORT, featureLevels.data(),
                                 static_cast<UINT>(featureLevels.size()), D3D11_SDK_VERSION,
                                 &context->m_device, &achievedLevel, &context->m_context);

    if (result == E_INVALIDARG) {
        // D3D_FEATURE_LEVEL_11_1 is rejected on systems without the 11.1 runtime.
        constexpr std::array fallbackLevels{
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0,
        };
        result = ::D3D11CreateDevice(selectedAdapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                     D3D11_CREATE_DEVICE_BGRA_SUPPORT, fallbackLevels.data(),
                                     static_cast<UINT>(fallbackLevels.size()), D3D11_SDK_VERSION,
                                     &context->m_device, &achievedLevel, &context->m_context);
    }

    if (FAILED(result) || !context->m_device) {
        return fail(QStringLiteral("D3D11CreateDevice failed: %1").arg(win32ErrorText(result)));
    }

    qInfo("D3D11 device created on %s (feature level 0x%x, %dx%d)",
          qPrintable(monitor.adapterName), static_cast<unsigned>(achievedLevel), context->m_size.width(),
          context->m_size.height());

    return context;
}

}  // namespace dr
