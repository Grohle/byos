# YouTube Music app (YT Music)

A native app in `hibyshell` (id `ytmusic`) for **YouTube Music without ads** on the HiBy R3 II
running ByOS, adapted to the system's iOS-style UI. It has two tabs that are always available:

- **YouTube**: search, home shelves, albums, artists and playlists through a small **hibytube**
  relay (`relay/ytmusic/hibytube.py`) on a computer, Raspberry Pi or NAS on the same Wi-Fi
  network. The relay uses the open-source **ytmusicapi** catalog and **yt-dlp + ffmpeg** to
  deliver ad-free M4A audio; no YouTube account is needed (optional `--auth` adds your library
  and personal home shelves).
- **Local**: always works with **no relay, no network and no external device**. It scans the
  music on the SD card (`Music/`, including `Music/YouTube` and `Music/Free`), reads tags
  (FLAC/MP3/M4A via hibytag) or falls back to `NN - Title` and folder names, has its own filter
  search and plays through the stock player and DAC. On a first start with no relay configured
  the app opens on **Local**; the YouTube tab then shows the setup card.

The relay is only needed for the online YouTube tab: if it is off, the YouTube tab says so and
the Local tab keeps working. This also reflects the device constraints from
`docs/research_youtube_music.md`: the signature/`n` challenge, PoToken and SABR cannot be solved
robustly in the player's free RAM.

| | |
|---|---|
| Code | `src/ytmusic_core.inc.c` (TSV parser, URLs, config, local helpers, thumbnail cache), `src/ytmusic_net.inc.c` (relay jobs, thumbnails, stream cache and play queue, local scan/playback), `src/ytmusic_ui.inc.c` (drawing), `src/ytmusic.inc.c` (shell glue, gestures, keyboard, app loop), `src/lang/ytmusic_tr.inc.c` (13 languages) |
| Relay | `relay/ytmusic/hibytube.py`, `relay/ytmusic/requirements.txt`, `relay/ytmusic/README.md` |
| Entry point | `ytmusic_app_at(ix, iy)`; launcher id `"ytmusic"`, icon `theme/launcher_icons.js` (`ICONS.ytmusic`) / `theme/ytmusic_icon.py` → `shell/icons/ytmusic_{48,56,64}.ov` |
| Tests | `bash tests/ytmusic_test.sh`: pure logic (`tests/ytmusic_test.c`, ASan/UBSan), 13-language texts (`tests/ytmusic_i18n_test.c`), relay HTTP/API/cache/Range (`tests/ytrelay_test.py`), UI frames and touch zones (`tests/ytmusic_render.sh` → `out/ytmusic_render/`) |
| Mock relay | `python3 tests/ytrelay_mock.py --port 8765` (fixed shelves, generated covers, M4A stand-ins; used in the VM bench) |
| Data | `/usr/data/hibymod/appdata/ytmusic/config` (`url`, `cache_mb`, `mode`), `appdata/ytmusic/tmp/` (small request bodies) |
| Audio cache | `/usr/data/mnt/sd_0/ByOS/cache/ytmusic/audio/<videoId>/track.m4a` + `cover.jpg` (default cap 300 MB, LRU, cleared in Settings), thumbnails in `.../thumbs/` and `.../big/` |
| Local library | `/usr/data/mnt/sd_0/Music` recursively (up to 300 songs, depth 5) |

## What it does

- **Root** with a search bar, a **YouTube / Local** source control, **···** for Settings and an
  iOS-style collapsing large title. Scroll physics, edge-back, the bottom home gesture,
  multitasking and the home indicator are the same as in the other ByOS apps.
- **YouTube tab**
  - home shelves from `/home` (personalized with `--auth`, otherwise public playlists, new
    releases and top songs in the interface language), three cards per row with cached covers;
  - **Search** with the ByOS keyboard (all 13 languages), debounced as you type, four filters:
    *Songs, Albums, Artists, Playlists*; tapping a song queues the results, tapping the others
    opens their page;
  - **Album / Playlist page**: cover, title, artist/owner, year or track count, **Play** and
    **Shuffle**, numbered track rows with duration, current track highlighted;
  - **Artist page**: top songs and albums, each album opens its page;
  - tapping a song starts a queue; the current track and the next one are cached on the SD card
    (the next is prefetched as soon as the current starts), sent to the stock player as an
    unscanned list (`playctl`), with the tags embedded in the M4A by the relay and `cover.jpg`
    beside the file so Now Playing and its own UI show the right title, artist and artwork;
  - a **mini player card** shows preparing percentage, playing/paused or error; its button
    plays/pauses or cancels/retries; tapping the card opens Now Playing (`np_app_run`).
