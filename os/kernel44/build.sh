#!/bin/bash
# ByOS K4: rebuild the HiBy R3 II (2025) / R1 Linux 4.4.94+ kernel from Ingenic's
# public X1600 SDK, keeping the stock vendor modules and the stock userland,
# optionally adding swap + zram (LZ4), the highatomic OOM guard and cpufreq.
#
# No docker and no root needed (Linux/WSL2 x86-64 host). Nothing here comes from
# HiBy: the device tree is taken at build time out of the user's own stock kernel.
#
#   os/kernel44/build.sh --sdk-tarball PATH --stock-ximage PATH \
#       [--stock-rootfs rootfs.squashfs|DIR] [--profile baseline|k4|k4-cpufreq] \
#       [--model r3ii_2025|r1] [--name NAME] [--work DIR] [--jobs N] \
#       [--fragment FILE]... [--patch FILE|kit:NNNN]...
#
# Profiles (see README.md):
#   baseline    kit patches 0001-0012,0014-0018 + stock-parity fragments. Goal: the
#               stock kernel's behaviour; used to prove the recipe before changes.
#   k4          baseline + kit 0013 (highatomic guard) + zram.fragment
#               + patches/0002 (OOM: recheck watermark before killing)
#               + patches/0008-0021 (writers into freed memory; every k4 profile has them)
#   k4-cpufreq  k4 + cpufreq.fragment + patches/0001 (X1600 cpufreq driver)
#
# Pinned inputs (verified, the build aborts on a mismatch):
#   SDK  ingenic-linux-kernel4.4.94-x1600-v6.0-20240606.tar.bz2  sha256 SDK_SHA256
#        mirror: github.com/Starnished66/compas-kernel release sdk-x1600-v6.0-20240606
#        (Ingenic no longer serves it). Contains the kernel tree and the toolchain
#        prebuilts/toolchains/mips-gcc720-glibc229 (GCC 7.2.0, x86-64 host binaries).
#   KIT  github.com/Starnished66/compas-kernel @ KIT_COMMIT (GPL-2.0): its kit/patches
#        are applied as listed in KIT_PATCHES (sha256 checked).
#   mkimage (u-boot-tools) from the host, or MKIMAGE=/path/to/mkimage.
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
SDK_NAME=ingenic-linux-kernel4.4.94-x1600-v6.0-20240606
SDK_SHA256=3e8c101b7c12667dcfed888e2eda63cfa833c6e20f22569e2b646c40f8523641
SDK_URL=https://github.com/Starnished66/compas-kernel/releases/download/sdk-x1600-v6.0-20240606/$SDK_NAME.tar.bz2
KIT_URL=https://github.com/Starnished66/compas-kernel.git
KIT_COMMIT=7154e8a928fe4e839787f5aa7d36766abc5b0f1c
# patch-number sha256 (kit/patches at KIT_COMMIT)
KIT_PATCHES="
0001 28dc15d6828a6074528af675c06a1a4943b3a716fae828255b73c9d216f08e5e
0002 51a0b0dd3abdc57ea9c1a6983588a765b02874b993fb4e69327a7604666821e8
0003 a2b2e6ebdb7a54298e9b9dae4e0b0916ce34e155cee19381bbc58e0de56423f2
0004 52f605878e43d9252459b8f3921527dc1aa2279b7564a7eba14dd559b9cdc6d9
0005 7c2b4777f9f5fffb7bcb4b89e775b81aa095cc17f8fffed1f470530ac9e4d400
0006 2b27a61e26f876907cfe54bb567d7d90a780e7254038be6cacd55d3483bb332e
0007 8b52248aa8045fe959ce6214f593f06ed64513b4c6634cb2c4600ca49171d833
0008 6fd421737975fd5cc36b3868ef557f5946b8395e85da5dc9b6479e575a4bc1db
0009 8a8a4af63deb889e0fbcf2c467d49657c512ad229fda3708edcb8ab9ee243b17
0010 b3d23ff3c171610a4ce277c346f932ad322eb5923bee48084d7a2de4c4c972ac
0011 202c493d3888776e766c58afc755580f66b0908840f8634a2f60a9dc78a2e657
0012 961352fcf073ec312630c380121ce440283f85d5ac44541ea5c8074106a05570
0013 d369930df14a0d9b8223c575245a0cf73dda126077e99ba39b54e082ce81b498
0014 c7f6bef6391b37622e88ffa90c5e128c66d3248e76cc9b6a294a05d1a3f30a94
0015 dd726d5b4bd009a50dbe595822d30b6a3c78cd865a0687332d790d891659ae6a
0016 7543ff5bde4589959e0a3fdc60329f58aa9373dc5441808b4be0cd93b0077f58
0017 ff5452412f51cf1a02528dac6ac9599746b5c820a17604b73e3229d04d586287
0018 e7e4dc9ea356a7d1ed0329568f28d8ff7b149276ebdf97aa759bfb71e7f92c08
"
BASE_KIT="0001 0002 0003 0004 0005 0006 0007 0008 0009 0010 0011 0012 0014 0015 0016 0017 0018"
BASE_FRAGMENTS="stock-required.fragment stock-parity.fragment"
# drivers and core code that wrote into memory they no longer owned (README.md "Memory corruption"):
# harmless-looking on the stock kernel, but with zram a stray write is a page that no longer decompresses
FIXES="0008-dwc2-align-ffs-out-requests.patch 0009-f_fs-drop-extra-put-at-umount.patch
	0010-f_fs-unlink-ffs_dev-and-ffs_data.patch 0011-f_fs-empty-out-reads.patch
	0012-configfs-forget-the-gadget-on-release.patch 0013-composite-clear-freed-ep0-requests.patch
	0014-mmc-stop-dma-of-failed-ingenic-requests.patch 0015-ingenic-sfc-stop-dma-on-error-and-timeout.patch
	0016-mremap-flush-tlb-before-dropping-ptl.patch 0017-pdma-probe-stops-left-over-channels.patch
	0018-pdma-copy-destination-must-be-a-frame-buffer.patch 0019-pdma-forget-the-cyclic-descriptor-on-terminate.patch
	0020-alsa-free-old-params-before-new-ones.patch 0021-hci_ldisc-tx_skb-one-owner.patch"

