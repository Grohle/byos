# Companion sync: settings, audio content, Spotify playlists and mixes

The ByOS apps (ByOS Desktop on Windows, the Android app) do more than install ByOS:

1. back up, restore and copy the HiBy's settings;
2. send audio content to the HiBy: PEQ filters (AutoEq), equalizer curves, MSEB presets;
3. import Spotify playlists, one by one, matched to the songs on the HiBy;
4. make mixes on the computer or phone (never on the HiBy) and put them on the HiBy.

All the logic is in the shared Kotlin core (`android/hibyos-install/core/.../companion/`), so
byos-cli (which ByOS Desktop runs) and the Android app behave the same.

## 1. How things reach the HiBy: the Companion inbox

No new protocol. The apps use the paired ByOS Sync channel they already have (USB, or Wi-Fi
encrypted), which only writes the SD card. The shell (`src/cfgsync.inc.c`) does the rest:

| The app writes | The HiBy answers |
|---|---|
| `ByOS/Companion/inbox/<id>.byos-settings` (a bundle, §2) | `ByOS/Companion/outbox/<id>.result`: `applied`, `partial <what>`, `declined`, `invalid <why>`, then one section id per line |
| `ByOS/Companion/inbox/<id>.export` (`sections all`) | `ByOS/Companion/outbox/<id>.byos-settings` (the backup) |

- The shell looks at the inbox every 3 s while it is idle on Home or a HiBy screen. Inside a
  ByOS app the request waits; the app shows "Sent. The HiBy will ask when it is back on its home
  screen".
- A bundle is read whole into memory and deleted from the card at once. A Spotify sign-in never
  stays on the FAT card.
- Every line is checked with the same rules as the apps. If anything is doubtful, the whole
  bundle is refused. It never half-applies.
