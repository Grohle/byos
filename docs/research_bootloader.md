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

## 2b. Recovery entry of the stock SPL, measured in the VM (2026-12-18)

Measured with the owner's R3 II `mtd0` dump running unmodified in the X1600 VM (QEMU machine
property `adc-ch0-mv` set before the CPU starts; SPL console line `adc key:N`). Nothing was
written to any device. Not yet repeated on real hardware.

| Condition at power-on | What the SPL does |
|---|---|
| SADC ch0 (key ladder) at 0, 300, 1000, 1400, 1500, 1550, 1600, 1900, 2150 or 3300 mV | boots `kernel` (root `mtdblock_bbt_ro2`) |
| SADC ch0 at 1650, 1700, 1750 or 1800 mV | boots `kernel2` with root `unknown-block(50,4)` = `rootfs2` (the recovery slot), whatever `mtd5` says |
| the same level with the primary `kernel` partition erased | still boots `kernel2` (the choice is made before anything is loaded) |
| no key, primary `kernel` with a corrupted payload | `Uncompressing Linux... length error -- System halted` (no CRC check, no fallback) |
| no key, primary `kernel` erased (`0xff`) | the SPL stops silently after `adc key:` (no fallback) |

Consequences:

- The trigger window is 1600..1800 mV as the SPL computes it (raw 1986..2235; decoded in §4). On the **R1** that is the
  Volume Up key (driver table: 1650 mV), so "hold Volume Up while switching on" reaches stock
  recovery even with a dead primary kernel. This assumes the R1 SPL is the same build as the
  R3 II one: we have no R1 `mtd0` dump yet, so confirm it on the device (harmless: it only
  boots stock recovery).
- On the **R3 II** no key produces that level (ladder keys: PLAY 0 mV, NEXT 2150 mV; POWER and
  PREV are GPIOs; the volume is the wheel). The trigger exists in its SPL but cannot be reached
  from the outside without a hardware change. A primary kernel that does not start is therefore
  not recoverable on the R3 II by keys; a key combination implemented in our own kernel or
  early userland only helps once that kernel runs.
- The SPL does not verify the kernel image and does not fall back by itself, so an incomplete
  or corrupt kernel write is as dangerous as a kernel that hangs.

## 3. Open questions for the next session

- Is the SPL header at `0x0` (magic `55 aa 55`?) or is there a NAND BBT/ECC wrapper?
- Does U-Boot enforce any kernel/rootfs hash or signature, or only uImage CRC?
- Does `ota:kernel2` switch both kernel and rootfs (`ro4`), and can a custom OS use
  the secondary slot as an A/B fallback?
- Can U-Boot boot a kernel/initramfs from SD or only from NAND?
- What is the exact size/offset limit per partition (`kernel` 5 MiB, `rootfs` 45 MiB,
  `rootfs2` 24 MiB)?

(2026-12-18: most of these are answered in §4: there is no U-Boot proper, the image is only an
SPL, it checks no hash, signature or CRC, it reads only NAND, and the partition table is listed
there.)

## 4. Stock SPL boot logic, decoded (2026-12-18)

Disassembled from the owner's R3 II `mtd0` dump (md5 `0204a974…`, outside the repository) with a
linear MIPS32 sweep (capstone), at load address `0x80001000` (file offset + `0x80001000`; the
kernel receives a bootargs pointer `0x80004b34` = file offset `0x3b34`, which confirms the base).
Only facts and addresses are given here, no listing. Confidence: high for the control flow and
the constants below; they also match every VM measurement in §2b.

**What is in `mtd0`.** Code and data run from `0x0` to `0x4800`: the Ingenic header (16-bit length
at `0xc`), the SPL at `0x800`, its strings at `0x37bc`. The partition table sits at
`0x5800..0x5960`, and the rest of the 512 KiB is `0xff`. There is **no U-Boot proper**: this is
a U-Boot SPL 2013.07 in falcon mode ("Direct Linux boot") that loads the kernel itself. There is
no USB/cloner code, no MMC/SD code, no PMIC/I2C code and no console input. The partition table
starts with magic `nand` and a count of 7 entries of `0x30` bytes each: name[32], size at +0x20,
offset at +0x24, then two flag words. The flags are 0 for every partition, so all of them are
writable from Linux with the SDK SFC driver; only `userdata` has 1 at +0x2c.

