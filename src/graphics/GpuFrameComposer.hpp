#pragma once
#include "capture/DxgiCapture.hpp"
#include <d2d1_1.h>
#include <array>
#include <memory>

namespace dr {
// Called only on the capture thread. Returned textures own their contents.
class GpuFrameComposer {
public:
    std::shared_ptr<ID3D11Texture2D> compose(const CaptureFrame& frame, const QSize& size,
                                                    bool cursor, bool* busy, QString* error);
private:
    struct Surface {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
    };
    // Four NVENC surfaces plus the capture and mailbox slots, allocated lazily.
    std::array<std::shared_ptr<Surface>, 6> m_pool;
    Surface m_input;
    QSize m_sourceSize, m_outputSize;
    qint64 m_cursorKey = 0;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> m_cursorBitmap;
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID2D1Factory1> m_factory;
    Microsoft::WRL::ComPtr<ID2D1Device> m_d2dDevice;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> m_d2d;
};
}
