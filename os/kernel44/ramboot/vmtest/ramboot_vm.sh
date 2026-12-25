#!/bin/bash
# VM tests of byos_ramboot.ko in the emulated X1600 (stock SPL, stock kernel in flash, stock
# rootfs plus the test hook S99ramboot). One QEMU at a time.
#   ramboot_vm.sh go|bad|hang [TIMEOUT_S]
#     go    stock kernel -> dry run -> RAM start of KERNEL -> zram on, player up again
#     bad   damaged, missing and cut images are refused; the stock system keeps running
#     hang  an image that only loops: the watchdog resets into the kernel in flash
# Inputs (the owner's own files, never in git): UBOOT (mtd0 dump), UPT (.upt), KERNEL (the
# image to start), KO (byos_ramboot.ko). Env: QEMU, DEPS, W (work dir), KEEP=1, WDT (s),
# QUIESCE, PRE (shell command run before the start), EARLY=1 (do not wait for the player),
# KOARGS (extra module parameters; default l2=1: the emulated CPU has no second-level cache,
# so the flush call is forced to run the same trampoline path as the real X1600), TB_MB.
set -uo pipefail
SCEN=${1:?usage: ramboot_vm.sh go|bad|hang [TIMEOUT_S]}
TMO=${2:-600}
HERE=$(cd "$(dirname "$0")" && pwd); REPO=${REPO:-$(cd "$HERE/../../../.." && pwd)}
VT=$REPO/os/kernel44/ramboot/vmtest
W=${W:-$HOME/hiby/os-work/ramboot}
STOCK_KERNEL=${STOCK_KERNEL:-$HOME/hiby/os-work/kernel44/stock/r3ii_2025/kernel}   # from the .upt
STOCK_ROOTFS=${STOCK_ROOTFS:-$HOME/hiby/os-work/kernel44/stock/r3ii_2025/rootfs}
UBOOT=${UBOOT:-$HOME/hiby/tmp/mtd0_debug.bin}               # mtd0 copy with "debug" for "quiet"
KERNEL=${KERNEL:-$HOME/hiby/os-work/kernel44/build/out/xImage-r3ii_2025-k4-cpufreq-v3}
KO=${KO:-$W/out/byos_ramboot.ko}
NI=${NI:-$HOME/hiby/os-work/kernel44/vm/nand_image.py}
QEMU=${QEMU:-$HOME/hiby/os-work/s1/bin/qemu-system-mipsel.s1}
DEPS=${DEPS:-$HOME/hiby/vm/qemu-deps}
pgrep -f "^[^ ]*qemu[^ ]* -M x1600" >/dev/null && { echo "another QEMU is running"; exit 1; }
R=$W/runs/$SCEN; rm -rf "$R"; mkdir -p "$R"
LOG=$R/serial.log; MON=$R/mon.sock
say() { echo "[$(date +%T)] $*" | tee -a "$R/run.txt"; }

AV=$(df -BG --output=avail /mnt/c | tail -1 | tr -dc 0-9)
[ "$AV" -ge 20 ] || { echo "C: has ${AV} GB free (< 20): stop"; exit 3; }
for f in "$STOCK_KERNEL" "$STOCK_ROOTFS" "$UBOOT" "$KERNEL" "$KO"; do
    [ -f "$f" ] || { echo "missing $f"; exit 1; }
done

OV=$R/overlay; mkdir -p "$OV/etc/init.d" "$OV/usr/bin" "$OV/usr/share/byos"
tr -d '\r' < "$VT/S99ramboot" > "$OV/etc/init.d/S99ramboot"; chmod 755 "$OV/etc/init.d/S99ramboot"
cp "$KO" "$OV/usr/bin/byos_ramboot.ko"
case $SCEN in
go|bad) cp "$KERNEL" "$OV/usr/share/byos/xImage" ;;
hang)
    # a well-formed uImage whose payload is "b .; nop" all over: it never comes up
    python3 - "$OV/usr/share/byos/loop.img" <<'EOF'
