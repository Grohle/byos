# Switching the stock UI off deeply (ByOS on our own 4.4 kernel)

Date: 2026-12-18. Task S1. Device: HiBy R3 II (2025), firmware v1.3, ByOS 1.2.3.
Tooling: `os/stockui/` (testbed, measurement and experiment tools, private QEMU patch).

Evidence tags used in every table:

| Tag | Meaning |
|---|---|
| **[V-vm]** | measured in the X1600 QEMU machine running the real stock kernel, stock modules, real `hiby_player` + ByOS shim + `hibyshell` (command shown or in `os/stockui/`) |
| **[V-vm-k4]** | same, but booted on our own 4.4.94 kernel (K4 build `xImage-r3ii_2025-k4-cpufreq-v3`, zram) |
| **[V-static]** | read in the stock binaries/modules/scripts, the SDK, the repo source or another agent's verified notes |
| **[I]** | inferred, not measured |

**Emulator caveat (applies to every number below).** QEMU TCG is not the real SoC:
absolute CPU %, ms and fps are meaningless. Thread structure, which thread does what,
syscall and wakeup *counts*, blocking behaviour, deadlock/no-deadlock, memory sizes and
before/after ratios are meaningful. Where a number is TCG-dependent it says "TCG".

---

## 0. Summary

1. **The stock UI does not burn CPU by drawing while ByOS is in front; it burns wakeups by
   polling.** With the ByOS launcher (or a static stock page) in front, `hiby_player`
   presents ~0 frames (1 `FBIOPAN_DISPLAY` in 10 s) but wakes **~760 times/s**, of which
   **~650/s** are UI/service polling loops and ~110/s the audio thread. This is the same
   playing or paused, screen on or **screen off** [V-vm, §2].
2. **The hot pollers** (per second, playing, launcher idle) [V-vm, strace]:
   `lg_message_thread` 838 `gettimeofday` + 32 sleeps; `system_lister` 489 `sysinfo` + 44
   sleeps + 4.5 `open`; `lg_music_player` 82, `lg_http_msg` 81, `lg_cover_thread` 45,
   `lg_playing_plan` 42, a `system_main_thr` helper 42, `HiBy_Event_Thread` 31, `lg_ial` 25
   sleeps/polls; the GUI main thread 31 polls. The audio thread itself also polls every 10 ms
   when paused.
3. **The stock UI's memory is mostly cold.** On our kernel with zram, under a 16 MB pressure
   test, `hiby_player` shrank from **13.9 MB to 2.4–3.1 MB resident** (7.9–8.5 MB went to
   zram and **stayed there** after the pressure ended) while music kept playing with no
   position gap [V-vm-k4]. On the stock kernel (no swap) the same pages cannot leave RAM:
   `MemAvailable` is **7.1 MB** with music playing [V-vm].
4. **Per-thread freezing works and is safe for audio with the right thread set** (ptrace
   stop of individual threads; no kernel change needed) [V-vm, §3.2]:
   21 service/poller threads frozen → playback, next, pause, volume all keep working, and
   `hiby_player` wakeups fall from **763/s to 367/s**. Freezing the GUI main thread,
   `lg_ial` or `lg_music_player` keeps audio playing but **kills ByOS's own transport
   controls** (they are injected key presses that the stock UI threads interpret);
   freezing `HiBy_Event_Thread` breaks track start.
5. **cgroups (freezer, cpu, memcg) are not in the stock kernel nor in K4's build**, and
   enabling them changes `task_struct`/`struct page` layouts (vendor-module ABI risk) [V-static].
   The recommended design therefore uses **ptrace-free per-thread SCHED_IDLE + a small
   own kernel patch-set that needs no struct change**, plus zram, and moves ByOS's
   controls to direct player calls so the UI threads can be parked.

---

## 1. Testbed (Stage 1)

### 1.1 What runs

| Step | Status | Evidence |
|---|---|---|
| Interactive root shell into the X1600 guest | **done**: the stock console `-/bin/sh` (inittab) over a QEMU socket chardev; `vmsh.py` run/push/pull | [V-vm] 300 KB push 12 s, pull 21 s, md5-checked |
| ByOS firmware from the user's `.upt` with the project's own patcher | **done**: `tools/hibyos_patcher.py` → ByOS 1.2.3 `.upt` (7 s) | [V-vm] |
| ByOS installed from an emulated SD (`out/sd/ByOS` payload) | **done**: `hibyos_install.sh boot` installed 1.2.3 (13.9 MB) | [V-vm] SD `install.log` |
| Launcher with `hiby_player` + shim + `hibyshell` | **done** on the stock kernel and on K4's kernel | screenshots `~/hiby/os-work/s1/logs/byos_launcher_*.png` |
| Music playing | **done**: `hibyplay list -u .../sine300s.wav` (ByOS's `L` command); position advances 5 s per 5 s; decode, output thread, AIC DMA all run | [V-vm] |

### 1.2 Workarounds (all in private copies; nothing of the bench changed)

| # | Problem found | Root cause | Workaround | Where |
|---|---|---|---|---|
| W1 | No usable second UART | UART0 (`ttyS0`) is the **Bluetooth HCI UART** (`bt_init` → `brcm_patchram_plus /dev/ttyS0`, and `hiby_player` references it); UART1/3 are not enabled in the DTB (`/proc/tty/driver/serial` lists uart0, uart2 only) | Use the console UART2: stock inittab already respawns `-/bin/sh` on `/dev/console`; QEMU `-chardev socket,...,logfile=serial.log -serial chardev:con`; `vmsh.py` frames output with tagged base64 lines + md5 so console noise cannot corrupt it | `run_vm.sh`, `vmsh.py` |
| W2 | SD card not detected | R3 II SD is **MSC1** (`soc_msc.sh`: `msc1_cd=PB22` active low, `msc1_pwr=PA13`); QEMU wires no CD line for MSC1 and idle GPIO inputs read high (= no card) | `-drive if=sd,index=1` + start paused (`-S`), `qom-set /machine/gpio pb 0xffbfffff`, `cont` | `run_vm.sh` |
| W3 | Guest hung after inserting the SD at run time | the CD level change left the GPIO interrupt pending → guest looping in `ingenic_cascade` (PC sampled over HMP) | W2 (card present from reset). V1a's later GPIO fix ("no level latch on unmasked function pins") targets this | — |
| W4 | No PCM progress: player stops after 371 ms and `HiBy_Main_Thread` spins | the X1600 AIC (0x10079000, TX FIFO +0x34) is not modelled; PDMA channel (DRT 0x3E) never moves (read with `devmem` on the channel registers) → the ALSA ring (4 × 4096 frames = 371 ms at 44.1 kHz) fills and never drains | **Private QEMU patch** `os/stockui/qemu/0101-s1-pdma-i2s-sink.patch`: requests of type `sink-drq` (0x3E) are paced by a byte budget refilled at `sink-bps` (352 800 B/s = 44.1 kHz × 2 × 32-bit) and discarded; `-global ingenic-pdma.sink-bps=352800`. Default off. 48 kHz tracks run ~8 % slow | `qemu/`, `run_vm.sh` |
| W5 | Reboot loop → ByOS safe mode | **Emulator artefact (root-caused, §5.1):** the X1600 kernel feeds the watchdog with TCSR bit 10 (counter clear); the QEMU TCU model honoured that bit only on XBurst2, so every feed was ignored and the guest reset exactly 30 s after `hibyguard` armed it (~43 s uptime), every boot | **Private QEMU patch** `qemu/0102-s1-tcu-wdt-clrz.patch` + `-global ingenic-tcu.wdt-clrz=on` (run_vm.sh default; `WDT_CLRZ=off` gives the old model). No `guard_nowd` needed any more | `qemu/`, `run_vm.sh` |
| W6 | Guest `reboot` → "Reboot failed -- System halted" | QEMU machine restart path not modelled for the kernel's restart handler (watchdog resets do work) | HMP `system_reset` | `hmp.py` |
| W7 | First-run wizard, 30 s screen-off | fresh userdata | V1a's QEMU input patch (0003): POWER, then taps English (160,272) → United States (160,157) → New York (160,80) | `hmp.py tap/key` |
| W8 | ~40 s Wi-Fi loop at boot | BCM4343 not modelled | `cywdhd.sh` commented in the private rootfs copy (same as `nand_image.py --skip-cywdhd`) | `mkvm.py` |
| W9 | Slow, self-polluting measurement | a busybox loop over `/proc` forked ~3 processes per thread (12 s per snapshot under TCG, its own CPU dominated `/proc/stat`) | `tools/s1stat.c` reads `/proc` in one process (~0.1 s) | `s1stat`, `s1snap.sh` |
| W10 | Random guest resets during long test scripts | a client that stays connected to the console socket without reading lets the socket buffer fill. QEMU's paced UART then stops transmitting, the guest's console writes block and printk busy-waits on the UART, so the guest starves and the watchdog resets it (QEMU guest log: `ingenic-tcu: watchdog reset`) | `vmsh.py` reads the socket from a background thread at all times | `vmsh.py` |
| W11 | Pushing big binaries over the console is slow (4 MB in more than 10 min) | the UART is the only channel | stage files on the SD image while the VM is off (`mcopy`). `guest/s1_autorun.sh` installs `s1/install/{hibymod_disp.so,hibyshell}` over ByOS and restarts through `hibyguard reboot` | `guest/s1_autorun.sh` |

Not needed: the shim's firmware signature checks passed unchanged (the VM runs the real
v1.3 binaries); no device model was missing for the shell or the launcher.

