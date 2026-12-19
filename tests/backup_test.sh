#!/bin/bash
# ByOS backups (src/backup_core.inc.c) on the PC: make, read with tar, restore, refuse damaged and
# hostile archives, secrets on/off, pruning. No device.
#   bash tests/backup_test.sh
set -e
cd "$(dirname "$0")/.."
gcc -O1 -g -Wall -Wextra -Wno-unused-function -Wno-sign-compare -Wno-unused-parameter -Wno-format-truncation -fsanitize=address,undefined \
  -Isrc -o /tmp/backup_test tests/backup_test.c
/tmp/backup_test
