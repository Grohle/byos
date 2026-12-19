#!/usr/bin/env python3
"""ByOS theme for the HiBy R1 (V2.0): the R1 counterpart of build_theme.py (R3 II, theme3).

  python theme/build_theme_r1.py        builds theme/out_r1/ (not tracked by git)

The R1's dark theme is theme2 (theme1 is the light one; the installer sets the dark one, user.ini
0x1c = 1). Its stock UI is 480x800 and the home screen is layout/theme2/launcher/
hiby_launcher_apps.view: an hgl_view of 480x750 under the 50-px status bar (hglview_y 50) with six
tiles in a 2x3 grid, in view coordinates (panel = view + (0, 50)):

    launcher_apps_vg_player        Music          (0, 0)     240x246
    launcher_apps_vg_stream_media  Stream media   (240, 0)   240x246
    launcher_apps_vg_wireless      Wireless       (0, 246)   240x246
    launcher_apps_vg_ebook         Books          (240, 246) 240x246
    launcher_apps_vg_games         Games          (0, 492)   240x268
    launcher_apps_vg_sysset        System         (240, 492) 240x268

each with a 140x140 icon at (50, 28) and its label at (2, 174), plus three horizontal lines and one
vertical line. The stock icons are opaque (black corners) and drawn with "color_mode":"color_565";
ours have transparent corners and the mirror's are fully transparent, so the theme drops color_mode
from the six icons (the R3 II home has none: there HiBy blends the icons' alpha, checked on the player). The ByOS shell opens HiBy's apps by tapping these tiles (src/launcher_touch.inc.c,
logical pixels = panel / 1.5): Music at (80, 127) -> panel (120, 191) and Stream media at
(240, 127) -> panel (360, 191). That is why this theme keeps the stock GEOMETRY of every tile (unlike
the R3 II theme, which moves the tiles into a 4-column grid and a dock): only the look changes.

Written to theme/out_r1/ (paths relative to /usr/resource, like theme/out/):
  layout/theme2/launcher/hiby_launcher_apps.view   HiBy's home with our changes: the grid lines
                       hidden, the tiles without their own background, the icons without
                       color_mode, and our wallpaper behind them (imageview "hibymod_wallpaper",
                       zorder -20). It contains HiBy's text:
                       tools/make_payload.py --model r1 only ships it as a derive/ recipe.
  litegui/theme2/launcher/wallpaper.png   480x750, the "Aurora" wallpaper (or HIBY_WALLPAPER)
  litegui/theme2/launcher/<icon>.png      our icons at the stock size (140x140), same file names
                       (book, games, music, stream_media, sys_set, wireless, and *_s pressed).

The mirror home (theme/mirror_view.py, transparent icons) is made from these by make_payload.py,
which also takes the shell's home signature (shell/home.sig of the R1 payload) from them: home_sig()
below. The R1's stock home no longer looks like shell/r1/home.sig (sampled from the stock dark home)
once this theme is installed.

Needs YOUR unpacked R1 V2.0 root filesystem (HIBY_STOCK_ROOT_R1, default
~/hiby/r1v20/extracted/rootfs) and, for the icons, node + playwright-core (PWCORE), as build_theme.py.
"""
import os
import shutil
import subprocess
import sys

from PIL import Image, ImageOps

import viewlib as V
import wallpaper as WP

HERE = os.path.dirname(os.path.abspath(__file__))
STOCK_ROOT = os.environ.get("HIBY_STOCK_ROOT_R1", r"//wsl.localhost/Ubuntu/home/alber/hiby/r1v20/extracted/rootfs")
STOCK = os.path.join(STOCK_ROOT, "usr", "resource")
OUT = os.path.join(HERE, "out_r1")
VIEW = "layout/theme2/launcher/hiby_launcher_apps.view"
# the official R1 V2.0 file (tools/make_payload.py checks it again)
VIEW_STOCK = (5455, "8dabbc41e3bc9a46341e9ccfd7c30a06303789652a271b16ff8a156254c2a8fc")
TILES = ("player", "stream_media", "wireless", "ebook", "games", "sysset")
LINES = ("launcher_apps_iv_hor_line_1", "launcher_apps_iv_hor_line_2", "launcher_apps_iv_hor_line_3",
         "launcher_apps_iv_ver_line")
HOME_W, HOME_H = 480, 750          # the home view under the 50-px status bar
ICON = 140                         # the stock icons' size (kept: same positions in the tiles)


