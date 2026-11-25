#include "cursor.h"

#include <algorithm>

namespace {

// Рисует курсор на однотонном фоне и возвращает пиксели BGRA.
bool renderOn(HCURSOR cursor, int w, int h, uint32_t background, std::vector<uint32_t>& out) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return false;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp) {
        DeleteDC(dc);
        return false;
    }
    HGDIOBJ old = SelectObject(dc, bmp);
    auto* px = static_cast<uint32_t*>(bits);
    std::fill(px, px + static_cast<size_t>(w) * h, background);
    const BOOL ok = DrawIconEx(dc, 0, 0, cursor, w, h, 0, nullptr, DI_NORMAL);
    GdiFlush();
    out.assign(px, px + static_cast<size_t>(w) * h);
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
    return ok != FALSE;
}

}  // namespace

// Прозрачность вычисляется по двум отрисовкам — на чёрном и на белом фоне.
// Так одинаково обрабатываются цветные, монохромные и полупрозрачные курсоры.
bool extractCursor(HCURSOR cursor, CursorShape& out) {
    ICONINFO ii{};
    if (!cursor || !GetIconInfo(cursor, &ii)) return false;
    BITMAP bm{};
    int w = 0, h = 0;
    if (ii.hbmColor && GetObject(ii.hbmColor, sizeof bm, &bm)) {
        w = bm.bmWidth;
        h = bm.bmHeight;
    } else if (ii.hbmMask && GetObject(ii.hbmMask, sizeof bm, &bm)) {
        w = bm.bmWidth;
        h = bm.bmHeight / 2;  // у монохромного курсора маска AND и XOR одна под другой
    }
    out.hotX = static_cast<int>(ii.xHotspot);
    out.hotY = static_cast<int>(ii.yHotspot);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (w <= 0 || h <= 0 || w > 256 || h > 256) return false;

    std::vector<uint32_t> onBlack, onWhite;
    if (!renderOn(cursor, w, h, 0xFF000000u, onBlack) || !renderOn(cursor, w, h, 0xFFFFFFFFu, onWhite)) return false;

    out.width = w;
    out.height = h;
    out.bgra.resize(static_cast<size_t>(w) * h * 4);
    for (size_t i = 0; i < onBlack.size(); ++i) {
        const uint32_t b = onBlack[i], wh = onWhite[i];
        int alpha = 0;
        bool inverted = false;
        for (int c = 0; c < 3; ++c) {
            const int cb = static_cast<int>((b >> (8 * c)) & 0xFF);
            const int cw = static_cast<int>((wh >> (8 * c)) & 0xFF);
            if (cw < cb) inverted = true;  // пиксель «инверсии» (текстовый курсор) — рисуем чёрным
            alpha = std::max(alpha, 255 - (cw - cb));
        }
        uint8_t* p = &out.bgra[i * 4];
        if (inverted) {
            p[0] = p[1] = p[2] = 0;
            p[3] = 255;
            continue;
        }
        alpha = std::clamp(alpha, 0, 255);
        // На чёрном фоне результат уже равен «цвет × прозрачность» — это и есть premultiplied.
        p[0] = static_cast<uint8_t>(std::min<int>(b & 0xFF, alpha));
        p[1] = static_cast<uint8_t>(std::min<int>((b >> 8) & 0xFF, alpha));
        p[2] = static_cast<uint8_t>(std::min<int>((b >> 16) & 0xFF, alpha));
        p[3] = static_cast<uint8_t>(alpha);
    }
    return true;
}

void CursorTracker::reset() {
    lastCursor_ = nullptr;
    lastPt_ = {-100000, -100000};
    lastVisible_ = false;
    first_ = true;
}

CursorTracker::Update CursorTracker::poll(const RECT& target) {
    Update u;
    CURSORINFO ci{};
    ci.cbSize = sizeof ci;
    if (!GetCursorInfo(&ci)) return u;

    const LONG w = std::max<LONG>(target.right - target.left, 1);
    const LONG h = std::max<LONG>(target.bottom - target.top, 1);
    const bool inside = ci.ptScreenPos.x >= target.left && ci.ptScreenPos.x < target.right &&
                        ci.ptScreenPos.y >= target.top && ci.ptScreenPos.y < target.bottom;
    const bool visible = (ci.flags & CURSOR_SHOWING) != 0 && inside;

    if (first_ || visible != lastVisible_ || ci.ptScreenPos.x != lastPt_.x || ci.ptScreenPos.y != lastPt_.y) {
        u.posChanged = true;
        u.visible = visible;
        u.x = static_cast<float>(ci.ptScreenPos.x - target.left) / static_cast<float>(w);
        u.y = static_cast<float>(ci.ptScreenPos.y - target.top) / static_cast<float>(h);
        lastPt_ = ci.ptScreenPos;
        lastVisible_ = visible;
    }
    if (visible && ci.hCursor && (first_ || ci.hCursor != lastCursor_)) {
        if (extractCursor(ci.hCursor, u.shape)) u.shapeChanged = true;
        lastCursor_ = ci.hCursor;
    }
    first_ = false;
    return u;
}
