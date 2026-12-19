# K4: our own build of the stock 4.4.94 kernel, with swap + zram and cpufreq

Feasibility spike, 2026-12-18. Recipe: `os/kernel44/` (build.sh, config
fragments, patches, tools, vmtest). Every claim below is backed by a serial
log line or a screenshot from the emulated X1600 (`-M x1600`, a private
copy of the bench QEMU, sha256 `068140b9…7115`, real HiBy SPL from the
user's mtd0 debug copy, user's `.upt`), or by a static check of the built
images. **No real device was involved and nothing was flashed.**

## 1. Verdict

| question | verdict | evidence |
|---|---|---|
| Baseline: rebuild the stock kernel; unmodified stock rootfs boots, all modules load, UI appears | **GO** (R3 II 2025 and R1) | §3 |
| swap + zram (LZ4) without breaking the vendor modules | **GO**: 0 layout differences in 1493 structs / 5337 enumerators; zram swaps in the VM | §4, §5 |
| zram under memory pressure | **GO**: allocatable memory before the OOM killer goes from 20-26 MB to 44-46 MB; the player survived every run on the final kernel | §5 |
| second-OOM race (player killed right after the real culprit) | **found on the stock kernel too**; fixed by our `patches/0002`, proven once in the VM | §5.3 |
| highatomic OOM fix | **carried** (kit 0013 = MatthewBriggs 0005); the trigger cannot be reproduced in the VM | §7 |
| cpufreq | **GO, functional only**: 1104 / 552 / 368 MHz by CPCCR dividers, nothing else written; 276 MHz dropped by the AHB rule; no audio timing tested | §6 |
| R1 | **GO**: same kernel, R1 stock rootfs boots and survives the pressure test | §8 |
| flashing a real R3 II now | **NO-GO** until the steps of §10 are done (first boot on an R1, fallback slot) | §10 |

Final image: profile `k4-cpufreq` (kit patches + `patches/0001` + `0002` +
fragments), xImage 3 776 576 B, sha256 `6a39c57f…3ce5` (VM name
`…-k4-cpufreq-v3`).

## 2. How the stock kernel was reconstructed

There is no `/proc/config.gz`. Both public kits (MatthewBriggs,
Starnished66 "compas" kit) infer the configuration, and so does K4:

1. **Base**: the SDK's `x1600_halley6_module_base_linux_sfc_nand_defconfig`
   (`CONFIG_XIMAGE_LDADDR=0x80F00000`, `FORCE_MAX_ZONEORDER=15`, `PREEMPT`,
   `HZ=100`).
2. **DTB**: not in the SDK; taken out of the user's own stock xImage (magic
   `0xd00dfeed` in the gunzipped payload), decompiled with the tree's dtc,
   string lists split back, compiled back. `build.sh` verifies that the DTB
   in our image is **byte-identical** to the stock one (sha256
   `8e99b1a2…3b33751`, 15833 B; R1 and R3 II 2025 have the same DTB). The SDK
   reference DTS hangs these boards (MatthewBriggs `02-extracting-your-dtb.md`).
3. **Vendor ABI**: `.scmversion` = `+` (vermagic `4.4.94+ preempt
   mod_unload MIPS32_R2 32BIT`, no modversions), SLAB, and the kit patches
   that recreate what the vendor kernel has and the SDK lacks (0001
   REGMAP_IRQ prompt, 0002 DMA_PRIVATE for the display, 0003 the 201-entry
   `power_supply` enum, 0005/0006/0008/0018 USB gadget class and `uac_sa`,
   0007 LED trigger, 0009/0012/0017 Ingenic DMA, 0011 gpiolib, 0015 ALSA
   rate bits...).
4. **Parity against the stock symbol table** (recovered with
   `vmlinux-to-elf`: 44589 symbols, 23380 functions). The compas fragments
   left six stock features out, found by marker symbols and added to
   `config/stock-parity.fragment`: `KEYS` (also changes `struct cred`),
   `CIFS`+`SMB2`, `NTFS` rw, `FSCACHE`, `DNS_RESOLVER`, `CRYPTOLOOP`. After
   that all 100+ markers (namespaces, cgroups, security, audit, netfilter,
   wireless-ext, netpoll, BQL, RPS/XPS, PM sleep, debugfs, HIGHMEM, SLAB,
   debug locking, schedstats, perf, tracepoints, swap, compaction,
   migration, CMA, cpufreq, mac80211…) agree, and 23007 of the 23380 stock
   function names exist in ours (the other 373 are GCC 5 vs 7 static-clone
   names such as `.isra`/`.constprop`).
5. **Parity against stock behaviour** (found only by running both kernels,
   §3.2): `CONFIG_USB_DWC2_QUICK_START` must be off.

R1 and R3 II 2025 stock kernels are **the same build**: same size, same
DTB, 69 bytes differ (build number/date). One config serves both.

Toolchain: the SDK's `mips-gcc720-glibc229` (GCC 7.2.0). Stock was built
with Ingenic GCC 5.2.0 (`r3.2.1-gcc520`). The 4.4 vermagic does not contain
the compiler version and struct layout is fixed by the o32 ABI; both kits
run GCC 7.2 kernels with the vendor blobs on hardware.

