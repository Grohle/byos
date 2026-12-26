#!/bin/bash
# PC tests (WSL) of the online updates (docs/OTA.md). Never touches the device.
#   wsl -d Ubuntu -- bash /mnt/c/Users/alber/Downloads/Hiby/hibymod/tests/ota_test.sh
# 1. unit: src/ota_net.inc.c (SHA-256/512, Ed25519 against RFC 8032 + Python backends,
#    signatures good/bad/tampered/rotated, JSON, versions, hostile tars, manifests) and the
#    13-language table, with ASan/UBSan.
# 2. tools: ota_sign.py (genkey refuses the repo, sign/verify, pure-Python backend agrees),
#    ota_release.py (tar, signed JSON, key check).
# 3. flow: the real worker thread + hibynet (x86) + a local HTTP server with GitHub-like
#    redirects and Range, + the real hibyos_install.sh under dash (like tools/simtest_install.sh):
#    check, dropped and paused downloads resumed with Range, install, shell-vs-reboot, rollback
#    both ways, tampered tar/JSON, wrong key, downgrade, battery, no SD, failed install
#    restores the previous version, sys/ overrides of the installer, user state untouched.
set -u
R=$(cd "$(dirname "$0")/.." && pwd)
T=/tmp/otatest
FIX=$T/fix
NET=${OTA_TEST_NET:-$HOME/hiby/net/hibynet-x86-ota}
PY=python3
fails=0
ok()  { echo "  ok   $*"; }
bad() { echo "  FAIL $*"; fails=$((fails + 1)); }
chk() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

rm -rf $T; mkdir -p $T
echo "=== fixtures"
$PY $R/tests/ota_fixtures.py $FIX || { echo "fixtures failed"; exit 1; }
PUB=$(cat $FIX/pub1.hex)

echo; echo "=== 1. unit (ASan + UBSan)"
gcc -O1 -g -Wall -Wextra -Wno-unused-function -Wno-sign-compare -Wno-unused-parameter -fsanitize=address,undefined \
    -fno-sanitize-recover=undefined -DOTA_PUBKEY_HEX="\"$PUB\"" -I$R/src -o $T/ota_test $R/tests/ota_test.c -lpthread \
    || { echo "build failed"; exit 1; }
$T/ota_test unit $FIX || fails=$((fails + 1))
# the HiBy R1 build of the same code (-DHM_MODEL_R1: format 2 + "model": "r1", payload-r1/)
gcc -O1 -g -Wall -Wextra -Wno-unused-function -Wno-sign-compare -Wno-unused-parameter -fsanitize=address,undefined \
    -fno-sanitize-recover=undefined -DHM_MODEL_R1 -DOTA_PUBKEY_HEX="\"$PUB\"" -I$R/src -o $T/ota_test_r1 $R/tests/ota_test.c -lpthread \
    || { echo "build (R1) failed"; exit 1; }
$T/ota_test_r1 unit $FIX || fails=$((fails + 1))
# the shell's own build flags on the core (no warnings with -Wall -Wextra), both players
for M in "" -DHM_MODEL_R1; do
gcc -fsyntax-only -Wall -Wextra -Wno-unused-function -DOTA_CORE_ONLY $M -I$R/src -x c - <<'EOF' 2>&1 | grep -v '^$' && bad "warnings in the core ${M:-R3 II}" || ok "core compiles without warnings (-Wall -Wextra ${M:-R3 II})"
static void lg(const char *f, ...) { (void)f; }
#include "ota_net.inc.c"
int main(void) { return 0; }
EOF
done

echo; echo "=== 2. tools"
KEYDIR=$T/keys; mkdir -p $KEYDIR
out=$($PY $R/tools/ota_sign.py genkey --key $R/tests/should_not_exist.key 2>&1); rc=$?
chk "genkey refuses a path inside the repository" "[ $rc != 0 ] && [ ! -f $R/tests/should_not_exist.key ]"
$PY $R/tools/ota_sign.py genkey --key $KEYDIR/k.key >/dev/null; rc=$?
chk "genkey outside the repo (mode 600)" "[ $rc = 0 ] && [ \"\$(stat -c %a $KEYDIR/k.key)\" = 600 ]"
$PY $R/tools/ota_sign.py genkey --key $KEYDIR/k.key >/dev/null 2>&1
chk "genkey never overwrites a key" "[ $? != 0 ]"
cp $FIX/json/good.json $T/s.json
sed -i 's/"signature": "ed25519:[0-9a-f]*"/"signature": "ed25519:'$(printf '0%.0s' $(seq 128))'"/' $T/s.json
$PY $R/tools/ota_sign.py sign --key $KEYDIR/k.key $T/s.json >/dev/null
KPUB=$($PY $R/tools/ota_sign.py pubkey --key $KEYDIR/k.key)
chk "sign + verify (cryptography)" "$PY $R/tools/ota_sign.py verify $T/s.json --pub $KPUB >/dev/null"
chk "verify with the pure-Python backend" "HIBYOS_OTA_BACKEND=pure $PY $R/tools/ota_sign.py verify $T/s.json --pub $KPUB >/dev/null"
chk "verify refuses another key" "! $PY $R/tools/ota_sign.py verify $T/s.json --pub $PUB >/dev/null"
sed -i 's/Fixed things/Fixed thingz/' $T/s.json
chk "verify refuses a tampered file" "! $PY $R/tools/ota_sign.py verify $T/s.json --pub $KPUB >/dev/null"
cp $R/src/ota_net.inc.c $T/src_backup.c
cp $R/src/ota_net.inc.c $T/ota_net_copy.c
$PY - "$T/ota_net_copy.c" "$KPUB" "$R/tools" <<'EOF'
import sys
sys.path.insert(0, sys.argv[3])
import ota_sign
ota_sign.install_pub(sys.argv[2], 1, src=sys.argv[1])
assert ota_sign.compiled_pubkeys(sys.argv[1]) == [sys.argv[2]]
ota_sign.install_pub(sys.argv[2], 2, src=sys.argv[1])
assert ota_sign.compiled_pubkeys(sys.argv[1]) == [sys.argv[2], sys.argv[2]]
EOF
chk "install writes OTA_PUBKEY / OTA_PUBKEY2 (on a copy)" "[ $? = 0 ] && cmp -s $R/src/ota_net.inc.c $T/src_backup.c"
chk "the repository source keeps one well-formed public key" "grep -q 'OTA_PUBKEY_HEX \"[0-9a-f]\{64\}\" /\* OTA_PUBKEY \*/' $R/src/ota_net.inc.c"

echo; echo "=== 3. flow (worker + hibynet x86 + local server + real installer under dash)"
# hibynet for the PC from the current source (deps of tools/wsl/zbuild_net.sh x86; bin/ untouched)
if [ ! -x $NET ] || [ $R/src/hibynet.c -nt $NET ]; then
    N=$HOME/hiby/net
    gcc -Os -Wno-format-truncation -Wall -Wno-unused-function -I$HOME/hiby/third -I$N/x86/include -o $NET $R/src/hibynet.c         -L$N/x86/lib -lmbedtls -lmbedx509 -lmbedcrypto -ljpeg -lm 2>&1 | tail -3
fi
if [ ! -x $NET ] || ! strings $NET | grep -q HIBYNET_RESUME; then
    echo "  hibynet x86 missing or without HIBYNET_RESUME: tools/wsl/zbuild_net.sh x86"; bad "hibynet-x86"; echo "$fails FAILURES"; exit 1
