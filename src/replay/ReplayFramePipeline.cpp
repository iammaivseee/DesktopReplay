#include "replay/ReplayFramePipeline.hpp"
#include "replay/ReplayEngine.hpp"
#include "diagnostics/Logger.hpp"
#include "graphics/CursorRenderer.hpp"
#include <d3d11_4.h>

namespace dr {

bool ReplayFramePipeline::openNvencDevice(QSize size)
{
    // Only the explicit cross-adapter NVENC path needs a second D3D device.
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    for (UINT i = 0; ; ++i) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(i, &adapter))) return false;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)) || desc.VendorId != 0x10de) continue;
        if (FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
            nullptr, 0, D3D11_SDK_VERSION, &m_uploadDevice, nullptr, &m_uploadContext))) continue;
        Microsoft::WRL::ComPtr<ID3D11Multithread> mt;
        if (SUCCEEDED(m_uploadContext.As(&mt))) mt->SetMultithreadProtected(TRUE);
        DR_LOG_INFO("D3D11 NV12 upload enabled for NVENC ({}x{})", size.width(), size.height());
        return true;
    }
}

bool ReplayFramePipeline::uploadNv12(ReplayEngine& engine, const void* pixels, UINT rowPitch)
{
    const QSize size = engine.frameSize();
    for (auto& slot : m_uploads) {
        if (slot && slot.use_count() > 1) continue;
        if (!slot) {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = size.width();
            desc.Height = size.height();
            desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
            desc.Format = DXGI_FORMAT_NV12;
            desc.Usage = D3D11_USAGE_DEFAULT;
            ID3D11Texture2D* texture = nullptr;
            if (FAILED(m_uploadDevice->CreateTexture2D(&desc, nullptr, &texture))) return false;
            slot.reset(texture, [](ID3D11Texture2D* t) { t->Release(); });
        }
        m_uploadContext->UpdateSubresource(slot.get(), 0, nullptr, pixels, rowPitch, 0);
        QString error;
        if (engine.submitGpuFrame(m_uploadDevice.Get(), slot, &error)) return true;
        DR_LOG_WARN("D3D11 upload unavailable: {}", error.toStdString());
        return false;
    }
    ++m_busy;
    return true;
}

void ReplayFramePipeline::beforeAcquire(ReplayEngine& engine)
{
    if (m_scrgb.output() && m_lastFormat != DXGI_FORMAT_R16G16B16A16_FLOAT
        && Clock::now() - m_lastFloat >= std::chrono::seconds(2)) m_scrgb = {};
    if (!m_formatError.isEmpty() && Clock::now() - m_rejectedSince >= std::chrono::seconds(2)) {
        engine.failCapture(m_formatError);
        m_formatError.clear();
        return;
    }
    if (!m_nv12Reader.pending() || !engine.isRunning()) return;
    QString error;
    auto pixels = m_nv12Reader.takeReady(&error, [this, &engine](const void* rows, UINT pitch) {
        if (!m_uploadDevice) return false;
        if (uploadNv12(engine, rows, pitch)) {
            ++m_converted;
            return true;
        }
        m_uploads = {};
        m_uploadContext.Reset();
        m_uploadDevice.Reset();
        return false;
    });
    if (!error.isEmpty()) {
        DR_LOG_WARN("NV12 readback disabled: {}", error.toStdString());
        m_tryNv12 = false;
        m_uploads = {};
        m_uploadContext.Reset();
        m_uploadDevice.Reset();
    }
    if (!pixels.isEmpty()) {
        ++m_converted;
        if (m_uploadDevice) {
            if (uploadNv12(engine, pixels.constData(), engine.frameSize().width())) return;
            m_uploads = {};
            m_uploadContext.Reset();
            m_uploadDevice.Reset();
        }
        engine.submitNv12(std::move(pixels));
    }
}

