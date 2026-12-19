# Online Music

> **Independent project.** Online Music is an independent open-source client. It is not
> affiliated with, endorsed by or sponsored by Google or YouTube. YouTube and YouTube Music are
> trademarks of Google LLC. You are responsible for using it in line with the terms of the
> service you connect to.

An app for ByOS, **available in the App Store** (it is not built into the firmware), to
**search and listen on the HiBy through its DAC** with the system's iOS-style UI. It is a
third-party client: its default source tab connects to YouTube Music from the device itself,
without a relay and without an external device.

This folder is the package `org.byos.onlinemusic.yt`. ByOS itself contains only a generic
Online Music interface with no service in it; this package brings the service (a small backend
program, the texts that name the service, the notice and the icon). Without it there is no
Online Music icon on the home screen. How the two parts fit together:
[docs/YT_MUSIC.md](../../docs/YT_MUSIC.md).

- **YouTube** (default, on the device): this tab connects to YouTube Music. Search, home
  shelves, albums, artists and playlists through its InnerTube API from the package's small
  static backend (`bin/omusic-yt`). Audio is resolved directly (AAC `.m4a`), downloaded in
  bounded Range chunks, remuxed on the device to ADTS `.aac` with ID3 tags and played by the
  HiBy's own player and DAC, with cover, title and artist in Now Playing.
- **Relay** (optional): the same catalog through a small **hibytube** server on your computer,
  Raspberry Pi or NAS on the same Wi-Fi network, using ytmusicapi + yt-dlp + ffmpeg. Useful if
  you want your account's personal playlists/recommendations (`--auth`) or prefer the relay.

Status: **Beta**. Catalog, direct download/remux and playback are implemented and tested on
the PC and in the QEMU bench with real YouTube; final verification on the HiBy's DAC/device is
pending. The backend uses YouTube's private InnerTube API, so its client versions or fallbacks
may need updating if YouTube changes: that is an update of this package in the store, not of
the firmware.

<p align="center">
  <img src="../../docs/media/apps/ytmusic/01_home.png" width="160" alt="Online Music: home shelves of the YouTube tab">
  <img src="../../docs/media/apps/ytmusic/02_search.png" width="160" alt="Search results">
  <img src="../../docs/media/apps/ytmusic/03_album.png" width="160" alt="Album page">
  <img src="../../docs/media/apps/ytmusic/04_artist.png" width="160" alt="Artist page">
  <img src="../../docs/media/apps/ytmusic/05_settings.png" width="160" alt="Settings">
  <img src="../../docs/media/apps/ytmusic/06_relay_setup.png" width="160" alt="Optional relay setup">
</p>

## Install it

- **From the store**: open **Apps** on the HiBy, find **Online Music** and tap **GET**. You
  can install it on the SD card or on the HiBy.
- **From a file**: copy `org.byos.onlinemusic.yt-1.0.0.hpk` to the `Apps` folder of the SD
  card; it appears in **Apps**, under the packages of the card.

It needs a ByOS whose app contract is 0.2.0 or newer. An older ByOS shows "Requires a newer
version" and does not install it.

To remove it: **Apps** › **Installed** › Online Music › **Uninstall** (keeps your settings and
the cache) or **Uninstall and delete data** (also removes the settings and the cached audio
and covers on the card).

## Use it

Open **Online Music** from the home screen. With Wi-Fi on, the **YouTube** tab loads the home
shelves and covers on its own. No configuration, no account and no relay are required.

- **Home**: shelves of playlists, albums, artists and songs with covers; tap a card to play or
  open it.
- **Search**: type with the ByOS keyboard; filter *Songs* (plays the results as the queue),
  *Albums*, *Artists* or *Playlists*.
- **Album / Playlist**: cover, title, artist/owner, year/count, **Play** and **Shuffle**, track
  list with durations; the current track is highlighted.
- **Artist**: top songs and albums.
- **Queue and mini player**: the current track and the next one are cached on the card (default
  300 MB, LRU) as `.aac` files; the mini card shows preparing/playing/paused or an error, and
  tapping it opens Now Playing.

Gestures are the same as in the other ByOS apps: swipe in from either edge to go back, swipe
up from the bottom bar to go home.

## Optional relay

1. On a PC, Raspberry Pi or NAS on the same Wi-Fi:

   ```bash
   python3 -m venv venv && source venv/bin/activate
   pip install -r relay/ytmusic/requirements.txt   # ytmusicapi + yt-dlp
   # ffmpeg and a JS runtime for yt-dlp (Deno or Node) must be installed
   python3 relay/ytmusic/hibytube.py --port 8765
   ```

   Full instructions, options (`--auth`, `--cookies`, `--cache`, systemd) and the API are in
   [relay/ytmusic/README.md](../../relay/ytmusic/README.md).

2. On the HiBy: **Online Music** -> **...** (top right) -> **Relay** -> type
   `http://<your-computer-ip>:8765` -> **Aceptar**. Tap **Probar conexión**: *Conectado*. Go
   back, tap the **Relay** tab to use the relay, or stay on **YouTube** for direct mode.

## What is in the package

| File | What it is |
|---|---|
| `manifest.ini` | id `org.byos.onlinemusic.yt`, `provides=onlinemusic` (the package is the service of the built-in interface, `docs/APP_FORMAT.md` §7), `min_hibymod=0.2.0`, names and descriptions in Spanish, English and French |
| `bin/omusic-yt` | the backend: a static MIPS program built from `backend.c`, `yt_cmd.inc.c`, `yt_inner.inc.c` and the HTTPS code shared with the firmware's network helper (`src/hibynet_core.inc.c`), with Mbed TLS. The shell runs it once per request; run by hand without arguments it prints one line of usage |
| `service.ini` | the texts that name the service, in the 13 languages of ByOS: the tab label, the help paragraph, the not-affiliated notice and the relay card |
| `data/NOTICE.txt` | the not-affiliated notice (English and Spanish) |
| `icon.png` | the icon, our own artwork (`mkicon.py` draws it) |
| `licenses/` | third-party notices and licence texts (Mbed TLS, musl, compiler-rt), added by `tools/hpk.py build` |

Build it (WSL, same toolchain as the firmware's `hibynet`):

```bash
bash tools/wsl/zbuild_omusic_yt.sh    # out/apps/org.byos.onlinemusic.yt-1.0.0.hpk
```

## Limits and notes

- The backend uses YouTube Music's private InnerTube API; it is a thin client and may need a
  client-version or fallback update if YouTube changes. It does not sign in, so personal
  playlists/recommendations need the optional relay with `--auth`.
- Audio is cached temporarily on the SD card and removed with **Borrar caché** (or LRU).
  Personal use only: you are responsible for using the app in line with the terms of the
  service you connect to and with local law. Never expose the relay to the Internet.
- The app's own name, icon and artwork are ByOS's. "YouTube" appears only as the plain-text
  label of the source tab, in the help text that says which service that tab connects to and
  in the store description.
- This app does not scan `Music/` on the card; use the stock Music app for local files.
- Technical notes, the backend contract, tests, VM bench results and the device test plan:
  [docs/YT_MUSIC.md](../../docs/YT_MUSIC.md).
