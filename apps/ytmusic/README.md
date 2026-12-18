# Online Music

> **Independent project.** Online Music is an independent open-source client. It is not
> affiliated with, endorsed by or sponsored by Google or YouTube. YouTube and YouTube Music are
> trademarks of Google LLC. You are responsible for using it in line with the terms of the
> service you connect to.

A native ByOS app, with the system's iOS-style UI, to **search and listen on the HiBy through
its DAC**. It is a third-party client: its default source tab connects to YouTube Music from
the device itself, without a relay and without an external device. (The app id, file names
and paths keep the internal name `ytmusic`.)

- **YouTube** (default, on the device): this tab connects to YouTube Music. Search, home
  shelves, albums, artists and playlists through its InnerTube API from a small static helper
  (`hibynet yt`) built into ByOS. Audio is resolved directly (AAC `.m4a`), downloaded in bounded Range chunks, remuxed on
  the device to ADTS `.aac` with ID3 tags and played by the HiBy's own player and DAC, with
  cover, title and artist in Now Playing.
- **Relay** (optional): the same catalog through a small **hibytube** server on your computer,
  Raspberry Pi or NAS on the same Wi-Fi network, using ytmusicapi + yt-dlp + ffmpeg. Useful if
  you want your account's personal playlists/recommendations (`--auth`) or prefer the relay.

Status: **Beta**. Catalog, direct download/remux and playback are implemented and tested on
the PC and in the renovated QEMU bench with real YouTube; final verification on the HiBy's
DAC/device is pending. The direct mode uses YouTube's private InnerTube API, so its client
versions or fallbacks may need updating if YouTube changes.

<p align="center">
  <img src="../../docs/media/apps/ytmusic/01_home.png" width="160" alt="Online Music: home shelves of the YouTube tab">
  <img src="../../docs/media/apps/ytmusic/02_search.png" width="160" alt="Search results">
  <img src="../../docs/media/apps/ytmusic/03_album.png" width="160" alt="Album page">
  <img src="../../docs/media/apps/ytmusic/04_artist.png" width="160" alt="Artist page">
  <img src="../../docs/media/apps/ytmusic/05_settings.png" width="160" alt="Settings">
  <img src="../../docs/media/apps/ytmusic/06_relay_setup.png" width="160" alt="Optional relay setup">
</p>

## Use it

Open **Online Music** from the launcher. With Wi-Fi on, the **YouTube** tab loads the home shelves
and covers on its own. No configuration, no account and no relay are required.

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

## Limits and notes

- Direct mode uses YouTube Music's private InnerTube API; it is a thin client and may need a
  client-version or fallback update if YouTube changes. It does not sign in, so personal
  playlists/recommendations need the optional relay with `--auth`.
- Audio is cached temporarily on the SD card and removed with **Borrar caché** (or LRU).
  Personal use only: you are responsible for using the app in line with the terms of the
  service you connect to and with local law. Never expose the relay to the Internet.
- The app's own name, icon and artwork are ByOS's. "YouTube" appears only as the plain-text
  label of the source tab and in the help text that says which service that tab connects to.
- This app does not scan `Music/` on the card; use the stock Music app for local files.
- Technical notes, API, tests, VM bench results and the device test plan:
  [docs/YT_MUSIC.md](../../docs/YT_MUSIC.md).
