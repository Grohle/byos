#!/bin/bash
# hibyshell: estatico (musl, soft-float), con stb_truetype
set -e
. "$(dirname "$0")/fetch.sh"; zig_check   # pinned compiler: ziglang 0.17.1, see tools/wsl/fetch.sh
model_setup   # MODEL=r1: -DHM_MODEL_R1, output in bin_r1/ (tools/wsl/fetch.sh)
R=${R:-/mnt/c/Users/alber/Downloads/Hiby/hibymod}   # the repository (tools/wsl/zbuild_all.sh sets it)
S=$R/src
mkdir -p $R/$HM_BIN
python3 $S/../tools/lastfm_keys.py      # src/lastfm_keys.h from ~/.hibyos/lastfm_api.txt (or none: no Last.fm)
~/hiby/venv/bin/python -m ziglang cc -target mipsel-linux-musleabihf -mcpu=mips32r2 -O2 -static -s $HM_DEF \
  -I$S -I$HOME/hiby/third -Wall -Wno-unused-function -Wno-misleading-indentation -Wno-unused-result \
  -o $R/$HM_BIN/hibyshell $S/hibyshell.c -lm
ls -la $R/$HM_BIN/hibyshell
