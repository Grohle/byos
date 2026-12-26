#!/bin/bash
# Simulacion en el PC (WSL) de overlay/usr/bin/hibyos_install.sh con dobles de prueba.
#   bash tools/simtest_install.sh            (antes: python tools/make_payload.py en Windows)
# El instalador se ejecuta con dash (sh POSIX, como el ash de busybox). Recursos de fabrica:
# ~/hiby/rootfs/usr/resource. Todo ocurre en /tmp/hisim; no toca el aparato.
#
# Environment (all optional):
#   STOCKRES   usr/resource of YOUR unpacked official firmware (default ~/hiby/rootfs/usr/resource)
#   SRC_SD     the ByOS folder to install (default out/sd/ByOS, from tools/make_payload.py)
#   EXPECT     folder written by "make_payload.py --expect": the full files the player must
#              end up with for everything in payload/derive/ (compared byte by byte if present;
#              default out/sd_expect)
#   SIM_BB     command that runs the player's own busybox, e.g.
#              "qemu-mipsel-static -L ROOTFS ROOTFS/bin/busybox": the installer and every tool
#              it calls (awk, dd, sha256sum, cp...) then run with that busybox, not the PC's
#   SRC_SD_R1  a ByOS folder with the HiBy R1 payload, payload-r1/ ("make_payload.py --model r1";
#              default: SRC_SD if it has payload-r1/). Without one the R1 cases (18-21) are skipped.
#   STOCKRES_R1  usr/resource of YOUR unpacked official R1 V2.0 firmware
#              (default ~/hiby/r1v20/extracted/rootfs/usr/resource)
#   EXPECT_R1  "make_payload.py --model r1 --expect" folder of that payload (default out/sd_expect_r1)
#   HISIM_DIR  work folder (default /tmp/hisim; the vendor files go to HISIM_DIR_vendor[_r1])
#   SIM_PART   only these parts (default all of them): A cases 1-8, B 9-16b, C 17-21, D 22-26 (R1),
#              E 27-38 (the card goes away, the power goes off, no room), F 39 (the memory fills up: in a
#              namespace of its own, unshare -Urm). Each with its own HISIM_DIR they can run at the same
#              time: tools/simtest_all.sh does that.
#   SIM_INST   another installer to test (an old one, to see what the tests catch)
#   SIM_OLD_INST  the installer of 1.2.7, for cases 36-38 (default: from git, commit 4048a22)
#   SIM_SLICE  "I/N": the cases of E and F that try every moment of an installation do only one of every N
# The simulated player is an R3 II (2025) (usr/share/web/hostname "R3II_2025") except in the R1
# cases, where it says "R1" and has the R1's own theme folders (theme1, theme2; no theme3).
# The official files that ByOS edits are rebuilt from STOCKRES with tools/vendor_edits.py
# into /tmp/hisim_vendor (never inside the repository).
[ "$SIM_PART" != F ] || [ -n "$SIM_NS" ] || ! unshare -Urm true 2>/dev/null || SIM_NS=1 exec unshare -Urm bash "$0" "$@"
R=$(cd "$(dirname "$0")/.." && pwd)
INST=${SIM_INST:-$R/overlay/usr/bin/hibyos_install.sh}
SRC_SD=${SRC_SD:-$R/out/sd/ByOS}
STOCKRES=${STOCKRES:-$HOME/hiby/rootfs/usr/resource}
STOCKROOT=$(cd "$STOCKRES/../.." && pwd)
EXPECT=${EXPECT:-$R/out/sd_expect}
T=${HISIM_DIR:-${HISIM_T:-/tmp/hisim}}   # HISIM_DIR (or HISIM_T): another work folder, so that two runs at once never share one
VEND=${T}_vendor
SH=dash
[ -z "$SIM_BB" ] || SH="$SIM_BB sh"
fails=0
ok()  { echo "  ok   $*"; }
bad() { echo "  FALLO $*"; fails=$((fails + 1)); }
chk() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }
part() { [ -z "$SIM_PART" ] || case " $SIM_PART " in *" $1 "*) ;; *) return 1 ;; esac; }

[ -f $SRC_SD/payload/VERSION ] || { echo "falta $SRC_SD (python tools/make_payload.py)"; exit 1; }
# the official files with the ByOS edits, as the patcher leaves them in the firmware
rm -rf $VEND
python3 $R/tools/vendor_edits.py export --stock $STOCKROOT --out $VEND > $VEND.log 2>&1 || { cat $VEND.log; echo "vendor_edits.py export failed (is STOCKRES the official v1.3 firmware?)"; exit 1; }
for f in $INST $R/overlay/etc/init.d/S95hibymod $VEND/usr/bin/hiby_player.sh $VEND/etc/init.d/S11jpeg_display_shell; do
    dash -n $f && bash -n $f || { echo "SINTAXIS MAL: $f"; exit 1; }
done
# the R1's own edited files (its hiby_player.sh has its own entry: the mirror fallback in theme2)
STOCKRES_R1=${STOCKRES_R1:-$HOME/hiby/r1v20/extracted/rootfs/usr/resource}
VEND_R1=${T}_vendor_r1
rm -rf $VEND_R1
if [ -d $STOCKRES_R1 ] && python3 $R/tools/vendor_edits.py export --model r1 --stock $(cd "$STOCKRES_R1/../.." && pwd) --out $VEND_R1 > $VEND_R1.log 2>&1; then
    for f in $VEND_R1/usr/bin/hiby_player.sh $VEND_R1/etc/init.d/S11jpeg_display_shell; do
        dash -n $f && bash -n $f || { echo "SINTAXIS MAL: $f"; exit 1; }
    done
fi
echo "sintaxis ok (dash -n, bash -n)"

