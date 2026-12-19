# Performance levers in firmware 1.3 for a clean-room custom OS

Date: 2026-12-17. Device: HiBy R3 II (2025), official firmware v1.3
(`hiby_player` md5 `d1dea413a91ca3c6759c9029744bc52c`).

Tags: **[V]** verified in the extracted v1.3 rootfs or by Ghidra decompilation of the
official binaries/modules; **[I]** inferred, not yet measured on hardware.

Method: **REA 7.2.0 + Ghidra 12.2** (headless, Linux/WSL2) over the user's own v1.3
rootfs (`usr/bin/hiby_player`, `module_driver/*.ko`, `xImage`) and the v1.3 resource
files. A read-only dump of `mtd0`/`mtd5` was also taken from the connected unit; the
bootloader analysis is tracked separately in [research_bootloader.md](research_bootloader.md).
**No HiBy firmware or decompiled code is distributed in this repository.** Only
addresses, constants, behaviour and measurements are recorded here.

This document looks for the levers that matter once the OS does **not** run
`hiby_player` (the current ByOS architecture) and instead owns the panel, audio engine,
library and services directly.

---

## 0. Summary: ranked levers

| # | Lever | Benefit | Risk / note | Evidence |
|---:|---|---|---|---|
| 1 | **Do not run `hiby_player` and do not start `/dev/sa_hgl_dma`** | Frees its ~12–14 MB RSS + **6 MiB** coherent HGL DMA (`sahd_hgl_mem_size=6291456`) out of 56.9 MB MemTotal, plus no `rmem_manager` need | It also removes HiBy's audio engine, UI and library scanner; custom OS supplies its own | `sahd_open` allocates `(sahd_hgl_mem_size+0xfff)&~0xfff`; module script passes 6291456; old device measurement in [research_mpd_player.md](research_mpd_player.md) §4 |
| 2 | **Event-driven main loop instead of stock polling** | Stock UI thread polls at **100 Hz** (`usleep(10 ms)`); player event thread **33 Hz** (30 ms); cover worker **20 ms/10 ms**; jack-detect driver **5 Hz** (200 ms delayed work forever) | Removes thousands of wakeups/minute and CPU jitter; replace with `epoll`/signals + vsync timer | `FUN_0048ce20` (+ `FUN_0047b5a0`), `FUN_00675814` (+ `FUN_00483fa0`), `FUN_00454320`, `switch_probe`/`switch_work_schedule` |
| 3 | **Own the panel with one vsync-paced presenter** | Stable 44.3 Hz today; **50 Hz within ST77903 spec** with the timing values of [research_60fps.md](research_60fps.md) §4.2 (+13 %); `frame_num=3` double buffer fits the same order block | No 60 Hz (out of panel spec); one presenter avoids serialised `FBIOPAN_DISPLAY` | [research_60fps.md](research_60fps.md), [research_display_ownership.md](research_display_ownership.md), this doc §4 |
| 4 | **Smaller audio period/buffer and real-time audio thread** | Stock analog path uses **4 periods** of 1024–65536 frames (about **341–371 ms** buffer at common rates); BT A2DP uses 50 ms period / 250 ms buffer. Stock `hiby_player` has no `sched_setscheduler`/`setpriority`/`mlock` import | Audio thread at `SCHED_FIFO` + locked small buffers; do not starve UI/IO; tune period 1024–2048 frames | `pcm_tiny_alsa_init` (`FUN_007383c0`), `FUN_0073f780`, `FUN_0073a860`, dynsym check |
| 5 | **Skip `soc_aic` first-play "invalid data" priming** | Stock sleeps **120 ms** + alloc/start/stop DMA once on first playback (`aic_if_send_invalid_data=1`, `aic_send_invalid_data_time_ms=120`) | Test for pop/clock stability before disabling in a custom driver | `aic_dma_pcm_hw_params`; `soc_aic.sh` |
| 6 | **Use ES9219 hardware volume / avoid per-sample software gain** | `SET_HW_SW_VOL_BOTH=1` and `SW_VOLUME_FILTER` are parsed; write path has a per-sample float multiply loop for software gain, plus DoP byte reordering | Verify hardware-volume behaviour first; misconfiguration can leave 0 dB (max volume) | `pcm_tiny_alsa_write` (`0x738820`), `ot_devices_2025.json`, [research_hidden_firmware.md](research_hidden_firmware.md) §1.4 |
| 7 | **Bound SQLite caches / mount user data without `sync`** | Library DB: `cache_size=8000`, `page_size=4096` (nominal 31.25 MiB cache), `temp_store=MEMORY`, journal+sync OFF; other DBs 2048 pages × 1024 B; stock `mount_ubifs.sh` mounts with `-o sync` | Use a smaller cache (256–512 pages), explicit batch commits/fsync, WAL only if crash safety matters | `FUN_0071a420`, `FUN_0043fd60`, `FUN_00543220`, `mount_ubifs.sh` |
| 8 | **Lazy-start Bluetooth, Wi-Fi, D-Bus and USB services** | Stock `bt_init` is backgrounded but loads firmware, starts two D-Bus/BlueZ/agent/bluealsa and sleeps ~10 s; `sys_server` always runs | Custom init must reimplement mount/USB/BT/Wi-Fi functions it needs | `etc/init.d/S30dbus`, `S40network`, `S43wifi_*`, `S50sys_server`, `S80_bt_init`, `usr/bin/bt_init` |
| 9 | **Do not overclock; keep 1104 MHz / MPLL 1400 MHz** | Zero UI gain (panel/DDR/AHB bound); APLL already +10 % over nominal; touching MPLL breaks SD/LCD/audio | Kernel rebuild can later add **zram/swap** and proper cpufreq/OPP if supported; see §6 | [research_overclock_power.md](research_overclock_power.md) |