| name | offset | size |
|---|---|---|
| uboot | 0x0 | 0x80000 |
| kernel | 0x80000 | 0x500000 |
| rootfs | 0x580000 | 0x2d00000 |
| kernel2 | 0x3280000 | 0x500000 |
| rootfs2 | 0x3780000 | 0x1800000 |
| ota | 0x4f80000 | 0x80000 |
| userdata | 0x5000000 | 0x3000000 |

**Flow.**

1. Entry `0x80001800`, then `0x80001b14` (board_init_f). It stops the watchdog at once: TCU
   `TSSR` (`0x1000202c`) bit 16 is set and WDT `TCER` (`0x10002004`) bit 0 is cleared. So no
   watchdog survives into the SPL, and nothing resets a hang until the kernel arms one again.
   Then come clocks, UART2, the `ERROR EPC` print and DDR (`0x80002d44`, LPDDR2 M54D5121632A).
   The only pin setup is the function select for PC17..PC22 (SFC) and two port-B pins (UART2),
   at `0x800041c4`. **No GPIO input is ever read.**
2. `0x80002fd0` (board_init_r) calls `0x8000386c`, the slot choice and kernel load, then jumps.
3. `0x8000386c`:
   - SFC init (`0x80003800`). It reads `0x400` bytes of the table from NAND `0x5800`
     (`0x800036d0`) and looks up `ota` (`0x80003710`). It reads `0x80` bytes at the start of
     `ota` (`0x800033e0`) and compares the first 11 bytes with `ota:kernel2` (strncmp
     `0x80004348`). A match selects slot `kernel2`. Anything else (`ota:kernel`, an erased
     `0xff` block, garbage) selects `kernel`.
   - Key ladder, read **always**, whatever the flag says:
     - SADC init (`0x80004050`), power-up (`0x80003e84`), enable channel 0 (`0x80003f20`);
     - `mdelay(20)` (`0x80004620`), then **one** read of ADVDAT ch0 (`0x10070010`, 12 bits,
       `0x80003fec`);
     - `mV = raw * 3300 >> 12`, i.e. truncated; channel and SADC are switched off again;
     - `printf("adc key:%d")`, then `if (mV - 1600) < 201 unsigned` selects `kernel2`.
   - In raw terms the window is **1986 ≤ raw ≤ 2235**, i.e. 1600..1800 mV inclusive after
     truncation. This is why 1600 mV in the VM booted `kernel`: it quantises to raw 1985 =
     1599 mV. There is no averaging, no debounce and no hold time. The level only has to be
     present at that one sample, which comes after DDR init and before the kernel is read
     (well under a second after power-on). In practice: hold from power-on until the logo.
     The key can only force `kernel2`, never `kernel`.
   - Partition lookup by name. If it is missing, it prints `kernel not found: kernel` and
     spins forever (`0x80004340`).
   - Load (`0x800037b0`): 64 header bytes go to `0x80100000`, then `0x80002f04` parses them. If
     the magic is `0x27051956`, it takes load, entry and size from the uImage header. **Neither
     the header CRC nor the data CRC is checked.** Without the magic, the partition is treated
     as a raw U-Boot: `0xc0000` bytes are loaded to `0x80100000` and executed there. That is
     what an erased primary kernel does, since `0xffffffff` traps at once, which matches the
     silent stop in §2b.
   - Bootargs: `kernel` uses `root=/dev/mtdblock_bbt_ro2`, `kernel2` uses `ro4` (selected at
     `0x800039c0`). So `ota:kernel2` and the key level switch **both** kernel and rootfs.
4. If the image is Linux (`os == 5`), the bootargs memory field is patched (`0x80003d70`) and the
   SPL jumps to the kernel (`0x80002ea4`). Otherwise it jumps to the entry with no arguments
   (`0x80001bc8`).

**What does *not* select `kernel2`:** POWER (PC31), PC28 (PREV/NEXT), USB VBUS or the charger
(the SPL never reads a GPIO or the PMIC), a boot counter (none exists), and a magic in RAM or in
the CPM/RTC scratch registers (the SPL never reads `CPSPR` `0x10000034` or RTC `HSPR`). The SDK
kernel's `reboot recovery` writes `CPM_CPSPR = 0x1a1a`
(`arch/mips/xburst/soc-x1600/reset.c`), but **this SPL ignores it**, so `reboot recovery` does
not reach recovery on these players. A failed kernel never causes a fallback. The only two
inputs are the `ota` flag and SADC ch0.

