# Making the tester/simulator faithful to the R3 II DAC, bootloader and kernel

Date: 2026-12-17. Question: can the existing app/UI harness be extended with the
new kernel/bootloader/DAC facts so tests behave closer to the real player,
including booting a real firmware/kernel/recovery?

Tags: **[V]** checked in the repo/scripts; **[I]** proposal/estimate.

## 1. What the harness is today [V]

`apps/harness_vm` / `~/hiby/vm`:

- **QEMU `malta`** (`qemu-system-mipsel 8.2`), MIPS32r2 LE, custom **Linux
  6.1.192** (`apps/harness_vm/kernel/config-6.1.192-hiby`), `mem=66248K` leaving
  `MemTotal` ≈ 56 928 kB (device: 56 936 kB), **no** X1600 SoC model, no
  bootloader/recovery/NAND.
- Kernel config currently has **`CONFIG_PREEMPT_NONE=y`**, `HZ_250`,
  `CONFIG_SWAP=y`, `CONFIG_MEMCG/CGROUPS=y`, `MODULES=y`, `FB_VIRTUAL` patched to
  320×480×16 virtual 320×960, `INPUT_EVDEV/UINPUT`, **`# CONFIG_SOUND is not
  set`**, no `ZRAM`/`ZSWAP`; `KEXEC` off; no `SND_*`.
- `hm_vmplayer.c` fakes the player/compositor and the ST77903 panel (44.3 Hz
  `P` wait, 16 bpp) and exposes `hm_shared.h` state; `hibyinput.c` creates 5
  uinput devices with the HiBy names; `mem_profile.sh` uses `memhog` + `mlock`
  to leave ~10 MB (`coexist`) or ~38 MB (`solo`) `MemAvailable`.
- `tests/display_sim` simulates the panel scan/tearing with the real
  `hibymod_disp.c` + `fakefb.so` on the host.
- Not modeled: real X1600 drivers (SFC NAND, DPU/panel, AIC/I2S, ES9219,
  HBC3000, AXP2101/CW2015, Goodix, keys, watchdog, PMU), real `hiby_player`
  frames, audio, USB, WiFi latency, boot chain, NAND/OTA partitions.

## 2. What can be made faithful, in layers [I]

### L0 — Quick fidelity upgrades in the existing malta VM (small effort, high value)

1. **Kernel profile = real constraints:** turn on `CONFIG_PREEMPT=y`,
   `CONFIG_HZ_100` (and a second build with `HZ_250` to compare), `CONFIG_ZRAM=y`
   + `CONFIG_ZRAM_BACKEND_LZ4=y` + `CONFIG_ZRAM_DEF_COMP_LZ4=y` +
   `CONFIG_COMPACTION=y`; keep `SWAP=y`; decide `MODULES=n` (match Letux) or
   keep modules for test convenience. This lets us measure the zram vs no-zram
   and PREEMPT effect in the same memory budget.
2. **Realistic memory profile:** replace `memhog`+`mlock` with a model that
   allocates a **file-backed code portion + anon heap + shared libs**, so the
   kernel can evict code pages (as the real player does) and zram can receive
   swapped anon pages. Add profiles: stock (`hiby_player` 12–14 MB + HGL 6 MiB +
   ByOS shell), custom OS (own UI ~4–5 MB + own player ~2–4 MB + apps), and
   pressure (browser/cover decode). Keep `mem=63M` (Letux DTS) and `56.9 MB`
   (stock) variants; test `hibyguard`/OOM policies against real `MemAvailable`.
3. **Virtual audio card + PCM sink:** enable `CONFIG_SOUND`, `SND_DUMMY`/
   `SND_ALOOP` (or a tiny QEMU virtio-PCM device) with the same capabilities as
   the R3 II analog path: 32 k–768 kHz, S16/S32, 2 channels, period/buffer
   constraints matching `ot_tiny_alsa` (4 periods, period frames by rate) and
   the Letux `hiby-r3ii` card; stream PCM to a host file (via 9p/virtio-serial)
   and report underruns/xruns/latency. This lets us test **bit-perfect** paths:
   decode → player → ALSA → captured WAV hash compared with the source; no
   resampling/gain changes. Model ES9219 control state in a small fake (volume
   table HDB/MDB/LDB, mute, DAC filter 0–6, port switch, DOP_EN) so ByOS
   DAC/volume/settings pages are exercised and checked without hardware.
4. **Panel/display modes:** parameterize `hm_vmplayer` for 44.3 Hz/50 Hz,
   16 bpp vs 32 bpp, 2 vs 3 buffers, and keep `tests/display_sim` for tearing;
   model the vsync wait and no-present-when-off rules already tested.
