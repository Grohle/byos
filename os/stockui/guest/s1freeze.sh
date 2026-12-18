#!/bin/sh
# s1freeze.sh MODE "COMM COMM ..." [SECS]
#   MODE = freeze | idle | none
# Applies MODE to the hiby_player threads whose comm (as in /proc/PID/task/TID/comm,
# spaces as '_') is listed, keeps them that way ~SECS seconds while it checks that the
# player still works through ByOS's own paths, then restores them. Prints a report.
# Needs /tmp/s1thr, /tmp/hibyplay, /tmp/s1snap.sh, /tmp/s1stat.
MODE=$1; SET=$2; SECS=${3:-60}
P=$(pidof hiby_player | cut -d' ' -f1)
TIDS=""
for t in /proc/$P/task/*; do
    c=$(tr ' ' '_' < $t/comm)
    for w in $SET; do [ "$c" = "$w" ] && TIDS="$TIDS ${t##*/}"; done
done
echo "mode=$MODE threads:$TIDS"
st() { /tmp/hibyplay pos 2>&1 | tail -1 | sed "s/^id=[0-9]* rc=//; s/ dur=.* index=/ index=/; s/ count=.*//"; }
log() { echo "[$(cut -d' ' -f1 /proc/uptime)] $*"; }
log "before: $(st)"
case $MODE in
    freeze) /tmp/s1thr freeze $((SECS + 30)) $TIDS > /tmp/s1fz.log 2>&1 & FZ=$!; sleep 2; cat /tmp/s1fz.log ;;
    idle)   /tmp/s1thr idle $TIDS ;;
esac
sh /tmp/s1snap.sh /tmp/s1fa.txt
log "frozen: $(st)"
sleep 15
sh /tmp/s1snap.sh /tmp/s1fb.txt
log "after 15 s: $(st)"
log "next -> $(/tmp/hibyplay next 2>&1 | tail -1)"; sleep 3; log "  $(st)"
log "toggle(pause) -> $(/tmp/hibyplay toggle 2>&1 | tail -1)"; sleep 3; log "  $(st)"
log "toggle(play) -> $(/tmp/hibyplay toggle 2>&1 | tail -1)"; sleep 3; log "  $(st)"
log "vol read -> $(/tmp/hibyplay vol 2>&1 | tail -1)"
log "vol 20 -> $(/tmp/hibyplay vol 20 2>&1 | tail -1)"
log "pos -> $(/tmp/hibyplay pos 2>&1 | tail -1)"
log "seek +5000 -> $(/tmp/hibyplay seek +5000 2>&1 | tail -1)"; sleep 2; log "  $(st)"
r=$((SECS - 30)); [ $r -gt 0 ] && { sleep $r; log "end of hold: $(st)"; }
case $MODE in
    freeze) kill -INT $FZ; sleep 2; cat /tmp/s1fz.log | tail -2 ;;
    idle)   /tmp/s1thr other $TIDS ;;
esac
sleep 3
log "restored: $(st)"
log "player alive: $(pidof hiby_player) shell: $(pidof hibyshell)"
