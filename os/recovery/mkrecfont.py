#!/usr/bin/env python3
"""mkrecfont.py - writes recovery_font.h, the 1-bit fonts baked into byosrecovery.

Why baked: the recovery menu must draw when the data partition, the installation or HiBy's own
font files are damaged, so it may not open any font at run time.

Sources: three Linux console fonts of the Debian/Ubuntu package console-setup-linux, which are
builds of Terminus Font (SIL Open Font License 1.1, Copyright (c) 2010 Dimitar Toshkov Zhekov,
Reserved Font Name "Terminus Font"):
    Uni2-Terminus16.psf.gz          8x16 regular   (rows, values, hints)
    Uni2-TerminusBold16.psf.gz      8x16 bold      (section heads, long titles)
    Uni2-TerminusBold24x12.psf.gz   12x24 bold     (titles)
The output is a subset plus four glyphs drawn here (check mark, power symbol and the two
triangles that name the keys), so it is a modified version: it is not called "Terminus Font"
anywhere in the product.

Use (WSL):  python3 os/recovery/mkrecfont.py [--fonts /usr/share/consolefonts] [-o os/recovery/recovery_font.h]
The script only reads the three font files and writes the header. Same input, same output.
"""
import argparse
import gzip
import hashlib
import os
import struct
import sys

SRC16 = "Uni2-Terminus16.psf.gz"
SRC16B = "Uni2-TerminusBold16.psf.gz"
SRC24B = "Uni2-TerminusBold24x12.psf.gz"

# What the screens can show. Spanish and English are the two languages of the menu today; the
# rest of the Latin, Polish and Cyrillic letters are here so that a version name, an image label
# or a log line written in another language of the product still draws (fr, de, it, pl, ru, uk).
LATIN = list(range(32, 127)) + list(range(0xA1, 0x100))
LATIN_EXT = [ord(c) for c in "ĄąĆćĘęŁłŃńŚśŹźŻżŒœŠšŽžŸĞğİıŞş"]
CYRILLIC = list(range(0x400, 0x460)) + [0x490, 0x491]
# dashes, quotes, bullet, ellipsis, single guillemets, double bar (the pause sign), euro
PUNCT = [0x2010, 0x2013, 0x2014, 0x2016, 0x2018, 0x2019, 0x201A, 0x201C, 0x201D, 0x201E,
         0x2022, 0x2026, 0x2039, 0x203A, 0x20AC]
# arrows and the triangles used as key names (play, previous, next, wheel)
SYMBOLS = [0x2190, 0x2191, 0x2192, 0x2193, 0x2500, 0x2502, 0x2588, 0x2591, 0x2592, 0x25A0,
           0x25B2, 0x25B6, 0x25BC, 0x25C0, 0x25CF]
CHECK, POWER = 0x2713, 0x23FB      # not in the console fonts: drawn below
# The console fonts answer U+25B6 and U+25C0 with their arrow glyphs (an approximation that is
# fine on a text console). Here they are the names of the play, previous and next keys, which
# carry triangles on the player, so they are drawn below as triangles.
PLAY, BACK = 0x25B6, 0x25C0

SET16 = sorted(set(LATIN + LATIN_EXT + CYRILLIC + PUNCT + SYMBOLS))
# titles: letters and the little punctuation a title can have (48 bytes a glyph, so a smaller set)
SET24 = sorted(set(LATIN + LATIN_EXT + CYRILLIC + [0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D,
                                                   0x2026, 0x203A, 0x25B6, 0x25C0]))

