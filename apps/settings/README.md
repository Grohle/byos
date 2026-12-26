# Settings

**The ByOS settings app, with grouped lists in the iOS style. It replaces HiBy's System
settings and its "USB DAC" app: the player's sound and system options, USB, your Bluetooth
headphones, the home screen, gestures, the Control Centre, the keyboard and developer tools,
all in one place.**

<p align="center">
  <img src="../../docs/media/apps/settings/01_settings.png" width="160" alt="Settings">
  <img src="../../docs/media/apps/settings/10_usb.png" width="160" alt="USB">
  <img src="../../docs/media/apps/settings/07_sound.png" width="160" alt="Sound">
  <img src="../../docs/media/apps/settings/14_gestures.png" width="160" alt="Gestures">
  <img src="../../docs/media/apps/settings/12_home_screen.png" width="160" alt="Home Screen">
</p>

Status: **Beta**. The ByOS pages (home screen, gestures, Control Centre, keyboard,
developer, power modes, DAC filters) are in use on the device. The pages that change the
**player's own settings** use a new API of the display library (v7, command `S`) that has not
been tested on the device yet (`docs/research_settings_api.md` §7).

## Features

Open **Settings** on the home screen (grey gear). The old **Customize** app is now the
**Personalization** section of Settings: Home Screen, Control Center, Gestures and Keyboard.

