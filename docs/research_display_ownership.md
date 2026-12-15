# One owner for the panel: why ByOS flickers and the compositor that ends it

Date: 2026-12-11. Tags: **[V]** verified (disassembly of the stock `.ko` files and `hiby_player`,
or the PC simulation); **[I]** inferred, not yet checked on the device.

## 0. Summary

1. **The flicker is structural, not a bug in one feature.** HiBy's graphics engine (`hgl_fb` inside
   `hiby_player`) copies its rectangles **by DMA to the physical address of the framebuffer**, into
   the same buffers the panel scans. The ST77903 has no memory: the DPU reads the buffer from DDR 44.3
   times a second (`research_60fps.md`). ByOS only intercepts the *presentation* (`FBIOPAN_DISPLAY`),
   never the drawing, so whatever HiBy draws into the buffer on screen is visible before ByOS can
   cover it. Every past fix (status bar, pill, corners, row-by-row copies) won a race; the race stayed.
   That is why it also flickers with HiBy's own volume indicator. [V]
2. **Rebuilding the OS is not needed for this.** The fix is to take the panel away from HiBy:
   - HiBy is told the framebuffer has **one** buffer and draws only into buffer 0, which the panel
     never scans again;
   - its pans never reach the driver: the library copies its finished frame and composes the screen
     (substituted home, overlay, corners) into **its own** scan buffers.

   Nobody but the compositor writes to what is on screen.
3. **It works with the stock firmware** (`frame_num=2`: one scan buffer, written in scan order right
   after the end of frame), and **is race-free by construction with `frame_num=3`** (two scan buffers,
   a real double buffer). `frame_num` is a plain parameter in `module_driver/soc_fb.sh`. [V]
