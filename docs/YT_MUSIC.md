# Online Music app (id `ytmusic`)

> **Independent project.** Online Music is an independent open-source client. It is not
> affiliated with, endorsed by or sponsored by Google or YouTube. YouTube and YouTube Music are
> trademarks of Google LLC. You are responsible for using it in line with the terms of the
> service you connect to.

**Online Music** (Spanish: *Música online*) is a native app in `hibyshell` to search and listen
on the HiBy R3 II through its DAC, adapted to the system's iOS-style UI. It is a third-party
client for YouTube Music; the app id, the file names, the function prefixes (`ym_*`,
`ytmusic_*`) and the cache/config paths keep the internal name `ytmusic`.

**Status: Beta** — implemented and tested on PC and in the renovated QEMU bench with real YouTube; final verification on the HiBy
DAC/device is pending (see the device test plan below). It works **directly on the device by
default**: no relay, no computer, no account and no external device are needed for search,
home shelves, albums, playlists, artists and playback. A relay tab is kept as an optional
alternative.

| | |
|---|---|
| Code | `src/ytmusic_core.inc.c` (TSV parser, URLs, config, thumbnail cache), `src/ytmusic_net.inc.c` (API jobs, thumbnails, stream cache, play queue), `src/ytmusic_ui.inc.c` (drawing), `src/ytmusic.inc.c` (shell glue, gestures, keyboard, app loop), `src/lang/ytmusic_tr.inc.c` (13 languages) |
| Direct mode | `src/hibynet_yt.inc.c` (`hibynet yt ...` subcommand: InnerTube catalog + player, chunked download) and `src/yt_inner.inc.c` (lazy JSON -> TSV, audio format choice, fragmented M4A -> ADTS + ID3) |
| Relay (optional) | `relay/ytmusic/hibytube.py`, `relay/ytmusic/requirements.txt`, `relay/ytmusic/README.md` |
| Entry point | `ytmusic_app_at(ix, iy)`; launcher id `"ytmusic"`, icon `theme/launcher_icons.js` (`ICONS.ytmusic`) / `theme/ytmusic_icon.py` -> `shell/icons/ytmusic_{48,56,64}.ov` |
| Tests | `bash tests/ytmusic_test.sh`: pure logic (`tests/ytmusic_test.c`, ASan/UBSan), direct core (`tests/ytdirect_test.c` + `tests/fixtures/ytmusic/`), 13-language texts (`tests/ytmusic_i18n_test.c`), relay HTTP/API/cache/Range (`tests/ytrelay_test.py`), UI frames and touch zones (`tests/ytmusic_render.sh` -> `out/ytmusic_render/`) |
| Mock relay | `python3 tests/ytrelay_mock.py --port 8765` (fixed shelves, generated covers, M4A stand-ins; optional relay tests) |
| Data | `/usr/data/hibymod/appdata/ytmusic/config` (`url`, `cache_mb`, `mode=direct` or `mode=relay`), `appdata/ytmusic/tmp/` (small request/TSV files) |
| Audio cache | Direct: `/usr/data/mnt/sd_0/ByOS/cache/ytmusic/audio/<videoId>/track.aac` (ADTS + ID3 tags). Relay: `.../track.m4a`. `cover.jpg` beside it; thumbnails in `.../thumbs/` and `.../big/`; default cap 300 MB, LRU, cleared in Settings |
| Screen images | `docs/media/apps/ytmusic/` (frames rendered by `tests/ytmusic_render.sh` with made-up covers) |

## What it does

- **Root** with a search bar, a **YouTube / Relay** source control, settings (`...`) and an
  iOS-style collapsing large title. Scroll physics, edge-back, the bottom home gesture,
  multitasking and the home indicator are the same as in the other ByOS apps.
- **YouTube tab (default, direct on the device)**: the tab label is the plain name of the
  third-party service it connects to (YouTube Music), never the app's name or a logo
  - home shelves (mixes, new releases, playlists) in the interface language, three cards per
    row with cached covers;
  - **Search** with the ByOS keyboard (all 13 languages), debounced as you type, four filters:
    *Songs, Albums, Artists, Playlists*; tapping a song queues the results, tapping the others
    opens their page;
  - **Album / Playlist page**: cover, title, artist/owner, year or track count, **Play** and
    **Shuffle**, numbered track rows with duration, current track highlighted;
  - **Artist page**: top songs and albums, each album opens its page;
  - tapping a song starts a queue; the current track and the next one are downloaded to the SD
    card as ADTS `.aac` files with ID3 title/artist/album and `cover.jpg` beside them, sent to
    the stock player as an unscanned list (`playctl`), so the HiBy DAC, volume, EQ, Bluetooth
    and Now Playing are used as usual;
  - a **mini player card** shows preparing percentage, playing/paused or error; its button
    plays/pauses or cancels/retries; tapping the card opens Now Playing (`np_app_run`).
- **Relay tab (optional)** talks to `relay/ytmusic/hibytube.py` over HTTP on the LAN. It is
  configured in Settings (address, ping, cache) and delivers the same TSV pages plus M4A audio
  (`track.m4a`). Without a relay address the tab shows a short setup card that opens Settings;
  the YouTube tab keeps working regardless.
