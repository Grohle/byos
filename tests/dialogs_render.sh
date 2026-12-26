#!/bin/bash
# HiBy's dialogs and the ByOS notices that replace them (src/dlgpop.inc.c) as PNG ($DLG_OUT, default
# out/dialogs_render/): a stock frame of each dialog (drawn from its .dlg layout with the firmware
# font), the glass ByOS draws (texts lifted from that frame), the detection matrix (each dialog's
# signature only matches its own frame and never a plain screen) and the 13 languages (no button
# cut). The whole shell runs, as in tests/ui_sim.sh. Does not touch the device.
#   bash tests/dialogs_render.sh
set -e
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf $T' EXIT; mkdir -p $T/sim; : > $T/none.cmds
cp docs/media/shots/01_home.png $T/sim/home.png; cp docs/capturas/11_ajustes_musica.png $T/sim/hiby.png; cp docs/media/shots/13_player.png $T/sim/player.png
OUT=${DLG_OUT:-out/dialogs_render}; rm -rf $OUT
SIM_SRC=tests/dialogs_render.c SIM_FILES=$T SIM_BUILD=${SIM_BUILD:-dialogs} bash tests/ui_sim.sh $T/none.cmds $OUT