5. **Init/rootfs/recovery-script simulation without hardware:** boot a guest
   whose PID 1 is our own init/rootfs (static musl/BusyBox), mounts a 9p/virtio
   `userdata` image, runs zram setup, starts our shell/player, and models
   `mtd`/`ota`/`userdata` as backed files. Test boot scripts, fail counters,
   `ota:kernel2`-style recovery switch logic, update/rollback and service
   supervision before touching NAND.

### L1 — Real kernel version/config on QEMU (medium effort)

- Build **Letux 7.4 for QEMU `malta`** with the same config options as
  `r3ii_defconfig` + our zram/suspend/watchdog/`HZ` changes, our initramfs and
  custom rootfs, `fbdev`, `evdev`, `ALSA dummy/loopback`, `virtio` disk/net.
- This tests the actual kernel version/scheduler/zram/compaction/suspend code
  and our init/rootfs/player/UI, not just 6.1 malta. It still cannot load the
  X1600 DTB/drivers (`fb_stage`, SFC NAND, `hiby-r3ii` sound card) or boot the
  real U-Boot/recovery.

### L2 — Custom QEMU X1600 machine: real bootloader, kernel and recovery (large, high value)

Implement a QEMU machine (e.g. `x1600-hiby-r3ii`, in C in the existing QEMU
tree) with the peripherals the boot chain needs, added incrementally:

1. CPU MIPS32r2 (standard instructions; XBurst MXU/SIMD absent), 64 MiB RAM,
   CP0/timers, interrupt controller, UART (`ttyS2` at 3 Mbaud), CPM/clock and
   DDR registers enough for U-Boot init; **emulated SFC NAND** with the real
   partition table (`uboot`/`kernel`/`rootfs`/`kernel2`/`rootfs2`/`ota`/
   `userdata`), BBT and OOB/ECC; GPIO/I2C/PMIC/watchdog.
2. First milestone: **real `mtd0` U-Boot** (the user's own dump) runs, reads
   `mtd5` (`ota:kernel`/`ota:kernel2`), loads `xImage` from `mtd1`/`mtd3` to
   RAM and jumps; add the **real stock recovery** (`kernel2`/`rootfs2`) and an
   emulated SD/MMC card with a user-supplied `.upt`, so the **entire official
   update/flash/recovery path** can be exercised safely (including bad-kernel
   fallback/recovery behaviour currently unknown). No firmware is stored in the
   repo: tests take a path to the user's own `.upt`/dumps.
3. Next: enough X1600 devices for the Letux 7.4 R3 II kernel to reach initramfs
   and our init: OST timer/intc, pinctrl/GPIO, I2C + AXP2101/CW2015, MMC/SD,
   `fb_stage` DPU + ST77903 panel/gpio SPI, `aic`/I2S/HBC3000/ES9219 model (or
   stub with register-level emulation), Goodix/adc-keys/wheel, USB DWC2 +
   gadget; optionally zram/suspend/watchdog paths. The sound card expects the
   HBC3000 bitstream from the user's stock `.ko`; the model can load it from the
   user-supplied rootfs (not distributed).
4. Audio/quality boundary: a virtual AIC/ES9219 can verify **register
   sequences, sample-rate clocks, mute delays, period/DMA timing and bit-exact
   PCM** (DMA buffer → host capture), and compare stock vs custom. It **cannot**
   emulate analog DAC quality (SNR/THD/noise/jitter, headphone amp, 3.5/4.4 mm
   output); those require real-hardware loopback/listening measurements.
5. Timing boundary: QEMU TCG (and `-icount`) is not an XBurst; relative
   comparisons and memory/OOM/zram/boot/recovery correctness are valuable, but
   absolute ms/fps/battery numbers must come from the device. Panel scan timing
   can be modeled deterministically in the machine/device.

## 3. Recommendation

- **Do L0 now** in `apps/harness_vm`: it is mostly config/scripts + a fake ALSA
  sink/ES9219 control model + realistic memory profiles, and immediately makes
  app/UI/zram/audio-control tests much closer to the real DAC/SoC constraints.
- **Do L1 in parallel** once we start building the Letux 7.4 kernel: it validates
  our actual kernel config, init/rootfs, zram tuning and UI/player code on the
  target kernel version.
- **Plan L2 as the bootloader/recovery safety lab**: a custom QEMU X1600 machine
  is the only way to run the **real U-Boot, real `xImage`, real recovery and
  `.upt` flashing** without risking the only device. It is a substantive QEMU
  device-model project; stage it behind the existing `mtd0` inventory and
  [research_bootloader.md](research_bootloader.md) roadmap, and keep all
  firmware/dumps outside git, user-supplied at test time.
