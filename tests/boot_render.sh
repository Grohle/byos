#!/bin/bash
# The start animation (src/hibyboot.c) on the PC, with and without an installation, on both panels.
#   bash tests/boot_render.sh [OUTDIR STEP]     (with OUTDIR: one raw frame out of STEP of the R3 II installation)
cd "$(dirname "$0")/.."; O=${CC_OUT:-/tmp/boot_render}; mkdir -p "$O"; r=0
STB=${STB:-$HOME/hiby/third}
gcc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wno-unused-function -I"$STB" -o "$O/boot_render" tests/boot_render.c -lm || exit 1
export ASAN_OPTIONS=detect_leaks=0      # it keeps its buffers until it ends
for m in normal install late; do for s in "320 480" "480 800"; do "$O/boot_render" $m $s || r=1; done; done
[ -z "$1" ] || { mkdir -p "$1"; "$O/boot_render" install 320 480 "$1" "${2:-6}" || r=1; }
[ $r = 0 ] && echo "boot animation: OK" || echo "boot animation: FAILED"
exit $r