fi
SIM=$T/dev; SRV=$T/srv
mkdir -p $SIM/bin $SIM/sd $SIM/data/hibymod $SIM/tmp $SIM/flags $SRV
for d in layout/theme3/launcher litegui/theme3/launcher layout/theme3/topbar; do mkdir -p $SIM/res/$d; done
printf '{"stock":1}' > $SIM/res/layout/theme3/launcher/hiby_launcher_apps.view
printf '{"stock_topbar":1}' > $SIM/res/layout/theme3/topbar/topbar.view
printf 'stock view' > $SIM/res/layout/theme3/hiby_main_category.view
printf 'PNG stock' > $SIM/res/litegui/theme3/launcher/music.png
printf 'PNG stock2' > $SIM/res/litegui/theme3/launcher/book.png
mkdir -p $SIM/proot$SIM; cp -a $SIM/res $SIM/proot$SIM/res
cat > $SIM/bin/mount <<X
#!/bin/sh
[ "\$1" = "-o" ] && [ "\$2" = bind ] || exit 1
rmdir "\$4" 2>/dev/null; ln -sfn "\$3" "\$4"
X
printf '#!/bin/sh\nrm -f "$1"; mkdir -p "$1"\n' > $SIM/bin/umount
printf '#!/bin/sh\nexit 0\n' > $SIM/bin/sync
chmod +x $SIM/bin/*
echo "/dev/mmcblk0 $SIM/sd exfat rw 0 0" > $SIM/mounts
echo 80 > $SIM/batt; echo 0 > $SIM/usb
printf '#!/bin/sh\ncase "$1" in status) echo "ByOS 0.9.0" ;; esac\n' > $SIM/hibymod_cli
H=$SIM/data/hibymod
export PATH=$SIM/bin:$PATH HIBYOS_HM=$H HIBYOS_DATA=$SIM/data HIBYOS_SD=$SIM/sd HIBYOS_SD_RE=" $SIM/sd " \
    HIBYOS_RES=$SIM/res HIBYOS_MOUNTS=$SIM/mounts HIBYOS_ROOTFS=$SIM/proot HIBYOS_TMP=$SIM/tmp HIBYOS_WAIT=1 HIBYOS_FLAGS=$SIM/flags \
    HIBYOS_ROOTBIN=$R/overlay/usr/bin
export OTA_SD=$SIM/sd OTA_HM=$H OTA_NET=$NET OTA_SH=/usr/bin/dash OTA_INSTALLER=$R/overlay/usr/bin/hibyos_install.sh \
    OTA_MOUNTS=$SIM/mounts OTA_BATT=$SIM/batt OTA_USB=$SIM/usb OTA_CLI=$SIM/hibymod_cli
dash -n $R/overlay/usr/bin/hibyos_install.sh && ok "installer: dash -n" || bad "installer syntax"

$PY $R/tests/ota_httpd.py $SRV $T/port $T/http.log & SRVPID=$!
trap 'kill $SRVPID 2>/dev/null' EXIT
for i in $(seq 50); do [ -s $T/port ] && break; sleep 0.1; done
PORT=$(cat $T/port)
export OTA_URL=http://127.0.0.1:$PORT/latest/download/hibyos-update.json
cat > $T/cl.json <<'EOF'
{"en": ["Faster scrolling", "New Software Update page"], "es": ["Desplazamiento más fluido", "Nueva página de Actualización de software"],
 "fr": "Défilement plus fluide.", "de": "Schnelleres Scrollen."}
EOF
P=$T/payloads; mkdir -p $P
$PY $R/tests/ota_mkpayload.py $P/0.9.0 0.9.0 --shell 0 --theme 0 --override
$PY $R/tests/ota_mkpayload.py $P/0.9.1 0.9.1 --shell 1 --theme 0 --override
$PY $R/tests/ota_mkpayload.py $P/0.9.2 0.9.2 --shell 1 --theme 2 --override
$PY $R/tests/ota_mkpayload.py $P/0.9.3 0.9.3 --shell 3 --theme 2 --no-launcher-view
release() {   # version payload_dir [prev] [key]: publishes on the local server
    local prev=""; [ -n "${3:-}" ] && prev="--prev-payload $3"
    $PY $R/tools/ota_release.py --key ${4:-$FIX/test1.key} --changelog $T/cl.json --version $1 --payload $2 $prev \
        --url-base http://127.0.0.1:$PORT/dl/ --out $T/rel/$1 --allow-key-mismatch >$T/rel_$1.txt || { cat $T/rel_$1.txt; return 1; }
    cp $T/rel/$1/hibyos-payload-$1.tar $T/rel/$1/hibyos-update.json $SRV/
}
op() { $T/ota_test op "$@" 2>>$T/worker.log | tail -1; }
field() { echo "$1" | tr ' ' '\n' | grep "^$2=" | cut -d= -f2; }
sdver() { head -1 $SIM/sd/ByOS/payload/VERSION 2>/dev/null; }
prevver() { head -1 $SIM/sd/ByOS/ota/previous/payload/VERSION 2>/dev/null; }

# device with 0.9.0 installed the usual way (SD payload + installer)
mkdir -p $SIM/sd/ByOS; cp -a $P/0.9.0 $SIM/sd/ByOS/payload
dash $R/overlay/usr/bin/hibyos_install.sh install >/dev/null
chk "0.9.0 installed by the installer" "[ \"\$(cat $H/payload_version)\" = 0.9.0 ]"
printf 'lang en\n' > $H/shell/launcher.conf; echo 'cpu 1' > $H/power.conf; mkdir -p $H/apps/org.x $H/archivos
printf 'app' > $H/apps/org.x/app.json; printf 'mine' > $H/archivos/nota.txt; printf 'x' > $H/shell/wall_custom.raw
userstate() { grep -q 'lang en' $H/shell/launcher.conf && [ "$(cat $H/power.conf)" = 'cpu 1' ] && [ -f $H/apps/org.x/app.json ] && [ "$(cat $H/archivos/nota.txt)" = mine ] && [ -f $H/shell/wall_custom.raw ]; }

echo "  -- release 0.9.1 (interface-only change)"
release 0.9.1 $P/0.9.1 $P/0.9.0 || bad "ota_release 0.9.1"
chk "ota_release: restart=shell computed from the manifests" "grep -q '\"restart\": \"shell\"' $T/rel/0.9.1/hibyos-update.json"
chk "ota_release: gh command printed (not run)" "grep -q 'gh release create v0.9.1' $T/rel_0.9.1.txt"
chk "ota_release: reproducible tar" "cp $T/rel/0.9.1/hibyos-payload-0.9.1.tar $T/a.tar && release 0.9.1 $P/0.9.1 $P/0.9.0 && cmp -s $T/a.tar $T/rel/0.9.1/hibyos-payload-0.9.1.tar"
$PY $R/tools/ota_release.py --key $FIX/test1.key --changelog $T/cl.json --version 0.9.1 --payload $P/0.9.1 --out $T/rel/x >/dev/null 2>&1
chk "ota_release refuses a key that is not compiled in" "[ $? != 0 ]"
echo '{"en": "x"}' > $T/cl_bad.json
$PY $R/tools/ota_release.py --key $FIX/test1.key --changelog $T/cl_bad.json --version 0.9.1 --payload $P/0.9.1 --out $T/rel/x --allow-key-mismatch >/dev/null 2>&1
chk "ota_release requires en/es/fr changelogs" "[ $? != 0 ]"
$PY $R/tools/ota_release.py --key $FIX/test1.key --changelog $T/cl.json --version 0.9.5 --payload $P/0.9.1 --out $T/rel/x --allow-key-mismatch >/dev/null 2>&1
chk "ota_release refuses a payload of another version" "[ $? != 0 ]"
# players: an R1 payload (MODEL r1) is released as format 2 + "model", under its own names and
# with its tar under payload-r1/ (docs/OTA.md, "Players"); neither tool mixes the two
rm -rf $T/r1pl; cp -a $P/0.9.1 $T/r1pl; echo r1 > $T/r1pl/MODEL
(cd $T/r1pl && find . -type f ! -name MANIFEST.md5 | sed 's#^\./##' | sort | xargs md5sum > MANIFEST.md5)
$PY $R/tools/ota_release.py --model r1 --key $FIX/test1.key --changelog $T/cl.json --version 0.9.1 --payload $T/r1pl --out $T/rel/r1 --allow-key-mismatch >/dev/null 2>&1
chk "ota_release --model r1: hibyos-update-r1.json format 2 + model r1, tar under payload-r1/ only" "grep -q '\"format\": 2' $T/rel/r1/hibyos-update-r1.json && grep -q '\"model\": \"r1\"' $T/rel/r1/hibyos-update-r1.json && tar tf $T/rel/r1/hibyos-payload-r1-0.9.1.tar | grep -qx payload-r1/MODEL && ! tar tf $T/rel/r1/hibyos-payload-r1-0.9.1.tar | grep -q '^payload/'"
$PY $R/tools/ota_release.py --key $FIX/test1.key --changelog $T/cl.json --version 0.9.1 --payload $T/r1pl --out $T/rel/x --allow-key-mismatch >/dev/null 2>&1
chk "ota_release refuses an R1 payload for the R3 II" "[ $? != 0 ]"
$PY $R/tools/ota_release.py --model r1 --key $FIX/test1.key --changelog $T/cl.json --version 0.9.1 --payload $P/0.9.1 --out $T/rel/x --allow-key-mismatch >/dev/null 2>&1
chk "ota_release refuses an R3 II payload (no MODEL) for the R1" "[ $? != 0 ]"

printf '#!/bin/sh\nls /proc/self/fd > %s/fds.txt\nexec %s "$@"\n' $T $NET > $T/netwrap; chmod +x $T/netwrap
exec 7>$T/leak.txt                                   # an fd the test process holds (like the shim socket)
r=$(OTA_NET=$T/netwrap op check); echo "     $r"
exec 7>&-
chk "children get no inherited descriptors (only 0-2, ls's own 3, dash's script fd 10)" "[ -s $T/fds.txt ] && ! grep -qvxE '0|1|2|3|10' $T/fds.txt"
chk "check: 0.9.1 available" "[ \"$(field "$r" state)\" = AVAILABLE ] && [ \"$(field "$r" installed)\" = 0.9.0 ]"
chk "check went through the /latest/download redirect" "grep -q '^GET /latest/download/hibyos-update.json - 302' $T/http.log && grep -q '^GET /dl/hibyos-update.json - 200' $T/http.log"
SIZE=$(stat -c %s $SRV/hibyos-payload-0.9.1.tar)
echo $((SIZE / 3)) > $SRV/.cut
r=$(op install); echo "     $r"
PART=$SIM/sd/ByOS/ota/hibyos-payload-0.9.1.tar.part
chk "dropped connection: paused (NET), .part kept" "[ \"$(field "$r" state)\" = PAUSED ] && [ \"$(field "$r" err)\" = NET ] && [ -s $PART ]"
chk "nothing installed yet" "[ \"\$(cat $H/payload_version)\" = 0.9.0 ] && [ \"\$(sdver)\" = 0.9.0 ]"
r=$(op load); echo "     $r"
chk "reopening the page: paused with the partial size" "[ \"$(field "$r" state)\" = PAUSED ] && [ \"$(field "$r" got)\" = \$(stat -c %s $PART) ]"
echo 30 > $SRV/.slow
r=$(op install pause-at $((SIZE / 2))); echo "     $r"
rm -f $SRV/.slow
chk "user pause: PAUSED, more bytes kept" "[ \"$(field "$r" state)\" = PAUSED ] && [ \$(stat -c %s $PART) -gt $((SIZE / 3)) ]"
chk "the pause resumed with Range" "grep -q '^GET /dl/hibyos-payload-0.9.1.tar bytes=$((SIZE / 3))- 206' $T/http.log"
GOT=$(stat -c %s $PART)
mkdir -p $SIM/sd/ByOS/ota/previous/payload-r1 && echo 7.7.7 > $SIM/sd/ByOS/ota/previous/payload-r1/VERSION   # an R1 shares the card
r=$(op install); echo "     $r"
chk "resumed again with Range from the kept bytes" "grep -q \"^GET /dl/hibyos-payload-0.9.1.tar bytes=$GOT- 206\" $T/http.log"
chk "installed 0.9.1, interface restart only" "[ \"$(field "$r" state)\" = DONE ] && [ \"$(field "$r" restart)\" = 1 ] && [ \"\$(cat $H/payload_version)\" = 0.9.1 ]"
chk "new shell binary in place" "cmp -s $P/0.9.1/bin/hibyshell $H/shell/hibyshell"
chk "SD payload = 0.9.1, ota/previous = 0.9.0 (boot will not reinstall the old one)" "[ \"\$(sdver)\" = 0.9.1 ] && [ \"\$(prevver)\" = 0.9.0 ]"
chk "download and staging removed" "[ ! -e $PART ] && [ ! -e $SIM/sd/ByOS/ota/hibyos-payload-0.9.1.tar ] && [ ! -e $SIM/sd/ByOS/ota/stage ]"
chk "shared card: the R1's rollback copy (ota/previous/payload-r1) survives the R3 II's install" "[ \"\$(cat $SIM/sd/ByOS/ota/previous/payload-r1/VERSION)\" = 7.7.7 ]"
chk "user state untouched" "userstate"
touch $T/stamp; sleep 1
dash $R/overlay/usr/bin/hibyos_install.sh boot; dash $R/overlay/usr/bin/hibyos_install.sh late
chk "next boot: nothing to install (no writes)" "[ -z \"\$(cd $SIM/data && find . -type f -newer $T/stamp)\" ]"
r=$(op check); echo "     $r"
chk "check again: up to date" "[ \"$(field "$r" state)\" = UPTODATE ]"

echo "  -- sys/ override of the installer"
chk "sysok: override valid" "dash $R/overlay/usr/bin/hibyos_install.sh sysok hibyos_install.sh"
: > $SIM/tmp/override.log
dash $R/overlay/usr/bin/hibyos_install.sh status >/dev/null
dash $R/overlay/usr/bin/hibyos_install.sh boot
chk "rootfs installer delegates to the valid override (boot)" "grep -q 'OVERRIDE boot' $SIM/tmp/override.log"
chk "status/sysok are never delegated" "! grep -q 'OVERRIDE status' $SIM/tmp/override.log"
: > $SIM/tmp/override.log; HIBYOS_NO_OVERRIDE=1 dash $R/overlay/usr/bin/hibyos_install.sh boot
chk "HIBYOS_NO_OVERRIDE=1: built-in one" "[ ! -s $SIM/tmp/override.log ]"
echo 2 > $SIM/flags/.hibymod_bootfail
chk "2 failed boots: override ignored" "! dash $R/overlay/usr/bin/hibyos_install.sh sysok hibyos_install.sh"
echo 0 > $SIM/flags/.hibymod_bootfail; touch $SIM/flags/.hibymod_safe
chk "safe mode: override ignored" "! dash $R/overlay/usr/bin/hibyos_install.sh sysok hibyos_install.sh"
rm -f $SIM/flags/.hibymod_safe; cp $H/sys/hibyos_install.sh $T/ov.bak; echo '# tampered' >> $H/sys/hibyos_install.sh
chk "tampered override (sha256 mismatch): ignored" "! dash $R/overlay/usr/bin/hibyos_install.sh sysok hibyos_install.sh"
cp $T/ov.bak $H/sys/hibyos_install.sh
cp $H/sys/MANIFEST.sha256 $T/man.bak
ROOTREV=$(sed -n 's/^# HIBYOS_SYS_REV=\([0-9][0-9]*\).*/\1/p' $R/overlay/usr/bin/hibyos_install.sh | head -n 1)
for rev in $ROOTREV $((ROOTREV - 1)) 0; do   # a valid pair whose revision is not newer than the rootfs one (old payload, newer firmware)
    sed "s/^# HIBYOS_SYS_REV=.*/# HIBYOS_SYS_REV=$rev/" $T/ov.bak > $H/sys/hibyos_install.sh
    echo "$(sha256sum < $H/sys/hibyos_install.sh | cut -d' ' -f1)  hibyos_install.sh" > $H/sys/MANIFEST.sha256
    chk "valid override with revision $rev (rootfs has $ROOTREV): ignored" "! dash $R/overlay/usr/bin/hibyos_install.sh sysok hibyos_install.sh"
