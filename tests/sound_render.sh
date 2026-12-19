#!/bin/bash
# Ajustes > Sonido y los editores propios (ecualizador, MSEB, PEQ: src/sound_ed.inc.c) como PNG en
# $SE_OUT (por defecto out/sound_render/), con el codigo de dibujo real del shell, en espanol e
# ingles (y frances). Falla si algun texto de la interfaz se corta. No toca el aparato.
#   bash tests/sound_render.sh
set -e
cd "$(dirname "$0")/.."
S=src
F=$HOME/hiby/rootfs/usr/resource/fonts/
D=/tmp/se_render_$$; mkdir -p $D
X=$D/se_render_extract.inc
ext() { awk -v n="$2" '{sub(/\r$/, "")} !p && $0 ~ "^static[^(]*[ *]"n"[(]" && $0 !~ /\);[ \t]*$/ {p=1; print; if ($0 ~ /}[ \t]*$/) p=0; next} p {print} p && /^}/ {p=0}' "$1"; }
{
  awk '{sub(/\r$/, "")} /^#define AA_BLEND/ {p=1} p {print} p && !/\\$/ {p=0}' $S/launcher.inc.c
  ext $S/launcher.inc.c aa_span
  ext $S/launcher.inc.c fill_circle
  ext $S/launcher.inc.c fill_rrect
  ext $S/cc.inc.c blend565
  awk '{sub(/\r$/, "")} /^enum \{ R_NAV/ {p=1} p {print} /^static float sp_scroll;/ {exit}' $S/settings_app.inc.c
  ext $S/settings_app.inc.c wrap_cjk; ext $S/settings_app.inc.c wrap_nostart; ext $S/settings_app.inc.c wrap_emit; ext $S/settings_app.inc.c draw_wrapped
  ext $S/settings_app.inc.c sp_mix; ext $S/settings_app.inc.c sp_switch
  grep -E "^#define SL_X[01] " $S/settings_app.inc.c | tr -d "\r"
  ext $S/settings_app.inc.c sp_sun; ext $S/settings_app.inc.c sp_slider
  ext $S/settings_app.inc.c row_value; ext $S/settings_app.inc.c sp_content_h; ext $S/settings_app.inc.c sp_render
} > $X
gcc -O2 -g -Wall -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation -Wno-unused-result -Wno-format-truncation \
  -DTEXT_FONT_DIRS="\"$F\"" -I$S -I$HOME/hiby/third -I$D -o $D/sound_render tests/sound_render.c -lm
mkdir -p ${SE_OUT:-out/sound_render}
$D/sound_render
rm -rf $D
