#!/bin/bash
# hibyguard's memory-pressure policy (src/hibyguard.c run(), unchanged) against scripted scenarios on a
# virtual clock: /proc, the process list and the files are faked by linker wraps (tests/guard_test.c).
# Does not touch the device.
#   bash tests/guard_test.sh                 the five scenarios with checks
#   GUARD_SRC=/path/old_hibyguard.c GUARD_OLD=1 bash tests/guard_test.sh   what another guard does (no checks)
set -e
cd "$(dirname "$0")/.."
SRC=$(realpath "${GUARD_SRC:-src/hibyguard.c}")
D=/tmp/guard_test_bin; mkdir -p $D
W=""; for f in open mkdir access stat unlink rename opendir readdir closedir kill clock_gettime time nanosleep sleep mlockall syscall dup2 setsid close ioctl sync pause; do W="$W -Wl,--wrap=$f"; done
gcc -O0 -g -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -Wall -Wno-unused-function -Wno-builtin-declaration-mismatch -Wno-format-truncation $GT_CFLAGS -Isrc -DGUARD_SRC="\"$SRC\"" $W -o $D/guard_test tests/guard_test.c
rc=0
for s in lowstable thrash thrashsmall zram asked; do [ $s = asked ] && [ -n "$GUARD_OLD" ] && continue; $D/guard_test $s || rc=1; done
rm -rf /tmp/guard_test.*
exit $rc
