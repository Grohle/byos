#!/usr/bin/env python3
"""Draws icon.png of the package org.byos.onlinemusic.yt: five white sound-wave bars of
irregular heights on a blue-to-violet gradient, 128x128, opaque and full bleed as
docs/APP_FORMAT.md asks (the installer puts the launcher's rounded mask, gloss and border).

The artwork is our own: no red, no circle and no play triangle, so it cannot be mistaken for
the logo of any third-party service.

  ~/hiby/venv/bin/python apps/ytmusic/mkicon.py            -> apps/ytmusic/icon.png
  ~/hiby/venv/bin/python apps/ytmusic/mkicon.py OUT.png [SIZE]
Needs Pillow."""
import math
import os
import sys
from PIL import Image, ImageDraw, ImageFilter

# gradient stops (offset, colour) and bars (centre x, height) on a 100-unit grid
STOPS = ((0.0, (0x4b, 0x9b, 0xff)), (0.5, (0x58, 0x68, 0xf2)), (1.0, (0x6b, 0x34, 0xd6)))
BARS = ((24, 24), (37, 50), (50, 34), (63, 60), (76, 22))
BAR_W = 9
SHADOW = (0x1c, 0x0a, 0x66, 87)      # opacity .34


def grad(t):
    for (o0, c0), (o1, c1) in zip(STOPS, STOPS[1:]):
        if t <= o1:
            k = (t - o0) / (o1 - o0)
            return [c0[i] + (c1[i] - c0[i]) * k for i in range(3)]
    return list(STOPS[-1][1])


def make_icon(size):
    S = 8
    n = 100 * S
    # vertical gradient + a soft radial highlight near the top
    base = Image.new("RGBA", (n, n), (0, 0, 0, 255))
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
    return base.resize((size, size), Image.LANCZOS).convert("RGB")     # opaque: no alpha channel


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, "icon.png")
    size = int(sys.argv[2]) if len(sys.argv) > 2 else 128
    make_icon(size).save(out, optimize=True)
    print(out, size)


if __name__ == "__main__":
    main()
