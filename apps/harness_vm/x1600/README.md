# X1600 / HiBy R3 II 2025 QEMU lab (L2 skeleton)

Goal: a QEMU machine `x1600-hiby-r3ii` good enough to run the **real** boot chain
without touching the device:

1. real U-Boot (`mtd0` dump from the user's unit) reading the emulated SFC NAND,
   honoring `mtd5` (`ota:kernel` / `ota:kernel2`) and loading `xImage`;
2. real kernel (stock 4.4 or custom Letux 7.4) + our initramfs/rootfs/UI;
3. real stock recovery (`kernel2`/`rootfs2`) flashing a user-supplied `.upt` from
   an emulated SD card, and fallback/bad-kernel experiments.

No HiBy firmware is stored in this repository. The lab takes the user's own
dumps/.upt at run time; the generated images stay outside git.

## What is ready here

- `nand_image.py`: creates a raw NAND image with the exact R3 II partition layout
  measured from `/proc/mtd` (erasesize 0x20000 / 128 KiB), fills erased areas
  with `0xff`, writes the 256-byte padded `ota:kernel`/`ota:kernel2` string like
  stock `bootmode.sh`, and validates partition sizes. Firmware files are supplied
  by the user (`--uboot`, `--kernel`, `--rootfs`, `--kernel2`, `--rootfs2`,
  `--userdata`).

  ```bash
  python3 apps/harness_vm/x1600/nand_image.py --out /tmp/nand-r3ii.bin \
      --ota kernel --uboot ~/hiby/bootloader/mtd0_uboot.bin \
      --kernel /path/to/kernel.bin --rootfs /path/to/rootfs.squashfs
  ```

| Partition | Offset | Size | Use |
|---|---:|---:|---|
| `uboot` | `0x00000000` | `0x00080000` (512 KiB) | SPL + U-Boot (`mtd0`) |
| `kernel` | `0x00080000` | `0x00500000` (5 MiB) | primary kernel (`xImage`) |
| `rootfs` | `0x00580000` | `0x02d00000` (45 MiB) | primary squashfs |
| `kernel2` | `0x03280000` | `0x00500000` (5 MiB) | secondary / stock recovery |
| `rootfs2` | `0x03780000` | `0x01800000` (24 MiB) | secondary / stock recovery rootfs |
| `ota` | `0x04f80000` | `0x00080000` (512 KiB) | 256-byte `ota:...` flag at offset 0 |
| `userdata` | `0x05000000` | `0x02d00000` (45 MiB) | UBIFS user data |

## X1600 MMIO map from the Letux `x1600.dtsi` (starting point for models)

| Device | Base | Notes |
|---|---:|---|
| CPM / CGU | `0x10000000` | clocks, PLLs, CPCCR; U-Boot DDR/clock init |
| interrupt controller | `0x10001000` | `ingenic,x1600-intc` |
| TCU / watchdog | `0x10002000` | `ingenic,x1600-tcu`; watchdog at `+0` |
| RTC | `0x10003000` | |
| UART0..3 | `0x10030000`..`0x10033000` | console is UART2 (`ttyS2,3000000n8`) |
| I2C0/1 | `0x10050000` / `0x10051000` | AXP2101 0x34, CW2015 0x62, touch 0x14 |
| ADC | `0x10070000` | keys/headset |
| AIC / I2S | `0x10079000` | audio; HBC3000 is external on GPIO/I2C/JTAG |
| OST timer | `0x12000000` | system timer |
| DPU | `0x13050000` | fb_stage/DDR scanout |
| SFC NAND | `0x13440000` | partitions/BBT; critical for bootloader/kernel rootfs |
| MMC0/1 | `0x13450000` / `0x13460000` | Wi-Fi SDIO / microSD |
| PWM | `0x134c0000` | backlight PC00 |
| USB OTG | `0x13500000` | DWC2 gadget/host; TCS1421 role switch |
| EFUSE | `0x13540000` | factory data |

GPIO/PMIC/panel/HBC3000/ES9219 details are in `docs/research_custom_kernel.md`
and the device tree `tree/arch/mips/boot/dts/ingenic/hiby-r3ii.dts` of the
external Letux overlay.

## QEMU machine plan (incremental milestones)

Create a small QEMU overlay/patch around QEMU 8.2 (matching the harness)
adding `hw/mips/x1600_hiby_r3ii.c` as `-M x1600-hiby-r3ii`:

1. **M1 — CPU/RAM/UART/CPM/SFC NAND stub**: standard MIPS32r2 CPU, 64 MiB RAM
   (`0x0`), UART2 console, minimal CPM/clock and DDR register acceptance, SFC
   NAND device backed by the `nand_image.py` layout (partition lookup, reads,
   page program/erase for `ota`/recovery tests, BBT). Boot real U-Boot and see it
   print/scan partitions.
2. **M2 — boot selection and kernel load**: `mtd5` flag (`ota:kernel` vs
   `ota:kernel2`), `xImage` load/decompress path, UART console; verify the exact
   `0x81000000`/`0x80010000` contract and boot a real kernel to initramfs (add
   OST timer, interrupt controller, needed GPIO/I2C/PMIC nodes as drivers probe).
3. **M3 — storage + recovery**: MMC/SD card image with a user's `.upt`; stock
   recovery OS in `kernel2`/`rootfs2`, flash/verify flows, bad-kernel/fallback
   experiments, `r3ii-recovery` flag path. No real device risk.
4. **M4 — display/input/audio models**: fbdev/DPU + ST77903 panel timing model
   (44.3/50 Hz, 16/32 bpp, scanout), Goodix/adc-keys/wheel, AIC/I2S + HBC3000
   bitstream loader + ES9219 register model for bit-perfect PCM capture and
   control tests (analog quality still requires real hardware).
5. **M5 — suspend/watchdog/power**: AXP2101/CW2015 regulator/charger model and
   watchdog, for power/PM tests in the emulator.

The host build of a custom QEMU needs the QEMU source + `glib-2.0-dev`/pixman
development headers; the current harness only ships the extracted QEMU 8.2
binary, so the first milestone includes preparing a private QEMU build tree (or
a distro where those headers are available) without changing the device or the
base harness.

## Test contract

- `nand_image.py` is deterministic and never copies firmware into git.
- Each milestone gets a smoke test that starts QEMU with the user's own dumps,
  checks serial output/partition reads, and exits non-zero on failure.
- Any test that writes the emulated NAND must start from a fresh copy of the
  user's image; the real device is never written.
