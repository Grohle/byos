#!/bin/bash
# PC simulation of the HiBy R3 II display (docs/research_display_ownership.md): the real
# src/hibymod_disp.c inside a fake hiby_player, over an emulated panel that scans its buffer
# continuously at 44.3 Hz (fakefb.c), driven by a fake shell (shell.c). Counts, per phase, the
# frames the panel showed torn, flashed, leaked or scanned from the player's own buffer.
#   bash tests/display_sim/display_sim.sh            legacy (frame_num 2) vs compositor (2 and 3)
#   bash tests/display_sim/display_sim.sh comp3      one mode: legacy | comp2 | comp3
#   bash tests/display_sim/display_sim.sh lock       the lock screen: the power button, as short as 5 ms, with a slow shell; what
#                                                    was on the panel never comes back (hm_shared.h v11). Also without the veil
#                                                    (reported only), with an older shell, and a veil whose shell has died (70 s)
# Exit status: 0 when comp3 (frame_num=3, two scan buffers) shows no defect at all. comp2 (one scan
# buffer, written right after the end of frame) is reported only: on a loaded PC the writer can lose
# the CPU long enough for the emulated scan to catch it (0-1 torn frames per run).
set -e
H=${H:-$(cd "$(dirname "$0")/../.." && pwd)}
D=$H/tests/display_sim
exec 9> /tmp/display_sim.lock; flock 9          # one at a time: they share the panel's state in /dev/shm
O=/tmp/display_sim; rm -rf $O; mkdir -p $O/bin
CF="-O2 -g -Wall -Wno-unused-function -Wno-unused-result"
gcc $CF -shared -fPIC -I$H/src -DHOLD_MAX_S=1 -o $O/hibymod_disp.so $H/src/hibymod_disp.c -ldl -lpthread
gcc $CF -shared -fPIC -o $O/fakefb.so $D/fakefb.c -ldl -lpthread
gcc $CF -I$H/src -o $O/bin/hiby_player $D/player.c -lpthread -ldl
gcc $CF -I$H/src -o $O/shell $D/shell.c

run() {   # mode buffers compositor(1/0) [seconds, power button]
    local mode=$1 n=$2 comp=$3 secs=${4:-14} key=$5
    rm -f /dev/shm/hibymod_fbstate /dev/shm/hibymod_frames /tmp/hibymod_disp /tmp/hibymod_input.sock
    rm -rf $O/data; mkdir -p $O/data
    [ "$comp" = 1 ] || touch $O/data/comp_off      # the compositor is the default since 1.0.0
    FAKE_DATA=$O/data FAKEFB_N=$n FAKEFB_SEQ=$O/$mode.seq FAKEFB_OUT=$O/$mode.fb \
        LD_PRELOAD="$O/hibymod_disp.so $O/fakefb.so" $O/bin/hiby_player $secs $key 2>$O/$mode.player 9>&- &
    local pid=$!
    sleep 0.3
    $O/shell $O/$mode.marks ${key:+$mode $((secs - 2))} 2>$O/$mode.shell
    kill -TERM $pid 2>/dev/null || true; wait $pid 2>/dev/null || true
    cat $O/$mode.player $O/$mode.shell | sed 's/^/  /'
    [ -f $O/data/disp.log ] && sed 's/^/  log: /' $O/data/disp.log
    sed 's/^/  panel: /' $O/$mode.fb
    local bad=0; python3 $D/analyse.py $O/$mode.seq $O/$mode.marks $mode || bad=1
    ! grep -q DEFECT $O/$mode.player $O/$mode.shell || bad=1
    return $bad
}

# the library's watchdog alone (it starts with the touch bridge, that a PC does not have): it leaves the veil of a shell that
# is there, and lifts the one nobody will lift
veil_alone() {
    printf '#include "hibymod_disp.c"\nint main(void) { st = calloc(1, HM_STATE_SIZE); st->lk_veil = st->lk_arm = 1; pthread_t t; pthread_create(&t, 0, watchdog, 0); sleep(3); int a = st->lk_veil, b, n = 0;\n st->lk_arm = 0; sleep(SHELL_GRACE_S - 2); b = st->lk_veil; while (st->lk_veil && n < 60) { usleep(100000); n++; }\n printf("== veil alone\\n  armed %%d, %%d s after its shell died %%d, lifted after %%.1f s\\n", a, SHELL_GRACE_S - 2, b, SHELL_GRACE_S - 2 + n / 10.0); return !(a && b && n < 60); }\n' > $O/veil.c
    gcc -w -O1 -I$H/src -o $O/veil $O/veil.c -ldl -lpthread && $O/veil
}
st=0
KEYS=1000-1030,2300-2305,3600-3800,5000-5060,6300-6900,8000-8005,9300-9400,10700-10950,12000-12010,13300-13330
case "$1" in
    lock) run noveil 3 1 16 $KEYS || true; for n in 2 3; do run lock $n 1 16 $KEYS || st=1; done; run old 3 1 16 $KEYS || st=1; veil_alone || st=1 ;;
    legacy) run legacy 2 0 ;;
    comp2) run comp2 2 1 || true ;;
    comp3) run comp3 3 1 || st=1 ;;
    *) run legacy 2 0 || true; run comp2 2 1 || true; run comp3 3 1 || st=1 ;;
esac
exit $st
