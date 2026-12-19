#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
# K1: Letux 7.4 kernel for the HiBy R3 II 2025 and the HiBy R1, with zram swap.
#
# Wraps the pinned ajiekc905/hiby-kernel-7.4 overlay (pins.env): stages a copy
# of it, applies patches/*.patch (init hooks, busybox swap applets), adds
# initramfs/zram.sh and merges config/zram.config into the board defconfigs,
# then runs the overlay's own build.sh. Run on a Linux host (WSL is fine).
#
#   BOARD=r3ii os/kernel/build.sh          R3 II 2025 debug kernel (init-r3ii)
#   BOARD=r1 PROD=1 os/kernel/build.sh     R1 flash kernel (init-prod)
#   ZRAM=0 BOARD=... os/kernel/build.sh    same, unmodified overlay (baseline)
#
# BOARD=r1 without PROD (kexec dev loop, initramfs/init) and BOARD=v1 build
# too: they get the zram kernel config, but their inits have no zram hook.
#
# Needs: git, curl, xz, python3, bc, flex, bison, a mipsel-linux-gnu- GCC in
# PATH (13.3 and 14.2 tested), a static mipsel musl C compiler as $MUSL
# (tool prefix) for busybox/r1screen/r1ring. Nothing is flashed.
#
# Work files under $WORK (default ~/hiby/os-work/kernel): letux/ and sdk66/
# clones, overlay/, overlay-<variant>/, src-<board>-<variant>/ (scratch
# worktree), build-<board>-<variant>/ (output: xImage, vmlinux, dtb, ...,
# K1-manifest.txt).
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/pins.env"
WORK=${WORK:-$HOME/hiby/os-work/kernel}
DL=${DL:-$WORK/downloads}
BOARD=${BOARD:-r3ii}
PROD=${PROD:-}
ZRAM=${ZRAM:-1}
MUSL=${MUSL:-/opt/mipsel-musl/bin/mipsel-linux-musl-}
if [ "$ZRAM" = 1 ]; then V=zram; else V=base; fi
B=$BOARD${PROD:+prod}
log() { echo "k1: $*"; }
die() { echo "k1: $*" >&2; exit 1; }
mkdir -p "$WORK" "$DL"

# 1. the pinned overlay, and its own pins must be the ones in pins.env
OVL=$WORK/overlay
[ -d "$OVL/.git" ] || git clone -q --no-checkout "$OVERLAY_REPO" "$OVL"
git -C "$OVL" cat-file -e "$OVERLAY_BASE^{commit}" 2>/dev/null || git -C "$OVL" fetch -q origin "$OVERLAY_BASE"
ob=$(git -C "$OVL" show "$OVERLAY_BASE:build.sh")
for p in "BASE:-$LETUX_BASE" "SDKBASE:-$SDK_BASE" "BRANCH=$LETUX_BRANCH"; do
  grep -qF "$p" <<< "$ob" || die "overlay build.sh does not pin $p"
done

