#include "tray_icon.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {

// Расстояние со знаком до скруглённого квадрата (центр 0.5, полуразмер half, радиус r).
double roundedBox(double x, double y, double half, double r) {
    const double qx = std::abs(x - 0.5) - (half - r);
    const double qy = std::abs(y - 0.5) - (half - r);
    const double ox = std::max(qx, 0.0), oy = std::max(qy, 0.0);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0) - r;
}

// Расстояние до отрезка (ax,ay)-(bx,by).
double segment(double x, double y, double ax, double ay, double bx, double by) {
    const double px = x - ax, py = y - ay, dx = bx - ax, dy = by - ay;
    const double t = std::clamp((px * dx + py * dy) / (dx * dx + dy * dy), 0.0, 1.0);
    const double ex = px - dx * t, ey = py - dy * t;
    return std::sqrt(ex * ex + ey * ey);
}

}  // namespace

HICON makeTrayIcon(COLORREF color, int size) {
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof bi;
    bi.bV5Width = size;
    bi.bV5Height = -size;  // сверху вниз
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HDC dc = GetDC(nullptr);
    HBITMAP colorBmp =
        CreateDIBSection(dc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (!colorBmp) return LoadIcon(nullptr, IDI_APPLICATION);

    auto* px = static_cast<uint32_t*>(bits);
    const double r0 = GetRValue(color), g0 = GetGValue(color), b0 = GetBValue(color);
    const double pix = 1.0 / size;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const double u = (x + 0.5) * pix, v = (y + 0.5) * pix;
            const double bg = std::clamp(0.5 - roundedBox(u, v, 0.46, 0.2) / pix, 0.0, 1.0);
            // Перо: толстая линия по диагонали + кончик.
            const double body = std::clamp(0.5 - (segment(u, v, 0.33, 0.67, 0.70, 0.30) - 0.075) / pix, 0.0, 1.0);
            const double tip = std::clamp(0.5 - (segment(u, v, 0.25, 0.75, 0.31, 0.69) - 0.035) / pix, 0.0, 1.0);
            const double pen = std::max(body, tip) * bg;
            const double r = r0 * (1 - pen) + 255 * pen;
            const double g = g0 * (1 - pen) + 255 * pen;
            const double b = b0 * (1 - pen) + 255 * pen;
            const auto a = static_cast<uint32_t>(std::lround(bg * 255));
            px[y * size + x] = (a << 24) | (static_cast<uint32_t>(std::lround(r)) << 16) |
                               (static_cast<uint32_t>(std::lround(g)) << 8) | static_cast<uint32_t>(std::lround(b));
        }
    }

    std::vector<BYTE> maskBits(static_cast<size_t>(((size + 15) / 16) * 2 * size), 0);
    HBITMAP maskBmp = CreateBitmap(size, size, 1, 1, maskBits.data());

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = colorBmp;
    ii.hbmMask = maskBmp;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(colorBmp);
    DeleteObject(maskBmp);
    return icon ? icon : LoadIcon(nullptr, IDI_APPLICATION);
}
