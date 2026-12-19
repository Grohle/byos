#!/bin/bash
# The DAC app (src/dacamp.inc.c) as PNG ($DA_OUT, default out/dacamp_render/): every state, the
# tube warm-up, the 13 languages checked for cut texts and the frame cost. Does not touch the device.
#   bash tests/dacamp_render.sh
set -e
cd "$(dirname "$0")/.."
S=src
F=$HOME/hiby/rootfs/usr/resource/fonts/
D=/tmp/da_render; mkdir -p $D
X=$D/da_render_extract.inc
ext() { awk -v n="$2" '{sub(/\r$/, "")} !p && $0 ~ "^static[^(]*[ *]"n"[(]" && $0 !~ /\);[ \t]*$/ {p=1; print; if ($0 ~ /}[ \t]*$/) p=0; next} p {print} p && /^}/ {p=0}' "$1"; }
{
  grep -m1 '^static int wrap_cw;' $S/settings_app.inc.c
  ext $S/settings_app.inc.c wrap_cjk; ext $S/settings_app.inc.c wrap_nostart; ext $S/settings_app.inc.c wrap_emit; ext $S/settings_app.inc.c draw_wrapped
} > $X
gcc -O2 -g -Wall -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation -Wno-unused-result -Wno-format-truncation \
  -DTEXT_FONT_DIRS="\"$F\"" -I$S -I$HOME/hiby/third -I$D -o $D/dacamp_render tests/dacamp_render.c -lm
mkdir -p ${DA_OUT:-out/dacamp_render}
$D/dacamp_render
