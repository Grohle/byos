# Custom kernel and clean-room custom OS: viability (2026-12-17)

Question: can the R3 II (2025) boot **our own kernel** for zram/swap, CPU-frequency
control and other unlocks, and can we ship a **clean-room custom ROM** that reuses
ByOS's UI/apps but replaces `hiby_player` and the stock 4.4 stack without
redistributing HiBy firmware?

Short answer: **yes, technically viable and already demonstrated by an external
GPL-2.0 project**, with two important caveats:

1. the public R3 II port is currently a **debug bring-up** (initramfs + USB serial
   shell + card tools/player), not a finished production OS; and
2. the **first kernel flash is the risky step** because the stock bootloader has no
   known recovery key combination and recovery is entered from software. The
   bootloader itself is not written; stock recovery stays in `kernel2`/`rootfs2`.

Tags: **[V]** verified from the files/device/upstream sources cited; **[I]**
inferred or needs testing on the unit.

---

## 1. Evidence: an own kernel already boots on this hardware [V external repo]

Public project: **`ajiekc905/hiby-kernel-7.4`** (GPL-2.0, one commit `ac3020a`),
"Linux 7.4 (letux) board support for the HiBy R1, HiBy R3 II 2025 and TempoTec V1
(Ingenic X1600/X1600E)".

- Base: Letux 7.4 (`goldelico/letux-kernel`, branch `letux-7.4-rc4`, commit
  `7f16665883fc3bbab4dfe69c3b285cac3e40ccf2`) plus GPL-2.0 drivers from the Ingenic
  6.6.18 SDK (`llixuma/ingenic-linux-kernel6.6-x2000-v1.0-20250221`, commit
  `a98c2e1f22e4263ddd4153a4eca4db4dcfd2777b`).
- It is an **overlay**, not a kernel tree: `build.sh` clones both upstreams, copies
  the R3 II DTS (`tree/arch/mips/boot/dts/ingenic/hiby-r3ii.dts`), drivers, patches
  and initramfs, and builds `vmlinux` + `xImage`.
- Status table in its README:
  - R1: flashed, daily use;
  - **R3 II 2025 (`BOARD=r3ii`)**: **flashed, boots from flash**; 3.5 mm and 4.4 mm
    audio, buttons, touch and card player working (debug init);
  - V1: running.
- **Bootchain proven by that project:** `xImage` is built with the Ingenic XZ
  self-decompressor (`arch/mips/boot/zcompressed`, patch
  `0023-r1-ximage-target.patch`) as a U-Boot image at `0x81000000`, payload linked
  at `0x80010000`. `build.sh` checks `vmlinux _text == 0x80010000` and
  `xImage <= 5,242,880` bytes (5 MiB kernel partition). It **replaces the `kernel`
  partition image inside the owner's own stock `.upt`** and the root filesystem stays
  stock. The update never writes the bootloader or the recovery system.
- Our own U-Boot (`mtd0`) strings pass (see [research_bootloader.md](research_bootloader.md))
  show no `verify`/`sign`/`rsa`/`sha` commands, and the external project confirms a
  custom XZ `xImage` boots from `mtd1`; the bootloader accepts a custom kernel image
  without a signature check (full bootloader decompile still pending in the roadmap).
- Device facts from the connected unit (read-only): `Linux 4.4.94+ #26 PREEMPT`,
  `/proc/config.gz` absent, `/lib/modules` absent, **`/proc/swaps` absent**,
  `sys_swapon`/`sys_swapoff` are weak stubs in `/proc/kallsyms` → **stock kernel has
  `CONFIG_SWAP=n`**; no `zram`/`zsmalloc` symbols; `/sys/devices/system/cpu/cpu0`
  has no `cpufreq` directory, although the stock DTB has a `cpufreq-dt` node.

---

## 2. What the new kernel already brings (or can enable)

### 2.1 Current `r3ii_defconfig` in the external project [V repo config]