## 5. Can a combination of R3 II keys reach 1.60–1.80 V on SADC ch0?

**Almost certainly not** (confidence medium-high; the measurement below settles it on the unit).

- The stock driver parameters (`module_driver/keyboard_adc.sh` of the R3 II rootfs) are:
  `adc_init_value=3300` (idle), `adc_deviation=100`, `adc_key_detectime=100` ms. The ladder has
  only two keys: PLAY at 0 mV and NEXT at 2150 mV. POWER (PC31) and PREV (PC28) are GPIOs, and
  the volume control is a quadrature wheel (PC25/PB21), not on the ladder. The headset remote
  is on channel 2 (`sa_earpods_adc.sh`), not 0.
- That is a pull-up to 3.3 V with keys that switch the node to ground through their own
  resistor: PLAY with ~0 Ω, NEXT with ≈ 1.87 × R_pullup (2150 = 3300·R/(R+R_pu)). Closing a
  second key only adds conductance to ground, so a combination can never read higher than the
  lowest key in it. A series-tap ladder behaves the same way. PLAY+NEXT therefore reads ~0 mV,
  and no combination lands in 1600..1800.
- Transients do not help either. Releasing PLAY makes the node rise through the window in a
  fraction of the RC time constant (about a millisecond for typical values), and the SPL
  samples exactly once. Nobody can time that by hand.
- Reaching the window would need a hardware change: a resistor of about 1.0 × R_pullup from the
  ladder node to ground, for example an added button. That is outside the scope of a user
  procedure.
- **R1 margin:** Volume Up is nominally 1650 mV, only 50 mV above the window's lower edge, and
  the driver itself allows ±100 mV. An R1 whose Vol+ reads below 1600 mV would not enter
  recovery. Measure it once per unit (below).

**Measurement the owner can run (read-only).** `os/kernel44/recovery/sadc_probe.sh` (busybox sh)
prints 10 lines a second with:

- the raw ch0 value and the SPL's millivolts;
- the verdict "SPL would boot kernel2/kernel";
- PC28 and PC31.

It only reads registers with `devmem` (ADVDAT `0x10070010`, ADENA `0x10070000`, GPIO C PIN
`0x10010200`). The stock kernel has `/dev/mem`, and `devmem` is in the stock busybox 1.31.1.
The value is the last conversion of the stock `keyboard_adc` 100 ms poll. Steps:

```
adb -d push os/kernel44/recovery/sadc_probe.sh /tmp/
adb -d shell sh /tmp/sadc_probe.sh 30
#   idle ~3300; then hold, 3 s each: PLAY, NEXT, PLAY+NEXT, NEXT+PREV, PLAY+PREV,
#   PLAY+NEXT+PREV (R3 II) / VOL+, VOL-, VOL+ with VOL-, NEXT+VOL+ (R1).
#   Read the "SPL-would-boot" column and note the mV of each.
```

Expected on the R3 II: no row says `kernel2`. On the R1, Vol+ should read 1600..1800. If it
reads within ~30 mV of 1600, note it: that unit's Vol+ recovery is marginal.

## 6. The X1600 boot ROM: USB boot and boot select

Sources, read by a research sub-agent and **not re-verified here** (Mouser refuses automated
downloads of the datasheet):

- X1600/X1600E datasheet (Lumissil, Feb 2023), §1.2.6 and §3.5.4 "BOOT", pp. 31–33:
  <https://www.mouser.com/datasheet/2/1534/X1600_X1600E_DS-3394912.pdf>, also
  <https://www.mouser.lt/datasheet/2/198/X1600_X1600E_DS-3196268.pdf>.
- X1000 Programming Manual ch. 27 (boot ROM, USB boot protocol):
  <https://cdn.hackaday.io/files/1855627939084608/X1000_PM_20160113.pdf>.
- Rockbox `jztool` (X1000 USB boot on FiiO M3K / Shanling Q1 / Eros Q):
  <https://raw.githubusercontent.com/Rockbox/rockbox/master/utils/jztool/README.md>.
- Cloner USB IDs: <https://github.com/gtxaspec/ingenic-cloner-profiles> (`configs/platforms.cfg`).
  A small libusb loader for X2000: <https://github.com/ballaswag/ingenic-usbboot>.
