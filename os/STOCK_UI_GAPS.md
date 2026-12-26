# STOCK_UI_GAPS — every place the shell still leans on the stock HiBy UI / `hiby_player`

Scope: `src/hibyshell.c` and every `src/*.inc.c` it includes, plus the CLI tools `src/hibyctl.c`,
`src/hibysetctl.c`, `src/hibyplay.c`, and the shim's command servers in `src/hibymod_disp.c` (only to
document what each command does today). Line numbers are from the tree at `181dc9d` (feat/custom-os).
Every row was checked by reading the code. Where I was not sure, the row says so.

Target: a standalone OS (own kernel and rootfs, **no `hiby_player`, no stock UI**). A display daemon
(**byos-compd**) replaces the display half of the shim. On `'R'` it sends the shell back into its own
launcher. **byos-playerd** answers `L`/`S`/`Q`/`U`.

The "Standalone needs" column uses these labels:
- **OWN** — own screen or logic in the shell (named)
- **PLAYERD** — byos-playerd (setting or feature named)
- **COMPD** — byos-compd (fake home signature, status bar, shared state…)
- **KERNEL/ROOTFS** — sysfs, driver, file or binary in the new rootfs
- **DEAD** — dead path once nothing stock exists (delete or `#ifdef` it)

---

## Summary

| # | Category | Items |
|---|----------|------:|
| 1 | `'R'` / `'H'` releases expecting a stock page | 45 |
| 2 | Synthetic touches and key injection into the player | 38 |
| 3 | Pixel scraping of stock frames and shim-filled telemetry | 40 |
| 4 | Player commands `L` / `S` / `Q` / `U` (every key and op) | 67 |
| 5 | Other stock dependencies (files, processes, devices, scripts) | 44 |
|   | **Total** | **234** |

### Top priority: these break core navigation or basic function without the stock UI

1. **The shell will not start without the shim's IPC** (`hibyshell.c:2267-2291`). It waits for
   `HM_STATE` with `magic == HM_MAGIC` and `input_mode != 0`, then maps `HM_FRAMES`, opens `HM_FIFO`
   and *connects* to `HM_SOCK`. If any of these fails it exits.
   → COMPD must create all four, keep `st->magic`/`input_mode` set, consume `shell_beat` (the shim
   kills a shell that stops beating for 4 s, `hm_shared.h:43-45`), and count `presents`.
2. **`launcher_resume()` only succeeds if `is_home(fr1)`** (`hibyshell.c:1631-1639`). 17 call
   sites (hibyshell.c:903, 912, 972, 1617, 2427; cc.inc.c:413, 529, 598, 604, 785;
   gestures.inc.c:107, 350, 354, 361, 373, 501; hibykb.inc.c:217) return to home this way, mostly
   as `if (!launcher_resume()) cmd('R')`: gestures, CC, multitasking, keyboard exit, Now Playing
   close. With no stock home frame they all fall through to `'R'`.
   → COMPD must keep `frames[1]` showing a frame that matches the home signature (`st->sig`/`nsig`,
   or `home.sig`/`mirror.sig`). Otherwise the shell has to drop the `is_home` test (OWN).
3. **The main loop re-enters the launcher only on a stock home frame**: via the shim's
   `home_hits` (`hibyshell.c:2405-2408`) or `is_home(visible())` after 80 ms of no frames
   (`2409-2416`). It leaves the launcher when `fr1` stops looking like home and `cap_frames` changes
   (`2394-2399` → `launcher_leave()` → `'R'`, `launcher.inc.c:921-931`).
   → COMPD: on `'R'`, either bump `home_hits` or present a frame that passes `is_home`. Never
   advance `cap_frames` with a non-home `fr1` while the launcher is on.
4. **"Go home" = `NAV_HOME` = tap the stock back arrow (22,48) up to 8 times until `is_home(fr1)`**
   (`back_to_home`, `hibyshell.c:599-612`). Callers wait up to 3 s (`nav_wait(3000)`).
   → COMPD fake home makes it succeed at once. Better (OWN): `NAV_HOME` becomes a no-op that returns 1.
5. **The status bar (clock, battery, Wi-Fi, BT, volume digits) is the player's pixels**: `fr1`
   rows 0-29, copied by the launcher (`launcher.inc.c:700-729`, `852-860`) and by every built-in app
   (cat. 3, row 3.19). The battery "%" is repainted by the shim (`hibymod_disp.c:266-322`).
   → COMPD draws the status bar into `frames[1]` rows 0-29 (black background, white glyphs, the
   same layout `ocr_volume` expects), or OWN: a shell-drawn status bar.
6. **All audio comes from `hiby_player`.** Lists go through `L` (8 callers). Play/pause/next/prev
   is a fake key press on the button evdev nodes (`playctl.inc.c:77-92`, 11 call groups). Now
   Playing state is the shim's `np_open[]`/`pcm_*` (`nowplaying.inc.c:403-477`).
   → PLAYERD: an engine, a queue, transport commands (add a `T`ransport op instead of key injection),
   and the same `np_*`/`pcm_*`/`vu_*` fields in `hm_state`.
7. **Volume: the wheel is applied by the player.** The shell does not grab `sa-ring-keys`
   (`hibyshell.c:2298-2305`). The level comes from `st->vol_now/vol_max` (shim `vol_publish`,
   `hibymod_disp.c:3013-3026`). The default indicator is HiBy's own `volume.dlg` strip
   (`vol_ui = 0`, `hibyshell.c:1118-1196`).
   → PLAYERD applies wheel steps and publishes `vol_now/vol_max`. OWN: force `vol_ui = 1` (ByOS pill).
8. **Power and screen behaviour is the player's**: short power press = screen off/on, auto-lock
   (`bklon`/`bkltime`; the shell sends `player_poke` SYN events to postpone it,
   `hibyshell.c:259-265`), long press = power off at the end of HiBy's countdown (`pwrpop.inc.c:1-9`),
   sleep timer, idle power-off, brightness restore on wake (`power.inc.c:116-117`), low-battery
   notice (`dlgpop.inc.c:184-189`).
   → new power manager (PLAYERD or a small `byos-powerd`) and KERNEL (backlight, poweroff).
9. **The music library is the player's SQLite DB** `/usr/data/usrlocal_media.db`, read through
   `hibymix` (`music.inc.c:12,34`) and rebuilt by the player's scanner via `U`
   (`sysset.inc.c:683-713`).
   → PLAYERD: own scanner and DB with the same schema, or a new `hibymix` backend, and answer `U`.
10. **The fonts are firmware files** `/usr/resource/fonts/{default.otf,msyh.ttf,Korean.ttf,Thai.ttf}`
    (`text.inc.c:15-18,39`). Without `default.otf`, `font_ok = 0` and no text is drawn.
    → ROOTFS ships fonts (licence check needed; `/usr/data/hibymod/fast/` is searched first).

Also important: Wi-Fi/BT power, USB mode and AirPlay/DLNA are all `S` settings that the player
carries out through `sys_server`, `brcm_patchram` and the gadget scripts (cat. 4 and 5).

---

## 1. `'R'` (and `'H'`) releases that expect a stock screen

`cmd()` is at `hibyshell.c:72-76`. In the shim, `'R'` means "stop composing and show the player's
frame (`frames[1]`) again" (`hibymod_disp.c:794-801`, `851-865`). The pattern
`if (!launcher_resume()) cmd('R')` depends on item 2 above: today `'R'` there means "the player
is not on its home yet, show whatever it shows".

