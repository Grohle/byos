#!/usr/bin/env python3
"""
ByOS patcher: turns YOUR copy of the official HiBy R3 II (2025) firmware v1.3
(r3ii_2025.upt) into the ByOS firmware, on your own computer.

ByOS does not redistribute HiBy's firmware. This program only contains the ByOS
files (the "overlay") and the list of changes (tools/build.py and tools/vendor_edits.json,
which store our changes and none of HiBy's text); it modifies your copy locally.

Pure Python, no external tools, no root/admin rights:
  Windows:      ByOS-Patcher.exe path\\to\\r3ii_2025.upt   (or drag the .upt onto the .exe)
  macOS/Linux:  python3 hibyos_patcher.py /path/to/r3ii_2025.upt

The result is written to a "ByOS-<version>" folder next to the input file.
It produces the same root filesystem content as tools/build.py (the Linux build), see
docs/PATCHER.md. Unlike build.py it does not recompress HiBy's data: the compressed blocks
of untouched files are copied byte for byte.

Players: --model (ids of tools/models.json, default r3ii_2025). The input must be exactly the
official file models.json names for that player, and the output is named after its "out_name".
What goes in per player follows tools/build.py (OVERLAY_SKIP, the "models" of
tools/vendor_edits.json, the TEXT_PATCHES and BIN_PATCHES rules, ROOTFS_LIMITS). A player whose
"supported" is false is refused, unless --allow-unsupported is given (hidden; the HiBy R1, whose
ByOS is an optional alpha that was never tested on a real player). Even then the patcher writes
nothing until the user has read the alpha warning and typed its confirmation phrase at the
keyboard ("R1 ALPHA AT MY OWN RISK"); without a keyboard (no terminal) or with any other answer it
stops. --accept-alpha-risk (hidden) skips the typing, for automated tests only.
"""
import argparse
import hashlib
import os
import re
import sys
import time
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
BASE = getattr(sys, "_MEIPASS", HERE)          # PyInstaller one-file bundle
# our modules first (an unrelated installed package called "build" must not win);
# the bundled copy of pycdlib in vendor/ is only a fallback
for _p in (HERE, BASE):
    if _p in sys.path:
        sys.path.remove(_p)
    sys.path.insert(0, _p)
for _p in (os.path.join(BASE, "vendor"), os.path.join(HERE, "vendor")):
    if os.path.isdir(_p) and _p not in sys.path:
        sys.path.append(_p)

try:
    import build                       # tools/build.py: .upt format + patch definitions
    import squashfs
    import vendor_edits                # edits to HiBy's own files, stored without HiBy's text
    import byos_models                 # tools/models.json: the players and their official firmware
    import byos_kernel                 # checks of the optional ByOS kernel image
except ImportError as e:               # pragma: no cover
    print("ERROR: a required module is missing:", e)
    print("On macOS/Linux install it with:  python3 -m pip install pycdlib")
    sys.exit(2)
if not hasattr(build, "TEXT_PATCHES") or not hasattr(build, "overlay_file"):
    print("ERROR: the wrong 'build' module was loaded:", getattr(build, "__file__", "?"))
    sys.exit(2)

# The player the ByOS files of this patcher are made for. Which official file it starts from
# (md5, size, version, HiBy's page) and the output name come from tools/models.json.
MODEL = "r3ii_2025"
try:
    MODELS = byos_models.load()
    _SPEC = byos_models.by_id(MODELS, MODEL)
except (OSError, ValueError, byos_models.ModelError) as e:   # pragma: no cover
    print("ERROR: the list of players (models.json) cannot be read:", e)
    sys.exit(2)
SUPPORTED_MD5 = _SPEC["stock"]["md5"]          # official R3 II (2025) v1.3, 2 March 2026
OUT_NAME = _SPEC["out_name"]

