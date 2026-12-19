#!/bin/bash
# PC tests of the headphone management (docs/HEADPHONES.md). Does not touch the device.
#   1. protocols (tests/buds_test.c, ASan/UBSan): Apple, Samsung, Nothing, Sony, Fast Pair, SDP, state
#   2. the fake daemon end to end (real brand modules against the simulator), through the FIFO
#   3. docs/HEADPHONES.md matrix == the capability tables (hibybudsd --matrix)
#   4. every tr() key of the app in the 13 languages (keys, %s, glyphs of the firmware font)
set -e
H=$(cd "$(dirname "$0")/.." && pwd)
F=$HOME/hiby/rootfs/usr/resource/fonts/
gcc -O1 -g -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined -o /tmp/buds_test $H/tests/buds_test.c
/tmp/buds_test
gcc -O1 -g -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined -o /tmp/hibybudsd_x86 $H/src/hibybudsd.c
# fake daemon: AirPods Pro 2 connected; connect the Galaxy Buds2 Pro; commands to both
D=$(mktemp -d); export HIBYBUDS_DIR=$D HIBYBUDS_DATA=$D/data
/tmp/hibybudsd_x86 --fake & P=$!
trap 'kill $P 2>/dev/null || true; rm -rf $D' EXIT
sleep 1
ok() { if grep -q "$1" <(sed -n "/dev=$2/,/end/p" $D/hibybuds.state); then echo "  ok: $3"; else echo "FAIL: $3"; sed -n "/dev=$2/,/end/p" $D/hibybuds.state; exit 1; fi; }
A=F0:5C:77:A1:02:14; S=F0:5C:77:5A:07:02
ok '^conn=3' $A "AirPods Pro 2 ready"
ok '^popseq=1' $A "popup event"
echo "1 $A noise 2 0 0" > $D/hibybuds.cmd; echo "2 $S connect 0 0 0" > $D/hibybuds.cmd; sleep 2.5
ok '^noise=2,15' $A "AirPods transparency"
ok '^conn=3' $S "Buds2 Pro connected (fake)"
ok '^conn=0' $A "AirPods dropped (A2DP to one device)"
echo "3 $S noise 1 0 0" > $D/hibybuds.cmd; echo "4 $S eq 3 0 0" > $D/hibybuds.cmd; echo "5 $S gest 0 3 8" > $D/hibybuds.cmd; sleep 0.6
ok '^noise=1,7' $S "Galaxy ANC"; ok '^eq=3,6' $S "Galaxy EQ"; ok '^gestl=-1,-1,-1,8' $S "Galaxy touch and hold = volume"
echo "6 $S noise 3 0 0" > $D/hibybuds.cmd; sleep 0.4
grep -q '^err=6,-4' $D/hibybuds.state && echo "  ok: adaptive refused on Buds2 Pro" || { echo "FAIL: range error"; exit 1; }
# Soundcore (simulated over the real module): Life Q30 (writable sound modes and EQ), P40i (case, read-only)
Q=F0:5C:77:A1:30:28; P4=F0:5C:77:A1:39:55
echo "7 $Q connect 0 0 0" > $D/hibybuds.cmd; sleep 2.5
ok '^conn=3' $Q "Soundcore Life Q30 ready"; ok '^batt=80,-1,-1' $Q "Q30 battery from the 01 01 state"; ok '^eq=2,22' $Q "Q30 EQ preset Bass Booster"
echo "8 $Q eq 5 0 0" > $D/hibybuds.cmd; echo "9 $Q noise 2 0 0" > $D/hibybuds.cmd; sleep 0.6
ok '^eq=5,22' $Q "Q30 EQ set (Podcast)"; ok '^noise=2,7' $Q "Q30 transparency"; ok '^bands=8,-3,2,4,4,3,2,0,-2' $Q "Q30 bands of the preset"
echo "10 $P4 connect 0 0 0" > $D/hibybuds.cmd; sleep 2.5
ok '^conn=3' $P4 "Soundcore P40i ready"; ok '^batt=80,80,60' $P4 "P40i L R case"; ok '^modelno=\|^model=Soundcore P40i' $P4 "P40i model"
echo "11 $P4 eq 3 0 0" > $D/hibybuds.cmd; sleep 0.4
grep -q '^err=11,-1' $D/hibybuds.state && echo "  ok: EQ write refused on the unverified P40i" || { echo "FAIL: P40i EQ not refused"; exit 1; }
# Bose (simulated over the real module): QC35 II (ANR [1.6]), QC Ultra Earbuds 2nd Gen (modes [31.3], L/R/case)
B35=F0:5C:77:B0:40:20; BU=F0:5C:77:B0:40:62
echo "12 $B35 connect 0 0 0" > $D/hibybuds.cmd; sleep 2.5
ok '^conn=3' $B35 "Bose QC35 II ready"; ok '^batt=70,-1,-1' $B35 "QC35 II battery"; ok '^noise=1,3' $B35 "QC35 II noise cancelling"
ok '^anc=1,1' $B35 "QC35 II ANR high"; ok '^fw=4.8.1' $B35 "QC35 II firmware"; ok '^serial=085958T61234567AE' $B35 "QC35 II serial"
echo "13 $B35 anclvl 0 0 0" > $D/hibybuds.cmd; sleep 0.6
ok '^anc=0,1' $B35 "QC35 II ANR low"
echo "14 $B35 noise 0 0 0" > $D/hibybuds.cmd; sleep 0.6
ok '^noise=0,3' $B35 "QC35 II noise cancelling off"
echo "15 $BU connect 0 0 0" > $D/hibybuds.cmd; sleep 2.5
ok '^conn=3' $BU "Bose QC Ultra Earbuds ready"; ok '^batt=68,72,90' $BU "Ultra Earbuds L R case"; ok '^noise=1,14' $BU "Ultra Earbuds Quiet"
echo "16 $BU noise 3 0 0" > $D/hibybuds.cmd; sleep 0.6
ok '^noise=3,14' $BU "Ultra Earbuds Immersion"
echo "17 $BU anclvl 5 0 0" > $D/hibybuds.cmd; sleep 0.4
grep -q '^err=17,-1' $D/hibybuds.state && echo "  ok: no ANC level on the Ultra Earbuds" || { echo "FAIL: Ultra Earbuds level not refused"; exit 1; }
kill $P; wait $P 2>/dev/null || true
# the doc's matrix is generated from the tables
/tmp/hibybudsd_x86 --matrix > /tmp/buds_matrix.md
sed -n '/<!-- matrix:begin/,/<!-- matrix:end -->/p' $H/docs/HEADPHONES.md | tr -d '\r' > /tmp/buds_matrix_doc.md
if cmp -s /tmp/buds_matrix.md /tmp/buds_matrix_doc.md; then echo "  ok: docs/HEADPHONES.md matrix up to date"; else echo "FAIL: docs/HEADPHONES.md matrix differs from the tables (regenerate with hibybudsd --matrix)"; diff /tmp/buds_matrix.md /tmp/buds_matrix_doc.md | head; exit 1; fi
# translations
{ grep -o 'tr("[^"]*")' $H/src/buds.inc.c | sed 's/^tr("//;s/")$//'
  grep -o 'bu_sec(pg, "[^"]*"' $H/src/buds.inc.c | sed 's/^bu_sec(pg, "//;s/"$//'
  grep -o '? "[A-ZÁÉÍÓÚ ]*" : "[A-ZÁÉÍÓÚ ]*"' $H/src/buds.inc.c | sed 's/? "//;s/" : "/\n/;s/"$//'
  for v in BU_ACTIONS BU_GESTURES; do grep "$v\[" $H/src/buds.inc.c | head -2 | grep -o '"[^"]*"' | tr -d '"'; done
  grep -E '^static const char \*const BUDS_EQ_' $H/src/buds_core.inc.c | grep -o '"[^"]*"' | tr -d '"'
  grep -o 'lb\[3\] = { "[^}]*' $H/src/buds.inc.c | grep -o '"[^"]*"' | tr -d '"'
  grep -o 'bn\[3\] = { "[^}]*' $H/src/buds.inc.c | grep -o '"[^"]*"' | tr -d '"'
} | grep -v '^Spotify$\|^Siri$' | sort -u > /tmp/buds_keys.txt
gcc -O1 -g -Wall -Wextra -Wno-unused-function -Wno-sign-compare -Wno-unused-parameter -fsanitize=address,undefined \
  -DTEXT_FONT_DIRS="\"$F\"" -I$H/src -I$HOME/hiby/third -o /tmp/buds_i18n_test $H/tests/buds_i18n_test.c -lm
/tmp/buds_i18n_test /tmp/buds_keys.txt
