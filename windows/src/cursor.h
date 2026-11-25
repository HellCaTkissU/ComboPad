#pragma once
// Курсор Windows отдельно от видео: картинка (при смене) и положение (часто).
// На iPad курсор рисуется поверх видео, поэтому двигается без задержки кодирования.

#include <windows.h>

#include <cstdint>
#include <vector>

struct CursorShape {
    int width = 0;
    int height = 0;
    int hotX = 0;
    int hotY = 0;
    std::vector<uint8_t> bgra;  // premultiplied alpha
};

class CursorTracker {
public:
    struct Update {
        bool posChanged = false;
        float x = 0, y = 0;  // 0..1 внутри области
        bool visible = false;
        bool shapeChanged = false;
        CursorShape shape;
    };

    // Опрос состояния курсора относительно прямоугольника target.
    Update poll(const RECT& target);
    void reset();

private:
    HCURSOR lastCursor_ = nullptr;
    POINT lastPt_{-100000, -100000};
    bool lastVisible_ = false;
    bool first_ = true;
};

bool extractCursor(HCURSOR cursor, CursorShape& out);