KERNEL_WARNING = """\
The ByOS kernel is EXPERIMENTAL and NOT RECOMMENDED.
 - It replaces the player's system kernel (the core of its software) with one built by ByOS.
 - It was tested only in an emulator, never on a real player.
 - If it does not start: on the HiBy R3 II (2025) there is no button combination that
   starts HiBy's recovery today, and the player may become unusable.
   On the HiBy R1, holding Vol+ while switching it on starts HiBy's recovery.
Source code: the kernel is free software (GPL-2.0). Its complete source is the Ingenic X1600
SDK kernel (sha256 3e8c101b7c12667dcfed888e2eda63cfa833c6e20f22569e2b646c40f8523641), the
compas-kernel patches at commit 7154e8a928fe4e839787f5aa7d36766abc5b0f1c and our patches,
configuration and build script in os/kernel44/ of https://github.com/Grohle/byos, at the
commit the published kernel names as its source (the "source" link of the ByOS files; by
default this ByOS version's release tag). The device tree is not part of it and is not distributed: it is
taken from your own firmware here, on your computer. See THIRD_PARTY_NOTICES.md, "Linux
kernel (optional ByOS kernel)"."""


ALPHA_WARNING = """\
ByOS for the {name} is an ALPHA, and it is OPTIONAL.
 - It has NEVER been tested on a real {name}: only in an emulator (a virtual player).
 - You install it AT YOUR OWN RISK. The player may not start, and the touch screen, buttons,
   battery, charging, Wi-Fi or other parts may not work.
 - What is known to be missing and how to go back to HiBy's firmware are in the release
   notes. Read them first. If you are not sure, stop here and keep HiBy's firmware.
 - ByOS for the {name} is "coming soon" in the ByOS apps; this alpha is for testers."""


def alpha_phrase(spec):
    """What the user types to accept an alpha: "R1 ALPHA AT MY OWN RISK" for the R1."""
    return f"{spec['id'].upper()} ALPHA AT MY OWN RISK"


class PatchError(Exception):
    pass


def step(msg):
    print("\n== " + msg, flush=True)


def info(msg):
    print("   " + msg, flush=True)


def find_overlay(cli):
    cands = [cli] if cli else [os.path.join(BASE, "overlay"), os.path.join(HERE, "overlay"),
                                os.path.join(HERE, "..", "overlay")]
    for c in cands:
        if c and os.path.isfile(os.path.join(c, "usr", "bin", "hibymod")):
            return os.path.abspath(c)
    raise PatchError("the ByOS files (overlay folder) were not found next to the patcher")


def find_kernel_overlay(overlay):
    """overlay_kernel/: files that go into the firmware only with the ByOS kernel (the boot
    guard's userland half, docs/research_bootloader.md section 10), next to overlay/."""
    for c in (os.path.join(os.path.dirname(overlay), "overlay_kernel"), os.path.join(BASE, "overlay_kernel"),
              os.path.join(HERE, "overlay_kernel"), os.path.join(HERE, "..", "overlay_kernel")):
        if os.path.isfile(os.path.join(c, "etc", "init.d", "S00bootguard")):
            return os.path.abspath(c)
    raise PatchError("the ByOS kernel's files (overlay_kernel folder) were not found next to the patcher")


def hibyos_version(overlay):
    t = open(os.path.join(overlay, "usr", "bin", "hibymod"), "rb").read().decode("utf-8", "replace")
    m = re.search(r"ByOS (\d+(?:\.\d+)+)", t)
    if not m:
        raise PatchError("cannot read the ByOS version from the overlay")
    return m.group(1)


def file_md5(path):
    h = hashlib.md5()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


# ------------------------------------------------------------------ tree editing
def lookup(root, rel):
    node = root
    for part in rel.encode().split(b"/"):
        if node.kind != "dir":
            raise PatchError(f"/{rel}: a parent is not a directory")
        if part not in node.children:
            return None
        node = node.children[part]
    return node


def content(img, node):
    return node.data if node.data is not None else img.read_file(node)


