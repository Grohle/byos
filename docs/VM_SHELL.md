# Running hibyshell in the QEMU harness

The real `hibyshell` binary (same build as on the device) runs unmodified inside the MIPS harness of
`apps/harness_vm` (see `docs/research_apps_vm.md` for the VM itself). It is used to exercise and
measure UI code (first user: the Apps store) without touching the HiBy.

## How it works

The shell normally lives next to `hiby_player` with our `hibymod_disp.so` preloaded. In the VM a
small stand-in replaces both:

| Piece | File | Role |
|---|---|---|
| `hm_vmplayer` | `apps/harness_vm/tools/hm_vmplayer.c` | Creates the shared state of `src/hm_shared.h` (`/dev/shm/hibymod_fbstate`, `/dev/shm/hibymod_frames`), the FIFO `/tmp/hibymod_disp` and the input socket. Emulates the panel: a `P` waits for the next 44.3 Hz frame edge and copies `frames[0]` (dirty rows) into `/dev/fb0`, so `present()` blocks like on the device. The "player" only shows a stock home (painted to match `home.sig`) and bumps `home_hits`, so the shell enters its launcher. Logs every present and can record frames. |
| `hibyinput` | `apps/harness_vm/tools/hibyinput.c` | The harness input daemon (5 evdev devices named like the HiBy's, TCP control). It now also logs each touch to `/tmp/hibyinput.log` (`D/M/U ms x y`, CLOCK_MONOTONIC). |
| `shell_vm.sh` | `apps/harness_vm/guest/shell_vm.sh` | Guest side: tmpfs `/usr/data` (24 MB, like the free space of the device) and a separate tmpfs at `/usr/data/mnt/sd_0` (so the store sees an SD card), copies the shell assets, writes `user.ini` (language), the extra repo URL, starts `hm_vmplayer` and `hibyshell`. |
| `shell_vm_prep.sh` | `apps/harness_vm/shell_vm_prep.sh` | Host side (WSL): makes a **private** copy of the harness in `~/hiby/vm_store` (own rootfs, own `share/`, so it never collides with experiments in `~/hiby/vm`), builds the two tools, stages the shell, the ByOS SD payload assets, `hibynet` + `cacert.pem`, the firmware font, `out/apps/hola.hpk` as an SD package and a local test repository. |
| `mk_testrepo.py` | `apps/harness_vm/scripts/mk_testrepo.py` | Local store repository: the real `hola` package plus 24 filler apps with generated icons (some featured, some "in testing"), served over HTTP from the host. |
| `vmdrive.py` | `apps/harness_vm/vmdrive.py` | Scriptable driver: taps, swipes, held drags, screenshots, frame recording, shell restarts; at the end it pulls the logs and writes a timing report. |

The guest CPU must have an FPU (`--cpu 24Kf`): the shell is hard-float.

## Usage

```bash
# WSL, once (and after rebuilding the shell)
bash tools/wsl/zbuild_shell.sh                       # or any build of src/hibyshell.c
bash apps/harness_vm/shell_vm_prep.sh /path/to/hibyshell
# start the VM (keeps running; the shell starts at boot via share/autorun.sh)
cd ~/hiby/vm_store && ./run_vm.sh --cpu 24Kf --port 5566
# in another terminal: the local test repository (guest sees it as http://10.0.2.2:8765/index.json)
cd ~/hiby/vm_store/share/hs/repo && python3 -m http.server 8765 --bind 127.0.0.1
# drive it
cd <repo>/apps/harness_vm
HIBY_PORT=5566 python3 vmdrive.py scripts/store/store_first.cmds /tmp/out_first   # empty cache
HIBY_PORT=5566 python3 vmdrive.py scripts/store/store_flow.cmds  /tmp/out_flow    # full walkthrough
HIBY_PORT=5566 python3 hibyctl.py shot /tmp/s.png                                 # ad hoc
```

To swap the shell without rebooting: copy the binary to `~/hiby/vm_store/share/hs/bin/hibyshell`
and use `restart` in a script (or `sh /mnt/share/hs/shell_vm.sh restart [nocache]` in the guest).
The guest's `/usr/data` is a tmpfs: it survives shell restarts but not a VM reboot. Options:
`share/hs/lang` (`es`, `en`, `fr`), `share/hs/repo_url` (`none` for no extra repository),
`share/hs/noauto` (do not start the shell at boot). The default ByOS repository is fetched for
real from GitHub through QEMU's user-mode network (`hibynet`, TLS) and works.

### Kernel/memory fidelity options (custom-kernel track)

`build_kernel.sh` now matches the R3 II constraints more closely: **PREEMPT**,
**HZ=100** by default (`HIBY_HZ=250`/`1000` for comparison), **SWAP + ZRAM
LZ4 + COMPACTION**, optional modules as before, and **ALSA `snd-dummy`/`snd-aloop`**
cards for PCM/period tests. `config-6.1.192-hiby` is the resulting config.

`run_vm.sh` options:

- `--zram MB[,MEM_LIMIT_MB]` adds `hiby.zram=...`: the guest runs
  `guest/zram.sh`, creates `/dev/zram0` (LZ4), sets `mem_limit`, `mkswap` and
  `swapon` before the memory profile. `/proc/swaps` and `zram0/mm_stat` are logged.
- `hiby.mem=real` / `--profile real`: same ~10 MB target as `coexist`, but the
  pressure is split as 60 % anonymous (swappable) + 40 % file-backed/evictable
  (real code/page-cache behaviour) instead of `memhog` + `mlock` only.
- `hiby.mem=own` / `--profile own`: custom-OS budget (~24 MB available), same
  realistic split (no `hiby_player`/HGL DMA).

The old `coexist`/`solo` profiles remain unchanged (`memhog` + `mlock`).
`guest/fidelity_test.sh` prints kernel/zram/ALSA/memory state into `share/fidelity.log`;
`apps/harness_vm/scripts/fidelity_smoke.sh` boots the VM, runs it and fails unless the
kernel is PREEMPT, `/dev/zram0` is active and `sndprobe` sees the dummy/loopback PCMs.

### L1: Letux 7.4 on malta, and the X1600 lab (L2)

`scripts/build_letux_malta.sh` builds the Letux 7.4 kernel (pinned commit from
`goldelico/letux-kernel`, same config options as `build_kernel.sh`, plus the vfb
320x480x16 patch) to `out/vmlinux-hiby-7.4` + `out/kernel7.config`, using the
cross tools in `~/hiby/vm/xtc`. Select it with `run_vm.sh --kernel
out/vmlinux-hiby-7.4` (or `HIBY_KERNEL=...`, and `KERNEL=... fidelity_smoke.sh`).
This tests the actual kernel version/config, zram/swap, suspend/watchdog code and
our rootfs/init/player, while still using malta (not X1600 peripherals).

`apps/harness_vm/x1600/` is the L2 machine for the HiBy R3 II (2025) and HiBy R1:
`nand_image.py` builds a raw 128 MiB SPI NAND image whose partition offsets/sizes are
parsed from the supplied `mtd0` dump's table at `0x5800` (fallback R3 II layout) with
the `ota:kernel` flag, and can extract + MD5-verify `xImage`/`rootfs.squashfs` from a
HiBy `.upt` (`--upt`).
`scripts/build_qemu_x1600.sh` builds the custom QEMU 10.2 machine `-M x1600`
(reusing OpenIPC/qemu-bench device models + our patch), whose `hiby-model`
(`r3ii_2025`/`r1`) selects the DPU size (320×480 or 480×800);
`scripts/run_x1600.sh` runs it and `scripts/x1600_smoke.sh` (also `MODEL=r1`)
asserts that the real `mtd0` U-Boot SPL boots the stock Linux 4.4.94 kernel, 7 MTD
partitions, squashfs rootfs and display init. `README.md` has the MMIO map, model
table, current status and next milestones (I2C/PMIC/touch, audio, recovery/.upt on
SD, input injection). No firmware is stored in the repo.

### ByOS Bench web UI

`apps/harness_vm/ui/bench.py` is a local web UI and controller styled like the ByOS
Android app (black/dark-grey cards, blue accent). Start it in WSL and open it in the
browser:

```bash
python3 apps/harness_vm/ui/bench.py --host 0.0.0.0 --port 8790
# open http://localhost:8790
HIBY_VM=~/hiby/vm_store python3 apps/harness_vm/ui/bench.py --host 0.0.0.0 --port 8790
```

It loads firmware `.upt` / kernel files (stored in `$VM/uploads/`), launches the VM
with the chosen kernel, profile, CPU and ZRAM, streams the 320×480 framebuffer into a
virtual R3 II, and maps touch gestures plus the real side buttons (`POWER`, prev,
`PLAYPAUSE`, next, `VOLUMEUP`, `VOLUMEDOWN`; hold Power for a long press) to the
guest evdev devices. A **Modelo** dropdown selects the emulated model: HiBy R3 II
(2025) or HiBy R1 (real firmware on QEMU X1600; R1 uses a 480×800 DPU screen and R1
body) or Laboratorio L1 · Malta (the harness above). In X1600 modes the screen is
the real DPU `screendump` (320×480 for R3 II, 480×800 for R1); touch/buttons there
arrive in M4. It also shows the serial log, live MemAvailable/Swap stats (Malta),
activity history, a guest shell and PNG snapshot capture. With
`HIBY_VM=~/hiby/vm_store` the screen shows the real ByOS launcher; the base
`~/hiby/vm` rootfs leaves the framebuffer black until an app is started. See
`apps/harness_vm/ui/README.md` and the end-to-end check `scripts/bench_smoke.py`.

### Script commands (`vmdrive.py`)

`mark LABEL` names the next touch in the report; `tap X Y [MS]`, `swipe X1 Y1 X2 Y2 [MS]`,
`down/move/up`, `drag X1 Y1 X2 Y2 MS` (no release: combine with `sleep` + `up`, e.g. pull to
refresh), `sleep MS`, `shot NAME`, `rec N NAME` (the next N presented frames to
`share/hs/rec/NAME.bin`, viewable with `tools/recsheet.py`), `sh CMD`, `restart [nocache]`,
`wait_log TEXT [MS]`.

Store scripts: `apps/harness_vm/scripts/store/` (`store_first.cmds`, `store_flow.cmds`,
`store_pull_rec.cmds`). Coordinates assume the default launcher (Apps icon at 265,165).

### Report

For every marked touch, `report.txt` gives:

- **feedback**: ms from touch-down (hibyinput log) to the first presented frame whose content
  changed (hm_vmplayer log). This is touch-to-feedback including any queueing in the shell.
- **frames / mean / max**: presents between touch-down and 600 ms after release. Gaps while
  nothing changes (finger held still, idle) are expected and not stalls.
- the shell's own profile lines (`perfil tienda: … dibujo X ms`, `tienda: respuesta (…)`).

## Fidelity

QEMU TCG is not the XBurst: absolute times are not the device's. Compare builds against each
other (before/after) and look at the in-shell render times relative to the 22.6 ms panel frame.
Not emulated: real player frames (only a static home), the overlay layer, the watchdog, audio,
WiFi latency. `/dev/mem` is never touched (LCD clock changes are disabled in `power.inc.c`).