- Community notes on the R1 Vol+ recovery and on "no combination on the R3 II":
  <https://github.com/MatthewBriggs/hiby-r1-linux-kernel-compiling> (`docs/07-updating-on-device.md`),
  <https://github.com/ajiekc905/hiby-kernel-7.4>.

What they say:

- **Boot select pins.** The ROM selects the boot source from `boot_sel[1:0]` = (`BOOT_SEL1_PC28`,
  `BOOT_SEL0_PC27`), both with internal pull-ups: `00` MSC0, `01` SFC (our NAND), `10` parallel
  NOR, `11` USB boot. Efuse bits configure only details (MSC 4-bit, wait states, USB
  descriptors), not the source. The chip supports secure boot. Whether HiBy burned the efuse is
  unknown, but a plain unsigned SPL 2013.07 boots, so unlikely.
- **Consistency with these boards (inference, medium confidence).** PC28 is the key that idles
  low and is active high: PREV on the R3 II, NEXT on the R1. PC27 is the codec mute line
  (`docs/research_hidden_firmware.md`) and floats high at reset. The normal boot therefore reads
  `01` = SFC, as observed. **Holding PREV (R3 II) / NEXT (R1) while switching on should read `11`
  and start the ROM's USB boot**: a black screen and a USB device with Ingenic VID `0xa108` (the
  X1600 PID is not documented; `0x1000`, `0xc309` and `0xeaef` are the known Ingenic ones). The
  Rockbox X1000 ports use exactly this pattern of a key wired to a boot_sel pin.
- **Fallback.** The X1000 ROM falls back SFC → MSC1 → USB when no valid SPL is found. The X1600
  flowchart could not be read cleanly. Either way it only matters if `mtd0` itself is invalid,
  and we never touch `mtd0`. The SPL never returns to the ROM, so a bad *kernel* never reaches
  the ROM fallback. The microSD is on MSC1 (MSC0 is the Wi-Fi SDIO), so `boot_sel` cannot pick
  the card directly.
- **USB boot protocol** (X1000 PM §27.5): vendor requests `0x00` GET_CPU_INFO, `0x01`
  SET_DATA_ADDRESS, `0x02` SET_DATA_LENGTH, `0x03` FLUSH_CACHES, `0x04` PROGRAM_START1 (stage 1
  ≤ 14 KiB into on-chip SRAM), `0x05` PROGRAM_START2. No public X1600 Cloner profile exists, and
  HiBy's own flashing tool is not public. A USB unbrick therefore needs work of our own:
  1. an X1600 stage-1 (DDR init: our SPL dump's code is HiBy's, so build one from the Letux
     `ingenic-x1600` U-Boot or the SDK);
  2. a stage-2 that writes NAND `kernel`;
  3. a libusb host tool.
  That is feasible but a project in itself, and it is the only path that also covers a kernel
  that never starts on the R3 II.
- **Consequence for our own key.** PC28 held *at power-on* means USB boot, not "our recovery
  key". Our userland key (§7) is therefore watched only after the boot logo is up.

**What only a device can confirm (harmless).**

1. Power off.
2. Connect USB to a PC.
3. Hold PREV (R3 II) / NEXT (R1) and press POWER.
4. Look for a new `a108:xxxx` device (`lsusb`, or Device Manager → "Unknown device", VID_A108).
5. Release and hold POWER ~10 s to switch off; the ROM writes nothing.

If nothing enumerates and the player boots normally, PC28 is not BOOT_SEL1 on that board (or the
key path differs), and the note above is wrong for that model.

## 7. Safety nets of our own that do not touch the bootloader

They all rely on one thing the SPL does honour: `ota:kernel2` at offset 0 of `ota`.

**How the stock firmware writes the flag (V).**

- `/usr/bin/bootmode.sh Recovery|*` runs `flash_erase /dev/mtd5 0 1`, then
  `printf "%-256s" "ota:kernel2"` (or `ota:kernel`) `| nandwrite -s 0 -p /dev/mtd5 -`.
- `/etc/ota_bin/ota_utils.sh` (`mtd_write_str`) does the same by partition name.
  `ota_local_method.sh` reads the flag with `nanddump -s 0 -l 256 -a` and greps for
  `ota:kernel2`.
