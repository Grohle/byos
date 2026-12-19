#!/usr/bin/env python3
"""
Packages the ByOS patcher (tools/hibyos_patcher.py).

  python tools/build_patcher.py [--out DIR]   (Windows: builds the .exe too)
  python tools/build_patcher.py --alpha-model r1 --alpha-version 0.1.0-alpha [--out DIR]
      the same patcher packaged for a player that is not supported yet (the HiBy R1 alpha):
      ByOS-R1-Patcher-0.1.0-alpha-python.zip / -windows.zip, with that player's README
      (the warnings, the command with --model r1 --allow-unsupported and the phrase to type)

Produces in out/patcher/ (or DIR):
  ByOS-Patcher.exe                        (Windows only, PyInstaller one-file console app)
  ByOS-Patcher-<version>-windows.zip      (the .exe + README.txt + licenses/)
  ByOS-Patcher-<version>-python.zip       (pure Python version for macOS/Linux/Windows:
                                             patcher modules + overlay + bundled pycdlib
                                             + licenses/)

What is inside: our own files (overlay/), the patcher code and tools/vendor_edits.json, the
list of edits that the patcher applies to the official files it changes. No file of the
official firmware and no text of one: tools/build.py refuses to build if overlay/ holds a
non-image file that would replace an official file.

Both zips carry licenses/ (THIRD_PARTY_NOTICES.md and the licence texts of the third-party
components inside that artefact, chosen by tools/notices.py). Publish the zips: the bare
ByOS-Patcher.exe has no room for the notices next to it.

If PyInstaller or pycdlib are missing, a private virtual environment is created in
out/patcher/venv (out/ is not tracked by git) and the script re-runs itself there.
"""
import glob
import os
import re
import shutil
import subprocess
import sys
import zipfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(REPO, "tools")
OUT = os.path.join(REPO, "out", "patcher")
sys.path.insert(0, TOOLS)
import notices  # noqa: E402

MODULES = ["hibyos_patcher.py", "build.py", "vendor_edits.py", "squashfs.py", "lzo1x.py",
           "byos_models.py", "byos_kernel.py"]
# data files the modules read from their own folder (in the .exe: the PyInstaller bundle root)
DATA = ["vendor_edits.json", "models.json"]
ZIP_DATE = (2026, 1, 1, 0, 0, 0)

README_WIN = """ByOS patcher {v} for Windows
================================

ByOS does not include HiBy's firmware. This program turns YOUR copy of the official
HiBy R3 II (2025) firmware v1.3 into the ByOS firmware, on your computer.

1. Download the official firmware r3ii_2025.upt (v1.3) from HiBy's website.
2. Drag r3ii_2025.upt onto ByOS-Patcher.exe
   (or double-click ByOS-Patcher.exe and drag the file into the window, then Enter;
    or from a terminal: ByOS-Patcher.exe C:\\path\\to\\r3ii_2025.upt).
3. The ByOS firmware is written to a "ByOS-{v}" folder next to your official file:
      ByOS-{v}\\r3ii_2025.upt
   Your original file is never modified.
4. Copy that r3ii_2025.upt and the ByOS/ folder from the release to the root of the
   SD card, then on the player: Settings > Firmware update > Via SD card.

The patcher only accepts the exact official file (md5 0d16d09c1458dd2f2cdaf38d0047917a).
It checks every step and writes nothing if anything is unexpected.
ByOS-Patcher.exe --list-models shows the players ByOS knows (the HiBy R1 is coming soon).
Windows SmartScreen may warn because the program is not signed: "More info" > "Run anyway".

Third-party software: this program contains the Python runtime, the PyInstaller bootloader,
pycdlib and a few small programs that it adds to the firmware. Their notices and licence
texts are in the "licenses" folder; start with the file THIRD_PARTY_NOTICES.md in it.
"""

