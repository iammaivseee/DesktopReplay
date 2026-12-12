#include "graphics/GpuFrameComposer.hpp"
#include <d2d1_1helper.h>
#include <d3d11_4.h>
using Microsoft::WRL::ComPtr;
namespace dr {
ComPtr<ID3D11Texture2D> GpuFrameComposer::compose(const CaptureFrame& frame, const QSize& size,
                                                   bool cursor, QString* error)
{
    auto fail = [&](HRESULT hr) -> ComPtr<ID3D11Texture2D> {
        if (error) *error = QStringLiteral("GPU composition failed: 0x%1").arg(static_cast<unsigned long>(hr), 8, 16, QLatin1Char('0'));
        return {};
    };
    if (!frame.device || !frame.deviceContext || !frame.texture || size.isEmpty()) return fail(E_INVALIDARG);
    HRESULT hr = S_OK;
    if (m_device.Get() != frame.device.Get()) {
        m_d2d.Reset(); m_d2dDevice.Reset(); m_factory.Reset(); m_device.Reset();
        ComPtr<ID3D11Multithread> mt;
        if (SUCCEEDED(frame.device.As(&mt))) mt->SetMultithreadProtected(TRUE);
        D2D1_FACTORY_OPTIONS options{};
        hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, __uuidof(ID2D1Factory1), &options,
                               reinterpret_cast<void**>(m_factory.GetAddressOf()));
        if (FAILED(hr)) return fail(hr);
        ComPtr<IDXGIDevice> dxgi;
        hr = frame.device.As(&dxgi);
        if (SUCCEEDED(hr)) hr = m_factory->CreateDevice(dxgi.Get(), &m_d2dDevice);
        if (SUCCEEDED(hr)) hr = m_d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &m_d2d);
        if (FAILED(hr)) { m_factory.Reset(); m_d2dDevice.Reset(); return fail(hr); }
        m_device = frame.device;
    }
    D3D11_TEXTURE2D_DESC sourceDesc{}; frame.texture->GetDesc(&sourceDesc);
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = sourceDesc.Width; desc.Height = sourceDesc.Height; desc.MipLevels = 1; desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT; desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> input, output;
    hr = frame.device->CreateTexture2D(&desc, nullptr, &input);
    if (FAILED(hr)) return fail(hr);
    frame.deviceContext->CopyResource(input.Get(), frame.texture.Get());
    desc.Width = static_cast<UINT>(size.width()); desc.Height = static_cast<UINT>(size.height());
    hr = frame.device->CreateTexture2D(&desc, nullptr, &output);
    if (FAILED(hr)) return fail(hr);
    ComPtr<IDXGISurface> inSurface, outSurface;
    hr = input.As(&inSurface); if (SUCCEEDED(hr)) hr = output.As(&outSurface);
    if (FAILED(hr)) return fail(hr);
    const auto format = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE);
    const auto inProps = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, format, 96, 96);
    const auto outProps = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, format, 96, 96);
    ComPtr<ID2D1Bitmap1> inBitmap, outBitmap;
    hr = m_d2d->CreateBitmapFromDxgiSurface(inSurface.Get(), &inProps, &inBitmap);
    if (SUCCEEDED(hr)) hr = m_d2d->CreateBitmapFromDxgiSurface(outSurface.Get(), &outProps, &outBitmap);
    if (FAILED(hr)) return fail(hr);
    ComPtr<ID2D1Bitmap1> cursorBitmap;
    QImage cursorImage;
    if (cursor && frame.cursorVisible && !frame.cursorImage.isNull()) {
        cursorImage = frame.cursorImage.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const auto cursorProps = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        hr = m_d2d->CreateBitmap(D2D1::SizeU(cursorImage.width(), cursorImage.height()), cursorImage.constBits(),
                                 static_cast<UINT>(cursorImage.bytesPerLine()), &cursorProps, &cursorBitmap);
        if (FAILED(hr)) return fail(hr);
    }
    m_d2d->SetTarget(outBitmap.Get()); m_d2d->BeginDraw();
    m_d2d->SetTransform(D2D1::Matrix3x2F::Scale(static_cast<float>(size.width()) / sourceDesc.Width,
                                                static_cast<float>(size.height()) / sourceDesc.Height));
    m_d2d->DrawBitmap(inBitmap.Get(), D2D1::RectF(0, 0, static_cast<float>(sourceDesc.Width), static_cast<float>(sourceDesc.Height)));
    if (cursorBitmap) {
        float x = static_cast<float>(frame.cursorPosition.x - frame.cursorHotspot.x());
        float y = static_cast<float>(frame.cursorPosition.y - frame.cursorHotspot.y());
        m_d2d->DrawBitmap(cursorBitmap.Get(), D2D1::RectF(x, y, x + cursorImage.width(), y + cursorImage.height()));
    }
    hr = m_d2d->EndDraw(); m_d2d->SetTarget(nullptr);
    if (FAILED(hr)) return fail(hr);
    return output;
}
}