---

## 1. What was decompiled / inspected

| Target | Why | Key results |
|---|---|---|
| `usr/bin/hiby_player` (MIPS32r2 hard-float, EXEC base `0x400000`, stripped) | UI loop, audio output, SQLite, threads | Polling intervals, ALSA/tiny-ALSA parameters, DB PRAGMAs, render/scene properties |
| `module_driver/soc_aic.ko` | AIC/I2S audio controller | Playback hrtimer/period handling, first-play invalid-data priming, capture kthread, clock/rate setup |
| `module_driver/x1600_hiby_r3ii_sound_card.ko` | Machine driver | `hw_params` → HBC3000 sample-rate/power, delayed power-down work |
| `module_driver/codec_es9219.ko` | DAC/headphone amp | `hw_params`/`prepare`, mute delays, register writes, digital filter |
| `module_driver/sa_hgl_dma.ko` | HiBy graphics DMA | 6 MiB coherent allocation in `sahd_open`; synchronous 16-byte descriptor DMA in `sahd_write` |
| `module_driver/gt9xx_touch.ko` | Touch | Interrupt → delayed work → 2 I2C transfers + 6 input events; polling hrtimer fallback only if IRQ fails |
| `module_driver/sa_sound_switch.ko` | Jack/headset detect | Self-rescheduling 200 ms delayed work forever |
| `module_driver/pwm_backlight.ko`, `rmem_manager.ko`, `sa_sound_hbc3000.ko` | Backlight, reserved-memory allocator, clock chip | Simple PWM update; allocator/device paths; HBC3000 rate/power functions |
| `xImage`, `vmlinux` | Kernel identity | Linux 4.4.94+ `#26 PREEMPT Mon Mar 2 2026`, GCC 5.2.0 Ingenic; no IKCONFIG embedded |
| `usr/resource/ot_devices_2025.json`, `config.json` | Config knobs | `SET_HW_SW_VOL_BOTH=1`, `CHANGE_PRIORITY=0`, `WriteDelay`/`CloseDelay=30`, rate lists, volume tables |
| Device `mtd0`/`mtd5` read-only | Bootloader roadmap | See [research_bootloader.md](research_bootloader.md) |

---

## 2. Threads, polling and scheduling

### 2.1 Stock polling loops are the hidden CPU/wakeup cost [V]

The decompiled `hiby_player` has several permanent polling loops:

