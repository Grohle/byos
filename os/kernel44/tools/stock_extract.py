#!/usr/bin/env python3
"""Take an X1600 xImage apart: its uImage header, the gzip'd kernel and the
built-in device tree (CONFIG_BUILTIN_DTB).

  stock_extract.py --ximage XIMAGE [--dtb OUT.dtb] [--vmlinux OUT.bin]
                   [--check-dtb REFERENCE.dtb]

--ximage also accepts a HiBy .upt (the kernel image is read from its ota_v0/
chunks, MD5-verified). Nothing is written into the repository: the DTB is
derived from the user's own firmware and stays on the user's machine.

xImage layout (what the HiBy SPL loads at 0x80F00000): 64-byte U-Boot legacy
header (type kernel, compression none, load = entry = 0x80F00000), then the
self-decompressing zImage (Ingenic stub + gzip'd vmlinux.bin). The DTB sits
inside vmlinux.bin (__dtb_start), found by its 0xd00dfeed magic.
"""
import argparse, hashlib, mmap, re, struct, sys, zlib


def read_upt_kernel(path):
    """Minimal ISO 9660 + Rock Ridge reader for HiBy .upt: returns the xImage."""
    f = open(path, "rb")
    mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    block = int.from_bytes(mm[16 * 2048 + 128:16 * 2048 + 130], "little")
    if mm[16 * 2048 + 1:16 * 2048 + 6] != b"CD001":
        sys.exit(f"{path}: not an ISO 9660 .upt")
    files = {}

    def name_of(rec, su):
        out, i = [], su
        while i + 4 <= len(rec):
            ln = rec[i + 2]
            if ln < 4 or i + ln > len(rec):
                break
            if rec[i:i + 2] == b"NM" and not (rec[i + 4] & 6):
                out.append(rec[i + 5:i + ln])
            i += ln
        return b"".join(out).decode() if out else None

    def walk(ext, length, prefix):
        off, end = ext * block, ext * block + length
        while off < end:
            ln = mm[off]
            if ln == 0:
                off = (off // block + 1) * block
                continue
            rec = mm[off:off + ln]
            off += ln
            nlen = rec[32]
            ident = rec[33:33 + nlen]
            if ident in (b"\0", b"\1"):
                continue
            nm = name_of(rec, 33 + nlen + (0 if nlen % 2 else 1)) or ident.decode("latin1").split(";")[0]
            dext = int.from_bytes(rec[2:6], "little") + rec[1]
            dlen = int.from_bytes(rec[10:14], "little")
            if rec[25] & 2:
                walk(dext, dlen, prefix + nm + "/")
            else:
                files[prefix + nm] = (dext * block, dlen)
    root = mm[16 * 2048 + 156:16 * 2048 + 190]
    walk(int.from_bytes(root[2:6], "little") + root[1], int.from_bytes(root[10:14], "little"), "")
    get = lambda p: bytes(mm[files[p][0]:files[p][0] + files[p][1]])
    text = get("ota_v0/ota_update.in").decode()
    cur = {}
    for line in text.splitlines():
        k, _, v = line.strip().partition("=")
        if k == "img_type":
            cur = {"type": v}
        cur[k] = v
        if cur.get("type") == "kernel" and "img_name" in cur and "img_md5" in cur:
            name, md5 = cur["img_name"], cur["img_md5"]
            hashes = get(f"ota_v0/ota_md5_{name}.{md5}").decode().split()
            data, prev = b"", md5
            for i, h in enumerate(hashes):
                c = get(f"ota_v0/{name}.{i:04d}.{prev}")
                if hashlib.md5(c).hexdigest() != h:
                    sys.exit("upt: chunk md5 mismatch")
                data += c
                prev = h
            if hashlib.md5(data).hexdigest() != md5:
                sys.exit("upt: kernel md5 mismatch")
            return data
    sys.exit("upt: no kernel image")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ximage", required=True)
    ap.add_argument("--dtb")
    ap.add_argument("--vmlinux")
    ap.add_argument("--check-dtb")
    a = ap.parse_args()
    img = read_upt_kernel(a.ximage) if a.ximage.lower().endswith(".upt") else open(a.ximage, "rb").read()
    magic, hcrc, ts, size, load, ep, dcrc, os_, arch, typ, comp = struct.unpack(">IIIIIIIBBBB", img[:32])
    if magic != 0x27051956:
        sys.exit("not a U-Boot legacy image")
    name = img[32:64].split(b"\0")[0].decode()
    hdr = bytearray(img[:64]); hdr[4:8] = b"\0\0\0\0"
    ok_h = zlib.crc32(bytes(hdr)) & 0xffffffff == hcrc
    ok_d = zlib.crc32(img[64:64 + size]) & 0xffffffff == dcrc
    print(f"  image '{name}' data {size} B load 0x{load:08x} entry 0x{ep:08x} "
          f"arch {arch} type {typ} comp {comp} hcrc {'ok' if ok_h else 'BAD'} dcrc {'ok' if ok_d else 'BAD'}")
    if not (ok_h and ok_d):
        sys.exit("CRC mismatch")
    i = img.find(b"\x1f\x8b\x08", 64)
    raw = zlib.decompressobj(31).decompress(img[i:])
    print(f"  gzip payload at +0x{i:x}, vmlinux.bin {len(raw)} B")
    if a.vmlinux:
        open(a.vmlinux, "wb").write(raw)
    dtb = None
    for m in re.finditer(b"\xd0\x0d\xfe\xed", raw):
        n = struct.unpack(">I", raw[m.start() + 4:m.start() + 8])[0]
        if 1000 < n < 400000:
            dtb = raw[m.start():m.start() + n]
            break
    if dtb is None:
        sys.exit("no device tree in the image")
    print(f"  dtb {len(dtb)} B sha256 {hashlib.sha256(dtb).hexdigest()}")
    if a.dtb:
        open(a.dtb, "wb").write(dtb)
    if a.check_dtb:
        ref = open(a.check_dtb, "rb").read()
        if ref != dtb:
            sys.exit("  DTB DIFFERS from the stock one")
        print("  dtb identical to the stock one")


if __name__ == "__main__":
    main()
