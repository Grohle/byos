#!/bin/sh
# recovery.sh: the ByOS Recovery (HiBy R3 II 2025): when the menu opens, what each option does and how the start goes
# on afterwards. The menu is byosrecovery; the files between the two are described in byosrecovery.c.
#
#   recovery.sh gate      from "byoskernel.sh boot", on HiBy's kernel, before the ByOS kernel and the player start.
#                         Exit 0: go on as always. 10: this start stays on HiBy's kernel. 11: start the kernel trial that
#                         is ready in TMP. Any other code means the same as if there were no recovery.
#   recovery.sh arm [idle=N] [max=N] [screen=ID] [default=boot|hiby] [dry=1] [script=FILE] [shots=1]
#                         the menu opens once, at the next start, without the key (tests)
#   recovery.sh status | rearm | selftest
#
# Hold "previous song" from power-on until the menu shows. It also opens by itself after two starts of the ByOS kernel
# that were not confirmed (once), and after a kernel trial, to say how it went.
#
# It never writes to a flash partition, never changes a clock or a voltage, never calls the system's restart or power
# off (they switch this player off: hibyguard restarts it) and never makes one of the firmware's own switches in /data.
# With no reason to open, the gate writes nothing and takes a few milliseconds.
#
# Files in R (/usr/data/hibymod/recovery): byosrecovery, recovery.sh, SHA256SUMS, VERSION, and
#   once        one-shot marker written by "arm"; deleted before the menu starts
#   open        a session is open. Found at a start: the player was switched off or restarted during it
#   resets      how many times in a row that happened           unclean   sessions in a row ended by a broken menu
#   stuck       sessions in a row that ended because the key was never let go
#   next        exit code of the next gate (a choice that needs a restart first)
#   auto_shown  the automatic menu was already shown for this row of failed kernel starts
#   rom.journal a change of ByOS version is under way: new version|its folder|old version|its folder
#   log
# Files in K (/usr/data/hibymod/kernel), besides those of byoskernel.sh:
#   images      the kernels that may be started: LABEL SHA256 FLAGS (dl = has the come-back deadline of patch 0007)
#   prev        LABEL SHA256 of the usual kernel before the current one
#   trial_last  LABEL SHA256 RESULT SEEN: started, ok, failed, refused or unconfirmed; SEEN 0 = not shown yet
#   trials      LABEL SHA256 RESULT, the last result of each image
#   promote     LABEL SHA256: becomes the usual kernel if its trial goes well
K=${BYOSK_DIR:-/usr/data/hibymod/kernel}
SDM=${BYOSK_SD:-/usr/data/mnt/sd_0}
FLAGS=${BYOSK_FLAGS:-/data}
HM=${HIBYOS_HM:-/usr/data/hibymod}
R=${REC_DIR:-/usr/data/hibymod/recovery}
T=${REC_TMP:-/tmp/hibymod}
SYS=${REC_SYS:-/sys}
MOUNTS=${REC_MOUNTS:-/proc/mounts}
BUDDY=${REC_BUDDY:-/proc/buddyinfo}
VM=${REC_VM:-/proc/sys/vm}
ANIM=${REC_ANIM:-/tmp}
SDDEV=${REC_SDDEV:-/dev/mmcblk0}
DATA=${REC_DATA:-/usr/data}
GUARD=${REC_GUARD:-$HM/shell/hibyguard}
HIBYBOOT=${REC_HIBYBOOT:-/usr/bin/hibyboot}
ADBSH=${REC_ADBSH:-/usr/bin/hibymod_adb.sh}
BIN=$R/byosrecovery
KBS=$K/byoskernel.sh
CK=$SDM/ByOS/kernel
INST=$HM/sys/hibyos_install.sh
ADBF=$FLAGS/.hibymod_adbmode
ADBK=$FLAGS/.hibymod_adbkeep       # the installer (rev 8) puts "usb" back at the next start when it finds it
GADGET=$SYS/kernel/config/usb_gadget/android0
MAXTRIES=2                         # as in byoskernel.sh
MINREV=7                           # the first installer that calls byoskernel.sh (and with it this script)
CAP=${REC_CAP:-1200}               # seconds a session may last before it goes on by itself
TICK=${REC_TICK:-1}

# ------------------------------------------------------------------ small things
# (empty files are made with "true >": with ":", a special builtin, a file that cannot be opened ends the script)
up() { cut -d. -f1 /proc/uptime; }
num() { n=$(cat "$1" 2>/dev/null); case "$n" in ''|*[!0-9]*) n=0 ;; esac; echo $n; }
isnum() { case "$1" in ''|*[!0-9]*) return 1 ;; esac; }
log()
{
    m="$(date '+%Y-%m-%d %H:%M:%S' 2>/dev/null) [$(cut -d' ' -f1 /proc/uptime)] recovery: $*"
    mkdir -p $T 2>/dev/null
    echo "$m" >> $T/kernel.txt 2>/dev/null
    echo "$m" >> $R/log 2>/dev/null
    [ -t 1 ] && echo "$*"
    return 0
}
trim_log() { [ -f $R/log ] && [ "$(wc -l < $R/log)" -gt 300 ] && tail -n 150 $R/log > $R/log.new && mv -f $R/log.new $R/log; return 0; }
save() { echo "$2" > "$1.new" && mv -f "$1.new" "$1" && sync; }          # FILE TEXT, whole or not at all
sha_of() { sha256sum < "$1" 2>/dev/null | cut -d' ' -f1; }
drop() { echo ${1:-1} > $VM/drop_caches; } 2>/dev/null                   # what was read, out of memory again
sha_big() { sha_of "$1"; drop; }
want_in() { awk -v n="$2" '$2 == n { print $1; exit }' "$1" 2>/dev/null; }        # LIST NAME -> sha256
ver_of() { [ -f "$1" ] && head -n 1 "$1" 2>/dev/null | tr -d '\r\n\t '; }
rev_of() { r=$(sed -n 's/^# HIBYOS_SYS_REV=\([0-9][0-9]*\).*/\1/p' "$1" 2>/dev/null | head -n 1); echo ${r:-0}; }
free_kb() { df -k $DATA 2>/dev/null | awk 'NR == 2 { print $4 }'; }
big_free() { awk '{ for (i = 16; i <= NF; i++) n += $i } END { print n + 0 }' $BUDDY 2>/dev/null; }      # free blocks of 8 MiB
sd_ok() { grep -qE " (/usr)?/data/mnt/sd_0 " $MOUNTS 2>/dev/null; }