| Thread / loop | Sleep | Rate | Evidence |
|---|---:|---:|---|
| `system_lister` main loop | `usleep(10 * 1000)` (10 ms) at the end of every iteration | **100 Hz** | `FUN_0048ce20`; wrapper `FUN_0047b5a0` is `usleep(param * 1000)` |
| `HiBy_Event_Thread` | `usleep(30 * 1000)` (30 ms) in both idle/active paths | **~33 Hz** | `FUN_00675814`; wrapper `FUN_00483fa0` is `usleep(param * 1000)` |
| `lg_cover_thread_running` | `usleep(20 ms)` when idle, `usleep(10 ms)` in backoff | **50 Hz / 100 Hz** while running | `FUN_00454320` (`FUN_0047b5a0(0x14)`, `(10)`) |
| `sa_sound_switch` delayed work | `sass_debounce_time=200` ms, then **re-queues itself forever** | **5 Hz** | `switch_probe` sets timer from `sass_debounce_time`; `switch_work_schedule` ends with `queue_delayed_work_on(...)` |
| `gt9xx_touch` | IRQ disabled → `queue_delayed_work_on(1, goodix_wq, ..., delay_work_time)`; `delay_work_time` is in `.bss` (0 unless changed) | per touch interrupt | `goodix_ts_irq_handler`, `goodix_ts_work_func`, `gtp_request_irq` |

Some of these loops are needed by HiBy's architecture, but a custom OS can replace
them with an event loop (input/evdev, timers, vsync, power supply uevents) and a
longer idle timeout. `sa_sound_switch` in particular is a 5 Hz poll that runs even
when the screen is off and nothing is plugged; an event/IRQ-based jack detect (or a
much slower poll) is a direct battery saving.

### 2.2 Stock `hiby_player` does not change thread priorities or lock memory [V]

The dynamic symbol table imports `pthread_*`, `usleep`, `sched_yield`, `prctl`,
`syscall`, but **no** `sched_setscheduler`, `setpriority`, `nice`, `mlock` or
`munlock`. `prctl(PR_SET_NAME, ...)` is used for thread names (e.g. `bt sink`).
Therefore its decoder/audio threads run at normal CFS priority.

For a custom OS:
- set the audio output/decode thread to `SCHED_FIFO` (or `SCHED_RR`) with a modest
  priority, keep the UI at normal/`nice` and background scan at lower priority;
- lock only the small audio buffers/critical code (`mlock`/`mlockall` is risky with
  57 MB and no swap);
- avoid sleeping in the audio path; block on the PCM/ALSA wait instead of polling.

### 2.3 HGL scene properties (`render_all`, `render_fps`) [V]

`FUN_007521a0(scene, name, value)` implements scene properties:
- `name == "render_all"`: stores `value` at `scene+0x20`.
- `name == "render_fps"`: if `value != 0`, stores `fps` at `scene+0x24` and
  `1000 / fps` at `scene+0x30`.

`render_all` calls it at startup with `"render_all", 1`. The string `render_fps` is
not found by grep in `usr/resource`, so the stock resources do not appear to set a
frame cap there; the engine does support a frame-rate cap. A custom compositor should
pace to the panel (44.3 Hz stock, 50 Hz with the in-spec timing patch) and skip
presentation entirely when nothing changed or the screen is off.

---

## 3. Memory

### 3.1 HGL DMA buffer costs 6 MiB as soon as `/dev/sa_hgl_dma` is opened [V]

`sa_hgl_dma.sh`: `insmod sa_hgl_dma.ko sahd_hgl_mem_size=6291456` (6 MiB).

`sahd_open` (0x… in `sa_hgl_dma.ko`) computes
`size = (sahd_hgl_mem_size + 0xfff) & 0xfffff000` and calls
`rmem_alloc_aligned(size, 0x1000)`; failure returns `-ENOMEM`. `sahd_mmap` maps that
whole range. `hiby_player` opens and maps it in `hgl_fb` init (`0x489080`, from
[research_display_ownership.md](research_display_ownership.md) §1.2).

