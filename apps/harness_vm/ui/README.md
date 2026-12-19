# ByOS Bench – web UI for the R3 II / R1 emulator harness

A small local web app styled like the ByOS app. It is the front-end for the
QEMU harness in `apps/harness_vm` and **never touches a physical player**: it only
launches QEMU and talks to the guest's `hibyinput` daemon (Malta L1 mode), the
guest's serial log, or QEMU's HMP monitor (`screendump` + QOM properties for the
real-firmware X1600 models).

## What it does

- **Choose the model**: a **Modelo** dropdown selects:
  - `HiBy R3 II (2025) · X1600 · 320×480` – real firmware on the X1600 machine;
  - `HiBy R1 · X1600E · 480×800` – real R1 firmware on the same X1600 machine
    with the R1 panel size and CS43131 body;
  - `Laboratorio L1 · Malta (kernel propio)` – the quick MIPS harness with custom
    kernels, framebuffer and full touch/button injection.
- **Load firmware / kernel**: drag & drop a `.upt` firmware, a `mtd0` SPL dump or
  a `vmlinux`/kernel file (or pick them with the file dialogs). Files are stored
  under `$VM/uploads/` (`firmware/`, `uboot/`, `kernels/`) and stay out of git.
  Local dumps under `~/hiby/orig/` and `~/hiby/bootloader/` are picked up
  automatically for the selected model. Changing the model also drops a
  selected upload named after the other model's firmware (`r3ii_2025.upt` /
  `r1.upt`), so the R1 never boots the R3 II `.upt` by accident.
- **Real X1600 firmware mode**: `nand_image.py` verifies the user's `.upt`
  (MD5 chain), writes `ota:kernel` + `theme:2`, extracts kernel/rootfs, rebuilds
  the rootfs without the ~40 s `cywdhd.sh` Wi-Fi loop (`--skip-cywdhd`), and boots
  the custom QEMU `-M x1600,hiby-model=…` with the real HiBy SPL, stock Linux
  4.4.94 and squashfs rootfs. The DPU panel is 320×480 (R3 II) or 480×800 (R1).
  For R1, the R3 II X1600 `mtd0` dump is offered as a compatible SPL when no
  R1-specific dump exists; see `x1600/R1_HARDWARE.md`.
- **Full stock UI and input** (X1600): stream the real screen via QEMU HMP
  `screendump`. Click = tap and drag = swipe through `/machine touch`
  (CST816S on R1, GT9xx on R3 II, both reporting every 10 ms while touched);
  the side buttons drive the model's real controls: POWER, PREV/NEXT (GPIO),
  PLAY/NEXT/VOL (SADC key ladder) and the R3 II volume wheel (see
  `x1600/README.md`, *Physical controls*). The stock first-run wizard
  (language/region/time zone), main menu, System, About, Wireless/Bluetooth
  toggle, top bar and battery icon are all usable. After ~30 s without input the
  stock UI turns the screen off (dark panel, `vm.display_on: false`, touch
  suspended) until POWER, as on the device.
- **Simulated battery** (X1600): the **Batería simulada** panel sets
  `/machine battery-percent` and `/machine battery-charging`; the stock AXP2101 +
  CW2015 drivers report the new capacity/status and the top-bar battery icon
  updates (the GUI polls every few seconds).
- **Malta L1 lab mode**: memory profile, CPU (`24Kf`/`24KEc`), ZRAM size/on-off,
  a built-in kernel from `$VM/out/`, live `/dev/fb0`, touch and side buttons via
  `hibyinput`, guest shell and MemAvailable/swap telemetry.
- **Live telemetry**: kernel release/uptime, serial log, activity log, snapshot
  button saving PNGs under `$VM/logs/bench/` (`r3ii-`, `r1-` or `malta-`).

The UI never shortcuts firmware checks: in X1600 mode the `.upt` MD5 chain is
verified by `x1600/nand_image.py` before booting, and neither dump nor firmware is
committed to git.

## Run

In WSL/Linux, where QEMU and the harness live:

```bash
python3 apps/harness_vm/ui/bench.py --host 0.0.0.0 --port 8790
# open http://localhost:8790
```

Options:

| Option | Meaning |
|---|---|
| `--vm DIR` | harness directory (default `$HIBY_VM` or `~/hiby/vm`) |
| `--port N` | web UI port (default 8790) |
| `--vm-port N` | TCP port forwarded to guest `hibyinput` (default 5555) |
| `--host IP` | bind address (default 127.0.0.1; use 0.0.0.0 from WSL to open on Windows) |
| `--autostart` | boot the VM immediately with the saved config |

`--skip-cywdhd` needs `unsquashfs`/`mksquashfs` (`squashfs-tools`) in WSL/Linux.
The UI only uses the Python 3 standard library on the server and plain
HTML/CSS/JS in the browser (no Node modules, no external fonts/assets).

## Standalone Windows `.exe` (terminal)