4. **PC simulation** (`tests/display_sim`, the real `hibymod_disp.c` over an emulated panel that
   scans row by row) [V]:

   | Mode | Defects per run (torn / leaked / flashed frames) | Shell animation |
   |---|---|---|
   | Today (legacy) | 20 – 38 | 22 fps (its pans and HiBy's serialise) |
   | Compositor, `frame_num=2` | 0 – 1 (host scheduling) | 44 fps |
   | Compositor, `frame_num=3` | **0** | 44 fps |

5. Status (2026-12-11, on the device): the compositor runs with the stock `frame_num=2` and is
   on by default since ByOS 1.0.0 (`/usr/data/hibymod/comp_off` switches it off); the full tour passes with no glitch and no restart
   (§5). The device tests also found three blinks drawn by the shell itself, the same in both display
   paths, now fixed (§5.3). `frame_num=3` (race-free) is the next step and needs a firmware build.

## 1. Evidence

### 1.1 `soc_fb.ko` sizes its memory from `frame_num` and pans to any buffer below it [V]

- `module_driver/soc_fb.sh`: `insmod soc_fb.ko lcd_is_inited=0 frame_num=2 pan_display_sync=1`.
- `__param` relocations: `frame_num` → `jzfb+0x5c`, `pan_display_sync` → `jzfb+0x50`.
- `jzfb_register_lcd` (`.text+0x2260`): `frame_num` is copied to `jzfb+0x80`, then
  `size = PAGE_ALIGN(yres × line_length × frame_num)` → `rmem_alloc_aligned(size, 0x1000)`. An
  allocation failure hits `__assert` (BUG: no display). `fix.smem_len = line_length × yres × frame_num`.
- `init_var_info` (`.text+0x388`): `yres_virtual = yres × frame_num`.
- `jzfb_pan_display` (`.text+0x2a94`): rejects `xoffset ≠ 0`, then requires
  `yoffset / yres < frame_num`, then `lcdc_pan_display(index)`.
- `lcdc_pan_display` (`.text+0x26d8`): ping-pongs between two DMA descriptors, points the next one at
  `fb_base + index × frame_size`, and waits for the end-of-frame interrupt inside the driver mutex.
  Any index works. Concurrent pans serialise, and each waits for its own frame end: two presenters in
  one 22.57 ms period cost the second one a frame.

### 1.2 How HiBy draws (`hgl_fb` in `hiby_player`) [V]

- Init (`0x489080`): opens `/dev/fb0`, `FBIOGET_FSCREENINFO`, `FBIOGET_VSCREENINFO`,
  `mmap(smem_len)`, then
  **`fb_buffers = smem_len / (yres × line_length)`** ("(hgl_fb: I) fb_buffers %d") and
  `buffer_size = smem_len / fb_buffers`. Opens `/dev/sa_hgl_dma` and maps its 6 MB.
- Flush (`0x488c30`): for every dirty rectangle, if the source is in the hgl DMA memory it `write()`s a
  16-byte descriptor to `sa_hgl_dma` with destination
  **`smem_start + cur × buffer_size + y × line + x × bpp`**, a physical address. Otherwise it is a CPU
  copy into the mmap.
- `sa_hgl_dma.ko` `sahd_write`: DMA engine memcpy, `wait_for_completion`: the copy is **synchronous**.
  No cache maintenance.
- Pan (`0x488b60`): `yoffset = yres × cur`, `FBIOPAN_DISPLAY`, `cur = (cur + 1) % fb_buffers`.

Consequences:
- HiBy cannot be given fake memory (the DMA goes to physical addresses).
- It can be confined: report `smem_len` = one frame and it only ever uses buffer 0.
- Because the copy happens inside its pan, the frame in buffer 0 is complete when the hook copies it,
  and HiBy does not draw again until the hook returns.

### 1.3 Cache

`jzfb_mmap` clears the cache attribute bits (CCA 0, cacheable, write-through, no write-allocate):
CPU writes reach memory, CPU reads may be served from the L1. HiBy's DMA writes do not invalidate it.
The compositor runs `cacheflush()` (MIPS syscall 4147) over buffer 0 before reading it. [V for the
code; I for its effect]

An untested hypothesis: the old code read the bottom of HiBy's buffer through possibly stale lines.
That would fit the known "a strip of the home bar flashes for one frame". [I]

### 1.4 Memory for `frame_num=3` [V]

- `rmem_manager.sh` takes `rmem=XM@addr` from `/proc/cmdline`. Without it the module allocates with
  kmalloc ("rmem:no remem set, use kmalloc").
- MemTotal is 56 936 kB of 65 536 kB. The kernel image (0x80010000–0x808f9b10, 1.27 MB of init freed)
  and `mem_map` (~512 kB) account for ~8.5 MB of the 8.6 MB gap. **There is no room for a 6.6 MB
  carve-out**. Confirmed on the device: `/proc/cmdline` is
  `console=ttyS2,3000000n8 quiet mem=64M@0x0 init=/linuxrc ...` (no `rmem=`) and dmesg says
  `rmem:no remem set, use kmalloc`. In that mode `rmem_alloc_aligned` calls the DMA ops
  (`mips_dma_alloc_coherent`; no CMA in this kernel), i.e. `alloc_pages(get_order(size))`:
  - today the 600 kB framebuffer occupies a 1 MB block;
  - 900 kB (`frame_num=3`) fits in the same order, so it costs **no** extra RAM;
  - `frame_num=4` would take a 2 MB block.
- **Do not probe with `/dev/rmem*` ioctls.** In `rmem_ioctl` a failed allocation still adds a node
  with address 0, and closing the file then calls `rmem_free(0)` (likely oops). [V]

## 2. Design (src/hibymod_disp.c, "compositor")

- **Activation.** On by default since 1.0.0; `/usr/data/hibymod/comp_off` present when
  `hiby_player` starts keeps the legacy path (it was opt-in with `comp_on` during testing).
  - The first `FBIOGET_*SCREENINFO` decides: needs 320×480×16 and ≥ 2 buffers.
  - From then on HiBy sees `smem_len = 1 frame`, `yres_virtual = yres`, `yoffset = 0`.
  - `hm_state.comp_on` = number of scan buffers (1 or 2); `disp.log` says which.
- **HiBy's pan** (`comp_player_pan`):
  - same hold logic as before (`'H'`, boot hold);
  - `cacheflush` + copy of buffer 0 to `frames[1]` (status-bar fixes applied to the copy, never to
    HiBy's buffer);
  - if the shell owns the screen (capture), nothing is presented, and HiBy waits for the next library
    presentation or 23 ms. It never steals a vsync from a shell animation;
  - otherwise the frame is composed and presented.
- **Composition** (`compose`): rows top to bottom. Each row is finished before the next:
  - copied from the source (`frames[1]` HiBy, `frames[0]` shell, or the ByOS home);
  - then the status-bar blend of the substituted home, the overlay row and the corner mask.

  The overlay's under-pixels go to `ov_under` as before, so the shell's snapshots keep working.
  Corners are applied once to fresh rows, so the idempotence cache of the legacy path is not needed.
- **Presentation** (`comp_present`):
  - asks the driver which buffer is on screen; a pan by someone else (an app, `hibyctl`, the boot
    animation) forces a full recomposition (`comp_foreign`);
  - each scan buffer keeps the range of rows that is stale;
  - two scan buffers: compose the hidden one, pan;
  - one scan buffer: end of frame (pan of the same buffer), then write in scan order. The copy
    (~2 µs per row) runs far ahead of the scan (44.5 µs per line).
- **Shell commands** keep their meaning (`'C' 'P' 'H' 'R' 'O'`, `shell_release`), so `hibyshell`
  needs no change. `st->yoffset` is the buffer on screen, which is what the shell's `visible()` expects.
- **Legacy path** untouched when the flag is absent or `frame_num` < 2.

## 3. What it does not change

- Audio, playback control (`'L' 'S' 'Q' 'U'`) and the input bridge are untouched.
- External apps (`hm_app.h`) still draw into buffers 0/1 while HiBy is held. When they exit, the
  compositor sees the foreign pan and recomposes.
- `hibyboot` still runs before HiBy's first pan, as before.

## 4. Simulation (`tests/display_sim`)

`bash tests/display_sim/display_sim.sh` runs three modes, with the same scenario in each:
- `fakefb.c` is preloaded under the library. It emulates fb0, the latched pans and a DPU thread that
  reads each row at its scan time.
- `player.c` draws like `hgl_fb`, including periodic redraws into the buffer on screen.
- `shell.c` runs idle → volume-pill overlay → 60-frame animation → release → hold.

Every scanned frame carries an id per row, so tears, A-B-A flashes, HiBy frames leaking into a shell
animation and scans of HiBy's own buffer are counted. Composition cost on the PC: ~25 µs mean,
~150 µs max.

## 5. Device results (2026-12-11)

### 5.1 What was installed

- `hibymod_disp.so` and `hibyshell` built from this branch, which includes the three local commits
  the device was running (`ea7fe53`, `2f6740c`, `85a5ddf`). Before replacing anything, both
  installed binaries were rebuilt from source and came out byte-identical.
- Backups on the device: `/usr/data/hibymod/t/hibymod_disp.so.legacy` and
  `/usr/data/hibymod/t/hibyshell.prev`.
- Final state: compositor on; `disp.log` says
  `compositor: 2 bufers en el fb, el reproductor usa 1, barrido en 1`.
- The DPU descriptor (`devmem 0x13051000`, then its `buf` word) points at `0x0264B000`, which is
  buffer 1. HiBy's buffer 0 (`0x02600000`) is never scanned.

### 5.2 Checks

| Check | Result |
|---|---|
| Full tour (`tools/ondevice/tour.py`, 14 steps plus `volume_hiby`), compositor | all clean, no restart, same frame counts as legacy |
| Screen off and on (power key) | the panel comes back on buffer 1 with the right picture |
| HiBy screens (USB screen at boot, HiBy Library, Tidal dialog) | composed correctly |
| Legacy path of the new library (compositor off) | tour clean: `comp_off` is a safe way back |
| Composition time on the device (`comp_us`, `comp_us_max`) | 50–700 µs typical, 8.2 ms worst. Even then a row is written in ~17 µs, ahead of the 45 µs scan |
| `comp_foreign` | 0 (no external app installed: that path is only covered by the PC simulation) |

At rest HiBy presented only 36–110 frames in minutes, with no same-buffer redraws (`same_pans` 0).
On this device the visible blinks came mostly from the shell's own drawing (§5.3), which looks the
same in both display paths. The compositor removes the other class: HiBy drawing on screen, and its
pans costing shell animations a frame.

### 5.3 Blinks found with frame-by-frame recordings, and fixed (`src/hibyshell.c`)

Method:
- `tools/ondevice/flashbench.py` (2 ms scan log per step);
- `tour.py` recordings;
- a fine blink detector (any region that changes and comes back within one or two frames);
- music playing, volume keys on the home screen, in an app and over a HiBy screen.

1. **The ByOS pill's right edge blinked on every frame** (65–74 blinks per 15 s on the home screen,
   both paths).
   - The edge column (x 314) sits at signed distance d = 0.5 exactly, so `cov = 0.5 − d` came out
     either 0 (the pixel gets its shadow) or 1e-16 (inside branch, alpha 0, no shadow), depending on
     floating-point rounding with the swell width.
   - Fix: coverage below 1/255 counts as outside. Result: 74 → 0 (only the intended swell remains).
2. **HiBy's own indicator ("vanilla") vanished for a frame between keys** on ByOS screens.
   - The copy of HiBy's dialog strip was kept for 250 ms after it was last *seen*, but the shell only
     redraws on events, so by the next HiBy frame without the dialog the copy was often older than
     that.
   - Fix: a 150 ms grace counted from when the strip is seen *missing*, using only copies from the
     current activation.
3. **The strip came out torn (half of it missing) for a frame.**
   - The shell copied parts of `frames[1]` while the library was writing it: there was no lock,
     unlike `frames[0]`.
   - Fix: a sequence lock `fr1_seq` (appended to `hm_state`, so older binaries still work) and
     `fr1_copy()`, used for every copy of HiBy's frame (volume strip, still picture under the pill,
     status bar copies of the apps, HiBy keyboard, Control Center, gestures, editor fade).

