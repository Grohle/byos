#!/bin/bash
# render.sh - the PC test of the recovery menu.
#
#   os/recovery/test/render.sh [--update] [--only CASE]
#
# Builds byosrecovery.c with gcc, draws every screen in Spanish and English from the real code
# and checks them (render.c says what makes it fail), then starts the program as a process to
# see what recovery.sh will see when a menu dies. Pictures: out/recovery/render/es and /en.
# Needs gcc and coreutils (python3 for two extra checks). Touches no player and no network.
#   --update   write the expected paths (test/expect/*.path) from this run: read what changed
#   --only X   one case only (no coverage check)
set -u
cd "$(dirname "$0")/../../.." || exit 1
SRC=os/recovery/test
OUT=out/recovery/render
HOSTD=out/recovery/host
CC=${CC:-gcc}
fail=0
ok()  { echo "ok   $*"; }
bad() { echo "FAIL $*"; fail=1; }

mkdir -p $OUT/es $OUT/en $OUT/run $HOSTD || exit 1
rm -f $OUT/es/*.png $OUT/en/*.png

# The font table in the repo must be what its generator makes: a header edited by hand, or a
# generator changed without running it, would go unnoticed otherwise.
if [ -d /usr/share/consolefonts ] && command -v python3 >/dev/null 2>&1; then
    if python3 os/recovery/mkrecfont.py -o $HOSTD/recovery_font.check.h >/dev/null &&
       cmp -s $HOSTD/recovery_font.check.h os/recovery/recovery_font.h; then ok "recovery_font.h is what mkrecfont.py generates"
    else bad "recovery_font.h is not what mkrecfont.py generates"; fi
else echo "skip recovery_font.h not regenerated (no console fonts or no python3 here)"; fi

FLAGS="-std=gnu11 -O1 -g -Wall -Wextra -Werror"
# The driver starts the program some hundred times in one process: the sanitizers watch every
# buffer of the menu while it draws every screen.
$CC $FLAGS -fsanitize=address,undefined -fno-sanitize-recover=undefined -o $HOSTD/render $SRC/render.c || { echo "FAIL render.c does not build"; exit 1; }
$CC $FLAGS -o $HOSTD/byosrecovery os/recovery/byosrecovery.c || { echo "FAIL byosrecovery.c does not build"; exit 1; }

$HOSTD/render --src $SRC --out $OUT "$@" || fail=1

# ---- every picture must be a PNG that a reader accepts (the encoder is our own)
if command -v python3 >/dev/null 2>&1; then
    python3 - $OUT/es $OUT/en <<'EOF' || fail=1
import struct, sys, zlib, glob
bad = n = 0
for d in sys.argv[1:]:
    for p in sorted(glob.glob(d + "/*.png")):
        b = open(p, "rb").read(); n += 1
        try:
            assert b[:8] == b"\x89PNG\r\n\x1a\n", "signature"
            i, idat, hdr = 8, b"", None
            while i < len(b):
                ln, typ = struct.unpack(">I4s", b[i:i + 8]); body = b[i + 8:i + 8 + ln]
                assert struct.unpack(">I", b[i + 8 + ln:i + 12 + ln])[0] == zlib.crc32(typ + body), "chunk CRC"
                if typ == b"IHDR": hdr = struct.unpack(">IIBBBBB", body)
                if typ == b"IDAT": idat += body
                i += 12 + ln
            assert hdr == (320, 480, 8, 2, 0, 0, 0), "header %r" % (hdr,)
            assert len(zlib.decompress(idat)) == 480 * (1 + 320 * 3), "size of the picture data"
        except Exception as e:
            print("FAIL %s: %s" % (p, e)); bad += 1
print("%s %d pictures are valid 320x480 PNG files" % ("FAIL" if bad else "ok  ", n - bad))
sys.exit(1 if bad or not n else 0)
EOF
else echo "skip the PNG files were not read back (no python3 here)"; fi

# ---- the ways a menu can end, as recovery.sh sees them: the real program as a process
if [ $# -eq 0 ]; then
    B=$HOSTD/byosrecovery
    D=$OUT/run/proc
    rm -rf $D; mkdir -p $D/empty $D/root/usr/data/hibymod/shell
    printf 'caps=boot,hiby\nreason=once\n' > $D/recovery.state
    # check NAME EXIT DECISION SCRIPT-LINE...   ("-" = no decision file)
    check() {
        name=$1; want=$2; dec=$3; shift 3
        printf '%s\n' "$@" > $D/keys
        rm -f $D/recovery.dec
        timeout -k 1 2 $B menu --host --tmp $D --lang es --keys $D/keys >/dev/null 2>&1
        got=$?
        have=-; [ -f $D/recovery.dec ] && have=$(head -n 1 $D/recovery.dec)
        if [ "$got" = "$want" ] && [ "$have" = "$dec" ] && [ ! -e $D/recovery.dec.new ]; then ok "process: $name (exit $got, decision $have)"
        else bad "process: $name: exit $got and decision '$have', expected $want and '$dec'"; fi
    }
    check "a choice"                         0   boot "key play"
    check "killed by a signal"               139 -    "crash"
    check "leaves with a code"               4   -    "exit 4"
    check "exit 0 without a decision"        0   -    "exit 0"
    check "a script it cannot read"          2   -    "dance"
    check "stops answering"                  124 -    "hang"
    check "stops answering, ignores signals" 137 -    "hang-hard"
    $B >/dev/null 2>&1; [ $? = 2 ] && ok "process: no arguments (exit 2)" || bad "process: no arguments"
    $B menu --tmp >/dev/null 2>&1; [ $? = 2 ] && ok "process: an option without its value (exit 2)" || bad "process: an option without its value"
    # The player's backend with nothing under --root: no screen. It must give up at once with
    # code 3 and write no decision, not wait for keys in front of a screen nobody can see.
    rm -f $D/recovery.dec
    timeout -k 1 5 $B menu --tmp $D --root $D/empty --lang es >/dev/null 2>&1; got=$?
    [ $got = 3 ] && [ ! -e $D/recovery.dec ] && ok "process: no screen (exit 3, no decision)" || bad "process: no screen: exit $got"
    p=$(timeout -k 1 5 $B probe --tmp $D/empty --root $D/empty --lang en); got=$?
    if [ $got = 0 ] && echo "$p" | grep -q '^fb_ok=0$' && echo "$p" | grep -q '^keys_ok=0$' && echo "$p" | grep -q '^lang=en$' &&
       echo "$p" | grep -q '^input_event_bytes=[0-9]'; then ok "process: probe with no devices (exit 0, fb_ok=0, keys_ok=0)"
    else bad "process: probe: exit $got: $p"; fi
    # the language rule of the shell: "lang xx" in launcher.conf, else HiBy's own in user.ini
    lang_is() {
        got=$($B probe --tmp $D/empty --root $D/root | sed -n 's/^lang=//p')
        [ "$got" = "$1" ] && ok "language: $2 -> $got" || bad "language: $2 -> '$got', expected $1"
    }
    lang_is es "no settings at all"
    printf 'theme dark\nlang en\n' > $D/root/usr/data/hibymod/shell/launcher.conf;  lang_is en "lang en in launcher.conf"
    printf 'lang de\n' > $D/root/usr/data/hibymod/shell/launcher.conf;              lang_is en "lang de (no German here: English)"
    printf 'lang es\n' > $D/root/usr/data/hibymod/shell/launcher.conf;              lang_is es "lang es in launcher.conf"
    printf 'lang sys\n' > $D/root/usr/data/hibymod/shell/launcher.conf
    printf '\000\000\000\000\000\000\000\000\010\000\000\000' > $D/root/usr/data/user.ini; lang_is es "lang sys, HiBy set to Spanish (8)"
    printf '\000\000\000\000\000\000\000\000\001\000\000\000' > $D/root/usr/data/user.ini; lang_is en "lang sys, HiBy set to another one (1)"
fi

echo "pictures: $(ls $OUT/es/*.png 2>/dev/null | wc -l) in $OUT/es, $(ls $OUT/en/*.png 2>/dev/null | wc -l) in $OUT/en"
[ $fail = 0 ] && echo "RENDER OK" || echo "RENDER FAILED"
exit $fail