import struct, sys, zlib
data = struct.pack("<II", 0x1000ffff, 0) * (1536 * 1024 // 8)
h = struct.pack(">IIIIIIIBBBB32s", 0x27051956, 0, 0, len(data), 0x80F00000, 0x80F00000,
                zlib.crc32(data) & 0xffffffff, 5, 5, 2, 0, b"loop-test")
h = h[:4] + struct.pack(">I", zlib.crc32(h) & 0xffffffff) + h[8:]
open(sys.argv[1], "wb").write(h + data)
EOF
    ;;
*) echo "unknown scenario $SCEN"; exit 2 ;;
esac
printf 'MODE=%s\nWDT=%s\nQUIESCE=%s\nPRE="%s"\nEARLY=%s\nKOARGS="%s"\n' "$SCEN" "${WDT:-120}" \
    "${QUIESCE:-1}" "${PRE:-}" "${EARLY:-0}" "${KOARGS-l2=1}" \
    > "$OV/etc/ramboot.conf"

python3 "$NI" --out "$R/nand.bin" --model r3ii_2025 --theme 2 --uboot "$UBOOT" \
    --ota kernel --kernel "$STOCK_KERNEL" --rootfs "$STOCK_ROOTFS" --overlay "$OV" \
    --skip-cywdhd > "$R/image.log" 2>&1 || { cat "$R/image.log"; exit 1; }

export LD_LIBRARY_PATH="$DEPS/usr/lib/x86_64-linux-gnu:$DEPS/lib/x86_64-linux-gnu"
# tb-size: with QEMU's default 1 GiB translation cache the 1.3 million blocks translated for
# the first kernel stay attached to their RAM pages after the jump, and every store of the
# second kernel into such a page walks them: it runs about 100 times slower and the watchdog
# fires before userland is up (measured: 65 s to reach init instead of 0.85 s). A small cache
# is flushed whole every few seconds, which is the closest QEMU gets to real RAM. Nothing of
# this exists on hardware.
"$QEMU" -M x1600 -m 64M -nographic -S -accel "tcg,tb-size=${TB_MB:-16}" \
    -machine "flash-file=$R/nand.bin,hiby-model=r3ii_2025" \
    -chardev "socket,id=con,path=$R/con.sock,server=on,wait=off,logfile=$LOG,logappend=on" \
    -serial chardev:con -monitor "unix:$MON,server=on,wait=off" \
    -global ingenic-pdma.sink-bps=352800 -global ingenic-tcu.wdt-clrz=on ${QEMU_EXTRA:-} \
    </dev/null > "$R/qemu.out" 2>&1 &
QPID=$!
hmp() { python3 "$REPO/os/stockui/hmp.py" -s "$MON" "$@"; }
for i in $(seq 100); do [ -S "$MON" ] && break; sleep 0.1; done
hmp cont >/dev/null
say "qemu $QPID started ($SCEN)"
t0=$(date +%s); st=TIMEOUT
while kill -0 $QPID 2>/dev/null; do
    sleep 5
    grep -qa "RB: DONE" "$LOG" && { st=DONE; break; }
    grep -qa "Kernel panic" "$LOG" && { st=PANIC; sleep 3; break; }
    [ $(( $(date +%s) - t0 )) -gt "$TMO" ] && break
done
sleep 2
hmp "screendump $R/final.ppm" >/dev/null 2>&1
python3 -c "from PIL import Image; Image.open('$R/final.ppm').save('$R/final.png')" 2>/dev/null \
    || "$HOME/hiby/venv/bin/python" -c "from PIL import Image; Image.open('$R/final.ppm').save('$R/final.png')" 2>/dev/null
kill $QPID 2>/dev/null; wait $QPID 2>/dev/null
say "$SCEN: $st after $(( $(date +%s) - t0 )) s; SPL runs $(grep -ac 'adc key:' "$LOG"); kernels started: $(grep -ac 'Linux version' "$LOG")"
grep -a "RB: " "$LOG" | tail -40
[ "${KEEP:-0}" = 1 ] || rm -f "$R/nand.bin" "$R/final.ppm"
