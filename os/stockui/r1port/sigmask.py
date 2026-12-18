#!/usr/bin/env python3
"""Find the shim's hiby_player entry points in another build of the player (HiBy R1 port).

  sigmask.py SHIM_C REF_PLAYER OTHER_PLAYER [WORDS]

For every { address, { 4 words } } signature of src/hibymod_disp.c (addresses of the R3 II v1.3
player, REF_PLAYER), takes WORDS (default 24) instruction words at that address in REF_PLAYER, masks
what moves between builds (lui/addiu/lw/sw immediates not on $sp, j/jal targets, branch offsets) and
searches OTHER_PLAYER's .text for that pattern. A unique hit is a CANDIDATE (verify the function
before using it: jump tables, callers, data it touches); data addresses come from the lui/addiu
pairs of the matched code. Prints the user's own binaries' offsets only; nothing is stored.
Result on R1 v1.6 vs R3 II v1.3 (2026-12): 31 of 34 unique; missing item_locked (not unique even in
the R3 II), peq_enable (no PEQ on the R1) and seek(ms).
"""
import re
import struct
import sys


def text_range(buf):
    # ELF32 LE section headers: find .text
    shoff, = struct.unpack_from("<I", buf, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", buf, 0x2E)
    sh = [struct.unpack_from("<IIIIIIIIII", buf, shoff + i * shentsize) for i in range(shnum)]
    stroff = sh[shstrndx][4]
    for s in sh:
        name = buf[stroff + s[0]:buf.index(b"\0", stroff + s[0])]
        if name == b".text":
            return s[4], s[4] + s[5], s[3] - s[4]      # file start, file end, vaddr - offset
    raise SystemExit("no .text")


def mask(w):
    op, rs = w >> 26, (w >> 21) & 31
    if op in (2, 3):
        return 0xFC000000
    if op == 0x0F:
        return 0xFFFF0000
    if op in (0x09, 0x23, 0x2B, 0x21, 0x25, 0x20, 0x24, 0x28, 0x29, 0x31, 0x39, 0x0D, 0x0C) and rs != 29:
        return 0xFFFF0000
    if op in (1, 4, 5, 6, 7):
        return 0xFFFF0000
    return 0xFFFFFFFF


def find(buf, rng, words):
    ms = [mask(w) for w in words]
    want = [w & m for w, m in zip(words, ms)]
    hits = []
    for o in range(rng[0], rng[1] - 4 * len(words), 4):
        if all((struct.unpack_from("<I", buf, o + 4 * i)[0] & ms[i]) == want[i] for i in range(len(words))):
            hits.append(o)
            if len(hits) > 3:
                break
    return hits


def main():
    src, refp, othp = sys.argv[1:4]
    n = int(sys.argv[4]) if len(sys.argv) > 4 else 24
    ref, oth = open(refp, "rb").read(), open(othp, "rb").read()
    r0, r1, rb = text_range(ref)
    o0, o1, ob = text_range(oth)
    sigs = re.findall(r"\{ (0x[0-9a-f]{6}),(?: 0x[0-9a-f]{2},)? \{ (0x[0-9a-f]{8}), (0x[0-9a-f]{8}), "
                      r"(0x[0-9a-f]{8}), (0x[0-9a-f]{8}) \}", open(src).read())
    uniq = 0
    for a, *w4 in sigs:
        va = int(a, 16)
        off = va - rb
        if ref[off:off + 16] != b"".join(struct.pack("<I", int(x, 16)) for x in w4):
            print(a, "does not match REF_PLAYER (wrong reference build?)")
            continue
        words = struct.unpack_from("<%dI" % n, ref, off)
        hr, ho = find(ref, (r0, r1), words), find(oth, (o0, o1), words)
        u = len(hr) == 1 and len(ho) == 1
        uniq += u
        print(a, "->", ", ".join(hex(h + ob) for h in ho) or "-", "(unique)" if u else "")
    print(f"unique: {uniq} of {len(sigs)} ({n}-word windows)")


if __name__ == "__main__":
    main()
