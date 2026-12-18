# X1600 / HiBy R3 II (2025) + HiBy R1 QEMU machine (L2)

A custom QEMU 10.2 machine `-M x1600` that runs the **real** HiBy R3 II (2025)
and HiBy R1 boot chains and stock user interface without touching a device:

1. real `mtd0` U-Boot SPL from the user's own dump, booted from the emulated SFC
   SPI NAND with the exact partition table and `ota:kernel`/`ota:kernel2` plus
   `theme:2` flag;
2. real stock Linux 4.4.94 (`xImage`, decompresses itself), 64 MiB RAM, X1600
   clocks/DDR/OST/INTC/TCU watchdog, 7 MTD partitions, squashfs rootfs;
3. userspace init from the stock rootfs, the real `hiby_player` and the stock
   UI (language/region/time-zone first-run wizard, main menu, top bar, System,
   About, Wireless/Bluetooth, battery indicator, etc.) on the real DPU
   (320×480 on R3 II, 480×800 on R1);
4. injectable touch (CST816S on R1, GT9xx on R3 II), every physical key (POWER,
   PREV/NEXT GPIO keys, the SADC key ladder, the R3 II volume wheel), and
   simulated battery percentage / charging state (AXP2101 + CW2015) exposed by
   the bench;
5. the stock recovery slot / `.upt` path is the next milestone.

No HiBy firmware or decompiled code is stored in this repository. Dumps and
`.upt` files stay outside git and are supplied to the tools at run time.

## Models

| Model | QEMU machine | SoC | RAM | Display | DAC | NAND | SPL boot |
|---|---|---|---|---|---|---|---|
| `r3ii_2025` – HiBy R3 II (2025) | `x1600,hiby-model=r3ii_2025` | X1600 | 64 MiB | 320×480 RGB565 | ES9219 | 128 MiB W25N01GV | HiBy U-Boot SPL |
| `r1` – HiBy R1 | `x1600,hiby-model=r1` | X1600E | 64 MiB | 480×800 RGB565 | CS43131 | 128 MiB W25N01GV | HiBy U-Boot SPL (falcon) |

