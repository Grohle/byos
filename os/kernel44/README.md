# os/kernel44: our own build of the stock Linux 4.4.94+ (K4)

Rebuilds the kernel the HiBy R3 II (2025) and HiBy R1 ship (Linux 4.4.94+,
Ingenic X1600 SDK) so that the **unmodified stock rootfs** (stock
`hiby_player`, stock scripts, all stock vendor `.ko` blobs) keeps running,
and adds:

| profile | what it adds on top of the stock-equivalent kernel |
|---|---|
| `baseline` | nothing: the reproduction of the stock kernel (proof of the recipe) |
| `k4` | `CONFIG_SWAP`, `CONFIG_ZSMALLOC`, `CONFIG_ZRAM` (+ built-in LZ4/LZO backends); kit patch 0013 (highatomic-reserve guard); `patches/0002` (OOM killer: recheck the watermark before killing a second victim) |
| `k4-cpufreq` | `k4` + cpufreq core/governors (default `performance`) + `patches/0001` (our X1600 CPCCR-divider driver) |

Recommended: `k4-cpufreq`. Findings, ABI analysis and all VM evidence:
`docs/research_kernel44_zram.md`. **Nothing here has been run on a real
device. Do not flash an R3 II before reading §10 of that document.**

## Inputs (nothing from HiBy or Ingenic is in this repository)

| input | pin | where from |
|---|---|---|
| Ingenic X1600 SDK `ingenic-linux-kernel4.4.94-x1600-v6.0-20240606.tar.bz2` (kernel tree + `prebuilts/toolchains/mips-gcc720-glibc229`, GCC 7.2.0) | sha256 `3e8c101b7c12667dcfed888e2eda63cfa833c6e20f22569e2b646c40f8523641` (1 060 590 289 B) | <https://github.com/Starnished66/compas-kernel/releases/tag/sdk-x1600-v6.0-20240606> (Ingenic's FTP no longer serves it) |
| kit patches 0001-0018 | `https://github.com/Starnished66/compas-kernel` @ `7154e8a928fe4e839787f5aa7d36766abc5b0f1c`; each patch's sha256 is in `build.sh` | cloned by `build.sh` (GPL-2.0) |
| stock kernel image of **your** firmware (`xImage` from the `.upt`, or `mtd1`; the `.upt` itself is accepted) | tested: R3 II 2025 v1.3 `.upt` `764f0c67…d81a`, xImage `0a3d2556…0e8e`; R1 `.upt` `9aada819…ba60`, xImage `1e0d934f…7112` | user-supplied; its built-in DTB (sha256 `8e99b1a2…3b33751`, same on both) is extracted at build time and compiled back byte for byte |
| stock rootfs (optional: static module check) | | user-supplied, only read |
| `mkimage` | u-boot-tools (tested: Ubuntu 24.04 `2025.10-0ubuntu0.24.04.4`, deb sha256 `5840a861443b5b1c9ec95513b449d62cb34ff7911a75f41bf56e178269c2e5ba`) | host package, or `apt-get download u-boot-tools && dpkg -x` without root, then `MKIMAGE=` |

Host: Linux/WSL2 x86-64, `gcc`, `make`, `bc`, `perl`, `python3`, `rsync`,
`patch`, `git`, `unsquashfs`. No root, no docker. The 4.4 tree uses its
shipped kconfig/dtc parsers (no bison/flex); host GCC 13 needs
`HOSTCC="gcc -fcommon"`, which `build.sh` sets.

## Build

```bash
os/kernel44/build.sh --sdk-tarball ~/dl/ingenic-linux-kernel4.4.94-x1600-v6.0-20240606.tar.bz2 \
    --stock-ximage ~/hiby/orig/r3ii_2025.upt --stock-rootfs stock/r3ii_2025/rootfs.squashfs \
    --profile k4-cpufreq --model r3ii_2025 --work ~/hiby/os-work/kernel44/build --jobs 8
# R1: --model r1 with the R1 .upt/rootfs. Same kernel (both stock kernels are one
# build with one DTB); only the static module check differs.
```

