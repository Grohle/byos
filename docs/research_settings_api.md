# Controlling the stock player's settings without its UI (hiby_player)

Date: 2026-11-10. **[V]** = verified statically in the binary (disassembly, jump tables, strings); **[I]** = inferred, not yet observed on the device. **Nothing here has been run on the device**: §7 is the test plan.

Binary: `rootfs/usr/bin/hiby_player`, md5 `d1dea413a91ca3c6759c9029744bc52c` (MIPS32r2 `EXEC`, base `0x400000`, fixed addresses). Continues `research_play_list.md` (command `'L'`), whose guard design is reused here.

## 0. Summary

| Question | Answer |
|---|---|
| Is there one entry point that *applies* a setting (not just stores it)? | **Yes [V].** `setting_set(id, v)` at `0x42baa0` is a 0x8f-way jump table (`0x7f0bfc`). Each case stores the field in the settings struct, **calls the apply function** (sys_server message, ALSA mixer control, output-device driver, audio-engine parameter, timer...), then rewrites the whole settings file `/data/user.ini` (`0x42a2a0`, 0xad0 bytes). |
| What does the stock Control Centre add on top? | Almost nothing. Its tap handlers (`0x54cfe0`..`0x54dd40`) do `v = setting_get(id)`, toggle, `setting_set(id, v')`, then only redraw their own icons. Exceptions: **DLNA/AirPlay** also post a UI-queue message that starts/stops the service; **gain** first checks "greyed out"; **MSEB** checks playback speed and MQA; **line out = 1** asks for confirmation first. |
| How to read a value? | `setting_get(id)` at `0x42a500`: a pure load from the settings struct (jump table `0x7f09c0`), no lock, no side effect [V]. |
| Volume (absolute)? | **Yes [V]**, the exact HiBy Link `setVolume` handler (`0x4578a0`): `volume_apply(v)` (`0x47d0c0`) then `setting_set(0x11, v)`. Read: `setting_get(0x11)`, max `setting_get(0x10)`. |
| Thread | No path we use touches a widget. Volume and play mode are already called by the player **from HiBy Link / DLNA threads** [V]; the rest go to sockets, ALSA mixer, `ioctl`, `system()` or a mutex-protected timer [V], so calling them from our own thread is classified "safe [I]". UI refreshes are deliberately **not** called (they touch widgets). |
| Implemented | Library v7, FIFO command **`'S'`** (inert until used), `src/hibyset.inc.c` (shell API), `src/hibysetctl.c` (CLI). Built in `out/agent_set/`. Different firmware → `rc=-ENOEXEC`, nothing called. |

## 1. Core functions

| Address | Name (ours) | Role | Signature checked |
|---|---|---|---|
| `0x42a500` | `setting_get(id)` | `if (!*(void**)0x969590) return 0;` switch on id (<0x8f) → `lw v0, off(struct)` | yes |
| `0x42baa0` | `setting_set(id, v)` | switch → store + apply → `0x42a2a0` (save `/data/user.ini`) | yes |
| `0x47d0c0` | `volume_apply(v)` | BT abs-volume (`bt-control --op=notify_absvol`) if a BT sink is up; `0x735aa0(v)` output-device volume (`0x733640`) | yes |
| `0x48a900` | `ui_post(msg)` | if the UI queue `*(0x96e020)` exists, push `{0,msg,0,0,0}` with `0x462b20` (same queue primitive HiBy Link uses through `0x436d40`) | yes |
| `0x4f62e0` | `item_locked(id)` | "greyed out" test used by the UI for gain/balance/filter/line out, from the output type `0x47cf60()` and line-out state | yes |
| `0x439ea0` | `mqa_playing()` | takes the player lock (`P+0x48`) and reads `get_param(0x1c)` | yes |

- Settings struct: `*(void**)0x969590`, 0xad0 bytes, persisted verbatim in `/data/user.ini` (`/usr/data/user.ini` on the device). **The struct offset of a field = its offset in `user.ini`**, so a copy of that file gives every value for a later restore [V].
- `setting_set` is **not locked**. It already runs from non-UI threads for ids 0x1a (HiBy Link `setPlayMode`, `0x4578e0`) and 0x11 (HiBy Link `setVolume` `0x4578a0`, DLNA `set_volume@%d` `0x453c60`) [V].
- We do **not** take the player lock around it: `setting_set(0x1a)` itself calls `set_param(0xa)`, which takes that lock (deadlock risk if it is not recursive) [V].

## 2. Per option

`off` = offset in the settings struct / `user.ini`. Sequence = what the library does (identical to the stock handler unless noted). "Thread": **S** = safe from a non-UI thread (with precedent [V] or by inspection [I]); **U** = would need the UI thread; **X** = not feasible.