SDK_TARBALL=""; SDK_DIR=""; STOCK_XIMAGE=""; STOCK_ROOTFS=""; PROFILE=baseline
MODEL=r3ii_2025; NAME=""; WORK=${WORK:-$HOME/hiby/os-work/kernel44/build}; JOBS=$(nproc)
EXTRA_FRAGMENTS=(); EXTRA_PATCHES=(); KEEP_TREE=0; NODTB=0
while [ $# -gt 0 ]; do
	case "$1" in
	--sdk-tarball) SDK_TARBALL=$2; shift ;;
	--sdk-dir) SDK_DIR=$2; shift ;;
	--stock-ximage) STOCK_XIMAGE=$2; shift ;;
	--stock-rootfs) STOCK_ROOTFS=$2; shift ;;
	--profile) PROFILE=$2; shift ;;
	--model) MODEL=$2; shift ;;
	--name) NAME=$2; shift ;;
	--work) WORK=$2; shift ;;
	--jobs) JOBS=$2; shift ;;
	--fragment) EXTRA_FRAGMENTS+=("$2"); shift ;;
	--patch) EXTRA_PATCHES+=("$2"); shift ;;
	--keep-tree) KEEP_TREE=1 ;;
	-h|--help) sed -n '2,30p' "$0"; exit 0 ;;
	*) echo "unknown option: $1" >&2; exit 2 ;;
	esac
	shift
done
case "$MODEL" in r3ii_2025|r1) ;; *) echo "--model r3ii_2025|r1" >&2; exit 2 ;; esac
case "$PROFILE" in
baseline) KIT_SEL="$BASE_KIT"; FRAGS="$BASE_FRAGMENTS"; LOCAL="" ;;
k4) KIT_SEL="$BASE_KIT 0013"; FRAGS="$BASE_FRAGMENTS zram.fragment"
	LOCAL="0002-oom-recheck-watermark-before-kill.patch" ;;
