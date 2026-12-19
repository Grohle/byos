#!/bin/bash
# Control Center panel as PNG ($CC_OUT, default out/sims/cc/): compact and wide Now Playing, from the
# real drawing code of src/cc.inc.c (extracted as is). Does not touch the device.
#   bash tests/cc_render.sh
set -e
cd "$(dirname "$0")/.."
S=src
F=$HOME/hiby/rootfs/usr/resource/fonts/
D=/tmp/cc_render; mkdir -p $D
ext() { awk -v n="$2" '{sub(/\r$/, "")} !p && $0 ~ "^static[^(]*[ *]"n"[(]" && $0 !~ /\);[ \t]*$/ {p=1; print; if ($0 ~ /}[ \t]*$/) p=0; next} p {print} p && /^}/ {p=0}' "$1"; }
{
  awk '{sub(/\r$/, "")} /^#define AA_BLEND/ {p=1} p {print} p && !/\\$/ {p=0}' $S/launcher.inc.c
  ext $S/launcher.inc.c aa_span
  ext $S/launcher.inc.c fill_circle
  ext $S/launcher.inc.c fill_rrect
  ext $S/launcher.inc.c blit
  ext $S/launcher_touch.inc.c blit_scaled
  grep -m1 '^#define HM_OV_MAX' $S/hm_shared.h
  ext $S/hibyshell.c load_sprite
  ext $S/nowplay.inc.c npx_blit_cover_n
  ext $S/nowplay.inc.c npx_blit_cover
} > $D/cc_render_extract.inc
{
  # the CT_* controls and the PS_* settings, as the shell has them
  awk '{sub(/\r$/, "")} /^enum \{ CT_NOCHARGE/ {p=1} p {print} p && /;/ {p=0}' $S/settings_app.inc.c
  awk '{sub(/\r$/, "")} /^enum \{ PS_BT/ {p=1} p {print} p && /;/ {p=0}' $S/sysset.inc.c
  echo 'static double ease_out(double t) { return 1 - (1 - t) * (1 - t) * (1 - t); }'
  # cc.inc.c from the top to the end of cc_render
  awk '{sub(/\r$/, "")} {print} /^static void cc_render\(/ {p=1} p && /^}/ {exit}' $S/cc.inc.c
  ext $S/cc.inc.c cc_sun
  ext $S/cc.inc.c cc_slider_paint
} > $D/cc_render_cc.inc
gcc -O2 -g -Wall -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation -Wno-unused-result -Wno-format-truncation \
  -DTEXT_FONT_DIRS="\"$F\"" -I$S -I$HOME/hiby/third -I$D -o $D/cc_render tests/cc_render.c -lm -lpthread
$D/cc_render "$@"
