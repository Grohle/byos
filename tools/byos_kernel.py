"""The optional ByOS kernel: checks of the published image, and the device tree put in at patch time.

The ByOS kernel (os/kernel44/build.sh, profile k4-cpufreq-nodtb) is published WITHOUT a
device tree: HiBy's DTB is not ours to distribute. The image is a U-Boot legacy uImage whose
payload is Ingenic's self-decompressing zImage: loader + gzip'd vmlinux.bin. That gzip ends
with one final *stored* deflate block of SLOT zero bytes (os/kernel44/tools/dtb_slot.py),
which decompresses to exactly __appended_dtb, where the kernel looks for a raw appended DTB.

At patch time the device tree is taken from the user's own stock kernel (the .upt they
supply, md5-checked; the DTB must be the one tools/models.json names), written into the slot
in place, and the gzip CRC32 and the uImage data and header CRCs are recomputed. Nothing else
changes: same size, same loader.

A published image is accepted only when:
  - the uImage header and data CRCs are right and its size field matches the file;
  - architecture, OS, type, compression, load and entry address and name are those of the
    stock kernel of the same .upt (what HiBy's SPL loads);
  - it fits the player's kernel partition (tools/models.json, kernel.partition_size);
  - its gzip payload holds our build's version string, "Linux version 4.4.94+ (byos@...";
  - it has the empty device-tree slot and no FDT blob anywhere (it carries no device tree).

The same rules are in the apps (android/hibyos-install/core/.../Kernel.kt); both give the same
bytes.

  python3 byos_kernel.py graft --image XIMAGE --dtb DTB --out OUT      (build self-test)
"""
import hashlib
import re
import struct
import zlib

UIMAGE_MAGIC = 0x27051956
HEADER = 64
MARK = b"Linux version 4.4.94+ (byos@"
SLOT = 32768
GZ_HEADER = b"\x1f\x8b\x08\x00" + b"\0\0\0\0" + b"\x02\x03"
STORED = b"\x01" + struct.pack("<HH", SLOT, SLOT ^ 0xFFFF)
FDT_MAGIC = b"\xd0\x0d\xfe\xed"
# the line is "Linux version <release> (<user>@<host>) (gcc version ... ) #<n> <flags> <date>"
LINE = re.compile(r"^Linux version (\S+) \(([^)]*)\) \(.*\) (#\d+ .*)$")


class KernelError(Exception):
    pass


def header(data):
    """The uImage header fields of `data`."""
    if len(data) < HEADER:
        raise KernelError("the kernel image is too small")
    (magic, hcrc, time, size, load, ep, dcrc, os_, arch, typ, comp) = struct.unpack_from(">7I4B", data, 0)
    name = data[32:64].split(b"\0", 1)[0].decode("ascii", "replace")
    return {"magic": magic, "hcrc": hcrc, "time": time, "size": size, "load": load, "ep": ep, "dcrc": dcrc,
            "os": os_, "arch": arch, "type": typ, "comp": comp, "name": name}


def _crc_ok(data):
    h = header(data)
    if h["magic"] != UIMAGE_MAGIC:
        raise KernelError("this is not a kernel image for HiBy's loader (no uImage header)")
    raw = bytearray(data[:HEADER])
    raw[4:8] = b"\0\0\0\0"
    if zlib.crc32(bytes(raw)) & 0xFFFFFFFF != h["hcrc"]:
        raise KernelError("the kernel image header is damaged (CRC)")
    if h["size"] != len(data) - HEADER:
        raise KernelError(f"the kernel image is cut or padded ({len(data) - HEADER} bytes of data, header says {h['size']})")
    if zlib.crc32(data[HEADER:]) & 0xFFFFFFFF != h["dcrc"]:
        raise KernelError("the kernel image is damaged (data CRC)")
    return h


def inflate(data):
    """(gzip start, deflate end, decompressed kernel) of a zImage payload (any gzip header)."""
    g = data.find(b"\x1f\x8b\x08", HEADER)
    if g < 0 or len(data) < g + 18:
        raise KernelError("the kernel image has no compressed kernel")
    flg = data[g + 3]
    p = g + 10
    if flg & 4:
        p += 2 + int.from_bytes(data[p:p + 2], "little")
    for bit in (8, 16):
        if flg & bit:
            p = data.index(b"\0", p) + 1
    if flg & 2:
        p += 2
    d = zlib.decompressobj(-15)
    try:
        raw = d.decompress(data[p:])
    except zlib.error:
        raise KernelError("the compressed kernel is damaged")
    if not d.eof:
        raise KernelError("the compressed kernel is cut short")
    return g, len(data) - len(d.unused_data), raw


def version_line(raw):
    """The "Linux version ..." line of a decompressed kernel, or None."""
    for key in (MARK, b"Linux version 4."):
        i = raw.find(key)
        if i >= 0:
            ends = [e for e in (raw.find(b"\n", i), raw.find(b"\0", i)) if e >= 0]
            return raw[i:min(ends) if ends else len(raw)].decode("ascii", "replace")
    return None


def _slot(data, end, raw):
    """Offset of the device-tree slot in `data`, or None when the image has none."""
    s = end - SLOT
    if s < 5 or data[s - 5:s] != STORED or raw[-SLOT:] != data[s:end]:
        return None
    return s


