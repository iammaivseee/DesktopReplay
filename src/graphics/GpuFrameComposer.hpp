#pragma once
#include "capture/DxgiCapture.hpp"
#include <d2d1_1.h>

namespace dr {
// Called only on the capture thread. Returned textures own their contents.
class GpuFrameComposer {
public:
    Microsoft::WRL::ComPtr<ID3D11Texture2D> compose(const CaptureFrame& frame, const QSize& size,
                                                    bool cursor, QString* error);
private:
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID2D1Factory1> m_factory;
    Microsoft::WRL::ComPtr<ID2D1Device> m_d2dDevice;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> m_d2d;
};
}
