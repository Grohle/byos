#!/usr/bin/env python3
"""Draws the ytmusic launcher icon (same artwork as ICONS.ytmusic in theme/launcher_icons.js)
when playwright-core is not available, and writes shell/icons/ytmusic_{48,56,64}.ov.
Run with ~/hiby/venv/bin/python from the repository root."""
import math
import os
import struct
import sys
from PIL import Image, ImageDraw, ImageFilter

BAYER4 = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))


def rgb565_dither(img):
    w, h = img.size
    px = img.load()
    out = bytearray()
    for y in range(h):
        row = BAYER4[y & 3]
        for x in range(w):
            r, g, b, a = px[x, y]
            t = (row[x & 3] + .5) / 16

            def q(v, lv):
                f = v * lv / 255
                i = int(f)
                return min(lv, i + (1 if f - i > t else 0))
            out += struct.pack("<H", (q(r, 31) << 11) | (q(g, 63) << 5) | q(b, 31))
    return bytes(out)


def make_icon(size):
    S = 8
    n = 100 * S
    # rounded rectangle mask (close to the iOS squircle of the launcher)
    mask = Image.new("L", (n, n), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, n - 1, n - 1), radius=int(22.4 * S), fill=255)
    # vertical gradient + top highlight
    base = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    px = base.load()
    c0, c1 = (0xff, 0x6a, 0x6a), (0xb4, 0x00, 0x1e)
    for y in range(n):
        t = y / (n - 1)
        for x in range(n):
            fx, fy = x / n, y / n
            # radial highlight near the top
            dx, dy = (fx - .5) / .78, (fy - .1) / .78
            rad = max(0.0, 1.0 - math.sqrt(dx * dx + dy * dy))
            r = c0[0] + (c1[0] - c0[0]) * t
            g = c0[1] + (c1[1] - c0[1]) * t
            b = c0[2] + (c1[2] - c0[2]) * t
            a = rad * 0.22
            r = r * (1 - a) + 255 * a
            g = g * (1 - a) + 255 * a
            b = b * (1 - a) + 255 * a
            px[x, y] = (int(r), int(g), int(b), 255)
    # shadow layer for ring and triangle
    sh = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    dsh = ImageDraw.Draw(sh)
    cx = cy = 50 * S
    r = 30 * S
    w = 4.4 * S
    dsh.ellipse((cx - r - w / 2, cy - r - w / 2 + 1.6 * S, cx + r + w / 2, cy + r + w / 2 + 1.6 * S), outline=(74, 0, 16, 110), width=int(w))
    tri = [(42 * S, 34.8 * S + 1.6 * S), (67 * S, 50 * S + 1.6 * S), (42 * S, 65.2 * S + 1.6 * S)]
    dsh.polygon(tri, fill=(74, 0, 16, 110))
    sh = sh.filter(ImageFilter.GaussianBlur(1.6 * S))
    base.alpha_composite(sh)
    d = ImageDraw.Draw(base)
    d.ellipse((cx - r - w / 2, cy - r - w / 2, cx + r + w / 2, cy + r + w / 2), outline=(255, 255, 255, 255), width=int(w))
    d.ellipse((cx - 27.8 * S, cy - 27.8 * S, cx + 27.8 * S, cy + 27.8 * S), outline=(255, 255, 255, 55), width=int(0.8 * S))
    d.polygon([(42 * S, 34.8 * S), (67 * S, 50 * S), (42 * S, 65.2 * S)], fill=(255, 255, 255, 255), outline=(255, 255, 255, 255))
    base.putalpha(mask)
    return base.resize((size, size), Image.LANCZOS)


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out = os.path.join(root, "shell", "icons")
    png_dir = os.path.join(root, "shell", "icons_png")
    os.makedirs(out, exist_ok=True)
    os.makedirs(png_dir, exist_ok=True)
    for size in (48, 56, 64):
        img = make_icon(size)
        img.save(os.path.join(png_dir, f"ytmusic_{size}.png"))
        px = list(img.getdata())
        with open(os.path.join(out, f"ytmusic_{size}.ov"), "wb") as f:
            f.write(b"HMOV" + struct.pack("<HH", size, size) + rgb565_dither(img) + bytes(a for *_, a in px))
        print("ytmusic", size, "ok")


if __name__ == "__main__":
    main()