## 3. Baseline in the VM (question 1)

### 3.1 Boot, modules, UI

Build `baseline`: xImage 3 731 520 B (stock: 3 731 520 B), uImage
`Linux-4.4.94+`, load = entry = `0x80F00000`, compression none (Ingenic
self-decompressing zImage), header and data CRC ok, DTB identical. Static
check: 31 stock R3 II modules, vermagic identical, 430 kernel symbols
imported, **0 missing** (R1: 28 modules, 431 symbols, 0 missing).

Rootfs used: the stock squashfs from the user's `.upt` with only the
bench's usual `cywdhd.sh` skip (no radio in the VM) plus the K4 probe
`S99k4probe` and a static `k4memhog`.

| | stock kernel | our baseline | our final (`k4-cpufreq`) |
|---|---|---|---|
| `Linux version` | `4.4.94+ (zcz@androidserver3) (gcc 5.2.0 …) #26 PREEMPT Mon Mar 2 2026` | `4.4.94+ (byos@k4) (gcc 7.2.0 …) #1 PREEMPT` | same |
| `/proc/modules` | 30 | 30, **same names, sizes, users** (diff empty) | 30, identical |
| `Memory:` | 55664K/65536K, 5616K code | 55720K, 5582K code | 55592K, 5661K code |
| MemTotal | 56936 kB | 56960 kB | 56860 kB |
| kernel `_text.._end` | 9126 KiB | 9070 KiB | 9199 KiB |
| dmesg errors | jitterentropy, USB transceiver, `id code error`×3, `hbc3000_program_ram failed`, GTP firmware (emulator: no FPGA, no touch firmware) | **same lines, same order** | same |
| screen | Language wizard | **pixel-identical** (md5 `cdce858d…`) | pixel-identical |

`runs/base-info/ui1.png` (viewed): the stock first-run "Language" list
(简体中文, 繁體中文, English, 日本語, 한국어) drawn by the stock `hiby_player`
on `/dev/fb0` (`jzfb`). R1: 480x800 version, md5 `58895386…`, identical on
both kernels.

With the stock `cywdhd.sh` left in (`runs/stock-cywd`, `runs/v2-cywd`),
the Wi-Fi blob cannot work in the VM (no BCM43430 on SDIO): on **both**
kernels its init produces the same sequence, a duplicate-sysfs warning,
`kobject_add_internal` warning, then 13 oopses at the same bad address
(`Unable to handle kernel paging request at virtual address c040ca18` in
the insmod retries) and `insmod: can't insert 'cywdhd.ko': File exists`;
the other 30 modules and the UI are unaffected. Identical behaviour,
but it proves nothing about Wi-Fi on our kernel.

### 3.2 A difference found by running: power-off

Left idle, the stock player powers the device off by itself (`System
suspend` at ~51 s, `lg_power_off` at ~319 s). On the stock kernel this ends
in `[334.94] reboot: Power down` (`runs/stock-soak`). On our first build it
ended in an oops and `Kernel panic - not syncing: Attempted to kill init!`:

```
[335.020077] CPU 0 Unable to handle kernel paging request at virtual address 00000004, epc == 80345164
[335.062407] epc   : 80345164 dwc2_disable_global_interrupts+0x0/0x38
[335.066433] ra    : 803473c8 dwc2_driver_shutdown+0x18/0x2c
```

Cause: the SDK defconfig sets `CONFIG_USB_DWC2_QUICK_START=y`, which probes
the OTG controller in a kthread and returns 0 at once. In the VM the OTG
core is not modelled (`Bad value for GSNPSID: 0x00000000` on both kernels),
the thread fails, the driver stays bound with no drvdata, and
`dwc2_driver_shutdown()` (identical machine code in stock and ours)
dereferences NULL. The stock image has no `dwc2_init_thread` string: it
was built without QUICK_START, so its probe fails cleanly and the driver is
not bound. Fixed in `stock-parity.fragment`. On real hardware the OTG core
exists and probe succeeds, so this would only have bitten if the USB init
ever failed, but it is a parity difference the symbol table could not show.
After the fix (final image, `runs/v3-soak`, zram on, cpufreq on): the same
idle power-off ends in `[333.900507] reboot: Power down`, no oops.
Same on the R1 (`runs/r1-v3-soak`, 27 modules, zram on):
`[331.543647] reboot: Power down`.

## 4. ABI analysis for SWAP / ZRAM / ZSMALLOC / LZ4 / CPU_FREQ (question 2)

### 4.1 What the options change in `.config`

`baseline` -> `k4`: exactly `+SWAP +ZSMALLOC +ZRAM +ZRAM_LZ4_COMPRESS
+LZ4_COMPRESS +LZ4_DECOMPRESS` (`MIGRATION`, `COMPACTION`, `MEMCG_SWAP`,
`FRONTSWAP`, `ZSWAP` stay off). `k4` -> `k4-cpufreq`:
`+CPU_SUPPORTS_CPUFREQ +CPU_FREQ +CPU_FREQ_STAT
+CPU_FREQ_GOV_{COMMON,PERFORMANCE,POWERSAVE,USERSPACE,ONDEMAND,CONSERVATIVE}
+CPU_FREQ_DEFAULT_GOV_PERFORMANCE +X1600_CPUFREQ`. 4.4's zram has its own
`zcomp_lzo`/`zcomp_lz4` backends (no crypto API); `comp_algorithm` shows
`lzo [lz4]` after the switch.