- **Settings (`...`)**: relay address (only needed for the Relay tab), **Probar conexión**,
  cache size and **Borrar caché** (with confirmation), help text (`YTM_HELP`) and the
  not-affiliated notice (`YTM_NOTE`: independent open-source client, not affiliated with,
  endorsed or sponsored by Google or YouTube; trademarks of Google LLC; the user is responsible
  for using it in line with the terms of the service; audio cached temporarily on the card;
  which API each tab uses), in the 13 languages.
- **13 languages**: all texts are in `src/lang/ytmusic_tr.inc.c`; icons, separators and the
  dark palette follow the house style.
- **Memory**: API jobs and thumbnails run in detached 256 KB-stack worker threads; the
  `hibynet` helper is protected from the memory guard while the app is open or a queue is
  active (`ym_net_foreground`). Its measured peak RSS is about 1.4–1.5 MB for catalog answers
  and below 1 MB for a tracked playback on the QEMU bench; JSON answers are bounded (1.2 MB
  max) and freed as soon as the TSV is written; audio goes to the card, never to RAM.
- **Removable**: included in the Apps store list (like Podcasts, Vinyl, etc.); uninstall hides
  it from the home screen, install puts it back. `appdata/ytmusic` is included in ByOS backups
  automatically.

## How the direct mode works

```
[HiBy: Online Music in hibyshell]
   |  UI job -> `hibynet yt ...` (static MIPS helper, TLS via mbedtls)
   v
[music.youtube.com / www.youtube.com InnerTube API]
   |  WEB_REMIX search/browse (lazy JSON -> compact TSV)   IOS_PRODUCER/IOS/ANDROID_VR player
   v
[ADTS .aac on the SD card: audio/<id>/track.aac + ID3 + cover.jpg]
   |
[stock hiby_player]  <- unscanned playctl list (`a:\ByOS\cache\ytmusic\audio\...\track.aac`)
```

- **Catalog**: `hibynet yt search|home|album|playlist|artist ... OUT.tsv` POSTs to
  `music.youtube.com/youtubei/v1/{search,browse}` as the `WEB_REMIX` client, then
  `src/yt_inner.inc.c` walks the JSON lazily (no DOM) and writes the compact TSV the app already
  parses for the relay (`#S` shelves, `#T` detail header, item lines, `#err` errors).
- **Audio resolution**: `hibynet yt play LANG VIDEOID OUT.aac [TITLE ARTIST ALBUM]` asks
  `www.youtube.com/youtubei/v1/player` with `IOS_PRODUCER` first (direct AAC `.m4a` URLs,
  itag 140/139, no login or PoToken), falling back to `IOS` and `ANDROID_VR`. WebM/Opus formats
  are ignored because the stock HiBy engine cannot decode them.
- **Download**: googlevideo now requires a bounded `Range` header and limits an unauthenticated
  stream URL after about 1 MiB. The helper fetches the file in bounded 1 MiB chunks
  (`Range: bytes=N-M`), printing `progress got total` lines for the mini player, into a `.part`
  file on the SD card.
- **Remux**: the fragmented MP4 (`moof`/`mdat`) is converted in C to standard ADTS AAC frames
  (`yt_remux_m4a_adts`), preceded by an ID3v2.4 tag with UTF-8 `TIT2/TPE1/TALB`. The stock
  player opens `.aac` from the SD card and reads the tags; `cover.jpg` in the same folder gives
  the artwork. No `ffmpeg`, no extra libraries, no re-encoding.
- **Queue/cache**: the app keeps the audio cache under `ByOS/cache/ytmusic/audio/<id>/`, prefetches
  the next track while the current one plays, evicts old folders by LRU under `cache_mb`, and
  sends the list to `playctl`. Switching back to local music or the stock player ends the
  session quietly.

## Optional relay

The original relay is still available for LAN setups, personal `ytmusicapi` cookies or when a
future YouTube change temporarily breaks the direct client. It lives in
`relay/ytmusic/hibytube.py`; setup, systemd example and API are in
[relay/ytmusic/README.md](../relay/ytmusic/README.md). It speaks the same TSV protocol:
`GET /ping`, `/home?lang=`, `/search?q=&type=&lang=`, `/album/<id>`, `/playlist/<id>`,
`/artist/<id>` and `/stream/<videoId>.m4a?title=&artist=&album=` (cached faststart M4A with
`Range` support). The app stores `url` and `mode=relay|direct` in `config`; old configs open in
direct mode and keep their relay URL for the Relay tab.

## Limits and notes

- Direct mode is a thin client of YouTube's private InnerTube API, so it may need a client
  version or fallback order update if YouTube changes its responses. The parser tolerates
  missing fields and reports a clean load error with **Reintentar** instead of hanging.
- It does not sign in: home shelves are the public ones and personal library/playlists are not
  shown. For account features use the optional relay with `--auth`.