# box SECONDS COMMAND...: runs it with a limit; 124 = it was cut
box()
{
    bl=$1; shift; bt=0
    "$@" </dev/null >/dev/null 2>&1 &
    bp=$!
    ( while [ $bt -lt $bl ]; do sleep 1; bt=$((bt + 1)); kill -0 $bp 2>/dev/null || exit 0; done; true > $T/rec.cut; kill -9 $bp 2>/dev/null ) &
    bw=$!
    rm -f $T/rec.cut
    wait $bp; br=$?
    kill $bw 2>/dev/null
    [ -f $T/rec.cut ] && { rm -f $T/rec.cut; br=124; }
    return $br
}

# "Previous song", as in byoskernel.sh: PC28, active high, read twice.
key_held()
{
    for i in 1 2; do
        case "$(devmem 0x10010200 32 2>/dev/null)" in
        0x[13579BDFbdf]???????) ;;
        *) return 1 ;;
        esac
        [ $i = 1 ] && usleep 150000
    done
    return 0
}

# ------------------------------------------------------------------ the card
# HiBy mounts it only when its player starts, later than this. So the recovery mounts it itself, as the installer does
# for a first installation, and gives it back before the start goes on.
card_open()
{
    sd_ok && return 0
    i=0; while [ $i -lt 8 ] && [ ! -b $SDDEV ]; do usleep 250000; i=$((i + 1)); done
    [ -b $SDDEV ] || return 1
    usleep 300000                                      # the partition appears just after the disk
    d=$SDDEV; [ -b ${SDDEV}p1 ] && d=${SDDEV}p1
    mkdir -p $SDM 2>/dev/null
    true > $T/rec.mounted
    mount -t vfat,exfat $d $SDM 2>/dev/null && sd_ok && return 0
    rm -f $T/rec.mounted
    return 1
}
card_close()
{
    [ -f $T/rec.mounted ] || return 0
    cd /; sync; i=0
    while [ $i -lt 20 ] && sd_ok; do umount $SDM 2>/dev/null && break; usleep 500000; i=$((i + 1)); done
    sd_ok && umount -l $SDM 2>/dev/null
    rm -f $T/rec.mounted
}

# The firmware's S95hibymod sees the card too and runs "hibyos_install.sh late" once: with the installer's own lock
# held by the recovery it does nothing. The lock is let go only while the recovery itself runs the installer.
lock()   { mkdir $T/install.lock 2>/dev/null; echo $$ > $T/install.lock/pid; }
unlock() { [ "$(cat $T/install.lock/pid 2>/dev/null)" != $$ ] || rm -rf $T/install.lock; }
late_wait() { i=0; while [ $i -lt 20 ] && ps 2>/dev/null | grep -q '[h]ibyos_install.sh late'; do usleep 500000; i=$((i + 1)); done; }

# ------------------------------------------------------------------ kernels
img_want() { want_in "${1:-$K/SHA256SUMS}" xImage; }                       # sha256 the usual image must have
label_of() { l=$(awk -v h="$1" 'h != "" && $2 == h { print $1; exit }' $K/images 2>/dev/null); echo "${l:-$2}"; }
sha_by()   { awk -v n="$1" '$1 == n { print $2; exit }' $K/images 2>/dev/null; }
flags_by() { awk -v n="$1" '$1 == n { print $3; exit }' $K/images 2>/dev/null; }
trial_by() { t=$(awk -v h="$1" 'h != "" && $2 == h { x = $3 } END { print x }' $K/trials 2>/dev/null); echo "${t:--}"; }
card_img() { [ -n "$1" ] && awk -v h="$1" '$1 == h { sub(/^[^ ]* /, ""); print; exit }' $T/rec.hashes 2>/dev/null; }   # sha256 -> file on the card
trial_note()    # LABEL SHA RESULT: the last result of each image, for the list
{
    { [ -f $K/trials ] && awk -v h="$2" '$2 != h' $K/trials; echo "$1 $2 $3"; } 2>/dev/null | tail -n 20 > $K/trials.new && mv -f $K/trials.new $K/trials
}

# What the menu shows of the card and of the hashes, made in the background while the menu is already up. Only this
# function writes rec.scan and the two lists; the watcher of ui() joins rec.scan with the rest of the state.
publish()
{
    mv -f $T/rec.scan.new $T/rec.scan; true > $T/rec.dirty
}
scan_state()    # CARD KERNEL_HASH [PREVIOUS]
{
    { echo "card=$1"; echo "kernel_hash=$2"; [ -z "$3" ] || echo "prev_kernel=$3"; } > $T/rec.scan.new
}
klist_put() { cat $T/rec.kint $T/rec.kcard 2>/dev/null > $T/recovery.kernels.new; mv -f $T/recovery.kernels.new $T/recovery.kernels; }
kint()          # HASH_STATE
{
    [ -f $K/xImage ] || { true > $T/rec.kint; return; }
    w=$(img_want); l=$(label_of "$w" xImage)
    echo "$l|int|$(( ($(wc -c < $K/xImage) + 1023) / 1024 ))|$1|$(flags_by "$l")|$(trial_by "$w")" > $T/rec.kint
}
scan()
{
    card=0; true > $T/rec.kcard; true > $T/rec.hashes
    kint checking; klist_put
    if card_open; then card=1; fi
    if [ $card = 1 ]; then roms; else rm -f $T/recovery.roms; fi
    scan_state $card checking; publish
    drop 3
    h=; [ ! -f $K/xImage ] || h=$(sha_big $K/xImage)
    hs=bad; [ -n "$h" ] && [ "$h" = "$(img_want)" ] && hs=ok
    [ -f $K/xImage ] || hs=
    kint "${hs:-bad}"; klist_put; scan_state $card "$hs"; publish
    pl=; [ -f $K/prev ] && read -r pl ps px < $K/prev
    pv=
    if [ $card = 1 ] && [ -d $CK ]; then
        for f in $CK/*xImage*; do
            [ -f "$f" ] || continue
            case "$f" in *.new|*' '*) continue ;; esac
            c=$(sha_big "$f"); [ -n "$c" ] || continue
            echo "$c $f" >> $T/rec.hashes
            [ "$c" != "$h" ] || continue                                   # the same image as the internal one
            l=$(label_of "$c" "")
            kb=$(( ($(wc -c < "$f") + 1023) / 1024 ))
            if [ -z "$l" ]; then b=${f##*/}; echo "${b%.xImage}|sd|$kb|unauth||-" >> $T/rec.kcard
            elif ! grep -q "^$l|" $T/rec.kcard; then echo "$l|sd|$kb|ok|$(flags_by "$l")|$(trial_by "$c")" >> $T/rec.kcard; fi
            [ -n "$pl" ] && [ "$c" = "$ps" ] && pv=$pl
            klist_put; scan_state $card "$hs" "$pv"; publish
        done
    fi
    drop 3; true > $T/rec.scanned
}
scan_wait() { i=0; while [ -n "$SCANP" ] && [ $i -lt 60 ] && [ ! -f $T/rec.scanned ] && kill -0 $SCANP 2>/dev/null; do usleep 250000; i=$((i + 1)); done; }     # 15 s at most
rescan() { scan_wait; rm -f $T/rec.scanned; scan & SCANP=$!; }

