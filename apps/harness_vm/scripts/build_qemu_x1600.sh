#!/bin/bash
# Build the custom QEMU 10.2 with the Ingenic X1600 "x1600" machine
# (HiBy R3 II 2025 and HiBy R1; select with -M x1600,hiby-model=r3ii_2025|r1).
#
# It reuses OpenIPC/qemu-bench's Ingenic device models (pinned commit) and applies
# apps/harness_vm/x1600/qemu/0001-ingenic-x1600-hiby-r3ii-machine.patch on top:
#   - XBurst1 CPU, CPM/CGU (X1600 PLL/EPLL), DDR Inno PHY, INTC, OST, TCU/watchdog,
#     RTC, GPIO, UART0..3 (UART2 console -> first -serial), I2C, SADC, PDMA, MSC0/1,
#     EFUSE/HARB, AES/HASH/DTRNG, SFC v2 + SPI NAND (W25N01GV), DPU 320x480 (R3 II)
#     or 480x800 (R1) selected by hiby-model
#   - HiBy SPL NAND boot (16-bit SPL length, runs from DDR, keeps bootargs in place),
#     and stock 4.4 kernel/rootfs boot.
#   - 0002: PDMA stride mode, GPIO unittest signal/masked-pin + X1600 EDG IRQ,
#     CST816S touch (I2C1 0x15, INT PA16), AXP2101 + CW2015 battery stubs (I2C0)
#     and the /machine touch-*, battery-* harness properties.
#   - 0003: input fidelity: GT9xx/CST816S report every 10 ms while touched (GT9xx
#     0x814E buffer handshake), GPIO fix for unmasked function pins (no endless
#     IRQ), physical controls on /machine (key-power, key-prev/key-next,
#     adc-ch0-mv with the 3300 mV idle ladder, R3 II wheel-steps, atomic touch),
#     a dark DPU panel while the stock UI has the screen off (panel-on), and a
#     minimal Bluetooth HCI controller on UART0 (hiby-bthci, no radio).
#
# No device or firmware is touched; dumps/.upt enter only at run time.
#
# Usage (WSL/Linux, no root needed):
#   bash apps/harness_vm/scripts/build_qemu_x1600.sh
#
# Output: $VM/x1600/qemu-system-mipsel (+ $VM/qemu-deps runtime libs)
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
HARNESS=$(dirname "$HERE")
ROOT=$(dirname "$(dirname "$HARNESS")")
VM=${VM:-${HIBY_VM:-$HOME/hiby/vm}}
QEMU_SRC=${QEMU_SRC:-$VM/qemu-src}
QEMU_BENCH=${QEMU_BENCH:-$HOME/hiby/research/qemu-bench}
QEMU_TAG=${QEMU_TAG:-v10.2.0}
QB_COMMIT=${QB_COMMIT:-bfe4e0689f4d672d617d33f74b869f01a0be1c24}
DEPS=${QEMU_DEPS:-$VM/qemu-deps}
OUT=${QEMU_OUT:-$VM/x1600}
VENV=${VENV:-$HOME/hiby/venv}
PATCH="$HARNESS/x1600/qemu/0001-ingenic-x1600-hiby-r3ii-machine.patch"
PATCH2="$HARNESS/x1600/qemu/0002-ingenic-x1600-touch-pmic-gpio-pdma.patch"
PATCH3="$HARNESS/x1600/qemu/0003-ingenic-x1600-input-fidelity.patch"
mkdir -p "$VM" "$OUT" "$VM/logs"

# ---- 1. host tools (meson/ninja in the existing venv) and dev libs without root ----
if [ ! -x "$VENV/bin/meson" ] || [ ! -x "$VENV/bin/ninja" ]; then
    "$VENV/bin/python" -m pip install -q --disable-pip-version-check 'meson>=1.5' ninja
