# Porting ByOS to another player

ByOS was built on one device: the **HiBy R3 II (2025)**, an Ingenic X1600 (MIPS32r2,
hard-float), 57 MB of RAM, a 320×480 ST77903 panel scanned from memory, and HiBy's Linux
firmware v1.3 with its closed `hiby_player`. This guide is for anyone, a person or a team of
AI agents, who wants to bring it to another player. It says what is generic, what is tied to
the R3 II, in which order to port it, and how to prove each step before the next.

> **Rule zero.** Never write to the bootloader, the recovery or any partition the official SD
> updater cannot restore. ByOS only ever changes the system through the official update
> path and files on the data partition, so the official firmware can always be reinstalled
> from the SD card. Keep it that way on the new player, and confirm the recovery path works
> **before** anything else.

## 1. Is your player a candidate?

| Question | Good sign | Bad sign |
|---|---|---|
| What runs the interface? | HiBy's Linux firmware with `hiby_player` (HiBy OS), the same family as the R3 II | Android (use Android apps instead), or a firmware with no shell access |
| How does it update? | `.upt` files from the SD card (HiBy's updater) | Only signed OTA images |
| Can you get a shell? | ADB over USB or Wi-Fi, or a serial console | None known |
| SoC and libc | MIPS32r2 (X1600, X2000…) with glibc; ARM also works with a new toolchain target | — |
| Screen | 320×480 portrait (no layout work) | Another size (works, but every screen needs re-layout: §3.3) |
| Free RAM with the player running | ≥ 8 MB | < 5 MB (apps and some features will not fit) |

Players that share the R3 II's software family (for example HiBy's other Linux players such as
the R3 Pro II or the R1, which the Sonix project targets) are the natural candidates. Check
each fact on your own unit; never assume a sibling model is identical.

## 2. What is generic and what is tied to the R3 II

| Layer | Files | Portability |
|---|---|---|
| Shell drawing, widgets, apps, i18n, keyboard | `src/hibyshell.c` and `src/*.inc.c` | Generic C, but laid out for **320×480** (`W`/`H` are compile-time constants) |
| Display shim / compositor | `src/hibymod_disp.c` | Tied to how **this** `hiby_player` draws (`hgl_fb`, `/dev/sa_hgl_dma`, `FBIOPAN_DISPLAY`) and to the panel (`soc_fb.ko frame_num`) |
| Settings API (`'S'`), playlists, EQ/MSEB/PEQ calls | `hibymod_disp.c`, `hibyset.inc.c`, [research_settings_api.md](research_settings_api.md) | Tied to the **exact `hiby_player` binary**: every call is checked against the firmware before use and refuses on a mismatch, so a new binary degrades safely but needs new offsets |
| Stock-screen recognition (home, status bar, volume digits, dialogs) | `shell/home.sig`, `src/digits.h`, `dlgpop.inc.c`, `syspop.inc.c` | Pixel signatures of **this** theme and resolution: re-capture them |
| Theme restyling | `theme/`, `tools/vendor_edits.json` | HiBy's `.view` JSON and PNGs: same idea, new files per model |
| Firmware patching | `tools/hibyos_patcher.py`, `tools/squashfs.py`, `tools/vendor_edits.py`, `tools/make_payload.py` | Generic tools; `vendor_edits.json` is per model and per firmware version |
| Kernel module patches (DAC filters) | `vendor_edits.json`, [research_hidden_firmware.md](research_hidden_firmware.md) | Per DAC chip (ES9219 here) |
| Power, battery, backlight, charger | `src/power.inc.c` (`BL_PATH`, `USB_ONLINE`, battery sysfs) | sysfs paths per model |
| Input | uinput touch clone in the shim, key codes in the shell | Device names and key codes per model |
| Bluetooth, Wi-Fi, headphones | `hibybudsd.c`, `buds*.inc.c`, `wireless.inc.c`, `wpa_cli_fast.c` | BlueZ and wpa_supplicant: mostly generic |
| Networking, OTA, store, sync | `hibynet.c`, `ota*.inc.c`, `store.inc.c`, `hibysync.c` | Generic (OTA needs a per-model payload and `min_firmware`) |
| Companion apps | `desktop/`, `android/` | Generic, plus a per-model firmware recipe |

## 3. The order of work

Each phase ends with a check you can show (a log line, a measurement, a recording). Do not
start the next phase until the current one passes.

### 3.0 Phase 0: read, don't write