| Area | State in `r3ii_defconfig` |
|---|---|
| Kernel | Letux 7.4, MIPS32r2, `CONFIG_PREEMPT=y`, `CONFIG_NO_HZ_IDLE=y`, `CONFIG_HZ_100=y`, `CONFIG_CC_OPTIMIZE_FOR_SIZE=y` |
| Modules | `# CONFIG_MODULES is not set` — monolithic kernel, no vendor `.ko` ABI |
| Memory | `CONFIG_KEXEC=y`, `# CONFIG_CRASH_DUMP is not set` (keeps link at `0x80010000`); DTS memory `0x0..0x03f00000` (63 MiB, top 1 MiB reserved for the boot-log ring) |
| **Swap/zram** | **not enabled** (`CONFIG_SWAP`, `CONFIG_ZRAM`, `CONFIG_ZSWAP` absent); Letux 7.4 does provide `CONFIG_SWAP`, `CONFIG_ZRAM` + `ZRAM_BACKEND_LZ4/LZO/ZSTD` + `ZSMALLOC`, `CONFIG_ZSWAP` in Kconfig [V upstream] |
| **CPU frequency** | **not active**: x1600.dtsi has `cpufreq-dt` compatible `ingenic,x1600-cpufreq`, but no cpufreq driver exists in the Letux 7.4 tree (`drivers/cpufreq` has no Ingenic/X1600 driver) and `hiby-r3ii.dts` sets `&cpufreq { status = "disabled"; }` [V upstream + repo]; need port/write a small driver and OPP table |
| Suspend | `# CONFIG_SUSPEND is not set` (stock supports `freeze standby mem`; needed before daily use) [V repo] |
| Compaction | `# CONFIG_COMPACTION is not set` |
| Display | SDK `fb_stage` fbdev stack, **32 bpp, 2 frames** (`hiby-r3ii.dts` DPU comment), R3 II patches: same-frame pan no RDMA restart (`0040`) and RDMA 32-word burst/QoS for serial RGB (`0041`) |
| Audio | Own `hiby-r3ii` sound card (`tree/sound/soc/r1sdk/boards/hiby-r3ii.c`): 3.5 mm + 4.4 mm tested, rates 32k–192k (352.8/384k “drain at half speed” not offered yet), ES9219 init/volume/mute/gain registers. **HBC3000 FPGA bitstream is loaded from the stock `sa_sound_hbc3000.ko` on the device** (`request_firmware("hiby/sa_sound_hbc3000.ko")`); the driver parses `FS_data` from it. It is never shipped by the project. |
| Input | Mainline Goodix GT911 touch, `gpio-keys` (power/next), `adc-keys` (play/prev), rotary encoder, headset ADC driver; USB gadget ACM+ECM (debug) |
| Wireless | Mainline `brcmfmac` Wi-Fi (`CONFIG_BRCMFMAC=y`) + `CONFIG_BT_HCIUART`/BlueZ userland. `init-r3ii` / `radios.sh` load the **stock rootfs's** Broadcom firmware (`fw_bcm43438a1.bin`, NVRAM `nvram_ap6212a.txt`, `BCM4343A1_*.hcd`) and stock `brcm_patchram_plus`/BlueZ for bring-up [V repo scripts] |
| Storage | Ingenic SFC NAND driver + `CONFIG_MTD_BLOCK_BBT_RO` + `CONFIG_R1_SFC_READONLY` + `CONFIG_R1_SFC_OTA_WRITABLE`: from Linux only `userdata` and `ota` are writable, kernel/rootfs/recovery stay read-only [V repo patches] |
| Recovery | `kernel2`/`rootfs2` recovery untouched; `init-r3ii` can write `ota:kernel2` (stock `bootmode.sh Recovery` logic) and reboot into stock recovery, which flashes the stock `.upt` from the card root; no key combo is known with the stock bootloader [V repo README/init + stock scripts] |

### 2.2 What a custom kernel **unlocks or improves**

1. **zram / swap — the main missing memory feature [V kernel config + I expected gain]**
   - Stock 4.4 has `CONFIG_SWAP=n` and no zram/zsmalloc; nothing can be swapped. On
     56.9 MB total (`MemAvailable` often 3–8 MB while the player runs), the kernel
     evicts code/file pages and re-reads them from NAND, which is what causes the
     long-uptime slowdown/freeze described in the README.
   - Letux 7.4 supports `CONFIG_SWAP=y`, `CONFIG_ZRAM=y` (selects `ZSMALLOC`),
     backends LZ4/LZO/LZO-RLE/ZSTD/DEFLATE/842, and optional `CONFIG_ZSWAP=y`.
     With `# CONFIG_MODULES`, zram must be built-in (or enable modules).
   - Recommended first config: `CONFIG_SWAP=y`, `CONFIG_ZRAM=y`,
     `CONFIG_ZRAM_BACKEND_LZ4=y`, `CONFIG_ZRAM_DEF_COMP_LZ4=y` (lz4 is the
     usual speed/size middle ground; lzo-rle is alternative), `CONFIG_COMPACTION=y`,
     maybe `CONFIG_ZSMALLOC_STAT=y` for debug. Create `zram0` in init
     (`disksize` e.g. 32–64 MiB virtual, set `mem_limit` to cap physical use,
     `mkswap`/`swapon -p`), tune `vm.swappiness` / `page-cluster`; measure CPU cost
     and compression ratio on the single core. zram trades CPU for RAM: with 1.1 GHz
     single core and audio decode running, keep zram size moderate (e.g. 24–40 MiB
     virtual, cap physical pool) and lower swappiness for **performance**; larger
     for heavy apps. **zram alone does not remove animation jank**; it prevents
     thrash/OOM freezes and gives headroom.
   - `CONFIG_ZSWAP` is an alternative/addition (compressed page cache without a
     block device); with zram + no disk swap, zswap needs a swap device and is less
     useful; prefer zram as the swap device unless writeback to SD/UBIFS is desired.

