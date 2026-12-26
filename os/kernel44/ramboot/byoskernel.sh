#!/bin/sh
# byoskernel.sh: runs the ByOS kernel (swap on zram) on a player whose flash still holds
# HiBy's kernel. Nothing is flashed: at every start HiBy's kernel boots first and this script
# starts the ByOS kernel from RAM (byos_ramboot.ko) before the player comes up. A start that
# does not come up is reset by the watchdog into HiBy's kernel, and after two starts in a row
# that were not confirmed the script stops trying until "byoskernel.sh on".
#
#   byoskernel.sh boot     from "hibyos_install.sh boot" (before the player starts)
#   byoskernel.sh try      one start now, from a running system (tests)
#   byoskernel.sh on|off   enable / disable (off: next start stays on HiBy's kernel)
#   byoskernel.sh status
#   byoskernel.sh zram     swap on zram, only on the ByOS kernel (boot does it)
#
# By hand: hold the "previous song" key while the player starts and the recovery opens
# (os/recovery, when it is installed); without it, that start stays on HiBy's kernel
# (nothing else changes; the next start chains again).
#
# Files, all in /usr/data/hibymod/kernel (K):
#   byoskernel.sh  byos_ramboot.ko  SHA256SUMS (module and image)  enabled  tries  log
#   grab           optional, kernel bring-up without a serial console: "SKIP COUNT" in 4 KiB
#                  pages; the next start on HiBy's kernel copies that window of RAM to
#                  grab.bin before it is reused (a kernel started with log_buf_len= and a
#                  memory hole keeps its log there across the reset: see README)
#   zram.conf      optional, "size_mb=N": swap size in MiB, 0 = no swap (Settings writes it)
#   trace          optional, bring-up: snapshots of the ByOS kernel's log go to k4trace.txt
#   deadman        optional, for tests without anybody at the player: seconds (600 if empty)
#                  after which a start of the ByOS kernel restarts into HiBy's kernel and turns
#                  the chain off, unless the file has been deleted by then
#   trial_last     written for a trial that the recovery asks for: LABEL SHA256 RESULT SEEN
# The image (xImage, 3.7 MB) is looked for in K and then on the card (ByOS/kernel): the data
# partition is small and HiBy's library database needs its room.
K=${BYOSK_DIR:-/usr/data/hibymod/kernel}
SDM=${BYOSK_SD:-/usr/data/mnt/sd_0}
FLAGS=${BYOSK_FLAGS:-/data}
R=${REC_DIR:-/usr/data/hibymod/recovery}
TMPD=${REC_TMP:-/tmp/hibymod}
KO=$K/byos_ramboot.ko
SUMS=$K/SHA256SUMS
WDT=120            # seconds the new kernel has to bring hibyguard (or this script) up
MAXTRIES=2
ZRAM_MB=${BYOSK_ZRAM_MB:-24}     # default swap size in MiB (K/zram.conf overrides it)

log()
{
    mkdir -p $TMPD 2>/dev/null
    m="$(date '+%Y-%m-%d %H:%M:%S' 2>/dev/null) [$(cut -d' ' -f1 /proc/uptime)] $*"
    echo "$m" >> $TMPD/kernel.txt 2>/dev/null
    echo "$m" >> $K/log 2>/dev/null
    [ -t 1 ] && echo "$*"
    return 0
}
trim_log()
{
    [ -f $K/log ] && [ "$(wc -l < $K/log)" -gt 300 ] && tail -n 150 $K/log > $K/log.new && mv -f $K/log.new $K/log
    return 0
}
num() { n=$(cat "$1" 2>/dev/null); case "$n" in ''|*[!0-9]*) n=0 ;; esac; echo $n; }
on_byos_kernel() { [ -e ${REC_SYS:-/sys}/block/zram0 ]; }
sd_ok() { grep -qE " (/usr)?/data/mnt/sd_0 " ${REC_MOUNTS:-/proc/mounts} 2>/dev/null; }
sha_of() { sha256sum < "$1" 2>/dev/null | cut -d' ' -f1; }
want_of() { awk -v n="$1" '$2 == n { print $1; exit }' $SUMS 2>/dev/null; }