- The player itself uses only block 1 (`theme:N` at `0x20000`: `hiby_player`,
  `S11jpeg_display_shell`). Blocks 2 and 3 of `ota` (`0x40000`, `0x60000`) are unused by every
  stock binary and script (strings of the whole rootfs).
- Writable from Linux: the SPL's table gives every partition mask 0, and the SDK SFC NAND driver
  copies it. So `ota` is writable on the stock kernel (`bootmode.sh` proves it) and on our
  `os/kernel44` build (same driver and table). `CONFIG_R1_SFC_OTA_WRITABLE` belongs to the 7.4
  tree (`os/kernel`), not to the 4.4 build.
- Power loss while block 0 is being rewritten leaves it erased (`0xff`). The SPL then boots
  `kernel`, so a torn write never bricks.

**Prototype: `os/kernel44/recovery/`** (VM only, nothing run on a device):

| file | what |
|---|---|
| `S00bootguard` | first rcS script (before mdev), busybox sh. Boot counter `byos-boot:N` in `ota` block 2, +1 per start; set to 0 when `HEALTH_PROC` (default `hiby_player`) keeps one pid for `HEALTH_SECS` (20 s). A start that is not healthy after `DEADLINE` (180 s) is a failed start: with fewer than `MAX_FAILS` (2) failures it restarts, otherwise it writes `ota:kernel2` exactly like `bootmode.sh` (erase block 0, 256-byte padded string, read back) and restarts. A start that finds the counter already above `MAX_FAILS` (the previous starts hung before the deadline) goes to recovery at once. Restart = `echo wdt > /proc/jz/reset/reset` (SDK reset driver, a watchdog reset; plain `reboot` powers these players off). Recovery key: PC28 high for 1.5 s while the logo is up (12 s window once the stock `keyboard_gpio_add` driver is loaded), read with `devmem` from the GPIO C PIN register |
| `bgwd.c` | static helper: arms `/dev/watchdog` (30 s), feeds it until `/tmp/bootguard.healthy` appears (then magic close, so ByOS `hibyguard` can take the device) or until `DEADLINE + 15 s` (then stops feeding: a wedged userland is reset) |
| `sadc_probe.sh` | §5 measurement |
| `vmtest/recovery_vm.sh` | builds the NAND image and runs the scenarios below in the X1600 VM |

**VM evidence (2026-12-18).** The setup:

- our kernel `xImage-r3ii_2025-k4-cpufreq-v3` in `kernel`;
- the stock R3 II 1.3 rootfs with the guard added;
- `kernel2` = the stock 1.3 xImage;
- `rootfs2` = squashfs of the recovery rootfs tree in the owner's work dir (§8);
- `mtd0` = the owner's dump with `quiet` → `debug` in both bootargs, so the kernel prints its
  command line;
- QEMU `qemu-system-mipsel.s1` with `wdt-clrz=on`.

Serial logs and screenshots are in `~/hiby/os-work/recovery/runs/<scenario>/`, outside the
repository.

| scenario | result |
|---|---|
| `counter`: health never reached (`HEALTH_PROC=__never__`, `DEADLINE=50`, `WD_TIMEOUT=20`, `MAX_FAILS=2`) | start 1: `watchdog armed, timeout 20 s` … `start 1 not healthy after 50 s: restarting` → `Restarting after 4 ms`. Start 2: `-> stock recovery (start 2 not healthy after 50 s)`, `ota flag now: ota:kernel2; restarting`. **SPL run 3 boots `root=/dev/mtdblock_bbt_ro4`** (kernel2/rootfs2), 117 s after power-on, and the stock recovery shows *Updater / Insert TF PLS*. Same result in 3 runs. PASS |
| `keyhealthy`, boot 1: no key | `watchdog armed, timeout 30 s` → `healthy (hiby_player … up 20 s): counter 0, watchdog released` at 40 s; no reset in the following 60 s. PASS |
| `keyhealthy`, boot 2 (HMP `system_reset`): `key-prev` set to 1 for ~2 s after `recovery key window open` | `-> stock recovery (recovery key held)` at 8.3 s, `ota flag now: ota:kernel2`; **next SPL run boots `ro4`**. PASS |

**What this does not cover.**

- A kernel that never reaches `/etc/init.d/S00` (wrong image, early crash, hang in driver init
  before the rootfs, panic): the stock SPL keeps loading it. `CONFIG_PANIC_TIMEOUT=10` makes a
  panic restart it, but into the same kernel.
