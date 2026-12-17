# X1600 / HiBy R3 II (2025) + HiBy R1 QEMU machine (L2)

A custom QEMU 10.2 machine `-M x1600` that runs the **real** HiBy R3 II (2025)
and HiBy R1 boot chains without touching a device:

1. real `mtd0` U-Boot SPL from the user's own dump, booted from the emulated SFC
   SPI NAND with the exact partition table and `ota:kernel`/`ota:kernel2` flag;
2. real stock Linux 4.4.94 (`xImage`, decompresses itself), 64 MiB RAM, X1600
   clocks/DDR/OST/INTC/TCU watchdog, 7 MTD partitions, squashfs rootfs;
3. userspace init from the stock rootfs and the real DPU boot screen
   (320×480 on R3 II, 480×800 on R1);
4. the stock recovery slot / `.upt` path is the next milestone.

No HiBy firmware or decompiled code is stored in this repository. Dumps and
`.upt` files stay outside git and are supplied to the tools at run time.

## Models

| Model | QEMU machine | SoC | RAM | Display | DAC | NAND | SPL boot |
|---|---|---|---|---|---|---|---|
| `r3ii_2025` — HiBy R3 II (2025) | `x1600,hiby-model=r3ii_2025` | X1600 | 64 MiB | 320×480 RGB565 | ES9219 | 128 MiB W25N01GV | HiBy U-Boot SPL |
| `r1` — HiBy R1 | `x1600,hiby-model=r1` | X1600E | 64 MiB | 480×800 RGB565 | CS43131 | 128 MiB W25N01GV | HiBy U-Boot SPL (falcon) |

