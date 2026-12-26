# simtest_away.inc.sh - part E of tools/simtest_install.sh, which reads it (never run by itself): the card goes away or
# the power goes off at EVERY moment of an installation, one after another (tools/simstep.c counts the tools the
# installer calls and acts just before the one that is wanted). The owner's R3 II, 26-12: HiBy lent the card to the
# computer while the installer was checking it, and the version installed was deleted.
if ! part E && ! part F; then :
elif ! CC=$(command -v cc || command -v gcc) || ! $CC -O1 -o ${T}_step $R/tools/simstep.c; then
    echo; echo "=== 27-42. (skipped: no C compiler)"
else
STEPS="awk cat chmod cmp cp cut date df dirname du find grep head ls md5sum mkdir mv rm sed sha256sum sleep sort tail touch tr wc xargs"
moments() { i=1; while [ $i -le $1 ]; do [ $((i % ${SIM_SLICE#*/})) = $((${SIM_SLICE%/*} % ${SIM_SLICE#*/})) ] && echo $i; i=$((i + ${2:-1})); done; }
SIM_SLICE=${SIM_SLICE:-0/1}
[ "${SIM_SLICE%/*}" = 0 ] && once=1 || once=                # the cases that are not a sweep: in one slice only
export HIBYOS_FLAGS=$T/data                                 # the firmware's flags: its counter of failed starts (pstart)

# the tools, the card and the power of this part
away_dev()
{
    reset_dev; mkdir -p $T/stepbin
    for a in $STEPS; do ln -s ${T}_step $T/stepbin/$a; done
    cat > $T/act.sh <<X
#!/bin/sh
PATH="$PCPATH"
case \$1 in
  pull) [ ! -d $T/sd.away ] || exit 0          # unmounted "lazily": whoever is inside keeps reading it
        sed -i "\\# $T/sd #d" $T/mounts; mv $T/sd $T/sd.away; mkdir $T/sd ;;
  back) [ -d $T/sd.away ] || exit 0
        [ -z "\$(ls -A $T/sd)" ] || ls -A $T/sd >> $T/under        # written under the empty mount point: the internal memory
        rm -rf $T/sd; mv $T/sd.away $T/sd; echo "/dev/mmcblk0 $T/sd exfat rw 0 0" >> $T/mounts ;;
  cut)  kill -9 -\$(cat $T/pgid) ;;
esac
X
    # the player's own way to mount the card, and the room there is in its memory
    mv $T/bin/mount $T/bin/mount.bind
    printf '#!/bin/sh\nif [ "$1" = -t ]; then [ ! -f %s/nomount ] || exit 1; exec sh %s/act.sh back; fi\nexec %s/bin/mount.bind "$@"\n' $T $T $T > $T/bin/mount
    printf '#!/bin/sh\n[ "$1" = %s/sd ] && exec sh %s/act.sh pull\nrm -f "$1"; mkdir -p "$1"\n' $T $T > $T/bin/umount
    printf '#!/bin/sh\necho x; a=$(cat %s/avail 2>/dev/null); [ ! -d %s/fast ] || a=$(cat %s/avail.fast 2>/dev/null || echo $a); echo "x x x ${a:-900000} x"\n' $T $H $T > $T/bin/df
    # what is on the flash for sure: inode, size and time of every file at the last sync (lose)
    printf '#!/bin/sh\nPATH="%s"\nfind %s/data -type f -printf "%%i %%s %%T@\\n" > %s/synced.x 2>/dev/null; mv -f %s/synced.x %s/synced\nexit 0\n' "$PCPATH" $T $T $T $T > $T/bin/sync
    chmod +x $T/bin/*; rm $T/stepbin/df
}
# After a power cut: a file written since the last sync is there, and empty (the worst UBIFS does; a rename does not count)
lose()
{
    find $T/data -type f -size +0 -printf '%i %s %T@ %p\n' | awk 'k { s[$0] = 1; next } !(($1 " " $2 " " $3) in s) { print substr($0, length($1 $2 $3) + 4) }' k=1 $T/synced k=0 - > $T/lost
    while read -r f; do : > "$f"; done < $T/lost
}
act() { sh $T/act.sh $1; }
stepped() # "K:word ..." ARGS: a run of the installer in its own process group, counted
{
    at=$1; shift; rm -f $T/n
    STEP_N=$T/n STEP_AT="$at" STEP_ACT="sh $T/act.sh" STEP_PATH=$PCPATH PATH=$T/stepbin:$T/bin:$PCPATH \
        setsid -w $SH -c 'echo $$ > '$T'/pgid; exec '"$SH"' '$T'/rootbin/hibyos_install.sh "$@"' x "$@" >/dev/null 2>&1 &
    wait $! 2>/dev/null
}
steps() { cat $T/n; }
tree() { (cd $H && find . -type f ! -name install_failed ! -name at_boot ! -name boot_tries | sort | xargs md5sum); }
sys_good() { [ "$(sha $H/sys/hibyos_install.sh)" = "$(sed -n 's/  hibyos_install.sh$//p' $H/sys/MANIFEST.sha256)" ]; }
# a start as the firmware's hiby_player.sh does it: counted as failed first, and from the third on in safe mode
fails() { cat $T/data/.hibymod_bootfail 2>/dev/null || echo 0; }
pstart() # "K:word ..."
{
    f=$(($(fails) + 1)); echo $f > $T/data/.hibymod_bootfail; [ $f -lt 3 ] || echo auto > $T/data/.hibymod_safe; sh $T/bin/sync
    [ -f $T/data/.hibymod_safe ] || stepped "$1" boot
}
good() { echo 0 > $T/data/.hibymod_bootfail; }
theme_on() { for s in layout/theme3 litegui/theme3; do echo "ubi1 $T/res/$s ubifs rw 0 0" >> $T/mounts; rm -rf $T/res/$s; ln -s $H/theme/$s $T/res/$s; done; }
# the player as it was before the update, the card in it, everything of the start before gone from memory
fresh()
{
    act back; rm -rf $T/data $T/tmp $T/under $T/usb $T/avail $T/nomount; cp -a $BASE $T/data; mkdir $T/tmp
    cp $T/mounts.base $T/mounts; sh $T/bin/sync
}
restart() { rm -rf $T/tmp; mkdir $T/tmp; restart_dev; grep "$T/sd " $T/mounts > $T/mounts.x; mv $T/mounts.x $T/mounts; }
left() { (cd $H && find . -name '*.new' -o -name '*.put' -o -name 'stage*' | head -n 3); }
is_new() { [ "$(cat $H/payload_version 2>/dev/null)" = $NV ] && run verify >/dev/null; }
bads() { n=$(grep -c . $T/bads 2>/dev/null); [ "${n:-0}" = 0 ] || { head -n 6 $T/bads | sed 's/^/       /'; false; }; }

away_dev; sd_in; put_payload; run boot > /dev/null
printf 'wall x\n' > $H/shell/launcher.conf; printf PNG > $H/theme/litegui/theme3/launcher/mirror.png; run boot > /dev/null
cp $INST $H/sys/hibyos_install.sh; echo "$(sha $INST)  hibyos_install.sh" > $H/sys/MANIFEST.sha256        # (the payload may be older than the source)
theme_on; cp $T/mounts $T/mounts.base; BASE=${T}_base; rm -rf $BASE; cp -a $T/data $BASE; tree > $T.old
# the version to install: a program, layers, an icon of the theme and one of the mirror home, new ones and some less
NV=9.9.20; PB=${T}_pb; rm -rf $PB; cp -a $SRC_SD $PB; echo $NV > $PB/payload/VERSION; q=$PB/payload
for f in bin/hibyshell shell/home_bar.ov shell/wall.raw shell/home.sig theme/litegui/theme3/launcher/book.png mirror/litegui/theme3/launcher/music.png; do printf 'NEW' >> $q/$f; done
big3=$(cd $q && ls -S shell/*.* | grep -v wall.raw | head -n 3); for f in $big3; do printf 'NEW' >> $q/$f; done
printf 'extra' > $q/theme/litegui/theme3/launcher/extra.png; printf 'layer' > $q/shell/extra.ov
{ cat $INST; echo "# $NV"; } > $q/sys/hibyos_install.sh; echo "$(sha $q/sys/hibyos_install.sh)  hibyos_install.sh" > $q/sys/MANIFEST.sha256
rm $q/shell/cc_wave.ov $q/theme/litegui/theme3/topbar/adb.png $q/mirror/litegui/theme3/launcher/dac_s.png
remanifest $q; put_payload $PB; sh $T/bin/sync
stepped "" late; rc=$?; N=$(steps); tree > $T.new
if part E; then
echo; echo "=== 27. the card goes away at any moment of an update ($N moments)"
if [ -n "$once" ]; then
    chk "the update itself: installed, verified, nothing left over" "[ $rc = 0 ] && is_new && [ -z \"\$(left)\" ]"
    chk "what changed is there, what is gone is gone" "cmp -s $q/bin/hibyshell $H/shell/hibyshell && [ -x $H/shell/hibyshell ] && [ ! -f $H/shell/cc_wave.ov ] && [ ! -f $H/payload_mirror/litegui/theme3/launcher/dac_s.png ] && cmp -s $T/proot$T/res/litegui/theme3/topbar/adb.png $H/theme/litegui/theme3/topbar/adb.png && cmp -s $q/theme/litegui/theme3/launcher/book.png $H/mirror_bak/book.png"
    chk "the mirror home is still on, with its new icon; the user's file is untouched" "[ -f $H/mirror_on ] && cmp -s $q/mirror/litegui/theme3/launcher/music.png $H/theme/litegui/theme3/launcher/music.png && grep -q 'wall x' $H/shell/launcher.conf"
    ino() { ls -i $1 | cut -d' ' -f1; }
    fresh; a=$(ino $H/shell/hibywall); b=$(ino $H/theme/litegui/theme3/launcher/music_s.png); run late > /dev/null
    chk "files that did not change are not written again" "[ $a = \$(ino $H/shell/hibywall) ] && [ $b = \$(ino $H/theme/litegui/theme3/launcher/music_s.png) ]"
fi
: > $T/bads; n=0
for K in $(moments $N); do
    fresh; stepped "$K:pull" late; rc=$?; n=$((n + 1)); why=
    begun=$(grep -c instalando $T/tmp/install.txt 2>/dev/null)
    case $rc in
      0) act back; is_new || why="says installed, and it is not" ;;
      3) tree | cmp -s - $T.old || why="the installed version changed" ;;
      1) [ "${begun:-0}" = 0 ] || why="taken for a failure"; tree | cmp -s - $T.old || why="the installed version changed" ;;
      *) why="exit $rc" ;;
    esac
    [ ! -f $H/install_failed ] || why="$why, install_failed written"
    [ -z "$(left)" ] || why="$why, left: $(left | tr '\n' ' ')"
    act back; [ ! -f $T/under ] || why="$why, written under the empty mount point: $(tr '\n' ' ' < $T/under)"
    if [ -z "$why" ] && [ $rc != 0 ] && [ $((n % 9)) = 0 ]; then run late > /dev/null; is_new || why="not installed when the card is back"; fi
    [ -z "$why" ] || echo "moment $K: $why" >> $T/bads
done
chk "$n moments: the installed version stays whole, or the new one is complete; tried again when the card is back" bads

echo; echo "=== 28. the card goes away and is back a moment later"
: > $T/bads; n=0
for K in $(moments $N); do
    fresh; stepped "$K:pull $((K + 2)):back" late; rc=$?; n=$((n + 1)); why=; act back
    if [ $rc = 0 ]; then is_new || why="says installed, and it is not"
    else tree | cmp -s - $T.old || why="exit $rc, and the installed version changed"; fi
    [ -z "$(left)" ] || why="$why, left: $(left | tr '\n' ' ')"
    [ ! -f $T/under ] || why="$why, written under the empty mount point"
    [ -z "$why" ] || echo "moment $K: $why" >> $T/bads
done
chk "$n moments: one version or the other, whole" bads

echo; echo "=== 29. the power goes off at any moment of an update"
: > $T/bads; n=0; done1=0
for K in $(moments $N); do
    fresh; stepped "$K:cut" late; lose; n=$((n + 1)); why=
    # (without it a running shell would restart the player in the middle, "first start": src/hibyshell.c first_setup_tick)
    [ -f $H/mirror_on ] || why="mirror_on was away"
    act pull; restart; run boot > /dev/null; rc=$?                            # the next start, without the card
    if [ "$(cat $H/payload_version 2>/dev/null)" = $NV ]; then done1=$((done1 + 1)); act back; is_new || why="$why, finished at the next start, and it is not right"
    else tree | cmp -s - $T.old || why="$why, neither the old version nor the new one"; fi
    [ $rc = 0 ] && [ -z "$(left)" ] || why="$why, exit $rc, left: $(left | tr '\n' ' ')"
    if [ -z "$why" ] && [ $((n % 9)) = 0 ]; then act back; run late > /dev/null; is_new || why="not installed afterwards"; fi
    [ -z "$why" ] || echo "moment $K: $why" >> $T/bads
done
chk "$n moments, and what was not synced is lost: at the next start, without the card, the old version as it was or the new one finished ($done1)" bads

echo; echo "=== 30. little room: the files are replaced one by one"
# (it has been left for the next start twice already: case 38)
twice() { fresh; printf '%s\n2\n' $NV > $H/at_boot; }
twice; echo 0 > $T/avail; run late > /dev/null; rc=$?; need=$(sed -n 's/.*hacen falta \([0-9]*\) KB.*/\1/p' $T/tmp/install.txt | tail -n 1)
if [ -n "$once" ]; then
    chk "no room at all: refused (4), nothing changed" "[ $rc = 4 ] && [ -n \"$need\" ] && tree | cmp -s - $T.old && [ \"\$(head -n 1 $H/install_failed)\" = $NV ]"
fi
little() { twice; echo $((need + 1)) > $T/avail; }
little; stepped "" late; rc=$?; N1=$(steps); odd=0
if [ -n "$once" ]; then
    chk "just enough: installed one by one, verified ($N1 moments)" "[ $rc = 0 ] && is_new && grep -q 'de uno en uno' $T/tmp/install.txt && [ -z \"\$(left)\" ] && tree | cmp -s - $T.new"
fi
: > $T/bads; n=0
for K in $(moments $N1); do
    for what in pull cut; do
        little; stepped "$K:$what" late; rc=$?; n=$((n + 1)); why=
        case $what in pull) [ $rc != 1 ] || [ ! -f $H/install_failed ] || why="taken for a failure" ;; esac
        # every file is the old one or the new one, whole
        x=$(tree | grep -v '\.new$\|/stage/\|payload_version$' | grep -vxF -f $T.old -f $T.new | head -n 3); [ -z "$x" ] || why="$why, neither old nor new: $x"
        [ -x $H/shell/hibyshell ] && [ -f $H/preload/hibymod_disp.so ] && [ -f $H/sys/hibyos_install.sh ] || why="$why, programs missing"
        sys_good || [ $what = cut ] || why="$why, sys/ is not in use: its two files are not of the same version"
        sys_good || odd=$((odd + 1))
        act back; restart; run boot > /dev/null; [ "$(cat $H/payload_version 2>/dev/null)" = $NV ] || run late > /dev/null
        is_new && [ -z "$(left)" ] || why="$why, not finished at the next start with the card"
        [ -z "$why" ] || echo "moment $K, $what: $why" >> $T/bads
    done
done
chk "$n interruptions: only whole files of one version or the other, and the next start with the card finishes it" bads
chk "the installer in sys/ is always one that is used, except between its two renames ($odd)" "[ $odd -le 1 ]"

echo; echo "=== 31. a first installation: the card or the power goes at any moment"
first() { act back; rm -rf $T/data $T/tmp $T/under $T/avail; mkdir -p $T/data/hibymod $T/tmp; restart_dev; : > $T/mounts; echo "/dev/mmcblk0 $T/sd exfat rw 0 0" > $T/mounts; sh $T/bin/sync; }
# the factory's files as they come, except the ones of ours
factory() { for s in layout/theme3 litegui/theme3; do (cd $T/proot$T/res/$s && find . -type f | sed 's#^\./##') | while read -r f; do grep -qxF "theme/$s/$f" $H/payload_files || cmp -s $T/proot$T/res/$s/$f $H/theme/$s/$f || [ -f $H/payload_mirror/$s/$f ] || echo "$s/$f"; done; done | head -n 3; }
# the shell draws the home, so that its mirror is applied at once
printf '#!/bin/sh\nprintf PNG > %s/theme/litegui/theme3/launcher/mirror.png\n' $H > ${T}_draw.sh; chmod +x ${T}_draw.sh; export HIBYOS_DRAW=${T}_draw.sh
put_payload; first; stepped "" boot; rc=$?; N2=$(steps); sv=$NV; NV=$V
[ -z "$once" ] || chk "the installation itself ($N2 moments)" "[ $rc = 0 ] && is_new && [ -f $H/preload_ok ] && [ -f $H/mirror_on ]"
if [ -n "$once" ]; then
    : > $T/bads; n=0; K=$((N2 - 90))
    while [ $K -le $N2 ]; do
        first; stepped "$K:cut" boot; lose; K=$((K + 1)); [ -f $H/stage/ready ] || continue
        n=$((n + 1)); act pull; restart; run boot > /dev/null; act back
        is_new && [ -f $H/preload_ok ] && [ -f $H/mirror_on ] && [ -z "$(left)" ] || echo "moment $((K - 1)): not finished without the card" >> $T/bads
    done
    chk "the last part of it, the power goes off at $n moments: the next start finishes it without the card" "[ $n -gt 40 ] && bads"
fi
: > $T/bads; n=0
for K in $(moments $N2 13); do
    for what in pull cut; do
        first; stepped "$K:$what" boot; [ $what != cut ] || lose; n=$((n + 1)); why=
        [ ! -f $H/install_failed ] || why="taken for a failure"
        [ -f $H/payload_version ] || [ ! -f $H/shell/hibyshell ] || [ $what = cut ] || why="$why, half installed"
        act back; restart; run boot > /dev/null
        is_new && [ -f $H/preload_ok ] && [ -z "$(left)" ] || why="$why, not installed at the next start"
        [ -z "$why" ] || echo "moment $K, $what: $why" >> $T/bads
    done
done
chk "$n interruptions: installed at the next start with the card" bads
if [ -n "$once" ]; then
    # the theme of the factory is copied at the beginning, in a few steps
    : > $T/bads; n=0; K=1
    while [ $K -le $N2 ]; do
        first; stepped "$K:cut" boot; K=$((K + 1)); [ -d $H/theme ] || continue; [ ! -d $H/stage ] || break
        lose; n=$((n + 1)); restart; run boot > /dev/null; is_new || echo "moment $((K - 1)): not installed" >> $T/bads
        x=$(factory); [ -z "$x" ] || echo "moment $((K - 1)): not as the factory's: $x" >> $T/bads
    done
    chk "the power goes off while the factory's theme is copied ($n moments): every file of it is whole after the next start" "[ $n -gt 5 ] && bads"
    first; run boot > /dev/null; x=$(cd $H && find theme/litegui/theme3 -name '*.png' | grep -vxF -f payload_files | grep -v launcher/ | head -n 1); [ -z "$x" ] || : > $H/$x; run install > /dev/null
    chk "installing the same version again repairs the factory's files too" "[ -n \"$x\" ] && [ -z \"\$(factory)\" ]"
    first; mkdir -p $H/fast; echo 9000 > $T/avail.fast; run boot > /dev/null
    chk "too little room before the player starts: the copy of the player that is made again by itself goes" "is_new && [ ! -d $H/fast ] && grep -q 'poco sitio' $T/tmp/install.txt"
    rm -f $T/avail.fast
fi
unset HIBYOS_DRAW; rm -f ${T}_draw.sh
NV=$sv; put_payload $PB

if [ -n "$once" ]; then
echo; echo "=== 32. start-up with the cable in: HiBy is about to lend the card"
BD=$(ls /dev/loop0 /dev/sd? /dev/vd? 2>/dev/null | head -n 1)            # only "is there a block device": the mount is a stand-in
printf 'PATH="%s"; %s %s late; exit $?\n' "$T/bin:$PCPATH" "$SH" $T/rootbin/hibyos_install.sh > $T/S95hibymod
export HIBYOS_USB=$T/usb HIBYOS_SDDEV=$BD HIBYOS_SETTLE=1
fresh; echo 1 > $T/usb; bash $T/S95hibymod; rc=$?
chk "S95: nothing installed now, a note for the next start, the player restarts" "[ $rc = 1 ] && [ \"\$(sed -n 3p $H/at_boot)\" = go ] && grep -q 'reinicio omitido' $T/tmp/install.txt && ! grep -q instalando $T/tmp/install.txt && tree | grep -v at_boot | cmp -s - $T.old"
act pull; restart; run boot > /dev/null; rc=$?; on=$(grep -c "$T/sd " $T/mounts); act back
chk "the next start mounts the card itself, installs before the player and lets the card go" "[ $rc = 0 ] && [ $on = 0 ] && is_new && [ ! -f $H/at_boot ]"
act pull; restart; touch $T/stamp; sleep 1; run boot > /dev/null
chk "and the one after that does not touch the card or write anything" "[ -d $T/sd.away ] && [ -z \"\$(snap)\" ]"
fresh; echo 1 > $T/usb; touch $T/nomount; k=0
while [ $k -lt 2 ]; do
    act back; bash $T/S95hibymod; k=$((k + 1)); [ "$(sed -n 2p $H/at_boot)" = $k ] || echo "try $k: $(cat $H/at_boot | tr '\n' ' ')"
    act pull; restart; run boot > /dev/null
done
chk "a card that cannot be mounted then: the player goes on as it was" "tree | grep -v at_boot | cmp -s - $T.old"
act back; bash $T/S95hibymod; rc=$?
chk "after two of those, S95 installs as without the cable" "[ $rc = 0 ] && is_new && [ ! -f $H/at_boot ]"
fresh; echo 1 > $T/usb; echo x >> $T/sd/ByOS/payload/bin/hibyguard; bash $T/S95hibymod; a=$(sed -n 2p $H/at_boot); act pull; restart; run boot > /dev/null; act back; bash $T/S95hibymod; rc=$?
chk "a payload that fails is left for the next start once, not twice" "[ $a = 1 ] && [ $rc = 1 ] && [ \"\$(sed -n 2p $H/at_boot)\" = 1 ] && [ \"\$(sed -n 3p $H/install_failed)\" = 'tries 2' ] && tree | grep -v at_boot | cmp -s - $T.old"
cp $PB/payload/bin/hibyguard $T/sd/ByOS/payload/bin/
fresh; echo 0 > $T/usb; bash $T/S95hibymod; rc=$?
chk "without the cable: installed at once, then the player restarts" "[ $rc = 0 ] && is_new && [ ! -f $H/at_boot ] && grep -q 'reinicio omitido' $T/tmp/install.txt"
fresh; echo 1 > $T/usb; (sleep 0.4; act pull) & run late > /dev/null; rc=$?; wait $!
chk "the card comes back to a running player and is lent again at once: left for later (3), nothing changed" "[ $rc = 3 ] && tree | cmp -s - $T.old && ! grep -q instalando $T/tmp/install.txt"
act back; run late > /dev/null; rc=$?
chk "it comes back to stay: installed" "[ $rc = 0 ] && is_new"
unset HIBYOS_USB HIBYOS_SDDEV HIBYOS_SETTLE

echo; echo "=== 33. the list of the payload, and the installer it brings"
fresh; L=$T/sd/ByOS/payload/MANIFEST.md5; cp $L $T/man
refused() { run late > /dev/null; rc=$?; cp $T/man $L; [ $rc = 1 ] && tree | cmp -s - $T.old && [ -f $H/install_failed ]; r=$?; rm -f $H/install_failed; return $r; }
head -n 150 $T/man > $L; chk "a list cut at the end of a line, before the theme: refused, nothing changed" refused
head -c 20000 $T/man > $L; chk "a list cut in the middle of a line: refused" refused
{ head -n 380 $T/man; head -c 1500 /dev/zero; } > $L; chk "a list with zeros where the rest was: refused" refused
grep -v 'bin/hibyshell' $T/man > $L; chk "a list without the shell: refused" refused
PC=${T}_pc; rm -rf $PC; cp -a $PB $PC; c=$PC/payload/sys/hibyos_install.sh
sed -i 's/^# HIBYOS_SYS_REV=.*/# HIBYOS_SYS_REV=99/; s/log "instalando ByOS/log "instalando (el del payload) ByOS/' $c
echo "$(sha $c)  hibyos_install.sh" > $PC/payload/sys/MANIFEST.sha256; remanifest $PC/payload
put_payload $PC; fresh; run late > /dev/null; rc=$?
chk "a payload with a newer installer is installed by that one, from memory" "[ $rc = 0 ] && is_new && grep -q 'instalando (el del payload)' $T/tmp/install.txt && [ \$(grep -c instalando $T/tmp/install.txt) = 1 ] && ! ls $T/tmp | grep -q '^installer'"
fresh; echo '# x' >> $T/sd/ByOS/payload/sys/hibyos_install.sh; run late > /dev/null; rc=$?
chk "if that installer is not the one of its list, it is not run (and the payload is refused)" "[ $rc = 1 ] && ! grep -q 'el del payload' $T/tmp/install.txt && tree | cmp -s - $T.old"
put_payload $PB; fresh; run late > /dev/null
PATH=$T/bin:$PCPATH HIBYOS_SELF=sys $SH $T/sd/ByOS/payload/sys/hibyos_install.sh verify; rc=$?
chk "the card's own installer, called by the shell to check or repair, runs from memory" "[ $rc = 0 ] && ! ls $T/tmp | grep -q '^installer'"
rm -rf $PC
fi

echo; echo "=== 34. everything is copied, and putting it in its place fails"
SV=${T}_sv; rm -rf $SV; put_payload $PB; MV=$(PATH=$PCPATH; command -v mv)
# $T/mvbad: "always", or "once" (the first try only), for the shell's program
printf '#!/bin/sh\nm=$(cat %s/mvbad 2>/dev/null); case "$m $*" in once*hibyshell.new*) rm %s/mvbad; exit 1 ;; always*hibyshell.new*) exit 1 ;; esac\nexec %s "$@"\n' $T $T "${SIM_BB:+$SIM_BB }${SIM_BB:-$MV}" > $T/bin/mv
[ -z "$SIM_BB" ] || sed -i "s#^exec .*#exec $SIM_BB mv \"\$@\"#" $T/bin/mv
chmod +x $T/bin/mv; rm -f $T/stepbin/mv
fresh; echo always > $T/mvbad; run late > /dev/null; rc=$?; cp -a $T/data $SV
if [ -n "$once" ]; then
    chk "it says so (1), and keeps what is copied" "[ $rc = 1 ] && [ ! -f $H/payload_version ] && [ -f $H/stage/ready ] && [ -f $H/shell/hibyshell.new ] && [ -x $H/shell/hibyshell ] && [ \"\$(head -n 1 $H/install_failed)\" = $NV ]"
    rm $T/mvbad; act pull; restart; run boot > /dev/null; act back
    chk "the next start finishes it without the card" "is_new && [ -z \"\$(left)\" ] && [ ! -f $H/install_failed ]"
    fresh; echo once > $T/mvbad; run late > /dev/null; rc=$?
    chk "a failure that does not repeat: installed at the second try" "[ $rc = 0 ] && is_new && [ -z \"\$(left)\" ]"
    fresh; echo always > $T/mvbad; k=0; while [ $k -lt 5 ]; do run late > /dev/null; act pull; restart; run boot > /dev/null; act back; k=$((k + 1)); done
    x=$(tree | grep -v '\.new$\|/stage/\|payload_version$\|payload_files\|install_nowait$' | grep -vxF -f $T.old -f $T.new | head -n 3)
    chk "one that always repeats: whole files of one version or the other, and it stops trying with the card" "[ -z \"$x\" ] && [ -x $H/shell/hibyshell ] && ! run late > /dev/null && [ \$(grep -c instalando $T/tmp/install.txt 2>/dev/null || true) = 0 ]"
    rm $T/mvbad; act pull; restart; run boot > /dev/null; act back; [ "$(cat $H/payload_version 2>/dev/null)" = $NV ] || run install > /dev/null
    chk "and once it can be done, it is" "is_new && [ -z \"\$(left)\" ]"
fi
rm -f $T/mvbad
again() { fresh; rm -rf $T/data; cp -a $SV $T/data; act pull; restart; sh $T/bin/sync; }
if [ -n "$once" ]; then
    again; act back; stepped "" late; rc=$?; N6=$(steps)
    chk "finished by an installation from the card of the same version: it is not done twice" "[ $rc = 0 ] && is_new && [ -z \"\$(left)\" ] && ! grep -q instalando $T/tmp/install.txt"
    : > $T/bads; n=0; K=1
    while [ $K -le $N6 ]; do
        again; act back; stepped "$K:pull" late; rc=$?; K=$((K + 7)); n=$((n + 1)); act back
        if [ $rc = 0 ]; then is_new || echo "moment $((K - 7)): says installed, and it is not" >> $T/bads
        elif [ -f $H/payload_version ]; then echo "moment $((K - 7)): exit $rc, and the version changed: nobody would restart the player" >> $T/bads; fi
    done
    chk "the card goes away meanwhile ($n moments): if the version changed, it says so" bads
fi
again; stepped "" boot; N4=$(steps); act back; is_new || bad "finished at the next start"
: > $T/bads; n=0
for K in $(moments $N4); do
    again; stepped "$K:cut" boot; lose; restart; run boot > /dev/null; n=$((n + 1)); act back
    is_new && [ -z "$(left)" ] || echo "moment $K: left: $(left | tr '\n' ' ')" >> $T/bads
done
chk "$n moments: the power goes off again while it is being finished, and the start after that finishes it" bads

if [ -n "$once" ]; then
echo; echo "=== 35. leftovers of an installation that another installer did not know about"
again; rm $H/shell/hibyshell.new; cp $BASE/hibymod/payload_version $H/; cp -a $BASE/hibymod/shell/hibyshell $H/shell/   # that file was in its place already, and the version of before came back
for f in $(cut -c35- $H/stage/want); do [ ! -f $BASE/hibymod/$f ] || cp -a $BASE/hibymod/$f $H/$f; done; rm -f $H/install_failed
run boot > /dev/null
chk "they are removed, and the version there is does not change" "tree | cmp -s - $T.old && grep -q 'restos de una instalacion' $T/tmp/install.txt"
fi

OLDI=${T}_old.sh; rm -f $OLDI; if [ -n "$SIM_OLD_INST" ]; then cp $SIM_OLD_INST $OLDI; else git -C $R show 4048a22:overlay/usr/bin/hibyos_install.sh > $OLDI 2>/dev/null; fi
if [ ! -s $OLDI ]; then echo; echo "=== 36. (skipped: the installer of 1.2.7, commit 4048a22, is not available; SIM_OLD_INST)"
else
echo; echo "=== 36. back to a version whose installer is of before rev 9, and forward again; the power goes off at any moment"
# the firmware's own copy is older than both, as in a real player
PD=${T}_pd; rm -rf $PD; cp -a $PB $PD; DV=9.9.10; echo $DV > $PD/payload/VERSION; cp $OLDI $PD/payload/sys/hibyos_install.sh
echo "$(sha $OLDI)  hibyos_install.sh" > $PD/payload/sys/MANIFEST.sha256; printf 'OLD' >> $PD/payload/bin/hibyshell; printf 'OLD' >> $PD/payload/shell/home_bar.ov; remanifest $PD/payload
sed 's/^# HIBYOS_SYS_REV=.*/# HIBYOS_SYS_REV=3/' $OLDI > $T/rootbin/hibyos_install.sh
whole() { is=$(cat $H/payload_version 2>/dev/null); [ "$is" = $1 ] && PATH=$T/bin:$PCPATH HIBYOS_SELF=sys HIBYOS_TMP=$T/tmp/v $SH $INST verify > /dev/null; }
act back; put_payload $PD; fresh; stepped "" late; rc=$?; N5=$(steps)
[ -z "$once" ] || chk "back to it ($N5 moments)" "[ $rc = 0 ] && whole $DV && [ \$(sed -n 's/^# HIBYOS_SYS_REV=//p' $H/sys/hibyos_install.sh) -lt 9 ]"
: > $T/bads; n=0; o1=0
for K in $(moments $N5 2); do
    put_payload $PD; fresh; stepped "$K:cut" late; n=$((n + 1)); why=; restart; run boot > /dev/null
    [ "$(cat $H/payload_version 2>/dev/null)" = $DV ] || { o1=$((o1 + 1)); restart; run late > /dev/null; }
    whole $DV || why="not complete with the card"; x=$(cd $H && find . -name '*.new' | head -n 2); [ -z "$x" ] || why="$why, left: $x"
    if [ -z "$why" ] && [ $((n % 5)) = 0 ]; then
        put_payload $PB; restart; run late > /dev/null; restart; run boot > /dev/null
        whole $NV && [ -z "$(left)" ] || why="forward again: $(cat $H/payload_version 2>/dev/null), left: $(left | tr '\n' ' ')"
    fi
    [ -z "$why" ] || echo "moment $K: $why" >> $T/bads
done
chk "$n moments: complete at the next start with the card, nothing left over, and forward again to the new one" bads
rm -rf $PD
fi

echo; echo "=== 37. before the player, with an installer of before rev 9 in the firmware: the power goes off at any moment"
if [ ! -s $OLDI ]; then echo "  (skipped: SIM_OLD_INST)"; else
sed 's/^# HIBYOS_SYS_REV=.*/# HIBYOS_SYS_REV=3/' $OLDI > $T/rootbin/hibyos_install.sh; put_payload $PB
asked() { fresh; printf '%s\n1\ngo\n' $NV > $H/at_boot; good; act pull; restart; act back; sh $T/bin/sync; }
asked; pstart ""; N7=$(steps); odd=0
[ -z "$once" ] || chk "the installation itself ($N7 moments); the start counts again afterwards" "is_new && [ \$(fails) = 1 ] && [ ! -f $H/boot_tries ]"
: > $T/bads; n=0
for K in $(moments $N7 3); do
    asked; pstart "$K:cut"; lose; n=$((n + 1)); why=; act pull; restart; pstart ""; act back
    v=$(cat $H/payload_version 2>/dev/null)
    if sys_good; then
        case $v in
          $NV) is_new || why="says it is the new version, and it is not" ;;
          $V) tree | cmp -s - $T.old || why="the old version is not as it was" ;;
          *) why="the player starts without a whole version" ;;
        esac
    else
        # Between the two renames of sys/, the last of all, the installer of the firmware is in charge once: it knows
        # nothing of $STG. The player starts with every file of the new version in its place, and with the card that
        # installer completes it as it does any other (there is room: nothing else is waiting as NAME.new).
        odd=$((odd + 1)); x=$(tree | grep -v '/sys/\|/stage/\|/payload_[vfs][^/]*$\|/install_nowait$' | grep -vxF -f $T.new | head -n 3); [ -z "$x" ] || why="between the two renames, not of the new version: $x"
        x=$(cd $H && find . -name '*.new' ! -path './sys/*' | head -n 3); [ -z "$x" ] || why="$why, between the two renames, waiting: $x"
        act back; run late > /dev/null; good; restart; pstart ""; is_new && sys_good || why="$why, between the two renames, not completed with the card"
    fi
    [ $(fails) -le 2 ] && [ ! -f $T/data/.hibymod_safe ] || why="$why, safe mode"
    [ -z "$(left)" ] || why="$why, left: $(left | tr '\n' ' ')"
    [ -z "$why" ] || echo "moment $K: $why" >> $T/bads
