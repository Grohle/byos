#!/bin/sh
# pack.sh: the folder that install.sh installs from.
#
#   os/recovery/pack.sh "LABEL IMAGE [FLAGS]"...      ->  out/recovery/pack
#
# One argument per kernel image that the recovery may start: the label it shows, the xImage, and "dl" when the image has
# the come-back deadline (os/kernel44/patches/0007), without which it cannot be tried. The first is the usual one, the
# second the previous one. The images themselves are not packed: they are HiBy's kernel plus patches, each owner's own.
set -eu
cd "$(dirname "$0")/../.."
P=out/recovery/pack
[ -f out/recovery/byosrecovery ] || { echo "run os/recovery/build.sh first" >&2; exit 1; }
[ $# -gt 0 ] || { sed -n '2,9p' "$0"; exit 1; }
rm -rf $P; mkdir -p $P/recovery $P/kernel
cp out/recovery/byosrecovery os/recovery/recovery.sh $P/recovery/
echo "${REC_VERSION:-1.0}" > $P/recovery/VERSION
( cd $P/recovery && sha256sum byosrecovery recovery.sh > SHA256SUMS )
cp os/kernel44/ramboot/byoskernel.sh $P/kernel/
n=0
for a; do
    set -- $a; n=$((n + 1)); s=$(sha256sum < "$2" | cut -d' ' -f1)
    echo "$1 $s ${3:--}" >> $P/kernel/images
    [ $n != 2 ] || echo "$1 $s" > $P/kernel/prev
done
cp os/recovery/install.sh $P/
chmod 755 $P/install.sh $P/recovery/byosrecovery $P/recovery/recovery.sh $P/kernel/byoskernel.sh
( cd $P && find . -type f ! -path ./SHA256SUMS | sort | xargs sha256sum > SHA256SUMS )
if grep -rlq "$(printf '\r')" $P/install.sh $P/recovery/recovery.sh $P/kernel; then echo "a script has Windows line ends" >&2; exit 1; fi
cat $P/kernel/images; du -sk $P | cut -f1
