# HiBy R1 (X1600E) hardware and firmware notes

Collected from the user's own `r1.upt` (v1.6), its extracted kernel/rootfs and
the stock module-driver parameters loaded by that rootfs. **No HiBy firmware or
decompiled code is stored in this repository**; only this factual reference and
the tools that consume the user's own dumps at run time.

The R1 and R3 II (2025) share the X1600/X1600E SoC family, SPL boot path, SPI
NAND, AXP2101 + CW2015 power pair and DPU; many R3 II dumps therefore double as
"known-good X1600" material when only the R1 `.upt` is available.

## Firmware package (`r1.upt`, v1.6)

| Item | Value |
|---|---|
| Container | HiBy `.upt` (ISO 9660 + Rock Ridge, `ota_v0/`) |
| Manifest | `ota_version=0`; images `kernel` → `xImage` (3,731,520 B, md5 `022410af2bb16150f9597d14098dfe42`) and `rootfs` → `rootfs.squashfs` (37,507,072 B, md5 `9c8b3a941dc2324ed6a641760928959c`) |
| Product config | `/usr/resource/config.json`: company HiBy, device `R1`, version `1.6`, `usb_pid 0x0101`, `dac_pid 0x0004`, `vid 0x32BB`, screen 480×800 |
| Kernel | Linux `4.4.94+` (gcc 5.2.0 Ingenic r3.2.1), `#12 PREEMPT Mon Dec 29 18:21:01 CST 2025` |
| Rootfs | lzo squashfs, block size 128 KiB; `/usr/resource/layout/{theme1,theme2}` and `/usr/resource/litegui/{theme1,theme2}`; GUI uses `theme2` |
| First boot | `/usr/data` contains only `asound.conf`; the wizard writes language/region/time-zone settings over UBI `userdata` |
| Defaults | headset volume 20, warn 34, lock 50 |
| Bluetooth names | `HiBy R1`; combo radio firmware `BCM4343A1` (`lib/firmware/bt_bcm/*.hcd`, `lib/firmware/wifi_bcm/{fw_bcm43438a1.bin,cyw43438-7.46.58.35.bin}`) |

`nand_image.py --upt r1.upt` verifies the MD5 chunk chain, extracts `xImage` and
`rootfs.squashfs`, and writes them into the X1600 NAND layout. Because only the
`.upt` is needed for the kernel/rootfs, the R3 II X1600 `mtd0` dump can serve as
the SPL when no R1-specific `mtd0` dump exists (tested; the SPL loads the R1
kernel/rootfs and the stock partition table matches).

## NAND layout (from the shared X1600 `mtd0` table at 0x5800)

| Partition | Offset | Size | Notes |
|---|---:|---:|---|
| `uboot` | `0x00000000` | 512 KiB | HiBy SPL / `mtd0` |
| `kernel` | `0x00080000` | 5 MiB | stock `xImage` |
| `rootfs` | `0x00580000` | 45 MiB | stock squashfs |
| `kernel2` | `0x03280000` | 5 MiB | recovery slot |
| `rootfs2` | `0x03780000` | 24 MiB | recovery rootfs |
| `ota` | `0x04F80000` | 512 KiB | `ota:kernel` at +0, `theme:2` at +0x20000 |
| `userdata` | `0x05000000` | 48 MiB | UBI, first-boot settings |

The SPL is `U-Boot SPL 2013.07-g3fccbcd` (falcon boot), 16-bit SPL length from
the header; it reads the kernel from NAND and boots Linux directly. The stock
kernel prints `MIPS: machine is ingenic,x1600_halley6_module_base`, 64 MiB RAM,
and mounts the squashfs read-only.

## On-board devices and stock driver parameters

GPIO numbering below is `port * 32 + pin`; X1600 GPIO ports are at
`0x10010000` with stride `0x100` and PZ shadow at `0x700`.