done
chk "$n moments: the next start is still this installer's, and the version is a whole one (between the two renames of sys/, $odd: the firmware's one completes it with the card)" "[ $odd -le 1 ] && bads"
if [ -n "$once" ]; then
    asked; k=0; while [ $k -lt 6 ]; do pstart "$((N7 / 3)):cut"; restart; printf '%s\n1\ngo\n' $NV > $H/at_boot; k=$((k + 1)); done
    chk "one that always takes the player down ends in safe mode" "[ -f $T/data/.hibymod_safe ]"
fi
fi
cp $INST $T/rootbin/hibyos_install.sh

if [ -n "$once" ]; then
echo; echo "=== 38. no room while the player runs"
BD=$(ls /dev/loop0 /dev/sd? /dev/vd? 2>/dev/null | head -n 1); export HIBYOS_SDDEV=$BD
tight() { fresh; mkdir -p $H/fast; echo x > $H/fast/hiby_player; echo ${1:-3000} > $T/avail.fast; echo ${2:-900000} > $T/avail; tree > $T.oldf; }
tight; run late > /dev/null; rc=$?
chk "left for the next start (0: the player restarts), nothing changed, not a failure" "[ $rc = 0 ] && [ \"\$(sed -n 3p $H/at_boot)\" = go ] && tree | cmp -s - $T.oldf && [ ! -f $H/install_failed ] && [ ! -d $H/stage ]"
act pull; restart; run boot > /dev/null; act back
chk "the next start makes room (the quick copy of the player) and installs it" "is_new && [ ! -d $H/fast ] && [ ! -f $H/at_boot ] && ! grep -q 'uno en uno' $T/tmp/install.txt"
tight; run install > $T/out; rc=$?
chk "by hand or from the Internet: the same, and it says so" "[ $rc = 0 ] && grep -q 'reinicia' $T/tmp/install.txt $T/out && [ \"\$(sed -n 3p $H/at_boot)\" = go ] && [ \"\$(cat $H/payload_version)\" = $V ]"
tight; HIBYOS_PLAYER=0 run install > /dev/null; rc=$?
chk "from the recovery (no player yet): installed at once" "[ $rc = 0 ] && is_new && [ ! -d $H/fast ]"
tight 100 200; run late > /dev/null; act pull; restart; run boot > /dev/null; act back
chk "no room before the player either: refused, the version there was stays, and it says how much it needs" "tree | grep -v /fast/ | cmp -s - $T.old && grep -q '^room [0-9]' $H/install_failed && [ ! -d $H/stage ]"
run late > /dev/null; rc=$?; run late > /dev/null
chk "not tried again while there is no room" "[ $rc = 1 ] && [ \$(grep -c instalando $T/tmp/install.txt) = 1 ] && [ \$(grep -c 'KB libres: no se reintenta' $T/tmp/install.txt) = 1 ]"
echo 900000 > $T/avail; run late > /dev/null; rc=$?
chk "as soon as there is, it is installed" "[ $rc = 0 ] && is_new && [ ! -f $H/install_failed ]"
fresh; mkdir -p $T/tmp/install.lock; echo $$ > $T/tmp/install.lock/pid; run install > /dev/null; rc=$?; rm -rf $T/tmp/install.lock
chk "another installation is running: 5, nothing changed" "[ $rc = 5 ] && tree | cmp -s - $T.old"
fresh; printf 'x' >> $H/shell/hibywall; cp -a $PB/payload $T/pay.sv; put_payload; printf '%s\n1\ngo\n' $V > $H/at_boot; act pull; restart; run boot > /dev/null; act back
chk "the same version asked for again (a repair): it is done" "[ \"\$(cat $H/payload_version)\" = $V ] && cmp -s $SRC_SD/payload/bin/hibywall $H/shell/hibywall && [ ! -f $H/at_boot ]"
rm -rf $T/pay.sv; put_payload $PB
# the installer of the card, called by hand on a player with an older one in sys/
if [ -s $OLDI ]; then
    fresh; cp $OLDI $H/sys/hibyos_install.sh; echo "$(sha $OLDI)  hibyos_install.sh" > $H/sys/MANIFEST.sha256; sed 's/^# HIBYOS_SYS_REV=.*/# HIBYOS_SYS_REV=3/' $OLDI > $T/rootbin/hibyos_install.sh
    PATH=$T/bin:$PCPATH $SH $T/sd/ByOS/payload/sys/hibyos_install.sh install > /dev/null; rc=$?; cp $INST $T/rootbin/hibyos_install.sh
    chk "the card's installer called by hand does the job itself, not the older one that is installed" "[ $rc = 0 ] && is_new && [ ! -d $T/tmp/install.lock ] && ! ls $T/tmp | grep -q '^installer'"