2. **CPU frequency / underclock — possible, but not a UI speed lever [V hardware
   facts + I driver work]**
   - Stock kernel exposes no cpufreq; CPU is fixed at ~1104 MHz (APLL M=46/N=1,
     already +10 % over nominal), MPLL 1400 MHz fixed. `research_overclock_power.md`
     documents the CPM/CPCCR/PLL table (1000…400 MHz steps), fixed 1.10 V DCDC2, and
     why overclocking does not raise UI fps (panel/DDR/AHB bound).
   - The hardware can change CPU frequency by (a) switching the CPU clock divider in
     CPCCR (CPU = APLL/CDIV; e.g. CDIV=1 → 552 MHz, L2 = APLL/L2DIV) or (b)
     reprogramming APLL M/N from the PLL table and relocking; MPLL must not be
     touched (DDR, SD, LCD, UART, probably I2S hang off it).
   - A custom kernel would need to **port/write the `ingenic,x1600-cpufreq` driver**
     (DT node exists in x1600.dtsi, no driver in Letux 7.4) and an OPP table, or
     expose a minimal sysfs/debugfs control; the Letux `&cpufreq` node is currently
     disabled. Smartphone-style dynamic scaling is unlikely to help much: single-core
     with tickless idle spends most idle time in `wait`, and aggressive switching
     adds latency; a **powersave/underclock step** (552 MHz) for screen-off/Saver
     and a fixed 1104 MHz performance mode is the safer experiment. Do **not** raise
     DCDC2 voltage; **do not overclock** APLL without thermal/stability testing.
   - Raising `CONFIG_HZ` from 100 to 250/1000 (with `HIGH_RES_TIMERS=y` already)
     is a separate small jitter/latency knob for audio/UI; measure power/CPU cost.

3. **More usable RAM by construction [V DTS/kernel + I MemTotal measurement]**
   - Stock kernel + `hiby_player` + `sa_hgl_dma` lose ~18–20 MB (6 MiB coherent
     HGL DMA, 12–14 MB player RSS, 4.4 modules); stock `MemTotal` is 56,936 kB.
   - Letux R3 II DTS reserves 63 MiB (`0x03f00000`) + 1 MiB boot-log ring; a
     production build can drop/keep the ring (64 MiB memory map) and has no HiBy
     4.4 modules / `rmem_manager` / `sa_hgl_dma`. The SDK `fb_stage` uses 2 frames
     at 32 bpp (~1.2 MiB) vs 600 KiB stock 16 bpp 2 frames; custom driver could use
     16 bpp/3 frames as in [research_display_ownership.md](research_display_ownership.md).
   - Removing 4.4 `/dev/sa_hgl_dma`, `/dev/sa-config` and HiBy ALSA modules means
     userland talks to mainline ALSA/fbdev/evdev instead of vendor ioctls.

4. **Display / latency unlocks [V repo patches/config + I tuning]**
   - New DPU driver has stock-like serial-RGB QoS and 32-word RDMA burst fixes for
     R3 II, and the same-frame pan fix; fbdev double buffer is available.
   - Custom panel driver can implement the **in-spec 50 Hz** ST77903 timings from
     [research_60fps.md](research_60fps.md) §4.2 (and/or 3 buffers) with one
     compositor; no `sa_hgl_dma` synchronous copies, no HiBy `hgl_fb` double
     presenter. `fb_stage` is fbdev, not DRM; own compositor is still needed.

