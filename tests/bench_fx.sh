#!/bin/bash
# tests/bench_fx.sh: builds the drawing benchmark for the player (bin/bench_fx) and for this computer (out/bench_fx)
set -e
cd "$(dirname "$0")/.."; . tools/wsl/fetch.sh
mkdir -p bin out
~/hiby/venv/bin/python -m ziglang cc -target mipsel-linux-musleabihf -mcpu=mips32r2 -O2 -static -s -Isrc -Wall -Wno-unused-function -Wno-misleading-indentation -o bin/bench_fx tests/bench_fx.c -lm
gcc -O2 -Isrc -Wno-misleading-indentation -o out/bench_fx tests/bench_fx.c -lm
ls -la bin/bench_fx
