#!/bin/bash
# PC simulation of the HiBy R3 II display (docs/research_display_ownership.md): the real
# src/hibymod_disp.c inside a fake hiby_player, over an emulated panel that scans its buffer
# continuously at 44.3 Hz (fakefb.c), driven by a fake shell (shell.c). Counts, per phase, the
# frames the panel showed torn, flashed, leaked or scanned from the player's own buffer.
#   bash tests/display_sim/display_sim.sh            legacy (frame_num 2) vs compositor (2 and 3)
#   bash tests/display_sim/display_sim.sh comp3      one mode: legacy | comp2 | comp3
# Exit status: 0 when comp3 (frame_num=3, two scan buffers) shows no defect at all. comp2 (one scan
# buffer, written right after the end of frame) is reported only: on a loaded PC the writer can lose
# the CPU long enough for the emulated scan to catch it (0-1 torn frames per run).
set -e
H=${H:-$(cd "$(dirname "$0")/../.." && pwd)}
D=$H/tests/display_sim
O=/tmp/display_sim; rm -rf $O; mkdir -p $O/bin
CF="-O2 -g -Wall -Wno-unused-function -Wno-unused-result"
gcc $CF -shared -fPIC -I$H/src -o $O/hibymod_disp.so $H/src/hibymod_disp.c -ldl -lpthread
gcc $CF -shared -fPIC -o $O/fakefb.so $D/fakefb.c -ldl -lpthread
gcc $CF -o $O/bin/hiby_player $D/player.c
gcc $CF -I$H/src -o $O/shell $D/shell.c

run() {   # mode buffers compositor(1/0)
    local mode=$1 n=$2 comp=$3
    rm -f /dev/shm/hibymod_fbstate /dev/shm/hibymod_frames /tmp/hibymod_disp /tmp/hibymod_input.sock
    rm -rf $O/data; mkdir -p $O/data
    [ "$comp" = 1 ] || touch $O/data/comp_off      # the compositor is the default since 1.0.0
    FAKE_DATA=$O/data FAKEFB_N=$n FAKEFB_SEQ=$O/$mode.seq FAKEFB_OUT=$O/$mode.fb \
        LD_PRELOAD="$O/hibymod_disp.so $O/fakefb.so" $O/bin/hiby_player 9 2>$O/$mode.player &
    local pid=$!
    sleep 0.3
    $O/shell $O/$mode.marks 2>$O/$mode.shell
    kill -TERM $pid 2>/dev/null || true; wait $pid 2>/dev/null || true
    cat $O/$mode.player $O/$mode.shell | sed 's/^/  /'
    [ -f $O/data/disp.log ] && sed 's/^/  log: /' $O/data/disp.log
    sed 's/^/  panel: /' $O/$mode.fb
    python3 $D/analyse.py $O/$mode.seq $O/$mode.marks $mode
}

st=0
case "$1" in
    legacy) run legacy 2 0 ;;
    comp2) run comp2 2 1 || true ;;
    comp3) run comp3 3 1 || st=1 ;;
    *) run legacy 2 0 || true; run comp2 2 1 || true; run comp3 3 1 || st=1 ;;
esac
exit $st
