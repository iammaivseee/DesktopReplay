#pragma once
#include <d3d11.h>
#include <wrl/client.h>

namespace dr {

// Capture thread only. Output is scratch space for the next GPU operation,
// never a surface leased to the asynchronous encoder.
class ScRgbConverter {
public:
    HRESULT convert(ID3D11Device* device, ID3D11DeviceContext* context,
                    ID3D11Texture2D* source, const D3D11_TEXTURE2D_DESC& desc);
    ID3D11Texture2D* output() const { return m_output.Get(); }
private:
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    HRESULT initialize(ID3D11Device* device, UINT width, UINT height);
    Ptr<ID3D11Device> m_device;
    Ptr<ID3D11DeviceContext> m_commands;
    Ptr<ID3D11VertexShader> m_vertex;
    Ptr<ID3D11PixelShader> m_pixel;
    Ptr<ID3D11Texture2D> m_output, m_inputCopy;
    Ptr<ID3D11RenderTargetView> m_target;
    Ptr<ID3D11ShaderResourceView> m_copyView;
    UINT m_width = 0, m_height = 0;
};
}