fi
unset HIBYOS_SDDEV
fi
fi      # part E

if part F; then
echo; echo "=== 39. the internal memory fills up at any moment of an update (another program's file)"
fill_dev() { umount $T/data 2>/dev/null; rm -rf $T/data; mkdir $T/data; mount -t tmpfs -o size=${1}k tmpfs $T/data; }
if ! grep -q " $T/data " /proc/mounts && ! fill_dev 60000; then echo "  (skipped: it needs unshare -Urm)"
else
fresh() { act back; find $T/data -mindepth 1 -delete; rm -rf $T/tmp $T/under $T/usb $T/avail $T/nomount; cp -a $BASE/. $T/data/; mkdir $T/tmp; cp $T/mounts.base $T/mounts; sh $T/bin/sync; }
sed -i 's#^case \$1 in#case $1 in\n  fill) dd if=/dev/zero of='$T'/data/other.db bs=4k 2>/dev/null; exit 0 ;;#' $T/act.sh
put_payload $PB; fresh; stepped "" late; rc=$?; N8=$(steps); chk "the update itself ($N8 moments)" "[ $rc = 0 ] && is_new"
: > $T/bads; n=0; for K in $(seq 1 9 $((N8 - 140))) $(seq $((N8 - 139)) $N8); do      # (the last part, with everything copied, one by one)
    fresh; stepped "$K:fill" late; rc=$?; n=$((n + 1)); why=
    # nothing is missing, whatever happened
    [ -x $H/shell/hibyshell ] && [ -f $H/preload/hibymod_disp.so ] && [ -f $H/sys/hibyos_install.sh ] || why="programs missing"
    [ $rc != 0 ] || is_new || why="$why, says installed, and it is not"
    # (everything copied and no room for the last list: the version there is stays, and the rest waits in stage/)
    [ "$(cat $H/payload_version 2>/dev/null)" != $V ] || tree | grep -v '\.new$\|/stage/' | cmp -s - $T.old || why="$why, says it is the old version, and it is not"
    x=$(tree | grep -v '\.new$\|/stage/\|payload_version$\|payload_files\|payload_subs\|mirror.png$\|install_nowait$\|/theme/' | grep -vxF -f $T.old -f $T.new | head -n 3); [ -z "$x" ] || why="$why, neither old nor new: $x"
    # and with room again, the next start and the card put it right
    rm -f $T/data/other.db; act pull; restart; run boot > /dev/null; act back; [ "$(cat $H/payload_version 2>/dev/null)" = $NV ] || run install > /dev/null
    is_new && [ -z "$(left)" ] || why="$why, not right afterwards, left: $(left | tr '\n' ' ')"
    [ -z "$why" ] || echo "moment $K: $why" >> $T/bads