### 1.3 How the bench maintainer adopts it (QEMU args + hooks)

- Guest shell: **no rootfs hook is required.** Replace `-serial file:LOG` with
  `-chardev socket,id=con,path=DIR/con.sock,server=on,wait=off,logfile=LOG,logappend=on -serial chardev:con`
  and use `os/stockui/vmsh.py -s DIR/con.sock run|push|pull|wait`. Do **not** give UART0
  a `-serial` (it is the BT UART; V1a's patch puts its HCI stub there when no `-serial` is given).
- SD: `-S -drive if=sd,index=1,file=sd.img,format=raw`, then HMP
  `qom-set /machine/gpio pb 0xffbfffff` and `cont`.
- PCM: build QEMU with `0101-s1-pdma-i2s-sink.patch` and pass `-global ingenic-pdma.sink-bps=352800`.
- Watchdog: build QEMU with `0102-s1-tcu-wdt-clrz.patch` and pass `-global ingenic-tcu.wdt-clrz=on`
  (without it any guest that arms the watchdog, e.g. ByOS's `hibyguard`, is reset 30 s later
  however often it feeds it: W5).
- Optional hook `os/stockui/guest/S00s1hook`: runs `s1/autorun.sh` from the SD once it is mounted.

---

## 2. What the stock UI costs behind ByOS (Stage 2)

Method: `os/stockui/s1measure.py -d 20 -l LABEL` (two `s1snap.sh` snapshots 20 s apart:
`/proc/*/task/*/stat` + `status`, `/proc/stat`, `/proc/interrupts`, `/proc/vmstat`,
`/proc/meminfo`), `guest/s1strace.sh hiby_player 10` (per-thread syscall counts with
the stock `strace`). Raw data under `~/hiby/os-work/s1/meas/<label>/`.
ByOS 1.2.3 on the stock kernel; player started through ByOS's fast path
(`/usr/data/hibymod/fast/hiby_player`); `rt_tid` = `HiBy_Main_Thread` at SCHED_FIFO.

### 2.1 Per-state totals [V-vm]

| State | `hiby_player` CPU (TCG %) | `hiby_player` wakeups/s (vcsw) | `hibyshell` CPU / wakeups/s | system ctxt/s | intr/s | `hiby_player` VmRSS |
|---|---:|---:|---:|---:|---:|---:|
| A launcher, paused, screen on | 6.6 | 764 | 0.5 / 19.7 | 1407 | 792 | 11.5 MB |
| B launcher, **playing**, screen on | 8.6 | 757 | 0.7 / 19.6 | 1435 | 835 | 12.5 MB |
| C playing, **screen off** (stock blank) | 7.0 | 761 | 0.5 / 19.7 | 1404 | 678 | 11.4 MB |
| D playing, stock page (Books) visible, idle | 8.2 | 754 | 0.6 / 19.7 | 1429 | 1036 | 12.3 MB |
| D' stock page while swiping (12 s strace) | — | — | — | — | — | 67 frames presented by the GUI main thread (1 shim `cacheflush` per frame) |

`hibyguard`: 1 wakeup/s, 0.38 MB locked. Whole system idle ≈ 91–94 % (TCG).
`/proc/stat` total CPU 6–10 % (TCG) in all states.

### 2.2 Per-thread table, state B (playing, launcher idle) [V-vm]

Role column: from the thread name, the Ghidra notes of `research_custom_os_perf.md`, the
syscalls and the freeze experiments of §3.2 (marked).

| TID | Thread | Role | CPU (TCG %) | wakeups/s | Main syscalls / s (strace) | Needed for |
|---|---|---|---:|---:|---|---|
| 1337 | `HiBy_Main_Thread` | **audio output** (WRITEI on `pcmC0D0p`), FIFO via shim | 2.2 | 109 | 21.5 `WRITEI`, 43 `sched_setscheduler` (shim RT toggle), 86 `gettimeofday`, 40 `read`; paused: 10 ms `nanosleep` loop | audio (never touch) |
| 1340 | `system_lister` | system state lister, 100 Hz loop | 1.5 | 94 | **489 `sysinfo`**, 44 `nanosleep`, 4.5 `open` | freezing it broke nothing in the VM; jack/USB/battery change handling untested [I] |
| 1150 | `system_main_thr` (main) | GUI main loop + **presenter** (FBIOPAN, HGL DMA) | 1.2 | 31 | 92 `gettimeofday`, 31 `poll`+`read` | key-driven controls (§3.2 F3) |
| 1373 | `lg_playing_plan` | play plan / timers | 0.9 | 48 | 42 `nanosleep` + 42 `gettimeofday` | not needed for playback [V-vm F1] |
| 1210 | `lg_message_thread` | message dispatcher | 0.5 | 94 | **838 `gettimeofday`**, 32 `nanosleep` | not needed for playback/controls [V-vm F1] |
| 1336 | `lg_music_player` | music activity controller | 0.4 | 94 | 82 `nanosleep` | **pause/resume keys** (§3.2) |
| 1339 | `lg_ial` | input abstraction (evdev/uinput reader) | 0.4 | 55 | 25 `poll` + 25 `nanosleep` | **all key-driven controls** (§3.2) |
| 1166 | `lg_http_msg` | HTTP/streaming messages | 0.4 | 94 | 81 `nanosleep` | Tidal/Qobuz/online [I] |
| 1338 | `HiBy_Event_Thread` | player event loop (30 ms) | 0.3 | 32 | 31 `nanosleep` | **track start/advance** (§3.2) |
| 1216 | `system_main_thr` helper | 20 ms timer loop | 0.3 | 48 | 42 `nanosleep` + 42 `gettimeofday` | unknown [I] |
| 1217 | `lg_cover_thread` | cover worker (20 ms idle) | 0.2 | 48 | 45 `nanosleep` | covers [I] |
| 1211/1213 | `system_main_thr` helpers | netlink/uevent recv, poll | 0 | <1 | — | hotplug [I] |
| 1165 | `ot device` | output-device manager | 0 | 1 | futex | output switching [I] |
| 1356-1373 | `link_*`, `transport_recei`×3, `airplay meta/data`, `lg_dlna`, `hibylink_cover_` | HiByLink, AirPlay, DLNA, transports | 0 | 1–2 each | `_newselect`, recv | those services |
| 1200…6113 | `lg_explore`, `lg_most_played_`, `lg_list_thread`, `lg_broadcast`, `album_cover_par` | library/list workers | 0 | 0 | futex | library browsing |
| 1152/1153/1157/1158 | unnamed (`hiby_player`) | ByOS shim threads [I]: control FIFO (`pipe_wait`), watchdog (1 s), input bridge (poll), monitor | 0 | 1–2 | — | ByOS |

Sum of the pollers that are pure waste while ByOS owns the screen and no stock service is in
use (`system_lister`, `lg_message_thread`, `lg_http_msg`, `lg_cover_thread`,
`lg_playing_plan`, helper 1216, plus the paused-audio 10 ms loop): **~450–550 wakeups/s and
~1 400 cheap syscalls/s** (`gettimeofday`, `sysinfo`) [V-vm]. The 100 Hz / 33 Hz / 20 ms
loops of `research_custom_os_perf.md` §2.1 are confirmed; there are **four** 100 Hz loops,
not one (`system_lister`, `lg_message_thread`, `lg_music_player`, `lg_http_msg`).

### 2.3 Framebuffer / DMA work [V-vm + V-static]

| Situation | GUI main thread presents | Shim work per player frame |
|---|---|---|
| ByOS launcher/app in front, stock page static | **~0 frames** (1 `FBIOPAN_DISPLAY` in 10 s) | none |
| Stock page scrolling (behind ByOS in capture mode, or visible) | ~11 frames/s (TCG) | `cacheflush` 300 KB + `memcpy` 300 KB into `frames[1]` + status-bar fix (`comp_take_player`) |

So the "double presenter / vsync contention" cost exists only while the stock UI redraws
(stock pages, stock dialogs, stock topbar changes); the ByOS compositor already serialises
it. The panel DPU interrupt (`jzfb`) runs at ~57/s whenever the panel is on, 0 when the
stock UI blanks it.

### 2.4 Memory [V-vm, stock kernel]

| | value |
|---|---|
| MemTotal | 56 936 kB |
| MemAvailable, playing, launcher | **7.1 MB** (MemFree 2.7 MB, Cached 11.2 MB, AnonPages 17.0 MB, Shmem 5.1 MB, Slab 7.0 MB) |
| `hiby_player` resident (statm) | 3 088 pages = **12.3 MB** (539 file pages = 2.2 MB, anon ≈ 10 MB) |
| `hibyshell` resident | 1 210 pages = 4.8 MB (1.3 MB file) |
| `sys_server`, `bluealsa`, `bluetoothd`, `dbus`×2, `hibyguard`, `hibybudsd` | 0.5 + 0.4 + 1.0 + 1.0 + 0.4 + 0.15 MB |
| `hiby_player` mapped (virtual) | HGL DMA 6 144 kB (`/dev/sa_hgl_dma`, kernel coherent memory, not in RSS), fb 900 kB (`frame_num=3`), ByOS shm 964 kB, heap 6.2 MB, libs 7.9 MB, exe 5.5 MB |
| `echo 3 > drop_caches` | frees 3.4 MB, **re-filled within 20 s** (code working set re-read from flash) |
| VM knobs | `min_free_kbytes` 1779, `swappiness` 60, `dirty_ratio` 10, `dirty_background_ratio` 5, `overcommit_memory` 1 |

The stock kernel has **no `/proc/PID/smaps`** (`CONFIG_PROC_PAGE_MONITOR` off) and no
cgroups (`/proc/cgroups` absent): per-mapping RSS/PSS cannot be measured on it.

### 2.5 Kernel side and stock daemons [V-vm]

| Source | Rate | Note |
|---|---:|---|
| OST timer interrupts | 530–570/s | HZ=100 + hrtimers armed by the ~760 user sleeps/s |
| `I2C0` interrupts | 39/s | PMIC/fuel gauge traffic (axp2101 1 s thread, cw2015) [I: split] |
| `adc` interrupts | 20/s | key ADC / headset ADC polling (`sa_sound_switch` 5 Hz work, `keyboard_adc`) |
| `kworker/0:*` | 7–18 wakeups/s | includes `sa_sound_switch` 200 ms self-requeued work [V-static] |
| `rcu_preempt` | 40/s | follows the user wakeup rate |
| `axp2101` kthread | 1/s | `thread_dosomthing` |
| `sys_server` | 9 threads × 1 wakeup/s | 1 s sleep loops |
| `mmcqd/1` | 3.5–3.9 % TCG | SD reads of the WAV (emulation cost of the SD model) |

---

## 3. Mechanisms (Stage 3)

### 3.1 Ranking

| # | Mechanism | Tested | Effect measured | Audio / features | Lock-up risk | Kernel/ABI | Effort | Verdict |
|---|---|---|---|---|---|---|---|---|
| M4 | **zram swap + reclaim tuning** (push the stock UI's cold memory out) | **yes** [V-vm-k4] | `hiby_player` 13.9 → 2.4–3.1 MB resident under pressure, 7.9–8.5 MB swapped and staying out; playback continuous | none seen; risk = audio thread faulting on a swapped page → must `mlock` the audio path | lower than today (no refault storms) | `CONFIG_SWAP`+`ZRAM` (K4: done, ABI-neutral by K4's probe) | small | **Do first** |
| M7a | **highatomic reserve fix** (MatthewBriggs `patches/0005`) | static | prevents OOM with 25–33 MB "free" all marked `(H)` (whole 56 MB zone = one 64 MB pageblock with `FORCE_MAX_ZONEORDER=15`) | none | removes a lock-up/OOM cause | code-only patch in `mm/page_alloc.c`; K4's v3 config still has `FORCE_MAX_ZONEORDER=15` and **does not carry the fix** | tiny | **Do first** |
| M3 | **SCHED_IDLE / nice for stock UI threads**, audio FIFO, shell normal | yes [V-vm] | all features still work (next/pause/vol/track change); wakeups unchanged; protects audio and shell from UI bursts under load (cannot be shown under TCG) | safe if `HiBy_Main_Thread`, `HiBy_Event_Thread` keep normal/RT priority [I] | a SCHED_IDLE thread holding a lock the audio thread needs → priority inversion; mitigate: only threads proven independent (F1 set) | none (stock kernel supports SCHED_IDLE) | small (shim) | **Do** |
| M2c | **Park the pure service/poller threads** (F1 set) while their feature is unused | yes [V-vm] | `hiby_player` wakeups 763 → 367/s, system ctxt/s 1414 → 866; playback, next, pause, volume OK | streaming/DLNA/AirPlay/HiByLink stop while parked → must be resumed on demand | ptrace stop is robust (detach resumes; restart_syscall); a parked lock holder would block others: none observed in 40–60 s tests | none with ptrace; cgroup freezer would need CGROUPS (ABI risk) | medium | **Do, gated** (only when ByOS knows the feature is idle) |
| M2d | **Direct transport calls** in the shim (play/pause/next/prev through player internals, like `Q`/`L`) instead of injected keys | partly (Q/S/L already run from shim threads with the UI frozen [V-vm F3]) | enables parking the GUI main thread, `lg_ial`, `lg_music_player` (−~230 wakeups/s more) | keys/AVRCP must also go through it | as for `Q` today | none | medium (Ghidra work for the 3–4 entry points) | **Do** (prerequisite for deep parking) |
| M2b | **'H' hold** of the presenter | yes [V-vm] | with a static hidden stock page: no effect on controls (main thread never presents) | if the hidden page redraws (Now Playing, dialogs, topbar), the GUI main thread blocks in pan for up to `HOLD_MAX_S` = 120 s → key controls stall | **is a lock-up source** | none | — | **Do not extend**; replace by M1/M2d |
| M2a | **Player believes the screen is off** | observed [V-vm C + V1a] | stock blank stops the DPU/backlight and suspends touch, but **does not stop any poller** (761 wakeups/s screen off vs 757 on) | blanking also suspends touch; wake path through stock | — | none | — | **No gain** for CPU; only useful to stop stock redraws |
| M1 | **Kernel display split** (player gets an off-screen fb) | static | removes the shim's per-frame copy only while the stock UI redraws (~0 when idle); removes `FBIOPAN` waits of the player | ByOS still reads `frames[1]` for status bar / home detection (STOCK_UI_GAPS #2, #3, #5) | low | **no source**: stock `soc_fb.ko` is HiBy's `jzfb.c`/`lcdc.c` (`x1600_clean` tree); the SDK only has `fb_stage` (another driver). Needs a new small GPL module (RAM fb with DMA-able memory for HGL) + shim redirect | large | **Later**, after the shell stops scraping stock pixels |
| M5 | Remove kernel/driver polling (`sa_sound_switch` 5 Hz, ADC, PMIC 1 s, `-o sync`) | static (`-o sync` already removed by ByOS) | ~20–40 wakeups/s kernel side | jack/headset/DAC detection must keep working → slower poll, not removal; no source for `sa_sound_switch` | low | module params only (`sass_debounce_time`) | small | **Do the param tweak, measure on device** |
| M6 | Never needing a stock screen | static (`os/STOCK_UI_GAPS.md`, 234 items) | prerequisite for M1 and for parking the GUI thread permanently | Tidal/Qobuz login, USB/DAC screens, dialogs stay stock | — | — | large | **Incremental** |
| M7b | Watchdog/lock-up recovery | yes (W5, §5.1) | the VM reset loop was a QEMU artefact; the guard feeds correctly. Found and fixed a real first-setup bug: the shell's restart fell back to `reboot` (powers the R3 II off) because the guard holds `/dev/watchdog` | — | — | — | small | **Done** (fix in `hibyshell.c` `sys_restart`) |

### 3.2 Freeze/priority experiments in detail [V-vm]

Tool: `tools/s1thr.c` (`freeze SECS TID…` = `PTRACE_SEIZE`+`PTRACE_INTERRUPT` per thread:
only those threads stop, the rest of the process runs; `idle|batch|other|fifo|nice`).
Harness: `s1freeze_test.py LABEL MODE "COMM…" SECS` → `guest/s1freeze.sh` (freezes, snapshots
CPU 15 s, then `hibyplay next`, `toggle` ×2, `vol`, `pos`; restores; checks the player and
shell are alive). Truth for playback = the player's own position (`hibyplay pos`, `Q` command).
Music: list of 3 tracks, repeat-list mode, 44.1 kHz.

F1 set (21 threads): `lg_message_thre lg_http_msg lg_cover_thread lg_playing_plan
system_lister lg_dlna airplay_meta airplay_data link_broadcast_ link_send_threa
link_receive_th transport_recei lg_explore lg_most_played_ lg_list_thread lg_broadcast
album_cover_par hibylink_cover_`.

| Run | Threads frozen / changed | Playback | next | pause/resume (key) | volume (`S`/`Q`) | `hiby_player` wakeups/s | Notes |
|---|---|---|---|---|---|---:|---|
| F0 control | none | ✓ | ✓ | ✓ | ✓ | 763 | |
| **F1** | F1 set (21) | ✓ | ✓ | ✓ | ✓ | **367** (incl. 10/s of the freezer itself) | froze in 56 ms; resumed cleanly |
| F1 + `lg_ial` | 22 | ✓ | ✗ (queued, applied after release) | ✗ | ✓ | 321 | key path needs the input thread |
| F1 + `lg_music_player` | 22 | ✓ | ✓ | ✗ | ✓ | 301 | |
| F1 + `HiBy_Event_Thread` | 22 | ✗ after next: tracks cycle at pos 0 | ✗ | — | ✓ | 329 | track start needs the event thread |
| F2 = F1 + the three above | 24 | ✗ stops at once; `HiBy_Main_Thread` busy-spins | ✗ | ✗ | ✓ | 189 | |
| **F3** = F1 + `system_main_thr` (GUI main + 3 helpers) | 25 | ✓ | ✗ | ✗ | ✓ | 295 | the GUI main thread is not needed for audio or for `S`/`Q`, only for key-driven controls |
| I1 SCHED_IDLE on every thread except `HiBy_Main_Thread` | 33 | ✓ | ✓ | ✓ | ✓ | 761 | no wakeup gain on an idle CPU, all features OK |
| H hold, launcher in front | presenter held | ✓ | ✓ | ✓ | ✓ | — | safe only while the hidden page does not redraw |

No deadlock was observed in any run (40–60 s each); every queued command executed after
release. Not covered by these runs: track end on its own while frozen beyond 60 s,
Bluetooth/AVRCP, USB DAC switching, headphone jack, streaming services, library scans
(no BT/USB/Wi-Fi models in the VM).

### 3.3 zram experiment [V-vm-k4]

Our kernel (K4 v3: SWAP+ZRAM), `zram0` 24 MB (lzo), swappiness 100, music playing,
16 MB tmpfs hog of random data held 40 s, `guest/s1zram.sh 16 40 "<F1 + system_main_thr>"`:

| | `hiby_player` RSS / swap | `hibyshell` RSS / swap | MemAvailable | playback |
|---|---|---|---:|---|
| start | 13.9 / 0 MB | 4.2 / 0 MB | 12.5 MB | playing |
| A: pressure, all threads running | **2.9 / 7.9 MB** | 3.5 / 0 | 2.9 MB | +40.8 s in 40 s (no stall) |
| A: hog removed | 3.1 / 7.9 MB (stays swapped) | 3.6 / 0 | 19.0 MB | ✓ |
| B: pressure, 24 UI threads frozen | **2.4 / 8.5 MB** | **1.5 / 2.2 MB** | 4.7 MB | +40.1 s in 40 s |
| 10 s after unfreeze | 2.7 / 8.5 MB | 1.5 / 2.2 MB | 21.1 MB | ✓ |

Real process pages compressed ~2.9:1 (9.3 MB → 3.2 MB in zram once the random hog was gone).
Conclusions: (1) the stock UI needs **~2.5–3 MB resident** while ByOS is in front and music
plays (≈ 9–11 MB of its 12–14 MB can live in zram); (2) without memory protection the kernel
swaps the **shell** too (B), which would cost UI latency on the next touch → the shell's
hot set and the audio path must be protected (§4 step 5); (3) `hibyguard` reacted to the
hog by asking the shell to restart (it measures free RAM; with zram its thresholds need to
count swap headroom).

---

## 4. Recommended design: ByOS on our 4.4 kernel with the stock UI deeply off

Principle: keep `hiby_player` as the engine and service provider, keep it **alive and
unmodified**, but (a) take its memory away with zram, (b) take its CPU/wakeups away by
scheduling and by parking threads whose features are idle, (c) stop routing ByOS's own
controls through the stock UI threads, (d) remove the remaining stock-pixel dependencies
so the GUI thread can be parked whenever no stock screen is needed.

| Step | Change | Where | Expected gain | Risk | VM test | Device-only validation |
|---|---|---|---|---|---|---|
| 1 | `CONFIG_SWAP`, `CONFIG_ZRAM` (+LZ4 if available), zram 16–24 MB at boot, `swappiness` 100, `vm.min_free_kbytes` ≈ 2048–3072, `page-cluster` 0 | kernel (K4 done) + init | 9–11 MB of `hiby_player` (and idle daemons) out of RAM; MemAvailable 7 → ~18 MB | CPU for compression on a single core; audio thread page faults | §3.3 (done) | `cat /proc/swaps /sys/block/zram0/mm_stat`, `grep -E 'pswp|refault' /proc/vmstat` over a 2 h soak; xrun count (step 5) |
| 2 | **highatomic fix** (MatthewBriggs `0005`, code-only) — or reduce `FORCE_MAX_ZONEORDER` only after K4's ABI probe (changes `MAX_ORDER` arrays in `struct zone`) | kernel patch | removes OOM-with-lots-free lock-ups | none known | K4 pressure runs (`k4-zram-pressure` saw an OOM of `sys_server` "with 24 MB free": check `(H)` in the OOM dump) | `cat /proc/pagetypeinfo` (HighAtomic must stay 0) during the soak |
| 3 | `CONFIG_PROC_PAGE_MONITOR=y` (smaps) | kernel config | real per-mapping PSS/Swap measurement of the stock UI | none expected: proc code only, no struct changes [I] — confirm with K4's abiprobe | rerun `s1measure` on K4 kernel | `cat /proc/$(pidof hiby_player)/smaps_rollup` is 4.14+: use `smaps` + `s1stat smaps` |
| 4 | Shim: **SCHED_IDLE** for the F1 set at start, `nice 10` for the GUI main thread and `lg_ial`/`lg_music_player`, keep `HiBy_Main_Thread` FIFO (already) and stop toggling FIFO per write (43 `sched_setscheduler`/s) — set once | `hibymod_disp.c` | UI bursts can no longer delay audio or the shell; −43 syscalls/s | priority inversion if an idle thread holds a lock the audio thread needs (none seen; F1 freeze shows no dependency) | I1 run (done: features OK) | `chrt -p`/`s1thr show`; underrun counter (step 5) while scrolling heavy stock pages |
| 5 | Audio safety net: `mlock` the audio thread's stack + PCM buffers + decoder hot pages from the shim (`mlock` on `pcm` mmap and a pre-touched range of the decoder text), count XRUNs (the shim already sees `SNDRV_PCM_IOCTL_XRUN`/`EPIPE`) into `hm_state` | shim | audio never faults on a zram page | locked memory reduces zram gain (keep < 1 MB) | add counter, run §3.3 again | **xrun counter = 0** over a 2 h soak with pressure (pass criterion) |
| 6 | Shim: **direct transport API** (`play`, `pause`, `next`, `prev`, `stop`) called from a shim thread like `Q`, plus routing of physical keys through ByOS (shell already grabs input) | shim + `playctl.inc.c` | removes the dependency of ByOS controls on `lg_ial`, `lg_music_player` and the GUI main thread (F3 shows audio and `S`/`Q` work without them) | wrong entry point = crash; use the same signature checks as `Q` | F3 rerun with direct calls: next/pause must work frozen | AVRCP and headset keys: still delivered by the player's own BT/ADC paths → test on device |
| 7 | Shim: **park** (ptrace-free: ask the kernel, see step 8; ptrace is fine for experiments) the F1 service threads when the corresponding feature is idle (no Tidal/Qobuz/DLNA/AirPlay/HiByLink session, no library scan), resume on demand from the shell (one FIFO command) | shim + shell | `hiby_player` wakeups ~760 → ~360/s (F1), ~300/s with step 6 + GUI parked | a parked thread needed by a feature the shell did not anticipate (BT, USB, jack: `system_lister`?) → whitelist only after device tests; auto-resume after N s | F1 (done) | per feature on device: BT connect/AVRCP, USB DAC plug, headphone jack plug, Tidal login, with the set parked |
| 8 | [I, design sketch] Kernel: a **per-thread park** without cgroups: tiny patch adding a `/proc/PID/task/TID/park` write (sets the thread to a freezer-like stop using the existing `CONFIG_FREEZER` machinery: `freeze_task()`), or simply keep ptrace from a root helper (`s1thr` model). Avoid `CONFIG_CGROUPS`/`CGROUP_FREEZER` unless K4's ABI probe proves `task_struct` users in the vendor modules are unaffected | kernel patch (optional) | same as step 7 without a tracer process | freezer stops are interruptible only by thaw; a frozen thread holding a mutex blocks others (same as ptrace) | port of F1 tests | same as step 7 |
| 9 | Shell: own status bar and own "home" state (STOCK_UI_GAPS top items 2–5), stop scraping `frames[1]` | shell | the stock UI can stay parked and never redraw; shim stops per-frame `memcpy`+`cacheflush` | regressions in launcher re-entry | launcher flows with GUI thread parked | daily use |
| 10 | Then (optional) **off-screen fb for the player**: a small GPL module registering `/dev/fb1` with DMA-coherent memory (HGL writes it by DMA), `pan_display`/vsync paced by an hrtimer, the shim redirecting the player's `/dev/fb0` open to it; ByOS alone owns `fb0` | new module + shim | removes the double presenter for good and the 120 s hold path | stock screens still needed (Tidal/Qobuz login, USB/DAC) must be composited from fb1 by ByOS (same as today's frames[1]) | in the VM (fb module built against K4's tree) | panel timing, tearing, power on device |
| 11 | Module parameter: `sa_sound_switch` `sass_debounce_time` 200 → 500 ms, and stop `keyboard_adc` polling when the screen is off if a parameter exists [I] | `module_driver/*.sh` overlay | −3 to −5 kernel wakeups/s | slower jack detection | — | plug/unplug latency with a stopwatch; power draw |
| 12 | `hibyguard`: count zram headroom (SwapFree) in its pressure levels; log decisions to the SD before any watchdog reset (its SD log needs the card mounted: a restart requested at ~21 s uptime is only in `/tmp`) | guard | no false restarts under zram | — | §5.1 harness (`s1/autorun.sh` copies `/tmp/hibymod/*.log` to the SD every second) | `ByOS/logs` after a forced pressure test |

### 4.1 Kernel configuration notes for K4 (vendor-module ABI)

| Option | Needed for | Struct layout impact (4.4; `#ifdef`s read in K4's tree `include/linux/sched.h`, `mm_types.h` [V-static]; exact offsets: K4 abiprobe) | Recommendation |
|---|---|---|---|
| `SWAP`, `ZRAM`, `ZSMALLOC` | step 1 | K4's DWARF diff: 0 differences | **enable** (done) |
| `PROC_PAGE_MONITOR` | step 3 | none expected [I] | **enable**, confirm with abiprobe |
| highatomic patch | step 2 | none (code) | **add** |
| `FORCE_MAX_ZONEORDER` < 15 | alternative to step 2 | `struct zone`/`free_area[MAX_ORDER]` change | avoid unless abiprobe clean |
| `CGROUPS` | any cgroup controller | `task_struct` gains `cgroups`, `cg_list` → **vendor modules that touch `current->...` beyond that point break** | **avoid** (flag to K4) |
| `CGROUP_FREEZER` | freezer cgroup | needs CGROUPS | avoid; use step 8 |
| `CGROUP_SCHED`/`FAIR_GROUP_SCHED`/`CFS_BANDWIDTH` | CPU shares/quota | `task_struct`/`sched_entity` gain group pointers | avoid; SCHED_IDLE/nice give most of the benefit on 1 core |
| `MEMCG`/`MEMCG_SWAP` | per-group swappiness/limits | `struct page` gains `mem_cgroup` (sizeof page changes: every module using page arithmetic breaks), `mm_struct->owner` | **avoid**; use `mlock` + global swappiness |
| `COMPACTION` | high-order allocs | K4 measured 19 struct differences | avoid (as K4 found) |
| `FREEZER` | step 8 | already `=y` (suspend) | keep |

### 4.2 On-device measurement procedure (read-only where possible)

Run over ADB (`adb -d shell`), music playing from SD, ByOS launcher in front, screen on:

```sh
# 1. thread table (CPU ticks, voluntary/involuntary switches) twice, 60 s apart
P=$(pidof hiby_player)
for t in /proc/$P/task/*; do echo "${t##*/} $(cat $t/comm) $(cut -d' ' -f14,15 $t/stat) $(grep ctxt $t/status | tr -s ' \t' ' ' | tr '\n' ' ')"; done > /tmp/t0; sleep 60
for t in /proc/$P/task/*; do echo "${t##*/} $(cat $t/comm) $(cut -d' ' -f14,15 $t/stat) $(grep ctxt $t/status | tr -s ' \t' ' ' | tr '\n' ' ')"; done > /tmp/t1
# (or push os/stockui/guest/s1snap.sh + s1stat and use s1measure.py logic)
# 2. syscall mix, 10 s (strace is in the stock rootfs)
sh s1strace.sh hiby_player 10
# 3. memory: no smaps on stock; statm + meminfo + vmstat
cat /proc/$P/statm /proc/meminfo; grep -E 'refault|pgmajfault|pswp' /proc/vmstat
# 4. interrupts twice, 60 s apart
cat /proc/interrupts
# 5. pagetypeinfo (HighAtomic) - on our kernel
cat /proc/pagetypeinfo
```

Compare to §2 (expected on device: same thread set and the same wakeup rates within
±10 %; CPU % will differ). Then repeat with step 4/7 applied.

### 4.3 Stability soak plan (pass criteria)

| Phase | Duration | Load | Pass |
|---|---|---|---|
| S1 baseline | 2 h | playlist of FLAC 44.1/96 k + MP3 + one DSD file, launcher idle, screen off most of the time | 0 xruns (shim counter), 0 OOM kills (`dmesg`), `HighAtomic` 0, MemAvailable never < 4 MB, no guard restart |
| S2 app switching | 1 h | scripted every 20 s: open/close 5 ByOS apps, Now Playing sheet, control centre, Files/Books (stock pages), while playing | 0 xruns, input latency p95 < 150 ms (shell log), no shell restart by the guard |
| S3 realistic memory profile | 1 h | S2 + Bluetooth headphones connected + Wi-Fi radio stream 30 min + library rescan | 0 xruns on BT (bluealsa), no BlueZ timeouts > 3 s, swap used < 80 % of zram |
| S4 parked threads | 2 h | S2 with step 4+6+7 active; every 10 min: BT connect/disconnect, USB DAC plug, headphone jack plug, Tidal open/close | every feature resumes within 2 s; 0 deadlocks (watchdog thread in the shim sees every parked thread resumable) |
| S5 screen-off overnight | 8 h | playing, screen off | battery slope ≤ baseline, 0 xruns, wakeups/s from `/proc/stat ctxt` ≤ 50 % of baseline |

Audio safety is proven by the xrun counter (step 5) plus a continuous position check
(`Q pos` every 1 s against wall time, tolerance 50 ms) logged during every phase.

---

## 5. Not verified / open items

| Item | Why | How to close |
|---|---|---|
| W5 | **closed**, see §5.1 | — |
| First-setup restart on the device: does `reboot` really power the R3 II off, and does the guard path restart it? | the VM's `reboot` restarts (or halts); the power-off behaviour is stated in the code comments of `hibyshell.c` and `hibyguard.c` (owner observation), not measured by me | on device after a fresh install: the boot after installation must restart by itself (~25 s after the launcher appears) and `/tmp/hibymod/shell.log` must show `reinicio pedido al guardian` |
| Absolute CPU cost of the pollers on the real SoC | TCG | §4.2 on device |
| Effect of SCHED_IDLE on audio/shell latency under load | TCG timing; no real contention in the VM | device soak S2 with and without step 4 |
| BT/AVRCP, USB DAC, headphone jack, streaming services with threads parked | not modelled in the VM | device soak S4 |
| Whether `system_lister` (100 Hz, 489 `sysinfo`/s) drives jack/USB/battery reactions | parked 60 s in the VM without visible breakage, but those events do not exist there | Ghidra: callers of its loop body; device plug tests while parked |
| Track end-of-file advance with threads frozen > 60 s | tests were 40–60 s with a 300 s track | longer F1/F3 runs with 38 s tracks |
| zram CPU cost on the device and audio faults | TCG; no xrun counter yet | step 5 + soak S1 |
| `PROC_PAGE_MONITOR` and highatomic patch ABI neutrality | not built by me | K4 abiprobe |
| Rates of `I2C0` 39/s and `adc` 20/s attribution | split not traced | `ftrace` not in the kernel: count `/proc/interrupts` with drivers unloaded one by one on our kernel |
| 48 kHz tracks in the VM play ~8 % slow | fixed sink rate | make `sink-bps` follow the AIC clock registers (AIC not modelled) |

### 5.1 W5 root cause: the watchdog reset loop after a fresh install

**Cause.** QEMU emulator artefact. The stock X1600 kernel's watchdog ping writes
TCSR |= bit 10. That bit clears the counter. The QEMU TCU model only honoured it for
XBurst2 parts, so on `-M x1600` every feed from `hibyguard` was ignored. The armed
watchdog then reset the guest exactly 30 s after it was armed, on every boot, until
ByOS's 3-failed-boots rule switched to safe mode (which does not start the guard).
On hardware the feed works. **Classification: (b), emulator artefact.**

**Evidence:**

| What | Result |
|---|---|
| Reproduction: pristine NAND/SD, fresh install, no `guard_nowd`, unpatched model (`WDT_CLRZ=off`) | the install boot halts at its own `reboot` (VM). After a power cycle: the first-setup boot restarts at 24 s; then boots 3, 4 and 5 reset with **no shutdown message** at ~43 s uptime; safe mode follows [V-vm, `serial.w5.repro.log`] |
| Guard state captured each second to the SD (`os/stockui/guest/w5_autorun.sh` as SD `s1/autorun.sh` → `s1/w5/up.N.log`, `guard.N.log`) | `13 s watchdog: armed, timeout 30 s`; the guard is alive and sleeping (`S hrtimer_nanosleep`) up to the last line, 42.8 s; reset at 13 + 30 s. The guard never took a restart decision (no `RESTART` line) [V-vm] |
| Code path | `hibyguard.c:325` `wd_open()` (30 s, `:264`); `:334` `wd_feed()` every second (`WDIOC_KEEPALIVE`). It runs before the 90 s boot grace `continue` at `:356`, so it feeds during boot too |
| Stock driver ping | `ingenic_wdt_ping` (stock vmlinux `0x804165d0`): `lw TCSR(0xc)`, `ori 0x400`, `sw TCSR`. That is `INGENIC_WDT_CLOCK_CLRZ` = BIT(10) in the SDK `module_drivers/drivers/watchdog/ingenic_wdt.{c,h}` [V-static] |
| QEMU model | `hw/timer/ingenic-tcu.c`: `if (s->xburst2 && (val & (1u << 10))) wcnt = 0`. X1600 is not `xburst2`, so the bit is ignored [V-static] |
| Isolation test in the guest (guard off) | busybox `watchdog -T 30 -t 1` (driver ping every 1 s): **reset after 32 s**. Same timeout, but writing `TCNT=0` with `devmem` every 1 s: **0 resets in 75 s** [V-vm] |
| After the model fix (`0102`, `wdt-clrz=on`) | fresh install, guard armed with watchdog on: **no reset for 4+ min**, guard status `watchdog on` [V-vm] |

**A real bug found on the way: (a), fixed.** In the boot after installation the shell
restarts once to activate the home mirror (`first_setup_tick`, `hibyshell.c:1798`,
which calls `sys_restart` at `:1808`; `sys_restart` is at `hibyshell.c:1780`). `sys_restart` restarts by opening
`/dev/watchdog` and not feeding it. But `hibyguard` has already held `/dev/watchdog`
since ~13 s, and the device admits a single opener. So `open` fails with `EBUSY`: shown
in the guest, the guard holds fd 4 → `/dev/watchdog`, and `exec 3>/dev/watchdog` gives
"Device or resource busy". The shell then falls back to `system("reboot")`. In the VM
that restarts (serial: "The system is going down NOW!" at 23.6 s). On the R3 II
`reboot` **powers the player off**, per the comments in `hibyshell.c` and `hibyguard.c`
(owner observation, not measured by me). So on the device, every fresh install would
end its first setup switched off instead of restarted.

- **Condition:** first boot after a ByOS install, with the guard enabled (the default),
  and no music playing.
- **Fix** (`src/hibyshell.c`, `sys_restart`): on `EBUSY`, create
  `/tmp/hibymod/guard_reboot`. That is the guard's own restart request
  (`hibyguard.c:335`, the same as `hibyguard reboot`). The guard syncs and restarts
  through its watchdog descriptor with a 5 s timeout. Requested restarts are not
  counted by its boot-loop breaker. Without a guard holding the device, the old path
  is unchanged.
- **After the fix** [V-vm, fresh install, patched shell, fixed model]:
  - shell log at 20.4 s: `primera puesta en marcha … reiniciando para activarlo` and
    `reinicio: watchdog en uso por hibyguard, reinicio pedido al guardian`;
  - guard log at 21 s: `RESTART through the watchdog: requested (hibyguard reboot)`;
  - the machine resets without a shutdown sequence, and the next boot runs normally
    with the watchdog on and no further restarts.

**Side observation.** With music stopped and the ByOS launcher in front, the stock
player's own idle auto power-off still fires (~5.5 min uptime: "Requesting system
poweroff" / "reboot: Power down"). This is a stock UI timer that keeps acting behind
ByOS (§3, M2a). It is intended stock behaviour and is set through the stock settings.

## 5.2 1.2.4 beta: the safe subset, implemented (shim + shell, no kernel)

Scope chosen by the owner: lower priority for the stock UI's polling threads (always on), an audio
underrun counter (always on), and thread parking as an experimental switch that is off by default.

### What changed

| File | Change |
|---|---|
| `src/hm_shared.h` | v9 fields added **at the end** of `struct hm_state`: `svc_niced`, `pcm_xruns`, `pcm_xrun_ms`, `park_ver`, `park_lease_ms`, `park_n`, `park_off`, `park_events`, `park_trips`, `pcm_xruns_tc`. `HM_MAGIC` is unchanged and no existing field moved. An old shell never reads them. An old library leaves them 0, so `park_ver` = 0: the new shell never asks to park, dims the switch and shows "—" for the counter |
| `src/hibymod_disp.c` | (1) `svc_thread`: rescans `/proc/self/task` every 3 s for 90 s, then every 60 s. It applies nice +10 to the 20 polling/service threads of the S1 F1 set (by name, `setpriority` per TID) and logs one line. (2) Underrun counter in the PCM write paths: `ioctl WRITEI/WRITEN` returning `EPIPE`, and libasound writes returning `-EPIPE`. (3) Experimental parking: `usleep()`/`sleep()` interposition, lease, vetoes and liveness (below) |
| `src/hibyshell.c` | `park_tick` (idle loop, every 2 s): keeps `park_lease_ms` 6 s ahead while the setting is on and the shell owns the screen, then FUTEX_WAKEs it. It also logs the underrun counters when they change. `player_poke`: fixed (see Auto-Lock below) |
| `src/launcher.inc.c` | `park` key in `launcher.conf` (default 0) |
| `src/settings_app.inc.c`, `src/lang/settings_tr.inc.c` | Settings > Developer > EXPERIMENTAL: the toggle, its footer and an "Audio Dropouts" info row. All 4 strings in the 13 languages |

The per-write real-time toggle of the audio thread was **not** changed. Its comment
(`hibymod_disp.c`, `rt_boost`) says it is a safety measure. The same thread also opens and decodes,
and kept at FIFO all the time it froze the UI for ~1 s at every track start. Measured cost:
43 `sched_setscheduler` calls per second.

### Parking mechanism and failure modes

- **What is held:** `lg_http_msg`, `lg_cover_thread` and `lg_playing_plan`.
  - `lg_message_thread` was in the first build but was removed: with it held, "next" restarted the
    current track instead of advancing [V-vm].
  - `system_lister` is never held.
- **Where:** each thread is held inside the player's own `usleep()`/`sleep()` call (interposed by
  the shim; the player imports both). That is the point where it would sleep anyway.
  - Each held thread waits on a private futex with a 1 s timeout and re-checks.
  - No signals and no ptrace: nothing is left stopped if anything dies, and no syscall gets an
    unexpected `EINTR`.
- **When:** only while all of these hold:
  - the shell's lease is valid (it renews it every 2 s from its idle loop, so inside apps, when busy,
    stuck or dead it runs out within 6 s);
  - the shell owns the screen (`capture` and not `held`);
  - the shell sent no command and no input to the player in the last 10 s (any FIFO command other
    than P/O, or any forwarded touch, releases at once);
  - Wi-Fi is down (`wlan0` not up);
  - USB is not connected;
  - nothing was written through libasound (Bluetooth or USB DAC output) in the last 10 s;
  - any sound playing comes from a local file under `/mnt/`.
