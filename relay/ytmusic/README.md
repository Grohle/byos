# hibytube - optional relay for the Online Music app of ByOS

> **Independent project.** hibytube and the Online Music app are independent open-source
> software. They are not affiliated with, endorsed by or sponsored by Google or YouTube. YouTube
> and YouTube Music are trademarks of Google LLC. You are responsible for using them in line
> with the terms of the service you connect to.

An optional, small relay for the HiBy R3 II running **ByOS**: it connects to YouTube Music
through ytmusicapi and yt-dlp. It runs
on a computer, Raspberry Pi or NAS on the same Wi-Fi network as the player and serves a compact
HTTP API that the **Online Music** interface of `hibyshell` understands (plain TSV, M4A audio
ready for the stock HiBy player). The Online Music app (a package of the ByOS App Store,
`apps/ytmusic/`) works directly on the device by default and does not need this relay; the
relay is the optional **Relay** tab (useful for personal `--auth` cookies or as a fallback).

Built on open-source components:

- [ytmusicapi](https://github.com/sigma67/ytmusicapi) (MIT) for search, home, albums, artists and
  playlists;
- [yt-dlp](https://github.com/yt-dlp/yt-dlp) (Unlicense) for resolving the audio stream;
- `ffmpeg` to remux the audio to M4A without re-encoding.

The UI and the API design are ours; the streaming-section layout of Sonix
(sonix-os.dev, GPL-3.0) and lightweight clients such as SimpMusic/InnerTune were taken only as
inspiration (no code copied).

## Requirements

- Python 3.10+ on a computer, Raspberry Pi 3/4 or NAS (x86, ARM or Apple Silicon)
- `ffmpeg` in `PATH`
- `yt-dlp` and `ytmusicapi` in a virtualenv (or in `PATH`):
  ```bash
  python3 -m venv venv
  source venv/bin/activate
  pip install -r requirements.txt
  ```
- **A JavaScript runtime for yt-dlp** (Deno by default, or Node 20+): current yt-dlp needs it
  for YouTube's `n` challenge and signature (`yt-dlp-ejs`). Install Deno from
  <https://deno.com/> or Node from <https://nodejs.org/>. Without it YouTube often returns no
  playable formats. yt-dlp can also use a PoToken provider if you have one installed
  (`bgutil-ytdlp-pot-provider`); see yt-dlp's PO Token guide.

## Run

```bash
python3 hibytube.py --port 8765
```

On the HiBy: open **Online Music** -> **...** (top right) -> **Relay**, enter `http://<this-computer-ip>:8765` and tap **Probar conexion** (it should say *Conectado*). Go back and select the **Relay** tab; the shelves load. The relay binds all local interfaces by default. Use `--host 127.0.0.1` if only the same machine should reach it.

Options:

| Option | Meaning |
|---|---|
| `--host IP` | bind address (default `0.0.0.0`, LAN) |
| `--port N` | HTTP port (default `8765`) |
| `--cache DIR` | M4A cache folder (default `~/.cache/hibytube`) |
| `--cap-mb N` | cache cap in MB, least recently used evicted (default `1024`) |
| `--auth FILE` | optional `ytmusicapi` `browser.json` or `oauth.json` for your library, personal home shelves and playlists (see ytmusicapi's *Authentication* docs). Without it the home tab uses public charts-like searches |
| `--cookies FILE` | optional Netscape `cookies.txt` passed to yt-dlp (e.g. Premium account or age-restricted tracks) |
| `--ytdlp PATH` / `--ffmpeg PATH` | override the executables (also `YTDLP` / `FFMPEG` env vars) |

To create `browser.json` for `--auth`: copy the request headers (Cookie, Authorization,
X-Goog-*) from a logged-in `music.youtube.com` session and call
`ytmusicapi.YTMusic.setup(headers_raw=...)` (see ytmusicapi documentation). Keep that file private:
it is your account session. Without `--auth` the relay needs no account.

### Example systemd service (Linux / Raspberry Pi)

```ini
[Unit]
Description=hibytube (Online Music relay for ByOS)
After=network-online.target

[Service]
User=pi
WorkingDirectory=/opt/hibytube
ExecStart=/opt/hibytube/venv/bin/python /opt/hibytube/hibytube.py --port 8765 --cache /var/cache/hibytube
Restart=on-failure

[Install]
WantedBy=multi-user.target
```

## HTTP API

All list endpoints return `text/tab-separated-values; charset=utf-8`. Fields are UTF-8, one
record per line, LF-terminated, tabs and control characters replaced by spaces.

| Endpoint | Answer |
|---|---|
| `GET /ping` | `hibytube 1` |
| `GET /search?q=...&type=songs\|albums\|artists\|playlists&lang=es` | item lines |
| `GET /home?lang=es` | `#S<TAB>Section title` then item lines, sections separated by their `#S` line |
| `GET /album/<browseId>?lang=...` | `#T<TAB>album<TAB>id<TAB>title<TAB>artist<TAB>year<TAB>thumb` then song lines |
| `GET /playlist/<id>?lang=...` | `#T<TAB>playlist<TAB>id<TAB>title<TAB>author<TAB>count<TAB>thumb` then song lines |
| `GET /artist/<channelId>?lang=...` | `#T<TAB>artist<TAB>id<TAB>name<TAB>subscribers<TAB><TAB>thumb` then song lines and album lines |
| `GET /stream/<videoId>.m4a?title=&artist=&album=` | M4A bytes (`audio/mp4`, `Accept-Ranges: bytes`, `Range` supported) |

An item line has seven fields:

```
kind<TAB>id<TAB>title<TAB>subtitle<TAB>duration_s<TAB>thumb_url<TAB>extra
```

`kind` is `song`, `album`, `artist` or `playlist`. For a song `extra` is its album; for an album
the year; for an artist nothing; for a playlist the track count. `subtitle` is the artists, the
author or the subscribers. IDs are restricted to `[A-Za-z0-9_-]{1,64}`.

Errors are `#err<TAB>bad_request|not_found|no_auth|backend` with an HTTP 4xx/5xx status (the app
looks at the body). `GET /` returns a small JSON description for humans.

`lang` accepts the app's 13 codes (`es`, `en`, `fr`, `de`, `it`, `ja`, `ko`, `pl`, `ru`,
`zh-Hans`, `th`, `zh-Hant`, `uk`), mapped to ytmusicapi/YouTube language and country settings.

## How streams are served

`/stream/<videoId>.m4a` resolves once per video with:

```
yt-dlp -f 140/139/bestaudio[ext=m4a] -o - <music.youtube.com/watch?v=ID> | ffmpeg -i pipe:0 -vn -c:a copy ...
```

(remux to a standard faststart M4A with `title`, `artist` and `album` tags from the query; if
only a non-M4A audio format exists it falls back to `-f bestaudio` and AAC 128k). The complete
file is cached under `--cache/<videoId>.m4a` (LRU eviction by `--cap-mb`) and served with
`Content-Length` and `Range`; repeated plays do not resolve or download again. The HiBy caches a
copy on its SD card under `ByOS/cache/<app id>/audio/<videoId>/track.m4a` with `cover.jpg` beside
it, so Now Playing shows the tags and artwork; the cache is bounded (default 300 MB) and can be
cleared in the app's Settings.

## Notes and limits

- **LAN only.** Do not expose the relay to the Internet: it has no authentication and uses
  your optional YouTube cookies on the server side. Personal use only: you are responsible for
  using it in line with the terms of the service you connect to and with local law.
- YouTube changes its player frequently. Keep yt-dlp and ytmusicapi updated
  (`pip install -U -r requirements.txt`); if a stream returns 403 or "stream error", run
  `yt-dlp -v <url>` on the relay to update its JS runtime / PoToken setup.
- The first resolve of a song takes a few seconds (yt-dlp + ffmpeg); the app prefetches the next
  track while the current one plays.
- Without `--auth`, `get_home` needs an account, so `/home` falls back to public searches per
  language (playlists, new releases, top songs). With `--auth` it uses your YouTube Music home
  and library playlists.
- **No relay?** That is the default: with the Online Music app installed from the App Store, its **YouTube** tab works directly on the HiBy without this relay, a computer or an account. This relay is optional.
