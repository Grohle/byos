#!/bin/bash
# launch.sh NAME MODEL KERNEL CONF [TMO] [SKIP]
# Runs a private snapshot of k4boot.sh detached (editing k4boot.sh while a run
# reads it is what broke the 12:3x runs: "line 42: dev/null"). Rules: one QEMU of
# ours at a time, wait while MemAvailable < 8 GB.
K=$HOME/hiby/os-work/kernel44; mkdir -p $K/vm/snap $K/logs
if pgrep -f "$K/vm/qemu-x1600" >/dev/null; then echo "another K4 QEMU is running: not launching $1"; exit 1; fi
AV=$(df -BG --output=avail /mnt/c | tail -1 | tr -dc 0-9); if [ "$AV" -lt 5 ]; then echo "C: has ${AV}G free (<5G): not launching $1"; exit 3; fi
while [ "$(free -m | awk "/^Mem:/{print \$7}")" -lt 8192 ]; do echo "waiting: MemAvailable < 8 GB"; sleep 30; done
cp $K/vm/k4boot.sh $K/vm/snap/k4boot-$1.sh
setsid nohup $K/vm/snap/k4boot-$1.sh "$@" > $K/logs/run-$1.out 2>&1 < /dev/null &
sleep 3; echo "launched $1"
