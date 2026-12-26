#!/bin/bash
# The whole shell on the PC with a simulated screen, touch and clock (tests/ui_sim.c): plays a script of
# finger movements and records every frame. Does not touch the player.
#   tests/ui_sim.sh SCRIPT [OUT_DIR]      (default out/sims/ui/<script name>/)
# Environment: SIM_K, SIM_LANG, SIM_V (tests/ui_sim.c), SIM_MODEL=r1, SIM_ASAN=1 (memory checks, and nothing lost),
# SIM_CONF=file (a launcher.conf), SIM_BUILD=name (a build folder of its own, for runs at the same time),
# SIM_FILES=dir (copied over the simulated root: usr/data/..., before the run), SIM_CARD=1 (the card is seen as mounted), SIM_SPAWN=hibywall (that program
# runs), SIM_SRC=file.c (another program around the same shell: tests/dialogs_render.sh).
# Then: python tests/ui_sim_view.py OUT_DIR   (PNG, contact sheets, animated WebP)
set -e
cd "$(dirname "$0")/.."
SCR=$(realpath "$1"); O=${2:-out/sims/ui/$(basename "$1" .cmds)}; mkdir -p "$O"; O=$(realpath "$O")
M=${SIM_MODEL:-r3ii}; B=$HOME/hiby/os-work/uisim/${SIM_BUILD:+$SIM_BUILD-}$M${SIM_ASAN:+-asan}; mkdir -p $B/src
P=out/sd/ByOS/payload; DEF=; [ $M = r1 ] && { P=out/sd/ByOS/payload-r1; DEF=-DHM_MODEL_R1; }
F=$HOME/hiby/rootfs/usr/resource/fonts
# 1. a copy of the sources with the clock, the touch and the library's FIFO hooked
exec 9> $B/.lock; flock 9        # runs that share a build folder build one after another
rsync -rt --delete src/ $B/src/ 2>/dev/null || { rm -rf $B/src; cp -r src $B/src; }
sed -i -e 's/\r$//' -e '/^static double now_ms(void) {/d' -e '/^static void msleep(int ms) {/d' \
  -e 's/if (write(fifo, &c, 1) != 1) lg(.*$/sim_cmd(c);/' -e 's/if (sock >= 0 \&\& write(sock, e, n \* sizeof \*e) < 0) lg(.*$/sim_inj(e, n);/' -e 's/read(ts, &\([ed]\), sizeof [ed])/sim_ts_read(\&\1, sizeof \1)/g' $B/src/hibyshell.c
grep -q 'sim_cmd(c)' $B/src/hibyshell.c && grep -q 'sim_inj(e, n)' $B/src/hibyshell.c && [ $(grep -c 'sim_ts_read' $B/src/hibyshell.c) = 3 ] || { echo "ui_sim: the hooks no longer match src/hibyshell.c"; exit 1; }
SAN="-static"; [ -n "$SIM_ASAN" ] && SAN="-fsanitize=address,undefined -fno-omit-frame-pointer"
C=${SIM_SRC:-tests/ui_sim.c}; X=$B/$(basename $C .c); I=$PWD/tests
H=$(cat $C tests/ui_sim.c tests/hiby_dialogs.inc.c $B/src/* 2>/dev/null | md5sum | cut -c1-32)$DEF$SAN$SIM_OPT
if [ "$(cat $X.built 2>/dev/null)" != "$H" ]; then
  gcc ${SIM_OPT:--O1} $SAN $DEF -DHIBYOS_VERSION=\"sim\" -I$B/src -I$I -I$HOME/hiby/third -Wall -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation \
    -Wno-unused-result -Wno-format-truncation -Wno-stringop-truncation -Wno-stringop-overflow -Wno-unused-value -Wno-unused-but-set-variable -Wno-restrict -Wno-array-bounds \
    -Wno-address -Wno-dangling-pointer -Wno-maybe-uninitialized -o $X $C -lm -lpthread -ldl 2> $X.log || { tail -40 $X.log; exit 1; }
  grep -E 'warning: ' $X.log | grep -v 'statically linked' | head -20 || true
  echo "$H" > $X.built
fi
flock -u 9; exec 9>&-
# 2. a private copy of the player's folders
R=$(mktemp -d /tmp/uisim.XXXXXX); trap 'chmod -R u+w $R 2>/dev/null; rm -rf $R' EXIT
D=$R/usr/data/hibymod
mkdir -p $D/shell/cache $D/appdata $D/apps $D/cache $D/theme/litegui $R/usr/resource/fonts $R/tmp/hibymod $R/dev/shm $R/sim $R/out $R/proc $R/etc $R/usr/data/mnt/sd_0 \
  $R/sys/class/power_supply/battery $R/sys/class/power_supply/usb $R/sys/class/backlight/backlight_pwm0
cp -r $P/shell/. $D/shell/; cp $F/* $R/usr/resource/fonts/ 2>/dev/null || true
cp $HOME/hiby/vm_docs/seed/usrlocal_media.db $R/usr/data/; cp $HOME/hiby/vm_docs/seed/user.ini $R/usr/data/; cp -r $HOME/hiby/vm_docs/seed/sd/. $R/usr/data/mnt/sd_0/
[ -n "$SIM_CONF" ] && cp "$SIM_CONF" $D/shell/launcher.conf
[ -n "$SIM_FILES" ] && cp -r "$SIM_FILES"/. $R/
echo 86 > $R/sys/class/power_supply/battery/capacity; echo Discharging > $R/sys/class/power_supply/battery/status; echo 0 > $R/sys/class/power_supply/usb/online
bl=$(sed -n 's/^#define BL_PATH "\(.*\)"/\1/p' src/*.c | head -1); mkdir -p $R$(dirname $bl); echo 60 > $R$bl
cp overlay/usr/resource/litegui/theme3/topbar/battery*.png $R/sim/ 2>/dev/null || true
cp "$SCR" $R/sim/script; cp tests/fixtures/ui_cover.raw $R/sim/cover.raw 2>/dev/null || true
mkdir -p "$O"
# 3. run in a chroot of its own (no privileges: a user namespace)
run='mount --bind "$1" "$2/out"; mount -t proc proc "$2/proc" 2>/dev/null; [ -z "$SIM_CARD" ] || mount --bind "$2/usr/data/mnt/sd_0" "$2/usr/data/mnt/sd_0"; if [ -n "$SIM_ASAN" ]; then for d in lib lib64 usr/lib; do mkdir -p "$2/$d"; mount --rbind /$d "$2/$d"; done; fi; cp "$3" "$2/sim/ui_sim"; exec chroot "$2" /sim/ui_sim /sim/script'
ASAN_OPTIONS=detect_leaks=1:leak_check_at_exit=0:abort_on_error=0 SIM_ASAN=$SIM_ASAN SIM_CARD=$SIM_CARD timeout ${SIM_TIMEOUT:-100} unshare -rmpf --mount-proc bash -c "$run" _ "$O" $R $X