README_PY = """ByOS patcher {v} (Python version: macOS, Linux, Windows)
==========================================================

ByOS does not include HiBy's firmware. This program turns YOUR copy of the official
HiBy R3 II (2025) firmware v1.3 into the ByOS firmware, on your computer.
It is pure Python: no other tools, no root/administrator rights.

Requirements: Python 3.8 or newer (macOS: python.org installer or Homebrew; Linux: the
system python3). The pycdlib library is included in vendor/ (LGPL-2.1, see
vendor/pycdlib-LICENSE.txt), nothing to install.

1. Download the official firmware r3ii_2025.upt (v1.3) from HiBy's website.
2. Open a terminal in this folder and run:
      python3 hibyos_patcher.py /path/to/r3ii_2025.upt
   (Windows: py hibyos_patcher.py C:\\path\\to\\r3ii_2025.upt)
3. The ByOS firmware is written to a "ByOS-{v}" folder next to your official file:
      ByOS-{v}/r3ii_2025.upt
   Your original file is never modified.
4. Copy that r3ii_2025.upt and the ByOS/ folder from the release to the root of the
   SD card, then on the player: Settings > Firmware update > Via SD card.

The patcher only accepts the exact official file (md5 0d16d09c1458dd2f2cdaf38d0047917a).
It checks every step and writes nothing if anything is unexpected.

Third-party software: vendor/pycdlib and a few small programs in overlay/ that the patcher
adds to the firmware. Their notices and licence texts are in the licenses folder, starting
with licenses/THIRD_PARTY_NOTICES.md.
"""

README_KERNEL = """
Optional ByOS kernel (EXPERIMENTAL, NOT RECOMMENDED)
----------------------------------------------------
This package also carries the ByOS kernel (kernel/{model}/xImage). It is used only with
--kernel byos and after you accept the warning (--accept-kernel-risk, or typing "yes"):
it replaces the player's system kernel, it was tested only in an emulator, and if it does
not start, the HiBy R3 II (2025) has no button combination to recover today.
It is free software (GPL-2.0); see licenses/THIRD_PARTY_NOTICES.md, "Linux kernel
(optional ByOS kernel)", for where its complete source code is.
"""


README_ALPHA = """ByOS for the {name}: Patcher {av} (ALPHA)
{line}

READ THIS FIRST
 - This is an ALPHA, and it is OPTIONAL.
 - It has NEVER been tested on a real {name}: only in an emulator (a virtual player).
 - You use it AT YOUR OWN RISK. The player may not start, and the touch screen, buttons,
   battery, charging, Wi-Fi or other parts may not work.
 - In the ByOS apps (Android, Windows) the {name} stays "coming soon"; this alpha is
   only for testers who accept the risk. Read the release notes before you start: they
   list what was never tested and how to go back to HiBy's firmware.

ByOS does not include HiBy's firmware. This program turns YOUR copy of HiBy's
official firmware into the ByOS firmware, on your computer. It only accepts this file:
   {stock}
   {file}, {size} bytes, md5 {md5}
   sha256 {sha256}
   from HiBy: {page}

1. Download {file} ({stock_short}) from HiBy's page above.
2. Run the patcher from a terminal window (it asks you to type a confirmation, so it does
   not work by dragging the file onto it):
      Windows:      ByOS-Patcher.exe --model {id} --allow-unsupported C:\\path\\to\\{file}
      Python:       python3 hibyos_patcher.py --model {id} --allow-unsupported /path/to/{file}
                    (Windows: py hibyos_patcher.py --model {id} --allow-unsupported C:\\path\\to\\{file})
3. It checks the file, shows the alpha warning and asks you to type exactly:
      {phrase}
   Anything else (or Enter alone) stops it, and nothing is written.
4. The ByOS firmware is written to a "ByOS-{v}" folder next to your official file:
      ByOS-{v}/{out}
   ({v} is the version of the ByOS system files inside it, shared with the R3 II; the
   {name} alpha itself is {av}.) Your original file is never modified.
5. Unzip ByOS-{ID}-sd-{av}.zip of the same release to the root of the SD card (it makes
   ByOS/payload-{id}; a ByOS/payload folder of an R3 II on the same card is left alone),
   copy that {out} to the root of the card too, then use HiBy's own firmware update from
   the SD card on the player (this step was never tried on a real {name}).

Third-party software: see the licenses folder, starting with THIRD_PARTY_NOTICES.md.
"""


def alpha_readme(model_id, av, v):
    """README of an alpha Patcher package (a player whose "supported" is false)."""
    import byos_models
    import hibyos_patcher
    spec = byos_models.by_id(byos_models.load(), model_id)
    s = spec["stock"]
    head = f"ByOS for the {spec['name']}: Patcher {av} (ALPHA)"
    return README_ALPHA.format(name=spec["name"], av=av, v=v, line="=" * len(head), stock=s["label"],
                               stock_short=s["label"].replace(spec["name"] + ", ", ""), file=s["file"],
                               size=s["size"], md5=s["md5"], sha256=s["sha256"], page=s["page"], id=model_id,
                               ID=model_id.upper(), out=spec["out_name"], phrase=hibyos_patcher.alpha_phrase(spec))


