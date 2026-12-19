#!/usr/bin/env python3
"""Replace the kernel partition of an S1 nand.bin in place (userdata and rootfs kept).

  setkernel.py NAND XIMAGE [--uboot MTD0]

Partition offset/size come from the mtd0 table (default R3 II: kernel @0x80000 +0x500000).
Used to run the same installed ByOS userdata on the stock kernel or on our own 4.4 build
(os/kernel44, agent K4). Emulator only.
"""
import argparse
import hashlib
import os

ap = argparse.ArgumentParser()
ap.add_argument("nand")
ap.add_argument("ximage")
ap.add_argument("--uboot", default=os.path.expanduser("~/hiby/bootloader/mtd0_uboot.bin"))
a = ap.parse_args()
off, size = 0x80000, 0x500000
try:
    raw = open(a.uboot, "rb").read()[0x5800:0x5800 + 8 + 7 * 0x30]
    if raw[:4] == b"nand":
        for i in range(int.from_bytes(raw[4:8], "little")):
            e = raw[8 + i * 0x30:8 + (i + 1) * 0x30]
            if e[:32].split(b"\0")[0] == b"kernel":
                size = int.from_bytes(e[32:36], "little")
                off = int.from_bytes(e[36:40], "little")
except OSError:
    pass
data = open(a.ximage, "rb").read()
if len(data) > size:
    raise SystemExit(f"{a.ximage}: {len(data)} > partition {size}")
with open(a.nand, "r+b") as f:
    f.seek(off)
    f.write(data + b"\xff" * (size - len(data)))
print(f"kernel @0x{off:x}: {a.ximage} {len(data)} B md5 {hashlib.md5(data).hexdigest()}")
