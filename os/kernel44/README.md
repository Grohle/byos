# os/kernel44: our own build of the stock Linux 4.4.94+ (K4)

Rebuilds the kernel the HiBy R3 II (2025) and HiBy R1 ship (Linux 4.4.94+,
Ingenic X1600 SDK) so that the **unmodified stock rootfs** (stock
`hiby_player`, stock scripts, all stock vendor `.ko` blobs) keeps running,
and adds:

| profile | what it adds on top of the stock-equivalent kernel |
|---|---|
| `baseline` | nothing: the reproduction of the stock kernel (proof of the recipe) |
| `k4` | `CONFIG_SWAP`, `CONFIG_ZSMALLOC`, `CONFIG_ZRAM` (+ built-in LZ4/LZO backends); kit patch 0013 (highatomic-reserve guard); `patches/0002` (OOM killer: recheck the watermark before killing a second victim); `patches/0008`-`0021` (writers into memory they no longer own, below) |
| `k4-cpufreq` | `k4` + cpufreq core/governors (default `performance`) + `patches/0001` (our X1600 CPCCR-divider driver) |
| `k4-cpufreq-nodtb` | `k4-cpufreq` with **no device tree inside**: the publishable image (below), and the **boot guard** (`patches/0006`, `config/bootguard.fragment`; below) |

Findings, ABI analysis and all VM evidence: `docs/research_kernel44_zram.md`.

**On a real player (one R3 II (2025), since 2026-12-24) only `k4` has run, started from RAM by
`ramboot/` with nothing flashed.** `k4-cpufreq` hangs there right after "Freeing unused kernel
memory" (the VM does not show it; `cpufreq.off=1` avoids it), and `k4-cpufreq-nodtb` has the same
driver: neither is recommended or published until that is solved. No image of this folder has been flashed on a real player: do not flash an R3 II
before reading §10 of that document.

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

## Publishable image (`k4-cpufreq-nodtb`)

HiBy's device tree is not ours to distribute, so the image we publish carries none; the
Patcher (`tools/byos_kernel.py`, and `Kernel.kt` in the apps) puts the user's own in at patch
time. How:

- The stock kernel builds its DTB in (`CONFIG_BUILTIN_DTB`, forced by `MACH_INGENIC` and
  `SOC_X1600`; `prom_init` falls back to `__dtb_start`). `patches/0004` drops those two
  `select`s and `config/appended-dtb.fragment` turns `BUILTIN_DTB` off: no DTB object is
  linked (neither `arch/mips/boot/dts` nor `module_drivers/dts`).
- `CONFIG_MIPS_RAW_APPENDED_DTB` (already in the defconfig) reserves 1 MiB at `__appended_dtb`,
  which is exactly where `vmlinux.bin` ends. Upstream `head.S` would hand a DTB found there to
  `prom_init` as UHI arguments (a0 = -2, a1 = DTB), which throws away the argc/argv the HiBy
  SPL passes (the command line: console, root, mem; `MIPS_CMDLINE_FROM_BOOTLOADER`): the first
  VM boot stopped silently that way. `patches/0005` keeps a0/a1 on XBurst and lets `prom_init`
  look at `__appended_dtb` first.
- Ingenic's `zcompressed` loader has no appended-DTB support and clears its BSS right after
  its image, so nothing can be appended to the xImage itself. Instead `patches/0003` lets
  `tools/dtb_slot.py` make the gzip'd `vmlinux.bin`: deflate with a full flush, then one final
  *stored* block of 32,768 zero bytes. Decompressed, that block lands exactly at
  `__appended_dtb` (`dtb_slot.py` checks `len(vmlinux.bin) == __appended_dtb - _text`).
- The Patcher overwrites those stored bytes with the user's DTB, recomputes the gzip CRC32
  and the uImage CRCs. Same size, same `IMAGESIZE` in the loader, no boot code changed.

`build.sh` checks the published image (`dtb_slot.py check`: slot present and empty, no FDT
magic in the image or in the decompressed kernel), then grafts the stock DTB into a copy with
the Patcher's code and checks with `stock_extract.py` that the stock DTB comes back byte for
byte. ABI against `k4-cpufreq` (`tools/abiprobe`, `abi_diff.py`): 1,493 structs and 5,337
enumerators each, 0 differences; the only `.config` difference is `CONFIG_BUILTIN_DTB`.