| Key | id | off | Values | Sequence (set) | Apply function (inside `setting_set`) | Evidence | Thread |
|---|---|---|---|---|---|---|---|
| `bt` | 0x23 | 0x394 | 0/1 | `setting_set(0x23,v)` (CC `0x54d0a0`) | on `0x47e120` → BT-on datagram to sys_server (`0x727660`, string not checked); off `0x47e180` → `BT:OFF` (`0x7276a0`). Re-entry guard `0x96958c`: a call while busy is ignored → we return `-EAGAIN` | [V] | S [I] |
| `wifi` | 0x33 | 0x3c8 | 0/1 | `setting_set(0x33,v)` (CC `0x54d1e0`) | on `0x47f1c0` → Wi-Fi-on datagram for `wlan0` (`0x727420`; skipped if `0x48e560()` says so); off `0x47f240` → `WIFI:OFF:wlan0` (`0x727460`) | [V] | S [I] |
| `dlna` | 0x35 | 0x3d0 | 0/1 | `setting_set(0x35,v)` + `ui_post(v ? 0x12e : 0x12f)` (CC `0x54d2e0`, net settings `0x5556e4` do the same) | the message handler on the UI loop runs `system_if_dlna_turn_on/off` (`0x480d40`/`0x480ea0`: `DLNA:TURN_ON:<bt_name>` / `killall dmrd`, `DLNA:TURN_OFF`). Off while a DLNA stream plays: `setting_set` itself stops it (`0x4392a0`, list path `dlna…`) | [V] sequence, [I] handler identity (`0x465508/0x465528`) | S (work done on UI thread via the queue) |
| `airplay` | 0x34 | 0x3cc | 0/1 | `setting_set(0x34,v)` + `ui_post(v ? 0x130 : 0x131)` (CC `0x54d3c0`, net settings `0x555608`) | `setting_set` only stores; the posted message starts/stops shairport | [V] sequence, [I] handler | S |
| `hibylink` | 0x2f | 0x3b4 | 0/1 | `setting_set(0x2f,v)` (CC `0x54dc20`) | `0x45aa20` (`/dev/sa-config` ioctl / HL server), on: `hcitool … 0x000A 01` BLE adverts + `0x48e380`; off: adverts off + `0x45a860` which **waits up to 3.1 s** for the HL server to stop | [V] | S [I] (blocks ≤3.1 s) |
| `gain` | 0x15 | 0x24c | 0 low ("MDB") / 1 high ("HDB") | refuse if `item_locked(0x15)`; `setting_set(0x15,v)` (CC `0x54d4a0`) | `0x47d060` → `0x735be0("HDB"/"MDB")` → output device re-applies the current volume with the new gain (`0x733640`) | [V] | S [I] (same `0x733640` path as HL volume) |
| `mseb` | 0x3f | 0x420 | 0/1 | refuse if `setting_get(0x65) != 100` (speed) or `mqa_playing()`; `setting_set(0x3f,v)` (CC `0x54d600`) | `0x481180` → `0x485000`: audio-engine plugin params `enable`=v, `max_samplerate`=96000 | [V] on/off only; the MSEB tuning values (ids ~0x40, 0x6x) not covered | S [I] |
| `lineout` | 0x2d | 0x280 | 0/1 | refuse if `item_locked(0x2d)`; **1 needs `force=1`** (stock UI shows `line_out_warning` dialog `output_select`, then `setting_set(0x2d,1)` at `0x4fa624`); 0: `setting_set(0x2d,0)` | `0x47dae0` → `Output Port Switch` mixer / `0x7363a0`; then volume: 1 → `volume_apply(100)` (**fixed maximum**), 0 → `volume_apply(setting_get(0x11))` | [V] | S [I] |
| `usbmode` | 0x08 | 0x274 | 0 audio (USB DAC, `uac_device_config.sh`) / 1 storage (`usb_storage_init.sh`) | **any change needs `force=1`**; `setting_set(8,v)` (CC `0x54dcc0`, toggles 0↔1) | `0x47dba0`: `system()` scripts that rebuild the USB gadget (configfs) | [V] | S [I] (blocking, **drops USB/adb**) |
| `balance` | 0x14 | 0x254 | −10…10 (L/R, 0 = centre) | refuse if `item_locked(0x14)`; `setting_set(0x14,v)` | `0x47d040` → `0x735b20` (signed byte at output-device +0x35, `0x733640`) | [V] (range from the play-settings slider `0x4f32c0`: min −10, max 10) | S [I] |
| `gapless` | 0x1b | 0x234 | 0/1 | `setting_set(0x1b,v)` (CC `0x54da00`) | `0x43dee0` → engine param 0x20c; if gapless=1 and fade=1, fade is switched off (`0x43df00(0,0)`) | [V] | S [I] |
| `fade` | 0x32 | 0x3c4 | 0/1 | `setting_set(0x32,v)` (CC `0x54d940`) | `0x43df00(3000,3000)` / `(0,0)` → engine params 0x211–0x213; fade=1 switches gapless off | [V] | S [I] |
| `filter` | 0x21 | 0x3c0 | 0 "Apodizing fast roll-off" / 1 "Linear phase fast roll-off" | refuse if `item_locked(0x21)`; `setting_set(0x21,v)` (list view `0x4cedc8`) | `0x480a80` → ALSA mixer `Digital Filter`. **Values ≥ 2 are coerced to 0 by `setting_set`** (`slti a1,2`), so "minimum phase" cannot be selected on this build | [V] | S [I] |
| `sleep` | 0x09 | 0x270 | 0/1 | `setting_set(9,v)` (CC `0x54dac0`) | `0x48ddc0(0xa, v)` → `system_lister` param, under its own mutex (`0x47b520`/`0x47b540`) | [V] | S [V by lock] |
| `sleepmin` | 0x0a | 0x0c | 5…120 min (UI step 5) | `setting_set(0xa,m)` | `0x48ddc0(7, m*60)` (seconds) | [V] (range from the list item `0x4f2e40`) | S |
| `playmode` | 0x1a | 0x250 | 0 order, 1 loop track, 2 shuffle, 3 loop list | `setting_set(0x1a,m)` | stores + `set_param(0xa,m)` (player lock) | [V] (also HiBy Link) | S [V] |
| `volume` | 0x11 | 0x23c | 0…`volmax` | refuse if line out = 1; `volume_apply(v&0xff)`; `setting_set(0x11,v)` | `setting_set(0x11)` rejects `v > max`, stores, notifies HiBy Link (`0x459e80`), per-output memories | [V] (HiBy Link `0x4578a0`, DLNA `0x453cc0`) | S [V] |
| `volmax` | 0x10 | 0x238 | read only | — | — | [V] | — |
| `speed` | 0x65 | 0x710 | read only (%, 50…200) | — | — | [V] | — |

Not in the list but seen: NOS 0x6a, SPDIF 0x3e, brightness 0xd, idle shutdown 4/0xc, BT sink type 0x24/0x25. Same pattern; not exposed (not requested, not reviewed in depth).

### Things the library deliberately does NOT do

- **UI refreshes** of the stock views (`0x549500`, `0x54c940`, `0x4bd020`, `0x4c0020`, `0x552560`, `0x46cc80`): they walk widgets and are UI-thread only (**U**). Skipping them is harmless while HiBy's UI is hidden; the stock views read the settings again when they are built. If the stock CC happens to be open, its icons stay stale until it is reopened [I].
- **High-volume (EU) warning**: the physical volume key path calls `0x535de0` (dialog `volume_long_time_high`) before changing the volume. HiBy Link does not, and neither do we. The shell must enforce its own limit if wanted.
- **DLNA/AirPlay without Wi-Fi**: the CC posts the message regardless; the network-settings page refuses when Wi-Fi is not connected (`0x47f7e0`, "warn3"). We mirror the CC. Recommendation for the shell: only offer DLNA/AirPlay when `wifi=1`.

### Not feasible / not covered

| Item | Why |
|---|---|
| Sleep timer *remaining time* | The CC computes it from another source (`0x54b9bc`, `%02d:%02d:%02d`); not traced. Workaround: the shell can count down from `sleepmin`. |
| Digital filter "minimum phase" (2) | `setting_set(0x21)` coerces ≥2 to 0 on this build [V]. |
| MSEB tuning sliders | Only on/off was mapped. |
| BT pairing / Wi-Fi network choice | Separate flows (scan lists, passwords); not settings. |

## 3. Implementation (library v7, command `'S'`)

```
shell: hs_set("gain", 1)
   writes /tmp/hibymod_setreq (rename) "HMSET1 id= op=set key=gain val=1 [force=1]" and sends 'S' to /tmp/hibymod_disp
library control thread: 'S' -> st_kick(): own detached thread (512 KB stack), no display mutex
   st_check(): 6 signatures of 16 bytes + every jump-table entry used (get 0x7f09c0 / set 0x7f0bfc)
               + /proc/self/maps for every fixed address + settings struct present (else -EAGAIN)
   st_set(): range -> volume rules -> unchanged? (rc 0, nothing called) -> item_locked -> force
             -> MSEB preconditions -> sequence of §2 -> read back; value differs -> -EAGAIN
   -> /tmp/hibymod_setres "id=N rc=R key=K val=<value now> ms=T msg" (+ "k=v" lines for list)
   -> one line "st: ..." in /usr/data/hibymod/disp.log
```