# The way out by hand: the "previous song" key held while the player starts keeps this start
# on HiBy's kernel. R3 II (2025): the key is PC28, active high (keyboard_gpio_add's parameter
# "gpio=PC28 code=165 tag=KEY_PREVIOUSSONG active_level=high"); port C's pin levels are at
# 0x10010200 and bit 28 is the lowest bit of the first hex digit. Read twice: no glitches.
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

find_image()
{
    for d in $K $SDM/ByOS/kernel; do
        [ -f $d/xImage ] && { echo $d/xImage; return 0; }
    done
    return 1
}

# ------------------------------------------------------------------ on the ByOS kernel
# Size of the swap in MiB: "size_mb=N" in K/zram.conf (written by Settings; 0 = off), else the
# default. The RAM it may really take (mem_limit) is half of it: music-player data compresses
# 2:1 or better, and a swap that could eat more than that would starve the page cache.
zram_mb()
{
    n=$(sed -n 's/^size_mb=\([0-9][0-9]*\)$/\1/p' $K/zram.conf 2>/dev/null | head -n 1)
    [ -n "$n" ] || n=$ZRAM_MB
    [ $n -gt 64 ] && n=64
    echo $n
}

# Brings the swap to the configured size; also on a running system (Settings calls "zram"
# after a change): the old swap is emptied back into RAM first, which can fail when RAM is
# short, and then the old size stays until the next start.
zram_on()
{
    on_byos_kernel || { log "zram: this kernel has none"; return 1; }
    mb=$(zram_mb)
    cur=$(( $(cat /sys/block/zram0/disksize 2>/dev/null || echo 0) / 1048576 ))
    if grep -q zram0 /proc/swaps 2>/dev/null; then
        [ $cur -eq $mb ] && return 0
        swapoff /dev/zram0 2>/dev/null || { log "zram: cannot empty the $cur MB swap now (RAM short): $mb MB from the next start"; return 1; }
    fi
    [ $cur -ne 0 ] && echo 1 > /sys/block/zram0/reset 2>/dev/null
    [ $mb -eq 0 ] && { log "zram: off (zram.conf)"; return 0; }
    [ -e /dev/zram0 ] || mknod /dev/zram0 b $(sed 's/:/ /' /sys/block/zram0/dev)
    echo lz4 > /sys/block/zram0/comp_algorithm 2>/dev/null
    echo 1 > /sys/block/zram0/max_comp_streams 2>/dev/null
    echo ${mb}M > /sys/block/zram0/disksize || { log "zram: disksize refused"; return 1; }
    echo $((mb / 2))M > /sys/block/zram0/mem_limit 2>/dev/null
    mkswap /dev/zram0 >/dev/null 2>&1 && swapon /dev/zram0 || { log "zram: swapon failed"; return 1; }
    echo 100 > /proc/sys/vm/swappiness 2>/dev/null
    echo 0 > /proc/sys/vm/page-cluster 2>/dev/null      # zram: no read-ahead of swap
    log "zram: $(grep zram0 /proc/swaps | awk '{print $3}') kB of swap ($mb MB, at most $((mb / 2)) MB of RAM)"
}

# Bring-up without a console: with K/trace present, snapshots of the new kernel's log and of
# the system's state go to K/k4trace.txt (flash), so they survive whatever happens next.
trace()
{
    [ -f $K/trace ] || return 0
    (
        for w in 0 12 25 45 80 140 220; do
            sleep $((w - ${last:-0})); last=$w
            {
                echo "=== $(uname -v) up $(cut -d' ' -f1 /proc/uptime) s (snapshot at +$w)"
                echo "udc: $(cat /sys/kernel/config/usb_gadget/*/UDC 2>&1)"
                echo "modules: $(grep -c . /proc/modules)  swaps: $(grep -c zram /proc/swaps)"
                grep -E "^(MemFree|MemAvailable|Cached|SwapTotal|SwapFree)" /proc/meminfo
                ps 2>/dev/null | grep -E "hiby_player|hibyshell|hibyguard|sys_server|adbd" | grep -v grep
                dmesg | tail -c 48000
            } > $K/k4trace.new 2>&1
            mv -f $K/k4trace.new $K/k4trace.txt; sync
        done
    ) </dev/null >/dev/null 2>&1 &
}

