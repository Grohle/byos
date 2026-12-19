#!/bin/sh
# s1zram.sh HOG_MB HOLD_S "COMM ..."   (our kernel with zram swap on)
# Phase A: memory pressure (tmpfs hog of HOG_MB) with all threads running.
# Phase B: same pressure with the listed hiby_player threads frozen (s1thr freeze).
# Reports per process VmRSS/VmSwap, zram mm_stat and playback position continuity.
HOG=${1:-14}; HOLD=${2:-30}; SET=$3
P=$(pidof hiby_player | cut -d' ' -f1)
pos() { /tmp/hibyplay pos 2>&1 | tail -1 | sed 's/.* pos=\([0-9]*\).*state=\([0-9-]*\) index=\([0-9-]*\).*/pos=\1 state=\2 idx=\3/'; }
mem() {
    for n in hiby_player hibyshell sys_server bluealsa bluetoothd; do
        for i in $(pidof $n); do
            echo "  $n $(grep -E '^(VmRSS|VmSwap)' /proc/$i/status | tr -s ' \t' ' ' | tr '\n' ' ')"
        done
    done
    echo "  $(grep -E '^(MemFree|MemAvailable|Cached|SwapFree|Shmem):' /proc/meminfo | tr -s ' ' | tr '\n' ' ')"
    echo "  zram mm_stat: $(cat /sys/block/zram0/mm_stat 2>/dev/null)  vmstat: $(grep -E '^(pswpin|pswpout|pgmajfault|workingset_refault)' /proc/vmstat | tr '\n' ' ')"
}
phase() {
    echo "== $1"
    echo " start $(pos)"; mem
    dd if=/dev/urandom of=/tmp/s1hog bs=1024k count=$HOG 2>/dev/null
    echo " hog ${HOG} MB written $(pos)"
    sleep $HOLD
    echo " after ${HOLD}s $(pos)"; mem
    rm -f /tmp/s1hog
    sleep 5
    echo " hog removed $(pos)"; mem
}
phase "A: pressure, all threads running"
TIDS=""
for t in /proc/$P/task/*; do
    c=$(tr ' ' '_' < $t/comm)
    for w in $SET; do [ "$c" = "$w" ] && TIDS="$TIDS ${t##*/}"; done
done
/tmp/s1thr freeze 0 $TIDS > /tmp/s1fz.log 2>&1 &
FZ=$!
sleep 3
echo "frozen: $(grep -c ^frozen /tmp/s1fz.log) threads"
phase "B: pressure, UI threads frozen"
kill -INT $FZ; sleep 3
echo "unfrozen $(pos)"
sleep 10
echo "10 s later $(pos)"; mem