**Published image** (added to the ByOS 1.2.4 app bundle, `kernel/r3ii_2025/xImage`): built from
commit `0598aea809fe34cfead2362723a98765d1a91d71`, 3,813,440 B, sha256
`409c689b5fffa51d199ab13c155fe6562acf32523a09f4263b4567161f420480`
(config `b619c77b…90c8`, System.map `41263cad…b001`).

**Not yet bit-for-bit reproducible.** Two builds of the same commit with the same inputs (an
earlier one in another work folder gave xImage `dacc20e1…70a4`) have identical `.config`,
`System.map`, version string (the build date is fixed) and readable strings, but their `vmlinux`
differs in 40 bytes (between offsets 5,809,281 and 8,008,232), so the compressed xImage differs
too. The cause is not found yet; until it is, the published hash above is the reference, and
a rebuild is checked by `.config`, `System.map` and the module check rather than by its hash.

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
| `config/appended-dtb.fragment` | `BUILTIN_DTB` off, `MIPS_RAW_APPENDED_DTB` on (profile `k4-cpufreq-nodtb`) |
| `patches/0003-zcompressed-dtb-slot.patch` | the zcompressed Makefile calls `tools/dtb_slot.py` for `vmlinux.bin.gz` when `BYOS_DTB_SLOT` is given |
| `patches/0004-x1600-builtin-dtb-optional.patch` | `MACH_INGENIC` and `SOC_X1600` no longer force `BUILTIN_DTB` |
| `patches/0005-xburst-appended-dtb-keeps-cmdline.patch` | on XBurst `prom_init` takes the appended DTB itself, so the SPL's argc/argv stay the command line |
| `tools/dtb_slot.py` | makes the gzip with the empty DTB slot; `check` proves an image carries no DTB |
| `tools/stock_extract.py` | uImage header/CRC, gzip payload and built-in DTB of an xImage or `.upt` |
| `tools/check_modules.py` | static vermagic + import check of the stock `.ko` against `System.map` |
| `tools/abiprobe/`, `tools/abi_diff.py` | DWARF layout of every struct/union/enum of the vendor-relevant headers, diffed between two configured trees |
| `vmtest/` | the VM probe and runners that produced the evidence (below) |
| `patches/0006-byos-bootguard.patch` | `drivers/misc/byos_bootguard.c`: X1600 watchdog armed at `core_initcall`, boot counter in `ota` block 2 from the kernel, `ota:kernel2` + reset after 2 starts that never reported `/tmp/bootguard.healthy` (deadline 300 s), `/proc/bootguard`; new code only (ABI diff 0) |
| `patches/0007-byos-bringup-aids.patch` | for test starts on a player without a serial console: `byos_logsync` (the log survives a reset in RAM) and `byos_deadline=SECONDS` (an unconditional restart); not in any profile, add it with `--patch` |
| `patches/0008`-`0021` | see "Memory corruption" below; every profile but `baseline` |
| `ramboot/` | starts a kernel from RAM on top of the one in flash: `byos_ramboot.ko` (loads and checks the image, quiets the flash controller, the PDMA and the USB core, arms the watchdog and jumps), `byoskernel.sh` (on, off, one-shot try, stops after two unconfirmed starts, not counting one that ends in a restart asked for by ByOS: `hibyguard` takes it back; calls the menu of `../recovery` when it is installed), `vmtest/` |
| `config/bootguard.fragment` | `CONFIG_BYOS_BOOTGUARD=y`, max fails 2, deadline 300 s, watchdog 60 s (profile `k4-cpufreq-nodtb`) |
| `recovery/` | `sadc_probe.sh` (read-only key-ladder probe), `bgwd.c` (userland watchdog helper of the fallback, not installed), `vmtest/recovery_vm.sh` (all boot-guard and stock-recovery VM scenarios), `vmtest/bootguard-testhang.fragment` (TEST ONLY hang before init), `vmtest/S99bgtest` (TEST ONLY); the userland half of the guard is `overlay_kernel/etc/init.d/S00bootguard` at the top of the repository; see `docs/research_bootloader.md` §4–§13 |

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

## Memory corruption (`patches/0008`-`0021`)

On the real player `k4` lost a page of zram once after hours of use (`zram: Decompression
failed! err=-1`), and with it the player process. zram keeps its compressed pages in ordinary
memory, so whoever writes past a buffer, or into one already given back, ends up as a page that no
longer decompresses; on the stock kernel the same write lands on something else and is seldom
noticed. That writer was not caught. These are the ones found by reading the code of the drivers,
of the vendor modules and of the 4.4.y fixes the SDK lacks:

