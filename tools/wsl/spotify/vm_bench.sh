#!/bin/sh
# Guest side of the Spotify client measurements (docs/research_spotify_client.md): runs as
# autorun.sh in a private copy of the QEMU harness (~/hiby/vm_spot, --cpu 24Kf --icount), writes
# /mnt/share/res.txt and powers off. Host side: tools/wsl/spotify/vm_run.sh.
S=/mnt/share; R=$S/res.txt
exec >$R 2>&1
echo "== guest"; uname -a; grep -m3 -E "cpu model|BogoMIPS|FPU" /proc/cpuinfo; grep -E "MemTotal|MemFree|MemAvailable" /proc/meminfo
D=/root/sp; mkdir -p $D && cp $S/librespot $S/vbench $S/fpcheck $S/vdec_mips $S/t320.ogg $D/ && chmod +x $D/* && cd $D   # on the ext4 disk: /tmp is a 4 MB tmpfs
ls -l
cpu() { awk '{print "utime_ticks=" $14 " stime_ticks=" $15}' /proc/$1/stat; grep -E "VmPeak|VmHWM|VmRSS|Threads" /proc/$1/status; }
echo "== FPU: hardware or kernel emulation?"; ./fpcheck
echo "== libvorbis decode (what hiby_player does with an Ogg stream), 60 s of 352 kbps"
time ./vdec_mips < t320.ogg > /dev/null
echo "== symphonia decode (what librespot does without passthrough), same file"
time ./vbench t320.ogg
( ./vbench t320.ogg >/dev/null & p=$!; sleep 2; echo "-- vbench while running:"; cpu $p; wait $p )
echo "== librespot --version / backends"
./librespot --version
./librespot --backend ? 2>&1 | head -8
echo "== librespot Connect (zeroconf) idle 30 s, pipe backend, passthrough"
./librespot --name "HiBy R3 II" --device-type speaker --bitrate 320 --backend pipe --device $D/out.ogg \
  --passthrough --disable-audio-cache --initial-volume 100 --volume-ctrl fixed --zeroconf-port 5593 -v > $D/ls.log 2>&1 &
P=$!
sleep 5; echo "-- after 5 s"; cpu $P
echo "-- getInfo from inside the guest (what a phone on the LAN asks)"; printf "GET /?action=getInfo HTTP/1.0
Host: x

" | nc 127.0.0.1 5593 | head -c 900; echo
touch $S/connect_up; sleep 15   # the host asks too (vm_run.sh)
echo "-- after getInfo"; cpu $P
sleep 25; echo "-- after 30 s"; cpu $P
grep -E "Zeroconf|zeroconf|listening|Discovery|error|Error" $D/ls.log | head -8
netstat -ltnu 2>/dev/null | grep -v "^Proto" | head -8
kill $P; sleep 1
echo "== librespot without passthrough (decodes itself) idle 10 s"
./librespot --name "HiBy R3 II" --backend pipe --device /dev/null --disable-audio-cache > $D/ls2.log 2>&1 &
P=$!; sleep 10; cpu $P; kill $P
echo "CLK_TCK=$(getconf CLK_TCK 2>/dev/null || echo 100)"
echo DONE
sync; poweroff -f; sleep 5; echo o > /proc/sysrq-trigger