- No lyrics view in this app (Now Playing/Lyrics from the stock player still work).
- Legal: independent client, not affiliated with, endorsed or sponsored by Google or YouTube
  (see the notice at the top). Personal use only; the user is responsible for using it in line
  with the terms of the service and local law. The relay must not be exposed to the Internet.
- Naming: the app is called Online Music / Música online (translated in the 13 languages in
  `YMTR`). "YouTube" is used only as the plain-text label of the source tab and in the
  help/notice texts that say which service the tab connects to; the launcher icon is our own
  artwork (white sound-wave bars on a blue-to-violet tile).
- The app no longer scans the SD card's `Music` folder — local music belongs to the stock Music
  app; this app only plays from its two online source tabs.

## Tests (PC, no device, no Internet)

```bash
bash tests/ytmusic_test.sh
```

1. `tests/ytmusic_test.c`: URL normalisation/encoding, TSV parsing (items, home sections,
   detail header, `#err`), invalid IDs, config round-trip (`direct`/`relay`, legacy numeric
   modes -> direct), cache paths (`track.aac` direct / `track.m4a` relay), stream URL with
   metadata, durations, thumbnail LRU cache.
2. `tests/ytdirect_test.c`: trimmed real InnerTube answers in `tests/fixtures/ytmusic/` (search
   songs/albums/artists/playlists, home shelves, album/playlist/artist pages, player formats)
   -> TSV checks; `IOS`/AAC player format selection rejects WebM; synthetic fragmented M4A ->
   ADTS frames + ID3v2.4 UTF-8 tags, byte-exact payloads. ASan/UBSan.
3. `tests/ytmusic_i18n_test.c`: every YMTR row in the 13 languages (same `%s/%d` sequence,
   glyph coverage, `tr_lang` returns it) and every `tr()` key the app uses resolves in all 13
   languages.
4. `tests/ytrelay_test.py`: 13 tests over the real relay HTTP handler with a fake backend and
   resolver: `/ping`, `/search`, `/home`, detail headers, errors, stream cache reuse, metadata,
   `Range`/206/416, HEAD, normalisation, auth/public home fallback, cache LRU.
5. `tests/ytmusic_render.sh`: 51 frames in `out/ytmusic_render/` (es/en/fr: home, mini player
   preparing/playing, search songs/albums, album, artist top/albums, settings, direct home and
   relay setup) with the real UI code and firmware font; checks no touch zone leaves the screen
   or overlaps.

## VM bench test (renovated harness, off-device)

Tested with real YouTube over the QEMU user network, before touching the DAC:

**Bench**: renovated QEMU bench from `feat/vm-fidelity`: **PREEMPT kernel 6.1.192**
(`hiby.mem=own`, `hiby.zram=32`), 320x480 vfb, `hm_vmplayer` + `hibyinput`, profile `own`
(~24 MB available) and ALSA dummy/loopback. The shell and `hibynet` were cross-built with zig
for `mipsel-linux-musleabihf` and staged in `~/hiby/vm_yt`; the guest reached
`music.youtube.com` and `www.youtube.com` through QEMU user networking (real Internet, no mock
relay).

**Results** (screenshots in `out/vm_direct2/`, not kept in the repository):

1. Fresh install (no config): opening the app starts in **direct** mode, loads the real
   Spanish home shelves and downloads/caches covers in
   `SD/ByOS/cache/ytmusic/thumbs/`. `config` is written as `mode=direct` with no URL needed.
2. Search `Daft` with the Spanish keyboard, **Álbumes** filter, open **Daft** (The Art of Noise)
   — album page with cover and tracks.
3. **Reproducir**: the app resolves the player with `IOS_PRODUCER`, downloads the first two
   tracks in 1 MiB Range chunks, remuxes to ADTS+ID3 on the device, writes `cover.jpg` and the
   `.aac` files, and sends an unscanned playctl list of 16 paths
   (`a:\ByOS\cache\ytmusic\audio\<id>\track.aac`). The mini player shows the playing track and
   cover; the shell log confirms `ytmusic: reproducir 16 pistas desde 0`.
4. `hibynet yt play` measured on the guest: full 5.8 MB track downloaded + remuxed with peak RSS
   **~0.9 MB**; catalog `home`/`artist` peak RSS **~1.4–1.5 MB**. Guest `/tmp` is only 4 MB, so
   the app's cache/temp layout on `/usr/data` and the SD card was verified to keep audio on the
   card.
5. Switching to the **Relay** tab with no address shows the setup card; the YouTube tab keeps
   its data. The relay path remains covered by the 13 relay tests and was previously exercised
   in the same bench with the mock relay.

## Device test plan (when authorised)

1. Install the build (shell + new `hibynet` + `cacert.pem`).
2. Wi-Fi on; open **Online Music** without any config: direct home shelves load and covers appear.
3. Search songs/albums/artists/playlists; open an album/artist/playlist; play a song: the first
   track starts after download + remux; check DAC output, ID3 title/artist/album and cover in
   Now Playing, next-track prefetch, pause/resume/next and home gesture.
4. Turn Wi-Fi off and retry: the page shows *No se pudo cargar* with **Reintentar** (no hang).
5. Optional: configure the Relay tab with the same PC/RPi server and verify both modes.
