#!/bin/bash
# recovery_sim.sh: the recovery's executor (os/recovery/recovery.sh) and the kernel start that calls it
# (os/kernel44/ramboot/byoskernel.sh) on the PC, over a made-up player: folders, card, key, watchdog, menu and
# installer are all stand-ins. Every way in, every choice, every way the menu can die, and the power cuts.
#
#   tests/recovery_sim.sh [NAME...]        all the cases (about 20 s), or only some
#
# Needs bash, coreutils and awk, no privileges; touches nothing outside its temporary folder.
set -u
REPO=$(cd "$(dirname "$0")/.." && pwd)
SH=${SIM_SH:-dash}; command -v ${SH%% *} >/dev/null || SH=sh
if [ "${1:-}" != --one ]; then
    W=$(mktemp -d /tmp/recsim.XXXXXX); trap 'rm -rf $W' EXIT
    mkdir -p $W/bin
    # ---------------------------------------------------------------- the commands of the player
    s() { cat > $W/bin/$1; chmod +x $W/bin/$1; }
    s sleep <<'E'
#!/bin/sh
exec /bin/sleep $(awk "BEGIN { t = $1 / 50; print t < 0.01 ? 0.01 : t }")
E
    s usleep <<'E'
#!/bin/sh
exec /bin/sleep 0.02
E
    s sync <<'E'
#!/bin/sh
exit 0
E
    s devmem <<'E'
#!/bin/sh
echo "devmem $*" >> $D/devmem.log
[ $# -gt 2 ] || cat $D/key
E
    s mount <<'E'
#!/bin/sh
echo "mount $*" >> $D/mount.log
for a; do last=$a; done
case "$*" in *remount*) exit 0 ;; esac
[ ! -f $D/no_card ] && [ ! -L $D/sd ] || exit 1
rm -rf $D/sd; ln -s $D/card $D/sd; echo "/dev/mmcblk0 /usr/data/mnt/sd_0 exfat rw 0 0" >> $D/mounts
E
    s umount <<'E'
#!/bin/sh
echo "umount $*" >> $D/mount.log
[ -L $D/sd ] || exit 1
rm -f $D/sd; mkdir $D/sd; grep -v sd_0 $D/mounts > $D/mounts.n; mv $D/mounts.n $D/mounts
E
    s insmod <<'E'
#!/bin/sh
echo "$*" >> $D/insmod.log
for a; do case "$a" in image=*) sha256sum < "${a#image=}" | cut -d' ' -f1 >> $D/insmod.sha ;; esac; done
[ ! -f $D/refuse ] || exit 1
echo jump >> $D/events; kill -9 $PPID; sleep 5
E
    s pidof <<'E'
#!/bin/sh
[ -f $D/run/$1 ] && echo 4242
E
    s killall <<'E'
#!/bin/sh
for a; do rm -f $D/run/$a; echo "killall $a" >> $D/events; done
[ "$1" != hibyboot ] || rm -f $D/anim/hibyos_boot
E
    s ps <<'E'
#!/bin/sh
cat $D/ps 2>/dev/null
E
    # $D/corrupt: a pattern of the target; that copy comes out wrong
    s cp <<'E'
#!/bin/sh
/bin/cp "$@" || exit 1
for a; do last=$a; done
p=$(cat $D/corrupt 2>/dev/null); [ -z "$p" ] || case "$last" in $p) echo x >> "$last" ;; esac
exit 0
E
    s dmesg <<'E'
#!/bin/sh
echo "byos_ramboot: bad image"
E
    s df <<'E'
#!/bin/sh
echo "Filesystem 1K-blocks Used Available Use% Mounted"
f=$(cat $D/free); [ -f $D/ud/hibymod/kernel/xImage ] || f=$((f + $(cat $D/kbig)))
echo "ubi1:usrdata 36700 0 $f 50% /usr/data"
E
    # the guard restarts the player: everything that runs dies, what was in RAM is gone at the next "boot"
    s hibyguard <<'E'
#!/bin/sh
echo "guard $*" >> $D/events
[ -f $D/guard_dead ] && exit 0
echo restart >> $D/events; kill -9 $PPID
E
    s hibyboot <<'E'
#!/bin/sh
echo "hibyboot started" >> $D/events
E
    s hibymod_adb.sh <<'E'
#!/bin/sh
echo "adb $*" >> $D/events; echo usb > $D/data/.hibymod_adbmode; mkdir -p $D/sys/kernel/config/usb_gadget/android0/configs/c.1/ffs.adb
E
    # The menu: one line of $D/plan per run. "wait " before it: once the card has been read, as a person would.
    s byosrecovery <<'E'
#!/bin/sh
m=$1; T=$3
if [ $m = progress ]; then
    i=0; while [ $i -lt 600 ]; do
        echo "$i 0" > $T/recovery.beat
        if grep -q '^end ' $T/recovery.prog 2>/dev/null; then
            tr '\n' ';' < $T/recovery.prog >> $D/progress; echo >> $D/progress
            if grep -q '^end restart' $T/recovery.prog; then echo restart; else echo menu; fi > $T/recovery.dec
            exit 0
        fi
        i=$((i + 1)); /bin/sleep 0.02
    done; exit 9
fi
[ $m = menu ] || exit 0
n=$(($(cat $D/runs 2>/dev/null || echo 0) + 1)); echo $n > $D/runs
l=$(sed -n "${n}p" $D/plan); [ -n "$l" ] || l="idle timeout"
case "$l" in wait\ *) l=${l#wait }; i=0; while [ $i -lt 200 ] && [ ! -f $T/rec.scanned ]; do i=$((i + 1)); echo "$i 0" > $T/recovery.beat; /bin/sleep 0.02; done; /bin/sleep 0.1 ;; esac
for f in state kernels roms clean log; do cp $T/recovery.$f $D/$f.$n 2>/dev/null; done
echo "$*" >> $D/args
# what the firmware's own start tasks would find: somebody alive holds the installer's lock
p=$(cat $T/install.lock/pid 2>/dev/null); [ -n "$p" ] && kill -0 $p 2>/dev/null || echo "NO LOCK at run $n" >> $D/bad
[ -f $T/recovery_open ] || echo "NO recovery_open at run $n" >> $D/bad
case "$l" in
crash) kill -SEGV $$ ;;
hang) echo "1 0" > $T/recovery.beat; exec /bin/sleep 60 ;;
none) exit 0 ;;
code\ *) exit ${l#code } ;;
cut) echo cut >> $D/events; pkill -9 -f "$D/ud/hibymod" ;;               # the power goes: everything dies
killed) kill -9 $PPID; exit 0 ;;                                          # only the script does
dies\ *) echo "${l#dies }" > $T/recovery.dec; exit 5 ;;                   # with a decision written
*) echo "$l" > $T/recovery.dec.new; mv $T/recovery.dec.new $T/recovery.dec ;;
esac
E
    s hibyos_install.sh <<'E'
