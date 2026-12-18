# Online Music: the interface in ByOS and the service package

> **Independent project.** Online Music is an independent open-source client. It is not
> affiliated with, endorsed by or sponsored by Google or YouTube. YouTube and YouTube Music are
> trademarks of Google LLC. You are responsible for using it in line with the terms of the
> service you connect to.

**Online Music** (Spanish: *Música online*) lets you search and listen on the HiBy R3 II
through its DAC, in the system's iOS-style UI. It comes in two parts:

- **The interface, in the ByOS firmware** (`hibyshell`): search, home shelves, album, artist
  and playlist pages, the play queue that feeds the stock player, the settings page and the
  optional LAN relay tab. It has **no service code and no service texts**: it does not know
  which service it is showing.
- **The service, in a package of the App Store**: `org.byos.onlinemusic.yt`
  (`apps/ytmusic/`), a third-party client for YouTube Music. It contains a small backend
  program, the texts that name the service, the notice and the icon. It is **not part of the
  firmware**: it is installed from the **Apps** store (or from a `.hpk` on the SD card).

Without the package installed there is no Online Music icon on the home screen and nothing
about it in Settings. Installing the package adds the icon (with the package's own name and
artwork); tapping it opens the built-in interface on that package's backend. Uninstalling it
removes the icon.

**Status: Beta** — the code was tested on the PC and in the QEMU bench with real YouTube;
final verification on the HiBy DAC/device is pending (see the device test plan below). With
the package installed it works **directly on the device**: no relay, no computer and no
account are needed for search, home shelves, albums, playlists, artists and playback. The
relay tab is an optional alternative.

