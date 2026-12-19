#!/bin/sh
# Configure zram0 as compressed swap, like the custom-OS profile.
# usage: zram.sh [disksize_mb] [mem_limit_mb]
# The kernel must have CONFIG_SWAP + CONFIG_ZRAM (+ a backend, LZ4 in the harness).
size=${1:-32}
limit=${2:-16}
D=/sys/block/zram0
if [ ! -d "$D" ]; then
    echo "zram: no $D (kernel without CONFIG_ZRAM?)" >&2
    exit 1
fi
if grep -q zram0 /proc/swaps 2>/dev/null; then
    echo "zram: already active"
    cat /proc/swaps
    exit 0
fi
# A previous run may have left a disksize; reset before changing it.
echo 0 > "$D/disksize" 2>/dev/null || true
if [ -w "$D/mem_limit" ]; then
    echo $((limit * 1024 * 1024)) > "$D/mem_limit"
fi
echo $((size * 1024 * 1024)) > "$D/disksize" || {
    echo "zram: failed to set disksize ${size}M" >&2
    exit 1
}
if command -v mkswap >/dev/null 2>&1; then
    mkswap /dev/zram0 >/dev/null 2>&1 || mkswap -f /dev/zram0 >/dev/null 2>&1
elif [ -x /sbin/mkswap ]; then
    /sbin/mkswap /dev/zram0 >/dev/null 2>&1
fi
if command -v swapon >/dev/null 2>&1; then
    swapon -p 100 /dev/zram0 2>/dev/null || swapon /dev/zram0
elif [ -x /sbin/swapon ]; then
    /sbin/swapon /dev/zram0
fi
echo "zram: disksize=${size}M mem_limit=${limit}M"
cat /proc/swaps
[ -r "$D/mm_stat" ] && echo "zram mm_stat: $(cat "$D/mm_stat")"