def normalize_like_build_py(root):
    """build.py extracts the image inside a user namespace, where unsquashfs cannot restore
    owners, and then restores, through a mksquashfs pseudo file, the owner and mode of every
    original entry that is not a symlink and is not root:root or has setuid/setgid/sticky
    bits. Net effect: symlinks and the root directory end up root:root (mode 0777 for
    symlinks), everything else keeps its original owner and mode. Device nodes, FIFOs and
    sockets cannot be extracted there at all, so they are not supported here either."""
    for path, n in squashfs.walk(root):
        if n.kind == "symlink":
            n.uid = n.gid = 0
            n.mode = 0o777
        elif n.kind not in ("dir", "file"):
            raise PatchError(f"unsupported special file in the firmware: {path.decode()}")
    root.uid = root.gid = 0


def apply_overlay(root, overlay, mtime, edited=(), model=MODEL):
    count = 0
    for d, dirs, names in os.walk(overlay):
        dirs.sort()
        for name in sorted(names):
            src = os.path.join(d, name)
            rel = os.path.relpath(src, overlay)
            if not build.overlay_wanted(rel, model):      # e.g. the R3 II artwork on the R1
                continue
            data, mode = build.overlay_file(rel, open(src, "rb").read())
            parts = rel.replace(os.sep, "/").encode().split(b"/")
            node = root
            for part in parts[:-1]:
                child = node.children.get(part)
                if child is None:                  # new directory: root:root 0755
                    child = squashfs.Inode("dir", 0o755, 0, 0, mtime)
                    node.children[part] = child
                elif child.kind != "dir":
                    raise PatchError(f"overlay {rel}: /{part.decode()} is not a directory in the firmware")
                node = child
            uid = gid = 0
            old = node.children.get(parts[-1])
            if old is not None or rel.replace(os.sep, "/") in edited:
                why = build.overlay_replace_ok(rel, edited)
                if why:
                    raise PatchError(why)
            if old is not None:
                if old.kind != "file":
                    raise PatchError(f"overlay {rel}: replaces a {old.kind}, not supported")
                mode, uid, gid = old.mode, old.uid, old.gid   # original mode and owner are kept
            new = squashfs.Inode("file", mode, uid, gid, mtime)
            new.set_data(data)
            node.children[parts[-1]] = new             # breaks a hard link, like rm + create
            count += 1
    return count


def apply_vendor_edits(img, root, edits, mtime, log):
    """tools/vendor_edits.json: rebuild the ByOS version of a few official files from the copy
    in this firmware. The new file replaces the official one exactly like an overlay file
    (new inode, original mode and owner)."""
    for e in edits:
        rel = e["path"]
        parent = lookup(root, os.path.dirname(rel)) if "/" in rel else root
        name = os.path.basename(rel).encode()
        old = parent.children.get(name) if parent is not None and parent.kind == "dir" else None
        if old is None or old.kind != "file":
            raise PatchError(f"vendor edit {rel}: not a regular file in the official firmware")
        try:
            data = vendor_edits.apply(e, content(img, old))
        except vendor_edits.EditError as err:
            raise PatchError(f"vendor edit: {err}")
        new = squashfs.Inode("file", old.mode, old.uid, old.gid, mtime)
        new.set_data(data)
        parent.children[name] = new
        log(f"edit: {rel}")
    return len(edits)


def write_in_place(img, root, rel, data):
    """Like open(path, 'wb').write(data) on an existing file: hard links share the change."""
    node = lookup(root, rel)
    if node is None or node.kind != "file":
        raise PatchError(f"/{rel} is missing or is not a regular file")
    node.set_data(data)
    return node


