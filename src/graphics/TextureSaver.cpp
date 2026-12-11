#include "graphics/TextureSaver.hpp"

#include "diagnostics/Win32Error.hpp"

#include <QDir>
#include <QFileInfo>

#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace dr {
namespace {

QString formatError(HRESULT result)
{
    return win32ErrorText(result);
}

}  // namespace

QImage textureToImage(ID3D11Device* device, ID3D11DeviceContext* context,
                      ID3D11Texture2D* texture, QString* error)
{
    TextureReader reader;
    return reader.read(device, context, texture, error);
}

void TextureReader::release()
{
    m_staging.Reset();
    m_device.Reset();
    m_width = 0;
    m_height = 0;
    m_format = DXGI_FORMAT_UNKNOWN;
}

QImage TextureReader::read(ID3D11Device* device, ID3D11DeviceContext* context,
                           ID3D11Texture2D* texture, QString* error)
{
    if (error != nullptr) {
        error->clear();
    }
    auto fail = [error](const QString& message) {
        if (error != nullptr) {
            *error = message;
        }
        return QImage();
    };

    if (device == nullptr || context == nullptr || texture == nullptr) {
        return fail(QStringLiteral("textureToImage received a null object"));
    }

    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);

    if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM && desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) {
        return fail(QStringLiteral("Unsupported texture format %1; expected BGRA8")
                        .arg(static_cast<int>(desc.Format)));
    }

    if (m_device.Get() != device) {
        release();
    }
    if (!m_staging || m_width != desc.Width || m_height != desc.Height || m_format != desc.Format) {
        D3D11_TEXTURE2D_DESC stagingDesc = desc;
        stagingDesc.Usage = D3D11_USAGE_STAGING;
        stagingDesc.BindFlags = 0;
        stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        stagingDesc.MiscFlags = 0;
        stagingDesc.MipLevels = 1;
        stagingDesc.ArraySize = 1;
        stagingDesc.SampleDesc.Count = 1;
        stagingDesc.SampleDesc.Quality = 0;

        m_staging.Reset();
        const HRESULT result = device->CreateTexture2D(&stagingDesc, nullptr, m_staging.GetAddressOf());
        if (FAILED(result) || !m_staging) {
            return fail(QStringLiteral("Cannot create staging texture: %1").arg(formatError(result)));
        }
        m_device = device;
        m_width = desc.Width;
        m_height = desc.Height;
        m_format = desc.Format;
    }

    context->CopyResource(m_staging.Get(), texture);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT result = context->Map(m_staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(result)) {
        const QString message = QStringLiteral("Cannot map staging texture: %1").arg(formatError(result));
        release();
        return fail(message);
    }

    // DXGI copies the image top-down; QImage expects the same row order.
    const QImage mappedImage(static_cast<const uchar*>(mapped.pData), static_cast<int>(desc.Width),
                             static_cast<int>(desc.Height), static_cast<int>(mapped.RowPitch),
                             QImage::Format_ARGB32);
    const QImage image = mappedImage.copy();
    context->Unmap(m_staging.Get(), 0);

    if (image.isNull()) {
        return fail(QStringLiteral("Captured texture produced an empty image"));
    }
    return image;
}

bool saveImageAsPng(const QImage& image, const QString& path, QString* error)
{
    if (error != nullptr) {
        error->clear();
    }
    if (image.isNull()) {
        if (error != nullptr) {
            *error = QStringLiteral("Cannot save a null image");
        }
        return false;
    }

    QDir().mkpath(QFileInfo(path).absolutePath());
    if (!image.save(path, "PNG")) {
        if (error != nullptr) {
            *error = QStringLiteral("Cannot write PNG to %1").arg(path);
        }
        return false;
    }
    return true;
}

bool saveTextureAsPng(ID3D11Device* device, ID3D11DeviceContext* context,
                      ID3D11Texture2D* texture, const QString& path, QString* error)
{
    const QImage image = textureToImage(device, context, texture, error);
    if (image.isNull()) {
        return false;
    }
    return saveImageAsPng(image, path, error);
}

}  // namespace dr
