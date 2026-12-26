#!/bin/bash
# The R3 II's status bar at every charge, 0-100 %, with the theme's own pictures: the battery is recognised and its "NN%" is
# there (src/topbar_batt.h, sb_fix of src/hibymod_disp.c). On the PC, no device.
#   bash tests/topbar_test.sh
set -e
cd "$(dirname "$0")/.."
gcc -O1 -g -Wall -Wno-unused-function -Wno-unused-result -Wno-format-truncation -Wno-misleading-indentation -Wno-nonnull-compare -fsanitize=address,undefined -Isrc -I$HOME/hiby/third -o /tmp/topbar_test_bin tests/topbar_test.c -ldl -lpthread -lm
ASAN_OPTIONS=detect_leaks=0 /tmp/topbar_test_bin overlay/usr/resource/litegui/theme3/topbar
rm -f /tmp/topbar_test_bin