- **Local tab**
  - lists the music on the card with colored tiles/initials, title, artist and album (tags via
    hibytag; fallback from path);
  - the search bar opens a **local filter** (same keyboard); typing narrows the list without
    any network request;
  - tapping a row queues the local files from there and sends them to the stock player
    (`a:\Music\...` paths); no relay or network is used;
  - an empty card explains the `Music` folder and offers **Reintentar**; a missing card says
    *No hay tarjeta SD*.
- **Settings (···)**: relay address (edited with the ByOS keyboard, `http://` added if
  missing), **Probar conexión** (`/ping`; Conectado / Sin conexión), cache size and **Borrar
  caché** (with confirmation), help text and credits, the Local tab note.
- **13 languages**: all texts are in `src/lang/ytmusic_tr.inc.c`; icons, separators and the
  dark palette follow the house style.
- **Memory**: network jobs and thumbnail decoding run in detached 256 KB-stack worker threads
  (one foreground API worker, one low-priority thumbnail worker, one cache download worker that
  stays alive while a queue plays); UI data is allocated per page and freed on exit; thumbnails
  use a 14-slot LRU in RAM (≈260 KB) with raw files on the SD card. `hibynet` helpers are
  protected from the memory guard while the app is open or a YouTube queue is active
  (`ym_net_foreground`).
- **Removable**: included in the Apps store list (like Podcasts, Vinyl, etc.); uninstall hides
  it from the home screen, install puts it back. `appdata/ytmusic` is included in ByOS backups
  automatically.

## Relay architecture

```
[HiBy: YT Music in hibyshell] --HTTP LAN--> [hibytube: ytmusicapi + yt-dlp + ffmpeg]
   |  YouTube tab: TSV pages, covers, M4A cache    (PC / Raspberry Pi / NAS)
   v
[stock hiby_player] <-- M4A files on the SD card (playctl unscanned list)
       ^
       +-- Local tab: Music/ on the card, no relay, no network
```

The relay API, setup, systemd example, auth/cookies notes and legal notes are in
[relay/ytmusic/README.md](../relay/ytmusic/README.md). In short:

- `GET /ping` → `hibytube 1`;
- `GET /home?lang=`, `/search?q=&type=&lang=`, `/album/<id>`, `/playlist/<id>`,
  `/artist/<id>` → compact UTF-8 TSV (item line: `kind, id, title, subtitle, duration_s,
  thumb, extra`; `#S` section markers; `#T` detail header; `#err` errors);
- `GET /stream/<videoId>.m4a?title=&artist=&album=` → cached faststart M4A with `Range`
  support; resolved once with yt-dlp (format 140/139 M4A, audio copied, fallback AAC 128k) and
  evicted LRU. The HiBy downloads it with `hibynet get` (resume) into its own cache and plays
  the local file; no long URLs or WebM handling are needed from the stock engine.

The app stores the relay URL in `config`; without it the first start chooses **Local**.

## Inspiration and licences