- **Inert** until an `'S'` arrives: no thread, no reads. Other commands unchanged (`'S'` bypasses the display mutex like `'L'`).
- Requests are served one at a time. Extra `'S'` while busy are coalesced: the thread re-reads the request file after each one and skips a file it already served (same inode/mtime/size), so a new request is never lost and none is served twice.
- Setting a value equal to the current one calls nothing (no flash write, no `BT:OFF` resend).
- `force=1` is required for `lineout=1` (fixed max output level) and any `usbmode` change.
- Errors: `-ENOEXEC` other firmware (nothing called), `-EAGAIN` settings not loaded / refused or busy (e.g. BT guard), `-ENOENT` unknown key, `-ERANGE`, `-EPERM` (greyed out, line-out fixed volume, MSEB preconditions), `-EACCES` (needs force), `-EROFS`.

### Files

| File | What |
|---|---|
| `src/hibymod_disp.c` | v7: last section "ajustes del reproductor ('S')" + `'S'` in `control()` |
| `src/hm_shared.h` | comment for `'S'` only (struct unchanged) |
| `src/hibyset.inc.c` | shell API: `hs_get`, `hs_set`, `hs_set_force`, `hs_list`, `hs_check`; non-blocking `hs_set_send`/`hs_get_send` + `hs_poll` |
| `src/hibysetctl.c`, `tools/build_hibysetctl.sh` | CLI: `check`, `list`, `get K`, `set K V [force]`, `raw` |
| `out/agent_set/hibymod_disp.so` | v7 build (v6 + `'S'`), **not installed** |
| `out/agent_set/hibysetctl` | static musl CLI |

Build (WSL):
```
bash tools/wsl/zbuild_so.sh src/hibymod_disp.c out/agent_set/hibymod_disp.so   # from Git Bash: MSYS_NO_PATHCONV=1 wsl bash ...
bash tools/build_hibysetctl.sh            # -> out/agent_set/hibysetctl ;  "pc" -> /tmp/hibysetctl_pc
```
Warnings: `-Wall -Wextra` on the library gives only the pre-existing `fclose` nonnull warning (line ~749); the CLI builds clean.

**Tested on the PC [V]**: library built for x86 and preloaded into a process named `hiby_player`: `check`/`list`/`get`/`set` all answer `rc=-8 (ENOEXEC)` without calling anything, a malformed request gives `rc=-22`, a burst of 8 `'S'` does not crash nor double-serve, and with no library the CLI returns `-ENXIO`. The player-side logic itself can only be tested on the device.

### Shell usage

```c
#include "hibyset.inc.c"                     // after hm_shared.h
int v; if (hs_get("bt", &v) == 0) ...        // blocking (≤2 s)
hs_set("gain", 1);                           // blocking (≤6 s); returns 0 only if really applied
// UI loop (non-blocking): one request in flight at a time
int id = hs_set_send("wifi", 0, 0);  ...  struct hs_res r; if (hs_poll(id, &r)) { r.rc, r.val }
struct hs_kv kv[24]; int n = hs_list(kv, 24); // every value in one round trip (CC opening)
```
Recommendations: call `hs_list` when the CC opens; for the volume slider send at most ~10 requests/s and only the last value (each `setting_set` rewrites `user.ini` on flash); grey out DLNA/AirPlay when `wifi=0`; ask for confirmation before `lineout=1`.

## 4. Risks

- **Runs inside the audio player.** A wrong call crashes playback (then `hiby_player.sh` restarts it). Mitigations: every function and every jump-table slot used is checked; values are range-checked before the call; nothing runs unless asked.
- **No lock around `setting_set`**: a simultaneous change of the *same* option from the stock UI (hidden) or HiBy Link could interleave. Same exposure as HiBy Link today [I, low].
- **`user.ini` write per change** (0xad0 bytes on UBIFS): rate-limit sliders.
- `usbmode` restarts the USB gadget: **adb over USB drops**. Test it last, or not at all over adb.
- `lineout=1` sets the output to fixed maximum (`volume_apply(100)`): **unplug headphones** before testing.
- `hibylink=0` blocks our thread up to ~3.1 s (fine: it is our thread), and `bt`/`wifi` changes are asynchronous in sys_server: the value reads back immediately, the radio follows a moment later.
- DLNA off while a DLNA stream plays stops it (stock behaviour).

## 5. Evidence pointers

- CC handlers: strings `pull_down_menu_iv_*` → `0x54cfe0` play mode, `0x54d0a0` bt, `0x54d1e0` wifi, `0x54d2e0` dlna, `0x54d3c0` airplay, `0x54d4a0` gain, `0x54d560` NOS, `0x54d600` mseb, `0x54d800` line out, `0x54d8c0` balance, `0x54d940` fade, `0x54da00` gapless, `0x54dac0` sleep, `0x54db60` spdif, `0x54dc20` hibylink, `0x54dcc0` usb mode.
- Full get/set table dump (all 0x8f ids, offsets and first instructions of each case) was produced with a script over `~/hiby/hp_dis.pkl`; the ids/offsets used are in §2 and hard-coded as expected values in `st_opt[]`.
- Labels: `str/english/play_settings.ini` (`sharp`, `slow`, `minimum_phase`, `balance`…), `sys_set.ini` (`usb_mode`: Storage/Audio, `sleep_time`), `line_out.ini` (warning text).

## 6. Classification summary

| Class | Options |
|---|---|
| Safe from a non-UI thread, precedent in the player [V] | `volume`, `playmode`, `sleep`, `sleepmin` (mutex) |
| Safe from a non-UI thread by inspection [I] | `bt`, `wifi`, `hibylink`, `gain`, `mseb`, `lineout`, `balance`, `gapless`, `fade`, `filter`, `usbmode` |
| Safe: real work deferred to the UI thread through its queue | `dlna`, `airplay` |
| Needs the UI thread (not done) | stock icon/list refreshes only |
| Not feasible | filter "minimum phase", sleep remaining time (not traced) |

## 7. Device test plan (with the user's permission; safest first)

`adb` = `%LOCALAPPDATA%\platform-tools\adb.exe -s "HiBy R3II_2025"`. `T=/usr/data/hibymod/t`. Music paused. Never open the browser on the device during these tests.

