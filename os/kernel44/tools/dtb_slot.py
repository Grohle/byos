#!/usr/bin/env python3
"""The empty device-tree slot of a publishable ByOS kernel (profile k4-cpufreq-nodtb).

The kernel we publish carries no device tree: HiBy's own DTB is not ours to distribute. The
kernel is built without CONFIG_BUILTIN_DTB and with CONFIG_MIPS_RAW_APPENDED_DTB: at boot
head.S looks for a DTB at __appended_dtb, which is exactly where vmlinux.bin ends, and hands
it to prom_init as UHI arguments (a0 = -2, a1 = the DTB).

This tool makes the gzip'd vmlinux.bin of the xImage so that the DTB can be put there later
without recompressing anything:

    deflate(vmlinux.bin) ending with a full flush (byte-aligned, not final)
    + one final *stored* deflate block of SLOT zero bytes
    + gzip CRC32 and ISIZE

Decompressed, that is vmlinux.bin followed by SLOT bytes at __appended_dtb. The Patcher
(tools/byos_kernel.py, and its twin in the apps) writes the user's own DTB from their stock
kernel into the stored block in place, then fixes the gzip CRC32 and the uImage CRCs: the
image size and the IMAGESIZE the Ingenic loader was linked with stay the same.

  dtb_slot.py make --nm NM --vmlinux vmlinux VMLINUX_BIN OUT_GZ   (called by the zcompressed Makefile)
  dtb_slot.py check XIMAGE                                          (the slot is there and empty; no DTB anywhere)
"""
import argparse
import re
import struct
import subprocess
import sys
import zlib

SLOT = 32768                   # the stock DTB is 15,833 bytes
GZ_HEADER = b"\x1f\x8b\x08\x00" + b"\0\0\0\0" + b"\x02\x03"   # no name, mtime 0: reproducible
FDT_MAGIC = b"\xd0\x0d\xfe\xed"


def symbols(nm, vmlinux, names):
    out = subprocess.run([nm, vmlinux], check=True, capture_output=True, text=True).stdout
    found = {}
    for line in out.splitlines():
        p = line.split()
        if len(p) == 3 and p[2] in names:
            found[p[2]] = int(p[0][-8:], 16)
    missing = set(names) - set(found)
    if missing:
        sys.exit("dtb_slot: symbols not found in vmlinux: " + ", ".join(sorted(missing)))
    return found


def make(data):
    c = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
    body = c.compress(data) + c.flush(zlib.Z_FULL_FLUSH)        # byte-aligned, last block not final
    if not body.endswith(b"\x00\x00\xff\xff"):
        sys.exit("dtb_slot: unexpected deflate flush")
    body += b"\x01" + struct.pack("<HH", SLOT, SLOT ^ 0xFFFF) + bytes(SLOT)   # BFINAL=1, stored
    raw = data + bytes(SLOT)
    return GZ_HEADER + body + struct.pack("<II", zlib.crc32(raw) & 0xFFFFFFFF, len(raw) & 0xFFFFFFFF)


def check(img):
    """Returns (gzip offset, slot offset) of a publishable image; exits on any problem."""
    if img[:4] != b"\x27\x05\x19\x56":
        sys.exit("dtb_slot: not a uImage")
    g = img.find(GZ_HEADER, 64)
    if g < 0:
        sys.exit("dtb_slot: no ByOS gzip payload (built without the slot?)")
    d = zlib.decompressobj(-15)
    raw = d.decompress(img[g + 10:])
    if not d.eof:
        sys.exit("dtb_slot: the gzip payload is cut short")
    end = len(img) - len(d.unused_data)                      # end of the deflate data
    crc, isize = struct.unpack("<II", img[end:end + 8])
    if crc != zlib.crc32(raw) & 0xFFFFFFFF or isize != len(raw) & 0xFFFFFFFF:
        sys.exit("dtb_slot: gzip CRC/size mismatch")
    s = end - SLOT
    if img[s - 5:s] != b"\x01" + struct.pack("<HH", SLOT, SLOT ^ 0xFFFF):
        sys.exit("dtb_slot: no device-tree slot at the end of the payload")
    if any(img[s:end]) or any(raw[-SLOT:]):
        sys.exit("dtb_slot: the device-tree slot is not empty")
    for name, blob in (("image", img), ("decompressed kernel", raw)):
        hits = [m.start() for m in re.finditer(re.escape(FDT_MAGIC), blob)]
        if hits:
            sys.exit(f"dtb_slot: FDT magic in the {name} at {[hex(h) for h in hits[:5]]}")
    return g, s, len(raw)


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    m = sub.add_parser("make")
    m.add_argument("--nm", required=True)
    m.add_argument("--vmlinux", required=True)
    m.add_argument("vmlinux_bin")
    m.add_argument("out_gz")
    c = sub.add_parser("check")
    c.add_argument("ximage")
    a = ap.parse_args()
    if a.cmd == "make":
        data = open(a.vmlinux_bin, "rb").read()
        sym = symbols(a.nm, a.vmlinux, ("_text", "__appended_dtb"))
        # the slot must land exactly where head.S looks (CONFIG_MIPS_RAW_APPENDED_DTB)
        if sym["__appended_dtb"] - sym["_text"] != len(data):
            sys.exit(f"dtb_slot: vmlinux.bin is {len(data)} bytes but __appended_dtb is at "
                     f"_text + {sym['__appended_dtb'] - sym['_text']}")
        gz = make(data)
        open(a.out_gz, "wb").write(gz)
        print(f"dtb_slot: vmlinux.bin {len(data)} B + {SLOT} B slot at 0x{sym['__appended_dtb']:08x} -> {len(gz)} B gzip")
    else:
        g, s, n = check(open(a.ximage, "rb").read())
        print(f"dtb_slot: {a.ximage}: gzip at +0x{g:x}, empty {SLOT} B slot at +0x{s:x}, kernel {n - SLOT} B; "
              "no FDT magic in the image or in the decompressed kernel")


if __name__ == "__main__":
    main()
