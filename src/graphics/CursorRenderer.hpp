#pragma once

#include <QImage>
#include <QPoint>

#include <cstddef>
#include <cstdint>

#include <dxgi1_2.h>

namespace dr {

struct CursorVisual {
    QImage image;      // ARGB32, already de-multiplexed from the DXGI masks
    QPoint hotspot;    // offset from the image's top-left to the pointer hotspot
};

// Converts a DXGI pointer shape (monochrome or 32-bit colour) into an ARGB32
// image that can be composited over a captured frame. Returns an empty image
// for unsupported or malformed buffers.
CursorVisual renderCursorShape(const uint8_t* data, size_t size,
                               const DXGI_OUTDUPL_POINTER_SHAPE_INFO& info);

// Draws the cursor at position (output coordinates, hotspot included). The image
// is clipped to the target bounds. No-op for an empty cursor image.
void drawCursor(QImage& target, const QImage& cursor, const QPoint& hotspot,
                const QPoint& position);

// Blend only the cursor footprint in a packed, limited-range BT.709 NV12 frame.
void drawCursorNv12(QByteArray& target, QSize size, const QImage& cursor, QPoint topLeft);

}  // namespace dr