k4-cpufreq) KIT_SEL="$BASE_KIT 0013"; FRAGS="$BASE_FRAGMENTS zram.fragment cpufreq.fragment"
	LOCAL="0001-x1600-cpufreq-cpccr-divider.patch 0002-oom-recheck-watermark-before-kill.patch" ;;
# the publishable image: k4-cpufreq with no device tree inside (appended-dtb.fragment, patches/0003-0005,
# tools/dtb_slot.py); the Patcher puts the user's own DTB into its empty slot; with the boot guard
# (patches/0006 + bootguard.fragment, docs/research_bootloader.md §10)
k4-cpufreq-nodtb) KIT_SEL="$BASE_KIT 0013"; FRAGS="$BASE_FRAGMENTS zram.fragment cpufreq.fragment appended-dtb.fragment bootguard.fragment"
	LOCAL="0001-x1600-cpufreq-cpccr-divider.patch 0002-oom-recheck-watermark-before-kill.patch 0003-zcompressed-dtb-slot.patch 0004-x1600-builtin-dtb-optional.patch 0005-xburst-appended-dtb-keeps-cmdline.patch 0006-byos-bootguard.patch"
	NODTB=1 ;;
*) echo "--profile baseline|k4|k4-cpufreq|k4-cpufreq-nodtb" >&2; exit 2 ;;
esac
[ "$PROFILE" = baseline ] || LOCAL="$LOCAL $FIXES"
NAME=${NAME:-$MODEL-$PROFILE}
[ -f "$STOCK_XIMAGE" ] || { echo "--stock-ximage: the stock kernel image of YOUR firmware (from the .upt or mtd1)" >&2; exit 2; }

mkdir -p "$WORK/out" "$WORK/logs"
OUT=$WORK/out
LOG=$WORK/logs/build-$NAME.log
exec > >(tee "$LOG") 2>&1
echo "=== K4 build $NAME (profile $PROFILE, model $MODEL) $(date -u +%FT%TZ) ==="

# --- SDK: verify and extract kernel + toolchain once --------------------------
if [ -z "$SDK_DIR" ]; then
	SDK_DIR=$WORK/sdk/$SDK_NAME
	if [ ! -d "$SDK_DIR/kernel/kernel-4.4.94" ] || [ ! -d "$SDK_DIR/prebuilts/toolchains/mips-gcc720-glibc229" ]; then
		[ -f "$SDK_TARBALL" ] || { echo "--sdk-tarball PATH (download: $SDK_URL)" >&2; exit 2; }
		echo "=== verifying $(basename "$SDK_TARBALL") ==="
		echo "$SDK_SHA256  $SDK_TARBALL" | sha256sum -c -
		mkdir -p "$WORK/sdk"
		echo "=== extracting kernel + toolchain (once) ==="
		tar -xjf "$SDK_TARBALL" -C "$WORK/sdk" --wildcards \
			"*/kernel/kernel-4.4.94/*" "*/prebuilts/toolchains/mips-gcc720-glibc229/*"
	fi
fi
TOOLCHAIN=$SDK_DIR/prebuilts/toolchains/mips-gcc720-glibc229
[ -x "$TOOLCHAIN/bin/mips-linux-gnu-gcc" ] || { echo "no toolchain in $TOOLCHAIN" >&2; exit 1; }
export PATH=$TOOLCHAIN/bin:$PATH
if [ -n "${MKIMAGE:-}" ]; then
	mkdir -p "$WORK/hostbin"; ln -sf "$MKIMAGE" "$WORK/hostbin/mkimage"; export PATH=$WORK/hostbin:$PATH
fi
command -v mkimage >/dev/null || { echo "mkimage (u-boot-tools) not found; set MKIMAGE=" >&2; exit 1; }
echo "toolchain: $(mips-linux-gnu-gcc --version | head -1)"
echo "host cc:   $(gcc --version | head -1); mkimage: $(mkimage -V)"

