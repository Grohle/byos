#!/bin/sh
# SD s1/autorun.sh for the S1 testbed (run by etc/init.d/S00s1hook once the SD is mounted).
#  1. s1/install/: test builds put on the SD while the VM is off (mcopy), installed over ByOS
#     when they differ (hibymod_disp.so -> preload/, hibyshell -> shell/), then the guest is
#     restarted through hibyguard so the player loads the new library. Much faster than vmsh push.
#  2. every second: guard/shell logs and a status line copied to the SD (s1/w5/, per boot), so they
#     survive a reset (W5 capture).
SD=/usr/data/mnt/sd_0; [ -d $SD/s1 ] || SD=/data/mnt/sd_0
D=$SD/s1/w5; mkdir -p $D
n=$(cat $D/bootn 2>/dev/null || echo 0); n=$((n+1)); echo $n > $D/bootn
HM=/usr/data/hibymod
inst()   # inst SRC DST MODE
{
    [ -f "$1" ] && [ -f "$2" ] || return 1
    cmp -s "$1" "$2" && return 1
    cp "$1" "$2.s1new" && chmod "$3" "$2.s1new" && mv -f "$2.s1new" "$2" && echo "installed $1 -> $2" >> $D/install.$n.log
}
i=0
while [ ! -f $HM/payload_version ] && [ $i -lt 120 ]; do sleep 1; i=$((i+1)); done
c=0
inst $SD/s1/install/hibymod_disp.so $HM/preload/hibymod_disp.so 644 && c=1
inst $SD/s1/install/hibyshell $HM/shell/hibyshell 755 && c=1
if [ $c = 1 ]; then
    sync
    [ -x $HM/shell/hibyguard ] && $HM/shell/hibyguard reboot >> $D/install.$n.log 2>&1
fi
HS=$HM/shell/hibyshell
while true; do
  u=$(cut -d" " -f1 /proc/uptime)
  [ -f /tmp/hibymod/guard.log ] && cp /tmp/hibymod/guard.log $D/guard.$n.log
  [ -f /tmp/hibymod/shell.log ] && grep -aE "reinicio|primera puesta|audio:" /tmp/hibymod/shell.log > $D/shellrst.$n.log
  g=$(pidof hibyguard)
  echo "$u $(grep MemAvailable /proc/meminfo | tr -s " ") g=$g p=$(pidof hiby_player) s=$(pidof hibyshell)" >> $D/up.$n.log
  sync
  sleep 1
done
