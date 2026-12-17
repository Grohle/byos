# YT Music

A native YouTube Music app for ByOS, with the system's iOS-style UI. It has two tabs:

- **YouTube**: search, home shelves, albums, artists and playlists without ads through a small
  **hibytube** relay on your computer, Raspberry Pi or NAS on the same Wi-Fi network. The relay
  uses the open-source ytmusicapi + yt-dlp + ffmpeg; no account is required (optional `--auth`
  brings your own home shelves and playlists). Audio is delivered as M4A, cached on the SD card
  and played with the HiBy's own player and DAC, with cover, title and artist in Now Playing.
- **Local**: always available, with **no relay, no network and no external device**. It lists
  the music in the SD card's `Music` folder (including `Music/YouTube` and `Music/Free`), lets
  you filter it with the search bar and plays it through the stock player. On a first start
  with no relay configured the app opens on Local.

<p align="center">
  <img src="../../docs/media/apps/ytmusic/01_home.png" width="160" alt="YouTube Music: home shelves">
  <img src="../../docs/media/apps/ytmusic/02_search.png" width="160" alt="Search results">
  <img src="../../docs/media/apps/ytmusic/03_album.png" width="160" alt="Album page">
  <img src="../../docs/media/apps/ytmusic/04_local.png" width="160" alt="Local tab: music on the card">
  <img src="../../docs/media/apps/ytmusic/05_settings.png" width="160" alt="Settings">
</p>

## Set it up

1. **On the relay** (a PC, Raspberry Pi or NAS on the same Wi-Fi as the HiBy):

   ```bash
   python3 -m venv venv && source venv/bin/activate
   pip install -r relay/ytmusic/requirements.txt   # ytmusicapi + yt-dlp
   # ffmpeg and a JS runtime for yt-dlp (Deno or Node) must be installed
   python3 relay/ytmusic/hibytube.py --port 8765
   ```

   The full instructions, options (`--auth`, `--cookies`, `--cache`, systemd) and the API are
   in [relay/ytmusic/README.md](../../relay/ytmusic/README.md).

2. **On the HiBy**: open **YT Music** → **···** (top right) → **Relay** → type
   `http://<your-computer-ip>:8765` → **Aceptar**. Tap **Probar conexión**: *Conectado*.
   Go back and switch to the **YouTube** tab if you are on Local.

3. **Local tab**: copy songs to the card's `Music` folder (or `Music/YouTube/<Artist>/<Album>/`)
   and open the **Local** tab. No configuration and no relay are needed.

## What it does

- **Home**: shelves of albums, playlists, artists and songs with covers; tap a card to play or
  open it.
- **Search**: type with the ByOS keyboard; filter *Songs* (plays the results as the queue),
  *Albums*, *Artists* or *Playlists*.
- **Album / Playlist**: cover, title, artist/owner, year/count, **Play** and **Shuffle**, track
  list with durations; the current track is highlighted.
- **Artist**: top songs and albums.
- **Queue and mini player**: tracks are cached (default 300 MB on the card, LRU) and the next
  one is prefetched while the current one plays; the mini card shows preparing/playing/paused
  or an error, and tapping it opens Now Playing.
- **Local**: list, filter and play the music on the card without any network. Search works as
  an instant filter; no relay or external device is used. If the card has no music, the tab
  explains where to copy it and offers Reintentar.
- **Settings (···)**: relay address, **Probar conexión**, cache size and **Borrar caché**,
  help and credits. Everything is in 13 languages.

Gestures are the same as in the other ByOS apps: swipe in from either edge to go back, swipe
up from the bottom bar to go home.

## Limits and notes

- The YouTube tab needs the relay on the local network (LAN only, for personal use; do not
  expose it to the Internet). If the relay is off, use the Local tab; it always works.
- The relay needs `ffmpeg`, `yt-dlp`, `ytmusicapi` and a JS runtime (Deno/Node) on the
  computer; keep yt-dlp updated. See the relay README.
- Local: up to 300 songs from the card's `Music` folder; FLAC/MP3/M4A tags are read, other
  formats use the file name and folders.
- No sign-in or library editing on the device; `--auth` on the relay shows your playlists and
  personal home shelves.
- Technical notes, API, tests, VM bench results and the device test plan:
  [docs/YT_MUSIC.md](../../docs/YT_MUSIC.md).
