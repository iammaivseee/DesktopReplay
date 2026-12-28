#include "graphics/Nv12Reader.hpp"
#include "graphics/CursorRenderer.hpp"
#include "capture/DxgiCapture.hpp"

#include <algorithm>
#include <cstring>

namespace dr {

HRESULT Nv12Reader::initialize(ID3D11Device* device, ID3D11DeviceContext* context,
                               ID3D11Texture2D* source, QSize output)
{
    *this = {};
    auto& video = m_videoDevice;
    HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&video));
    if (SUCCEEDED(hr)) hr = context->QueryInterface(IID_PPV_ARGS(&m_video));
    if (FAILED(hr)) return hr;

    D3D11_TEXTURE2D_DESC desc{};
    source->GetDesc(&desc);
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
    content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
    content.InputWidth = desc.Width;
    content.InputHeight = desc.Height;
    content.InputFrameRate = content.OutputFrameRate = {60, 1};
    content.OutputWidth = output.width();
    content.OutputHeight = output.height();
    content.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
    m_sourceSize = QSize(desc.Width, desc.Height);
    hr = video->CreateVideoProcessorEnumerator(&content, &m_enumerator);
    if (SUCCEEDED(hr)) hr = video->CreateVideoProcessor(m_enumerator.Get(), 0, &m_processor);
    if (FAILED(hr)) return hr;

    D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb{}, yuv{};
    rgb.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
    yuv.YCbCr_Matrix = 1; // BT.709
    yuv.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
    auto* vp = m_processor.Get();
    m_video->VideoProcessorSetStreamAutoProcessingMode(vp, 0, FALSE);
    m_video->VideoProcessorSetStreamFrameFormat(vp, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
    m_video->VideoProcessorSetStreamColorSpace(vp, 0, &rgb);
    m_video->VideoProcessorSetOutputColorSpace(vp, &yuv);
    RECT dest{0, 0, output.width(), output.height()};
    m_video->VideoProcessorSetStreamDestRect(vp, 0, TRUE, &dest);
    m_video->VideoProcessorSetOutputTargetRect(vp, TRUE, &dest);
    m_context = context;
    m_size = output;
    return S_OK;
}

std::shared_ptr<ID3D11Texture2D> Nv12Reader::convert(const CaptureFrame& frame, ID3D11Texture2D* source,
                                                     QSize output, bool& busy, QString* error, bool ownedInput)
{
    busy = false;
    auto* device = frame.device.Get();
    auto* context = frame.deviceContext.Get();
    D3D11_TEXTURE2D_DESC desc{};
    if (source) source->GetDesc(&desc);
    HRESULT hr = S_OK;
    if (!device || !context || !source || output.isEmpty() || ((output.width() | output.height()) & 1))
        hr = E_INVALIDARG;
    else if (context != m_context.Get() || output != m_size || QSize(desc.Width, desc.Height) != m_sourceSize)
        hr = initialize(device, context, source, output);
    const auto slot = std::find_if(m_outputs.begin(), m_outputs.end(),
        [](const auto& s) { return !s || s.use_count() == 1; });
    if (slot == m_outputs.end()) {
        busy = true;
        return {};
    }
    if (SUCCEEDED(hr) && !*slot) {
        auto surface = std::make_shared<Surface>();
        D3D11_TEXTURE2D_DESC dst{};
        dst.Width = output.width();
        dst.Height = output.height();
        dst.MipLevels = dst.ArraySize = dst.SampleDesc.Count = 1;
        dst.Format = DXGI_FORMAT_NV12;
        dst.BindFlags = D3D11_BIND_RENDER_TARGET;
        hr = device->CreateTexture2D(&dst, nullptr, &surface->texture);
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC out{};
        out.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        if (SUCCEEDED(hr)) hr = m_videoDevice->CreateVideoProcessorOutputView(
            surface->texture.Get(), m_enumerator.Get(), &out, &surface->view);
        if (SUCCEEDED(hr)) *slot = std::move(surface);
    }
    Ptr<ID3D11VideoProcessorInputView> input;
    if (!ownedInput) {
        m_composedSource = nullptr;
        m_composedView.Reset();
    }
    if (SUCCEEDED(hr) && ownedInput && source == m_composedSource) {
        input = m_composedView;
    } else if (SUCCEEDED(hr) && !m_inputCopy) {
        // Use the DXGI frame in place. Never cache a view of a borrowed frame.
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC in{};
        in.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        auto& video = m_videoDevice;
        hr = video->CreateVideoProcessorInputView(source, m_enumerator.Get(), &in, &input);
        if (SUCCEEDED(hr) && ownedInput) {
            m_composedSource = source;
            m_composedView = input;
        }
        if (FAILED(hr)) {
            // Some drivers reject duplication textures as video inputs.
            desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            desc.MiscFlags = desc.CPUAccessFlags = 0;
            desc.Usage = D3D11_USAGE_DEFAULT;
            hr = device->CreateTexture2D(&desc, nullptr, &m_inputCopy);
            if (SUCCEEDED(hr)) hr = video->CreateVideoProcessorInputView(
                m_inputCopy.Get(), m_enumerator.Get(), &in, &m_copyView);
        }
    }
    if (SUCCEEDED(hr)) {
        if (m_inputCopy) context->CopyResource(m_inputCopy.Get(), source);
        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = m_inputCopy ? m_copyView.Get() : input.Get();
        hr = m_video->VideoProcessorBlt(m_processor.Get(), (*slot)->view.Get(), 0, 1, &stream);
    }
    if (SUCCEEDED(hr)) return std::shared_ptr<ID3D11Texture2D>(*slot, (*slot)->texture.Get());
    if (error) *error = QStringLiteral("D3D11 NV12 conversion failed: 0x%1")
        .arg(static_cast<unsigned long>(hr), 8, 16, QLatin1Char('0'));
    *this = {};
    return {};
}