- **Sonix OS** (sonix-os.dev, GPL-3.0) already had a streaming section with a polished
  search/artist/album/playlist layout; we used it as **inspiration for the UX** (shelf home,
  search filters, album/artist pages, queue) and took no code (ByOS's licence is not GPL-3.0).
- **SimpMusic / InnerTune** (open-source lightweight YouTube Music clients) and the FOSS
  **ytmusicapi** (MIT) + **yt-dlp** (Unlicense) backend shape the relay feature set; the Thin
  UI + relay split follows `docs/research_youtube_music.md`.
- Icon artwork and UI code are original to this repository.

## Tests (PC, no device, no Internet)

```bash
bash tests/ytmusic_test.sh
```

1. `tests/ytmusic_test.c`: URL normalisation/encoding, TSV item/home/detail parsing and
   escaping, invalid IDs, error codes, config round-trip (`mode`), cache paths, stream URL with
   metadata, durations, thumbnail LRU cache, local defaults/matching/cap.
2. `tests/ytmusic_i18n_test.c`: every YMTR row in the 13 languages (same `%s/%d` sequence,
   glyph coverage, `tr_lang` returns it) and every `tr()` key the app uses resolves in all 13
   languages (including common labels from the shared tables).
3. `tests/ytrelay_test.py`: 13 tests over the real HTTP handler with a fake backend and
   resolver: `/ping`, `/search` validation and escaping, `/home` sections, detail headers,
   errors (`#err` + status), stream cache reuse, metadata reaching the resolver, `Range`/206/416,
   HEAD, `ytmusicapi` shape normalisation, public/auth home fallback, StreamCache LRU/failure
   cleanup.
4. `tests/ytmusic_render.sh`: 39 frames in `out/ytmusic_render/` (es/en/fr: home, mini player
   preparing/playing, search songs/albums, album, artist top/albums, settings, setup, local list
   and local playing) rendered with the real UI code and firmware font; checks no touch zone
   leaves the screen or overlaps.

## VM bench test (renovated harness, off-device)

Tested before touching the DAC with the renovated QEMU bench from `feat/vm-fidelity`:
**PREEMPT kernel 6.1.192** (`hiby.mem=own`, `hiby.zram=32`), 320×480 vfb, `hm_vmplayer` +
`hibyinput`, memory profile `own` (≈24 MB available) and ALSA dummy/loopback. The shell was
built with zig for `mipsel-linux-musleabihf` and staged in `~/hiby/vm_yt`; on the host a mock
relay (`tests/ytrelay_mock.py`, generated covers, M4A stand-ins) was served at `:8765` and the
guest reached it at `http://10.0.2.2:8765`.

Flow exercised with `vmdrive.py` (screenshots in `out/vm_run*/`):

1. Open **YT Music** from the launcher (icon present, 3×4 grid) → first start with no relay
   opens the setup card; **Abrir Ajustes** → Relay field (Spanish keyboard, typed
   `10.0.2.2:8765`; `http://` added) → **Probar conexión** shows *Conectado*; back → home
   shelves load from the mock relay, covers downloaded by `hibynet cover-get` and cached in
   `SD/ByOS/cache/ytmusic/thumbs/` (this caught and fixed a cross-filesystem `rename` EXDEV bug
   by keeping temp files on the SD cache).
2. YouTube search: tap search bar, type `Daft` → results; **Álbumes** filter → tap an album →
   album page → **Reproducir**: the app resolves the stream through the mock relay, writes
   `audio/<id>/track.m4a` + `cover.jpg` on the SD card, prefetches the next track and writes the
   player list request (`/tmp/hibymod_playreq`: `title=Random Access Memories`, six unscanned
   paths `a:\ByOS\cache\ytmusic\audio\...\track.m4a`); back gesture returns to search, back
   button to home. (Fixed a null `draw_wrapped` crash on the empty search hint found here.)
3. **Stop the mock relay** (no external device), put files in `SD/Music/YouTube/Artist/Album/`
   → tap **Local** tab → scan lists them sorted by title; tap a row → player request lists the
   local `a:\Music\...` files; search `Daft` filters the list locally; **close and reopen the
   app with the relay still off** → it reopens directly in Local and works.
4. Touch-to-feedback in the report: open app 24–32 ms, search open 125 ms (keyboard animation),
   album open 20 ms, play album 16 ms, back gesture 14 ms, local tab 96 ms (SD scan), local
   play 30 ms, reopen offline 25 ms (QEMU TCG; compare builds relative to each other).
5. Memory returned on exit: `app cerrada: memoria devuelta` log, shell returns to ~35.7 MB free;
   `ym_net_foreground` keeps helpers protected while active.

## Device test plan (still to do on the HiBy)

1. Build with `bash tools/wsl/zbuild_shell.sh`, deploy the shell + assets (including
   `shell/icons/ytmusic_*.ov`) and boot; the **YT Music** icon appears on the home screen and
   Apps lists it as an included app (install/uninstall works).
2. First start with no config: opens on **Local**; with music in `SD/Music` (or
   `SD/Music/YouTube`) songs list, search filters, tapping plays through the stock player,
   mini card follows pause/next/seek and Now Playing shows tags/cover; no Wi-Fi needed.
3. Start the relay on a PC/RPi (see relay README), configure the URL, tap **Probar conexión**
   (Conectado), home shelves load; verify the Spanish keyboard layers for digits/`:`/`.`
   (already exercised in the VM).
4. Search songs/albums/artists/playlists; play an album: first track starts after the relay
   resolves (1–4 s) and caches ~4–10 MB M4A + cover; next track prefetches while current plays;
   hardware next/prev and queue work; Now Playing shows title/artist/album/cover (M4A tags from
   the relay); leaving the app keeps playing and prefetching; playing local music ends the
   YouTube queue.
5. Wi-Fi off / relay off: YouTube tab shows *No se pudo cargar* / *Sin conexión*; Local still
   plays. Clear cache in Settings frees SD space; check `MemAvailable` with the app open
   (target: <1 MB extra in the shell plus the small workers).
6. Test long titles/artists in es/en/fr and the other 10 languages; edge back, home gesture and
   mini player tap → Now Playing → back.

## Not done / limits

- No account sign-in on the HiBy; personal home/playlists need `--auth` on the relay.
- No download-to-library action from the app yet (only the bounded streaming cache and the
  Local scan of files already on the card). A sync script or copying files to
  `SD/Music/YouTube` works today.
- No lyrics view in this app (Now Playing/Lyrics from the local file/`.lrc` still work).
- Local scan reads tags synchronously in the worker; 300 songs max, depth 5, folder `Music`
  only. Ogg/Opus files are listed with filename metadata (hibytag cannot read Ogg tags).
- Stream resolution depends on yt-dlp keeping up with YouTube; update the relay (`pip -U`).
- Legal: personal, local use only; do not expose the relay to the Internet and respect
  YouTube's terms and local law.
