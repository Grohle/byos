#!/bin/bash
# Frames of the Podcasts app as PNG ($PD_OUT, default out/podcast_render/), with the firmware font, to
# review the design without the device. The drawing code is the real one (src/podcast_ui.inc.c, the
# engine src/podcast_net.inc.c for the state, and the shell's primitives copied as they are); network,
# threads, the player and touch are stubs. Checks that no touch zone leaves the screen or overlaps
# another, that no app text is cut, and the 13 languages of the app's texts (keys, glyphs, %d).
#   bash tests/podcast_render.sh
set -e
cd "$(dirname "$0")/.."
S=src
F=$HOME/hiby/rootfs/usr/resource/fonts/
X=/tmp/podcast_render_extract.inc
ext() { awk -v n="$2" '{sub(/\r$/, "")} !p && $0 ~ "^static[^(]*[ *]"n"\\(" && $0 !~ /\);[ \t]*$/ {p=1; print; if ($0 ~ /}[ \t]*$/) p=0; next} p {print} p && /^}/ {p=0}' "$1"; }
{
  awk '{sub(/\r$/, "")} /^#define AA_BLEND/ {p=1} p {print} p && !/\\$/ {p=0}' $S/launcher.inc.c
  ext $S/launcher.inc.c aa_span
  ext $S/launcher.inc.c fill_circle
  ext $S/launcher.inc.c fill_rrect
  grep -m1 '^static int wrap_cw;' $S/settings_app.inc.c
  ext $S/settings_app.inc.c wrap_cjk; ext $S/settings_app.inc.c wrap_nostart; ext $S/settings_app.inc.c wrap_emit; ext $S/settings_app.inc.c draw_wrapped
  # the switches, with the springs that move their knobs (motion.inc.c)
  awk '{sub(/\r$/, "")} /^struct swanim [{]/ {p=1} /^\/\* -+ deslizador y barra/ {exit} p' $S/settings_app.inc.c
  grep -m1 '^#define SPN ' $S/store.inc.c; grep -m1 '^static uint8_t spn_cov' $S/store.inc.c; grep -m1 '^static int spn_fade' $S/store.inc.c
  ext $S/store.inc.c spn_init; ext $S/store.inc.c spn_phase; ext $S/store.inc.c spn_draw
  grep -m1 '^#define MU_GS' $S/music.inc.c; grep -m1 '^static uint8_t \*mu_ctab' $S/music.inc.c
  ext $S/music.inc.c mu_corner; ext $S/music.inc.c mu_blit
  grep '^#define FMC_' $S/freemusic.inc.c
  awk '{sub(/\r$/, "")} /^enum \{ FH_ROW = 1/ {p=1} p {print} p && /;$/ {p=0}' $S/freemusic.inc.c
  awk '{sub(/\r$/, "")} /^struct fm_hit \{/ {p=1} p {print} p && /^static int fm_press_kind/ {p=0}' $S/freemusic.inc.c
  grep -m1 '^static int fm_press_vis' $S/freemusic.inc.c
  for f in ls_ends ls_rest ls_zero; do ext $S/gestures.inc.c $f; done     # the ends of its lists
  for f in fm_hline fm_line fm_ringd fm_glyph_search fm_glyph_x fm_glyph_back fm_glyph_play fm_glyph_check fm_glyph_more fm_glyph_bars fm_wrap \
           fm_hit fm_hit_at fm_pressed fm_switch fm_chrome_status fm_cancel_w fm_navbar fm_spinner_at fm_scale565 fm_upscale565; do ext $S/freemusic.inc.c $f; done
} > $X
gcc -O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-variable -Wno-unused-parameter -Wno-misleading-indentation -Wno-sign-compare -Wno-format-truncation \
  -fsanitize=address,undefined -DTEXT_FONT_DIRS="\"$F\"" -I$S -I$HOME/hiby/third -I/tmp -o /tmp/podcast_render tests/podcast_render.c -lm -lpthread
mkdir -p ${PD_OUT:-out/podcast_render}
/tmp/podcast_render