### 4.2 Every config-dependent spot in `include/` (4.4.94 SDK tree)

| `#if` in a header | what it guards | struct/enum layout? | in K4? |
|---|---|---|---|
| `page-flags.h:259 CONFIG_SWAP` | `PageSwapCache()` inline: real test vs constant 0. `PG_swapcache` aliases `PG_owner_priv_1`, the enum does not move | **no** (inline semantics only, see 4.4) | yes |
| `swap.h:382 CONFIG_SWAP` | prototypes vs static inline stubs | no | yes |
| `swap.h:55`, `swapops.h:103/230 CONFIG_MIGRATION` | migration swap types | no (off) | no |
| `swap.h:229`, `frontswap.h CONFIG_FRONTSWAP` | `swap_info_struct->frontswap_map` | would be | no |
| `memcontrol.h`, `swap.h:371 CONFIG_MEMCG_SWAP` | memcg fields | would be | no |
| `mm_types.h:499/535 NUMA_BALANCING‖COMPACTION` | `mm_struct.tlb_flush_pending` | **yes** | no |
| `mmzone.h:505-523 COMPACTION‖CMA` | `struct zone` compaction fields | **yes** | no |
| `vm_event_item.h:48/51 MIGRATION, COMPACTION` | inserts `PGMIGRATE_*`, `COMPACT*` before `UNEVICTABLE_*` | **yes** (enum shift; `count_vm_event()` is inline) | no |
| `pageblock-flags.h:89`, `fs.h:2877` | helpers / NULL vs function | no | no |
| `cpufreq.h:129…575 CONFIG_CPU_FREQ` | prototypes vs stubs | no | yes |
| `zsmalloc.h`, `zpool.h`, `lz4.h` | used only by zram | no | yes |

No other header in `include/` or `arch/mips/include/` tests `CONFIG_SWAP`,
`CONFIG_ZRAM`, `CONFIG_ZSMALLOC` or `CONFIG_CPU_FREQ` (also checked
`IS_ENABLED()`). `CONFIG_SWAP` adds no field to `task_struct`, `mm_struct`
(`MM_SWAPENTS` is always counted), `vm_area_struct`, `page`, `zone`,
`address_space`, `super_block`, `inode`.

### 4.3 Proof by compiled layout

`tools/abiprobe/abi_probe.c` includes the headers the vendor modules use
(mm, sched, cred, fs, slab, device model, platform/I2C/SPI, fb, MMC/SDIO,
input, power_supply, regulator, regmap, clk, dmaengine, LEDs/backlight,
switch, PWM, rfkill, netdevice/skbuff/wireless/cfg80211/sock, USB gadget,
cpufreq, PM, procfs/debugfs/sysfs, firmware, ALSA core/PCM/ASoC/DAPM). It is
compiled with full DWARF against each configured tree; `tools/abi_diff.py`
compares the size and every flattened member offset of every named
struct/union and the value of every enumerator.

| comparison | structs/unions | enumerators | differences |
|---|---|---|---|
| baseline vs k4 (SWAP, ZSMALLOC, ZRAM, LZ4, kit 0013) | 1493 | 5337 | **0** (the dumps are byte-identical) |
| baseline vs k4-cpufreq (v1) | 1493 | 5337 | **0** |
| baseline vs final (k4-cpufreq + 0002 + QUICK_START off) | 1493 | 5337 | **0** |
| control: k4 vs k4 + `COMPACTION=y` | 1493 | 5337/5345 | **19**: `mm_struct` 376->380 B, `zone` 816->844 B, `pglist_data` 1712->1768 B, `NR_VM_EVENT_ITEMS` 39->47, every `UNEVICTABLE_*` +8 |

The control shows the method catches exactly the breakage the header audit
predicts. Sizes (identical in all trees): `page` 32, `task_struct` 1304,
`mm_struct` 376, `vm_area_struct` 88, `zone` 816, `address_space` 68,
`super_block` 744, `inode` 280, `cred` 120, `net_device` 1104, `sk_buff`
168, `device` 344, `snd_soc_codec` 240, `fb_info` 592, `mmc_host` 704,
`power_supply` 496.

### 4.4 What the stock modules touch (`nm -u`, 31 R3 II + 28 R1 `.ko`)

474 distinct imports. Memory management: SLAB `kmalloc`/`kmem_cache_alloc`/
`kmalloc_caches`, `vmalloc`/`vfree`, `get_zeroed_page`/`free_pages`,
`dma_alloc_from_coherent`/`dma_release_from_coherent`/`dma_cache_sync`,
`remap_pfn_range` (rmem_manager, sa_hgl_dma, soc_aic, soc_fb: `VM_PFNMAP`,
never on the LRU, never swapped), `mem_map` (cywdhd, soc_msc:
`virt_to_page`, `sizeof(struct page)` unchanged). **No module imports
`get_user_pages`, page-cache, LRU, swap or cpufreq symbols**, so code
compiled with `PageSwapCache()==0` never meets a swap-cache page, and the
buffers the blobs give to hardware (kmalloc, DMA-coherent, `rmem=`) are
never swapped.

