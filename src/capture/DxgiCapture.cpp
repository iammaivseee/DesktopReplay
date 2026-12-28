#include "capture/DxgiCapture.hpp"

#include "diagnostics/Win32Error.hpp"
#include "graphics/CursorRenderer.hpp"
#include "graphics/D3D11Context.hpp"

#include <QDebug>

#include <chrono>

using Microsoft::WRL::ComPtr;

namespace dr {
namespace {

int64_t monotonicNowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

}  // namespace

const char* captureStatusName(CaptureStatus status)
{
    switch (status) {
    case CaptureStatus::Frame:
        return "Frame";
    case CaptureStatus::Timeout:
        return "Timeout";
    case CaptureStatus::AccessLost:
        return "AccessLost";
    case CaptureStatus::DeviceLost:
        return "DeviceLost";
    case CaptureStatus::Error:
        return "Error";
    }
    return "Unknown";
}

DxgiCapture::DxgiCapture(MonitorInfo monitor)
    : m_monitor(std::move(monitor))
{
}

DxgiCapture::~DxgiCapture()
{
    releaseFrame();
}

std::unique_ptr<DxgiCapture> DxgiCapture::create(const MonitorInfo& monitor, QString* error)
{
    auto capture = std::unique_ptr<DxgiCapture>(new DxgiCapture(monitor));
    capture->m_context = D3D11Context::create(monitor, error);
    if (!capture->m_context) {
        return nullptr;
    }
    capture->m_size = capture->m_context->size();

    if (!capture->createDuplication(error)) {
        return nullptr;
    }

    qInfo("Desktop Duplication initialised for %s (%dx%d)", qPrintable(monitor.deviceName),
          capture->m_size.width(), capture->m_size.height());
    return capture;
}

bool DxgiCapture::createDuplication(QString* error)
{
    if (error != nullptr) {
        error->clear();
    }

    ComPtr<IDXGIOutput1> output1;
    HRESULT result = m_context->output()->QueryInterface(IID_PPV_ARGS(&output1));
    if (FAILED(result)) {
        if (error != nullptr) {
            *error = QStringLiteral("IDXGIOutput1 is unavailable: %1").arg(win32ErrorText(result));
        }
        return false;
    }

    m_duplication.Reset();
    m_firstFrame = true;
    result = output1->DuplicateOutput(m_context->device(), &m_duplication);
    if (FAILED(result) || !m_duplication) {
        if (error != nullptr) {
            *error = QStringLiteral("DuplicateOutput failed: %1").arg(win32ErrorText(result));
        }
        return false;
    }
    return true;
}

ID3D11Device* DxgiCapture::device() const
{
    return m_context ? m_context->device() : nullptr;
}

ID3D11DeviceContext* DxgiCapture::deviceContext() const
{
    return m_context ? m_context->context() : nullptr;
}

CaptureStatus DxgiCapture::acquire(int timeoutMs, CaptureFrame& frame, QString* error, bool includeRects)
{
    if (error != nullptr) {
        error->clear();
    }
    if (!m_duplication) {
        if (error != nullptr) {
            *error = QStringLiteral("Duplication is not initialised");
        }
        return CaptureStatus::Error;
    }

    releaseFrame();
    frame = CaptureFrame{};
    const HRESULT deviceStatus = m_context->device()->GetDeviceRemovedReason();
    if (FAILED(deviceStatus)) {
        if (error) *error = QStringLiteral("Graphics device lost: %1").arg(win32ErrorText(deviceStatus));
        return CaptureStatus::DeviceLost;
    }

    DXGI_OUTDUPL_FRAME_INFO frameInfo{};
    ComPtr<IDXGIResource> resource;
    const HRESULT result = m_duplication->AcquireNextFrame(static_cast<UINT>(timeoutMs), &frameInfo, &resource);

    if (result == DXGI_ERROR_WAIT_TIMEOUT) {
        return CaptureStatus::Timeout;
    }
    if (result == DXGI_ERROR_ACCESS_LOST) {
        return CaptureStatus::AccessLost;
    }
    if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET) {
        if (error != nullptr) {
            *error = QStringLiteral("Graphics device lost: %1").arg(win32ErrorText(result));
        }
        return CaptureStatus::DeviceLost;
    }
    if (FAILED(result)) {
        if (error != nullptr) {
            *error = QStringLiteral("AcquireNextFrame failed: %1").arg(win32ErrorText(result));
        }
        return CaptureStatus::Error;
    }

    m_frameAcquired = true;

    ComPtr<ID3D11Texture2D> texture;
    const HRESULT textureResult = resource.As(&texture);
    if (FAILED(textureResult) || !texture) {
        releaseFrame();
        if (error != nullptr) {
            *error = QStringLiteral("Frame resource is not a texture: %1").arg(win32ErrorText(textureResult));
        }
        return CaptureStatus::Error;
    }

    frame.texture = texture;
    frame.device = m_context->device();
    frame.deviceContext = m_context->context();
    frame.captureTimeNs = monotonicNowNs();
    frame.accumulatedFrames = frameInfo.AccumulatedFrames;
    frame.hasNewImage = m_firstFrame || frameInfo.LastPresentTime.QuadPart != 0;
    const bool continuous = !m_firstFrame;
    m_firstFrame = false;