reset_dev()
{
    rm -rf $T; mkdir -p $T/bin $T/data/hibymod $T/sd $T/tmp $T/res $T/rootbin
    # recursos "del rootfs": fabrica + nuestros ficheros del overlay + los ficheros oficiales
    # editados por el parcheador (como en el .upt). "reset_dev stock": without those edits.
    # SIM_MODEL=r1: the R1's own theme folders, untouched (its firmware gets no R3 II artwork
    # and no layout edits: tools/build.py OVERLAY_SKIP, vendor_edits.json "models")
    if [ "$SIM_MODEL" = r1 ]; then
        for s in layout/theme1 layout/theme2 litegui/theme1 litegui/theme2; do
            mkdir -p $T/res/$s; cp -a $STOCKRES_R1/$s/. $T/res/$s/
        done
        echo R1 > $T/webhost
    else
    for s in layout/theme2 layout/theme3 litegui/theme2 litegui/theme3; do
        mkdir -p $T/res/$s; cp -a $STOCKRES/$s/. $T/res/$s/
        [ -d $R/overlay/usr/resource/$s ] && cp -a $R/overlay/usr/resource/$s/. $T/res/$s/
        [ "$1" != stock ] && [ -d $VEND/usr/resource/$s ] && cp -a $VEND/usr/resource/$s/. $T/res/$s/
    done
        echo R3II_2025 > $T/webhost
    fi
    # /usr/bin of the firmware: the installer itself (what hiby_player.sh and S95hibymod call)
    cp ${2:-$INST} $T/rootbin/hibyos_install.sh
    # vista "de solo lectura" de / (montaje bind sin los montajes de encima)
    mkdir -p $T/proot$T; cp -a $T/res $T/proot$T/res
    : > $T/mounts
    cat > $T/bin/mount <<X
#!/bin/sh
# mount -o bind ORIGEN DESTINO -> enlace simbolico
[ "\$1" = "-o" ] && [ "\$2" = bind ] || exit 1
rmdir "\$4" 2>/dev/null; ln -sfn "\$3" "\$4"; echo "\$*" >> $T/mount.log
X
    printf '#!/bin/sh\nrm -f "$1"; mkdir -p "$1"\n' > $T/bin/umount
    printf '#!/bin/sh\nexit 0\n' > $T/bin/sync
    # restart_player (no 8 MiB block after an install, as on a PC): never the PC's own reboot
    printf '#!/bin/sh\necho "reboot $*" >> %s/reboot.log\nexit 0\n' $T > $T/bin/reboot
    # with SIM_BB every tool the installer calls is the player's busybox
    if [ -n "$SIM_BB" ]; then
        for a in awk cat chmod cmp cp cut date dd df dirname du find grep head md5sum mkdir mv rm sed sha256sum sleep tail touch tr wc; do
            printf '#!/bin/sh\nexec %s %s "$@"\n' "$SIM_BB" $a > $T/bin/$a
        done
    fi
    chmod +x $T/bin/*
}
sd_in()  { echo "/dev/mmcblk0 $T/sd exfat rw 0 0" >> $T/mounts; }
# a restart of the player: its bind mounts are gone (the fake mount leaves links), a new mount.log
restart_dev() { rm -rf $T/res; cp -a $T/proot$T/res $T/res; : > $T/mount.log; }
sd_out() { sed -i "\# $T/sd #d" $T/mounts; }
put_payload() { rm -rf $T/sd/ByOS; cp -a ${1:-$SRC_SD} $T/sd/ByOS; }
remanifest() { (cd $1 && find . -type f ! -name MANIFEST.md5 | sed 's#^\./##' | sort | xargs md5sum > MANIFEST.md5); }

PCPATH=$PATH
export HIBYOS_HM=$T/data/hibymod HIBYOS_DATA=$T/data HIBYOS_SD=$T/sd \
    HIBYOS_SD_RE=" $T/sd " HIBYOS_RES=$T/res HIBYOS_MOUNTS=$T/mounts HIBYOS_ROOTFS=$T/proot \
    HIBYOS_TMP=$T/tmp HIBYOS_WAIT=2 HIBYOS_ROOTBIN=$T/rootbin \
    HIBYOS_WEBHOST=$T/webhost HIBYOS_USERINI=$T/data/user.ini HIBYOS_PROGF=$T/progress
# the firmware's copy of the installer (it hands over to a newer valid one in sys/, docs/OTA.md);
# the test doubles (mount, umount, sync) and SIM_BB tools are only in the installer's PATH
run() { PATH=$T/bin:$PCPATH $SH $T/rootbin/hibyos_install.sh "$@"; }
H=$T/data/hibymod
PL=$SRC_SD/payload
V=$(cat $PL/VERSION)
LIMIT=1000; [ -z "$SIM_BB" ] || LIMIT=8000      # "no work" limit in ms (an emulated busybox is slow)
md() { md5sum < "$1" | cut -d' ' -f1; }
sha() { sha256sum < "$1" | cut -d' ' -f1; }
snap() { (cd $T/data && find . -type f -newer $T/stamp | sort); }
# same PAYLOAD_PATH INSTALLED_FILE: the installed file is the one that payload path stands
# for: shipped in full, or (payload/derive/) the file whose SHA-256 derive/INDEX states and,
# if make_payload.py --expect was used, byte for byte the builder's full file
want_sha() { awk -v d="$1" '($1 == "req" || $1 == "opt") && $2 == d { print $3; exit }' $PL/derive/INDEX 2>/dev/null; }
derived() { awk '$1 == "req" || $1 == "opt" { print $2 }' $PL/derive/INDEX 2>/dev/null | sort -u; }
same()
{
    if [ -f "$PL/$1" ]; then cmp -s "$PL/$1" "$2"; return; fi
    w=$(want_sha "$1")
    [ -n "$w" ] && [ -f "$2" ] && [ "$(sha "$2")" = "$w" ] || return 1
    [ ! -f "$EXPECT/$1" ] || cmp -s "$EXPECT/$1" "$2"
}
if [ -f $PL/derive/INDEX ]; then
    echo "payload with derive/: $(derived | wc -l) files are rebuilt on the player$([ -d "$EXPECT" ] && echo " (compared with $EXPECT)")"
fi

if part A; then
echo; echo "=== 1. instalacion desde cero (SD montada antes del reproductor)"
reset_dev; sd_in; put_payload
run boot; rc=$?
chk "sale con 0" "[ $rc = 0 ]"
chk "payload_version = $V" "[ \"\$(cat $H/payload_version)\" = $V ]"
chk "hibyshell ejecutable e identico" "[ -x $H/shell/hibyshell ] && cmp -s $PL/bin/hibyshell $H/shell/hibyshell"
chk "hibywall/hibymix/hibytag ejecutables" "[ -x $H/shell/hibywall ] && [ -x $H/shell/hibymix ] && [ -x $H/shell/hibytag ]"
chk "libreria en preload/ y preload_ok creado" "cmp -s $PL/bin/hibymod_disp.so $H/preload/hibymod_disp.so && [ -f $H/preload_ok ]"
chk "capas e iconos del shell" "[ -f $H/shell/home_btn.ov ] && [ -f $H/shell/icons/music_56.ov ] && [ -f $H/shell/wall.raw ]"
n_st=$(find $STOCKRES/layout/theme3 $STOCKRES/litegui/theme3 -type f | wc -l)
n_th=$(find $H/theme/layout/theme3 $H/theme/litegui/theme3 -type f ! -name .hibyos_complete | wc -l)
chk "tema completo ($n_th ficheros >= $n_st de fabrica)" "[ $n_th -ge $n_st ]"
chk "nuestros ficheros encima (volume.dlg, topbar.view, launcher)" "same theme/layout/theme3/dialog/volume.dlg $H/theme/layout/theme3/dialog/volume.dlg && same theme/layout/theme3/topbar/topbar.view $H/theme/layout/theme3/topbar/topbar.view && cmp -s $PL/theme/litegui/theme3/launcher/music.png $H/theme/litegui/theme3/launcher/music.png"
chk "about screens (hiby_about_dev.view)" "same theme/layout/theme3/hiby_about_dev.view $H/theme/layout/theme3/hiby_about_dev.view && same theme/litegui/theme3/hiby_about_dev.view $H/theme/litegui/theme3/hiby_about_dev.view"
chk "resto de fabrica intacto (hiby_main_category.view)" "cmp -s $STOCKRES/layout/theme3/hiby_main_category.view $H/theme/layout/theme3/hiby_main_category.view"
chk "sin theme2 en /usr/data (no se tapa el de fabrica)" "[ ! -d $H/theme/layout/theme2 ] && [ ! -d $H/theme/litegui/theme2 ]"
chk "espejo NO activo aun (falta mirror.png)" "[ ! -f $H/mirror_on ] && same theme/layout/theme3/launcher/hiby_launcher_apps.view $H/theme/layout/theme3/launcher/hiby_launcher_apps.view"
chk "mirror_bak + launcher_view.bak + payload_mirror" "[ -f $H/mirror_bak/music.png ] && same theme/layout/theme3/launcher/hiby_launcher_apps.view $H/launcher_view.bak && same mirror/layout/theme3/launcher/hiby_launcher_apps.view $H/payload_mirror/layout/theme3/launcher/hiby_launcher_apps.view"
chk "payload_subs = layout/theme3 litegui/theme3" "[ \"\$(cat $H/payload_subs)\" = 'layout/theme3 litegui/theme3 ' ]"
chk "no work files left in the temporary folder" "[ ! -e $T/tmp/derive ]"
chk "9 fondos en /Pictures de la SD" "[ \$(ls $T/sd/Pictures | wc -l) = 9 ]"
chk "install.log en la SD" "grep -q 'instalado' $T/sd/ByOS/install.log"
chk "nada de estado de usuario creado (launcher.conf)" "[ ! -f $H/shell/launcher.conf ]"
grep instalado $T/sd/ByOS/install.log | tail -1 | sed 's/^/       /'
touch $T/stamp; sleep 1
run verify; rc=$?
chk "verify on the clean install: 0, and it writes nothing in /usr/data" "[ $rc = 0 ] && [ -z \"\$(snap)\" ] && grep -q 'verify: .*coinciden con la SD' $T/sd/ByOS/install.log"

echo; echo "=== 2. misma version: no hace nada"
touch $T/stamp; sleep 1
t0=$(date +%s%N); run boot; t1=$(date +%s%N)
chk "boot sin escrituras en /usr/data" "[ -z \"\$(snap)\" ]"
echo "       boot: $(( (t1 - t0) / 1000000 )) ms en el PC"
run late; rc=$?
chk "late sale con 1 (no reinicia)" "[ $rc = 1 ] && [ -z \"\$(snap)\" ]"

echo; echo "=== 3. sin SD (instalado): ni espera ni escribe"
sd_out
t0=$(date +%s%N); run boot; t1=$(date +%s%N)
chk "boot inmediato (<1 s) y sin escrituras" "[ $(( (t1 - t0) / 1000000 )) -lt $LIMIT ] && [ -z \"\$(snap)\" ]"
run late; chk "late sale con 1" "[ $? = 1 ]"

echo; echo "=== 4. el shell genera mirror.png -> el siguiente arranque activa el espejo"
printf 'PNG' > $H/theme/litegui/theme3/launcher/mirror.png
run boot
chk "mirror_on y vista espejo" "[ -f $H/mirror_on ] && same mirror/layout/theme3/launcher/hiby_launcher_apps.view $H/theme/layout/theme3/launcher/hiby_launcher_apps.view"
chk "iconos transparentes en el tema" "cmp -s $PL/mirror/litegui/theme3/launcher/music.png $H/theme/litegui/theme3/launcher/music.png"
touch $T/stamp; sleep 1; run boot
chk "siguiente arranque: sin escrituras" "[ -z \"\$(snap)\" ]"
sd_in   # (out since case 3)
run verify; chk "verify with the mirror home active: 0" "[ \$? = 0 ]"

echo; echo "=== 4b. verify finds a wrong installed file; install puts it right"
cp $H/shell/home_btn.ov $T/keep.ov; printf 'x' >> $H/shell/home_btn.ov
run verify; rc=$?
chk "a changed payload file: verify 1 and names it" "[ $rc = 1 ] && tail -n 1 $T/sd/ByOS/install.log | grep -q 'shell/home_btn.ov'"
cp $T/keep.ov $H/shell/home_btn.ov
# the shell edits volume.dlg on purpose (Settings > Sound > Volume Indicator: "visible":"hide" lines)
VD=$H/theme/layout/theme3/dialog/volume.dlg; cp $VD $T/keep.dlg
sed -i 's/^\([[:space:]]*\)"imageview":true/\1"visible":"hide",\n\1"imageview":true/; s/^\([[:space:]]*\)"progress_bar":true/\1"visible":"hide",\n\1"progress_bar":true/' $VD
run verify; rc=$?
chk "volume.dlg with the shell's hide lines (ByOS indicator): verify 0" "[ $rc = 0 ] && ! cmp -s $T/keep.dlg $VD"
sed -i '/"visible":"hide",/d' $VD
run verify; chk "volume.dlg without any hide line (HiBy indicator): verify 0" "[ \$? = 0 ]"
printf '\n{"broken":1}\n' >> $VD
run verify; rc=$?
chk "volume.dlg really changed: verify 1 and names it" "[ $rc = 1 ] && tail -n 1 $T/sd/ByOS/install.log | grep -q 'dialog/volume.dlg'"
cp $T/keep.dlg $VD
# what two installers racing left on the player (VM 18-12): the About layout as the status bar
cp $H/theme/layout/theme3/topbar/topbar.view $T/keep.view
cp $H/theme/layout/theme3/hiby_about_dev.view $H/theme/layout/theme3/topbar/topbar.view
touch $T/stamp; sleep 1
run verify; rc=$?
chk "a derived file replaced by another layout (topbar.view <- About): verify 1 and names it" "[ $rc = 1 ] && tail -n 1 $T/sd/ByOS/install.log | grep -q 'theme/layout/theme3/topbar/topbar.view'"
chk "verify changed nothing" "[ -z \"\$(snap)\" ] && cmp -s $H/theme/layout/theme3/hiby_about_dev.view $H/theme/layout/theme3/topbar/topbar.view"
tail -n 1 $T/sd/ByOS/install.log | sed 's/^/       /'
run install >/dev/null; rc=$?
chk "install repairs it: right topbar.view, verify 0" "[ $rc = 0 ] && same theme/layout/theme3/topbar/topbar.view $H/theme/layout/theme3/topbar/topbar.view && run verify"
sd_out; run verify; chk "verify without the card: 2" "[ \$? = 2 ]"

echo; echo "=== 4c. two installers started in the same moment: one installs, the other leaves"
sd_in; n0=$(wc -l < $T/sd/ByOS/install.log)
run install >/dev/null 2>&1 & p1=$!
run install >/dev/null 2>&1 & p2=$!
wait $p1; wait $p2
tail -n +$((n0 + 1)) $T/sd/ByOS/install.log > $T/race.log
chk "exactly one 'instalando' and one 'otra instalacion en curso'" "[ \$(grep -c instalando $T/race.log) = 1 ] && [ \$(grep -c 'otra instalacion en curso' $T/race.log) = 1 ]"
chk "and the result verifies" "run verify"
grep -E 'instalando|otra instalacion' $T/race.log | sed 's/^/       /'
sd_out

echo; echo "=== 5. actualizacion (S95 'late', tema montado) conservando el estado del usuario"
# estado del usuario
printf 'wall /usr/data/mnt/sd_0/Pictures/Brasa.png\n' > $H/shell/launcher.conf
printf 'x' > $H/shell/wall_custom.raw; printf 'boot\n1 2 3 4 5 26\n' > $H/shell/mirror.sig
mkdir -p $H/shell/cache $H/apps/org.x $H/appdata/org.x $H/archivos $H/fondos
printf 'a' > $H/shell/cache/music.raw; printf 'app' > $H/apps/org.x/app.json
echo 'cpu 1' > $H/power.conf; echo 'eq 1' > $H/audio.conf; printf 'f' > $H/fondos/mio.png
printf 'MIO' > "$T/sd/Pictures/Aurora.png"; mtx=$(md $H/theme/litegui/theme3/launcher/mirror.png)
# version nueva: cambia una capa, quita una capa y un fichero del tema, anade otro
P2=$T/p2; rm -rf $P2; cp -a $SRC_SD $P2
echo 9.9.9 > $P2/payload/VERSION
printf 'NUEVO' > $P2/payload/shell/home_bar.ov
rm $P2/payload/shell/cc_wave.ov $P2/payload/theme/litegui/theme3/topbar/adb.png $P2/payload/theme/litegui/theme3/launcher/dock.png
printf 'X' > $H/theme/litegui/theme3/topbar/adb.png   # instalado != rootfs
printf 'X' > $P2/payload/theme/litegui/theme3/launcher/extra.png
remanifest $P2/payload
sd_in; put_payload $P2
# tema montado sobre /usr/resource (como tras hiby_player.sh): leer /usr/resource daria el tema
for s in layout/theme3 litegui/theme3; do echo "ubi1 $T/res/$s ubifs rw 0 0" >> $T/mounts; rm -rf $T/res/$s; ln -s $H/theme/$s $T/res/$s; done
run late; rc=$?
chk "late sale con 0 (S95 reinicia)" "[ $rc = 0 ] && [ \"\$(cat $H/payload_version)\" = 9.9.9 ]"
chk "capa cambiada" "[ \"\$(cat $H/shell/home_bar.ov)\" = NUEVO ]"
chk "capa quitada se borra" "[ ! -f $H/shell/cc_wave.ov ]"
chk "fichero del tema quitado vuelve al del rootfs (topbar/adb.png)" "cmp -s $T/proot$T/res/litegui/theme3/topbar/adb.png $H/theme/litegui/theme3/topbar/adb.png"
chk "fichero del tema quitado que no es de fabrica se borra (dock.png)" "[ ! -f $H/theme/litegui/theme3/launcher/dock.png ]"
chk "fichero nuevo del tema" "[ -f $H/theme/litegui/theme3/launcher/extra.png ]"
chk "se leyo la copia de fabrica limpia (montaje bind de /)" "grep -q 'bind $T/proot' $T/mount.log && [ -d $T/tmp/rootfs_ro ] && [ ! -L $T/tmp/rootfs_ro ]"
chk "launcher.conf, wall_custom.raw, mirror.sig intactos" "grep -q Brasa $H/shell/launcher.conf && [ \"\$(cat $H/shell/wall_custom.raw)\" = x ] && grep -q '1 2 3' $H/shell/mirror.sig"
chk "power.conf, audio.conf, apps/, appdata/, archivos/, fondos/ intactos" "[ \"\$(cat $H/power.conf)\" = 'cpu 1' ] && [ \"\$(cat $H/audio.conf)\" = 'eq 1' ] && [ -f $H/apps/org.x/app.json ] && [ -d $H/appdata/org.x ] && [ -d $H/archivos ] && [ -f $H/fondos/mio.png ]"
chk "mirror.png del usuario intacto y espejo re-aplicado" "[ \"\$(md $H/theme/litegui/theme3/launcher/mirror.png)\" = $mtx ] && [ -f $H/mirror_on ] && cmp -s $PL/mirror/litegui/theme3/launcher/music.png $H/theme/litegui/theme3/launcher/music.png"
chk "capturas de apps (cache) borradas (se regeneran)" "[ ! -d $H/shell/cache ]"
chk "fondo de la SD del usuario no se pisa" "[ \"\$(cat $T/sd/Pictures/Aurora.png)\" = MIO ]"
chk "preload_ok se mantiene" "[ -f $H/preload_ok ]"
run late; chk "otra vez late: nada (1)" "[ $? = 1 ]"
# S95hibymod follows a 0 with "reboot", which switches the R3 II off: called from it, "late" restarts the
# player itself (left out in the simulation, but logged); from anywhere else (the shell) it does not
sed -i 's/^9.9.9$/9.9.10/' $P2/payload/VERSION; remanifest $P2/payload; put_payload $P2
run late; chk "late from anywhere else: installs, no restart of its own" "[ \"\$(cat $H/payload_version)\" = 9.9.10 ] && ! grep -q 'reinicio omitido' $T/sd/ByOS/install.log"
sed -i 's/^9.9.10$/9.9.9/' $P2/payload/VERSION; remanifest $P2/payload; put_payload $P2
printf 'PATH="%s"; %s %s late; exit $?\n' "$T/bin:$PCPATH" "$SH" $T/rootbin/hibyos_install.sh > $T/S95hibymod
bash $T/S95hibymod; rc=$?
chk "late from S95hibymod: installs and restarts the player" "[ $rc = 0 ] && [ \"\$(cat $H/payload_version)\" = 9.9.9 ] && grep -q 'reinicio omitido' $T/sd/ByOS/install.log"

echo; echo "=== 6. payload danado: no toca nada y no reintenta en bucle"
P3=$T/p3; rm -rf $P3; cp -a $P2 $P3; echo 9.9.10 > $P3/payload/VERSION; remanifest $P3/payload
printf 'corrupto' >> $P3/payload/bin/hibyshell
put_payload $P3; touch $T/stamp; sleep 1
run late; rc=$?
chk "late sale con 1, sigue 9.9.9" "[ $rc = 1 ] && [ \"\$(cat $H/payload_version)\" = 9.9.9 ]"
chk "solo escribe install_failed" "[ \"\$(snap)\" = './hibymod/install_failed' ]"
run late; run late; n=$(grep -c instalando $T/sd/ByOS/install.log); run late; rc=$?
chk "three times at most: the fourth does not even start" "[ $rc = 1 ] && [ \"\$(sed -n 3p $H/install_failed)\" = 'tries 3' ] && [ \$(grep -c instalando $T/sd/ByOS/install.log) = $n ] && grep -q 'no se reintenta' $T/sd/ByOS/install.log"
cp -a $P2/payload/bin/hibyshell $T/sd/ByOS/payload/bin/hibyshell; run late; rc=$?
chk "the same version copied again, whole this time: installed, and the failure forgotten" "[ $rc = 0 ] && [ \"\$(cat $H/payload_version)\" = 9.9.10 ] && [ ! -f $H/install_failed ]"
grep -E 'ERROR|no se reintenta' $T/sd/ByOS/install.log | tail -2 | sed 's/^/       /'

echo; echo "=== 7. aparato sin SD en el primer arranque -> espera $HIBYOS_WAIT s una vez; S95 instala al montarse"
reset_dev
t0=$(date +%s); run boot; t1=$(date +%s)
chk "espero ~${HIBYOS_WAIT} s y marco install_nowait" "[ $((t1 - t0)) -ge $HIBYOS_WAIT ] && [ -f $H/install_nowait ] && [ ! -f $H/payload_version ]"
t0=$(date +%s%N); run boot; t1=$(date +%s%N)
chk "siguiente arranque sin SD: no espera" "[ $(( (t1 - t0) / 1000000 )) -lt $LIMIT ]"
sd_in; put_payload
run late; rc=$?
chk "SD montada: late instala (0) y quita install_nowait" "[ $rc = 0 ] && [ \"\$(cat $H/payload_version)\" = $V ] && [ ! -f $H/install_nowait ] && [ -f $H/preload_ok ]"

echo; echo "=== 8. SD sin payload en el primer arranque; SIN_LAUNCHER respetado"
reset_dev; sd_in; touch $T/data/.hibymod_nopreload
run boot
chk "sin payload: install_nowait, nada instalado" "[ -f $H/install_nowait ] && [ ! -f $H/payload_version ]"
put_payload; run late
chk "instala pero sin preload_ok (.hibymod_nopreload)" "[ -f $H/payload_version ] && [ ! -f $H/preload_ok ]"

fi   # part A
if part B; then
echo; echo "=== 9. migracion del aparato de desarrollo (sin payload_version, theme2 a medias, espejo a mano)"
reset_dev; sd_in; put_payload
mkdir -p $H/theme/layout $H/theme/litegui $H/shell $H/preload
cp -a $T/res/layout/theme3 $H/theme/layout/; cp -a $T/res/litegui/theme3 $H/theme/litegui/
mkdir -p $H/theme/layout/theme2/topbar $H/theme/litegui/theme2/topbar
cp $VEND/usr/resource/layout/theme2/topbar/topbar.view $H/theme/layout/theme2/topbar/
cp $PL/mirror/litegui/theme3/launcher/*.png $H/theme/litegui/theme3/launcher/
printf 'PNG' > $H/theme/litegui/theme3/launcher/mirror.png; touch $H/preload_ok
printf 'icon 56\n' > $H/shell/launcher.conf; printf 'viejo' > $H/shell/hibyshell
run boot
chk "instalado, theme2 a medias quitado" "[ \"\$(cat $H/payload_version)\" = $V ] && [ ! -d $H/theme/layout/theme2 ] && [ ! -d $H/theme/litegui/theme2 ]"
chk "binario nuevo, launcher.conf conservado, el tema hecho a mano se vuelve a copiar de fabrica" "cmp -s $PL/bin/hibyshell $H/shell/hibyshell && grep -q 'icon 56' $H/shell/launcher.conf && [ -f $H/theme/litegui/theme3/.hibyos_complete ] && [ ! -f $H/mirror_on ]"
printf 'PNG' > $H/theme/litegui/theme3/launcher/mirror.png; restart_dev; run boot
chk "espejo activo en cuanto el shell lo dibuja" "[ -f $H/mirror_on ]"

# ---------------------------------------------------------------- payload/derive/
# The files that are HiBy's layouts with our changes are not in the payload: the installer
# rebuilds them from the firmware's own copy (docs/INSTALLER.md, "Derived files").
all_derived_ok() { for p in $(derived); do same $p $H/$(echo $p | sed 's#^mirror/#payload_mirror/#') || { echo "       differs: $p"; return 1; }; done; }
# a text file of the firmware that is not any known version
alter() { for d in $T/res $T/proot$T/res; do printf '\n<!-- changed -->\n' >> $d/$1; done; }
if [ -f $PL/derive/INDEX ]; then

echo; echo "=== 10. firmware with the untouched official layouts (CRLF files): same result"
reset_dev stock; sd_in; put_payload
run boot
chk "installed" "[ \"\$(cat $H/payload_version 2>/dev/null)\" = $V ]"
chk "every derived file is the expected one" "all_derived_ok"

echo; echo "=== 11. an optional layout of the firmware is not a known version: skipped, the rest installs"
reset_dev; alter layout/theme3/topbar/topbar.view; sd_in; put_payload
run boot
chk "installed" "[ \"\$(cat $H/payload_version 2>/dev/null)\" = $V ]"
chk "topbar.view: the firmware's own file stays" "cmp -s $T/proot$T/res/layout/theme3/topbar/topbar.view $H/theme/layout/theme3/topbar/topbar.view"
chk "it is logged and not listed as ours" "grep -q 'derive: theme/layout/theme3/topbar/topbar.view skipped' $T/sd/ByOS/install.log && ! grep -qx theme/layout/theme3/topbar/topbar.view $H/payload_files"
chk "the other derived files are right" "same theme/layout/theme3/launcher/hiby_launcher_apps.view $H/theme/layout/theme3/launcher/hiby_launcher_apps.view && same theme/layout/theme3/dialog/volume.dlg $H/theme/layout/theme3/dialog/volume.dlg && same theme/layout/theme3/hiby_about_dev.view $H/theme/layout/theme3/hiby_about_dev.view"
grep 'derive:' $T/sd/ByOS/install.log | tail -1 | sed 's/^/       /'
run verify; chk "verify: 0 (the skipped optional layout is the firmware's own, not checked)" "[ \$? = 0 ]"

echo; echo "=== 12. the home screen layout of the firmware is not a known version: refused, nothing changed"
reset_dev; alter layout/theme3/launcher/hiby_launcher_apps.view; sd_in; put_payload
touch $T/stamp; sleep 1
run boot; rc=$?
chk "boot goes on (0) and nothing is installed" "[ $rc = 0 ] && [ ! -f $H/payload_version ]"
chk "the only file written is install_failed" "[ \"\$(snap)\" = './hibymod/install_failed' ]"
chk "the reason is in the log" "grep -q 'ERROR: derive: theme/layout/theme3/launcher/hiby_launcher_apps.view cannot be built' $T/sd/ByOS/install.log"
run late; chk "not tried again with the same version (1)" "[ $? = 1 ]"
grep 'ERROR' $T/sd/ByOS/install.log | tail -3 | sed 's/^/       /'

echo; echo "=== 13. update where the firmware layout is unknown but the right file is already installed: kept"
reset_dev; sd_in; put_payload; run boot
alter layout/theme3/launcher/hiby_launcher_apps.view
P4=$T/p4; rm -rf $P4; cp -a $SRC_SD $P4; echo 9.9.11 > $P4/payload/VERSION; remanifest $P4/payload
put_payload $P4; run boot
chk "updated to 9.9.11" "[ \"\$(cat $H/payload_version 2>/dev/null)\" = 9.9.11 ]"
chk "every derived file is still the expected one" "all_derived_ok"

echo; echo "=== 14. an awk that cannot do it: the dd fallback gives the same files"
reset_dev stock; sd_in; put_payload
AWK=$(PATH=$T/bin:$PCPATH command -v awk)
[ "$AWK" = $T/bin/awk ] && { mv $T/bin/awk $T/bin/awk.real; AWK=$T/bin/awk.real; }
printf '#!/bin/sh\ncase "$*" in *getline*) exit 1 ;; esac\nexec %s "$@"\n' $AWK > $T/bin/awk; chmod +x $T/bin/awk
run boot
chk "installed" "[ \"\$(cat $H/payload_version 2>/dev/null)\" = $V ]"
chk "every derived file is the expected one" "all_derived_ok"

echo; echo "=== 15. payload in the old format (full files, no derive/) still installs"
reset_dev; sd_in; put_payload; run boot
P5=$T/p5; rm -rf $P5; cp -a $SRC_SD $P5; echo 9.9.12 > $P5/payload/VERSION
for p in $(derived); do
    mkdir -p $(dirname $P5/payload/$p); cp $H/$(echo $p | sed 's#^mirror/#payload_mirror/#') $P5/payload/$p
done
rm -rf $P5/payload/derive; remanifest $P5/payload
cp -a $P5 ${T}_p5; reset_dev; mv ${T}_p5 $P5; sd_in; put_payload $P5; run boot
chk "installed" "[ \"\$(cat $H/payload_version 2>/dev/null)\" = 9.9.12 ]"
chk "same files as with derive/" "all_derived_ok"

# the installer of the firmware builds made before derive/ existed (revision 1)
OLDINST=${T}_old_install.sh
if git -c safe.directory='*' -C $R show a7b945c:overlay/usr/bin/hibyos_install.sh > $OLDINST 2>/dev/null && grep -q '^# HIBYOS_SYS_REV=1$' $OLDINST; then
    echo; echo "=== 16. firmware with the revision 1 installer + this payload: installs on the second start"
    reset_dev "" $OLDINST; sd_in; put_payload
    run boot; rc=$?
    chk "first start: goes on (0), not installed yet, new installer stored in sys/" "[ $rc = 0 ] && [ ! -f $H/payload_version ] && cmp -s $INST $H/sys/hibyos_install.sh"
    run boot
    chk "second start: the installer in sys/ takes over and installs" "[ \"\$(cat $H/payload_version 2>/dev/null)\" = $V ] && [ -f $H/preload_ok ]"
    chk "every derived file is the expected one" "all_derived_ok"
else
    echo; echo "=== 16. (skipped: commit a7b945c with the revision 1 installer is not available)"
fi
rm -f $OLDINST

# the shell itself does not run on a PC: a stand-in says how it was called and leaves a picture
echo; echo "=== 16b. the shell just installed draws the home picture (mirror.png) during the installation"
DRW=${T}_draw; rm -f $DRW.hang $DRW.fail
cat > $DRW.sh <<X
#!/bin/sh
echo "\$*" >> $T/draw.log
[ ! -f $DRW.hang ] || exec sleep 61.25
[ ! -f $DRW.fail ] || exit 1
printf "PNG \$*" > $H/theme/litegui/theme3/launcher/mirror.png
X
chmod +x $DRW.sh; export HIBYOS_DRAW=$DRW.sh
MV=layout/theme3/launcher/hiby_launcher_apps.view
reset_dev; sd_in; put_payload; run boot; rc=$?
chk "clean install: drawn once, for this very start" "[ $rc = 0 ] && [ \"\$(cat $H/payload_version)\" = $V ] && [ \"\$(cat $T/draw.log)\" = --draw-home ]"
chk "the mirror home is on from this start (no restart needed)" "[ -f $H/mirror_on ] && same mirror/$MV $H/theme/$MV"
touch $T/stamp; sleep 1; run boot; run verify; rc=$?
chk "next start: not drawn again, nothing written; verify 0" "[ $rc = 0 ] && [ -z \"\$(snap)\" ] && [ \$(wc -l < $T/draw.log) = 1 ]"
P6=$T/p6; rm -rf $P6; cp -a $SRC_SD $P6; echo 9.9.13 > $P6/payload/VERSION; remanifest $P6/payload; put_payload $P6
run late; rc=$?
chk "update with the player running: drawn again, for the next start" "[ $rc = 0 ] && [ \"\$(tail -n 1 $T/draw.log)\" = '--draw-home next' ] && [ \"\$(cat $H/theme/litegui/theme3/launcher/mirror.png)\" = 'PNG --draw-home next' ] && [ -f $H/mirror_on ]"
touch $DRW.hang; reset_dev; sd_in; put_payload; HIBYOS_DRAW_MAX=2 run boot; rc=$?; rm -f $DRW.hang
chk "a shell that does not end is stopped and the installation goes on (picture later, as before)" "[ $rc = 0 ] && [ \"\$(cat $H/payload_version)\" = $V ] && [ ! -f $H/mirror_on ] && grep -q 'imagen del inicio: sin terminar' $T/sd/ByOS/install.log && ! pgrep -f 'sleep 61.25' >/dev/null"
touch $DRW.fail; reset_dev; sd_in; put_payload; run boot; rc=$?; rm -f $DRW.fail
chk "a shell that fails: installed, picture later" "[ $rc = 0 ] && [ \"\$(cat $H/payload_version)\" = $V ] && [ ! -f $H/mirror_on ] && grep -q 'imagen del inicio: no se pudo' $T/sd/ByOS/install.log"
P6=${T}_p6; rm -rf $P6; cp -a $SRC_SD $P6; echo 9.9.14 > $P6/payload/VERSION
sed -i 's/--draw-home/--no-such-option/g' $P6/payload/sys/hibyos_install.sh; remanifest $P6/payload
reset_dev; sd_in; put_payload $P6; run boot; rm -rf $P6
chk "a payload whose shell does not have the option: never run" "[ \"\$(cat $H/payload_version)\" = 9.9.14 ] && [ ! -f $T/draw.log ] && [ ! -f $H/mirror_on ]"
unset HIBYOS_DRAW; rm -f $DRW.sh

fi
fi   # part B

# ---------------------------------------------------------------- HiBy's settings (user.ini)
if part C; then
# a user.ini of hiby_player v1.3: 0xad0 bytes, header 0xff, version 0x0134fe6e, theme at 0x1c,
# region at 0x814 ("" = defaults: the first-run wizard not done)
mkini() # FILE THEME REGION [VERSION_HEX_LE]
{
    python3 - "$@" <<'PY'
import sys, struct
f, th, reg = sys.argv[1], int(sys.argv[2]), sys.argv[3].encode()
ver = bytes.fromhex(sys.argv[4]) if len(sys.argv) > 4 else bytes.fromhex("6efe3401")
b = bytearray(0xad0); b[0:4] = struct.pack("<I", 0xff); b[4:8] = ver
b[0x1c:0x20] = struct.pack("<I", th); b[0x814:0x814 + len(reg)] = reg; b[0x100:0x108] = b"USERDATA"
open(f, "wb").write(bytes(b))
PY
}
echo; echo "=== 17. user.ini: the last-known-good copy is put back before the player starts"
reset_dev; sd_in; put_payload; run boot
U=$T/data/user.ini; G=$H/state/user.ini.good; mkdir -p $H/state
mkini $G 2 US; cp $G $T/good.ini
: > $U; run boot
chk "emptied by a power cut: restored" "cmp -s $T/good.ini $U && [ -f $T/tmp/userini_checked ] && grep -q 'user.ini short -> copia buena restaurada' $T/sd/ByOS/install.log"
head -c 1000 $T/good.ini > $U; run boot
chk "truncated (1000 bytes): restored" "cmp -s $T/good.ini $U"
head -c 2768 /dev/zero > $U; run boot
chk "right size but no header (zeros): restored" "cmp -s $T/good.ini $U"
rm -f $U; run boot
chk "missing: restored" "cmp -s $T/good.ini $U"
mkini $U 1 "" 00000000; run boot
chk "the player's own defaults (version 0): restored" "cmp -s $T/good.ini $U"
mkini $U 1 ""; run boot
chk "defaults saved again (region empty, wizard pending): restored" "cmp -s $T/good.ini $U"
mkini $U 2 ES; cp $U $T/other.ini; touch $T/stamp; sleep 1; run boot
chk "a valid configured file is never touched (and nothing is written)" "cmp -s $T/other.ini $U && [ -z \"\$(snap)\" ]"
mkini $U 2 ES 01020304; cp $U $T/other.ini; run boot
chk "another firmware's format: left alone" "cmp -s $T/other.ini $U"
mkini $G 2 ""; : > $U; run boot
chk "a copy that is not configured is never used" "[ ! -s $U ]"
mkini $G 2 US 01020304; : > $U; run boot
chk "a copy of another format is never used" "[ ! -s $U ]"
rm -rf $H/state; rm -f $U; touch $T/stamp; sleep 1; run boot
chk "factory reset (state/ deleted with /data/*, no user.ini): nothing done" "[ ! -f $U ] && [ -z \"\$(snap)\" ]"
mkdir -p $H/state; mkini $G 2 US; mkini $U 2 US; printf 'lang=en' > $H/state/region.good
printf '%s' $T/zone > $H/state/localtime.good; : > $T/zone; rm -f $T/data/region $T/data/localtime
run boot
chk "region and time zone put back when missing" "[ \"\$(cat $T/data/region)\" = lang=en ] && [ \"\$(readlink $T/data/localtime)\" = $T/zone ]"
printf 'lang=es' > $T/data/region; run boot
chk "an existing region is never touched" "[ \"\$(cat $T/data/region)\" = lang=es ]"

echo; echo "=== 18. the theme: dark at every start unless the user picked the light one in HiBy"
mkini $U 1 US; run boot
chk "light theme, no choice recorded: dark (2)" "[ \"\$(od -An -tu1 -j 28 -N 1 $U | tr -d ' ')\" = 2 ]"
mkini $U 1 US; touch $H/state/theme_light; run boot
chk "light theme picked by the user (state/theme_light): kept (1)" "[ \"\$(od -An -tu1 -j 28 -N 1 $U | tr -d ' ')\" = 1 ] && [ -f $H/state/theme_light ]"
mkini $U 2 US; run boot
chk "back to dark in HiBy: the choice is forgotten" "[ ! -f $H/state/theme_light ]"

echo; echo "=== 19. HiBy's light theme ('stock mode'): bind mounts before the player"
TV=$T/res/layout/theme2/topbar/topbar.view
reset_dev; sd_in; : > $T/mount.log; put_payload; run boot
chk "installing start (ByOS not installed before): the status bar is mounted for this very start, home and dialogs not (no mirror yet)" "[ \$(grep -c 'theme2' $T/mount.log) = 1 ] && grep -q 'tmp/stock/topbar2.view $TV' $T/mount.log"
restart_dev; run boot
chk "status bar of theme2 rebuilt with a black background and mounted" "grep -q 'tmp/stock/topbar2.view $TV' $T/mount.log && grep -q '\"color\":\"0x000000\"' $T/tmp/stock/topbar2.view && ! grep -q '0xe4f5fe' $T/tmp/stock/topbar2.view"
chk "the rest of the status bar layout unchanged" "[ \$(diff $T/proot$TV $T/tmp/stock/topbar2.view | grep -c '^[<>]') = 2 ]"
chk "no mirror yet: home and dialogs of theme2 left alone" "! grep -q 'theme2/launcher\|theme2/dialog' $T/mount.log"
printf 'PNG' > $H/theme/litegui/theme3/launcher/mirror.png; restart_dev; run boot
chk "mirror home on: theme2 home and dialogs = ByOS's theme3 ones" "grep -q '$H/theme/layout/theme3/launcher $T/res/layout/theme2/launcher' $T/mount.log && grep -q '$H/theme/litegui/theme3/launcher $T/res/litegui/theme2/launcher' $T/mount.log && grep -q '$H/theme/layout/theme3/dialog $T/res/layout/theme2/dialog' $T/mount.log"
reset_dev; sd_in; put_payload; run boot; printf 'PNG' > $H/theme/litegui/theme3/launcher/mirror.png
touch $H/no_shell; restart_dev; run boot
chk "launcher off (no_shell): theme2 home stays HiBy's (the mirror would be empty)" "[ -f $H/mirror_on ] && ! grep -q 'theme2/launcher' $T/mount.log && grep -q 'topbar2.view' $T/mount.log"

echo; echo "=== 20. a restart the installer asks for does not count as a failed start"
echo 2 > $T/data/.hibymod_bootfail; rm -f $T/tmp/boot_ok
{ echo "TMPD=$T/tmp; FLAGS=$T/data; log() { :; }"; sed -n '/^boot_uncount()/,/^}/p' $INST; echo "boot_uncount; boot_uncount"; } > $T/bu.sh
PATH=$T/bin:$PCPATH $SH $T/bu.sh
chk "counter 2 -> 1, once (boot_ok keeps 2)" "[ \"\$(cat $T/data/.hibymod_bootfail)\" = 1 ] && [ \"\$(cat $T/tmp/boot_ok)\" = 2 ]"

# S95hibymod's turn comes while the installation holds the player back: no USB gadget, so ADB goes to Wi-Fi
echo; echo "=== 20b. ADB over USB is still over USB after an installation that holds the start"
export HIBYOS_FLAGS=$T/data HIBYOS_UDC=$T/udc HIBYOS_ADB=${T}_adb.sh HIBYOS_ADB_STEP=0.2
printf '#!/bin/sh\necho "$1" >> %s/adb.log; echo "$1" > %s/data/.hibymod_adbmode\n' $T $T > $HIBYOS_ADB; chmod +x $HIBYOS_ADB
AM=$T/data/.hibymod_adbmode; AK=$T/data/.hibymod_adbkeep
adb_dev() { reset_dev; sd_in; put_payload; echo $1 > $AM; touch $T/data/.hibymod_adbusb_ok; }
adb_dev usb; (sleep 0.3; echo wifi > $AM) & run boot; wait $!
chk "changed to Wi-Fi meanwhile, and no gadget yet: noted, nothing done too early" "[ -f $AK ] && [ \"\$(cat $AM)\" = wifi ] && [ ! -f $T/adb.log ]"
echo 13500000.otg_new > $T/udc; i=0; while [ $i -lt 40 ] && [ -f $AK ]; do sleep 0.1; i=$((i + 1)); done
chk "the player made its gadget: back over USB, once" "[ \"\$(cat $AM)\" = usb ] && [ \"\$(cat $T/adb.log)\" = usb ] && [ ! -f $AK ]"
adb_dev usb; echo wifi > $AM; : > $AK; run boot
chk "restarted before that: the choice is back at the next start" "[ \"\$(cat $AM)\" = usb ]"
adb_dev wifi; run boot
chk "ADB over Wi-Fi by choice: left alone" "[ \"\$(cat $AM)\" = wifi ] && [ ! -f $AK ] && [ ! -f $T/adb.log ]"
adb_dev usb; run boot > /dev/null; rm -f $AK; touch $T/stamp; sleep 1; run boot
chk "a start with nothing to install: nothing written" "[ ! -f $AK ] && [ -z \"\$(snap)\" ]"
echo; echo "=== 20c. a restart asked for in a first installation, when no guard is running yet"
mkdir -p $T/g/shell; printf '#!/bin/sh\necho "$*" > %s/g.log\n' $T > $T/g/shell/hibyguard; chmod +x $T/g/shell/hibyguard; rm -f $T/reboot.log
{ echo "HM=$T/g; TMPD=$T/tmp; log() { :; }; boot_uncount() { :; }; pidof() { return 1; }; sleep() { wait; exit 0; }"; sed -n '/^restart_player()/,/^}/p' $INST; echo "restart_player"; } > $T/rp.sh
(unset HIBYOS_HM; PATH=$T/bin:$PCPATH $SH $T/rp.sh)
chk "the guard just installed does it, not 'reboot' (which switches the R3 II off)" "[ \"\$(cat $T/g.log 2>/dev/null)\" = reboot ] && [ ! -f $T/reboot.log ]"
rm -f $HIBYOS_ADB; unset HIBYOS_FLAGS HIBYOS_UDC HIBYOS_ADB HIBYOS_ADB_STEP
echo; echo "=== 20d. the start animation follows an installation that holds the start (hibyboot)"
# a stand-in for the animation: what it reads from the progress file until the file is gone
anim() { printf '#!/bin/sh\nl=; while [ -f %s/progress ]; do v=$(cat %s/progress); [ "$v" = "$l" ] || echo "$v"; l=$v; done > %s/anim.log 2>/dev/null; echo end >> %s/anim.log\n' $T $T $T $T > $T/rootbin/hibyboot; chmod +x $T/rootbin/hibyboot; }
reset_dev; sd_in; put_payload; anim; run boot
i=0; while [ $i -lt 30 ] && ! grep -q end $T/anim.log 2>/dev/null; do sleep 0.1; i=$((i + 1)); done
chk "started when none was running; the percentage only goes up, by many steps, and the file is gone at the end ($(grep -c '[0-9]' $T/anim.log) steps)" \
    "[ ! -f $T/progress ] && [ \"\$(tail -n 1 $T/anim.log)\" = end ] && grep '[0-9]' $T/anim.log | sort -n -c 2>/dev/null && [ \$(grep -c '[0-9]' $T/anim.log) -ge 8 ] && [ \$(grep '[0-9]' $T/anim.log | tail -n 1) -ge 90 ]"
rm -f $T/anim.log; run boot
chk "nothing to install: no animation, no progress file" "[ ! -f $T/anim.log ] && [ ! -f $T/progress ]"
rm -rf $H/payload_version; run late > /dev/null
chk "an installation with the player on the screen: none either" "[ \"\$(cat $H/payload_version)\" = $V ] && [ ! -f $T/anim.log ] && [ ! -f $T/progress ]"
reset_dev; sd_in; put_payload; echo x >> $T/sd/ByOS/payload/shell/home_btn.ov; run boot > /dev/null
chk "refused (damaged payload): the progress file goes too" "[ ! -f $H/payload_version ] && [ ! -f $T/progress ]"

# ---------------------------------------------------------------- players (HiBy R1)
# The R1 reads its own folder ByOS/payload-r1 and refuses a payload of another player; an R3 II
# never takes an R1 payload. dark_theme: 2 on the R3 II, 1 on the R1 (theme2 is its dark theme).
echo; echo "=== 21. R3 II: dark_theme sets 2, theme colour off"
reset_dev; sd_in; put_payload
head -c 1024 /dev/zero > $T/data/user.ini; printf '\001' | dd of=$T/data/user.ini bs=1 seek=992 conv=notrunc 2>/dev/null
run boot
chk "user.ini 0x1c = 2, 0x3e0 = 0" "[ \"\$(od -An -tu1 -j28 -N1 $T/data/user.ini | tr -d ' ')\" = 2 ] && [ \"\$(od -An -tu1 -j992 -N1 $T/data/user.ini | tr -d ' ')\" = 0 ]"

fi   # part C

SRC_SD_R1=${SRC_SD_R1:-$SRC_SD}
STOCKRES_R1=${STOCKRES_R1:-$HOME/hiby/r1v20/extracted/rootfs/usr/resource}
PR1=$SRC_SD_R1/payload-r1
EXPECT_R1=${EXPECT_R1:-$R/out/sd_expect_r1}
if ! part D; then :
elif [ -f $PR1/VERSION ] && [ -d $STOCKRES_R1/layout/theme2 ]; then
V1=$(cat $PR1/VERSION)
# same, for a file of the R1 payload (its derive/INDEX and EXPECT_R1)
same1() { _pl=$PL; _ex=$EXPECT; PL=$PR1; EXPECT=$EXPECT_R1; same "$@"; _r=$?; PL=$_pl; EXPECT=$_ex; return $_r; }
put_both() { rm -rf $T/sd/ByOS; mkdir -p $T/sd/ByOS; cp -a $PL $T/sd/ByOS/payload; cp -a ${1:-$PR1} $T/sd/ByOS/payload-r1; }

echo; echo "=== 22. R1: fresh install from ByOS/payload-r1 (the R3 II payload next to it is ignored)"
SIM_MODEL=r1; reset_dev; sd_in; put_both
head -c 1024 /dev/zero > $T/data/user.ini
run boot; rc=$?
chk "sale con 0, payload_version = $V1 (the R1 payload)" "[ $rc = 0 ] && [ \"\$(cat $H/payload_version 2>/dev/null)\" = $V1 ]"
chk "the R1 binaries (hibyshell, hibymod_disp.so) and its shell assets" "cmp -s $PR1/bin/hibyshell $H/shell/hibyshell && cmp -s $PR1/bin/hibymod_disp.so $H/preload/hibymod_disp.so && cmp -s $PR1/shell/wall.raw $H/shell/wall.raw && cmp -s $PR1/shell/home.sig $H/shell/home.sig && [ -f $H/preload_ok ]"
chk "R1 wall.raw is 320x533" "[ \$(wc -c < $H/shell/wall.raw) = $((320 * 533 * 2)) ]"
n_st1=$(find $STOCKRES_R1/layout/theme2 $STOCKRES_R1/litegui/theme2 -type f | wc -l)
n_th1=$(find $H/theme/layout/theme2 $H/theme/litegui/theme2 -type f ! -name .hibyos_complete 2>/dev/null | wc -l)
chk "R1 theme2 complete in /usr/data ($n_th1 files >= $n_st1 stock), no theme3, payload_subs = theme2" "[ $n_th1 -ge $n_st1 ] && [ ! -e $H/theme/layout/theme3 ] && [ ! -e $H/theme/litegui/theme3 ] && [ \"\$(cat $H/payload_subs)\" = 'layout/theme2 litegui/theme2 ' ]"
chk "R1 home view derived on the player (theme2) and our icons and wallpaper on top" "same1 theme/layout/theme2/launcher/hiby_launcher_apps.view $H/theme/layout/theme2/launcher/hiby_launcher_apps.view && cmp -s $PR1/theme/litegui/theme2/launcher/games.png $H/theme/litegui/theme2/launcher/games.png && cmp -s $PR1/theme/litegui/theme2/launcher/wallpaper.png $H/theme/litegui/theme2/launcher/wallpaper.png"
chk "the rest of the stock theme2 untouched (hiby_main_category.view)" "cmp -s $STOCKRES_R1/layout/theme2/hiby_main_category.view $H/theme/layout/theme2/hiby_main_category.view"
chk "R1 mirror not active yet (no mirror.png); mirror_bak (theme2 icons), launcher_view.bak, payload_mirror" "[ ! -f $H/mirror_on ] && [ -f $H/mirror_bak/games.png ] && cmp -s $PR1/theme/litegui/theme2/launcher/music.png $H/mirror_bak/music.png && same1 theme/layout/theme2/launcher/hiby_launcher_apps.view $H/launcher_view.bak && same1 mirror/layout/theme2/launcher/hiby_launcher_apps.view $H/payload_mirror/layout/theme2/launcher/hiby_launcher_apps.view"
chk "home.sig of the themed R1 home (the payload's, not shell/r1/home.sig)" "cmp -s $PR1/shell/home.sig $H/shell/home.sig && ! cmp -s $R/shell/r1/home.sig $H/shell/home.sig"
chk "user.ini 0x1c = 1 (R1 dark theme)" "[ \"\$(od -An -tu1 -j28 -N1 $T/data/user.ini | tr -d ' ')\" = 1 ]"
chk "wallpapers in /Pictures are 533 rows (9)" "[ \$(ls $T/sd/Pictures | wc -l) = 9 ] && cmp -s $PR1/Pictures/Aurora.png $T/sd/Pictures/Aurora.png"
chk "the R3 II shell was not installed" "! cmp -s $PL/bin/hibyshell $H/shell/hibyshell"
touch $T/stamp; sleep 1
run verify; rc=$?
chk "verify: 0 and writes nothing" "[ $rc = 0 ] && [ -z \"\$(snap)\" ]"
run boot; chk "second boot: nothing to do, no writes" "[ -z \"\$(snap)\" ]"
grep instalado $T/sd/ByOS/install.log | tail -1 | sed 's/^/       /'

echo; echo "=== 22b. R1: the shell writes theme2 mirror.png -> the next boot turns the mirror home on"
printf 'PNG' > $H/theme/litegui/theme2/launcher/mirror.png
run boot
chk "mirror_on, mirror view in theme2" "[ -f $H/mirror_on ] && same1 mirror/layout/theme2/launcher/hiby_launcher_apps.view $H/theme/layout/theme2/launcher/hiby_launcher_apps.view"
chk "transparent icons in theme2 (games and music), mirror.png kept" "cmp -s $PR1/mirror/litegui/theme2/launcher/games.png $H/theme/litegui/theme2/launcher/games.png && cmp -s $PR1/mirror/litegui/theme2/launcher/music.png $H/theme/litegui/theme2/launcher/music.png && [ \"\$(cat $H/theme/litegui/theme2/launcher/mirror.png)\" = PNG ]"
if python3 -c 'import PIL' 2>/dev/null; then
    chk "the mirror icons are fully transparent, at the stock size (140x140)" "python3 -c \"
from PIL import Image
for n in ('music', 'games', 'stream_media_s', 'sys_set', 'wireless', 'book'):
    im = Image.open('$PR1/mirror/litegui/theme2/launcher/' + n + '.png').convert('RGBA')
    assert im.size == (140, 140) and im.getextrema()[3] == (0, 0), n
\""
fi
touch $T/stamp; sleep 1; run boot
chk "next boot: no writes" "[ -z \"\$(snap)\" ]"
run verify; chk "verify with the R1 mirror home on: 0" "[ \$? = 0 ]"
# the supervisor (hiby_player.sh of the R1) without the launcher: theme2 icons and view come back
if [ -f $VEND_R1/usr/bin/hiby_player.sh ]; then
    blk=$(sed -n '/^MB=\/usr\/data\/hibymod\/mirror_bak/,/^fi$/p' $VEND_R1/usr/bin/hiby_player.sh | sed "s#/usr/data/hibymod#$H#g; s#/data/\.hibymod_safe#$T/data/.hibymod_safe#g")
    : > $T/mount.log
    RES=$T/res MODDIR=$T/tmp LD_PRELOAD= PATH=$T/bin:$PCPATH dash -c "$blk"
    chk "R1 supervisor, launcher off: binds mirror_bak over litegui/theme2 and launcher_view.bak over the theme2 view" "grep -q \"mirror_bak/music.png $T/res/litegui/theme2/launcher/music.png\" $T/mount.log && grep -q \"mirror_bak/games.png $T/res/litegui/theme2/launcher/games.png\" $T/mount.log && grep -q \"launcher_view.bak $T/res/layout/theme2/launcher/hiby_launcher_apps.view\" $T/mount.log && ! grep -q theme3 $T/mount.log"
fi

echo; echo "=== 22c. R1 whose stock home view is not the known V2.0 one: the install is refused (req)"
SIM_MODEL=r1; reset_dev; sd_in; put_both
printf ' ' >> $T/res/layout/theme2/launcher/hiby_launcher_apps.view; cp $T/res/layout/theme2/launcher/hiby_launcher_apps.view $T/proot$T/res/layout/theme2/launcher/
touch $T/stamp; sleep 1
run boot; rc=$?
chk "refused before anything changed (only install_failed), logged" "[ $rc = 0 ] && [ ! -f $H/payload_version ] && [ \"\$(snap)\" = './hibymod/install_failed' ] && grep -q 'derive: theme/layout/theme2/launcher/hiby_launcher_apps.view cannot be built' $T/sd/ByOS/install.log"

echo; echo "=== 23. R1 with only an R3 II payload on the card: nothing installed"
SIM_MODEL=r1; reset_dev; sd_in; rm -rf $T/sd/ByOS; mkdir -p $T/sd/ByOS; cp -a $PL $T/sd/ByOS/payload
touch $T/stamp; sleep 1
run boot; rc=$?
chk "boot 0, not installed, R3 II binaries not copied" "[ $rc = 0 ] && [ ! -f $H/payload_version ] && [ ! -f $H/shell/hibyshell ]"
run late; chk "late 1 (nothing to do)" "[ \$? = 1 ]"

echo; echo "=== 24. a payload of the other player in a player's folder: refused, nothing changed"
P6=${T}_p6; rm -rf $P6; mkdir -p $P6; cp -a $PR1 $P6/payload-r1
echo r3ii_2025 > $P6/payload-r1/MODEL; remanifest $P6/payload-r1
SIM_MODEL=r1; reset_dev; sd_in; rm -rf $T/sd/ByOS; mkdir -p $T/sd/ByOS; cp -a $P6/payload-r1 $T/sd/ByOS/
touch $T/stamp; sleep 1
run boot; rc=$?
chk "R1, payload-r1 whose MODEL says r3ii_2025: refused, only install_failed written" "[ $rc = 0 ] && [ ! -f $H/payload_version ] && [ \"\$(snap)\" = './hibymod/install_failed' ] && grep -q 'para otro reproductor (r3ii_2025)' $T/sd/ByOS/install.log"
SIM_MODEL=; reset_dev; sd_in; rm -rf $T/sd/ByOS; mkdir -p $T/sd/ByOS; cp -a $PR1 $T/sd/ByOS/payload
touch $T/stamp; sleep 1
run boot; rc=$?
chk "R3 II, the R1 payload renamed to ByOS/payload: refused, only install_failed written" "[ $rc = 0 ] && [ ! -f $H/payload_version ] && [ \"\$(snap)\" = './hibymod/install_failed' ] && grep -q 'para otro reproductor (r1)' $T/sd/ByOS/install.log"
reset_dev; sd_in; rm -rf $T/sd/ByOS; mkdir -p $T/sd/ByOS; cp -a $PR1 $T/sd/ByOS/payload-r1
run boot; chk "R3 II with only ByOS/payload-r1: nothing installed" "[ ! -f $H/payload_version ] && [ ! -f $H/shell/hibyshell ]"
rm -rf $P6

echo; echo "=== 25. R1: update keeps the user's state; HIBYOS_MODEL overrides the hostname"
SIM_MODEL=r1; reset_dev; sd_in; put_both; run boot
printf 'wall x\n' > $H/shell/launcher.conf
P7=${T}_p7; rm -rf $P7; cp -a $PR1 $P7; echo 9.9.13 > $P7/VERSION; printf 'NUEVO' > $P7/shell/home_bar.ov; remanifest $P7
put_both $P7; run late; rc=$?
chk "late 0, 9.9.13, changed layer, launcher.conf kept" "[ $rc = 0 ] && [ \"\$(cat $H/payload_version)\" = 9.9.13 ] && [ \"\$(cat $H/shell/home_bar.ov)\" = NUEVO ] && grep -q 'wall x' $H/shell/launcher.conf"
rm -rf $P7
# the R1's resources (its payload derives the R1 home view: "req") but a hostname that says R3 II
SIM_MODEL=r1; reset_dev; echo R3II_2025 > $T/webhost; sd_in; put_both
HIBYOS_MODEL=r1 run boot
chk "HIBYOS_MODEL=r1 on a player that says R3II_2025: the R1 payload" "[ \"\$(cat $H/payload_version 2>/dev/null)\" = $V1 ] && cmp -s $PR1/bin/hibyshell $H/shell/hibyshell"
HIBYOS_MODEL=r9 run status >/dev/null 2>&1; chk "an unknown HIBYOS_MODEL stops (1)" "[ \$? = 1 ]"
echo; echo "=== 26. R1: boot health per player (no user.ini guard, no stock mode, dark theme forced)"
SIM_MODEL=r1; reset_dev; sd_in; put_both; run boot
U=$T/data/user.ini; mkdir -p $H/state
head -c 2768 /dev/zero > $U; touch $H/state/theme_light; cp $U $T/r1ini.bak; printf '\001' | dd of=$T/r1ini.bak bs=1 seek=28 conv=notrunc 2>/dev/null
: > $T/mount.log; rm -f $T/tmp/userini_checked; printf 'PNG' > $H/theme/litegui/theme2/launcher/mirror.png; run boot
chk "R1: user.ini guard off (no userini_checked, the file is not replaced by a copy)" "[ ! -f $T/tmp/userini_checked ] && ! grep -q 'ajustes de HiBy' $T/sd/ByOS/install.log"
chk "R1: dark theme (1) forced even with state/theme_light (stock mode is R3 II only)" "cmp -s $T/r1ini.bak $U"
chk "R1: no stock-mode bind mounts (theme2 is the R1's own dark theme)" "! grep -q 'topbar2.view' $T/mount.log && ! grep -q 'theme3' $T/mount.log"
echo 2 > $T/data/.hibymod_bootfail; rm -f $T/tmp/boot_ok
{ echo "TMPD=$T/tmp; FLAGS=$T/data; log() { :; }"; sed -n '/^boot_uncount()/,/^}/p' $INST; echo "boot_uncount; boot_uncount"; } > $T/bu.sh
PATH=$T/bin:$PCPATH $SH $T/bu.sh
chk "R1: an installer restart does not count either (2 -> 1, once)" "[ \"\$(cat $T/data/.hibymod_bootfail)\" = 1 ] && [ \"\$(cat $T/tmp/boot_ok)\" = 2 ]"
rm -f $T/r1ini.bak
SIM_MODEL=
else
    echo; echo "=== 22-26. (skipped: no payload-r1 in $SRC_SD_R1 or no R1 firmware in $STOCKRES_R1)"
fi

# ---------------------------------------------------------------- the card goes away, the power goes off
. $R/tools/simtest_away.inc.sh

echo
[ $fails = 0 ] && echo "TODO OK" || echo "$fails FALLOS"
exit $fails