Steps: verify + extract the SDK once; clone the kit at the pinned commit
and check each patch's sha256; fresh tree; `.scmversion` = `+` (vermagic
`4.4.94+`); patches; `x1600_halley6_module_base_linux_sfc_nand_defconfig`;
the stock DTB decompiled into `x1600_halley6_module_base.dts`; fragments
merged (an option that does not stick aborts the build); vermagic options
checked; `make xImage`; checks: vermagic string, uImage CRCs, **embedded DTB
byte-identical to the stock one**, size <= 5 MiB, and (with
`--stock-rootfs`) every symbol every stock module imports is exported.
Outputs in `WORK/out`: `xImage-NAME`, `config-NAME`, `System.map-NAME`,
`vmlinux-NAME`, `SHA256SUMS-NAME`, `modules-NAME.txt`. A full build takes
~4 min at -j20, ~8 min at -j8. `SOURCE_DATE_EPOCH` and the build user/host
are fixed so two builds of the same inputs give the same `.config` and
`System.map`.

Image format (what the HiBy SPL loads): U-Boot legacy uImage, `-A mips -O
linux -T kernel -C none`, load = entry = `0x80F00000`, payload = Ingenic
self-decompressing zImage (gzip'd `vmlinux.bin`, kernel linked at
`0x80010000`). `make uImage` would not boot. Sizes: stock 3 731 520 B,
baseline 3 731 520 B, k4-cpufreq 3 776 576 B; the `kernel` partition is
5 242 880 B.

## Files