For agents/devs there is also a standalone console executable built with
PyInstaller: `byos-bench.exe` (see `EXE.md`). It embeds the web UI, `bench.py`
and `nand_image.py`, starts the backend inside WSL from the Windows terminal and
adds CLI subcommands (`check`, `status`, `start`, `stop`, `tap`, `snapshot`,
`serial`, `battery`, `api`, ...) on top of the same HTTP API.

```powershell
byos-bench.exe check
byos-bench.exe serve --port 8790 --model r1 --autostart
byos-bench.exe serve --port 8790 --model r1 --firmware C:\dumps\r1.upt --uboot C:\dumps\mtd0.bin --autostart
```

Build it on Windows with `powershell -ExecutionPolicy Bypass -File
apps\harness_vm\ui\build_exe.ps1` (requires `pip install pyinstaller`; output in
`apps\harness_vm\ui\dist\byos-bench.exe`).

## Smoke test

`scripts/bench_smoke.py` starts `bench.py` against a harness, boots it, checks the
frame PNG, exercises input (Malta or X1600 touch + battery API), runs a guest
command in Malta, takes a snapshot and stops:

```bash
python3 apps/harness_vm/scripts/bench_smoke.py --vm ~/hiby/vm --port 8899
# X1600 real firmware models (need the QEMU x1600 machine built and the user's .upt):
python3 apps/harness_vm/scripts/bench_smoke.py --model r3ii_2025 --port 8898 \
    --firmware ~/hiby/orig/r3ii_2025.upt
python3 apps/harness_vm/scripts/bench_smoke.py --model r1 --port 8897 \
    --firmware ~/hiby/orig/r1.upt --uboot ~/hiby/bootloader/mtd0_uboot_r1.bin
```

`scripts/x1600_input_smoke.py --model r3ii_2025|r1 [--port N]` is the X1600 input
regression: wizard to the main menu by taps, swipe and long press, every key of
the model (kernel event + screen change where visible), POWER off/on, refused
keys; PNGs under `$VM/logs/bench/x1600-input-<model>-*.png`, non-zero exit on
failure.

## HTTP API (used by the page)

| Method | Path | Purpose |
|---|---|---|
| GET | `/api/state` | VM status, selected config, models info, kernel/firmware lists, activity (details below) |
| GET | `/api/frame` | current visible screen as PNG (320×480 or 480×800) |
| GET | `/api/serial?tail=N` | tail of the QEMU serial log |
| GET | `/api/stats` | `MemTotal`/`MemAvailable`/swap/kernel/uptime from the guest (Malta) |
| POST | `/api/start`, `/api/stop` | launch / stop QEMU |
| POST | `/api/select` | change model/kernel/profile/cpu/zram/firmware selection |
| POST | `/api/upload?kind=kernel\|firmware\|uboot&name=...` | raw file upload |
| POST | `/api/battery` | set simulated battery `{percent, charging}` (X1600) |
| POST | `/api/input` | `tap`, `down`/`move`/`up`, `swipe`, `key`, `hold` (X1600/Malta), see below |
| POST | `/api/sh` | run a command in the guest (`sh CMD`, Malta only: `vm.guest_shell`) |
| POST | `/api/snapshot` | save current screen to `logs/bench/<model>-*.png` |

`/api/state` fields used by the page besides the selection lists:

- `vm.guest_shell`: `true` only for the Malta lab (hibyinput); `false` on the
  X1600 stock firmware (no guest agent, `/api/sh` refused).
- `vm.display_on` (X1600): `false` while the stock UI has the screen off (dark
  panel, touch suspended until POWER), `true` when on, `null` if unknown or not
  X1600.
- `models[]` / `model_info`: `keys` = canonical keys the model physically has
  (R3 II `POWER PREV PLAY NEXT VOLUP VOLDOWN`, R1 `POWER PLAY NEXT VOLUP VOLDOWN`)
  and `volume` = `"wheel"` (R3 II) or `"keys"` (R1, Malta).

`/api/input` bodies (X1600; coordinates in panel pixels):

| `type` | Fields | Effect |
|---|---|---|
| `tap` | `x`, `y`, `ms` (120, 50..5000) | finger down for `ms` at (x, y) |
| `down` / `move` / `up` | `x`, `y` (not for `up`) | manual gesture; long press = `down`, wait, `up` |
| `swipe` | `x1`, `y1`, `x2`, `y2`, `ms` (250), `steps` (12) | drag |
| `key` | `key`, `mode` `click`\|`down`\|`up` | press/release a physical key; on the R3 II wheel `VOLUP`/`VOLDOWN` turn one detent (`up` is a no-op) |
| `hold` | `key`, `ms` (1500, 100..10000) | key held for `ms`; the wheel turns one detent per 150 ms |

Key names: `POWER`, `PREV`, `NEXT`, `PLAY`, `VOLUP`, `VOLDOWN`, and the aliases
`PREVIOUSSONG`, `NEXTSONG`, `PLAYPAUSE`, `VOLUMEUP`, `VOLUMEDOWN`. A key the
model does not have (e.g. `PREV` on the R1) gets HTTP 400 naming the model and
its keys. Tap/swipe/down results note `[pantalla apagada …]` when the panel is
off.