# --- kit (patches) at the pinned commit ---------------------------------------
KIT=$WORK/compas-kernel
if [ ! -d "$KIT/.git" ]; then git clone -q "$KIT_URL" "$KIT"; fi
git -C "$KIT" cat-file -e "$KIT_COMMIT^{commit}" 2>/dev/null || git -C "$KIT" fetch -q origin
git -C "$KIT" -c advice.detachedHead=false checkout -q "$KIT_COMMIT"
kit_patch() { # NNNN -> verified path
	local n=$1 want p
	want=$(echo "$KIT_PATCHES" | awk -v n="$n" '$1==n{print $2}')
	p=$(ls "$KIT"/kit/patches/"$n"-*.patch)
	echo "$want  $p" | sha256sum -c --quiet - || { echo "kit patch $n: sha256 mismatch" >&2; exit 1; }
	echo "$p"
}

# --- fresh tree ---------------------------------------------------------------
SRC=$WORK/src-$NAME
echo "=== fresh kernel tree in $SRC ==="
mkdir -p "$SRC"
rsync -a --delete "$SDK_DIR/kernel/kernel-4.4.94/" "$SRC/"
cd "$SRC"
MK=(make ARCH=mips CROSS_COMPILE=mips-linux-gnu- "HOSTCC=gcc -fcommon")
"${MK[@]}" mrproper >/dev/null
# vermagic "4.4.94+" as on the stock kernel, or no vendor module loads
printf '+\n' > .scmversion