# The versions of ByOS on the card that this player can go to (ByOS/payload is the one the installer looks at).
roms()
{
    inst=$(ver_of $HM/payload_version); true > $T/recovery.roms.new
    for d in $SDM/ByOS/payload $SDM/ByOS/payload.* $SDM/ByOS/ota/previous/payload; do
        [ -f "$d/VERSION" ] && [ -f "$d/MANIFEST.md5" ] || continue
        case "$d" in *.new|*.tmp|*' '*|*'|'*) continue ;; esac
        m=$(ver_of $d/MODEL); [ "${m:-r3ii_2025}" = r3ii_2025 ] || continue
        v=$(ver_of $d/VERSION); [ -n "$v" ] || continue
        cut -d'|' -f1 $T/recovery.roms.new | grep -qxF "$v" && continue
        s=available; [ "$v" = "$inst" ] && s=installed
        echo "$v|${d#$SDM/}|$(wc -l < $d/MANIFEST.md5)|$(rev_of $d/sys/hibyos_install.sh)|$s" >> $T/recovery.roms.new
    done
    mv -f $T/recovery.roms.new $T/recovery.roms
}

# ------------------------------------------------------------------ the menu and its state
chain_state()
{
    if [ ! -f $KBS ] || [ ! -f $K/SHA256SUMS ]; then echo none
    elif [ -f $FLAGS/.hibymod_nokernel ]; then echo blocked
    elif [ ! -f $K/enabled ]; then echo off
    elif [ $(num $K/tries) -ge $MAXTRIES ]; then echo dormant
    else echo on; fi
}
state_join() { cat $T/rec.base $T/rec.scan 2>/dev/null > $T/recovery.state.new; mv -f $T/recovery.state.new $T/recovery.state; }
state_base()
{
    ch=$(chain_state)
    c="boot,hiby,status,log,repair,forget,layout,clean,savelog,rom"
    [ $ch = none ] || c="$c,kernel,zram,hibyalways"
    [ $ch = none ] || [ ! -f $K/images ] || c="$c,kimages,ktrial,kalways,kprev"
    [ ! -f $INST ] || c="$c,verify"
    if [ -f $INST ] && [ "$(rev_of $INST)" -ge $MINREV ]; then c="$c,rinstall,rreinstall"; fi
    w=$(img_want); v=$(ver_of $HM/payload_version)
    z=$(sed -n 's/^size_mb=\([0-9][0-9]*\)$/\1/p' $K/zram.conf 2>/dev/null | head -n 1)
    b=; for f in $SYS/class/power_supply/battery/capacity $SYS/class/power_supply/*/capacity; do [ -f $f ] && { b=$(num $f); break; }; done
    u=0; for f in $SYS/class/power_supply/usb/online $SYS/class/power_supply/ac/online; do [ "$(num $f)" = 1 ] && u=1; done
    {
        echo "caps=$c"
        echo "reason=$WHY"; echo "idle=$IDLE"; echo "max=$MAX"; echo "stuck=10"; echo "touch=1"; echo "prog_limit=600"
        [ $IDLEC = 0 ] && echo "default=boot" || echo "default=hiby"
        [ -z "$SCREEN" ] || echo "screen=$SCREEN"
        [ $DRY = 0 ] || echo "dry=1"
        [ -z "$NOTE" ] || { echo "note=$NOTE"; echo "note_cls=$NCLS"; }
        echo "rom=$v"; [ -n "$v" ] && [ "$(ver_of $HM/verified)" = "$v" ] && echo "rom_verified=1" || echo "rom_verified=0"
        [ -f $HM/install_failed ] && echo "install_failed=1" || echo "install_failed=0"
        echo "hook=1"; echo "bootfail=$(num $FLAGS/.hibymod_bootfail)"; echo "sys_rev=$(rev_of $INST)"
        if [ -f $K/xImage ]; then echo "kernel=$(label_of "$w" xImage)"; echo "kernel_where=int"; fi
        echo "chain=$ch"; echo "tries=$(num $K/tries)"; echo "tries_max=$MAXTRIES"; echo "zram_mb=${z:-24}"
        echo "free_kb=$(free_kb)"; [ -z "$b" ] || echo "battery=$b"; echo "usb=$u"
        echo "rec_version=$(ver_of $R/VERSION)"
        echo "unclean=$(num $R/unclean)"; echo "unclean_max=2"; echo "resets=$(($(num $R/resets)))"; echo "resets_max=4"
        [ -f $R/auto_shown ] && echo "auto_shown=1" || echo "auto_shown=0"
        [ $(num $R/stuck) = 0 ] || echo "key_stuck=$(num $R/stuck)"
        if [ -f $K/trial_last ]; then read -r tl ts tr tn < $K/trial_last; echo "trial_label=$tl"; echo "trial_result=$tr"; fi
    } > $T/rec.base.new
    mv -f $T/rec.base.new $T/rec.base
    cat $K/log $R/log 2>/dev/null | grep '^[0-9]' | sort -r | head -n 60 > $T/recovery.log.new; mv -f $T/recovery.log.new $T/recovery.log
    clean_list
    state_join
}

# Beside the menu or the progress view (PID LIMIT), once a second: joins what the scan found, and ends a program that
# passed its limit or whose heartbeat has stood still for 15 s.
watch()
{
    n=0; same=0; last=
    while [ $n -lt $2 ]; do
        sleep $TICK; n=$((n + 1)); kill -0 $1 2>/dev/null || return 0
        [ -f $T/rec.dirty ] && { rm -f $T/rec.dirty; state_join; }
        b=; read -r b x < $T/recovery.beat 2>/dev/null
        if [ "$b" = "$last" ]; then same=$((same + 1)); else same=0; last=$b; fi
        [ $same -lt 15 ] || break
    done
    kill -9 $1 2>/dev/null
}
ui() { watch $1 $2 & uw=$!; wait $1; ur=$?; kill $uw 2>/dev/null; return $ur; }       # waits for it: its exit code
decision() { DEC=; [ -s $T/recovery.dec ] && read -r DEC < $T/recovery.dec; rm -f $T/recovery.dec; }

# The progress view of a longer action. view PLAN [ARG]; say LINE...; view_end ok|fail|restart [TEXT]
view()
{
    rm -f $T/recovery.prog $T/recovery.dec $T/recovery.beat; echo "plan $*" > $T/recovery.prog
    $BIN progress --tmp $T $SHOTARG </dev/null >/dev/null 2>>$T/recovery.err &
    VP=$!
    watch $VP 1500 & VW=$!
}
say() { echo "$*" >> $T/recovery.prog; }
view_end()      # the program leaves by itself: a key, or IDLE seconds
{
    say "end $*"
    wait $VP; kill $VW 2>/dev/null
    decision
    [ "$DEC" = restart ] && restart_now
    return 0
}
view_kill() { kill $VW 2>/dev/null; kill -9 $VP 2>/dev/null; wait $VP 2>/dev/null; return 0; }

# ------------------------------------------------------------------ actions: kernel
do_zram()
{
    case "$1" in 0|16|24|32|48) ;; *) return ;; esac
    if save $K/zram.conf "size_mb=$1"; then
        log "compressed memory: $1 MB from the next start"
        [ $1 = 0 ] && NOTE="Memoria comprimida desactivada desde el siguiente arranque.|Compressed memory off from the next start." ||
            NOTE="Memoria comprimida: $1 MB desde el siguiente arranque.|Compressed memory: $1 MB from the next start."
    else NCLS=bad; NOTE="No se ha podido guardar.|It could not be saved."; fi
}
do_hiby_always()
{
    if [ "$1" = on ]; then /bin/sh $KBS off >/dev/null 2>&1; log "the ByOS kernel is off"; NOTE="Desde ahora arranca siempre con el kernel de HiBy.|From now on it always starts with HiBy's kernel."
    else /bin/sh $KBS on >/dev/null 2>&1; rm -f $R/auto_shown; log "the ByOS kernel is on"; NOTE="El kernel de ByOS vuelve a ser el habitual.|The ByOS kernel is the usual one again."; fi
}
do_forget()
{
    rm -f $K/tries $HM/install_failed $R/auto_shown $R/unclean $R/resets $R/stuck $T/kernel_off_logged
    save $FLAGS/.hibymod_bootfail 0; echo 1 > $T/boot_ok
    log "failure counters set to zero"
    NOTE="Fallos olvidados: el kernel de ByOS se intenta otra vez.|Failures forgotten: the ByOS kernel is tried again."
}
# Makes LABEL the usual kernel: its image is copied to internal storage (a start must not depend on the card) and the
# one in use stays on the card. In this order a power cut leaves the old kernel, the new one, or HiBy's: never a
# kernel whose hash was not checked.
kern_use()      # LABEL -> 0, or 1 with the reason in WHYNOT
{
    s=$(sha_by "$1"); cur=$(img_want); WHYNOT="no está en la lista|it is not in the list"
    [ -n "$s" ] || return 1
    if [ "$s" != "$cur" ] || [ "$(sha_of $K/xImage)" != "$s" ]; then
        src=$(card_img "$s"); WHYNOT="su imagen no está en la tarjeta|its image is not on the card"
        [ -n "$src" ] && [ -f "$src" ] || return 1
        cl=$(label_of "$cur" xImage)
        if [ "$(sha_of $K/xImage)" = "$cur" ] && [ -z "$(card_img "$cur")" ]; then
            WHYNOT="no se ha podido guardar el kernel de ahora en la tarjeta|the current kernel could not be kept on the card"
            cp $K/xImage $CK/$cl.xImage.new && sync && [ "$(sha_of $CK/$cl.xImage.new)" = "$cur" ] && mv -f $CK/$cl.xImage.new $CK/$cl.xImage && sync ||
                { rm -f $CK/$cl.xImage.new; return 1; }
            echo "$cur $CK/$cl.xImage" >> $T/rec.hashes
        fi
        kb=$(( ($(wc -c < "$src") + 1023) / 1024 ))
        # not enough room for both: the current one is safe on the card by now
        [ "$(free_kb)" -gt $((kb + 700)) ] || { rm -f $K/xImage; sync; }
        WHYNOT="no cabe en la memoria interna|it does not fit in internal storage"
        cp "$src" $K/xImage.new && sync || { rm -f $K/xImage.new; return 1; }
        drop 3                                                          # read back from flash, not from memory
        WHYNOT="la copia ha salido mal|the copy went wrong"
        [ "$(sha_of $K/xImage.new)" = "$s" ] || { rm -f $K/xImage.new; return 1; }
        { awk '$2 != "xImage"' $K/SHA256SUMS; echo "$s  xImage"; } > $K/SHA256SUMS.new && echo "$cl $cur" > $K/prev.new && sync || return 1
        mv -f $K/xImage.new $K/xImage && mv -f $K/SHA256SUMS.new $K/SHA256SUMS && mv -f $K/prev.new $K/prev || return 1
        sync
        log "usual kernel: $cl -> $1"
    fi
    rm -f $K/tries $R/auto_shown; true > $K/enabled; sync
    HEAVY=1
    return 0
}
do_kern_use()   # LABEL
{
    view kalways "$1"; say "step 1"; scan_wait; say "step 2"
    if kern_use "$1"; then view_end ok "$1"; else log "usual kernel not changed to $1: ${WHYNOT#*|}"; view_end fail "$WHYNOT"; fi
    rescan
}
do_ktrial()     # LABEL [promote]: checks everything here; byoskernel.sh starts it (exit 11)
{
    view trialcheck "$1"; say "step 1"; scan_wait
    s=$(sha_by "$1"); src=$(card_img "$s"); [ "$s" = "$(img_want)" ] && src=$K/xImage
    case ",$(flags_by "$1")," in *,dl,*) dl=1 ;; *) dl=0 ;; esac
    ko=$K/byos_ramboot.ko
    if [ -z "$s" ] || [ $dl = 0 ]; then view_end fail "no está autorizado para probarse|it is not authorised for a trial"; return; fi
    if [ -z "$src" ] || [ ! -f "$src" ]; then view_end fail "su imagen no está en la tarjeta|its image is not on the card"; return; fi
    if [ "$(sha_of $ko)" != "$(want_in $K/SHA256SUMS byos_ramboot.ko)" ]; then view_end fail "el cargador del kernel está dañado|the kernel loader is damaged"; return; fi
    say "step 2"
    # started from RAM: the card can be given back clean before the jump, and what was checked is what starts
    cp "$src" $T/trial.xImage 2>/dev/null
    if [ "$(sha_of $T/trial.xImage)" != "$s" ]; then rm -f $T/trial.xImage; view_end fail "la imagen no se lee bien|the image does not read well"; return; fi
    if [ "$2" = promote ]; then save $K/promote "$1 $s"; else rm -f $K/promote; fi
    if ! save $K/trial_last "$1 $s started 0"; then rm -f $T/trial.xImage; view_end fail "no se puede escribir en la memoria interna|internal storage cannot be written"; return; fi
    echo "$1 $s" > $T/recovery.trial
    log "trial of $1: ready"
    say "end ok $1"; sleep 2; view_kill
    leave 11
}

# ------------------------------------------------------------------ actions: repair
do_layout()
{
    c=$HM/shell/launcher.conf; view layout; say "step 1"
    if [ ! -f $c ]; then view_end fail "No hay un diseño guardado.|There is no saved layout."; return; fi
    cp $c $c.recovery-bak && sync || { view_end fail "No se ha podido guardar la copia.|The copy could not be saved."; return; }
    say "step 2"
    grep -vE '^(order|icon|cols|wall|dock|page|removed|look)( |$)' $c > $c.new && [ -s $c.new ] && sync && mv -f $c.new $c && sync ||
        { rm -f $c.new; view_end fail "No se ha podido escribir.|It could not be written."; return; }
    rm -f $HM/shell/wall_custom.raw
    log "home layout reset"
    view_end ok
}
clean_list()    # rec.clean: KB|Spanish|English|path     recovery.clean: what the menu shows
{
    true > $T/rec.clean
    for e in "Cachés de ByOS|ByOS caches|$HM/shell/cache" "Cachés de ByOS (2)|ByOS caches (2)|$HM/cache" \
             "Volcados de pruebas del kernel|Kernel test dumps|$K/grab.bin" "Trazas de pruebas del kernel|Kernel test traces|$K/k4trace.txt" \
             "Copia de kernel a medias|Unfinished kernel copy|$K/xImage.new"; do
        p=${e##*|}; [ -e "$p" ] && [ ! -L "$p" ] || continue
        k=$(du -sk "$p" 2>/dev/null | cut -f1); [ "${k:-0}" -gt 0 ] && echo "$k|$e" >> $T/rec.clean
    done
    awk -F'|' '{ print $1 "|" $2 "|" $3 }' $T/rec.clean > $T/recovery.clean.new; mv -f $T/recovery.clean.new $T/recovery.clean
}
do_clean()
{
    view clean; say "step 1"; a=$(free_kb); clean_list
    while IFS='|' read -r k es en p; do
        case "$p" in
        $HM/shell/cache|$HM/cache) ;;
        $K/grab.bin|$K/k4trace.txt|$K/xImage.new) say "step 2" ;;
        *) continue ;;
        esac
        rm -rf "$p"; log "deleted $p ($k KB)"
    done < $T/rec.clean
    sync; b=$(($(free_kb) - a)); [ $b -ge 0 ] || b=0
    view_end ok "$b KB"
}
do_verify()
{
    view verify; say "step 1"; scan_wait; late_wait
    if ! sd_ok; then view_end fail "Sin tarjeta no se puede comprobar.|It cannot be checked without the card."; return; fi
    say "step 2"; unlock; box 300 /bin/sh $INST verify; r=$?; lock; HEAVY=1
    l=$(grep 'verify: ' $T/install.txt 2>/dev/null | tail -n 1)
    case $r in
    0)  say "step 3"; save $HM/verified "$(ver_of $HM/payload_version)"
        n=$(echo "$l" | sed -n 's/.*los \([0-9][0-9]*\) ficheros coinciden.*/\1/p'); log "verify: ByOS $(ver_of $HM/payload_version) is as on the card ($n files)"
        view_end ok "${n:-?}" ;;
    1)  n=$(echo "$l" | sed -n 's/.*: \([0-9][0-9]* de [0-9][0-9]*\) ficheros no coinciden.*/\1/p'); log "verify: files that differ: $n"
        view_end fail "Ficheros distintos: ${n:-varios}. En ROM de ByOS puedes reinstalar la versión.|Files that differ: ${n:-several}. In ByOS ROM you can reinstall the version." ;;
    *)  log "verify: not possible now (code $r)"
        view_end fail "Ahora no se puede: en la tarjeta no está la misma versión que hay instalada.|Not possible now: the card does not hold the version that is installed." ;;
    esac
}
do_savelog()
{
    view savelog; say "step 1"; scan_wait
    if ! sd_ok; then view_end fail "Sin tarjeta.|No card."; return; fi
    f=$SDM/ByOS/logs/recovery.txt; mkdir -p $SDM/ByOS/logs 2>/dev/null
    {
        echo "ByOS Recovery $(ver_of $R/VERSION), $(date '+%Y-%m-%d %H:%M:%S')"; echo; cat $T/recovery.state; echo
        echo "== recovery"; tail -n 120 $R/log; echo; echo "== kernel"; tail -n 120 $K/log; echo
        echo "== byoskernel.sh status"; /bin/sh $KBS status; echo; echo "== hibyos_install.sh status"; /bin/sh $INST status; echo
        df -k $DATA; cat $BUDDY
    } > $f.new 2>&1 && sync && mv -f $f.new $f && sync || { view_end fail "No se ha podido escribir en la tarjeta.|The card could not be written."; return; }
    log "log saved to the card"
    view_end ok
}

