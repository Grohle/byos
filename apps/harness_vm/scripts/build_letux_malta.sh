#!/bin/bash
# Build the Letux 7.4 kernel for QEMU malta with the harness configuration (L1 fidelity):
# PREEMPT, HZ=100, SWAP+ZRAM LZ4+COMPACTION, ALSA dummy/aloop, vfb 320x480x16 (RGB565),
# virtio/9p/ext4, uinput/evdev. Output: $VM/out/vmlinux-hiby-7.4 + kernel7.config.
# Uses the cross compiler / bison / flex already installed in ~/hiby/vm/xtc.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
VM=${VM:-$HOME/hiby/vm}
OUT=${OUT:-$VM/out/letux-7.4-malta}
SRC=${LETUX:-$HOME/hiby/research/letux-7.4}
BASE=${LETUX_BASE:-7f16665883fc3bbab4dfe69c3b285cac3e40ccf2}
BRANCH=${LETUX_BRANCH:-letux-7.4-rc4}
X=${X:-$VM/xtc}
export PATH="$X/usr/bin:$PATH"
export BISON_PKGDATADIR="$X/usr/share/bison"
export M4="$X/usr/bin/m4"
export LD_LIBRARY_PATH="$X/usr/lib/x86_64-linux-gnu:$X/lib/x86_64-linux-gnu"
ln -sf mipsel-linux-gnu-gcc-13 "$X/usr/bin/mipsel-linux-gnu-gcc"
ln -sf mipsel-linux-gnu-cpp-13 "$X/usr/bin/mipsel-linux-gnu-cpp"
if [ ! -d "$SRC/.git" ]; then
    git clone --depth 1 --branch "$BRANCH" https://github.com/goldelico/letux-kernel.git "$SRC"
fi
git -C "$SRC" cat-file -e "$BASE^{commit}" 2>/dev/null || git -C "$SRC" fetch -q origin "$BASE"
git -C "$SRC" checkout -q -f --detach "$BASE"
python3 "$HERE/patch_vfb.py" "$SRC/drivers/video/fbdev/vfb.c"
mkdir -p "$OUT"
M="make -C $SRC O=$OUT ARCH=mips CROSS_COMPILE=mipsel-linux-gnu- -j${J:-$(nproc)}"
S="$SRC/scripts/config --file $OUT/.config"
$M malta_defconfig
$S -d CPU_BIG_ENDIAN -e CPU_LITTLE_ENDIAN -e CPU_MIPS32_R2 -d CPU_MIPS32_R6 -d SMP -d MIPS_MT_SMP
$S -e MODULES -d MODULE_SIG -d HIGHMEM -e DEVTMPFS -e DEVTMPFS_MOUNT -e TMPFS -e BLK_DEV_INITRD
$S -e PCI -e VIRTIO_MENU -e VIRTIO -e VIRTIO_PCI -e VIRTIO_PCI_LEGACY -e VIRTIO_BLK -e VIRTIO_NET -e NETDEVICES -e NET_CORE
$S -e NET -e INET -e UNIX -e PACKET -d IPV6
$S -e NET_9P -e NET_9P_VIRTIO -e 9P_FS -e EXT4_FS -e EXT2_FS
$S -e FB -e FB_VIRTUAL -d FB_CIRRUS -d FB_MATROX -d FRAMEBUFFER_CONSOLE -d LOGO -d DRM
$S -e INPUT -e INPUT_EVDEV -e INPUT_MISC -e INPUT_UINPUT -d INPUT_KEYBOARD -d INPUT_MOUSE -d SERIO -d SERIO_I8042 -d INPUT_MOUSEDEV
$S -e VT -e VT_CONSOLE -e UNIX98_PTYS
$S -e SERIAL_8250 -e SERIAL_8250_CONSOLE
$S -e SOUND -e SND -e SND_PCM -e SND_DUMMY -e SND_ALOOP -d USB_SUPPORT -d WLAN -d WIRELESS -d CFG80211 -d MD -d SCSI -d ATA -d NFS_FS -d NETFILTER -d BRIDGE -d BT -d HAMRADIO -d CAN
$S -e PROC_FS -e SYSFS -e SWAP -e CRYPTO -e CRYPTO_LZ4 -e ZRAM -e ZRAM_BACKEND_LZ4 -e ZRAM_DEF_COMP_LZ4 -e COMPACTION -e PRINTK -e MEMCG -e CGROUPS
$S -e PREEMPT -d PREEMPT_NONE -d PREEMPT_VOLUNTARY
case "${HIBY_HZ:-100}" in
  100) $S -e HZ_100 -d HZ_250 -d HZ_1000 -d HZ_300 ;;
  250) $S -e HZ_250 -d HZ_100 -d HZ_1000 -d HZ_300 ;;
  1000) $S -e HZ_1000 -d HZ_100 -d HZ_250 -d HZ_300 ;;
  *) echo "HIBY_HZ must be 100, 250 or 1000" >&2; exit 1 ;;
esac
$S -d SYSTEM_TRUSTED_KEYRING -d SYSTEM_DATA_VERIFICATION -d MODULE_SIG -d INTEGRITY -d IMA -d SECONDARY_TRUSTED_KEYRING -d SYSTEM_BLACKLIST_KEYRING -d PKCS7_MESSAGE_PARSER -d MODULE_SIG_FORMAT
$M olddefconfig
grep -E "CONFIG_(CPU_LITTLE_ENDIAN|FB_VIRTUAL|INPUT_UINPUT|VIRTIO_BLK|9P_FS|EXT4_FS|MODULES|FRAMEBUFFER_CONSOLE|SMP|PREEMPT|HZ_100|SWAP|ZRAM|SND_DUMMY)" "$OUT/.config" || true
$M vmlinux
cp "$OUT/vmlinux" "$OUT/vmlinux.letux74"
"${CROSS_COMPILE:-mipsel-linux-gnu-}strip" -o "$VM/out/vmlinux-hiby-7.4" "$OUT/vmlinux.letux74" 2>/dev/null || cp "$OUT/vmlinux.letux74" "$VM/out/vmlinux-hiby-7.4"
cp "$OUT/.config" "$VM/out/kernel7.config"
ls -la "$VM/out/vmlinux-hiby-7.4" "$VM/out/kernel7.config"
