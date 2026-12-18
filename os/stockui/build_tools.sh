#!/bin/bash
# Build the S1 guest tools (static musl, MIPS32r2 little endian) into ~/hiby/os-work/s1/gbin.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-$HOME/hiby/os-work/s1/gbin}
mkdir -p "$OUT"
CC=("$HOME/hiby/venv/bin/python" -m ziglang cc -target mipsel-linux-musleabihf -mcpu=mips32r2 -O2 -static -s -I"$HERE/../../src")
for t in s1thr s1stat s1hm s1evinj; do
    "${CC[@]}" -o "$OUT/$t" "$HERE/tools/$t.c"
    echo "built $OUT/$t"
done