5. **Other factory-closed / improved pieces [V/I]**
   - **Suspend/standby**: NOT enabled in current `r3ii_defconfig`; enabling
     `CONFIG_SUSPEND` and validating X1600 suspend/resume is required for battery
     life (stock `/sys/power/state` has `freeze standby mem`).
   - **Watchdog**: `hiby-r3ii.dts` disables `&watchdog`; a custom production kernel
     can enable the hardware watchdog with a supervisor that arms/refreshes it, so
     a hard hang auto-recovers. `CONFIG_PANIC_ON_OOPS=y` is on.
   - **USB host / external DAC**: DTS does not offer USB host because the R3 II
     VBUS-out pin is not confirmed (`&otg dr_mode = "otg"`, role switch default
     peripheral; `CONFIG_SND_USB_AUDIO=y` exists). If the VBUS GPIO/role wiring is
     verified, custom kernel could unlock **USB audio-out to external USB DACs**
     (stock firmware only supports USB DAC input / mass storage / ADB). Needs
     hardware probing.
   - **DAC controls**: new sound card writes ES9219 init and volume/mute/gain
     tables; it does not yet expose all stock hidden controls (digital filter 0–6,
     THD compensation, MQA, DRE/NOS, output-port switch via ALSA controls). These
     can be added in the kernel driver or user-space I²C on bus 3 (0x48/0x49) —
     unlocked rather than hidden; remember analog gain is still digital attenuation.
   - **USB gadget**: mainline configfs supports ACM/ECM/mass storage/F_FS/UAC-SA;
     `f_uac_sa.c` from `github.com/jepl4r/hiby-custom-kernel` (4.4 patches) is
     already ported; own USB DAC/MTP daemon (`usbd` on card in the debug init) can
     replace HiBy's.
   - **BT/Wi-Fi**: mainline `brcmfmac` + `hci_uart` replace `cywdhd.ko`; standard
     Linux BlueZ/nl80211 instead of vendor tools; on-demand start and power saving
     possible. The Broadcom firmware/NVRAM blobs are still proprietary and must come
     from the user's own device/firmware (or another licensed source), not from this
     repo.
   - **File systems / storage**: own rootfs can be UBIFS/SquashFS with async mount
     and explicit batching; the SFC driver can keep kernel/rootfs read-only and only
     expose `userdata` + `ota` (already implemented). No stock `-o sync` UBIFS by
     default in a custom init.
   - **Kexec dev loop**: `CONFIG_KEXEC=y`, `devloop/kx-r3ii.sh` loads a new
     `vmlinux.strip` + DTB from the running 7.4 kernel for fast iteration without
     flashing (`kexec -l ... --dtb=...; kexec -e`); `r1ring` keeps the previous boot
     log across watchdog reset. This requires a first 7.4 boot; stock 4.4 kernel
     cannot jump to 7.4.

---

## 3. What is still missing / caveats for a 100 % clean-room custom OS

### 3.1 Third-party/proprietary pieces that currently come from stock firmware [V repo]

