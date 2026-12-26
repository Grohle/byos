<p align="center">
  <img src="docs/media/byos_intro.gif" width="480" alt="ByOS boot animation">
</p>

<h1 align="center">ByOS</h1>

<p align="center">
  <b>An iOS-style system for the HiBy R3 II: a new home screen, gestures, a Control Center, widgets and apps, running on top of the stock player.</b>
</p>

<p align="center">
  <a href="https://github.com/Grohle/byos/releases/latest"><img src="https://img.shields.io/github/v/release/Grohle/byos?color=5E5CE6&label=release" alt="Latest release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-free%20non--commercial-333333" alt="Free non-commercial licence"></a>
  <img src="https://img.shields.io/badge/device-HiBy%20R3%20II%202025-000000" alt="HiBy R3 II 2025">
  <img src="https://img.shields.io/badge/SoC-Ingenic%20X1600%20MIPS-555555" alt="Ingenic X1600">
  <img src="https://img.shields.io/badge/languages-13-555555" alt="13 languages">
  <img src="https://img.shields.io/badge/built%20with-AI%20agents-BF5AF2" alt="Built with AI agents">
</p>

<p align="center">
  <a href="https://buymeacoffee.com/grohle"><img src="docs/media/donate.svg" height="52" alt="Buy me a coffee"></a>
</p>

---

ByOS (formerly HiByOS) is a community firmware for the **HiBy R3 II (2025)** digital audio player. It keeps
HiBy's own music player and audio path exactly as they are and builds a new system around
them:
- an iOS-style home screen with a dock for up to four apps and a widgets page;
- system-wide gestures and a multitasking switcher;
- a lock screen with a clock you can stretch, your own wallpaper and an optional code;
- a Control Center with Airplane Mode, headphone noise control, Bluetooth and a wide player;
- a new Music app with synced lyrics, cover-art search, a tag editor, history and Last.fm /
  ListenBrainz scrobbling;
- its own sound editors (equalizer, MSEB, parametric EQ with AutoEq profiles) and a
  tube-amp DAC app;
- Books (e-books and audiobooks), Podcasts, Vinyl (free music), Gutenberg, Radio, Files and
  **Online Music (beta)**;
- an app store: the included apps come preinstalled and can be updated or uninstalled;
- backups of your settings, home screen, sound presets and sources, on the SD card, the
  computer, the phone or Google Drive;
- the **ByOS** app for the computer and the phone: the HiBy's library, playlists, organizing
  (artist names, covers, lyrics), backups and installing ByOS;
- over-the-air updates from this project's releases, with an optional beta channel;
- a long list of fixes and hidden features unlocked from the stock firmware.

Everything is written for a 57 MB RAM, 320×480 device and tested on the real player, frame
by frame, so that it runs faster and smoother than the stock interface. The screenshots on
these pages come from a real HiBy R3 II (2025), except those of the glass look of 1.2.8 and a
few others, drawn by the same code on a PC with example data (the notes under the pictures
say which).