done
cp $T/ov.bak $H/sys/hibyos_install.sh; cp $T/man.bak $H/sys/MANIFEST.sha256
chk "and the newer one is valid again" "dash $R/overlay/usr/bin/hibyos_install.sh sysok hibyos_install.sh"
chk "unknown name: ignored" "! dash $R/overlay/usr/bin/hibyos_install.sh sysok hiby_player.sh"

echo "  -- rollback"
r=$(op rollback); echo "     $r"
chk "restore previous: 0.9.0 installed, SD and previous swapped" "[ \"$(field "$r" state)\" = DONE ] && [ \"\$(cat $H/payload_version)\" = 0.9.0 ] && [ \"\$(sdver)\" = 0.9.0 ] && [ \"\$(prevver)\" = 0.9.1 ]"
chk "old shell binary back, user state untouched" "cmp -s $P/0.9.0/bin/hibyshell $H/shell/hibyshell && userstate"
r=$(op rollback); echo "     $r"
chk "and back again to 0.9.1" "[ \"$(field "$r" state)\" = DONE ] && [ \"\$(cat $H/payload_version)\" = 0.9.1 ] && [ \"\$(prevver)\" = 0.9.0 ]"

echo "  -- release 0.9.2 (theme change -> reboot), tampered tar first"
release 0.9.2 $P/0.9.2 $P/0.9.1 || bad "ota_release 0.9.2"
cp $SRV/hibyos-payload-0.9.2.tar $T/good092.tar
$PY -c "import sys; p=sys.argv[1]; b=bytearray(open(p,'rb').read()); b[700]^=1; open(p,'wb').write(b)" $SRV/hibyos-payload-0.9.2.tar
r=$(op check); echo "     $r"
r=$(op install); echo "     $r"
chk "tampered tar (same size): SHA error, nothing changed" "[ \"$(field "$r" state)\" = ERROR ] && [ \"$(field "$r" err)\" = SHA ] && [ \"\$(cat $H/payload_version)\" = 0.9.1 ] && [ \"\$(sdver)\" = 0.9.1 ]"
chk "the bad download was deleted" "[ ! -e $SIM/sd/ByOS/ota/hibyos-payload-0.9.2.tar ]"
cp $T/good092.tar $SRV/hibyos-payload-0.9.2.tar
echo 10 > $SIM/batt
r=$(op install); echo "     $r"
chk "battery 10% and not charging: refused" "[ \"$(field "$r" err)\" = BATT ] && [ ! -e $SIM/sd/ByOS/ota/hibyos-payload-0.9.2.tar.part ]"
echo 1 > $SIM/usb
grep -v sd $SIM/mounts > $SIM/m2; cp $SIM/mounts $SIM/m1; cp $SIM/m2 $SIM/mounts
r=$(op install); echo "     $r"
chk "charging is enough for the battery rule; no SD (USB storage): refused" "[ \"$(field "$r" err)\" = NOSD ]"
cp $SIM/m1 $SIM/mounts
r=$(op install); echo "     $r"
chk "0.9.2 installed, reboot needed" "[ \"$(field "$r" state)\" = DONE ] && [ \"$(field "$r" restart)\" = 2 ] && [ \"\$(cat $H/payload_version)\" = 0.9.2 ]"
chk "our theme file installed, user state untouched" "grep -q '\"ours\":2' $H/theme/layout/theme3/launcher/hiby_launcher_apps.view && userstate"
echo 80 > $SIM/batt; echo 0 > $SIM/usb