#!/bin/sh
# HIBYOS_SYS_REV=8
T=$REC_TMP; HM=$HIBYOS_HM; P=$BYOSK_SD/ByOS/payload
p=$(cat $T/install.lock/pid 2>/dev/null)
[ $1 = status ] || [ -z "$p" ] || ! kill -0 $p 2>/dev/null || { echo "otra instalacion en curso" >> $T/install.txt; exit 1; }
v=$(cat $P/VERSION 2>/dev/null); echo "installer $1 $v" >> $D/events
[ ! -f $REC_DIR/rom.journal ] || echo "journal $(cat $REC_DIR/rom.journal)" >> $D/events
case $1 in
install) if [ -f $P/FAILS ]; then echo "x ERROR: no se pudo copiar shell/hibyshell" >> $T/install.txt; echo half > $HM/payload_version; echo $v > $HM/install_failed; exit 1; fi
         echo $v > $HM/payload_version; rm -f $HM/install_failed ;;
verify)  if [ -f $P/DIFFERS ]; then echo "x verify: $v: 3 de 368 ficheros no coinciden" >> $T/install.txt; exit 1; fi
         [ "$v" = "$(cat $HM/payload_version)" ] || exit 2
         echo "x verify: $v: los 368 ficheros coinciden con la SD" >> $T/install.txt ;;
status)  echo "installed: $(cat $HM/payload_version)" ;;
esac
exit 0
E
    list=$*; [ -n "$list" ] || list=$(sed -n 's/^t_\([a-z0-9_]*\)().*/\1/p' "$0")
    t0=$(date +%s)
    for c in $list; do echo $c; done | xargs -P ${SIM_JOBS:-8} -I{} env SIM_W=$W bash "$0" --one {} > $W/out 2>&1
    grep -v '^ok ' $W/out
    n=$(grep -c '^ok ' $W/out); f=$(grep -c '^FAIL' $W/out); e=$(grep -c '^done' $W/out)
    echo "recovery_sim: $n checks ok, $f failed, $e of $(echo $list | wc -w) cases, $(($(date +%s) - t0)) s (shell: $SH)"
    [ $f = 0 ] && [ $e = $(echo $list | wc -w) ] && { echo "RECOVERY SIM OK"; exit 0; }
    echo "RECOVERY SIM FAILED"; exit 1
fi

# ==================================================================== one case, in its own folder
CASE=$2; W=$SIM_W; export D=$W/$CASE; mkdir -p $D
export PATH=$W/bin:$PATH
K=$D/ud/hibymod/kernel; R=$D/ud/hibymod/recovery; HM=$D/ud/hibymod; T=$D/tmp/hibymod; F=$D/data; C=$D/card; L=$HM/shell/launcher.conf
export BYOSK_DIR=$K BYOSK_SD=$D/sd BYOSK_FLAGS=$F HIBYOS_HM=$HM REC_DIR=$R REC_TMP=$T REC_SYS=$D/sys REC_MOUNTS=$D/mounts \
       REC_BUDDY=$D/buddy REC_VM=$D/vm REC_ANIM=$D/anim REC_SDDEV=$(ls /dev/loop0 /dev/sda /dev/ram0 2>/dev/null | head -n 1) REC_DATA=$D/ud \
       REC_GUARD=$HM/shell/hibyguard REC_HIBYBOOT=$W/bin/hibyboot REC_ADBSH=$W/bin/hibymod_adb.sh REC_CMDLINE=$D/cmdline \
       REC_TICK=2 REC_ADB_STEP=2 REC_RESTART_WAIT=20
sha() { sha256sum < "$1" | cut -d' ' -f1; }
mkdir -p $K $R $HM/shell $HM/sys $F $C/ByOS/kernel $C/hibymod $D/sd $D/run $D/anim $D/vm $D/sys/class/power_supply/battery $D/sys/class/power_supply/usb $D/sys/block
echo 0x00000000 > $D/key; : > $D/mounts; echo 6800 > $D/free; echo 3700 > $D/kbig
echo "Node 0, zone   Normal    10 9 8 7 6 5 4 3 2 1 1 1" > $D/buddy
echo "console=ttyS2,3000000n8 root=/dev/ubi0" > $D/cmdline
echo 77 > $D/sys/class/power_supply/battery/capacity; echo 1 > $D/sys/class/power_supply/usb/online
head -c 90000 /dev/urandom > $D/A; head -c 90100 /dev/urandom > $D/B; head -c 90200 /dev/urandom > $D/X; head -c 500 /dev/urandom > $D/U
SA=$(sha $D/A); SB=$(sha $D/B); SX=$(sha $D/X)
cp $REPO/os/kernel44/ramboot/byoskernel.sh $K/; cp $D/A $K/xImage; echo module > $K/byos_ramboot.ko
printf '%s  byos_ramboot.ko\n%s  xImage\n' $(sha $K/byos_ramboot.ko) $SA > $K/SHA256SUMS
printf 'k-a %s dl\nk-b %s dl\nk-x %s dl\n' $SA $SB $SX > $K/images; echo "k-b $SB" > $K/prev; : > $K/enabled
cp $D/B $C/ByOS/kernel/xImage; cp $D/X $C/ByOS/kernel/k-x.xImage; cp $D/U $C/ByOS/kernel/other.xImage
cp $REPO/os/recovery/recovery.sh $W/bin/byosrecovery $R/; echo test > $R/VERSION
( cd $R && sha256sum byosrecovery recovery.sh > SHA256SUMS )
cp $W/bin/hibyos_install.sh $HM/sys/; cp $W/bin/hibyguard $HM/shell/; echo 1.2.8 > $HM/payload_version
payload() { mkdir -p $C/$1/sys; echo $2 > $C/$1/VERSION; echo "# HIBYOS_SYS_REV=$3" > $C/$1/sys/hibyos_install.sh; ( cd $C/$1 && md5sum VERSION sys/hibyos_install.sh > MANIFEST.md5 ); }
payload ByOS/payload 1.2.8 8; payload ByOS/payload.1.2.7 1.2.7 7; payload ByOS/ota/previous/payload 1.2.6 5
printf 'lang es\norder a b c\nicon a 1\nwall 3\nthing 5\n' > $L
echo usb > $F/.hibymod_adbmode; : > $F/.hibymod_adbusb_ok; echo 0 > $F/.hibymod_bootfail; : > $D/plan