- **HBC3000 FPGA bitstream** is inside HiBy's `sa_sound_hbc3000.ko` in the stock
  rootfs. The Letux R3 II sound card loads that `.ko` as firmware (`request_firmware`)
  and extracts `FS_data`. It is not shipped by the kernel project; a custom OS can
  either require the user's own stock rootfs (extract at install from the user's
  own v1.3 `.upt`/device, without redistributing it) or reimplement the bitstream
  (not practical without the FPGA source; it is GPL-2.0 module data but part of
  HiBy's firmware image — keep it user-supplied).
- **Broadcom Wi-Fi/BT firmware and NVRAM** (`fw_bcm43438a1.bin` /
  `cyw43438-7.46.58.35.bin`, `nvram_ap6212a.txt`, `BCM4343A1_*.hcd`) and
  `brcm_patchram_plus`/BlueZ/wpa_supplicant userland in the debug init are read
  from the stock rootfs. A clean-room rootfs can ship own open userland (BusyBox,
  wpa_supplicant/BlueZ or minimal replacements) and obtain the firmware blobs from
  the user's own device or a separate legally obtained Linux-firmware package.
- **HiBy rootfs as chroot** in the current R3 II debug init is only a bring-up
  convenience (tools/firmware); a custom ROM should ship its own initramfs/rootfs.
  That is straightforward with the same toolchain (static mipsel-musl binaries).

### 3.2 Work needed before it is a daily-driver OS

- **Production init/rootfs** for R3 II: the repo has `BOARD=r3ii` debug only
  (`init-r3ii`), unlike R1/V1 `PROD=1`. Need own PID 1, logo/splash, display
  compositor, app/player integration, power management (suspend, charger, battery
  UI), LED, recovery trigger, OTA/update counter.
- **Audio player/DSP**: new sound card is a clean kernel driver for playback, but
  stock `hiby_player` cannot run on 7.4 (vendor 4.4 module ABI). ByOS's equalizer,
  PEQ, MSEB, replaygain, gapless, mixing, DSP and library scan were HiBy's
  `hiby_player` features; a custom OS must implement its own player/decoder/DSP
  stack. 352.8/384 kHz is not yet offered in the R3 II sound card; DSD/DoP, MQA,
  MSEB-style effects and HiBy's decoder set (WavPack/APE etc.) are not there yet.
- **Suspend, watchdog, thermal/clock**: enable and validate `CONFIG_SUSPEND`,
  watchdog, cpufreq/OPP; do not enable dynamic voltage changes without the AXP2101
  details.
- **Display**: `fb_stage` is 32 bpp, 2 frames, and not DRM; verify 50 Hz in-spec
  timings, 44.3 Hz pacing, tearing with the new compositor, and memory trade-off
  (16 bpp/3 frames vs 32 bpp/2 frames). R3 II current `init-r3ii` only draws a
  status page until a card player runs.
- **Wireless**: `radios.sh` in the repo depends on stock rootfs tools/firmware; a
  clean-room implementation needs its own Wi-Fi/BT bring-up and firmware supply.
- **USB host / VBUS**: external USB DAC is an opportunity, not proven; needs pin
  verification and role-switch testing.
- **Security/safety model**: keep `kernel2`/`rootfs2` stock recovery untouched,
  bootloader never written, SFC write restriction to `userdata` + `ota`, stock
  `.upt` patcher/rollback path, panic timeout + watchdog, and a recovery flag
  strategy. Because the stock bootloader has no known key combo, **test recovery
  entry from software before the first kernel flash** and consider how to recover
  if a freshly flashed kernel panics before userspace (bootloader fallback behaviour
  still to be confirmed in [research_bootloader.md](research_bootloader.md)).

### 3.3 Reusing ByOS UI and functions on the new kernel [I, architecture]

ByOS's UI is mostly plain C drawing to a framebuffer and reading evdev, so most of
`src/hibyshell.c`, `src/*.inc.c` (apps, launcher, widgets, Control Center, i18n,
keyboard, settings pages, podcasts, books, radio, store, sync, etc.) can be reused.
What must be replaced is the **platform layer tied to the stock 4.4 stack**:

| ByOS piece | Today | On own kernel |
|---|---|---|
| `hibymod_disp.so` shim/compositor | preloaded into `hiby_player`; relies on `/dev/fb0` 16 bpp, `FBIOPAN_DISPLAY`, `/dev/sa_hgl_dma`, `soc_fb.ko` | new backend over mainline fbdev/evdev; the compositor logic (own scan buffers, vsync pacing, row copy) can be ported; optionally 16 bpp/3 frames or 32 bpp |
| `hiby_player` control API (`'S'` settings, `'L'` playlist, `'Q'`/`'U'`, `hibymod_disp.c` hooks) | calls into stock `hiby_player` with fixed MIPS addresses and firmware checks | own player daemon with a small control socket/API; adapt `src/music.inc.c`, `nowplaying.inc.c`, `nowui.inc.c`, `playctl.inc.c`, `hibyset.inc.c`, `sound_ed.inc.c`, `dacamp.inc.c` to it |
| HiBy library DB/scan | HiBy `hiby_player`/SQLite `usrlocal_media.db` and scan API | own SQLite schema + scanner (`hibymix` already writes m3u; reuse tombstones etc.), bounded cache, background scan |
| Sound/DAC controls | HiBy ALSA/ES9219 driver + `hibyset`/ALSA mixer | new `hiby-r3ii` ASoC card + ES9219 I²C/ALSA controls; add missing filters/THD/MQA/port switch; implement PEQ/MSEB/EQ in own DSP |
| Bluetooth/Wi-Fi/headphones | BlueZ/wpa_supplicant/stock `sys_server` + ByOS daemons | own init/daemon; most ByOS wireless/headphone code is already direct BlueZ/D-Bus/wpa_cli or HCI; port paths and firmware supply |
| Books/podcasts/radio/store/sync/apps | own C code/network libs | reuse almost unchanged (static musl build, same Linux syscalls) |
| `hibyguard`/stability | works around stock memory pressure/OOM | keep guard/oom policy as safety net; zram + more free RAM reduces the need; watchdog + panic timeout + own supervisor |

So **"reuse my UI and functions" is realistic for the UI/apps**, but the audio
engine/library backend/DSP and the display shim are substantial replacements — not
a drop-in kernel swap while keeping `hiby_player`.

---

## 4. Suggested path for the R3 II (phased, safe)

1. **Phase 0 — preserve recovery and study bootloader.** Keep `mtd0` untouched;
   confirm how `ota:kernel2` selects recovery and whether U-Boot falls back if
   `kernel` is invalid; keep a stock `.upt` on the SD card. Finish
   [research_bootloader.md](research_bootloader.md) decompile before first flash.
2. **Phase 1 — build the external 7.4 kernel unmodified for `r3ii`** (debug init)
   and inspect output (`xImage` size <= 5 MiB, link `0x80010000`, DTB). Test
   `kexec` only if a running 7.4/kexec-capable system exists; otherwise the first
   flash is done through the user's own patched `.upt` / stock recovery with the
   owner present, not unattended.
3. **Phase 2 — kernel features:** enable `CONFIG_SWAP=y`, `CONFIG_ZRAM=y`,
   `CONFIG_ZRAM_BACKEND_LZ4=y`, `CONFIG_ZRAM_DEF_COMP_LZ4=y`, `CONFIG_COMPACTION=y`,
   `CONFIG_SUSPEND=y`, watchdog support, `CONFIG_CPU_FREQ` + a small X1600 driver
   (underclock first), optional `HZ` tuning; measure kernel image size and
   `MemTotal`/`MemAvailable`, zram ratio/CPU, suspend power, watchdog recovery.
4. **Phase 3 — own rootfs/init and display/audio userland:** static musl initramfs
   (no stock chroot except user-supplied firmware blobs), own compositor on
   `fb_stage`, own player/daemon, library DB/scanner, port ByOS shell/apps.
5. **Phase 4 — clean-room packaging:** GPL kernel + own rootfs + our apps, with
   user-supplied Broadcom/HBC3000 blobs extracted from their own v1.3 image; no
   HiBy binaries redistributed. Installer patches the user's own `.upt` or writes
   only the primary slot; stock `kernel2`/`rootfs2` recovery remains the fallback.

**Bottom line:** the kernel route is real and already boots on the R3 II; it is the
right way to get zram/swap, more free RAM, real suspend/watchdog/PM, underclocking,
and a clean-room userland. It does **not** by itself make the UI faster (panel/DDR
bound), and it requires replacing `hiby_player` with our own engine/DSP and
supplying the two proprietary firmware pieces from the user's device. Daily-driver
work is in the userland/rootfs, zram tuning, suspend/audio driver completeness and
recovery safety — not in writing a kernel from zero, since the GPL Letux/Ingenic
base already provides it.

---

## 5. What is actually worth doing for stability and general performance

Priority order (highest value / lowest risk first):

1. **Do not destabilise today's daily driver while building the kernel track.**
   Keep ByOS on stock 4.4 as the daily system; develop the 7.4 ROM separately
   (debug init + kexec once a 7.4 kernel boots). Switch daily use only after
   recovery, suspend, audio, touch, display, Wi-Fi/BT and soak tests pass.
2. **Finish the recovery safety case before flashing any kernel.** Keep stock
   `kernel2`/`rootfs2` recovery untouched, SFC writes restricted to `userdata` +
   `ota`, stock `.upt` on the SD card, panic timeout + watchdog, software recovery
   flag, and confirm the bootloader's behaviour when `kernel` is invalid. The
   stock bootloader has no known recovery key combo; this is the one true brick
   risk.
3. **Own kernel + drop `hiby_player`/`sa_hgl_dma`/stock `.ko` stack.** This is the
   biggest stability win: ~18–20 MB less pressure, mainline drivers, no vendor 4.4
   module ABI, `PREEMPT`, tickless idle, and a clean platform for the rest. Without
   this, zram/swap and real suspend/watchdog are impossible.
4. **Enable and tune zram (not SD swap).** `CONFIG_SWAP=y`, `CONFIG_ZRAM=y`,
   `CONFIG_ZRAM_BACKEND_LZ4=y`, `CONFIG_ZRAM_DEF_COMP_LZ4=y`, `CONFIG_COMPACTION=y`;
   create `zram0` with a modest virtual disk (e.g. 24–40 MiB) and a **physical
   `mem_limit`** cap, set `mkswap`/`swapon` in init, start with moderate
   `vm.swappiness` (60–100, tune) and `page-cluster` low (0–2). Measure
   `pgmajfault`/swap I/O, CPU, audio underruns and `MemAvailable` during a long
   soak; do **not** swap to the SD card (slow/wear) and do not set an unbounded
   zram disk. Also enable `CONFIG_COMPACTION=y` to reduce high-order allocation
   failures under fragmentation. `CONFIG_ZSWAP` is optional; zram as swap device
   is the simpler first step.
5. **Event-driven OS + own compositor + own player (the latency/UI and memory
   win).**
   - Replace the stock 100 Hz `system_lister` poll, 33 Hz player event thread,
     20 ms cover worker and 5 Hz `sa_sound_switch` poll with an event loop
     (`evdev`, timers, vsync, power uevents). This removes constant wakeups and
     makes idle truly idle.
   - Own compositor on mainline fbdev/DPU: one presenter, dirty rows, no presents
     when nothing changed or screen off, vsync pacing at 44.3 Hz (or the in-spec
     50 Hz patch), double/triple buffer according to memory; use 16 bpp if RAM is
     tighter than 32 bpp.
   - Own small player engine/daemon: decoder off the UI thread, audio thread at
     `SCHED_FIFO` (never above it), preallocated buffers/no malloc in audio path,
     small periods (e.g. 1024–2048 frames × 3), hardware ES9219 volume instead of
     per-sample float gain, disable AIC 120 ms first-play priming only after a
     pop test, shorten ES9219 mute delays only after testing.
6. **Bound memory use everywhere in userland.** Own rootfs with only the required
   services; start Bluetooth/BlueZ/BlueALSA/Wi-Fi/D-Bus on demand; own SQLite
   index with a bounded page cache (e.g. 256–512 pages, not the stock 8000 × 4 KiB),
   background scan at low priority and batched commits; async UBIFS plus explicit
   sync at checkpoints (no `mount -o sync`); bounded cover cache on disk; free app
   arenas on exit as ByOS already does; keep only small audio buffers/critical code
   locked, never `mlockall`; keep a lightweight `hibyguard`-style supervisor with
   OOM priorities and a memory budget, and enable the hardware watchdog with a
   supervisor that only refreshes it when the system is genuinely alive.
7. **Power and clock features only after measurements.** Enable/validate
   `CONFIG_SUSPEND` (standby is currently missing in `r3ii_defconfig`), charger/
   charge-limit handling via AXP2101/CW2015, and a simple cpufreq/underclock
   (e.g. 552 MHz in Saver/screen-off, 1104 MHz normal) only if the battery slope
   improves without audio dropouts or UI jank. Do **not** overclock APLL, do
   **not** touch MPLL, do **not** write DCDC2 voltage over raw I²C. Do not chase
   60 Hz (out of ST77903 spec); do not add `HZ=1000` or aggressive governors
   without measuring.
8. **Reuse ByOS UI in layers, not in one big bang.** Keep shell/apps/i18n/widgets;
   first put a clean platform interface behind the display shim and the player
   control API, then swap the backend from stock `hiby_player` to our daemon.
   Port the library schema/scanner and DSP (EQ/PEQ/MSEB/ReplayGain/gapless/DSD)
   incrementally; don't try to run stock `hiby_player` on 7.4.
9. **Measurement gate (definition of "stable"):** 40–60 min soak with music and
   app switches, zero OOM kills/restarts, `MemAvailable` never below the reserve,
   zero xruns/underruns, frame pacing at 44.3/50 Hz with no missed presents,
   suspend/resume wake works, watchdog recovery tested, stock recovery reflash
   tested from software, and battery slope (`battery/voltage_now` + `capacity`)
   compared per mode.

**Low-risk wins on the current stock-4.4 ByOS before the kernel is ready:**
keep the compositor and dirty/screen-off rendering strict, keep audio at RT
priority, lower background work, lazy-start/stop unused Bluetooth/Wi-Fi
services, keep the memory guard/oom priorities tight, and avoid `-o sync`.
Maybe experiment on a copy with a smaller SQLite cache (`cache_size`) via the
patcher, but do not expect zram/suspend/underclock gains until the custom kernel
track lands.

---

## 6. Removing the stock UI entirely: what it saves and what it costs

**Yes, once `hiby_player` is gone the stock UI goes with it.** On the stock 4.4
system the UI (`litegui`/`hgl_fb`) and the audio/library engine are the **same
monolithic process** (`hiby_player`): its ~12–14 MB RSS, its render and event
threads (10 ms `system_lister` loop, 30 ms event thread, cover thread), its
double-presenter vsync contention and its SQLite/image caches cannot be removed
separately while keeping the HiBy engine. A clean-room OS replaces both.

**What disappears [V measurements/code + I estimates]:**

| Removed cost | Approx. saving |
|---|---:|
| `hiby_player` process RSS (UI + HiBy engine + HiBy DB/image cache) | **12–14 MB** (device measurement) |
| `sa_hgl_dma` coherent 6 MiB HGL DMA buffer | **6 MiB** |
| Stock UI/render threads and 100 Hz / 33 Hz / 20 ms polling, stock pans/rect DMA copies | CPU + wakeups + vsync contention; no second presenter stealing frames |
| HiBy `soc_fb`/`sa_hgl_dma`/`soc_aic`/codec 4.4 modules and `rmem_manager` | kernel memory + one less driver stack |
| Duplicate cover/image cache and stock SQLite page caches (`cache_size=8000`) | up to tens of MB avoided; bounded in the new OS |
| Stock boot UI/theme/init path | faster boot, smaller rootfs |

In exchange, the custom OS still has its own UI and engine: ByOS's `hibyshell`
is about **4.5 MB RSS**, and a lean own player/daemon can be **~2–4 MB** [I] if
decoders are small and buffers are bounded (vs 18–20 MB + HGL for
`hiby_player`+`sa_hgl_dma`). Lazy-loading apps/assets, keeping heavy apps in
separate processes that exit, using 16 bpp/one scanned buffer where possible and
not duplicating cover caches keeps total UI+player near **8–12 MB** [I] instead
of ~25 MB with the stock stack. `fb_stage`'s 32 bpp × 2 frames costs ~1.2 MiB
vs the stock 0.6 MiB; a custom panel configuration can use 16 bpp/3 frames as in
[research_display_ownership.md](research_display_ownership.md).

**What we lose with the stock UI/engine and must replace (or accept losing):**

- HiBy's Tidal/Qobuz apps, MQA rendering, its decoder set (WavPack/APE/etc.),
  HiBy's library scan/DB and its audio DSP (EQ, PEQ, MSEB, ReplayGain, gapless,
  fade, mixing) — own player/DSP work is required for parity; some codecs or
  services can be dropped if not used;
