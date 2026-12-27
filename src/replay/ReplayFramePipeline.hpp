#pragma once

#include "graphics/GpuFrameComposer.hpp"
#include "graphics/Nv12Reader.hpp"
#include "graphics/TextureSaver.hpp"

namespace dr {

class ReplayEngine;

// Capture-thread resources. Stop and join capture before resetting this object
// or destroying its engine. No DXGI-owned frame escapes submit().
class ReplayFramePipeline {
public:
    void beforeAcquire(ReplayEngine& engine);
    void submit(ReplayEngine& engine, const CaptureFrame& frame, bool captureCursor);
    uint64_t converted() const { return m_converted; }
    uint64_t busy() const { return m_busy; }
    uint64_t softwareFrames() const { return m_softwareFrames; }
private:
    bool openNvencDevice(QSize size);
    bool uploadNv12(ReplayEngine& engine, const QByteArray& pixels);
    Microsoft::WRL::ComPtr<ID3D11Device> m_uploadDevice;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_uploadContext;
    std::array<std::shared_ptr<ID3D11Texture2D>, 6> m_uploads;
    TextureReader m_frameReader;
    GpuFrameComposer m_gpuComposer;
    Nv12Reader m_nv12Reader;
    Microsoft::WRL::ComPtr<ID3D11Device> m_captureDevice;
    bool m_directGpu = false;
    bool m_hadCursor = false;
    bool m_tryNv12 = false;
    bool m_waitingForHostEncoder = false;
    uint64_t m_converted = 0, m_busy = 0, m_softwareFrames = 0;
};

} // namespace dr
