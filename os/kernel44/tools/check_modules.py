#!/usr/bin/env python3
"""Static check of the user's stock vendor modules against a built kernel.

  check_modules.py --system-map System.map --rootfs rootfs.squashfs|DIR [--nm NM]
                   [--stock-kallsyms FILE]

For every module_driver/*.ko of the stock rootfs: its vermagic, and every
undefined symbol it imports, which must be exported by the kernel
(__ksymtab_<sym> in System.map) or by another stock module. A missing symbol
means that module would fail to insmod ("Unknown symbol"). Nothing is copied
anywhere: the rootfs is only read (unsquashfs into a temporary directory).
"""
import argparse, os, re, shutil, subprocess, sys, tempfile


def sh(cmd):
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--system-map", required=True)
    ap.add_argument("--rootfs", required=True)
    ap.add_argument("--nm", default="mips-linux-gnu-nm")
    ap.add_argument("--stock-kallsyms")
    a = ap.parse_args()
    tmp = None
    root = a.rootfs
    if os.path.isfile(root):
        tmp = tempfile.mkdtemp(prefix="k4-rootfs-")
        subprocess.run(["unsquashfs", "-no-progress", "-d", tmp + "/r", root, "module_driver"],
                       check=True, stdout=subprocess.DEVNULL)
        root = tmp + "/r"
    mdir = os.path.join(root, "module_driver")
    kos = sorted(f for f in os.listdir(mdir) if f.endswith(".ko"))
    exported = set()
    for line in open(a.system_map):
        p = line.split()
        if len(p) == 3 and p[2].startswith("__ksymtab_"):
            exported.add(p[2][len("__ksymtab_"):])
    mod_exports, undef, vermagic = {}, {}, {}
    for k in kos:
        path = os.path.join(mdir, k)
        syms = sh([a.nm, path])
        mod_exports[k] = {m.group(1) for m in re.finditer(r" __ksymtab_(\S+)$", syms, re.M)}
        undef[k] = sorted({l.split()[-1] for l in sh([a.nm, "-u", path]).splitlines() if l.strip()})
        info = subprocess.run(["strings", path], capture_output=True, text=True).stdout
        vm = re.search(r"^vermagic=(.*)$", info, re.M)
        vermagic[k] = vm.group(1) if vm else "?"
    all_mod_exports = set().union(*mod_exports.values()) if mod_exports else set()
    missing_total = 0
    print(f"  {len(kos)} stock modules, kernel exports {len(exported)} symbols")
    for k in kos:
        miss = [s for s in undef[k] if s not in exported and s not in all_mod_exports]
        missing_total += len(miss)
        print(f"  {k:36s} vermagic '{vermagic[k]}' imports {len(undef[k]):4d} missing {len(miss)}"
              + (": " + " ".join(miss) if miss else ""))
    need = sorted({s for k in kos for s in undef[k]} - all_mod_exports)
    print(f"  distinct kernel symbols imported by the stock modules: {len(need)}; missing: {missing_total}")
    if a.stock_kallsyms:
        stock = {l.split()[-1] for l in open(a.stock_kallsyms) if l.strip()}
        st_exp = {s[len("__ksymtab_"):] for s in stock if s.startswith("__ksymtab_")}
        if st_exp:
            print(f"  stock exports {len(st_exp)}; exported by stock but not by this kernel: "
                  f"{len(st_exp - exported)}; new exports here: {len(exported - st_exp)}")
    if tmp:
        shutil.rmtree(tmp, ignore_errors=True)
    if missing_total:
        print("MODULE_CHECK_FAIL")
        sys.exit(1)
    print("MODULE_CHECK_OK")


if __name__ == "__main__":
    main()