# Hand-made glyphs, one string per pixel row ('#' = ink). 8x16 regular; the bold one is the
# same shape smeared one pixel to the right, as Terminus does for its own bold.
CHECK_8 = [
    "........", "........", "........", "........",
    ".......#", "......#.", "......#.", ".....#..",
    ".....#..", "#...#...", ".#..#...", "..##....",
    "...#....", "........", "........", "........",
]
POWER_8 = [
    "........", "........", "...#....", "...#....",
    ".#.#.#..", "#..#..#.", "#..#..#.", "#.....#.",
    "#.....#.", "#.....#.", ".#...#..", "..###...",
    "........", "........", "........", "........",
]
PLAY_8 = [
    "........", "........", "........", ".#......",
    ".##.....", ".###....", ".####...", ".#####..",
    ".####...", ".###....", ".##.....", ".#......",
    "........", "........", "........", "........",
]
PLAY_12 = [
    "............", "............", "............", "............",
    "............", ".#..........", ".##.........", ".###........",
    ".####.......", ".#####......", ".######.....", ".#######....",
    ".######.....", ".#####......", ".####.......", ".###........",
    ".##.........", ".#..........", "............", "............",
    "............", "............", "............", "............",
]
CHECK_12 = [
    "............", "............", "............", "............",
    "............", "............", "..........##", ".........##.",
    ".........##.", "........##..", "........##..", ".......##...",
    ".......##...", "##....##....", ".##...##....", "..##.##.....",
    "...####.....", "....##......", "............", "............",
    "............", "............", "............", "............",
]
POWER_12 = [
    "............", "............", "............", ".....##.....",
    ".....##.....", ".....##.....", "..##.##.##..", ".##..##..##.",
    "##...##...##", "##...##...##", "##...##...##", "##........##",
    "##........##", "##........##", "##........##", ".##......##.",
    "..##....##..", "...######...", "....####....", "............",
    "............", "............", "............", "............",
]


def load_psf(path):
    """Returns (width, height, glyph bytes list, {code point: glyph index})."""
    data = (gzip.open if path.endswith(".gz") else open)(path, "rb").read()
    if data[:2] == b"\x36\x04":                       # PSF1: always 8 pixels wide
        mode, h = data[2], data[3]
        n = 512 if mode & 1 else 256
        glyphs = [data[4 + i * h:4 + (i + 1) * h] for i in range(n)]
        uni = {}
        if mode & 2:                                  # Unicode table: uint16 per glyph, end 0xFFFF
            p = 4 + n * h
            for i in range(n):
                while True:
                    (u,) = struct.unpack_from("<H", data, p)
                    p += 2
                    if u == 0xFFFF:
                        break
                    if u != 0xFFFE:
                        uni.setdefault(u, i)
        return 8, h, glyphs, uni
    magic, _ver, hs, flags, n, cb, h, w = struct.unpack_from("<8I", data)
    if magic != 0x864AB572:
        raise SystemExit(path + ": not a PSF font")
    glyphs = [data[hs + i * cb:hs + (i + 1) * cb] for i in range(n)]
    uni = {}
    if flags & 1:
        p = hs + n * cb
        for i in range(n):
            while data[p] != 0xFF:
                if data[p] == 0xFE:                   # start of a sequence: not a single code point
                    p += 1
                    continue
                b = data[p]
                ln = 1 if b < 0x80 else 2 if b < 0xE0 else 3 if b < 0xF0 else 4
                uni.setdefault(ord(data[p:p + ln].decode("utf-8")), i)
                p += ln
            p += 1
    return w, h, glyphs, uni


def art(rows, width, bold=False, mirror=False):
    """ASCII art -> glyph bytes, most significant bit = leftmost pixel."""
    nbytes = (width + 7) // 8
    out = bytearray()
    for r in rows:
        if mirror:
            r = r[::-1]
        if len(r) != width:
            raise SystemExit("hand-made glyph: a row is not %d wide" % width)
        v = 0
        for i, c in enumerate(r):
            if c == "#":
                v |= 1 << (nbytes * 8 - 1 - i)
                if bold and i + 1 < width:
                    v |= 1 << (nbytes * 8 - 2 - i)
        out += v.to_bytes(nbytes, "big")
    return bytes(out)