A custom OS that does not use HiBy's HGL compositor should not load `sa_hgl_dma.ko`
(or allocate that 6 MiB), and does not need `rmem_manager.ko` unless it wants an
`rmem=` carve-out. Together with not running `hiby_player` (previous device
measurement: ~12–14 MB RSS), this recovers roughly **18–20 MB of the 56.9 MB
MemTotal** [V prior device measurement + V module code]. That is the single largest
memory lever before changing the kernel.

### 3.2 Other memory observations [V]

- `hiby_player` ELF: `.text` 3.99 MB, `.rodata` 0.85 MB, `.data` 0.41 MB,
  `.bss` 0.31 MB (plus heap/stack/runtime mappings). Most code is HiBy UI/decoders,
  not needed by a small custom player.
- Native `frame_num=3` framebuffer (900 KB) fits in the same 1 MB order allocation
  as the stock 2-buffer 600 KB (see [research_display_ownership.md](research_display_ownership.md) §1.4).
- Cover cache / PNG-JPEG decode and image cache DB live in `hiby_player`; a custom
  OS should use a bounded on-disk cache and decode thumbnails off the UI thread.
- Stock `setup` rootfs is a ~45 MB squashfs (`mtd2` 0x2d00000); a clean-room rootfs
  can be much smaller, which also cuts boot I/O.

### 3.3 SQLite settings [V]

| DB creator | Synchronous / journal | Cache / page | Notes |
|---|---|---|---|
| `FUN_0071a420("MEMORY", 0x1000, "/data/usrlocal_media.db")` (library DB, called from `render_all`) | `PRAGMA synchronous = OFF; PRAGMA journal_mode = OFF;` | `PRAGMA temp_store = MEMORY; PRAGMA cache_size = 8000; PRAGMA page_size = 4096;` | Prints/configures a **1 MB soft heap limit**; 8000 × 4096 = 31.25 MiB nominal cache if filled |
| `FUN_0043fd60` (most-played / image-cache-style DB under `.temp`) | `synchronous = OFF`, `journal_mode = OFF` | `cache_size = 2048`, `page_size = 1024`, `encoding = UTF-8` | 2 MiB nominal cache; creates `most_played` table |
| `FUN_00543220("/data/radio.db")` | `synchronous = OFF`, `journal_mode = OFF` | `cache_size = 2048`, `page_size = 1024` | creates/populates radio DB; same pattern |

Levers for a custom OS:
- use its own schema/index and cap the page cache to a small explicit budget
  (e.g. 256–512 pages = 1–2 MB at 4 KiB), or use `mmap` only for read-mostly tables;
- `journal_mode=OFF`/`synchronous=OFF` is fast but risks corruption on power loss;
  if the library DB is rebuildable, keep fast mode + periodic checkpoints; if not,
  use WAL with `synchronous=NORMAL` and batch commits;
- do not mount `/usr/data` with `-o sync`: stock `mount_ubifs.sh` uses
  `mount -o sync -t ubifs`; ByOS already works around this for the library DB
  (README "Stability and speed fixes"), and a custom OS should mount async and
  flush explicitly at transaction boundaries.

---

## 4. Display and UI

Stock panel/refresh facts ([research_60fps.md](research_60fps.md), [research_display_ownership.md](research_display_ownership.md)):

- Panel is ST77903, no GRAM, 8-bit serial RGB; current 44.30 Hz (22.57 ms).
  `FBIOPAN_DISPLAY` waits for end-of-frame; it does not copy pixels.
- 50 Hz is possible **within the panel spec** by patching `lcd_st77903_8bit.ko`
  `.data` timings (`refresh=50`, HBP 300, HFP 404, VFP 6) — same pixel clock,
  visible line 40.9 µs > 40 µs minimum. 60 Hz is outside the spec.
- `frame_num=3` in `soc_fb.sh` gives a real double buffer (one buffer scanned, one
  composed) and costs no extra memory order.
- HiBy's `hgl_fb` copies rectangles with synchronous DMA into the scanned buffer and
  pans; two presenters (shell + player) serialise on the driver mutex and drop
  frames. A custom OS should draw into its own hidden buffer and present once per
  vsync.

