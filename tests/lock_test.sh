#!/bin/bash
# The core of the lock screen (src/lock.inc.c) on the PC: the code, lock.conf (limits, cuts, damage), the waits, the
# clock going backwards, the reset file, restarts while locked. Both models. No device.
#   bash tests/lock_test.sh [-v]
set -e
cd "$(dirname "$0")/.."
for m in "" -DHM_MODEL_R1; do
  gcc -O1 -g -Wall -Wextra -Wno-unused-function -Wno-sign-compare -Wno-unused-parameter -Wno-format-truncation -fsanitize=address,undefined $m \
    -Isrc -o /tmp/lock_test_bin tests/lock_test.c
  /tmp/lock_test_bin "$@"
done
rm -f /tmp/lock_test_bin
