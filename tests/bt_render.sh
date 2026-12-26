#!/bin/bash
# Ajustes > Bluetooth (src/wireless.inc.c): pagina principal con la seccion AUDIO, la lista de
# codecs y la pagina de unos auriculares conectados, como PNG en $BT_OUT (por defecto
# out/bt_render/), con el codigo real de modelo y dibujo de las paginas (wl_build, wl_render), en
# espanol e ingles (BT_ALL=1: los 13 idiomas). Falla si algun texto se corta. No toca el aparato.
#   bash tests/bt_render.sh
set -e
cd "$(dirname "$0")/.."
S=src
F=$HOME/hiby/rootfs/usr/resource/fonts/
D=/tmp/bt_render_$$; mkdir -p $D
X=$D/bt_render_extract.inc
ext() { awk -v n="$2" '{sub(/\r$/, "")} !p && $0 ~ "^static[^(]*[ *]"n"[(]" && $0 !~ /\);[ \t]*$/ {p=1; print; if ($0 ~ /}[ \t]*$/) p=0; next} p {print} p && /^}/ {p=0}' "$1"; }
{
  awk '{sub(/\r$/, "")} /^#define AA_BLEND/ {p=1} p {print} p && !/\\$/ {p=0}' $S/launcher.inc.c
  ext $S/launcher.inc.c aa_span
  ext $S/launcher.inc.c fill_circle
  ext $S/launcher.inc.c fill_rrect
  ext $S/launcher_touch.inc.c mix565
  # switches, with the springs that move their knobs (motion.inc.c)
  awk '{sub(/\r$/, "")} /^struct swanim [{]/ {p=1} /^\/\* -+ deslizador y barra/ {exit} p' $S/settings_app.inc.c
  grep -E '^static int wrap_cw;' $S/settings_app.inc.c | tr -d '\r'
  ext $S/settings_app.inc.c wrap_cjk; ext $S/settings_app.inc.c wrap_nostart; ext $S/settings_app.inc.c wrap_emit; ext $S/settings_app.inc.c draw_wrapped
  grep -E '^#define WL_MAX' $S/wireless.inc.c | tr -d '\r'
  # estado compartido (struct wl_state, WS/wv) y, entero, el bloque de dibujo y modelo de paginas
  awk '{sub(/\r$/, "")} /-- estado compartido \*\// {p=1} /^\/\* colas de trabajos/ {p=0} p' $S/wireless.inc.c
  grep -E '^static pid_t wl_disc_pid' $S/wireless.inc.c | tr -d '\r'
  awk '{sub(/\r$/, "")} /-- dibujo \*\// {p=1} /-- contrasena \(teclado propio\)/ {p=0} p' $S/wireless.inc.c
} > $X
gcc -O2 -g -Wall -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation -Wno-unused-result -Wno-format-truncation \
  -DTEXT_FONT_DIRS="\"$F\"" -I$S -I$HOME/hiby/third -I$D -o $D/bt_render tests/bt_render.c -lm -lpthread
mkdir -p ${BT_OUT:-out/bt_render}
$D/bt_render
rm -rf $D