def apply_patches(img, root, log, model=MODEL):
    for rel, old, new in build.TEXT_PATCHES:
        node = lookup(root, rel)
        if node is None or node.kind != "file":
            raise PatchError(f"patch {rel}: file not found")
        t = content(img, node)
        try:
            nt = build.text_patch(t, rel, old, new)
        except ValueError as err:
            raise PatchError(str(err))
        if nt is None:                                    # this firmware already has it
            log(f"patch: {rel}: {new} already set")
            continue
        write_in_place(img, root, rel, nt)
        log(f"patch: {rel}")
    for rel, want_md5, edits in build.BIN_PATCHES:
        node = lookup(root, rel)
        if not build.bin_patch_wanted(model, node is not None and node.kind == "file"):
            log(f"patch bin: {rel}: not in this player's firmware")
            continue
        if node is None or node.kind != "file":
            raise PatchError(f"binary patch {rel}: file not found")
        b = bytearray(content(img, node))
        if build.md5(bytes(b)) != want_md5:
            raise PatchError(f"binary patch {rel}: unexpected md5 {build.md5(bytes(b))}")
        for off, old, new in edits:
            o, nw = bytes.fromhex(old), bytes.fromhex(new)
            if bytes(b[off:off + len(o)]) != o:
                raise PatchError(f"binary patch {rel}@{off:#x}: unexpected bytes")
            b[off:off + len(o)] = nw
        write_in_place(img, root, rel, bytes(b))
        log(f"patch bin: {rel} {build.md5(bytes(b))}")


# ------------------------------------------------------------------ verification
def verify_rootfs(new_bytes, img, root):
    """Re-read the new image with an independent pass and compare every entry (type, mode,
    owner, link target, hard links, full content) with the intended tree."""
    nimg = squashfs.Image(new_bytes)
    s = nimg
    if not (96 <= s.inode_table < s.dir_table < s.frag_table < s.export_table < s.id_table < s.bytes_used):
        raise PatchError("verify: unexpected table layout")
    nroot = nimg.read_tree()
    want = list(squashfs.walk(root))
    got = list(squashfs.walk(nroot))
    if [p for p, _ in want] != [p for p, _ in got]:
        raise PatchError("verify: the file list differs")
    pair = {}
    files = 0
    for (path, a), (_p, b) in zip(want, got):
        if (a.kind, a.mode, a.uid, a.gid) != (b.kind, b.mode, b.uid, b.gid):
            raise PatchError(f"verify: attributes differ on {path.decode()}")
        if pair.setdefault(id(a), id(b)) != id(b):
            raise PatchError(f"verify: hard links differ on {path.decode()}")
        if a.kind == "symlink" and a.target != b.target:
            raise PatchError(f"verify: link target differs on {path.decode()}")
        if a.kind == "file":
            if a.size != b.size:
                raise PatchError(f"verify: size differs on {path.decode()}")
            if hashlib.sha256(content(img, a)).digest() != hashlib.sha256(nimg.read_file(b)).digest():
                raise PatchError(f"verify: content differs on {path.decode()}")
            files += 1
    if len(set(pair.values())) != len(pair):
        raise PatchError("verify: hard links differ")
    return len(want), files


def verify_upt(path, kern, kdata_md5, rfs_name, rdata):
    chk = build.read_upt(path)
    imgs = build.parse_update_in(chk["ota_v0/ota_update.in"].decode())
    seen = {}
    for i in imgs:
        d = build.extract_image(chk, i["img_name"], i["img_md5"])   # checks the md5 chain
        if build.md5(d) != i["img_md5"] or len(d) != int(i["img_size"]):
            raise PatchError(f"verify: {i['img_name']} md5/size mismatch")
        seen[i["img_type"]] = (i["img_name"], d)
        info(f"verified: {i['img_name']} {i['img_size']} bytes md5 {i['img_md5']}")
    if seen["kernel"][0] != kern or build.md5(seen["kernel"][1]) != kdata_md5:
        raise PatchError("verify: the kernel image is not the one intended")
    if seen["rootfs"][0] != rfs_name or seen["rootfs"][1] != rdata:
        raise PatchError("verify: the rootfs image in the .upt is not the one built")


# ------------------------------------------------------------------ main
def find_kernel_image(cli, model):
    """--kernel-image, else kernel/<model>/xImage next to the patcher (a patcher built with one)."""
    cands = [cli] if cli else [os.path.join(d, "kernel", model, "xImage") for d in (BASE, HERE)]
    for c in cands:
        if c and os.path.isfile(c):
            return os.path.abspath(c)
    if cli:
        raise PatchError(f"kernel image not found: {cli}")
    raise PatchError("this patcher carries no ByOS kernel. Build one with os/kernel44/build.sh and give it "
                     "with --kernel-image PATH, or install without --kernel byos.")


