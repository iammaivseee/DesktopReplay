#pragma once
#include "capture/DxgiCapture.hpp"
#include <d2d1_1.h>
#include <QRect>
#include <array>
#include <memory>

namespace dr {
// Called only on the capture thread. Returned textures own their contents.
class GpuFrameComposer {
public:
    void invalidateBackground() { ++m_generation; }
    uint64_t partialFrames() const { return m_partialFrames; }
    uint64_t cursorUploads() const { return m_cursorUploads; }
    uint64_t regionCopies() const { return m_regionCopies; }
    std::shared_ptr<ID3D11Texture2D> compose(const CaptureFrame& frame, const QSize& size,
                                                    bool cursor, bool* busy, QString* error);
private:
    uint64_t m_generation = 1, m_regionCopies = 0, m_partialFrames = 0;
    struct Surface {
        uint64_t generation = 0;
        QRect cursorRect;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
    };
    // Four NVENC surfaces plus the capture and mailbox slots, allocated lazily.
    std::array<std::shared_ptr<Surface>, 6> m_pool;
    Surface m_input;
    QSize m_sourceSize, m_outputSize;
    uint64_t m_cursorUploads = 0;
    QImage m_cursorPixels;
    qint64 m_cursorKey = 0;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> m_cursorBitmap;
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID2D1Factory1> m_factory;
    Microsoft::WRL::ComPtr<ID2D1Device> m_d2dDevice;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> m_d2d;
};
}
