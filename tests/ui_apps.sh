#!/bin/bash
# The lists of the apps in the simulator (tests/ui_sim.sh) with something to scroll: an invented library, books, stations, podcasts, a store...
# Nothing goes out to the network and the player is not touched: tests/ui_apps.c answers instead of hibynet, with the files of tests/ui_apps.py.
#   tests/ui_apps.sh [SCRIPT.cmds ...]      (default: every tests/ui/apps_*.cmds)  ->  out/sims/ui/<script name>/  (python tests/ui_sim_view.py)
# The variables of tests/ui_sim.sh work here too: SIM_ASAN=1, SIM_MODEL=r1, SIM_K, SIM_LANG, SIM_BUILD. SIM_SONGS=30000: a library of that size (400).
# In these scripts a height with a b (tap 160 440b) is counted from the bottom of the screen: on the R1 it is 53 further down.
set -e -o pipefail
cd "$(dirname "$0")/.."
export SIM_BUILD=${SIM_BUILD:-apps} SIM_TIMEOUT=${SIM_TIMEOUT:-240}
G=$HOME/hiby/os-work/uisim/$SIM_BUILD-files; F=$G/${SIM_SONGS:-400}; mkdir -p $G
exec 8> $G/.lock; flock 8        # two runs at the same time (the two models) make these files one after the other
[ $F/sim/net/rules -nt tests/ui_apps.py ] || python3 tests/ui_apps.py $F ${SIM_SONGS:-400}
[ $F/usr/data/hibymod/shell/hibynet -nt tests/ui_apps.c ] || gcc -O1 -static -Wall -DAPPS_NET -o $F/usr/data/hibymod/shell/hibynet tests/ui_apps.c
sed -e '/^#define posix_spawn(p,/{r tests/ui_apps.c' -e 'd}' tests/ui_sim.c > $G/new.c
grep -q '^static int apps_spawn' $G/new.c || { echo "ui_apps: the hook no longer matches tests/ui_sim.c"; exit 1; }
cmp -s $G/new.c $G/ui_apps_sim.c || mv $G/new.c $G/ui_apps_sim.c
flock -u 8; exec 8>&-
[ $# -gt 0 ] || set -- tests/ui/apps_*.cmds
bad=
for s; do
  n=$(basename $s .cmds); O=out/sims/ui/$n; [ "$SIM_MODEL" = r1 ] && O=$O-r1; mkdir -p $O; rm -f $O/*.raw $O/*.rec $O/*.png $O/net.log; t=$SECONDS
  awk -v up=$([ "$SIM_MODEL" = r1 ] && echo 53 || echo 0) '$3 ~ /^[0-9]+b$/ { $3 = $3 + up } 1' $s > $G/$n-${SIM_MODEL:-r3ii}.cmds; s=$G/$n-${SIM_MODEL:-r3ii}.cmds
  SIM_SRC=$G/ui_apps_sim.c SIM_FILES=$F tests/ui_sim.sh $s $O > $O/run.log 2>&1 && ! grep -qE 'AddressSanitizer|runtime error' $O/run.log && r=ok || { r=FAILED; bad="$bad $n"; }
  echo "$n: $r, $((SECONDS - t)) s"; [ $r = ok ] && [ -z "$SIM_V" ] || tail -40 $O/run.log
done
[ -z "$bad" ] || { echo "FAILED:$bad"; exit 1; }
