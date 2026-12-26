#!/usr/bin/env python3
"""The two lines hibyboot shows under the start animation during a first installation:
overlay/usr/share/hibyos/install.png (drawn over black; src/hibyboot.c adds the progress bar).
English only: on a first installation the player has no language yet.
Usage: python theme/installcap.py"""
import os
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "overlay", "usr", "share", "hibyos", "install.png")
FONT = os.path.join(HERE, "fonts", "Inter-SemiBold.ttf")
W, H, S = 280, 46, 4            # drawn four times larger, then reduced

im = Image.new("L", (W * S, H * S), 0)
d = ImageDraw.Draw(im)
for text, size, y, grey in (("Installing ByOS", 17, 13, 240), ("Please don\u2019t switch it off", 13, 36, 142)):
    d.text((W * S // 2, y * S), text, font=ImageFont.truetype(FONT, size * S), fill=grey, anchor="mm")
im.resize((W, H), Image.LANCZOS).save(OUT, optimize=True)
print(os.path.getsize(OUT), "bytes")