> **A project directed by [Grohle](https://github.com/Grohle) and executed mostly by AI
> agents.** Grohle set the goals, the design direction and the quality bar ("don't stop
> until it impresses") and tested every build on the device. The reverse engineering, the
> C code, the tools and this documentation were produced by AI coding agents under that
> direction.

<p align="center">
  <img src="docs/media/apps/system/14_home_glass.png" width="200" alt="Home screen">
  <img src="docs/media/apps/system/15_control_center_glass.png" width="200" alt="Control Center">
  <img src="docs/media/apps/system/16_lock_screen.png" width="200" alt="Lock screen">
  <img src="docs/media/apps/music/20_now_playing_glass.png" width="200" alt="Now Playing">
</p>

## Contents

- [Apps](#apps)
- [Install ByOS (step by step)](#install-byos-step-by-step)
- [Update, uninstall and recovery](#update-uninstall-and-recovery)
- [What it does](#what-it-does)
- [Installing apps](#installing-apps)
- [ADB and developer tools](#adb-and-developer-tools)
- [Building from source](#building-from-source)
- [How it works](#how-it-works)
- [Porting ByOS to other players](#porting-byos-to-other-players)
- [Known issues](#known-issues)
- [Support the project](#support-the-project)
- [Licence](#licence)

## Apps

Every app has its own page with screenshots, a step-by-step guide, its settings and its
known limitations: see the **[app index](apps/README.md)**.

| | App | What it does | Status |
|---|---|---|---|
| <img src="docs/media/apps/icons/music_64.png" width="32" alt=""> | [Music](apps/music/README.md) | Apple Music-style library, mixes, Now Playing with synced lyrics, tag editor | Beta |
| <img src="docs/media/apps/icons/files_64.png" width="32" alt=""> | [Files](apps/files/README.md) | File manager for the SD card and internal storage, image viewer, text editor | Stable |
| <img src="docs/media/apps/icons/books_64.png" width="32" alt=""> | [Books](apps/books/README.md) | EPUB / TXT reader, audiobooks, free catalogs you can add (OPDS) | Beta |
| <img src="docs/media/apps/icons/gutenberg_64.png" width="32" alt=""> | [Gutenberg](apps/gutenberg/README.md) | Project Gutenberg books and LibriVox audiobooks, to download and read | Beta |
| <img src="docs/media/apps/icons/freemusic_64.png" width="32" alt=""> | [Vinyl](apps/freemusic/README.md) | Free and Creative Commons music (Internet Archive, Jamendo, your own sources), with format and quality | Beta |
| <img src="docs/media/apps/icons/radio_64.png" width="32" alt=""> | Radio ([docs/RADIO.md](docs/RADIO.md)) | Internet radio: the Radio Browser directory, a built-in list of European public radio (HLS included), your own sources and stations | Beta |
| <img src="docs/media/apps/icons/podcasts_64.png" width="32" alt=""> | Podcasts ([docs/PODCASTS.md](docs/PODCASTS.md)) | 775 shows built in (Spanish, English and French first) that open without Wi-Fi, the Apple Podcasts directory, your own sources (RSS, OPML), follow, download, listen while it downloads, resume | Beta (new sources in 1.2) |
| <img src="docs/media/apps/icons/ytmusic_64.png" width="32" alt=""> | [Online Music](apps/ytmusic/README.md) | **Available in the App Store, not built in.** Search and listen on the HiBy through its DAC: an independent third-party client for YouTube Music that runs on the device (no relay, PC or account needed; search, shelves, albums, artists, playlists), plus an optional LAN relay for personal account cookies | Beta (App Store) |
| <img src="docs/media/apps/icons/dac_64.png" width="32" alt=""> | DAC ([docs/DAC_APP.md](docs/DAC_APP.md)) | USB DAC mode as a tube amp: tubes that warm up, nixie sample rate, VU needles on the real signal, gain and filter knobs | New in 1.1 |
| <img src="docs/media/apps/icons/wavify_64.png" width="32" alt=""> | Wavify ([research](docs/research_spotify_client.md)) | The HiBy as a Spotify Connect speaker (Premium), your playlists and playlist import | Prototype (not on the home screen yet) |
| <img src="docs/media/apps/icons/settings_64.png" width="32" alt=""> | [Settings](apps/settings/README.md) | Player and system settings, USB DAC, headphones, home screen, gestures, Control Center, keyboard, backups, updates (the old Customize app is now part of it) | Beta |
| <img src="docs/media/apps/icons/wireless_64.png" width="32" alt=""> | [Wireless](apps/wireless/README.md) | Wi-Fi and Bluetooth | Beta |
| <img src="docs/media/apps/icons/appstore_64.png" width="32" alt=""> | [Apps](apps/store/README.md) | App store: repositories, `.hpk` files, SD card installs, backups, updates of the included apps | Beta |
| <img src="docs/media/apps/icons/navegador_64.png" width="32" alt=""> | [Browser](apps/navegador/README.md) | NetSurf web browser | Experimental (blocked) |
| <img src="docs/media/apps/icons/hola_64.png" width="32" alt=""> | [Hello](apps/hola/README.md) | Example app for developers | Stable (example) |

## Install ByOS (step by step)

> ⚠️ **At your own risk.** ByOS has been developed and tested on one HiBy R3 II (2025)
> with the official firmware of 2 March 2026. It never touches the bootloader or HiBy's
> recovery, so you can always reinstall the official firmware from the SD card.

> **Start from the official firmware v1.3.** ByOS was built and tested starting from a
> player that already had HiBy's official **v1.3** installed. Install v1.3 first if your
> player has another version (in the stock menus: **System › About** shows the version;
> **System › Firmware update** installs it).

**No computer?** The Android app **[ByOS for Android](android/hibyos-install/README.md)** does
steps 1 to 4 on your phone: it downloads the official v1.3, builds ByOS on the phone and
sends it to the player over Wi-Fi (the player's own "Import Music via Wi-Fi" screen) or lets
you copy it by hand. Get the APK and its SHA-256 from the project's releases page.

**On Windows?** The **[ByOS for Windows](desktop/README.md)** app (preview) does the same from
your computer over the USB cable: it downloads the official v1.3 (or uses the file you pick),
builds ByOS and installs it. It also manages the SD card, the music library and playlists.

Both apps are now simply **ByOS** (**ByOS 1.3.0** for Android, **ByOS for Windows 0.10.0**):
a **Library** of what is on the HiBy (music, podcasts, audiobooks, e-books, videos),
**Playlists** with mixes made from your listening, **Organize** (unify artist names, find
missing covers and lyrics, then send them to the HiBy with its library database regenerated),
**backups**, and a HiBy that stays remembered when it is unplugged or changes Wi-Fi address.
They find which player you have (or ask), and name the exact official firmware a clean install
starts from. Turn on **Beta Versions** in About to also get the betas.
Download `ByOS.exe` from the releases page and double-click it: one file,
nothing else to install (it carries its own Node.js, Java and adb).

**Why do I have to build the firmware myself?** HiBy's firmware belongs to HiBy, so this
project does not share it, not even modified. You download the official firmware from HiBy
and a script adds ByOS to *your* copy. It takes one command and about 5 minutes.

### What you need

| | |
|---|---|
| Player | HiBy R3 II (2025), battery above 50 % |
| microSD card | one the player already uses, with at least 100 MB free |
| Computer | any computer with a web browser (Windows, macOS or Linux) |
| Account | a free [GitHub](https://github.com/signup) account, only if you use option A below |

### Step 1. Download the official firmware

1. Download the official **R3 II (2025)** firmware from HiBy's website. The file is called
   `r3ii_2025.upt` (about 47 MB).
2. Keep this file somewhere safe and **never rename or edit it**. It is also what you use
   to go back to the official firmware.

### Step 2. Build the ByOS firmware

Choose **one** option.

#### Option A: in your browser with GitHub Codespaces (recommended, nothing to install)

1. Open <https://github.com/Grohle/byos> and sign in.
2. Click the green **Code** button, open the **Codespaces** tab and click
   **Create codespace on main**. A code editor opens in your browser after a minute or two.
3. Drag `r3ii_2025.upt` from your computer into the **file list on the left** of the
   editor. Drop it on the empty space, not inside a folder. Wait until the upload finishes.
4. Click in the **terminal** at the bottom of the editor. If you don't see one, press
   <kbd>Ctrl</kbd>+<kbd>`</kbd>. Paste these two lines and press <kbd>Enter</kbd>:

   ```bash
   sudo apt-get update && sudo apt-get install -y squashfs-tools
   bash tools/build_hibyos.sh r3ii_2025.upt
   ```

5. Wait for the message **`Done: out/r3ii_2025.upt`**. If it says *"This is not the
   supported official firmware"*, see [Troubleshooting](#troubleshooting).
6. In the file list, open the `out` folder, right-click **`r3ii_2025.upt`** and choose
   **Download**.
7. Your browser saves it as `r3ii_2025.upt`, the **same name as the official file**. To
   avoid mixing them up, rename the download to `hibyos_r3ii_2025.upt` for now; you will
   rename it back in step 4.
8. Delete the codespace when you're done: <https://github.com/codespaces> › **⋯** ›
   **Delete**. Your copy of the firmware is deleted with it.

#### Option B: on Windows with WSL

1. Open **PowerShell** and run `wsl --install -d Ubuntu`. Restart if asked, then open
   **Ubuntu** from the Start menu and create a user.
2. In the Ubuntu window, run (replace `YOUR_NAME` with your Windows user name):

   ```bash
   sudo apt-get update && sudo apt-get install -y git squashfs-tools python3-venv
   git clone https://github.com/Grohle/byos && cd byos
   bash tools/build_hibyos.sh /mnt/c/Users/YOUR_NAME/Downloads/r3ii_2025.upt
   ```

3. When it says **`Done`**, the ByOS firmware is at `\\wsl$\Ubuntu\home\<user>\byos\out\r3ii_2025.upt`.
   Paste that path in File Explorer's address bar to find it.

#### Option C: on Linux

```bash
sudo apt-get install -y git squashfs-tools python3-venv   # or your distribution's equivalent
git clone https://github.com/Grohle/byos && cd byos
bash tools/build_hibyos.sh ~/Downloads/r3ii_2025.upt
```

The result is `out/r3ii_2025.upt`. macOS cannot run the build directly: use option A.

### Step 3. Download the ByOS files for the SD card

1. Open the [latest release](https://github.com/Grohle/byos/releases/latest).
2. Under **Assets**, download **`ByOS-sd-<version>.zip`**.
3. Unzip it. You get a folder called **`ByOS`**.

### Step 4. Copy the files to the SD card

1. Connect the player to the computer with USB and choose **USB storage** on the player,
   or put the card in a card reader.
2. Optional but recommended: check the card for errors. On Windows, right-click the
   card's drive in File Explorer › **Properties** › **Tools** › **Check**. File-system
   errors can make the player restart while it reads the card.
3. Copy these two items to the **root of the card** (the top level, not inside a folder):
   - the ByOS firmware from step 2, named exactly **`r3ii_2025.upt`** (rename
     `hibyos_r3ii_2025.upt` back to that name);
   - the **`ByOS`** folder from step 3.

   The root of the card should then look like this:

   ```
   SD card
   ├── ByOS/            <- from the release zip
   ├── r3ii_2025.upt      <- the firmware YOU built (not the official one)
   └── (your music and other folders, unchanged)
   ```

4. Eject the card safely, then unplug the USB cable.

### Step 5. Install

> ⚠️ **Set HiBy's theme to Dark before installing (especially from scratch).** In the stock
> settings, turn **Theme color off** and choose the **Dark** theme. Installing from scratch
> while the player is in the light theme can fail to enter ByOS after the restart (you only
> see HiBy's original menu). If that happens, switch the player to the Dark theme and restart
> until this is fixed.

1. On the player, open **System › Firmware update › Via SD-card** (the stock menu) and confirm.
2. The player restarts and shows an update progress bar for **about 1 minute**.
   **Do not turn it off or remove the card.**
3. It restarts again and plays the **ByOS boot animation**. The first boot takes a few
   seconds longer, because ByOS copies its files from the `ByOS` folder.
4. The ByOS home screen appears. Done.

After installing:
- **Keep the `ByOS` folder on the card.** It is used for updates and for some caches.
- You can delete `r3ii_2025.upt` from the card.
- Recommended: in HiBy's music settings, set the library update to **Manual**. Big
  libraries then don't rescan at every boot. If you change a lot of music on the card
  (or format it), set it back to **Automatic** once (**Settings › Music Library**) so the
  library catches up.
- ByOS follows the system language. To pick another one, open **Settings › Language**.

> **If the interface shows errors** (HiBy's own menus appearing over ByOS, a light or
> tinted look, the home screen not taking over), open HiBy's stock settings, turn
> **Theme color off** and choose the **Dark** theme, then restart. ByOS is drawn for
> HiBy's dark theme without the colour tint. It sets both at every start, but a factory
> reset brings back the defaults until the next restart. **Known issue:** a fresh install
> done while the player is in the light theme may not enter ByOS at all (the original HiBy
> menu appears); changing the theme to Dark and restarting recovers it.

**First steps:**
- Swipe up from the bottom bar to go home.
- Swipe down from the top-left corner for the Control Center.
- Swipe down from the top-right corner for the player.
- Swipe from the left or right edge to go back.
- Swipe right from the home screen for widgets.

## Update, uninstall and recovery

### Updating to a new version

**Over the air (easiest).** With Wi-Fi on, open **Settings › General › Software Update** and
tap **Check for Updates**. ByOS downloads the update from this project's GitHub releases,
checks its signature (ed25519) and installs it. Only ByOS's own files are downloaded,
never HiBy's firmware.

**Beta versions.** On the same page, turn on **Beta Updates** to get the betas (marked
*Pre-release* on the releases page) as online updates too. Turn it off to stay on the stable
versions; the next stable version then reaches you as usual. ByOS installed from a beta's SD
files starts with the switch on. Details: [docs/OTA.md](docs/OTA.md) ("Channels").

**The apps included with ByOS** (Podcasts, DAC, Books, Vinyl...) are updated with
ByOS itself: when a new version exists, the **Apps** store shows **UPDATE** on them and a
**ByOS x.y.z** row, which opens Software Update.

**By hand.** Each release says whether the firmware changed.
- **Only the SD files changed:**
  1. Replace the `ByOS` folder on the card with the new one.
  2. Restart the player.

  The new version is installed during start-up, followed by one automatic restart.
- **The firmware changed too:**
  1. Repeat steps 2 to 5 with your official `r3ii_2025.upt`, using the new version of the
     repository (option A: create a new codespace).
  2. Instead of HiBy's update menu, you can also put the new firmware at the root of the
     card and use **Settings › Software update** in ByOS.

Your settings are kept in both cases: home layout, wallpaper, widgets, gestures, Control
Centre, power mode, DAC filter and installed apps.

### Going back to the official firmware

1. Copy the **official, unmodified** `r3ii_2025.upt` to the root of the card.
2. On the player, open **Settings › Software update** in ByOS, choose the official
   firmware and confirm. HiBy's own **Firmware update › Via SD card** menu also works.
3. Your music and the card are not touched.

### Troubleshooting

| Problem | What to do |
|---|---|
| The build says *"This is not the supported official firmware"* | Your `.upt` is a different version or was changed. Download it again from HiBy. ByOS only patches the exact supported version, so that nothing unexpected is written to your player. |
| HiBy's menus show over ByOS, the look is light or tinted, or the home screen does not appear | In HiBy's stock settings turn **Theme color off** and pick the **Dark** theme, then restart (see the note in Step 5). After a factory reset this is the usual cause. Since 1.2.6 ByOS also works with HiBy's **Light** theme: if you pick Light in HiBy's own settings, ByOS keeps it and only HiBy's own pages are light. |
| The screen turns off or the player switches off by itself | These are HiBy's **Auto-Lock** and **auto power-off when idle** (5 minutes by default after a reset). Change them in **Settings › Display & Brightness** and **Settings › General › Auto Power-Off**. |
| The screen is frozen | Hold the power button for about 10 seconds until the player turns off, then turn it on again. |
| The player keeps restarting | After three failed starts in a row ByOS starts in **safe mode**: HiBy's original look, without ByOS. A start fails when ByOS never got as far as its home screen, or when the player crashed in its first two minutes; switching the player off (even by holding the power button) once the ByOS home screen has appeared does not count. To leave safe mode, use the `NORMAL` command below. |
| HiBy's settings were lost (light theme, language and region asked again) after the player was switched off by force | Since 1.2.6 ByOS keeps a copy of HiBy's settings and puts it back at the next start. HiBy's own **Restore factory settings** is respected. |
| ByOS does not start at all | Use a command file (below). As a last resort, use `REINSTALL` with the official firmware at the root of the card. |
| Something else went wrong | Look in the card's `hibymod/logs/` folder and in `ByOS/install.log`, and attach them to an [issue](https://github.com/Grohle/byos/issues). |

**Command files.** For problems that happen while the player starts:
1. Put the card in a computer.
2. Create a folder called `hibymod` at the root of the card, if it does not exist.
3. Inside it, create an **empty file** with one of the names below. Windows may add `.txt`;
   that's fine.
4. Put the card back in the player and turn it on.

The player applies the command once and renames the file to `<name>.done`.

| File name | Effect |
|---|---|
| `SAFE` | start in safe mode (HiBy's original look) |
| `NORMAL` | leave safe mode |
| `NO_SHELL` | start without the ByOS interface; `SHELL_ON` turns it back on |
| `REINSTALL` | reinstall the `r3ii_2025.upt` that is at the root of the card (put the official one there to go back to stock) |
| `ADB_WIFI` | turn on ADB over Wi-Fi |

## What it does

### A new system on top of the stock player

- **Glass and springs** (new in 1.2.8). The Control Center, alerts, menus, notices, the volume
  indicator and the lock screen are panes of clear glass that bend and light up the picture
  behind them. What moves, moves on springs and follows your finger: the Control Center comes
  down control by control and stretches if you pull further, apps open out of their icon and go
  back into it, lists give and bounce back at either end, and the volume indicator gives like
  rubber at its limit. A finger can catch any animation half way.
- **Lock screen** (new in 1.2.8, Settings › Lock Screen; off until you turn it on). When the screen
  comes back on you see the date, a large clock and what is playing, with its controls; swipe up
  and everything is as you left it.
  - **Edit it** by touching and holding it, or with *Customize* in Settings: drag the corner of the
    clock to stretch it and the clock itself to move it; 8 styles, 16 colours, glass or solid,
    thickness and alignment; wallpaper: the home screen's, Aurora or any picture from the card's
    `Pictures` folder.
  - **Code** (optional) of 4 or 6 digits, asked at once or 1 minute to 1 hour after the screen goes
    off. Wrong codes bring longer and longer waits. If you forget it, create an empty file called
    `reset-pin` in the card's `ByOS` folder with a computer: the code is removed and nothing else is
    lost. It keeps the player from curious hands; it does not encrypt the card.
- **Boot animation.** The ByOS logo animation loops on a black background while the
  system starts, and hands over to the home screen without a visible cut.
- **Home screen.**
  - iOS-style pages and a dock for up to four apps: Books, Now Playing and Music to start with;
  - long-press an app for its menu: **Open**, **Edit Home Screen** and **Uninstall**;
  - wallpapers from the SD card (9 included);
  - 3 to 5 columns and three icon sizes;
  - an edit mode with the jiggle animation: the icon you hold follows your finger and swings with
    it, and the others make room;
  - apps fill the grid from the top left, with no empty pages.
- **Widgets page** (swipe right from home):
  - small and medium iOS-style widgets: battery rings, now playing, listening stats,
    recently added, library and storage;
  - edit them like apps: remove, add from a gallery, reorder; or turn the page off.
- **Gestures, all configurable** (Settings › Gestures, each with an animated demo). The
  defaults:
  - **left or right edge:** back, with a bubble that follows your finger;
  - **swipe up from the bottom bar:** home; **swipe up and hold:** the multitasking
    switcher with the current app and the player;
  - **down from the top-left:** Control Center; **down from the top-right:** the player;
  - **left/right between the player and the Control Center:** switch between them;
  - **up in either of them:** back to home.
- **Control Center (iOS 26 style).** It opens following your finger over a blurred copy of
  the screen. It has:
  - **Now Playing** with the real track, its cover and ⏮ ⏯ ⏭. Touch and hold it (or use
    Settings › Control Center) for the **wide player**: it takes the right-hand column too,
    with a bigger cover, the format and quality, a progress bar and bigger controls;
  - a brightness slider that behaves like iOS;
  - **Airplane Mode**: turns Wi-Fi and Bluetooth off and, when you turn it off, back on only
    the ones that were on. If you are using ADB over Wi-Fi it asks first;
  - **Noise Control**: tap it for the next noise mode of your connected headphones (only the
    modes they support: off, noise cancelling, transparency, adaptive). Touch and hold it for
    a card with all of them, under their brand's names (AirPods: Noise Cancellation, Adaptive,
    Transparency; Bose: Quiet, Immersion, Aware), and a link to **Settings › Headphones**.
    Without headphones, or with a model that has no noise control, it is dimmed and tells you
    why when tapped;
  - a **Bluetooth** module that shows whether Bluetooth is on or, with headphones connected,
    their name and battery: tap it to switch Bluetooth;
  - round controls: **USB only (don't charge the battery)**, **power mode**, **USB DAC**,
    Wireless, **DAC filter**, Files and Settings.

  You choose and order the controls in Settings › Control Center. Touch and hold a control
  to open its page in Settings; from inside an app, controls that open another app close
  the current one first (only one app runs at a time).
- **Music app.** An Apple Music-style library:
  - albums in a cover grid; artists, songs, genres and recently added;
  - album pages, search, and a mini-player;
  - mixes and "song radio" generated from your listening;
  - **History** grouped by day and **Most played** (new in 1.1).
- **Scrobbling** (new in 1.1, Settings › Scrobbling) to **Last.fm** and **ListenBrainz**:
  a play counts after half the song or 4 minutes of real listening; plays wait offline (up to
  2000) and are sent with their original time when Wi-Fi is back. Last.fm uses your own API
  key for now (the page shows the steps and a QR); sign-in is approved on your phone with a QR.
  See [docs/SCROBBLING.md](docs/SCROBBLING.md).
- **Sound editors** (new in 1.1, Settings › Sound), replacing HiBy's: the **equalizer**
  (styles and a 10-band curve), **MSEB** (its 10 controls, range and presets) and the
  **parametric EQ** (drag the bands on the curve, presets, Equalizer APO / AutoEq files). The
  PEQ can **search AutoEq** by headphone name (about 8,800 profiles), starting with the
  headphones you have connected, and apply the result in one tap. 60 popular profiles (Truthear,
  Moondrop, Sennheiser, Sony, Bose QuietComfort...) ship inside ByOS and work without Wi-Fi.
- **DAC app** (new in 1.1). USB DAC mode as a vacuum-tube amp: a power switch that enters
  and leaves DAC mode, tubes that warm up, nixie digits with the sample rate and bit depth the
  computer sends, VU needles on the real signal and knobs for gain and the digital filter.
- **Podcasts** (new in 1.1, more sources in 1.2). 775 popular shows are built in (Spanish,
  English and French first, then other languages), so Discover opens at once and works
  without Wi-Fi, by language and category. Search covers the Apple Podcasts directory, fyyd.de
  and gpodder.net (no account). Add your own sources as in other podcast apps: a feed address,
  an OPML file or a list. Download episodes to the card, start MP3/AAC episodes while they
  download, resume where you left off, new-episode badges, OPML export. See
  [docs/PODCASTS.md](docs/PODCASTS.md).
- **Online Music (beta, available in the App Store)**. An app in the house style to search and
  listen on the player through its DAC, with two source tabs. **It is not built into ByOS:**
  the firmware has only a generic Online Music interface with no service in it, and no icon
  for it. The service comes in a separate package, `org.byos.onlinemusic.yt`, that you install
  from **Apps** (or from a `.hpk` on the card) and can uninstall like any other app. It is an
  independent open-source client, not affiliated with, endorsed or sponsored by Google or
  YouTube (YouTube and YouTube Music are trademarks of Google LLC); you are responsible for
  using it in line with the terms of the service you connect to.
  - **YouTube** (default, on the device): this tab connects to YouTube Music. Search (songs,
    albums, artists, playlists), home shelves, album, playlist and artist pages, a queue with a
    mini player and Now Playing integration, directly on the HiBy. The package's small static
    backend talks to the InnerTube API (`IOS_PRODUCER`/`IOS`/`ANDROID_VR` player), downloads
    AAC in bounded chunks, remuxes it to ADTS `.aac` with ID3 tags on the device, and the stock
    player and DAC play it. No relay, computer or account is needed.
  - **Relay** (optional): the same catalog through the open-source **hibytube** relay
    (`relay/ytmusic/hibytube.py`, ytmusicapi + yt-dlp + ffmpeg) on a computer, Raspberry Pi or
    NAS on the same Wi-Fi, useful for personal `--auth` cookies or as a fallback.
  - Audio is cached on the SD card (300 MB LRU, clearable in the app's settings). 13
    languages, its own icon, settings included in backups. Status **Beta**: tested on PC and in
    the QEMU bench with real YouTube; final DAC/device verification is pending. See
    [docs/YT_MUSIC.md](docs/YT_MUSIC.md) and the
    [relay guide](relay/ytmusic/README.md).
- **Backups** (new in 1.2, Settings › General › Back up). Saves your ByOS and player
  settings, home screen and widgets, Control Center, gestures, keyboard, EQ, MSEB and PEQ
  presets, Vinyl's music sources, app store repositories, radio stations, podcasts, reading
  positions, listening history, headphones and the data of installed apps to
  `ByOS/backup/` on the SD card, by hand or every week. Restore one on the HiBy, or keep and
  restore them from the ByOS app on the computer or the phone, and from Google Drive. Before a
  restore ByOS saves the current state, so a restore can be undone.
- **HiBy's dialogs as ByOS sheets** (new in 1.1): auto power-off, confirmations, the Line Out
  warning, notices, "can't play", working, shutting down and low battery. If ByOS does not
  recognise a dialog within 1.5 s, HiBy's own shows as before.
- **Lyrics and cover art search** from public sources (LRCLIB, iTunes, Cover Art Archive):
  - **synced lyrics** in Now Playing, highlighted line by line; **Find lyrics** searches
    LRCLIB, **Change lyrics** picks another result, **Adjust timing** shifts them with a
    slider and saves the offset in the `.lrc`, and the tag editor has a full lyrics editor;
  - apply to the current song only or to the **whole album**;
  - covers are embedded into FLAC, MP3 and M4A files.
- **Status bar.** Redrawn on every screen, HiBy's included:
  - the time;
  - icons at the same height;
  - a rounded battery;
  - no icon when Wi-Fi or Bluetooth are off;
  - on ByOS's own screens, the battery of the connected headphones, in its own space (since
    1.2.1 it no longer touches the HiBy Link or volume icons).
- **Volume indicator** (Settings › Sound › Volume Indicator): **HiBy** (default) shows the
  player's own volume bar on every screen, ByOS's included; **ByOS** shows an iOS volume
  pill that follows the real level (50 or 100 steps). The pill is still being polished.
- **Volume wheel** (fixed in 1.2.1). HiBy's player turned its own high-volume warning back on
  at every start; hidden under ByOS's screens, it made the wheel do nothing, up or down, above
  the output's threshold. ByOS keeps that warning off (its own volume limit, below, replaces
  it), and if the player ever ignores a turn of the wheel, ByOS applies the change itself and
  writes it to its log.
- **Volume limit** (Settings › Sound), as on iOS and as the EU asks: the volume stops at 50
  until you confirm that you want more; after 20 hours of listening it asks again. It can be
  turned off, with a confirmation. Going above 50 opens **its own centred window** (modal, over
  any app or the home screen; it waits for an answer instead of timing out), even when the
  wheel is turned in a quick burst: ByOS also follows the wheel steps, because the player's
  published level lags behind. Its switch, **High volume warning (EU)**, turns that window off
  (with a confirmation); turning it off does not leave the volume silently capped — the limit
  only stays active while the warning can explain it.
- **Rounded screen corners** on every screen, HiBy's included (Settings › Display &
  Brightness).
- **Home indicator** in the apps: it rises when an app opens and slides away when you
  leave it.
- **Files.** A Finder-like file manager for the SD card and internal storage:
  - multi-select, rename, move, delete with progress, new folders;
  - a text editor and an image viewer.
- **Tag editor.** Edit title, artist, album, album artist, genre, year, track and disc:
  - autocomplete from your library;
  - edit many files at once.
- **iOS keyboard:**
  - a keyboard for each of the 13 interface languages: Latin, Cyrillic, Korean (Hangul),
    Thai, Japanese (romaji to kana) and Chinese (pinyin, simplified and traditional);
    the globe key switches between the ones you turn on ([guide](docs/KEYBOARD.md));
  - adjustable height (drag its top edge) and an always-visible close key;
  - long-press accents and cursor movement on the space bar;
  - its settings are reachable from the keyboard itself.
- **Books.** An Apple Books-style reader for EPUB and TXT, with themes (Original, Sepia,
  Night) and font size, an audiobook player, and an Explore tab with Project Gutenberg,
  LibriVox and any OPDS catalog you add (several are suggested, in many languages).
- **Vinyl.** Search, listen to and download free and Creative Commons music from the
  Internet Archive, Jamendo and sources you add yourself, seeing the format, bit depth and
  sample rate before you download.
- **Gutenberg.** Project Gutenberg books and LibriVox audiobooks, kept as a separate app in
  case Books' built-in catalogs are not enough.
- **Radio.** Internet radio stations from the community Radio Browser directory, a built-in
  list of European public radio (RNE, Radio France, ARD, RAI, BBC and more, HLS streams
  included), station lists you add yourself and your own stations; see [docs/RADIO.md](docs/RADIO.md).
- **Headphones** (Settings › Headphones, between Bluetooth and Streaming; since 1.2, missing
  in 1.2.7). Battery, noise control, EQ, gestures and the other options of AirPods and Beats,
  Galaxy Buds, Nothing and CMF, Soundcore, Bose, Huawei and OPPO headphones, whatever each
  model supports. Sony and some other models are read-only for now, and any other Google Fast
  Pair headset shows its battery. The row in Settings shows the connected headphones' name,
  and an iOS-style battery card appears when they connect (tap it to open the page). Soundcore
  covers 38 models (case battery and EQ presets where the model reports them). The battery
  also shows in the status bar and in the Batteries widget, and the noise control in the
  Control Center. Since 1.2.8 it is only a page of Settings: it has no icon on the home
  screen, in the dock or in Apps. See [Settings](apps/settings/README.md#headphones).
- **App Store.** Install `.hpk` apps from online repositories (this project's by default,
  others can be added) or from the SD card. Every install asks whether it goes on the card or
  on the player, showing the free space of each, and warns before leaving less than the
  recommended minimum free (6 MB on the player, where HiBy keeps its library, playlists and
  settings). Apps can be moved, backed up and uninstalled. The apps included with ByOS (Gutenberg, Vinyl,
  Hello) appear there too, so you can uninstall and reinstall them. Since 1.2 the
  store also shows **UPDATE** on the included apps when ByOS has a new version, and a
  **ByOS x.y.z** row that opens Software Update.
- **13 languages:** English, Spanish, French, German, Italian, Polish, Russian, Ukrainian,
  Japanese, Korean, Thai, and Simplified and Traditional Chinese.

### The ByOS app (Windows and Android)

The app for the computer and the phone installs ByOS and manages the HiBy. Both are simply
called **ByOS** now: **ByOS for Windows 0.10.0** (`ByOS.exe`, one program that carries its
own Node.js, Java and adb) and **ByOS for Android 1.3.0** (`hibyos-install-1.3.0.apk`, which
installs over ByOS Install 1.2.0 and the 1.3.0 beta). Both carry ByOS 1.2.4 and update
themselves from this project's releases (signed and checked):

- **Library**: what is on the HiBy — music, podcasts, audiobooks, e-books and videos.
- **Playlists**: the HiBy's lists, mixes made from your library and listening history, and
  Spotify playlist import. Each song gets a match % against your files (90 % or more is
  added, 60–89 % is suggested), and what is missing (or present) can be exported as `.m3u8`
  or `.csv`.
- **Organize**: artist names written differently grouped with a similarity % (choose the
  name to show and the spellings to show under it); albums without a cover looked up on
  iTunes, MusicBrainz and the Cover Art Archive; songs without lyrics looked up on LRCLIB
  (synced lyrics first). You tick what to use.
- **Send to HiBy**: copies the chosen `cover.jpg` and `.lrc` files next to the songs, keeps a
  copy of the HiBy's library database on the computer and regenerates it with the new names,
  covers and lyrics, then puts it on the HiBy (it is used after the next restart). Songs and
  their files are never changed; lyrics already next to a song are kept.
- **Backups**: list, make, save and restore the HiBy's ByOS backups, to any folder (including
  Google Drive).
- **Remembered HiBy**: stays selected when it is unplugged and is found again by cable or
  Wi-Fi, also at a new address.
- **Your player**: found from the firmware file, over the cable or over Wi-Fi, or chosen by
  you (HiBy R1: coming soon). A clean install names the exact official firmware it starts
  from (R3 II 2025: v1.3 of 2 March 2026) and says why any other file is refused.
- **ByOS kernel** (experimental, **not recommended**): off unless you turn it on and accept its
  warning. **Since 1.2.7 the ByOS files no longer carry it:** on a real R3 II, kernels of this family
  (with CPU frequency scaling) stopped while starting, and there is no button combination to
  recover the player today ([docs/PATCHER.md](docs/PATCHER.md)). Do not install the one in the
  1.2.4 to 1.2.6 files.
- **About**: **Beta Versions** (off in a stable version) brings the next betas of the app and
  of the ByOS files; **All Versions** lists every published app version, older ones included,
  to install on the computer or to download and save on the phone (Android needs the app
  uninstalled first to install an older one). **ByOS versions** (under Check for a newer ByOS)
  lists every published ByOS version, betas with the switch on, to download and use for
  building or reinstalling; the version shipped with the app goes back to the built-in files.

<p align="center">
  <img src="docs/media/apps/byos/01_windows_organize.png" width="270" alt="ByOS for Windows: Organize Library, missing lyrics">
  <img src="docs/media/apps/byos/04_windows_backup.png" width="270" alt="ByOS for Windows: Backups">
  <img src="docs/media/apps/byos/03_windows_updates.png" width="270" alt="ByOS for Windows: Beta Versions and All Versions">
</p>
<p align="center">
  <img src="docs/media/apps/byos/05_android_library.png" width="170" alt="ByOS for Android: Library">
  <img src="docs/media/apps/byos/06_android_playlists.png" width="170" alt="ByOS for Android: Mixes">
  <img src="docs/media/apps/byos/07_android_organize.png" width="170" alt="ByOS for Android: Organize">
  <img src="docs/media/apps/byos/08_android_about.png" width="170" alt="ByOS for Android: All Versions">
</p>

The Windows pictures are the app in its demo mode (example library); the Android ones are
rendered from the app's screens on a PC. More on [ByOS for Windows](desktop/README.md) and
[ByOS for Android](android/hibyos-install/README.md).

### Hidden firmware features, unlocked (low risk)

| Feature | What changed |
|---|---|
| **8 DAC digital filters** | The ES9219 driver forced every filter except one to "fast". ByOS patches the kernel module so all 8 shapes work: fast and slow, linear and minimum phase, apodizing, hybrid, brickwall. Choose one in Settings › Audio & system or from the Control Center |
| Car mode | Plays when USB power appears and turns off when it goes. Now visible in HiBy's System settings |
| Standby, double-tap to wake, no charging in DAC mode | Present in the firmware but hidden; now visible in System settings |
| EU volume warning | Can be turned off, with a hearing-safety confirmation. It removes the prompt only and adds no power. Since 1.2.1 ByOS also keeps it off after each start (the player turned it back on and it blocked the wheel); ByOS's own volume limit replaces it |
| Library and cover cache on the SD card | Faster with big libraries and less wear on the internal memory |
| USB only, no charging | The device runs from USB without charging the battery, for long sessions plugged in |
| Charge limit (new in 1.1) | Settings › Battery & Power: stop charging at 80, 85 or 90 % and resume 5 points below, to spare the battery when the player lives on the charger |
| Power modes | **Low power**: 30 fps animations and brightness capped at 40 %. **Normal**: animations at the panel's full rate |
| Real-time audio | The player's audio thread runs with real-time priority, so the interface never interrupts playback |

**No overclock, on purpose.** The CPU already runs at 1104 MHz, 10 % above the X1600's
rated 1.0 GHz. The interface is limited by the LCD panel and by memory, not by the CPU.
Raising the clock brings a high risk of instability for no visible gain. See
[the research](docs/research_overclock_power.md).

### Stability and speed fixes

- The music database partition is no longer mounted with `-o sync`, which made library
  scans painfully slow.
- **Crash supervisor.** When the player crashes, a report goes to the SD card instead of a
  silent reboot.
- **Safe mode** after three failed starts, and **command files** on the SD card for
  recovery.
- Screen updates are synchronised with the panel scan, so there is no tearing.
- **Startup touches.** Touches made while ByOS starts no longer open the multitasking view and
  stall the start (tested with 40 swipes during a restart: the early ones are discarded).
- **PEQ presets in a settings bundle** (backups, settings sent by the app) were refused;
  fixed in 1.2.
- A faster `wpa_cli` replaces the stock one, which the player runs every 3 s.
- Memory tuning, and the player and its theme are served from fast storage.
- **Resource manager.** The sound always comes first: the player has the highest memory
  priority, then the ByOS interface and the system essentials; ByOS's helpers (covers,
  network, tags, mixes) give way first, and whatever is playing (the radio, for example)
  keeps its reserve. When memory runs critically low, a watcher cuts the helpers at once and
  frees the system caches, inside apps too. **Settings › General › Memory** shows what is in
  use and what the manager has done, and frees memory on demand.
- **Self-repair.** Two quick failed starts in a row set the state files aside and start with
  defaults; four also clear the caches. If the interface stops, its last image stays on the
  screen while it restarts instead of showing HiBy's menus.
- **Clean installs.** After a factory reset ByOS sets HiBy's dark theme, turns the colour
  tint off and prepares its home screen by itself, restarting once.
- **Wi-Fi stability.** The Wi-Fi driver's TCP ACK suppression is turned off: under long
  streams (internet radio, downloads) it exhausted the driver and crashed the kernel.
- **Stability guard (`hibyguard`).** The R3 II has no swap: when memory runs short, Linux
  keeps evicting the code of every program and reading it back from flash, and the player
  crawls or freezes (the stock firmware does this too after long uptimes). A small guard,
  locked in RAM and running at real-time priority so it never stalls itself, watches free
  memory and that re-read rate every second. It acts in steps: it cuts ByOS's helpers and
  frees kernel caches, asks the interface to restart itself (invisibly, at the home screen),
  and restarts a bloated interface. The player and whatever is playing are never touched, and
  they get the strongest protection from the kernel's out-of-memory killer. Only if the
  device is truly frozen does it let the **hardware watchdog** restart it (about 30 s), and the
  reason is written to `ByOS/logs/guard.log` on the card. Two such restarts within 30 minutes
  switch the watchdog off by themselves. To turn the guard off, create
  `/usr/data/hibymod/guard_off`.
- **Memory given back.** Each app's working memory returns to the system when the app
  closes, so the interface stays near its start-up size instead of growing app after app.

## Screenshots

<p align="center">
  <img src="docs/media/apps/system/14_home_glass.png" width="160" alt="Home screen">
  <img src="docs/media/apps/system/19_widgets_glass.png" width="160" alt="Widgets">
  <img src="docs/media/apps/system/15_control_center_glass.png" width="160" alt="Control Center">
  <img src="docs/media/apps/system/20_multitasking_glass.png" width="160" alt="Multitasking">
  <img src="docs/media/apps/music/20_now_playing_glass.png" width="160" alt="Now Playing">
</p>
<p align="center">
  <img src="docs/media/apps/system/16_lock_screen.png" width="160" alt="Lock screen">
  <img src="docs/media/apps/system/17_lock_editor.png" width="160" alt="Editing the lock screen: stretch the clock, change its style">
  <img src="docs/media/apps/system/18_lock_code.png" width="160" alt="Lock screen code">
  <img src="docs/media/apps/headphones/08_airpods_noise_control.png" width="160" alt="Headphones: battery and noise control">
  <img src="docs/media/apps/system/08_back_gesture.png" width="160" alt="Back gesture">
</p>
<p align="center">
  <img src="docs/media/apps/music/03_album_tracks.png" width="160" alt="Album tracks">
  <img src="docs/media/apps/music/08_song_menu.png" width="160" alt="Song menu">
  <img src="docs/media/apps/music/02_albums.png" width="160" alt="Albums">
  <img src="docs/media/apps/music/11_lyrics_search.png" width="160" alt="Choosing lyrics">
  <img src="docs/media/apps/music/16_tag_editor.png" width="160" alt="Tag editor">
</p>
<p align="center">
  <img src="docs/media/apps/books/01_library.png" width="160" alt="Library">
  <img src="docs/media/apps/books/02_reader.png" width="160" alt="Reading">
  <img src="docs/media/apps/vinyl/02_album.png" width="160" alt="Album with formats and quality">
  <img src="docs/media/apps/gutenberg/01_audiobooks.png" width="160" alt="Audiobooks">
  <img src="docs/media/apps/store/03_apps_more.png" width="160" alt="Included apps and apps on the SD card">
</p>
<p align="center">
  <img src="docs/media/apps/settings/01_settings.png" width="160" alt="Settings">
  <img src="docs/media/apps/settings/14_gestures.png" width="160" alt="Gestures">
  <img src="docs/media/apps/settings/13_control_center.png" width="160" alt="Control Center">
  <img src="docs/media/apps/settings/12_home_screen.png" width="160" alt="Home Screen">
  <img src="docs/media/apps/system/10_app_menu.png" width="160" alt="App menu: open, edit, uninstall">
</p>
<p align="center">
  <img src="docs/media/apps/music/18_lyrics_search.png" width="160" alt="Choosing lyrics">
  <img src="docs/media/apps/music/19_lyrics_preview.png" width="160" alt="Synced lyrics and timing">
  <img src="docs/media/apps/settings/23_lastfm.png" width="160" alt="Scrobbling to Last.fm">
</p>
<p align="center">
  <img src="docs/media/apps/settings/19_peq.png" width="160" alt="Parametric EQ with an AutoEq profile">
  <img src="docs/media/apps/settings/20_autoeq.png" width="160" alt="AutoEq search">
  <img src="docs/media/apps/settings/21_equalizer.png" width="160" alt="Equalizer">
  <img src="docs/media/apps/settings/22_mseb.png" width="160" alt="MSEB">
  <img src="docs/media/apps/dac/01_playing.png" width="160" alt="DAC app: tubes, sample rate and VU meters">
</p>
<p align="center">
  <img src="docs/media/apps/podcasts/01_discover_catalog.png" width="160" alt="Podcasts: the built-in catalogue">
  <img src="docs/media/apps/podcasts/02_show.png" width="160" alt="A podcast show">
  <img src="docs/media/apps/podcasts/03_streaming.png" width="160" alt="An episode playing while it streams">
  <img src="docs/media/apps/podcasts/04_sources.png" width="160" alt="Podcast sources: RSS, OPML and directories">
  <img src="docs/media/apps/settings/24_backup.png" width="160" alt="Back up">
</p>

The first two rows are ByOS 1.2.8, except for the back gesture: they come from the same drawing
code run on a PC, with example data and simulated headphones, and so do the podcast catalogue and
sources, the Back up page and the ByOS app pictures in the section above. The rest were taken in
English on a real HiBy R3 II (2025) with the player's own music library; most are from earlier
versions, before the glass. Network names and addresses are blurred. More screenshots on each
[app's page](apps/README.md).

## Installing apps

ByOS apps are `.hpk` packages: a tar archive with a `manifest.ini`, an `icon.png` and a
static MIPS executable.

- **From the store:** open **Apps** on the home screen, find an app and tap **GET**.
  Choose whether to install it on the SD card or on the player.
- **From a file:** copy the `.hpk` file to the **`Apps/`** folder at the root of the SD
  card, then open **Apps**: it appears under "On the SD card".
- **Managing apps:** in **Apps**, tap an installed app to open it, back it up, uninstall it
  or erase its data. On the home screen, long-press an app's icon and choose **Uninstall**,
  as on iOS. The included apps can be uninstalled too and reinstalled from **Apps**.
- **Closing an app:** swipe up from the bottom bar.

If an app needs the memory that the player uses, the music is paused first and the app is
told so.

**Writing an app:** read the format and the API in
[docs/APP_FORMAT.md](docs/APP_FORMAT.md):
- the C header is [src/sdk/hm_app.h](src/sdk/hm_app.h);
- the packer is [tools/hpk.py](tools/hpk.py);
- [apps/hola](apps/hola/README.md) is a complete example.

The store and repository format are described in [docs/STORE.md](docs/STORE.md); the store's
user guide is [apps/store](apps/store/README.md).

## ADB and developer tools

- **ADB over USB or Wi-Fi.** Choose it in Settings › Developer.
  - **USB:** the computer sees the SD card and an "ADB Interface" at the same time. Windows
    needs no driver.
  - **Wi-Fi:** run `adb connect <address>:5555` from a computer on the same network. The
    address is shown on the same settings page.
- **Scripts for working over ADB** live in [tools/](tools):

  | Script | What it does |
  |---|---|
  | `hiby.py` | tap, swipe, screenshot, home and sheets |
  | `hibyshot.py` | screenshot |
  | `readme_shots.py` | scripted screenshot tours |
  | `recsheet.py` | turns recordings into frame-by-frame contact sheets with frame timings |
  | `recnet.py` | unlimited live recording streamed from the player (`hibyctl recnet`), decoding and timing stats |
  | `raw2png.py` | converts a raw RGB565 frame to PNG |
  | `device/*.sh` | diagnostics and benchmarks run on the device |

  On the device, `hibyctl` (in `/usr/bin`) injects touches and keys, takes screenshots,
  records frames (`hibyctl rec`) and measures fps.
- **Restarting the player from ADB:** plain `reboot` powers this player **off** (it has to
  be switched on by hand). Restart it with the guard, which lets the hardware watchdog reset
  it after flushing the card (it comes back by itself in under a minute):
  ```
  adb shell /usr/data/hibymod/shell/hibyguard reboot
  ```
  `hibyguard status` prints free memory, the re-read rate and the interface and player sizes.
- **Display compositor:** on by default. To go back to the old display path (the player
  presenting its own frames), `adb shell touch /usr/data/hibymod/comp_off` and restart with
  `hibyguard reboot`; delete the file to switch it on again.
- **Frame profiler:** create `/tmp/hibymod/perf` and restart the interface; every animation
  then logs its frame count, average and worst drawing time to `/tmp/hibymod/shell.log`.
- **Test VM** ([apps/harness_vm](apps/harness_vm)): a QEMU `mipsel` machine with a 320×480
  framebuffer and the same input devices and memory as the HiBy. It boots in about 4 s and
  is used to try apps and stress memory without touching the device. See
  [docs/research_apps_vm.md](docs/research_apps_vm.md).

## Building from source

Everything is built on Linux (WSL on Windows works) with **zig** as the cross-compiler.
There is no vendor SDK.

- Static programs (`hibyshell`, `hibyboot`, `hibywall`, `hibymix`, `hibytag`, `hibynet`,
  apps) target `mipsel-linux-musleabihf -mcpu=mips32r2`. They must be **hard-float**:
  soft-float ran 14× slower.
- The display and input shim `hibymod_disp.so` targets glibc 2.22, so that the stock
  player can load it.

```bash
# third-party headers and sources (stb, SQLite, libjpeg) into ~/hiby/third
bash tools/wsl/getstb.sh; bash tools/wsl/getsqlite.sh; bash tools/wsl/getjpeg.sh
python3 -m venv ~/hiby/venv && ~/hiby/venv/bin/pip install ziglang pycdlib pillow qrcode

bash tools/wsl/zbuild_shell.sh       # bin/hibyshell (the interface)
bash tools/wsl/zbuild_boot.sh        # bin/hibyboot (boot animation)
bash tools/wsl/zbuild_so.sh src/hibymod_disp.c bin/hibymod_disp.so
bash tools/wsl/zbuild_mix.sh; bash tools/wsl/zbuild_tag.sh; bash tools/wsl/zbuild_wall.sh; bash tools/wsl/zbuild_net.sh
bash tools/wsl/zbuild_all.sh         # every binary of the SD payload at once (bin/, out/agent_buds/)
bash tools/wsl/zbuild_all.sh --model r1   # the HiBy R1 build (-DHM_MODEL_R1) into bin_r1/

# only to change the boot animation: the pictures that theme/bootanim/render_intro.js makes, into one file (HBA1)
python3 tools/bootanim.py FRAMES_DIR theme/bootanim
python3 theme/topbar.py; python3 theme/hibyos_brand.py; python3 tools/shell_assets.py
bash tools/build_hibyos.sh /path/to/official/r3ii_2025.upt          # firmware -> out/r3ii_2025.upt
python3 tools/make_payload.py        # SD folder ByOS/ -> out/sd/
```

`tools/build.py` does the following:
- unpacks the official `.upt`, an ISO9660 image with MD5-chained chunks;
- applies [overlay/](overlay) plus a few text and binary patches, including the DAC
  filter patch, which is checked against the original module's MD5;
- rebuilds the squashfs, verifies that only the expected files changed, and checks that
  the image fits the partition.

How the SD installer works is described in [docs/INSTALLER.md](docs/INSTALLER.md).

## How it works

**The HiBy player stays in charge.** `hiby_player` is HiBy's closed program that draws the
stock interface and plays the audio. Around it:

- **The display shim** `hibymod_disp.so` is loaded into the player with `LD_PRELOAD`. Since
  1.0.0 it is the **only thing that writes to the panel**: the player is told the framebuffer
  has a single buffer, draws into it off screen, and the shim composes what is shown (the
  player's frame, the ByOS home, overlays, rounded corners) into buffers of its own. Before,
  the player copied its pictures by DMA straight into the buffer being scanned, and every
  layer ByOS added raced with it: that was the flicker
  ([docs/research_display_ownership.md](docs/research_display_ownership.md)). It also lets ByOS:
  - hold the player's frames, capture them, or replace them with its own;
  - swap the stock home screen for the ByOS one before it is ever shown.

  It also clones the touch screen with `uinput`, so the player only sees the touches
  ByOS passes on, and it gives ByOS a safe way to start playlists in the player
  ([docs/research_play_list.md](docs/research_play_list.md)).
- **`hibyshell`** draws everything new in software, into a 320×480 RGB565 buffer:
  - a single C program, statically linked;
  - text uses stb_truetype with the device's own font, plus fallback fonts for Korean
    and Thai;
  - there is no GPU, so the "glass" is precomputed or blurred once, never per frame;
  - it never draws while idle, and animations run at the panel's rate;
  - it is measured with frame-by-frame recordings
    ([docs/UI_GUIDE_FOR_AGENTS.md](docs/UI_GUIDE_FOR_AGENTS.md) is the quality bar every
    change must pass).
- **Theme files.** HiBy's interface is defined by JSON `.view` files and PNGs. ByOS
  restyles them and bind-mounts its copies at boot, so the system partition stays
  untouched. That is how the status bar, the About page and the boot screen are
  restyled everywhere.

### The research behind it

| Document | Topic |
|---|---|
| [research_hidden_firmware.md](docs/research_hidden_firmware.md) | Hidden features, output power, DAC filters |
| [research_overclock_power.md](docs/research_overclock_power.md) | Clocks, overclock, power saving, charging |
| [research_60fps.md](docs/research_60fps.md) | Panel refresh rate, tearing, 60 fps |
| [research_display_ownership.md](docs/research_display_ownership.md) | Why the UI flickered; the compositor that owns the panel |
| [research_custom_os_perf.md](docs/research_custom_os_perf.md) | REA/Ghidra decompile of v1.3: performance levers for a clean-room custom OS |
| [research_custom_kernel.md](docs/research_custom_kernel.md) | Own kernel feasibility: Letux 7.4 support, zram/swap, CPU frequency, unlocks, UI reuse |
| [research_vm_fidelity.md](docs/research_vm_fidelity.md) | Making the app harness closer to the real DAC/SoC; bootloader/recovery/kernel simulation |
| [research_bootloader.md](docs/research_bootloader.md) | Bootloader (`mtd0`) inventory and roadmap: slots, OTA flag, verification |
| [research_playback.md](docs/research_playback.md) | Controlling the stock player |
| [research_play_list.md](docs/research_play_list.md) | Starting playlists inside the stock player |
| [research_youtube_music.md](docs/research_youtube_music.md) | A client for YouTube Music on the device (research) |
| [YT_MUSIC.md](docs/YT_MUSIC.md) | Online Music app: direct on-device mode, optional relay, API, tests |
| [research_mpd_player.md](docs/research_mpd_player.md) | Replacing the player (MPD): not recommended |
| [research_apps_vm.md](docs/research_apps_vm.md) | Test VM, browser, Telegram |
| [LYRICS_AND_COVERS.md](docs/LYRICS_AND_COVERS.md) | Lyrics and cover-art search |
| [APP_FORMAT.md](docs/APP_FORMAT.md) | The `.hpk` app format and SDK |
| [research_settings_api.md](docs/research_settings_api.md) | The settings API, and the EQ / MSEB / PEQ calls of HiBy's own editors |
| [research_sonix_gap.md](docs/research_sonix_gap.md) | Every Sonix feature compared with ByOS: have, missing, not possible on top of HiBy's player |
| [research_spotify_client.md](docs/research_spotify_client.md) | Spotify Connect on the HiBy (Wavify): measurements and plan |
| [SCROBBLING.md](docs/SCROBBLING.md), [PODCASTS.md](docs/PODCASTS.md), [DAC_APP.md](docs/DAC_APP.md) | Scrobbling, Podcasts and the DAC app |
| [PORTING.md](docs/PORTING.md) | Porting ByOS to other players |

## Porting ByOS to other players

ByOS runs on one player today, but most of it is plain C over HiBy's Linux firmware, and other
HiBy players with the same software family are natural candidates. **[docs/PORTING.md](docs/PORTING.md)**
is the full guide, for a person or for a team of AI agents:

- **Is your player a candidate?** HiBy's Linux firmware with `hiby_player`, `.upt` updates
  from the SD card, a shell (ADB), and ideally a 320×480 screen and 8 MB or more free with the
  player running.
- **What is generic and what is tied to the R3 II**, layer by layer: the shell and apps are
  generic C laid out for 320×480; the display compositor, the settings calls and the pixel
  signatures of stock screens are tied to this player's binary, theme and panel.
- **The order of work**, each phase with a check you can show before the next: read-only
  inventory and a proven recovery path, a pass-through shim, owning the panel without
  flicker, the shell, settings and sound, then everything else.
- **How to do it with AI agents**: one person owns the device and does all flashing, agents
  use ADB only on the serial number they are given, every firmware fact goes into a research
  document with its proof, simulation first and the device last, one branch per area. A
  starting prompt is included.

Rule zero: never write to the bootloader, the recovery or anything the official SD updater
cannot restore, and prove that you can go back to the official firmware **before** anything
else.

## Known issues

This is a work in progress, tested on one player. What is known not to work well yet:

**Bluetooth**
- Pairing and connecting headphones does **not work yet with Samsung Galaxy Buds, Soundcore
  Q30 or Apple earphones** (AirPods). They may not show in the list or fail to connect.
- Bluetooth is **somewhat unstable**: when memory is short, BlueZ can take 8-13 s to answer
  and the device list may lag. ByOS now keeps the last list while Bluetooth is alive instead
  of showing "Bluetooth isn't responding", but turning it off and on can still help.
- The search looks for classic Bluetooth devices only (headphones in pairing mode), to keep
  the flood of nearby Bluetooth LE beacons from overloading BlueZ.
- **Volume wheel with Bluetooth headphones:** the 1.2.1 fix was checked on the device with a
  computer acting as Bluetooth headphones and with the warning forced on, not yet with every
  pair of headphones. If the wheel still does nothing, the ByOS log (`hibymod/logs/`) says
  what the player was doing: please attach it to an issue.
- The noise-control card in the Control Center was checked with simulated AirPods and Bose
  headphones; the mode names come from each brand's own apps.

**Memory and smoothness**
- The player has 57 MB of RAM, no swap, and HiBy's own player uses about 12 MB of it. Inside
  heavy apps free memory can still drop to 3-4 MB and the interface slows down; the guard
  then frees memory step by step (see "Stability and speed fixes"). Swap or compressed RAM
  (zram) would need a rebuilt kernel: it is being researched.
- A short stutter can show on the first frame of some page transitions, and scrolling the
  album grid in Music (while covers load) and Books runs at about 25-30 fps instead of 44.

**Apps and screens**
- **Multitasking in 1.2.8:** if you hold the home gesture to see the open apps, the card of the
  app you were in can stay too high, beside the other one instead of level with it; and the DAC
  app's picture can come back garbled from there or from the Control Center (close the app and
  open it again). Both are already fixed for the next version.
- **Tidal and Qobuz** keep HiBy's look (typing in them uses the ByOS keyboard), and so do
  HiBy's USB connection screen and the "loading" and "delete song/folder" dialogs. Tidal and
  Qobuz plays cannot be scrobbled: ByOS does not see what they play.
- **New in 1.1, tested in simulation and still being checked on the device:** the dialog sheets, the sound editors'
  writes to the player, the DAC app's meters (they need the computer's audio to go through the
  path ByOS watches), Podcasts playing while downloading, and the charge limit. Each can be
  turned off or falls back to HiBy's own screen; their documents list how to check them.
- **USB cable and the SD card:** in HiBy's storage mode the player lends the card to the computer,
  so while HiBy's USB screen is up the apps that use the card (Podcasts, Music, backups, installs
  from the card) can't see it. Eject the card on the computer and ByOS leaves that screen by itself
  (or unplug the cable, or tap the back arrow once it is ejected). Install ByOS with the cable
  unplugged.
- **Podcasts while an episode streams:** the mini-player shows the file's code name instead of
  the episode title.
- **Last.fm** needs your own free API key for now (the sign-in page walks you through it).
- **Sound features that need our own audio engine** (crossfeed, soundfield, mono, NOS/DRE,
  USB audio out) are not possible while ByOS runs on top of HiBy's player
  ([research_sonix_gap.md](docs/research_sonix_gap.md)).
- **Spotify sign-in on Android:** Spotify may answer `redirect_uri: Not matching
  configuration` if the `byos-companion://spotify-callback` Redirect URI is not saved in the
  user's own Spotify developer app (the one whose Client ID is pasted). Check it in the
  dashboard; if the custom scheme cannot be saved there, this needs a change in the app.
- **The browser app** is not available yet: it needs more memory than the player leaves free,
  and stays blocked until it passes the off-device tests.
- **Online Music** is not part of the firmware: install it from the App Store. Once installed,
  its **YouTube** tab works directly on the device without a relay, PC or account. The
  optional **Relay** tab uses the **hibytube** relay (`relay/ytmusic/`) on the
  local network (LAN only; never expose it to the Internet). See
  [docs/YT_MUSIC.md](docs/YT_MUSIC.md).

**System**
- After a **factory reset**, HiBy's light theme and colour tint come back until the next
  restart, and HiBy's menus can show over ByOS: see the note in Step 5.
- With the library update set to **Manual**, Info and Music keep showing songs that are no
  longer on the card (for example after formatting it) until the library is updated.
- **USB only (no charging):** the battery charger driver re-enables charging a few seconds
  after every plug-in, so ByOS reasserts the setting every 30 s while USB is connected.
- From ADB, plain `reboot` switches the player off; use `hibyguard reboot` (see "ADB and
  developer tools").

## Support the project

ByOS is free and will stay free. If you enjoy it and want to support the time that goes
into it, you can buy me a coffee:

<p>
  <a href="https://buymeacoffee.com/grohle"><img src="docs/media/donate.svg" height="52" alt="Buy me a coffee"></a>
</p>

The same links are on the player: open **Settings → General → Info** and tap **GitHub** or
a link under **Support the project** to show its QR code, then scan it with your phone.

Donations are voluntary and do not buy features or support. Bug reports, ideas and pull
requests help just as much.

## Licence

ByOS is **free for any non-commercial use**:
- use, modify and share it, keeping the licence;
- **selling it or distributing it for money needs a commercial licence**;
- for that or any other special licence, open an issue to contact
  [Grohle](https://github.com/Grohle).

See [LICENSE](LICENSE). ByOS is an independent project, not affiliated with HiBy. The
official HiBy firmware is not part of it and is never redistributed.

## Acknowledgments

- **The community**, for everything shared about the R3 II's firmware and, above all, about
  how to reach ADB on it: those findings are what made this project possible.
- **[CompasOS](https://github.com/Starnished66/compas-player)** by Starnished66, for the
  knowledge in its open player, desktop tools and phone app: how it handles Bluetooth, the
  status bar and the screen on these players, and its ideas for exchanging files with a
  computer or phone and building the music library on the PC inspired ByOS's sync protocol and
  companion apps. (ByOS reuses ideas, not code: CompasOS is GPL-3.0.)
- **[hiby-mods](https://github.com/hiby-modding/hiby-mods)** by noisetta and contributors, for
  the knowledge of HiBy's music database and its database manager, whose logic the ByOS
  companion apps follow to build the library on the PC (MIT, see `LICENSES/`), and for their
  other mods and notes.
- **HiBy**, for not closing the door to custom firmware.
- **[stb](https://github.com/nothings/stb)** by Sean Barrett, **SQLite**, **Mbed TLS** and
  the **Independent JPEG Group**, used inside ByOS.
- **[LRCLIB](https://lrclib.net)**, the **iTunes Search API** and the
  **[Cover Art Archive](https://coverartarchive.org)** for lyrics and covers.
- **[Zig](https://ziglang.org)**, whose `zig cc` made cross-compiling for this MIPS device
  painless.
- **[AutoEq](https://github.com/jaakkopasanen/AutoEq)** by Jaakko Pasanen and the
  measurement community, for the headphone profiles the parametric EQ downloads (MIT).
- **[OpenSCQ30](https://github.com/Oppzippy/OpenSCQ30)** by Oppzippy, whose documented
  Soundcore protocol facts (models, packet layouts, presets) made 38 Soundcore models possible.
  ByOS reimplements them; no code was copied (OpenSCQ30 is GPL-3.0).
- **[bosectl](https://github.com/aaronsb/bosectl)** (MIT) and **[based-connect](https://github.com/Denton-L/based-connect)**, whose
  notes on Bose's protocol (product ids, packet layouts) made the QuietComfort support possible; facts
  only, no code was copied.
- **[librespot](https://github.com/librespot-org/librespot)** (MIT), the open Spotify Connect
  library behind the Wavify prototype.
- **[Last.fm](https://www.last.fm/api)**, **[ListenBrainz](https://listenbrainz.org)**,
  **[fyyd](https://fyyd.de)** and **[gpodder.net](https://gpodder.net)** for their open APIs.
- **[Sonix](https://sonix-os.dev)** ([sonix-player](https://github.com/Tartarus6/sonix-player)),
  the replacement firmware for the HiBy R3 Pro II and R1 by Tartarus6, Jepl4r and contributors.
  Its feature list inspired a good part of ByOS 1.1: Last.fm and ListenBrainz scrobbling,
  podcasts, AutoEq search, the charge limit, play history and Most played. ByOS takes ideas
  only, not code (Sonix is GPL-3.0); thank you for showing what these players can do.