echo "  -- forged update descriptions"
cp $SRV/hibyos-update.json $T/u.json
sed 's/Faster scrolling/Install from evil.example/' $T/u.json > $SRV/hibyos-update.json
r=$(op check); echo "     $r"
chk "tampered JSON: SIG error" "[ \"$(field "$r" state)\" = ERROR ] && [ \"$(field "$r" err)\" = SIG ]"
chk "the verified copy on the SD is kept" "grep -q 'Faster scrolling' $SIM/sd/ByOS/ota/hibyos-update.json && [ ! -e $SIM/sd/ByOS/ota/hibyos-update.json.new ]"
$PY $R/tests/ota_mkpayload.py $P/0.9.9 0.9.9 --shell 9 && release 0.9.9 $P/0.9.9 "" $FIX/test2.key
r=$(op check); echo "     $r"
chk "signed with another key: SIG error" "[ \"$(field "$r" err)\" = SIG ]"
cp $T/rel/r1/hibyos-update-r1.json $SRV/hibyos-update.json        # validly signed, but for the R1 (format 2)
r=$(op check); echo "     $r"
chk "an R1 release served under the R3 II name: FORMAT error, nothing changed" "[ \"$(field "$r" state)\" = ERROR ] && [ \"$(field "$r" err)\" = FORMAT ] && [ \"\$(cat $H/payload_version)\" = 0.9.2 ] && grep -q 'Faster scrolling' $SIM/sd/ByOS/ota/hibyos-update.json"
rm -f $SRV/hibyos-update.json
r=$(op check); echo "     $r"
chk "server without the file (404): NET error" "[ \"$(field "$r" err)\" = NET ]"

echo "  -- downgrade"
release 0.9.1 $P/0.9.1
r=$(op check); echo "     $r"
chk "older release than installed: NEWER" "[ \"$(field "$r" state)\" = NEWER ]"
r=$(op install); echo "     $r"
chk "install without permission: refused (DOWNGRADE)" "[ \"$(field "$r" err)\" = DOWNGRADE ] && [ \"\$(cat $H/payload_version)\" = 0.9.2 ]"
r=$(op install-down); echo "     $r"
chk "explicit downgrade: 0.9.1 installed" "[ \"$(field "$r" state)\" = DONE ] && [ \"\$(cat $H/payload_version)\" = 0.9.1 ] && [ \"\$(prevver)\" = 0.9.2 ]"

