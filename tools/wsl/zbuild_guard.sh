#!/bin/bash
# hibyguard: static (musl), small (-Os); it is locked in RAM on the player
set -e
. "$(dirname "$0")/fetch.sh"; zig_check   # pinned compiler: ziglang 0.17.1, see tools/wsl/fetch.sh
model_setup   # MODEL=r1: -DHM_MODEL_R1, output in bin_r1/ (tools/wsl/fetch.sh)
R=${R:-/mnt/c/Users/alber/Downloads/Hiby/hibymod}
S=$R/src
mkdir -p $R/$HM_BIN
~/hiby/venv/bin/python -m ziglang cc -target mipsel-linux-musleabihf -mcpu=mips32r2 -Os -static -s $HM_DEF -Wall -Wextra -I$S \
  -o $R/$HM_BIN/hibyguard $S/hibyguard.c
ls -la $R/$HM_BIN/hibyguard