| # | Location | Function | When | What it expects on screen today | Standalone needs |
|---|----------|----------|------|----------------------------------|------------------|
| 1.1 | hibyshell.c:895 | `sheet_open_drag` | bottom swipe set to "Player" (`G.bottom_home/bottom_app == GA_PLAYER`), `NAV_TO_PLANE` ok | **stock Now Playing** (is_plane) stays on screen | OWN: open `np_app_run` (nowui) instead; drop `NAV_TO_PLANE` |
| 1.2 | hibyshell.c:903 | `sheet_open_drag` | no music / nav failed, launcher not resumable | the stock screen it came from (`img_under` copied into `fr1`) | OWN: back to launcher (COMPD home) |
| 1.3 | hibyshell.c:912 | `sheet_open_drag` | drag cancelled | previous stock screen (after `NAV_BACK` undid the swipe) | DEAD (with 1.1 replaced) |
| 1.4 | hibyshell.c:957 | `sheet_close` | close drag cancelled; Now Playing re-opened by swipe | stock Now Playing again | DEAD |
| 1.5 | hibyshell.c:973 | `sheet_close` | stock NP closed down, not home | the stock page under NP (`NAV_BACK`) | DEAD |
| 1.6 | hibyshell.c:1310 | `hud_end` | volume pill was over a stock screen (`hud_cap`) | that stock screen, live again | COMPD: nothing to release (shell always owns panel); path becomes DEAD |
| 1.7 | hibyshell.c:1617 | `plane_home_drag` | up-swipe on stock NP done but `is_home` false | stock screen | COMPD fake home / OWN |
| 1.8 | hibyshell.c:1628 | `plane_home_drag` | up-swipe on stock NP cancelled | stock Now Playing | DEAD |
| 1.9 | hibyshell.c:2200 | `hiby_modal_tick` | `is_hiby_modal(fr1/visible)` true (confirm.dlg / volume_long_time_high.dlg) | **stock modal dialog** owns screen and touches | DEAD (no stock dialogs); OWN sheets already exist (ss_alert, dlgpop) |
| 1.10 | hibyshell.c:2312 | `main` start-up | a crashed shell left capture/hold | the player's current frame | COMPD: start in a clean state; harmless |
| 1.11 | hibyshell.c:2427 | main loop | back from Tidal/Qobuz on "Stream media" page, home not reached | stock intermediate page | DEAD |
| 1.12 | launcher.inc.c:929 | `launcher_leave` | player changed screen by itself (main loop 2399) or HiBy modal (2199) | whatever the player shows (its own navigation, dialogs, Tidal…) | COMPD must never trigger it (keep `fr1` = home); otherwise DEAD |
| 1.13 | launcher_touch.inc.c:373 | `launch_app_body` (generic path 335-376) | opening a stock app: only `ACT_STREAM` (Tidal, Qobuz) are live; `ACT_TAP`/`ACT_PLANE` have no entry in `apps[]` (launcher.inc.c:34-54) | **Tidal / Qobuz stock apps** (`stream_orig = 1`) | DEAD (remove the tidal/qobuz icons) or OWN streaming apps (none today) |
| 1.14 | music.inc.c:1490 | `mu_open_stock` | Music > "Biblioteca de HiBy" (`M_HIBY`, 1577) | **stock Music app library** | DEAD (remove the row) |
| 1.15 | sysset.inc.c:633 | `ss_open_hiby_editor` | Sound > EQ/MSEB/PEQ fallback (`nav_hiby_*`, 637-639), reached from sound_ed.inc.c:918, 996 when the shim has no v10 (`se_unsup`) | **stock MSEB (row 110) / Graphic EQ (190) / PEQ (270)** editors inside stock Music > gear > Play | DEAD: own editors (sound_ed.inc.c); PLAYERD must answer `getv/setv` so `se_unsup` stays 0 |
| 1.16 | store.inc.c:127 (`'H'`) and :190 (`'R'`) | `run_ext_app` | external `.hpk` app runs on `/dev/fb0`; `'H'` freezes the player's presenting thread; `'R'` unfreezes, then `launcher_enter_ex(1)` | the player keeps not presenting while the app draws; afterwards the player's frame resumes and gets captured | COMPD: `'H'` = stop composing/presenting (let the app own fb0); `'R'` = resume composing |
| 1.17 | sync.inc.c:340 | `sy_release` | ByOS Sync alert shown over a stock screen (`sy_cap`) | that stock screen | DEAD (sy_grab never captures) |
| 1.18 | syspop.inc.c:50 | `sp_finish` | system card was over a stock screen (`sp_cap`) | that stock screen | DEAD (`sp_cap` path) |
| 1.19 | dlgpop.inc.c:180 | `hd_popup_needed` | the shim froze the panel for a watched `.dlg` but no matching dialog appeared | stock screen given back | DEAD |
| 1.20 | hibykb.inc.c:175 | `hk_session` | T9 thread could not start | stock T9 screen | DEAD |
| 1.21 | hibykb.inc.c:217 | `hk_session` | ByOS keyboard over HiBy T9 closed with Home key; `NAV_HOME` + `launcher_resume` failed | stock screen | DEAD |
| 1.22 | hibykb.inc.c:218 | `hk_session` | ByOS keyboard over HiBy T9 closed | **stock Tidal/Qobuz/login/password page** with what was typed | DEAD (no stock T9) |
| 1.23 | gestures.inc.c:102 | `player_from_edge` | edge drag to own Now Playing cancelled over a stock screen | stock screen | DEAD (launcher branch stays) |
| 1.24 | gestures.inc.c:104 | `player_from_edge` | `under_copy` alloc failed | stock screen | DEAD |
| 1.25 | gestures.inc.c:107 | `player_from_edge` | own NP closed "to home" from a stock screen; `NAV_HOME`, resume failed | stock screen | COMPD fake home |
| 1.26 | gestures.inc.c:108 | `player_from_edge` | own NP closed back to the stock screen | stock screen under | DEAD |
| 1.27 | gestures.inc.c:346 | `app_switch_gesture_body` | multitasking → "where you were" (`SW_APP`) | the **stock app** card | DEAD (only stock apps reach this; own apps have `own_home_gesture`) |
| 1.28 | gestures.inc.c:350 | idem | `SW_HOME`, `NAV_HOME`, resume failed | stock screen | COMPD fake home |
| 1.29 | gestures.inc.c:354 | idem | `SW_CLOSED` (close the stock app), resume failed | stock screen | COMPD fake home |
| 1.30 | gestures.inc.c:361 | idem | `SW_PLAYER` (own NP) then resume failed | stock screen | COMPD fake home |
| 1.31 | gestures.inc.c:373 | idem | fling to home, resume failed | stock screen | COMPD fake home |
| 1.32 | gestures.inc.c:384 | idem | home gesture cancelled | the **stock app** again | DEAD |
| 1.33 | gestures.inc.c:488 | `back_gesture` | back bubble released unarmed over a stock app | stock screen | DEAD |
| 1.34 | gestures.inc.c:501 | `back_gesture` | back done (`NAV_BACK` tapped 22,48) | **previous stock page** (or home) | DEAD (own apps use `app_back_gesture`) |
| 1.35 | cc.inc.c:413 | `cc_open_app` | CC asked to open an app while a stock screen is up; `NAV_HOME`, resume failed | stock screen | COMPD fake home |
| 1.36 | cc.inc.c:529 | `cc_to_player` (own NP branch) | own NP from CC over stock screen; home, resume failed | stock screen | COMPD fake home |
| 1.37 | cc.inc.c:530 | idem | own NP closed, back to stock screen | stock screen under the CC | DEAD |
| 1.38 | cc.inc.c:561 | `cc_to_player` (no `np_card`) | CC → left drag, `NAV_TO_PLANE` | **stock Now Playing** | DEAD (np_card fails only on OOM) |
| 1.39 | cc.inc.c:604 | `panel_up_home` | CC/NP swiped up, `NAV_HOME`, resume failed | stock screen | COMPD fake home |
| 1.40 | cc.inc.c:678 | `cc_from_player` | CC opened from stock NP (right swipe, hibyshell.c:2464) cancelled | stock Now Playing | DEAD |
| 1.41 | cc.inc.c:785 | `cc_close_drag` | CC closed upward over a stock screen, resume failed | stock screen | COMPD fake home |
| 1.42 | cc.inc.c:920 | `cc_session_body` | CC entered from stock NP, NP module tapped | stock Now Playing | DEAD |
| 1.43 | cc.inc.c:980 | `cc_session_body` (out) | CC closed (tap outside) over a stock screen | stock screen under | DEAD (only launcher/in-app branches remain) |
| 1.44 | cc.inc.c:1032 | `plane_up` | up-swipe in the middle of stock NP (hibyshell.c:2463) cancelled | stock Now Playing | DEAD |
| 1.45 | hibyshell.c:1290-1297 / 1306 (`'C'`+`'P'`), syspop.inc.c:87-96, sync.inc.c:326-332, sheet/cc/gesture `'C'` calls | all "freeze a stock screen" captures | before any overlay over a stock screen | the shim freezes `frames[1]` and composes `frames[0]` | COMPD: `'C'` = shell owns panel (always true now); keep the protocol so the code paths still run |

Note: every DEAD row above is DEAD only because the stock pages are gone. The code around them
(gesture recognition, animations) is shared with the launcher/own-app branches, so remove the
stock branch only, not the whole function.

---

## 2. Navigation by synthetic touches and key injection into the player

Touches go through `inj()` (`hibyshell.c:245-250`) to the shim's socket `HM_SOCK` and on to the
player's virtual touch device. The protocol is goodix MT-A: `BTN_TOUCH`, `ABS_MT_TOUCH_MAJOR`
/`WIDTH_MAJOR` 22, `POSITION_X/Y` in screen pixels, `TRACKING_ID 0`, `SYN_MT_REPORT`, `SYN_REPORT`.
The helpers are `inj_contact`/`inj_up`/`inj_tap` (40 ms down) and `inj_swipe` (`266-293`).
Keys are written straight into the physical evdev nodes, which the player also reads.

