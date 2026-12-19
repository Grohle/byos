#!/bin/sh
# Ajusta la RAM libre del guest a los presupuestos medidos en el HiBy.
#   coexist: perfil clasico (memhog mlock, deja ~10 MB disponibles)
#   solo:    perfil clasico (deja ~38 MB disponibles)
#   real:    como coexist pero con memoria realista: parte anon swappable + parte file-backed evictable
#   own:     OS propio (sin hiby_player ni HGL DMA): deja ~24 MB disponibles, mismo reparto realista
#   <kB>:    objetivo directo en kB (perfil clasico)
case "$1" in
    coexist) target=10240; mode=lock ;;
    solo)    target=38912; mode=lock ;;
    real)    target=10240; mode=split ;;
    own)     target=24576; mode=split ;;
    *)       target=${1:-10240}; mode=lock ;;
esac
avail=$(awk '/MemAvailable/{print $2}' /proc/meminfo)
hog=$(( (avail - target) / 1024 ))
if [ $hog -gt 0 ]; then
    if [ "$mode" = split ]; then
        # anon (swappable) determines MemAvailable; add extra file-backed RSS
        # (evictable code/page-cache) so the RSS mix resembles the real process.
        anon=$hog
        file=$(( hog * 3 / 10 ))
        [ $file -lt 1 ] && file=1
        /hiby/bin/memhog --anon "$anon" --file "$file" &
    else
        /hiby/bin/memhog "$hog" &
    fi
    sleep 2
fi
echo "mem_profile $1 ($mode): objetivo ${target} kB; ahora: $(grep MemAvailable /proc/meminfo)"
grep -E 'MemTotal|MemAvailable|SwapTotal|SwapFree' /proc/meminfo
[ -r /proc/swaps ] && cat /proc/swaps