- Closing that gap without the bootloader needs the same logic *inside our kernel*, before the
  risky part:
  - arm the TCU watchdog in an early initcall (≥ the boot time; the SDK `wdt_start_count` uses
    the RTC clock / 64, max 65535 ticks = 128 s);
  - a `late_initcall` that, once MTD is up, increments the same counter through the MTD API
    and, above `MAX_FAILS`, writes `ota:kernel2` and calls `emergency_restart()`.

  Hangs before the MTD probe stay uncovered. That leaves:
  - on the R3 II: the boot ROM USB path (§6), or a careful image check before flashing;
  - on the R1: Vol+.
- Integration: ByOS `hibyguard` opens `/dev/watchdog` itself. With the guard installed it gets
  `EBUSY` until `bgwd` releases at "healthy", so `hibyguard` should retry the open, or both
  should agree on one owner.

## 8. What the stock recovery does (`kernel2`/`rootfs2`)

**Images.** The official `.upt` (R3 II 1.3) contains only `ota_config.in` and `ota_v0/`
(`xImage.000N.*`, `rootfs.squashfs.00NN.*`, `ota_update.in`, md5 lists, `ota_v0.ok`). It has
**no recovery images**, so the recovery slot cannot be rebuilt from it. The VM used:

- `kernel2` = the stock 1.3 xImage, an assumption: the real `mtd3` was never dumped;
- `rootfs2` = squashfs of `~/hiby/rec`, a recovery rootfs tree already in the owner's work dir.
  Its provenance is not recorded. It is dated 2025-01-06 like the SPL build and is Buildroot
  2020.02.1, with `/usr/bin/recoveryd` ("Linux recovery updater. Version: 1.0"),
  `S39_recovery.recovery`, `S92_03_start_recovery`, `bootmode.sh` and `ota_bin/`, and without
  the Wi-Fi driver or `sau`. It packs to well under 24 MiB.

The behaviour below is therefore that of this recovery userland. Confidence is medium-high
that it is the R3 II's real one; §9 has a read-only check.

**Measured in the VM (scenario `rec-*`, primary `kernel` erased = a dead primary kernel, flag
`ota:kernel2`):**

1. At start, before looking for media, `recoveryd` rewrites `ota` block 0 back to
   `ota:kernel` (erase + write seen on the console). It is the stock `bootmode.sh Normal`;
   `recoveryd` calls both `bootmode.sh` variants.
2. **No card:** the screen shows *Updater / Insert TF PLS* and it waits. It had not rebooted
   after more than 5 minutes; a `Upgrade wait %ds timeout, restarting system...` path exists in
   the binary but did not fire. It listens to kernel uevents for `mmcblk*` and USB disks
   (`sda`/`sdb`), so a card inserted while it waits should be picked up. This VM cannot
   hot-plug the R3 II card slot, so that part is untested. A power cycle in this state boots
   the **main slot** again, because of step 1.
3. **Card with the `.upt` at the root of the FAT32 partition** (`r3ii_2025.upt`, the only file):
   - `storage medium "mmcblk0" insert`, mounted at `/tmp/mnt/sd0`, then
     `autoupdate mount /tmp/mnt/sd0 OK`;
   - the `.upt` is loop-mounted as ISO 9660 on `/data/autoupdate/autoupdate`;
   - **`ota` block 0 is written again** (`bootmode.sh Recovery`, so a power cut during the flash
     comes back to recovery);
   - `local_ota_update.sh`: per-chunk MD5 check, `start update kernel` (into `kernel`, the slot
     *other* than the running one), `start update rootfs`, `UPGRADE_STAGE_FINISH`;
   - block 0 written a third time (`bootmode.sh Normal`), *Updater / Succeed*,
     `Upgrade success, restarting system...`.
4. Its restart is a plain `reboot`. In the VM that halts (`Reboot failed -- System halted`, as
   in earlier VM work); on the device a plain reboot powers the player off. After pressing
   POWER (a `system_reset` in the VM) the SPL boots `kernel` with `root=/dev/mtdblock_bbt_ro2`,
   and the `kernel` partition is **byte-identical to the stock xImage**. The HiBy logo follows.
   About 1.5 min in the VM; HiBy quotes about 1 min.