Both share the same XBurst1 core, clocks/DDR, INTC/OST/TCU/UART/SFC, 1 Gbit
Winbond W25N01GV SPI NAND and base partition layout (uboot 512 KiB, kernel 5 MiB,
rootfs 45 MiB, kernel2 5 MiB, rootfs2 24 MiB, ota 512 KiB; the R3 II sample flash
ends with 48 MiB userdata). `nand_image.py` reads the authoritative offsets/sizes
from the supplied `mtd0` dump's `nand` table at `0x5800`, so per-model differences
in the tail (e.g. R1's hidden 3 MiB area) are honoured automatically. The machine's
`hiby-model` property selects the DPU panel size and the touch controller:
CST816S at I2C1 `0x15` for R1 (`cst8xx_touch.ko`) or GT9xx at I2C1 `0x14` for the
R3 II (`gt9xx_touch.ko`).  R1 can boot from its `.upt` plus any compatible X1600
`mtd0` SPL dump (the R3 II dump works because both use the same SPL/partition
table); see [R1_HARDWARE.md](R1_HARDWARE.md) for the full R1 hardware/firmware
inventory and driver parameters.

## Status (2026-12-18)

Implemented and verified in WSL:

| Piece | State |
|---|---|
| CPU | `XBurst1` (PRId `00d00100`, 16 KiB L1, 16 KiB SRAM model) |
| RAM | 64 MiB at `0x0`; kernel sees `Memory: 55664K/65536K` |
| SPL | real HiBy SPL (`U-Boot SPL 2013.07-g3fccbcd`) runs from DDR at `0x80001000`; 16-bit SPL length, bootargs marker substituted to `mem=64M@0x0` |
| CPM/CGU | X1600 PLL_A APLL/MPLL and EPLL (`0x18`), divider/clock ready bits; kernel logs APLL 1104 MHz, MPLL 1400 MHz, CPU 1104 MHz, L2 552 MHz, AHB 280 MHz, APB 140 MHz |
| DDR | Inno PHY calibration polls completed; SPL prints `ddr calib finish` |
| INTC / OST / TCU / RTC / GPIO / UART | 64-source INTC, OST IP4 clocksource, TCU watchdog, RTC; UART2 console (`ttyS2`) wired to `-serial`; UART IRQs 47..44 |
| GPIO | 4 ports at stride `0x100` (PZ shadow at `0x700`), X1600 `EDG` both-edge bit; a pin unmasked with `INT=0` (vendor 4.4 irqchip) latches only its own edges, never a level, so device-function pins cannot raise an interrupt nobody owns |
| SFC + NAND | SFC v2, Winbond W25N01GV SPI NAND (`EF AA 21`), 2048+64, 1024×128 KiB blocks; partition table parsed from the mtd0 dump; `ota:` and `theme:N` at mtd5+0x20000 |
| Rootfs | stock squashfs mounts read-only; optional `--skip-cywdhd` rebuilds the rootfs without the ~40 s missing-BCM4343 Wi-Fi loop for emulator UI bring-up (requires `squashfs-tools`) |
| Display | X1600 DPU (`ingenic-dpu`) sized by `hiby-model`: 320×480 (R3 II) or 480×800 (R1); stock boot logo and full stock UI render, dumped via QEMU HMP `screendump`. When the driver stops the DPU (stock screen-off, ~30 s idle) the panel goes dark; `/machine/dpu panel-on` reports it |
| PDMA | stride mode (`DCM_STDE`): `DTC` high byte = sub-block count, low 16 bits = scanline bytes, `DSD` = stride deltas; needed for HGL scanout without corrupting the framebuffer |
| I2C touch | `hiby-touch` CST816S model (R1, I2C1 `0x15`, INT PA16) and `hiby-gt9xx` model (R3 II, I2C1 `0x14`, INT PA16). Both report every 10 ms while touched, like the chips; the GT9xx follows the `0x814E` buffer-status handshake. `/machine touch` = `"X,Y,DOWN"` (atomic) or `touch-x`, `touch-y`, `touch-down` |
| I2C PMIC | `hiby-axp2101` (I2C0 `0x34`) and `hiby-cw2015` (I2C0 `0x62`) stubs; stock drivers probe successfully and expose `battery` capacity/status, `ac`/`usb` online; `/machine battery-percent` (0..100) and `battery-charging` (0/1) update the top-bar battery icon/charging state (polled by the UI) |
| Input | touch (tap, long press, swipe) and every physical control, see [Physical controls](#physical-controls); verified to reach the stock kernel (`getevent`) and UI on both models by `scripts/x1600_input_smoke.py` |
| Audio / codec | X1600 AIC and sound-card probe map; CS43131/ES9219 codec UI/mixer controls appear in the stock UI; actual PCM/I2S audio is not modelled yet |
| Bluetooth | `hiby-bthci`: a minimal HCI controller (internal chardev) on UART0/`ttyS0`, used when no `-serial` is given for UART0. It answers the stock `brcm_patchram_plus` handshake (Broadcom vendor commands, `.hcd` download) and the kernel `hci_uart`/H4 BR/EDR init, so `hci0` comes up (`hciconfig`: UP RUNNING, bluetoothd adapter Powered) and the bluez-tools no longer abort in a loop (`adapter_get_properties` assertions, previously flooding the serial log). No radio: inquiries complete with no devices, no connections, no LE, no audio |
| Wi-Fi | optional fast-boot skips `cywdhd.sh`; missing BCM4343 SDIO radio is not modelled yet |
| Recovery | SD/MMC is present (`ingenic-msc`); `.upt`/stock recovery flashing test is L2 M3 |

## Tools

| File | Purpose |
|---|---|
| `nand_image.py` | raw SPI NAND image with `--model r3ii_2025\|r1`, layout parsed from the `mtd0` dump's table at `0x5800` (fallback R3 II table), `--ota kernel\|kernel2`, `--theme N` written as `theme:N` at `ota+0x20000`, `--skip-cywdhd` (rebuild rootfs without the stock Wi-Fi loop), and `--upt FILE` extracting the MD5-verified `xImage` + `rootfs.squashfs` (pure stdlib ISO 9660/Rock Ridge reader) |
| `qemu/0001-ingenic-x1600-hiby-r3ii-machine.patch` | base X1600 machine: XBurst1 CPU, CPM/CGU, DDR calibration, UART2 console, IRQ map, SFC v2, SADC, DPU/screendump, HiBy SPL boot |
| `qemu/0002-ingenic-x1600-touch-pmic-gpio-pdma.patch` | PDMA stride mode, GPIO X1600 stride/EDG/unmasked IRQ fixes, CST816S + GT9xx touch models, AXP2101 + CW2015 stubs, `/machine` touch/battery properties |
| `qemu/0003-ingenic-x1600-input-fidelity.patch` | continuous 10 ms touch reports (GT9xx `0x814E` handshake), GPIO unmasked-pin fix, physical controls on `/machine` (`key-power`, `key-prev`/`key-next`, `adc-ch0-mv`, `wheel-steps`, atomic `touch`), dark DPU panel on screen-off (`panel-on`), minimal Bluetooth HCI on UART0 (`hiby-bthci`) |
| `../scripts/build_qemu_x1600.sh` | clones QEMU 10.2.0 + OpenIPC/qemu-bench (pinned `bfe4e0689f4d…`), applies 0001 + 0002 (+ 0003, also on trees prepared before it existed) and builds `$VM/x1600/qemu-system-mipsel` |
| `../scripts/run_x1600.sh` | launches `-M x1600,flash-file=…,hiby-model=…` with a NAND image, serial log and optional HMP monitor socket |
| `../scripts/x1600_smoke.sh` | builds a NAND image from the user's dumps/`.upt` and asserts SPL → stock kernel → NAND/rootfs → display init for `MODEL=r3ii_2025` (default) or `MODEL=r1` |
| `../scripts/x1600_input_smoke.py` | input regression through the bench API: boots a model, walks the first-run wizard to the main menu by taps, swipe/long press, every key (kernel event via the stock `getevent` + screen change where visible), POWER off/on; PNGs under `$VM/logs/bench/x1600-input-<model>-*` |

## Build and run (WSL/Linux, no root)

```bash
# once
bash apps/harness_vm/scripts/build_qemu_x1600.sh

# smoke test with the user's own files
UBOOT=$HOME/hiby/bootloader/mtd0_uboot.bin \
UPT=$HOME/hiby/orig/r3ii_2025.upt \
bash apps/harness_vm/scripts/x1600_smoke.sh

# R1: use your R1 mtd0 dump and r1.upt (defaults look for ~/hiby/orig/r1.upt)
MODEL=r1 UBOOT=$HOME/hiby/bootloader/mtd0_uboot_r1.bin \
UPT=$HOME/hiby/orig/r1.upt \
bash apps/harness_vm/scripts/x1600_smoke.sh

# manual UI run (fast boot, theme 2)
python3 apps/harness_vm/x1600/nand_image.py \
    --out $HOME/hiby/vm/x1600/nand-r1.bin --model r1 --ota kernel \
    --theme 2 --skip-cywdhd \
    --uboot $HOME/hiby/bootloader/mtd0_uboot.bin \
    --upt $HOME/hiby/orig/r1.upt
bash apps/harness_vm/scripts/run_x1600.sh \
    --flash $HOME/hiby/vm/x1600/nand-r1.bin --model r1 \
    --monitor unix:/tmp/r1-mon.sock,server,nowait
```

The smoke test expects serial lines `U-Boot SPL 2013.07`, stock
`Linux version 4.4.94`, `Starting mdev` / `Starting display` and
`Finish display`. In quiet mode kernel info messages are suppressed (as on the
device); a debug copy of `mtd0` with `quiet` → `debug` can be used for full
kernel logs.

## ByOS Bench UI

The local web UI (`apps/harness_vm/ui/bench.py`) has a **Modelo** selector:
`HiBy R3 II (2025) · X1600 · 320×480`, `HiBy R1 · X1600E · 480×800` and
`Laboratorio L1 · Malta`. In the two X1600 models it loads the matching `.upt`
firmware and `mtd0` SPL dump (local dumps under `~/hiby/orig/` and
`~/hiby/bootloader/` are detected automatically, or upload them) and builds the
NAND image with `--theme 2 --skip-cywdhd`. Press **Arrancar** and the virtual
device shows the real firmware screen at the model's resolution via QEMU's HMP
`screendump` while the serial log streams the boot.

On X1600 models the screen is interactive (tap/drag → `/machine touch` via
HMP), the side buttons drive the model's real controls (below), and the
**Batería simulada** panel sets `/machine battery-percent` / `battery-charging`
live; the stock top-bar battery icon updates after the GUI poll. Bluetooth has
a controller-only `hci0` (no radio, no devices found); Wi-Fi radio and PCM audio
are not modelled yet.

**Screen-off.** Like the device, the stock UI turns the screen off after ~30 s
without input: backlight 0, DPU stopped and the touch driver suspended (GT9xx:
IRQ freed until resume). The DPU model then shows a dark panel and
`/api/state` reports `vm.display_on: false`; taps do nothing until POWER is
pressed (as on the device). The stock UI also ignores touches for roughly the
first 2 s after waking.

## Physical controls

From the stock `module_driver/*.sh` parameters of each rootfs; the QEMU machine
(patch 0003) exposes them as `/machine` properties and the bench maps the key
names of `POST /api/input` onto them:

| Key (`/api/input`) | R3 II (2025) | R1 |
|---|---|---|
| `POWER` | PC31 active low → `KEY_POWER` 116 (`key-power`) | same |
| `PREV` (`PREVIOUSSONG`) | PC28 active high → `KEY_PREVIOUSSONG` 165 (`key-prev`) | — (HTTP 400) |
| `NEXT` (`NEXTSONG`) | SADC ch0 2150 mV → 163 (`keyboard_adc`) | PC28 active high → `KEY_NEXTSONG` 163 (`key-next`) |
| `PLAY` (`PLAYPAUSE`) | SADC ch0 0 mV → 164 | SADC ch0 0 mV → 164 (`keyboard_adc_multifunc`) |
| `VOLUP` (`VOLUMEUP`) | wheel one detent `wheel-steps -1` → `KEY_RIGHT` 106 | SADC ch0 1650 mV → `KEY_VOLUMEUP` 115 |
| `VOLDOWN` (`VOLUMEDOWN`) | wheel one detent `wheel-steps +1` → `KEY_LEFT` 105 | SADC ch0 1000 mV → `KEY_VOLUMEDOWN` 114 |

- SADC ch0 (`adc-ch0-mv`, 0..3300, vref 3300 mV, deviation ±100 mV) idles at
  3300 mV, the drivers' `adc_init_value`; a key holds its level while pressed.
  The drivers poll every 100 ms, so a click holds an ADC key 300 ms.
- PC28 idles low (active-high key). The wheel is a quadrature ring
  (`keyboard_ring`: ring1 PC25, ring2 PB21, both edges); one detent is the
  4-edge sequence 10,00,01,11 (+) or 01,00,10,11 (−) from rest 11, 8 ms per
  edge and 100 ms between detents (the stock UI drops faster detents).
- Verified (stock `getevent` on the serial console + screen):
  `scripts/x1600_input_smoke.py`; on both models the volume keys/wheel change the
  volume bar, POWER blanks and wakes the panel, the others reach the kernel
  input devices (`md-gpio-keys`, `jz adc keyboard`, `sa-ring-keys`).

`/machine` properties (HMP `qom-set /machine <prop> <value>`): `touch`
(`"X,Y,DOWN"`), `touch-x`/`touch-y`/`touch-down`, `key-power`, `key-prev` (R3 II),
`key-next` (R1), `adc-ch0-mv`, `wheel-steps` (R3 II; write ±n detents, read =
detents still queued), `battery-percent`, `battery-charging`;
`/machine/dpu panel-on` (read only). A control the model lacks is refused with an
error naming the model.

```bash
python3 apps/harness_vm/scripts/bench_smoke.py --model r3ii_2025 \
    --firmware ~/hiby/orig/r3ii_2025.upt
python3 apps/harness_vm/scripts/bench_smoke.py --model r1 \
    --firmware ~/hiby/orig/r1.upt --uboot ~/hiby/bootloader/mtd0_uboot_r1.bin
# input regression (wizard by taps, gestures, every key), ~80 s per model
python3 apps/harness_vm/scripts/x1600_input_smoke.py --model r3ii_2025
python3 apps/harness_vm/scripts/x1600_input_smoke.py --model r1
```

The bench starts QEMU with the UART2 console on a chardev that both writes the
serial log and listens on `$VM/logs/bench/x1600-serial.sock` (the stock inittab
runs a root shell on the console); the input regression uses it only to start
the stock `getevent`, whose output then appears in `/api/serial`.

## X1600 MMIO map used

| Device | Base | Notes |
|---|---:|---|
| CPM / CGU | `0x10000000` | PLLs APLL `0x10`, MPLL `0x14`, EPLL `0x18`; LCD/power regs |
| INTC | `0x10001000` | 64 sources → CPU IP2 |
| TCU / watchdog | `0x10002000` | `ingenic-tcu` XBurst1 path |
| RTC | `0x10003000` | IRQ 32 |
| GPIO | `0x10010000` | 4 ports, stride `0x100`, PZ shadow `0x700`, IRQs 17..14 |
| UART0..3 | `0x10030000`+`0x1000` | console UART2 `ttyS2` IRQ 45; UART0/1/3 IRQs 47/46/44; UART0 = Bluetooth HCI (`hiby-bthci`) |
| I2C0/1 | `0x10050000`/`0x10051000` | IRQs 61/60; I2C0 AXP2101 `0x34` + CW2015 `0x62`; I2C1 CST816S `0x15` (R1) or GT9xx `0x14` (R3 II) |
| SADC | `0x10070000` | IRQ 11; ch0 (key ladder) idles at 3300 mV = the stock `adc_init_value` (no key); other channels 0. Not mid-scale: the SPL picks `kernel2` for the R1 Volume Up recovery combo (ch0 at 1.65 V) |
| OST | `0x12000000` | IP4 clocksource |
| DPU | `0x13050000` | X1600 DPU register map, IRQ 31, 320×480 or 480×800 |
| SFC | `0x13440000` | SFC v2 + SPI NAND |
| PDMA | `0x13420000` | IRQ 3, including stride mode |
| MSC0/1 | `0x13450000`/`0x13460000` | jz4780 MMC |
| USB OTG | `0x13500000` | skipped in M1/M2 (DWC2 model not wired for HiBy device role) |
| EFUSE/HARB | `0x13540000`/`0x13000000` | blank fuses, SoC ID |

## Next milestones

- **M4 finish**: Wi-Fi radio (or a fast-failing SDIO stub), headset/earpods
  ADC channels 1/2, Bluetooth beyond the controller-only HCI (inquiry results,
  connections, A2DP), and CS43131/ES9219 I2C + I2S/AIC PCM path for a true
  codec/connection simulation.
- **M3 recovery**: user `.upt` on an emulated SD card with stock `kernel2` /
  `rootfs2` recovery, `ota:kernel2` selection, flashing/rollback tests.
- **M5 power**: AXP2101 regulators, charger interrupts, watchdog/suspend.