# The start counts as good once the player has been up for a while. Until hibyguard holds the
# watchdog (it does not run in safe mode or with guard_off) the one armed for the start is
# still counting: stop it here, as the last thing, when nobody else is going to feed it.
confirm()
{
    (
        t=0; up=0
        while [ $t -lt 100 ]; do
            sleep 5; t=$((t + 5))
            if pidof hiby_player >/dev/null 2>&1; then up=$((up + 5)); else up=0; fi
            [ $up -ge 30 ] && break
        done
        if [ $up -ge 30 ]; then
            rm -f $K/tries; echo "$(uname -v)" > $K/ok; sync
            log "ByOS kernel confirmed (player up, $(grep -c . /proc/modules) modules, swap $(awk '/SwapTotal/{print $2}' /proc/meminfo) kB)"
            pidof hibyguard >/dev/null 2>&1 || devmem 0x10002004 32 0 >/dev/null 2>&1
        else
            # the firmware's own supervision deals with a player that does not stay up; this
            # start simply stays counted, and the armed watchdog is left alone
            log "ByOS kernel NOT confirmed: the player did not stay up for 30 s"
            sync
        fi
    ) </dev/null >/dev/null 2>&1 &
}

# ------------------------------------------------------------------ a kernel on trial
# The recovery can start another image for three minutes: "byosk=LABEL,t" on its command line says so.
# Whatever happens, the next start is HiBy's kernel and the usual one after it: K/tries, K/enabled and
# the usual image are not touched, the start never counts as a failed one, and the kernel restarts
# by itself at 180 s (byos_deadline) even if nothing in here works.
trial_label() { sed -n 's/.* byosk=\([^ ,]*\),t\( .*\)*$/\1/p' ${REC_CMDLINE:-/proc/cmdline} 2>/dev/null; }
trial_result()   # RESULT: keeps the label and the hash of the line that announced the trial
{
    read -r tl ts x < $K/trial_last 2>/dev/null || return 1
    echo "$tl $ts $1 0" > $K/trial_last.new && mv -f $K/trial_last.new $K/trial_last && sync
}
trial_watch()
{
    uncount
    (
        t=0; up=0
        while [ $t -lt 100 ]; do
            sleep 5; t=$((t + 5))
            if pidof hiby_player >/dev/null 2>&1; then up=$((up + 5)); else up=0; fi
            [ $up -ge 30 ] && break
        done
        r=failed; [ $up -ge 30 ] && r=ok
        trial_result $r
        log "trial of $1: $r ($(grep -c . /proc/modules) modules, swap $(awk '/SwapTotal/{print $2}' /proc/meminfo) kB)"
        # what is left of the three minutes is for the person to look around
        while [ $r = ok ] && [ $(cut -d. -f1 /proc/uptime) -lt 165 ]; do sleep 5; done
        log "trial of $1: over, restarting"
        sync
        restart
    ) </dev/null >/dev/null 2>&1 &
}
# by hibyguard; 90 s later still here: the SoC watchdog by hand, as the kernel's own restart handler sets it
restart()
{
    [ -x /usr/data/hibymod/shell/hibyguard ] && /usr/data/hibymod/shell/hibyguard reboot
    sleep 90
    devmem 0x10002004 32 0; devmem 0x10002000 32 0xa0; devmem 0x1000200c 32 0x402; devmem 0x10002004 32 1
}

deadman()
{
    [ -f $K/deadman ] || return 0
    s=$(num $K/deadman); [ $s -ge 60 ] || s=600
    log "deadman: back to HiBy's kernel in $s s unless $K/deadman is deleted"
    (
        t=0
        while [ $t -lt $s ]; do sleep 10; t=$((t + 10)); [ -f $K/deadman ] || exit 0; done
        rm -f $K/deadman $K/enabled
        log "deadman: not cancelled in $s s: chain off, restarting into HiBy's kernel"
        sync
        restart
    ) </dev/null >/dev/null 2>&1 &
}

# ------------------------------------------------------------------ on HiBy's kernel
# one "failed start" less in the firmware's counter (hiby_player.sh raised it for this start,
# and will raise it again on the ByOS kernel): the start that only chains is not a failure
uncount()
{
    n=$(num $FLAGS/.hibymod_bootfail)
    [ $n -gt 0 ] || return 0
    echo $((n - 1)) > $FLAGS/.hibymod_bootfail.new && mv -f $FLAGS/.hibymod_bootfail.new $FLAGS/.hibymod_bootfail
}