def version():
    t = open(os.path.join(REPO, "overlay", "usr", "bin", "hibymod"), encoding="utf-8").read()
    return re.search(r"ByOS (\d+(?:\.\d+)+)", t).group(1)


def ensure_tools():
    try:
        import PyInstaller  # noqa: F401
        import pycdlib  # noqa: F401
        return
    except ImportError:
        pass
    if os.environ.get("HIBYOS_PATCHER_VENV"):
        sys.exit("PyInstaller/pycdlib still missing inside the build venv")
    venv = os.path.join(REPO, "out", "patcher", "venv")
    py = os.path.join(venv, "Scripts", "python.exe") if os.name == "nt" else os.path.join(venv, "bin", "python")
    if not os.path.exists(py):
        print("== Creating", venv)
        subprocess.check_call([sys.executable, "-m", "venv", venv])
    subprocess.check_call([py, "-m", "pip", "-q", "install", "pycdlib", "pyinstaller"])
    env = dict(os.environ, HIBYOS_PATCHER_VENV="1")
    sys.exit(subprocess.call([py, os.path.abspath(__file__)] + sys.argv[1:], env=env))


def add_tree(z, src, arc):
    for d, dirs, names in os.walk(src):
        dirs.sort()
        for n in sorted(names):
            p = os.path.join(d, n)
            rel = os.path.relpath(p, src).replace(os.sep, "/")
            add_file(z, p, f"{arc}/{rel}")


def add_file(z, path, arc, data=None):
    zi = zipfile.ZipInfo(arc, ZIP_DATE)
    zi.compress_type = zipfile.ZIP_DEFLATED
    zi.external_attr = (0o755 if arc.endswith(".py") or arc.endswith(".exe") else 0o644) << 16
    z.writestr(zi, data if data is not None else open(path, "rb").read())


def add_notices(z, artefact, arc):
    """THIRD_PARTY_NOTICES.md + the licence texts of `artefact` (tools/notices.py) as arc/<name>."""
    for rel in notices.files_for(artefact):
        add_file(z, os.path.join(REPO, *rel.split("/")), f"{arc}/{os.path.basename(rel)}")


def pycdlib_files():
    import pycdlib
    pkg = os.path.dirname(pycdlib.__file__)
    lic = None
    for dist in glob.glob(os.path.join(os.path.dirname(pkg), "pycdlib-*.dist-info")):
        for cand in glob.glob(os.path.join(dist, "**", "*"), recursive=True):
            if re.search(r"(LICEN[CS]E|COPYING)", os.path.basename(cand), re.I) and os.path.isfile(cand):
                lic = cand
    return pkg, lic


