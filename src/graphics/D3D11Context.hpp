#pragma once

#include "capture/MonitorManager.hpp"

#include <QSize>

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <memory>

namespace dr {

// Owns the Direct3D 11 device, immediate context and DXGI output used for
// Desktop Duplication. A context is bound to one monitor and its adapter.
class D3D11Context {
public:
    static std::unique_ptr<D3D11Context> create(const MonitorInfo& monitor, QString* error);

    ~D3D11Context();

    D3D11Context(const D3D11Context&) = delete;
    D3D11Context& operator=(const D3D11Context&) = delete;

    ID3D11Device* device() const { return m_device.Get(); }
    ID3D11DeviceContext* context() const { return m_context.Get(); }
    IDXGIOutput* output() const { return m_output.Get(); }
    IDXGIAdapter1* adapter() const { return m_adapter.Get(); }

    QSize size() const { return m_size; }
    DXGI_FORMAT format() const { return m_format; }
    const MonitorInfo& monitor() const { return m_monitor; }

private:
    D3D11Context() = default;

    MonitorInfo m_monitor;
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_context;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> m_adapter;
    Microsoft::WRL::ComPtr<IDXGIOutput> m_output;
    QSize m_size;
    DXGI_FORMAT m_format = DXGI_FORMAT_B8G8R8A8_UNORM;
};

}  // namespace dr
