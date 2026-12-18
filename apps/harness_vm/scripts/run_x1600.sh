#!/bin/bash
# Run the custom QEMU X1600 machine (real HiBy R3 II 2025 / R1 boot path).
#
#   scripts/run_x1600.sh --flash nand-r3ii.bin [--model r3ii_2025|r1]
#       [--serial LOG] [--monitor none|unix:PATH,server,nowait] [--mem 64M]
#
# Build the machine once with scripts/build_qemu_x1600.sh; create the NAND image with
# x1600/nand_image.py (from the user's own mtd0 dump + .upt or kernel/rootfs files).
set -euo pipefail
VM=${VM:-${HIBY_VM:-$HOME/hiby/vm}}
Q=${QEMU_X1600:-$VM/x1600/qemu-system-mipsel}
DEPS=${QEMU_DEPS:-$VM/qemu-deps}
FLASH=""
MODEL="r3ii_2025"
SERIAL="$VM/x1600/serial.log"
MON="none"
MEM="64M"
EXTRA=()
while [ $# -gt 0 ]; do
    case "$1" in
        --flash|--nand) FLASH=$2; shift ;;
        --model) MODEL=$2; shift ;;
        --serial) SERIAL=$2; shift ;;
        --monitor) MON=$2; shift ;;
        --mem) MEM=$2; shift ;;
        *) EXTRA+=("$1") ;;
    esac
    shift
done
case "$MODEL" in
    r3ii_2025|r1) ;;
    *) echo "modelo no válido: $MODEL (usa r3ii_2025 o r1)" >&2; exit 2 ;;
esac
if [ -z "$FLASH" ]; then
    echo "usage: $0 --flash NAND_IMAGE [--model r3ii_2025|r1] [--serial LOG] [--monitor SPEC] [--mem 64M]" >&2
    exit 2
fi
[ -x "$Q" ] || { echo "missing $Q: run scripts/build_qemu_x1600.sh first" >&2; exit 1; }
[ -f "$FLASH" ] || { echo "missing NAND image: $FLASH" >&2; exit 1; }
mkdir -p "$(dirname "$SERIAL")"
if [ -d "$DEPS/usr/lib/x86_64-linux-gnu" ]; then
    export LD_LIBRARY_PATH="$DEPS/usr/lib/x86_64-linux-gnu:$DEPS/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
exec "$Q" -M x1600 -m "$MEM" -nographic -monitor "$MON" \
    -machine "flash-file=$FLASH,hiby-model=$MODEL" -serial "file:$SERIAL" "${EXTRA[@]}"