void ReplayFramePipeline::submit(ReplayEngine& engine, const CaptureFrame& frame, bool captureCursor)
{
    if (!engine.isRunning() || !frame.texture || !frame.device
        || !frame.deviceContext) {
        return;
    }

    // Keep the entire downstream path in BGRA8 even when DXGI changes the
    // format without a display-mode notification. Do not disturb queued NV12.
    D3D11_TEXTURE2D_DESC desc{};
    frame.texture->GetDesc(&desc);
    const bool changed = desc.Format != m_lastFormat || !m_formatError.isEmpty()
        || m_captureDevice.Get() != frame.device.Get();
    HRESULT hr = E_INVALIDARG;
    if (desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT) {
        m_lastFloat = Clock::now();
        if (changed || frame.hasNewImage || !m_scrgb.output())
            hr = m_scrgb.convert(frame.device.Get(), frame.deviceContext.Get(), frame.texture.Get(), desc);
        else hr = S_OK;
    } else if (desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
               desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) {
        hr = S_OK;
    }
    if (FAILED(hr)) {
        m_delivered = false;
        ++m_rejectedFrames;
        if (m_formatError.isEmpty()) {
            m_rejectedSince = Clock::now();
            m_formatError = QStringLiteral("Cannot convert DXGI format %1 to SDR (0x%2)")
                .arg(int(desc.Format)).arg(unsigned(hr), 8, 16, QLatin1Char('0'));
            DR_LOG_WARN("{}. Holding last valid frame", m_formatError.toStdString());
        }
        return;
    }
    m_formatError.clear();
    m_lastFormat = desc.Format;
    // A visible hardware pointer can be entirely outside this output. Treat
    // that as hidden, but send the transition once to erase its old pixels.
    if (captureCursor && frame.cursorVisible && !frame.cursorImage.isNull()) {
        const auto topLeft = QPoint(frame.cursorPosition.x, frame.cursorPosition.y) - frame.cursorHotspot;
        captureCursor = QRect(topLeft,frame.cursorImage.size()).intersects(
            QRect(0,0,int(desc.Width),int(desc.Height)));
    }
    if (!changed && desc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT)
        return submitSdr(engine, frame, captureCursor);
    CaptureFrame normalized = frame;
    normalized.hasNewImage |= changed;
    if (changed) normalized.changedArea = {};
    if (desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT) {
        normalized.texture = m_scrgb.output();
        ++m_fp16Frames;
    }
    submitSdr(engine, normalized, captureCursor);
}

