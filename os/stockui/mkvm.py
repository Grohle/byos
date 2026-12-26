#!/usr/bin/env python3
"""Build a private X1600 VM image set for the S1 testbed (emulator only).

From the user's own files (never stored in git):
  --upt     a HiBy R3 II .upt: the stock one or the ByOS one made by
            tools/hibyos_patcher.py
  --uboot   the user's mtd0 SPL dump
and optionally
  --payload the ByOS SD payload folder (out/sd/ByOS) to put on the SD card
  --sd-extra DIR   more files for the SD root (test tracks, s1/autorun.sh, tools)

it writes into --out:
  nand.bin  raw SPI NAND (partition table from mtd0, ota:kernel, theme:2) whose
            rootfs is the .upt's rootfs plus:
              - etc/init.d/S00s1hook (os/stockui/guest): root shell on UART0
                (ttyS0 = the second QEMU -serial) + SD autorun
              - cywdhd.sh disabled (missing BCM4343: ~40 s boot loop)
              - optional --rootfs-extra DIR copied over the root
  sd.img    MBR + one FAT32 partition (mtools from a local .deb extract)

Uses nand_image.py (pass --nand-image; a private copy, the original is owned by
the bench maintainer).
"""
import argparse
import importlib.util
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def load_nand_image(path):
    spec = importlib.util.spec_from_file_location("nand_image", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def run(cmd, **kw):
    print("+", " ".join(cmd))
    subprocess.run(cmd, check=True, **kw)


def build_rootfs(src_img, work, extra_dirs, hook_dir):
    root = os.path.join(work, "root")
    run(["unsquashfs", "-no-progress", "-d", root, src_img], stdout=subprocess.DEVNULL)
    # 1. cywdhd off (same edit as nand_image.py --skip-cywdhd)
    script = os.path.join(root, "module_driver", "driver_default_init_script.sh")
    lines = open(script, encoding="utf-8", errors="replace").read().splitlines(True)
    out = []
    for line in lines:
        s = line.lstrip()
        # R1 V2.0 loads its Wi-Fi through r1_wireless_select.sh (BCM cywdhd.r1 or AIC8800): with no chip
        # in the VM the failed cywdhd init leaves a stale driver and every later insmod oopses
        # (sound card included: no /dev/snd)
        if ("cywdhd.sh" in s or "r1_wireless_select.sh" in s) and not s.startswith("#"):
            line = line[:len(line) - len(s)] + "# " + s
        out.append(line)
    open(script, "w", encoding="utf-8", newline="\n").writelines(out)
    # 2. S1 hook
    for name in os.listdir(hook_dir):
        if not name.startswith("S"):
            continue
        dst = os.path.join(root, "etc", "init.d", name)
        data = open(os.path.join(hook_dir, name), "rb").read().replace(b"\r\n", b"\n")
        open(dst, "wb").write(data)
        os.chmod(dst, 0o755)
    # 3. extra files
    for d in extra_dirs or []:
        run(["cp", "-a", d.rstrip("/") + "/.", root + "/"])
    img = os.path.join(work, "rootfs.squashfs")
    # owners: everything root except the two stock non-root dirs
    pf = os.path.join(work, "pseudo")
    with open(pf, "w") as f:
        f.write("run/dbus m 755 1000 1000\n")
        f.write("var/www m 755 33 33\n")
    run(["mksquashfs", root, img, "-comp", "lzo", "-b", "131072", "-noappend",
         "-no-progress", "-all-root", "-pf", pf], stdout=subprocess.DEVNULL)
    return img


def build_sd(path, size_mib, payload, extras, mtools_bin):
    env = dict(os.environ)
    env["MTOOLS_SKIP_CHECK"] = "1"
    mformat = os.path.join(mtools_bin, "mformat")
    mcopy = os.path.join(mtools_bin, "mcopy")
    mmd = os.path.join(mtools_bin, "mmd")
    # one FAT32 partition starting at 1 MiB, type 0x0c. Written here: sfdisk ends with sync(), which can
    # hang for good in WSL
    n = size_mib * 2048
    entry = struct.pack("<B3sB3sII", 0, b"\x20\x21\x00", 0x0c, b"\xfe\xff\xff", 2048, n - 2048)
    with open(path, "wb") as f:
        f.truncate(n * 512)
        f.seek(0x1b8); f.write(b"S1SD")
        f.seek(0x1be); f.write(entry)
        f.seek(0x1fe); f.write(b"\x55\xaa")
    part = f"{path}@@1M"
    run([mformat, "-i", part, "-F", "-v", "S1SD", "::"], env=env)
    if payload:
        run([mcopy, "-i", part, "-s", "-Q", payload, "::/"], env=env)
    for d in extras or []:
        for name in sorted(os.listdir(d)):
            run([mcopy, "-i", part, "-s", "-Q", os.path.join(d, name), "::/"], env=env)
    print(f"sd       {path} ({size_mib} MiB, FAT32 at 1 MiB)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--upt", required=True)
    ap.add_argument("--uboot", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--nand-image", required=True, help="private copy of nand_image.py")
    ap.add_argument("--payload", help="ByOS SD folder to copy to the SD root (e.g. out/sd/ByOS)")
    ap.add_argument("--sd-extra", action="append", help="dir whose entries go to the SD root")
    ap.add_argument("--rootfs-extra", action="append", help="dir copied over the rootfs")
    ap.add_argument("--sd-mib", type=int, default=512)
    ap.add_argument("--mtools", default=os.path.expanduser("~/hiby/os-work/s1/hosttools/usr/bin"))
    ap.add_argument("--no-sd", action="store_true")
    args = ap.parse_args()
    ni = load_nand_image(args.nand_image)
    os.makedirs(args.out, exist_ok=True)
    imgs = ni.read_upt_images(args.upt)
    with tempfile.TemporaryDirectory(prefix="s1-", dir=args.out) as work:
        kern = os.path.join(work, "xImage")
        open(kern, "wb").write(imgs["kernel"][1])
        src = os.path.join(work, "rootfs.in")
        open(src, "wb").write(imgs["rootfs"][1])
        rootfs = build_rootfs(src, work, args.rootfs_extra, os.path.join(HERE, "guest"))
        nand = os.path.join(args.out, "nand.bin")
        run([sys.executable, args.nand_image, "--out", nand, "--ota", "kernel",
             "--theme", "2", "--uboot", args.uboot, "--kernel", kern, "--rootfs", rootfs])
    if not args.no_sd:
        build_sd(os.path.join(args.out, "sd.img"), args.sd_mib, args.payload,
                 args.sd_extra, args.mtools)


if __name__ == "__main__":
    main()