**P0. Backups (no risk)**
```
adb shell "mkdir -p $T; cp /usr/data/user.ini $T/user_before_v7.ini; md5sum /usr/data/hibymod/preload/*.so"
adb shell "cp /usr/data/hibymod/preload/hibymod_disp.so $T/hibymod_disp.so.bak"
adb push out/agent_set/hibymod_disp.so $T/hibymod_disp_v7.so
adb push out/agent_set/hibysetctl $T/ ; adb shell chmod 755 $T/hibysetctl
adb pull /usr/data/user.ini user_before_v7.ini
```
`user_before_v7.ini` holds every original value at the offsets of §2 (little-endian int32), e.g. `bt` at 0x394.

**P1. Install and reboot** (v7 = v6 + `'S'`; v6/v5 are also still untested on the device, see `research_play_list.md` §7)
```
adb shell "cp $T/hibymod_disp_v7.so /usr/data/hibymod/preload/hibymod_disp.so && sync && reboot"
```
Check that everything else still works (shell, gestures, `hibyplay status`, `disp.log`).

**P2. No side effects**
```
adb shell $T/hibysetctl check      # expect rc=0 "firmas ok"; rc=-8 = other firmware: STOP
adb shell $T/hibysetctl list       # write every value down (compare with the P0 copy)
adb shell $T/hibysetctl get volume
adb shell $T/hibysetctl set bt <current value>   # "sin cambios": proves the no-op path, calls nothing
```

**P3. Pure audio-engine / mixer toggles** (audible, instantly reversible; play music at low volume)
1. `set gapless X` then back. 2. `set fade X` (check gapless turns 0 with `list`), back to original values.
3. `set playmode 2` → `hibyplay next` shuffles; restore the P2 value.
4. `set volume <cur-5>` then `<cur>` — hear the change, check the stock volume popup/value with `get`.
5. `set balance -3` → left heavier; `set balance <orig>`.
6. `set gain 1` / `set gain 0` (audible level step; `-EPERM` means the item is greyed out for this output — expected with some outputs); restore.
7. `set filter 1` / `set filter <orig>` (subtle).
8. `set mseb 1` / `set mseb <orig>` (check `speed=100` first; `-EPERM` is the CC rule).
Record `ms=` and `disp.log` (`st:` lines) at each step.

**P4. Timer**: `set sleepmin 5`, `set sleep 1` → the device should power off after 5 min (or cancel with `set sleep 0` after 1 min and make sure it does NOT power off); restore `sleepmin`.

**P5. Radios** (asynchronous; give each 5–10 s)
1. `set wifi 0` / `set wifi 1` (if it was on): `ip link`, Wi-Fi icon in the shell. 2. `set bt 1` / `set bt 0` (`hciconfig`). 3. `set hibylink 1` / `0` (expect `ms` up to ~3100 when turning off).
4. With Wi-Fi connected: `set dlna 1` → `ps | grep dmrd` appears; `set dlna 0` → gone. `set airplay 1` → shairport running; `0` → stopped.

**P6. Output routing (headphones unplugged!)**: `set lineout 1` → `-EACCES` without force; `set lineout 1 force` → line out at fixed level, `set volume` → `-EPERM`; `set lineout 0` → volume back to the stored value.

**P7. USB mode (last; not over adb-over-USB)**: from a shell on the device (or via Wi-Fi adb), `set usbmode <other> force`, check what the PC sees, then restore `set usbmode <orig> force`.

**P8. Errors**: `get nosuch` → `-ENOENT`; `set balance 50` → `-ERANGE`; `set volmax 3` → `-EROFS`; 8 quick `get` calls in a loop (each waits for its answer) → all answered. Two clients at the same time are NOT supported: the second request file can replace the first before it is read, and the first client then gets `-ETIMEDOUT` (the shell must serialise its requests).

**Restore**: `hibysetctl set K <value from P2>` for each changed key (preferred: it applies the value). Library rollback: `adb shell "cp $T/hibymod_disp.so.bak /usr/data/hibymod/preload/hibymod_disp.so && sync && reboot"`. Do **not** copy `user_before_v7.ini` back while the player runs (it rewrites the file on every change and does not re-read it); only with the player stopped, and only if really needed.

## 8. Shell integration: the Settings app (2026-11-10)

HiBy's system Settings app and its "USB DAC" app are replaced by our Settings app (`src/settings_app.inc.c` page framework + `src/sysset.inc.c` system pages). Entry points: `settings_app(ix, iy)` (root page) and `usbdac_app(void)` / `usbdac_app_at(ix, iy)` (opens straight on the USB page, as its own root titled "DAC USB").

How it uses this API (`sysset.inc.c`, prefix `ps_`):
- On opening: values from `/usr/data/user.ini` at the offsets of §2 (instant), then one `hs_list` in a worker thread. Again (max 1/s) every time a sub-page is closed.
- Changes: shown at once; a single worker thread sends them one at a time (`hs_set_send` + `hs_wait_ex`), at most 4 writes/s, coalescing repeated changes of the same key (balance slider). On failure the value goes back to the last confirmed one and a toast explains (`-ENXIO/-ETIMEDOUT` not responding, `-EPERM` greyed out / MSEB rule, `-ENOENT` needs a newer library...). After `gapless`, `fade`, `lineout`, `wifi` it re-lists (the player changes other keys by itself).
- `lineout=1` and `usbmode` ask for confirmation in an iOS alert, then use `HS_FORCE`.
- Not in the library yet: the keys of §9. The UI already uses them; when `hs_list` succeeds without them they are shown greyed out with the saved value.
- Only one client may talk to the library at a time: other shell code should not send `'S'` requests while `ps_busy()` is true.

## 9. Proposal: library v8 keys (shim change NOT made)

Found statically with the same method (jump tables `0x7f09c0`/`0x7f0bfc` + the system-settings list builders `0x4f2c00`..`0x4f2f80` and the value renderer `0x4e1b10`..`0x4e1e40`, strings in `str/*/sys_set.ini`). All [V] for id/offset/case address, [I] for ranges marked so.

| Key | id | off | Values | Evidence | Set case | Get case |
|---|---|---|---|---|---|---|
| `bright` | 0x0d | 0x18 | 1..100 (%; others become 50 inside `setting_set`) | renderer `"%d%%"`; set does `v-1 < 100 ? v : 50`, then `0x47d1c0(v)` applies it | `0x42c748` | `0x42a974` |
| `bklon` | 0x0e | 0x3d4 | 1 = screen turns off after `bkltime`, 0 = "Stay on" | renderer: `get(0xe)==1 ? "%dS" of get(0xf) : "always_on"`; set → `0x48ddc0(1, v)` (system_lister param, own mutex) | `0x42c728` | `0x42a96c` |
| `bkltime` | 0x0f | 0x10 | seconds, 10..120 step 10 [I: list item max 0x78, step 10] | renderer `"%dS"`; set → `0x48ddc0(2, v)`; **no range check inside `setting_set`**: the library must check | `0x42c184` | `0x42a964` |
| `idle` | 0x0b | 0x26c | 0/1 (idle shutdown) | renderer: `get(0xb)==1 ? "%dMin" of get(0xc) : "off"`; set → `0x48ddc0(6, v)` | `0x42c6c8` | `0x42a984` |
| `idlemin` | 0x0c | 0x14 | minutes, 1..10 [I: list item max 10, step 1] | set stores, then `0x48ddc0(4, v*60)` | `0x42c6a8` | `0x42a97c` |
| `update` | 0x07 | 0x20 | 0 manual, 1 auto (library scan mode) | renderer: `get(7)==1 ? "auto" : "manual"`; set only stores (`sltiu 2`) | `0x42c540` | `0x42a9a4` |

