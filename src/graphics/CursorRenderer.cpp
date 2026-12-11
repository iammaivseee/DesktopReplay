#include "graphics/CursorRenderer.hpp"

#include <QPainter>

#include <algorithm>

namespace dr {
namespace {

bool bitSet(const uint8_t* row, int x)
{
    return (row[x / 8] & (0x80u >> (x % 8))) != 0;
}

CursorVisual renderMonochrome(const uint8_t* data, size_t size,
                              const DXGI_OUTDUPL_POINTER_SHAPE_INFO& info)
{
    CursorVisual visual;
    const int width = static_cast<int>(info.Width);
    const int height = static_cast<int>(info.Height) / 2;
    const int pitch = static_cast<int>(info.Pitch);
    if (width <= 0 || height <= 0 || pitch <= 0) {
        return visual;
    }
    if (static_cast<size_t>(pitch) * static_cast<size_t>(info.Height) > size) {
        return visual;
    }

    QImage image(width, height, QImage::Format_ARGB32);
    image.fill(Qt::transparent);

    for (int y = 0; y < height; ++y) {
        const uint8_t* andRow = data + static_cast<size_t>(y) * pitch;
        const uint8_t* xorRow = data + static_cast<size_t>(y + height) * pitch;
        auto* out = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < width; ++x) {
            const bool keep = bitSet(andRow, x);
            const bool invert = bitSet(xorRow, x);
            if (keep && !invert) {
                out[x] = qRgba(0, 0, 0, 0);
            } else if (keep && invert) {
                // Inverting the underlying pixels is not possible in a standalone
                // image; render the usual light outline instead.
                out[x] = qRgba(255, 255, 255, 255);
            } else {
                out[x] = qRgba(invert ? 255 : 0, invert ? 255 : 0, invert ? 255 : 0, 255);
            }
        }
    }

    visual.image = image;
    visual.hotspot = QPoint(static_cast<int>(info.HotSpot.x), static_cast<int>(info.HotSpot.y));
    return visual;
}

CursorVisual renderColor(const uint8_t* data, size_t size,
                         const DXGI_OUTDUPL_POINTER_SHAPE_INFO& info)
{
    CursorVisual visual;
    const int width = static_cast<int>(info.Width);
    const int height = static_cast<int>(info.Height);
    const int pitch = static_cast<int>(info.Pitch);
    if (width <= 0 || height <= 0 || pitch < width * 4) {
        return visual;
    }
    if (static_cast<size_t>(pitch) * static_cast<size_t>(height) > size) {
        return visual;
    }

    const QImage source(data, width, height, pitch, QImage::Format_ARGB32);
    visual.image = source.copy();
    visual.hotspot = QPoint(static_cast<int>(info.HotSpot.x), static_cast<int>(info.HotSpot.y));
    return visual;
}

}  // namespace

CursorVisual renderCursorShape(const uint8_t* data, size_t size,
                               const DXGI_OUTDUPL_POINTER_SHAPE_INFO& info)
{
    if (data == nullptr || size == 0) {
        return {};
    }

    switch (info.Type) {
    case DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME:
        return renderMonochrome(data, size, info);
    case DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR:
    case DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MASKED_COLOR:
        return renderColor(data, size, info);
    }
    return {};
}

void drawCursor(QImage& target, const QImage& cursor, const QPoint& hotspot,
                const QPoint& position)
{
    if (target.isNull() || cursor.isNull()) {
        return;
    }

    const QPoint topLeft = position - hotspot;
    QPainter painter(&target);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.drawImage(topLeft, cursor);
}

}  // namespace dr
