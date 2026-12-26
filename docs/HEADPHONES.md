# Settings › Headphones ("Ajustes › Auriculares") and the hibybudsd daemon

Native control of Bluetooth headphones on the HiBy R3 II: battery (left / right / case), wear state with auto-pause, noise control, EQ, gestures, touch lock, find, rename, firmware, for AirPods / Beats, Galaxy Buds, Nothing / CMF, Anker Soundcore, Huawei / Honor, OPPO / realme, Bose, Sony (read-only for now), Google Pixel Buds and any Google Fast Pair headset (battery). Sections 10 and 11 cover the brands added from public documentation.

On the HiBy it is a page of **Settings**, between Bluetooth and Streaming. Since 1.2.8 it is only that: there is no icon on the home screen, in the dock or in Apps. Up to 1.2.6 it was also an app with its own icon, and 1.2.7 came without any of it. The user's guide is in [apps/settings](../apps/settings/README.md#headphones).

Status: **builds with zero warnings (MIPS and PC), PC tests pass, runs in the QEMU harness against simulated headphones. With real headphones only the battery and the status bar have been seen.** Everything marked [I] below is our reading of public protocol notes and has to be confirmed by captures (section 8).

Evidence tags: **[V]** verified (rootfs, our tests against the documented layouts, the QEMU harness); **[I]** inferred from public notes; **[D]** to be confirmed on the device / with the owner's headphones.

## 1. Files

| File | What |
|---|---|
| `src/hibybudsd.c` | the daemon: BlueZ watcher, connection manager, sockets (L2CAP / RFCOMM), SDP client, state file, command FIFO, `--fake`, `--list`, `--probe`, `--matrix` |
| `src/buds_core.inc.c` | shared vocabulary: `struct buds_st`, capabilities, state file and command formats, CRC-16/XMODEM, BlueZ dump parser, the brand-module interface (`struct buds_brand`, `struct bud`) |
| `src/buds_apple.inc.c` | Apple / Beats module (AAP over L2CAP) |
| `src/buds_samsung.inc.c` | Samsung module (legacy and new framing over RFCOMM) |
| `src/buds_nothing.inc.c` | Nothing / CMF module (RFCOMM, CRC-16/MODBUS) |
| `src/buds_sony.inc.c` | Sony MDR V1/V2 module, **read-only** unless `HIBYBUDS_SONY_WRITES=1` |
| `src/buds_soundcore.inc.c`, `src/buds_huawei.inc.c`, `src/buds_oppo.inc.c` | Anker Soundcore, Huawei / Honor, OPPO / realme modules (section 10) |
| `src/buds_bose.inc.c` | Bose module (BMAP over RFCOMM, section 11) |
| `src/buds_fastpair.inc.c` | generic fallback: Google Fast Pair Message Stream (battery, model id, firmware) |
| `src/buds_all.inc.c` | brand registry (priority order) + model catalog + matrix generator (single source of truth) |
| `src/buds_sim.inc.c` | simulated headphones (Apple, Samsung, Nothing) for `--fake` and the tests |
| `src/buds.inc.c` | the shell side: the page in Settings, the reader thread, the public API (Control Centre, popup, widget, status bar) |
| `src/lang/buds_tr.inc.c` | texts in the 13 languages |
| `tools/wsl/zbuild_buds.sh` | builds `out/agent_buds/hibybudsd` and `out/agent_buds/hibyshell` |
| `tests/buds_test.c`, `tests/buds_test.sh` | protocol tests, fake-daemon end to end, doc matrix check, translations |
| `tests/buds_i18n_test.c` | the 13 languages (keys, `%s`, glyphs of the firmware font) |
| `tests/buds_render.c`, `tests/buds_render.sh` | PNG frames of every page, the popup and the widget items (5 languages) |
| `tests/buds_vm/*.cmds` | `vmdrive.py` scripts for the QEMU harness |

Edits outside these files:
- `src/hibyshell.c`: the `#include "buds.inc.c"`, `buds_preload()` at the start and the tap on the connection card; `src/i18n.inc.c`: the include and the `budtr_lookup` line;
- `src/sysset.inc.c`: the **Headphones** row of Settings; `src/launcher.inc.c` and `src/settings_app.inc.c`: `SET_BUDS`, Settings opened straight on the page;
- `src/syspop.inc.c`: the connection card over any screen; `src/widgets.inc.c`: the Batteries widget (section 6.3);
- `src/ccair.inc.c`, `src/cc.inc.c`, `src/ccbt.inc.c`: Noise Control and the Bluetooth module of the Control Centre (section 6.6); `src/autoeq.inc.c`: the AutoEq search starts with the name of the connected headphones.

## 2. Architecture

```
 BlueZ (bluetoothd 5.54)                      headphones
   │  D-Bus signals                              ▲  vendor channel on the existing ACL
   ▼                                             │  (L2CAP PSM 0x1001 / RFCOMM channel from SDP)
 dbus-monitor ──► hibybudsd ─────────────────────┘
 dbus-send   ◄──┘   │  brand modules (pure: bytes in → state, command → bytes out)
                    │
   /tmp/hibybuds.state  (text, tmp + rename)    /tmp/hibybuds.evt (1 byte per change)
   /tmp/hibybuds.cmd    (FIFO, one command per line)
                    │
                    ▼
 hibyshell: reader thread (bu_thread) ──► snapshot ──► Settings page, Control Centre, popup, widget
                                     └──► auto-pause (pc_toggle) when a bud leaves the ear
```

