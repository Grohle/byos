#!/bin/bash
# Compila una libreria compartida compatible con hiby_player (glibc 2.22, MIPS32r2 hard-float).
set -e
. "$(dirname "$0")/fetch.sh"; zig_check   # pinned compiler: ziglang 0.17.1, see tools/wsl/fetch.sh
model_setup   # MODEL=r1: -DHM_MODEL_R1, output in bin_r1/ (tools/wsl/fetch.sh)
src=$1; out=$2
~/hiby/venv/bin/python -m ziglang cc -target mipsel-linux-gnueabihf.2.22 -mcpu=mips32r2 \
  -shared -fPIC -O2 -s $HM_DEF -o "$out" "$src" -ldl -lpthread
file "$out"; ls -la "$out"
readelf -d "$out" | grep -E 'NEEDED'
readelf -V "$out" | grep -oE 'GLIBC_[0-9.]+' | sort -u | tr '\n' ' '; echo