| # | Location | Injection | Target in the stock UI | Standalone needs |
|---|----------|-----------|------------------------|------------------|
| 2.1 | hibyshell.c:259-265 `player_poke`; called at hibyshell.c:2380, 2442, hibykb.inc.c:212, sync.inc.c:397 | lone `SYN_REPORT` (at most every 2 s) | resets the player's auto-lock idle timer (else the screen goes off after 30 s while using ByOS) | OWN/PLAYERD: own idle timer (`bklon`/`bkltime`) fed by real touches; poke DEAD |
| 2.2 | hibyshell.c:605 `back_to_home` | `inj_tap(80,165)` | "Cancel" of the stock login page (Qobuz without session, `is_stock_login`) | DEAD |
| 2.3 | hibyshell.c:606 | `inj_swipe(2,240 → 230,240)` | HiBy's own left-edge back swipe, when the arrow does nothing | DEAD |
| 2.4 | hibyshell.c:607 | `inj_tap(22,48)` ×≤8 | stock back arrow (top left), until `is_home(fr1)` | DEAD; `NAV_HOME` → immediate success (OWN) |
| 2.5 | hibyshell.c:625, 632 `nav_thread` `NAV_TO_PLANE` | `inj_swipe(300,240 → 30,240)` | swipe left on stock home = stock Now Playing | DEAD |
| 2.6 | hibyshell.c:639 `NAV_BACK` | `inj_tap(22,48)` | stock back arrow | DEAD |
| 2.7 | hibyshell.c:902 `sheet_open_drag` | `inj_tap(22,48)` | leave stock NP after a failed sheet | DEAD |
| 2.8 | hibyshell.c:954 `sheet_close` | `inj_swipe(300,240 → 30,240)` | re-open stock NP after cancelling the close | DEAD |
| 2.9 | hibyshell.c:2425 main loop | `inj_tap(22,48)` | back from "Stream media" intermediate page | DEAD |
| 2.10 | hibyshell.c:776 `fwd`; main loop 2380 (modal), 2444, 2473-2479; gestures.inc.c:685 (held non-gesture packets); hibykb.inc.c:211 (upper half of T9 screen); syspop.inc.c:151-153 (touch outside a card over HiBy falls through) | real touch packets forwarded unchanged | any stock screen | DEAD: with no stock screens, `launcher_on` or an own app always consumes touches; COMPD may drop socket writes |
| 2.11 | gestures.inc.c:40-44 `open_cc` | `inj_swipe(160,3 → 160,330)` | stock Control Centre pull-down | DEAD (declared at hibyshell.c:490, no caller) |
| 2.12 | launcher_touch.inc.c:93 `open_stock_play_nav` | `inj_tap(116,425)` | stock Music icon on the stock home | DEAD (with 1.15) |
| 2.13 | launcher_touch.inc.c:100 | `inj_tap(22,48)` ×≤4 | back inside stock Music until the gear (284-308, 36-60) is bright | DEAD |
| 2.14 | launcher_touch.inc.c:102 | `inj_tap(296,48)` | gear → stock "Play" list | DEAD |
| 2.15 | launcher_touch.inc.c:109 | `inj_tap(160, nav_stock_row)` ×≤2 | Play list row 110 MSEB / 190 Graphic EQ / 270 PEQ | DEAD |
| 2.16 | launcher_touch.inc.c:133 `open_app_nav` (`ACT_TAP`/`ACT_MUSIC`) | `inj_tap(ap->ax, ap->ay)` | only "music" (116,425) is reachable (from `mu_open_stock`); settings (202,425) and books (117,74) coords in `apps[]` are unused | DEAD |
| 2.17 | launcher_touch.inc.c:135 (`ACT_STREAM`) | `inj_tap(319,479)` | hidden "Stream media" icon on the themed stock home | DEAD |
| 2.18 | launcher_touch.inc.c:144, 155 | `inj_tap(84,140)` Tidal / `inj_tap(236,140)` Qobuz (retry after 4 s) | tiles on "Stream media" | DEAD |
| 2.19 | launcher_touch.inc.c:160 (`ACT_PLANE`) | `inj_swipe(300,240 → 30,240)` | stock NP; no app uses `ACT_PLANE` | DEAD |
| 2.20 | launcher_touch.inc.c:390 | `inj_tap(22,48)` | back after a failed stock-app open | DEAD |
| 2.21 | dlgpop.inc.c:195 | `inj_tap(160,230)` | "OK" of `song_nosupport.dlg` when the radio stream ends (`ra_end_kind`) | PLAYERD: report end-of-stream as a state, not a dialog |
| 2.22 | dlgpop.inc.c:400 `hd_popup_tap` (table `hd_defs`, 31-40) | left/right button: `confirm.dlg` (80,448)/(240,448); `power_save_shutdown_timer.dlg` (240,448) "power off" / (80,448) "keep on"; `output_select.dlg` (80,448)/(240,448); `song_nosupport.dlg` (160,230) | the stock dialog's own buttons | PLAYERD events + OWN sheets (the dlgpop drawing code can stay, the source must change) |
| 2.23 | hibykb.inc.c:77 `hk_tap` ← `hk_set_mode` 81-87, `hk_type` 119, `hk_thread` 135-136 | T9 taps: mode keys (32,258) digits, (32,386) symbols, (32,322) letters, (288,322) shift; letters/digits/symbols at HK_LET/HK_DIG/HK_SYM (42-50); backspace (288,258); enter (288,418) | HiBy's T9 keyboard (Tidal, Qobuz, passwords) | DEAD (`hk_session` only starts on `is_hiby_kb`) |
| 2.24 | playctl.inc.c:43-92 `pc_open_for`/`pc_key` | `EV_KEY` press+release (80 ms) written into the first non-virtual `/dev/input/event0..15` that has the key: `KEY_PLAYPAUSE` 164 / `KEY_NEXTSONG` 163 ("jz adc keyboard"), `KEY_PREVIOUSSONG` 165 ("md-gpio-keys") | the player's hardware-button handler | PLAYERD: transport op (toggle/play/pause/next/prev) on its own channel; key injection DEAD |
| 2.25 | cc.inc.c:429-440 `cc_pc_th` | `pc_toggle_or_replay` / `pc_prev` / `pc_next` | CC Now Playing module | PLAYERD transport |
| 2.26 | nowui.inc.c:172 `nu_key_thread` | prev / toggle_or_replay / next | own Now Playing buttons | PLAYERD transport |
| 2.27 | widgets.inc.c:2059 `wg_pc_th` | prev / toggle_or_replay / next | Now Playing widget | PLAYERD transport |
| 2.28 | music.inc.c:1828-1829 | `pc_next`, `pc_toggle_or_replay` | Music mini player | PLAYERD transport |
| 2.29 | books_ab.inc.c:1735, 2250 | `pc_toggle` | audiobook resume / mini play-pause | PLAYERD transport |
| 2.30 | buds.inc.c:126, 129 | `pc_toggle` | pause when an earbud comes out, resume when it goes back in | PLAYERD transport (pause/play, not toggle) |
| 2.31 | podcast.inc.c:295, 299, 569 | `pc_toggle` | podcast play/pause | PLAYERD transport |
| 2.32 | ytmusic_net.inc.c:958 | `pc_toggle` | YT Music play/pause | PLAYERD transport |
| 2.33 | radio.inc.c:498, 513 | `pc_pause` (= toggle if `np_get` says playing, playctl.inc.c:102-107) | silence before switching/stopping the radio stream file | PLAYERD: explicit `pause`/`stop` |
| 2.34 | playctl.inc.c:185-197 `pc_toggle_or_replay` | `pc_toggle`, or `L` with the last path if the queue ended | stock engine stays stopped at end of queue | PLAYERD: play from a stopped queue end |
| 2.35 | store.inc.c:68-81 `player_pause` | `KEY_PLAYPAUSE` into every node named "jz adc keyboard" (event0-7) | pause music before an `.hpk` app with `stop_player` | PLAYERD `pause` |
| 2.36 | store.inc.c:42-65 `app_touch_create` | `/dev/uinput` "hibymod-app-ts" (bus virtual, abs max 319/479) | not the player: the touch device for external apps | KERNEL/ROOTFS: `CONFIG_INPUT_UINPUT` |
| 2.37 | hibyctl.c:2-6, 53, 654 | CLI `tap/hold/swipe` to `$HIBYCTL_TS` (default `/dev/input/event1`), `key CODE` to event0 | dev tool driving the player | DEAD for the product; keep as a dev tool (event numbers will differ) |
| 2.38 | hibyplay.c:4, 155-156 | CLI `toggle/play/pause/next/prev` → `pc_*` | dev tool | follows 2.24 |

The shell also builds synthetic touches for itself (`fake_pkt`, `hibyshell.c:691-714`, the fake
home gesture used by the CC inside an app). These never reach the player, so nothing changes.

---

## 3. Pixel scraping of stock frames and shim-filled telemetry

`fr1` = `frames[1]`, the player's last frame, written by the shim between odd/even `fr1_seq`
(`fr1_copy`, `hibyshell.c:82-94`). Everything here reads either pixels the player drew or fields
the shim fills from inside the player.

