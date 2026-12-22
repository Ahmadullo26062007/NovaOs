#!/usr/bin/env python3
"""Draws the bitmaps of mgexplore.exe (Phase 9.11) as 24-bit BMP files.

  toolbar.bmp: 4 toolbar images of 16x16 (Up, Refresh, Details, About) on
               light grey (192,192,192), the toolbar's transparent colour;
  icons.bmp:   2 images of 16x16 (folder, file) on magenta (255,0,255),
               the colour given to ImageList_AddMasked.

usage: mk-explore-bmp.py <out-dir>
"""
import struct
import sys

GREY, MAGENTA = (192, 192, 192), (255, 0, 255)


def bmp(path, w, h, px):
    """px[y][x] = (r, g, b), y = 0 at the top."""
    stride = (w * 3 + 3) & ~3
    rows = b""
    for y in range(h - 1, -1, -1):                     # bottom-up
        row = b"".join(bytes((b, g, r)) for r, g, b in px[y])
        rows += row + b"\0" * (stride - len(row))
    info = struct.pack("<IiiHHIIiiII", 40, w, h, 1, 24, 0, len(rows), 2835, 2835, 0, 0)
    head = struct.pack("<2sIHHI", b"BM", 14 + len(info) + len(rows), 0, 0, 14 + len(info))
    with open(path, "wb") as f:
        f.write(head + info + rows)


def canvas(n, bg):
    return [[bg] * (16 * n) for _ in range(16)]


def rect(px, x0, y0, x1, y1, c):
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            px[y][x] = c


def toolbar(path):
    px = canvas(4, GREY)
    green, blue, black, white = (0, 140, 0), (0, 70, 200), (0, 0, 0), (255, 255, 255)
    for i in range(7):                                  # 0: Up (an arrow)
        rect(px, 7 - i, 2 + i, 8 + i, 2 + i, green)
    rect(px, 6, 9, 9, 14, green)
    for y in range(16):                                 # 1: Refresh (a ring)
        for x in range(16):
            d = (x - 7.5) ** 2 + (y - 7.5) ** 2
            if 20 <= d <= 42 and not (x > 9 and y < 6):
                px[y][16 + x] = blue
    rect(px, 32 + 1, 2, 32 + 14, 13, white)             # 2: Details (lines)
    for y in (4, 7, 10):
        rect(px, 32 + 3, y, 32 + 12, y, black)
    rect(px, 32 + 1, 2, 32 + 14, 2, black)
    for y in range(16):                                 # 3: About (an "i")
        for x in range(16):
            if (x - 7.5) ** 2 + (y - 7.5) ** 2 <= 56:
                px[y][48 + x] = blue
    rect(px, 48 + 7, 3, 48 + 8, 4, white)
    rect(px, 48 + 7, 6, 48 + 8, 12, white)
    bmp(path, 64, 16, px)


def icons(path):
    px = canvas(2, MAGENTA)
    yellow, dark, white, grey = (240, 200, 60), (150, 110, 20), (255, 255, 255), (90, 90, 90)
    rect(px, 1, 3, 6, 4, yellow)                        # 0: folder
    rect(px, 1, 5, 14, 13, yellow)
    rect(px, 1, 13, 14, 13, dark)
    rect(px, 16 + 3, 1, 16 + 12, 14, white)             # 1: file
    for y in range(1, 15):
        px[y][16 + 3] = px[y][16 + 12] = grey
    rect(px, 16 + 3, 1, 16 + 12, 1, grey)
    rect(px, 16 + 3, 14, 16 + 12, 14, grey)
    for y in (4, 7, 10):
        rect(px, 16 + 5, y, 16 + 10, y, grey)
    bmp(path, 32, 16, px)


if __name__ == "__main__":
    out = sys.argv[1]
    toolbar(out + "/toolbar.bmp")
    icons(out + "/icons.bmp")