**File name.** `recoveryd` scans the card root (`readdir`, `strrchr`) and loop-mounts
`%s/%s`, with fallbacks `%s/update.upt` and `%s/%s.upt`. `r3ii_2025.upt` was taken.
`hibymod` (`update.upt`, `r3ii_2025.upt`, `*.upt`) and the community notes (R1: `r1.upt`) agree.
With several `.upt` files the pick follows directory order, so **keep exactly one `.upt` at the
card root**. It must be the official firmware for that model: the recovery checks only the MD5
lists inside the `.upt`, not the model.

**What a user must have before trying our kernel:**

- a FAT32 microSD with exactly one file, the official `.upt` for the model (`r3ii_2025.upt` /
  `r1.upt`), at the root;
- the card in the player;
- enough battery for about 2 minutes of flashing.

With that, every recovery entry (the counter, the key, R1 Vol+) ends in stock firmware without
a PC.

## 9. Recommendation per model, and what only the device can confirm

**R3 II (2025)**, in order of the failures each item covers:

1. Before flashing, the installer checks the image: uImage magic, header CRC and data CRC
   (the SPL checks none), `-O linux`, load/entry `0x80F00000`, size ≤ 5 MiB. It writes
   `kernel` only, never `kernel2`/`rootfs2`/`mtd0`, then reads it back and compares. It also
   verifies that `kernel2`/`rootfs2` carry the uImage/squashfs magics (`hibymod recovery_ok`),
   that `ota` block 2 can be written and read (the counter), and that the card holds one valid
   `.upt`. This covers a bad or incomplete write, the only thing that otherwise bricks.
2. `S00bootguard` + `bgwd` in the rootfs used with our kernel cover a userland that never gets
   healthy or wedges: back to stock recovery on the 3rd start. The recovery key (PREV for
   1.5 s while the logo shows) covers "I want out" and a system that boots but misbehaves.
3. Our kernel arms the watchdog early and runs the counter from a `late_initcall` (§7, next
   step, not built yet). That covers hangs between the MTD probe and init: driver init,
   root mount, a missing init.
4. Last resort, if a kernel never gets that far: boot ROM USB boot by holding PREV at power-on
   (§6, unverified), plus our own loader (not built). Until (4) exists, **an R3 II whose new
   kernel dies before the MTD probe stays dead**. That risk is what the user must accept in
   the warning.

**R1:** same 1–3; instead of 4, **hold Volume Up while switching on** (SPL level, works even if
the kernel never starts), provided that unit's Vol+ reads 1600..1800 mV (§5). NEXT is PC28 on
the R1, so the same caveat applies: do not hold NEXT at power-on.

**Owner checks on the device (all read-only or harmless; nothing flashes):**

1. *Ladder levels* (§5): `adb -d push os/kernel44/recovery/sadc_probe.sh /tmp/ && adb -d shell sh
   /tmp/sadc_probe.sh 30`, holding each key and combination for 3 s. R3 II: confirm no row says
   `kernel2`. R1: note the Vol+ mV.
2. *R1 Vol+ recovery* (harmless, boots stock recovery):
   1. power off; card without a `.upt`;
   2. hold Vol+, press POWER, keep holding until the screen shows *Updater*;
   3. it should say *Insert TF PLS*;
   4. hold POWER to switch off;
   5. switch on normally: the main system boots, because the recovery reset the flag.
   This also confirms that the R1 SPL behaves like the R3 II dump.
3. *USB boot by PC28* (§6):
   1. power off, connect USB to a PC;
   2. hold PREV (R3 II) / NEXT (R1), press POWER;
   3. check `lsusb` (WSL `usbipd list`) or Device Manager for VID `a108`;
   4. release, hold POWER ~10 s.
4. *Recovery identity* (read-only):
   `adb -d shell "nanddump -q -l 2048 -a /dev/mtd3ro | head -c 64 | od -An -c; md5sum /dev/mtd3ro /dev/mtd4ro"`.
   Compare the `kernel2` uImage name/size with the stock xImage header, and, if desired, unpack
   a copy of `mtd4` on the PC to diff it against `~/hiby/rec`. This tells whether §8 ran the
   real recovery.
5. *Restart path*: `echo wdt > /proc/jz/reset/reset` from ADB should restart (not power off)
   the player. The guard relies on it, and `hibyguard` already restarts the same way through
   the watchdog.