Proposed `st_opt[]` rows (same layout as v7, `flags` 0, no UI posts):
```c
    { "bright",   0x0d,  1, 100, 0, 0, 0, 0x42a974, 0x42c748 },
    { "bklon",    0x0e,  0,   1, 0, 0, 0, 0x42a96c, 0x42c728 },
    { "bkltime",  0x0f, 10, 120, 0, 0, 0, 0x42a964, 0x42c184 },
    { "idle",     0x0b,  0,   1, 0, 0, 0, 0x42a984, 0x42c6c8 },
    { "idlemin",  0x0c,  1,  10, 0, 0, 0, 0x42a97c, 0x42c6a8 },
    { "update",   0x07,  0,   1, 0, 0, 0, 0x42a9a4, 0x42c540 },
```
Thread: `bklon`/`bkltime`/`idle`/`idlemin` go to `0x48ddc0` (same mutex-protected system_lister path as `sleep`/`sleepmin`, classified safe [V by lock]); `bright` calls `0x47d1c0` (not reviewed: check it touches only sysfs/ioctl before enabling); `update` only stores. The shell (`hibyset.inc.c`) needs no change: it already sends any key name, and `hs_ini_get()` reads all of them from `user.ini`.

Also seen, not proposed: usbmode value **2 = "Dock"** (`"adb"` label) exists in the renderer (the v7 library allows only 0/1, which is right); id 0x56 (clock/rotation, 3 values, posts UI message 0x153); id 4 (theme). Date/time: the player sets the clock with `date -s` + `hwclock -w --utc` and keeps the zone in `/usr/data/localtime` → the shell does the same itself (`settimeofday` + `hwclock -w --utc`), no library needed. "Auto set time" and 12/24 h ids were not traced. Factory reset (`restore.dlg`) and manual library rescan ("long-press Music" in the stock home) were not traced; not offered.

### Device verification order for the Settings app (after §7 P0–P2)
1. Open Settings with the v7 library: values must match `hibysetctl list`; Display/Library rows with §9 keys greyed out ("next library version").
2. P3 items from the UI (gapless/fade exclusion: the other switch slides off; play mode; balance slider — at most ~4 `st:` lines/s in `disp.log` while dragging; gain; MSEB greyed at speed ≠ 1x).
3. P4 sleep timer from General > Auto power-off (footer shows the off time).
4. P5 Wi-Fi/BT toggles (fallback pages) and Streaming (AirPlay/DLNA only with Wi-Fi on; HiBy Link off can take ~3 s — switch stays on, no freeze).
5. P6 line out (headphones unplugged): alert → on; then off.
6. P7 USB mode last, from Wi-Fi adb or no adb: "DAC USB" icon → alert → mode changes; the PC re-enumerates.
7. Error path: with the library removed (or v6), toggles revert after the timeout and the toast says the player is not responding; Sound shows the "not responding" footer.
8. Date & time: set a time ±1 min, check the status bar clock and `hwclock -r` after a reboot.

## 10. Library v10: ByOS's own sound editors (2026-12-15)

Settings › Sound no longer opens HiBy's editors: **Equalizer** (on/off, the 10 styles as chips, a
10-band curve with vertical sliders), **MSEB** (on/off, adjustment range ±20/±40/±100, the 10
tuning sliders with their captions, own presets) and **Parametric EQ** (on/off, response graph with
draggable band points, per band on/type/frequency/gain/Q, preamp, presets). UI:
`src/sound_ed.inc.c`; PC renders: `bash tests/sound_render.sh` (`SE_ALL=1`: all 13 languages, text
cut check). HiBy's editors stay as a fallback: with an older library the editor says so and offers
"Open HiBy's editor".

What the stock editors do, found statically (all [V] unless marked):

