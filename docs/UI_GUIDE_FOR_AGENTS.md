# Mandatory UI and animation guide (for any agent working on hibymod)

## Goal
Rebuild **the entire** HiBy R3 II interface as a blend of **classic iPod + modern iOS**.
It must behave almost exactly like an iOS clone: gestures, physics, hierarchy and typography.
The goal is not "it works": it is that it **impresses** on three axes at once.

1. **Artistic**: the prototype's proportions (`prototipo/r3-glass.html`), glass, soft shadows, clean typography and nothing that looks "generic" or improvised.
2. **Intuitive**: iOS gestures.
   - Swiping up from the bottom goes home or opens the player.
   - The side edge is "back".
   - A long press leads to edit mode or a context menu.
   - Dragging an icon against the edge changes page.
   - No invented buttons where iOS uses a gesture.
3. **Performance**:
   - A sustained 44 fps, which is the panel's maximum, with no stutter, no flicker and no intermediate screens (grey, black or stock).
   - No frame with half-drawn content.
   - Bounded memory.

## The "gauntlet" loop (no task is closed without it)
Every animation or screen goes through this loop **until it is impressive**, not until it "looks fine":

1. **Record every real frame**: `hibyctl rec MS /usr/data/hibymod/rX.bin N`. Never in `/tmp`, which lives in RAM.
2. **Review it**: `tools/recsheet.py rX.bin rX.png` builds the contact sheet with the ms between frames. Anything over 30 ms is shown in red.
3. **Look for**:
   - half-drawn or flickering frames;
   - wrong content (stale cached images, stock screens);
   - position jumps;
   - gaps longer than 30 ms;
   - intermediate states that iOS would not show.
4. **Measure the shell's CPU and memory** (`t/shellstat.sh`). Always build with hardware floating point (`musleabihf`; soft-float is 14x slower).
5. **Fix and repeat**. It is only done when the frame sheet is flawless **and** it has been tested with a finger on the device.
6. **Compare with real iOS**: curves (cubic ease-out or spring), durations (250–350 ms), 1:1 finger tracking and release velocity.

## The engines (use these, do not write another one)
| What | Where | Use |
|---|---|---|
| Springs, rubber band, list inertia | `src/motion.inc.c` | `struct spr`: `spr_make(x, to, response, damping)`, `spr_tick(&s, dt, eps)`; `mo_dt(&last)` is the time that really passed, so a late frame never changes the path. `rb_give()`: how much something gives when it is pulled past its end. `struct fling` (`fl_*`): a list |
| A finger on a page with a list | `src/scrollbar.inc.c` | `ls_touch()`: 1:1 tracking, press state after 70 ms, bounce at both ends, a tap on the status bar to the top, back, home, long press. `sb_draw()`: the scroll indicator. Every list goes through it |
| Clear glass | `src/glass.inc.c` | `glass_blur()` once per opening, then `glass_shadow()` and `glass_pane()` per frame. White text needs a dark enough zone: measure it (`lu_lumz()`) and change the tint or the ink, never trust the wallpaper |
| Alerts, menus, work card, toast | `src/alert.inc.c` | `ss_alert()`, `al_ask()`, `action_sheet()`, `progress_card()`, `toast()` (the app does nothing: `present()` draws it), `toast_done()` |
| Notices of the system | `src/syspop.inc.c` | one `struct notice` per kind; never a window of its own |
| App windows, home gesture, app switcher | `src/window.inc.c`, `src/deck.inc.c` | `app_zoom()`, `win_home()`; `win_present()` when the status bar of the frame is already as it must be. An app that opens out of a picture that is not its icon (a widget): put it in `win_src` before `launch_app()` |
| One page over another | `src/gestures.inc.c`, `src/files.inc.c` | `ride_go()`: a page that comes or goes with the finger, from any side. `fs_modal()`: one that asks for one thing and closes, from the bottom. `page_slide(..., fs_slide_frame)`: the next page of an app. In all of them the pages pass under the icons of the status bar, which stay |
| A line of text being written | `src/textfield.inc.c` | `tf_use()` before its page is drawn, `tf_draw()` in it, `tf_touch()` for a finger on it: a long text moves so that the caret is always in view, and the caret goes where the finger is. The bar over it, `le_press()` |
| Volume | `src/volpill.inc.c` | drawn on the frame that is being made, whatever is below |
| Lock screen | `src/lock.inc.c` (state, code), `src/lock_ui.inc.c` (look), `src/lockclock.inc.c` (figures) | the border between them is at the top of `lock.inc.c` |

- **Interruptible**: a finger that comes down is attended in the next frame, whatever is moving; what it lets go
  keeps its speed.
- **Text**: `text_fit()` lowers the size to 13 px before cutting; look at the page in the 13 languages.
- **The status bar belongs to no page.** The clock, the volume and the battery never move, fade or flicker: over anything in
  motion, `win_bars()`/`pgv_*` (`src/window.inc.c`) take them out of the pages and put them back on top, as they are at that
  moment. A page never animates its first `HM_SB_H` rows, and one that stays open redraws them when `sbl_sample()` changes `sbl_gen`.
