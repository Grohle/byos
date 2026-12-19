#!/bin/bash
# Build byos-decode (static) against the libs produced by build_ffmpeg.sh.
#   build_decode.sh            -> target: $W/out/bin/byos-decode-mipsel   (stripped, static musl hard-float)
#   HOST=1 build_decode.sh     -> host:   $W/out/bin/byos-decode-host
# FF=<prefix> picks another FFmpeg install (e.g. $W/out/mipsel-small); BIN=<name> overrides the output name.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
W=${W:-$HOME/hiby/os-work/ffmpeg}
PY=${PY:-$HOME/hiby/venv/bin/python}
mkdir -p "$W/out/bin"
if [ "${HOST:-0}" = 1 ]; then
  FF=${FF:-$W/out/host}; BIN=${BIN:-$W/out/bin/byos-decode-host}
  CC="gcc -O2 -static"
  STRIP="-s"
else
  FF=${FF:-$W/out/mipsel}; BIN=${BIN:-$W/out/bin/byos-decode-mipsel}
  CC="$PY -m ziglang cc -target mipsel-linux-musleabihf -mcpu=mips32r2 -O2 -static"
  STRIP="-s"
fi
# shellcheck disable=SC2086
$CC -Wall -Wextra -Wno-unused-parameter -ffunction-sections -fdata-sections -I"$FF/include" -o "$BIN" "$HERE/byos-decode.c" \
  "$FF/lib/libavformat.a" "$FF/lib/libavcodec.a" "$FF/lib/libswresample.a" "$FF/lib/libavutil.a" \
  -lm -Wl,--gc-sections $STRIP
ls -l "$BIN" >&2
