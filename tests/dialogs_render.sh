#!/bin/bash
# HiBy's dialogs and the ByOS sheets that replace them (src/dlgpop.inc.c) as PNG ($DLG_OUT, default
# out/dialogs_render/): a stock frame of each dialog (drawn from its .dlg layout with the firmware
# font), the sheet ByOS draws (texts lifted from that frame), the detection matrix (each dialog's
# signature only matches its own frame and never a plain screen) and the 13 languages (no button or
# title cut). Does not touch the device.
#   bash tests/dialogs_render.sh
set -e
cd "$(dirname "$0")/.."
S=src
F=$HOME/hiby/rootfs/usr/resource/fonts/
X=/tmp/dialogs_render_x; mkdir -p $X
ext() { awk -v n="$2" '{sub(/\r$/, "")} !p && $0 ~ "^static[^(]*[ *]"n"[(]" && $0 !~ /\);[ \t]*$/ {p=1; print; if ($0 ~ /}[ \t]*$/) p=0; next} p {print} p && /^}/ {p=0}' "$1"; }
{
  awk '{sub(/\r$/, "")} /^#define AA_BLEND/ {p=1} p {print} p && !/\\$/ {p=0}' $S/launcher.inc.c
  ext $S/launcher.inc.c aa_span
  ext $S/launcher.inc.c fill_circle
  ext $S/launcher.inc.c fill_rrect
  grep -m1 '^static int wrap_cw;' $S/settings_app.inc.c
  ext $S/settings_app.inc.c wrap_cjk; ext $S/settings_app.inc.c wrap_nostart; ext $S/settings_app.inc.c wrap_emit; ext $S/settings_app.inc.c draw_wrapped
  ext $S/cc.inc.c blend565
  ext $S/hibyshell.c px_near
  ext $S/hibyshell.c has_statusbar
  ext $S/hibyshell.c is_hiby_modal
} > $X/dialogs_render_extract.inc
gcc -O2 -g -Wall -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation -Wno-unused-result -Wno-format-truncation \
  -DTEXT_FONT_DIRS="\"$F\"" -I$S -I$HOME/hiby/third -I$X -o $X/dialogs_render tests/dialogs_render.c -lm -lpthread
OUT=${DLG_OUT:-out/dialogs_render}; rm -rf $OUT; mkdir -p $OUT
DLG_OUT=$OUT $X/dialogs_render