| Editor | Storage | Apply | Library v10 |
|---|---|---|---|
| EQ styles | `eqpreset` (0x18, 0x268): `setting_set` **only stores** (case `0x42c034`) | the style list calls `eq_apply(p)` `0x503620`: if EQ on and the track is ≤ 48 kHz (`slt rate, 0xbb81`, also at `0x438818`) it sends `table[p][i] + level[p]` to the engine (`geq_band_gain`, `0x484f40`), else turns it off | `eqpreset` now calls `0x503620(v)` after storing (`SF_EQAPPLY`): before, choosing a style in ByOS did nothing until the EQ was switched off and on |
| EQ names | index → name table `0x81c8f0` (`0x4ea594`): 0 Custom, 1 Pop, 2 Blues, 3 Classic, 4 Jazz, 5 Rock, 6 Dance, 7 Metal, 8 Voice, 9 flat | — | `O_EQPRESET` fixed (it assumed eq.ini's list order: "Flat" played a V curve) |
| EQ curves | `float[10][10]` at `0x93bb6c` (defaults `0x81e400`), file `/data/eq.ini` = int `0xff` + 400 bytes, read at boot (`0x5039c0`), written **only at power-off** (`0x42a4c0` → `0x503a80`). Per-style integer level `0x3a` (10 × int32 at `0x3e8`, pointer argument) | `0x503760(p, src)` = memcpy + `eq_apply` | `setv eqbands` (10 × 0.1 dB, −120..120) writes the custom curve, applies it if style 0 is playing, saves eq.ini (`0x503a80`); `getv eqbands` = the 100 values in RAM |
| MSEB values | `setting_get(0x41)` = struct+`0x428`, 10 × int32 in 0..range (centre = range/2); range `0x40` (40/80/200); preset index `0x42` (`0x450`) | `mseb_apply(v)` `0x4811a0`: `v % (range+1) − range/2` → engine params `master_temp, bass0, bass1, thickness, vocal, female, male_vocal, female_vocal, instruments, air` (`0x4850a0`). Its editor calls it after each move (`0x54fc54`) | `msebrange` key; `setv msebv` stores the 10 values, sets preset 0 (manual, as its editor) [I], applies, saves user.ini (`0x42a2a0`); `getv msebv` (+ `range=`, `preset=`) |
| PEQ | `/data/peq/<name>.peq`: int `0xff` + 0x2d4 bytes {float preamp; 10 × {float fc, q, gain; int type (0 low shelf, 1 peak, 2 high shelf), on}; UTF-16 name[0x104]}; a file not starting with 0xff is parsed as AutoEQ `ParametricEQ.txt` (`0x4fada0`). `none.peq` = the active set, loaded at boot if PEQ is on (`0x4fb120`). On/off `0x8d` (`0x8c4`): `setting_set` only stores | `peq_apply(s)` `0x4faf80` (preamp `0x4854c0`, bands `0x485360`); its switch (`0x4fd3c0`) = `setting_set(0x8d)` + `peq_enable(v)` `0x485220` + apply `none.peq` | `peqon` key with that sequence (`SF_PEQ`); `setv peq` (51 ints: preamp×10, then fc×10, q×100, gain×10, type, on) applies when on. The shell writes `none.peq` and the preset files itself |

Every new function is checked by its first 16 bytes (`st_sig10[]`, plus the EQ table address
inside `0x503620`) and the jump-table cases of the ids it reads: on another firmware only that part
answers `-ENOEXEC`. Thread: the same engine-parameter path as MSEB on/off (`0x485000`), plus
`fopen`/`fwrite` of the player's own files: classified **S [I]**.

`hibysetctl getv KEY` / `setv KEY a,b,c` test them on the device.

### Device verification (not done yet)
1. `hibysetctl getv eqbands`: 100 values; styles 1..9 match `0x81e400`; `getv msebv`: matches
   user.ini `0x428`.
2. Settings › Sound › Equalizer: tap Rock with music playing (≤ 48 kHz) → audible change; drag a
   band → chips jump to Custom and the curve sounds; reboot → curve kept (eq.ini).
3. MSEB: range ±100, move "Bass extension" fully → audible; reboot → kept. Save/load/delete a preset.
4. PEQ: switch on, drag a point → audible; reboot with PEQ on → same sound (none.peq at boot).
   Open HiBy's own PEQ editor once to check it shows the same bands (format check).
5. `disp.log` shows at most ~4 `st:` lines/s while dragging.

## 11. EU high-volume warning armed (`volwarn`, library v11)

Found while chasing "the volume wheel does nothing" (16 Dec 2026), checked on the device by reading
and writing the player's settings struct through `/proc/<pid>/mem`:

- The wheel handler `0x44a460` computes the new level (clamped to `volmax`), then asks
  `0x535de0`. When setting **`0x77`** (struct `0x758`, "warning armed") is 1 and the new level is
  above the current output's threshold (`0x42a0a0`: table `0x9695d4`, 7 ints, filled from
  `config.json` `warn_vol` — on the R3 II: 34 headphone jack, 28 balanced, 101 elsewhere, so never
  over Bluetooth), it opens `volume_long_time_high.dlg` and **refuses the change, up or down**.
- The player arms it at every start when setting `0x7a` (`0x77c`) is 1 (`0x42cdf4`), whatever
  `vol_warn_enable` says in `config.json`. Its dialog's buttons store 0 or 1 (`0x535c24`, `0x535b50`).
- Under ByOS screens that dialog is invisible, so the wheel looked dead. `volwarn` = id `0x77`,
  get case `0x42a608`, set case `0x42bfdc` (a plain store). `vollimit.inc.c` sets it to 0 when it
  reads 1: at start, every minute, while idle and on every wheel key (the player re-arms it when
  an app starts). ByOS's own limit replaces HiBy's warning.
- ByOS's own limit (`volmax` 50) opens its own centred modal window (`syspop.inc.c` kind 2,
  drawn by `vollimit.inc.c`) when the wheel tries to pass 50. It follows the wheel steps locally
  as well as the published level, because a quick burst reached 50 before the library's level
  updated and no warning was shown ("static volume"). Settings › Sound also has the
  `High volume warning (EU)` switch: disabling it turns this window off and returns `volmax` to
  100 (the limit is only in effect while the warning is on and not accepted). State file
  `vlim.state` is `on ack seconds warn`; old three-field files load with `warn=1`.
