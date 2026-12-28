#pragma once

#include "capture/MonitorManager.hpp"

#include <QByteArray>
#include <QImage>
#include <QList>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>

#include <cstdint>
#include <memory>
#include <vector>

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

namespace dr {

enum class CaptureStatus {
    Frame,
    Timeout,
    AccessLost,
    DeviceLost,
    Error,
};

struct MoveRect {
    POINT source{};
    RECT destination{};
};

struct CaptureFrame {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    // Device and immediate context that own the texture, so consumers can copy
    // the frame without reaching into the capture object.
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> deviceContext;
    int64_t captureTimeNs = 0;
    uint32_t accumulatedFrames = 0;

    // False when the frame carries only metadata (for example a cursor move).
    bool hasNewImage = false;

    // Dirty and move rectangles are relative to the output and are copied out of
    // the DXGI metadata buffer so they remain valid after the next acquire().
    // Bounding box of all updates since the previous acquisition. Empty
    // means the caller must refresh the whole image.
    QRect changedArea;
    QList<RECT> dirtyRects;
    QList<MoveRect> moveRects;

    bool cursorVisible = false;
    POINT cursorPosition{};
    // ARGB32 image of the current cursor shape, with hotspot applied by the
    // consumer when compositing. Empty when no shape has been received yet.
    QImage cursorImage;
    QPoint cursorHotspot{};
};

// DXGI Desktop Duplication backend. Frames are GPU textures owned by DXGI and
// remain valid until the next acquire()/releaseFrame() call, so consumers must
// copy or encode them first.
class DxgiCapture {
public:
    static std::unique_ptr<DxgiCapture> create(const MonitorInfo& monitor, QString* error);

    ~DxgiCapture();

    DxgiCapture(const DxgiCapture&) = delete;
    DxgiCapture& operator=(const DxgiCapture&) = delete;

    CaptureStatus acquire(int timeoutMs, CaptureFrame& frame, QString* error, bool includeRects = true);

    // Recreates the duplication session, and the D3D11 context if needed.
    // Used after DXGI_ERROR_ACCESS_LOST, display mode changes or device loss.
    bool recover(QString* error);

    void releaseFrame();

    QSize frameSize() const { return m_size; }
    const MonitorInfo& monitor() const { return m_monitor; }
    ID3D11Device* device() const;
    ID3D11DeviceContext* deviceContext() const;

private:
    explicit DxgiCapture(MonitorInfo monitor);

    bool createDuplication(QString* error);
    void readMetadata(const DXGI_OUTDUPL_FRAME_INFO& info, CaptureFrame& frame);
    void readCursor(const DXGI_OUTDUPL_FRAME_INFO& info, CaptureFrame& frame);

    std::unique_ptr<class D3D11Context> m_context;
    MonitorInfo m_monitor;
    Microsoft::WRL::ComPtr<IDXGIOutputDuplication> m_duplication;
    QSize m_size;
    bool m_frameAcquired = false;
    bool m_firstFrame = true;

    // Pointer state arrives only on frames where it changed; cache the last
    // known state so ordinary desktop frames do not reset the cursor to (0,0).
    bool m_cursorVisible = false;
    POINT m_cursorPosition{};

    std::vector<uint8_t> m_moveMetadata;
    std::vector<uint8_t> m_dirtyMetadata;
    std::vector<uint8_t> m_cursorShapeBuffer;
    DXGI_OUTDUPL_POINTER_SHAPE_INFO m_cursorShapeInfo{};
    QImage m_cursorImage;
    QPoint m_cursorHotspot;
};

const char* captureStatusName(CaptureStatus status);

}  // namespace dr