def check(data, stock_kernel, partition_size):
    """Returns {"size", "sha256", "md5", "version", "release", "builder", "build"} for a published
    ByOS kernel image `data` (no device tree, empty slot), or raises KernelError. `stock_kernel`
    is the kernel image of the official .upt being patched."""
    h = _crc_ok(data)
    s = header(stock_kernel)
    for k in ("os", "arch", "type", "comp", "load", "ep", "name"):
        if h[k] != s[k]:
            raise KernelError(f"the kernel image is not made for this player's loader ({k} {h[k]!r}, stock {s[k]!r})")
    if partition_size is None:
        raise KernelError("the size of this player's kernel partition is not known")
    if len(data) > partition_size:
        raise KernelError(f"the kernel image ({len(data)} bytes) does not fit the kernel partition ({partition_size} bytes)")
    line = published(data)
    m = LINE.match(line)
    release, builder, build = (m.group(1), m.group(2), m.group(3)) if m else ("4.4.94+", "?", "?")
    return {"size": len(data), "sha256": hashlib.sha256(data).hexdigest(), "md5": hashlib.md5(data).hexdigest(),
            "version": line, "release": release, "builder": builder, "build": build}


def published(data):
    """The version line of a publishable ByOS kernel image: right CRCs, our version string, the
    empty device-tree slot and no FDT blob anywhere. Raises KernelError otherwise."""
    _crc_ok(data)
    _g, end, raw = inflate(data)
    line = version_line(raw)
    if line is None or not line.startswith(MARK.decode()):
        raise KernelError("this is not a ByOS kernel (its version string is "
                          + (repr(line) if line else "missing") + ")")
    slot = _slot(data, end, raw)
    if slot is None:
        raise KernelError("this ByOS kernel has no device-tree slot (an image built with a device tree inside "
                          "is never used: the device tree comes from your own firmware)")
    if any(data[slot:end]) or FDT_MAGIC in data or FDT_MAGIC in raw:
        raise KernelError("this kernel image carries a device tree; a published ByOS kernel carries none")
    return line


def stock_dtb(stock_kernel):
    """HiBy's device tree, from the user's own stock kernel image (built into its vmlinux)."""
    _crc_ok(stock_kernel)
    _g, _end, raw = inflate(stock_kernel)
    for m in re.finditer(re.escape(FDT_MAGIC), raw):
        n = struct.unpack(">I", raw[m.start() + 4:m.start() + 8])[0]
        if 1000 < n <= SLOT and m.start() + n <= len(raw):
            return raw[m.start():m.start() + n]
    raise KernelError("no device tree in the stock kernel of this firmware")


def check_dtb(dtb, known):
    """The device tree must be the one tools/models.json names for the player (kernel.dtb)."""
    if not known:
        raise KernelError("the device tree of this player is not known")
    if dtb[:4] != FDT_MAGIC or struct.unpack(">I", dtb[4:8])[0] != len(dtb):
        raise KernelError("the device tree of the stock kernel is damaged")
    if (len(dtb), hashlib.md5(dtb).hexdigest(), hashlib.sha256(dtb).hexdigest()) != \
            (known["size"], known["md5"], known["sha256"]):
        raise KernelError("the device tree of this firmware is not the one ByOS knows for this player")


def graft(data, dtb):
    """The image with `dtb` in its device-tree slot: gzip CRC32 and uImage CRCs recomputed."""
    if len(dtb) > SLOT:
        raise KernelError("the device tree does not fit the slot")
    _g, end, raw = inflate(data)
    s = _slot(data, end, raw)
    if s is None:
        raise KernelError("this kernel image has no device-tree slot")
    fill = dtb + bytes(SLOT - len(dtb))
    out = bytearray(data)
    out[s:end] = fill
    crc = zlib.crc32(fill, zlib.crc32(raw[:-SLOT])) & 0xFFFFFFFF
    out[end:end + 4] = struct.pack("<I", crc)
    out[24:28] = struct.pack(">I", zlib.crc32(bytes(out[HEADER:])) & 0xFFFFFFFF)
    out[4:8] = b"\0\0\0\0"
    out[4:8] = struct.pack(">I", zlib.crc32(bytes(out[:HEADER])) & 0xFFFFFFFF)
    out = bytes(out)
    verify_grafted(out, dtb)
    return out


def verify_grafted(img, dtb):
    """Re-reads a grafted image: CRCs, the gzip CRC, and the device tree where the kernel looks."""
    _crc_ok(img)
    _g, end, raw = inflate(img)
    crc, isize = struct.unpack("<II", img[end:end + 8])
    if crc != zlib.crc32(raw) & 0xFFFFFFFF or isize != len(raw) & 0xFFFFFFFF:
        raise KernelError("verify: the compressed kernel's CRC is wrong after the device tree was added")
    if raw[-SLOT:-SLOT + len(dtb)] != dtb or any(raw[-SLOT + len(dtb):]):
        raise KernelError("verify: the device tree is not where the kernel looks for it")


def record_line(k, dtb=None):
    """The line etc/hibymod_build gets when the ByOS kernel is installed."""
    line = f"kernel=byos {k['release']} ({k['builder']}) {k['build']} sha256={k['sha256']}"
    return line + (f" dtb_md5={hashlib.md5(dtb).hexdigest()}" if dtb is not None else "")


if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser(description="ByOS kernel tools (build self-test)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    g = sub.add_parser("graft", help="put a device tree into the slot of a published image")
    g.add_argument("--image", required=True)
    g.add_argument("--dtb", required=True)
    g.add_argument("--out", required=True)
    a = ap.parse_args()
    img = open(a.image, "rb").read()
    dtb = open(a.dtb, "rb").read()
    out = graft(img, dtb)
    open(a.out, "wb").write(out)
    print(f"byos_kernel: {len(dtb)} B device tree put into {a.image} -> {a.out} ({len(out)} B, sha256 "
          f"{hashlib.sha256(out).hexdigest()})")