Extra levers found here:
- `render_fps` scene property exists (§2.3); the custom compositor can pace frames by
  its own vsync timer instead of a 10 ms polling loop.
- Skip all presentation and compositing when `bl_power != 0` or brightness is 0;
  dirty-row tracking avoids copying unchanged rows (still full scan at the panel).
- No `sa_hgl_dma` / `sahd_write` per-rectangle synchronous `wait_for_completion`
  calls in a custom compositor; a CPU row copy is already fast (~µs per row) and
  avoids 6 MiB + module overhead.

---

## 5. Audio path

### 5.1 Analog output: `ot_tiny_alsa` [V]

`pcm_tiny_alsa_init` (`FUN_007383c0`, referenced by the log string at `0x87ad48`)
opens the ALSA PCM and sets `period_size` by sample rate, then calls
`FUN_0073f780(..., period_size, 4)` — **4 periods**:

| Sample rate | Period frames | Buffer frames (×4) | Buffer time at that rate |
|---:|---:|---:|---:|
| 8000 / 11025 | 1024 | 4096 | 512 / 371 ms |
| 16000 / 22050 | 2048 | 8192 | 512 / 371 ms |
| 32000 / 44100 / 48000 (and fallback) | 4096 | 16384 | 512 / **371** / **341 ms** |
| 88200 / 96000 | 8192 | 32768 | 371 / 341 ms |
| 176400 / 192000 / 352800 / 384000 / 705600 | 32768 | 131072 | 743 / **683** / 371 / 341 / 186 ms |
| 768000 | 65536 | 262144 | **341 ms** |

`ot_devices_2025.json` also sets `WriteDelay: 30` and `CloseDelay: 30` for every
output device (units are not documented in the JSON; likely ms [I]). The
`pcm_tiny_alsa_write` (`0x738820`) path:
- for `DSD/DoP` (`dsd_mode == 1`) reorders/inserts marker bytes per 4 bytes;
- when the software gain flag (`+0xbc`) is non-zero, multiplies negative 32-bit
  samples by a float gain per sample;
- calls `FUN_0073f0a0` to submit the block to the PCM.

A custom OS/player can use **one output thread**, smaller periods (e.g. 1024–2048
frames with 2–3 periods), block on the ALSA/PCM wait and avoid per-sample float gain
by using the ES9219 hardware volume where appropriate. That cuts both initial
latency and wakeup granularity, while keeping enough buffering for SD-card jitter.

### 5.2 Bluetooth / A2DP [V]

`ot_a2dp` (`0x73a860`) sets:
- period time `DAT_00966e04 = 50000` µs (50 ms),
- buffer time `DAT_00966e08 = 250000` µs (250 ms),
- `frames num = sample_rate / 20` (50 ms of frames per write; preallocated buffer
  capped at `0x9600` bytes = 38400 B, enough for 192 kHz × 50 ms × 4 B).

A2DP goes through the BlueALSA ALSA plugin; the BT sink path (`bt_sink`) has a
separate loop with `sleep(1)` while idle, non-blocking `snd_pcm_readi` retry loop
(100 × `usleep(10 ms)`), and a resampler 16 kHz ↔ output rate. Lazy-starting
BlueALSA/BlueZ avoids paying this when BT is off.

### 5.3 Kernel AIC driver (`soc_aic.ko`) [V]

- Module parameters from `soc_aic.sh`: `aic_if_send_invalid_data=1`,
  `aic_if_send_invalid_data_everytime=0`, `aic_send_invalid_data_time_ms=120`,
  `aic_select_clk=2`.
- `aic_dma_pcm_hw_params`: on playback, if `aic_if_send_invalid_data` is set, it
  allocates a coherent buffer, zeroes/cache-syncs it, starts AIC playback, submits a
  cyclic invalid-data DMA, and **`usleep_range(aic_send_invalid_data_time_ms * 1000)`**
  (120 ms), then stops/terminates and frees the buffer. It clears the flag unless
  `everytime=1`. That is a one-time ~120 ms first-play delay and an extra
  alloc/start/stop cycle; test disabling it in a custom OS for pop/clock side effects.
