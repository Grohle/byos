#!/bin/sh
# Guest-side fidelity smoke test: kernel flags, zram/swap, ALSA dummy card, realistic pressure.
# Output goes to /mnt/share/fidelity.log (9p). Run as /hiby/fidelity_test.sh or via share/autorun.sh.
{
echo "=== cmdline"; cat /proc/cmdline
echo "=== uname"; uname -a
echo "=== meminfo"; grep -E 'MemTotal|MemFree|MemAvailable|Buffers|Cached|Swap' /proc/meminfo
echo "=== zram"; ls -l /sys/block/zram0 /dev/zram0 2>&1
cat /proc/swaps 2>&1
cat /sys/block/zram0/mm_stat 2>&1
echo "=== sound"; cat /proc/asound/cards 2>&1; ls -l /dev/snd 2>&1
/hiby/bin/sndprobe 2>&1
echo "=== pressure"
echo 100 > /proc/sys/vm/swappiness 2>/dev/null
/hiby/bin/memhog --anon 24 --file 8 >/tmp/fid_memhog.log 2>&1 &
mh=$!
sleep 3
grep -E 'MemTotal|MemFree|MemAvailable|Swap' /proc/meminfo
cat /proc/swaps 2>&1
cat /sys/block/zram0/mm_stat 2>&1
kill $mh 2>/dev/null
echo "=== DONE"
} > /mnt/share/fidelity.log 2>&1