void ReplayFramePipeline::submitSdr(ReplayEngine& engine, const CaptureFrame& frame, bool captureCursor)
{
    // Pointer-only DXGI events can move a visible hardware cursor. When
    // hidden or excluded, avoid converting the same desktop again.
    const bool visible = captureCursor && frame.cursorVisible && !frame.cursorImage.isNull();
    if (frame.hasNewImage) m_gpuComposer.invalidateBackground();
    const QPoint pointer = QPoint(frame.cursorPosition.x, frame.cursorPosition.y) - frame.cursorHotspot;
    // A repeated DXGI shape can have new storage but identical pixels. Compare
    // pixels only on pointer-only events at the same position, never on motion.
    if (m_delivered && !frame.hasNewImage && visible == m_hadCursor) {
        if (!visible) return;
        if (pointer == m_lastPointer && (frame.cursorImage.cacheKey() == m_lastCursor.cacheKey()
                                       || frame.cursorImage == m_lastCursor)) return;
    }
    m_hadCursor = visible;
    m_lastPointer = pointer;
    m_lastCursor = visible ? frame.cursorImage : QImage{};
    m_delivered = false;
    QString error;
    if (m_captureDevice.Get() != frame.device.Get()) {
        m_captureDevice = frame.device;
        m_nv12Reader = {};
        m_gpuComposer = {};
        m_frameReader.release();
        Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC desc{};
        const bool known = SUCCEEDED(frame.device.As(&dxgi))
            && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&desc));
        if (known) {
            // Lower only this capture device's scheduling priority. A driver
            // that does not support the hint keeps its default scheduling.
            if (FAILED(dxgi->SetGPUThreadPriority(-1)))
                DR_LOG_INFO("GPU scheduling priority hint unavailable");
            engine.monitorAdapter(desc.AdapterLuid);
        }
        const auto encoder = engine.encoderName();
        const bool nvenc = encoder.endsWith("_nvenc");
        m_directGpu = !m_uploadDevice && known && engine.gpuCandidate()
            && ((desc.VendorId == 0x10de && nvenc)
                || (desc.VendorId == 0x8086 && encoder.endsWith("_qsv"))
                || (desc.VendorId == 0x1002 && encoder.endsWith("_amf")));
        m_tryNv12 = m_uploadDevice || engine.acceptsNv12();
        if (m_directGpu) {
            Microsoft::WRL::ComPtr<ID3D11Multithread> mt;
            if (SUCCEEDED(frame.deviceContext.As(&mt))) mt->SetMultithreadProtected(TRUE);
        } else if (nvenc && !m_uploadDevice && m_tryNv12 && engine.gpuCandidate()) {
            openNvencDevice(engine.frameSize());
        }
        m_waitingForHostEncoder = !m_directGpu && engine.gpuCandidate() && !m_tryNv12;
        DR_LOG_INFO("Capture adapter vendor {:#x}, frame path: {}", desc.VendorId,
                    m_directGpu ? "direct D3D11" : m_tryNv12 ? "D3D11 NV12 readback" : "BGRA readback");
    }
    // After a display/device change the first BGRA frame asks the worker
    // to reopen the encoder in host mode. Resume GPU conversion once it is ready.
    if (m_waitingForHostEncoder && !engine.gpuCandidate()) {
        m_waitingForHostEncoder = false;
        m_tryNv12 = engine.acceptsNv12();
    }
    const QSize targetSize = engine.frameSize();
    if (m_nv12Reader.full()) { ++m_busy; return; }
    if (m_directGpu) {
        bool busy = false;
        // The video processor can scale the original DXGI texture directly.
        // Only use Direct2D if a hardware cursor must be composited first.
        std::shared_ptr<ID3D11Texture2D> composed;
        ID3D11Texture2D* source = frame.texture.Get();
        if (captureCursor && frame.cursorVisible && !frame.cursorImage.isNull()) {
            D3D11_TEXTURE2D_DESC desc{};
            source->GetDesc(&desc);
            // No NV12 destination: don't copy the desktop or submit Direct2D
            // work only to discard the result. Background invalidation above
            // ensures that a later partial update cannot retain stale pixels.
            if (m_nv12Reader.saturated(frame.deviceContext.Get(),targetSize,QSize(desc.Width,desc.Height))) {
                ++m_busy;
                return;
            }
            composed = m_gpuComposer.compose(frame, QSize(desc.Width, desc.Height), true, &busy, &error);
            if (busy) { ++m_busy; return; }
            source = composed.get();
        }
        auto surface = source ? m_nv12Reader.convert(frame, source, targetSize, busy, &error, bool(composed)) : nullptr;
        if (busy) { ++m_busy; return; }
        if (surface && engine.submitGpuFrame(frame.device.Get(), surface, &error)) {
            engine.noteFramePath(ReplayEngine::Direct);
            m_delivered = true;
            return;
        }
        m_directGpu = false;
        m_tryNv12 = engine.acceptsNv12();
        m_waitingForHostEncoder = !m_tryNv12 && engine.gpuCandidate();
        DR_LOG_WARN("Direct GPU encoding unavailable: {}", error.toStdString());
    }
    if (m_tryNv12) {
        if (m_nv12Reader.queue(frame, targetSize, captureCursor, &error)) {
            engine.noteFramePath(ReplayEngine::Readback);
            m_delivered = true;
            return;
        }
        m_tryNv12 = false;
        m_uploads = {};
        m_uploadContext.Reset();
        m_uploadDevice.Reset();
        DR_LOG_WARN("Using software frame conversion: {}", error.toStdString());
    }
    engine.noteFramePath(ReplayEngine::Software);
    QImage image = m_frameReader.read(frame.device.Get(), frame.deviceContext.Get(),
                                      frame.texture.Get(), &error);
    if (image.isNull()) {
        DR_LOG_WARN("Cannot read the captured frame for the replay buffer: {}",
                    error.toStdString());
        return;
    }

    if (captureCursor && frame.cursorVisible && !frame.cursorImage.isNull()) {
        drawCursor(image, frame.cursorImage, frame.cursorHotspot,
                   QPoint(static_cast<int>(frame.cursorPosition.x),
                          static_cast<int>(frame.cursorPosition.y)));
    }
    if (image.size() != targetSize) {
        image = image.scaled(targetSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    ++m_softwareFrames;
    engine.submitFrame(image);
    m_delivered = true;
}

} // namespace dr