- Safety net in the shell: if the player's level has not moved 600 ms after a wheel turn, the shell
  applies the steps itself through `volume` (HiBy Link's setVolume sequence), within `volmax`, never
  with line out or the screen off, and logs it with the warning state.

## 12. Library v12: the stock Bluetooth options (2026-12-19)

The owner: "faltan todas las opciones de bluetooth stock". Inventory: `STOCK_SETTINGS_INVENTORY.md` §3.
Same method as §2/§9: the jump tables `0x7f09c0`/`0x7f0bfc`, plus HiBy's own Bluetooth list
`lg_bt_listview` (list builder `0x4bd980`, tap handler `0x4bd120`, value text `0x4be120`, switch
state `0x4be4a0`), its Codec sub-list (`vg_listview_bt_type`: builder `0x4be980` over the 10
labels returned by `0x42b500`, tap `0x4beac0`) and its `bt_vol_adjust` dialog (`0x523640`). Then
checked in the X1600 VM, against the stock UI on a clean image built from the user's own `.upt`.

**What HiBy's Bluetooth page has on the R3 II v1.3** (stock VM screenshot, same as the builder):
Bluetooth (with the device name as its subtitle), Bluetooth audio input, Bluetooth Volume Sync,
Codec, Bluetooth volume adjust, Search devices, Paired devices, Available devices. Nothing else:
no aptX switch, no absolute-volume switch, no device-name editor. Per device: connect,
disconnect (`if_disconnect`), unpair (`if_unpair`), which ByOS already has.

| Stock option | Key | id | `user.ini` | Values | get / set case | What `setting_set` does (side effects) | Applies | Evidence | ByOS |
|---|---|---|---|---|---|---|---|---|---|
| **Codec** | `btcodec` | `0x43` | `0x454` | 0..9 = index of HiBy's Codec list: 0 "LDAC (audio quality)" = LDAC/`LDAC_HQ`, 1 "LDAC Standard" = LDAC/`LDAC_SQ`, 2 "Prefer LDAC connection (Auto)" = LDAC/`LDAC_ABR` (**default**), 3 UAT 1.2M, 4 UAT 900K, 5 UAT 600K, 6 UAT TWS, 7 aptX, 8 AAC, 9 SBC | `0x42a760` / `0x42bdac` | if `v` differs: store, then `0x47e8c0(v)`: table `0x7fe6f0` (10 × {codec, eqmid}), rewrites `/usr/data/alsa.conf` in place (`codec "<LDAC\|UAT\|UAT_TWS\|aptX\|AAC\|SBC>"`, and `ldac_eqmid "LDAC_HQ\|SQ\|ABR"` or `uat_eqmid "UAT_1200\|900\|600"` for LDAC/UAT; the other lines untouched), then, with headphones connected (`0x491320`, BlueZ "AudioSink") or else a source (`0x491240`), sends `BT:CODEC:<mac> <codec>` to sys_server (`0x727c00`; sys_server calls bluealsa `SelectCodec`). **No range check**: `v` indexes a 10-entry table, so the library checks 0..9. The player re-applies it on every Bluetooth start (`BLUETOOTH_ON_MSG`, `0x4900b8` → `0x490118`) | file at once; a connected headphone switches through sys_server [I]; otherwise at the next connection (the bluealsa ALSA plugin reads `codec`/`*_eqmid` when the player opens `bt_alsa_sink`) | [V] static; [V] VM: same bytes as the stock UI | Bluetooth › AUDIO › Codec; headphones page › Preferred Codec |
| **Bluetooth Volume Sync** | `btvolsync` | `0x88` | `0x8b0` | 0 / 1 (**default 1**) | `0x42a570` / `0x42c68c` | store, `0x47d1a0(v)` → `0x735b00`: output-device byte `0x9a2925`. With it set and the Bluetooth output active (`0x47cf60() == 5`), `volume_apply` (`0x47d0c0`) sends `BT:ABSVOL:<mac> <v·127/100>` to the headphones (`0x727880`) and the output device skips its software attenuation (`0x735aa0`). No range check in the player | at once (next volume change) | [V] static + VM | Bluetooth › AUDIO › Volume Sync |
| Bluetooth absolute volume | — | — | — | — | — | the label `bt_abs_vol` is in `bluetooth.ini` but no code uses it (0 occurrences in the R3 II and R1 players). Absolute volume **is** Volume Sync. The inventory's candidate `0x61` is HiBy Link's connection method (its QR-code page, `0x524fb4`) | — | [V] | = Volume Sync |
| aptX on/off | — | `0x2e` | `0x3b0` | 0 / 1 | `0x42a87c` / `0x42c384` | `0x47e840`: `system("bt_aptx on\|off")` | — | [V]: no `setting_set(0x2e)` anywhere in the UI; the list's `aptx` key is the Codec row. Unused on this firmware | not shown: aptX is Codec value 7 |
| Bluetooth volume adjust | — | — | — | Increase / Decrease | dialog `0x523640`, buttons `0x523360` (+) / `0x523120` (−) | `0x491c00("VolumeUp"\|"VolumeDown")`: with headphones connected, `BT:CONTROL:<mac> VolumeUp 0` to sys_server (`0x727820`), which drives BlueZ `org.bluez.MediaControl1` (its gdbus proxy has `VolumeUp`/`VolumeDown`) [I] | at once, needs headphones | [V] UI path; [I] sys_server; VM: this BlueZ has `MediaControl1.VolumeUp/Down` | headphones page › HEADPHONE VOLUME (ByOS calls `MediaControl1` itself; no library) |
| Device name | — | — | — | read only | — | `/usr/resource/bt_name` read by `0x47ede0`, shown as the Bluetooth row's subtitle (`0x4be1d8`). `bt_name` is known to the row matcher but never added by the builder: no editor | — | [V] + stock screenshot | already: "Now discoverable as «…»" (BlueZ alias) |
| Bluetooth audio input (receiver) | — | `0x25` | `0x39c` | 0 / 1 | `0x42a8c4` / `0x42c1f0` (shares the busy guard `0x96958c` with `bt`) | 1: unless refused by `0x437420`, `0x47e5e0("a2dp-sink")` (`BT:A2DPPROFILE`; sys_server restarts bluealsa as `-p a2dp-sink`) and `0x7318c0`; 0: `0x7319c0` and back to `a2dp-source`. Owned by the view `hiby_bt_input`: it sets 1 on open (`0x5224bc`), keeps the system awake (`0x48ddc0(0x14, 1)`), disconnects connected headphones, polls every 250 ms (`0x521d40`, metadata and state) and sets 0 on exit after disconnecting the phone (`0x522d34`) | — | [V] static; VM stock: `0x39c` 0→1→0, bluealsa restarted `-p a2dp-sink` and back, class "Rendering, Audio" | **not exposed** (below) |

`0x24` (`0x398`) is the "Bluetooth output active" state the player sets itself from its message
handlers (`0x4632c8`, `0x4650f4`: output switch `0x732940("bluetooth")`), not a user option.

**Library rows** (`st_opt[]`, `SF_OPT`: if a jump-table case differs, only that key is missing):
```c
{ "btcodec",   0x43, 0, 9, SF_OPT, 0, 0, STC(0x42a760, 0x42bdac, 0x416b10, 0x418370) },
{ "btvolsync", 0x88, 0, 1, SF_OPT, 0, 0, STC(0x42a570, 0x42c68c, 0x416920, 0x418208) },
```
R1 V2.0 has the same ids, offsets and code (codec function `0x4705e0` opens the same
`/usr/data/alsa.conf` with the same 10-entry table at `0x7995a0`; Volume Sync `0x46ed00` → the
byte flag). `os/stockui/r1port/tablecheck.py src/hibymod_disp.c <player> r3|r1`: 105 checks, 0
mismatches on both players. Thread: `btvolsync` is a store and a byte: **S [V]**. `btcodec` is
file I/O on `alsa.conf`, a walk of the player's connected-device list (no lock, as the stock UI
thread does) and one datagram to sys_server: **S [I]**, the same class as HiBy Link's calls.
`hs_ini_get` knows both offsets. Nothing in `hibyset.inc.c` / `hibysetctl` needed changing
otherwise (any key name passes through).

