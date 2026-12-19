#!/usr/bin/env python3
"""HiBy R1 port, phase 1 (VM test only): the shell assets for a 320x533 logical screen.

  r1assets.py --src PAYLOAD_SHELL_DIR --dst DIR --home STOCK_HOME_PNG

- copies a ByOS payload's shell/ folder (icons and .ov layers are size-independent);
- wall.raw: the default wallpaper rendered at 320x533 (tools/shell_assets.py default_wall);
- home.sig: 8 points (logical x, y, r, g, b, tolerance) of the R1 stock home screen, sampled from a
  480x800 screenshot at the panel pixel the library reads for each logical point (hm_scale.h:
  logical 2i -> panel 3i, 2i+1 -> 3i+2). The library checks them on its 1.5-down copy (frames[1]).
  Same generator as the payload's shell/r1/home.sig (tools/shell_assets.py r1_home_sig, whose points
  and format it uses); ByOS runs on the dark theme, so give it a dark-theme screenshot.
Needs Pillow.
"""
import argparse
import os
import shutil
import sys

W, H = 320, 533


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True)
    ap.add_argument("--dst", required=True)
    ap.add_argument("--home", required=True)
    a = ap.parse_args()
    if os.path.isdir(a.dst):
        shutil.rmtree(a.dst)
    shutil.copytree(a.src, a.dst)
    # the default wallpaper at the shell's size, from the same generator as the R3 II one
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
    import shell_assets
    shell_assets.default_wall(a.dst, H)
    if os.path.getsize(os.path.join(a.dst, "wall.raw")) != W * H * 2:
        raise SystemExit("wall.raw: wrong size")
    print(shell_assets.r1_home_sig(a.home, os.path.join(a.dst, "home.sig")).rstrip())


if __name__ == "__main__":
    main()
