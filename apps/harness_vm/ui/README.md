# ByOS Bench — web UI for the R3 II / R1 emulator harness

A small local web app styled like the ByOS app. It is the front-end for the
QEMU harness in `apps/harness_vm` and **never touches a physical player**: it only
launches QEMU and talks to the guest's `hibyinput` daemon (Malta L1 mode) or QEMU's
DPU `screendump` (X1600 real-firmware models).

## What it does

- **Choose the model**: a **Modelo** dropdown selects:
  - `HiBy R3 II (2025) · X1600 · 320×480` — real firmware on the X1600 machine;
  - `HiBy R1 · X1600E · 480×800` — real R1 firmware on the same X1600 machine
    with the R1 panel size and 5-key/touch body (CS43131, no balanced port);
  - `Laboratorio L1 · Malta (kernel propio)` — the quick MIPS harness with custom
    kernels, framebuffer and full touch/button injection.
- **Load firmware / kernel**: drag & drop a `.upt` firmware, a `mtd0` SPL dump or
  a `vmlinux`/kernel file (or pick them with the file dialogs). Files are stored
  under `$VM/uploads/` (`firmware/`, `uboot/`, `kernels/`) and stay out of git.
  Local dumps under `~/hiby/orig/` and `~/hiby/bootloader/` are picked up
  automatically for the selected model.
- **Choose the boot configuration** (Malta L1): memory profile (`own`, `real`,
  `coexist`, `solo`, `none`), CPU (`24Kf` / `24KEc`), ZRAM size/on-off and a
  built-in kernel from `$VM/out/` (6.1.192 or Letux 7.4). It launches
  `$VM/run_vm.sh` with those options and shows the serial log.
- **Real device simulation** (Malta): a HiBy R3 II (2025) body with a live
  320×480 screen streamed from `/dev/fb0`. The screen is interactive: click = tap,
  drag = swipe. The physical buttons are wired to the same evdev codes as the real
  player: right side **Power** (press; hold for long press), **Anterior**,
  **Play/Pause**, **Siguiente**; left side **Vol +**, **Vol −**.
- **Live telemetry**: kernel release/uptime, `MemAvailable`/`MemTotal` bar,
  swap/zram usage, serial log, activity log and a one-line guest shell.
- **Capture**: saves the current screen as PNG under `$VM/logs/bench/` and
  downloads it to the browser (prefix `r3ii-`, `r1-` or `malta-`).

**X1600 mode (real firmware)**: for `r3ii_2025` or `r1`, load the matching `.upt`
firmware and `mtd0` SPL dump (the R1 uses its own `mtd0` dump; local
`mtd0_uboot_r1.bin`-style names and `r1.upt` are detected automatically). **Arrancar**
builds a NAND image from the user's own files (MD5-verified extraction), boots the
custom QEMU `-M x1600,hiby-model=…` machine with the real HiBy SPL, stock Linux
4.4.94 and squashfs rootfs, sets the DPU to 320×480 (R3 II) or 480×800 (R1), streams
the real screen via QEMU's HMP `screendump`, and shows the serial boot log. The
R1 device frame has the R1 aspect, 5 keys and single-ended PO. Touch/physical-button
injection for X1600 is still a later milestone (M4); Malta L1 mode provides it
already.

The UI never shortcuts firmware checks: in X1600 mode the firmware/MD5 chain is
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

Use a harness prepared with the ByOS shell (`~/hiby/vm_store`, see
`docs/VM_SHELL.md`) to see the real ByOS launcher on the virtual screen instead of
the blank framebuffer of the base rootfs:

```bash
HIBY_VM=~/hiby/vm_store python3 apps/harness_vm/ui/bench.py --host 0.0.0.0 --port 8790
```

The UI only uses the Python 3 standard library on the server and plain HTML/CSS/JS
in the browser (no Node modules, no external fonts/assets).

## Smoke test

`scripts/bench_smoke.py` starts `bench.py` against a harness, boots it, checks the
frame PNG, sends a tap and keys (Malta), runs a guest command, takes a snapshot and
stops:

```bash
python3 apps/harness_vm/scripts/bench_smoke.py --vm ~/hiby/vm --port 8899
# X1600 real firmware models (need the QEMU x1600 machine built and the user's .upt):
python3 apps/harness_vm/scripts/bench_smoke.py --model r3ii_2025 --port 8898 \
    --firmware ~/hiby/orig/r3ii_2025.upt
python3 apps/harness_vm/scripts/bench_smoke.py --model r1 --port 8897 \
    --firmware ~/hiby/orig/r1.upt --uboot ~/hiby/bootloader/mtd0_uboot_r1.bin
```

## HTTP API (used by the page)

| Method | Path | Purpose |
|---|---|---|
| GET | `/api/state` | VM status, selected config, models info, kernel/firmware lists, activity |
| GET | `/api/frame` | current visible screen as PNG (320×480 or 480×800) |
| GET | `/api/serial?tail=N` | tail of the QEMU serial log |
| GET | `/api/stats` | `MemTotal`/`MemAvailable`/swap/kernel/uptime from the guest (Malta) |
| POST | `/api/start`, `/api/stop` | launch / stop QEMU |
| POST | `/api/select` | change model/kernel/profile/cpu/zram/firmware selection |
| POST | `/api/upload?kind=kernel\|firmware\|uboot&name=...` | raw file upload |
| POST | `/api/input` | `tap`, `down`/`move`/`up`, `swipe`, `key`, `hold` (Malta) |
| POST | `/api/sh` | run a command in the guest (`sh CMD`, Malta) |
| POST | `/api/snapshot` | save current screen to `logs/bench/<model>-*.png` |
