#!/bin/sh
# s1strace.sh PROC SECS [SYSCALLS]   -- per-thread syscall counts of PROC for SECS seconds
# (strace -f -o, then counted per tid+syscall; ioctls also per fd target + request).
# strace perturbs timing a lot under TCG: use the counts, not the latencies.
P=$(pidof $1 | cut -d' ' -f1)
SECS=${2:-10}
EX=${3:+-e trace=$3}
strace -f -p $P $EX -o /tmp/s1st.raw 2>/dev/null &
S=$!
sleep $SECS
kill -INT $S
sleep 2
echo "## per tid+syscall ($1 pid $P, ${SECS}s)"
sed -n 's/^\([0-9]*\) *\([a-z_0-9]*\)(.*/\1 \2/p' /tmp/s1st.raw \
    | sort | uniq -c | sort -rn | while read n tid sc; do
        echo "$n $tid $(cat /proc/$P/task/$tid/comm 2>/dev/null | tr ' ' '_') $sc"
    done | head -60
echo "## ioctl by fd target and request"
sed -n 's/^[0-9]* *ioctl(\([0-9]*\), \([A-Za-z_0-9]*\).*/\1 \2/p' /tmp/s1st.raw | sort | uniq -c | sort -rn \
    | while read n fd rq; do echo "$n $(readlink /proc/$P/fd/$fd) $rq"; done | head -20
rm -f /tmp/s1st.raw
