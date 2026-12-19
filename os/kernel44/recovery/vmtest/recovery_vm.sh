#!/bin/bash
# recovery_vm.sh SCENARIO: boot-guard and stock-recovery tests in the X1600 VM (R3 II 2025).
# VM only; never touches a device. Writes only under $W (default ~/hiby/os-work/recovery).
#
#   counter      our kernel + S00bootguard with a health check that never passes:
#                expect start 1 and 2 to fail and the third boot to be kernel2 (rootfs2)
#   keyhealthy   boot 1: healthy start clears the counter and releases the watchdog
#                (no reset for 60 s); then a reset, and on boot 2 the PC28 key
#                (key-prev) is held in the key window: expect kernel2
#   rec-nosd     flag ota:kernel2, primary kernel erased, no SD card: what the stock
#                recovery does on its own
#   rec-sd       the same with the official .upt at the SD root: expect it to reflash
#                kernel + rootfs and come back to the main slot
# Patcher-built firmware (tools/hibyos_patcher.py --kernel byos; PUPT, PUPT_TEST):
#   pk-healthy   ByOS kernel with its boot guard + overlay_kernel S00bootguard, plus a test-only
#                hibyguard (vmtest/S99bgtest): start 1 healthy (counter 0, watchdog released,
#                then armed by hibyguard, no reset for 60 s); reset; start 2 asks for an
#                intentional restart before healthy (hibyguard reboot); start 3: the PC28 key
#                after the logo -> kernel2
#   pk-never     a userland that never becomes healthy: the kernel's deadline (300 s) twice,
#                then kernel2 on the third start
#   pk-hang      the TEST-ONLY kernel that hangs before init (60 s deadline): kernel2 on the
#                third start
#
# Inputs (the owner's own files, never in git): UBOOT (mtd0 dump), UPT (.upt),
# REC (a stock recovery rootfs TREE for rootfs2; the .upt has no recovery images),
# KERNEL (our xImage). Env: QEMU, DEPS, KEEP=1 keeps the images.
set -uo pipefail
SCEN=${1:?usage: recovery_vm.sh counter|keyhealthy|rec-nosd|rec-sd|pk-healthy|pk-never|pk-hang}
HERE=$(cd "$(dirname "$0")" && pwd); RDIR=$(dirname "$HERE"); REPO=$(cd "$RDIR/../../.." && pwd)
W=${W:-$HOME/hiby/os-work/recovery}
UBOOT=${UBOOT:-$HOME/hiby/bootloader/mtd0_uboot.bin}
UPT=${UPT:-$HOME/hiby/orig/r3ii_2025.upt}
REC=${REC:-$HOME/hiby/rec}
KERNEL=${KERNEL:-$HOME/hiby/os-work/kernel44/build/out/xImage-r3ii_2025-k4-cpufreq-v3}
NI=${NI:-$HOME/hiby/os-work/kernel44/vm/nand_image.py}      # copy with --overlay (vmtest patch)
QEMU=${QEMU:-$HOME/hiby/os-work/s1/bin/qemu-system-mipsel.s1} # wdt-clrz + keys + SD build
DEPS=${DEPS:-$HOME/hiby/vm/qemu-deps}
MTOOLS=${MTOOLS:-$HOME/hiby/os-work/s1/hosttools/usr/bin}
PUPT=${PUPT:-$W/patcher/out-byos/r3ii_2025.upt}            # Patcher --kernel byos
PUPT_TEST=${PUPT_TEST:-$W/patcher/out-test/r3ii_2025.upt}   # the same with the TEST-ONLY hang kernel
PY=$HOME/hiby/venv/bin/python
R=$W/runs/$SCEN; rm -rf "$R"; mkdir -p "$R" "$W/cache"
LOG=$R/serial.log; MON=$R/mon.sock
say() { echo "[$(date +%T)] $*" | tee -a "$R/run.txt"; }

AV=$(df -BG --output=avail /mnt/c | tail -1 | tr -dc 0-9)
[ "$AV" -ge 20 ] || { echo "C: has ${AV} GB free (< 20): stop"; exit 3; }
pgrep -f "$R/nand.bin" >/dev/null && { echo "a QEMU of this scenario is running"; exit 1; }

# ---- inputs, cached ---------------------------------------------------------------
C=$W/cache
if [ ! -f "$C/xImage.stock" ]; then
    "$PY" -I - "$NI" "$UPT" "$C" <<'EOF'
