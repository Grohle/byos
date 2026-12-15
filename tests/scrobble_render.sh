#!/bin/bash
# Settings > Scrobbling as PNG ($SCR_OUT, default out/sims/scrobbling/), with the shell's real page
# renderer and page builders (src/scrobble_ui.inc.c). Fails if a text is cut (es/en/fr; SCR_ALL=1:
# the 13 languages) or the translation table has an empty or inconsistent row. No device.
#   bash tests/scrobble_render.sh
set -e
cd "$(dirname "$0")/.."
S=src
F=$HOME/hiby/rootfs/usr/resource/fonts/
D=/tmp/scr_render_$$; mkdir -p $D /tmp/scr_render_d
X=$D/scr_render_extract.inc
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
  # the icons of the Settings rows (IC_*), as the shell draws them
  awk '{sub(/\r$/, "")} /^enum \{ IC_NONE/ {p=1} /^static const char \*row_value/ {p=0} p {print}' $S/settings_app.inc.c
  ext $S/settings_app.inc.c row_value; ext $S/settings_app.inc.c sp_content_h; ext $S/settings_app.inc.c sp_render
} > $X
gcc -O2 -g -Wall -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation -Wno-unused-result -Wno-format-truncation \
  -DSCR_BUILTIN_SIM=1 -DTEXT_FONT_DIRS="\"$F\"" -I$S -I$HOME/hiby/third -I$D -o $D/scrobble_render tests/scrobble_render.c -lm -lpthread
mkdir -p out/sims ${SCR_OUT:-out/sims/scrobbling}
$D/scrobble_render
rm -rf $D
