#!/bin/bash
# zbuild_all.sh [--model r3ii_2025|r1] - builds every binary of the SD payload (tools/make_payload.py
# BINS) for one player, from the repository this script is in, with the pinned zig (fetch.sh).
#
#   bash tools/wsl/zbuild_all.sh                 HiBy R3 II (2025), the default: bin/ and
#                                                out/agent_buds/hibybudsd, the same command lines as
#                                                the single scripts without a model
#   bash tools/wsl/zbuild_all.sh --model r1      HiBy R1: everything compiled with -DHM_MODEL_R1
#   MODEL=r1 bash tools/wsl/zbuild_all.sh        (same)   into bin_r1/ (hibybudsd included)
#
# Then: python tools/make_payload.py [--model r1]. Stops when /mnt/c has less than 20 GB free.
set -e
while [ $# -gt 0 ]; do
    case "$1" in
        --model) MODEL=${2:?--model needs r3ii_2025 or r1}; shift 2 ;;
        --model=*) MODEL=${1#--model=}; shift ;;
        *) echo "usage: zbuild_all.sh [--model r3ii_2025|r1]" >&2; exit 2 ;;
    esac
done
W=$(cd "$(dirname "$0")" && pwd)
. "$W/fetch.sh"; zig_check
export MODEL=${MODEL:-r3ii_2025}
model_setup
export R=$(cd "$W/../.." && pwd)
free=$(df -BG --output=avail /mnt/c 2>/dev/null | tail -1 | tr -dc 0-9)
if [ -n "$free" ] && [ "$free" -lt 20 ]; then
    echo "ERROR: only ${free} GB free on /mnt/c (20 GB needed): nothing was built" >&2; exit 1
fi
echo "== ByOS binaries for $HM_MODEL into $R/$HM_BIN ${HM_DEF:+($HM_DEF)}"
bash "$W/zbuild_shell.sh"
bash "$W/zbuild_wall.sh" "$R/src/hibywall.c" "$R/$HM_BIN/hibywall"
bash "$W/zbuild_mix.sh"
bash "$W/zbuild_tag.sh"
bash "$W/zbuild_so.sh" "$R/src/hibymod_disp.c" "$R/$HM_BIN/hibymod_disp.so"
bash "$W/zbuild_net.sh"
bash "$W/zbuild_buds.sh" daemon
bash "$W/zbuild_guard.sh"
bash "$W/zbuild_sync.sh"
echo "== done: $HM_MODEL"
if [ $HM_MODEL = r1 ]; then d="$R/bin_r1"; else d="$R/bin"; fi
(cd "$d" && md5sum hibyshell hibywall hibymix hibytag hibymod_disp.so hibynet cacert.pem hibyguard hibysync)
if [ $HM_MODEL = r1 ]; then md5sum "$R/bin_r1/hibybudsd"; else md5sum "$R/out/agent_buds/hibybudsd"; fi
