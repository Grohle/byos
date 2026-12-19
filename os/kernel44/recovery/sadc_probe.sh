#!/bin/sh
# sadc_probe.sh: READ-ONLY look at what the stock SPL would see on the key ladder.
#
#   sh sadc_probe.sh [SECONDS]     (default 20; run as root over ADB on the stock firmware)
#
# Prints 10 lines a second: the raw SADC channel 0 value (key ladder), the millivolts
# the stock SPL computes from it (raw * 3300 / 4096, truncated), whether the SPL would
# boot the recovery slot at that level (1600..1800 mV inclusive, see
# docs/research_bootloader.md §4), and the PC28 / PC31 GPIO levels (PREV or NEXT, POWER).
# Hold a key or a combination of keys while it runs and read the verdict column.
#
# It only reads registers through busybox devmem (/dev/mem): the X1600 SADC data
# register ADVDAT (0x10070010, ch0 = bits 0..11), ADENA (0x10070000) and the GPIO port C
# PIN register (0x10010200). Nothing is written. The value is the last conversion the
# stock key driver (keyboard_adc, 100 ms poll) started, so a key shows up within
# ~100 ms. If ADENA bit 0 never shows 1 and the value never changes, the driver is not
# sampling: then read the levels with the driver's own debug output instead
# (echo 1 > /sys/module/keyboard_adc/parameters/debug, if writable; dmesg).
T=${1:-20}
command -v devmem >/dev/null || { echo "no devmem in this busybox"; exit 1; }
[ -e /dev/mem ] || { echo "no /dev/mem"; exit 1; }
echo "t(s)  raw   mV    SPL-would-boot  PC28  PC31  ADENA"
i=0
while [ $i -lt $((T * 10)) ]; do
    d=$(devmem 0x10070010 32) || exit 1
    e=$(devmem 0x10070000 32)
    g=$(devmem 0x10010200 32)
    raw=$(( d & 0xfff ))
    mv=$(( raw * 3300 / 4096 ))
    if [ $mv -ge 1600 ] && [ $mv -le 1800 ]; then v="kernel2 (recovery)"; else v="kernel"; fi
    printf "%-5s %-5d %-5d %-15s %-5d %-5d %s\n" "$((i / 10)).$((i % 10))" $raw $mv "$v" \
        $(( (g >> 28) & 1 )) $(( (g >> 31) & 1 )) "$e"
    usleep 100000
    i=$((i + 1))
done
