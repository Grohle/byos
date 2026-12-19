#!/bin/bash
# End-to-end smoke test of the X1600 QEMU machine with the user's own dumps/firmware:
# builds a NAND image (mtd0 dump + .upt or xImage/rootfs.squashfs), boots the real
# HiBy SPL + stock kernel + stock squashfs rootfs + display init, and checks the log.
# No physical device is touched. Works for the HiBy R3 II (2025) and HiBy R1.
#
#   bash apps/harness_vm/scripts/x1600_smoke.sh
#   MODEL=r1 bash apps/harness_vm/scripts/x1600_smoke.sh
# Env: MODEL (r3ii_2025|r1), UBOOT, UPT (per-model default under ~/hiby), or KERNEL/ROOTFS,
#      VM (default ~/hiby/vm), OTA=kernel|kernel2
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
HARNESS=$(dirname "$HERE")
VM=${VM:-${HIBY_VM:-$HOME/hiby/vm}}
MODEL=${MODEL:-r3ii_2025}
case "$MODEL" in
    r3ii_2025)
        UBOOT_DEFAULT="$HOME/hiby/bootloader/mtd0_uboot.bin"
        UPT_DEFAULT="$HOME/hiby/orig/r3ii_2025.upt"
        ;;
    r1)
        UBOOT_DEFAULT=""
        for p in "$HOME/hiby/bootloader/mtd0_r1.bin" \
                 "$HOME/hiby/bootloader/mtd0_uboot_r1.bin" \
                 "$HOME/hiby/bootloader/r1_mtd0.bin"; do
            [ -f "$p" ] && { UBOOT_DEFAULT=$p; break; }
        done
        UPT_DEFAULT="$HOME/hiby/orig/r1.upt"
        ;;
    *) echo "invalid MODEL: $MODEL (use r3ii_2025 or r1)" >&2; exit 2 ;;
esac
UBOOT=${UBOOT:-$UBOOT_DEFAULT}
UPT=${UPT:-$UPT_DEFAULT}
KERNEL=${KERNEL:-}
ROOTFS=${ROOTFS:-}
OTA=${OTA:-kernel}
OUT=${OUT:-$VM/x1600/nand-smoke-$MODEL.bin}
SERIAL=${SERIAL:-$VM/logs/x1600-smoke-$MODEL-serial.log}
LOGDIR=$(dirname "$SERIAL")
mkdir -p "$(dirname "$OUT")" "$LOGDIR"
[ -f "$UBOOT" ] || { echo "missing mtd0 dump: $UBOOT (set UBOOT=...)" >&2; exit 1; }

ARGS=(--out "$OUT" --uboot "$UBOOT" --ota "$OTA" --model "$MODEL")
if [ -n "$KERNEL" ] || [ -n "$ROOTFS" ]; then
    [ -n "$KERNEL" ] && ARGS+=(--kernel "$KERNEL")
    [ -n "$ROOTFS" ] && ARGS+=(--rootfs "$ROOTFS")
else
    [ -f "$UPT" ] || { echo "missing .upt: $UPT (set UPT=... or KERNEL/ROOTFS)" >&2; exit 1; }
    ARGS+=(--upt "$UPT")
fi
python3 "$HARNESS/x1600/nand_image.py" "${ARGS[@]}" > "$LOGDIR/x1600-smoke-image.log"

rm -f "$SERIAL"
"$HERE/run_x1600.sh" --flash "$OUT" --model "$MODEL" --serial "$SERIAL" > "$LOGDIR/x1600-smoke-vm.out" 2>&1 &
pid=$!
cleanup() { kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; }
trap cleanup EXIT
ok=0; panic=0
for i in $(seq 1 400); do
    if grep -qa "Kernel panic" "$SERIAL" 2>/dev/null; then panic=1; break; fi
    if grep -qa "Starting mdev" "$SERIAL" 2>/dev/null && \
       grep -qa "Finish display" "$SERIAL" 2>/dev/null; then ok=1; break; fi
    kill -0 "$pid" 2>/dev/null || break
    sleep 0.1
done
cleanup
trap - EXIT
if [ "$panic" = 1 ] || [ "$ok" != 1 ]; then
    echo "FAIL: X1600 boot did not reach userspace/init display" >&2
    tail -80 "$SERIAL" 2>/dev/null || true
    exit 1
fi
grep -qa "U-Boot SPL 2013.07" "$SERIAL" || { echo "FAIL: no U-Boot SPL banner" >&2; exit 1; }
grep -qa "MIPS: machine is ingenic,x1600_halley6_module_base" "$SERIAL" || { echo "FAIL: stock kernel did not run" >&2; exit 1; }
grep -qa "Linux version 4.4.94" "$SERIAL" || { echo "FAIL: stock kernel did not print its banner" >&2; exit 1; }
grep -qa "Starting mdev" "$SERIAL" || { echo "FAIL: stock rootfs init did not run (NAND/rootfs mount)" >&2; exit 1; }
grep -qa "Starting display" "$SERIAL" || { echo "FAIL: /linuxrc display init missing" >&2; exit 1; }
grep -qa "Finish display" "$SERIAL" || { echo "FAIL: display init did not finish" >&2; exit 1; }
echo "x1600_smoke[$MODEL]: OK (SPL -> stock Linux 4.4.94 -> X1600/Winbond NAND -> squashfs rootfs -> userspace/display)"