fi
mkdir -p "$DEPS" "$VM/debs/qemu"
if [ ! -f "$DEPS/.stamp" ]; then
    echo "== downloading host build dependencies (no sudo: apt-get download + dpkg -x)"
    (cd "$VM/debs/qemu" && apt-get download \
        libglib2.0-dev libglib2.0-0t64 libpcre2-dev libpcre2-8-0 libffi-dev libffi8 \
        libmount-dev libmount1 libblkid-dev libblkid1 uuid-dev libuuid1 \
        libselinux1-dev libselinux1 libsepol-dev libpixman-1-dev libpixman-1-0 \
        zlib1g-dev zlib1g libslirp-dev libslirp0 2>&1 | tail -3)
    for f in "$VM/debs/qemu"/*.deb; do dpkg -x "$f" "$DEPS"; done
    find "$DEPS" -name '*.pc' -exec sed -i "s|^prefix=/usr|prefix=$DEPS/usr|" {} +
    touch "$DEPS/.stamp"
fi
# pkg-config wrapper: the cross-tool tree already ships pkgconf
PKGCONF=${PKGCONF:-$VM/xtc/usr/bin/pkgconf}
if [ ! -x "$PKGCONF" ]; then
    echo "missing $PKGCONF (run scripts/getx.sh / getpkgconf.sh first)" >&2
    exit 1
fi
PCDIRS=$(find "$DEPS" -name '*.pc' -printf '%h\n' | sort -u | paste -sd:)
cat > "$VM/qemu-pkg-config" <<EOF
#!/bin/sh
export LD_LIBRARY_PATH=$VM/xtc/usr/lib/x86_64-linux-gnu:$VM/xtc/lib/x86_64-linux-gnu
export PKG_CONFIG_LIBDIR=$PCDIRS
exec $PKGCONF "\$@"
EOF
chmod +x "$VM/qemu-pkg-config"

# ---- 2. sources ----
if [ ! -d "$QEMU_SRC/.git" ]; then
    echo "== cloning QEMU $QEMU_TAG"
    rm -rf "$QEMU_SRC"
    git clone --depth 1 --branch "$QEMU_TAG" https://github.com/qemu/qemu.git "$QEMU_SRC"
fi
if [ ! -d "$QEMU_BENCH/.git" ]; then
    echo "== cloning OpenIPC/qemu-bench at $QB_COMMIT"
    rm -rf "$QEMU_BENCH"
    mkdir -p "$QEMU_BENCH"
    git -C "$QEMU_BENCH" init -q
    git -C "$QEMU_BENCH" remote add origin https://github.com/OpenIPC/qemu-bench.git
    git -C "$QEMU_BENCH" fetch --depth 1 origin "$QB_COMMIT"
    git -C "$QEMU_BENCH" checkout -q FETCH_HEAD
fi
QB="$QEMU_BENCH/qemu"

if [ ! -f "$QEMU_SRC/.prepared_x1600" ]; then
    echo "== copying Ingenic device models from qemu-bench"
    mkdir -p "$QEMU_SRC/include/hw/mips"
    (cd "$QB" && find hw include -name 'ingenic*' 2>/dev/null) | while read -r f; do
        mkdir -p "$QEMU_SRC/$(dirname "$f")"
        cp "$QB/$f" "$QEMU_SRC/$f"
    done
    cp "$QB/hw/arm/nvt-lzma.c" "$QEMU_SRC/hw/arm/"
    cp "$QB/include/hw/arm/nvt-lzma.h" "$QEMU_SRC/include/hw/arm/"
    cp "$QB/hw/net/atbm-sdio.c" "$QB/hw/net/atbm6441-sdio.c" \
       "$QB/hw/net/atbm-wpa.c" "$QB/hw/net/atbm-wpa.h" "$QEMU_SRC/hw/net/"
    cp "$QB/hw/usb/atbm-wifi.c" "$QB/hw/usb/hcd-dwc2.c" "$QB/hw/usb/hcd-dwc2.h" \
       "$QB/hw/usb/dev-storage.c" "$QEMU_SRC/hw/usb/"
    for f in hantro-h264.c hantro-h264.h hantro-h264-tables.h \
             hantro-h264-inter.c.inc hevc-enc.c hevc-enc.h hevc-enc-inter.c.inc \
             jpeg-enc.c jpeg-enc.h aw-vinc-logo.h; do
        [ -f "$QB/hw/misc/$f" ] && cp "$QB/hw/misc/$f" "$QEMU_SRC/hw/misc/"
    done
    for f in image-sensor.c sensor-sync.c galaxycore.c hisi-smartsens.c hisi-f37.c; do
        cp "$QB/hw/i2c/$f" "$QEMU_SRC/hw/i2c/"
    done
    # any qemu-bench header QEMU 10.2 does not have
    (cd "$QB" && find include/hw -type f) | while read -r f; do
        [ -e "$QEMU_SRC/$f" ] || { mkdir -p "$QEMU_SRC/$(dirname "$f")"; cp "$QB/$f" "$QEMU_SRC/$f"; }
    done

    echo "== build-system glue"
    if ! grep -q '^config INGENIC$' "$QEMU_SRC/hw/mips/Kconfig"; then
        cat >> "$QEMU_SRC/hw/mips/Kconfig" <<'KCONFIG'

config INGENIC
    bool
    default y
    depends on MIPS && !MIPS64 && TCG
    select SERIAL_MM
    select UNIMP
    select SSI
    select SSI_M25P80
    select SD
    select I2C
    select USB_DWC2
    select SDHCI
    select BITBANG_I2C
    select DEVICE_TREE
KCONFIG
    fi
    (cd "$QB" && find hw -name 'ingenic*.c' ! -path 'hw/mips/*' 2>/dev/null) | while read -r f; do
        d=$(dirname "$f"); b=$(basename "$f")
        if ! grep -q "CONFIG_INGENIC', if_true: files('$b')" "$QEMU_SRC/$d/meson.build"; then
            echo "system_ss.add(when: 'CONFIG_INGENIC', if_true: files('$b'))" >> "$QEMU_SRC/$d/meson.build"
        fi
    done
    for b in hantro-h264.c hevc-enc.c jpeg-enc.c; do
        grep -q "CONFIG_INGENIC', if_true: files('$b')" "$QEMU_SRC/hw/misc/meson.build" ||
            echo "system_ss.add(when: 'CONFIG_INGENIC', if_true: files('$b'))" >> "$QEMU_SRC/hw/misc/meson.build"
    done
    for b in atbm-wpa.c atbm-sdio.c atbm6441-sdio.c; do
        grep -q "CONFIG_INGENIC', if_true: files('$b')" "$QEMU_SRC/hw/net/meson.build" ||
            echo "system_ss.add(when: 'CONFIG_INGENIC', if_true: files('$b'))" >> "$QEMU_SRC/hw/net/meson.build"
    done
    grep -q "CONFIG_INGENIC', if_true: files('atbm-wifi.c')" "$QEMU_SRC/hw/usb/meson.build" ||
        echo "system_ss.add(when: 'CONFIG_INGENIC', if_true: files('atbm-wifi.c'))" >> "$QEMU_SRC/hw/usb/meson.build"
    grep -q "CONFIG_INGENIC', if_true: files('image-sensor.c', 'sensor-sync.c')" "$QEMU_SRC/hw/i2c/meson.build" ||
        echo "system_ss.add(when: 'CONFIG_INGENIC', if_true: files('image-sensor.c', 'sensor-sync.c'))" >> "$QEMU_SRC/hw/i2c/meson.build"
    grep -q "CONFIG_INGENIC', if_true: files('galaxycore.c'" "$QEMU_SRC/hw/i2c/meson.build" ||
        echo "system_ss.add(when: 'CONFIG_INGENIC', if_true: files('galaxycore.c', 'hisi-smartsens.c', 'hisi-f37.c'))" >> "$QEMU_SRC/hw/i2c/meson.build"
    grep -q "'ingenic.c'" "$QEMU_SRC/hw/mips/meson.build" ||
        echo "mips_ss.add(when: 'CONFIG_INGENIC', if_true: files('ingenic.c', '../arm/nvt-lzma.c'))" >> "$QEMU_SRC/hw/mips/meson.build"
    if grep -q '^config INGENIC$' "$QEMU_SRC/hw/mips/Kconfig" && \
       ! grep -q 'select DEVICE_TREE' "$QEMU_SRC/hw/mips/Kconfig"; then
        sed -i "/^config INGENIC\$/,/^\$/{/select I2C\$/a\\    select DEVICE_TREE
}" "$QEMU_SRC/hw/mips/Kconfig"
    fi

    echo "== applying qemu-bench patches"
    for p in "$QB/patches"/*.patch; do
        if git -C "$QEMU_SRC" apply --check "$p" 2>/dev/null; then
            git -C "$QEMU_SRC" apply "$p"
        fi
    done
    echo "== applying X1600/HiBy machine patch"
    git -C "$QEMU_SRC" apply "$PATCH"
    echo "== applying X1600/HiBy touch, PMIC, GPIO IRQ and PDMA stride patch"
    git -C "$QEMU_SRC" apply "$PATCH2"
    touch "$QEMU_SRC/.prepared_x1600"
fi
# Later patches also reach trees prepared before they existed: apply each one
# unless it is already in the tree (its reverse applies), else stop.
for p in "$PATCH3"; do
    if git -C "$QEMU_SRC" apply --check "$p" 2>/dev/null; then
        echo "== applying $(basename "$p")"
        git -C "$QEMU_SRC" apply "$p"
    elif git -C "$QEMU_SRC" apply -R --check "$p" 2>/dev/null; then
        echo "== $(basename "$p") already applied"
    else
        echo "cannot apply $p to $QEMU_SRC (tree differs from 0001+0002)" >&2
        exit 1
    fi
done

# ---- 3. configure + build ----
export PATH="$VENV/bin:$PATH"
export PKG_CONFIG="$VM/qemu-pkg-config"
export LD_LIBRARY_PATH="$DEPS/usr/lib/x86_64-linux-gnu:$DEPS/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
cd "$QEMU_SRC"
if [ ! -f build/build.ninja ]; then
    echo "== configuring QEMU (mipsel-softmmu)"
    rm -rf build
    mkdir build && cd build
    ../configure --target-list=mipsel-softmmu --disable-docs --disable-tools \
        --disable-guest-agent --disable-werror 2>&1 | tee "$VM/logs/qemu-x1600-configure.log" | tail -40
    cd "$QEMU_SRC"
fi
echo "== building QEMU"
ninja -C build -j"${J:-$(nproc)}" 2>&1 | tee "$VM/logs/qemu-x1600-build.log" | tail -30
cp "$QEMU_SRC/build/qemu-system-mipsel" "$OUT/qemu-system-mipsel"
echo "built $OUT/qemu-system-mipsel"
"$OUT/qemu-system-mipsel" -M help 2>/dev/null | grep -E '^x1600 ' || \
    LD_LIBRARY_PATH="$LD_LIBRARY_PATH" "$OUT/qemu-system-mipsel" -M help | grep -E '^x1600 '