import importlib.util, sys, os
s = importlib.util.spec_from_file_location("ni", sys.argv[1]); m = importlib.util.module_from_spec(s); s.loader.exec_module(m)
im = m.read_upt_images(sys.argv[2])
open(os.path.join(sys.argv[3], "xImage.stock"), "wb").write(im["kernel"][1])
open(os.path.join(sys.argv[3], "rootfs.stock"), "wb").write(im["rootfs"][1])
EOF
fi
if [ ! -f "$C/mtd0_debug.bin" ]; then   # both bootargs " quiet " -> " debug " (same length)
    "$PY" -I -c "import sys; d=open(sys.argv[1],'rb').read(); n=d.count(b' quiet '); open(sys.argv[2],'wb').write(d.replace(b' quiet ',b' debug ')); print('mtd0 debug copy:', n, 'bootargs')" "$UBOOT" "$C/mtd0_debug.bin"
fi
if [ ! -f "$C/rootfs2.squashfs" ]; then
    mksquashfs "$REC" "$C/rootfs2.squashfs" -comp lzo -b 131072 -noappend -no-progress -all-root >/dev/null
fi
[ "$(stat -c %s "$C/rootfs2.squashfs")" -le $((24 * 1024 * 1024)) ] || { echo "rootfs2 > 24 MiB"; exit 1; }
if [ ! -x "$C/bgwd" ] || [ "$RDIR/bgwd.c" -nt "$C/bgwd" ]; then
    "$PY" -m ziglang cc -target mipsel-linux-musleabihf -mcpu=mips32r2 -O2 -static -s -o "$C/bgwd" "$RDIR/bgwd.c" || exit 1
fi

# ---- NAND image -------------------------------------------------------------------
ARGS=(--out "$R/nand.bin" --model r3ii_2025 --theme 2 --uboot "$C/mtd0_debug.bin"
      --kernel2 "$C/xImage.stock" --rootfs2 "$C/rootfs2.squashfs")
case $SCEN in
counter|keyhealthy)
    OV=$R/overlay; mkdir -p "$OV/etc/init.d" "$OV/usr/bin"
    tr -d '\r' < "$REPO/overlay_kernel/etc/init.d/S00bootguard" > "$OV/etc/init.d/S00bootguard"; chmod 755 "$OV/etc/init.d/S00bootguard"
    cp "$C/bgwd" "$OV/usr/bin/bgwd"; chmod 755 "$OV/usr/bin/bgwd"
    if [ $SCEN = counter ]; then
        printf 'HEALTH_PROC=__never__\nDEADLINE=50\nWD_TIMEOUT=20\nMAX_FAILS=2\n' > "$OV/etc/bootguard.conf"
    else
        printf 'KEY_WINDOW=40\n' > "$OV/etc/bootguard.conf"
    fi
    ARGS+=(--ota kernel --kernel "$KERNEL" --rootfs "$C/rootfs.stock" --overlay "$OV" --skip-cywdhd) ;;
pk-healthy|pk-never|pk-hang)
    # the Patcher's firmware as is (its kernel, its rootfs with S00bootguard), plus test files
    OV=$R/overlay; mkdir -p "$OV/etc/init.d" "$OV/usr/bin"
    if [ $SCEN = pk-healthy ]; then
        "$PY" -m ziglang cc -target mipsel-linux-musleabihf -mcpu=mips32r2 -O2 -static -s -I "$REPO/src" \
            -o "$OV/usr/bin/hibyguard_test" "$REPO/src/hibyguard.c" || exit 1
        tr -d '\r' < "$HERE/S99bgtest" > "$OV/etc/init.d/S99bgtest"; chmod 755 "$OV/etc/init.d/S99bgtest"
        printf 'KEY_WINDOW=40\n' > "$OV/etc/bootguard.conf"
    elif [ $SCEN = pk-never ]; then
        printf 'HEALTH_PROC=__never__\n' > "$OV/etc/bootguard.conf"
    fi
    U=$PUPT; [ $SCEN = pk-hang ] && U=$PUPT_TEST
    [ -f "$U" ] || { echo "missing Patcher output $U"; exit 1; }
    ARGS+=(--ota kernel --upt "$U" --overlay "$OV" --skip-cywdhd) ;;
rec-nosd|rec-sd)
    # primary kernel left erased (a dead primary kernel), stock rootfs, flag kernel2
    ARGS+=(--ota kernel2 --rootfs "$C/rootfs.stock") ;;