- stock HiBy screens still used for some flows (dialogs, DAC/update screens,
  Tidal/Qobuz login); every screen must be ours, which is aligned with the goal
  but is real work;
- USB DAC mode / AirPlay / DLNA / MTP etc. move to our own daemons/ALSA gadget
  implementations (Letux already has `f_uac_sa`, configfs USB, ALSA);
- HiBy's `sys_server` services (mounts, BT/Wi-Fi orchestration) must be ours.

**Conclusion:** removing the stock UI is not a small tweak, it is the core of
the clean-room OS — and it is also one of the biggest wins: it removes the
12–14 MB process, the 6 MiB DMA buffer, its polling/render CPU and the
double-presenter jank at once, while leaving one compositor, one player and one
event loop. On the stock 4.4 firmware you cannot cleanly unload only the stock
UI while keeping `hiby_player`; the own-kernel/own-player path is what makes the
saving possible.

---

## 7. Brief / guardrails for an implementation agent (e.g. Fable 5.2)

A capable coding agent can do most of the integration work, but this is a
hardware bring-up project, not a greenfield rewrite: the kernel base already
exists (`ajiekc905/hiby-kernel-7.4` + public Letux/SDK sources). Keep the scope
and acceptance rules explicit:

**Allowed / expected**
- Build reproducible kernel + rootfs from the public GPL sources, pinned commits;
  keep patches small and documented; no HiBy binaries/firmware in git.
