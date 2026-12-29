#include "graphics/GpuFrameComposer.hpp"
#include <d2d1_1helper.h>
#include <d3d11_4.h>
using Microsoft::WRL::ComPtr;
namespace dr {
std::shared_ptr<ID3D11Texture2D> GpuFrameComposer::compose(const CaptureFrame& frame, const QSize& size,
                                                   bool cursor, bool* busy, QString* error)
{
    if (busy) *busy = false;
    auto fail = [&](HRESULT hr) -> std::shared_ptr<ID3D11Texture2D> {
        if (error) *error = QStringLiteral("GPU composition failed: 0x%1").arg(static_cast<unsigned long>(hr), 8, 16, QLatin1Char('0'));
        return {};
    };
    if (!frame.device || !frame.deviceContext || !frame.texture || size.isEmpty()) return fail(E_INVALIDARG);
    HRESULT hr = S_OK;
    if (m_device.Get() != frame.device.Get()) {
        *this = {};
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
    const QSize sourceSize(sourceDesc.Width, sourceDesc.Height);
    if (m_sourceSize != sourceSize || m_outputSize != size) {
        if (m_outputSize != size) m_pool = {};
        m_input = {};
        m_sourceSize = sourceSize;
        m_outputSize = size;
    }
    const auto init = [&](Surface& surface, QSize dimensions, bool target) -> HRESULT {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = dimensions.width(); desc.Height = dimensions.height();
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        Surface created;
        HRESULT result = m_device->CreateTexture2D(&desc, nullptr, &created.texture);
        ComPtr<IDXGISurface> dxgi;
        if (SUCCEEDED(result)) result = created.texture.As(&dxgi);
        const auto format = D2D1::PixelFormat(desc.Format, D2D1_ALPHA_MODE_IGNORE);
        const auto props = D2D1::BitmapProperties1(target
            ? D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW
            : D2D1_BITMAP_OPTIONS_NONE, format, 96, 96);
        if (SUCCEEDED(result)) result = m_d2d->CreateBitmapFromDxgiSurface(dxgi.Get(), &props, &created.bitmap);
        if (SUCCEEDED(result)) surface = std::move(created);
        return result;
    };
    std::shared_ptr<Surface> output;
    for (auto& slot : m_pool) {
        if (slot && slot.use_count() > 1) continue;
        if (!slot) slot = std::make_shared<Surface>();
        output = slot;
        break;
    }
    if (!output) {
        if (busy) *busy = true;
        return {};
    }
    if (!output->texture && FAILED(hr = init(*output, size, true))) return fail(hr);
    const bool scale = size != sourceSize;
    if (scale && !m_input.texture && FAILED(hr = init(m_input, sourceSize, false))) return fail(hr);
    // Each slot can have a different old pointer. Never reuse pixels from a
    // previous desktop generation or from a surface still leased elsewhere.
    const QRect bounds(QPoint(), sourceSize);
    const auto damage = frame.changedArea;
    const bool partial = frame.hasNewImage && output->generation != 0
        && output->generation + 1 == m_generation && !damage.isEmpty() && bounds.contains(damage)
        && qint64(damage.width()) * damage.height() <= qint64(sourceDesc.Width) * sourceDesc.Height / 4;
    if (!scale && (partial || (output->generation == m_generation && !frame.hasNewImage))) {
        const auto restore = [&](const QRect& r) {
            if (r.isEmpty()) return;
            D3D11_BOX box{UINT(r.x()), UINT(r.y()), 0, UINT(r.x()+r.width()), UINT(r.y()+r.height()), 1};
            frame.deviceContext->CopySubresourceRegion(output->texture.Get(), 0, box.left, box.top, 0,
                                                       frame.texture.Get(), 0, &box);
            ++m_regionCopies;
        };
        if (partial) {
            restore(damage);
            ++m_partialFrames;
        }
        const auto oldCursor = output->cursorRect.intersected(bounds);
        if (!partial || !damage.contains(oldCursor)) restore(oldCursor);
    } else {
        frame.deviceContext->CopyResource(scale ? m_input.texture.Get() : output->texture.Get(), frame.texture.Get());
    }
    output->generation = 0;
    std::shared_ptr<ID3D11Texture2D> lease(output, output->texture.Get());
    const bool drawCursor = cursor && frame.cursorVisible && !frame.cursorImage.isNull();
    if (!scale && !drawCursor) return lease;
    // Some cursor drivers return fresh storage for the same shape on every
    // movement. Reuse its D2D bitmap while still drawing at the new location.
    if (drawCursor && m_cursorBitmap && m_cursorKey != frame.cursorImage.cacheKey()
        && frame.cursorImage == m_cursorPixels)
        m_cursorKey = frame.cursorImage.cacheKey();
    if (drawCursor && (!m_cursorBitmap || m_cursorKey != frame.cursorImage.cacheKey())) {
        const auto image = frame.cursorImage.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        m_cursorBitmap.Reset();
        hr = m_d2d->CreateBitmap(D2D1::SizeU(image.width(), image.height()), image.constBits(),
                                 static_cast<UINT>(image.bytesPerLine()), &props, &m_cursorBitmap);
        if (FAILED(hr)) return fail(hr);
        m_cursorPixels = frame.cursorImage;
        ++m_cursorUploads;
        m_cursorKey = frame.cursorImage.cacheKey();
    }
    m_d2d->SetTarget(output->bitmap.Get());
    m_d2d->BeginDraw();
    m_d2d->SetTransform(D2D1::Matrix3x2F::Scale(static_cast<float>(size.width()) / sourceDesc.Width,
                                                static_cast<float>(size.height()) / sourceDesc.Height));
    if (scale) m_d2d->DrawBitmap(m_input.bitmap.Get(), D2D1::RectF(0, 0, float(sourceDesc.Width), float(sourceDesc.Height)));
    if (drawCursor) {
        const float x = float(frame.cursorPosition.x - frame.cursorHotspot.x());
        const float y = float(frame.cursorPosition.y - frame.cursorHotspot.y());
        m_d2d->DrawBitmap(m_cursorBitmap.Get(), D2D1::RectF(x, y, x + frame.cursorImage.width(), y + frame.cursorImage.height()));
    }
    hr = m_d2d->EndDraw(); m_d2d->SetTarget(nullptr);
    if (FAILED(hr)) return fail(hr);
    if (!scale && drawCursor) {
        output->cursorRect = QRect(QPoint(frame.cursorPosition.x, frame.cursorPosition.y)
                                   - frame.cursorHotspot, frame.cursorImage.size());
        output->generation = m_generation;
    }
    return lease;
}
}