def main():
    global OUT
    import argparse
    ap = argparse.ArgumentParser(usage=__doc__)
    ap.add_argument("--out")
    # the optional ByOS kernel (os/kernel44/build.sh --profile k4-cpufreq-nodtb: no device tree inside,
    # the patcher adds the user's own): GPL-2.0, published only with its source offer
    ap.add_argument("--kernel-image", metavar="XIMAGE")
    # an alpha package for a player that is not supported yet (the HiBy R1): the same patcher, named
    # ByOS-R1-Patcher-<alpha version>-*.zip, with that player's README (warnings, command, phrase)
    ap.add_argument("--alpha-model", metavar="ID")
    ap.add_argument("--alpha-version", metavar="X.Y.Z-alpha")
    a = ap.parse_args()
    if a.out:
        OUT = os.path.abspath(a.out)
    kimage = os.path.abspath(a.kernel_image) if a.kernel_image else None
    if kimage and not os.path.isfile(kimage):
        sys.exit(f"--kernel-image: {kimage} not found")
    if bool(a.alpha_model) != bool(a.alpha_version):
        sys.exit("--alpha-model and --alpha-version go together")
    if a.alpha_version and not re.fullmatch(r"[0-9]+(\.[0-9]+)+-[A-Za-z0-9.]+", a.alpha_version):
        sys.exit(f"--alpha-version {a.alpha_version!r}: a pre-release version like 0.1.0-alpha")
    if kimage and a.alpha_model:
        sys.exit("--kernel-image is not offered in an alpha package")
    ensure_tools()
    import hibyos_patcher                         # the player the patcher builds for (needs pycdlib)
    kmodel = hibyos_patcher.MODEL
    v = version()
    alpha = None
    if a.alpha_model:
        import byos_models
        try:
            spec = byos_models.by_id(hibyos_patcher.MODELS, a.alpha_model)
        except byos_models.ModelError as e:
            sys.exit(f"--alpha-model: {e}")
        if spec["supported"]:
            sys.exit(f"--alpha-model: the {spec['name']} is supported: build the normal package")
        alpha = alpha_readme(a.alpha_model, a.alpha_version, v)
    os.makedirs(OUT, exist_ok=True)
    problems = notices.check()
    if problems:
        sys.exit("ERROR: third-party notices incomplete:\n  " + "\n  ".join(problems))
    print("ByOS patcher", v)
    stem = f"ByOS-{a.alpha_model.upper()}-Patcher-{a.alpha_version}" if alpha else f"ByOS-Patcher-{v}"

    # ---- pure Python zip
    pyzip = os.path.join(OUT, f"{stem}-python.zip")
    top = stem
    pkg, lic = pycdlib_files()
    with zipfile.ZipFile(pyzip, "w") as z:
        readme = alpha or (README_PY.format(v=v) + (README_KERNEL.format(model=kmodel) if kimage else ""))
        add_file(z, None, f"{top}/README.txt", readme.encode())
        for m in MODULES + DATA:
            add_file(z, os.path.join(TOOLS, m), f"{top}/{m}")
        add_tree(z, os.path.join(REPO, "overlay"), f"{top}/overlay")
        add_tree(z, os.path.join(REPO, "overlay_kernel"), f"{top}/overlay_kernel")
        if kimage:
            add_file(z, kimage, f"{top}/kernel/{kmodel}/xImage")
        add_notices(z, "patcher-python", f"{top}/licenses")
        for d, dirs, names in os.walk(pkg):
            dirs[:] = sorted(x for x in dirs if x != "__pycache__")
            for n in sorted(names):
                if n.endswith(".py") or n == "py.typed":
                    p = os.path.join(d, n)
                    rel = os.path.relpath(p, pkg).replace(os.sep, "/")
                    add_file(z, p, f"{top}/vendor/pycdlib/{rel}")
        if lic:
            add_file(z, lic, f"{top}/vendor/pycdlib-LICENSE.txt")
        else:
            print("WARNING: pycdlib license file not found")
    print("->", pyzip, os.path.getsize(pyzip), "bytes")

    # ---- Windows exe
    if os.name != "nt":
        print("(not on Windows: the .exe is not built)")
        return
    work = os.path.join(OUT, "build")
    shutil.rmtree(work, ignore_errors=True)
    cmd = [sys.executable, "-m", "PyInstaller", "--noconfirm", "--clean", "--onefile", "--console",
           "--name", "ByOS-Patcher", "--distpath", OUT, "--workpath", work, "--specpath", work,
           "--paths", TOOLS, "--hidden-import", "build", "--hidden-import", "squashfs",
           "--hidden-import", "lzo1x", "--hidden-import", "vendor_edits", "--hidden-import", "byos_models",
           "--hidden-import", "byos_kernel", "--exclude-module", "tkinter",
           "--add-data", os.path.join(REPO, "overlay") + os.pathsep + "overlay",
           "--add-data", os.path.join(REPO, "overlay_kernel") + os.pathsep + "overlay_kernel"]
    for d in DATA:
        cmd += ["--add-data", os.path.join(TOOLS, d) + os.pathsep + "."]
    if kimage:
        cmd += ["--add-data", kimage + os.pathsep + f"kernel/{kmodel}"]
    cmd.append(os.path.join(TOOLS, "hibyos_patcher.py"))
    print("+", " ".join(cmd))
    subprocess.check_call(cmd)
    exe = os.path.join(OUT, "ByOS-Patcher.exe")
    winzip = os.path.join(OUT, f"{stem}-windows.zip")
    with zipfile.ZipFile(winzip, "w") as z:
        add_file(z, exe, f"{stem}/ByOS-Patcher.exe")
        add_file(z, None, f"{stem}/README.txt",
                 (alpha or (README_WIN.format(v=v) + (README_KERNEL.format(model=kmodel) if kimage else "")))
                 .replace("\n", "\r\n").encode())
        add_notices(z, "patcher-windows", f"{stem}/licenses")
    print("->", exe, os.path.getsize(exe), "bytes")
    print("->", winzip, os.path.getsize(winzip), "bytes")


if __name__ == "__main__":
    main()
