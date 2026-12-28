#include "graphics/ScRgbConverter.hpp"
#include "ScRgbVertex.h"
#include "ScRgbPixel.h"

namespace dr {

HRESULT ScRgbConverter::initialize(ID3D11Device* device, UINT width, UINT height)
{
    *this = {};
    HRESULT hr = device->CreateDeferredContext(0, &m_commands);
    if (SUCCEEDED(hr)) hr = device->CreateVertexShader(ScRgbVertex, sizeof(ScRgbVertex), nullptr, &m_vertex);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(ScRgbPixel, sizeof(ScRgbPixel), nullptr, &m_pixel);
    D3D11_TEXTURE2D_DESC target{};
    target.Width = width;
    target.Height = height;
    target.MipLevels = target.ArraySize = target.SampleDesc.Count = 1;
    target.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    target.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(hr)) hr = device->CreateTexture2D(&target, nullptr, &m_output);
    if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(m_output.Get(), nullptr, &m_target);
    if (FAILED(hr)) { *this = {}; return hr; }
    m_device = device;
    m_width = width;
    m_height = height;
    return S_OK;
}

HRESULT ScRgbConverter::convert(ID3D11Device* device, ID3D11DeviceContext* context,
                                ID3D11Texture2D* source, const D3D11_TEXTURE2D_DESC& desc)
{
    if (desc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || desc.SampleDesc.Count != 1
        || desc.ArraySize != 1 || desc.MipLevels != 1) return E_INVALIDARG;
    if (m_device.Get() != device || m_width != desc.Width || m_height != desc.Height) {
        const HRESULT hr = initialize(device, desc.Width, desc.Height);
        if (FAILED(hr)) return hr;
    }

    // Borrowed DXGI views cannot survive ReleaseFrame. Only cache our own copy.
    Ptr<ID3D11ShaderResourceView> input;
    if (desc.BindFlags & D3D11_BIND_SHADER_RESOURCE)
        device->CreateShaderResourceView(source, nullptr, &input);
    if (!input) {
        if (!m_copyView) {
            auto copy = desc;
            copy.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            copy.CPUAccessFlags = copy.MiscFlags = 0;
            copy.Usage = D3D11_USAGE_DEFAULT;
            HRESULT hr = device->CreateTexture2D(&copy, nullptr, &m_inputCopy);
            if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(m_inputCopy.Get(), nullptr, &m_copyView);
            if (FAILED(hr)) { m_inputCopy.Reset(); return hr; }
        }
        m_commands->CopyResource(m_inputCopy.Get(), source);
        input = m_copyView;
    }
    // Record in isolation and restore the state shared by D2D and the encoder.
    const D3D11_VIEWPORT viewport{0, 0, float(m_width), float(m_height), 0, 1};
    m_commands->RSSetViewports(1, &viewport);
    m_commands->OMSetRenderTargets(1, m_target.GetAddressOf(), nullptr);
    m_commands->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_commands->VSSetShader(m_vertex.Get(), nullptr, 0);
    m_commands->PSSetShader(m_pixel.Get(), nullptr, 0);
    m_commands->PSSetShaderResources(0, 1, input.GetAddressOf());
    m_commands->Draw(3, 0);
    Ptr<ID3D11CommandList> list;
    const HRESULT hr = m_commands->FinishCommandList(FALSE, &list);
    if (FAILED(hr)) { *this = {}; return hr; }
    context->ExecuteCommandList(list.Get(), TRUE);
    return S_OK;
}
} // namespace dr