- The user sees an iOS alert listing what arrived ("¿Aplicar ajustes de ByOS Desktop · ANA-PC?
  Centro de control, Sonido…") and nothing is applied without **Aplicar**. The alert shows over
  any screen (`sy_alert`).
- Writes are tmp + fsync + rename. `launcher.conf` keeps its `.bak`. After applying, the shell
  reloads `launcher.conf` the way it starts and repaints Home.
- A backup never carries the Spotify sign-in, and neither does a backup file on the computer.

## 2. The settings bundle (`.byos-settings`, version 1)

Plain UTF-8 text: a person can read a backup, and the device parser stays small.

```
#BYOS-SETTINGS 1
@meta from ByOS Desktop · ANA-PC
@meta created 2026-12-15T13:00:00Z
@section control_center
cc v2 v3 npwide airplane noise bt
@section sound
gain 1
eqbands -20,0,10,0,0,0,0,10,20,30
@file peq/Sennheiser HD 650 (oratory1990).peq
Preamp: -6.1 dB
Filter 1: ON LSC Fc 105 Hz Gain 6.4 dB Q 0.70
@endfile
```

| Section | Holds | Applied as |
|---|---|---|
| `home` | `launcher.conf`: layout, order, icon, cols, wall, dock, page, removed, look | those lines of `launcher.conf` replaced |
| `widgets`, `control_center`, `gestures` | `widgets`, `cc`, `gesture` lines | same |
| `keyboard` | `lang`, `kb`, `kbs` | same |
| `interface` | `corners`, `volui`, `sync` | same |
| `power` | `mode 0..2`, `nocharge 0/1` | `pw_apply`, `pw_set_nocharge` |
| `sound` | `gain balance gapless fade filter mseb playmode eq eqpreset replaygain msebrange peqon dac_filter`; vectors `eqbands` (10 × 0.1 dB, Custom style, ±12 dB) and `msebv` (10) | the 'S' settings API (`hs_set`, `setv`), the DAC filter through amixer. **Never Line Out or the volume.** |
| `mseb_presets` (or `@file mseb/*.txt`) | `name<TAB>range<TAB>v0,...,v9` | merged by name into `mseb_presets.txt` (24 at most) |
| `peq_presets` (`@file peq/NAME.peq`) | Equalizer APO / AutoEq text | `/usr/data/peq/NAME.peq` (the PEQ editor and HiBy read the text) |
| `spotify` | `client_id`, `refresh_token`, `account`, `scope`, optional `link CODE` | `/usr/data/hibymod/spotify/token.conf`, mode 0600 (§4.4) |

In the `cc` line, `v3` (since 1.2.8) means that the `noise` control was already checked. ByOS
1.2.7 saved layouts without it; when a later version reads one (no `v3`, no `noise`, and no
`headphones` app in the file, which 1.2.6 and earlier always name), it puts the control back
once, after `airplane`.

Rules, checked by both sides:
- the first line is exactly the magic and a known version;
- known sections and keys only, with ranges as above;
- `@file` only in `peq/` (`.peq`) or `mseb/` (`.txt`), and only with safe preset names: printable
  ASCII, no `/ \ : * ? " < > |`, at most 32 characters, not `none`;
- at most 256 KB in total and 16 KB per file;
- no control characters except tab.

## 3. Audio content

- **AutoEq** (github.com/jaakkopasanen/AutoEq, MIT). The app downloads `results/INDEX.md` (cached
  for 7 days), searches it by name (accents and spacing ignored; oratory1990 is ranked first,
  then crinacle, Rtings…) and fetches `<path>/<name> ParametricEQ.txt`.
- The profile is fitted to the HiBy PEQ: at most 10 peaking or shelf filters (low and high pass
  are dropped), 30–20000 Hz, ±9 dB, Q 0.2–20, preamp −9..+2 dB.
- The app draws its response curve (RBJ biquads), then sends it as a `peq` bundle.
- **EQ curves**: five built-in curves (Bass Boost, Vocal, Treble, Loudness, Warm & Smooth) set
  the Custom style and turn the EQ on.
- **MSEB presets**: `audio-send --mseb FILE`, in the CLI only for now.

## 4. Spotify

### 4.1 Client ID (owner decision 15-12)

- **Now:** each user creates their own Spotify developer app and pastes its Client ID. The apps
  show the steps:
  1. Go to developer.spotify.com/dashboard. The app owner needs Spotify Premium.
  2. **Create app**: name "ByOS", description "Imports my playlists to my HiBy".
  3. **Redirect URIs**: add `http://127.0.0.1:43821/callback` (desktop) and
     `byos-companion://spotify-callback` (Android).
  4. Under "Which API/SDKs are you planning to use?" tick **Web API**. Save.
  5. In **Settings**, copy the **Client ID** and paste it in ByOS.
  6. In **User Management**, add the email of your Spotify account. In development mode the app
     works for its owner and up to 5 people added there.

  The ID is checked for form, then by signing in: Spotify's `invalid_client` and redirect
  errors are explained in plain words.
- **Seen on 16-12-2026 (owner's phone, unresolved):** after pasting the Client ID and tapping
  **Sign In**, the browser on `accounts.spotify.com` answered
  **`redirect_uri: Not matching configuration`**. The Android app sends exactly
  `byos-companion://spotify-callback`. Check that the Redirect URI is added **and saved** in
  the same Spotify app whose Client ID is pasted (lowercase, no trailing slash), and that the
  dashboard accepted the custom scheme; if Spotify does not save `byos-companion://…`, the
  Android flow needs a loopback redirect like the desktop one.
- **Later, ready:** a ByOS Client ID built into the app. The build reads
  `~/.hibyos/spotify_client_id.txt` (or `BYOS_SPOTIFY_CLIENT_ID_FILE`) into a resource under
  `build/` (`core/build.gradle.kts`, task `spotifyClientId`). It is never committed.
  `SpotifyClientId.resolve()`: the user's ID wins, then the built-in one, otherwise the setup guide.

### 4.2 Spotify's limits (checked 15-12-2026; read Spotify's Dec 2026 posts again before relying on them)

- **Development mode:** up to 5 authorized users per Client ID (since Feb/Mar 2026). The owner
  needs Premium. 25 Client IDs per developer, sharing one quota.
- **Extended quota:** since 15 May 2025 only for "established, scalable" apps: a registered
  business and, per press reports, about 250k monthly active users. A shared ByOS ID therefore
  serves the owner and 5 friends at most; everyone else uses their own ID. This is why the
  user's ID is the main path.
- **Endpoints used:** `GET /me`, `/me/playlists`, `/me/tracks` (Liked Songs) and
  `/playlists/{id}/items` (`/tracks` was removed in Feb 2026; it is tried only when `/items` is
  missing).
- **Playlists not owned by the user:** only their metadata comes back. The apps grey them out
  and say "save a copy in Spotify to import it".
- **ISRC:** `external_ids.isrc` was removed in Feb 2026 and restored in Mar 2026. It is used when
  present.
- **Sign-in:** PKCE, no client secret. Spotify accepts any port on a registered loopback path.
  `localhost` is not allowed (`127.0.0.1` is). Scopes are read-only: `playlist-read-private
  playlist-read-collaborative user-library-read`.
- **Rate limits:** a 429 waits for `Retry-After` (at most 30 s, 3 times). Quota errors are not
  retried.

### 4.3 Matching (owner rules 15-12)

`Matcher.kt`. Every Spotify track gets a percentage:

- **100 %**: a remembered decision, or an equal ISRC.
- **Otherwise** a weighted score:
  - title 55 %, artists 30 %, album 5 %, duration 10 %;
  - text normalized: NFKC (CJK width), accents, case, punctuation, "feat./ft./with", version
    notes ("Remastered 2011", "Radio Edit", "(Deluxe)", "Explicit"…), leading track numbers,
    "The ", "&"/"and"/"y"/"et";
  - similarity is the best of token-set Jaccard, Levenshtein ratio and Jaro-Winkler;
  - duration within ±3 s scores full and ±10 s scores part;
  - a version keyword on one side only (live, remix, instrumental, karaoke, acoustic, demo…)
    costs 15 points and is never above 89 %.
- **≥ 90 %** (and duration within 10 s or unknown): matched automatically.
- **60–89 %:** suggested, shown with its % and the candidate's real title, artist and album.
  Use or Skip; "Accept all from X %" has a slider from 60 to 89.
- **< 60 %:** missing.
- **Decisions are remembered** (`cache/spotify/memory.json`, keyed by ISRC, else Spotify id, else
  title|artist). A re-import does not ask again. A remembered file that has left the HiBy is
  ignored.
- `tests`: `ScoringTest` (a labelled set of tricky pairs with expected ranges), `CompanionTest`,
  `CompanionCliTest`.

### 4.4 Import, export, hand-off

- **Import:**
  - `spotify-import ID --title NAME` writes `Playlists/NAME.m3u8` in Spotify's order (the same
    format as `playlist-add`).
  - Re-importing replaces the earlier file, and the old name is removed if it changed.
  - It writes the missing list as CSV.
- **Export:**
  - `spotify-export ID --which missing|present|all --format m3u8|csv [--to-hiby]`.
  - `.m3u8` lists the present songs as paths relative to `Playlists/`; with `all`/`missing`, the
    missing ones become `#EXTINF … [not on the HiBy]` comment lines.
  - `.csv` columns: position, title, artist, album, duration, ISRC, Spotify URL, status
    (`on_hiby`, `suggested`, `missing`, `skipped`), match %, matched file.
  - Saved on the computer and/or written to `Playlists/NAME (missing|on the HiBy|all).*`.
- **Sign-in hand-off to the HiBy (for an on-device Spotify client):** `spotify-send-token --yes`
  sends a `spotify` bundle. The HiBy asks "¿Usar tu cuenta de Spotify en este HiBy?", then
  keeps `/usr/data/hibymod/spotify/token.conf` (0600):
  ```
  client_id <32 hex>
  refresh_token <token>
  account <display name>
  scope <scopes>
  time <epoch s>
  ```
  The on-device client refreshes with `grant_type=refresh_token&client_id=…` (PKCE apps need no
  secret) and must rewrite the file when Spotify rotates the refresh token.
- **QR sign-in on the HiBy (ready for the on-device app):**
  - `cf_spotify_link_url()` gives `byos-companion://spotify-link?dev=<BTP device id>&code=<6
    digits>`, a new code every 10 minutes. The Spotify app on the HiBy draws it with `qr.inc.c`
    and shows the code.
  - The Android app (paired with that HiBy) scans it, signs in with PKCE on the phone, and sends
    the bundle with `link <code>`.
  - The HiBy refuses a bundle whose code is wrong or expired.

## 5. CLI commands (docs/BYOS_CLI.md "Companion")

```
settings-backup [--out FILE] [--sections a,b]       settings-show FILE
settings-restore FILE [--sections a,b] [--no-wait]   audio-send --peq FILE | --eq v0..v9 --title N | --mseb FILE
autoeq-search QUERY [--max N] [--refresh]            autoeq-get PATH [--send] [--title N] [--out FILE]
spotify-client-id [ID | --clear]                     spotify-login [--port N]      spotify-status [--check]
spotify-logout   spotify-playlists                   spotify-match ID              spotify-import ID --title N [--choices FILE]
spotify-export ID --which W --format F [--to-hiby]  spotify-send-token --yes      recs-build [--history FILE] [--push]
```

Tokens are kept in `<config>/spotify.json`, readable by the owner only (Config.restrict). The
match, choices, memory, missing lists and exports are in `<config>/cache/spotify/`.

## 5b. Backups (owner request 15-12)

> "guardar mis ajustes, repositorios desde los que se baja musica, ajustes, filtros, orden de las
> cosas etc en una copia de seguridad en Drive o en local, en el hiby, en el desktop o android app"

A **ByOS backup** is the whole set-up of a HiBy in one file. The settings bundle of section 2 stays
for moving single sections (or a PEQ filter) between devices; a backup is for keeping everything.

**The file.** `SD:/ByOS/backup/byos-backup[-auto|-before-restore]-YYYYMMDD-HHMM.tar`, a plain
ustar archive (any tar tool opens it):

| Entry | What |
|---|---|
| `byos-backup.info` (first) | `#BYOS-BACKUP 1`, `created` (UTC), `version`, `model`, `secrets 0/1` |
| `settings.byos-settings` | the player settings ('S' API values: sound, EQ curve, MSEB, battery mode), the bundle of section 2 |
| `data/<path>` | files of `/usr/data` from the list below only |
| `MANIFEST` (last) | the info lines, `files N`, `bytes N` and `f <size> <crc32> <name>` per entry |

What `data/` may hold (`BAK_ITEMS` in `src/backup_core.inc.c`, `ByosBackup.ITEMS` in the core):
`hibymod/shell/launcher.conf` (Home and its order, dock, widgets, Control Center with the wide
player, gestures, language, keyboards, wallpaper choice), `shell/keyboard.conf`,
`shell/wall_custom.raw` (own wallpaper), `power.conf`, `audio.conf`, `vlim.state`, `override/`,
`mseb_presets.txt`, `store_repos.conf` (app-store repositories), `history.tsv`, `listen.dat`,
`scrobble.q`, `backup.conf`, `buds/` (headphones), `appdata/` (free-music sources and settings,
radio stations and sources, podcast subscriptions and sources, book positions, installed apps'
data), `fondos/`, and `/usr/data/peq` (PEQ and AutoEq presets). Never: binaries, caches, `*.tmp`,
`*.log`, links, files over 2 MB; at most 16 MB and 800 entries in all. Only ByOS 1.2.7 left
`buds/` out: its backups do not hold it.

The lock screen (`shell/lock.conf`, `shell/lock_wall.raw`) travels as
`appdata/byos-lockscreen/lock.conf` and `lock_wall.raw`, names that every released app and ByOS
accept. Its unlock code never does: the HiBy writes the file without it, drops any `code` line of an
archive, and a restore keeps the code the player has at that moment (none on an empty one).

**Accounts.** Last.fm/ListenBrainz sessions (`scrobble.conf`), the user's API keys
(`lastfm_api.txt`, the Jamendo key), saved passwords of music sources (`appdata/freemusic/pw_*`) and
the Spotify sign-in (`spotify/`) only go in when the user turns on **Include Accounts and Keys** on
the HiBy. Backups asked for by the apps never include them.

**On the HiBy** (Settings › General › Backup, `src/backup.inc.c`): Back Up Now, a weekly automatic
backup (the last 4 are kept), Include Accounts and Keys, and the list of the card's backups with
Restore and Delete. Restore checks the whole archive first (every entry against the manifest's size
and CRC-32, allowed names only, limits), keeps a copy of what is there now
(`byos-backup-before-restore-…`, the last 2), writes each file tmp + fsync + rename, applies the
player settings and starts the shell again. Files that are not in the backup are left as they are.

**From the apps** (through the Companion inbox of section 1):

- `<id>.backup-create` → the HiBy makes one (never with accounts) and answers
  `created <name> <bytes>` (or `invalid <why>`).
- `<id>.backup-restore` with `file <name>` (a backup of `ByOS/backup`) → the HiBy checks it, asks
  its user, answers `applied`, `partial <why>`, `declined` or `invalid <why>`, restores and starts
  again.
- Listing, downloading, uploading and deleting are plain ByOS Sync file operations on
  `ByOS/backup`. The apps check a file with `ByosBackup.check` (the same rules) before sending it.

**Drive or local.** Windows: the card in Settings & Sound saves copies to a folder the user picks
(remembered; choosing the Google Drive for desktop folder keeps them in Drive). Android: Device ›
Backups saves with the system's "Save as" (Google Drive, Files…), shares, and restores a file
opened with the system's picker (Drive too). No Google sign-in or client id is involved.

CLI (`BackupCommands.kt`):

```
backup-list                                   backup-create [--pull] [--out DIR] [--wait-max MS]
backup-pull NAME [--out DIR|FILE]             backup-show FILE
backup-push FILE [--restore] [--no-wait]      backup-restore NAME [--no-wait]      backup-delete NAME
```

Tests: `tests/backup_test.sh` (the C code on the PC: make, read with `tar`, restore, refuse damaged
and hostile archives, secrets, pruning; `BAK_FIXTURE=…` writes the sample the Kotlin tests read),
`tests/backup_render.sh` (the page, 13 languages), `ByosBackupTest`, `BackupCliTest`,
`BackupModelTest`, `desktop/test/backup.test.mjs`.

## 6. Mixes made on the computer or the phone (`Recommender.kt`)

Mixes are built from the HiBy's library index (tags: genre, year, artist, album, track) and,
when there is one, its play history. They are deterministic for a given date and say why:

- **Daily Mix N · Genre:** the main genres (weighted by plays, or by songs without history). At
  least 3 artists, spread so the same artist never plays twice in a row.
- **Similar to <artist>:** the most played artist (or the biggest). Neighbours by shared genres,
  era, and co-listening (same session, 30 min gaps).
- **Rediscover:** played at least 3 times, not in the last 90 days.
- **Deep cuts:** never-played songs of the top artists.
- **Your <decade>:** the decade played (or owned) most.

`recs-build --push` writes them as `Playlists/ByOS · <title>.m3u8` and removes the ones it made
last time.

History: `--history FILE`, or the HiBy's `ByOS/Companion/outbox/history.tsv`. The parser finds the
card path and the epoch time in each tab-separated line, so it does not depend on column order.

## 7. Pending (not done in this branch)

- **The Android app's screens.** The logic is all in the shared core; only the Compose screens
  are missing:
  - Settings & Sound, Spotify, Mixes;
  - the `byos-companion://` scheme (Spotify callback and the HiBy QR link).

  This machine has no Android SDK, so the app module was not built here.
- **The HiBy does not copy its play history to the card yet.** The history fork stores
  `history.tsv` in `/usr/data`. Until the shell copies it to `ByOS/Companion/outbox/history.tsv`,
  mixes use the library only.
- **Enrichment from MusicBrainz relationships/tags and ListenBrainz similar artists (key-free).**
  Not wired yet. Check their terms and rate limits first (1 req/s for MusicBrainz).
- **Mixes are not refreshed on each Sync run.** Today it is a button.
- **Mix titles and reasons come from the core in English.** The desktop UI shows them as they
  come.
- **No ByOS Spotify Client ID exists yet.** The path is ready; it needs the owner's own
  developer app and the file on the build machine.
- **Untested on the HiBy:** inbox polling, the alert, applying each section, the backup, and
  the 0600 token file.