usb_detach()
{
    for g in /sys/kernel/config/usb_gadget/*; do
        [ -f $g/UDC ] && [ -n "$(cat $g/UDC 2>/dev/null)" ] && echo "" > $g/UDC 2>/dev/null
    done
    return 0
}

# back as it was after a module that refused its image
usb_attach()
{
    for g in /sys/kernel/config/usb_gadget/*; do
        [ -f $g/UDC ] && [ -z "$(cat $g/UDC 2>/dev/null)" ] && ls /sys/class/udc/ > $g/UDC 2>/dev/null
    done
    return 0
}
count_again() { n=$(num $FLAGS/.hibymod_bootfail); echo $((n + 1)) > $FLAGS/.hibymod_bootfail; }

# The recovery: a menu that can open here, before anything else has started. 0 = go on, 10 = stay on HiBy's
# kernel, 11 = start the trial it left in $TMPD. Any other end is as if it were not there.
gate()
{
    [ -f $R/recovery.sh ] || return 0
    /bin/sh $R/recovery.sh gate </dev/null >/dev/null 2>&1; rc=$?
    case $rc in 0|10|11) return $rc ;; esac
    log "recovery: ended with code $rc: ignored"
    killall -9 byosrecovery 2>/dev/null
    rm -rf $TMPD/recovery_open $TMPD/recovery_ran $TMPD/install.lock
    [ ! -f $TMPD/rec.mounted ] || { umount $SDM 2>/dev/null || umount -l $SDM 2>/dev/null; rm -f $TMPD/rec.mounted; }
    return 0
}
trial_start()    # the image and what it must be were left by the recovery; returns only if it did not start
{
    read -r tl ts < $TMPD/recovery.trial 2>/dev/null || return 1
    img=$TMPD/trial.xImage
    if [ -n "$ts" ] && [ "$(sha_of $img)" = "$ts" ] && [ "$(sha_of $KO)" = "$(want_of byos_ramboot.ko)" ]; then
        uncount
        log "trial of $tl: starting it for 3 minutes"
        trim_log
        usb_detach
        sync
        insmod $KO image=$img go=1 wdt=$WDT quiesce=1 "cmdline=\"$(cat ${REC_CMDLINE:-/proc/cmdline}) byosk=$tl,t byos_deadline=180\""
        rc=$?
        usb_attach
        count_again
        log "the module refused to start $tl (rc=$rc): $(dmesg | grep byos_ramboot | tail -n 1)"
    else
        log "trial of $tl: the image or the module does not match"
    fi
    rm -f $img $TMPD/recovery.trial
    trial_result refused
    return 1
}

# $1 = 1: wait for the card (start-up; the firmware mounts it a few seconds after us)
start()
{
    [ -f $KO ] && [ -f $SUMS ] || { log "not installed ($KO, SHA256SUMS)"; return 1; }
    img=$(find_image)
    if [ -z "$img" ] && [ "$1" = 1 ]; then
        i=0
        while [ $i -lt 8 ] && [ ! -e /sys/block/mmcblk0 ]; do sleep 0.5; i=$((i + 1)); done
        if [ -e /sys/block/mmcblk0 ]; then
            i=0
            while [ $i -lt 30 ] && ! sd_ok; do sleep 0.5; i=$((i + 1)); done
        fi
        img=$(find_image)
    fi
    [ -n "$img" ] || { log "no image (xImage in $K or on the card in ByOS/kernel): HiBy's kernel stays"; return 1; }
    [ "$(sha_of $KO)" = "$(want_of byos_ramboot.ko)" ] && [ -n "$(want_of byos_ramboot.ko)" ] ||
        { log "byos_ramboot.ko does not match SHA256SUMS: HiBy's kernel stays"; return 1; }
    [ "$(sha_of $img)" = "$(want_of xImage)" ] && [ -n "$(want_of xImage)" ] ||
        { log "$img does not match SHA256SUMS: HiBy's kernel stays"; return 1; }

    t=$(num $K/tries)
    echo $((t + 1)) > $K/tries.new && mv -f $K/tries.new $K/tries || { log "cannot write $K/tries"; return 1; }
    uncount
    log "starting $img (attempt $((t + 1)) of $MAXTRIES)"
    trim_log
    sync
    case "$img" in $SDM/*) mount -o remount,ro $SDM 2>/dev/null ;; esac
    usb_detach
    sync
    if [ -f $K/deadman ]; then
        # test start: the kernel's own time box (byos_deadline, a minute after the script's)
        s=$(num $K/deadman); [ $s -ge 60 ] || s=600
        insmod $KO image=$img go=1 wdt=$WDT quiesce=1 "cmdline=\"$(cat /proc/cmdline) byos_deadline=$((s + 60))\""
    else
        insmod $KO image=$img go=1 wdt=$WDT quiesce=1
    fi
    rc=$?
    # only reached when the module refused the image: nothing was started
    case "$img" in $SDM/*) mount -o remount,rw $SDM 2>/dev/null ;; esac
    usb_attach
    echo $t > $K/tries
    count_again
    log "the module refused to start it (rc=$rc): $(dmesg | grep byos_ramboot | tail -n 1)"
    sync
    return 1
}

case "$1" in
  boot)
    if on_byos_kernel; then
        trace
        zram_on
        sync
        trial=$(trial_label)
        if [ -n "$trial" ]; then trial_watch "$trial"; exit 0; fi
        confirm
        deadman
        exit 0
    fi
    if [ -f $K/grab ]; then
        read gs gc < $K/grab; rm -f $K/grab
        case "$gs$gc" in ''|*[!0-9]*) ;; *) dd if=/dev/mem of=$K/grab.bin bs=4096 skip=$gs count=$gc 2>/dev/null; sync ;; esac
    fi
    gate; rc=$?
    if [ $rc = 11 ]; then trial_start; rm -f $TMPD/recovery_gate; gate; rc=$?; fi      # refused: the menu says so
    if [ $rc != 0 ]; then log "recovery: this start stays on HiBy's kernel"; exit 0; fi
    [ -f $K/enabled ] || exit 0
    [ -f $FLAGS/.hibymod_safe ] || [ -f $FLAGS/.hibymod_nokernel ] && exit 0
    if [ ! -f $TMPD/recovery_ran ] && key_held; then
        log "previous-song key held at start: this start stays on HiBy's kernel"
        exit 0
    fi
    t=$(num $K/tries)
    if [ $t -ge $MAXTRIES ]; then
        [ -f $TMPD/kernel_off_logged ] || { log "$t starts of the ByOS kernel were not confirmed: staying on HiBy's kernel (byoskernel.sh on tries again)"; mkdir -p $TMPD; touch $TMPD/kernel_off_logged; }
        exit 0
    fi
    start 1
    exit 0
    ;;
  try)
    on_byos_kernel && { echo "already on the ByOS kernel"; exit 0; }
    start 0
    exit 1
    ;;
  zram)
    zram_on
    exit $?
    ;;
  on)
    touch $K/enabled && rm -f $K/tries && sync && echo "ByOS kernel: on (from the next start)"
    ;;
  off)
    rm -f $K/enabled; sync; echo "ByOS kernel: off (the next start stays on HiBy's kernel)"
    ;;
  status)
    echo "running: $(uname -r) $(uname -v)"
    on_byos_kernel && echo "kernel: ByOS (zram)" || echo "kernel: HiBy's"
    [ -f $K/enabled ] && echo "chain: on" || echo "chain: off"
    echo "unconfirmed starts: $(num $K/tries) of $MAXTRIES"
    img=$(find_image) && echo "image: $img" || echo "image: not found"
    if [ -n "$img" ] && [ -f $SUMS ]; then
        [ "$(sha_of $img)" = "$(want_of xImage)" ] && echo "image hash: ok" || echo "image hash: DIFFERENT"
        [ "$(sha_of $KO)" = "$(want_of byos_ramboot.ko)" ] && echo "module hash: ok" || echo "module hash: DIFFERENT"
    fi
    if on_byos_kernel; then
        cat /proc/swaps
        [ -f /sys/block/zram0/mm_stat ] && echo "zram mm_stat (orig compr mem_used limit max same): $(cat /sys/block/zram0/mm_stat)"
        grep -E "^(MemFree|MemAvailable|SwapTotal|SwapFree)" /proc/meminfo
    fi
    tail -n 6 $K/log 2>/dev/null
    ;;
  *)
    sed -n '2,13p' "$0" | sed 's/^# \{0,1\}//'
    exit 1
    ;;
esac
exit 0
