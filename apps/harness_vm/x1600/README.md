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
4. injectable touch (CST816S on R1, GT9xx on R3 II), power key, and simulated
   battery percentage / charging state (AXP2101 + CW2015) exposed by the bench;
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

## Status (2026-12-17)

Implemented and verified in WSL:

| Piece | State |
|---|---|
| CPU | `XBurst1` (PRId `00d00100`, 16 KiB L1, 16 KiB SRAM model) |
| RAM | 64 MiB at `0x0`; kernel sees `Memory: 55664K/65536K` |
| SPL | real HiBy SPL (`U-Boot SPL 2013.07-g3fccbcd`) runs from DDR at `0x80001000`; 16-bit SPL length, bootargs marker substituted to `mem=64M@0x0` |
| CPM/CGU | X1600 PLL_A APLL/MPLL and EPLL (`0x18`), divider/clock ready bits; kernel logs APLL 1104 MHz, MPLL 1400 MHz, CPU 1104 MHz, L2 552 MHz, AHB 280 MHz, APB 140 MHz |
| DDR | Inno PHY calibration polls completed; SPL prints `ddr calib finish` |
| INTC / OST / TCU / RTC / GPIO / UART | 64-source INTC, OST IP4 clocksource, TCU watchdog, RTC; UART2 console (`ttyS2`) wired to `-serial`; UART IRQs 47..44 |
| GPIO | 4 ports at stride `0x100` (PZ shadow at `0x700`), X1600 `EDG` both-edge bit, and the vendor 4.4 unmasked-pin IRQ convention (`MSK=0`) so touch and key IRQs work |
| SFC + NAND | SFC v2, Winbond W25N01GV SPI NAND (`EF AA 21`), 2048+64, 1024×128 KiB blocks; partition table parsed from the mtd0 dump; `ota:` and `theme:N` at mtd5+0x20000 |
| Rootfs | stock squashfs mounts read-only; optional `--skip-cywdhd` rebuilds the rootfs without the ~40 s missing-BCM4343 Wi-Fi loop for emulator UI bring-up (requires `squashfs-tools`) |
| Display | X1600 DPU (`ingenic-dpu`) sized by `hiby-model`: 320×480 (R3 II) or 480×800 (R1); stock boot logo and full stock UI render, dumped via QEMU HMP `screendump` |
| PDMA | stride mode (`DCM_STDE`): `DTC` high byte = sub-block count, low 16 bits = scanline bytes, `DSD` = stride deltas; needed for HGL scanout without corrupting the framebuffer |
| I2C touch | `hiby-touch` CST816S model (R1, I2C1 `0x15`, INT PA16) and `hiby-gt9xx` model (R3 II, I2C1 `0x14`, INT PA16), both with pulse INT; `/machine touch-x`, `touch-y`, `touch-down` properties can be set over HMP/QMP from the bench |
| I2C PMIC | `hiby-axp2101` (I2C0 `0x34`) and `hiby-cw2015` (I2C0 `0x62`) stubs; stock drivers probe successfully and expose `battery` capacity/status, `ac`/`usb` online; `/machine battery-percent` (0..100) and `battery-charging` (0/1) update the top-bar battery icon/charging state (polled by the UI) |
| Input | touch taps/swipes and POWER key (PC31 active-low via `/machine/gpio pc`) injectable from the bench; other side/ADC keys are next |
| Audio / codec | X1600 AIC and sound-card probe map; CS43131/ES9219 codec UI/mixer controls appear in the stock UI; actual PCM/I2S audio is not modelled yet; Wi-Fi/BT radio chips are not modelled (the stock Bluetooth toggle updates its UI state and top-bar icon) |
| Wi-Fi | optional fast-boot skips `cywdhd.sh`; missing BCM4343 SDIO radio is not modelled yet |
| Recovery | SD/MMC is present (`ingenic-msc`); `.upt`/stock recovery flashing test is L2 M3 |

## Tools

