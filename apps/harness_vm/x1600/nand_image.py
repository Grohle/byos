#!/usr/bin/env python3
"""Build a raw NAND image with the HiBy R3 II 2025 partition layout for the X1600 QEMU lab.

The image is only a container for *the user's own* stock/custom firmware dumps; never
commit it or any HiBy firmware. Partition offsets/sizes come from the connected unit's
/proc/mtd (2026-12-17). See README.md in this directory.

Example:
  python3 nand_image.py --out nand-r3ii.bin --ota kernel \
      --uboot ~/hiby/bootloader/mtd0_uboot.bin \
      --kernel /path/to/kernel.bin --rootfs /path/to/rootfs.squashfs \
      --userdata /path/to/userdata.img
"""
import argparse
import hashlib
import os
import sys

PARTITIONS = [
    ("uboot", 0x00000000, 0x00080000),
    ("kernel", 0x00080000, 0x00500000),
    ("rootfs", 0x00580000, 0x02D00000),
    ("kernel2", 0x03280000, 0x00500000),
    ("rootfs2", 0x03780000, 0x01800000),
    ("ota", 0x04F80000, 0x00080000),
    ("userdata", 0x05000000, 0x02D00000),
]
TOTAL = PARTITIONS[-1][1] + PARTITIONS[-1][2]
BY_NAME = {name: (off, size) for name, off, size in PARTITIONS}


def fill_ff(f, off, size):
    chunk = b"\xff" * (1024 * 1024)
    f.seek(off)
    left = size
    while left > 0:
        n = min(left, len(chunk))
        f.write(chunk[:n])
        left -= n


def write_partition(f, name, path, allow_shorter=True):
    off, size = BY_NAME[name]
    data = open(path, "rb").read()
    if len(data) > size:
        raise SystemExit(f"{name}: {path} is {len(data)} bytes > partition {size}")
    if not allow_shorter and len(data) != size:
        raise SystemExit(f"{name}: {path} must be exactly {size} bytes (got {len(data)})")
    f.seek(off)
    f.write(data)
    if len(data) < size:
        f.write(b"\xff" * (size - len(data)))
    h = hashlib.md5(data).hexdigest()
    print(f"{name:8s} off=0x{off:08x} size=0x{size:08x} wrote={len(data):8d} md5={h}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--ota", choices=["kernel", "kernel2"], default="kernel")
    for name, _, _ in PARTITIONS:
        if name != "ota":
            ap.add_argument("--" + name, metavar="FILE")
    args = ap.parse_args()

    with open(args.out, "wb") as f:
        f.truncate(TOTAL)
        for name, off, size in PARTITIONS:
            fill_ff(f, off, size)
        for name, _, _ in PARTITIONS:
            if name == "ota":
                continue
            path = getattr(args, name)
            if path:
                write_partition(f, name, path)
        # Stock bootmode.sh writes the 256-byte padded string at the start of mtd5.
        ota = f"ota:{args.ota}".encode("ascii")
        if len(ota) > 256:
            raise SystemExit("ota string too long")
        f.seek(BY_NAME["ota"][0])
        f.write(ota.ljust(256, b" "))
        print(f"ota      off=0x{BY_NAME['ota'][0]:08x} value={ota.decode()!r} (padded 256 B)")
    st = os.stat(args.out)
    print(f"wrote {args.out} ({st.st_size} bytes, logical; sparse/FF-filled partitions)")


if __name__ == "__main__":
    main()
