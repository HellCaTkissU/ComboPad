#!/usr/bin/env python3
"""Рисует значки ComboPad без сторонних библиотек.

Запуск:  python tools/make_icon.py
Результат:
  ipad/ComboPad/Assets.xcassets/AppIcon.appiconset/AppIcon.png   значок iPad, 1024×1024, без прозрачности
  windows/res/ComboPad.ico                                        значок программы и установщика для Windows
  windows/res/logo.png                                            логотип 256×256 с прозрачностью
  setup/combopad.ico, setup/icon.png                              те же значок и логотип для установщика
"""
import math
import os
import struct
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, ".."))


def long_path(p):
    p = os.path.abspath(p)
    if os.name == "nt" and len(p) > 240 and not p.startswith("\\\\?\\"):
        return "\\\\?\\" + p  # длинные пути в Windows
    return p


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


TOP_LEFT = (30, 27, 75)       # #1E1B4B
BOTTOM_RIGHT = (8, 145, 178)  # #0891B2
WHITE = (255, 255, 255)
TABLET = (17, 24, 39)
STROKE = (125, 211, 252)


def render(size, rounded):
    """Пиксели RGBA построчно. rounded — скруглённый квадрат с прозрачными углами (Windows)."""
    pix = 1.0 / size
    # На маленьких значках линии толще, иначе они растворяются.
    k = max(1.0, 40.0 / size) if size < 40 else 1.0
    margin = 0.0 if size <= 32 else 0.02
    rows = []
    for y in range(size):
        row = bytearray()
        v = (y + 0.5) * pix
        for x in range(size):
            u = (x + 0.5) * pix
            c = mix(TOP_LEFT, BOTTOM_RIGHT, clamp((u + v) / 2))
            alpha = 1.0
            if rounded:
                alpha = cover(rbox_dist(u, v, 0.5, 0.5, 0.5 - margin, 0.5 - margin, 0.225), pix)

            # «Планшет»: скруглённый прямоугольник с рамкой.
            d = rbox_dist(u, v, 0.5, 0.53, 0.34, 0.27, 0.06)
            c = mix(c, TABLET, cover(d, pix) * 0.85)
            c = mix(c, WHITE, cover(abs(d) - 0.008 * k, pix) * 0.9)

            # Штрих на экране планшета: волна, которая заканчивается у кончика пера.
            fx = 0.60 + 0.06 * math.sin((u - 0.034) * 14)
            slope = 0.06 * 14 * math.cos((u - 0.034) * 14)
            dw = abs(v - fx) / math.sqrt(1 + slope * slope)
            if 0.24 < u < 0.565:
                c = mix(c, STROKE, cover(dw - 0.012 * k, pix))

            # Перо: корпус и кончик.
            body = seg_dist(u, v, 0.60, 0.60, 0.86, 0.20) - 0.045 * min(k, 1.4)
            tip = seg_dist(u, v, 0.565, 0.655, 0.60, 0.60) - 0.018 * k
            pen = max(cover(body, pix), cover(tip, pix))
            c = mix(c, WHITE, pen)
            row += bytes(int(round(ch)) for ch in c) + bytes([int(round(alpha * 255))])
        rows.append(bytes(row))
    return rows


def png_bytes(size, rows, alpha):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    if alpha:
        raw = b"".join(b"\x00" + r for r in rows)
        color_type = 6
    else:
        raw = b"".join(b"\x00" + bytes(b for i, b in enumerate(r) if i % 4 != 3) for r in rows)
        color_type = 2
    out = b"\x89PNG\r\n\x1a\n"
    out += chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, color_type, 0, 0, 0))
    out += chunk(b"IDAT", zlib.compress(raw, 9))
    out += chunk(b"IEND", b"")
    return out


def ico_bytes(images):
    """ICO из готовых PNG (Windows Vista+ понимает PNG внутри ICO для любых размеров)."""
    head = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries, blobs = b"", b""
    for size, data in images:
        dim = 0 if size >= 256 else size
        entries += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
        blobs += data
    return head + entries + blobs


def write(path, data):
    path = long_path(path)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)
    print("Записан:", os.path.relpath(path.replace("\\\\?\\", ""), ROOT))


def main():
    ipad = os.path.join(ROOT, "ipad", "ComboPad", "Assets.xcassets", "AppIcon.appiconset", "AppIcon.png")
    write(ipad, png_bytes(1024, render(1024, rounded=False), alpha=False))

    images = []
    for size in (16, 20, 24, 32, 40, 48, 64, 96, 128, 256):
        images.append((size, png_bytes(size, render(size, rounded=True), alpha=True)))
    write(os.path.join(ROOT, "windows", "res", "ComboPad.ico"), ico_bytes(images))
    write(os.path.join(ROOT, "windows", "res", "logo.png"), dict(images)[256])
    # копии для установщика (go:embed берёт файлы только из своей папки)
    write(os.path.join(ROOT, "setup", "combopad.ico"), ico_bytes(images))
    write(os.path.join(ROOT, "setup", "icon.png"), dict(images)[256])


if __name__ == "__main__":
    import sys
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    main()