echo "  -- an install that fails half-way restores the previous version"
release 0.9.3 $P/0.9.3
r=$(op check); echo "     $r"
r=$(op install); echo "     $r"
chk "INSTALL error" "[ \"$(field "$r" state)\" = ERROR ] && [ \"$(field "$r" err)\" = INSTALL ]"
chk "0.9.1 installed again (files, payload_version, SD payload)" "[ \"\$(cat $H/payload_version)\" = 0.9.1 ] && cmp -s $P/0.9.1/bin/hibyshell $H/shell/hibyshell && [ \"\$(sdver)\" = 0.9.1 ]"
chk "the previous version (0.9.2) is still the rollback target" "[ \"\$(prevver)\" = 0.9.2 ] && [ ! -e $SIM/sd/ByOS/ota/previous.old ] && [ ! -e $SIM/sd/ByOS/ota/previous/payload.old ]"
chk "shared card: the R1's rollback copy survives a failed R3 II install" "[ \"\$(cat $SIM/sd/ByOS/ota/previous/payload-r1/VERSION)\" = 7.7.7 ]"
chk "built-in installer retried after the override failed" "grep -q 'again with the built-in one' $T/worker.log"
chk "user state untouched" "userstate"

echo "  -- needs firmware / min_version"
$PY $R/tests/ota_mkpayload.py $P/1.0.0 1.0.0 --shell 4
$PY $R/tools/ota_release.py --key $FIX/test1.key --changelog $T/cl.json --version 1.0.0 --payload $P/1.0.0 --needs-firmware \
    --url-base http://127.0.0.1:$PORT/dl/ --out $T/rel/1.0.0 --allow-key-mismatch >/dev/null && cp $T/rel/1.0.0/hibyos-* $SRV/
r=$(op check); echo "     $r"
r=$(op install); echo "     $r"
chk "needs_firmware: refused with FIRMWARE (UI shows the Patcher text)" "[ \"$(field "$r" err)\" = FIRMWARE ] && [ \"\$(cat $H/payload_version)\" = 0.9.1 ]"
$PY $R/tools/ota_release.py --key $FIX/test1.key --changelog $T/cl.json --version 1.0.0 --payload $P/1.0.0 --min-version 0.9.5 \
    --url-base http://127.0.0.1:$PORT/dl/ --out $T/rel/1.0.0 --allow-key-mismatch >/dev/null && cp $T/rel/1.0.0/hibyos-* $SRV/
r=$(op check); r=$(op install); echo "     $r"
chk "installed older than min_version: refused (MINVER)" "[ \"$(field "$r" err)\" = MINVER ]"

echo "  -- the page opens, the daily check, both channels (ByOS 1.2.8)"
conf() { printf '%s\n' "$@" > $H/ota.conf; }
doc() {   # version FILE: a signed document published under that name (nothing is installed from it here)
    $PY $R/tools/ota_release.py --key $FIX/test1.key --changelog $T/cl.json --version $1 --payload $P/$1 \
        --url-base http://127.0.0.1:$PORT/dl/ --out $T/rel/ch_$1 --allow-key-mismatch >/dev/null && cp $T/rel/ch_$1/hibyos-update.json $SRV/$2
}
gets() { grep -c "GET /dl/$1 " $T/http.log; }
$PY $R/tests/ota_mkpayload.py $P/0.9.4 0.9.4 --shell 4; $PY $R/tests/ota_mkpayload.py $P/0.9.5-beta 0.9.5-beta --shell 4
export OTA_BETA=http://127.0.0.1:$PORT/dl/beta.json
doc 0.9.4 hibyos-update.json; doc 0.9.5-beta beta.json; rm -f $SIM/sd/ByOS/ota/hibyos-update.json
conf "auto 0" "beta 0"; r=$(op open); echo "     $r"
chk "opening the page finds the new version by itself" "[ \"$(field "$r" state)\" = AVAILABLE ] && [ \"$(field "$r" latest)\" = 0.9.4 ] && [ \"$(field "$r" news)\" = 1 ]"
chk "stable channel: the beta document is never asked for" "[ \"\$(gets beta.json)\" = 0 ]"
chk "'auto 0' of an older ByOS does not switch the daily check off" "grep -qx 'daily 1' $H/ota.conf"
n=$(gets hibyos-update.json); r=$(op open)
chk "opened again within a minute: no second request" "[ \"\$(gets hibyos-update.json)\" = $n ] && [ \"$(field "$r" state)\" = AVAILABLE ]"
conf "daily 1" "beta 1"; r=$(op check); echo "     $r"
chk "beta channel: the newest of both (a newer beta)" "[ \"$(field "$r" latest)\" = 0.9.5-beta ]"
doc 0.9.4 beta.json; $PY $R/tests/ota_mkpayload.py $P/0.9.6 0.9.6 --shell 4; doc 0.9.6 hibyos-update.json; r=$(op check); echo "     $r"
chk "beta channel: a stable release nobody copied to it is found too" "[ \"$(field "$r" latest)\" = 0.9.6 ]"
rm -f $SRV/beta.json; r=$(op check)
chk "beta channel without a document: the stable one" "[ \"$(field "$r" latest)\" = 0.9.6 ] && [ \"$(field "$r" state)\" = AVAILABLE ]"
chk "nothing left behind on the card" "[ \"\$(ls $SIM/sd/ByOS/ota | grep -c 'json\\.')\" = 0 ]"
conf "daily 1" "beta 0"; r=$(op auto); echo "     $r"
chk "the daily check says a new version once" "[ \"$(field "$r" tell)\" = 1 ]"
conf "daily 1" "beta 0" "told 0.9.6"; r=$(op auto)
chk "...and not again" "[ \"$(field "$r" tell)\" = 0 ] && [ \"$(field "$r" news)\" = 1 ]"
mv $SRV/hibyos-update.json $T/away.json; r=$(op auto); echo "     $r"
chk "a daily check that fails changes nothing" "[ \"$(field "$r" state)\" = AVAILABLE ] && [ \"$(field "$r" latest)\" = 0.9.6 ]"
r=$(op check); chk "a check the user asks for says why it failed" "[ \"$(field "$r" state)\" = ERROR ] && [ \"$(field "$r" err)\" = NET ]"
printf '{"broken' > $SRV/hibyos-update.json; r=$(op check); chk "a broken document: its own error" "[ \"$(field "$r" err)\" = SIG ] || [ \"$(field "$r" err)\" = FORMAT ]"
mv $T/away.json $SRV/hibyos-update.json; rm -f $H/ota.conf; unset OTA_BETA