*) echo "unknown scenario $SCEN"; exit 2 ;;
esac
python3 "$NI" "${ARGS[@]}" > "$R/image.log" 2>&1 || { cat "$R/image.log"; exit 1; }
SD=()
if [ $SCEN = rec-sd ]; then
    truncate -s 128M "$R/sd.img"
    printf 'label: dos\nstart=2048, type=c\n' | sfdisk -q "$R/sd.img"
    MTOOLS_SKIP_CHECK=1 "$MTOOLS/mformat" -i "$R/sd.img@@1M" -F -v RECSD ::
    MTOOLS_SKIP_CHECK=1 "$MTOOLS/mcopy" -i "$R/sd.img@@1M" "$UPT" ::/r3ii_2025.upt
    SD=(-drive "if=sd,index=1,file=$R/sd.img,format=raw")
fi

# ---- run ----------------------------------------------------------------------------
export LD_LIBRARY_PATH="$DEPS/usr/lib/x86_64-linux-gnu:$DEPS/lib/x86_64-linux-gnu"
"$QEMU" -M x1600 -m 64M -nographic -S \
    -machine "flash-file=$R/nand.bin,hiby-model=r3ii_2025" \
    -chardev "socket,id=con,path=$R/con.sock,server=on,wait=off,logfile=$LOG,logappend=on" \
    -serial chardev:con -monitor "unix:$MON,server=on,wait=off" \
    -global ingenic-pdma.sink-bps=352800 -global ingenic-tcu.wdt-clrz=on \
    "${SD[@]}" </dev/null > "$R/qemu.out" 2>&1 &
QPID=$!
hmp() { python3 "$REPO/os/stockui/hmp.py" -s "$MON" "$@"; }
for i in $(seq 100); do [ -S "$MON" ] && break; sleep 0.1; done
[ ${#SD[@]} -gt 0 ] && hmp "qom-set /machine/gpio pb 0xffbfffff" >/dev/null   # SD card detect (PB22 low)
hmp cont >/dev/null
say "qemu $QPID started ($SCEN)"
t0=$(date +%s)
el() { echo $(( $(date +%s) - t0 )); }
spl() { grep -ac "adc key:" "$LOG" 2>/dev/null; }
k2() { grep -a "Kernel command line" "$LOG" 2>/dev/null | grep -c mtdblock_bbt_ro4; }
waitfor() {  # waitfor REGEX TIMEOUT_S [count]
    local n=${3:-1}
    while kill -0 $QPID 2>/dev/null && [ "$(el)" -lt "$2" ]; do
        [ "$(grep -acE -e "$1" "$LOG" 2>/dev/null)" -ge "$n" ] && return 0; sleep 2
    done; return 1
}
stop() { hmp "screendump $R/final.ppm" >/dev/null 2>&1; sleep 1; kill $QPID 2>/dev/null; wait $QPID 2>/dev/null; }
shot() { python3 "$REPO/os/stockui/hmp.py" -s "$MON" shot "$R/$1.png" >/dev/null 2>&1 && say "screenshot $R/$1.png"; }

case $SCEN in
counter)
    if waitfor "mtdblock_bbt_ro4" 1500; then say "kernel2 booted after $(spl) SPL runs ($(el) s)"; RES=PASS
    else say "kernel2 never booted ($(spl) SPL runs)"; RES=FAIL; fi
    sleep 90; shot recovery ;;
keyhealthy)
    RES=FAIL
    if waitfor "bootguard: healthy" 400; then
        s=$(spl); say "boot 1 healthy at $(el) s"; sleep 60
        if [ "$(spl)" = "$s" ]; then say "no reset in the 60 s after healthy (watchdog released)"; RES=HEALTHY_OK
        else say "UNEXPECTED reset after healthy"; fi
        hmp system_reset >/dev/null; say "system_reset (boot 2)"
        if waitfor "recovery key window open" $(( $(el) + 400 )) 2; then
            hmp "qom-set /machine key-prev 1" >/dev/null; say "key-prev held"
            waitfor "-> stock recovery" $(( $(el) + 30 )); hmp "qom-set /machine key-prev 0" >/dev/null; say "key-prev released"
            if waitfor "mtdblock_bbt_ro4" $(( $(el) + 200 )); then say "kernel2 booted after the key"; [ $RES = HEALTHY_OK ] && RES=PASS; fi
        fi
    fi
    sleep 60; shot recovery ;;
pk-never|pk-hang)
    if waitfor "command line:.*mtdblock_bbt_ro4" 1500; then say "kernel2 booted after $(spl) SPL runs ($(el) s)"; RES=PASS
    else say "kernel2 never booted ($(spl) SPL runs)"; RES=FAIL; fi
    sleep 60; shot recovery ;;
