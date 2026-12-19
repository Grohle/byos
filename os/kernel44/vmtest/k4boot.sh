#!/bin/bash
# k4boot.sh NAME MODEL KERNEL(or "stock") CONF(probe mode file or "none") [TIMEOUT_S] [SKIP_CYWDHD=1]
# Builds a NAND image (debug mtd0, stock rootfs of MODEL + K4 probe overlay), boots it in the
# private QEMU copy, waits for "K4: PROBE_DONE", takes screendumps, kills only its own QEMU.
set -euo pipefail
K=$HOME/hiby/os-work/kernel44
NAME=$1; MODEL=$2; KERNEL=$3; CONF=$4; TMO=${5:-900}; SKIP=${6:-1}
R=$K/runs/$NAME; rm -rf "$R"; mkdir -p "$R"
OV=$R/overlay; cp -a $K/overlay-base "$OV"; chmod 755 "$OV/etc/init.d/S99k4probe" "$OV/usr/bin/k4memhog"
[ "$CONF" != none ] && cp "$CONF" "$OV/etc/k4.conf"
UPT=$HOME/hiby/orig/r3ii_2025.upt; [ "$MODEL" = r1 ] && UPT=$HOME/hiby/orig/r1.upt
MTD0=${MTD0:-$HOME/hiby/tmp/mtd0_debug.bin}
ARGS=(--out "$R/nand.bin" --model "$MODEL" --ota kernel --theme 2 --uboot "$MTD0" --upt "$UPT" --overlay "$OV")
[ "$SKIP" = 1 ] && ARGS+=(--skip-cywdhd)
[ "$KERNEL" != stock ] && ARGS+=(--kernel "$KERNEL")
python3 $K/vm/nand_image.py "${ARGS[@]}" > "$R/image.log"
export LD_LIBRARY_PATH="$K/vm/qemu-deps/usr/lib/x86_64-linux-gnu:$K/vm/qemu-deps/lib/x86_64-linux-gnu"
MON=$R/mon.sock
$K/vm/qemu-x1600 -M x1600 -m 64M -nographic -monitor "unix:$MON,server,nowait" \
  -machine "flash-file=$R/nand.bin,hiby-model=$MODEL" -serial "file:$R/serial.log" > "$R/qemu.out" 2>&1 &
QPID=$!; echo $QPID > "$R/qemu.pid"
hmp() { ~/hiby/venv/bin/python - "$MON" "$1" <<"PY"
import socket,sys,time
s=socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); s.settimeout(3)
time.sleep(0.3)
try: s.recv(65536)
except Exception: pass
s.sendall((sys.argv[2]+"\n").encode()); time.sleep(1.5)
try: print(s.recv(65536).decode(errors="replace"))
except Exception: pass
PY
}
shot() { hmp "screendump $R/$1.ppm" >/dev/null; ~/hiby/venv/bin/python -c "from PIL import Image; Image.open(\"$R/$1.ppm\").save(\"$R/$1.png\")" 2>/dev/null && echo "shot $R/$1.png"; }
t0=$(date +%s); shot_ui=0; st=TIMEOUT
while kill -0 $QPID 2>/dev/null; do
  sleep 5; t=$(( $(date +%s) - t0 ))
  if [ $shot_ui = 0 ] && grep -qa "K4: hiby_player pid=" "$R/serial.log"; then sleep 20; shot ui1; shot_ui=1
    if [ -n "${TAP:-}" ]; then  # liveness: tap X,Y and check the UI reacts
      hmp "qom-set /machine touch-x ${TAP%,*}" >/dev/null; hmp "qom-set /machine touch-y ${TAP#*,}" >/dev/null
      hmp "qom-set /machine touch-down 1" >/dev/null; sleep 0.3; hmp "qom-set /machine touch-down 0" >/dev/null
      sleep 10; shot ui2
    fi
  fi
  if [ "${post:-0}" = 0 ] && grep -qa "K4: player +15s" "$R/serial.log"; then
    post=1; shot post1
    if [ -n "${TAP:-}" ]; then
      hmp "qom-set /machine touch-x ${TAP%,*}" >/dev/null; hmp "qom-set /machine touch-y ${TAP#*,}" >/dev/null
      hmp "qom-set /machine touch-down 1" >/dev/null; sleep 0.3; hmp "qom-set /machine touch-down 0" >/dev/null
      sleep 10; shot post2
    fi
  fi
  [ "${NOSTOP:-0}" = 1 ] || { grep -qa "K4: PROBE_DONE" "$R/serial.log" && { st=DONE; break; }; }
  grep -qa "Kernel panic" "$R/serial.log" && { st=PANIC; sleep 3; break; }
  grep -qaE "System halted|reboot: Power down" "$R/serial.log" && { st=HALTED; sleep 3; shot halted; break; }
  [ $t -gt $TMO ] && break
done
shot final || true
kill $QPID 2>/dev/null || true; wait $QPID 2>/dev/null || true
echo "k4boot $NAME: $st after $(( $(date +%s) - t0 ))s; log $R/serial.log"
rm -f "$R/nand.bin" "$R"/*.ppm   # disk rule: drop the 128 MiB image once the run is over
