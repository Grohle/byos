#!/bin/sh
# W5 capture: every second, copy the guard and shell logs + a status line to the SD (sync), per boot.
# If s1/hibyshell.new is on the SD and no shell runs yet (install boot), install it first.
SD=/usr/data/mnt/sd_0; [ -d $SD/s1 ] || SD=/data/mnt/sd_0
D=$SD/s1/w5; mkdir -p $D
n=$(cat $D/bootn 2>/dev/null || echo 0); n=$((n+1)); echo $n > $D/bootn
dmesg > $D/dmesg.$n.boot.txt
HS=/usr/data/hibymod/shell/hibyshell
while true; do
  u=$(cut -d" " -f1 /proc/uptime)
  if [ -f $SD/s1/hibyshell.new ] && [ -f $HS ] && [ -z "$(pidof hibyshell)" ] && ! cmp -s $SD/s1/hibyshell.new $HS; then
    cp $SD/s1/hibyshell.new $HS.tmp && chmod 755 $HS.tmp && mv -f $HS.tmp $HS && sync && echo "$u installed hibyshell.new" >> $D/up.$n.log
  fi
  [ -f /tmp/hibymod/guard.log ] && cp /tmp/hibymod/guard.log $D/guard.$n.log
  [ -f /tmp/hibymod/shell.log ] && grep -aE "reinicio|primera puesta" /tmp/hibymod/shell.log > $D/shellrst.$n.log
  g=$(pidof hibyguard)
  gs=""; [ -n "$g" ] && gs="$(cut -d" " -f3 /proc/$g/stat) $(cat /proc/$g/wchan)"
  echo "$u $(grep MemAvailable /proc/meminfo | tr -s " ") g=$g[$gs] p=$(pidof hiby_player) s=$(pidof hibyshell) fsr=$(ls /usr/data/hibymod/first_setup_reboot 2>/dev/null)" >> $D/up.$n.log
  sync
  sleep 1
done
