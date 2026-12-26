#!/bin/bash
# Sonix gap (15-12) as PNG in $SX_OUT (default out/sims/sonix/): charge limit (Battery page), AutoEq in
# the PEQ (search on the REAL AutoEq index, profile loaded through sep_read), Music > History and
# Most played (from a sample history file), with the shell's real drawing code. Also unit checks of
# the charge-limit hysteresis and the play-count rule. Fails if a text is cut or a check fails.
#   bash tests/sonix_render.sh            (needs internet once for the AutoEq index; cached in /tmp)
set -e
cd "$(dirname "$0")/.."
S=src
F=$HOME/hiby/rootfs/usr/resource/fonts/
D=/tmp/sx_render_$$; mkdir -p $D
ext() { awk -v n="$2" '{sub(/\r$/, "")} !p && $0 ~ "^static[^(]*[ *]"n"[(]" && $0 !~ /\);[ \t]*$/ {p=1; print; if ($0 ~ /}[ \t]*$/) p=0; next} p {print} p && /^}/ {p=0}' "$1"; }
line() { grep -m1 -F "$2" "$1" | tr -d '\r'; }
{ grep -E '^#define PX_H[AB] ' $S/hibyshell.c | tr -d '\r'; for f in dim565 dim_buf rgb; do ext $S/hibyshell.c $f; done; } > $D/sx_px.inc
{
  awk '{sub(/\r$/, "")} /^#define AA_BLEND/ {p=1} p {print} p && !/\\$/ {p=0}' $S/launcher.inc.c
  ext $S/launcher.inc.c aa_span
  ext $S/launcher.inc.c fill_circle
  ext $S/launcher.inc.c fill_rrect
  ext $S/cc.inc.c blend565
  awk '{sub(/\r$/, "")} /^enum \{ R_NAV/ {p=1} p {print} /^static float sp_scroll;/ {exit}' $S/settings_app.inc.c
  ext $S/settings_app.inc.c wrap_cjk; ext $S/settings_app.inc.c wrap_nostart; ext $S/settings_app.inc.c wrap_emit; ext $S/settings_app.inc.c draw_wrapped
  # switches and sliders, with the springs that move their knobs (motion.inc.c)
  awk '{sub(/\r$/, "")} /^struct swanim [{]/ {p=1} /^static int sl_value/ {exit} p' $S/settings_app.inc.c
  ext $S/settings_app.inc.c row_value; ext $S/settings_app.inc.c sp_content_h; ext $S/settings_app.inc.c sp_render
} > $D/sx_settings.inc
{
  # the Battery page as the shell builds it (page_power and its rows/options)
  line $S/settings_app.inc.c 'static const char *const O_POWER[]'
  line $S/settings_app.inc.c 'static int set_nocharge;'
  line $S/settings_app.inc.c 'static void apply_power(void)'
  line $S/settings_app.inc.c 'static void apply_nocharge(void)'
  line $S/settings_app.inc.c 'static const char *const O_CHGLIM[]'
  line $S/settings_app.inc.c 'static int set_chglim;'
  line $S/settings_app.inc.c 'static void apply_chglim(void)'
  line $S/settings_app.inc.c 'static const char *const O_HZ[]'
  line $S/settings_app.inc.c 'static int set_hz_i;'
  line $S/settings_app.inc.c 'static void apply_hz(void)'
  ext $S/settings_app.inc.c page_power
  ext $S/power.inc.c pw_limit_decide
} > $D/sx_power.inc
{
  grep -E '^#define MU_(ACC|GRAY|SEP|BAR|NAV|MINI_H|GS|SS|BS) ' $S/music.inc.c | tr -d '\r'
  grep -m1 '^enum { MC_M' $S/music.inc.c | tr -d '\r'
  awk '{sub(/\r$/, "")} /^struct mu_alb \{/ {p=1} p {print} /^static struct mu_lib \*ML;/ {exit}' $S/music.inc.c
  awk '{sub(/\r$/, "")} /^enum \{ PG_LIB/ {p=1} p {print} /^static struct np_info mu_np;/ {exit}' $S/music.inc.c
  grep -E '^static (int mu_fading;|uint16_t \*mu_up;|double mu_page_t;|double mu_sl_a)' $S/music.inc.c | tr -d '\r'
  grep -E '^static struct \{ int s; uint16_t \*px; \} mu_ph\[4\];' $S/music.inc.c | tr -d '\r'
  grep -E '^#define MU_HIST_N ' $S/music.inc.c | tr -d '\r'
  grep -E '^static uint8_t \*mu_ctab\[' $S/music.inc.c | tr -d '\r'
  ext $S/alert.inc.c text_fit
  for f in mu_corner mu_note_in; do ext $S/music.inc.c $f; done
  for f in mu_blit mu_note mu_placeholder mu_text_bold mu_chevron mu_hline mu_tri mu_line mu_shuffle_icon mu_spinner; do ext $S/music.inc.c $f; done
  for f in it_add mu_add_grid mu_add_songs mu_hist_fill mu_build mu_born mu_draw_item mu_mini_on mu_view_bot mu_item_at mu_back_label mu_render; do ext $S/music.inc.c $f; done
} > $D/sx_music.inc
ext $S/sound_ed.inc.c sep_read > $D/sx_sepread.inc
IDX=/tmp/autoeq_index.md
[ -s $IDX ] || curl -sfL -o $IDX https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/INDEX.md
[ -s /tmp/autoeq_hd600.txt ] || curl -sfL -o /tmp/autoeq_hd600.txt "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/oratory1990/over-ear/Sennheiser%20HD%20600/Sennheiser%20HD%20600%20ParametricEQ.txt"
gcc -O1 -g -Wall -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation -Wno-unused-result -Wno-format-truncation -fsanitize=address,undefined \
  -DTEXT_FONT_DIRS="\"$F\"" -I$S -I$HOME/hiby/third -I$D -o $D/sonix_render tests/sonix_render.c -lm
mkdir -p ${SX_OUT:-out/sims/sonix}
$D/sonix_render $IDX /tmp/autoeq_hd600.txt
rm -rf $D