- `aic_dma_pcm_open` constrains buffer/period sizes to multiples of `0x20` bytes and
  integer periods.
- Playback progress is driven by a **kernel `hrtimer`** (`aic_hrtimer_callback` via
  `start_work`), which tracks DMA position, zero-fills consumed bytes and calls
  `snd_pcm_period_elapsed`. Capture uses a kthread (`capture_dma_copy_thread`) that
  copies 512-byte chunks from the DMA ring and sleeps between iterations. A custom
  driver can use the hardware DMA/FIFO interrupt directly or keep the timer only for
  period accounting.
- `aic_hw_params` sets the I2S clock from rate (MCLK ratio 0x100/0x180/0x200/0x300
  depending on rate); no dynamic cpufreq dependency.

### 5.4 Machine driver, HBC3000 and ES9219 [V]

- `codec_board_i2s_hw_params`: sets `current_samplerate`, calls
  `hbc3000_set_samplerate(rate, dsd_mode)` (DSD mode 3 for rate ≥ 176400 and
  `dop_en == 1`, else 0), sets sysclk/format and starts HBC3000.
- Trigger start queues a delayed power-down work after 100 ms; trigger stop cancels
  it and powers down HBC3000 (power-down type depends on rate multiple of 44100).
- `es9219_dai_digital_mute`: unmute restores left/right volume registers (0x0f,
  0x10) and DAC register 7=0; mute writes 0xff to both volume registers, DAC reg 7=1,
  then delays **100 ms + extra** (352.8 kHz 60 ms, 705.6 kHz 200 ms, 176.4 kHz
  30 ms, otherwise 10 ms). These delays are worth knowing for pause/track-change
  latency; shortening them safely needs hardware testing for pop.
- `es9219_codec_suspend/resume` are empty; power state is controlled through the
  `set_power_dac1/dac2` GPIOs and `codec_board_ot_put` (see
  [research_hidden_firmware.md](research_hidden_firmware.md) §1.2).
- Output port switch/regulators and DAC filters are already documented in
  [research_hidden_firmware.md](research_hidden_firmware.md).

---

## 6. CPU, clocks, power and kernel options

- SoC Ingenic X1600, single MIPS32r2, 57 MB RAM, no swap, Linux **4.4.94+ #26
  PREEMPT** (built Mar 2 2026, GCC 5.2.0 Ingenic). Boot args:
  `console=ttyS2,3000000n8 quiet mem=64M@0x0 init=/linuxrc flashtype=nand root=/dev/mtdblock_bbt_ro2 rootfstype=squashfs ro`.
- Running clock state (verified in [research_overclock_power.md](research_overclock_power.md)):
  CPU/APLL **1104 MHz** (already above the 1 GHz nominal), MPLL 1400 MHz, DDR 350 MHz,
  L2 552 MHz, AHB 280 MHz, no `cpufreq`, no `cpuidle`, no `jz_clk`, `/dev/mem` exists.
  The kernel has `ingenic_cpccr_rate_ro_ops` (read-only) and a PLL table
  (1000…400 MHz). `vmlinux` strings also contain `cpufreq-dt` and
  `ingenic,x1600-cpufreq`, but the running kernel exposes no cpufreq device (so the
  driver is not active/bound in this build) [V strings + prior device read].
- **Do not overclock** for UI performance: the panel is capped by its own 44.3 Hz /
  in-spec 50 Hz limit; DDR/AHB/SD/LCD hang off MPLL and cannot change without breaking
  peripherals; raising APLL alone mostly burns power and risks instability at fixed
  1.10 V core. **Never touch AXP2101 dcdc2 voltage over raw I²C.**