echo "  -- no room in the internal memory while the player runs (installer rev 9)"
release 0.9.6 $P/0.9.6; r=$(op check); was=$(cat $H/payload_version)
printf '#!/bin/sh\necho x; echo "x x x 10 x"\n' > $SIM/bin/df; chmod +x $SIM/bin/df
r=$(op install); echo "     $r"
chk "left for the next start: done, with a whole restart, and it tells the version that comes" "[ \"$(field "$r" state)\" = DONE ] && [ \"$(field "$r" restart)\" = 2 ] && [ \"$(field "$r" installed)\" = 0.9.6 ]"
chk "nothing is installed yet, and the payload waits on the card" "[ \"\$(cat $H/payload_version)\" = $was ] && [ \"\$(sdver)\" = 0.9.6 ] && [ \"\$(sed -n 3p $H/at_boot)\" = go ]"
rm $SIM/bin/df; dash $R/overlay/usr/bin/hibyos_install.sh boot
chk "the next start installs it" "[ \"\$(cat $H/payload_version)\" = 0.9.6 ] && [ ! -e $H/at_boot ]"
$PY $R/tests/ota_mkpayload.py $P/0.9.7 0.9.7 --shell 5; release 0.9.7 $P/0.9.7; r=$(op check)
printf '#!/bin/sh\necho x; echo "x x x 10 x"\n' > $SIM/bin/df; chmod +x $SIM/bin/df; printf '0.9.7\n2\n' > $H/at_boot; : > $T/worker.log
r=$(op install); echo "     $r"
chk "no room at any time: SPACE_DATA, the version there was stays, its payload is back on the card" "[ \"$(field "$r" state)\" = ERROR ] && [ \"$(field "$r" err)\" = SPACE_DATA ] && [ \"\$(cat $H/payload_version)\" = 0.9.6 ] && [ \"\$(sdver)\" = 0.9.6 ]"
chk "and no other installer is tried" "! grep -q 'built-in' $T/worker.log"
rm -f $SIM/bin/df $H/at_boot $H/install_failed
chk "user state untouched" "userstate"

echo; echo "=== 4. HiBy R1 flow (the R1 build of the worker: hibyos-update-r1.json, format 2, payload-r1/)"
S1=$T/dev1; H1=$S1/data/hibymod
mkdir -p $S1/sd $S1/data/hibymod $S1/tmp $S1/flags
for d in layout/theme2/launcher litegui/theme2/launcher; do mkdir -p $S1/res/$d; done   # the R1 has theme2 only
printf 'stock r1 view' > $S1/res/layout/theme2/launcher/hiby_launcher_apps.view
printf 'PNG r1 stock' > $S1/res/litegui/theme2/launcher/music.png
mkdir -p $S1/proot$S1; cp -a $S1/res $S1/proot$S1/res
echo R1 > $S1/webhost                                                   # the installer's player: R1
echo "/dev/mmcblk0 $S1/sd exfat rw 0 0" > $S1/mounts
echo 80 > $S1/batt; echo 0 > $S1/usb; cp $SIM/hibymod_cli $S1/hibymod_cli
export HIBYOS_HM=$H1 HIBYOS_DATA=$S1/data HIBYOS_SD=$S1/sd HIBYOS_SD_RE=" $S1/sd " HIBYOS_RES=$S1/res HIBYOS_MOUNTS=$S1/mounts \
    HIBYOS_ROOTFS=$S1/proot HIBYOS_TMP=$S1/tmp HIBYOS_FLAGS=$S1/flags HIBYOS_WEBHOST=$S1/webhost
export OTA_SD=$S1/sd OTA_HM=$H1 OTA_MOUNTS=$S1/mounts OTA_BATT=$S1/batt OTA_USB=$S1/usb OTA_CLI=$S1/hibymod_cli
export OTA_URL=http://127.0.0.1:$PORT/latest/download/hibyos-update-r1.json
op1() { $T/ota_test_r1 op "$@" 2>>$T/worker_r1.log | tail -1; }
sdver1() { head -1 $S1/sd/ByOS/payload-r1/VERSION 2>/dev/null; }
prevver1() { head -1 $S1/sd/ByOS/ota/previous/payload-r1/VERSION 2>/dev/null; }
release1() {   # version payload_dir [prev]: an R1 release (format 2) on the local server
    local prev=""; [ -n "${3:-}" ] && prev="--prev-payload $3"
    $PY $R/tools/ota_release.py --model r1 --key $FIX/test1.key --changelog $T/cl.json --version $1 --payload $2 $prev \
        --url-base http://127.0.0.1:$PORT/dl/ --out $T/rel1/$1 --allow-key-mismatch >$T/rel1_$1.txt || { cat $T/rel1_$1.txt; return 1; }
    cp $T/rel1/$1/hibyos-payload-r1-$1.tar $T/rel1/$1/hibyos-update-r1.json $SRV/
}
forge1() {   # version payload_dir tar_top: re-tars the R1 release of that version (entries under tar_top/) and signs it
    $PY - "$R/tools" "$2" "$3" "$SRV/hibyos-update-r1.json" "$SRV/hibyos-payload-r1-$1.tar" "$FIX/test1.key" <<'EOF'
import hashlib, json, os, sys
sys.path.insert(0, sys.argv[1])
import ota_release, ota_sign
pl, top, jp, tp, key = sys.argv[2:7]
ota_release.build_tar(pl, tp, top)
d = json.load(open(jp, encoding="utf-8"))
d["payload"]["size"] = os.path.getsize(tp)
d["payload"]["sha256"] = hashlib.sha256(open(tp, "rb").read()).hexdigest()
d["signature"] = "ed25519:" + "0" * 128
open(jp, "wb").write(ota_sign.sign_bytes((json.dumps(d, ensure_ascii=False, indent=1) + "\n").encode(), ota_sign.load_seed(key)))
EOF
}
P1=$T/payloads_r1; mkdir -p $P1
$PY $R/tests/ota_mkpayload.py $P1/0.9.0 0.9.0 --model r1 --shell 0 --override
$PY $R/tests/ota_mkpayload.py $P1/0.9.1 0.9.1 --model r1 --shell 1 --override
$PY $R/tests/ota_mkpayload.py $P1/0.9.2 0.9.2 --model r1 --shell 1 --disp 2 --override
$PY $R/tests/ota_mkpayload.py $P1/0.9.3 0.9.3 --model r1 --shell 3 --override
$PY $R/tests/ota_mkpayload.py $P1/0.9.3x 0.9.3 --model r1 --shell 3 --override --model-file r3ii_2025
$PY $R/tests/ota_mkpayload.py $P1/0.9.3n 0.9.3 --model r1 --shell 3 --override --model-file ""
mkdir -p $S1/sd/ByOS; cp -a $P1/0.9.0 $S1/sd/ByOS/payload-r1
cp -a $P/0.9.1 $S1/sd/ByOS/payload                                     # an R3 II payload on the same card: never touched
dash $R/overlay/usr/bin/hibyos_install.sh install >/dev/null
chk "R1: 0.9.0 installed by the installer from ByOS/payload-r1" "[ \"\$(cat $H1/payload_version)\" = 0.9.0 ] && cmp -s $P1/0.9.0/bin/hibyshell $H1/shell/hibyshell"
printf 'lang en\n' > $H1/shell/launcher.conf; printf 'mine' > $H1/power.conf
# the R3 II's payload and its rollback copy (6.6.6, planted below) untouched, nothing else of it created
r3card() { [ "$(head -1 $S1/sd/ByOS/payload/VERSION)" = 0.9.1 ] && cmp -s $P/0.9.1/bin/hibyshell $S1/sd/ByOS/payload/bin/hibyshell && [ "$(cat $S1/sd/ByOS/ota/previous/payload/VERSION)" = 6.6.6 ] && [ "$(ls $S1/sd/ByOS/ota/previous/payload)" = VERSION ]; }
userstate1() { grep -q 'lang en' $H1/shell/launcher.conf && [ "$(cat $H1/power.conf)" = mine ]; }

