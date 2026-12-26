#!/bin/bash
# The Control Centre at rest as PNG ($CC_OUT, default out/sims/cc/), with its checks (tests/cc_render.c). The whole shell
# runs, as in tests/ui_sim.sh (SIM_MODEL=r1 for the other player). Does not touch the device.
#   bash tests/cc_render.sh
set -e
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf $T' EXIT; : > $T/none.cmds
SIM_SRC=tests/cc_render.c SIM_BUILD=${SIM_BUILD:-cc} bash tests/ui_sim.sh $T/none.cmds ${CC_OUT:-out/sims/cc}