| | |
|---|---|
| Interface (firmware) | `src/ytmusic_core.inc.c` (TSV parser, URLs, config, thumbnail cache, the provider's paths and texts), `src/ytmusic_net.inc.c` (API jobs, thumbnails, stream cache, play queue), `src/ytmusic_ui.inc.c` (drawing), `src/ytmusic.inc.c` (provider selection, shell glue, gestures, keyboard, app loop), `src/lang/ytmusic_tr.inc.c` (the interface's texts, 13 languages, no service names). The file names keep the historical prefix `ytmusic`; nothing in them is specific to a service |
| Entry point | `omusic_open(a, ix, iy)`, called by `run_ext_app()` (`src/store.inc.c`) for an installed package with `provides=onlinemusic`; `omusic_pkg_removed()` on uninstall |
| Service package | `apps/ytmusic/`: `manifest.ini` (`id=org.byos.onlinemusic.yt`, `provides=onlinemusic`, `min_hibymod=0.2.0`), `backend.c` + `yt_cmd.inc.c` (the `omusic-yt` program: InnerTube catalog + player, chunked download), `yt_inner.inc.c` (lazy JSON -> TSV, audio format choice, fragmented M4A -> ADTS + ID3), `service.ini` (the service's texts, 13 languages), `data/NOTICE.txt`, `icon.png` (`mkicon.py`) |
| Shared HTTPS code | `src/hibynet_core.inc.c` (TLS with Mbed TLS, HTTP, URLs): included by the firmware's `hibynet` (`src/hibynet.c`) and by the package's backend, so both build from the same source. `hibynet` has no `yt` command any more |
| Build | `bash tools/wsl/zbuild_omusic_yt.sh` -> `out/apps/org.byos.onlinemusic.yt-1.0.0.hpk` |
| Relay (optional) | `relay/ytmusic/hibytube.py`, `relay/ytmusic/requirements.txt`, `relay/ytmusic/README.md` |
| Tests | `bash tests/ytmusic_test.sh` (interface logic, backend logic, backend program, texts, firmware-source guard, relay, UI frames) and `bash tests/hpk_test.sh` (installer: provider packages, old-shell refusal) |
| Mock relay | `python3 tests/ytrelay_mock.py --port 8765` (fixed shelves, generated covers, M4A stand-ins; optional relay tests) |
| Data | `/usr/data/hibymod/appdata/org.byos.onlinemusic.yt/config` (`url`, `cache_mb`, `mode=direct` or `mode=relay`) and `.../tmp/` (small request/TSV files) |
| Audio cache | `/usr/data/mnt/sd_0/ByOS/cache/org.byos.onlinemusic.yt/audio/<videoId>/track.aac` (backend: ADTS + ID3 tags) or `track.m4a` (relay), `cover.jpg` beside it; thumbnails in `.../thumbs/` and `.../big/`; default cap 300 MB, LRU, cleared in the app's settings |
| Screen images | `docs/media/apps/ytmusic/` (frames rendered by `tests/ytmusic_render.sh` with made-up covers) |

## How the two parts fit together

```
[home screen]  icon of the installed package (its name, its icon.png)
      |  tap -> run_ext_app(): the manifest says provides=onlinemusic
      v
[hibyshell: Online Music interface]   texts of the service  <- apps/<id>/service.ini
      |  one short process per request:  apps/<id>/bin/omusic-yt home|search|album|... OUT.tsv
      v                                  apps/<id>/bin/omusic-yt play LANG ID OUT.aac ...
[package backend omusic-yt]  ->  HTTPS  ->  the service
      |
[TSV page in appdata/<id>/tmp/]   [audio on the SD card: ByOS/cache/<id>/audio/<id>/track.aac]
      |                                        |
[interface draws the page]        [stock hiby_player] <- unscanned playctl list
```

- **The manifest key.** `provides=onlinemusic` marks a package as the service of this
  interface (`docs/APP_FORMAT.md` §7 has the rules and the backend contract). The installer
  only validates the key; the shell acts on it when the icon is tapped.
- **The backend contract.** `exec` is called as `home LANG OUT`,
  `search songs|albums|artists|playlists LANG QUERY OUT`, `album|playlist|artist LANG ID OUT`
  and `play LANG ID OUT [TITLE ARTIST ALBUM]`; it writes a TSV page or an audio file and exits
  0 (done), 1 (not found / no playable audio), 2 (network), 3 (usage) or 4 (input/output).
  `play` prints `progress GOT TOTAL` lines on stderr. Run without arguments it prints one line
  and exits 0. The shell passes `HIBYNET_TIMEOUT`, `HIBYNET_UA` and `HIBYNET_CA` (the
  firmware's CA bundle, so the package does not carry one).
- **The texts.** The shell's table (`YMTR`) has only interface words: Songs, Albums, Play,
  Shuffle, Relay, Clear cache… The tab label ("YouTube"), the help paragraph, the
  not-affiliated notice and the relay card text come from the package's `service.ini`, in the
  13 languages. If a package has no `service.ini`, the tab shows the package's name, the relay
  card says "Set up the relay in Settings" and the help and notice are left out.
- **Version gate.** The package needs the shell contract `0.2.0` (`HPK_HIBYMOD_VERSION`),
  which introduced `provides`. A shell with contract 0.1.0 refuses it with its "Requires a
  newer version" message, in the store and from the SD card, instead of launching the backend
  as if it were an app.
- **Location.** Like any package it can live on the HiBy or on the SD card (stub in
  `/usr/data`, `docs/STORE.md` §4). With the card out the icon says the app is on the SD card.
- **Uninstall.** Uninstalling stops the play queue and removes the package and the icon;
  settings and cache stay, like any app's data. "Uninstall and delete data" also removes
  `appdata/<id>` and `SD/ByOS/cache/<id>`.
- **Build check.** `tools/make_payload.py` refuses to build a firmware payload whose
  `hibyshell` or `hibynet` contains a service marker (`youtube`, `innertube`, `googlevideo`,
  `ytmusic`, `WEB_REMIX`, `ANDROID_VR`, `IOS_PRODUCER`) or a shell icon named after one.

## What it does

- **Root** with a search bar, a source control with two tabs (the service's tab and
  **Relay**), settings (`...`) and an iOS-style collapsing large title. Scroll physics,
  edge-back, the bottom home gesture, multitasking and the home indicator are the same as in
  the other ByOS apps.
- **Service tab (default, the package's backend, on the device)**. With this package its
  label is "YouTube": the plain name of the third-party service it connects to (YouTube Music),
  never the app's name or a logo.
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
  configured in the app's settings (address, ping, cache) and delivers the same TSV pages plus
  M4A audio (`track.m4a`). Without a relay address the tab shows a short setup card that opens
  the settings; the service tab keeps working regardless. The relay tab is part of the
  interface: it speaks plain HTTP to an address you type and does not use the package's
  backend.
- **Settings (`...`)**: relay address (only needed for the Relay tab), **Probar conexión**,
  cache size and **Borrar caché** (with confirmation). Below them, from the package: the help
  text and the not-affiliated notice (independent open-source client, not affiliated with,
  endorsed or sponsored by Google or YouTube; trademarks of Google LLC; the user is responsible
  for using it in line with the terms of the service; audio cached temporarily on the card;
  which API each tab uses), in the 13 languages.
- **13 languages**: the interface's texts are in `src/lang/ytmusic_tr.inc.c`, the service's
  in `apps/ytmusic/service.ini`. The package's name on the home screen comes from its manifest
  (Spanish, English and French; the other languages show the English name, as for every
  package).
- **Memory**: API jobs and thumbnails run in detached 256 KB-stack worker threads. While the
  app is open or a queue is active (`ym_net_foreground`) the firmware's `hibynet` (covers,
  relay) is spared by the memory guard and the backend process is started with the same
  reserve (`oom_score_adj` -700). Measured peak RSS of the backend code is about 1.4–1.5 MB for catalog
  answers and below 1 MB for a tracked playback on the QEMU bench (measured when it was the
  `hibynet yt` command; the code is the same); JSON answers are bounded (1.2 MB max) and freed
  as soon as the TSV is written; audio goes to the card, never to RAM.
- **Backups**: `appdata/<id>` is included in ByOS backups like every app's data.

## How the backend works (`omusic-yt`)

- **Catalog**: `omusic-yt search|home|album|playlist|artist ... OUT.tsv` POSTs to
  `music.youtube.com/youtubei/v1/{search,browse}` as the `WEB_REMIX` client, then
  `apps/ytmusic/yt_inner.inc.c` walks the JSON lazily (no DOM) and writes the compact TSV the
  interface parses (`#S` shelves, `#T` detail header, item lines, `#err` errors).
- **Audio resolution**: `omusic-yt play LANG VIDEOID OUT.aac [TITLE ARTIST ALBUM]` asks
  `www.youtube.com/youtubei/v1/player` with `IOS_PRODUCER` first (direct AAC `.m4a` URLs,
  itag 140/139, no login or PoToken), falling back to `IOS` and `ANDROID_VR`. WebM/Opus formats
  are ignored because the stock HiBy engine cannot decode them.
- **Download**: googlevideo requires a bounded `Range` header and limits an unauthenticated
  stream URL after about 1 MiB. The backend fetches the file in bounded 1 MiB chunks
  (`Range: bytes=N-M`), printing `progress got total` lines for the mini player, into a `.part`
  file on the SD card.
- **Remux**: the fragmented MP4 (`moof`/`mdat`) is converted in C to standard ADTS AAC frames
  (`yt_remux_m4a_adts`), preceded by an ID3v2.4 tag with UTF-8 `TIT2/TPE1/TALB`. The stock
  player opens `.aac` from the SD card and reads the tags; `cover.jpg` in the same folder gives
  the artwork. No `ffmpeg`, no extra libraries, no re-encoding.
- **Queue/cache** (interface): the audio cache is under `ByOS/cache/<id>/audio/<videoId>/`;
  the next track is prefetched while the current one plays, old folders are evicted by LRU
  under `cache_mb`, and the list is sent to `playctl`. Switching back to local music or the
  stock player ends the session quietly.
- **TLS**: Mbed TLS, linked statically into the backend, with certificate verification
  against the firmware's CA bundle (`HIBYNET_CA`, or `/usr/data/hibymod/shell/cacert.pem`).

## Build and install

```bash
bash tools/wsl/zbuild_net.sh          # once: builds Mbed TLS for MIPS (and the firmware's hibynet)
bash tools/wsl/zbuild_omusic_yt.sh    # out/apps/org.byos.onlinemusic.yt-1.0.0.hpk (+ hpk.py verify)
```

The script compiles `apps/ytmusic/backend.c` with the same zig cross compiler and Mbed TLS
build as `hibynet` (static, musl, hard float, mips32r2), copies `manifest.ini`, `icon.png`,
`service.ini` and `data/`, and packs them with `tools/hpk.py build`, which adds `licenses/`
(the third-party notices of the package: `tools/notices.py`, `hpk:org.byos.onlinemusic.yt`).

To install it on a device that runs a ByOS with contract 0.2.0 or newer:

- **From the store**: open **Apps**, find *Online Music* and tap **GET** (the listing is
  generated with `python tools/mkrepo.py --keep out/apps/org.byos.onlinemusic.yt-1.0.0.hpk`:
  `repo/index.json`, `repo/icons/` and the asset in `out/repo_assets/`; publishing is
  described in `docs/STORE.md` §2).
- **From the SD card**: copy the `.hpk` to `/Apps` on the card; it appears in **Apps** under
  the packages of the card.

## Optional relay

The relay is available for LAN setups, personal `ytmusicapi` cookies or when a future YouTube
change temporarily breaks the direct client. It lives in `relay/ytmusic/hibytube.py`; setup,
systemd example and API are in [relay/ytmusic/README.md](../relay/ytmusic/README.md). It speaks
the same TSV protocol: `GET /ping`, `/home?lang=`, `/search?q=&type=&lang=`, `/album/<id>`,
`/playlist/<id>`, `/artist/<id>` and `/stream/<videoId>.m4a?title=&artist=&album=` (cached
faststart M4A with `Range` support). The app stores `url` and `mode=relay|direct` in `config`.
The relay runs on your own computer and is not part of the firmware or of the package.

## Limits and notes

- The backend is a thin client of YouTube's private InnerTube API, so it may need a client
  version or fallback order update if YouTube changes its responses: that is now a **package
  update** in the store, not a firmware update. The parser tolerates missing fields and the
  interface reports a clean load error with **Reintentar** instead of hanging.
- It does not sign in: home shelves are the public ones and personal library/playlists are not
  shown. For account features use the optional relay with `--auth`.
- No lyrics view in this app (Now Playing/Lyrics from the stock player still work).
- Legal: independent client, not affiliated with, endorsed or sponsored by Google or YouTube
  (see the notice at the top). Personal use only; the user is responsible for using it in line
  with the terms of the service and local law. The relay must not be exposed to the Internet.
- Naming: the package is called Online Music / Música online / Musique en ligne. "YouTube" is
  used only as the plain-text label of the source tab, in the help/notice texts that say which
  service the tab connects to and in the package's store description; all of that is in the
  package. The icon is our own artwork (white sound-wave bars on a blue-to-violet tile).
- What is left in the firmware that relates to the relay: the generic Relay tab. It accepts
  any relay that answers `GET /ping` with one line `<name> <protocol version>` (hibytube
  answers `hibytube 1`); the firmware does not contain the relay program's name.
- The app does not scan the SD card's `Music` folder — local music belongs to the stock Music
  app; this app only plays from its two online source tabs.
- Builds made before the split kept their data under the id `ytmusic`
  (`appdata/ytmusic`, `SD/ByOS/cache/ytmusic`). It is not migrated: the package starts with
  default settings, and the old cache folder on the card can be deleted by hand.

## Tests (PC, no device, no Internet)

```bash
bash tests/ytmusic_test.sh
bash tests/hpk_test.sh
```

`tests/ytmusic_test.sh`:

1. `tests/ytmusic_test.c` (interface logic, ASan/UBSan): URL normalisation/encoding, TSV
   parsing (items, home sections, detail header, `#err`), invalid IDs, config round-trip
   (`direct`/`relay`, legacy numeric modes -> direct), per-package paths (`track.aac` backend /
   `track.m4a` relay), stream URL with metadata, durations, thumbnail LRU cache, and the
   `service.ini` parser (language fallback order, limits, the real file of the package).
2. `tests/ytdirect_test.c` (backend logic, ASan/UBSan): trimmed real InnerTube answers in
   `tests/fixtures/ytmusic/` (search songs/albums/artists/playlists, home shelves,
   album/playlist/artist pages, player formats) -> TSV checks; `IOS`/AAC player format
   selection rejects WebM; synthetic fragmented M4A -> ADTS frames + ID3v2.4 UTF-8 tags,
   byte-exact payloads.
3. The backend program built for the PC: no arguments -> one line and exit 0; unknown command,
   missing arguments and bad ids -> exit 3; without network (`unshare -rn`) `home` exits 2 at
   once and `play` exits 1, leaving no file behind.
4. `tests/ytmusic_i18n_test.c`: every YMTR row in the 13 languages (same `%s/%d` sequence,
   glyph coverage, `tr_lang` returns it), every `tr()` key the interface uses resolves in all
   13 languages, **no YMTR text names a service**, and the package's `service.ini` has its four
   texts in the 13 languages with glyphs the firmware font can draw.
5. A guard over the firmware sources: no service code, text or icon in `src/`, `shell/icons/`
   or the launcher's icon script.
6. `tests/ytrelay_test.py`: 13 tests over the real relay HTTP handler with a fake backend and
   resolver: `/ping`, `/search`, `/home`, detail headers, errors, stream cache reuse, metadata,
   `Range`/206/416, HEAD, normalisation, auth/public home fallback, cache LRU.
7. `tests/ytmusic_render.sh`: 54 frames in `out/ytmusic_render/` (es/en/fr with the package's
   texts: home, mini player preparing/playing, search songs/albums, album, artist top/albums,
   settings, relay setup; plus three English frames **without** a `service.ini`, to check the
   generic fallbacks) with the real UI code and firmware font; checks no touch zone leaves the
   screen or overlaps.

`tests/hpk_test.sh` (installer, `docs/APP_FORMAT.md`): a provider package installs, is listed
with its `provides`, keeps or deletes its data on uninstall; malformed `provides` values are
rejected; the real `.hpk` installs and carries its notice and licences; the installer of a
0.1.0 shell refuses both with `err.newer` and leaves nothing behind; the older packages
(`hola`, `navegador`) still build and verify.

## VM bench test (off-device)

These results were measured **before the split**, when the same service code was the
`hibynet yt` command of the firmware; the catalog, download and remux code is unchanged, only
the program it is linked into and the paths (now per package id) differ.

**Bench**: renovated QEMU bench from `feat/vm-fidelity`: **PREEMPT kernel 6.1.192**
(`hiby.mem=own`, `hiby.zram=32`), 320x480 vfb, `hm_vmplayer` + `hibyinput`, profile `own`
(~24 MB available) and ALSA dummy/loopback. The shell and `hibynet` were cross-built with zig
for `mipsel-linux-musleabihf` and staged in `~/hiby/vm_yt`; the guest reached
`music.youtube.com` and `www.youtube.com` through QEMU user networking (real Internet, no mock
relay).

**Results** (screenshots in `out/vm_direct2/`, not kept in the repository):

1. Fresh install (no config): opening the app starts in **direct** mode, loads the real
   Spanish home shelves and downloads/caches covers in the `thumbs/` folder of its cache.
   `config` is written as `mode=direct` with no URL needed.
2. Search `Daft` with the Spanish keyboard, **Álbumes** filter, open **Daft** (The Art of Noise)
   — album page with cover and tracks.
3. **Reproducir**: the player request is resolved with `IOS_PRODUCER`, the first two tracks
   are downloaded in 1 MiB Range chunks, remuxed to ADTS+ID3 on the device, `cover.jpg` and the
   `.aac` files are written, and an unscanned playctl list of 16 paths
   (`a:\ByOS\cache\<id>\audio\<videoId>\track.aac`) is sent. The mini player shows the playing
   track and cover.
4. `play` measured on the guest: full 5.8 MB track downloaded + remuxed with peak RSS
   **~0.9 MB**; catalog `home`/`artist` peak RSS **~1.4–1.5 MB**. Guest `/tmp` is only 4 MB, so
   the app's cache/temp layout on `/usr/data` and the SD card was verified to keep audio on the
   card.
5. Switching to the **Relay** tab with no address shows the setup card; the service tab keeps
   its data. The relay path remains covered by the 13 relay tests and was previously exercised
   in the same bench with the mock relay.

## Device test plan (when authorised)

1. Install the firmware build (shell with contract 0.2.0 + `hibynet` + `cacert.pem`). Check
   that there is **no** Online Music icon on the home screen.
2. Install the package (store, or `.hpk` in `/Apps` on the card): the icon appears at the end
   of the last home screen page.
3. Wi-Fi on; open **Online Music** without any config: home shelves load and covers appear.
4. Search songs/albums/artists/playlists; open an album/artist/playlist; play a song: the first
   track starts after download + remux; check DAC output, ID3 title/artist/album and cover in
   Now Playing, next-track prefetch, pause/resume/next and home gesture.
5. Turn Wi-Fi off and retry: the page shows *No se pudo cargar* with **Reintentar** (no hang).
6. Optional: configure the Relay tab with the same PC/RPi server and verify both modes.
7. Uninstall the package from **Apps** › Installed: the music stops, the icon disappears;
   with "Uninstall and delete data" the cache folder on the card is gone.
