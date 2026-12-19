#!/bin/bash
# HiBy R1 port, phase 1 (emulator only, nothing here is shipped): build hibyshell and
# hibymod_disp.so with -DHM_MODEL_R1 and an X1600 VM image of the user's own stock R1 firmware with
# them preloaded (manual overlay, no patcher/installer: see hiby_player_r1test.sh).
#
#   mkr1vm.sh STOCK_HOME_PNG
#     STOCK_HOME_PNG  screenshot (480x800) of the R1 stock home screen, from a stock run of the same
#                     firmware (hmp.py shot): the shell's home.sig is sampled from it (r1assets.py)
#   env: UPT (default ~/hiby/orig/r1.upt), UBOOT (an X1600 mtd0 SPL dump; the R3 II one works),
#        ASSETS (a ByOS payload's shell/ folder, e.g. a release SD), W (work dir), MUSIC (test tracks),
#        PY (a python with Pillow, default ~/hiby/venv/bin/python)
#
# Then: MODEL=r1 bash os/stockui/run_vm.sh $W/vm/byos ; first-run wizard taps (480x800):
# language 240,395  region 240,272  time zone 240,140 (wake the panel with "hmp.py key power" first:
# the stock UI blanks it after 30 s and the touch driver sleeps with it).
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$HERE/../../.." && pwd)
HOME_PNG=${1:?usage: mkr1vm.sh STOCK_HOME_PNG}
W=${W:-$HOME/hiby/os-work/r1port}
UPT=${UPT:-$HOME/hiby/orig/r1.upt}
UBOOT=${UBOOT:-$HOME/hiby/bootloader/mtd0_uboot.bin}
ASSETS=${ASSETS:?set ASSETS to a ByOS payload shell/ folder (icons, .ov layers, wall.raw)}
MUSIC=${MUSIC:-}
echo "free on /mnt/c: $(df -BG --output=avail /mnt/c | tail -1)"
. "$R/tools/wsl/fetch.sh"; zig_check
ZCC="$HOME/hiby/venv/bin/python -m ziglang cc"
B=$W/bin/r1; mkdir -p "$B"
python3 "$R/tools/lastfm_keys.py"
$ZCC -target mipsel-linux-musleabihf -mcpu=mips32r2 -O2 -static -s -DHM_MODEL_R1 \
  -I"$R/src" -I"$HOME/hiby/third" -Wall -Wno-unused-function -Wno-misleading-indentation -Wno-unused-result \
  -o "$B/hibyshell" "$R/src/hibyshell.c" -lm
$ZCC -target mipsel-linux-gnueabihf.2.22 -mcpu=mips32r2 -DHM_MODEL_R1 -shared -fPIC -O2 -s \
  -o "$B/hibymod_disp.so" "$R/src/hibymod_disp.c" -ldl -lpthread
for t in hibyplay hibysetctl; do      # command-line clients of the library's 'L'/'Q' and 'S' commands
  $ZCC -target mipsel-linux-musleabihf -mcpu=mips32r2 -O2 -static -s -DHM_MODEL_R1 -I"$R/src" \
    -Wall -Wno-unused-function -Wno-unused-result -o "$B/$t" "$R/src/$t.c"
done
X=$W/rootfs_extra; rm -rf "$X"; mkdir -p "$X/opt/r1port" "$X/usr/bin"
${PY:-$HOME/hiby/venv/bin/python} "$HERE/r1assets.py" --src "$ASSETS" --dst "$X/opt/r1port/shell" --home "$HOME_PNG"
cp "$B/hibyshell" "$B/hibymod_disp.so" "$B/hibyplay" "$B/hibysetctl" "$X/opt/r1port/"
# the shell's helpers do not depend on the model (library reader, tags, wallpapers): the payload's
for h in hibymix hibytag hibywall; do [ -f "$ASSETS/../bin/$h" ] && install -m 755 "$ASSETS/../bin/$h" "$X/opt/r1port/shell/"; done
tr -d '\r' < "$HERE/hiby_player_r1test.sh" > "$X/usr/bin/hiby_player.sh"; chmod 755 "$X/usr/bin/hiby_player.sh"
tr -d '\r' < "$R/overlay/usr/bin/hibyos_install.sh" > "$X/usr/bin/hibyos_install.sh"; chmod 755 "$X/usr/bin/hibyos_install.sh"   # its 'settle'
cp "$R/apps/harness_vm/x1600/nand_image.py" "$W/nand_image.py"      # private copy (mkvm.py)
SDX=(); [ -n "$MUSIC" ] && SDX=(--sd-extra "$MUSIC")
rm -rf "$W/vm/byos"
python3 "$R/os/stockui/mkvm.py" --upt "$UPT" --uboot "$UBOOT" --out "$W/vm/byos" \
  --nand-image "$W/nand_image.py" --sd-mib 256 --rootfs-extra "$X" "${SDX[@]}"
md5sum "$B/hibyshell" "$B/hibymod_disp.so"
