#!/bin/bash
# Podcasts app on the PC (no device, no Internet):
#   1. pure logic (tests/podcast_test.c): feeds, dates, directory, OPML, stores, file names
#   2. end to end (tests/podcast_e2e.c) against a local fake server (tests/podcast_server.py) with the
#      real x86 hibynet: directory search, subscribe, refresh + index, a new episode appears, download
#      with progress and resume after a cut, streaming (the file is announced at the lead and keeps
#      growing), OPML import/export, background refresh on the card layout
#   3. the 13 languages of the app's texts (glyphs, no repeated keys) - tests/podcast_render.sh renders
# Needs the x86 build deps of tools/wsl/zbuild_net.sh x86 (~/hiby/net/x86) for part 2.
#   bash tests/podcast_test.sh
set -e
H=${H:-$(cd "$(dirname "$0")/.." && pwd)}
cd "$H"
B=/tmp/podcast_test; mkdir -p $B
CF="-O1 -g -Wall -Wextra -Wno-unused-function -Wno-format-truncation -Wno-sign-compare -fsanitize=address,undefined"
gcc $CF -Isrc -o $B/podcast_test tests/podcast_test.c
$B/podcast_test
gcc -O2 -Wno-format-truncation -Isrc -o $B/podcast_test_plain tests/podcast_test.c      # peak memory of the big feed, without ASan
$B/podcast_test_plain | tail -2
N=$HOME/hiby/net
if [ ! -d $N/x86/lib ]; then echo "SKIP end to end: no $N/x86 (tools/wsl/zbuild_net.sh x86)"; exit 0; fi
gcc -O1 -g -Wall -Wno-unused-function -Wno-format-truncation -I$HOME/hiby/third -I$N/x86/include -o $B/hibynet src/hibynet.c \
  -L$N/x86/lib -lmbedtls -lmbedx509 -lmbedcrypto -ljpeg -lm
gcc $CF -Isrc -o $B/podcast_e2e tests/podcast_e2e.c -lpthread
PORT=$((20000 + RANDOM % 20000))
python3 tests/podcast_server.py $PORT & SRV=$!
trap 'kill $SRV 2>/dev/null || true' EXIT
for i in $(seq 1 100); do (exec 3<>/dev/tcp/127.0.0.1/$PORT) 2>/dev/null && break; sleep 0.1; done      # the server is up (a busy PC needs more than a moment)
PD_NETBIN=$B/hibynet PD_BASE=http://127.0.0.1:$PORT $B/podcast_e2e
