#!/bin/bash
# zbuild_omusic_yt.sh - builds the Online Music service package of the App Store:
#   out/apps/org.byos.onlinemusic.yt-<version>.hpk     (apps/ytmusic, docs/YT_MUSIC.md)
#
# The package is NOT part of the firmware: the payload (tools/make_payload.py) has the generic
# interface only. This script compiles the backend program bin/omusic-yt (static, musl, hard
# float, mips32r2) from apps/ytmusic/backend.c + the HTTPS core it shares with hibynet
# (src/hibynet_core.inc.c), with the same compiler and the same Mbed TLS build as hibynet, and
# packs it with manifest.ini, icon.png, service.ini (the service's texts in 13 languages),
# data/NOTICE.txt and licenses/ (tools/notices.py, hpk:org.byos.onlinemusic.yt).
#
#   bash tools/wsl/zbuild_omusic_yt.sh
# Needs the Mbed TLS libraries that tools/wsl/zbuild_net.sh builds (~/hiby/net/mips).
# R=<repository> overrides the repository (default: the one this script is in).
set -e
. "$(dirname "$0")/fetch.sh"; zig_check   # pinned compiler: ziglang 0.17.1, see tools/wsl/fetch.sh
R=${R:-$(cd "$(dirname "$0")/../.." && pwd)}
A=$R/apps/ytmusic
N=$HOME/hiby/net
PY=$HOME/hiby/venv/bin/python
ID=$(sed -n 's/^id=//p' "$A/manifest.ini" | tr -d '\r')
VER=$(sed -n 's/^version=//p' "$A/manifest.ini" | tr -d '\r')
EXE=$(sed -n 's/^exec=//p' "$A/manifest.ini" | tr -d '\r')
ST=$HOME/hiby/build/apps/$ID
OUT=$R/out/apps/$ID-$VER.hpk
[ -f "$N/mips/lib/libmbedtls.a" ] || { echo "ERROR: $N/mips/lib/libmbedtls.a is missing: run tools/wsl/zbuild_net.sh first (it builds Mbed TLS)"; exit 1; }
rm -rf "$ST"; mkdir -p "$ST/$(dirname "$EXE")" "$R/out/apps"
CF="-Os -Wno-format-truncation -ffunction-sections -fdata-sections -Wall -Wno-unused-function"
$PY -m ziglang cc -target mipsel-linux-musleabihf -mcpu=mips32r2 $CF -static -s -Wl,--gc-sections \
  -I"$N/mips/include" -I"$R/src" -I"$A" -o "$ST/$EXE" "$A/backend.c" \
  -L"$N/mips/lib" -lmbedtls -lmbedx509 -lmbedcrypto -lm
cp "$A/manifest.ini" "$A/icon.png" "$A/service.ini" "$ST/"
cp -r "$A/data" "$ST/"
$PY "$R/tools/hpk.py" build "$ST" -o "$OUT"
$PY "$R/tools/hpk.py" verify "$OUT"
ls -la "$ST/$EXE" "$OUT"