echo "=== patches ==="
for n in $KIT_SEL; do p=$(kit_patch "$n"); echo "  kit $(basename "$p")"; patch -p1 -s < "$p"; done
for p in $LOCAL; do echo "  local $p"; patch -p1 -s < "$HERE/patches/$p"; done
for p in "${EXTRA_PATCHES[@]}"; do
	case "$p" in kit:*) p=$(kit_patch "${p#kit:}") ;; /*) ;; *) p=$HERE/patches/$p ;; esac
	echo "  extra $(basename "$p")"; patch -p1 -s < "$p"
done

echo "=== defconfig + the stock device tree (from the user's own kernel image) ==="
"${MK[@]}" x1600_halley6_module_base_linux_sfc_nand_defconfig >/dev/null
python3 "$HERE/tools/stock_extract.py" --ximage "$STOCK_XIMAGE" --dtb "$OUT/stock-$NAME.dtb"
"${MK[@]}" scripts >/dev/null
DTS=arch/mips/boot/dts/ingenic/x1600_halley6_module_base.dts
scripts/dtc/dtc -q -I dtb -O dts -o "$DTS" "$OUT/stock-$NAME.dtb"
# a decompiled string list "a\0b" must be split back into "a", "b" (PWM dma-names
# "0\01\02" would otherwise read back as octal escapes)
sed -i 's/\\0/", "/g' "$DTS"

echo "=== config fragments: $FRAGS ${EXTRA_FRAGMENTS[*]} ==="
"${MK[@]}" olddefconfig >/dev/null
MERGE=()
for f in $FRAGS "${EXTRA_FRAGMENTS[@]}"; do
	case "$f" in /*) MERGE+=("$f") ;; *) MERGE+=("$HERE/config/$f") ;; esac
done
./scripts/kconfig/merge_config.sh -m -O . .config "${MERGE[@]}" | grep -E "^(Value|Previous|New|WARNING|warning)" || true
"${MK[@]}" olddefconfig >/dev/null
echo "=== requested options that did not stick ==="
LOST=0
declare -A WANT=() FROM=()   # the last fragment that names an option wins (as in merge_config.sh)
for f in "${MERGE[@]}"; do
	while IFS= read -r line; do
		case "$line" in
		CONFIG_*=*) opt=${line%%=*}; want=$line ;;
		"# CONFIG_"*" is not set") opt=${line#\# }; opt=${opt%% *}; want="" ;;
		*) continue ;;
		esac
		WANT[$opt]=$want; FROM[$opt]=$(basename "$f")
	done < "$f"
done
for opt in "${!WANT[@]}"; do
	want=${WANT[$opt]}
	have=$(grep -E "^$opt=" .config || true)
	if [ "$have" != "$want" ]; then echo "  ${FROM[$opt]}: asked '${want:-$opt off}', got '${have:-off}'"; LOST=1; fi
done
[ "$LOST" = 0 ] && echo "  none" || { echo "ABORT: fragment options lost" >&2; exit 1; }
echo "=== vermagic options ==="
for o in PREEMPT MODULE_UNLOAD CPU_MIPS32_R2 32BIT; do
	grep -q "^CONFIG_$o=y" .config || { echo "ABORT: CONFIG_$o must be y" >&2; exit 1; }
done
grep -q "^CONFIG_MODVERSIONS=y" .config && { echo "ABORT: MODVERSIONS would refuse the vendor modules" >&2; exit 1; }
grep -q "^CONFIG_SMP=y" .config && { echo "ABORT: SMP changes the vermagic" >&2; exit 1; }
echo "  ok"

echo "=== building xImage with $JOBS jobs ==="
# reproducible: fixed build stamp (uname -v) and uImage header time (mkimage)
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-1767225600}
export KBUILD_BUILD_USER=byos KBUILD_BUILD_HOST=k4 KBUILD_BUILD_TIMESTAMP="${KBUILD_BUILD_TIMESTAMP:-Thu Jan  1 00:00:00 UTC 2026}"
if [ "$NODTB" = 1 ]; then
	time "${MK[@]}" -j"$JOBS" "BYOS_DTB_SLOT=python3 $HERE/tools/dtb_slot.py" xImage
else
	time "${MK[@]}" -j"$JOBS" xImage
fi
IMG=arch/mips/boot/zcompressed/xImage
[ -f "$IMG" ] || IMG=arch/mips/boot/compressed/xImage
cp "$IMG" "$OUT/xImage-$NAME"
cp System.map "$OUT/System.map-$NAME"
cp .config "$OUT/config-$NAME"
cp vmlinux "$OUT/vmlinux-$NAME"

echo "=== checks ==="
VERMAGIC=$(strings vmlinux | grep -m1 -E '^4\.4\.94\+ ' || true)
echo "  vermagic: $VERMAGIC"
[ "$VERMAGIC" = "4.4.94+ preempt mod_unload MIPS32_R2 32BIT " ] || [ "$VERMAGIC" = "4.4.94+ preempt mod_unload MIPS32_R2 32BIT" ] \
	|| { echo "ABORT: vermagic differs from the stock modules'" >&2; exit 1; }
if [ "$NODTB" = 1 ]; then
	# no device tree in the image, an empty slot where the Patcher puts the user's own; then the
	# Patcher's graft of the stock DTB must give back exactly the stock DTB
	python3 "$HERE/tools/dtb_slot.py" check "$OUT/xImage-$NAME"
	! grep -q '^CONFIG_BUILTIN_DTB=y' .config || { echo "ABORT: BUILTIN_DTB still set" >&2; exit 1; }
	python3 "$HERE/../../tools/byos_kernel.py" graft --image "$OUT/xImage-$NAME" --dtb "$OUT/stock-$NAME.dtb" --out "$WORK/graft-test.img"
	python3 "$HERE/tools/stock_extract.py" --ximage "$WORK/graft-test.img" --check-dtb "$OUT/stock-$NAME.dtb"
	rm -f "$WORK/graft-test.img"
else
	python3 "$HERE/tools/stock_extract.py" --ximage "$OUT/xImage-$NAME" --dtb "$OUT/built-$NAME.dtb" --check-dtb "$OUT/stock-$NAME.dtb"
fi
SIZE=$(stat -c %s "$OUT/xImage-$NAME"); STOCK_SIZE=$(stat -c %s "$STOCK_XIMAGE")
echo "  xImage: $SIZE bytes (stock $STOCK_SIZE, kernel partition 5242880)"
[ "$SIZE" -le 5242880 ] || { echo "ABORT: xImage larger than the 5 MiB kernel partition" >&2; exit 1; }
mkimage -l "$OUT/xImage-$NAME" | sed 's/^/  /'
if [ -n "$STOCK_ROOTFS" ]; then
	python3 "$HERE/tools/check_modules.py" --system-map System.map --rootfs "$STOCK_ROOTFS" \
		--nm mips-linux-gnu-nm | tee "$OUT/modules-$NAME.txt"
fi
( cd "$OUT"; sha256sum "xImage-$NAME" "config-$NAME" "System.map-$NAME" "vmlinux-$NAME" > "SHA256SUMS-$NAME" )
cat "$OUT/SHA256SUMS-$NAME"
echo "BUILD_OK $OUT/xImage-$NAME"
