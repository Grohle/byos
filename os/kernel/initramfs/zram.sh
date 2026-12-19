# shellcheck shell=sh
# zram swap for the Letux 7.4 initramfs (HiBy R3 II 2025 / R1, 64 MB RAM).
# Sourced by init-r3ii and init-prod (os/kernel/patches/0001), copied into the
# initramfs as /zram.sh. Needs CONFIG_SWAP, CONFIG_ZRAM (built-in, so zram0
# exists at boot), CONFIG_ZRAM_BACKEND_LZ4 (os/kernel/config/zram.config) and
# the busybox applets mkswap/swapon/swapoff.
#
# Defaults keep the pool small: the CPU is a single 1.1 GHz core that also
# decodes audio, and zram trades CPU for RAM. disksize is the uncompressed
# size the kernel may swap out; mem_limit caps the RAM the compressed pool
# may take (with lz4 at ~2.5:1, 32 MiB of pages fit in ~13 MiB).
# Override any ZRAM_* in a zram.conf (shell syntax) read by zram_conf; set
# ZRAM=off there to keep swap off for that boot.
ZRAM=${ZRAM:-on}
ZRAM_DISKSIZE=${ZRAM_DISKSIZE:-32M}
ZRAM_MEMLIMIT=${ZRAM_MEMLIMIT:-14M}
ZRAM_ALGO=${ZRAM_ALGO:-lz4}
ZRAM_PRIO=${ZRAM_PRIO:-100}
ZRAM_SWAPPINESS=${ZRAM_SWAPPINESS:-80}
ZRAM_PAGECLUSTER=${ZRAM_PAGECLUSTER:-0}

zram_log() {
    if command -v k > /dev/null 2>&1; then k "zram: $*"; else echo "zram: $*" > /dev/kmsg; fi
}

# zram_conf <file>: read overrides if the file exists (card or userdata)
zram_conf() {
    [ -r "$1" ] || return 0
    . "$1"
    zram_log "settings from $1"
}

zram_start() {
    [ "$ZRAM" = off ] && { zram_log "off (ZRAM=off)"; return 0; }
    Z=/sys/block/zram0
    [ -d $Z ] || { zram_log "no $Z (kernel without CONFIG_ZRAM?)"; return 1; }
    grep -q '^/dev/zram0 ' /proc/swaps 2>/dev/null && { zram_log "already on"; return 0; }
    # the algorithm must be set before disksize; a reset device accepts both
    echo "$ZRAM_ALGO" > $Z/comp_algorithm 2>/dev/null ||
        zram_log "algorithm $ZRAM_ALGO refused, using $(cat $Z/comp_algorithm)"
    echo "$ZRAM_DISKSIZE" > $Z/disksize || { zram_log "disksize $ZRAM_DISKSIZE refused"; return 1; }
    echo "$ZRAM_MEMLIMIT" > $Z/mem_limit || zram_log "mem_limit $ZRAM_MEMLIMIT refused"
    mkswap /dev/zram0 > /dev/null 2>&1 || { zram_log "mkswap failed"; echo 1 > $Z/reset; return 1; }
    swapon -p "$ZRAM_PRIO" /dev/zram0 || { zram_log "swapon failed"; echo 1 > $Z/reset; return 1; }
    echo "$ZRAM_SWAPPINESS" > /proc/sys/vm/swappiness
    echo "$ZRAM_PAGECLUSTER" > /proc/sys/vm/page-cluster
    zram_log "on: algorithm $(cat $Z/comp_algorithm) disksize $ZRAM_DISKSIZE mem_limit $ZRAM_MEMLIMIT swappiness $ZRAM_SWAPPINESS page-cluster $ZRAM_PAGECLUSTER"
}

zram_stop() {
    grep -q '^/dev/zram0 ' /proc/swaps 2>/dev/null && swapoff /dev/zram0
    echo 1 > /sys/block/zram0/reset 2>/dev/null
    zram_log "off"
}

# one line for logs/inventory: orig/compr/used bytes from mm_stat, swap use
zram_stat() {
    Z=/sys/block/zram0
    [ -r $Z/mm_stat ] || { echo "zram: none"; return 0; }
    set -- $(cat $Z/mm_stat)
    echo "zram: orig $1 compr $2 used $3 limit $4 max_used $5 same $6 compacted $7" \
        "| $(grep '^/dev/zram0 ' /proc/swaps | awk '{ print "swap used " $4 " of " $3 " KiB" }')"
}

# one line per call for a soak log: uptime, zram, free memory, swap traffic
zram_sample() {
    echo "$(cut -d' ' -f1 /proc/uptime) s $(zram_stat)" \
        "| $(awk '$1 == "MemAvailable:" || $1 == "SwapFree:" { printf "%s %s kB ", $1, $2 }' /proc/meminfo)" \
        "| $(awk '$1 == "pswpin" || $1 == "pswpout" || $1 == "pgmajfault" { printf "%s %s ", $1, $2 }' /proc/vmstat)"
}