- **The panel can go off with a finger on it.** The lock screen runs inside `read_pkt()`, and then the loop that had the finger
  gets a made-up end of that touch, with `touch_cut` set (`src/motion.inc.c`): 1, nothing is pressed and nothing moves any more;
  2, the page the finger had grabbed (`GRABBED(on, read_pkt(...))`) is taken back to where it was. A loop that acts when the
  finger lifts looks at it before acting; `TOUCH_GONE()` waits until that finger has left.
- **Rows of the status bar**: `HM_SB_H` (30, R1 33), and `W`, `H`, `YB()`, `YM()`: never 30, 480 or 533.
- **Greys** through `rgb()`, which keeps them neutral: cut to 5-6-5 channel by channel, a dark grey is seen green. For a grey
  that fades in, whole steps of (8, 8, 8); anything between them has a colour.
- **What moves on the home screen** goes in `home_moves()`: the main loop only draws while it says so (the simulator has a
  loop of its own, at the end of `tests/ui_sim.c`: change both).

### What drawing costs on the R3 II (ms; one frame of the panel is 22.6)
Measured with `tests/bench_fx.sh` (`bin/bench_fx` on the player, 2026-12-25):

| | ms | | ms |
|---|---|---|---|
| copy of the screen | 1.3 | pane 288×84 / 136×136 | 1.6 / 2.0 |
| dim or tint it | 2.1–3.2 | shadow of a pane | 0.5 |
| mix two screens (`mix_row`) | 3.2–3.7 | page scaled to 0.97 / 0.62 / 0.40 | 5.6 / 3.3 / 2.1 |
| blur it (`glass_blur`) | 9.4 | lock clock 120 / 260 px, glass | 5.3 / 8.9 |

A blur never fits next to other work in one frame: do it when the thing opens and keep it. Presenting is at
least one more copy.

### On the PC: the whole shell, with a script for the finger
`tests/ui_sim.sh tests/ui/NAME.cmds` compiles every app as it is and plays the script against a simulated panel
(44.3 Hz), touch and clock; `python tests/ui_sim_view.py OUT_DIR` makes the pictures and contact sheets
(`NAME.rec sheet STEP`). `SIM_LANG`, `SIM_MODEL=r1`, `SIM_ASAN=1` (memory checks), `SIM_K=60` (charges roughly
the player's CPU), `SIM_FILES`, `SIM_BUILD` (a build folder of its own, for runs at the same time). The commands
are at the top of `tests/ui_sim.c`: `bar` watches the status bar in every frame, `round` goes to the app switcher and back, and
`cuts` turns the panel off with a finger at every point of a grid (`SIM_CUTS` does it at every shot of any script, and with `SIM_CUTS_TAP=1` the same place is tapped afterwards: that tap has to do what it always does). New behaviour comes with its script in `tests/ui/`, clean under ASAN on both
players. It does not replace the gauntlet on the device.

## Technical rules learned (do not repeat mistakes)
- **ST77903 panel with no memory of its own, continuously scanned out from DDR at 44.3 Hz** (`docs/research_60fps.md`): `FBIOPAN_DISPLAY` only selects the buffer and waits for the end of the frame. Write first, present afterwards; writing into the buffer that is being scanned out flickers. 44.3 fps is the real ceiling (the panel accepts ~50 Hz at most): animations are designed for 44 Hz without jumps, not for 60.
- **Shell shared copy**: protected by a sequence lock (`fr0_seq`, `ov_seq`). A half-drawn image must never be copied.
- **Layers**: they are updated without ever turning them off in between.
- **Partial presents** (`present_rows`) when only one area changes, such as the volume pill or the status bar.
- **Stock home screen detection**: by sampling points of the **wallpaper**, never by icons, which change when pressed.
- **The stock home screen is a mirror of the launcher** (`launcher/mirror.png` with the stock icons made transparent). The library replaces its first frame with the launcher (`home_sub`).
- **Waiting**: only with `read_pkt(&p, ms)`. The heartbeat, the lock screen, the notices, the volume, the toast and the charge limit run in there; a loop with `poll` or a long `msleep` stops them, and the library kills a shell whose heartbeat stands still for 10 s.
- **Volume** is read from the status bar using real HiBy templates (`src/digits.h`), never from `user.ini`, which lags behind.
- **Memory**: the shell uses ~4.5 MB and ~7–11 MB remain free. Large buffers are reused (`img_under`, `img_sheet`, `img_base`, `img_app`) and no new ones are added without measuring.
- **Languages**: the 13 of the HiBy firmware (es, en, fr, de, it, ja, ko, pl, ru, zh-Hans, th, zh-Hant, uk). All new text goes through `tr("literal en español")` (the key is the Spanish literal): add the es/en/fr row to `TR` in `src/i18n.inc.c` and an entry in each `src/lang/<language>.inc.c` (anything missing falls back to English). `bash tests/i18n_test.sh` checks keys, `%s/%d`, glyphs and widths. Long texts (settings footers) are wrapped with `draw_wrapped`, which already knows how to wrap Chinese/Japanese and Thai.

## Remaining scope
- Every HiBy menu redesigned in the house style.
- Tag editor with autocomplete and multi-edit with progress.
- Configurable keyboard (height, number row, ES/EN/FR).
- Radio from a song, visible mixes, wallpapers in `/Pictures`. (Online Music app: done, see
  `docs/YT_MUSIC.md`; it is a package of the App Store on top of a generic interface in the
  shell, and it works without the relay.)
