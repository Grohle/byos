#!/bin/bash
# K1 zram runtime test without the device: boots the Letux 7.4 kernel built for
# QEMU malta (apps/harness_vm/scripts/build_letux_malta.sh: same pinned Letux
# commit, MIPS32r2 LE, SWAP + ZRAM + LZ4 + COMPACTION) with mem=63M, like the
# R3 II DTS, and an initramfs holding the K1 busybox, initramfs/zram.sh and
# tests/init-zramtest. Prints the guest log; exit 0 on K1-QEMU-PASS.
#
# The board kernels themselves (Ingenic X1600 drivers) do not boot in QEMU;
# this checks the zram userland and the Letux 7.4 zram/zsmalloc/lz4 code on
# the same ISA, not the board drivers.
#
#   os/kernel/tests/zram_qemu.sh            (after os/kernel/build.sh, ZRAM=1)
#   HOG=56 MEM=63M os/kernel/tests/zram_qemu.sh
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
K=$(cd "$HERE/.." && pwd)
WORK=${WORK:-$HOME/hiby/os-work/kernel}
VM=${VM:-$HOME/hiby/vm}
KERNEL=${KERNEL:-$VM/out/vmlinux-hiby-7.4}
Q=${Q:-$VM/qemu}
BUSYBOX=${BUSYBOX:-$WORK/busybox-zram/busybox}
MUSL=${MUSL:-/opt/mipsel-musl/bin/mipsel-linux-musl-}
MEM=${MEM:-63M}
HOG=${HOG:-48}
T=${T:-$WORK/test-zram-qemu}
GEN=${GEN:-$WORK/letux/usr/gen_init_cpio.c}
[ -x "$BUSYBOX" ] || { echo "no K1 busybox at $BUSYBOX (run os/kernel/build.sh first)" >&2; exit 1; }
[ -f "$KERNEL" ] || { echo "no malta kernel at $KERNEL (apps/harness_vm/scripts/build_letux_malta.sh)" >&2; exit 1; }
rm -rf "$T"
mkdir -p "$T"
"${MUSL}gcc" -static -O2 -Wall -o "$T/memhog" "$HERE/memhog.c"
"${MUSL}strip" "$T/memhog"
if [ -f "$GEN" ]; then
  gcc -O2 -o "$T/gen_init_cpio" "$GEN"
else
  git -C "$WORK/letux" show HEAD:usr/gen_init_cpio.c > "$T/gen_init_cpio.c"
  gcc -O2 -o "$T/gen_init_cpio" "$T/gen_init_cpio.c"
fi
cat > "$T/list" <<EOF
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
dir /proc 0755 0 0
dir /sys 0755 0 0
dir /tmp 1777 0 0
dir /bin 0755 0 0
dir /sbin 0755 0 0
file /bin/busybox $BUSYBOX 0755 0 0
slink /bin/sh busybox 0777 0 0
file /init $HERE/init-zramtest 0755 0 0
file /zram.sh $K/initramfs/zram.sh 0644 0 0
file /memhog $T/memhog 0755 0 0
EOF
"$T/gen_init_cpio" "$T/list" | gzip -9 > "$T/initramfs.cpio.gz"
export LD_LIBRARY_PATH=$Q/usr/lib/x86_64-linux-gnu:$Q/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
timeout "${TIMEOUT:-600}" "$Q/usr/bin/qemu-system-mipsel" -L "$Q/usr/share/qemu" -M malta -cpu 24Kf -m 128 \
  -kernel "$KERNEL" -initrd "$T/initramfs.cpio.gz" -nographic -no-reboot -monitor none -serial stdio \
  -append "console=ttyS0 rdinit=/init mem=$MEM k1hog=$HOG loglevel=4" < /dev/null 2>&1 | tee "$T/guest.log" |
  grep -E "^(===|k1test|zram|algorithm|Filename|/dev/zram0|memhog|ratio|pswp|pgmaj|compact_|K1-|Out of memory|Kernel panic)" || true
grep -q "K1-QEMU-PASS" "$T/guest.log"