| Block | Bus / pins | Stock driver / parameters | Emulation notes |
|---|---|---|---|
| Display | DPU 480×800 RGB565; LCD reset `PA31`, SPI CS `PA30`, SCK `PA00`, MOSI `PA01`, SPI bus 5, rails `bldo1`/`bldo2`; backlight PWM `PC00` @30 kHz, `max_brightness=101` | `lcd_lg35583.ko`, `pwm_backlight.ko`, `soc_fb.ko` (`frame_num=2`, pan sync) | DPU model + panel size from `-M x1600,hiby-model=r1`; boot logo and full UI verified |
| Touch | I2C1 (`PA28/29` are I2C0, `PB19/20` are I2C1 SCL/SDA), addr `0x15`; INT `PA16`, reset `PA17`, max 480×800, single touch | `cst8xx_touch.ko` (Hynitron CST816S) | `hiby-touch` I2C slave + `/machine touch-*`; INT pulses low/high per report |
| PMIC | I2C0, addr `0x34`, IRQ `PB23`; rails dcdc1–4, rtcldo, aldo1–4, bldo1/2, dldo1/2; charge limit 4.4 V | `axp2101.ko` | `hiby-axp2101` stub: chip ID `0x4A` at reg `0x03`; power status regs `0x00`/`0x01` drive `ac`/`usb` online and charging state |
| Fuel gauge | I2C0, addr `0x62`, INT `PA09`; 64-byte battery table passed as `fuel_gauge="18,0A,65,..."` | `cw2015.ko` | `hiby-cw2015` stub: SOC `0x04` (0..100), voltage `0x02/0x03` (≈305 µV/LSB), table `0x10..0x4F`, mode `0x08` bit 1; power-supply `battery` capacity/status |
| Codec / audio | CS43131 on bit-banged I2C bus 3 (`PB30` SCL, `PB31` SDA, 200 kHz), power `PB02`, reset `PB21`; sound card maps `cs43131.3-0030` | `i2c_gpio_add.ko`, `codec_cs43131.ko`, `soc_aic.ko`, `sa_hgl_dma.ko` (6 MiB), `x1600_hiby_r1_sound_card.ko` | card/AIC mapping probes; actual I2C codec registers/PCM not modelled yet |
| Headset / switch | earpods ADC channel 2, Headset ADC channel 1 (`2800..3300`); switch driver `sa_sound_switch` | `sa_sound_switch.ko`, `sa_earpods_adc.ko` | keys/ADC not modelled yet |
| Buttons | Power `PC31` active-low; Next `PC28` active-high (`KEY_NEXTSONG`); ADC channel 0 keys (`adc_init_value=3300`, ±100 mV): `0` = play/pause (164), `1000` = vol down (114), `1650` = vol up (115) | `keyboard_gpio_add.ko`, `keyboard_adc_multifunc.ko` | all modelled: `/machine key-power`, `key-next`, `adc-ch0-mv` (idle 3300 mV); bench keys POWER, NEXT, PLAY, VOLUP, VOLDOWN |
| LEDs / sensors | LED PWM `PC01` red, `PC02` blue; `tcs1421` config `PA09`/`PB24` | `leds_pwm_add.ko`, `tcs1421_add.ko` | not modelled |
| SD / MMC | MSC0 SDIO (non-removable, 4-bit, 50 MHz) for Wi-Fi; MSC1 SD card removable, CD `PB22`, power `PC25`, 4-bit | `soc_msc.ko` | MMC model present; no SDIO radio, optional `--skip-cywdhd` fast-boot |
| Wi-Fi / Bluetooth | BCM4343A1 combo: WLAN reg-on `PB03`, WLAN wake-host `PA08`, BT reg-on `PB04`, host-wake `PB05`; `cywdhd.ko`, BlueZ (`S43wifi_bcm_init_config`, `S80_bt_init`) | `cywdhd.ko` | Wi-Fi not modelled; Bluetooth: BT HCI UART is `ttyS0` (UART0, `brcm_patchram_plus … /dev/ttyS0`), answered by the controller-only `hiby-bthci` model (patch 0003), so `hci0` comes up; no radio |
| RTC / watchdog | X1600 OST/TCU/RTC; `rtc32k_init_on=0` | `soc_utils.ko`, `rmem_manager.ko` | modelled in the machine |
| USB | USB gadget mass storage role on boot (`system_if_usb_select_device`), VID/PID from `config.json` | DWC2 not wired for device role | UI shows USB role; not a full USB device model |

## Touch/power protocols seen from the stock drivers

- **CST816S (R1, I2C1 0x15)**: standard 8-bit register pointer. Driver reads
  from `0x00` (packet starts at `0x02` finger count, `0x03` XH/event bits,
  `0x04` XL, `0x05` YH/id, `0x06` YL, `0x07` pressure); probe reads `0xAA`,
  `0xA6`, `0xA8`. INT is active-low pulsed per report; the model reports every
  10 ms while touched and once on release (a repeated "no finger" frame makes
  the stock driver emit a phantom contact).
- **GT9xx (R3 II, I2C1 0x14)**: 16-bit big-endian register pointers; status at
  `0x814E` (`0x80 | count`), point 0 at `0x814F` (id, XL, XH, YL, YH, size,
  weight); version at `0x8140`, sensor id `0x814A`. The stock work function
  drops a point that comes within 2 jiffies of the last reported one, and the
  first point after boot/resume; the host clears `0x814E` after each read. The
  model therefore reports every 10 ms while touched and publishes a new frame
  only after the host's clear (unread frames are re-signalled), as the chip.
- **Screen-off**: after ~30 s idle the stock UI stops the DPU and sets the
  backlight to 0; both touch drivers suspend on the fb blank (GT9xx frees its
  IRQ) until POWER. The DPU model shows a dark panel (`/machine/dpu panel-on`).
- **AXP2101 (I2C0 0x34)**: regmap 8-bit; `0x03` chip ID `0x4A`; `0x00/0x01`
  status bits report VBUS/AC and charging (`0x60/0x40` charging, `0x10/0x00`
  discharging).
- **CW2015 (I2C0 0x62)**: regmap 8-bit; SOC at `0x04` (0..100), voltage at
  `0x02/0x03`, config table at `0x10..0x4F`, mode `0x08` bit 1, `0x0A` mode.

## Emulating from only `r1.upt`

1. Keep `r1.upt` and any compatible X1600 `mtd0` dump (R3 II dump works) outside
   the repo, e.g. under `~/hiby/orig/` and `~/hiby/bootloader/`.
2. Build QEMU once: `bash apps/harness_vm/scripts/build_qemu_x1600.sh`.
3. Create the NAND image with `nand_image.py --model r1 --theme 2 --skip-cywdhd
   --uboot <x1600 mtd0 dump> --upt r1.upt` (or let ByOS Bench do it after
   selecting **HiBy R1**; Bench shows the R3 II X1600 SPL as *SPL X1600
   compatible* when no R1-specific dump is present).
4. Run with `run_x1600.sh --model r1` or Bench; the stock wizard, main menu,
   top bar, touch, all physical keys and battery simulation are available.

Missing for deeper R1 fidelity: an original R1 `mtd0`/`userdata` dump (optional,
shared X1600 works), modelled BCM4343 SDIO Wi-Fi / Bluetooth HCI radio, CS43131
bit-banged I2C + AIC/I2S PCM path, headset/earpods ADC channels 1/2, and USB OTG.