bool Nv12Reader::queue(const CaptureFrame& frame, QSize output, bool captureCursor, QString* error)
{
    if (full()) return false;
    bool busy = false;
    auto converted = convert(frame, frame.texture.Get(), output, busy, error);
    if (!converted) return false;
    const auto tail = (m_head + m_count) % m_staging.size();
    if (!m_staging[tail]) {
        D3D11_TEXTURE2D_DESC desc{};
        converted->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(frame.device->CreateTexture2D(&desc, nullptr, &m_staging[tail]))) {
            if (error) *error = QStringLiteral("Cannot allocate the NV12 staging texture");
            return false;
        }
    }
    auto* context = m_context.Get();
    context->CopyResource(m_staging[tail].Get(), converted.get());
    context->Flush();
    auto& cursor = m_cursors[tail];
    cursor = {};
    if (captureCursor && frame.cursorVisible && !frame.cursorImage.isNull()) {
        const QPoint position = QPoint(frame.cursorPosition.x, frame.cursorPosition.y) - frame.cursorHotspot;
        const double sx = double(output.width()) / m_sourceSize.width();
        const double sy = double(output.height()) / m_sourceSize.height();
        cursor.topLeft = QPoint(qRound(position.x() * sx), qRound(position.y() * sy));
        cursor.image = frame.cursorImage;
        if (output != m_sourceSize) {
            cursor.image = cursor.image.scaled(qMax(1, qRound(cursor.image.width() * sx)),
                qMax(1, qRound(cursor.image.height() * sy)), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
    }
    ++m_count;
    return true;
}

QByteArray Nv12Reader::takeReady(QString* error, const Upload& upload)
{
    if (error) error->clear();
    if (!pending()) return {};
    auto* staging = m_staging[m_head].Get();
    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = m_context->Map(staging, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
    if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return {};
    const auto cursor = std::move(m_cursors[m_head]);
    m_head = (m_head + 1) % m_staging.size();
    --m_count;
    if (FAILED(hr)) {
        if (error) *error = QStringLiteral("NV12 readback failed: 0x%1")
            .arg(static_cast<unsigned long>(hr), 8, 16, QLatin1Char('0'));
        *this = {};
        return {};
    }
    if (cursor.image.isNull() && upload && upload(mapped.pData, mapped.RowPitch)) {
        m_context->Unmap(staging, 0);
        return {};
    }
    const int width = m_size.width();
    const int rows = m_size.height() * 3 / 2;
    // A copy still held by the encoder or its mailbox must remain immutable.
    auto slot = std::find_if(m_pixels.begin(), m_pixels.end(),
                             [](const QByteArray& p) { return p.isEmpty() || p.isDetached(); });
    if (slot == m_pixels.end()) {
        m_context->Unmap(staging, 0);
        return {};
    }
    auto& bytes = *slot;
    bytes.resizeForOverwrite(qsizetype(width) * rows);
    auto* dst = bytes.data();
    const auto* src = static_cast<const char*>(mapped.pData);
    if (mapped.RowPitch == UINT(width)) std::memcpy(dst, src, bytes.size());
    else for (int y = 0; y < rows; ++y)
        std::memcpy(dst + y * width, src + y * mapped.RowPitch, width);
    m_context->Unmap(staging, 0);
    if (!cursor.image.isNull()) drawCursorNv12(bytes, m_size, cursor.image, cursor.topLeft);
    return bytes;
}

} // namespace dr