def table(name, cps, font, extra, size):
    w, h, glyphs, uni = font
    lines, kept = [], []
    for c in cps:
        if c in extra:
            g = extra[c]
        elif c in uni:
            g = glyphs[uni[c]]
        elif c < 128:
            g = glyphs[c]
        else:
            continue                                  # not in this font: the menu draws '?'
        if len(g) != size:
            raise SystemExit("%s: glyph U+%04X has %d bytes, wanted %d" % (name, c, len(g), size))
        kept.append(c)
        lines.append("    {" + ",".join("0x%02x" % b for b in g) + "},  /* U+%04X */" % c)
    return kept, lines


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--fonts", default="/usr/share/consolefonts")
    ap.add_argument("-o", "--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "recovery_font.h"))
    a = ap.parse_args()
    paths = [os.path.join(a.fonts, n) for n in (SRC16, SRC16B, SRC24B)]
    for p in paths:
        if not os.path.exists(p):
            raise SystemExit("missing %s (Debian/Ubuntu: apt install console-setup-linux)" % p)
    r16, b16, b24 = (load_psf(p) for p in paths)
    if (r16[0], r16[1]) != (8, 16) or (b16[0], b16[1]) != (8, 16) or (b24[0], b24[1]) != (12, 24):
        raise SystemExit("unexpected glyph sizes in the source fonts")

    # the triangles are solid shapes: the same in regular and bold
    x16 = {CHECK: art(CHECK_8, 8), POWER: art(POWER_8, 8), PLAY: art(PLAY_8, 8), BACK: art(PLAY_8, 8, mirror=True)}
    x16b = {CHECK: art(CHECK_8, 8, True), POWER: art(POWER_8, 8, True), PLAY: x16[PLAY], BACK: x16[BACK]}
    x24 = {CHECK: art(CHECK_12, 12), POWER: art(POWER_12, 12), PLAY: art(PLAY_12, 12), BACK: art(PLAY_12, 12, mirror=True)}
    cps16 = sorted(set(SET16 + [CHECK, POWER]))
    cps24 = sorted(set(SET24 + [CHECK, POWER]))
    k16, l16 = table("regular 16", cps16, r16, x16, 16)
    k16b, l16b = table("bold 16", cps16, b16, x16b, 16)
    if k16 != k16b:                                   # one code point list serves both weights
        raise SystemExit("the regular and bold 8x16 fonts do not cover the same code points")
    k24, l24 = table("bold 24", cps24, b24, x24, 48)

    sha = lambda p: hashlib.sha256(open(p, "rb").read()).hexdigest()
    out = [
        "/* recovery_font.h - generated by mkrecfont.py, do not edit.",
        " *",
        " * 1-bit fonts for byosrecovery: 8x16 regular and bold, 12x24 bold. Each glyph row is stored",
        " * most significant bit first (8x16: one byte a row; 12x24: two bytes a row, 12 bits used).",
        " * The code point lists are sorted, so the menu finds a glyph by binary search.",
        " *",
        " * Derived from Terminus Font, Copyright (c) 2010 Dimitar Toshkov Zhekov, with Reserved Font",
        " * Name \"Terminus Font\", licensed under the SIL Open Font License, Version 1.1",
        " * (https://scripts.sil.org/OFL). This subset adds four glyphs of its own (U+2713, U+23FB,",
        " * U+25B6, U+25C0) and is therefore a modified version: it is not named \"Terminus Font\".",
        " * Source files (console-setup-linux), SHA-256:",
    ]
    for p in paths:
        out.append(" *   %s  %s" % (sha(p), os.path.basename(p)))
    out += [
        " */",
        "#ifndef RECOVERY_FONT_H",
        "#define RECOVERY_FONT_H",
        "#define RF_N16 %d" % len(k16),
        "static const unsigned short rf_cp16[RF_N16] = {",
    ]
    for i in range(0, len(k16), 16):
        out.append("    " + ", ".join("0x%04X" % c for c in k16[i:i + 16]) + ",")
    out += ["};", "static const unsigned char rf_r16[RF_N16][16] = {"] + l16
    out += ["};", "static const unsigned char rf_b16[RF_N16][16] = {"] + l16b
    out += ["};", "#define RF_N24 %d" % len(k24), "static const unsigned short rf_cp24[RF_N24] = {"]
    for i in range(0, len(k24), 16):
        out.append("    " + ", ".join("0x%04X" % c for c in k24[i:i + 16]) + ",")
    out += ["};", "static const unsigned char rf_b24[RF_N24][48] = {"] + l24
    out += ["};", "#endif"]
    with open(a.out, "w", newline="\n", encoding="ascii") as f:
        f.write("\n".join(out) + "\n")
    missing16 = [c for c in cps16 if c not in k16]
    missing24 = [c for c in cps24 if c not in k24]
    print("8x16: %d glyphs (regular and bold), %d bytes" % (len(k16), len(k16) * 34))
    print("12x24 bold: %d glyphs, %d bytes" % (len(k24), len(k24) * 50))
    if missing16 or missing24:
        print("not in the source fonts (the menu would draw '?'): 8x16 %s; 12x24 %s" % (
            " ".join("U+%04X" % c for c in missing16) or "-", " ".join("U+%04X" % c for c in missing24) or "-"))
    print("written:", a.out)


if __name__ == "__main__":
    sys.exit(main())