Both share the same XBurst1 core, clocks/DDR, INTC/OST/TCU/UART/SFC, 1 Gbit
Winbond W25N01GV SPI NAND and base partition layout (uboot 512 KiB, kernel 5 MiB,
rootfs 45 MiB, kernel2 5 MiB, rootfs2 24 MiB, ota 512 KiB; the R3 II sample flash
ends with 48 MiB userdata). `nand_image.py` reads the authoritative offsets/sizes
from the supplied `mtd0` dump's `nand` table at `0x5800`, so per-model differences
in the tail (e.g. R1's hidden 3 MiB area) are honoured automatically. The machine's
`hiby-model` property selects the DPU panel size for `-M x1600`; R1-specific
hardware on the real board (AXP2101, CW2015, CS43131, CST816S touch, GPIO/ADC keys,
LG35583 panel) is being modelled in the next milestones.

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
| SFC + NAND | SFC v2, Winbond W25N01GV SPI NAND (`EF AA 21`), 2048+64, 1024×128 KiB blocks; partition table read from the mtd0 dump, kernel creates the MTD partitions (`uboot`, `kernel`, `rootfs`, `kernel2`, `rootfs2`, `ota`, `userdata`) |
| Rootfs | stock squashfs mounts read-only on `/dev/mtdblock_bbt_ro2`; `/linuxrc` reaches `Starting mdev`, `Starting display`, `Finish display` |
| Display | X1600 DPU (`ingenic-dpu`) sized by `hiby-model`: 320×480 (R3 II) or 480×800 (R1); stock boot logo is dumped through QEMU HMP `screendump` and shown in ByOS Bench |
| R3 II | verified real R3 II SPL + stock 4.4.94 kernel/rootfs + 320×480 boot logo |
| R1 | verified real R1 1.6 kernel/rootfs (`r1.upt`) + 480×800 boot logo with `hiby-model=r1` (tested with the R3 II SPL dump; point `UBOOT` at your own R1 `mtd0` dump for the exact bootloader) |
| I2C / PMIC | SFC/SADC/PDMA present; AXP2101 and CW2015 probes currently fail (no I2C device models yet; R1 probes AXP2101 on I2C0 and CST816S on I2C1) |
| Audio | HBC3000/ES9219 (R3 II) and CS43131 (R1) not modelled yet; kernel probes fail cleanly |
| Wi-Fi | BCM DHD module retries for ~1 min (no SDIO device); boot otherwise continues |
| Input | touch/GPIO keys not yet injectable on X1600 (L2 M4); L1 Malta mode already has them |
| Recovery | SD/MMC is present (`ingenic-msc`); `.upt`/stock recovery flashing test is L2 M3 |

## Tools

| File | Purpose |
|---|---|
| `nand_image.py` | raw SPI NAND image with `--model r3ii_2025\|r1`, partition layout parsed from the `mtd0` dump's table at `0x5800` (fallback R3 II table), and `ota:` flag; `--upt FILE` extracts and MD5-verifies `xImage` + `rootfs.squashfs` from the user's `.upt` (pure stdlib ISO 9660/Rock Ridge reader); `--kernel/--rootfs` accept separate dumps too |
| `qemu/0001-ingenic-x1600-hiby-r3ii-machine.patch` | changes on top of OpenIPC/qemu-bench's Ingenic models: `x1600` SoC/variant, `hiby-model` (`r3ii_2025`/`r1`) for the DPU size, CPM EPLL/CPCSR, DDR calibration, UART2 console, IRQ map, SFC v2, SADC idle value, DPU + screendump, HiBy SPL boot placement/length |
| `../scripts/build_qemu_x1600.sh` | clones QEMU 10.2.0 + OpenIPC/qemu-bench (pinned `bfe4e0689f4d…`), downloads host dev libs without root, applies the patch and builds `$VM/x1600/qemu-system-mipsel` |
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

# manual run
python3 apps/harness_vm/x1600/nand_image.py \
    --out $HOME/hiby/vm/x1600/nand-r3ii.bin --model r3ii_2025 --ota kernel \
    --uboot $HOME/hiby/bootloader/mtd0_uboot.bin \
    --upt $HOME/hiby/orig/r3ii_2025.upt
bash apps/harness_vm/scripts/run_x1600.sh \
    --flash $HOME/hiby/vm/x1600/nand-r3ii.bin --model r3ii_2025 \
    --monitor unix:/tmp/x1600-mon.sock,server,nowait

python3 apps/harness_vm/x1600/nand_image.py \
    --out $HOME/hiby/vm/x1600/nand-r1.bin --model r1 --ota kernel \
    --uboot $HOME/hiby/bootloader/mtd0_uboot_r1.bin \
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
`Laboratorio L1 · Malta` (the previous quick-harness mode). In the two X1600
models load the matching `.upt` firmware and `mtd0` SPL dump (local dumps under
`~/hiby/orig/` and `~/hiby/bootloader/` are detected automatically, or upload
them); press **Arrancar** and the virtual device shows the real firmware screen
at the model's resolution via QEMU's HMP `screendump` while the serial log
streams the boot. Touch/physical-button injection for X1600 is still to come in
M4; the Malta L1 mode already supports them.

```bash
python3 apps/harness_vm/scripts/bench_smoke.py --machine x1600 \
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
| GPIO | `0x10010000` | 4 ports, stride `0x1000`, IRQs 17..14 |
| UART0..3 | `0x10030000`+`0x1000` | console UART2 `ttyS2` IRQ 45; UART0/1/3 IRQs 47/46/44 |
| I2C0/1 | `0x10050000`/`0x10051000` | IRQs 61/60 |
| SADC | `0x10070000` | IRQ 11; idle value 0 so the SPL does not pick `kernel2` (R1 Volume Up recovery reads channel 0 at 1.65 V) |
| OST | `0x12000000` | IP4 clocksource |
| DPU | `0x13050000` | X1600 DPU register map, IRQ 31, 320×480 or 480×800 |
| SFC | `0x13440000` | SFC v2 + SPI NAND |
| PDMA | `0x13420000` | IRQ 3 |
| MSC0/1 | `0x13450000`/`0x13460000` | jz4780 MMC |
| USB OTG | `0x13500000` | skipped in M1/M2 (DWC2 model not wired for HiBy device role) |
| EFUSE/HARB | `0x13540000`/`0x13000000` | blank fuses, SoC ID |

## Next milestones

- **M2 finish**: model AXP2101/CW2015/Goodix/CST816S on I2C, key/ring GPIOs and
  ADC keys, and a faster Wi-Fi fail path or minimal SDIO stub so `/usr/bin/hiby_player`
  reaches the UI; verify the stock UI on the DPU screen for both models.
- **M3 recovery**: user `.upt` on an emulated SD card with stock `kernel2` /
  `rootfs2` recovery, `ota:kernel2` selection, flashing/rollback tests (R1 recovery
  is selected by Volume Up on SADC channel 0 or `ota:kernel2`).
- **M4 input/audio**: touch and keys injected into the X1600 model, AIC/I2S +
  HBC3000/ES9219 (R3 II) or CS43131 (R1) models with bit-perfect PCM capture.
- **M5 power**: AXP2101/CW2015 regulators, charger, watchdog/suspend.
