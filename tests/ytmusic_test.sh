#!/bin/bash
# Online Music app (id ytmusic) tests on the PC (WSL; no device, no Internet):
#   1. pure logic (tests/ytmusic_test.c, ASan/UBSan): TSV protocol, URLs, config, paths,
#      thumbnail cache
#   2. direct on-device mode (tests/ytdirect_test.c): InnerTube fixtures -> TSV, ANDROID_VR
#      audio pick, fragmented M4A -> ADTS + ID3
#   3. the app's texts in the 13 languages (tests/ytmusic_i18n_test.c): glyphs, formats, keys
#   4. the relay (tests/ytrelay_test.py): HTTP API, TSV format, caching, Range, errors with a
#      fake backend (no ytmusicapi/yt-dlp/ffmpeg needed)
#   5. frames of the app in es/en/fr (tests/ytmusic_render.sh -> out/ytmusic_render/) + zones
#   bash tests/ytmusic_test.sh
set -e
H=${H:-$(cd "$(dirname "$0")/.." && pwd)}
B=/tmp/ytmusic_test; mkdir -p $B
CF="-O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-variable -Wno-sign-compare -Wno-unused-parameter -fsanitize=address,undefined"
gcc $CF -I"$H/src" -o $B/ytmusic_test "$H/tests/ytmusic_test.c"
$B/ytmusic_test
gcc $CF -I"$H/src" -o $B/ytdirect_test "$H/tests/ytdirect_test.c" -lm
$B/ytdirect_test "$H/tests/fixtures/ytmusic"
F=$HOME/hiby/rootfs/usr/resource/fonts/
python3 "$H/tests/ytmusic_keys.py" > $B/keys.txt
gcc $CF -DTEXT_FONT_DIRS="\"$F\"" -I"$H/src" -I"$HOME/hiby/third" -o $B/ytmusic_i18n_test "$H/tests/ytmusic_i18n_test.c" -lm
$B/ytmusic_i18n_test $B/keys.txt
python3 -m unittest discover -s "$H/tests" -p "ytrelay_test.py" -v
bash "$H/tests/ytmusic_render.sh"
