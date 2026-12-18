#!/bin/bash
# Online Music tests on the PC (WSL; no device, no Internet). The firmware has the interface
# (src/ytmusic*.inc.c) and no service; the service is the app package apps/ytmusic
# (org.byos.onlinemusic.yt: backend program + service.ini). Both halves are tested here:
#   1. interface logic (tests/ytmusic_test.c, ASan/UBSan): TSV protocol, URLs, config, the
#      provider's folders and paths, the service.ini reader (and the package's real file),
#      thumbnail cache
#   2. the package's backend logic (tests/ytdirect_test.c, same sources as bin/omusic-yt):
#      InnerTube fixtures -> TSV, audio pick, fragmented M4A -> ADTS + ID3
#   3. the backend program itself, built for the PC when Mbed TLS for x86 is there
#      (tools/wsl/zbuild_net.sh x86): no arguments -> one line and exit 0; bad arguments ->
#      usage and exit 3; no network -> exit 2 at once, no output file left
#   4. texts: the interface's table in the 13 languages (glyphs, formats, keys, and that it
#      names no service) and the package's service.ini in the 13 languages (glyphs)
#   5. no service code or text in the firmware sources (src/), and hibynet has no "yt" command
#   6. the relay (tests/ytrelay_test.py): HTTP API, TSV format, caching, Range, errors with a
#      fake backend (no ytmusicapi/yt-dlp/ffmpeg needed)
#   7. frames of the interface in es/en/fr with the package's texts, and without them
#      (tests/ytmusic_render.sh -> out/ytmusic_render/) + touch zones
#   bash tests/ytmusic_test.sh
set -e
H=${H:-$(cd "$(dirname "$0")/.." && pwd)}
B=/tmp/ytmusic_test; mkdir -p $B
P=$H/apps/ytmusic
CF="-O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-variable -Wno-sign-compare -Wno-unused-parameter -fsanitize=address,undefined"
gcc $CF -I"$H/src" -o $B/ytmusic_test "$H/tests/ytmusic_test.c"
$B/ytmusic_test "$P/service.ini"
gcc $CF -Wno-format-truncation -I"$P" -o $B/ytdirect_test "$H/tests/ytdirect_test.c" -lm
$B/ytdirect_test "$H/tests/fixtures/ytmusic"

N=$HOME/hiby/net
if [ -f "$N/x86/lib/libmbedtls.a" ]; then
  gcc -O1 -g -Wall -Wno-unused-function -Wno-format-truncation -I"$N/x86/include" -I"$H/src" -I"$P" -o $B/omusic-yt "$P/backend.c" \
    -L"$N/x86/lib" -lmbedtls -lmbedx509 -lmbedcrypto -lm
  bf=0
  bck() { if [ "$1" = "$2" ]; then echo "  ok   $3"; else echo "  FAIL $3 (got '$1', expected '$2')"; bf=$((bf + 1)); fi; }
  set +e
  out=$($B/omusic-yt 2>/dev/null); rc=$?
  bck "$rc" 0 "no arguments: exit 0"
  bck "$(echo "$out" | wc -l)" 1 "no arguments: one line"
  case "$out" in omusic-yt:*usage:*) bck 1 1 "no arguments: says what it is";; *) bck "$out" "omusic-yt: ... usage: ..." "no arguments: says what it is";; esac
  $B/omusic-yt nonsense >/dev/null 2>$B/err; bck $? 3 "unknown command: exit 3 (usage)"
  bck "$(grep -c 'usage:' $B/err)" 1 "unknown command: usage on stderr"
  $B/omusic-yt search songs en >/dev/null 2>&1; bck $? 3 "missing arguments: exit 3"
  $B/omusic-yt album en "../../etc/passwd" $B/x.tsv >/dev/null 2>&1; bck $? 3 "album id that is not an id: exit 3, no request"
  $B/omusic-yt play en "not a video id" $B/x.aac >/dev/null 2>&1; bck $? 3 "play with a bad id: exit 3"
  # no network: an unroutable proxy-free run must fail fast with exit 2 and leave no file.
  # unshare -n gives a namespace without interfaces when the kernel allows it; else resolve fails offline only
  rm -f $B/home.tsv
  if unshare -rn true 2>/dev/null; then
    s=$(date +%s)
    HIBYNET_TIMEOUT=5 unshare -rn $B/omusic-yt home en $B/home.tsv >/dev/null 2>$B/err; rc=$?
    e=$(( $(date +%s) - s ))
    bck "$rc" 2 "no network: exit 2"
    [ $e -le 12 ] && bck 1 1 "no network: answered in ${e}s" || bck "${e}s" "<= 12s" "no network: answers quickly"
    [ ! -e $B/home.tsv ] && bck 1 1 "no network: no output file" || bck "file left" "no file" "no network: no output file"
    HIBYNET_TIMEOUT=5 unshare -rn $B/omusic-yt play en dQw4w9WgXcQ $B/x.aac >/dev/null 2>&1; rc=$?
    bck "$rc" 1 "no network, play: exit 1 (no playable audio), no hang"
    [ ! -e $B/x.aac ] && [ ! -e $B/x.aac.m4a.part ] && [ ! -e $B/x.aac.aac.part ] && bck 1 1 "no network, play: nothing left on disk" || bck "files left" "none" "no network, play: nothing left on disk"
  else
    echo "  skip no-network cases (unshare -rn not allowed here)"
  fi
  set -e
  echo "backend program (PC build): $bf failures"
  [ $bf = 0 ]
else
  echo "backend program (PC build): skipped, no Mbed TLS for x86 in $N/x86 (tools/wsl/zbuild_net.sh x86)"
fi

F=$HOME/hiby/rootfs/usr/resource/fonts/
python3 "$H/tests/ytmusic_keys.py" > $B/keys.txt
gcc $CF -DTEXT_FONT_DIRS="\"$F\"" -I"$H/src" -I"$HOME/hiby/third" -o $B/ytmusic_i18n_test "$H/tests/ytmusic_i18n_test.c" -lm
$B/ytmusic_i18n_test $B/keys.txt "$P/service.ini"

# the firmware sources name no service: nothing under src/ (code, comments or texts), no shell icon
if grep -rniE 'youtube|innertube|googlevideo|WEB_REMIX|ANDROID_VR|IOS_PRODUCER|music\.youtube|youtubei|hibytube|yt-dlp|ytmusicapi' "$H/src" --include='*.c' --include='*.h'; then
  echo "FAIL: service code or text under src/ (it belongs to apps/ytmusic)"; exit 1
fi
if grep -nE '"yt"|cmd_yt|hibynet yt' "$H/src/hibynet.c" "$H/src/hibynet_core.inc.c" "$H/src/hibynet_radio.inc.c"; then
  echo "FAIL: hibynet still has a yt command"; exit 1
fi
if ls "$H/shell/icons" | grep -iE 'ytmusic|youtube'; then echo "FAIL: service icon in shell/icons"; exit 1; fi
if grep -nE '"ytmusic"|ACT_YTMUSIC' "$H/src/launcher.inc.c" "$H/src/launcher_touch.inc.c"; then echo "FAIL: built-in launcher entry"; exit 1; fi
echo "firmware sources: no service code, text or icon"

python3 -m unittest discover -s "$H/tests" -p "ytrelay_test.py" -v
bash "$H/tests/ytmusic_render.sh"