release1 0.9.1 $P1/0.9.1 $P1/0.9.0 || bad "ota_release --model r1 0.9.1"
mkdir -p $S1/sd/ByOS/ota/previous/payload && echo 6.6.6 > $S1/sd/ByOS/ota/previous/payload/VERSION   # the R3 II's rollback copy (shared card)
r=$(op1 check); echo "     $r"
chk "R1 check: 0.9.1 available from hibyos-update-r1.json" "[ \"$(field "$r" state)\" = AVAILABLE ] && [ \"$(field "$r" installed)\" = 0.9.0 ]"
chk "R1 check went through /latest/download/hibyos-update-r1.json" "grep -q '^GET /latest/download/hibyos-update-r1.json - 302' $T/http.log && grep -q '^GET /dl/hibyos-update-r1.json - 200' $T/http.log"
chk "the verified R1 document is kept as ota/hibyos-update.json (same file as hibysync stages)" "grep -q '\"model\": \"r1\"' $S1/sd/ByOS/ota/hibyos-update.json"
SIZE1=$(stat -c %s $SRV/hibyos-payload-r1-0.9.1.tar)
echo $((SIZE1 / 2)) > $SRV/.cut
r=$(op1 install); echo "     $r"
chk "R1: dropped download paused with hibyos-payload-r1-0.9.1.tar.part" "[ \"$(field "$r" state)\" = PAUSED ] && [ -s $S1/sd/ByOS/ota/hibyos-payload-r1-0.9.1.tar.part ]"
r=$(op1 install); echo "     $r"
chk "R1: resumed with Range" "grep -q \"^GET /dl/hibyos-payload-r1-0.9.1.tar bytes=$((SIZE1 / 2))- 206\" $T/http.log"
chk "R1: 0.9.1 installed, interface restart only (MODEL restarts nothing)" "[ \"$(field "$r" state)\" = DONE ] && [ \"$(field "$r" restart)\" = 1 ] && [ \"\$(cat $H1/payload_version)\" = 0.9.1 ] && cmp -s $P1/0.9.1/bin/hibyshell $H1/shell/hibyshell"
chk "R1: SD payload-r1 = 0.9.1, ota/previous/payload-r1 = 0.9.0, stage and download removed" "[ \"\$(sdver1)\" = 0.9.1 ] && [ \"\$(prevver1)\" = 0.9.0 ] && [ \"$(field "$r" prev)\" = 0.9.0 ] && [ ! -e $S1/sd/ByOS/ota/stage ] && [ ! -e $S1/sd/ByOS/ota/hibyos-payload-r1-0.9.1.tar ]"
chk "R1: the R3 II payload and its rollback copy (ota/previous/payload) on the card untouched" "r3card"
chk "R1: user state untouched" "userstate1"
r=$(op1 check); echo "     $r"
chk "R1: check again: up to date" "[ \"$(field "$r" state)\" = UPTODATE ]"
r=$(op1 rollback); echo "     $r"
chk "R1 restore previous: 0.9.0 back, payload-r1 and previous/payload-r1 swapped" "[ \"$(field "$r" state)\" = DONE ] && [ \"\$(cat $H1/payload_version)\" = 0.9.0 ] && [ \"\$(sdver1)\" = 0.9.0 ] && [ \"\$(prevver1)\" = 0.9.1 ] && cmp -s $P1/0.9.0/bin/hibyshell $H1/shell/hibyshell"
r=$(op1 rollback); echo "     $r"
chk "R1: and forward again to 0.9.1" "[ \"$(field "$r" state)\" = DONE ] && [ \"\$(cat $H1/payload_version)\" = 0.9.1 ] && [ \"\$(prevver1)\" = 0.9.0 ] && r3card"

echo "  -- R1: documents and payloads of the other player"
cp $SRV/hibyos-update-r1.json $T/u1.json
release 0.9.2 $P/0.9.2 $P/0.9.1 && cp $SRV/hibyos-update.json $SRV/hibyos-update-r1.json     # a signed R3 II document (format 1)
r=$(op1 check); echo "     $r"
chk "R3 II release (format 1, signed) at the R1 URL: FORMAT, logged as another player's" "[ \"$(field "$r" state)\" = ERROR ] && [ \"$(field "$r" err)\" = FORMAT ] && grep -q 'signed update for another player, not for r1' $T/worker_r1.log"
chk "the R1's verified copy on the SD is kept" "grep -q '\"model\": \"r1\"' $S1/sd/ByOS/ota/hibyos-update.json && [ ! -e $S1/sd/ByOS/ota/hibyos-update.json.new ]"
$PY - $T/u1.json $SRV/hibyos-update-r1.json $FIX/test1.key "$R/tools" <<'EOF'
import json, sys
sys.path.insert(0, sys.argv[4])
import ota_sign
d = json.load(open(sys.argv[1], encoding="utf-8")); d["model"] = "r3ii_2025"; d["signature"] = "ed25519:" + "0" * 128
open(sys.argv[2], "wb").write(ota_sign.sign_bytes((json.dumps(d, ensure_ascii=False, indent=1) + "\n").encode(), ota_sign.load_seed(sys.argv[3])))
EOF
r=$(op1 check); echo "     $r"
chk "format 2 signed for model r3ii_2025: FORMAT" "[ \"$(field "$r" err)\" = FORMAT ]"
sed 's/"model": "r1"/"model": "r3"/' $T/u1.json > $SRV/hibyos-update-r1.json
r=$(op1 check); echo "     $r"
chk "model changed after signing: SIG" "[ \"$(field "$r" err)\" = SIG ]"
release1 0.9.3 $P1/0.9.3 $P1/0.9.1 && forge1 0.9.3 $P1/0.9.3x payload-r1
r=$(op1 check); echo "     $r"
r=$(op1 install); echo "     $r"
chk "signed R1 release whose payload's MODEL says r3ii_2025: TAR error, nothing swapped" "[ \"$(field "$r" err)\" = TAR ] && grep -q \"the payload is for 'r3ii_2025', not for r1\" $T/worker_r1.log && [ \"\$(cat $H1/payload_version)\" = 0.9.1 ] && [ \"\$(sdver1)\" = 0.9.1 ] && [ \"\$(prevver1)\" = 0.9.0 ] && [ ! -e $S1/sd/ByOS/ota/stage ]"
forge1 0.9.3 $P1/0.9.3n payload-r1
r=$(op1 check); r=$(op1 install); echo "     $r"
chk "signed R1 release whose payload has no MODEL (= r3ii_2025): TAR error" "[ \"$(field "$r" err)\" = TAR ] && [ \"\$(cat $H1/payload_version)\" = 0.9.1 ]"
forge1 0.9.3 $P1/0.9.3 payload
r=$(op1 check); r=$(op1 install); echo "     $r"
chk "signed R1 release whose tar is under payload/ (R3 II layout): TAR error, nothing extracted" "[ \"$(field "$r" err)\" = TAR ] && [ \"\$(cat $H1/payload_version)\" = 0.9.1 ] && [ \"\$(sdver1)\" = 0.9.1 ] && r3card"
release1 0.9.3 $P1/0.9.3 $P1/0.9.1
r=$(op1 check); r=$(op1 install); echo "     $r"
chk "the genuine R1 0.9.3: installed" "[ \"$(field "$r" state)\" = DONE ] && [ \"\$(cat $H1/payload_version)\" = 0.9.3 ] && [ \"\$(prevver1)\" = 0.9.1 ] && r3card && userstate1"
release1 0.9.4 $P1/0.9.2 2>/dev/null; chk "ota_release --model r1 refuses a payload of another version" "[ ! -e $T/rel1/0.9.4/hibyos-update-r1.json ]"