# one start of the player on HiBy's kernel: RC of byoskernel.sh, and $D/events with what happened
boot()
{
    rm -rf $D/tmp $D/anim; mkdir -p $D/tmp $D/anim $D/run; : > $D/events; rm -f $D/runs $D/insmod.log $D/insmod.sha $D/progress $D/args $D/mount.log $D/*.[0-9] $D/bad
    [ ! -L $D/sd ] || umount x; : > $D/mount.log; rm -rf $D/sys/kernel; rm -f $D/run/*
    echo "$(($(cat $F/.hibymod_bootfail) + 1))" > $F/.hibymod_bootfail
    : > $D/run/hibyboot; : > $D/anim/hibyos_boot
    { timeout -k 1 60 $SH $K/byoskernel.sh boot </dev/null; } 2>$D/err; RC=$?
    if jumped && ! grep -q byosk= $D/insmod.log; then TRIES=$(cat $K/tries); rm -f $K/tries; fi         # the usual kernel came up, and was confirmed
}
# the same, on the kernel that the last start left running
boot_new() { rm -rf $D/tmp; mkdir -p $D/tmp $D/sys/block/zram0; echo "$(cat $D/cmdline) $1" > $D/cmdline.n; REC_CMDLINE=$D/cmdline.n $SH $K/byoskernel.sh boot </dev/null >/dev/null 2>&1; }
ok() { if eval "$2"; then echo "ok   $CASE: $1"; else echo "FAIL $CASE: $1"; echo "     $2"; FAILED=1; fi; }
has() { grep -q -- "$2" $D/$1 2>/dev/null; }                   # FILE TEXT
st() { sed -n "s/^$1=//p" $D/state.${2:-1} 2>/dev/null | head -n 1; }
bf() { cat $F/.hibymod_bootfail; }
FAILED=0
jumped() { has events '^jump$'; }
usual() { ok "the usual kernel starts" 'jumped && [ "$(tail -n 1 $D/insmod.sha)" = '${1:-$SA}' ] && ! grep -q byosk= $D/insmod.log'; }
stays() { ok "HiBy's kernel stays, start goes on" '! jumped && [ $RC = 0 ] && ! has events "^restart$"'; }
# what must hold after any session that let the start go on
clean() { ok "nothing left behind: card, lock, marks" '[ ! -L $D/sd ] && [ ! -d $T/install.lock ] && [ ! -f $R/open ] && [ ! -f $T/recovery_open ] && [ ! -s $D/bad ]'
          i=0; while [ $i -lt 60 ] && pgrep -f "$D/ud/hibymod/recovery" >/dev/null; do /bin/sleep 0.2; i=$((i + 1)); done      # (the watch for ADB lasts a while)
          ok "no process left behind" '! pgrep -f "$D/ud/hibymod/recovery" >/dev/null'; }
once() { $SH $R/recovery.sh arm "$@" >/dev/null; }

t_none()            # no reason: not one byte written, no card touched
{
    b=$(cd $D && find ud data card -type f -exec sha256sum {} + | sort); m=$(cd $D && find ud data card -newer $D/plan | sort)
    mkdir -p $D/tmp; $SH $R/recovery.sh gate; ok "exit 0" "[ $? = 0 ]"
    ok "nothing written" '[ "$b" = "$(cd $D && find ud data card -type f -exec sha256sum {} + | sort)" ] && [ ! -s $D/mount.log ] && [ ! -f $D/runs ]'
    boot; usual; ok "counter: the start that only chains does not count" '[ $(bf) = 0 ]'
}
t_key_boot()
{
    echo 0x10000000 > $D/key; echo "wait boot" > $D/plan; boot
    ok "opened by the key" '[ "$(st reason)" = key ] && [ "$(st idle)" = 60 ] && [ "$(st default)" = hiby ]'
    ok "the card was read" '[ "$(st card)" = 1 ] && [ "$(st kernel_hash)" = ok ] && [ "$(st prev_kernel)" = k-b ]'
    ok "state of the player" '[ "$(st rom)" = 1.2.8 ] && [ "$(st battery)" = 77 ] && [ "$(st usb)" = 1 ] && [ "$(st free_kb)" = 6800 ] && [ "$(st chain)" = on ] && [ "$(st kernel)" = k-a ]'
    ok "kernels: internal, two of the card, one unknown" '[ "$(cut -d"|" -f1,2,4 $D/kernels.1 | sort | tr "\n" " ")" = "k-a|int|ok k-b|sd|ok k-x|sd|ok other|sd|unauth " ]'
    ok "versions on the card" '[ "$(cut -d"|" -f1,2,4,5 $D/roms.1 | tr "\n" " ")" = "1.2.8|ByOS/payload|8|installed 1.2.7|ByOS/payload.1.2.7|7|available 1.2.6|ByOS/ota/previous/payload|5|available " ]'
    ok "the animation was stopped" 'has events "killall hibyboot"'
    usual; clean; ok "the key is not asked twice" '! grep -q "previous-song key held" $K/log'
    ok "ADB mode kept, and marked for the next kernel" '[ "$(cat $F/.hibymod_adbmode)" = usb ] && [ -f $F/.hibymod_adbkeep ]'
}
t_key_idle()        # nobody chooses after the key: HiBy's kernel, and the player starts as always
{
    echo 0x10000000 > $D/key; echo "idle timeout" > $D/plan; boot; stays; clean
    ok "the start counts again" '[ $(bf) = 1 ]'
    ok "the animation is back" 'has events "hibyboot started"'
    ok "the chain is still on" '[ -f $K/enabled ] && [ ! -f $K/tries ]'
}
t_key_hiby() { echo 0x10000000 > $D/key; echo "hiby-kernel" > $D/plan; boot; stays; clean; echo 0x00000000 > $D/key; boot; usual; }
t_key_menu_absent() # the recovery is not there or is damaged: the key means what it always did
{
    echo 0x10000000 > $D/key; echo x >> $R/byosrecovery; boot; stays; ok "no menu" '[ ! -f $D/runs ]'
    rm -rf $R; boot; stays; ok "log line of the key" 'grep -q "previous-song key held" $K/log'
    echo 0x00000000 > $D/key; boot; usual
}
t_once()
{
    once idle=5 max=20 default=boot screen=kernel; ok "armed" '[ -f $R/once ]'; echo "idle timeout" > $D/plan; boot
    ok "options reach the menu" '[ "$(st reason)" = once ] && [ "$(st idle)" = 5 ] && [ "$(st max)" = 20 ] && [ "$(st default)" = boot ] && [ "$(st screen)" = kernel ]'
    usual; clean; boot; ok "only once" '[ ! -f $D/runs ]'
}
t_once_hiby() { once default=hiby; boot; stays; clean; }
t_once_script()
{
    mkdir -p $R/test; echo "key play" > $R/test/a.1; once script=a shots=1 dry=1; printf 'action forget\nboot\n' > $D/plan; echo 2 > $K/tries; boot
    ok "scripts: one file per run" '[ "$(sed -n 1p $D/args)" = "menu --tmp $T --keys $R/test/a.1 --shots $T/shots" ] && [ "$(sed -n 2p $D/args)" = "menu --tmp $T --shots $T/shots" ]'
    ok "dry run: nothing changed, and it is said" '[ "$(cat $K/tries)" = 2 ] && [ "$(st dry)" = 1 ] && [ "$(st note 2)" = "Simulacro: forget|Dry run: forget" ]'
}
t_auto()            # two starts of the ByOS kernel that were not confirmed: the menu opens by itself, once
{
    echo 2 > $K/tries; boot; ok "opens by itself on the kernel page" '[ "$(st reason)" = auto ] && [ "$(st screen)" = kernel ] && [ "$(st chain)" = dormant ]'
    stays; clean; boot; ok "not again" '[ ! -f $D/runs ]'; stays
    rm -f $K/tries; boot; usual; ok "forgotten when the kernel starts again" '[ ! -f $R/auto_shown ]'
    echo 2 > $K/tries; boot; ok "a new row of failures opens it again" '[ -f $D/runs ]'
}
t_forget() { echo 2 > $K/tries; printf 'action forget\nboot\n' > $D/plan; boot; ok "said" 'st note 2 | grep -q "^Fallos olvidados"'; usual; }
t_off_no_auto() { rm -f $K/enabled; echo 2 > $K/tries; boot; ok "kernel turned off: no menu by itself" '[ ! -f $D/runs ]'; stays; }
t_crash()           # the menu dies twice: the start goes on; after two sessions like that it opens only with the key
{
    once default=boot; printf 'crash\ncrash\n' > $D/plan; boot; ok "two tries" '[ "$(cat $D/runs)" = 2 ]'; usual; clean; ok "counted" '[ "$(cat $R/unclean)" = 1 ]'
    once default=boot; boot; ok "second session" '[ "$(cat $R/unclean)" = 2 ]'; usual
    once default=boot; boot; ok "breaker: not opened" '[ ! -f $D/runs ]'; usual
    echo 0x10000000 > $D/key; echo boot > $D/plan; boot; ok "with the key it does" '[ -f $D/runs ]'; usual; ok "a good session clears it" '[ ! -f $R/unclean ]'
}
t_crash_once()      { once default=hiby; printf 'crash\nwait boot\n' > $D/plan; boot; usual; clean; ok "one crash is not a bad session" '[ ! -f $R/unclean ]'; }
t_hang()
{
    once default=boot; printf 'hang\nhang\n' > $D/plan; b=$(date +%s); boot; ok "noticed by its heartbeat, long before the limit" '[ $(($(date +%s) - b)) -lt 12 ]'
    usual; clean; ok "counted" '[ "$(cat $R/unclean)" = 1 ]'
}
t_no_decision()     { once default=boot; printf 'none\ncode 6\n' > $D/plan; boot; usual; clean; once default=boot; printf 'dies hiby-kernel\ndies action hiby-always on\n' > $D/plan; boot; usual; clean; }
t_script_dies()     # recovery.sh itself is killed with the menu open: byoskernel.sh goes on and puts things in order
{
    once default=hiby; echo "wait killed" > $D/plan; boot; usual; ok "card, lock and marks" '[ ! -L $D/sd ] && [ ! -d $T/install.lock ] && [ ! -f $T/recovery_open ]'; ok "said" 'grep -q "ended with code 137: ignored" $K/log'
}
t_no_screen()       { once default=boot; echo "code 3" > $D/plan; boot; ok "no second try without a screen" '[ "$(cat $D/runs)" = 1 ]'; usual; clean; }
t_stuck()           # the key never comes up: after two sessions it is ignored, until it is seen released
{
    echo 0x10000000 > $D/key; echo "idle stuck" > $D/plan; boot; stays; boot; stays; ok "two" '[ "$(cat $R/stuck)" = 2 ]'
    boot; ok "ignored" '[ ! -f $D/runs ]'; stays; ok "said" 'grep -q "seems stuck" $R/log'
    echo 0x00000000 > $D/key; boot; ok "released: forgotten" '[ ! -f $R/stuck ]'; usual
}
t_power_cut()       # switched off with the menu open
{
    once default=boot; echo cut > $D/plan; boot; ok "the start was off the counter" '[ $(bf) = 0 ] && ! jumped && [ -f $R/open ]'
    for i in 2 3 4; do once default=boot; boot; done; ok "four in a row" '[ "$(cat $R/resets)" = 3 ]'
    once default=boot; boot; ok "not opened any more" '[ ! -f $D/runs ] && [ "$(cat $R/resets)" = 4 ]'; usual
    $SH $R/recovery.sh rearm >/dev/null; once default=boot; echo boot > $D/plan; boot; ok "rearm" '[ -f $D/runs ]'; usual
}
t_safe()            { : > $F/.hibymod_safe; once; echo 0x10000000 > $D/key; boot; ok "never in safe mode" '[ ! -f $D/runs ]'; stays; }
t_no_card()
{
    : > $D/no_card; echo 0x10000000 > $D/key; printf 'wait action savelog\naction verify\naction kprev k-b\naction rinstall ByOS/payload.1.2.7\nboot\n' > $D/plan; boot
    ok "said" '[ "$(st card)" = 0 ] && [ ! -s $D/roms.1 ] && [ -z "$(st prev_kernel)" ]'
    ok "every action that needs it ends well" '[ "$(cat $D/runs)" = 5 ] && [ "$(grep -c "end fail" $D/progress)" = 4 ]'
    ok "nothing changed" '[ "$(sha $K/xImage)" = $SA ] && [ "$(cat $HM/payload_version)" = 1.2.8 ]'; usual; clean
}
t_zram()
{
    once; printf 'action zram 32\naction zram 99\naction zram 0\nboot\n' > $D/plan; boot
    ok "written, and a size that is not in the list is not" '[ "$(st zram_mb 1)" = 24 ] && [ "$(st zram_mb 2)" = 32 ] && [ "$(st zram_mb 3)" = 32 ] && [ "$(st zram_mb 4)" = 0 ] && [ "$(cat $K/zram.conf)" = size_mb=0 ]'
    ok "said once" 'st note 2 | grep -q "32 MB" && [ -z "$(st note 3)" ]'; usual
}
t_hiby_always()     { once; printf 'action hiby-always on\nboot\n' > $D/plan; boot; stays; boot; stays; once; printf 'action hiby-always off\nboot\n' > $D/plan; boot; usual; }
t_layout()
{
    once; printf 'action layout\nboot\n' > $D/plan; boot
    ok "only the layout goes" '[ "$(cat $L)" = "$(printf "lang es\nthing 5")" ]'; ok "with a copy" 'grep -q "^order a b c" $L.recovery-bak'; ok "the view ended well" 'has progress "end ok"'
    rm -f $L; once; boot; ok "no layout: said" 'has progress "end fail No hay un"'
}
t_clean()
{
    mkdir -p $HM/shell/cache $HM/keep; head -c 9000 /dev/zero > $HM/shell/cache/a; head -c 9000 /dev/zero > $K/grab.bin; ln -s $HM/keep $HM/cache; echo x > $HM/keep/x
    once; printf 'action clean\nboot\n' > $D/plan; boot
    ok "listed with its size" 'grep -q "|Cachés de ByOS|ByOS caches$" $D/clean.1 && grep -q "Volcados" $D/clean.1 && [ $(wc -l < $D/clean.1) = 2 ]'
    ok "deleted, a link is not followed" '[ ! -e $HM/shell/cache ] && [ ! -e $K/grab.bin ] && [ -f $HM/keep/x ] && [ -f $K/xImage ]'
}
t_verify()
{
    once; printf 'action verify\naction verify\nboot\n' > $D/plan; boot
    ok "verified" 'has progress "end ok 368" && [ "$(cat $HM/verified)" = 1.2.8 ] && [ "$(st rom_verified 2)" = 1 ]'; usual; clean
    : > $C/ByOS/payload/DIFFERS; once; boot; ok "differences are said" 'has progress "Ficheros distintos: 3 de 368"'
    rm $C/ByOS/payload/DIFFERS; echo 1.2.9 > $C/ByOS/payload/VERSION; once; boot; ok "another version on the card" 'has progress "end fail Ahora no se puede"'
}
t_savelog()
{
    once; printf 'wait action savelog\nboot\n' > $D/plan; boot; f=$C/ByOS/logs/recovery.txt
    ok "written on the card" 'has progress "end ok" && grep -q "^== kernel" $f && grep -q "installed: 1.2.8" $f && grep -q "chain: on" $f'
    ok "no kernel log in it (it holds names of networks)" '! grep -qi "dmesg\|ssid" $f'
}
t_kprev()           # the previous kernel back, and the one in use kept on the card
{
    once; printf 'action kprev k-b\nwait boot\n' > $D/plan; boot
    ok "changed" '[ "$(sha $K/xImage)" = $SB ] && grep -q "^$SB  xImage" $K/SHA256SUMS && [ "$(cat $K/prev)" = "k-a $SA" ] && [ $(grep -c . $K/SHA256SUMS) = 2 ]'
    ok "the old one is on the card" '[ "$(sha $C/ByOS/kernel/k-a.xImage)" = $SA ]'
    ok "the menu shows it" '[ "$(st kernel 2)" = k-b ] && [ "$(st kernel_hash 2)" = ok ] && [ "$(st prev_kernel 2)" = k-a ] && grep -q "^k-b|int|" $D/kernels.2 && grep -q "^k-a|sd|" $D/kernels.2'
    usual $SB; once; printf 'action kprev k-a\nboot\n' > $D/plan; boot; usual $SA; ok "and back again" '[ "$(cat $K/prev)" = "k-b $SB" ]'
}
t_kprev_little_space()
{
    echo 900 > $D/free; echo 100 > $D/kbig; echo 850 > $D/free; once; printf 'action kprev k-b\nboot\n' > $D/plan; boot
    ok "no room for two: the old one goes first" 'has progress "end ok k-b" || has progress "end fail"'; ok "never without a good image" '[ "$(sha $K/xImage)" = "$(awk "\$2 == \"xImage\" { print \$1 }" $K/SHA256SUMS)" ]'
}
t_kprev_card_gone()
{
    rm -f $C/ByOS/kernel/xImage; once; printf 'action kprev k-b\nboot\n' > $D/plan; boot; ok "said" 'has progress "no está en la tarjeta"'; usual
    chmod 555 $C/ByOS/kernel; cp $D/B $C/ByOS/b 2>/dev/null; chmod 755 $C/ByOS/kernel; cp $D/B $C/ByOS/kernel/xImage
    if [ "$(id -u)" != 0 ]; then chmod 555 $C/ByOS/kernel; once; boot; chmod 755 $C/ByOS/kernel; ok "the current kernel cannot be kept: nothing changes" '[ "$(sha $K/xImage)" = $SA ] && has progress "no se ha podido guardar"'; usual; fi
}
t_bad_copy()        # what was written is read back: a copy that went wrong is never used
{
    once; echo '*kernel/xImage.new' > $D/corrupt; printf 'action kprev k-b\nboot\n' > $D/plan; boot
    ok "to internal storage" 'has progress "la copia ha salido mal" && [ "$(sha $K/xImage)" = $SA ] && [ ! -e $K/xImage.new ]'; usual
    rm $C/ByOS/kernel/k-a.xImage; once; echo '*k-a.xImage.new' > $D/corrupt; boot; ok "to the card" 'has progress "no se ha podido guardar" && [ "$(sha $K/xImage)" = $SA ] && [ -z "$(ls $C/ByOS/kernel | grep k-a)" ]'; usual
    once; echo '*trial.xImage' > $D/corrupt; printf 'action ktrial k-x\nboot\n' > $D/plan; boot; ok "to RAM, for a trial" 'has progress "no se lee bien" && [ ! -f $K/trial_last ] && ! has insmod.log "byosk="'; usual
}
t_kernel_cut()      # power cuts inside the change of kernel
{
    cp $D/B $K/xImage.new; { sed '$d' $K/SHA256SUMS; echo "$SB  xImage"; } > $K/SHA256SUMS.new; echo "k-a $SA" > $K/prev.new; cp $K/SHA256SUMS $D/sums
    boot; usual $SA; ok "before the first rename: as it was" '[ ! -f $K/xImage.new ] && [ ! -f $K/SHA256SUMS.new ] && cmp -s $K/SHA256SUMS $D/sums'
    cp $D/B $K/xImage; { sed '$d' $D/sums; echo "$SB  xImage"; } > $K/SHA256SUMS.new; echo "k-a $SA" > $K/prev.new
    boot; usual $SB; ok "after it: completed" '[ "$(cat $K/prev)" = "k-a $SA" ] && [ ! -f $K/SHA256SUMS.new ]'
    { sed '$d' $D/sums; echo "$SB  xImage"; } > $K/SHA256SUMS; echo "k-b $SB" > $K/prev; echo "k-a $SA" > $K/prev.new; boot; usual $SB
}
t_trial_ok()        # a kernel for three minutes; the usual one is not touched
{
    once; echo "wait action ktrial k-x" > $D/plan; boot
    ok "started with its label and its deadline" 'jumped && [ "$(cat $D/insmod.sha)" = $SX ] && has insmod.log "byosk=k-x,t byos_deadline=180" && has insmod.log "root=/dev/ubi0"'
    ok "nothing of the usual kernel changed" '[ "$(sha $K/xImage)" = $SA ] && [ ! -f $K/tries ] && [ -f $K/enabled ]'
    ok "announced" '[ "$(cat $K/trial_last)" = "k-x $SX started 0" ]'; ok "the start does not count" '[ $(bf) = 0 ]'; ok "the card was given back" '[ ! -L $D/sd ]'
    echo 1 > $F/.hibymod_bootfail; echo 0 > $K/zram.conf; echo size_mb=0 > $K/zram.conf; : > $D/run/hiby_player; : > $D/devmem.log; boot_new "byosk=k-x,t byos_deadline=180"
    i=0; while [ $i -lt 100 ] && ! has devmem.log "0x10002004 32 1"; do /bin/sleep 0.1; i=$((i + 1)); done
    ok "good" '[ "$(cat $K/trial_last)" = "k-x $SX ok 0" ]'; ok "off the counter there too" '[ $(bf) = 0 ]'; ok "it restarts by itself" 'has devmem.log "0x10002004 32 1"'
    rm -rf $D/sys/block/zram0; : > $D/plan; boot; ok "the menu says it" '[ "$(st reason)" = trial ] && [ "$(st screen)" = trial-result ] && [ "$(st trial_result)" = ok ] && [ "$(st trial_label)" = k-x ] && [ "$(st default)" = boot ]'
    ok "noted for the list" 'grep -q "^k-x|sd|.*|ok|dl|ok$" $D/kernels.1 || [ "$(cat $K/trials)" = "k-x $SX ok" ]'; usual; clean
    boot; ok "once" '[ ! -f $D/runs ]'
    once; printf 'wait action kalways k-x\nboot\n' > $D/plan; boot; ok "after a good trial it can be the usual one" '[ "$(sha $K/xImage)" = $SX ]'; usual $SX
}
t_trial_promote()   # "always use this one" of an image never tried: trial first
{
    once; echo "wait action kalways k-x" > $D/plan; boot; ok "a trial first" 'has insmod.log "byosk=k-x,t" && [ "$(sha $K/xImage)" = $SA ] && [ "$(cat $K/promote)" = "k-x $SX" ]'
    echo "k-x $SX ok 0" > $K/trial_last; : > $D/plan; boot; ok "good: it is the usual one" '[ "$(sha $K/xImage)" = $SX ] && [ ! -f $K/promote ] && [ "$(cat $K/prev)" = "k-a $SA" ]'; usual $SX
}
t_trial_bad()
{
    once; echo "wait action kalways k-x" > $D/plan; boot; : > $D/plan; boot      # it never came up: HiBy's kernel again
    ok "not confirmed" '[ "$(st trial_result)" = unconfirmed ] && [ "$(cat $K/trial_last)" = "k-x $SX unconfirmed 1" ]'
    ok "not promoted" '[ "$(sha $K/xImage)" = $SA ] && [ ! -f $K/promote ]'; usual
}
t_trial_refused()
{
    once; echo "wait action ktrial k-x" > $D/plan; : > $D/refuse; boot
    ok "the module refuses it: the menu says so in the same start" '[ "$(st trial_result 2)" = refused ] && [ "$(st reason 2)" = trial ]'
    ok "nothing left in RAM, start counted" '[ ! -f $T/trial.xImage ] && [ $(bf) = 1 ]'; ok "HiBy keeps running" '[ $RC = 0 ]'
}
t_trial_not_allowed()
{
    sed -i "s/^k-x .*/k-x $SX -/" $K/images; once; printf 'wait action ktrial k-x\naction ktrial other\n' > $D/plan; boot
    ok "without the deadline, or unknown: no" '[ "$(grep -c "end fail" $D/progress)" = 2 ] && [ ! -f $K/trial_last ] && [ ! -f $T/trial.xImage ]'
    once; echo "action ktrial k-b" > $D/plan; echo x >> $K/byos_ramboot.ko; boot; ok "with a damaged loader: no" '[ "$(grep -c "end fail" $D/progress)" = 1 ] && [ ! -f $K/trial_last ] && [ ! -s $D/insmod.log ]'; stays
}
t_rom_install()     # another version: the folders of the card change places, and the player restarts
{
    once; echo "wait action rinstall ByOS/payload.1.2.7" > $D/plan; boot
    ok "with a journal for a power cut" 'has events "^journal 1.2.7|ByOS/payload.1.2.7|1.2.8|ByOS/payload.1.2.8$"'
    ok "installed" '[ "$(cat $HM/payload_version)" = 1.2.7 ] && [ "$(cat $HM/verified)" = 1.2.7 ] && has progress "end restart ByOS 1.2.7 instalado"'
    ok "the card says the same" '[ "$(cat $C/ByOS/payload/VERSION)" = 1.2.7 ] && [ "$(cat $C/ByOS/payload.1.2.8/VERSION)" = 1.2.8 ] && [ ! -e $C/ByOS/payload.1.2.7 ]'
    ok "restarted, off the counter" 'has events "^restart$" && [ $(bf) = 0 ] && [ ! -f $R/open ] && [ ! -f $R/rom.journal ]'
    : > $D/plan; boot; ok "the next start is a normal one" '[ ! -f $D/runs ]'; usual
    once; echo "wait action rinstall ByOS/payload.1.2.8" > $D/plan; boot; ok "and back" '[ "$(cat $HM/payload_version)" = 1.2.8 ] && [ "$(cat $C/ByOS/payload.1.2.7/VERSION)" = 1.2.7 ]'
}
t_rom_reinstall()   { once; echo "action rreinstall ByOS/payload" > $D/plan; boot; ok "reinstalled" 'has events "installer install 1.2.8" && has events "^restart$" && [ "$(cat $C/ByOS/payload/VERSION)" = 1.2.8 ]'; }
t_rom_ota()         { payload ByOS/ota/previous/payload 1.2.5 8; once; echo "action rinstall ByOS/ota/previous/payload" > $D/plan; boot; ok "from the folder of the updates" '[ "$(cat $HM/payload_version)" = 1.2.5 ] && [ "$(cat $C/ByOS/payload.1.2.8/VERSION)" = 1.2.8 ]'; }
t_rom_fails()       # it cannot be copied: the version of before comes back by itself
{
    : > $C/ByOS/payload.1.2.7/FAILS; once; printf 'wait action rinstall ByOS/payload.1.2.7\nwait boot\n' > $D/plan; boot
    ok "installed again" '[ "$(cat $HM/payload_version)" = 1.2.8 ] && has events "installer install 1.2.8" && [ ! -f $HM/install_failed ]'
    ok "the folders as they were" '[ "$(cat $C/ByOS/payload/VERSION)" = 1.2.8 ] && [ "$(cat $C/ByOS/payload.1.2.7/VERSION)" = 1.2.7 ] && [ ! -f $R/rom.journal ]'
    ok "with the reason" 'has progress "end fail no se pudo copiar shell/hibyshell"'; ok "the menu is back with the list" '[ $(wc -l < $D/roms.2) = 3 ]'; usual; clean
}
t_rom_refused()
{
    echo x >> $C/ByOS/payload.1.2.7/VERSION; once
    printf 'action rinstall ByOS/payload.1.2.7\naction rinstall ByOS/ota/previous/payload\naction rinstall ../x\naction rinstall ByOS/../ByOS/payload\naction rinstall ByOS/nothing\nboot\n' > $D/plan; boot
    ok "damaged, older than the recovery, or not a folder of the card" '[ "$(grep -c "end fail" $D/progress)" = 5 ] && ! has events "installer install" && has progress "dañado" && has progress "anterior al recovery"'
    ok "nothing moved" '! grep -q "could not be renamed" $R/log && [ -d $C/ByOS/payload.1.2.7 ] && [ "$(cat $C/ByOS/payload/VERSION)" = 1.2.8 ]'
    payload ByOS/payload.1.2.7 1.2.7 7; echo 4000 > $D/free; once; boot; ok "without 5 MB free" 'has progress "5 MB libres" && ! has events "installer install"'
}
t_rom_cut()         # power cuts inside the change of version
{
    j() { echo "1.2.7|ByOS/payload.1.2.7|1.2.8|ByOS/payload.1.2.8" > $R/rom.journal; }
    j; boot; ok "before the first rename" '[ "$(cat $C/ByOS/payload/VERSION)" = 1.2.8 ] && [ ! -f $R/rom.journal ]'; usual; ok "card given back" '[ ! -L $D/sd ] && [ ! -d $T/install.lock ]'
    j; mv $C/ByOS/payload $C/ByOS/payload.1.2.8; boot; ok "between the two" '[ "$(cat $C/ByOS/payload/VERSION)" = 1.2.8 ] && [ -d $C/ByOS/payload.1.2.7 ]'
    j; mv $C/ByOS/payload $C/ByOS/payload.1.2.8; mv $C/ByOS/payload.1.2.7 $C/ByOS/payload; echo 1.2.7 > $HM/install_failed; boot
    ok "after a failed copy: back" '[ "$(cat $C/ByOS/payload/VERSION)" = 1.2.8 ] && [ -d $C/ByOS/payload.1.2.7 ] && [ ! -f $HM/install_failed ]'
    j; mv $C/ByOS/payload $C/ByOS/payload.1.2.8; mv $C/ByOS/payload.1.2.7 $C/ByOS/payload; boot; ok "not copied yet: left for the installer" '[ "$(cat $C/ByOS/payload/VERSION)" = 1.2.7 ] && [ ! -f $R/rom.journal ]'
    mv $C/ByOS/payload $C/ByOS/payload.1.2.7; mv $C/ByOS/payload.1.2.8 $C/ByOS/payload; j; : > $D/no_card; boot; ok "no card: kept for later" '[ -f $R/rom.journal ] && [ ! -d $T/install.lock ]'; usual
}
t_no_block()        # HiBy's kernel, and no 8 MiB block for the screen: restart first, keeping the choice
{
    echo "Node 0, zone   Normal    10 9 8 7 6 5 4 3 2 1 1 0" > $D/buddy; once; echo "hiby-kernel" > $D/plan; boot
    ok "restarts" 'has events "^restart$" && [ "$(cat $R/next)" = 10 ] && [ $(bf) = 0 ]'; boot; ok "and keeps the choice, without a menu" '[ ! -f $D/runs ] && [ ! -f $R/next ]'; stays; boot; usual
    once; echo boot > $D/plan; boot; usual; : > $D/guard_dead; once; echo "hiby-kernel" > $D/plan; echo 0 > $F/.hibymod_bootfail; boot; stays; clean; ok "a restart that does not come: the start goes on, and counts" '[ $(bf) = 1 ] && [ ! -f $R/next ]'
}
t_adb_flip()        # the firmware's script gave ADB over USB up while the menu was open
{
    once default=hiby; echo "wait idle timeout" > $D/plan
    sed -i 's|^cp .*||; s|^echo "\$\*" >> \$D/args|&; echo wifi > $D/data/.hibymod_adbmode|' $R/byosrecovery; ( cd $R && sha256sum byosrecovery recovery.sh > SHA256SUMS )
    boot; stays; ok "the choice is back at once" '[ "$(cat $F/.hibymod_adbmode)" = usb ]'
    mkdir -p $D/sys/kernel/config/usb_gadget/android0; echo 13500000.otg > $D/sys/kernel/config/usb_gadget/android0/UDC
    i=0; while [ $i -lt 60 ] && [ -f $F/.hibymod_adbkeep ]; do /bin/sleep 0.1; i=$((i + 1)); done
    ok "and ADB starts once the player has made the gadget" 'has events "adb usb" && [ ! -f $F/.hibymod_adbkeep ]'
}
t_adb_other()       { echo wifi > $F/.hibymod_adbmode; once default=hiby; boot; stays; ok "another choice is not touched" '[ "$(cat $F/.hibymod_adbmode)" = wifi ] && [ ! -f $F/.hibymod_adbkeep ]'; }
t_restart()         { once; echo restart > $D/plan; boot; ok "by the guard, off the counter" 'has events "guard reboot" && has events "^restart$" && [ $(bf) = 0 ] && [ ! -f $R/open ]'; }
t_restart_fails()   { : > $D/guard_dead; once; echo restart > $D/plan; boot; stays; clean; ok "counted again" '[ $(bf) = 1 ]'; }
t_garbage()         { once; printf 'dance\naction\naction nothing\nboot\n' > $D/plan; boot; ok "unknown words do nothing" '[ $RC != 0 ] || [ $RC = 0 ]'; clean; }
t_no_kernel()       # the recovery without the ByOS kernel's files
{
    rm -f $K/SHA256SUMS $K/images $K/prev $K/xImage $K/byos_ramboot.ko $K/enabled; echo 0x10000000 > $D/key; echo "wait boot" > $D/plan; boot
    ok "opens, without the kernel's options" '[ "$(st chain)" = none ] && ! st caps | grep -q "kernel\|zram" && st caps | grep -q rinstall'; stays; clean
}
t_full()            # not one byte free in the internal storage (a read-only folder says the same)
{
    [ "$(id -u)" != 0 ] || return 0
    echo 0x10000000 > $D/key; printf 'action zram 32\naction layout\nhiby-kernel\n' > $D/plan; chmod 555 $K $R $HM/shell; boot; chmod 755 $K $R $HM/shell
    ok "the menu opens all the same, and the start goes on" '[ "$(cat $D/runs)" = 3 ]'; stays; ok "said" 'st note 2 | grep -q "No se ha podido guardar" && has progress "end fail No se ha podido guardar"'
}
t_words()           # what it may never contain
{
    f=$REPO/os/recovery/recovery.sh; grep -v '^ *#' $f | sed 's/ # .*//' > $D/code
    ok "no flash partitions" '! grep -niE "mtd|nand|flash_erase|flashcp|ubi[0-9a-z]*(update|format|attach)|kernel2|rootfs2" $D/code'
    ok "no restart but the guard's" '! grep -nE "(^|[^a-z_])(reboot|poweroff|halt|shutdown)([^a-z_]|$)" $D/code | grep -v "GUARD reboot"'
    ok "no clocks, no voltages, no writes to registers" '[ "$(grep -c devmem $D/code)" = 1 ] && ! grep -niE "cpufreq|regulator|overclock" $D/code'
    ok "never makes a switch of the firmware" '! grep -nE "(>|touch|save|cp|mv)[^|;]*hibymod_(safe|noinstall|nosys|nokernel|nopreload)" $D/code'
    ok "no special builtin with a file" '! grep -nE "(^|[;&|{( ])(:|exec|eval|export|set) *>" $D/code'
    ok "nothing asks for the network" '! grep -niE "wget|curl|http|(^|[^a-z])nc " $D/code'
    ok "plans of the progress view exist" 'for p in $(grep -o "view [a-z]*" $D/code | cut -d" " -f2 | sort -u) install reinstall; do grep -q "{ \"$p\", {" $REPO/os/recovery/byosrecovery.c || { echo "no plan $p"; false; }; done'
}
t_$CASE
[ $FAILED = 0 ] || { echo "--- $CASE: events: $(tr '\n' ';' < $D/events 2>/dev/null)"; echo "--- err: $(tail -n 5 $D/err 2>/dev/null)"; echo "--- progress: $(cat $D/progress 2>/dev/null)"; echo "--- log:"; tail -n 12 $R/log 2>/dev/null; tail -n 5 $K/log 2>/dev/null; }
echo "done $CASE"
