#!/usr/bin/env python3
"""Рисует значок приложения для iPad (1024×1024 PNG) без сторонних библиотек.

Запуск:  python tools/make_icon.py
Результат: ipad/ComboPad/Assets.xcassets/AppIcon.appiconset/AppIcon.png
"""
import math
import os
import struct
import zlib

SIZE = 1024
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.abspath(os.path.join(HERE, "..", "ipad", "ComboPad", "Assets.xcassets", "AppIcon.appiconset",
                                   "AppIcon.png"))
if os.name == "nt" and len(OUT) > 240:
    OUT = "\\\\?\\" + OUT  # длинные пути в Windows


def clamp(v, a=0.0, b=1.0):
    return a if v < a else b if v > b else v


def seg_dist(px, py, ax, ay, bx, by):
    dx, dy = bx - ax, by - ay
    t = clamp(((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy))
    ex, ey = px - ax - dx * t, py - ay - dy * t
    return math.hypot(ex, ey)


def rbox_dist(px, py, cx, cy, hw, hh, r):
    qx = abs(px - cx) - (hw - r)
    qy = abs(py - cy) - (hh - r)
    return math.hypot(max(qx, 0), max(qy, 0)) + min(max(qx, qy), 0) - r


def cover(d, pix):
    return clamp(0.5 - d / pix)


def mix(c1, c2, t):
    return tuple(a + (b - a) * t for a, b in zip(c1, c2))


def main():
    pix = 1.0 / SIZE
    top_left = (30, 27, 75)      # #1E1B4B
    bottom_right = (8, 145, 178)  # #0891B2
    white = (255, 255, 255)
    tablet_fill = (17, 24, 39)
    rows = []
    for y in range(SIZE):
        row = bytearray([0])  # тип фильтра PNG
        v = (y + 0.5) * pix
        for x in range(SIZE):
            u = (x + 0.5) * pix
            c = mix(top_left, bottom_right, clamp((u + v) / 2))

            # «Планшет»: скруглённый прямоугольник с рамкой.
            d = rbox_dist(u, v, 0.5, 0.53, 0.34, 0.27, 0.06)
            c = mix(c, tablet_fill, cover(d, pix) * 0.85)
            c = mix(c, white, cover(abs(d) - 0.008, pix) * 0.9)

            # Штрих на экране планшета: волна, которая заканчивается у кончика пера.
            fx = 0.60 + 0.06 * math.sin((u - 0.034) * 14)
            slope = 0.06 * 14 * math.cos((u - 0.034) * 14)
            dw = abs(v - fx) / math.sqrt(1 + slope * slope)
            if 0.24 < u < 0.565:
                c = mix(c, (125, 211, 252), cover(dw - 0.012, pix))

            # Перо: корпус и кончик.
            body = seg_dist(u, v, 0.60, 0.60, 0.86, 0.20) - 0.045
            tip = seg_dist(u, v, 0.565, 0.655, 0.60, 0.60) - 0.018
            pen = max(cover(body, pix), cover(tip, pix))
            c = mix(c, white, pen)

            row += bytes(int(round(ch)) for ch in c)
        rows.append(bytes(row))

    raw = b"".join(rows)

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 2, 0, 0, 0))  # RGB, без прозрачности
    png += chunk(b"IDAT", zlib.compress(raw, 9))
    png += chunk(b"IEND", b"")
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "wb") as f:
        f.write(png)
    print("Значок:", os.path.normpath(OUT))


if __name__ == "__main__":
    import sys
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    main()