| Group | Page | What is in it |
|---|---|---|
| Connections | **Wi-Fi**, **Bluetooth** | shortcuts to the [Wireless](../wireless/README.md) pages, with the current state |
| | **Headphones** (1.2) | the connected headphones' name on the row; inside, their battery, noise control, EQ, gestures and the other options: see [Headphones](#headphones) below |
| | **Streaming** | AirPlay and DLNA (need Wi-Fi), HiBy Link (control from the HiBy Music phone app) |
| | **USB** | USB mode: **USB DAC** (a computer or phone plays through the HiBy) or **Storage** (they see the SD card as a drive); connection status; **USB only (don't charge)** |
| System | **General** | Info (model, ByOS version, songs, albums, installed apps, storage, free memory, project link), Software Update (**Check Automatically**, once a day, and **Beta Updates**; a red 1 on the Settings icon when a new version is waiting), Date & Time, Language (13 languages or "same as the system"), auto power-off (Sleep Timer, When Idle), **Back up** (1.2: make a backup now, weekly automatic backups, include accounts or not, and the backups on the card with Restore and Delete) |
| | **Display & Brightness** | brightness slider, Auto-Lock (screen-off time; music keeps playing) |
| | **Lock Screen** (1.2.8) | on or off (off at first), *Customize* (clock, colour, wallpaper), wallpaper, code and when it is asked, what is playing, Control Center: see [Lock screen](#lock-screen) below |
| | **Sound** | Gain, Line Out (with a confirmation), Balance, Play Mode (in order, repeat song, repeat list, shuffle), Gapless, Crossfade (one turns the other off), ES9219 DAC **Digital filter** (8 filters), MSEB, EU high-volume warning, Reset sound settings |
| | **Battery & power** | Power mode: **Low Power** (30 Hz panel, brightness capped at 40 %) and **Normal** (45 Hz, like HiBy's firmware); USB only (don't charge) |
| ByOS | **Music Library** | counts, *Find New Music Automatically*, *Library on the SD card* and *Cover cache on the SD card* (reboot to apply) |
| | **Home Screen** | live preview, icon size, columns, app names, page dots, dock background, dim the wallpaper, wallpaper (images from `SD/Pictures`), widgets page, reset the home screen |
| | **Gestures** | the action of each edge (bottom in apps, bottom on the home screen, top-left, top-right, left edge, right edge) with an animated preview: swipe from the edge on the page to see it |
| | **Control Center** | which controls appear, in two groups: Airplane Mode, Noise Control, Bluetooth, Wi-Fi, USB only, Power mode; then USB DAC, Digital filter, Files, Settings |
| | **Keyboard** | height (Compact, Normal, Tall), number row, **Keyboards**: one per interface language (13), turn on the ones you use; see [the keyboard guide](../../docs/KEYBOARD.md) |
| | **Developer** | ADB: Off, Wi-Fi (shows the address to `adb connect`) or USB |

<p align="center">
  <img src="../../docs/media/apps/settings/02_settings_more.png" width="160" alt="Settings, scrolled">
  <img src="../../docs/media/apps/settings/08_display.png" width="160" alt="Display and Brightness">
  <img src="../../docs/media/apps/settings/11_streaming.png" width="160" alt="Streaming">
  <img src="../../docs/media/apps/settings/03_general.png" width="160" alt="General">
  <img src="../../docs/media/apps/settings/13_control_center.png" width="160" alt="Control Center">
</p>
<p align="center">
  <img src="../../docs/media/apps/settings/16_music_library.png" width="160" alt="Music Library">
  <img src="../../docs/media/apps/settings/04_info.png" width="160" alt="Info">
  <img src="../../docs/media/apps/settings/05_software_update.png" width="160" alt="Software Update">
  <img src="../../docs/media/apps/settings/15_keyboard.png" width="160" alt="Keyboard">
  <img src="../../docs/media/apps/settings/18_donate_qr.png" width="160" alt="Support the project">
</p>

## How to use

1. Open **Settings** and tap a row to open its page (iOS push transition).
2. Toggles and choices apply at once. A change that the player refuses slides back, with a
   short notice.
3. Go back with **‹ Settings** or by swiping in from the left or right edge.
4. USB mode, Line Out and the EU volume warning ask for confirmation first.
5. Gestures: on the Gestures page, tap an edge to choose its action, and swipe from that edge
   to watch the preview.

System gestures: back from either edge; swipe up from the bottom bar to go home; swipe up and
hold still for 1 s for multitasking.

## Settings and options

Everything above. ByOS's own settings are saved in `/usr/data/hibymod/` (for example
`shell/launcher.conf` for the home screen and gestures); the player's settings are saved by
the player in `/usr/data/user.ini`, exactly as when you change them in HiBy's own screens.

## Tips

- **USB only (don't charge)** is handy for long sessions as a desk DAC: the HiBy runs from USB
  power and the battery is spared. It is also a Control Centre button.
- The 8 DAC filters need ByOS 0.5.4 or later (patched DAC driver); with the stock driver
  only 2 are available, and the page says so.
- *Library on the SD card* makes big libraries faster and saves wear on the internal memory;
  it needs a reboot and a library rescan.
- Keep **ADB** off when you don't use it.

## Lock screen

**Settings › Lock Screen** (since 1.2.8). Off until you turn it on. ByOS then locks every time the
screen goes off, whatever is open: the home screen, one of its apps, HiBy's own screens or an
installed app. When the screen comes back on:

<p align="center">
  <img src="../../docs/media/apps/system/16_lock_screen.png" width="200" alt="Lock screen: date, stretched clock and what is playing">
  <img src="../../docs/media/apps/system/17_lock_editor.png" width="200" alt="Editing it: the corner stretches the clock">
  <img src="../../docs/media/apps/system/18_lock_code.png" width="200" alt="The code">
</p>

- the date, a large clock and, if you like, what is playing with its controls;
- **swipe up** to unlock: you are exactly where you were. With a code, the pad comes first;
- **swipe down** from the top for the Control Center (it can be turned off here: anything that opens
  an app asks for the code first);
- **touch and hold** to edit it.

**The editor** (also *Customize* on this page) works on the real thing: drag the corner of the clock
to stretch it (only its straight parts grow, so the strokes stay even) and the clock to move it up or
down. Four groups below: **Clock** (8 styles and the thickness), **Color** (16, glass or solid),
**Wallpaper** (the home screen's, Aurora, or a picture from the card's `Pictures` folder) and **More**
(date, what is playing, alignment). *Cancel* leaves everything as it was. White text turns dark by itself on a bright
picture.

**Code**: 4 or 6 digits, asked at once or 1, 5, 15 or 60 minutes after the screen goes off, and always
after the player starts. From the fifth wrong one it makes you wait, longer each time (30 seconds to 1 hour); the wait
goes on through a restart.

Forgot it? With a computer, create an empty file called `reset-pin` (or `quitar-pin`) in the `ByOS`
folder of the card. When the card is back in the HiBy the code is removed; nothing else is.

- The code is kept only as a salted hash (PBKDF2-SHA256), never in backups, and restoring a backup
  keeps the code the player has at that moment. It stops somebody who picks the player up; it does not
  encrypt the music or the settings, and a short code cannot resist somebody with the player's files
  and a computer.
- It can never lock you out: with a damaged settings file, or after three restarts in a row while
  locked, ByOS starts without it.
- Settings: `/usr/data/hibymod/shell/lock.conf`; wallpaper: `lock_wall.raw` next to it. Source:
  `src/lock.inc.c`, `src/lock_ui.inc.c` (its look) and `src/lockclock.inc.c` (the clock).

## Headphones

**Settings › Headphones** (Connections, between Bluetooth and Streaming; since 1.2) controls
your Bluetooth headphones from the HiBy: battery of each earbud and the case, noise control,
EQ, gestures, auto-pause, find, name and firmware. The row shows the name of the connected
headphones. It is a page of Settings, not an app: it has no icon on the home screen, in the
dock or in **Apps** (it had one up to 1.2.6, and 1.2.7 came without the page).

<p align="center">
  <img src="../../docs/media/apps/headphones/08_airpods_noise_control.png" width="160" alt="AirPods Pro: batteries and noise control (PC render)">
  <img src="../../docs/media/apps/headphones/05_render_galaxy.png" width="160" alt="Galaxy Buds2 Pro (PC render)">
  <img src="../../docs/media/apps/headphones/06_render_equalizer.png" width="160" alt="Equalizer (PC render)">
  <img src="../../docs/media/apps/headphones/07_render_popup.png" width="160" alt="Connection card (PC render)">
  <img src="../../docs/media/apps/headphones/02_supported.png" width="160" alt="Supported Devices">
</p>

*The first four are PC renders of the real drawing code with simulated headphones
(`tests/buds_render.sh`), not photos of the device. The last one is a screenshot of an
earlier version: the list has more models now.*

What is on the page:

- **My Headphones**: the connected ones first, with their battery (left / right / case).
- **Supported Devices**: every model by brand, with what works on each one.
- For each pair, a drawing of the product and battery rings for left, right and case (or one
  ring for headphones): grey when disconnected, a bolt while charging, red at 20 % or less.
  Below them, only what the model supports:
  - **Noise Control**: its modes (Off, Noise Cancellation, Transparency or Ambient Sound,
    Adaptive) and the level of the selected one; Conversation Awareness on some AirPods;
  - **Press and Hold** (the noise modes it cycles between, on AirPods and Beats) or
    **Gestures** for each side; **Block Touches** on Galaxy Buds;
  - **Equalizer** with its presets (and three custom bands on some Nothing and CMF models),
    **Bass Boost** and **Low Latency Mode**;
  - **Automatic Ear Detection**, **Pause When Removed** (taking an earbud out pauses the
    music, putting it back resumes it) and **Ear Tip Fit Test**;
  - **Find My Earbuds** (a loud sound, with a warning first), **Name**, **About** (model,
    firmware, serial number, address), **Connect** and **Disconnect**.

In the rest of ByOS:

- **Connection card**: when headphones connect, a card with their batteries slides up, once
  per connection. Tap it to open the page (from inside a ByOS app, it opens when you go back
  to the home screen).
- **Status bar** of the home screen and of ByOS's apps: their battery.
- **Batteries widget**: the HiBy and the headphones (small), or the HiBy, left, right and
  case (medium and large). Tap it to open the page; without headphones it opens Battery &
  Power.
- **Noise Control** in the Control Centre: tap it for the next mode; touch and hold it for a
  card with all the modes of those headphones and, at its bottom, **Headphone Settings**,
  which opens the page. If 1.2.7 took this button out of your panel, 1.2.8 puts it back once,
  after Airplane Mode; you can remove it again in Settings › Control Center.
- The **AutoEq** search of the parametric EQ starts with the name of the connected
  headphones.

How to use it:

1. Turn Bluetooth on and pair the headphones in **Settings › Bluetooth**.
2. When they connect, the card shows their batteries. Tap it, or open **Settings ›
   Headphones** and tap their name.
3. Changes show at once. If the headphones refuse one, it goes back, with a short notice.

While Bluetooth is off, the page asks you to turn it on and the helper program that talks to
the headphones (`hibybudsd`) is stopped, which leaves its memory free. It starts again a few
seconds after you turn Bluetooth on (since 1.2.8).

| Brand | What works |
|---|---|
| Apple / Beats | battery, ear detection, noise control and adaptive level on the models that have them, press-and-hold cycle |
| Samsung Galaxy Buds | battery, ear detection, noise control (and its level on some models), EQ presets, touch lock, touch-and-hold action per side, find |
| Nothing / CMF | battery, noise modes and level, EQ presets and custom EQ, bass, in-ear detection, low latency, gestures, find, fit test |
| Anker Soundcore | battery; noise control and EQ presets, which can be changed on some models and are read-only on the others |
| Huawei / Honor | battery, noise control and level, ear detection |
| OPPO / realme | battery, gestures, find |
| Bose | battery; listening modes (Quiet, Aware, Immersion) or noise cancelling level; a few models are read-only |
| Sony (WH/WF-1000XM3 to XM6, LinkBuds) | read-only for now: battery, ambient sound control and EQ are shown but not changed until captures confirm the protocol |
| Google Pixel Buds and any other Google Fast Pair headset | battery, model and firmware |

The table of every model, generated from the code, and how it all works are in
[docs/HEADPHONES.md](../../docs/HEADPHONES.md).

Limits:

- It passes its tests on the PC and in the QEMU harness against **simulated** headphones. The
  battery and the status bar have been seen with real ones, but not every brand has been
  checked yet.
- Some headphones cannot be paired yet (Galaxy Buds, Soundcore Q30, AirPods): see the
  [known issues](../../README.md#known-issues).
- JBL is not supported (the ones with Fast Pair show their battery).
- Not available: the features that need an Apple device (hearing health, transparency
  customisation), "find" and per-side press-and-hold actions for AirPods, and the game mode
  and 360 audio of Galaxy Buds.
- Open question, the same as in [Wireless](../wireless/README.md): whether the player
  switches its audio output after a connection started by ByOS.

## Limitations / known issues

- The player's settings (Sound, Display, Battery, USB) are read from and written to the
  stock player through its settings API (v7), as in the screenshots above. If the player does
  not answer, the pages show the saved values greyed out with the notice "The player's
  settings are not responding".
- Brightness, screen-off, idle power-off and the library update mode are new keys proposed for
  the next library version; until it knows them they are shown greyed out with the saved
  value (`docs/research_settings_api.md` §9).
- Going back to the official firmware from Software Update has not been tested; the page
  warns before starting.

## Technical notes

| | |
|---|---|
| Source | `src/settings_app.inc.c` (app frame and ByOS pages), `src/sysset.inc.c` (system, sound, USB, library and about pages), `src/hibyset.inc.c` (player settings API client), `src/settings.inc.c` (home screen settings and wallpaper picker), `src/ota.inc.c` (software update), `src/power.inc.c` (power modes), `src/buds.inc.c` (Headphones), `src/lang/settings_tr.inc.c` |
| Player settings | requests go to `hibymod_disp.so` v7 inside the player (command `S` on `/tmp/hibymod_disp`, request/response files in `/tmp`). One request at a time, at most 4 writes per second (each one rewrites `user.ini` in flash); several changes of the same slider are merged. The UI never waits for the player: values are read from `/usr/data/user.ini` first and refreshed in the background |
| Helpers | `hibysetctl` (command-line client of the same API), `hibywall` (wallpaper thumbnails), `hibybudsd` (headphones, only while Bluetooth is on) |
| Software update | looks for `SD/ByOS/firmware/*.upt` (ByOS) and `SD/hibymod/oficial/*.upt` (official) and uses the official recovery; `/usr/data` is kept |
| Network | none (Info shows the project's GitHub address as text) |

More: `docs/research_settings_api.md`, `docs/research_overclock_power.md`,
`docs/research_hidden_firmware.md`, `docs/HEADPHONES.md`.

## Links

- [All apps](../README.md)
- [Wireless](../wireless/README.md)
- [Main README: install, update and recovery](../../README.md)
