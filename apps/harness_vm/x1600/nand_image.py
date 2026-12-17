#!/usr/bin/env python3
"""Build a raw NAND image with the HiBy R3 II (2025) / HiBy R1 X1600 partition layout.

The image is only a container for *the user's own* stock/custom firmware dumps; never
commit it or any HiBy firmware. Partition offsets/sizes are read from the supplied
mtd0 dump's table at 0x5800 ("nand" magic), so R3 II and R1 units with their own layout
work; the fallback table is the R3 II 128 MiB layout (uboot 512 KiB, kernel/rootfs
5+45 MiB, kernel2/rootfs2 5+24 MiB, ota 512 KiB, userdata 48 MiB). See README.md here.

Example:
  python3 nand_image.py --out nand-r3ii.bin --ota kernel \
      --uboot ~/hiby/bootloader/mtd0_uboot.bin \
      --kernel /path/to/kernel.bin --rootfs /path/to/rootfs.squashfs \
      --userdata /path/to/userdata.img
"""
import argparse
import hashlib
import mmap
import os
import sys

PARTITIONS = [
    ("uboot", 0x00000000, 0x00080000),
    ("kernel", 0x00080000, 0x00500000),
    ("rootfs", 0x00580000, 0x02D00000),
    ("kernel2", 0x03280000, 0x00500000),
    ("rootfs2", 0x03780000, 0x01800000),
    ("ota", 0x04F80000, 0x00080000),
    ("userdata", 0x05000000, 0x03000000),
]
# Fallback table (R3 II 2025). The authoritative layout is parsed from the
# supplied mtd0 dump at 0x5800 ("nand" table, 0x30-byte entries): HiBy models/units
# can differ in the last partitions (e.g. R1 reserves a 3 MiB hidden tail).
TABLE_OFFSET = 0x5800
TABLE_ENTRY = 0x30
# Real part is a 1 Gbit SPI NAND: 2048-byte pages, 64-byte OOB, 64 pages per
# 128 KiB erase block, 1024 blocks = 128 MiB of page data (OOB is kept in RAM
# by the QEMU model, so the backing image is the data area only). Pad the rest
# with 0xff so the image size selects the right part in the X1600 QEMU machine.
PART_END = PARTITIONS[-1][1] + PARTITIONS[-1][2]
TOTAL = 128 * 1024 * 1024
BY_NAME = {name: (off, size) for name, off, size in PARTITIONS}
NAND_BLOCK = 0x20000
NAND_PAGE = 2048
NAND_OOB = 64
NAND_PAGES_PER_BLOCK = NAND_BLOCK // NAND_PAGE
NAND_BLOCKS = TOTAL // NAND_BLOCK


def read_partition_table(uboot_path):
    """Parse the HiBy partition table at mtd0+0x5800 ("nand", count, 7×0x30 B).

    Entry: name[32], size (u32), offset (u32), then 8 more bytes. Returns
    [(name, offset, size), ...] or None when the dump has no such table.
    """
    try:
        with open(uboot_path, "rb") as f:
            f.seek(TABLE_OFFSET)
            raw = f.read(8 + 32 * TABLE_ENTRY)
    except OSError:
        return None
    if raw[:4] != b"nand" or len(raw) < 8:
        return None
    count = int.from_bytes(raw[4:8], "little")
    if count <= 0 or count > 32 or len(raw) < 8 + count * TABLE_ENTRY:
        return None
    parts, seen = [], set()
    for i in range(count):
        base = 8 + i * TABLE_ENTRY
        name = raw[base:base + 32].split(b"\0", 1)[0].decode("ascii", "replace")
        size = int.from_bytes(raw[base + 32:base + 36], "little")
        off = int.from_bytes(raw[base + 36:base + 40], "little")
        if not name or size == 0 or name in seen:
            return None
        seen.add(name)
        parts.append((name, off, size))
    return parts


def fill_ff(f, off, size):
    chunk = b"\xff" * (1024 * 1024)
    f.seek(off)
    left = size
    while left > 0:
        n = min(left, len(chunk))
        f.write(chunk[:n])
        left -= n


