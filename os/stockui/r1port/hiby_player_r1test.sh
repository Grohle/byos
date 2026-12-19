#!/bin/sh
# R1 port, phase 1 (VM image only, never shipped): replaces the stock hiby_player.sh in a private
# copy of the R1 rootfs. Installs the test build from /opt/r1port into /usr/data/hibymod, preloads
# the library into hiby_player and keeps hibyshell running (like the ByOS hiby_player.sh edit).
killall    hiby_player    >/dev/null 2>&1
killall -9 hiby_player    >/dev/null 2>&1
HM=/usr/data/hibymod
mkdir -p /tmp/hibymod $HM/shell $HM/preload
for f in /opt/r1port/shell/* /opt/r1port/shell/icons; do
    n=$(basename "$f")
    [ -e "$HM/shell/$n" ] || cp -a "$f" "$HM/shell/$n"
done
cmp -s /opt/r1port/hibyshell $HM/shell/hibyshell || cp /opt/r1port/hibyshell $HM/shell/hibyshell
chmod 755 $HM/shell/hibyshell
cmp -s /opt/r1port/hibymod_disp.so $HM/preload/hibymod_disp.so || cp /opt/r1port/hibymod_disp.so $HM/preload/hibymod_disp.so
[ -f /opt/r1port/no_r1port ] && exec /usr/bin/hiby_player
export LD_PRELOAD=$HM/preload/hibymod_disp.so
(
    while true; do
        sleep 3
        s=$(cut -d. -f1 /proc/uptime)
        LD_PRELOAD= $HM/shell/hibyshell </dev/null >/dev/null 2>&1
        echo "hibyshell exit rc=$? after $(( $(cut -d. -f1 /proc/uptime) - s )) s" >> /tmp/hibymod/shell_exits.txt
    done
) &
(   # logs to the SD every 5 s (readable offline with mtools when the console is busy)
    while true; do
        sleep 5
        L=/usr/data/mnt/sd_0/r1port
        [ -d /usr/data/mnt/sd_0 ] || continue
        mkdir -p $L
        cp /tmp/hibymod/shell.log /usr/data/hibymod/disp.log /tmp/hibymod/shell_exits.txt $L/ 2>/dev/null
        { cat /proc/uptime; free; ps; cat /proc/bus/input/devices; } > $L/status.txt 2>&1
        sync
    done
) </dev/null >/dev/null 2>&1 &
# The player's first open of /dev/sa_hgl_dma allocates its 6 MiB DMA buffer as ONE order-11 block:
# after the copies above it can fail and the player never draws. The real install path does the
# same (hibyos_install.sh mem_settle after an install): use it.
/usr/bin/hibyos_install.sh settle
# R1 V2.0's kernel has no compaction: when the copies above left no 8 MiB block, boot once more
# (the copies are done; the next boot copies nothing). Same rule as the installer's boot step.
if [ ! -w /proc/sys/vm/compact_memory ] && [ "$(awk '{ for (i = 16; i <= NF; i++) n += $i } END { print n + 0 }' /proc/buddyinfo)" = 0 ] \
   && [ ! -f /usr/data/hibymod/r1test_rebooted ]; then
    touch /usr/data/hibymod/r1test_rebooted; sync; reboot; sleep 30
fi
rm -f /usr/data/hibymod/r1test_rebooted
# stdin not the console: keep the console's input for vmsh.py
/usr/bin/hiby_player </dev/null
sleep 1
reboot