| # | Location | What it reads / does | Stock dependency | Standalone needs |
|---|----------|----------------------|------------------|------------------|
| 3.1 | hibyshell.c:316-337 `load_home_sig`; 351-360 `is_home` | 3-8 points (x y r g b tol) from `ASSETS/mirror.sig` (boot-id gated `mirror.next.sig`) or `home.sig` | the stock home showing the theme's `launcher/mirror.png` | COMPD: the "home" frame it puts in `fr1` must match `st->sig` (or OWN: skip the test) |
| 3.2 | is_home callers: hibyshell.c:603, 611, 902, 1440, 1633, 2399, 2416, 2426, 2430; launcher_touch.inc.c:54, 94, 150, 152, 390; gestures.inc.c:491, 498; music.inc.c:1303 | "is the player on its home?" | as above | see items 2-4 of the summary |
| 3.3 | hibyshell.c:339-350 `is_home_below` (used 2398) | the signature without the points under the volume strip | HiBy volume dialog covering the top | DEAD with vol_ui = 1 |
| 3.4 | hibyshell.c:2330-2338 + launcher.inc.c:897-919 `home_publish`/`launcher_park_publish`; shim `home_substitute` hibymod_disp.c:187-200 | shell writes its launcher image to `HM_HOME` and the signature to `st->sig/nsig`, `home_sub_on = 1`; the shim pastes the launcher over any player frame that matches and bumps `home_hits` | the stock home being drawn by the player | COMPD: on `'R'` present `HM_HOME` (with status bar) and bump `home_hits`; that alone makes 2405-2408 enter the launcher instantly |
| 3.5 | launcher.inc.c:145-183, 933-974 `mirror_save`/`mirror_sig_write`; hibyshell.c:1790-1801 `first_setup_tick` | renders the launcher to `theme/litegui/theme3/launcher/mirror.png` so the **stock** home looks like ByOS; writes `mirror.next.sig`; on a clean install reboots once (watchdog) so HiBy loads it | the player loads mirror.png only at boot | DEAD. Side note: `mirror_save` calls `drop_pages(img_sheet)` (947) **before** `mirror_sig_write(img_sheet)` (969/972). The signature is then sampled from zeroed pages. Not checked on the device, but it looks like a bug in today's build |
| 3.6 | hibyshell.c:362-367 `has_statusbar` | ≥12 bright px in (286-318, 8-22) = battery icon | player's status bar | COMPD draws the same bar, or the callers (3.7-3.11, 3.13, cc.inc.c:297, 634) need OWN rewrites |
| 3.7 | hibyshell.c:369-376 `is_plane`; used 627, 634, 902, 956, 1435, 2447; launcher_touch.inc.c:160 | no status bar + white play button at (140/180,440),(160,420/460) | stock Now Playing | DEAD |
| 3.8 | hibyshell.c:381-392 `is_hiby_modal`; `hiby_modal_tick` 2191-2212; dlgpop `hd_sig` sig 1 | Cancel 0x18E3 at (12/20, 424/452), OK 0x04FE at (308/300, 424/452), black body | stock confirm.dlg family | DEAD |
| 3.9 | hibyshell.c:395-401 `is_cc`; gestures.inc.c:663, hibyshell.c:1435 | grab handle at y 460 | stock Control Centre | DEAD |
| 3.10 | hibyshell.c:405-416 `is_stock_login`; used 605 | input boxes + T9 marks 0x0001 | stock login page | DEAD |
| 3.11 | launcher_touch.inc.c:41-47 `is_stream_page`; used 141, 150-157, gestures.inc.c:491, hibyshell.c:2418, 2430 | grey tiles / black icons | stock "Stream media" page | DEAD |
| 3.12 | launcher_touch.inc.c:64-89 `fr1_bright`, `is_hiby_list_page`, `nav_still_until` | gear brightness, Play list cards at y 110/190/270 | stock Music / Play pages | DEAD |
| 3.13 | hibykb.inc.c:14-40 `is_hiby_kb`, `hk_mode_of`; 160-167 `hk_redraw` (fr1 rows 0-225); main loop hibyshell.c:2417 | HiBy keyboard background 0x18E4 / theme marks 0x0001; mode label at (160,258) | stock T9 | DEAD |
| 3.14 | hibyshell.c:810-815 `same_page` (gestures.inc.c:491) | before/after frames to detect "back did nothing" | stock navigation | DEAD |
| 3.15 | hibyshell.c:1508-1554 `ocr_volume` (+ digits.h, `TOPBAR_VOL_X0/X1`); used 1043, 1363, vollimit.inc.c:96 | OCR of the volume digits in the status bar | player-drawn digits | DEAD once `vol_now` is always set (PLAYERD); keep as fallback only if COMPD draws digits |
| 3.16 | hm_shared.h:88-90 `vol_now/vol_max`; shim `vol_publish` hibymod_disp.c:3010-3026 (settings +0x23c/+0x238); read at hibyshell.c:1034-1041, vollimit.inc.c:96, 128, 140, dacamp.inc.c:894-895 | live volume and max (+1 coded) | player settings struct | PLAYERD publishes `vol_now/vol_max` |
| 3.17 | hibyshell.c:1042-1049 `read_volume` fallback | `/usr/data/user.ini` int32 at offset 16 | player's saved settings | DEAD (PLAYERD) |
| 3.18 | hibyshell.c:1118-1196 `vol_ui`, `vs_visible`, `vs_overlay*`, `hud_overlay` (VS_X 10, VS_Y 30, 300×38); launcher.inc.c:847; hibyshell.c:1358, 1394, 2398-2399 | copies HiBy's `volume.dlg` strip from `fr1` onto ByOS screens; with vol_ui 0 the pill is not drawn at all on HiBy screens | stock volume dialog | OWN: `vol_ui = 1` permanently (pill); strip code DEAD |
| 3.19 | status bar copied from `fr1` rows 0-29: launcher.inc.c:700-729 (`sb_source`, `compose_statusbar_on`), 852-860 (`launcher_statusbar`, main loop 2400); books.inc.c:361, 647, 908; books_ab.inc.c:1650; buds.inc.c:1340; dacamp.inc.c:1040, 1099; files.inc.c:132, 443, 494; freemusic.inc.c:1505; keyboard.inc.c:1580; lyrics.inc.c:81; sound_ed.inc.c:152; tageditor.inc.c:335; wireless.inc.c:1195, 1230; sysset.inc.c:820; music.inc.c:1301-1318 (`mu_statusbar`); cc.inc.c:297; store.inc.c:126, 194 | clock, battery, Wi-Fi, BT, volume glyphs drawn by `hiby_player`; `statusbar_tint` (hibyshell.c:177-204) re-tints "black bar with light icons"; `buds_sb_draw` adds the earbud battery | player status bar | **COMPD** draws the bar into `frames[1]` rows 0-29 at ~1 Hz (black, white glyphs, battery "%" right-aligned as `sb_fix` does) — or OWN `statusbar_draw()` and replace every copy |
| 3.20 | shim hibymod_disp.c:266-322 `sb_fix` ("%" right-aligned, reads `/sys/class/power_supply/battery/capacity`), 324-360 `sb_bolt` (charging bolt) | fixes the player's battery glyph | player status bar + theme `topbar\batt\` transparent digits | COMPD (as part of 3.19) |
| 3.21 | ps_def `clock24` (sysset.inc.c:44) | 12/24 h of the status bar clock (no UI row, sysset.inc.c:774-776) | player draws the clock | COMPD/OWN clock format |
| 3.22 | hm_shared.h:35-36 `vlog`; shim `note_view` hibymod_disp.c:1149-1162; dlgpop.inc.c:148-160 `hd_poll` | names of `.view/.dlg` files the player opened | player UI files | DEAD |
| 3.23 | hm_shared.h:106-113 `dlg_watch`/`dlg_pend_ms`/`dlg_holds`; dlgpop.inc.c:49-63 `hd_init` writes "\|confirm.dlg\|power_save_shutdown_timer.dlg\|output_select.dlg\|notice.dlg\|song_nosupport.dlg\|data_dealing.dlg\|shutdown_timer.dlg\|" | the shim freezes the panel when the player opens one of these | stock dialogs | DEAD; the meanings move to PLAYERD events (see 3.24) |
| 3.24 | dlgpop.inc.c:31-40 `hd_defs`, 70-120 `hd_sig`/`hd_lift` (lifts HiBy's white text into the sheet), 184-189 low battery, 232-264 texts | 8 HiBy dialogs drawn as ByOS sheets: confirm (generic yes/no from the player), power_save_shutdown_timer (idle power-off countdown), output_select (line-out confirmation), notice (toast text), song_nosupport (unplayable file), data_dealing ("working…"), shutdown_timer (sleep-timer countdown), notice_second (low battery / power off) | player-generated events | PLAYERD events: `idle_poweroff_countdown`, `sleep_countdown`, `unplayable(path)`, `busy`; OWN low-battery monitor (sysfs capacity); line-out confirm already OWN (`ssa_lineout`) |
| 3.25 | dlgpop.inc.c:139-146 `hd_batt_now` | `/sys/class/power_supply/battery/{capacity,status}` | kernel | KERNEL (fine); the trigger (`notice_second.dlg`) must become OWN |
| 3.26 | hm_shared.h:94-97 `lib_scan/lib_scan_seq`; shim `lu_monitor` hibymod_disp.c:3078-3094 (word 0x93bed8); libpop.inc.c:17-38; main loop hibyshell.c:2399 | library-scan in progress | player scanner | PLAYERD publishes the scan state |
| 3.27 | hm_shared.h:57-84 `np_magic/np_open[8]/pcm_*`; nowplaying.inc.c:403-477 `np_from_shim` | audio files the player opened, PCM frames written, rate/bits/ch, paused, drops, seeks, `start_ms` | shim hooks inside the player (open/lseek/PCM ioctls) | PLAYERD fills the same fields (or a cleaner `np_now` record: path, pos, dur, state) |
| 3.28 | nowplaying.inc.c:79-100 `np_find_pid`, 389-399 `np_fd_alive`, 482-518 `np_from_proc` | `/proc/<hiby_player>/cmdline`, `/fd`, `/fdinfo` | player process | DEAD (PLAYERD) |
| 3.29 | nowplaying.inc.c:521-552 `np_from_userini` | `/usr/data/user.ini` UTF-16 last track at 0x28 | player settings file | PLAYERD "last track" |
| 3.30 | hibyshell.c:977-1012 `music_session` → `music_on` (2357-2359) | `hiby_player` pid + an open `/dev/snd/pcm*` fd | player process | PLAYERD state (`pcm_open`) |
| 3.31 | dacamp.inc.c:900-929, 1142 | `pcm_open/pcm_last_ms/pcm_paused/pcm_rate/pcm_fmt/pcm_bits`, `vu_req_ms/vu_l/vu_r/vu_ms/vu_dsd` (hm_shared.h:114-119) | shim PCM tap inside the player (USB DAC mode output) | PLAYERD (or the USB-audio bridge) fills them |
| 3.32 | hibyshell.c:588-598 `settle`, `cap_frames`, `st->frames`; launcher_touch.inc.c:50-58, 79-89 | waits for the player to finish drawing after an injected action | player frames | DEAD with cat. 2 |
| 3.33 | hibyshell.c:1425-1441 `update_overlay` | caches the stock home as `img_cache_home`, clears the overlay | stock home | DEAD (overlay over HiBy already removed, 1436-1439) |
| 3.34 | hibyshell.c:845-849, 920-921, 1572-1573, gestures.inc.c:298-299, 462-463, cc.inc.c:619-620, 1026-1027 | restore `ov_under` so the chevron/home bar is not in the snapshot | shim overlay layer on player frames | COMPD keeps `ov_*` semantics or DEAD (only over stock screens) |
| 3.35 | hibyshell.c:1284-1307 `hud_frame` (`hud_cap`, `hud_base`) | freezes a stock screen and composes the pill over it | stock screens | DEAD branch |
| 3.36 | syspop.inc.c:61-101 `sp_start` (`sp_cap`), 33-44; sync.inc.c:321-344 | freeze a HiBy screen for a system card / Sync alert | stock screens | DEAD branch |
| 3.37 | launcher_touch.inc.c:165-186 `app_cache` (`ASSETS/cache/<id>.raw`), gestures.inc.c:592 | snapshot of a stock app for the zoom/multitask card | stock apps | DEAD |
| 3.38 | launcher.inc.c:187-196 `corners_push` → `st->corner_r` | the shim rounds the screen corners on every frame | shim compositor | COMPD applies `corner_r` |
| 3.39 | hm_shared.h:43-45, many `st->shell_beat++` | heartbeat; the shim kills a stalled shell | shim watchdog | COMPD watchdog (summary item 1) |
| 3.40 | hibyshell.c:1364 `same_pans`, `comp_*` (hm_shared.h:91-102) | diagnostics only | shim | COMPD may fill them or leave 0 |

---

## 4. Player commands `L`, `S`, `Q`, `U`

All four are one byte on `HM_FIFO`, with a request file renamed into place and a response file.
The shim dispatches them at hibymod_disp.c:820-823.

### 4a. `L` — play a list (`/tmp/hibymod_playreq` → `/tmp/hibymod_playres`)

Request (`playctl.inc.c:129-156`, shim spec hibymod_disp.c:1819-1821):
```
HMPL1
id=N
index=I                      # entry to start from
[title=...]                  # one line
[mode=0..3]                  # 0 in order, 1 repeat track, 2 shuffle, 3 repeat list (persistent player setting); 0xff/absent = keep
[unscanned=1]                # accept files not in MEDIA_TABLE
[pos=MS]                     # start position in the first track (unit "SIN VERIFICAR" in playctl.inc.c:17)
[check=1] | [drop=1] | [list=RUTA_DE_LISTA]   # check signatures / drop our tables / play an existing MANAGER_TABLE list
f=PATH                       # one per line, Linux (/usr/data/mnt/sd_0/...) or player (a:\...), optional "CUE|path"
```
Response: `id=N rc=R rows=M index=I slot=S ms=T msg` (`pc_list_poll`, playctl.inc.c:220-234).
The shim builds `list_tb_7701/7702` in the player's SQLite DB and calls the stock `play_index`.
`pc_free_mem` (playctl.inc.c:162-174) drops caches first if MemFree < 4.6 MB.

| # | Location | Use | Standalone needs |
|---|----------|-----|------------------|
| 4.1 | playctl.inc.c:129-156, 175-180 | `pc_list_write`/`pc_list_send` (the format above) | PLAYERD: same request/response (keep `HMPL1`) |
| 4.2 | music.inc.c:1434-1453 `mu_play` | library tracks (`a:\...` paths), index, shuffle → mode 2 else 0, title | PLAYERD queue + DB paths |
| 4.3 | books_ab.inc.c:1789 | audiobook chapters, `PC_UNSCANNED`, mode 0, `pos=` resume | PLAYERD (pos must really be ms) |
| 4.4 | podcast.inc.c:31 | one episode, unscanned, `pos=` | PLAYERD |
| 4.5 | radio.inc.c:449-456 | the growing stream file written by `hibynet radio`, unscanned, mode untouched (0xff); `pc_list_wait` 5 s | PLAYERD must read a file that is still being written (hibynet_radio.inc.c:40-41 watches the reader's fdinfo) — or PLAYERD plays the stream itself |
| 4.6 | freemusic.inc.c:850 | Vinyl album (cache/SD files), unscanned, 0xff | PLAYERD |
| 4.7 | ytmusic_net.inc.c:631 | YT Music queue (cached M4A), unscanned, `ym_qs.mode` | PLAYERD |
| 4.8 | playctl.inc.c:185-197 `pc_toggle_or_replay` | replay the last known track when the queue ended | PLAYERD |
| 4.9 | hibyplay.c:6-10, 93-96 | CLI `list`, `listpath RUTA N`, `listpath check|drop` | PLAYERD (`list=` semantics need a DB of named lists; `check/drop` may become no-ops) |

### 4b. `S` — player settings (`/tmp/hibymod_setreq` → `/tmp/hibymod_setres`)

Request (`hibyset.inc.c:66-88`): `HMSET1 / id= / op=check|list|get|set|getv|setv / key= / val= / [force=1] / [vals=a,b,c]`.
Response: `id=N rc=R key=K val=V ms=T msg` plus extra `k=v` lines (list) or `vals=` (getv)
(`hibyset.inc.c:94-112`; shim `st_serve` hibymod_disp.c:2478-2529).
Shell clients: `hs_get/hs_set/hs_set_force/hs_list` (hibyset.inc.c:127-197). The queue thread
`ps_thread` (sysset.inc.c:70-125) sends at most 4 writes/s. Direct calls: wireless.inc.c:272, 281,
559; ccbt.inc.c:13; ccair.inc.c:43; cfgsync.inc.c:250, 254; sound_ed.inc.c:615. `hs_ini_get`
(hibyset.inc.c:154-176) and `ps_load_ini` (sysset.inc.c:143-156) read the saved values straight
from `/usr/data/user.ini` at the offsets below.

Flags in the shim table (hibymod_disp.c:2199-2270): LOCK = refused when greyed out; CONF1/CONFX =
`force=1` needed; POST = player UI message after set; OPT = optional per firmware; RO = read only.

| # | Key | Shim id / range / flags | user.ini off | Where the shell uses it | What for | Standalone needs |
|---|-----|------------------------|-------------|------------------------|----------|------------------|
| 4.10 | op `check` | — | — | hibysetctl.c:51 | firmware signatures | PLAYERD: always ok |
| 4.11 | op `list` | — | — | sysset.inc.c:82 (`ps_refresh`), wireless.inc.c:281 | every value at once | PLAYERD |
| 4.12 | `bt` | 0x23, 0-1 | 0x394 | sysset.inc.c:319, 362, 480; wireless.inc.c:559-564; ccbt.inc.c:13, 19; ccair.inc.c:43 | Bluetooth power (the player calls sys_server; chip firmware reload, 20 s timeout hibyset.inc.c:55-58) | PLAYERD `bt` → own bluez power (`bluetoothctl power`, `brcm_patchram` in ROOTFS) |
| 4.13 | `wifi` | 0x33, 0-1 | 0x3c8 | sysset.inc.c:121, 318, 362, 474, 495; wireless.inc.c:397-402; ccair.inc.c:45, 53 | Wi-Fi power | PLAYERD `wifi` → ROOTFS wpa_supplicant/driver up/down |
| 4.14 | `dlna` | 0x35, 0-1, POST (msg 0x12e/0x12f) | 0x3d0 | sysset.inc.c:362, 497; hibyshell.c:1931-1939 | DLNA renderer (dmrd) | PLAYERD (or drop the feature) |
| 4.15 | `airplay` | 0x34, 0-1, POST (0x130/0x131) | 0x3cc | sysset.inc.c:362, 496; hibyshell.c:1931-1937 | AirPlay (shairport) | PLAYERD (or drop) |
| 4.16 | `hibylink` | 0x2f, 0-1 | 0x3b4 | sysset.inc.c:362, 499; wireless.inc.c rows | HiBy Link server inside the player | DEAD (stock protocol) |
| 4.17 | `gain` | 0x15, 0-1, LOCK | 0x24c | cc.inc.c:183, 964; dacamp.inc.c:930, 957; sysset.inc.c:363, 410, 651; cfgsync CF_SND | ES9219 output gain low/high | PLAYERD `gain` → codec mixer (ROOTFS alsa control, unsure of name) |
| 4.18 | `mseb` | 0x3f, 0-1, MSEB (speed 100 %, no MQA) | 0x420 | cc.inc.c:184, 966; sound_ed.inc.c:863-889; sysset.inc.c:169, 363, 410, 643, 649; cfgsync | HiBy MSEB DSP on/off | PLAYERD DSP (MSEB is a HiBy algorithm: no source; replace or DEAD) |
| 4.19 | `lineout` | 0x2d, 0-1, LOCK+CONF1 | 0x280 | cc.inc.c:963; dacamp.inc.c:930, 956; sysset.inc.c:121, 375-380, 410, 651-652; vollimit.inc.c:60, 93, 142 | fixed-level line out | PLAYERD `lineout` (codec route + fixed volume) |
| 4.20 | `usbmode` | 0x08, 0-1 (ini 0-2), CONFX | 0x274 | sysset.inc.c:320, 382-387, 508-509; dacamp.inc.c:909-910, 997, 1001, 1020; cc.inc.c:168 (`hs_ini_get`) | USB DAC (0) / storage (1) (/ dock 2 in ini) | KERNEL/ROOTFS gadget (configfs UAC2 / mass storage) + PLAYERD or a `byos-usbd` |
| 4.21 | `balance` | 0x14, −10..10, LOCK | 0x254 | sysset.inc.c:363, 410, 653; cfgsync | L/R balance | PLAYERD DSP |
| 4.22 | `gapless` | 0x1b, 0-1 | 0x234 | sysset.inc.c:121, 365-369, 411, 656; cfgsync | gapless (excludes fade) | PLAYERD |
| 4.23 | `fade` | 0x32, 0-1 | 0x3c4 | sysset.inc.c:121, 370-374, 411, 656; cfgsync | fade in/out | PLAYERD |
| 4.24 | `filter` | 0x21, 0-1, LOCK | 0x3c0 | only cfgsync CF_SND (cfgsync.inc.c:44, 254); not `PS_FILTER` anywhere else | player's own filter flag (unsure what it maps to; the DAC filter UI uses amixer, 5.25) | PLAYERD or DEAD (confirm meaning first) |
| 4.25 | `sleep` | 0x09, 0-1 | 0x270 | cc.inc.c:186, 970; sysset.inc.c:341-349, 936, 1006 | sleep timer on | PLAYERD/powerd sleep timer |
| 4.26 | `sleepmin` | 0x0a, 5-120 | 0x0c | cc.inc.c:202; sysset.inc.c:341, 348 | minutes | PLAYERD/powerd |
| 4.27 | `playmode` | 0x1a, 0-3 | 0x250 | nowui.inc.c:421-433; sysset.inc.c:363, 655; cfgsync | order / repeat one / shuffle / repeat list | PLAYERD queue mode |
| 4.28 | `volume` | 0x11, 0-255 (≤ volmax), VOLUME (HiBy Link setVolume) | 0x23c | vollimit.inc.c:145 (`vl_wheel_tick`, when the wheel did not move the player) | absolute volume | PLAYERD volume (wheel in PLAYERD) |
| 4.29 | `volmax` | 0x10, 1-100, OPT (writable since v9) | 0x238 | sysset.inc.c:565, 666-667; vollimit.inc.c:58-68 | EU safe-volume cap 50/100 | PLAYERD |
| 4.30 | `speed` | 0x65, RO | 0x710 | sound_ed.inc.c:863; sysset.inc.c:649 | MSEB precondition (needs 100 %) | PLAYERD (or drop with MSEB) |
| 4.31 | `bright` | (not in st_opt: always `-ENOENT`/unsup) | 0x18 | sysset.inc.c:117, 353-360, 538; settings_app.inc.c:1066 | saved brightness for the player's wake-up | OWN/powerd: own persisted brightness + sysfs (5.15) |
| 4.32 | `bklon` | 0x0e, 0-1, OPT | 0x3d4 | sysset.inc.c:343, 352, 530-531 | auto-lock on | OWN/powerd idle blank |
| 4.33 | `bkltime` | 0x0f, 10-120 s, OPT | 0x10 | sysset.inc.c:343, 352, 531 | auto-lock delay | OWN/powerd |
| 4.34 | `idle` | 0x0b, 0-1, OPT | 0x26c | sysset.inc.c:342, 351, 1007 | power off when idle | powerd |
| 4.35 | `idlemin` | 0x0c, 1-10, OPT | 0x14 | sysset.inc.c:342, 351, 1007 | idle minutes | powerd |
| 4.36 | `update` | 0x07, 0-1, OPT | 0x20 | sysset.inc.c:363, 719-720 | library auto-scan on SD insert | PLAYERD scanner |
| 4.37 | `eq` | 0x39, 0-1, OPT | 0x3e4 | cc.inc.c:185, 968; sound_ed.inc.c:834, 838, 850; sysset.inc.c:557, 592; cfgsync | graphic EQ on | PLAYERD DSP |
| 4.38 | `eqpreset` | 0x18, 0-9, OPT+EQAPPLY | 0x268 | sound_ed.inc.c:805-856; sysset.inc.c:553, 557, 592; cfgsync | EQ style (0 custom … 9 flat) | PLAYERD |
| 4.39 | `resume` | 0x1e, 0-2, OPT | 0x24 | sysset.inc.c:557, 573 | resume at boot (no / track / position) | PLAYERD |
| 4.40 | `replaygain` | 0x30, 0-2, OPT | 0x3b8 | sysset.inc.c:557, 574; cfgsync | ReplayGain off/track/album | PLAYERD |
| 4.41 | `folderskip` | 0x22, 0-1, OPT | 0x390 | sysset.inc.c:557, 575 | continue into next folder | PLAYERD |
| 4.42 | `albumskip` | 0x3b, 0-1, OPT | 0x410 | sysset.inc.c:558, 576 | continue into next album | PLAYERD |
| 4.43 | `bootvolmode` | 0x13, 0-1, OPT | 0x244 | sysset.inc.c:558, 584-586 | boot volume: last / fixed | PLAYERD |
| 4.44 | `bootvol` | 0x12, 0-100, OPT | 0x240 | sysset.inc.c:563-567, 587 | fixed boot volume | PLAYERD |
| 4.45 | `lockkeys` | 0x06, 0-1, OPT | 0x264 | sysset.inc.c:559, 1009 | playback buttons with the screen off | PLAYERD (it owns the buttons) |
| 4.46 | `lockvol` | 0x5b, 0-1, OPT+INV | 0x6e8 | sysset.inc.c:562, 1010 | wheel with the screen off | PLAYERD |
| 4.47 | `inline` | 0x27, 0-1, OPT | 0x388 | sysset.inc.c:558, 577 | wired-remote buttons | PLAYERD + KERNEL (earpods_adc) |
| 4.48 | `led` | 0x44, 0-1, OPT | 0x458 | sysset.inc.c:533, 558 | status LED | KERNEL/ROOTFS LED sysfs (path unknown) via powerd |
| 4.49 | `mqadetect` | 0x6e, 0-1, OPT | 0x734 | sysset.inc.c:558, 722 | MQA detection | PLAYERD or DEAD (MQA decoder is HiBy's) |
| 4.50 | `clock24` | 0x7c, 0-1, OPT | 0x784 | ps_def only (sysset.inc.c:44), no UI row | status bar 12/24 h | COMPD/OWN (3.21) |
| 4.51 | `msebrange` | 0x40, 40/80/200, OPT | 0x424 | sound_ed.inc.c:881 | MSEB slider range | PLAYERD or DEAD |
| 4.52 | `peqon` | 0x8d, 0-1, OPT+PEQ | 0x8c4 | autoeq.inc.c:330; sound_ed.inc.c:931, 962; sysset.inc.c:644; cfgsync | parametric EQ on (loads `none.peq`) | PLAYERD DSP |
| 4.53 | `volwarn` | 0x77, 0-1, OPT | 0x758 | vollimit.inc.c:62-64, 144 | disarm HiBy's own EU loud-volume block | DEAD (ByOS limit only) |
| 4.54 | vector `eqbands` (getv/setv) | 10×10 tenths of dB (set: 10 custom) | — (`/data/eq.ini`) | sound_ed.inc.c:656, 682, 854; cfgsync.inc.c:247-250 | custom EQ curve | PLAYERD |
| 4.55 | vector `msebv` | 10 values 0..range (+range, preset) | — | sound_ed.inc.c:662, 683, 923, 1004 (probe: "does the shim have the editors?") | MSEB fine tuning | PLAYERD or DEAD |
| 4.56 | vector `peq` (setv only) | 51 values (preamp + 10×{fc,q,gain,type,on}) | — (`/data/peq/none.peq`) | sound_ed.inc.c:672 | PEQ bands | PLAYERD |
| 4.57 | `lang` (not an S key) | — | 0x08 (`hs_ini_tab`) | i18n.inc.c:32-38 `lang_system`; launcher.inc.c:233-238, 242, 869 | "follow the system language" = the player's language | OWN: own system-language setting (launcher.conf `lang`) |
| 4.58 | hibysetctl.c:1-73 | CLI `check/list/get/set/getv/setv/raw` | — | dev tool | PLAYERD-compatible tool |

### 4c. `Q` — position, queue, volume (`/tmp/hibymod_qreq` → `/tmp/hibymod_qres`)

Request (`playctl.inc.c:310-334`): `HMQ1 / id= / op= / [ms=] [val=] [path=] [dup=1] [unscanned=1] [reshuffle=1] [rebuild=1]`.
Response: `id rc op pos dur state index count val max ms msg` (state 0 paused, 1 playing, 2 stopped).
Shim spec hibymod_disp.c:2560-2586, dispatch 2930-2960.
**No built-in app sends `Q` today.** `pc_seek/pc_queue_*/pc_position/pc_volume_*/pc_q_pump` are
defined in playctl.inc.c:363-454 but only `hibyplay.c` calls them (checked by grep).

| # | Op | Shim meaning | Caller | Standalone needs |
|---|----|--------------|--------|------------------|
| 4.59 | `pos` | position/duration/state as the stock progress bar computes them (cue-aware) | hibyplay.c:119, 126 | PLAYERD (and the shell should use it in nowui instead of PCM-frame counting) |
| 4.60 | `seek` (`ms=`) | `seek_locked(ms)` | hibyplay.c:129 | PLAYERD (nowui has no seek today) |
| 4.61 | `next` (`path=`) | insert after the current track (own list only, or `rebuild=1`) | hibyplay.c:143 | PLAYERD "play next" |
| 4.62 | `append` (`path=`) | append to the queue | hibyplay.c:143 | PLAYERD |
| 4.63 | `vol` (`val=`) | absolute volume via setVolume, max 1 write / 50 ms | hibyplay.c:131 | PLAYERD |
| 4.64 | `volget` | value + max (line out noted) | hibyplay.c:132 | PLAYERD |
| 4.65 | `check` | signatures | hibyplay.c:120 | PLAYERD (always ok) |

### 4d. `U` — rescan the stock library (response in `/tmp/hibymod_libscan`)

| # | Location | Use | Stock dependency | Standalone needs |
|---|----------|-----|------------------|------------------|
| 4.66 | sysset.inc.c:683-694 `lib_post` (`unlink(LIB_RES); cmd('U')`, waits ≤2.5 s for `posted/busy/nosd/nosig`), called by `act_rescan` 695-704 (Settings > Music library > "Update now") and `lib_auto_tick` 706-713 (every 10 s from `guard_tick`, if `/usr/data/hibymod/rescan_pending` exists, launcher idle 30 s, not playing) | trigger a scan | shim posts UI message 0x125 (hibymod_disp.c:3028-3073); the scan **stops the music and empties the queue**; progress via `lib_scan` (3.26) | PLAYERD scanner: same responses, then `done`/`timeout` |
| 4.67 | `rescan_pending` writers: freemusic.inc.c:951 (Vinyl download done), books_abcore.inc.c:1348 (new audiobook chapter) | ask for an auto-rescan | stock DB only sees scanned files | PLAYERD: index on write (inotify) or keep the flag |

---

## 5. Other stock dependencies

| # | Location | What | Stock dependency | Standalone needs |
|---|----------|------|------------------|------------------|
| 5.1 | hibyshell.c:2267-2291 | maps `HM_STATE` (waits 60 s for magic, needs `input_mode != 0`), `HM_FRAMES`, opens `HM_FIFO`, connects `HM_SOCK`; exits on failure | shim inside `hiby_player` | **COMPD** (summary item 1) |
| 5.2 | hibyshell.c:1652-1664 `open_touch`, 2297 `EVIOCGRAB`, 676-684 `touch_resync` | `/dev/input/event0..15` named **"goodix-ts"**, not `BUS_VIRTUAL`; raw `ABS_MT_POSITION_X/Y` used as screen pixels 0-319 × 0-479; MT-A protocol (SYN_MT_REPORT, BTN_TOUCH); comments: finger reaches only y≈34-39 at the top (`G_TOP 48`, hibyshell.c:1446) and rarely x<6 or x>313 (`BK_EDGE`, gestures.inc.c:506-510) | stock kernel goodix driver | KERNEL: same driver name and the same coordinate space (or a mapping layer); `SYN_DROPPED` handled |
| 5.3 | hibyshell.c:2298-2305; read at 728-733 and 2369-2374 | **"sa-ring-keys"** (O_NONBLOCK, not grabbed): `KEY_LEFT`/`KEY_RIGHT` = volume wheel; the shell only shows the indicator; the player applies the step | stock player handles the wheel | PLAYERD applies volume (or the shell, then `S volume`); KERNEL same device |
| 5.4 | pwrpop.inc.c:14-36 | first `/dev/input/event0..7` whose name contains **"gpio-keys"** (md-gpio-keys, "event0 on the R3 II"): `KEY_POWER` down > 350 ms shows "Powering off 3-2-1"; the player actually powers off; release cancels both | player's power-key handling | powerd/OWN: short press = screen toggle; long press = `poweroff` after the countdown; KERNEL: poweroff that does not "reboot = power off" (5.19) |
| 5.5 | playctl.inc.c:8-10, 43-64; store.inc.c:72-74 | **"jz adc keyboard"** (KEY_PLAYPAUSE 164, KEY_NEXTSONG 163), **"md-gpio-keys"** (KEY_PREVIOUSSONG 165), "earpods_adc" (inline remote, per comment) | player reads these buttons | PLAYERD reads the buttons (respecting `lockkeys`, `inline`) |
| 5.6 | store.inc.c:136 | `HM_KEYS=/dev/input/event3` hard-coded for external apps | stock event numbering | ROOTFS/OWN: look up by name |
| 5.7 | hibyshell.c:977-1012 (`music_session`), nowplaying.inc.c:79-100, hibynet_radio.inc.c:328-356 (comm "system_main_thr"/"hiby_player", `HIBYRADIO_PLAYER`) | finds the player process by cmdline/comm | `hiby_player` | PLAYERD (comm "byos-playerd"); update hibynet's reader check |
| 5.8 | hibyshell.c:1821-1830 `guard_rules`, 1849-1852 `player_oom_adj`, 1973-1980; sysset.inc.c:965-973 (`mm_rss_of("system_main_thr")`, Memory page "Player") | oom_score_adj −900/−500 and the memory page for the player; coordination with `hibyguard` (started at hibyshell.c:2260-2264; not read here — unsure what else it assumes) | `hiby_player`/`system_main_thr` names, `sys_server`, `bluealsa` | OWN: rename rules to byos-playerd/compd; review hibyguard.c separately |
| 5.9 | hibyshell.c:1902-1940 `svc_demand_tick` | kills `shairport`/`dmrd` when AirPlay/DLNA are off (reads `ps_v`/user.ini) | the player starts these daemons | PLAYERD owns them (or DEAD) |
| 5.10 | `/usr/data/user.ini` readers: hibyset.inc.c:164-176; sysset.inc.c:143-156; hibyshell.c:1046-1049; i18n.inc.c:32-38; nowplaying.inc.c:521-552; cfgsync.inc.c:401, 425-427 (backup export); sound_ed.inc.c:451 | binary image of the player's settings struct (offsets in 4b) | player settings file | PLAYERD settings store (keep `user.ini` layout only if useful; otherwise replace `hs_ini_get`/`ps_load_ini` with a PLAYERD `list`) |
| 5.11 | settings_app.inc.c:688-780 (`cfg_get`/`cfg_set`, `audio_sync`, `apply_volwarn/tfdb/tfimg`, `act_reboot`); vollimit.inc.c:73; sysset.inc.c:213-218; hibytag_db.inc.c:119; hibysync.c:87, 1028-1040 | `/usr/resource/config.json` and `/usr/data/hibymod/override/config.json` (mounted over it by `hiby_player.sh`; reboot needed): `vol_warn_enable`, `tf_music_db_enable`, `tf_image_cache_enable`, `"version"` (stock firmware version shown in About) | stock firmware config + boot script | PLAYERD config (DB/covers on SD); About shows the ByOS rootfs version; DEAD for `vol_warn_enable` |
| 5.12 | music.inc.c:12, 33-34; hibymix.c:19, 40; hibytag.c:2254; hibytag_db.inc.c:18; hibysync.c:1039-1040 | `/usr/data/usrlocal_media.db` (MEDIA_TABLE, HISTORY_TABLE…) read via `hibymix`, tag edits written into it, synced by hibysync; SD copy when `tf_music_db_enable` | the player's library DB and scanner | PLAYERD DB (same schema keeps hibymix/hibytag/hibysync working) |
| 5.13 | sound_ed.inc.c:445-451 | `/usr/data/eq.ini`, `/usr/data/peq/none.peq` (the shim comments say `/data/...`; both names point to the same place on stock; check on the new rootfs) | stock EQ/PEQ files | PLAYERD files (same format or new) |
| 5.14 | hibyshell.c:1123-1127, 1198-1222 (`volume.dlg`), 1226-1258 (`music_update.dlg`, `notice_second.dlg` in layout/ and litegui/); launcher.inc.c:152, 935 (`launcher/mirror.png`) | rewrites stock theme files under `/usr/data/hibymod/theme/...` to hide/show HiBy dialogs | player's theme | DEAD |
| 5.15 | text.inc.c:14-18, 39; books_core.inc.c:20 | fonts `default.otf` (required), `msyh.ttf`, `Korean.ttf`, `Thai.ttf` from `/usr/data/hibymod/fast/` then `/usr/resource/fonts/`; `/usr/resource/unicode/gb18030_unicode_tbl.bin` (GBK TXT books) | stock firmware resources | **ROOTFS** (licensing to check; or free fonts) |
| 5.16 | power.inc.c:18 `BL_PATH` `/sys/class/backlight/backlight_pwm0/brightness`; users cc.inc.c:205, 737; sysset.inc.c:358, 538; settings_app.inc.c:1066; vollimit.inc.c:139; dacamp.inc.c:906; power.inc.c:56-63, 117 | brightness 2-101 written directly; the player rewrites it on wake (pw_tick re-caps Save mode every 5 s) | player owns backlight on/off and restore | KERNEL same sysfs; powerd/OWN owns screen on/off + restore |
| 5.17 | power.inc.c:19-20, 35, 67-118; dlgpop.inc.c:141-142; ota_net.inc.c:850-851 | `/sys/class/power_supply/axp_battery/charger` (charging cut), `usb/online`, `battery/capacity`, `battery/status` | stock AXP2101/CW2015 drivers | KERNEL same paths |
| 5.18 | power.inc.c:128-171 | LCD clock via `/dev/mem` LPCDR 0x10000064; `LCD_CLOCK_CHANGES 0` | — | DEAD (disabled); KERNEL if ever revived |
| 5.19 | hibyshell.c:1777-1788 `sys_restart` (`/dev/watchdog`, "reboot here powers OFF"); ota.inc.c:178 and settings_app.inc.c:779 use `/sbin/reboot` | restart | stock reboot behaviour | KERNEL/ROOTFS: a real reboot; then unify |
| 5.20 | hibyshell.c:2252; power.inc.c:59, 63; playctl.inc.c:171-173; hibyshell.c:2075 | `/proc/sys/vm/overcommit_memory=1`, `dirty_expire_centisecs`, `drop_caches` | stock kernel tunables (hibymod_tune.sh) | KERNEL/ROOTFS sysctl |
| 5.21 | hibyshell.c:1742-1770 `wifi_tcpack_off` | private DHD ioctl `tcpack_suppress` on wlan0 | stock cywdhd driver bug | KERNEL (fix in driver config) or keep |
| 5.22 | hibyshell.c:2214-2241 `sd_return_tick`; ota_net.inc.c:846, 1107; ota.inc.c:4 | `/usr/bin/hibyos_install.sh late/install`, `/data/.hibymod_noinstall` | stock-rootfs installer hook | ROOTFS: new updater (A/B or package) |
| 5.23 | sysset.inc.c:193; settings_app.inc.c:577; ota_net.inc.c:848, 888; ota.inc.c:73 | `/usr/bin/hibymod status` (version), `hibymod reinstall --yes` (recovery flashes `r3ii_2025.upt` from SD root; official `.upt` choice, ota.inc.c:6-11, 29-75) | stock recovery + `.upt` format | ROOTFS: own version file + own recovery/flash path; "install official firmware" = keep only if the bootloader allows |
| 5.24 | ota.inc.c:177 | `exit(0)` to restart the interface; "`hiby_player.sh` relaunches it" | stock boot script supervises the shell | ROOTFS init/supervisor restarts hibyshell |
| 5.25 | settings_app.inc.c:703-725, 762-768; dacamp.inc.c:937-944; cfgsync.inc.c:251-253 | `amixer -c 0 cset name="Digital Filter"` (ES9219, 7 shapes with the patched module, else 2) + `audio.conf` | patched stock codec driver | KERNEL: same ALSA control |
| 5.26 | dacamp.inc.c:866-883, 966-1003 | `/sys/class/udc/*/state`, `/sys/class/android_usb/android0/state`, `/sys/kernel/config/usb_gadget/android0/UDC` (unbind/bind), `killall adbd`, removes `ffs.adb`, `/usr/bin/hibymod_adb.sh usb`, `/data/.hibymod_adbmode`; then `S usbmode` | stock gadget layout + the player switching to UAC | KERNEL/ROOTFS gadget (UAC2 + ADB) under one owner; PLAYERD/usbd |
| 5.27 | settings_app.inc.c:473-474, 536-537, 570; wireless.inc.c:1340-1341 | ADB mode files `/data/.hibymod_adbmode`, `.hibymod_adbwifi`, script `hibymod_adb.sh`, `/tmp/hibymod/adb_wifi_ip` | stock rootfs scripts | ROOTFS (carry the script) |
| 5.28 | wireless.inc.c:7-18, 30, 203, 365-367 | wpa_supplicant control socket `/var/run/wpa_supplicant/wlan0`, `SAVE_CONFIG` to `/data/wpa_supplicant.conf`; on connect **`sys_server` runs `udhcpc` and notifies the player**; `/etc/resolv.conf` | stock `sys_server` daemon | ROOTFS: wpa_supplicant + own DHCP on `CTRL-EVENT-CONNECTED` (sys_server gone) |
| 5.29 | wireless.inc.c:15-18, 31-32, 525, 585, 610-611, 657-659; widgets.inc.c:147-160; sysset.inc.c:208-211 | bluez 5.54 via `dbus-send`, `bluetoothctl scan on`, **HiBy's `bt-agent`** (NoInputNoOutput, PIN 0000) for pairing, `/data/bt_lastused.txt` (sys_server reconnects at boot), `/usr/data/bt_macaddr.txt`, `/sys/class/bluetooth/hci0/address`; audio over `bluealsa` | stock BT stack scripts | ROOTFS: bluez + agent + bluealsa + boot reconnect (PLAYERD routes audio) |
| 5.30 | sysset.inc.c:756-767, 907-920 | `/usr/data/localtime`, `/etc/localtime`, `/etc/timezone`; `settimeofday` + `hwclock -w --utc` | stock time setup | ROOTFS (hwclock, tzdata) |
| 5.31 | vollimit.inc.c:1-121 | EU limit through `volmax`; disarms the player's `volwarn` and `vol_warn_enable` | player volume logic | PLAYERD cap; disarm parts DEAD |
| 5.32 | settings rows backed by player behaviour: sleep timer (cc.inc.c:969-973, sysset.inc.c:346-350), idle power-off (351), auto-lock (352), resume/bootvol/lockkeys/lockvol/inline/led/mqadetect (cat. 4) | the shell only stores the setting; the player does the work | `hiby_player` | powerd/PLAYERD implement each behaviour |
| 5.33 | hibyshell.c:2186-2212 `hiby_modal_tick` + main loop 2375-2383 | while a HiBy modal is up, every touch goes to the player | stock dialogs | DEAD |
| 5.34 | hibyshell.c:2405-2432 (main loop, `!launcher_on` branch) | stock home idle → launcher; `is_hiby_kb` → `hk_session`; stream page skip | stock UI flow | COMPD fake home; rest DEAD |
| 5.35 | hibyshell.c:2440-2480 (main loop touch path when not in launcher) | edge gestures over stock screens; Now Playing swipes (`plane` 2447-2475) | stock screens | DEAD (the shell is always in launcher or an own app) |
| 5.36 | gestures.inc.c:648-695 `edge_dispatch` (`guard` strip 654 "panel antiguo", `is_cc` 663) | keeps HiBy's own pull-down panel from firing | stock top panel | DEAD guard; keep the dispatcher for own apps if reused |
| 5.37 | hibynet_radio.inc.c:40-41, 57, 328-356, 378-392 (helper `hibynet`, not the shell) | radio relies on the **player** opening and reading the growing stream file; err=`player` if it does not open it in 20 s | `hiby_player` reader | PLAYERD reads growing files (or streams directly) |
| 5.38 | ytmusic.inc.c:3, podcast.inc.c:8, 53, books_ab.inc.c:12, freemusic.inc.c:22 | "playback through the stock engine" (L + key toggles) | `hiby_player` | PLAYERD (same calls) |
| 5.39 | nowplaying.inc.c:102-107 `np_norm`; shim `pl_hpath` hibymod_disp.c:1909-1922; lu_kick 3063-3066 | `/data/mnt/sd_0` ≡ `/usr/data/mnt/sd_0`, `a:\`/`b:\` drive letters, SD mount check | stock mount layout and path style | ROOTFS mount at `/usr/data/mnt/sd_0` (+ `/data` alias); PLAYERD accepts Linux paths |
| 5.40 | hibyshell.c:2309-2313 | `/tmp/hibyos_boot_stop`, `/tmp/hibyos_boot` handshake with `hibyboot` | ByOS boot animation (own, not stock) | ROOTFS init order (keep) |
| 5.41 | hibyshell.c:45, 2169-2170 | `ASSETS=/usr/data/hibymod/shell`, rejuvenate via `execv(.../hibyshell)` | ByOS layout on the stock data partition | ROOTFS keeps the path (or `-D` it) |
| 5.42 | cc.inc.c:168 `cc_usb_dac_on`; ccbt.inc.c:19; ccair.inc.c:53 | CC tile states from `hs_ini_get` (user.ini) | player settings file | PLAYERD `list` |
| 5.43 | widgets.inc.c:176, 313 | listening stats and "HiBy library" counts via `hibymix stats` | stock DB | PLAYERD DB (5.12) |
| 5.44 | hibyctl.c:53, 257, 318, 654 | dev tool: `/tmp/hibymod_disp` FIFO tests, `/dev/input/event1` touch, `event0` key | shim + stock event numbers | dev tool only |

---

## Notes for the next tasks

- The cheapest route that keeps the shell untouched: COMPD (a) creates `hm_state`/frames/FIFO/socket,
  (b) keeps `frames[1]` = launcher image + its own status bar, so `is_home(fr1)` is always true,
  `has_statusbar` and `ocr_volume` still work, and every `if (!launcher_resume()) cmd('R')` succeeds,
  (c) answers `'R'` by bumping `home_hits`. Even with that, `NAV_HOME` still spends one
  `settle()`, and `NAV_BACK`/`NAV_TO_PLANE`/`NAV_APP` "succeed" wrongly on a static frame
  (`NAV_BACK` checks `cap_frames` changed, hibyshell.c:641). The stock-only branches in cat. 1/2
  should be removed (OWN) rather than emulated.
- Default settings to flip for standalone: `vol_ui = 1` (pill), remove `tidal`/`qobuz` from
  `apps[]`/`lconf_default` (launcher.inc.c:43-44, 137-138), remove Music's "Biblioteca de HiBy" row
  and the "Open HiBy editor" rows (`se_unsup` fallbacks), `G.bottom_* != GA_PLAYER` or make
  `sheet_open_drag` open nowui.
- Not covered here because they are separate binaries: `hibyguard.c`, `hibysync.c` (it reads
  `config.json` and `usrlocal_media.db`, see 5.11/5.12), `hibymix.c`, `hibytag.c`, `hibynet*.c`,
  `hibybudsd.c`, `hibywall.c`, `hibyboot.c`. They should get a similar pass.