def check_firmware(upt_path, model, chosen=False, allow_unsupported=False):
    """The official firmware must be exactly the one the table names for `model`; any other file
    is refused with what it is (another player, another version, a ByOS build, a changed file).
    `chosen`: the user named the player (--model); else a file of another player is described
    as that player's firmware. `allow_unsupported` (developers): a player that is not supported
    yet is patched too, when its official file is known (stock size, md5 and sha256 filled)."""
    spec = byos_models.by_id(MODELS, model)
    s = spec["stock"]
    if not spec["supported"]:
        if not allow_unsupported:
            raise PatchError(f"ByOS for the {spec['name']} is coming soon: it cannot be installed yet. Nothing was changed.")
        if not (s.get("md5") and s.get("sha256") and s.get("size") and spec.get("out_name")):
            raise PatchError(f"the official firmware of the {spec['name']} is not known yet (tools/models.json). Nothing was changed.")
        info(f"ALPHA: ByOS for the {spec['name']} is not supported yet (--allow-unsupported); "
             "you will be asked to confirm")
    info("ByOS starts from: " + byos_models.stock_line(spec))
    info(f"Download it from HiBy: {s['page']}")
    size, md5, sha = byos_models.file_hashes(upt_path)
    if md5 == s["md5"] and sha == s["sha256"] and size == s["size"]:
        info(f"OK: {s['label']}")
        return
    kind, msg = byos_models.check(byos_models.identify_upt(upt_path, MODELS), MODELS, model if chosen else None)
    raise PatchError(f"{msg}\n"
                     f"   your file: {size} bytes, md5 {md5}\n"
                     f"   expected:  {s['size']} bytes, md5 {s['md5']}  ({s['label']})\n"
                     f"   ByOS only patches that exact file. Nothing was changed. [{kind}]")


def accept_kernel_risk(accepted):
    """The ByOS kernel needs an explicit yes: --accept-kernel-risk, or typing "yes" here."""
    print("\n" + "!" * 78 + "\n" + KERNEL_WARNING + "\n" + "!" * 78)
    if accepted:
        info("accepted with --accept-kernel-risk")
        return
    if not sys.stdin or not sys.stdin.isatty():
        raise PatchError("the ByOS kernel needs your explicit consent: add --accept-kernel-risk. Nothing was changed.")
    ans = input('Type "yes" to put the ByOS kernel in the firmware, anything else to stop: ').strip().lower()
    if ans != "yes":
        raise PatchError("the ByOS kernel was not accepted. Nothing was changed.")


def accept_alpha_risk(spec, accepted):
    """A player that is not supported (an alpha, never tested on the real player) needs the typed
    confirmation phrase: --allow-unsupported alone is not enough. No terminal, an empty or any
    other answer stops before anything is written. `accepted`: --accept-alpha-risk (tests only)."""
    phrase = alpha_phrase(spec)
    print("\n" + "!" * 78 + "\n" + ALPHA_WARNING.format(name=spec["name"]) + "\n" + "!" * 78)
    if accepted:
        info("accepted with --accept-alpha-risk (automated tests only)")
        return
    if not sys.stdin or not sys.stdin.isatty():
        raise PatchError(f"ByOS for the {spec['name']} is an alpha: it needs your typed confirmation at the "
                         "keyboard (run the patcher in a terminal window). Nothing was changed.")
    print(f'To install this alpha at your own risk, type exactly:  {phrase}')
    ans = input("Anything else stops here: ")
    if " ".join(ans.split()).upper() != phrase:
        raise PatchError(f"the {spec['name']} alpha was not accepted. Nothing was changed.")
    info("accepted (typed)")


