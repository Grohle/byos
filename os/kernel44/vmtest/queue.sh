#!/bin/bash
K=/home/alber/hiby/os-work/kernel44; X=/home/alber/hiby/os-work/kernel44/build/out
run() {
  while pgrep -f "$K/vm/qemu-x1600" >/dev/null || pgrep -f "$K/vm/snap/k4boot" >/dev/null; do sleep 10; done
  TAP=${7:-} NOSTOP=${8:-0} $K/vm/launch.sh "$1" "$2" "$3" "$4" "$5" "$6" || { echo "STOP: launch refused for $1"; exit 1; }
  sleep 5; while pgrep -f "$K/vm/snap/k4boot-$1.sh" >/dev/null; do sleep 10; done
  echo "$(date +%T) finished $1: $(tail -1 $K/logs/run-$1.out)"
}
V2=$X/xImage-r3ii_2025-k4-cpufreq-v2
run v2-zram     r3ii_2025 $V2 $K/confs/zram.conf 900 1
run stock-soak  r3ii_2025 stock $K/confs/info.conf 420 1 "" 1
run v2z-p64a    r3ii_2025 $V2 $K/confs/pressure_zram.conf 1500 1
run v2z-p64b    r3ii_2025 $V2 $K/confs/pressure_zram.conf 1500 1
run stock-p64b  r3ii_2025 stock $K/confs/pressure.conf 1500 1
run v2n-p64     r3ii_2025 $V2 $K/confs/pressure.conf 1500 1
run r1-stock-p64 r1 stock $K/confs/pressure.conf 1500 1 240,395
run r1-v2z-p64  r1 $V2 $K/confs/pressure_zram.conf 1500 1 240,395
run stock-cywd  r3ii_2025 stock $K/confs/info.conf 1200 0
run v2-cywd     r3ii_2025 $V2 $K/confs/info.conf 1200 0
echo QUEUE3_DONE