echo; echo "=== 5. HiBy R1 alpha line (0.1.0-alpha -> 0.1.1-alpha -> a stable release; tags r1-vX, beta channel)"
$PY $R/tests/ota_mkpayload.py $P1/a010 0.1.0-alpha --model r1 --shell 4 --override
$PY $R/tests/ota_mkpayload.py $P1/a011 0.1.1-alpha --model r1 --shell 5 --override
$PY $R/tests/ota_mkpayload.py $P1/s010 0.1.0 --model r1 --shell 6 --override
$PY $R/tests/ota_mkpayload.py $P1/s020 0.2.0 --model r1 --shell 7 --override
# the tool's R1 defaults (no --url-base: the GitHub URLs) and the R3 II's, unchanged
$PY $R/tools/ota_release.py --model r1 --key $FIX/test1.key --changelog $T/cl.json --version 0.1.0-alpha --payload $P1/a010 \
    --out $T/rela/def --allow-key-mismatch > $T/rela_def.txt 2>&1
J=$T/rela/def/hibyos-update-r1.json
chk "ota_release --model r1 0.1.0-alpha: URLs under the tag r1-v0.1.0-alpha" "grep -q '\"url\": \"https://github.com/Grohle/byos/releases/download/r1-v0.1.0-alpha/hibyos-payload-r1-0.1.0-alpha.tar\"' $J && grep -q '\"firmware_url\": \"https://github.com/Grohle/byos/releases/tag/r1-v0.1.0-alpha\"' $J"
chk "... min_version and min_firmware 0.1.0-alpha (the first release of the R1 line)" "grep -q '\"min_version\": \"0.1.0-alpha\"' $J && grep -q '\"min_firmware\": \"0.1.0-alpha\"' $J"
chk "... printed: a pre-release, never latest, and its copy to ota-beta (the R1's beta channel)" "grep -q 'gh release create r1-v0.1.0-alpha .*--prerelease --latest=false\$' $T/rela_def.txt && grep -q 'gh release upload ota-beta .*hibyos-update-r1.json\" --clobber' $T/rela_def.txt && ! grep -q -- '--latest\$' $T/rela_def.txt"
chk "... notes titled for the R1" "[ \"\$(head -1 $T/rela/def/notes.md)\" = '# ByOS for the HiBy R1 0.1.0-alpha' ]"
$PY $R/tools/ota_release.py --key $FIX/test1.key --changelog $T/cl.json --version 0.9.1 --payload $P/0.9.1 --out $T/rela/r3 --allow-key-mismatch > $T/rela_r3.txt 2>&1
chk "the R3 II defaults are unchanged (tag v0.9.1, min 0.6.0, --latest, title ByOS 0.9.1)" "grep -q '\"url\": \"https://github.com/Grohle/byos/releases/download/v0.9.1/hibyos-payload-0.9.1.tar\"' $T/rela/r3/hibyos-update.json && grep -q '\"min_version\": \"0.6.0\"' $T/rela/r3/hibyos-update.json && grep -q '\"min_firmware\": \"0.6.0\"' $T/rela/r3/hibyos-update.json && grep -q 'gh release create v0.9.1 .*--title \"ByOS 0.9.1\" .*--latest\$' $T/rela_r3.txt && ! grep -q ota-beta $T/rela_r3.txt && [ \"\$(head -1 $T/rela/r3/notes.md)\" = '# ByOS 0.9.1' ]"
$PY $R/tools/ota_release.py --model r1 --key $FIX/test1.key --changelog $T/cl.json --version 0.2.0 --payload $P1/s020 --out $T/rela/st --allow-key-mismatch > $T/rela_st.txt 2>&1
chk "a stable R1 release: tag r1-v0.2.0, latest, with the reminder to attach the R3 II's document" "grep -q 'gh release create r1-v0.2.0 .*--latest\$' $T/rela_st.txt && grep -q \"attach the R3 II's current hibyos-update.json\" $T/rela_st.txt"
# the device: the card installs 0.1.0-alpha (any version other than the installed one), then the online updates
rm -rf $S1/sd/ByOS/payload-r1; cp -a $P1/a010 $S1/sd/ByOS/payload-r1
dash $R/overlay/usr/bin/hibyos_install.sh install >/dev/null
chk "R1: 0.1.0-alpha installed from ByOS/payload-r1 (the R3 II's ByOS/payload on the card untouched)" "[ \"\$(cat $H1/payload_version)\" = 0.1.0-alpha ] && cmp -s $P1/a010/bin/hibyshell $H1/shell/hibyshell && r3card"
chk "installer status names it" "dash $R/overlay/usr/bin/hibyos_install.sh status | grep -q '0.1.0-alpha'"
release1 0.1.0-alpha $P1/a010 || bad "ota_release --model r1 0.1.0-alpha"
r=$(op1 check); echo "     $r"
chk "R1 0.1.0-alpha: its own release document: up to date" "[ \"$(field "$r" state)\" = UPTODATE ] && [ \"$(field "$r" installed)\" = 0.1.0-alpha ]"
release1 0.1.1-alpha $P1/a011 $P1/a010 || bad "ota_release --model r1 0.1.1-alpha"
r=$(op1 check); echo "     $r"
chk "R1 check: 0.1.1-alpha available over 0.1.0-alpha" "[ \"$(field "$r" state)\" = AVAILABLE ]"
r=$(op1 install); echo "     $r"
chk "R1: 0.1.1-alpha installed (interface restart), previous = 0.1.0-alpha" "[ \"$(field "$r" state)\" = DONE ] && [ \"\$(cat $H1/payload_version)\" = 0.1.1-alpha ] && [ \"\$(prevver1)\" = 0.1.0-alpha ] && cmp -s $P1/a011/bin/hibyshell $H1/shell/hibyshell && r3card && userstate1"
release1 0.1.0 $P1/s010 $P1/a011 || bad "ota_release --model r1 0.1.0"
r=$(op1 check); echo "     $r"
chk "a stable 0.1.0 after 0.1.1-alpha is OLDER (NEWER installed): a stable release must be above every alpha" "[ \"$(field "$r" state)\" = NEWER ]"
r=$(op1 install); echo "     $r"
chk "... and is not installed without Install Anyway (DOWNGRADE)" "[ \"$(field "$r" err)\" = DOWNGRADE ] && [ \"\$(cat $H1/payload_version)\" = 0.1.1-alpha ]"
release1 0.2.0 $P1/s020 $P1/a011 || bad "ota_release --model r1 0.2.0"
r=$(op1 check); echo "     $r"
chk "R1 check: the stable 0.2.0 available over 0.1.1-alpha" "[ \"$(field "$r" state)\" = AVAILABLE ]"
r=$(op1 install); echo "     $r"
chk "R1: 0.2.0 installed over the alpha" "[ \"$(field "$r" state)\" = DONE ] && [ \"\$(cat $H1/payload_version)\" = 0.2.0 ] && [ \"\$(prevver1)\" = 0.1.1-alpha ] && r3card && userstate1"

echo; echo "worker log: $T/worker.log ($T/worker_r1.log), server log: $T/http.log"
[ $fails = 0 ] && echo "ALL OK" || echo "$fails FAILURES"
exit $fails