**Daemon** (`hibybudsd`, static musl hard-float, about 200 KB, one instance via `flock` on `/tmp/hibybudsd.pid`; it only runs while the player's Bluetooth is on, see below):
- **BlueZ watching:** one `dbus-monitor --system` child filtered to BlueZ `PropertiesChanged` and `ObjectManager` signals. A line that mentions `Connected`, `ServicesResolved`, `Paired`, `Alias` or interfaces added/removed schedules one `GetManagedObjects` (`dbus-send`) 400 ms later. Without signals: one refresh per minute (every 8 s if dbus-monitor cannot run). Idle CPU is zero (poll with long timeouts).
- **Identification** (`identify()` of each brand, in priority order Apple → Samsung → Nothing → Sony → Fast Pair): Modalias (`v004C` Apple, `v0075` Samsung), the service UUID list, the remote name. Paired audio devices that no module claims are listed as "other" (no controls).
- **Connection:** when BlueZ says connected, wait 0.8–2.5 s (A2DP first), then open the vendor channel: L2CAP SEQPACKET PSM 0x1001 for AAP; RFCOMM on the channel found by our own **SDP client** (ServiceSearchAttributeRequest for the UUID128, attribute 0x0004; fallback `sdptool browse`, present on the rootfs [V]). The channel is cached in `/usr/data/hibymod/buds/known.txt` and looked up again after a failed connect. `BT_SECURITY_MEDIUM` (the existing bond).
- **Backoff:** 2 s, 5 s, 15 s, 30 s, 1 min, 5 min; after 6 failures the device shows "Controls not available" until it reconnects. A channel open but silent for 12 s is marked the same way.
- **No inquiry, no scan, no discovery, ever** (A2DP stutter, see section 9).
- **Commands** come from the FIFO; asynchronous jobs (`Device1.Connect` can take 30 s, `Disconnect`, rename = BlueZ `Alias`) run as `dbus-send` children polled in the main loop.
- **Popup event:** `popseq` of a device increases on the first status of a connection, unless the same device dropped less than 30 s before (reconnect blips do not pop up).

**Shell side** (`buds.inc.c`): a detached thread sleeps on the event FIFO (3 s timeout, 0.5 s while a command is pending), re-reads the state file only when it changed (inode / mtime / size), resolves pending commands, raises the popup, runs the auto-pause, nudges the widgets (`wg_fresh`), and restarts the daemon if its pid is gone (at most every 30 s). The UI never blocks: it copies a snapshot only when the generation changes.

**Only with Bluetooth on** (since 1.2.8): with the player's Bluetooth off there is nothing to talk to, so the daemon and its `dbus-monitor` do not run and their memory is free. On every turn (about 3 s) the same thread reads the player's `bt` setting from `user.ini`, without asking the player. After three turns in a row with it off, about 9 s, the shell ends the daemon with SIGTERM (only the pid of the state header, and only if it still is `hibybudsd`), and the daemon ends its `dbus-monitor`; the page then asks to turn Bluetooth on. When Bluetooth is back, the next turn starts the daemon, within about 3 s, and the next connection shows its card as usual. This rule does not apply to the simulated headphones (`ASSETS/hibybuds.fake`).

**Commands are optimistic:** the UI shows the new value at once (an override over the snapshot); the daemon answers `ack=SEQ` when it was sent, or `err=SEQ,CODE` (`-1` not supported, `-2` not connected, `-3` I/O, `-4` out of range, `-5` busy); on error or after 4 s without answer the override disappears (the true value comes back) and a toast explains why.

### 2.1 Brand-module interface (how to add a brand)

```c
struct buds_brand {
    int brand; const char *tag;
    const struct buds_model *(*identify)(const struct bd_dev *d);  /* model or 0; no I/O */
    int transport; uint16_t psm;                                  /* BT_L2CAP + PSM, or BT_RFCOMM */
    const char *(*uuid)(const struct bud *b);                     /* RFCOMM service UUID (SDP) */
    void (*start)(struct bud *b);                                 /* channel open: handshake */
    void (*rx)(struct bud *b, const uint8_t *p, int n);           /* bytes / one L2CAP packet */
    int (*cmd)(struct bud *b, const struct bcmd *c);              /* BE_OK or BE_* */
    void (*tick)(struct bud *b, double now_ms);                   /* every second while open */
    void (*fill)(struct bud *b);                                  /* derive capabilities */
};
```
A module only sees `struct bud`: `s` (the published state it updates), `tx()` (send; the daemon socket, or the simulator / a test capture), `log()`, `now`, a reassembly buffer and 768 bytes of private state. It never does I/O, so it runs unchanged in the daemon, in the simulator and in the PC tests. Adding a brand: one file, one line in `BUDS_BRANDS[]` (`buds_all.inc.c`), its models in `buds_catalog()`.

### 2.2 State file and commands

```
v=1  pid=  fake=  gen=  ack=  err=SEQ,CODE
dev=AA:BB:CC:DD:EE:FF        (one block per device, connected first, ended by "end")
name= model= modelno= fw= serial= brand= family= model_id= color= conn= caps=
batt=L,R,case  chg=  wear=L,R  noise=mode,mask  anc=lvl,max  amb=lvl,max  adapt=  conv=  eq=idx,n
bands=n,g1..  lock= eardet= game= cycle=mask  gestl=tap,double,triple,hold  gestr=  gopts=
find=L,R  eqset=set,min,max  bass=lvl,max  fit=L,R  busy=  popseq=
```
Commands: `SEQ ADDR VERB a b c` with VERB `noise anclvl amblvl adaptlvl conv eq lock eardet game cycle gest find bass fit connect disconnect refresh`, or `SEQ ADDR rename NAME` / `SEQ ADDR bands g1,g2,g3`. `ADDR` `-` = the current device.

## 3. Apple / Beats (AAP) — protocol notes in our own words

- L2CAP, PSM 0x1001, SEQPACKET: one read = one packet. Packets start `04 00 04 00` + opcode (LE16) + data [I].
- Host → buds: hello `00 00 04 00 01 00 02 00` + 8 zero bytes; on adaptive-capable models the "host features" packet (opcode `0x004D`, byte `FF`); then the notification request (opcode `0x000F`, mask `FF FF FF FF`) [I].
- Buds → host: `0x0004` battery (count, then `component 01 level status 01`; component `04` left, `02` right, `08` case, `01` single; status `01` charging, `02` discharging, `04` absent); `0x0006` ear state of primary / secondary bud (`00` in ear, `01` out, `02` in case); `0x0009` setting (id + 4 bytes); `0x001D` metadata (NUL-separated strings: name, model number, manufacturer, serial, firmware), parsed by shape so extra fields do not break it [I].
- Settings (`0x0009`): `0x0D` listening mode (`01` off, `02` ANC, `03` transparency, `04` adaptive), `0x28` conversation awareness (`01` on, `02` off), `0x2E` adaptive level 0–100, `0x1A` press-and-hold cycle (bits `01` off, `02` ANC, `04` transparency, `08` adaptive; at least two), `0x0A` ear detection (`01`/`02`) [I].
- Model: Modalias product id (`0x2014` AirPods Pro 2...) [I]; without Modalias, the name; refined by the model number of the metadata (`A2084` → AirPods Pro).
- **Apple-host features** (hearing health, transparency customisation, loud-sound reduction) need the BlueZ `DeviceID` spoof; they are listed as unavailable (`BC_SPOOF`), the spoof is not implemented.
- Not implemented: per-side press-and-hold action (Siri / noise control) and AirPods 1/2 double-tap actions (setting ids not documented reliably: capture first), "find" (not part of AAP over BR/EDR), rename inside the buds (we set the BlueZ alias).
- Wear state is "primary / secondary", not left / right: it is used only for auto-pause.

## 4. Samsung Galaxy Buds

- RFCOMM; UUID `2e73a4ad-332d-41fc-90e2-16bef06523f2` (Buds+ and later), `00001102-0000-1000-8000-00805f9b34fd` (Buds 2019) [I].
- Frame: new `FD hdr(LE16: size bits 0–9, bit 12 response, bit 13 fragment) id payload crc DD`; legacy `FE type size id payload crc EE`; size = id + payload + CRC; CRC-16/XMODEM over id + payload [I]. **The CRC byte order is learnt** from the first valid frame of the buds (they speak first); we accept both and send little-endian until then [D].
- Robust stream parser: resync on garbage, a false start byte with a large size does not stall the stream (lookahead for a later valid frame), fragments (bit 13) concatenated until the last.
- Messages: `0x60` status, `0x61` extended status (answered once with `0x88` manager info `01 02 1E` [I]), `0x63` version (longest printable run = firmware), `0x77` noise mode update, `0x9B` ANC update (Live). Unknown ids are logged once per connection with their payload (hex).
- Status layouts per model family (`SAM_LAYOUTS`): only the common prefix (battery L/R, placement nibbles `1` worn / `2` out / `3`–`4` case, case battery) is well established; EQ, lock, touch nibbles and noise mode offsets are our best reading and are **range-checked** (an out-of-range value becomes "unknown") [I, D].
- Commands: `0x78` noise mode (`0` off, `1` ANC, `2` ambient, `3` adaptive — Pro and later), `0x80` ambient on/off (Buds, Buds+), `0x98` ANC on/off (Live), `0x84` ambient level, `0x83` ANC level (Pro), `0x86` EQ preset 0–5, `0x90` touch lock, `0x92` touch-and-hold action per side (codes `1` voice, `2` noise / ambient / ANC by model, `3` volume, `5` Spotify [I]), `0xA0`/`0xA1` find + `0xA2` mute the other side. A find sound stops by itself after 2 minutes.
- Not implemented: game mode (id not certain), custom 9-band EQ of Buds3 Pro, 360 audio, voice detect.

## 5. Nothing / CMF, Sony, Fast Pair

From `docs/research_headphones_nothing_sony_jbl.md` (our clean-room spec). JBL: not implemented (capture first); JBL with Fast Pair get battery through the generic module.

- **Nothing / CMF:** UUID `aeac4a03-dff5-498f-843a-34487cf133eb`; frame `55 | ctl LE16 | cmd LE16 | len LE16 | seq | payload | CRC-16/MODBUS LE` when `ctl & 0x20`. Our builder reproduces the published Ear (2) frame and the spec's vectors byte for byte [V]. Initial read-out with one get in flight (firmware, battery, ANC, EQ line, custom EQ, Ultra Bass, in-ear, low latency, gestures), 2 s timeout, one retry; **the control word (`0x0160` vs `0x0120`) is a per-model table entry**; if a model answers nothing at all we switch to the other value once [D]. Battery poll every 5 minutes. Set: 6 noise modes (high/mid/low ANC = our ANC level, adaptive, transparency, off), EQ presets (Ear line and CMF "listening modes"), 3-band custom EQ (float32 payload) and 8-band advanced EQ, Ultra Bass (×2 or 3 steps), in-ear detection, low latency, gestures per side (double, triple, hold), find per side / single / over-ear, ear-tip fit test (`E00D` result). Nothing does not report wear state, so no auto-pause from our side (the buds pause by themselves).
- **Sony MDR (read-only):** V1 `96CC203E-…`, V2 `956C7B26-…`; frame `3E type seq len(BE32) payload sum 3C` with escaping; every data frame is ACKed with seq 1−s, one command in flight. Init `00 00`, dialect from the reply size, then firmware, battery (single / L+R / case), ambient sound control, EQ. Our frames equal the spec's vectors [V]. Writes (ASM, EQ) are implemented but refused (`BC_RO`) until a capture per dialect exists; the UI shows the values with a "Read only" note.
- **Fast Pair Message Stream:** UUID `df21fe2c-2515-4fdb-8886-f12c4d67927c`; `group code len(BE16) data`; `03/03` battery L/R/case (bit 7 charging, `0x7F` unknown), `03/01` model id, `03/09` firmware. Read-only (ringing may need a MAC [D]).

## 6. Shell integration

### 6.1 API (`src/buds.inc.c`)

| Call | Use |
|---|---|
| `buds_preload()` | once at shell start: starts the thread, which starts `ASSETS/hibybudsd` (with `--fake` when `ASSETS/hibybuds.fake` exists) |
| `buds_settings_open()` | the **Headphones** row of Settings (`page_root`): pushes the page. `v_buds()` is the value of the row, the name of the connected headphones |
| `buds_settings_shot(d)` / `buds_settings_deep()` | Settings opened straight on the page (`SET_BUDS` in `settings_run`): the first draws it for the opening zoom, the second runs it, with the root of Settings behind |
| `buds_status(&st)` | current headphones (READY first): 1 if connected. For the Control Centre, the Settings row and the AutoEq search |
| `buds_set_mode(BN_OFF / BN_ANC / BN_AMBIENT / BN_ADAPTIVE)` | noise control, optimistic; -1 if not possible |
| `buds_popup_pending(id, cap)` / `buds_popup_needed()` | a connect card is due (20 s window); `id` = address |
| `buds_popup_draw(d, progress)` | draws the card sliding from the bottom over `d` (dims the screen behind slightly) |
| `buds_popup_hit(x, y, progress)` | 1 close button, 2 card (open the page), 0 outside |
| `buds_popup_ack()` / `buds_popup_dismiss()` | shown / closed |
| `buds_wg_items(...)` / `buds_wg_items_n(..., name, ...)`, `buds_glyph(...)` | Batteries widget items (with the device names) and the per-family glyph |
| `buds_sb_draw(bar)` | the headphone battery in the player's status bar (rows 0-29, black bar): `statusbar_tint` (ByOS apps) and `compose_statusbar_on` (Home, widgets) call it |
| `buds_draw_product(d, cx, cy, scale, family, color)` | product drawing (AirPods, Pro, Max, Beats buds / ear-hook / headphones, Galaxy round / Live / stem, generic buds / headphones) |

The daemon binary is installed as `ASSETS/hibybudsd`. There is no `apps[]` entry and no icon. The page opens from:
- its row in Settings (`buds_settings_open`);
- a tap on the connection card (`sp_open_req`): at once on the home screen and on HiBy's screens, on the way back to the home screen from inside a ByOS app;
- **Headphone Settings** in the Noise Control card of the Control Centre (section 6.6);
- the Batteries widget, while headphones are connected (section 6.3).

All but the first go through `SET_BUDS`.

### 6.2 Pages
The first page has "‹ Settings" in its bar. From any of them the home gesture closes Settings, and the multitasking card is the one of Settings. With no headphones it says to pair them in Settings › Bluetooth or, with Bluetooth off, to turn it on.

List (connected first, battery line, spinner while connecting) › device page: product drawing + battery rings (L / R / case or one ring; grey when not connected, bolt when charging, red ≤ 20 %), Noise Control segmented control (only the model's modes) with the level slider of the selected mode, conversation awareness / voice focus, press-and-hold cycle (Apple) or Gestures (per side, per gesture, action picker), Equalizer (preset curve picture, presets, 3-band custom sliders on Nothing), bass boost, low latency, ear detection, "Pause when removed", touch lock, fit test, Find (two big buttons, loud-sound warning first), Name (rename), About (model, model number, firmware, serial, address), Connect / Disconnect. "Supported Devices" lists the catalog grouped by brand with six feature ticks. All texts in 13 languages. iOS gestures: back from both edges, bottom bar to home / multitasking, inertia scroll with rubber band.

### 6.3 Changes in `src/widgets.inc.c` (Batteries widget)
- `struct wdata` gained `hp[3]`/`nhp` (L / R / case of the first connected headphones, medium widget) and `hps[2]`/`nhps` (one merged item per device, small widget), filled in `wg_snap()` from the snapshot of `buds.inc.c` (`buds_wg_items`, no I/O).
- `WG_BATT` rendering: when headphones are connected, small = HiBy + headphones (2 rings), medium = HiBy + L / R / case (4 rings), with the per-family glyph (`buds_glyph`) inside the ring; colours / bolt as before. With no headphones the old behaviour (BlueZ `Battery1` devices) is unchanged.
- 15-12-2026: everything is centred on the card's exact centre (no pixel truncation); the medium size spreads only the devices it has (the HiBy alone = ring + name, % and state; 2-3 devices evenly spaced, no empty rings); the large rows are centred in height and the L / R / case rows carry the headphones' name; the player glyph is the R3 II (slab with the screen, the volume knob and the three buttons on its right edge).
- Tapping the widget opens Settings › Headphones while headphones are connected, and Battery & Power otherwise.
- `wg_sig()` hashes the new items, so the sprite is rebuilt only when a value changes; the reader thread sets `wg_fresh` only when a battery-relevant value changes (no redraw churn).
- Forward declarations of `buds_wg_items` / `buds_glyph` at the top (the widgets file is included before `buds.inc.c`).

### 6.4 Status bar
`buds_sb_draw()` puts the headphones' battery (a headphones glyph and an iOS 16 battery: white fill, green while charging, red at 20 % or less, the number knocked out) in the Bluetooth codec slot of the player's bar (x 90..126, theme/topbar.py), on Home, the widgets page and ByOS's apps. Only for headphones hibybudsd talks to (vendor channel ready); refreshed at most once a second. HiBy's own screens keep HiBy's bar (no indicator). Render: `tests/buds_render.sh` → `es_31_statusbar*.png`.

### 6.5 Auto-pause
For models with wear reporting (`BC_WEAR`) and the per-device preference on (default; stored in `/usr/data/hibymod/buds/shell.conf`): fewer buds in the ear while music plays → `pc_toggle()`; back in the ear within 5 min and we paused it → `pc_toggle()` again. The playing state is read from the shim's shared memory (thread-safe), not `np_get()`.

### 6.6 Control Centre
- **Noise Control** (`CT_NOISE`, `src/ccair.inc.c`): a tap goes to the next mode the headphones support; holding it opens a card with all their modes, under their brand's names, and **Headphone Settings** at the bottom. Without headphones, or with a model whose noise control cannot be changed, the button is dimmed: a tap says why and holding it opens the page.
- **Bluetooth** module (`src/ccbt.inc.c`): the headphones' drawing, name and battery. A tap only switches Bluetooth.
- 1.2.7 saved every layout without Noise Control. `cc_noise_back()` (`src/cc.inc.c`) puts it back once, after Airplane Mode, if it fits; `cc v2 v3 ...` in `launcher.conf` marks a layout as done, so removing the control afterwards in Settings › Control Center lasts.

## 7. Supported models (generated)

The same tables drive the daemon, the "Supported Devices" list of the page and this matrix (`hibybudsd --matrix`; `tests/buds_test.sh` fails if this section is stale). "Ear detection" = in-ear sensing or the device setting.

<!-- matrix:begin (generated by `hibybudsd --matrix`; do not edit by hand) -->
| Brand | Model | Battery | Noise control | EQ | Gestures | Ear detection | Find | Notes |
|---|---|---|---|---|---|---|---|---|
| Apple / Beats | AirPods | L/R/case | - | - | - | yes | - |  |
| Apple / Beats | AirPods 2 | L/R/case | - | - | - | yes | - |  |
| Apple / Beats | AirPods 3 | L/R/case | - | - | - | yes | - |  |
| Apple / Beats | AirPods 4 | L/R/case | - | - | - | yes | - |  |
| Apple / Beats | AirPods 4 (ANC) | L/R/case | off/ANC/ambient/adaptive | - | yes | yes | - | Apple-host features unavailable |
| Apple / Beats | AirPods Pro | L/R/case | off/ANC/ambient | - | yes | yes | - | Apple-host features unavailable |
| Apple / Beats | AirPods Pro 2 | L/R/case | off/ANC/ambient/adaptive | - | yes | yes | - | Apple-host features unavailable |
| Apple / Beats | AirPods Pro 2 (USB-C) | L/R/case | off/ANC/ambient/adaptive | - | yes | yes | - | Apple-host features unavailable |
| Apple / Beats | AirPods Pro 3 | L/R/case | off/ANC/ambient/adaptive | - | yes | yes | - | Apple-host features unavailable |
| Apple / Beats | AirPods Max | single | off/ANC/ambient | - | yes | yes | - | Apple-host features unavailable |
| Apple / Beats | AirPods Max (USB-C) | single | off/ANC/ambient | - | yes | yes | - | Apple-host features unavailable |
| Apple / Beats | Powerbeats3 | single | - | - | - | - | - |  |
| Apple / Beats | BeatsX | single | - | - | - | - | - |  |
| Apple / Beats | Beats Solo3 | single | - | - | - | - | - |  |
| Apple / Beats | Beats Studio3 | single | off/ANC | - | - | - | - |  |
| Apple / Beats | Powerbeats Pro | L/R/case | - | - | - | yes | - |  |
| Apple / Beats | Beats Solo Pro | single | off/ANC/ambient | - | yes | - | - |  |
| Apple / Beats | Beats Flex | single | - | - | - | - | - |  |
| Apple / Beats | Beats Studio Buds | L/R/case | off/ANC/ambient | - | yes | - | - |  |
| Apple / Beats | Beats Fit Pro | L/R/case | off/ANC/ambient | - | yes | yes | - |  |
| Apple / Beats | Beats Studio Buds+ | L/R/case | off/ANC/ambient | - | yes | - | - |  |
| Apple / Beats | Beats Studio Pro | single | off/ANC/ambient | - | yes | - | - |  |
| Apple / Beats | Powerbeats Pro 2 | L/R/case | off/ANC/ambient | - | yes | yes | - |  |
| Samsung | Galaxy Buds | L/R | off/ambient | yes | - | yes | yes |  |
| Samsung | Galaxy Buds+ | L/R/case | off/ambient | yes | yes | yes | yes |  |
| Samsung | Galaxy Buds Live | L/R/case | off/ANC | yes | yes | yes | yes |  |
| Samsung | Galaxy Buds Pro | L/R/case | off/ANC/ambient + level | yes | yes | yes | yes |  |
| Samsung | Galaxy Buds Core | L/R/case | off/ANC/ambient | yes | yes | yes | yes |  |
| Samsung | Galaxy Buds FE | L/R/case | off/ANC/ambient | yes | yes | yes | yes |  |
| Samsung | Galaxy Buds2 | L/R/case | off/ANC/ambient | yes | yes | yes | yes |  |
| Samsung | Galaxy Buds2 Pro | L/R/case | off/ANC/ambient | yes | yes | yes | yes |  |
| Samsung | Galaxy Buds3 | L/R/case | off/ANC/ambient/adaptive | yes | yes | yes | yes |  |
| Samsung | Galaxy Buds3 FE | L/R/case | off/ANC/ambient | yes | yes | yes | yes |  |
| Samsung | Galaxy Buds3 Pro | L/R/case | off/ANC/ambient/adaptive | yes | yes | yes | yes |  |
| Nothing / CMF | CMF Buds Pro 2 | L/R/case | off/ANC/ambient/adaptive + level | yes | yes | yes | yes | bass; fit test; low latency; custom EQ |
| Nothing / CMF | CMF Buds Pro | L/R/case | off/ANC/ambient + level | yes | yes | yes | yes | low latency |
| Nothing / CMF | CMF Buds 2 Plus | L/R/case | off/ANC/ambient/adaptive + level | yes | yes | yes | yes | bass; low latency; custom EQ |
| Nothing / CMF | CMF Buds 2a | L/R/case | off/ANC/ambient | yes | yes | - | yes | bass; low latency |
| Nothing / CMF | CMF Buds 2 | L/R/case | off/ANC/ambient/adaptive + level | yes | yes | yes | yes | bass; low latency; custom EQ |
| Nothing / CMF | CMF Buds | L/R/case | off/ANC/ambient | yes | yes | yes | yes | bass; low latency |
| Nothing / CMF | Nothing Ear (stick) | L/R/case | - | yes | yes | yes | - |  |
| Nothing / CMF | Nothing Ear (open) | L/R/case | - | yes | yes | - | yes | low latency; custom EQ |
| Nothing / CMF | Nothing Ear (1) | L/R/case | off/ANC/ambient + level | yes | yes | yes | yes | low latency |
| Nothing / CMF | Nothing Ear (2) | L/R/case | off/ANC/ambient/adaptive + level | yes | yes | yes | yes | fit test; low latency; custom EQ |
| Nothing / CMF | Nothing Ear (3a) | L/R/case | off/ANC/ambient/adaptive + level | yes | yes | yes | yes | fit test; low latency; custom EQ |
| Nothing / CMF | Nothing Ear (3) | L/R/case | off/ANC/ambient/adaptive + level | yes | yes | yes | yes | bass; fit test; low latency; custom EQ |
| Nothing / CMF | Nothing Ear (a) | L/R/case | off/ANC/ambient/adaptive + level | yes | yes | yes | yes | bass; fit test; low latency; custom EQ |
| Nothing / CMF | Nothing Headphone (1) | single | off/ANC/ambient/adaptive + level | yes | - | yes | yes | bass; low latency; custom EQ |
| Nothing / CMF | Nothing Headphone (a) | single | off/ANC/ambient/adaptive + level | yes | - | - | yes | bass; low latency; custom EQ |
| Nothing / CMF | Nothing Ear | L/R/case | off/ANC/ambient/adaptive + level | yes | yes | yes | yes | bass; fit test; low latency; custom EQ |
| Sony | Sony WH-1000XM3 | single | off/ANC/ambient | yes | - | - | - | read-only until captured; bass |
| Sony | Sony WH-1000XM4 | single | off/ANC/ambient | yes | - | - | - | read-only until captured; bass |
| Sony | Sony WH-1000XM5 | single | off/ANC/ambient | yes | - | - | - | read-only until captured; bass |
| Sony | Sony WH-1000XM6 | single | off/ANC/ambient | yes | - | - | - | read-only until captured; bass |
| Sony | Sony WF-1000XM3 | L/R/case | off/ANC/ambient | yes | - | - | - | read-only until captured; bass |
| Sony | Sony WF-1000XM4 | L/R/case | off/ANC/ambient | yes | - | - | - | read-only until captured; bass |
| Sony | Sony WF-1000XM5 | L/R/case | off/ANC/ambient | yes | - | - | - | read-only until captured; bass |
| Sony | Sony LinkBuds S | L/R/case | off/ANC/ambient | yes | - | - | - | read-only until captured; bass |
| Sony | Sony LinkBuds | L/R/case | - | yes | - | - | - | read-only until captured; bass |
| Anker Soundcore | Soundcore Liberty 4 Pro | L/R | off/ANC/ambient + level | - | - | - | - | read-only until captured |
| Anker Soundcore | Soundcore Liberty 4 NC | L/R | off/ANC/ambient + level | yes | - | - | - | read-only until captured |
| Anker Soundcore | Soundcore Liberty 4 | L/R | off/ANC/ambient + level | yes | - | - | - | read-only until captured |
| Anker Soundcore | Soundcore Liberty 5 | L/R/case | off/ANC/ambient + level | yes | - | - | - | read-only until captured |
| Anker Soundcore | Soundcore Liberty 3 Pro | L/R | off/ANC/ambient + level | yes | - | - | - | read-only until captured |
| Anker Soundcore | Soundcore Liberty Air 2 Pro | L/R | off/ANC/ambient + level | yes | - | - | - | read-only until captured |
| Anker Soundcore | Soundcore Liberty 2 Pro+ | L/R | off/ambient | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore Liberty 2 Pro | L/R | - | - | - | - | - |  |
| Anker Soundcore | Soundcore Space A40 | L/R | off/ANC/ambient + level | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore Life P3 | L/R | off/ANC/ambient + level | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore Life Note 3S | L/R | - | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore Life Note 3 | L/R | off/ANC/ambient + level | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore Life A2 NC | L/R | off/ANC/ambient + level | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore Life Dot 2 NC | L/R | off/ANC/ambient + level | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore Life Dot 2S | L/R | off/ANC/ambient + level | yes | - | - | - | read-only until captured |
| Anker Soundcore | Soundcore Life P2 Mini | L/R | - | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore P40i | L/R/case | off/ANC/ambient + level | yes | - | - | - | read-only until captured |
| Anker Soundcore | Soundcore P30i / R50i NC | L/R | off/ANC/ambient + level | yes | - | - | - | read-only until captured |
| Anker Soundcore | Soundcore P20i / P25i / R50i | L/R | - | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore A20i | L/R | - | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore Sport X20 | L/R/case | off/ANC/ambient + level | yes | - | - | - | read-only until captured |
| Anker Soundcore | Soundcore V20i | L/R | - | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore C30i | L/R/case | - | - | - | - | - |  |
| Anker Soundcore | Soundcore AeroClip | L/R/case | - | - | - | - | - |  |
| Anker Soundcore | Soundcore Vortex | L/R | off/ANC/ambient + level | yes | - | - | - | read-only until captured |
| Anker Soundcore | Soundcore Space Q45 | single | off/ANC/ambient + level | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore Space One Pro | single | off/ANC/ambient + level | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore Space One | single | off/ANC/ambient + level | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore Life Q35 | single | off/ANC/ambient + level | yes | - | - | - |  |
| Anker Soundcore | Soundcore Life Tune Pro | single | off/ANC/ambient + level | yes | - | - | - |  |
| Anker Soundcore | Soundcore Life Tune | single | off/ANC/ambient + level | yes | - | - | - |  |
| Anker Soundcore | Soundcore Life Q30 | single | off/ANC/ambient + level | yes | - | - | - |  |
| Anker Soundcore | Soundcore Life 2 Neo | single | - | yes | - | - | - |  |
| Anker Soundcore | Soundcore Q20i | single | off/ANC/ambient | yes | - | - | - | EQ read-only until captured |
| Anker Soundcore | Soundcore Q11i | single | - | yes | - | - | - | EQ read-only until captured |
| Huawei / Honor | HUAWEI FreeBuds Pro 4 | L/R/case | off/ANC/ambient/adaptive + level | - | - | yes | - |  |
| Huawei / Honor | HUAWEI FreeBuds Pro 3 | L/R/case | off/ANC/ambient/adaptive + level | - | - | yes | - |  |
| Huawei / Honor | HUAWEI FreeBuds Pro 2 | L/R/case | off/ANC/ambient + level | - | - | yes | - |  |
| Huawei / Honor | HUAWEI FreeBuds Pro | L/R/case | off/ANC/ambient/adaptive + level | - | - | yes | - |  |
| Huawei / Honor | HUAWEI FreeBuds Studio | single | off/ANC/ambient/adaptive + level | - | - | - | - |  |
| Huawei / Honor | HUAWEI FreeBuds 6i | L/R/case | off/ANC/ambient/adaptive + level | - | - | yes | - |  |
| Huawei / Honor | HUAWEI FreeBuds 5i | L/R/case | off/ANC/ambient/adaptive + level | - | - | yes | - |  |
| Huawei / Honor | HUAWEI FreeBuds 4i | L/R/case | off/ANC/ambient | - | - | yes | - |  |
| Huawei / Honor | HONOR Earbuds 2 | L/R/case | off/ANC/ambient | - | - | yes | - |  |
| Huawei / Honor | HUAWEI FreeBuds SE 4 ANC | L/R/case | off/ANC/ambient/adaptive + level | - | - | yes | - |  |
| Huawei / Honor | HUAWEI FreeBuds SE 2 | L/R/case | - | - | - | yes | - |  |
| Huawei / Honor | HUAWEI FreeBuds SE | L/R/case | - | - | - | yes | - |  |
| Huawei / Honor | HUAWEI FreeBuds 3 | L/R/case | - | - | - | yes | - |  |
| Huawei / Honor | HUAWEI FreeClip 2 | L/R/case | - | - | - | yes | - |  |
| Huawei / Honor | HUAWEI FreeLace Pro 2 | single | off/ANC/ambient/adaptive + level | - | - | - | - |  |
| Huawei / Honor | HUAWEI FreeLace Pro | single | off/ANC/ambient + level | - | - | - | - |  |
| OPPO / realme | OPPO Enco Air2 | L/R/case | - | - | yes | - | yes |  |
| OPPO / realme | OPPO Enco Air | L/R/case | - | - | yes | - | yes |  |
| OPPO / realme | realme Buds T110 | L/R/case | - | - | yes | - | yes |  |
| Bose | Bose QC Ultra Headphones 2 | single | ANC/ambient/adaptive | - | - | - | - | adaptive = Immersion |
| Bose | Bose QC Headphones 2 | single | ANC/ambient/adaptive | - | - | - | - | adaptive = Immersion |
| Bose | Bose QC Ultra Headphones | single | ANC/ambient/adaptive | - | - | - | - | read-only until captured; adaptive = Immersion |
| Bose | Bose QC Headphones | single | ANC/ambient | - | - | - | - |  |
| Bose | Bose QuietComfort 45 | single | ANC/ambient | - | - | - | - |  |
| Bose | Bose NC Headphones 700 | single | ANC/ambient + level | - | - | - | - |  |
| Bose | Bose QuietComfort 35 II | single | off/ANC + level | - | - | - | - |  |
| Bose | Bose QuietComfort 35 | single | off/ANC + level | - | - | - | - |  |
| Bose | Bose QC Ultra Earbuds 2 | L/R/case | ANC/ambient/adaptive | - | - | - | - | adaptive = Immersion |
| Bose | Bose QC Ultra Earbuds | L/R/case | ANC/ambient/adaptive | - | - | - | - | read-only until captured; adaptive = Immersion |
| Bose | Bose QC Earbuds II | L/R/case | ANC/ambient | - | - | - | - | read-only until captured |
| Bose | Bose QuietComfort Earbuds | L/R/case | ANC/ambient + level | - | - | - | - |  |
| Bose | Bose Ultra Open Earbuds | L/R/case | - | - | - | - | - |  |
| Google | Google Pixel Buds Pro 2 | L/R/case | - | - | - | - | - |  |
| Google | Google Pixel Buds Pro | L/R/case | - | - | - | - | - |  |
| Google | Google Pixel Buds A-Series | L/R/case | - | - | - | - | - |  |
| Google | Google Pixel Buds 2a | L/R/case | - | - | - | - | - |  |
| Google | Google Pixel Buds | L/R/case | - | - | - | - | - |  |
| Fast Pair | any other (battery only) | L/R/case | - | - | - | - | - |  |
<!-- matrix:end -->

## 8. Tests and device test plan

### 8.1 Off device (done)
- `bash tests/buds_test.sh` (WSL): 2172 protocol checks (all brands: CRCs with check values, the published Nothing / Sony frames, builders, parsers, random stream splits, garbage resync, fragments, CRC order learning, timeouts/retries, 3000 fuzz packets per module under ASan/UBSan, model identification, catalog consistency, state and command round trips, BlueZ dump, SDP and `sdptool` parsers); the fake daemon end to end through the FIFO (AirPods Pro 2 transparency, Galaxy Buds2 Pro connect / ANC / EQ / touch-and-hold, range error); the doc matrix; 129 keys × 13 languages.
- `bash tests/buds_render.sh` → `out/buds_render/` (about 270 PNG: every page, popup, widget items, es/en/fr/ja/de). It runs one fake daemon and one process per language at the same time, plus one for the empty page and the self-test of the layout checker: about 1 minute in all. PC render ≤ 3.6 ms per page, popup ≤ 0.2 ms per frame (cached sheet, rings per frame).
- QEMU: private copy `VMDIR=~/hiby/vm_buds bash apps/harness_vm/shell_vm_prep.sh <shell>`, `run_vm.sh --cpu 24Kf --port 5571`; copy `out/agent_buds/hibybudsd` + an empty `hibybuds.fake` into `share/hs/shell/`. The normal shell is enough: the page opens from Settings (tap 53,74 on the home screen, then the **Headphones** row at 160,212). `flow.cmds` has to begin with those two taps; it was written for a test build whose Wireless icon opened the app. `HIBY_PORT=5571 python3 apps/harness_vm/vmdrive.py tests/buds_vm/flow.cmds OUT`. Result when it was an app: open 377 ms, frames 22.6 ms during scroll and back, commands answered, popup events.

### 8.2 On the device (owner; read-only first; never during a firmware update)
Install `out/agent_buds/hibybudsd` as `/usr/data/hibymod/shell/hibybudsd`. All steps with music playing over the headphones (stutter check) and `tail -f /tmp/hibybudsd.log`.
1. **H0 identification (read-only, no channel):** `hibybudsd --list` with each pair connected: brand, model, caps. Send us the output plus `dbus-send --system --print-reply --dest=org.bluez / org.freedesktop.DBus.ObjectManager.GetManagedObjects` (Modalias, UUIDs).
2. **H1 probe:** `hibybudsd --probe <MAC> -v` (opens the channel for 15 s, prints every packet). AirPods: hello answered, battery / ear / mode / metadata. Galaxy Buds (each generation): CRC order line, the extended status hex (this fixes the layouts), version string. Nothing: which control word answered, the replies. Sony: protocol V1/V2 line, battery. Fast Pair headsets (JBL, …): `03/03`.
3. **H2 Settings › Headphones, read-only:** batteries, modes and EQ shown equal the vendor app's. Take buds out / in: wear values (AirPods, Galaxy) and auto-pause / resume.
4. **H3 writes, one at a time, each undone:** noise modes and levels; EQ preset; touch lock; one gesture (restore it); Find with the buds out of the ears; Nothing custom EQ; rename (BlueZ alias).
5. **H4 robustness:** buds into the case and out (popup once, no popup for a 5 s blip), out of range and back, BT off/on, reboot, 1 h of playback: no audio dropouts, daemon RSS < 1 MB, `top` idle 0 %. With BT off, `hibybudsd` and its `dbus-monitor` are gone after about 9 s and the page asks to turn it on; with BT on again, the daemon is back within about 3 s.
6. **Captures we still need** (Android HCI snoop, procedure in `research_headphones_nothing_sony_jbl.md` §6.1): Galaxy Buds of every generation the owner has (extended status per model, touch codes, game mode, MANAGER_INFO effect); AirPods press-and-hold per side and AirPods 1/2 double tap; Nothing gestures per model; JBL model + family.

## 9. Risks

| Risk | Mitigation |
|---|---|
| A2DP stutter | no inquiry / scan / discovery in the daemon; control traffic is a few packets per user action on the existing ACL; SDP once per device (cached). [D] measure with LDAC and Wi-Fi on |
| Reconnect loops | backoff 2 s → 5 min, give up after 6 failures until BlueZ reconnects; popup debounced 30 s |
| Wrong layouts (Samsung tail fields, touch codes, Nothing control word) | range checks, unknown → "unknown"; every unknown id / status payload logged once; Sony read-only |
| Another device owns the vendor channel (multipoint phone app) | connect refused → backoff → "Controls not available" |
| Commands that reboot the buds (Nothing LDAC / dual connection) | not implemented |
| Daemon death, or cut by `hibyguard` under severe memory pressure | the shell thread restarts it (≤ every 30 s; not while Bluetooth is off, when it is stopped on purpose); commands fail fast with a toast |
| Audio routing after our `Device1.Connect` | same open question as the Wireless app (`docs/WIRELESS.md` §6) |
| Licences | LibrePods, GalaxyBudsClient (GPL-3.0), Gadgetbridge, ear (web) (AGPL): facts only, no code; all vectors are ours |

## 10. More brands from public documentation (Soundcore, Huawei, OPPO, Pixel Buds, others)

Clean room as for the other brands: the projects below were read for **facts** (byte layouts, command numbers, enum values, model lists); no code was copied; all test vectors in `tests/buds_test.c` (`t_soundcore`, `t_huawei`, `t_oppo`, `t_google`) are **synthetic**, built from the documented layouts with checksums recomputed by hand. Writes are enabled only where the source documents them consistently across models; otherwise the model is read-only (`BC_RO`, like Sony). The matrix in section 7 includes these models (same tables).

### 10.1 Anker Soundcore — `src/buds_soundcore.inc.c`
Source: OpenSCQ30, https://github.com/Oppzippy/OpenSCQ30 (GPL-3.0; our code is under the ByOS licence, so **facts only**: model numbers and names, byte offsets, enum values, preset gains; no code). Re-read for the 15-12-2026 update (38 models, per-model state layouts, EQ).
- RFCOMM, vendor UUID of the family `0cf12d31-fac3-4553-bd80-d6832e7xxxxx` (low 20 bits per model). The module picks the one BlueZ lists (`pick_uuid` hook), then SDP as usual.
- Host frame `08 EE 00 00 00 | cmd(2) | total length LE16 | body | sum8`; buds frame `09 FF 00 00 01 | …`. The total length includes the checksum byte; the checksum is the 8-bit sum of all previous bytes. Example: request state = `08 EE 00 00 00 01 01 0A 00 02` (0x102 → 02).
- Read at connect: `01 01` state, `01 03` battery (one byte, or L R), `01 04` charging, `01 05` firmware + serial (`NN.NN` twice, then 16 characters).
- **Model from the serial number**: it starts with the 4 model digits (`3951…` = A3951). A device BlueZ only shows with the Soundcore UUID and a custom name gets its model, glyph and capabilities from it.
- **Battery scale per model**: levels are steps 0..max, shown as `(level + add) × 100 / max`: max 5 on most models, 10 on P30i / Q11i / Space One Pro / AeroClip / V20i / Liberty 5 (Liberty 5, Space One Pro, Q11i, AeroClip, V20i add 1), 100 on Liberty 4 Pro.
- **State `01 01` per model** (`SC_LAYOUTS`; offsets in the body):

| Layout | Models | Battery | Case | EQ (preset LE16 + gains) |
|---|---|---|---|---|
| single `{level, charging}` | Q20i, Life Q30 / Q35, Life Tune / Tune Pro, Life 2 Neo, Q11i, Space One Pro | 0 | - | 2 (Q11i, Space One Pro: 23, after firmware and serial) |
| level `{level}` | Space One, Space Q45 | 0 | - | 22 |
| TWS `{host, linked, L, R, chgL, chgR}` | Vortex, Liberty 2 Pro / 2 Pro+, Life Dot 2S / 2 NC, Life A2 NC, Liberty Air 2 Pro | 2 | - | 6 |
| TWS + dual firmware 10 + serial 16 | Life Note 3 / 3S, Life P3, Space A40, Life P2 Mini, Liberty 4 / 4 NC / 3 Pro, A20i, P20i, P30i | 2 | (later, variable: pending) | 32 |
| … + case level | P40i, Liberty 5, Sport X20 | 2 | 32 | 33 |
| TWS levels only + firmware + serial | C30i, AeroClip, V20i | 2 (levels; charging from `01 04`) | 30 | V20i: 30 |

  Liberty 4 Pro: battery only (its case block sits behind its own firmware and serial).
- Sound modes `06 01` (notify) / `06 81` (set): {ambient: 0 ANC, 1 transparency, 2 normal; ANC mode: 0 transport, 1 outdoor, 2 indoor, 3 custom; transparency: 0 full, 1 vocal; custom level}. Our ANC level 0/1/2 = indoor / outdoor / transport.
- **EQ presets** (`02 81`: preset id LE16, then per channel the gains as `120 + tenths of dB`, 8 bands 100 Hz … 12.8 kHz): 0 Soundcore Signature, 1 Acoustic, 2 Bass Booster, 3 Bass Reducer, 4 Classical, 5 Podcast, 6 Dance, 7 Deep, 8 Electronic, 9 Flat, 10 Hip-Hop, 11 Jazz, 12 Latin, 13 Lounge, 14 Piano, 15 Pop, 16 R&B, 17 Rock, 18 Small Speakers, 19 Spoken Word, 20 Treble Booster, 21 Treble Reducer; `FE FE` = custom. The page shows the current preset and its curve on every model whose state has the EQ at a fixed offset.
- **Writes enabled**:
  - sound modes (common block) on Life Q30, Life Q35, Life Tune, Life Tune Pro, Q20i, Space One, Space One Pro, Space Q45, Space A40, Life Note 3, Life P3, Life Dot 2 NC, Life A2 NC, Liberty 2 Pro+;
  - EQ presets on the models with the documented 1-channel 8-band packet: Life Q30, Life Q35, Life Tune, Life Tune Pro, Life 2 Neo (`BC_EQ`); elsewhere the EQ page is read-only (`BC_EQ_RO`, 2-channel / 10-band variants not confirmed).
- **Read-only** (`BC_RO`; different or unconfirmed sound-mode handling): Liberty 4 / 4 NC / 4 Pro / 5, Liberty 3 Pro, Liberty Air 2 Pro, Life Dot 2S, Vortex, P40i, P30i, Sport X20, Q11i.
- Simulated in `hibybudsd --fake` (`src/buds_sim.inc.c`: the headphone side answers in each model's layout) as a Life Q30 and a P40i; `tests/buds_test.sh` drives both end to end.
- Not implemented: custom 8/10-band EQ editing, HearID, button actions, wear detection, the case battery of the variable layouts. All are pending captures.

### 10.2 Huawei FreeBuds / FreeLace / FreeClip, Honor Earbuds — `src/buds_huawei.inc.c`
Source: OpenFreebuds, https://github.com/melianmiko/OpenFreebuds (GPL-3.0); FreeBuddy (Android, GPL-3.0) uses the same protocol.
- RFCOMM on a **fixed channel per model** (1, or 16 for FreeBuds 4i / 5i / SE / SE 4 ANC / FreeLace Pro / Honor Earbuds 2): no SDP (`channel` hook).
- Frame `5A | length BE16 (= 1 + body) | 00 | cmd(2) | TLVs {type, len, value} | CRC-16/XMODEM BE` over everything before. A read sends the wanted TLV types with empty values.
- `01 07` device info (7 firmware, 9 serial, 15 model); `01 08` battery read and `01 27` notify (1 global, 2 = L R case, 3 charging); `2B 2A` ANC read, TLV 1 = {level, mode}; `2B 03` events (in-ear TLV 8/9; ANC changed on the buds → we read again).
- ANC mode 0 off, 1 cancellation, 2 awareness. Cancellation level 1 comfort, 0 normal, 2 ultra, 3 dynamic (our level 0/1/2 and "adaptive").
- **Writes enabled** for noise control (`2B 04`, TLV 1 = {mode, FF} or {0, 0} for off; a level change = {current mode, level}); every write is read back with `2B 2A`.
- Not implemented: gestures (`01 1F`/`01 20` double tap, `01 25`/`01 26` triple, `2B 16`–`2B 19` long tap, `2B 1E`/`2B 1F` swipe), auto-pause setting (`2B 10`/`2B 11`), low latency (`2B 6C`), dual connect. The ids are documented; pending a capture of the value tables per model.

### 10.3 OPPO / realme (HeyMelody family) — `src/buds_oppo.inc.c`
Source: Gadgetbridge OPPO support, https://codeberg.org/Freeyourgadget/Gadgetbridge (AGPL-3.0), tested there on OPPO Enco Air, Enco Air2 and realme Buds T110.
- RFCOMM UUID `0000079a-d102-11e1-9b23-00025b00a5a5`.
- Frame `AA | length after these 2 | 00 00 | cmd LE16 | seq | payload length LE16 | payload`, no checksum.
- Commands:
  - `0106` → `8106` battery {0, count, n × {1 L / 2 R / 3 case, level \| 0x80 charging}}; `0204` push {1 = battery}.
  - `0105` → `8105` firmware ("part,type,version" triples, type 2 = firmware).
  - `0108 {02 03 01}` → `8108` touch config {side, type LE16 (`0201` double, `0301` triple, `0401` hold), value}.
  - `0401` set; `0400` find {1/0}.
- **Writes enabled** for gestures and find on the three verified models; other devices with the UUID get battery and firmware only.
- OnePlus Buds use the HeyMelody app too, but nothing confirms the same protocol: capture needed. Noise control is not documented for this family.

### 10.4 Google Pixel Buds — via the Fast Pair module
Source: pbpctrl, https://github.com/qzed/pbpctrl (MIT / Apache-2.0).
- Battery L/R/case, model and firmware come through the Fast Pair Message Stream (section 5), already implemented. Pixel Buds Pro / Pro 2 / A-Series / 2a are named in the catalog.
- ANC, EQ and settings use Google's "Maestro" service: pigweed RPC (protobuf) over HDLC framing on RFCOMM UUID `25e97ff7-24ce-4c4c-8951-f764a708f7b5`. pbpctrl documents it well, but it needs an HDLC + protobuf RPC client: **pending** (next candidate, permissive licence).

### 10.5 Other brands: status

| Brand | Public documentation | Transport / framing | Status |
|---|---|---|---|
| Xiaomi / Redmi Buds | Gadgetbridge (Redmi Buds 5 Pro) | RFCOMM, Xiaomi framing | partial: capture needed, not implemented |
| Bose (QC35, NC 700, QC45, QC Earbuds, QC Ultra…) | bosectl (MIT), based-connect (GPL) | RFCOMM, BMAP `function block / function / operator / length` | **implemented**: section 11 |
| Sennheiser Momentum | none found | — | capture needed |
| Marshall | none found (some use Airoha) | — | capture needed |
| Beyerdynamic | none found (some Airoha) | — | capture needed; never use Airoha RACE (factory interface, CVEs) |
| Jabra | Jabra SDKs need a developer account and target their apps; no open protocol notes | — | not feasible now |
| Skullcandy | none found | — | capture needed |
| EarFun | none found (Bluetrum / Airoha chips) | — | capture needed; battery via Fast Pair if they have it |
| JBL | see `docs/research_headphones_nothing_sony_jbl.md` §4 | BLE GATT "Protocol4" etc. | capture first; battery via Fast Pair |

### 10.6 Device test plan additions
Use the same steps as section 8.2 (`hibybudsd --list`, then `--probe MAC -v`).
- **Soundcore:** send us the `01 01` state hex and the battery/sound-mode lines. On a read-only model, switch modes with the buds' own button and send the `06 01` lines; that confirms the block, and its writes can then be enabled. For the EQ: pick a preset in the official app and send the next `01 01` (the preset id must sit at the table's offset).
- **Huawei:** if the probe cannot connect, the channel table entry is wrong; send `sdptool browse MAC`.
- **OPPO / OnePlus:** confirm the UUID with `sdptool browse MAC`.

## 11. Bose (BMAP) — `src/buds_bose.inc.c`

Sources, read for **facts** (packet layouts, function blocks, value tables, product IDs, RFCOMM channels):
- **bosectl** by aaronsb and contributors, https://github.com/aaronsb/bosectl (**MIT**): device catalog (Bose product IDs and codenames), `NOTES.md`, per-model configurations and the hardware reports of QC35, NC 700, QC45 (`docs/quietcomfort-45-duran.md`), QuietComfort Headphones (`docs/quietcomfort-headphones-prince.md`), QC Earbuds, QC Ultra Headphones (2nd Gen) and QC Ultra Earbuds (2nd Gen). The battery vector of `t_bose` is its real capture `fixtures/packets/qc-ultra2-earbuds/battery-status.hex`.
- **based-connect** by Denton-L, https://github.com/Denton-L/based-connect (**GPL-3.0**: facts only, no code): the QC35 packets (init, product id, ANR, battery, firmware, serial).

Our C code is written from those facts; nothing was copied.

**Protocol.** RFCOMM. Packet `[function block, function, flags, payload length, payload]`, flags low nibble = operator: 0 SET, 1 GET, 2 SETGET, 3 STATUS, 4 ERROR, 5 START, 6 RESULT, 7 PROCESSING. No checksum, no escaping; replies may arrive back to back. One request in flight, the next after its STATUS / RESULT / ERROR / PROCESSING (or 1.5 s and one retry). **SET needs Bose's cloud-mediated ECDH authentication and is never used**; GET (all blocks), SETGET on the Settings block and START on AudioModes `[31.3]` work without it (bosectl, on hardware). The NC 700 also sends a status beacon `ff 55 02 00 ee 10`, skipped.

| What | Packet (host → headphones) | Reply payload |
|---|---|---|
| init (QC35, QC45) | `00 01 01 00` | BMAP version (5 bytes) |
| product id | `00 03 01 00` | `[pid hi, pid lo, variant]` (refines a model found only by name or UUID) |
| firmware / serial | `00 05 01 00` / `00 07 01 00` | ASCII |
| battery | `02 02 01 00` | one byte, or 4-byte records `[level, ff, ff, id]`: 0 device, 1 right, 2 left, 3 case, 4 both buds |
| QC35 noise (ANR) | GET `01 06 01 00`, SETGET `01 06 02 01 v` | `[v, caps]`: 0 off, 1 high, 2 wind, 3 low |
| CNC (700, QC Earbuds) | GET `01 05 01 00`, SETGET `01 05 02 02 step 01` | `[steps, step, flags]`, 11 steps, step 0 = most cancelling, flags bit 0 = on |
| listening mode | GET `1f 03 01 00`, START `1f 03 05 02 idx 00` | `[idx]`: 0 Quiet, 1 Aware, 2 Immersion (QC Ultra), others = the user's modes |
| NC 700 notifications | SETGET `09 02 02 05 01 00 05 02 37` on connect | `00 05 02 37`; without it the 700 applies a SETGET but never answers it |

**Our mapping.** Quiet = `BN_ANC` ("Silencio"), Aware = `BN_AMBIENT` ("Consciente"), Immersion = `BN_ADAPTIVE` ("Inmersión", QC Ultra family only). QC35: off / noise cancelling, level slider 0 = low, 1 = high (wind is shown as noise cancelling without a level). NC 700 and QC Earbuds: level 0..10 = `10 − step` (10 = most cancelling); on the 700 step 10 is shown as Aware. Battery: headphones `batt[0]`; earbuds left / right / case by component id. Charging is not reported over BMAP (bosectl found no reliable charging flag), so no bolt is drawn.

**Identification.** BlueZ `Modalias` with the Bose vendor id (Bluetooth `0x009E`, USB `0x05A7`) and the product id; otherwise the name (aliases per model, longer names first), otherwise the BMAP UUID `00000000-deca-fade-deca-deafdecacaff` (generic Bose, read-only, refined by `[0.3]` on connect). Bose speakers (SoundLink, S1 Pro…) are never claimed.

| Model | Product id | RFCOMM | Reads | Writes | Status |
|---|---|---|---|---|---|
| QuietComfort 35 | 0x400C | 8 | battery, firmware, serial, ANR | ANR off / high / low | confirmed (bosectl, based-connect) |
| QuietComfort 35 II | 0x4020 | 8 | same | same | confirmed |
| Noise Cancelling Headphones 700 | 0x4024 | 8 (not the BMAP-UUID record: that one only sends the beacon) | battery, firmware, CNC | CNC level, Aware (step 10) | confirmed (CNC write on hardware) |
| QuietComfort 45 | 0x4039 | 8 | battery, firmware, serial, mode | Quiet / Aware | confirmed (switch heard on hardware) |
| QuietComfort Headphones (2023) | 0x4075 | 8 (one unit answered on 9) | same | Quiet / Aware (acked with PROCESSING) | confirmed reads; switch per bosectl config |
| QC Ultra Headphones (2nd Gen) | 0x4082 | 2 | battery, firmware, serial, mode | Quiet / Aware / Immersion | confirmed |
| QuietComfort Headphones (2nd Gen) | 0x4083 | 2 | same | same | layout confirmed by a device report, codename not |
| QC Ultra Earbuds (2nd Gen) | 0x4062 | 2 | L / R / case battery, mode | Quiet / Aware / Immersion | confirmed |
| QuietComfort Earbuds | 0x402F | 8 | battery (format unconfirmed: one value is shown on both buds), mode, CNC | Quiet / Aware, CNC level | confirmed (bosectl, fw 2.0.7) |
| Ultra Open Earbuds | 0x4068 | 2 | battery, firmware | — (open-ear, no noise control) | confirmed reads |
| QC Ultra Headphones (1st Gen) | 0x4066 | SDP | battery, firmware, mode | read-only | **unconfirmed** |
| QC Ultra Earbuds (1st Gen) | 0x4072 | SDP | same | read-only | **unconfirmed** |
| QC Earbuds II | 0x4064 | SDP | same | read-only | **unconfirmed** |

Not implemented (all documented by bosectl for some models): EQ (3 bands `[1.7]`), button remapping `[1.9]`, multipoint `[1.10]`, sidetone `[1.11]`, voice prompts `[1.3]`, custom mode editing `[31.6]` / `[31.10]`, spatial audio and wind block. They need a write checked per model first.

Simulated in `hibybudsd --fake` as a **QC35 II** (`F0:5C:77:B0:40:20`) and a **QC Ultra Earbuds (2nd Gen)** (`F0:5C:77:B0:40:62`): the headphone side answers every request above; `tests/buds_test.sh` drives both end to end and `t_bose` checks every packet, the channel per model, identification, the beacon resync, ERROR handling and the queue's retry.

**Device test (owner):** pair the Bose, then `hibybudsd --list` (it must say the model) and `hibybudsd --probe MAC -v` for 15 s. Send us the `<` lines (hex). What they confirm:
- the RFCOMM channel opened (`bose channel open`); if it fails on 8 or 2, send `sdptool browse MAC`;
- `00 03 03 03 ..`: the product id (models found by name);
- `02 02 03 ..`: the battery layout (on QC Earbuds 1st gen, whether it sends L / R records);
- `01 06 03 ..` (QC35), `01 05 03 ..` (700, QC Earbuds) or `1f 03 03 ..` (others): the noise state;
- on a read-only model (QC Ultra 1st gen, QC Earbuds II), change the mode with the headphones' button during the probe and send the `1f 03 03 ..` lines: the mode block is then confirmed and its writes can be enabled.
