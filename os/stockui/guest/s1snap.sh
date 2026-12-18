#!/bin/sh
# s1snap.sh OUT [smaps]  -- one text snapshot of the guest's CPU/thread/memory state.
# Needs /tmp/s1stat (tools/s1stat.c; pushed by s1measure.py). Sections start with "## ".
# Diff two snapshots on the host with os/stockui/s1measure.py.
OUT=${1:-/tmp/s1snap.txt}
S=/tmp/s1stat
{
echo "## time"
cat /proc/uptime
echo "## stat"
grep -E "^(cpu|ctxt|intr|processes|procs_)" /proc/stat | cut -c1-200
echo "## interrupts"
cat /proc/interrupts
echo "## meminfo"
cat /proc/meminfo
echo "## vmstat"
cat /proc/vmstat
echo "## threads"
$S threads
echo "## procs"
$S procs
if [ "$2" = smaps ]; then
    for name in hiby_player hibyshell hibyguard sys_server bluetoothd bluealsa dbus-daemon; do
        for pid in $(pidof $name); do
            echo "## smaps $name $pid"
            $S smaps $pid
        done
    done
fi
echo "## end"
} > $OUT 2>/dev/null
