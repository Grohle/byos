#!/bin/bash
# hibytag: estatico (musl, coma flotante por hardware) con SQLite (sin extensiones, sin hilos)
set -e
. "$(dirname "$0")/fetch.sh"; zig_check   # pinned compiler: ziglang 0.17.1, see tools/wsl/fetch.sh
model_setup   # MODEL=r1: -DHM_MODEL_R1, output in bin_r1/ (tools/wsl/fetch.sh)
R=${R:-/mnt/c/Users/alber/Downloads/Hiby/hibymod}
S=$R/src
mkdir -p $R/$HM_BIN
~/hiby/venv/bin/python -m ziglang cc -target mipsel-linux-musleabihf -mcpu=mips32r2 -Os -static -s $HM_DEF \
  -I$HOME/hiby/third -w -DHIBYTAG_MAIN \
  -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_OMIT_DEPRECATED \
  -DSQLITE_OMIT_SHARED_CACHE -DSQLITE_DEFAULT_CACHE_SIZE=-256 \
  -o $R/$HM_BIN/hibytag $S/hibytag.c $HOME/hiby/third/sqlite3.c
ls -la $R/$HM_BIN/hibytag
file $R/$HM_BIN/hibytag