| option | ABI-safe? | why |
|---|---|---|
| `SWAP` | **yes** | no struct/enum change; stock `sys_swapon` is `sys_ni_syscall`, ours is real; no module uses swap-aware inlines |
| `ZSMALLOC`, `ZRAM`, `ZRAM_LZ4_COMPRESS`, `LZ4_*` | **yes** | self-contained driver + allocator + lib |
| kit 0013, `patches/0002` | **yes** | `mm/page_alloc.c`, `mm/oom_kill.c` only |
| `CPU_FREQ` + governors + `X1600_CPUFREQ` | **yes** | prototypes/stubs only; 0 layout differences; no module imports cpufreq |
| `USB_DWC2_QUICK_START` off | **yes** (restores stock) | `drivers/usb/dwc2_new/platform.c` only |
| `COMPACTION` (asked about) | **NO** | changes `mm_struct`, `zone`, `pglist_data`, `vm_event_item`; stock has no `compact_zone`/`migrate_pages` |
| `MIGRATION`, `CMA`, `MEMCG(_SWAP)`, `FRONTSWAP` | no / not needed | layout changes, not needed by zram |

## 5. zram and memory pressure in the VM

### 5.1 zram works

```
[    0.458750] zram: Added device: zram0
[    0.461533] zram: Added device: zram1
K4|zramsetup| [lzo] lz4
K4|zramsetup| lzo [lz4]
[   42.913686] zram0: detected capacity change from 0 to 33554432
[   42.981412] Adding 32764k swap on /dev/zram0.  Priority:-1 extents:1 across:32764k SS
K4|zramsetup| swapon_rc=0
K4|zramsetup| /dev/zram0                              partition	32764	0	-1
```

(stock busybox `mkswap`/`swapon`; on the stock kernel `/proc/swaps` does
not exist and `/sys/block/zram0` is absent.)

### 5.2 Pressure matrix

Load: `k4memhog 64 2 400 20` started ~25 s after `hiby_player` (first-run
wizard on screen): allocates and touches 2 MB every 0.4 s up to 64 MB
(pages ~3:1 compressible), holds 20 s. Before it: MemTotal ~56.9 MB,
MemAvailable ~24.2 MB, player idle. "zram" runs: 32 MiB zram0, LZ4,
swappiness 100, `SwapTotal: 32764 kB` in `/proc/meminfo` and the line above
in `/proc/swaps`. Columns from `vmtest/summarize.py` and the kernel's OOM
reports; "alive" = same pid at +15 s and +40 s with CPU ticks still rising.

| run | kernel | swap | memhog peak | OOM kills (guest time) | free when 2nd OOM decided | player |
|---|---|---|---|---|---|---|
| `stock-pressure` | stock | none | 22 MB | 97.13 memhog | – | **alive** |
| `stock-p64b` | stock | none | 20 MB | 85.95 memhog, **86.17 hiby_player** | 24 352 kB | **killed**, then the stock system rebooted itself (`reboot: Restarting system` at 148.6 s) |
| `k4n-p64` | k4 (no 0002) | none | 22 MB | 48.31 memhog | – | alive |
| `v2n-p64` | final | none | 22 MB | 129.65 memhog | – | alive (ticks 3095->3222) |
| `k4-zram-pressure` | k4 (no 0002) | zram 32M | 46 MB | 184.47 memhog, **185.07 hiby_player** | 24 624 kB | **killed** |
| `k4z-p64` | k4 (no 0002) | zram 32M | 44 MB | 142.65 memhog | – | alive |
| `v2z-p64a` | final | zram 32M | 44 MB | 150.71 memhog | – | alive (ticks 2917->3074) |
| `v2z-p64b` | final | zram 32M | 46 MB | 244.03 memhog; **244.07 `oom: memory came back before killing system_main_thr (1061): not killing`** | – | **alive** (ticks 4912->5042) |
| `r1-stock-p64` (R1) | stock | none | 26 MB | 46.63 memhog | – | alive (ticks 1488->1596) |
| `r1-v2z-p64` (R1) | final | zram 32M | 48 MB | 125.11 memhog; **166.94 `oom: memory came back before killing system_main_thr (1038): not killing`** | – | **alive** (ticks 5754->5864) |

