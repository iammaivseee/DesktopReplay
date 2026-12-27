#include <gtest/gtest.h>

#include "graphics/CursorRenderer.hpp"

#include <QImage>
#include <QPoint>

#include <dxgi1_2.h>

using namespace dr;

TEST(CursorRenderer, Nv12BlendsOnlyVisiblePixelsAndSharedChroma)
{
    QByteArray pixels(24, char(16));
    std::fill(pixels.begin() + 16, pixels.end(), char(128));
    QImage cursor(2, 2, QImage::Format_ARGB32);
    cursor.fill(Qt::red);
    drawCursorNv12(pixels, {4, 4}, cursor, {-1, -1});
    EXPECT_EQ(uchar(pixels[0]), 63);
    for (int i = 1; i < 16; ++i) EXPECT_EQ(uchar(pixels[i]), 16);
    EXPECT_EQ(uchar(pixels[16]), 122);
    EXPECT_EQ(uchar(pixels[17]), 156);
    for (int i = 18; i < 24; ++i) EXPECT_EQ(uchar(pixels[i]), 128);
    cursor.fill(qRgba(255, 255, 255, 128));
    drawCursorNv12(pixels, {4, 4}, cursor, {3, 3});
    EXPECT_EQ(uchar(pixels[15]), 126);
    const auto original = pixels;
    cursor.fill(Qt::transparent);
    drawCursorNv12(pixels, {4, 4}, cursor, {1, 1});
    cursor.fill(Qt::white);
    drawCursorNv12(pixels, {4, 4}, cursor, {4, 0});
    drawCursorNv12(pixels, {4, 3}, cursor, {0, 0});
    EXPECT_EQ(pixels, original);
}

namespace {

DXGI_OUTDUPL_POINTER_SHAPE_INFO pointerInfo(UINT type, UINT width, UINT height, UINT pitch,
                                            LONG hotspotX, LONG hotspotY)
{
    DXGI_OUTDUPL_POINTER_SHAPE_INFO info{};
    info.Type = type;
    info.Width = width;
    info.Height = height;
    info.Pitch = pitch;
    info.HotSpot.x = hotspotX;
    info.HotSpot.y = hotspotY;
    return info;
}

}  // namespace

TEST(CursorRenderer, RendersMonochromeMasks)
{
    const UINT8 pixels[] = {
        0x3F,  // AND row 0: first two pixels opaque, remainder transparent
        0x3F,  // AND row 1
        0x80,  // XOR row 0: first pixel white, second black
        0xC0,  // XOR row 1: inverted outline
    };
    const DXGI_OUTDUPL_POINTER_SHAPE_INFO info =
        pointerInfo(DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME, 8, 4, 1, 1, 2);

    const CursorVisual cursor = renderCursorShape(pixels, sizeof(pixels), info);
    ASSERT_FALSE(cursor.image.isNull());
    EXPECT_EQ(cursor.image.size(), QSize(8, 2));
    EXPECT_EQ(cursor.hotspot, QPoint(1, 2));

    EXPECT_EQ(cursor.image.pixel(0, 0), qRgba(255, 255, 255, 255));
    EXPECT_EQ(cursor.image.pixel(1, 0), qRgba(0, 0, 0, 255));
    EXPECT_EQ(cursor.image.pixel(2, 0), qRgba(0, 0, 0, 0));
    EXPECT_EQ(cursor.image.pixel(0, 1), qRgba(255, 255, 255, 255));
    EXPECT_EQ(cursor.image.pixel(7, 1), qRgba(0, 0, 0, 0));
}

TEST(CursorRenderer, RendersColorShape)
{
    const UINT8 pixels[] = {
        0x00, 0x00, 0xFF, 0xFF,  // red, opaque
        0xFF, 0x00, 0x00, 0x80,  // blue, 50% alpha
    };
    const DXGI_OUTDUPL_POINTER_SHAPE_INFO info =
        pointerInfo(DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR, 2, 1, 8, 0, 0);

    const CursorVisual cursor = renderCursorShape(pixels, sizeof(pixels), info);
    ASSERT_FALSE(cursor.image.isNull());
    EXPECT_EQ(cursor.image.size(), QSize(2, 1));
    EXPECT_EQ(cursor.image.pixel(0, 0), qRgba(255, 0, 0, 255));
    EXPECT_EQ(cursor.image.pixel(1, 0), qRgba(0, 0, 255, 128));
}

TEST(CursorRenderer, RejectsMalformedBuffers)
{
    const DXGI_OUTDUPL_POINTER_SHAPE_INFO info =
        pointerInfo(DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR, 16, 16, 64, 0, 0);
    const UINT8 tooSmall[4] = {};

    EXPECT_TRUE(renderCursorShape(nullptr, 0, info).image.isNull());
    EXPECT_TRUE(renderCursorShape(tooSmall, sizeof(tooSmall), info).image.isNull());
    EXPECT_TRUE(renderCursorShape(tooSmall, sizeof(tooSmall), DXGI_OUTDUPL_POINTER_SHAPE_INFO{}).image.isNull());
}

TEST(CursorRenderer, DrawsAtHotspotAdjustedPosition)
{
    QImage target(10, 10, QImage::Format_ARGB32);
    target.fill(Qt::transparent);

    QImage cursor(2, 2, QImage::Format_ARGB32);
    cursor.fill(Qt::red);

    drawCursor(target, cursor, QPoint(1, 1), QPoint(5, 5));

    EXPECT_EQ(target.pixel(4, 4), qRgba(255, 0, 0, 255));
    EXPECT_EQ(target.pixel(5, 5), qRgba(255, 0, 0, 255));
    EXPECT_EQ(target.pixel(3, 4), qRgba(0, 0, 0, 0));
    EXPECT_EQ(target.pixel(6, 6), qRgba(0, 0, 0, 0));
}
