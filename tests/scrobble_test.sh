#!/bin/bash
# Scrobbling (src/scrobble_core.inc.c) on the PC: md5 / api_sig vectors, play rules, queue, the two
# Last.fm keys (own / ByOS), and end to end through hibynet (x86, built from the current source)
# against fake Last.fm and ListenBrainz servers (tests/scrobble_fake.py). Does not touch the device.
#   bash tests/scrobble_test.sh [-v]
set -e
H=$(cd "$(dirname "$0")/.." && pwd)
N=$HOME/hiby/net
T=/tmp/scrobble_test.$$; mkdir -p $T/d
trap 'kill $SRV 2>/dev/null; rm -rf $T' EXIT
gcc -O1 -g -Wall -Wno-unused-function -Wno-format-truncation -I$HOME/hiby/third -I$N/x86/include -o $T/hibynet $H/src/hibynet.c \
  -L$N/x86/lib -lmbedtls -lmbedx509 -lmbedcrypto -ljpeg -lm
# a built-in "ByOS key" that the fake server does NOT know: the e2e must go through the user's key
gcc -O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Wno-missing-field-initializers -Wno-format-truncation -I$H/src \
  -DSCR_DIR="\"$T/d\"" -DSCR_TMP="\"$T/tmp\"" -DSCR_NETBIN="\"$T/hibynet\"" -DSCR_QMAX=2000 -DSCR_KEEP_DONE=60 \
  -DLASTFM_API_KEY='"11111111111111111111111111111111"' -DLASTFM_API_SECRET='"22222222222222222222222222222222"' \
  -o $T/scrobble_test $H/tests/scrobble_test.c -lpthread
PORT=$((20000 + RANDOM % 20000))
: > $T/ctrl; : > $T/log
python3 $H/tests/scrobble_fake.py $PORT $T/ctrl $T/log & SRV=$!
for i in $(seq 50); do (echo > /dev/tcp/127.0.0.1/$PORT) 2>/dev/null && break; sleep 0.1; done
SCR_LFM_URL=http://127.0.0.1:$PORT/2.0/ SCR_LB_URL=http://127.0.0.1:$PORT/lb SCR_NET_ALWAYS=1 \
SCR_FAKE_CTRL=$T/ctrl SCR_FAKE_LOG=$T/log $T/scrobble_test "$@"