def write_partition(f, name, src, by_name=None, allow_shorter=True):
    off, size = (by_name or BY_NAME)[name]
    data = src if isinstance(src, (bytes, bytearray)) else open(src, "rb").read()
    label = name if isinstance(src, (bytes, bytearray)) else str(src)
    if len(data) > size:
        raise SystemExit(f"{label}: {len(data)} bytes > partition {size}")
    if not allow_shorter and len(data) != size:
        raise SystemExit(f"{label}: must be exactly {size} bytes (got {len(data)})")
    f.seek(off)
    f.write(data)
    if len(data) < size:
        f.write(b"\xff" * (size - len(data)))
    h = hashlib.md5(data).hexdigest()
    print(f"{name:8s} off=0x{off:08x} size=0x{size:08x} wrote={len(data):8d} md5={h}")


# ---- HiBy .upt (ISO 9660 + Rock Ridge) reader -----------------------------------------
# Pure stdlib: reads the ota_v0/ image list, verifies each chunk's MD5 chain and returns
# {img_type: (img_name, bytes)}. No HiBy firmware is stored here; the user supplies .upt.

def _iso_read_files(path):
    f = open(path, "rb")
    mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)

    def u16(o):
        return int.from_bytes(mm[o:o + 2], "little")

    pvd = mm[16 * 2048:17 * 2048]
    if pvd[1:6] != b"CD001":
        raise SystemExit(f"{path}: not an ISO 9660 .upt image")
    block = u16(16 * 2048 + 128)
    root = pvd[156:156 + 34]
    files = {}

    def rr_name(rec, su_off):
        i, parts = su_off, []
        while i + 4 <= len(rec):
            sig = rec[i:i + 2]
            ln = rec[i + 2]
            if ln == 0:
                i += 1
                continue
            if ln < 4 or i + ln > len(rec):
                break
            if sig == b"NM":
                flags = rec[i + 4]
                if not (flags & 0x06):
                    parts.append(rec[i + 5:i + ln])
            i += ln
        return b"".join(parts).decode("utf-8", "replace") if parts else None

    def walk(extent, length, prefix):
        base, end, off = extent * block, extent * block + length, extent * block
        while off < end:
            ln = mm[off]
            if ln == 0:
                off = (off // block + 1) * block
                continue
            rec = mm[off:off + ln]
            off += ln
            flags, nlen = rec[25], rec[32]
            ident = rec[33:33 + nlen]
            if ident in (b"\x00", b"\x01"):
                continue
            su_off = 33 + nlen + (1 if nlen % 2 == 0 else 0)
            name = rr_name(rec, su_off) or ident.decode("latin1").split(";")[0]
            if name in (".", ".."):
                continue
            dlen = int.from_bytes(rec[10:14], "little")
            dext = int.from_bytes(rec[2:6], "little") + rec[1]
            p = prefix + name
            if flags & 2:
                walk(dext, dlen, p + "/")
            else:
                files[p] = mm[dext * block:dext * block + dlen]
    walk(int.from_bytes(root[2:6], "little") + root[1],
         int.from_bytes(root[10:14], "little"), "")
    return files, mm, f


def read_upt_images(path):
    """Return {img_type: (img_name, bytes)} from a HiBy .upt container."""
    files, mm, f = _iso_read_files(path)
    try:
        if "ota_v0/ota_update.in" not in files:
            raise SystemExit(f"{path}: no ota_v0/ota_update.in")
        text = bytes(files["ota_v0/ota_update.in"]).decode("utf-8", "replace")
        imgs, cur = [], None
        for line in text.splitlines():
            line = line.strip()
            if "=" not in line:
                continue
            k, v = line.split("=", 1)
            if k == "img_type":
                cur = {"img_type": v}
                imgs.append(cur)
            elif cur is not None:
                cur[k] = v
        out = {}
        for im in imgs:
            typ = im.get("img_type", "")
            name, md5sum = im.get("img_name"), im.get("img_md5")
            if not name or not md5sum:
                continue
            manifest = bytes(files[f"ota_v0/ota_md5_{name}.{md5sum}"]).decode()
            hashes = [h for h in manifest.split() if h]
            data, prev = bytearray(), md5sum
            for i, h in enumerate(hashes):
                chunk = bytes(files[f"ota_v0/{name}.{i:04d}.{prev}"])
                if hashlib.md5(chunk).hexdigest() != h:
                    raise SystemExit(f"{path}: MD5 mismatch in chunk {i} of {name}")
                data += chunk
                prev = h
            if hashlib.md5(data).hexdigest() != md5sum:
                raise SystemExit(f"{path}: MD5 mismatch for image {name}")
            if im.get("img_size") and int(im["img_size"]) != len(data):
                raise SystemExit(f"{path}: size mismatch for {name}")
            out[typ] = (name, bytes(data))
        return out
    finally:
        mm.close()
        f.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--model", choices=["r3ii_2025", "r1"], default="r3ii_2025",
                    help="HiBy model the NAND image is for (the table itself is parsed from --uboot)")
    ap.add_argument("--ota", choices=["kernel", "kernel2"], default="kernel")
    ap.add_argument("--total-mib", type=int, default=128,
                    help="total flash data size in MiB (128 = 1 Gbit part)")
    ap.add_argument("--upt", metavar="FILE",
                    help="HiBy firmware .upt: extract its kernel and rootfs (MD5-verified)")
    for name, _, _ in PARTITIONS:
        if name != "ota":
            ap.add_argument("--" + name, metavar="FILE")
    args = ap.parse_args()
    total = args.total_mib * 1024 * 1024
    parts = list(PARTITIONS)
    layout = "fallback table"
    parsed = None
    if args.uboot:
        parsed = read_partition_table(args.uboot)
        if parsed:
            parts = parsed
            layout = "parsed from mtd0 @0x%x" % TABLE_OFFSET
    names = {name for name, _, _ in parts}
    required = ("uboot", "kernel", "rootfs", "kernel2", "rootfs2", "ota", "userdata")
    missing = [n for n in required if n not in names]
    if missing:
        raise SystemExit("mtd0 partition table is missing: " + ", ".join(missing))
    by_name = {name: (off, size) for name, off, size in parts}
    part_end = max(off + size for _, off, size in parts)
    if total < part_end:
        raise SystemExit("flash total %d MiB is smaller than the partition table (%d bytes)" %
                         (args.total_mib, part_end))
    upt = read_upt_images(args.upt) if args.upt else {}
    if upt:
        print("upt images:", ", ".join(f"{t}={n} ({len(d)} B)" for t, (n, d) in sorted(upt.items())))
    print(f"model: {args.model}; layout: {layout}"
          + (", " + ", ".join(f"{n}@{o:#x}+{s:#x}" for n, o, s in parts) if parsed else ""))

    with open(args.out, "wb") as f:
        f.truncate(total)
        fill_ff(f, 0, total)
        for name, _, _ in PARTITIONS:
            if name == "ota":
                continue
            path = getattr(args, name)
            if path:
                write_partition(f, name, path, by_name)
            elif name in upt:
                write_partition(f, name, upt[name][1], by_name)
        # Stock bootmode.sh writes the 256-byte padded string at the start of mtd5.
        ota = f"ota:{args.ota}".encode("ascii")
        if len(ota) > 256:
            raise SystemExit("ota string too long")
        f.seek(by_name["ota"][0])
        f.write(ota.ljust(256, b" "))
        print(f"ota      off=0x{by_name['ota'][0]:08x} value={ota.decode()!r} (padded 256 B)")
    st = os.stat(args.out)
    print(f"wrote {args.out} ({st.st_size} bytes = {args.total_mib} MiB, {NAND_PAGES_PER_BLOCK} pages/block, "
          f"{NAND_BLOCKS} blocks; FF-filled erased areas)")
    hdr = open(args.out, "rb").read(16)
    print("SPL header:", hdr.hex(" "), "magic", hdr[:8].hex(" "),
          "nand" if hdr[8] == 0 else "nor", "ppb=%d" % (hdr[10] * 32),
          "bpp=%d" % (hdr[11] * 1024), "spl_len=0x%x" % int.from_bytes(hdr[12:14], "little"))


if __name__ == "__main__":
    main()
