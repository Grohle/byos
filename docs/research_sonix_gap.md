# Sonix vs ByOS: functions ByOS lacks (2026-12-15)

Sonix ([sonix-os.dev](https://sonix-os.dev), repo `github.com/Tartarus6/sonix-player`) is a GPL-3.0
replacement firmware for the HiBy R3 Pro II and R1. It replaces `hiby_player` with its own player
(`sonix_player`, bluealsa, its own decoders). The owner asked for its **functions, not its UI**.
Only ideas are taken from it: ByOS's licence is not GPL-3.0, so no Sonix code is read or copied.

ByOS's architecture limits what is possible. ByOS runs **on top of `hiby_player`** (shim
`hibymod_disp.so` + shell). Anything that lives inside the audio engine (decoding, DSP between the
decoder and the DAC, the Bluetooth A2DP stack) is HiBy's. It can only be reached through
`hiby_player`'s own settings (the `'S'` settings API, `docs/research_settings_api.md`), or by
replacing the engine (`docs/research_mpd_player.md`, a separate track).

Status: **have**, **partial**, **missing (feasible)**, or **engine** (needs the native engine,
not feasible on top of `hiby_player`). "15-12" marks what this round added.

## Summary

Rows of the full table below:

| Status | Rows |
|---|---:|
| Have (4 of them added 15-12) | 36 |
| Partial | 15 |
| Missing (feasible; 2 in parallel tracks) | 10 |
| Engine only (infeasible on top of `hiby_player`) | 5 |
| Out of scope (games and toys) | 1 |

Partial rows have their missing half in the ranked list.

**Added in this round (15-12):**
- Charge limit (80/85/90 %).
- AutoEq search into the PEQ.
- Play history grouped by day.
- Most played.

Last.fm/ListenBrainz scrobbling and Podcasts are being built in parallel tracks.

### Missing and feasible, ranked by value ÷ effort

| # | Function | Value | Effort | How on ByOS |
|---:|---|---|---|---|
| 1 | Last.fm / ListenBrainz scrobbling | High | M | Parallel track (QR auth, offline queue). History (`history.inc.c`) already applies the same play rule |
| 2 | Podcasts (Podcast Index, RSS, OPML, downloads) | High | L | Parallel track |
| 3 | In-line remote multi-click (1 play/pause, 2 next, 3 previous) and button remapping | High | M | The shell reads every input device (`hibyshell.c`). The headset remote's key codes must be captured on the device first |
| 4 | Per-output volume memory (jack / Bluetooth / line out) | High | M | Volume is the `'S'` `volume` key. The output is known from `PS_LINEOUT`, `buds_status` and the BlueZ scan. Needs device tests: a volume jump on a Bluetooth reconnect is a hearing risk |
| 5 | Playlists: create / rename / reorder / delete in ByOS, `.m3u` export, re-matching moved files | Med-high | M | `hibymix` already writes `.m3u` plus `M3U_TABLE` for mixes. Same path for user lists |
| 6 | Screensaver (album cover / clock / Pictures) instead of the screen going black | Medium | M | The shell owns the panel (compositor). The cost is the backlight, so make it opt-in and time-limited |
| 7 | Wi-Fi transfer: browser file manager | Medium | L | Needs a small HTTP server (none on the device; `hibynet` is a client). ByOS Sync (desktop) covers most of the need |
| 8 | Android remote app (SonixLink-like: library, queue, playback over Wi-Fi/BT) | Medium | L | `hibysync` already has the protocol and pairing for ByOS Desktop. A phone client would reuse it |
| 9 | Volume steps (1–5) per key press | Low-med | S | The shell sees the volume keys (`hud_key`). A step > 1 = extra `'S'` volume writes. Needs a device test of key repeat |
| 10 | Separate sleep timers (music / audiobooks / podcasts) | Low | S | Books has its own player state. A timer per app over `pc_*` |
| 11 | Audiobook speed 0.5–2.0× and 10/30/60 s skip | Medium | M | `'S'` `speed` is read-only today (`hibyset.inc.c`). Seeking has no API (`nowui.inc.c`: "no API to seek"). Needs library work |
| 12 | Quality badges (Lossy / CD / Hi-Res / DSD) in lists | Low | S | `np_info` has rate/bits. List rows would need them from the DB (`hibymix lib`) |
| 13 | Light theme / accent colours / text size | Low-med | L | Every ByOS screen is drawn dark by hand. A palette layer would touch every app |
| 14 | Low-battery warning at 5 % and 1 % | Low | S | `dlgpop.inc.c` already has low/empty battery sheets; add the 5 % / 1 % thresholds |

## Full table

### Scrobbling and online

| Sonix function | ByOS | Where / why |
|---|---|---|
| Last.fm scrobbling (QR sign-in, offline queue) | missing → parallel track | Plays counted by `history.inc.c` with Last.fm's rule (half or 4 min) |
| ListenBrainz (token, offline queue) | missing → parallel track | |
| Tidal (code/QR sign-in, quality levels) | have (HiBy's app) | Launcher `ACT_STREAM`; ByOS keyboard over its T9 (`hibykb.inc.c`) |
| Qobuz | have (HiBy's app) | Same |
| Internet radio (by language/country/genre, favourites, recents, custom list) | have | `radio*.inc.c` (Radio Browser + own stations, recording) |
| Podcasts (Podcast Index, RSS, OPML, downloads) | missing → parallel track | |
| Lyrics: `.lrc`/tags, synced, tap to seek, LRCLIB download | partial | `lyrics.inc.c`, `lrc_core.inc.c` (LRCLIB, synced view). Tap-to-seek: no seek API |
| AutoEq by headphone name | **have (15-12)** | `autoeq.inc.c`: PEQ > Search AutoEq… (real index, ranked, saved as a PEQ preset, applied) |
| Subsonic / Navidrome / Jellyfin | have (ByOS extra) | `freemusic_src.inc.c` (Vinyl app) |

### Library and playback

| Sonix function | ByOS | Where / why |
|---|---|---|
| Folder scan, lists by album/artist/album artist/genre/year | partial | `music.inc.c` (albums, artists, songs, genres; no years / album-artist split). Scanning is HiBy's |
| Favourites | have | HiBy's favourites in Lists (`hibymix playlists`) |
| Most played | **have (15-12)** | Music > Most played (`history.inc.c` + `mu_hist_fill`), counted over the last ~2000 plays |
| Split artists/genres by separator, join albums by folder | missing | HiBy's DB decides. Could be done in `hibymix lib` |
| Formats (FLAC, WAV, MP3, OGG, Opus, M4A/M4B, AAC, WavPack, APE, DSF/DFF, AIFF, CAF), CUE | have (HiBy's decoders) | HiBy's engine; CUE by HiBy |
| Quality badges | missing (feasible) | See rank 12; Now Playing and the wide Control Center already show format/rate |
| Playlists create/rename/reorder/delete, `.m3u` backup/import, re-match moved files | partial | `.m3u` import: HiBy scans them. Mixes are written as `.m3u` (`hibymix`). No ByOS list editor (rank 5) |
| Repeat / shuffle / continuous shuffle / album by album / folder play | partial | `'S'` `playmode` (order, loop track, shuffle, loop list). Files app plays folders |
| Gapless | have | `'S'` `gapless` (Settings > Sound) |
| Fade (1–10 s) | partial | `'S'` `fade` is on/off; HiBy's fixed length |
| ReplayGain off/track/album | have | `sysset.inc.c` (`PS_RGAIN`) |
| Queue view and history by date | partial → **history have (15-12)** | Music > History (grouped by Today / Yesterday / date). Queue editing: no API |
| Remember track/position and per-output volume | partial | Resume: HiBy (`'S'` `resume`). Per-output volume: rank 4 |
| Separate sleep timers | partial | One timer (`PS_SLEEP`, Control Center tile). Rank 10 |
| Audiobooks: m4b/chapters, series/authors, bookmarks, 0.5–2× speed, skip 10/30/60, rewind after pause | partial | Books > Audiobooks (LibriVox, chapters, saved position). Speed/skip: no API (rank 11) |
| EPUB 2/3, bookmarks, Paper/Sepia/Night, vertical Japanese | partial | Books (`books*.inc.c`: EPUB/TXT, Gutenberg). Themes/vertical text: not checked here |
| Game Boy emulator, metronome, Flappy Bird | out of scope | Apps store (`.hpk`) could host them |

### Sound

| Sonix function | ByOS | Where / why |
|---|---|---|
| Graphic EQ 10 bands, presets, saved | have | `sound_ed.inc.c` |
| Parametric EQ 10 bands, APO `.txt` presets, auto preamp | have | `sound_ed.inc.c` (reads AutoEq/APO text, HiBy's ranges) |
| MSEB | have | `sound_ed.inc.c` |
| Soundfield (width) | engine | Not a HiBy setting |
| Crossfeed | engine | Not a HiBy setting |
| Channel balance | have | `'S'` `balance` (±10) |
| Mono audio | engine | Not a HiBy setting |
| DAC digital filters | have | `'S'` `filter`, Control Center, DAC app |
| NOS, DRE, DSD gain compensation | engine | ES9219 registers driven by HiBy's engine; not exposed |
| High gain | have | `'S'` `gain` |
| DSD as DoP / DSD→PCM over BT | have (HiBy) | HiBy's engine |
| USB DAC mode | have | DAC app (`dacamp.inc.c`) |
| USB audio out (external USB DAC) | engine | Not supported by HiBy's R3 II firmware as far as known |
| Line out | have | `'S'` `lineout` + ByOS warning sheet (`dlgpop.inc.c`) |
| Volume limit per output | partial | EU safe-volume limit (`vollimit.inc.c`); per-output: rank 4 |
| Volume steps 1–5 | missing (feasible) | Rank 9 |
| Stock volume curve | have | HiBy's |

### Wireless

| Sonix function | ByOS | Where / why |
|---|---|---|
| Wi-Fi scan/connect/forget/details | have | `wireless.inc.c` |
| Bluetooth pair/connect/rename/forget, codecs, codec colours | have | `wireless.inc.c`, status bar codec pill |
| BT volume sync | have (HiBy) | HiBy's AVRCP |
| Bluetooth receiver (sink) | partial | HiBy has `hiby_bt_input.view`; no ByOS page found |
| AirPods battery / noise modes | have (more brands) | Settings > Headphones (`buds*.inc.c`: Apple, Samsung, Sony, Nothing, Soundcore, …) |
| AirPlay receiver | have | `'S'` `airplay` |
| DLNA renderer | have | `'S'` `dlna` |
| Wi-Fi transfer (browser file manager) | missing (feasible, L) | Rank 7; ByOS Sync covers desktop transfer |
| USB storage | have (HiBy) | |
| Android remote (SonixLink) | missing (feasible, L) | Rank 8 |

### Interface and system

| Sonix function | ByOS | Where / why |
|---|---|---|
| Dark/light theme, accents, dynamic tint, text size, rounded corners | partial | Dark only; wallpapers and tint (`launcher`, widgets) |
| Custom boot logo | have | `hibyboot.c` (ByOS boot animation) |
| Screensaver (cover / pictures) | missing (feasible) | Rank 6 |
| Keyboard QWERTY/T9, many layouts, Japanese input | have | `keyboard.inc.c`, `kb_ime.inc.c` (13 languages, hangul, kana, pinyin) |
| Button remapping, in-line remote clicks | missing (feasible) | Rank 3 |
| Screenshots | partial | `hibyctl shot` (developer). No user button chord |
| Charge limit | **have (15-12)** | Settings > Battery > Charge limit (80/85/90 %, 5-point hysteresis, `power.inc.c`) |
| Standby / auto power-off | have (HiBy) + ByOS sheet | `dlgpop.inc.c` (auto power off) |
| Low-battery warnings 5 % / 1 % | partial | `dlgpop.inc.c` low/empty battery; thresholds = rank 14 |
| 12–14 languages | have | 13 languages, `tests/i18n_test.sh` |
| Control centre, ordered toggles | have | `cc.inc.c` (12 cells, wide player) |
| Developer options (ADB, logs) | have | Settings > Developer |
| Factory reset | have | `sysset.inc.c` |
| Firmware update from SD / internet | have | ByOS OTA (`ota*.inc.c`), Patcher |

## What 15-12 added (details and device tests)

### Charge limit (`src/power.inc.c`, Settings > Battery)

- **Behaviour.** Choices are Off / 80 / 85 / 90 %. With USB power present, charging stops at the
  limit (`axp_battery/charger = 0`, the same knob as "USB only"). It resumes 5 points below
  (`pw_limit_decide`, unit-tested in `tests/sonix_render.sh`).
- **Re-plugs.** The driver re-enables charging 5 s after every re-plug
  (`docs/research_overclock_power.md` §4). The cut is therefore re-asserted 7 s after plugging in
  and every 30 s, like "USB only".
- **Storage.** The setting is the `limit` line of `/usr/data/hibymod/power.conf`.
- **Device test.**
  1. Set 80 %.
  2. Plug in at < 75 %: charging continues.
  3. At 80 %: the log shows `bateria: limite de carga 80 %: carga cortada`, `battery/status` stops saying
     "Charging", and capacity holds.
  4. Re-plug at 80 %: it stays cut after ~7 s.
  5. At 75 %: the log shows `carga reanudada` and charging restarts.
  6. Set Off: charging restarts at once.

### AutoEq search (`src/autoeq.inc.c`, PEQ > Search AutoEq…)

- **Catalogue.** It is AutoEq's `results/INDEX.md` (~850 KB, ~8,800 profiles). `hibynet get`
  downloads it once, to the SD card if one is present, otherwise to `/usr/data/hibymod/cache`.
  It is reused for 30 days and searched line by line, so it is never loaded into memory.
- **Matching.** Matching ignores case and spaces ("hd600" finds "Sennheiser HD 600"). Ranking:
  exact name first, then oratory1990, crinacle, Rtings, then shorter names.
- **Starting query.** The search starts from the connected headphones' model (Settings > Headphones),
  or from the BlueZ device name.
- **Picking a profile.**
  1. `…/Name%20ParametricEQ.txt` is downloaded.
  2. It is read by `sep_read` (clamped to HiBy's ranges: gain ±9 dB, preamp −9..+2 dB).
  3. It is saved as `/usr/data/peq/<name>.peq` and applied.
  4. PEQ is switched on.
- **Off the UI thread.** All network work runs in a thread, and the spinner animates in `se_run`.
- **PC test.** Checked against the real index: "hd600" → Sennheiser HD 600 (oratory1990) first;
  the line parser handles names with parentheses; nonsense finds nothing.
- **Device test.**
  1. With Wi-Fi on, open PEQ > Search AutoEq… and type "HD 600". The first time, "Downloading the
     catalogue" shows for a few seconds; then the results appear.
  2. Tap the first one. A toast says "Applied: Sennheiser HD 600", and the PEQ page shows its
     10 bands with PEQ on.
  3. Listen.
  4. HiBy's own PEQ editor shows the same preset.
  5. With Wi-Fi off and a cached index, the search still works; the download gives "Couldn't
     download the profile".

### History and Most played (`src/history.inc.c`, Music > History / Most played)

- **What counts as a play.** The same rule as Last.fm: the track played at least half its length
  or 4 min, with a 10 s minimum. Repeat-one counts each loop. A skipped track does not count. This
  is unit-tested.
- **Who records it.** `npx_thread` records it (once a second, off the UI).
- **Storage.** `/usr/data/hibymod/history.tsv` (`epoch \t path`), appended once per play and
  trimmed to the last 1500 lines past 2000.
- **History page.** Newest first, grouped by Today / Yesterday / date, with the time on the right.
  Play and Shuffle play the list.
- **Most played page.** Top 100 by count over the stored history, count on the right, plus a
  footnote saying so.
- **Device test.**
  1. Play 3 songs past half their length and skip one early.
  2. Music > History shows the 3 under "Today" with their times.
  3. Most played orders them by count after a repeat.
  4. `history.tsv` has 3 lines.

### Simulations

`bash tests/sonix_render.sh` writes `out/sims/sonix/{es,en,fr}_*.png`. It renders with the
shell's real code: `page_power`, `sep_draw`, `aeq_draw`, `mu_build` and `mu_render`. It runs the
unit checks above and fails on any cut interface text. `SX_ALL=1` checks all 13 languages.