| file | |
|---|---|
| `build.sh` | the recipe |
| `config/stock-required.fragment` | what the vendor modules link against (compas-kernel, from MatthewBriggs' `r1-required.config`) |
| `config/stock-parity.fragment` | stock-equivalent choices (compas-kernel r3ii_2025 parity) + K4 additions found against the stock symbol table (KEYS, CIFS/SMB2, NTFS rw, FSCACHE, DNS_RESOLVER, CRYPTOLOOP) and against stock behaviour (`USB_DWC2_QUICK_START` off) |
| `config/zram.fragment` | SWAP, ZSMALLOC, ZRAM, ZRAM_LZ4_COMPRESS |
| `config/cpufreq.fragment` | CPU_FREQ, stats, governors (default performance), X1600_CPUFREQ |
| `patches/0001-x1600-cpufreq-cpccr-divider.patch` | our cpufreq driver: CPCCR CPU/L2C dividers only; APLL/MPLL/EPLL, muxes and regulators never written; never above the boot CPU or L2C clock; a step is kept only if CPU and L2C stay >= AHB0/AHB2 (read at probe). On these boards: 1104 / 552 / 368 MHz (276 MHz dropped) |
| `patches/0002-oom-recheck-watermark-before-kill.patch` | 4.4 OOM killer: before killing the chosen victim, check whether memory came back (previous victim just exited); fixes the spurious second kill of `hiby_player` seen on the stock kernel too |
| `tools/stock_extract.py` | uImage header/CRC, gzip payload and built-in DTB of an xImage or `.upt` |
| `tools/check_modules.py` | static vermagic + import check of the stock `.ko` against `System.map` |
| `tools/abiprobe/`, `tools/abi_diff.py` | DWARF layout of every struct/union/enum of the vendor-relevant headers, diffed between two configured trees |
| `vmtest/` | the VM probe and runners that produced the evidence (below) |
| `recovery/` | boot guard prototype (VM only): `S00bootguard` (boot counter in `ota` block 2, recovery key, switch to stock recovery), `bgwd.c` (watchdog helper), `sadc_probe.sh` (read-only key-ladder probe), `vmtest/recovery_vm.sh`; see `docs/research_bootloader.md` §4–§9 |

ABI check between two built trees:

```bash
make -C WORK/src-NAME ARCH=mips CROSS_COMPILE=mips-linux-gnu- "HOSTCC=gcc -fcommon" M=$PWD/copy-of-tools-abiprobe modules
python3 tools/abi_diff.py dump copy-of-tools-abiprobe/abi_probe.o > NAME.json   # needs pyelftools
python3 tools/abi_diff.py diff baseline.json NAME.json
```

## zram on the device (stock userland)

The stock busybox (1.31.1) already has `mkswap`/`swapon`/`swapoff`; the
stock `inittab` runs `swapon -a`. One boot script is enough (on the stock
kernel `/sys/block/zram0` does not exist and it does nothing):

```sh
[ -e /sys/block/zram0 ] || exit 0
echo lz4 > /sys/block/zram0/comp_algorithm
echo 1   > /sys/block/zram0/max_comp_streams
echo 24M > /sys/block/zram0/disksize
echo 12M > /sys/block/zram0/mem_limit
mkswap /dev/zram0 && swapon /dev/zram0
echo 100 > /proc/sys/vm/swappiness
```

Recommended: **disksize 24-32 MiB, `mem_limit` 12 MiB, swappiness 100, LZ4**.
Numbers behind it (VM, `memhog` pages ~3:1 compressible, 56.9 MB MemTotal,
~24 MB MemAvailable with the player idle): without swap the hog is
OOM-killed at 20-22 MB; with 32 MiB zram it reaches 44-46 MB. zram held up
to 25.9 MB of pages in 7.7 MB (3.3:1), and `mem_used_max` never exceeded
10 MB in any run, so a 12 MiB `mem_limit` caps the RAM zram can take
without cutting the measured peak; 24 MiB disksize at ~3:1 is ~8 MB of RAM.
`/dev/zram1` also exists (this tree's default is two devices); leave it
unused.

## What the VM proves, and what it does not

Proven in the emulated X1600 (`-M x1600`, stock SPL from the user's mtd0,
user's `.upt`): the SPL loads and starts our image from `kernel`; stock DTB;
NAND, squashfs, stock init; the stock modules load exactly as on the stock
kernel (same list, sizes, dependencies, same error lines from unmodelled
hardware); the stock UI draws (pixel-identical screendumps); zram swap works;
cpufreq programs CPCCR as designed; the player survives the memory-pressure
runs listed in the research doc; the player's own auto power-off powers down
cleanly (after the `USB_DWC2_QUICK_START` fix).

Not proven (no real device was used): boot on real DDR/caches/NAND; audio
(the VM has no AIC/I2S/ES9219/HBC3000 model: no PCM ever played), Wi-Fi and
Bluetooth (`cywdhd` never talked to a chip), USB device/host, touch on the
R3 II, suspend/resume, charging/PMIC, real timing under cpufreq (QEMU runs
at one speed), long-run stability, the highatomic trigger (Wi-Fi + SD
writeback). The R3 II has no recovery key combination with the stock
bootloader: a kernel that does not boot there is a serious problem.

## VM test harness (`vmtest/`)

| file | |
|---|---|
| `S99k4probe` | init.d hook added to the stock squashfs (VM only; must be mode 755): waits for `hiby_player`, dumps version, `/proc/modules`, meminfo, `/proc/swaps`, cpufreq sysfs (cycles the steps, reads CPCCR and the PLL/I2S/LCD/MSC/SFC/OST clock registers with `devmem`), zram, pagetypeinfo, dmesg errors to the serial console; per `/etc/k4.conf` sets up zram and runs `k4memhog`; reports the player's pid and CPU ticks after the pressure |
| `memhog.c` | static MIPS memory hog (zig cc, musl), pages ~3:1 compressible |
| `nand_image-overlay.patch` | adds `--overlay DIR` (and `-all-root`) to `apps/harness_vm/x1600/nand_image.py` |
| `k4boot.sh`, `launch.sh`, `queue.sh`, `shot.sh` | build the NAND image, boot one VM at a time (refuses a second one, waits for memory, refuses below 5 GB free on C:), screendumps over HMP, deletes the 128 MiB NAND image after the run |
| `confs/*.conf` | probe modes (info, zram, pressure 64/40 MB with and without zram) |
| `summarize.py` | one line per pressure run: peak, swap/zram use, OOM victims, spared kills, player alive |

The scripts assume the private work directory `~/hiby/os-work/kernel44`.

## Licences

Kernel, kit patches and our patches are GPL-2.0. A built `xImage` is a
GPL-2.0 binary: whoever distributes it must offer the complete corresponding
source (SDK kernel tree + kit patches at the pinned commit + `patches/` +
the exact `.config` + this script). The DTB inside it is compiled from the
user's own stock image and is not ours to publish; the vendor `.ko` blobs
stay untouched in the user's rootfs. See `docs/research_kernel44_zram.md`,
section Distribution.

Credits: Starnished66/compas-kernel (kit, fragments, patches; itself from
Jepl4r's hiby-custom-kernel) and MatthewBriggs/hiby-r1-linux-kernel-compiling
(method, required options, kit patches 0001/0002/0013).