**ByOS UI** (`src/wireless.inc.c`, Settings › Bluetooth is the same page): with Bluetooth on, an
AUDIO section between MY DEVICES and OTHER DEVICES (Codec → a check list in HiBy's order in three
groups LDAC / UAT / OTHER; Volume Sync switch); on a connected headphone's page an AUDIO section
(Codec in Use, read from bluealsa's `org.bluealsa.PCM1.Codec`; Preferred Codec → the same list)
and HEADPHONE VOLUME (Volume Up / Volume Down). Shown only when the library lists the keys (an
older library: no AUDIO section). With Bluetooth off only the switch shows, as in HiBy's page.
PC renders: `bash tests/bt_render.sh` (`BT_ALL=1`: the 13 languages, fails on any cut text).

**VM check (2026-12-19, X1600 VM, ByOS testbed + library v12 + this shell):**
- `hibysetctl check` ok; `list` has `btcodec=2`, `btvolsync=1` (the stock defaults; the clean
  stock image has the same bytes).
- `set btcodec 0..9` with Bluetooth off: each reads back through `get` and `user.ini`, the only
  byte that changes in `user.ini` is `0x454`, and `alsa.conf` gets exactly the table above (e.g.
  3 → `codec "UAT"` + `uat_eqmid "UAT_1200"`; 8 → `codec "AAC"`, eqmid lines untouched).
  `set btcodec 10` / `-1` → `-ERANGE`, nothing called; same value → "sin cambios".
- `set btvolsync 0/1`: only `0x8b0` changes; `2` / `-1` → `-ERANGE`.
- Bluetooth on from the ByOS page: the player rewrites `alsa.conf` with the stored codec (as it
  does on the stock image); from the ByOS page Volume Sync off → `0x8b0` = 0; Codec › "Quality
  Priority" → `0x454` = 0, `ldac_eqmid "LDAC_HQ"`; › AAC → `0x454` = 8, `codec "AAC"`.
- Same actions in HiBy's own UI on a clean stock image: Volume Sync off → only `0x8b0` 1→0; "LDAC
  (audio quality)" → only `0x454` 2→0 and the `ldac_eqmid` line; AAC → only `0x454` 0→8 and the
  `codec` line. Identical to ByOS.
- Bluetooth off again: switch only; `set btcodec 5` / `2` still work; the player kept its pid.
- `org.bluealsa` answers `GetManagedObjects` at `/org/bluealsa` (empty without headphones; the
  PCM paths are `/org/bluealsa/hci0/dev_XX_…/a2dpsrc/sink`); `MediaControl1.VolumeUp` on a missing
  device fails cleanly (ByOS shows a toast).
- Not testable in the VM (no headphones): the live codec switch, Codec in Use, AVRCP volume
  commands and absolute volume. See the device checks below.

**Receiver mode (not exposed yet).** `setting_set(0x25, 1)` alone switches bluealsa to sink, but
the stock view owns the rest of the mode (keep-awake, its 250 ms poll that follows the phone,
disconnecting headphones, cleanup on exit) and nothing in the VM can stream to it, so who starts
playback when a phone connects is not known. Next step with a phone on the device: from ByOS,
`hibysetctl` cannot reach it (no key); test HiBy's own page first, then decide between a `btsink`
key plus a ByOS "Waiting for connection" page, or opening HiBy's page.

### Device checks (owner, Black Pearls)
1. `hibysetctl list | grep -E 'btcodec|btvolsync'` → two lines. `cat /usr/data/alsa.conf`.
2. Connect the Black Pearls (Settings › Bluetooth). Open their page: **Codec in Use** shows the
   codec bluealsa negotiated (LDAC if they offer it, else AAC/SBC).
3. Play music. Bluetooth › Codec › each LDAC entry, then AAC, then SBC: the sound may drop for a
   moment and resume; Codec in Use follows (wait ~5 s). Listen: LDAC "Quality Priority" is the
   cleanest, SBC the dullest. Read back `hibysetctl get btcodec` and `grep -E 'codec|eqmid'
   /usr/data/alsa.conf` after each. A codec the headphones do not support keeps the old one.
4. Volume Sync on: the wheel changes the headphones' own level (at volume 0 the headphones are
   silent, and some headphones show or announce the level); off: the HiBy lowers the signal and the headphones' own level stays where
   it was. `hibysetctl get btvolsync`.
5. Headphones page › Volume Up / Volume Down: the headphones beep or change level, like their
   own buttons.
6. Turn Bluetooth off and on: `alsa.conf` keeps the chosen codec; the headphones reconnect with it.

## 13. How the player loads and saves `user.ini`, and why it can come back with factory settings

Found 19 Dec 2026 after the owner's R3 II (ByOS 1.2.5) came back with HiBy's factory settings
(light theme, first-run wizard, region and time zone asked again) after forced power-offs.
Disassembly of v1.3 (md5 above) [V], VM checks [V-vm] (X1600 VM, `os/stockui`).

- **Save** `0x42a2a0`: `fopen(L"/data/user.ini", "wb")` (truncates), `fwrite(struct, 1, 0xad0)`,
  `fclose`. No `fsync`, no temporary file and rename. Called by every `setting_set` case and on
  track/state changes; `0x42a4c0` (power-off path) sets struct `0x414` = 1 and saves once more.
- **Load** `0x42ae40` (from `0x42b040`, at start): `fopen("rb")`, read 4 bytes; if the first word
  is not `0xff` (missing file, empty file, zeros) it returns -1. Otherwise it reads up to 0xad0
  bytes, clears `0x4bc..0x6c4` and `0x484`; version word `0x4` = `0x0134fe6e` → done. Other
  versions: a short file is migrated (`0x42ab20` defaults, then the old bytes over them, version
  stamped, saved); a full-size one is kept as is.
- **Load failed** (`0x42b110`): `0x42ab20` fills the struct with the defaults (theme `0x1c` = 1 =
  light, version `0x4` = **0**, region `0x814` and time zone `0x818` = ""), **saves it with
  version 0**, then sets the version in memory only. So a file in that state on disk is
  recognisable until the player's next save.
- **No deliberate reset after an unclean start**: nothing in the load path looks at how the
  previous session ended (`0x414` is only written at power-off). The only causes of the factory
  settings are a file without the `0xff` header (missing/empty/zero) and the factory reset.
- **First-run wizard** (VM, diff of `user.ini` across its three pages): Language writes `0x260`
  (language) and `0x704`; Region writes `0x814` ("US"); Time zone writes `0x818..0x827`
  ("America/New_York") and `0x77c` (EU volume warning off for the US); the zone is also
  `/usr/data/localtime` (a symlink to `/usr/share/zoneinfo/...`) and `/usr/data/time_zone`, the
  language `/usr/data/region` (`lang=en`). Region empty = defaults = wizard pending.
- **Factory reset** (`restore.dlg` → `0x4eae80` → `0x480920`): `flash_erase /dev/mtd5 0x20000 1`,
  `echo recovery_data|recovery_all > /data/recovery_all`, `reboot`; at the next start
  `S39_recovery.recovery` runs `recovery_all.sh`, which deletes every entry of `/data` (except
  `usrlocal_media.db` with `recovery_data`), dot files excluded.
- **Why it happened**: ByOS removes HiBy's `-o sync` from the `/usr/data` mount (`tools/build.py`,
  for the music database). With writeback (`dirty_expire` 5 s, `dirty_writeback` 3 s in
  `hibymod_tune.sh`) the truncation of `fopen("wb")` reaches the UBIFS journal before the new
  data, so for a few seconds after every save a power cut leaves an **empty** file; the next start
  loads the defaults (above). Forced power-offs while the player is being used (settings, volume,
  tracks: each rewrites the file) hit that window often. Reproduced in the VM (section below in
  `src/health.inc.c` and the 19-12 report): file emptied + power cut → wizard and light theme.
- **What ByOS does now** (1.2.6, `src/health.inc.c`, `hibyos_install.sh` `userini_guard`): flushes
  the file as soon as the player closes it (inotify `IN_CLOSE_WRITE` + `fsync`, at most once a second), keeps a
  last-known-good copy (`/usr/data/hibymod/state/user.ini.good`, atomic), and puts it back before
  the player starts when the file is damaged (missing, < 0xad0 bytes, no `0xff` header) or reset to
  defaults (version 0, or region empty) — never after HiBy's own factory reset, which deletes the
  copy with the rest of `/data`.
