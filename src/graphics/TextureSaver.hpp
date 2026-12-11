#pragma once

#include <QImage>
#include <QString>

#include <d3d11.h>
#include <wrl/client.h>

namespace dr {

// Copies a GPU texture into a CPU-readable staging texture and returns an
// ARGB32 image. Returns a null image on failure. Intended for diagnostics and
// for the recording path, not for the hot GPU colour conversion.
QImage textureToImage(ID3D11Device* device, ID3D11DeviceContext* context,
                      ID3D11Texture2D* texture, QString* error);

bool saveImageAsPng(const QImage& image, const QString& path, QString* error);

// Convenience wrapper: textureToImage + saveImageAsPng.
bool saveTextureAsPng(ID3D11Device* device, ID3D11DeviceContext* context,
                      ID3D11Texture2D* texture, const QString& path, QString* error);

// Reuses a single staging texture between captures, avoiding an allocation per
// frame. Not thread-safe: use one instance per capture thread.
class TextureReader {
public:
    QImage read(ID3D11Device* device, ID3D11DeviceContext* context,
                ID3D11Texture2D* texture, QString* error);
    void release();

private:
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_staging;
    UINT m_width = 0;
    UINT m_height = 0;
    DXGI_FORMAT m_format = DXGI_FORMAT_UNKNOWN;
};

}  // namespace dr
