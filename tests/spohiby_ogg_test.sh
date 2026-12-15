#!/bin/bash
# spohiby_ogg (src/spohiby_ogg.c): a chained Ogg Vorbis stream (what librespot --passthrough hands
# its subprocess backend, one track after another) is split into one file per track, byte-exact,
# keeping only the current and the previous track. PC only (WSL); needs the Vorbis encoder that
# tools/wsl/spotify/build_librespot.sh's measurements use (~/spot/xiph/enc) or `oggenc`.
#   bash tests/spohiby_ogg_test.sh
set -e
cd "$(dirname "$0")/.."
D=/tmp/spohiby_ogg; rm -rf $D; mkdir -p $D
gcc -O2 -Wall -Wextra -o $D/spohiby_ogg src/spohiby_ogg.c
ENC=$HOME/spot/xiph/enc
mk() {   # $1 = file, $2 = seconds, $3 = base frequency: a short stereo tone + noise as WAV -> Ogg Vorbis
  python3 - "$D/$1.wav" "$2" "$3" <<'EOF'
import math, random, struct, sys, wave
p, sec, f = sys.argv[1], float(sys.argv[2]), float(sys.argv[3]); sr = 44100
w = wave.open(p, "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(sr)
random.seed(int(f)); b = bytearray()
for i in range(int(sr * sec)):
    t = i / sr; s = 0.4 * math.sin(2 * math.pi * f * t) + 0.05 * (random.random() * 2 - 1)
    b += struct.pack("<hh", int(s * 30000), int(s * 26000))
w.writeframes(b); w.close()
EOF
  if [ -x "$ENC" ]; then "$ENC" < $D/$1.wav > $D/$1.ogg 2>/dev/null; else oggenc -Q -q 9 -o $D/$1.ogg $D/$1.wav; fi
}
mk a 3 330; sleep 1.1; mk b 2 440; sleep 1.1; mk c 2 550     # encoder serials come from time(): different
cat $D/a.ogg $D/b.ogg $D/c.ogg > $D/chain.ogg
# fed in odd-sized pieces, like a pipe
python3 - $D/chain.ogg <<'EOF' | $D/spohiby_ogg $D/out
import sys, random
d = open(sys.argv[1], "rb").read(); i = 0; random.seed(7)
while i < len(d):
    n = random.randint(1, 9000); sys.stdout.buffer.write(d[i:i + n]); sys.stdout.buffer.flush(); i += n
EOF
fail=0
cat $D/out/state
ls $D/out
[ -f $D/out/1.ogg ] && { echo "FAIL: 1.ogg should have been deleted (only current + previous are kept)"; fail=1; }
cmp $D/out/2.ogg $D/b.ogg && echo "OK: track 2 byte-exact" || fail=1
cmp $D/out/3.ogg $D/c.ogg && echo "OK: track 3 byte-exact" || fail=1
grep -q "cur=3 .*done=1" $D/out/state && echo "OK: state says track 3, stream done" || { echo "FAIL: state"; fail=1; }
# junk before the stream and a page cut at the end must not break it
{ printf 'garbage before OggS'; cat $D/a.ogg; head -c 5000 $D/b.ogg; } | $D/spohiby_ogg $D/out2
cmp $D/out2/1.ogg $D/a.ogg && echo "OK: resyncs after junk" || fail=1
grep -q "done=1" $D/out2/state && echo "OK: a cut stream ends cleanly" || fail=1
[ $fail = 0 ] && echo "spohiby_ogg: all OK" || { echo "spohiby_ogg: FAIL"; exit 1; }
