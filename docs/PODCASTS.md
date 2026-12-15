# Podcasts app

A native app on the home screen (id `podcasts`): follow shows, get their new episodes on their own,
listen while they download, download for offline, and pick up where you left off. The ideas come from
what Sonix offers on other HiBy players (https://sonix-os.dev, GPL-3.0); no code was taken from it.

| | |
|---|---|
| Code | `src/podcast_core.inc.c` (feeds, directory, OPML, stores: pure), `src/podcast_net.inc.c` (threads, hibynet, downloads, streaming, background refresh), `src/podcast_ui.inc.c` (drawing), `src/podcast.inc.c` (shell glue, taps, app loop), `src/lang/podcast_tr.inc.c` (13 languages) |
| Entry point | `podcasts_app_at(ix, iy)`; `podcast_bg_tick()` from the shell's idle loop |
| Tests | `bash tests/podcast_test.sh` (parser/stores + end to end against `tests/podcast_server.py` with the real x86 hibynet), `bash tests/podcast_render.sh` (frames, touch zones, the 13 languages) |
| Data | `/usr/data/hibymod/appdata/podcasts/`: `subs.tsv` (shows), `state.tsv` (position / played per episode), `queue.tsv` (pending downloads), `files.tsv` (downloaded file → episode), `last_refresh` |
| Card | `SD/Podcasts/<Show>/<yyyy-mm-dd> <Title>.<ext>` + `cover.jpg` (downloads); `SD/Podcasts/.stream/<key>.<ext>` (+ `.ok` when complete; 400 MB, least recently used out); `SD/Podcasts/.byos/` (parsed feeds `<id>.eps`, covers `img/`) |

## What it does

- **Library**: *Downloads*, *New Episodes* (the newest unplayed episode of each show, last 45 days)
  and the shows you follow, with a badge of new episodes. Pull down to refresh every show.
- **Discover**: *Add by Address…* (a feed URL; `feed://`, `itpc://`, `pcast://` and a missing
  `https://` are accepted), *Import OPML…* (any `.opml` in the card's root or in `Podcasts/`),
  *Export OPML* (`Podcasts/ByOS Podcasts.opml`), and *Popular* shows in the interface language.
- **Search**: fyyd.de, then gpodder.net when fyyd fails or finds nothing. The `+` on a result
  follows the show at once; a tap opens its page.
- **Show page**: cover, title, author, *Follow* / *Following*, `…` (Refresh, Mark All as Played,
  Unfollow), the description and the episodes (the newest 200): date · duration, title, and a state
  line (played, minutes left with a bar, downloading %, downloaded). The round button plays.
- **Episode page**: Play / Resume · N min left / Loading… N %, Download / Downloading… / Remove
  Download, Mark as Played / Unplayed, the show notes.
- **Now-playing card** at the bottom while an episode plays or loads; tap it for Now Playing, the
  button pauses, plays, or stops the loading.
- Up to 100 shows. A first refresh of a show marks nothing as new; opening a show clears its badge.

## Directory (key-free)

- **fyyd.de** (`api.fyyd.de/0.2`): `search/podcast?term=` and `feature/podcast/hot?language=`
  (public read API, no key). When a language has fewer than 8 popular shows the whole list joins.
- **gpodder.net**: `search.json?q=`, used as the fallback search.
- Not used: iTunes Search (its terms tie it to promoting Apple's store), Podcast Index (needs a key).

## Feeds

`podcast_core.inc.c` reads RSS 2.0 and Atom with a **streaming** XML reader (8 KB at a time; the feed
is never held whole: a 7 MB feed of 5000 episodes parses with ~44 KB of extra memory on the PC).
iTunes tags (`itunes:author`, `itunes:image`, `itunes:duration`, `itunes:summary`), `media:content`
as a fallback enclosure, Atom `link rel="enclosure"`, CDATA, entities, comments, `<!DOCTYPE [...]>`,
HTML show notes (stripped), RFC 822 dates with offsets or zone names (`EST`, `PDT`, `CEST`...) and
ISO 8601. Video and text-only items are skipped. Only the newest 200 episodes are kept (the oldest is
replaced when full), sorted newest first; an episode's key is a hash of the feed URL and its `guid`
(or enclosure URL).

## Playing

The stock engine plays files only (see `docs/RADIO.md`), so:

- A **downloaded** episode is sent at once as a one-song list (`pc_list_send_pos`, unscanned file),
  from its saved position minus 3 s.
- Otherwise an **MP3/AAC** episode is **streamed**: `hibynet get` writes it to
  `SD/Podcasts/.stream/<key>.mp3` under its final name (`HIBYNET_PART`, new in hibynet: the
  partial file is not `x.mp3.part`, which the player would not open) and the player gets the file
  once 30 s past the start point are on the card (`pd_stream_lead`, at least 1 MB; measured on the
  card, not from hibynet's progress). Downloads run far faster than playback; if the player still
  reaches the end of what is written (it stops), the app waits for more and sends it again from
  where it stopped.
- **M4A / Ogg / FLAC** episodes are downloaded whole first (MP4 keeps its index at the end).
- The position is saved every 10 s while it plays (the shell's idle loop does it with the app
  closed too) and the episode is *played* in its last 30 s / 5 %.
- Downloads resume with `Range` after a cut (`HIBYNET_RESUME`). The show's `cover.jpg` is saved
  next to its episodes, so Now Playing shows the artwork.

## Background refresh

Every 6 h, when Wi-Fi has an address, the shell's idle loop queues a refresh of every show at the
lowest priority (each feed is a separate `hibynet get`); opening the app refreshes too when the last
refresh is older than 30 min.

## Device test plan

1. Discover shows *Popular* in your language; search finds a show; `+` follows it.
2. A show page loads its episodes; *Follow*; the Library lists it.
3. Play an MP3 episode that is not downloaded: *Loading… N %*, then it sounds within seconds and keeps
   playing to the end (watch `podcasts: al reproductor con N bytes` in `/tmp/hibymod/shell.log`).
4. Pause, leave the app, come back: *Resume · N min left*; play resumes ~3 s before.
5. Download an episode; pull the Wi-Fi mid-way, turn it back on: it resumes (`Range`).
6. An M4A episode: it plays after the download finishes.
7. Export OPML, unfollow everything, import it back.
8. Leave the HiBy on Wi-Fi for 6 h with a show that publishes: the badge appears.

## Not done

- Automatic download of new episodes, per-show settings, playback speed (the stock engine has its own
  speed setting in its menu), chapters, episode artwork, queue of several episodes ("Up Next" as a
  play queue), gpodder.net sync of subscriptions.