- Kernel rebuild levers for a custom OS (separate track):
  - **zram / compressed swap** is the biggest functional memory win (README known
    issue says it needs a rebuilt kernel); CPU cost on a single 1 GHz core should be
    measured on top of the memory savings;
  - proper cpufreq/OPP or underclock (CPCCR CDIV/L2DIV, e.g. 552 MHz in Saver) if the
    X1600 OPP table and driver can be enabled; measure battery vs audio dropouts;
  - trim unused kernel drivers/filesystems, keep PREEMPT, consider I/O scheduler and
    voltage/clock settings only with the SoC datasheet;
  - drivers: reuse/port GPL kernel drivers (AIC, ES9219, HBC3000, ST77903, touch,
    AXP2101, CW2015, PWM, MMC) or reimplement minimal ones; do not ship HiBy binaries
    in a clean-room OS.

Power/input polling levers:
- `sa_sound_switch.ko`: 5 Hz self-requeued work with `sass_debounce_time=200` ms,
  reads ADC channels for headset/balance detection; replace with IRQ/event or slower
  poll when screen off.
- `axp2101.ko` has a ~1 s background thread (`thread_dosomthing`) and re-applies
  charge current 5 s after VBUS changes (details in
  [research_overclock_power.md](research_overclock_power.md) §4.1); a custom OS can
  drive the charger on VBUS uevent instead of polling every second.
- `pwm_backlight.ko`: simple `pwm2_set_level()` update on brightness changes; no
  polling; backlight brightness is the largest screen-on power lever.
- Touch: IRQ-driven (not polling) with a workqueue bounce; `gtp_max_touch_number=1`
  and `delay_work_time` in `.bss` (0 by default). Work function does 12-byte status
  read + optional 0x58 multitouch read + 3-byte end command over I²C, and emits
  BTN_TOUCH/ABS_X/ABS_Y/ABS_PRESSURE/ABS_TOUCH_MAJOR/ABS_TOOL_WIDTH + SYN_REPORT.
  A custom input thread can read directly in the threaded IRQ to shave wakeup latency.

---

## 7. Boot, init scripts and services (what a custom OS replaces)

Stock init scripts (`/etc/init.d`, run in numeric order by `rcS`):

| Script | What it does | Custom-OS note |
|---|---|---|
| `S10mdev` | starts `mdev -df` for hotplug | keep minimal `mdev`/`udev`-like hotplug |
| `S11jpeg_display_shell` | waits `/dev/fb0`, reads `mtd5` offset 0x20000 length 7 for theme, shows JPEG logo, sets brightness 60 | optional: draw first frame directly; skip logo for faster boot |
| `S11module_driver_default` | runs `driver_default_init_script.sh` loading all `.ko` and configuring parameters | load only needed modules; do not load `sa_hgl_dma`, `cywdhd`/BT until used; keep `rmem_manager` only if carve-out needed |
| `S20urandom`, `S21mount_ubifs` | random seed; mounts UBIFS userdata with `mount -o sync` in stock `mount_ubifs.sh` | mount async; explicit sync at checkpoints |
| `S30dbus` | system D-Bus daemon | lazy-start only if BlueZ/MPRIS needed |
| `S40network`, `S43wifi_bcm_init_config` | ifup, Wi-Fi MAC setup (`wpa_supplicant.conf`) | start Wi-Fi on demand |
| `S50sys_server` | starts `/usr/bin/sys_server` (SD/USB mount, Bluetooth, Wi-Fi, MPRIS, shairport control) | must be replaced by own service or user-supplied stock; do not distribute HiBy binary |
| `S80_bt_init` | starts `usr/bin/bt_init` in background: dbus, rfkill BT on, 1 s sleep, BCM patchram, 5 s sleep, hci up, 1 s, bluetoothd, 1 s, bt-agent, 1 s, bluealsa, 1 s, bt-adapter... | skip entirely if BT off; start on demand; note the script itself sleeps ~10 s in background even if BT is unused |
| `S92_03_start_music_player` | runs `/usr/bin/hiby_player.sh` | stock `hiby_player.sh` runs `/usr/bin/hiby_player`, then `sleep 1; reboot` — a custom init must replace this and never rely on that reboot loop |
| `T90adb` | ADB gadget setup | keep only for developer mode |

Partition layout on the connected unit (`/proc/mtd`):

