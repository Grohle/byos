#!/bin/bash
# Builds byos_ramboot.ko against a kernel tree configured by os/kernel44/build.sh.
#   build.sh KERNEL_TREE TOOLCHAIN_BIN OUT_DIR
# The sources are copied to OUT_DIR/src first: kbuild leaves its objects next to them.
set -euo pipefail
TREE=$1; TC=$2; OUT=$3
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$OUT/src"
cp "$HERE"/ramboot.h "$HERE"/ramboot_main.c "$HERE"/ramboot_tramp.S "$HERE"/Makefile "$OUT/src/"
export PATH=$TC:$PATH
make -C "$TREE" ARCH=mips CROSS_COMPILE=mips-linux-gnu- "HOSTCC=gcc -fcommon" M="$OUT/src" modules
cp "$OUT/src/byos_ramboot.ko" "$OUT/byos_ramboot.ko"
mips-linux-gnu-strip --strip-debug "$OUT/byos_ramboot.ko"
mips-linux-gnu-modinfo "$OUT/byos_ramboot.ko" 2>/dev/null || strings "$OUT/byos_ramboot.ko" | grep -E "^vermagic="
mips-linux-gnu-nm -u "$OUT/byos_ramboot.ko" | awk '{print $2}' | sort > "$OUT/imports.txt"
sha256sum "$OUT/byos_ramboot.ko"
