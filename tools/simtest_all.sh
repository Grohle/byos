#!/bin/bash
# The whole of tools/simtest_install.sh in about a minute and a half: its parts at the same time, each in its own folder.
#   bash tools/simtest_all.sh [LOG_DIR]        same environment as simtest_install.sh
# Exit code: how many parts did not end well.
R=$(cd "$(dirname "$0")/.." && pwd); L=${1:-${TMPDIR:-/tmp}/hisim_logs}; W=${HISIM_DIR:-/tmp/hisim}; mkdir -p $L; rm -f $L/*.log $L/*.rc
E=${SIM_E:-6}                                           # part E, that tries every moment, in this many slices
one() { n=$1; shift; env HISIM_DIR=${W}_$n "$@" bash $R/tools/simtest_install.sh > $L/$n.log 2>&1; echo $? > $L/$n.rc; rm -rf ${W}_$n ${W}_${n}_*; }
for p in ${SIM_PARTS:-A B C D F}; do one $p SIM_PART=$p & done
i=0; while [ $i -lt $E ]; do one E$i SIM_PART=E SIM_SLICE=$i/$E & i=$((i + 1)); done
wait
bad=0
for f in $L/*.rc; do
    n=$(basename $f .rc); echo "$n: $(grep -c '^  ok' $L/$n.log) ok, exit $(cat $f)"
    [ "$(cat $f)" = 0 ] && tail -n 1 $L/$n.log | grep -q 'TODO OK' || { bad=$((bad + 1)); grep -A6 'FALLO\|SINTAXIS\|error' $L/$n.log | head -n 30; tail -n 2 $L/$n.log; }
done
grep -h '^=== .*(skipped' $L/*.log | sort -u
[ $bad = 0 ] && echo "TODO OK" || echo "$bad parts with failures (logs in $L)"
exit $bad