- **Liveness:** every second while parked, the voluntary context switches of the GUI main thread,
  `HiBy_Event_Thread`, `lg_music_player` and `lg_ial` are read (and `HiBy_Main_Thread` while PCM
  flows). If one does not move for 5 s, everything is released and `park_off` = 1 until the player
  restarts.
  - First build: `HiBy_Main_Thread` waits on a condition until the first song and tripped this at
    boot. It is now watched only while sound flows.
- **Remaining failure modes [I]:**
  1. A held thread holding a lock that a non-watched thread needs. The watched set covers the
     input, event, music, GUI and audio paths; other threads would wait until the next release.
  2. A stock feature served by a held thread that none of the vetoes detects, so it waits up to the
     next release or 10 s of shell activity. Possible examples: an HTTP flow without Wi-Fi up, or a
     cover request.
  3. The 1 s re-check means a held thread costs 1 wakeup/s instead of 0.

### Tests (VM, stock kernel, shim + shell built from the worktree)

Truth for playback is the player's own position (`hibyplay pos`).
Harnesses: `s1func_test.py`, `s1park_fail.py`, `s1measure.py`, `s1autolock_test.py`, `s1idle_probe.py`.

| Test | Part A (nice + counter) | Part B (parking on) |
|---|---|---|
| playback, next, previous, pause, resume, volume | PASS | PASS (after removing `lg_message_thread`; with it held, next restarted the track: FAIL) |
| track end → next track on its own | PASS (62 s) | PASS |
| screen off (audio continues) / on | PASS / PASS | PASS / PASS |
| open Tidal from the launcher (the shell drives HiBy's pages) | "nav 4" FAIL on fresh boots | FAIL on a fresh boot with parking **off** and with it on: not caused by parking (VM: no Wi-Fi; it worked once at 255 s uptime with parking off) |
| HiBy dialog shown as a ByOS sheet, closed, playback continues | PASS | PASS |
| nice values applied | 20 threads `nice=10` (before: all 0); GUI main, `HiBy_*`, `lg_ial`, `lg_music_player`, shim threads still 0 | same |
| underrun counter | 0 with steady playback. Track starts and skips add to `pcm_xruns_tc` (the player lets the ring run dry). Forced (audio writer stopped 2 s with `s1thr freeze`): `pcm_xruns` 0 → 1. The shell log shows `audio: 1 cortes (underrun) a mitad de pista, 1 al empezar pista o saltar`, and the Developer page row reads the same field (it showed 0 before) | same |
| `hiby_player` wakeups/s, playing, launcher (s1measure 20 s) | 712 (nice does not change counts) | **552** with 3 threads held (467 with 4, rejected). System ctxt/s 1507 → 1250 |
| stuck shell (SIGSTOP) | — | released by lease expiry after **5.9 s** ("resume (lease)") |
| shell killed | — | released after 4.1 s (the restarted shell's 'R', before the lease ran out) |
| release to a stock page ('R') | — | released after **0.13 s** |
| switch turned off in Settings | — | lease 0 at once, `park 0` saved, no re-park on the launcher |
| liveness (`lg_music_player` frozen 8 s while parked) | — | everything released after 4.1 s, `park_off` = 1, music continued |

Host tests (final code): `i18n_test` 0 failures (776 keys × 13; no width warnings on the new keys),
`cc_render`, `widgets_render`, `sound_render`, `backup_render`, `ota_render`, `kb_render` OK.
`dialogs_render` fails to compile on `ra_end_kind` (dlgpop.inc.c uses a radio.inc.c variable the test
does not include). This is pre-existing; none of the files involved changed.

Not testable in the VM: Bluetooth (A2DP, AVRCP), USB DAC, headphone jack, Wi-Fi streaming
(Tidal/Qobuz, DLNA, AirPlay, HiByLink), the real SoC's timing and power.

### Auto-Lock and the activity poke (commit 30746ca)

[V-vm + V-static]

- **Before:** with 30746ca (poke on every finger lift, including inside apps), tapping every 9 s in
  Settings still turned the panel off at ~30 s.
- **Why:** the poke was an empty `EV_SYN/SYN_REPORT`. The Linux 4.4 input core drops a SYN_REPORT
  that has no event before it (`drivers/input/input.c`, `input_handle_event`: values are passed
  only if `num_vals >= 2`). A reader of the player's uinput device (`/dev/input/event5`) received
  **0** events, so it never reached the player.
  - The 11-11 version (beb0cdc) had the same defect.
  - The App Store and the other apps do read touches through `read_pkt` (e.g. `store.inc.c:156`),
    so the call site was right.
- **What the Auto-Lock counts:** events written straight into event5 during a 20 s idle period:
  - lone SYN: 0 events delivered, not counted;
  - `ABS_MT_TOUCH_MAJOR` change + SYN: delivered, but the panel switched **off** at once
    (unsafe);
  - **`ABS_X` change + SYN: delivered and counted** (the panel stayed on until 32 s after it).
- **Why `ABS_X` is safe:** the real touch controller has no `ABS_X`/`ABS_Y` (its abs bitmask is
  only the `ABS_MT_*` axes). The shim declares them on the uinput clone only because it copies the
  axes. So the player's touch logic never depended on them.
- **Fix** (`player_poke`): send `ABS_X` alternating 0/1 + SYN_REPORT, at most every 2 s.
- **After** (shell with the fix, tapping every 9 s in Settings): panel **on for 90 s**. Without taps
  it went off ~30 s after the last tap, so Auto-Lock still works.
- The control run with the pre-30746ca shell was not repeated: 30746ca already failed the same way.
- **"Black after wake" in the App Store:** not reproduced in Settings (the screendump after waking
  showed the page). Not root-caused [I: the DPU model shows black until the next present after a
  restart; an app loop that does not present on wake stays black until touched].

## 6. Files

| Path | What |
|---|---|
| `os/stockui/README.md` | how to build and run the testbed |
| `os/stockui/mkvm.py`, `run_vm.sh`, `setkernel.py` | `.upt` + mtd0 → `nand.bin` + `sd.img`; run QEMU; swap kernels in place |
| `os/stockui/vmsh.py`, `hmp.py` | guest shell (run/push/pull), HMP (screendump, tap, swipe, keys, raw) |
| `os/stockui/s1measure.py`, `guest/s1snap.sh`, `tools/s1stat.c` | per-thread CPU/wakeups/memory deltas |
| `os/stockui/guest/s1strace.sh` | per-thread syscall and ioctl counts |
| `os/stockui/s1freeze_test.py`, `guest/s1freeze.sh`, `tools/s1thr.c` | freeze / SCHED_IDLE experiments with functional checks |
| `os/stockui/guest/s1zram.sh` | zram pressure test |
| `os/stockui/qemu/0101-s1-pdma-i2s-sink.patch`, `qemu/apply_pdma_sink.py` | private QEMU change for PCM progress (for review; not in 0003) |
| `os/stockui/qemu/0102-s1-tcu-wdt-clrz.patch`, `qemu/apply_tcu_wdt_clrz.py` | private QEMU fix: X1600 watchdog ping (TCSR bit 10) clears the counter (W5; for the bench maintainer's review) |
| `os/stockui/guest/s1_autorun.sh`, `guest/w5_autorun.sh` | SD autorun: install test builds from `s1/install/`, copy guard/shell logs to the SD every second |
| `os/stockui/s1func_test.py`, `s1park_fail.py`, `s1autolock_test.py`, `s1idle_probe.py`, `s1tidal_test.py` | 1.2.4 tests: playback/screen/stock page, parking failure cases, Auto-Lock, which events reset Auto-Lock, stock navigation |
| `os/stockui/tools/s1hm.c`, `tools/s1evinj.c` | print the v9 shared-state fields; write input events into an evdev node |