    readCursor(frameInfo, frame);
    if (includeRects) readMetadata(frameInfo, frame);
    else if (continuous && frame.hasNewImage && frame.cursorVisible && frameInfo.TotalMetadataBufferSize
             && frameInfo.TotalMetadataBufferSize <= sizeof(RECT) * 16) {
        // Only the cursor composition pass needs a writable copy. Bound the
        // cost on busy desktops and avoid allocating metadata lists per frame.
        RECT dirty[16]{};
        DXGI_OUTDUPL_MOVE_RECT moves[16]{};
        UINT dirtyBytes = 0, moveBytes = 0;
        if (SUCCEEDED(m_duplication->GetFrameDirtyRects(sizeof(dirty), dirty, &dirtyBytes))
            && SUCCEEDED(m_duplication->GetFrameMoveRects(sizeof(moves), moves, &moveBytes))
            && dirtyBytes + moveBytes == frameInfo.TotalMetadataBufferSize) {
            const auto area = [](const RECT& r) {
                return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
            };
            for (UINT i = 0; i < dirtyBytes / sizeof(RECT); ++i)
                frame.changedArea |= area(dirty[i]);
            // Copy destinations from the final desktop, including overlapping moves.
            for (UINT i = 0; i < moveBytes / sizeof(moves[0]); ++i)
                frame.changedArea |= area(moves[i].DestinationRect);
        }
    }

    return CaptureStatus::Frame;
}

void DxgiCapture::readMetadata(const DXGI_OUTDUPL_FRAME_INFO& info, CaptureFrame& frame)
{
    if (info.TotalMetadataBufferSize == 0) {
        return;
    }

    m_moveMetadata.resize(info.TotalMetadataBufferSize);
    UINT required = 0;
    HRESULT result = m_duplication->GetFrameMoveRects(
        static_cast<UINT>(m_moveMetadata.size()),
        reinterpret_cast<DXGI_OUTDUPL_MOVE_RECT*>(m_moveMetadata.data()), &required);
    if (SUCCEEDED(result) && required > 0) {
        const size_t count = required / sizeof(DXGI_OUTDUPL_MOVE_RECT);
        const auto* moves = reinterpret_cast<const DXGI_OUTDUPL_MOVE_RECT*>(m_moveMetadata.data());
        frame.moveRects.reserve(static_cast<qsizetype>(count));
        for (size_t index = 0; index < count; ++index) {
            frame.moveRects.append(MoveRect{moves[index].SourcePoint, moves[index].DestinationRect});
        }
    }

    m_dirtyMetadata.resize(info.TotalMetadataBufferSize);
    required = 0;
    result = m_duplication->GetFrameDirtyRects(static_cast<UINT>(m_dirtyMetadata.size()),
                                               reinterpret_cast<RECT*>(m_dirtyMetadata.data()), &required);
    if (SUCCEEDED(result) && required > 0) {
        const size_t count = required / sizeof(RECT);
        const auto* rects = reinterpret_cast<const RECT*>(m_dirtyMetadata.data());
        frame.dirtyRects.reserve(static_cast<qsizetype>(count));
        for (size_t index = 0; index < count; ++index) {
            frame.dirtyRects.append(rects[index]);
        }
    }
}

void DxgiCapture::readCursor(const DXGI_OUTDUPL_FRAME_INFO& info, CaptureFrame& frame)
{
    // DXGI only populates pointer data on frames where the pointer changed. A
    // frame with LastPresentTime == 0 is a pointer-only update; a non-zero
    // shape buffer also implies a pointer update. Keep the previous position
    // for ordinary desktop frames.
    const bool pointerUpdated = info.LastPresentTime.QuadPart == 0
        || info.PointerShapeBufferSize > 0 || info.PointerPosition.Visible != FALSE;
    if (pointerUpdated) {
        m_cursorVisible = info.PointerPosition.Visible != FALSE;
        m_cursorPosition = POINT{info.PointerPosition.Position.x, info.PointerPosition.Position.y};
    }

    frame.cursorVisible = m_cursorVisible;
    frame.cursorPosition = m_cursorPosition;

    if (info.PointerShapeBufferSize > 0) {
        m_cursorShapeBuffer.resize(info.PointerShapeBufferSize);
        UINT required = 0;
        const HRESULT result = m_duplication->GetFramePointerShape(
            static_cast<UINT>(m_cursorShapeBuffer.size()), m_cursorShapeBuffer.data(), &required,
            &m_cursorShapeInfo);
        if (SUCCEEDED(result)) {
            CursorVisual visual = renderCursorShape(m_cursorShapeBuffer.data(),
                                                    static_cast<size_t>(required), m_cursorShapeInfo);
            if (!visual.image.isNull()) {
                m_cursorImage = visual.image;
                m_cursorHotspot = visual.hotspot;
            }
        }
    }

    frame.cursorImage = m_cursorImage;
    frame.cursorHotspot = m_cursorHotspot;
}

void DxgiCapture::releaseFrame()
{
    if (m_duplication && m_frameAcquired) {
        m_duplication->ReleaseFrame();
        m_frameAcquired = false;
    }
}

bool DxgiCapture::recover(QString* error)
{
    releaseFrame();
    m_cursorImage = QImage();
    m_cursorHotspot = QPoint();
    m_cursorVisible = false;
    m_cursorPosition = POINT{};

    QString duplicationError;
    if (m_context && createDuplication(&duplicationError)) {
        qInfo("Desktop Duplication session recreated for %s", qPrintable(m_monitor.deviceName));
        return true;
    }

    qWarning("Duplication recovery failed (%s); rebuilding the D3D11 context",
             qPrintable(duplicationError));

    QString contextError;
    auto replacement = D3D11Context::create(m_monitor, &contextError);
    if (!replacement) {
        if (error != nullptr) {
            *error = QStringLiteral("Cannot recreate the capture device: %1").arg(contextError);
        }
        return false;
    }

    m_context = std::move(replacement);
    m_size = m_context->size();
    if (!createDuplication(error)) {
        return false;
    }

    qInfo("Capture pipeline recreated for %s", qPrintable(m_monitor.deviceName));
    return true;
}

}  // namespace dr