| patch | what it stops |
|---|---|
| `0008`-`0013` | USB gadget (ADB, mass storage): OUT requests shorter than a packet, a freed `ffs_data`/`ffs_dev`/gadget still in use, an empty OUT request with the previous buffer's address |
| `0014`, `0015` | card and Wi-Fi (`soc_msc.ko`) and flash (`ingenic_sfc`): DMA still running after a request failed or timed out |
| `0016` | `mremap` freeing pages before the TLB flush (in 4.4.y, CVE-2018-18281) |
| `0017`-`0019` | PDMA: channels left armed by the kernel before, copies to any physical address asked for by `sa_hgl_dma.ko`, a freed cyclic descriptor |
| `0020` | ALSA: new parameters while the DMA of the old ones still runs |
| `0021` | Bluetooth line discipline: one packet freed twice |

They change no structure that a vendor module sees. In the VM the kernel with all of them runs
the pressure tests without a decompression error; **on the real player it has not run yet**.
The 13 oopses in the VM when `cywdhd.ko` loads are not theirs: there is no Wi-Fi chip there, and the
stock kernel shows the same ones.

## What the VM proves, and what it does not

Proven in the emulated X1600 (`-M x1600`, stock SPL from the user's mtd0,
user's `.upt`): the SPL loads and starts our image from `kernel`; stock DTB;
NAND, squashfs, stock init; the stock modules load exactly as on the stock
kernel (same list, sizes, dependencies, same error lines from unmodelled
hardware); the stock UI draws (pixel-identical screendumps); zram swap works;
cpufreq programs CPCCR as designed; the player survives the memory-pressure
runs listed in the research doc; the player's own auto power-off powers down
cleanly (after the `USB_DWC2_QUICK_START` fix).

Not proven by the VM: boot on real DDR/caches/NAND; audio
(the VM has no AIC/I2S/ES9219/HBC3000 model: no PCM ever played), Wi-Fi and
Bluetooth (`cywdhd` never talked to a chip), USB device/host, touch on the
R3 II, suspend/resume, charging/PMIC, real timing under cpufreq (QEMU runs
at one speed), long-run stability, the highatomic trigger (Wi-Fi + SD
writeback). The R3 II has no recovery key combination with the stock
bootloader: a kernel that does not boot there is a serious problem.

## Boot guard (published profile)

The stock SPL never falls back from a kernel that does not come up (`docs/research_bootloader.md`
§4). The published image therefore carries `patches/0006`:
- it arms the watchdog at `core_initcall`;
- it counts starts in `ota` block 2 as soon as the flash driver is up;
- after 2 starts in a row that never reported `/tmp/bootguard.healthy` within 300 s it writes
  `ota:kernel2`, exactly like the stock `bootmode.sh`, and resets into the stock recovery. That
  recovery reflashes the official `.upt` from the card.

The Patcher adds `overlay_kernel/etc/init.d/S00bootguard` only to firmware built with this
kernel. It reports healthy (`hiby_player` up 20 s) and offers the recovery key: PREV (R3 II) /
NEXT (R1) held 1.5 s while the logo is up. ByOS `hibyguard` takes the watchdog only after
`/proc/bootguard` says `released`.

VM evidence: in-kernel hang before init → `kernel2` on the 3rd start; userland never healthy →
`kernel2` on the 3rd start; healthy start → counter 0 and a clean hand-over; key → `kernel2`
(`docs/research_bootloader.md` §11).

It **cannot** help a kernel that never runs its own code (wrong image, crash in the
decompressor or early setup). The image checks in the Patcher cover the wrong image; only
the boot ROM's USB mode (§13 there, not built) covers the rest on the R3 II.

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
the exact `.config` + this script). The DTB of the other profiles is compiled
from the user's own stock image and is not ours to publish: publish only
`k4-cpufreq-nodtb`, which carries none (the Patcher adds the user's own). The
vendor `.ko` blobs stay untouched in the user's rootfs. See `docs/research_kernel44_zram.md`,
section Distribution.

Credits: Starnished66/compas-kernel (kit, fragments, patches; itself from
Jepl4r's hiby-custom-kernel) and MatthewBriggs/hiby-r1-linux-kernel-compiling
(method, required options, kit patches 0001/0002/0013).
