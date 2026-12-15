#!/bin/bash
# Spotify app mock-ups (src/spohiby.inc.c, SP_RENDER_ONLY) as PNG ($SP_OUT, default out/sims/spohiby/),
# drawn with the shell's own primitives (extracted as is). Does not touch the device.
#   bash tests/spohiby_render.sh
set -e
cd "$(dirname "$0")/.."
S=src
F=$HOME/hiby/rootfs/usr/resource/fonts/
D=/tmp/sp_render; mkdir -p $D
ext() { awk -v n="$2" '{sub(/\r$/, "")} !p && $0 ~ "^static[^(]*[ *]"n"[(]" && $0 !~ /\);[ \t]*$/ {p=1; print; if ($0 ~ /}[ \t]*$/) p=0; next} p {print} p && /^}/ {p=0}' "$1"; }
{
  awk '{sub(/\r$/, "")} /^#define AA_BLEND/ {p=1} p {print} p && !/\\$/ {p=0}' $S/launcher.inc.c
  ext $S/launcher.inc.c aa_span
  ext $S/launcher.inc.c fill_circle
  ext $S/launcher.inc.c fill_rrect
  ext $S/launcher.inc.c blit
  grep -m1 '^#define HM_OV_MAX' $S/hm_shared.h
  echo '#define ASSETS "shell/icons"'
  ext $S/hibyshell.c load_sprite
} > $D/sp_render_extract.inc
gcc -O2 -g -Wall -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation -Wno-unused-result -Wno-format-truncation \
  -DTEXT_FONT_DIRS="\"$F\"" -I$S -I$HOME/hiby/third -I$D -o $D/spohiby_render tests/spohiby_render.c -lm
$D/spohiby_render