```
mtd0 0x00080000 (512 KiB)  uboot
mtd1 0x00500000 (5 MiB)    kernel
mtd2 0x02d00000 (45 MiB)   rootfs
mtd3 0x00500000 (5 MiB)    kernel2
mtd4 0x01800000 (24 MiB)   rootfs2
mtd5 0x00080000 (512 KiB)  ota
mtd6 0x02d00000 (45 MiB)   userdata
```

Bootloader/OTA details and the roadmap for analysing `mtd0` are in
[research_bootloader.md](research_bootloader.md).

---

## 8. Recommended clean-room custom OS architecture (phased)

1. **Phase 0 — recoverability and own init.** Keep the official recovery path
   untouched until proven; prove restore before flashing. Replace
   `hiby_player.sh`/`S92` with own init; mount user data async; load only required
   modules; no `sa_hgl_dma`, no `hiby_player`, no `rmem_manager` unless needed.
2. **Phase 1 — display + input.** Own panel/DPU driver with `frame_num=3`, optional
   in-spec 50 Hz timing, own compositor with one vsync-paced presenter, dirty-row
   updates and no presents when the screen is off. Direct evdev input; event-driven
   main loop (no 100 Hz poll). Target: 0 torn/flashed frames, 44.3 Hz (or ~50 Hz)
   stable, idle CPU near 0.
3. **Phase 2 — audio engine.** Minimal decoder/player (or MPD/custom) with one audio
   thread at RT priority, smaller period/buffer, hardware volume on ES9219, no
   per-sample software gain unless needed, disable AIC invalid-data priming only
   after pop test. Keep HBC3000/ES9219 power sequencing and output port switch.
4. **Phase 3 — library and covers.** Own SQLite index (bounded cache, batched
   transactions, background scan at low priority), on-disk bounded cover cache,
   decode thumbnails off UI thread.
5. **Phase 4 — system services.** On-demand Wi-Fi/Bluetooth/D-Bus, own mount/USB/BT
   services (or user-supplied stock `sys_server` only if the distribution model
   allows it; clean-room replaces it), power/charger uevent handling.
6. **Kernel track (parallel).** Rebuild kernel with zram/swap and optional
   cpufreq/OPP; keep GPL compliance and don't distribute HiBy binaries.

Acceptance metrics: `MemAvailable` with music playing (target > 25 MB with own UI +
player), frame presentation jitter vs vsync, first-play latency, number of wakeups/s
at idle (`/proc/interrupts`/ftrace), battery slope from `battery/voltage_now` and
`capacity` (see [research_overclock_power.md](research_overclock_power.md) §3.1).

---

## 9. Reproduce (REA/Ghidra)

Environment used (WSL2 Ubuntu 24.04): Node 24.22.1, JDK 25, Ghidra 12.2,
`rea-agents` 7.2.0. Ghidra project imported once (`MIPS:LE:32:default`, base 0x400000)
and reused through `REA_GHIDRA_PROJECT_PATH=.../hiby_player.gpr` +
`REA_GHIDRA_PROGRAM_NAME=hiby_player`; kernel modules analysed with
`REA_GHIDRA_CHECKPOINT_DIR`:

```bash
# overview / function decompile of the stock player (own v1.3 firmware)
rea analyze  /path/to/rootfs/usr/bin/hiby_player --provider ghidra --json
rea decompile /path/to/rootfs/usr/bin/hiby_player 0x7383c0 --provider ghidra --json
rea decompile /path/to/rootfs/usr/bin/hiby_player 0x71a420 --provider ghidra --json
# kernel module with symbols (example: first-play priming)
rea decompile /path/to/module_driver/soc_aic.ko --procedure aic_dma_pcm_hw_params --provider ghidra --json
```

Key `hiby_player` addresses used above: `0x7383c0` (`pcm_tiny_alsa_init`),
`0x738820` (`pcm_tiny_alsa_write`), `0x73a860` (`ot_a2dp`), `0x71a420` (library DB
init), `0x43fd60` (most-played DB init), `0x543220` (radio DB init), `0x48ce20`
(`system_lister` loop), `0x675814` (`HiBy_Event_Thread`), `0x454320` (cover thread),
`0x7521a0` (scene property setter). Kernel module function names were taken from
their `.symtab` (not stripped).