1. Download the official firmware for your model and unpack it on the PC
   (`tools/squashfs.py`, the patcher's unpack step). List the rootfs, `hiby_player`, its glibc
   version, the kernel modules (`module_driver/*.sh`), the theme directory and the `.upt`
   layout ([PATCHER.md](PATCHER.md), [INSTALLER.md](INSTALLER.md)).
2. Get a shell (ADB). Record: `/proc/cpuinfo`, `free`, `cat /proc/<player>/status`,
   `/sys/class/graphics/fb0/*`, `cat /proc/bus/input/devices`, the power-supply and backlight
   sysfs trees, `mount`.
3. Prove recovery: reinstall the official `.upt` from the SD card once.
4. Write it all into `docs/devices/<model>.md`. This file is the port's source of truth.

### 3.1 Phase 1: the build and a do-nothing shim

- Add a build target: `zig cc -target mipsel-linux-musleabihf` (static) for ByOS's own
  programs, and `mipsel-linux-gnueabihf.<player glibc>` for the shim, which is loaded into the
  player (`tools/wsl/zbuild_*.sh`, pinned compiler in `tools/wsl/fetch.sh`).
- Build `hibymod_disp.so` with every hook passing through and preload it (`LD_PRELOAD`) by
  hand over ADB. **Check:** the stock interface looks and plays exactly as before, for an hour.

### 3.2 Phase 2: own the panel

- Read [research_display_ownership.md](research_display_ownership.md) and
  [research_60fps.md](research_60fps.md): how the panel is scanned, why drawing into the scanned
  buffer flickers, and how the compositor fixes it.
- Find how your `hiby_player` draws (framebuffer ioctls, DMA device, buffer count) and adapt
  the shim's `FBIOGET_*` lies and `comp_present()`.
- **Check:** `tests/display_sim/display_sim.sh` with your geometry, then on the device
  `tools/ondevice/tour.py` and `scanlog` recordings: 0 torn frames, 0 flashes.

### 3.3 Phase 3: the shell

- Same resolution: build `hibyshell` as is. Another resolution: make `W`/`H` per-model and
  re-lay out screen by screen; the host render tests (`tests/*_render.sh`) show every screen
  on the PC, so you can do most of this without the device.
- Re-capture the pixel signatures (home screen, status bar, volume digits with
  `tools/digit_templates.py`, dialogs).
- Map the touch device and the keys.
- **Check:** the launcher, gestures and Control Center, recorded frame by frame
  (`hibyctl rec`, `tools/recsheet.py`), at the panel's rate with no gaps over 30 ms
  ([UI_GUIDE_FOR_AGENTS.md](UI_GUIDE_FOR_AGENTS.md)).

### 3.4 Phase 4: settings, playback, sound

- Find the settings, playlist and EQ entry points in your `hiby_player` the way
  [research_settings_api.md](research_settings_api.md) and
  [research_play_list.md](research_play_list.md) did, and give the shim's firmware check your
  binary's bytes. Until a call is found, the matching ByOS page opens HiBy's own editor.
- **Check:** `hibysetctl` reads and writes each key; every change is audible or visible.

### 3.5 Phase 5: the rest

Power and battery paths, Bluetooth, Wi-Fi, DAC filters (only with the datasheet of your DAC
chip), the theme (`vendor_edits.json` for your firmware), then the installer, OTA payload and
companion apps. Each feature has its own document in `docs/` with its device test plan.

## 4. Porting with AI agents

ByOS itself was written mostly by AI coding agents, directed by a person who set the goals and
tested every build on the device. What worked:

- **One person owns the device.** Agents may use ADB only on the serial number you give them,
  never on any other device in reach (a tablet on Wi-Fi ADB looks the same to `adb devices`).
  Agents never flash; the person does.
- **Evidence over assumptions.** Every claim about the firmware goes into a `docs/research_*`
  file with the command or disassembly that proves it. The next agent starts from those files.
- **Measure, then change.** Frame recordings, memory (`MemAvailable`), CPU. The quality bar is
  [UI_GUIDE_FOR_AGENTS.md](UI_GUIDE_FOR_AGENTS.md): no task is closed until it is smooth,
  correct in all 13 languages and tested by a finger on the device.
- **Simulate first.** Host render tests, the display simulator and the QEMU harness
  ([VM_SHELL.md](VM_SHELL.md)) let agents work in parallel without the device; the device is
  for the final check.
- **Parallel agents, separate areas.** One branch (or worktree) per area, translation rows in
  per-feature tables (`src/lang/*_tr.inc.c`) so merges don't collide, and a final integration
  pass that builds everything and runs every test.

A starting prompt that worked well for an agent:

```text
You are porting ByOS (github.com/Grohle/hibyos) to the <MODEL>. Read README.md,
docs/PORTING.md, docs/UI_GUIDE_FOR_AGENTS.md and docs/research_display_ownership.md first.
Phase 0 only: unpack the official firmware <FILE> on the PC and, over ADB on the device with
serial <SERIAL> (never any other device, never flash), collect the facts listed in
docs/PORTING.md §3.0 into docs/devices/<model>.md, each with the command that proves it.
Then list, layer by layer (docs/PORTING.md §2), what can be reused as is, what needs new
values and what needs new code, with an estimate. Change nothing on the device.
```

## 5. Licence and credit

ByOS is free for non-commercial use ([LICENSE](../LICENSE)). A port is welcome as a fork or,
better, as a pull request that adds the model next to the R3 II. Keep the licence, credit the
project, and record per-model facts in `docs/devices/`.
