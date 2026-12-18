#!/usr/bin/env python3
"""Draws the launcher icon of the Online Music app (id "ytmusic") without a browser: the same
artwork as ICONS.ytmusic in theme/launcher_icons.js (five white sound-wave bars of irregular
heights on a blue-to-violet gradient), for when playwright-core is not available. Writes
shell/icons_png/ytmusic_{48,56,64}.png and shell/icons/ytmusic_{48,56,64}.ov.

The artwork is our own: no red, no circle and no play triangle, so it cannot be mistaken for
the logo of any third-party service.

The files in the repository come from theme/launcher_icons.js (iOS squircle mask, as every
other icon); this fallback uses a plain rounded rectangle, so its corners differ by a pixel.
Run with ~/hiby/venv/bin/python from the repository root."""
import math
import os
import struct
from PIL import Image, ImageDraw, ImageFilter

BAYER4 = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))
# gradient stops (offset, colour) and bars (centre x, height) on the 100-unit grid: keep in
# step with ICONS.ytmusic / YM_BARS in theme/launcher_icons.js
STOPS = ((0.0, (0x4b, 0x9b, 0xff)), (0.5, (0x58, 0x68, 0xf2)), (1.0, (0x6b, 0x34, 0xd6)))
BARS = ((24, 24), (37, 50), (50, 34), (63, 60), (76, 22))
BAR_W = 9
SHADOW = (0x1c, 0x0a, 0x66, 87)      # flood-opacity .34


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


def grad(t):
    for (o0, c0), (o1, c1) in zip(STOPS, STOPS[1:]):
        if t <= o1:
            k = (t - o0) / (o1 - o0)
            return [c0[i] + (c1[i] - c0[i]) * k for i in range(3)]
    return list(STOPS[-1][1])


def make_icon(size):
    S = 8
    n = 100 * S
    # rounded rectangle mask (close to the iOS squircle of the launcher)
    mask = Image.new("L", (n, n), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, n - 1, n - 1), radius=int(22.4 * S), fill=255)
    # vertical gradient + radial highlight near the top
    base = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    px = base.load()
    for y in range(n):
        c = grad(y / (n - 1))
        for x in range(n):
            dx, dy = (x / n - .5) / .78, (y / n - .1) / .78
            a = max(0.0, 1.0 - math.sqrt(dx * dx + dy * dy)) * 0.20
            px[x, y] = (int(c[0] * (1 - a) + 255 * a), int(c[1] * (1 - a) + 255 * a), int(c[2] * (1 - a) + 255 * a), 255)

    def bars(draw, dy, fill):
        for cx, h in BARS:
            draw.rounded_rectangle(((cx - BAR_W / 2) * S, (50 - h / 2 + dy) * S, (cx + BAR_W / 2) * S, (50 + h / 2 + dy) * S),
                                   radius=BAR_W / 2 * S, fill=fill)
    # soft shadow below the bars (light from above), then the bars
    sh = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    bars(ImageDraw.Draw(sh), 1.6, SHADOW)
    base.alpha_composite(sh.filter(ImageFilter.GaussianBlur(1.8 * S)))
    bars(ImageDraw.Draw(base), 0, (255, 255, 255, 255))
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