done
chk "$n moments: nothing is lost, and with room again it is finished" bads
umount $T/data 2>/dev/null; mkdir -p $T/data

echo; echo "=== 40. the memory of /tmp fills up at any moment of an update"
fresh() { act back; rm -rf $T/data $T/under $T/usb $T/avail $T/nomount; find $T/tmp -mindepth 1 -delete; cp -a $BASE $T/data; cp $T/mounts.base $T/mounts; sh $T/bin/sync; }
restart() { find $T/tmp -mindepth 1 -delete; restart_dev; grep "$T/sd " $T/mounts > $T/mounts.x; mv $T/mounts.x $T/mounts; }
sed -i 's#^  fill) .*#  fill) dd if=/dev/zero of='$T'/tmp/other bs=4k 2>/dev/null; exit 0 ;;#' $T/act.sh
rm -rf $T/tmp; mkdir $T/tmp; mount -t tmpfs -o size=4000k tmpfs $T/tmp
fresh; stepped "" late; rc=$?; N9=$(steps); chk "the update itself ($N9 moments)" "[ $rc = 0 ] && is_new"
: > $T/bads; n=0; same=0; for K in $(seq 1 $N9); do
    fresh; stepped "$K:fill" late; rc=$?; n=$((n + 1)); why=; rm -f $T/tmp/other
    [ $rc != 0 ] || is_new || why="says installed, and it is not"
    case "$(cat $H/payload_version 2>/dev/null)" in
      $V) tree | cmp -s - $T.old && [ -z "$(left)" ] && same=$((same + 1)) || why="$why, the old version is not as it was" ;;
      $NV) is_new && [ $rc = 0 ] || why="$why, exit $rc, and it is the new version" ;;
      *) [ -f $H/stage/ready ] || why="$why, not a whole version, and nothing to finish" ;;
    esac
    act pull; restart; run boot > /dev/null; act back; [ "$(cat $H/payload_version 2>/dev/null)" = $NV ] || run install > /dev/null
    is_new && [ -z "$(left)" ] || why="$why, not right afterwards, left: $(left | tr '\n' ' ')"
    [ -z "$why" ] || echo "moment $K: $why" >> $T/bads
done
chk "$n moments: the old version as it was ($same), or the new one whole, or finished at the next start" bads
umount $T/tmp 2>/dev/null; mkdir -p $T/tmp
fi
fi
act back; rm -rf $BASE $PB $SV $OLDI $T.old $T.new $T.oldf ${T}_step
fi