| File | Purpose |
|---|---|
| `nand_image.py` | raw SPI NAND image with `--model r3ii_2025\|r1`, layout parsed from the `mtd0` dump's table at `0x5800` (fallback R3 II table), `--ota kernel\|kernel2`, `--theme N` written as `theme:N` at `ota+0x20000`, `--skip-cywdhd` (rebuild rootfs without the stock Wi-Fi loop), and `--upt FILE` extracting the MD5-verified `xImage` + `rootfs.squashfs` (pure stdlib ISO 9660/Rock Ridge reader) |
| `qemu/0001-ingenic-x1600-hiby-r3ii-machine.patch` | base X1600 machine: XBurst1 CPU, CPM/CGU, DDR calibration, UART2 console, IRQ map, SFC v2, SADC, DPU/screendump, HiBy SPL boot |
| `qemu/0002-ingenic-x1600-touch-pmic-gpio-pdma.patch` | PDMA stride mode, GPIO X1600 stride/EDG/unmasked IRQ fixes, CST816S + GT9xx touch models, AXP2101 + CW2015 stubs, `/machine` touch/battery properties |
| `../scripts/build_qemu_x1600.sh` | clones QEMU 10.2.0 + OpenIPC/qemu-bench (pinned `bfe4e0689f4d…`), applies 0001 + 0002 and builds `$VM/x1600/qemu-system-mipsel` |
| `../scripts/run_x1600.sh` | launches `-M x1600,flash-file=…,hiby-model=…` with a NAND image, serial log and optional HMP monitor socket |
| `../scripts/x1600_smoke.sh` | builds a NAND image from the user's dumps/`.upt` and asserts SPL → stock kernel → NAND/rootfs → display init for `MODEL=r3ii_2025` (default) or `MODEL=r1` |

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

On X1600 models the screen is interactive (tap/drag → `/machine touch-*` via
HMP), the POWER side button presses PC31, and the **Batería simulada** panel
sets `/machine battery-percent` / `battery-charging` live; the stock top-bar
battery icon updates after the GUI poll. The stock Bluetooth toggle updates its
UI state/top-bar icon, while actual Wi-Fi/BT radio and PCM audio are not
modelled yet.

```bash
python3 apps/harness_vm/scripts/bench_smoke.py --model r3ii_2025 \
    --firmware ~/hiby/orig/r3ii_2025.upt
python3 apps/harness_vm/scripts/bench_smoke.py --model r1 \
    --firmware ~/hiby/orig/r1.upt --uboot ~/hiby/bootloader/mtd0_uboot_r1.bin
```

## X1600 MMIO map used

| Device | Base | Notes |
|---|---:|---|
| CPM / CGU | `0x10000000` | PLLs APLL `0x10`, MPLL `0x14`, EPLL `0x18`; LCD/power regs |
| INTC | `0x10001000` | 64 sources → CPU IP2 |
| TCU / watchdog | `0x10002000` | `ingenic-tcu` XBurst1 path |
| RTC | `0x10003000` | IRQ 32 |
| GPIO | `0x10010000` | 4 ports, stride `0x100`, PZ shadow `0x700`, IRQs 17..14 |
| UART0..3 | `0x10030000`+`0x1000` | console UART2 `ttyS2` IRQ 45; UART0/1/3 IRQs 47/46/44 |
| I2C0/1 | `0x10050000`/`0x10051000` | IRQs 61/60; I2C0 AXP2101 `0x34` + CW2015 `0x62`; I2C1 CST816S `0x15` (R1) or GT9xx `0x14` (R3 II) |
| SADC | `0x10070000` | IRQ 11; idle value 0 so the SPL does not pick `kernel2` (R1 Volume Up recovery reads channel 0 at 1.65 V) |
| OST | `0x12000000` | IP4 clocksource |
| DPU | `0x13050000` | X1600 DPU register map, IRQ 31, 320×480 or 480×800 |
| SFC | `0x13440000` | SFC v2 + SPI NAND |
| PDMA | `0x13420000` | IRQ 3, including stride mode |
| MSC0/1 | `0x13450000`/`0x13460000` | jz4780 MMC |
| USB OTG | `0x13500000` | skipped in M1/M2 (DWC2 model not wired for HiBy device role) |
| EFUSE/HARB | `0x13540000`/`0x13000000` | blank fuses, SoC ID |

## Next milestones

- **M4 finish**: model the remaining ADC/ring keys, Wi-Fi/BT radios (or a
  fast-failing SDIO stub + Bluetooth adapter) and CS43131/ES9219 I2C + I2S/AIC
  PCM path for a true codec/connection simulation.
- **M3 recovery**: user `.upt` on an emulated SD card with stock `kernel2` /
  `rootfs2` recovery, `ota:kernel2` selection, flashing/rollback tests.
- **M5 power**: AXP2101 regulators, charger interrupts, watchdog/suspend.
