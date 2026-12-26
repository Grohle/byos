#!/bin/bash
# Frames of Settings > Headphones as PNG ($BUDS_OUT, default out/buds_render/), with the firmware font,
# fed by the real fake daemon (hibybudsd --fake). The whole shell runs, as in tests/ui_sim.sh. Does not
# touch the device.
#   bash tests/buds_render.sh
set -e
cd "$(dirname "$0")/.."
OUT=${BUDS_OUT:-out/buds_render}; rm -rf $OUT; mkdir -p $OUT
D=$(mktemp -d); trap 'rm -rf $D' EXIT; mkdir -p $D/files/sim
gcc -O1 -static -Wall -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation -Wno-unused-result -Wno-format-truncation -o $D/files/sim/hibybudsd src/hibybudsd.c
cp theme/out/topbar_preview_1x.png $D/files/sim/topbar.png 2>/dev/null || true
export SIM_SRC=tests/buds_render.c SIM_FILES=$D/files SIM_BUILD=${SIM_BUILD:-buds} SIM_TIMEOUT=300
# one shell and one fake daemon per language, at the same time (each language waits ~25 s for the
# simulated connections), and "end": the empty state and the self-test of the layout checker
one() { echo $1 > $D/$1.cmds; local r=0; bash tests/ui_sim.sh $D/$1.cmds $OUT > $D/$1.log 2>&1 || r=$?; echo $r > $D/$1.rc; }
one end; [ "$(cat $D/end.rc)" = 0 ] || { cat $D/end.log; exit 1; }        # (it builds the program)
for l in es en fr ja de; do one $l & done
wait
bad=0
for l in es en fr ja de end; do echo "== $l"; cat $D/$l.log; [ "$(cat $D/$l.rc)" = 0 ] || { echo "FAIL: $l"; bad=1; }; done
echo "$(ls $OUT/*.png | wc -l) images; $([ $bad = 0 ] && echo OK || echo FAILED)"
exit $bad