- Config work: `SWAP`/`ZRAM` (LZ4) + `COMPACTION`, `SUSPEND`, watchdog,
  underclock/cpufreq, `HZ`/compaction experiments, bounded caches, event-driven
  userland, mainline `fb_stage`/evdev/ALSA integration.
- Host-side tests first: build, static analysis, simulation, QEMU/userland
  harness, kexec dev loop once a 7.4 kernel boots; provide measurements and
  soak logs for every phase.
- Reuse ByOS shell/apps/i18n behind a clean platform interface; replace
  `hibymod_disp.so`, player control API, library/scanner and DSP in stages.

**Not allowed without explicit owner approval**
- Never write/modify U-Boot (`mtd0`), `kernel2`/`rootfs2` recovery, or flash
  from an agent; the owner flashes after recovery is proven. Keep writes to
  `userdata`/`ota` from Linux (`R1_SFC_READONLY`).
- No raw I²C voltage changes (AXP2101 DCDC2), no MPLL changes, no APLL
  overclock, no out-of-spec 60 Hz panel timing, no firmware redistribution.
- No claiming “zero glitches/no audio loss” without measured proof.

**Audio-quality acceptance (must be measured, not assumed)**
- Keep the PCM path bit-perfect by default: no kernel resampling, no hidden
  software gain, same ES9219 register init/volume tables and HBC3000 rate words
  as the stock/Letux driver; verify I2S format/clock dividers and both 3.5 mm and
  4.4 mm outputs; test PCM at 44.1/48/96/192 kHz and DSD/DoP if supported.
- Audio thread at `SCHED_FIFO`, bounded buffers, no allocations in the audio
  path; zram/UI work must never cause underruns. Compare captured output
  (loopback/bit-perfect capture) and listening tests before/after.
- Any new DAC control (filters, THD, MQA, gain) must be verified against the
  ES9219 datasheet/stock behaviour before being exposed.

**Stability/performance acceptance**
- 40–60 min soak with music + app switches: zero OOM/restarts, `MemAvailable`
  above reserve, zero xruns, frame pacing at 44.3/50 Hz with no missed presents,
  suspend/resume wake, watchdog recovery, software recovery reflash tested, and
  battery slope measured (`voltage_now` + `capacity`) per mode.
- The agent works best with the existing docs (`research_bootloader.md`,
  `research_custom_os_perf.md`, `research_custom_kernel.md`), REA/Ghidra setup,
  a read-only device contract coordinated with the owner/DAC agent, and an
  independent review gate before any owner-run flash.