# 2. staged overlay: the pinned files plus, for ZRAM=1, the K1 changes
STAGE=$WORK/overlay-$V
rm -rf "$STAGE"
mkdir -p "$STAGE"
git -C "$OVL" archive "$OVERLAY_BASE" | tar -x -C "$STAGE"
if [ "$ZRAM" = 1 ]; then
  for p in "$HERE"/patches/*.patch; do
    log "apply $(basename "$p")"
    (cd "$STAGE" && git apply --whitespace=nowarn "$p") || die "patch failed: $p"
  done
  cp "$HERE/initramfs/zram.sh" "$STAGE/initramfs/zram.sh"
  for d in "$STAGE"/*_defconfig; do
    python3 -I - "$d" "$HERE/config/zram.config" <<'EOF'
import re, sys
dc, frag = sys.argv[1], sys.argv[2]
add = [l.rstrip('\n') for l in open(frag) if l.startswith('CONFIG_')]
syms = {re.match(r'CONFIG_(\w+)=', l).group(1) for l in add}
keep = []
for l in open(dc):
    m = re.match(r'(?:# )?CONFIG_(\w+)(?:=| is not set)', l)
    if m and m.group(1) in syms:
        continue
    keep.append(l.rstrip('\n'))
open(dc, 'w').write('\n'.join(keep + ['# K1 zram (os/kernel/config/zram.config)'] + add) + '\n')
EOF
  done
  log "zram config merged into $(cd "$STAGE" && echo *_defconfig)"
fi

# 3. BusyBox 1.37.0 source, size and sha256 checked
TB=$DL/$(basename "$BUSYBOX_URL")
ok_tb() { [ -f "$TB" ] && [ "$(stat -c %s "$TB")" = "$BUSYBOX_SIZE" ] && sha256sum "$TB" | grep -q "^$BUSYBOX_SHA256 "; }
if ! ok_tb; then
  rm -f "$TB"
  curl -fL --retry 3 -o "$TB.part" "$BUSYBOX_URL"
  mv "$TB.part" "$TB"
  ok_tb || die "$TB: size or sha256 mismatch (want $BUSYBOX_SIZE B, $BUSYBOX_SHA256)"
fi
BBSRC=$WORK/src-busybox/busybox-1.37.0
if [ ! -f "$BBSRC/Makefile" ]; then
  rm -rf "$WORK/src-busybox"; mkdir -p "$WORK/src-busybox"
  tar -xjf "$TB" -C "$WORK/src-busybox"
fi
BBOUT=$WORK/busybox-$V
stamp=$(sha256sum "$STAGE/initramfs/mkbusybox.sh" | cut -c1-16)
if [ ! -x "$BBOUT/busybox" ] || [ "$(cat "$BBOUT/.k1stamp" 2>/dev/null)" != "$stamp" ]; then
  log "busybox ($V applets)"
  MUSL=$MUSL sh "$STAGE/initramfs/mkbusybox.sh" "$BBSRC" "$BBOUT" > "$WORK/busybox-$V.log" 2>&1 ||
    { tail -20 "$WORK/busybox-$V.log"; die "busybox build failed"; }
  echo "$stamp" > "$BBOUT/.k1stamp"
fi
if [ "$ZRAM" = 1 ]; then
  for a in mkswap swapon swapoff; do grep -q "^CONFIG_${a^^}=y" "$BBOUT/.config" || die "busybox without $a"; done
fi

# 4. the kernel, by the overlay's build.sh (pins, transplants, patches, checks)
SRC=$WORK/src-$B-$V
OUT=$WORK/build-$B-$V
log "kernel BOARD=$BOARD PROD=${PROD:-} variant $V -> $OUT"
rc=0
WORK=$WORK CLONE=$WORK/letux SDK=$WORK/sdk66 BUSYBOX=$BBOUT/busybox MUSL=$MUSL \
  BOARD=$BOARD PROD=$PROD SRC=$SRC OUT=$OUT bash "$STAGE/build.sh" > "$OUT.log" 2>&1 || rc=$?
grep -E "config drift|^xImage|FAILED|error:" "$OUT.log" || true
[ "$rc" = 0 ] || die "overlay build.sh failed ($rc), see $OUT.log"
if grep -q "config drift" "$OUT.log"; then die "config drift, see $OUT.log"; fi

# 5. checks and manifest
cfg=$OUT/.config
text=$(awk '$3 == "_text" { print $1 }' "$OUT/System.map")
sz=$(stat -c %s "$OUT/xImage")
[ "$text" = 80010000 ] || die "_text 0x$text"
[ "$sz" -le 5242880 ] || die "xImage $sz B > 5242880"
if [ "$ZRAM" = 1 ]; then
  for c in SWAP ZRAM ZSMALLOC ZRAM_BACKEND_LZ4 ZRAM_DEF_COMP_LZ4 COMPACTION LZ4_COMPRESS; do
    grep -qx "CONFIG_$c=y" "$cfg" || die "CONFIG_$c not y"
  done
  for s in zram_init zs_malloc __se_sys_swapon compact_zone; do
    grep -q " [tT] $s$" "$OUT/System.map" || die "symbol $s missing"
  done
  grep -q "^file /zram.sh " "$OUT/initramfs.list" || die "initramfs without /zram.sh"
fi
{
  echo "K1 kernel build $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "board=$BOARD prod=${PROD:-0} variant=$V"
  echo "overlay=$OVERLAY_REPO $OVERLAY_BASE"
  echo "letux=$LETUX_REPO $LETUX_BASE"
  echo "sdk=$SDK_REPO $SDK_BASE"
  echo "busybox=$BUSYBOX_URL sha256 $BUSYBOX_SHA256"
  echo "k1=$(git -C "$HERE" rev-parse --short HEAD 2>/dev/null || echo unknown) $(cd "$HERE" && cat pins.env config/zram.config initramfs/zram.sh patches/*.patch | sha256sum | cut -c1-16)"
  echo "gcc=$(mipsel-linux-gnu-gcc --version | head -1)"
  echo "uts=$(cat "$OUT/include/generated/utsrelease.h" 2>/dev/null | cut -d'"' -f2)"
  echo "_text=0x$text"
  echo "xImage=$sz bytes, $((5242880 - sz)) free of 5242880"
  echo "vmlinux.strip=$(stat -c %s "$OUT/vmlinux.strip") bytes"
  grep -E "^CONFIG_(SWAP|ZRAM|ZSMALLOC|ZRAM_BACKEND_LZ4|ZRAM_DEF_COMP|COMPACTION)=" "$cfg" || echo "(no zram config)"
  echo "busybox=$(stat -c %s "$BBOUT/busybox") bytes"
  (cd "$OUT" && sha256sum xImage vmlinux.strip ./*.dtb "$BBOUT/busybox")
} > "$OUT/K1-manifest.txt"
cat "$OUT/K1-manifest.txt"