zram numbers (`/sys/block/zram0/mm_stat`, sampled every 2 s): up to
25.9 MB of anonymous pages stored in 7.7 MB (3.34:1, `v2z-p64a`; R1 24.4 MB
in 7.3 MB); `mem_used_max` 9.8-10.0 MB in every zram run; at the OOM, `Free swap = 0kB`
of `Total swap = 32764kB` (the 64 MB load exhausts RAM + swap by design).
After memhog is killed: `/proc/swaps` shows ~2 MB still used (the player's
and daemons' cold pages), MemFree back to 21-23 MB.

Reading: without swap the hog dies at 20-22 MB (R1 26 MB); with 32 MiB zram
it reaches 44-46 MB, i.e. the system absorbs about 22 MB more anonymous
memory before the OOM killer runs. In every run the OOM killer chose the
hog first (largest rss+swapents). The player itself was killed twice, on
the stock kernel and on ours, always by a *second* OOM decided while the
hog was still exiting (§5.3), never as the first choice. On the stock
userland a dead player makes the system reboot (`stock-p64b`).

### 5.3 The second-OOM race and `patches/0002`

In `stock-p64b` and `k4-zram-pressure` the kernel's own report for the
second OOM shows ~24 MB free, all in ordinary (`U`) blocks, no `(H)`
blocks: it is **not** the highatomic problem. Mechanism (4.4
`mm/page_alloc.c` + `mm/oom_kill.c`): another task's allocation fails while
the first victim is still exiting; its last-chance allocation in
`__alloc_pages_may_oom()` runs before the victim's memory is freed; by the
time `select_bad_process()` scans, the victim has passed `exit_mm()` and
cleared `TIF_MEMDIE`, so nothing stops the scan and the next-best task is
killed although the memory is back. Zram makes the window wider (the
victim's exit also frees its swap slots) but the stock kernel without swap
shows the same thing. Upstream reworked this area from 4.6 (OOM reaper,
OOM detection rework); there is no small 4.4-stable fix.

`patches/0002-oom-recheck-watermark-before-kill.patch` (+30 lines, only
`mm/oom_kill.c`): after a victim is selected, if any zone of the
allocation's zonelist is above its high watermark for the requested order,
do not kill, return "progress" so the allocator retries. It fired once in
the VM, exactly in the race:

```
[  244.024757] link_broadcast_ invoked oom-killer: gfp_mask=0x24201ca, order=0, oom_score_adj=0
[  244.025835] Killed process 1287 (k4memhog) total-vm:47460kB, anon-rss:21500kB, file-rss:0kB
[  244.066385] oom: memory came back before killing system_main_thr (1061): not killing
```

and on the R1 (`r1-v2z-p64`, the second OOM caller had waited behind the
first one while the hog's 25 MB and its swap slots were freed):
`[166.943533] oom: memory came back before killing system_main_thr (1038): not killing`.

Before/after: 2 of 5 runs without 0002 lost the player (`stock-p64b` on
the stock kernel, `k4-zram-pressure` on ours); 0 of 4 runs with 0002
(`v2n-p64`, `v2z-p64a`, `v2z-p64b`, `r1-v2z-p64`), and in 2 of them the
log shows the kill the patch avoided. The sample is small; the mechanism
is direct.

### 5.4 Recommendation

zram0 disksize 24-32 MiB, LZ4, `mem_limit` 12 MiB, swappiness 100 (the
compas V1 kernel ships 24 MiB LZ4 + swappiness 100). Measured: zram never
used more than 10 MB of RAM even with 32 MiB full; ratio 2.3-3.3:1 on this
synthetic data (real player heap will differ). Keep `patches/0002`. Not
measured: the effect of swap on audio under load (no audio model), and on
the NAND (zram does not touch it).

## 6. CPU frequency (question 3)

* Stock: `CONFIG_CPU_FREQ` off; `ls /sys/devices/system/cpu/cpu0` =
  `of_node power subsystem topology uevent`. The stock DTB has
  `cpufreq-dt { compatible = "ingenic,x1600-cpufreq"; operating-points =
  <1200000 900000 750000 900000 600000 900000 500000 900000 400000 900000
  375000 900000 300000 900000 200000 900000>; }`, which nothing binds.
* SDK: `module_drivers/drivers/cpufreq/ingenic-cpufreq.c` is for
  X2000/M300/X2500 (`depends on SOC_X2000`); it takes its table from those
  OPPs and **switches the CPU to MPLL** for any OPP that divides MPLL (with
  APLL 1104 / MPLL 1400 only 200 MHz = MPLL/7 matches) and drives a
  `cpu-core` regulator. On XBurst1 the cpufreq menu is not even reachable.
  Not usable.
* Our driver (`patches/0001`, ~200 lines): binds the existing stock DT
  node; refuses to probe unless the CPU/L2C mux selects `sclka`=APLL;
  candidates APLL/1..4, never above the boot CPU (1104 MHz) or boot L2C
  (552 MHz) clock; uses the SDK clocks `div_cpu_l2c_x2` (L2C = CPU/2) for
  1104 MHz and `div_cpu_l2c_x1` (L2C = CPU) below, so L2C stays at 552 MHz
  down to CPU 552 MHz; the SDK clock code writes CDIV and L2CDIV, then pulses
  CE_CPU (bit 22) and waits for CPCSR, so the pair changes at once. A step is
  kept only if CPU and L2C stay >= max(AHB0, AHB2), read from the clock tree
  at probe. Never calls `clk_set_parent`, never writes a PLL (no
  `CLK_SET_RATE_PARENT` on those clocks), never touches a regulator.
  `cpu_data[0].udelay_val` (what MIPS `udelay()` uses) is updated on
  PRECHANGE when going up and on POSTCHANGE when going down, so a delay is
  never shorter than asked. Default governor `performance` = stock.
* Bus clocks, from the logged `CPCCR = 0x9A094410`: SEL_SRC (31:30) = 2 ->
  sclka = APLL 1104 MHz; SEL_CPLL (29:28) = 1 -> CPU/L2C from sclka; SEL_H0PLL
  (27:26) = 2 and SEL_H2PLL (25:24) = 2 -> AHB0/AHB2 from MPLL 1400 MHz;
  PDIV = 9 -> APB 140 MHz; H2DIV = 4 -> AHB2 280 MHz; H0DIV = 4 -> AHB0
  280 MHz; L2CDIV = 1 -> L2C 552 MHz; CDIV = 0 -> CPU 1104 MHz. With the
  AHB rule this leaves **1104 (L2C 552), 552 (L2C 552), 368 (L2C 368)**;
  276 MHz is dropped (L2C 276 < AHB 280). The driver says so at boot:

```
[0.473097] x1600-cpufreq cpufreq-dt: step CPU 1104000 kHz, L2C 552000 kHz (x2)
[0.476551] x1600-cpufreq cpufreq-dt: step CPU 552000 kHz, L2C 552000 kHz (x1)
[0.482063] x1600-cpufreq cpufreq-dt: step CPU 368000 kHz, L2C 368000 kHz (x1)
[0.487595] x1600-cpufreq cpufreq-dt: dropped CPU 276000 kHz: L2C 276000 kHz < AHB 280000 kHz
[0.495013] x1600-cpufreq cpufreq-dt: APLL 1104000 kHz, boot CPU 1104000 kHz L2C 552000 kHz, AHB0 280000 AHB2 280000 kHz, 3 steps
K4|cpufreq_cycle| set=1104000 cpccr=0x9A094410 cur=1104000 hw=1104000
K4|cpufreq_cycle| set=552000 cpccr=0x9A094411 cur=552000 hw=552000
K4|cpufreq_cycle| set=368000 cpccr=0x9A094422 cur=368000 hw=368000
K4|cpufreq_cycle| set=1104000 cpccr=0x9A094410 cur=1104000 hw=1104000
```

  Only the low byte of CPCCR moves (CDIV/L2CDIV 0/1 -> 1/1 -> 2/2); the bus
  fields `0x9A0944xx` never change. Same on the R1.
* Audio and timer clocks do not depend on CDIV (register dumps with the
  stock busybox `devmem`, identical before, at 368 MHz and after):
  `CPAPCR 0x02E049CD`, `CPMPCR 0x0AF0C9CD` (PLLs untouched), `I2S0CDR
  0x68000C35` and `I2S1CDR 0x68000C35` (bit 30 = 1: the AIC/I2S fractional
  dividers take **EPLL**; their only other choice is sclka = APLL, never
  CDIV), `LPCDR 0x44000020`, `MSC1CDR 0x4000001D`, `SFCCDR 0x40000003`
  (MPLL), `OSTCCR 0x0000000A`; the OST clocksource/clockevent run from the
  24 MHz crystal /16 (`sched_clock: 64 bits at 1500kHz`), so timekeeping
  and hrtimers are independent of the CPU clock. The DDR divider is a
  separate register on MPLL. (In the VM the I2S values are those left by
  the probe; on the device `soc_aic` sets them per sample rate, still from
  EPLL/APLL, never from CDIV.)
* Not verified (VM has no timing and no AIC/I2S/codec model): that the
  vendor audio path keeps up at 552/368 MHz (DMA refill is driven by an
  hrtimer in `soc_aic`, but decoding/DSP load in `hiby_player` is CPU-bound:
  high-rate DSD/FLAC at 368 MHz may not keep up); the CGU rule that L2C must
  not exceed some fraction of CPU in x1 mode (the SDK X2000 driver uses x1
  below 750 MHz, we use it at 552 and 368 MHz with L2C = CPU); power saved.
  Recommendation: keep `performance`; offer 552 MHz only for screen-off
  idle after a hardware test with audio; 368 MHz only after measuring.

## 7. The highatomic OOM (question 4)

MatthewBriggs `06-known-issues.md` (root-caused on an R1 with pstore): with
`FORCE_MAX_ZONEORDER=15` a pageblock is 16384 pages = 64 MiB, more than the
single ~56 MiB Normal zone (`Page block order: 14`, `Number of blocks type
Unmovable 1` in every VM probe, stock and ours). One
`reserve_highatomic_pageblock()` turns the whole zone into
`MIGRATE_HIGHATOMIC`; the cap `managed/100 + pageblock_nr_pages` (~66 MiB)
can never be reached; the watermark check subtracts `nr_reserved_highatomic`
from free pages, so every ordinary allocation fails and the OOM killer
fires with 26-39 MiB free, all `(H)`. In the SDK tree
`unreserve_highatomic_pageblock()` also skips a zone whose reserve is
<= one pageblock (`mm/page_alloc.c:1737`), so it can never give it back.
Note that per that document the stock kernel survived the same Wi-Fi + SD
writeback load that killed their rebuilt kernel; the order>0 atomic
allocation that triggers it was never identified.

* **Our kernel has the fix**: kit patch 0013 = MatthewBriggs `patches/0005`
  (same hunk): `if (pageblock_nr_pages * 4 > zone->managed_pages) return;`
  at the top of `reserve_highatomic_pageblock()`; verified by its author on
  R1 hardware. In profiles `k4` and `k4-cpufreq`, not in `baseline`.
* Upstream: Minchan Kim's "mm: try to exhaust highatomic reserve before the
  OOM" (04c8716f7b00, 2016, not in 4.4.y as far as we found) releases even
  the last pageblock before OOM; a 2023-24 follow-up ("mm: page_alloc:
  unreserve highatomic page blocks before oom") calls that fix incomplete.
  Backporting is more code and still lets the reserve form; the guard
  prevents it. Lowering `FORCE_MAX_ZONEORDER` was not done (it shrinks the
  largest contiguous allocation the DMA-hungry blobs rely on).
* VM: the trigger (radio atomic allocations under SD writeback) cannot be
  reproduced. Every OOM report in §5 shows `U` blocks only, no `(H)`, on
  both kernels, so none of our OOMs were highatomic ones; no before/after
  run is possible for this patch in the VM.

## 8. R1 (question 5)

Same kernel: `r1-k4-cpufreq` has the same `.config` and `System.map` as
`r3ii_2025-k4-cpufreq` (vmlinux differs in 40 bytes of build paths), and
the R1 DTB is the R3 II DTB; the VM runs on R1 use the R3 II image. Static
check: 28 R1 modules, 431 imported symbols, 0 missing. VM with `r1.upt`:
stock and ours both load 27 modules (`cywdhd` skipped), `lsmod` identical,
MemTotal 56936 -> 56860 kB, zram swap on, cpufreq steps identical to the
R3 II's, 480x800 Language wizard pixel-identical (md5 `58895386…`).
Pressure pair: see the R1 rows in §5.2.

## 9. Image, size, format (question 5)

| image | bytes | of the 5 MiB `kernel` partition |
|---|---|---|
| stock | 3 731 520 | 71 % |
| baseline | 3 731 520 | 71 % |
| k4 | 3 760 192 | 72 % |
| k4-cpufreq (final) | 3 776 576 | 72 % |

U-Boot legacy uImage, `-A mips -O linux -T kernel -C none -a 0x80F00000 -e
0x80F00000 -n Linux-4.4.94+`; payload: Ingenic `zcompressed` zImage
(decompressor + gzip'd `vmlinux.bin` at file offset 0x4260, as in stock);
kernel linked at `0x80010000`. `make uImage` would load at `0x80010000` and
never boot (MatthewBriggs 03).

## 10. What the VM does and does not prove about boot safety

Proves: the real HiBy SPL loads our xImage from `kernel`, accepts header
and CRCs, the decompressor and kernel run, the stock DTB is used, NAND/SFC
finds the partitions, the stock squashfs mounts, the stock init runs, every
stock module that the emulator can exercise loads with the same result as
on the stock kernel, the stock player draws its UI, survives memory
pressure, and its own auto power-off powers down cleanly.

Does not prove: real DDR timing and caches; the real NAND (ECC, bad
blocks); PMIC/charger (stubs); audio (no AIC/I2S/ES9219/HBC3000/CS43131
model: no sample was ever played, `hbc3000_program_ram failed` on both
kernels); Wi-Fi/Bluetooth (`cywdhd` never met a chip); touch on the R3 II
(GT9xx "init panel failed" on both kernels in this QEMU) and on the R1 (our
taps did not change the screen on either kernel: the UI liveness evidence
is the player's pid and rising CPU ticks, not input); USB (OTG not
modelled); suspend/resume; real speed under cpufreq; long-run stability;
the highatomic trigger.

The R3 II has no recovery key combination with the stock bootloader (the
R1 has Vol+ + Power). Before any R3 II flash:

1. first hardware boot on an **R1** (recoverable), same image, with UART;
2. on the R3 II flash `kernel` only and keep the stock kernel in `kernel2`;
   find out first (SPL disassembly or a test on the R1) whether the SPL
   falls back to `kernel2` by itself after a failed boot or only when
   userspace writes `ota:kernel2` to the `ota` partition;
3. UART access (console `ttyS2`, 3 Mbaud) on the test unit;
4. soak on hardware: Wi-Fi download to SD (the highatomic case), every
   sample rate incl. DSD, USB DAC mode, suspend/resume, 24 h playback, with
   and without zram.

## 11. Distribution (question 6)

* Publishable by us: `os/kernel44/` (build script, config fragments, our
  two patches, tools, VM probe) and pointers + sha256 to the SDK tarball
  mirror and the compas kit commit. All GPL-2.0; compas and MatthewBriggs
  material is GPL-2.0 and credited.
* User-supplied, never in the repo: the stock `.upt`/xImage (source of the
  DTB), the stock rootfs and its vendor `.ko` blobs (they stay untouched in
  the user's rootfs and we never redistribute them), the SDK tarball (we
  point to the public mirror).
* A built xImage is a GPL-2.0 binary: whoever distributes it must ship or
  offer the complete corresponding source (SDK kernel tree, kit patches at
  the pinned commit, our patches, the exact `.config`, the script). The
  DTB inside is compiled from HiBy's DTB: a device description extracted
  from HiBy's firmware, not ours to publish, and not covered by the kernel's
  GPL obligations. The clean path is what the recipe does: build on the
  user's machine from the user's own image. Publishing binaries needs that
  point cleared first.
* Resolved by profile `k4-cpufreq-nodtb` (os/kernel44/README.md,
  "Publishable image"): the published image carries no device tree; the
  Patcher takes HiBy's from the user's own stock kernel and puts it in at
  patch time.

## 12. Every VM run

Logs in the private work directory `~/hiby/os-work/kernel44/runs/NAME/serial.log`
(not in the repo). "k4" = first zram build (no 0002, DWC2 quick start on);
"v1" = k4 + cpufreq v1 (276 MHz step, no AHB rule); "v2" = final patches,
DWC2 quick start on; "v3" = final image.

| run | model | kernel | mode | result |
|---|---|---|---|---|
| stock-info | R3 II | stock | info | 30 modules, MemTotal 56936, Language UI |
| base-info | R3 II | baseline | info | 30 modules identical, MemTotal 56960, UI pixel-identical |
| k4c-zram | R3 II | v1 | info + zram + cpufreq | 30 modules, zram swap on, 4 steps incl. 276 MHz (superseded) |
| r1-stock-info | R1 | stock | info | 27 modules, R1 UI |
| r1-k4c-zram | R1 | v1 | info + zram + cpufreq | 27 modules identical, zram on, UI pixel-identical |
| stock-pressure | R3 II | stock | 64 MB, no swap | hog 22 MB, memhog killed, player alive |
| stock-p64b | R3 II | stock | 64 MB, no swap | hog 20 MB, memhog then **player killed** (24 MB free), system rebooted itself |
| k4n-p64 | R3 II | k4 | 64 MB, no swap | hog 22 MB, memhog killed, player alive |
| v2n-p64 | R3 II | v2 | 64 MB, no swap | hog 22 MB, memhog killed, player alive |
| k4-zram-pressure | R3 II | k4 | 64 MB, zram 32M | hog 46 MB, memhog then **player killed** (24 MB free); run cut by the host crash after the OOM |
| k4-nozram-pressure, stock-p40 | R3 II | k4 / stock | – | cut by the host crash (stock-p40 also lost its probe: exec bit), no data |
| k4z-p64 | R3 II | k4 | 64 MB, zram 32M | hog 44 MB, memhog killed, player alive |
| v2z-p64a | R3 II | v2 | 64 MB, zram 32M | hog 44 MB, zram 25.9->7.7 MB, memhog killed, player alive |
| v2z-p64b | R3 II | v2 | 64 MB, zram 32M | hog 46 MB, memhog killed, 0002 spared the player, alive |
| r1-stock-p64 | R1 | stock | 64 MB, no swap | hog 26 MB, memhog killed, player alive |
| r1-v2z-p64 | R1 | v2 (R3 II image) | 64 MB, zram 32M | hog 48 MB, zram 24.4->7.3 MB, memhog killed, 0002 spared the player, alive |
| v2-zram | R3 II | v2 | info + zram + cpufreq | 3 steps (276 dropped), CPCCR + clock registers, zram on |
| v2-autopoweroff | R3 II | v2 | (probe not run: exec bit) | idle auto power-off -> oops in `dwc2_driver_shutdown`, panic |
| stock-soak | R3 II | stock | info, left idle | auto power-off -> `reboot: Power down` |
| v3-soak | R3 II | v3 | zram + cpufreq, left idle | auto power-off -> `reboot: Power down` (fix confirmed) |
| r1-v3-soak | R1 | v3 | zram + cpufreq, left idle | auto power-off -> `reboot: Power down` |
| stock-cywd / v2-cywd | R3 II | stock / v2 | info with `cywdhd.sh` | same cywdhd failure on both (no chip), rest unaffected |
| k4z-p64, v2z-*, r1-v2z-* touch taps | | | | taps had no visible effect on either kernel in this QEMU copy (touch not usable as evidence) |

## 13. Open risks

* GCC 7.2 vs stock GCC 5.2 (layouts identical by ABI; code generation and
  inline asm differ; mitigated by both kits running GCC 7.2 kernels with the
  blobs on hardware).
* `cywdhd.ko` is layout-sensitive in ways nobody has explained (MatthewBriggs
  `09-slim-build.md`). Our config keeps the stock features; it never talked
  to a radio here.
* The stock config is inferred, not recovered: the QUICK_START case shows a
  difference can hide from the symbol table. More may exist in behaviour
  the VM does not exercise.
* x1 mode (L2C = CPU) at 552/368 MHz is our reading of the SDK and of the
  CGU rule, not of a datasheet text (the SDK ships no programming manual).
* zram ratios and the OOM ordering were measured with a synthetic hog on an
  idle first-run UI, not with music playing.
