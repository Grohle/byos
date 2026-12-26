#!/bin/sh
# install.sh: puts the recovery into a player that already has the ByOS kernel (os/kernel44/ramboot), from the folder it
# is in (os/recovery/pack.sh makes that folder). Run it on the player. Nothing is flashed: files in /usr/data/hibymod.
#
# Everything is copied beside the old files and read back from the flash before any name changes; byoskernel.sh, the one
# that calls the recovery, comes last. A power cut in between leaves a player that starts as before.
S=$(cd "$(dirname "$0")" && pwd)
HM=${HIBYOS_HM:-/usr/data/hibymod}; K=$HM/kernel; R=$HM/recovery
die() { rm -f $R/*.new $K/byoskernel.sh.new $K/images.new $K/prev.new; sync; echo "NOT INSTALLED: $*"; exit 1; }
sha() { sha256sum < "$1" 2>/dev/null | cut -d' ' -f1; }

cd $S && sha256sum -c SHA256SUMS >/dev/null 2>&1 || die "a file of the package is damaged"
[ -f $K/byoskernel.sh ] && [ -f $K/SHA256SUMS ] || die "the ByOS kernel is not installed here"
sh -n kernel/byoskernel.sh && sh -n recovery/recovery.sh || die "a script does not parse"
[ "$(df -k $HM | awk 'NR == 2 { print $4 }')" -gt 1500 ] || die "less than 1.5 MB free"
mkdir -p $R || die "cannot write"
kf="byoskernel.sh images"; [ -f $K/prev ] || [ ! -f kernel/prev ] || kf="$kf prev"
for f in byosrecovery recovery.sh VERSION SHA256SUMS; do cp recovery/$f $R/$f.new || die "copy of $f"; done
for f in $kf; do cp kernel/$f $K/$f.new || die "copy of $f"; done
chmod 755 $R/byosrecovery.new $R/recovery.sh.new $K/byoskernel.sh.new
sync; echo 3 > /proc/sys/vm/drop_caches 2>/dev/null
for f in byosrecovery recovery.sh VERSION SHA256SUMS; do [ "$(sha $R/$f.new)" = "$(sha recovery/$f)" ] || die "$f does not read back"; done
for f in $kf; do [ "$(sha $K/$f.new)" = "$(sha kernel/$f)" ] || die "$f does not read back"; done
[ -f $K/byoskernel.sh.prev ] || cp -p $K/byoskernel.sh $K/byoskernel.sh.prev || die "copy of the old byoskernel.sh"
for f in byosrecovery recovery.sh VERSION SHA256SUMS; do mv -f $R/$f.new $R/$f || die "rename of $f"; done
sync
for f in $kf; do [ $f = byoskernel.sh ] || mv -f $K/$f.new $K/$f; done
sync; mv -f $K/byoskernel.sh.new $K/byoskernel.sh; sync
/bin/sh $R/recovery.sh selftest && echo "recovery $(cat $R/VERSION) installed"