# ------------------------------------------------------------------ actions: ByOS version
# The installer only knows ByOS/payload: another version is installed by changing the names of the folders, so that
# afterwards ByOS/payload is again what is installed. The journal covers a power cut between the two renames.
inst_run()      # install|verify LIMIT
{
    late_wait; unlock; box $2 /bin/sh $INST $1; ir=$?; lock; HEAVY=1
    return $ir
}
do_rom()        # rinstall|rreinstall FOLDER (from the root of the card)
{
    P=$SDM/ByOS/payload; F=$SDM/$2; old=$(ver_of $HM/payload_version); nv=$(ver_of $F/VERSION)
    pl=install; [ $1 = rreinstall ] && pl=reinstall
    view $pl "${nv:-$2}"; say "step 1"; scan_wait
    case "$2" in ByOS/*) ;; *) nv= ;; esac
    case "$2" in *..*) nv= ;; esac
    if [ -z "$nv" ] || ! sd_ok; then view_end fail "esa versión ya no está en la tarjeta|that version is no longer on the card"; return; fi
    if [ "$(rev_of $F/sys/hibyos_install.sh)" -lt $MINREV ]; then view_end fail "es anterior al recovery y lo dejaría fuera|it is older than the recovery and would lock it out"; return; fi
    if ! ( cd $F && box 300 md5sum -c MANIFEST.md5 ); then log "ByOS $nv on the card is damaged"; view_end fail "el paquete de la tarjeta está dañado|the package on the card is damaged"; return; fi
    say "step 2"
    if [ "$(free_kb)" -lt 5000 ]; then view_end fail "hacen falta 5 MB libres en la memoria interna|5 MB of free internal storage are needed"; return; fi
    st=3; od=
    if [ $pl = install ]; then
        say "step 3"; st=4
        if [ $F != $P ]; then
            if [ -d $P ]; then
                pv=$(ver_of $P/VERSION); od=ByOS/payload.${pv:-old}; n=1
                while [ -e $SDM/$od ] || [ "$SDM/$od" = "$F" ]; do n=$((n + 1)); od=ByOS/payload.${pv:-old}.$n; done
            fi
            save $R/rom.journal "$nv|$2|$old|$od"
            { [ -z "$od" ] || mv $P $SDM/$od; } && sync && mv $F $P && sync ||
                { log "the folders on the card could not be renamed"; rom_back "$2" "$od"; view_end fail "no se han podido preparar las carpetas de la tarjeta|the folders on the card could not be prepared"; rescan; return; }
        fi
    fi
    say "step $st"; log "installing ByOS $nv (now $old)"
    inst_run install 900; r=$?
    if [ $r = 0 ]; then
        say "step $((st + 1))"; inst_run verify 300; r=$?
        [ $r = 2 ] && r=0                                                # it cannot compare: the install itself went well
    fi
    if [ $r = 0 ] && [ "$(ver_of $HM/payload_version)" = "$nv" ]; then
        say "step $((st + 2))"; save $HM/verified "$nv"; rm -f $R/rom.journal; sync
        log "ByOS $nv installed"
        view_end restart "ByOS $nv instalado.|ByOS $nv installed."
        restart_now
        return
    fi
    log "ByOS $nv not installed (code $r)"
    why=$(grep 'ERROR' $T/install.txt 2>/dev/null | tail -n 1 | sed 's/.*ERROR: //' | cut -c1-120)
    if [ $pl = install ] && [ $F != $P ]; then
        say "note Volviendo a la versión anterior…|Going back to the previous version…"
        rom_back "$2" "$od"
        if [ -n "$old" ] && [ "$(ver_of $HM/payload_version)" != "$old" ] && [ "$(ver_of $P/VERSION)" = "$old" ]; then inst_run install 900 && log "ByOS $old installed again"; fi
    fi
    rm -f $HM/install_failed $R/rom.journal; sync
    view_end fail "${why:-error de copia}|${why:-copy error}"
    rescan
}
rom_back()      # NEW_FOLDER OLD_FOLDER: the names as they were
{
    [ -e $SDM/$1 ] || mv $P $SDM/$1
    [ -z "$2" ] || [ -e $P ] || mv $SDM/$2 $P
    sync
}
# A power cut while a version was being changed: put the names right, from what is really there.
rom_resolve()
{
    IFS='|' read -r nv nd ov od < $R/rom.journal
    lock
    card_open || { unlock; log "a change of version was cut, and there is no card to put it right"; return; }
    P=$SDM/ByOS/payload; pv=$(ver_of $P/VERSION); iv=$(ver_of $HM/payload_version); did="nothing to do"
    if [ -z "$pv" ]; then
        if [ -n "$od" ] && [ -f $SDM/$od/VERSION ]; then mv $SDM/$od $P; did="ByOS/payload is $ov again"
        elif [ -f $SDM/$nd/VERSION ]; then mv $SDM/$nd $P; did="ByOS/payload is $nv"; fi
    elif [ "$pv" = "$nv" ] && [ "$iv" != "$nv" ] && [ "$(ver_of $HM/install_failed)" = "$nv" ]; then
        rom_back "$nd" "$od"; rm -f $HM/install_failed; did="$nv could not be installed: back to $ov"
    elif [ "$pv" = "$nv" ] && [ "$iv" != "$nv" ]; then did="$nv installs by itself at the next start with the card"; fi
    rm -f $R/rom.journal; sync
    log "a change of version ($ov to $nv) was cut: $did"
    card_close; unlock
}

# ------------------------------------------------------------------ the way in
house()         # what a power cut or a finished episode left behind; writes only when there is something
{
    if [ -f $R/open ]; then
        n=$(($(num $R/resets) + 1)); rm -f $R/open; save $R/resets $n
        log "the player was switched off or restarted with the menu open ($n)"
    fi
    [ -f $R/auto_shown ] && [ $(num $K/tries) -lt $MAXTRIES ] && rm -f $R/auto_shown
    if [ -f $K/SHA256SUMS.new ]; then                                     # kern_use, between its renames
        if [ -f $K/xImage ] && [ "$(sha_of $K/xImage)" = "$(img_want $K/SHA256SUMS.new)" ]; then
            mv -f $K/SHA256SUMS.new $K/SHA256SUMS; [ -f $K/prev.new ] && mv -f $K/prev.new $K/prev
            log "the change of usual kernel that was cut is complete"
        fi
        rm -f $K/SHA256SUMS.new $K/prev.new $K/xImage.new; sync
    fi
    [ -f $R/rom.journal ] && rom_resolve
    return 0
}
reason()        # sets WHY and the limits of the session; 1 = nothing to open for
{
    WHY=; IDLE=60; MAX=600; IDLEC=10; SCREEN=; DRY=0; SCRIPT=; SHOTS=0
    if [ -f $R/once ]; then
        o=$(cat $R/once); rm -f $R/once; sync
        WHY=once; IDLE=10; IDLEC=0
        for kv in $o; do
            v=${kv#*=}
            case "$kv" in
            idle=*) isnum "$v" && IDLE=$v ;;
            max=*) isnum "$v" && MAX=$v ;;
            screen=*) SCREEN=$v ;;
            default=hiby) IDLEC=10 ;;
            dry=1) DRY=1 ;;
            shots=1) SHOTS=1 ;;
            script=*) SCRIPT=$v ;;
            esac
        done
    fi
    if [ -f $K/trial_last ]; then
        read -r tl ts tr tn < $K/trial_last
        [ "$tr" != started ] || { tr=unconfirmed; tn=0; }
        if [ "$tn" = 0 ]; then
            save $K/trial_last "$tl $ts $tr 1"; trial_note "$tl" "$ts" "$tr"; log "trial of $tl: $tr"
            [ -n "$WHY" ] || { WHY=trial; IDLEC=0; IDLE=45; }
            SCREEN=trial-result
        fi
    fi
    if key_held; then
        if [ $(num $R/stuck) -lt 2 ]; then WHY=key; IDLE=60; MAX=600; IDLEC=10; DRY=0; SCRIPT=
        else log "the previous-song key seems stuck: ignored"; fi
    elif [ -f $R/stuck ]; then rm -f $R/stuck; fi
    if [ -z "$WHY" ] && [ -f $K/enabled ] && [ $(num $K/tries) -ge $MAXTRIES ] && [ ! -f $R/auto_shown ]; then
        WHY=auto; IDLE=45; SCREEN=kernel
    fi
    [ -n "$WHY" ]
}

open_session()
{
    save $R/open "$WHY"
    [ $WHY != auto ] || save $R/auto_shown 1
    # while the menu is up, this start is off the firmware's counter of failed starts: a power off here is no failure
    NFAIL=$(num $FLAGS/.hibymod_bootfail); echo $NFAIL > $T/boot_ok
    [ $NFAIL = 0 ] || save $FLAGS/.hibymod_bootfail $((NFAIL - 1))
    ADBWAS=$(cat $ADBF 2>/dev/null); [ -f $FLAGS/.hibymod_adbusb_ok ] || ADBWAS=
    [ "$ADBWAS" != usb ] || { true > $ADBK; sync; }
    echo $$ > $T/recovery_open
    lock
    # last net, outside this process: whatever hangs, the start goes on, or the player restarts
    (
        i=0; while [ $i -lt ${REC_NET:-270} ]; do sleep 10; i=$((i + 1)); [ -f $T/recovery_open ] || exit 0; done
        log "still open after 45 minutes: the start goes on without it"
        killall -9 byosrecovery 2>/dev/null; kill -9 $1 2>/dev/null; rm -f $T/recovery_open
        sleep 10; kill -0 $1 2>/dev/null && $GUARD reboot
    ) </dev/null >/dev/null 2>&1 &
    NETP=$!
    ANIMP=0
    if pidof hibyboot >/dev/null 2>&1; then
        ANIMP=1; true > $ANIM/hibyos_boot_stop
        i=0; while [ $i -lt 15 ] && [ -e $ANIM/hibyos_boot ]; do usleep 100000; i=$((i + 1)); done
        killall hibyboot 2>/dev/null
    fi
}

# ADB over USB: the firmware starts it 8 s after it sees the card (60 s at most) and, with no USB gadget yet because
# the player has not started, changes the choice to Wi-Fi for good. The choice is put back, and in this same start ADB
# is started again once the player has made the gadget. $1 = 1: the firmware's script already gave up in this start.
adb_watch()
{
    (
        i=0
        while [ $i -lt 80 ]; do
            sleep ${REC_ADB_STEP:-3}; i=$((i + 1))
            [ -n "$(cat $GADGET/UDC 2>/dev/null)" ] || continue
            [ ! -e $GADGET/configs/c.1/ffs.adb ] || break
            [ $1 = 1 ] || [ "$(cat $ADBF 2>/dev/null)" != usb ] || [ $i -gt 30 ] || continue
            sleep ${REC_ADB_STEP:-3}; [ ! -e $GADGET/configs/c.1/ffs.adb ] || break
            killall hibymod_adbwifi.sh 2>/dev/null; $ADBSH usb; break
        done
        rm -f $ADBK; [ "$(cat $ADBF 2>/dev/null)" = usb ] || { echo usb > $ADBF; sync; }
    ) </dev/null >/dev/null 2>&1 &
}

# Everything back as it was found, except what the person chose. CLEAN=0: the menu itself failed.
close_session()
{
    scan_wait; [ -f $T/rec.scanned ] || kill -9 "$SCANP" 2>/dev/null
    card_close
    [ "$SHOTS$SCRIPT" = 0 ] || cp $T/recovery.trace $R/last.trace 2>/dev/null
    rm -f $R/open
    if [ $CLEAN = 1 ]; then rm -f $R/unclean $R/resets; else save $R/unclean $(($(num $R/unclean) + 1)); fi
    trim_log
    unlock; rm -f $T/recovery_open; kill $NETP 2>/dev/null
    FLIP=0
    if [ "$ADBWAS" = usb ] && [ "$(cat $ADBF 2>/dev/null)" != usb ]; then FLIP=1; echo usb > $ADBF; fi
    sync
}
leave()         # 0, 10 or 11
{
    close_session
    jump=0; [ $1 = 11 ] && jump=1; [ $1 = 0 ] && [ "$(chain_state)" = on ] && jump=1
    if [ $jump = 0 ]; then
        # the player starts now, on HiBy's kernel, and needs one free block of 8 MiB for the screen; that kernel cannot
        # make one again after big files have been read. Restarting is the only cure, and "next" keeps the choice.
        if [ "$HEAVY" = 1 ] || [ "$(big_free)" = 0 ]; then drop 3; fi
        if [ "$(big_free)" = 0 ] && [ ! -w $VM/compact_memory ]; then
            log "no 8 MiB block left for the screen: restarting first"
            [ $1 = 0 ] || save $R/next $1
            guard_restart
            rm -f $R/next
        fi
        [ "$ADBWAS" != usb ] || adb_watch $FLIP
        if [ $ANIMP = 1 ] && [ -x $HIBYBOOT ]; then rm -f $ANIM/hibyos_boot_stop; $HIBYBOOT /usr/share/hibyos/hibyos.hba </dev/null >/dev/null 2>&1 & fi
    fi
    save $FLAGS/.hibymod_bootfail $(num $T/boot_ok); rm -f $T/boot_ok      # the start goes on: it counts like any other
    echo $1 > $T/recovery_gate; true > $T/recovery_ran
    exit $1
}
# hibyguard restarts through the watchdog it holds. 90 s later the player is still here: the start goes on.
guard_restart()
{
    sync
    $GUARD reboot </dev/null >/dev/null 2>&1 &
    sleep ${REC_RESTART_WAIT:-90}
    log "the restart did not happen: the start goes on"
}
restart_now()
{
    CLEAN=1; log "restarting"
    close_session                                                        # the start stays off the counter (boot_ok)
    guard_restart
    lock; ANIMP=0; leave 10
}

act()           # NAME [ARG]
{
    NOTE=; NCLS=ok
    if [ $DRY = 1 ]; then log "dry run: $*"; NOTE="Simulacro: $*|Dry run: $*"; return; fi
    case "$1" in
    zram) do_zram "$2" ;;
    hiby-always) do_hiby_always "$2" ;;
    forget) do_forget ;;
    layout) do_layout ;;
    clean) do_clean ;;
    verify) do_verify ;;
    savelog) do_savelog ;;
    ktrial) do_ktrial "$2" ;;
    kalways) if [ "$(trial_by "$(sha_by "$2")")" = ok ]; then do_kern_use "$2"; else do_ktrial "$2" promote; fi ;;
    kprev) do_kern_use "$2" ;;
    rinstall|rreinstall) do_rom "$1" "$2" ;;
    *) log "unknown action: $*" ;;
    esac
}

session()
{
    CLEAN=1; HEAVY=0; NOTE=; NCLS=ok; runs=0; bad=0; t0=$(up); SCANP=; SHOTARG=
    rm -f $T/recovery.* $T/rec.*
    [ $SHOTS = 0 ] || { mkdir -p $T/shots; SHOTARG="--shots $T/shots"; }
    log "opened ($WHY)"
    rescan                                                               # the card, in the background: the menu does not wait for it
    # the trial of a kernel that was chosen as "always use" went well: it is the usual one from now on
    if [ -f $K/promote ]; then
        read -r pl2 ps2 < $K/promote; rm -f $K/promote; sync
        if [ "$SCREEN" = trial-result ] && [ "$tr" = ok ] && [ "$ps2" = "$ts" ]; then state_base; do_kern_use "$pl2"; fi
    fi
    while :; do
        runs=$((runs + 1))
        if [ $runs -gt 40 ] || [ $(($(up) - t0)) -ge $CAP ]; then log "session too long: the start goes on"; leave $IDLEC; fi
        state_base; SCREEN=
        rm -f $T/recovery.dec $T/recovery.beat
        k=; [ -n "$SCRIPT" ] && [ -f $R/test/$SCRIPT.$runs ] && k="--keys $R/test/$SCRIPT.$runs"      # tests: one file per run
        $BIN menu --tmp $T $k $SHOTARG </dev/null >/dev/null 2>>$T/recovery.err &
        ui $! $((MAX + 30)); rc=$?
        decision; NOTE=
        [ $rc = 0 ] || DEC=
        case "$DEC" in
        boot) log "normal start"; leave 0 ;;
        hiby-kernel) log "HiBy's kernel for this start"; leave 10 ;;
        restart) restart_now ;;
        "idle stuck") save $R/stuck $(($(num $R/stuck) + 1)); log "the previous-song key was never let go"; leave $IDLEC ;;
        idle*) log "nobody chose (${DEC#idle })"; leave $IDLEC ;;
        action\ *) set -- $DEC; shift; act "$@" ;;
        *)  bad=$((bad + 1)); log "the menu ended with no decision (code $rc)"
            if [ $bad -ge 2 ] || [ $rc = 3 ]; then CLEAN=0; leave $IDLEC; fi ;;
        esac
    done
}

gate()
{
    [ ! -e $SYS/block/zram0 ] || exit 0                                  # never on the ByOS kernel
    mkdir -p $T 2>/dev/null
    [ ! -f $T/recovery_gate ] || exit $(num $T/recovery_gate)            # once per start
    echo 0 > $T/recovery_gate
    [ ! -f $FLAGS/.hibymod_safe ] || exit 0
    if [ -f $R/next ]; then n=$(num $R/next); rm -f $R/next; sync; [ $n = 10 ] && { echo 10 > $T/recovery_gate; true > $T/recovery_ran; log "HiBy's kernel for this start (chosen before the restart)"; exit 10; }; fi
    house
    reason || exit 0
    # opened by hand it always tries; by itself it does not insist after it has ended badly
    if [ $WHY != key ] && { [ $(num $R/unclean) -ge 2 ] || [ $(num $R/resets) -ge 4 ]; }; then
        log "not opened ($WHY): it ended badly before (recovery.sh rearm)"; exit 0
    fi
    w=$(want_in $R/SHA256SUMS byosrecovery)
    if [ -z "$w" ] || [ "$(sha_of $BIN)" != "$w" ] || [ ! -x $BIN ]; then log "byosrecovery does not match SHA256SUMS: no menu"; exit 0; fi
    open_session $$
    session
}

case "$1" in
gate) gate ;;
arm)
    shift; mkdir -p $R; save $R/once "armed=1 $*" && echo "the menu opens once at the next start: $*" ;;
rearm)
    rm -f $R/unclean $R/resets $R/stuck $R/auto_shown $R/once $R/next $R/open; sync; echo "recovery: ready" ;;
status)
    echo "recovery $(ver_of $R/VERSION): $([ "$(sha_of $BIN)" = "$(want_in $R/SHA256SUMS byosrecovery)" ] && echo "menu ok" || echo "menu DAMAGED")"
    for f in once open unclean resets stuck auto_shown next rom.journal; do [ -f $R/$f ] && echo "$f: $(cat $R/$f)"; done
    echo "usual kernel: $(label_of "$(img_want)" xImage)  chain: $(chain_state)  previous: $(cat $K/prev 2>/dev/null | cut -d' ' -f1)"
    [ -f $K/trial_last ] && echo "last trial: $(cut -d' ' -f1,3 $K/trial_last)"
    tail -n 8 $R/log 2>/dev/null ;;
selftest)
    e=0
    for f in byosrecovery recovery.sh; do [ "$(sha_of $R/$f)" = "$(want_in $R/SHA256SUMS $f)" ] && echo "ok   $f" || { echo "BAD  $f"; e=1; }; done
    [ -x $BIN ] && $BIN probe 2>&1 | head -n 30 || e=1
    exit $e ;;
*)  sed -n '2,16p' "$0" | sed 's/^# \{0,1\}//'; exit 1 ;;
esac
exit 0
