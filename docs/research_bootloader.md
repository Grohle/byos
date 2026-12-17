# Bootloader (mtd0) — inventory and roadmap

Date: 2026-12-17. Device: HiBy R3 II (2025), official firmware v1.3, connected by ADB
(serial `HiBy R3II_2025`, `uid=0`). Tags: **[V]** observed on the unit, **[I]**
inferred/not yet verified.

> **Scope.** This is a read-only inventory and the roadmap for the bootloader
> decompilation. **Nothing was written to the device and no bootloader/recovery
> partition was modified.** Any further device work must be coordinated with the
> agent currently handling the DAC/audio tests; dumps stay outside the repository.

## 1. What we already extracted [V]

Read-only from the connected unit:

- `/proc/mtd`: 7 NAND partitions (`erasesize = 0x20000` = 128 KiB):

  | MTD | Size | Name | Notes |
  |---|---|---:|---|
  | `mtd0` | `0x00080000` (512 KiB) | `uboot` | bootloader |
  | `mtd1` | `0x00500000` (5 MiB) | `kernel` | primary kernel |
  | `mtd2` | `0x02d00000` (45 MiB) | `rootfs` | primary rootfs (squashfs) |
  | `mtd3` | `0x00500000` (5 MiB) | `kernel2` | secondary kernel |
  | `mtd4` | `0x01800000` (24 MiB) | `rootfs2` | secondary rootfs |
  | `mtd5` | `0x00080000` (512 KiB) | `ota` | OTA/boot selector flag |
  | `mtd6` | `0x02d00000` (45 MiB) | `userdata` | UBIFS user data |

- `/proc/cmdline` (current, primary/`ota:kernel`):
  `console=ttyS2,3000000n8 quiet mem=64M@0x0 init=/linuxrc flashtype=nand root=/dev/mtdblock_bbt_ro2 rootfstype=squashfs ro`
- Local dumps (outside the repo, in WSL `~/hiby/bootloader/`):
  - `mtd0_uboot.bin`: 524288 bytes, md5 `0204a9744aea10fd79ff8db2f68f9efc`
    (matches `md5sum /dev/mtd0ro` on the device);
  - `mtd5_ota.bin`: 524288 bytes, md5 `1789741403e8fba2e2e79b3eebd11b6f`
    (matches `md5sum /dev/mtd5ro` on the device).
- `mtd5` content: first bytes are ASCII `ota:kernel` padded with spaces to 0x100,
  then `0xff` for the rest of the first erase block. `/usr/bin/bootmode.sh` writes
  either `ota:kernel` or `ota:kernel2` at offset 0 of `/dev/mtd5` (256-byte padded
  string); `/etc/ota_bin/ota_local_method.sh` reads that string to choose between
  `kernel`/`rootfs` and `kernel2`/`rootfs2`. The bootloader therefore appears to
  select the active slot from `mtd5` [V script logic; bootloader code pending].
- `mtd0` header: first bytes
  `06 05 04 03 02 55 aa 55 00 4b 02 02 b4 43 08 58` (Ingenic SPL/NAND boot header
  candidate, not decoded yet), then zero-filled area up to offset 0x80
  (`0a 00 0a 00`).
- `mtd0` strings (first pass) include:
  - `U-Boot SPL 2013.07-g3fccbcd (Jan 06 2025 - 11:50:24)`
  - `U-Boot`
  - `SPL: Please implement spl_start_uboot() for your board`
  - `SPL: Direct Linux boot not active!`
  - `kernel not found: kernel`
  - `ota:kernel2`
  - two bootargs strings: one with `root=/dev/mtdblock_bbt_ro2` and one with
    `root=/dev/mtdblock_bbt_ro4` (the secondary rootfs2 slot), both with
    `init=/linuxrc flashtype=nand rootfstype=squashfs ro`
  - partition names `uboot`, `kernel`, `rootfs`, `kernel2`, `rootfs2`, `userdata`
  - DDR/clock diagnostics (`CPM_CPAPCR`, `CPM_CPMPCR`, ..., `ddr calib finish`)
  - ADC key diagnostics (`adc key:%d`) — boot key/button detection.
- **No obvious signature/verification strings** (`verify`, `sign`, `rsa`, `sha`,
  `ecdsa`, `secure boot`, etc.) were seen in the quick `strings` pass. This is
  **not proof**: checks can be binary, CRC-based, or string-free; the REA/Ghidra
  decompile below must confirm.

## 2. Roadmap: what to decompile next (REA + Ghidra)

Goal: answer **what, if anything, blocks loading a custom kernel/rootfs**, how the
bootloader chooses a slot, and what the safest install/recovery path for a clean-room
OS is.

1. **Split the 512 KiB `mtd0` image** into SPL and U-Boot proper (find the SPL
   header/payload size, load address, entry point, and the U-Boot image/header).
   Identify `.text`/`.rodata` offsets and whether the second half is raw U-Boot or a
   wrapped image. Keep the dump only locally (never commit firmware).
2. **Import into REA/Ghidra** using the correct MIPS32 LE load/entry addresses (raw
   binary or reconstructed ELF); for raw images use REA's firmware architecture /
   raw-binary lanes or Ghidra `analyzeHeadless` with explicit base/entry. Verify
   function starts before relying on cross-references.
3. **Decompile the boot flow:**
   - SPL: NAND init, DDR/clock/PMU init, `spl_start_uboot()`, how it loads U-Boot;
   - U-Boot proper: environment/default boot command, NAND partition lookup and
     offset calculation, BBT handling (`mtdblock_bbt_ro2`/`ro4`), reading `mtd5`
     (`ota:kernel` vs `ota:kernel2`), selection of `kernel`/`rootfs` vs
     `kernel2`/`rootfs2`, bootargs construction, `bootm`/`go` entry, kernel image
     format (uImage/FIT/raw), console/key handling (`adc key`), bootlogo/theme
     selection.
4. **Search for trust/verification checks** in both SPL and U-Boot:
   - signature/verify/RSA/ECDSA/secure-boot code, SHA/CRC checks on kernel/rootfs,
     OTP/efuse/misc partition gates, anti-rollback/version checks;
   - exact bytes/headers expected by the kernel loader (uImage magic/CRC? image
     size/load/entry fields? device-tree/command line appended?).
   - conclude explicitly whether an unsigned custom kernel/rootfs can be booted via
     `mtd1`/`mtd2` (or `kernel2`/`rootfs2`) and whether the OTA flag is sufficient
     or if any signature/key/fuse blocks it.
5. **Recovery and entry points:** document how the official recovery (`mtd3/mtd4`
   or SD `.upt` flow) works, what partition/flag it writes, whether U-Boot exposes a
   console/UART prompt (console is `ttyS2,3000000n8`), USB boot or key-combo
   fallback, and how to restore the official image if a custom kernel fails.
6. **Coordination rule:** before any additional device read/write, check with the
   other agent currently managing the DAC/audio tests; use read-only partition reads
   only, never flash/erase the bootloader (`mtd0`) or recovery, and keep any dumps
   outside git.

## 3. Open questions for the next session

- Is the SPL header at `0x0` (magic `55 aa 55`?) or is there a NAND BBT/ECC wrapper?
- Does U-Boot enforce any kernel/rootfs hash or signature, or only uImage CRC?
- Does `ota:kernel2` switch both kernel and rootfs (`ro4`), and can a custom OS use
  the secondary slot as an A/B fallback?
- Can U-Boot boot a kernel/initramfs from SD or only from NAND?
- What is the exact size/offset limit per partition (`kernel` 5 MiB, `rootfs` 45 MiB,
  `rootfs2` 24 MiB)?