pk-healthy)
    RES=FAIL
    if waitfor "bootguard: healthy after" 400; then
        s=$(spl); say "start 1: kernel guard released at $(el) s"
        waitfor "hibyguard: .*watchdog: armed" $(( $(el) + 30 )) && say "hibyguard armed the watchdog after the release"
        sleep 60
        if [ "$(spl)" = "$s" ]; then say "no reset in the 60 s after healthy"; RES=STEP1
        else say "UNEXPECTED reset after healthy"; fi
        hmp system_reset >/dev/null; say "system_reset (start 2)"
        if waitfor "adc key:" $(( $(el) + 300 )) 3; then
            say "start 2 restarted itself (SPL run 3 at $(el) s)"
            grep -aq "released the watchdog for the restart" "$LOG" && [ $RES = STEP1 ] && RES=STEP2
        fi
        if waitfor "recovery key window open" $(( $(el) + 300 )) 3; then
            hmp "qom-set /machine key-prev 1" >/dev/null; say "start 3: key-prev held"
            waitfor "-> stock recovery" $(( $(el) + 30 )); hmp "qom-set /machine key-prev 0" >/dev/null
            if waitfor "command line:.*mtdblock_bbt_ro4" $(( $(el) + 200 )); then say "kernel2 booted after the key"; [ $RES = STEP2 ] && RES=PASS; fi
        fi
    fi
    sleep 45; shot recovery ;;
rec-nosd)
    waitfor "mtdblock_bbt_ro4" 200 && say "kernel2 booted"
    sleep 120; shot t120; sleep 180; shot t300
    grep -aq "Reboot failed" "$LOG" && say "recovery tried to reboot by itself"
    say "SPL runs so far: $(spl)"; RES=OBSERVED ;;
rec-sd)
    waitfor "mtdblock_bbt_ro4" 200 && say "kernel2 booted"
    # the recovery ends with a plain reboot: on the device it powers off, in this VM it
    # halts ("Reboot failed -- System halted"); a system_reset stands in for pressing POWER
    if waitfor "Reboot failed" 2400; then
        shot done; say "recovery halted after the upgrade ($(el) s): system_reset = pressing POWER"
        hmp system_reset >/dev/null
    fi
    if waitfor "adc key:" $(( $(el) + 60 )) 2; then say "SPL run 2 at $(el) s"; RES=REBOOTED; else RES=NO_REBOOT; fi
    if waitfor "command line:.*mtdblock_bbt_ro2" $(( $(el) + 120 )); then say "main slot booted (root ro2)"; RES=PASS; fi
    sleep 60; shot main ;;
esac
stop
OTA_OFF=$(python3 -c "
import struct,sys
d=open(sys.argv[1],'rb').read(0x6000)
for i in range(0x5808,0x5c00,0x30):
    n=d[i:i+32].split(b'\0')[0]
    if n==b'ota': print(struct.unpack('<I',d[i+0x24:i+0x28])[0])" "$UBOOT")
say "ota flag at end: '$(dd if="$R/nand.bin" bs=1 skip=$OTA_OFF count=16 2>/dev/null | tr -cd '[:print:]')'"
say "counter at end: '$(dd if="$R/nand.bin" bs=1 skip=$((OTA_OFF + 0x40000)) count=16 2>/dev/null | tr -cd '[:print:]')'"
KOFF=$(python3 -c "
import struct,sys
d=open(sys.argv[1],'rb').read(0x6000)
for i in range(0x5808,0x5c00,0x30):
    if d[i:i+32].split(b'\0')[0]==b'kernel': print(struct.unpack('<I',d[i+0x24:i+0x28])[0])" "$UBOOT")
KL=$(stat -c %s "$C/xImage.stock")
[ "$(dd if="$R/nand.bin" bs=4096 skip=$((KOFF / 4096)) count=$(( (KL + 4095) / 4096 )) 2>/dev/null | head -c $KL | md5sum | cut -c1-32)" = "$(md5sum < "$C/xImage.stock" | cut -c1-32)" ] \
    && say "kernel partition = stock xImage" || say "kernel partition != stock xImage"
grep -a -E "bootguard|bgtest|hibyguard|adc key:|Kernel command line|recovery|Upgrade|upgrade|storage medium|autoupdate|ota:" "$LOG" | tr -d '\r' | cut -c1-200 > "$R/summary.txt"
say "RESULT $SCEN: $RES (log $LOG, summary $R/summary.txt)"
[ "${KEEP:-0}" = 1 ] || rm -f "$R/nand.bin" "$R/sd.img" "$R"/*.ppm