def patch(upt_path, out_dir=None, overlay=None, build_id=None, model=None, kernel="stock", kernel_image=None,
          accept_kernel=False, allow_unsupported=False, accept_alpha=False):
    t0 = time.time()
    overlay = find_overlay(overlay)
    version = hibyos_version(overlay)
    print(f"ByOS patcher {version}")
    chosen = model is not None
    model = model or MODEL
    if kernel not in ("stock", "byos"):
        raise PatchError(f"--kernel must be stock or byos, not {kernel!r}")
    if kernel_image and kernel != "byos":
        raise PatchError("--kernel-image is only used with --kernel byos")

    step("Checking the official firmware")
    upt_path = os.path.abspath(upt_path)
    if not os.path.isfile(upt_path):
        raise PatchError(f"file not found: {upt_path}")
    check_firmware(upt_path, model, chosen, allow_unsupported)
    spec = byos_models.by_id(MODELS, model)
    if not spec["supported"]:                 # only reached with --allow-unsupported and the exact file
        accept_alpha_risk(spec, accept_alpha)
    out_name = spec["out_name"]
    kimage = None
    if kernel == "byos":
        kpath = find_kernel_image(kernel_image, model)
        accept_kernel_risk(accept_kernel)
        with open(kpath, "rb") as f:
            kimage = f.read()

    step("Reading the firmware")
    files = build.read_upt(upt_path)
    upd = files["ota_v0/ota_update.in"].decode()
    imgs = build.parse_update_in(upd)
    kern = next(i for i in imgs if i["img_type"] == "kernel")
    rfs = next(i for i in imgs if i["img_type"] == "rootfs")
    kdata = build.extract_image(files, kern["img_name"], kern["img_md5"])
    rdata = build.extract_image(files, rfs["img_name"], rfs["img_md5"])
    if build.md5(kdata) != kern["img_md5"] or len(kdata) != int(kern["img_size"]):
        raise PatchError("kernel image check failed")
    if build.md5(rdata) != rfs["img_md5"] or len(rdata) != int(rfs["img_size"]):
        raise PatchError("rootfs image check failed")
    info(f"{kern['img_name']} {len(kdata)} bytes, {rfs['img_name']} {len(rdata)} bytes")
    kinfo = kdtb = None
    if kimage is not None:
        try:
            kinfo = byos_kernel.check(kimage, kdata, (spec.get("kernel") or {}).get("partition_size"))
            # the published kernel carries no device tree: HiBy's own comes from this firmware
            kdtb = byos_kernel.stock_dtb(kdata)
            byos_kernel.check_dtb(kdtb, (spec.get("kernel") or {}).get("dtb"))
            grafted = byos_kernel.graft(kimage, kdtb)
        except byos_kernel.KernelError as e:
            raise PatchError(f"ByOS kernel: {e}. Nothing was changed.")
        info(f"ByOS kernel: {kinfo['size']} bytes of {spec['kernel']['partition_size']} allowed, sha256 {kinfo['sha256']}")
        info(f"   {kinfo['version']}")
        info(f"   device tree from your firmware: {len(kdtb)} bytes, md5 {byos_kernel.hashlib.md5(kdtb).hexdigest()}")
        kdata = grafted
    img = squashfs.Image(rdata)
    root = img.read_tree()
    info(f"root filesystem: {img.inode_count} inodes, {len(list(squashfs.walk(root)))} entries")

    step("Applying the ByOS changes")
    normalize_like_build_py(root)
    try:
        edits = vendor_edits.load(model=model)
    except (OSError, ValueError, KeyError, vendor_edits.EditError) as e:
        raise PatchError(f"cannot read the list of edits (vendor_edits.json): {e}")
    n = apply_overlay(root, overlay, img.mtime, {e["path"] for e in edits}, model)
    if kinfo is not None:                     # the boot guard's userland half, only with the ByOS kernel
        n += apply_overlay(root, find_kernel_overlay(overlay), img.mtime, {e["path"] for e in edits}, model)
    info(f"{n} ByOS files added or replaced")
    n = apply_vendor_edits(img, root, edits, img.mtime, lambda m: None)
    info(f"{n} official files edited in place (start-up scripts and screen layouts)")
    bid = build_id or uuid.uuid4().hex
    node = lookup(root, build.BUILD_ID_PATH)
    if node is None:
        node = squashfs.Inode("file", 0o644, 0, 0, img.mtime)
        lookup(root, os.path.dirname(build.BUILD_ID_PATH)).children[
            os.path.basename(build.BUILD_ID_PATH).encode()] = node
    record = bid + "\n"
    if kinfo is not None:                     # which kernel this firmware carries, for support
        record += byos_kernel.record_line(kinfo, kdtb) + "\n"
    node.set_data(record.encode())
    info(f"build id: {bid}")
    apply_patches(img, root, info, model)

    step("Building the new root filesystem")
    new_rdata, st = squashfs.write_image(root, img)
    new_rdata += b"\0" * ((-len(new_rdata)) % build.ALIGN)
    limit = build.ROOTFS_LIMITS[model]
    info(f"HiBy data kept as is: {st['kept_data']} bytes; new data: {st['new_data_in']} -> "
         f"{st['new_data_out']} bytes; metadata: {st['metadata']} bytes")
    info(f"rootfs: {len(new_rdata)} of {limit} bytes allowed ({len(new_rdata) * 100 / limit:.1f} %)")
    if len(new_rdata) > limit:
        raise PatchError("the new root filesystem is too big for the partition; aborted")

    step("Verifying the new root filesystem (reading back every file)")
    entries, nfiles = verify_rootfs(new_rdata, img, root)
    info(f"OK: {entries} entries, {nfiles} files identical to the intended content")

    step("Writing the ByOS firmware")
    out_dir = os.path.abspath(out_dir or os.path.join(os.path.dirname(upt_path), f"ByOS-{version}"))
    os.makedirs(out_dir, exist_ok=True)
    out = os.path.join(out_dir, out_name)
    if os.path.normcase(os.path.abspath(out)) == os.path.normcase(upt_path):
        raise PatchError("the output would overwrite the input file; choose another folder")
    out_files = {"ota_config.in": files["ota_config.in"],
                 "ota_v0/ota_v0.ok": files["ota_v0/ota_v0.ok"]}
    kc, kmd5 = build.chunk_image(kern["img_name"], kdata)
    rc, rmd5 = build.chunk_image(rfs["img_name"], new_rdata)
    out_files.update(kc)
    out_files.update(rc)
    head, sep, tail = upd.partition("img_type=rootfs")
    tail = tail.replace(f"img_md5={rfs['img_md5']}", f"img_md5={rmd5}") \
               .replace(f"img_size={rfs['img_size']}", f"img_size={len(new_rdata)}")
    if kinfo is not None:                     # the kernel block comes before the rootfs block
        khead, ksep, kbody = head.partition("img_type=kernel")
        if not ksep or kbody.count(f"img_md5={kern['img_md5']}") != 1:
            raise PatchError("the image list of the firmware has an unexpected layout; nothing was written")
        head = khead + ksep + kbody.replace(f"img_md5={kern['img_md5']}", f"img_md5={kmd5}") \
                                   .replace(f"img_size={kern['img_size']}", f"img_size={len(kdata)}")
    out_files["ota_v0/ota_update.in"] = (head + sep + tail).encode()
    tmp = out + ".part"
    if os.path.exists(tmp):
        os.remove(tmp)
    sde = os.environ.get("SOURCE_DATE_EPOCH")
    real_time = time.time
    try:
        try:
            if sde:                     # reproducible ISO dates (used for testing)
                time.time = lambda: float(sde)
            build.write_upt(tmp, out_files)
        finally:
            time.time = real_time
        step("Verifying the written file")
        verify_upt(tmp, kern["img_name"], kmd5, rfs["img_name"], new_rdata)
        os.replace(tmp, out)
    except BaseException:
        if os.path.exists(tmp):
            os.remove(tmp)
        raise
    print(f"\nDONE in {time.time() - t0:.0f} s.\n"
          f"ByOS firmware: {out}\n"
          f"   size {os.path.getsize(out)} bytes, md5 {file_md5(out)}\n"
          + (f"   with the ByOS kernel (experimental): {kinfo['release']} ({kinfo['builder']}) {kinfo['build']}\n"
             if kinfo else "") + "\n"
          f"Next: copy this {out_name} and the ByOS/ folder from the release to the root\n"
          "of the SD card, then on the player: Settings > Firmware update > Via SD card.")
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description="Turn the official HiBy R3 II (2025) firmware v1.3 "
                                             "into the ByOS firmware.")
    ap.add_argument("upt", nargs="?", help="the official r3ii_2025.upt downloaded from HiBy")
    ap.add_argument("--out-dir", help="output folder (default: ByOS-<version> next to the input)")
    ap.add_argument("--no-pause", action="store_true", help="do not wait for Enter at the end (Windows)")
    ap.add_argument("--model", choices=[m["id"] for m in MODELS],
                    help="your player (default: " + MODEL + "); the file must be its official firmware")
    ap.add_argument("--kernel", choices=("stock", "byos"), default="stock",
                    help="stock (default): HiBy's own kernel. byos: EXPERIMENTAL, NOT RECOMMENDED, see the warning")
    ap.add_argument("--kernel-image", metavar="PATH",
                    help="the ByOS kernel image (xImage from os/kernel44/build.sh) for --kernel byos")
    ap.add_argument("--accept-kernel-risk", action="store_true",
                    help="with --kernel byos: you read the warning and accept that the player may become unusable")
    ap.add_argument("--list-models", action="store_true", help="show the players ByOS knows and exit")
    ap.add_argument("--overlay", help=argparse.SUPPRESS)
    ap.add_argument("--build-id", help=argparse.SUPPRESS)
    ap.add_argument("--allow-unsupported", action="store_true", help=argparse.SUPPRESS)   # the R1 alpha
    ap.add_argument("--accept-alpha-risk", action="store_true", help=argparse.SUPPRESS)   # automated tests only
    a = ap.parse_args(argv)
    if a.list_models:
        for m in MODELS:
            if m["supported"]:
                print(f"{m['id']:10} {m['name']}: starts from {byos_models.stock_line(m)}\n"
                      f"{'':10} download it from HiBy: {m['stock']['page']}")
            else:
                print(f"{m['id']:10} {m['name']}: coming soon (not supported yet)")
        return 0
    pause = os.name == "nt" and not a.no_pause
    rc = 0
    try:
        path = a.upt
        if not path:
            print("ByOS patcher: turns the official HiBy R3 II (2025) firmware v1.3 into ByOS.")
            print("Drag the official r3ii_2025.upt onto this window (or type its path) and press Enter.")
            path = input("> ").strip()
            if path.startswith("& "):
                path = path[2:].strip()
            path = path.strip('"').strip("'")
            if not path:
                raise PatchError("no file given")
        patch(path, a.out_dir, a.overlay, a.build_id, model=a.model, kernel=a.kernel,
              kernel_image=a.kernel_image, accept_kernel=a.accept_kernel_risk,
              allow_unsupported=a.allow_unsupported, accept_alpha=a.accept_alpha_risk)
    except PatchError as e:
        print("\nERROR:", e)
        rc = 1
    except (KeyboardInterrupt, EOFError):
        print("\nCancelled.")
        rc = 1
    except OSError as e:                        # unreadable input, read-only folder, disk full...
        print(f"\nERROR: {e.strerror or e}: {e.filename or ''}")
        print("Check that the file can be read and that its folder is writable (or use --out-dir).")
        rc = 1
    except Exception as e:                      # unexpected: show it, never leave a half file
        import traceback
        traceback.print_exc()
        print("\nERROR: unexpected failure:", e)
        print("Nothing was installed. Please report this error.")
        rc = 1
    if pause:
        try:
            input("\nPress Enter to close this window...")
        except (EOFError, KeyboardInterrupt):
            pass
    return rc


if __name__ == "__main__":
    sys.exit(main())
