# os/stockui — S1 testbed: ByOS on the stock (or our) kernel in the X1600 VM

Research tooling for `docs/research_stock_ui_shutdown.md`. Emulator only: nothing here is
flashed or shipped. No HiBy file is stored here; images are built from the user's own
`.upt` and `mtd0` dump at run time.

## Build the testbed (WSL)

```sh
S1=~/hiby/os-work/s1; R=/mnt/c/.../kelpfish
# 1. ByOS firmware from the user's .upt (the project's own patcher; venv python has pycdlib)
~/hiby/venv/bin/python $R/tools/hibyos_patcher.py ~/hiby/orig/r3ii_2025.upt --out-dir $S1/byos --no-pause
# 2. NAND + SD images (private rootfs copy: cywdhd off + S00s1hook; SD: ByOS payload + extras)
#    mtools/dosfstools: apt-get download mtools dosfstools && dpkg -x *.deb $S1/hosttools (no root)
python3 $R/os/stockui/mkvm.py --upt $S1/byos/r3ii_2025.upt --uboot ~/hiby/bootloader/mtd0_uboot.bin \
    --out $S1/vm/byos --nand-image <private copy of apps/harness_vm/x1600/nand_image.py> \
    --payload $R/out/sd/ByOS --sd-extra $S1/sdextra          # sdextra/Music/*.wav|mp3|flac, sdextra/s1/
# 3. QEMU: V1a's tree (0001-0003) + qemu/0101-s1-pdma-i2s-sink.patch (qemu/apply_pdma_sink.py),
#    configure --target-list=mipsel-softmmu, ninja -j8 -> $S1/bin/qemu-system-mipsel.s1
# 4. guest tools (static musl): bash $R/os/stockui/build_tools.sh  -> $S1/gbin/{s1thr,s1stat}
```

## Run

```sh
bash run_vm.sh $S1/vm/byos            # console socket con.sock (+serial.log), HMP mon.sock, SD on MSC1
python3 vmsh.py wait                  # until the guest shell answers
python3 hmp.py key power; python3 hmp.py tap 160 272 ...   # first-run wizard (English / US / New York)
python3 hmp.py shot out.png           # screendump -> PNG
python3 vmsh.py push ../../bin/hibyplay /tmp/hibyplay 755
python3 vmsh.py run "/tmp/hibyplay list -m 3 -u /usr/data/mnt/sd_0/Music/sine300s.wav"
kill $(cat $S1/vm/byos/qemu.pid)      # only your own QEMU; guest 'reboot' halts: use hmp.py system_reset
python3 setkernel.py $S1/vm/byos/nand.bin XIMAGE   # same userdata on another kernel (e.g. K4's build)
```

Environment: `QEMU=` (binary), `SINK_BPS=` (PCM sink rate, default 352800 B/s, 0 = off),
`MEM=`, `NO_SD=1`, `MODEL=r1` (HiBy R1 machine: 480x800, CST816S touch; default `r3ii_2025`).

## HiBy R1 port (`r1port/`, phase 1)

ByOS built with `-DHM_MODEL_R1` (logical 320x533 screen scaled x1.5 by the library) preloaded into
the user's stock R1 firmware, without patcher or installer:
`ASSETS=<release SD>/ByOS/payload/shell bash r1port/mkr1vm.sh <stock R1 home screenshot>`, then
`MODEL=r1 bash run_vm.sh ~/hiby/os-work/r1port/vm/byos` (the image also carries `/opt/r1port/hibyplay`
and `hibysetctl`, the command-line clients of the library's 'L'/'Q' and 'S' commands).
`r1port/tablecheck.py SHIM_C PLAYER r1|r3` checks every per-model address of the shim against the
player binary (signatures, jump-table cases, data addresses); `r1port/sigmask.py` lists candidate R1
addresses for the shim's signatures; `r1port/evlog.c` logs an input device for N seconds (static
musl; `getevent` blocks the console until it has its count); `r1port/scalebench.c` checks and times
the x1.5 scaler. The R1 stock UI blanks the panel after 30 s and its touch driver sleeps with it:
check `qom-get /machine/dpu panel-on` and press POWER before tapping.

## Measure / experiment

| Script | What |
|---|---|
| `s1measure.py -d 20 -l LABEL [--strace hiby_player]` | per-thread CPU ticks, wakeups/s (voluntary switches), policy, wchan; per-process totals, interrupts/s, vmstat, meminfo, mapping classes → `~/hiby/os-work/s1/meas/LABEL/report.txt` |
| `guest/s1strace.sh PROC SECS` | per-thread syscall counts and ioctl targets (stock `strace`) |
| `s1freeze_test.py LABEL freeze\|idle\|none "COMM ..." SECS` | freeze (ptrace, only those threads) or SCHED_IDLE a thread set, then check playback/next/pause/volume |
| `guest/s1zram.sh HOG_MB HOLD_S "COMM ..."` | zram pressure test with/without frozen UI threads (our kernel) |
| `tools/s1thr.c` | `idle/batch/other/fifo/nice/freeze/show` per thread |
| `tools/s1stat.c` | cheap `/proc` snapshot (threads, procs, smaps or maps classes) |

Notes: the guest shell is the stock console `/bin/sh` (inittab) — UART0 is the Bluetooth
UART and must not get a `-serial`. QEMU TCG timing is not the real SoC: use counts and
ratios, not absolute CPU % or ms.

## 1.2.4 tests (nice / underrun counter / experimental parking, Auto-Lock poke)

Fast install of test builds: with the VM off, `mcopy` the new `hibymod_disp.so` / `hibyshell` to the
SD image as `s1/install/…` (the SD's `s1/autorun.sh` = `guest/s1_autorun.sh` installs them and
restarts the guest through `hibyguard reboot`). QEMU: `run_vm.sh` passes
`-global ingenic-tcu.wdt-clrz=on` (patch 0102) so `hibyguard`'s watchdog works.

| Script | What |
|---|---|
| `s1func_test.py LABEL` | playback, next, previous, pause, resume, volume, track end, screen off/on, a stock-backed app and back |
| `s1park_fail.py LABEL kill\|stop\|release\|liveness` | parking failure cases, time until every held thread runs again |
| `s1autolock_test.py LABEL taps\|idle [SECS] [X Y]` | panel-on over time inside an app, tapping every 9 s or idle |
| `s1idle_probe.py LABEL "NAME:TYPE CODE VALUE …"` | which events written into the player's touch device reset the stock Auto-Lock |
| `s1tidal_test.py [WAIT]` | open Tidal from the launcher and report the shell's navigation result |
| `tools/s1hm.c`, `tools/s1evinj.c` | v9 shared-state fields; inject input events |
