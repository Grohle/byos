#!/bin/sh
# build.sh - the recovery menu for the player (HiBy R3 II 2025: MIPS32r2, little endian).
#
#   os/recovery/build.sh        ->  out/recovery/byosrecovery
#
# Static against musl and small: the menu runs before the installation is trusted, so it may
# need nothing from the player but the kernel. Same compiler and flags as the other binary that
# must survive a broken system (tools/wsl/zbuild_guard.sh). The compiler is the pinned one of
# the project (tools/wsl/fetch.sh); the check is repeated here so that this folder builds alone.
set -eu
cd "$(dirname "$0")/../.."
PY=${HIBYOS_PY:-$HOME/hiby/venv/bin/python}
WANT=0.17.1
got=$("$PY" -m ziglang version 2>/dev/null) || got=
if [ "$got" != "$WANT" ]; then
    if [ -n "$got" ] && [ "${HIBYOS_ALLOW_OTHER_ZIG:-0}" = 1 ]; then
        echo "WARNING: ziglang $got instead of the pinned $WANT: the binary will differ" >&2
    else
        echo "ERROR: ziglang $WANT is needed (found: ${got:-none}). See tools/wsl/fetch.sh." >&2
        exit 1
    fi
fi
OUT=out/recovery/byosrecovery
mkdir -p out/recovery
"$PY" -m ziglang cc -target mipsel-linux-musleabihf -mcpu=mips32r2 -Os -static -s -Wall -Wextra \
    -fno-unwind-tables -fno-asynchronous-unwind-tables -o $OUT os/recovery/byosrecovery.c
# The kernel loads what the program headers name. The rest (32 KB of .pdr, that only a debugger reads, and the section
# table) is cut off.
"$PY" - $OUT <<'EOF'
import struct, sys
p = sys.argv[1]; b = bytearray(open(p, "rb").read())
phoff, = struct.unpack_from("<I", b, 28); phentsize, phnum = struct.unpack_from("<HH", b, 42)
end = max(sum(struct.unpack_from("<I", b, phoff + i * phentsize + o)[0] for o in (4, 16)) for i in range(phnum))
struct.pack_into("<I", b, 32, 0); struct.pack_into("<HHH", b, 46, 0, 0, 0)      # no section table
open(p, "wb").write(b[:end])
EOF

# What came out must be what the player runs: a 32-bit little-endian MIPS executable.
hdr=$(od -An -tx1 -N20 $OUT | tr -d ' \n')
case $hdr in
    7f454c46010101*02000800) ;;
    *) echo "ERROR: $OUT is not a 32-bit little-endian MIPS executable ($hdr)" >&2; exit 1 ;;
esac
size=$(wc -c < $OUT)
echo "$OUT: $size bytes"
sha256sum $OUT
# 200 KB is the limit of the design: the folder it lives in shares a small partition.
if [ "$size" -gt 204800 ]; then echo "ERROR: larger than 200 KB" >&2; exit 1; fi