def home():
    import hashlib
    src = os.path.join(STOCK, *VIEW.split("/"))
    data = open(src, "rb").read()
    if (len(data), hashlib.sha256(data).hexdigest()) != VIEW_STOCK:
        sys.exit(f"ERROR: {src} is not the home screen of the official R1 V2.0 firmware")
    root = V.load(src)
    top = V.get(root, "viewgroup")
    if (V.get(top, "w"), V.get(top, "h"), V.get(top, "hglview_y")) != (HOME_W, HOME_H, 50):
        sys.exit("ERROR: unexpected R1 home view geometry")
    seen = set()
    for k, el in V.children(top):
        name = V.get(el, "name") or ""
        if name in LINES:
            V.set_(el, "visible", "hide")
            seen.add(name)
        elif name.startswith("launcher_apps_vg_"):
            app = name[len("launcher_apps_vg_"):]
            if V.find(el, "launcher_apps_iv_" + app) is None or V.find(el, "launcher_apps_tv_" + app) is None:
                sys.exit(f"ERROR: unexpected R1 home tile {name}")
            # no background of its own: the tile shows the wallpaper. x, y, w, h stay (tap targets)
            V.delete(el, "color"); V.delete(el, "focus_color")
            V.delete(V.find(el, "launcher_apps_iv_" + app), "color_mode")    # alpha (see above)
            seen.add(app)
    missing = (set(TILES) | set(LINES)) - seen
    if missing:
        sys.exit(f"ERROR: the R1 home view lacks {sorted(missing)}")
    wall = V.element("imageview", name="hibymod_wallpaper", img_path="launcher\\wallpaper.png",
                     img_focus_path="launcher\\wallpaper.png", zorder=-20, x=0, y=0)
    top.insert(0, ["imageview", wall])
    dst = os.path.join(OUT, *VIEW.split("/"))
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    V.save(dst, root)


def wallpaper(d):
    """480x750: the Aurora of the shell drawn at 320x500 and scaled by 1.5 (the R1 panel), or
    HIBY_WALLPAPER; dithered to RGB565 like the R3 II one."""
    if os.environ.get("HIBY_WALLPAPER"):
        im = ImageOps.fit(Image.open(os.environ["HIBY_WALLPAPER"]).convert("RGB"), (HOME_W, HOME_H), Image.LANCZOS)
    else:
        im = WP.aurora(HOME_H * 2 // 3).resize((HOME_W, HOME_H), Image.LANCZOS)
    WP.dither565(im).convert("RGB").save(os.path.join(d, "wallpaper.png"), optimize=True)


# The home screen of this theme as the shell sees it (logical 320x533, panel / 1.5): 8 points, six on
# our icons (upper left part: clear of the glyph, the rim and the rounded corner) and two on the
# wallpaper (between the tiles, clear of the labels). Format of shell/home.sig: "x y r g b tol".
TILE_ICONS = (("music", 0, 0), ("stream_media", 240, 0), ("wireless", 0, 246), ("book", 240, 246),
              ("games", 0, 492), ("sys_set", 240, 492))
SIG_POINTS = ((60, 69), (220, 69), (60, 233), (220, 233), (60, 397), (220, 397), (160, 200), (10, 500))
SIG_TOL = 24


def panel_of(v):
    """the panel row / column the display library reads for logical v (src/hm_scale.h hm_down_line)"""
    return (v >> 1) * 3 + (2 if v & 1 else 0)


def home_panel(launcher_dir):
    """480x800 picture of this theme's home under HiBy's status bar (rows 0-49 left black): the
    wallpaper at (0, 50) and each icon at its tile + (50, 28)."""
    c = Image.new("RGB", (HOME_W, 50 + HOME_H))
    c.paste(Image.open(os.path.join(launcher_dir, "wallpaper.png")).convert("RGB"), (0, 50))
    for n, x, y in TILE_ICONS:
        im = Image.open(os.path.join(launcher_dir, n + ".png")).convert("RGBA")
        c.paste(im, (x + 50, 50 + y + 28), im)
    return c


def home_sig(launcher_dir):
    """shell/home.sig for the R1 home with this theme (litegui/theme2/launcher of the theme)."""
    c = home_panel(launcher_dir)
    lines = []
    for i, (x, y) in enumerate(SIG_POINTS):
        X, Y = panel_of(x), panel_of(y)
        if i < len(TILE_ICONS):          # inside an opaque part of the icon, not on its glyph
            n, tx, ty = TILE_ICONS[i]
            ix, iy = X - tx - 50, Y - 50 - ty - 28
            px = Image.open(os.path.join(launcher_dir, n + ".png")).convert("RGBA").getpixel((ix, iy))
            if not (0 < ix < ICON and 0 < iy < ICON) or px[3] != 255 or min(px[:3]) > 200:
                raise SystemExit(f"internal: signature point {x},{y} is not on the opaque body of {n}.png")
        r, g, b = c.getpixel((X, Y))
        lines.append("%d %d %d %d %d %d\n" % (x, y, (r >> 3) * 255 // 31, (g >> 2) * 255 // 63, (b >> 3) * 255 // 31, SIG_TOL))
    return "".join(lines)


def icons(d):
    env = dict(os.environ, PWCORE=os.environ.get("PWCORE", ""), ICON_SET="r1", ICON_SIZE=str(ICON))
    subprocess.run(["node", os.path.join(HERE, "icons.js"), d], check=True, env=env, capture_output=True)
    for f in sorted(os.listdir(d)):
        if Image.open(os.path.join(d, f)).size != (ICON, ICON):
            sys.exit(f"ERROR: icon {f} is not {ICON}x{ICON}")


if __name__ == "__main__":
    if os.path.isdir(OUT):
        shutil.rmtree(OUT)
    d = os.path.join(OUT, "litegui", "theme2", "launcher")
    os.makedirs(d)
    icons(d)
    wallpaper(d)
    home()
    print("home signature (make_payload.py ships it as shell/home.sig):")
    print(home_sig(d), end="")
    n = sum(len(fs) for _dp, _dn, fs in os.walk(OUT))
    print(f"R1 theme: {n} files in {OUT}")
