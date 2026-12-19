#!/bin/bash
# S1 testbed: run the X1600 (HiBy R3 II 2025) QEMU machine with
#   - console UART2 (ttyS2)  -> -serial #0 -> unix socket DIR/con.sock, logged to
#                               DIR/serial.log (the stock "-/bin/sh" respawned on the
#                               console by inittab also accepts input there)
#   - UART0 (ttyS0) is the Bluetooth HCI UART: no -serial for it, so the QEMU build
#                               with patch 0003 (V1a) attaches its BT HCI stub there
#   - HMP monitor            -> unix socket DIR/mon.sock (screendump etc.)
#   - SD card on MSC0        -> -drive if=sd,index=0 (DIR/sd.img)
#
#   run_vm.sh DIR [extra qemu args]       (DIR from mkvm.py: nand.bin [+ sd.img])
#
# Uses a PRIVATE copy of the QEMU binary (QEMU env var or $S1/bin/qemu-system-mipsel).
# Writes DIR/qemu.pid; stop with: kill $(cat DIR/qemu.pid)  (never killall qemu).
set -euo pipefail
DIR=$(cd "$1" && pwd); shift
S1=${S1:-$HOME/hiby/os-work/s1}
Q=${QEMU:-$S1/bin/qemu-system-mipsel.s1}
# PCM: the X1600 AIC is not modelled; with qemu/0101-s1-pdma-i2s-sink.patch the AIC TX
# DMA request (0x3E) is consumed at SINK_BPS bytes/s (0 = off): 352800 = 44.1 kHz x 2 x 32 bit
SINK_BPS=${SINK_BPS:-352800}
# Watchdog: the X1600 4.4 driver pings with TCSR bit 10 (counter clear); with
# qemu/0102-s1-tcu-wdt-clrz.patch WDT_CLRZ=on honours it (off = the old reset-loop model)
DEPS=${QEMU_DEPS:-$HOME/hiby/vm/qemu-deps}
MEM=${MEM:-64M}
# MODEL=r1: the HiBy R1 machine (480x800 DPU, CST816S touch, NEXT key on PC28; its SD is also
# MSC1 with card-detect on PB22, apps/harness_vm/x1600/R1_HARDWARE.md)
MODEL=${MODEL:-r3ii_2025}
[ -x "$Q" ] || { echo "missing $Q" >&2; exit 1; }
[ -f "$DIR/nand.bin" ] || { echo "missing $DIR/nand.bin" >&2; exit 1; }
if [ -d "$DEPS/usr/lib/x86_64-linux-gnu" ]; then
    export LD_LIBRARY_PATH="$DEPS/usr/lib/x86_64-linux-gnu:$DEPS/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
SD=()
if [ -f "$DIR/sd.img" ] && [ -z "${NO_SD:-}" ]; then
    # R3 II: the SD slot is MSC1 (soc_msc.sh: msc1 removable, cd=PB22 active low,
    # pwr=PA13); QEMU wires no card-detect line for MSC1 and its GPIO inputs idle
    # high (= "no card"). PB22 is pulled low over HMP BEFORE the guest runs (-S,
    # qom-set, cont): pulling it low at run time leaves the CD interrupt pending
    # forever in this QEMU build (guest stuck in ingenic_cascade, verified).
    SD=(-S -drive "if=sd,index=1,file=$DIR/sd.img,format=raw")
fi
rm -f "$DIR/mon.sock" "$DIR/con.sock"
"$Q" -M x1600 -m "$MEM" -nographic \
    -machine "flash-file=$DIR/nand.bin,hiby-model=$MODEL" \
    -chardev "socket,id=con,path=$DIR/con.sock,server=on,wait=off,logfile=$DIR/serial.log,logappend=on" \
    -serial chardev:con \
    -monitor "unix:$DIR/mon.sock,server=on,wait=off" \
    -global "ingenic-pdma.sink-bps=$SINK_BPS" \
    -global "ingenic-tcu.wdt-clrz=${WDT_CLRZ:-on}" \
    "${SD[@]}" "$@" </dev/null >"$DIR/qemu.out" 2>&1 &
echo $! > "$DIR/qemu.pid"
if [ ${#SD[@]} -gt 0 ]; then
    for i in $(seq 100); do [ -S "$DIR/mon.sock" ] && break; sleep 0.1; done
    python3 "$(dirname "$0")/hmp.py" -s "$DIR/mon.sock" "qom-set /machine/gpio pb 0xffbfffff" >/dev/null
    python3 "$(dirname "$0")/hmp.py" -s "$DIR/mon.sock" "cont" >/dev/null
fi
echo "qemu pid $(cat "$DIR/qemu.pid"); serial $DIR/serial.log; console/shell $DIR/con.sock (vmsh.py); monitor $DIR/mon.sock"