### 5.4 Next

1. **`frame_num=3`**: change `module_driver/soc_fb.sh` (an official file, so through
   `tools/vendor_edits.json`) from `frame_num=2` to `frame_num=3`, build the firmware and flash it.
   - Memory is confirmed (§1.4).
   - After flashing: `cat /sys/class/graphics/fb0/virtual_size` must be `320,1440` and `disp.log` must
     say "barrido en 2".
   - Not done unattended: it needs a reflash, and if the panel driver failed the player would have no
     display until recovery.
2. Done in 1.0.0: the compositor is the default (owner's daily use confirmed it, 2026-12-11).
   The legacy path can go after a release or two without reports.
3. An external `.hpk` app on the device, to check `comp_foreign` and the recomposition after it.

## 6. Roadmap: ByOS owns the whole UI

With the compositor, HiBy's UI reaches the panel only when the shell decides to show it. What is still
HiBy's, and the replacement plan:

| Still HiBy's | Where | Plan |
|---|---|---|
| Tidal, Qobuz (and HiBy's keyboard there) | launcher `ACT_STREAM` | Keep (no public API); restyle is done. Long term: own clients only if APIs allow |
| ~~MSEB, 10-band EQ, PEQ editors~~ | Settings → Sound | **Done (15-12, pending device test)**: own editors, library v10 (`research_settings_api.md` §10); HiBy's only as fallback with an older library |
| "HiBy library" browser | Music | Retire once Music covers folders/genres fully |
| USB connection screen, USB DAC page | HiBy pages on plug-in | Own sheet; drive `usbmode` through `sys_server` |
| Remaining dialogs | HiBy `.dlg` (`panel_inventory.md`) | **Mostly done** (2026-12-15, `src/dlgpop.inc.c`, needs device verification): see §6.1 |
| Factory-reset light theme until reboot | HiBy theme | Re-apply ByOS theme files without reboot |
| HiBy's status bar inside HiBy pages | theme `.view` | Compositor can draw ByOS's own bar on every HiBy frame |

Longer term (separate track, `research_mpd_player.md`): a native audio engine. That would free
`hiby_player`'s ~12–14 MB and its UI thread entirely; it is gated by that document's Phase 0 criteria.

### 6.1 HiBy's dialogs (2026-12-15)

**How** (`src/dlgpop.inc.c`, presented by `syspop.inc.c` as its kind 4):

- *Which dialog*: the library already logs every `.dlg` the player opens (`st->vlog`, `note_view`).
  A watched name is then confirmed in HiBy's frame (`fr1`) by its own pixels (the black page with
  grey Cancel / blue OK of `is_hiby_modal`, or its grey `0x1C1C1E` box at its layout position).
  Without that confirmation within 1.5 s nothing changes (HiBy's dialog, `hiby_modal_tick`). The
  confirm family (same page and buttons) is told apart by the file name only.
- *Never a stock frame*: over ByOS screens the shell already owns the panel, so HiBy's dialog stays
  underneath. Over HiBy's own screens the library freezes the panel when the player **opens** a
  watched file, at its next frame (the dialog's first): `st->dlg_watch` (names written by the
  shell) → `dlg_pend_ms` → `comp_cmd('C')` in `comp_player_pan`, counted in `dlg_holds`
  (`hm_shared.h`, fields appended; an old shell leaves `dlg_watch` empty, an old library never
  holds). The sheet goes over the frozen pre-dialog screen and the panel is given back (`'R'`) only
  once the dialog is gone from `fr1` (`hd_finish_wait`, max 700 ms). A hold with no dialog of ours
  is given back after 0.5 s. Compositor only; the legacy path still shows a frame of the stock
  dialog before the sheet.
- *Answers*: the sheet's buttons tap HiBy's buttons (`inj_tap`), only while its dialog is still in
  `fr1`. Texts HiBy builds at run time (confirm messages, notices, the song name, countdowns) are
  **lifted** from its frame: its white text becomes an alpha mask drawn in the sheet (HiBy already
  translates them into the 13 languages).
- Off switch: `/usr/data/hibymod/no_hibydlg`. Simulation: `bash tests/dialogs_render.sh`
  (stock frame vs. ByOS sheet per dialog, detection matrix, vlog flow, buttons, 13 languages).

**Inventory** (every user-visible dialog of `panel_inventory.md`):

| Dialog | Reachable from ByOS | Status | Detection | Answer |
|---|---|---|---|---|
| `music_update.dlg` | yes (library scan) | done before (`libpop.inc.c`) | `st->lib_scan`; made invisible in the theme | none |
| `notice_second.dlg` (power button "Shutting down / 3") | yes | done before (`pwrpop.inc.c`) | power key; invisible in the theme | release the key |
| `notice_second.dlg` (other uses: low battery) | yes, anywhere | **ByOS sheet** "Battery Low" / "Battery Empty" | vlog + power key not held + battery ≤ 20 % and not charging (the dialog itself is invisible) | OK closes ours |
| `volume_long_time_high.dlg` | — | done before (`vollimit.inc.c`, HiBy's warning off) | — | — |
| `power_save_shutdown_timer.dlg` (auto power off) | yes, anywhere (often over ByOS) | **ByOS alert** "Auto Power Off" + its countdown (lifted) | vlog + `is_hiby_modal` | Turn Off → its OK (240,448); Keep On → its Cancel (80,448) |
| `confirm.dlg` (sleep timer "Shut down?", disconnect, logout, clear favourites…) | yes (sleep timer, Tidal/Qobuz) | **ByOS alert**, HiBy's message lifted | vlog + `is_hiby_modal` | Cancel (80,448) / OK (240,448) |
| `output_select.dlg` (Line Out warning) | when Line Out is chosen in HiBy's UI | **ByOS alert** "Use Line Out?" | vlog + its two buttons (its text may cover the page) | Cancel / Continue |
| `notice.dlg` (Added, Deleted, Connection failed…) | yes (HiBy screens, Tidal/Qobuz) | **ByOS HUD**, text lifted | vlog + its grey box (and not a bigger one) | none (times out by itself) |
| `song_nosupport.dlg` | yes (playing from Music / Files) | **ByOS alert** "Can't Play This File" + song name (lifted) | vlog + grey box on black | OK → a tap inside its box (160,230) **[device: does a tap close it?]** |
| `data_dealing.dlg` ("Working… please wait") | yes (deletions, playlist work in HiBy screens) | **ByOS HUD** with spinner | vlog + grey box on black | none |
| `shutdown_timer.dlg` ("Shutting down" + count) | sleep timer / battery | **ByOS HUD** (as the power window) + count lifted | vlog + grey box on black | none |
| `loading.dlg` (Tidal/Qobuz loading) | Tidal/Qobuz | pending: its box has no colour (black on black), only a spinner image: needs a device capture for a safe signature | — | — |
| `check_upgrade.dlg`, `load_fail.dlg` | no (HiBy firmware update; ByOS has its own OTA) | not reachable | — | — |
| `remove_song.dlg`, `play_remove.dlg`, `remove_folder.dlg` | only from the HiBy library browser / HiBy's player | pending (checkbox state "also delete the file" must be read from pixels): HiBy's own, over its own screen | `is_hiby_modal` (fallback) | — |
| `restore.dlg`, `repeat_name_op.dlg`, `hibylink_bt_ask.dlg`, `percentage_adjust.dlg`, `date_set.dlg`, `net_info.dlg`, `set_playspeed.dlg`, `play_reprater_prompt.dlg` | no (their HiBy settings pages are replaced by ByOS Settings) | not reachable | — | — |
| `headset_insert.dlg`, `fm_remove.dlg` | no (FM radio, not on the R3 II UI) | not reachable | — | — |
| `adb.dlg`, `qrcode.dlg`, `url_qrcode.dlg`, `test_*.dlg` | no (factory) | not reachable | — | — |

**Device verification** (in order; `tail -f /tmp/hibymod/shell.log`, look for `dialogo de HiBy`):

1. vlog fires on every opening (not only the first): open a `confirm.dlg` twice (sleep timer at
   1 min twice, or Tidal logout/cancel twice) → two "hoja de ByOS" lines.
2. Power saving: Settings → auto power off 1 min, pause, wait on the ByOS home and on a HiBy screen
   (EQ editor); `hibyctl rec` must show no frame of the black stock page; "Keep On" keeps it on.
3. Sleep timer 1 min → "Shut down?" alert; Cancel keeps playing.
4. A broken file in Files → "Can't Play This File"; check that OK closes HiBy's too (else drop the
   tap and let it time out).
5. Low battery at ≤ 20 % (or `notice_second` from any other cause: the log line says which).
