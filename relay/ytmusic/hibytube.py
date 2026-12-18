#!/usr/bin/env python3
"""hibytube - a small, optional relay for the Online Music app of ByOS (a third-party client
for YouTube Music). Independent open-source software: not affiliated with, endorsed or
sponsored by Google or YouTube; YouTube and YouTube Music are trademarks of Google LLC. You are
responsible for using it in line with the terms of the service you connect to.

Runs on a PC, Raspberry Pi or NAS on the same Wi-Fi network as the HiBy R3 II. It exposes a
compact HTTP API designed for a C client (plain TSV, a few KB per page) and serves M4A audio
files (remuxed with ffmpeg, never re-encoded when YouTube offers AAC) that the HiBy caches on
its SD card and plays through the stock player and its DAC.

Based on open-source components (ideas also from lightweight clients such as SimpMusic,
InnerTune and Sonix's streaming section): ytmusicapi for the catalogue and yt-dlp + ffmpeg for
the stream. No YouTube account is required; pass --auth (ytmusicapi browser.json/oauth.json)
to get personal home shelves and playlists, and --cookies (Netscape cookies.txt) for yt-dlp.

Usage: python3 hibytube.py [--port 8765] [--cache DIR] [--auth FILE] [--cookies FILE]
"""
from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

VERSION = 1
ID_RE = re.compile(r"^[A-Za-z0-9_-]{1,64}$")
ALLOWED_TYPES = ("songs", "albums", "artists", "playlists")
LANG_ALIASES = {"zh-Hans": "zh-CN", "zh-Hant": "zh-TW"}
LANG_COUNTRY = {
    "es": "ES", "en": "US", "fr": "FR", "de": "DE", "it": "IT", "ja": "JP", "ko": "KR",
    "pl": "PL", "ru": "RU", "zh-CN": "CN", "zh-TW": "TW", "th": "TH", "uk": "UA",
}
HOME_FALLBACK = {
    "es": (("listas populares", "Listas populares", "playlists"), ("novedades musicales", "Novedades", "albums"), ("éxitos del momento", "Éxitos", "songs")),
    "en": (("popular playlists", "Popular playlists", "playlists"), ("new music", "New music", "albums"), ("top songs", "Top songs", "songs")),
    "fr": (("playlists populaires", "Playlists populaires", "playlists"), ("nouveautés", "Nouveautés", "albums"), ("titres populaires", "Titres populaires", "songs")),
    "de": (("beliebte Playlists", "Beliebte Playlists", "playlists"), ("neue Musik", "Neue Musik", "albums"), ("Top-Songs", "Top-Songs", "songs")),
    "it": (("playlist popolari", "Playlist popolari", "playlists"), ("nuova musica", "Nuova musica", "albums"), ("brani più ascoltati", "Brani più ascoltati", "songs")),
    "ja": (("人気のプレイリスト", "人気のプレイリスト", "playlists"), ("新曲", "新曲", "albums"), ("人気の曲", "人気の曲", "songs")),
    "ko": (("인기 재생목록", "인기 재생목록", "playlists"), ("신곡", "신곡", "albums"), ("인기곡", "인기곡", "songs")),
    "pl": (("popularne playlisty", "Popularne playlisty", "playlists"), ("nowa muzyka", "Nowa muzyka", "albums"), ("popularne piosenki", "Popularne piosenki", "songs")),
    "ru": (("популярные плейлисты", "Популярные плейлисты", "playlists"), ("новинки", "Новинки", "albums"), ("популярные песни", "Популярные песни", "songs")),
    "zh-CN": (("热门歌单", "热门歌单", "playlists"), ("新歌", "新歌", "albums"), ("热门歌曲", "热门歌曲", "songs")),
    "zh-TW": (("熱門播放清單", "熱門播放清單", "playlists"), ("新歌", "新歌", "albums"), ("熱門歌曲", "熱門歌曲", "songs")),
    "th": (("เพลย์ลิสต์ยอดนิยม", "เพลย์ลิสต์ยอดนิยม", "playlists"), ("เพลงใหม่", "เพลงใหม่", "albums"), ("เพลงยอดนิยม", "เพลงยอดนิยม", "songs")),
    "uk": (("популярні плейлисти", "Популярні плейлисти", "playlists"), ("новинки", "Новинки", "albums"), ("популярні пісні", "Популярні пісні", "songs")),
}


class RelayError(Exception):
    code = "backend"


class BadRequest(RelayError):
    code = "bad_request"


class NotFound(RelayError):
    code = "not_found"


class StreamError(Exception):
    pass


# ------------------------------------------------------------------ TSV helpers
def clean(value, limit: int) -> str:
    if value is None:
        return ""
    text = str(value)
    text = "".join(" " if ord(ch) < 0x20 or ch == "\t" else ch for ch in text)
    return " ".join(text.split())[:limit].strip()


def valid_id(value: str) -> bool:
    return bool(value and ID_RE.match(value))


def safe_playlist_id(value) -> str:
    if not isinstance(value, str):
        return ""
    if value.startswith("VL"):
        value = value[2:]
    return value if valid_id(value) else ""


def item_row(kind: str, ident, title, subtitle="", duration=0, thumb="", extra="") -> dict | None:
    if kind not in ("song", "album", "artist", "playlist") or not valid_id(str(ident or "")):
        return None
    try:
        dur = max(0, min(86400, int(float(duration or 0))))
    except (TypeError, ValueError):
        dur = 0
    return {
        "kind": kind,
        "id": str(ident),
        "title": clean(title, 110),
        "artist": clean(subtitle, 110),
        "extra": clean(extra, 64),
        "dur": dur,
        "thumb": clean(thumb, 380),
        "raw_extra": extra,
    }


def row_line(row: dict) -> str:
    return "\t".join([
        row["kind"], row["id"], clean(row["title"], 110), clean(row["artist"], 110),
        str(int(row.get("dur") or 0)), clean(row.get("thumb"), 380), clean(row.get("extra"), 64),
    ])


def rows_tsv(rows: list[dict]) -> str:
    lines = [row_line(r) for r in rows if r]
    return "\n".join(lines) + ("\n" if lines else "")


def home_tsv(sections: list[tuple[str, list[dict]]]) -> str:
    out = []
    for title, rows in sections:
        rows = [r for r in rows if r]
        if not rows:
            continue
        out.append("#S\t" + clean(title, 90))
        out.extend(row_line(r) for r in rows)
    return "\n".join(out) + ("\n" if out else "")


def detail_tsv(header: dict, rows: list[dict]) -> str:
    h = "\t".join([
        "#T", header["kind"], header["id"], clean(header["title"], 110),
        clean(header.get("artist"), 110), clean(header.get("extra"), 64), clean(header.get("thumb"), 380),
    ])
    lines = [h] + [row_line(r) for r in rows if r]
    return "\n".join(lines) + "\n"


def err_tsv(code: str) -> str:
    return "#err\t" + clean(code, 40) + "\n"


# ------------------------------------------------------------------ ytmusicapi shapes
def _parse_duration(value) -> int:
    if isinstance(value, (int, float)):
        return max(0, int(value))
    if isinstance(value, str):
        text = value.strip()
        if not text:
            return 0
        if ":" in text:
            try:
                parts = [int(x) for x in text.split(":")]
                total = 0
                for p in parts:
                    total = total * 60 + p
                return total
            except ValueError:
                return 0
        try:
            return max(0, int(float(text)))
        except ValueError:
            return 0
    return 0


def _join_names(value) -> str:
    if not value:
        return ""
    if isinstance(value, str):
        return value
    if isinstance(value, dict):
        return str(value.get("name") or value.get("text") or "")
    if isinstance(value, (list, tuple)):
        names = []
        for entry in value:
            name = _join_names(entry)
            if name and name not in names:
                names.append(name)
        return ", ".join(names)
    return str(value)


def _pick_thumbnail(thumbnails) -> str:
    if not isinstance(thumbnails, list) or not thumbnails:
        return ""
    best = ""
    best_score = None
    for entry in thumbnails:
        if not isinstance(entry, dict):
            continue
        url = entry.get("url")
        if not isinstance(url, str) or not url:
            continue
        if url.startswith("//"):
            url = "https:" + url
        width = entry.get("width") or 0
        score = abs(200 - width) if width else 10000
        if width > 600:
            score += 5000
        if best_score is None or score < best_score:
            best, best_score = url, score
    if not best:
        for entry in thumbnails:
            if isinstance(entry, dict) and isinstance(entry.get("url"), str):
                url = entry["url"]
                return "https:" + url if url.startswith("//") else url
    return best


def normalize_item(raw: dict, expected: str | None = None) -> dict | None:
    if not isinstance(raw, dict):
        return None
    kind = expected
    if kind is None:
        rt = str(raw.get("resultType") or "").lower()
        if raw.get("videoId"):
            kind = "song" if rt in ("", "song", "video") else "song"
        elif rt in ("album", "single", "ep"):
            kind = "album"
        elif rt == "artist" or raw.get("subscribers") or raw.get("monthlyListeners"):
            kind = "artist"
        elif rt == "playlist" or raw.get("playlistId") or str(raw.get("browseId") or "").startswith(("VL", "RD")):
            kind = "playlist"
        elif str(raw.get("browseId") or "").startswith("MPRE"):
            kind = "album"
        elif str(raw.get("browseId") or "").startswith(("UC", "MPLA")):
            kind = "artist"
    if kind == "video":
        kind = "song"
    if kind not in ("song", "album", "artist", "playlist"):
        return None

    if kind == "song":
        ident = raw.get("videoId") or raw.get("id")
        if not valid_id(str(ident or "")):
            return None
        title = raw.get("title") or raw.get("name")
        artist = _join_names(raw.get("artists") or raw.get("artist") or raw.get("author"))
        album = raw.get("album")
        album_name = album.get("name") if isinstance(album, dict) else (album if isinstance(album, str) else "")
        dur = _parse_duration(raw.get("duration_seconds") or raw.get("duration") or raw.get("length"))
        thumb = _pick_thumbnail(raw.get("thumbnails") or raw.get("thumbnail"))
        if not thumb:
            thumb = f"https://i.ytimg.com/vi/{ident}/mqdefault.jpg"
        return item_row("song", ident, title, artist, dur, thumb, album_name)
    if kind == "album":
        ident = raw.get("browseId") or raw.get("id")
        if not valid_id(str(ident or "")):
            return None
        title = raw.get("title") or raw.get("name")
        artist = _join_names(raw.get("artists") or raw.get("artist") or raw.get("author"))
        year = raw.get("year") or raw.get("releaseDate") or ""
        thumb = _pick_thumbnail(raw.get("thumbnails") or raw.get("thumbnail"))
        return item_row("album", ident, title, artist, 0, thumb, year)
    if kind == "artist":
        ident = raw.get("browseId") or raw.get("id") or raw.get("channelId")
        if not valid_id(str(ident or "")):
            return None
        title = raw.get("artist") or raw.get("name") or raw.get("title")
        sub = raw.get("subscribers") or raw.get("monthlyListeners") or raw.get("views") or ""
        thumb = _pick_thumbnail(raw.get("thumbnails") or raw.get("thumbnail"))
        return item_row("artist", ident, title, sub, 0, thumb, "")
    # playlist
    ident = safe_playlist_id(raw.get("playlistId") or raw.get("browseId") or raw.get("id"))
    if not ident:
        return None
    title = raw.get("title") or raw.get("name")
    author = _join_names(raw.get("author") or raw.get("owner") or raw.get("artists"))
    count = raw.get("trackCount") or raw.get("itemCount") or raw.get("count") or ""
    if isinstance(count, str):
        m = re.match(r"\s*(\d+)", count)
        count = m.group(1) if m else ""
    thumb = _pick_thumbnail(raw.get("thumbnails") or raw.get("thumbnail"))
    return item_row("playlist", ident, title, author, 0, thumb, count)


class YtMusicBackend:
    """Catalogue through ytmusicapi (optional account from --auth)."""

    def __init__(self, auth: str | None = None, lock: threading.RLock | None = None):
        self.auth = auth
        self.lock = lock or threading.RLock()
        self._clients: dict[str, object] = {}

    @property
    def authenticated(self) -> bool:
        return bool(self.auth)

    def _client(self, lang: str):
        code = LANG_ALIASES.get(lang, lang if lang in LANG_ALIASES.values() or lang in LANG_COUNTRY else "en")
        if code not in LANG_COUNTRY:
            code = "en"
        if code not in self._clients:
            from ytmusicapi import YTMusic  # lazy: the HTTP tests do not need the package
            kwargs = {"language": code, "location": LANG_COUNTRY.get(code, "")}
            if self.auth:
                kwargs["auth"] = self.auth
            self._clients[code] = YTMusic(**kwargs)
        return self._clients[code]

    def search(self, query: str, kind: str, lang: str) -> list[dict]:
        query = clean(query, 100)
        if len(query) < 2:
            raise BadRequest("query too short")
        if kind not in ALLOWED_TYPES:
            kind = "songs"
        limit = {"songs": 30, "albums": 20, "artists": 15, "playlists": 15}[kind]
        expected = {"songs": "song", "albums": "album", "artists": "artist", "playlists": "playlist"}[kind]
        with self.lock:
            results = self._client(lang).search(query, filter=kind, limit=limit) or []
        rows = []
        for raw in results:
            row = normalize_item(raw, expected)
            if row:
                rows.append(row)
        return rows[:limit]

    def home(self, lang: str) -> list[tuple[str, list[dict]]]:
        code = LANG_ALIASES.get(lang, lang)
        sections: list[tuple[str, list[dict]]] = []
        if self.authenticated:
            with self.lock:
                client = self._client(lang)
                try:
                    playlists = client.get_library_playlists(limit=20) or []
                    rows = [r for r in (normalize_item(p, "playlist") for p in playlists) if r]
                    if rows:
                        sections.append(("Your playlists", rows[:6]))
                except Exception:
                    pass
                try:
                    for row in client.get_home(limit=4) or []:
                        title = row.get("title") or "Music"
                        items = [r for r in (normalize_item(x) for x in row.get("contents", [])) if r]
                        if items:
                            sections.append((title, items[:6]))
                        if len(sections) >= 6:
                            break
                except Exception:
                    sections = []
        if not sections:
            queries = HOME_FALLBACK.get(code, HOME_FALLBACK["en"])
            with self.lock:
                client = self._client(lang)
                for query, title, filter_kind in queries:
                    try:
                        raw = client.search(query, filter=filter_kind, limit=6) or []
                    except Exception:
                        raw = []
                    rows = [r for r in (normalize_item(x) for x in raw) if r]
                    if rows:
                        sections.append((title, rows[:6]))
        if not sections:
            raise RelayError("no home sections")
        return sections

    def album(self, ident: str, lang: str) -> tuple[dict, list[dict]]:
        if not valid_id(ident):
            raise BadRequest("bad album id")
        with self.lock:
            raw = self._client(lang).get_album(ident)
        if not isinstance(raw, dict):
            raise NotFound("album")
        header = normalize_item({"browseId": ident, **{k: raw.get(k) for k in ("title", "artists", "year", "thumbnails")}}, "album")
        if not header:
            raise NotFound("album")
        rows = []
        for track in raw.get("tracks") or []:
            row = normalize_item(track, "song")
            if row:
                if not row["extra"]:
                    row["extra"] = clean(raw.get("title"), 64)
                rows.append(row)
        return header, rows[:80]

    def playlist(self, ident: str, lang: str) -> tuple[dict, list[dict]]:
        ident = safe_playlist_id(ident)
        if not ident:
            raise BadRequest("bad playlist id")
        with self.lock:
            raw = self._client(lang).get_playlist(ident, limit=100)
        if not isinstance(raw, dict):
            raise NotFound("playlist")
        tracks = raw.get("tracks") or []
        header = normalize_item({
            "playlistId": ident, "title": raw.get("title"), "author": raw.get("author"),
            "thumbnails": raw.get("thumbnails"), "trackCount": raw.get("trackCount") or len(tracks),
        }, "playlist")
        if not header:
            raise NotFound("playlist")
        rows = []
        for track in tracks:
            row = normalize_item(track, "song")
            if row:
                rows.append(row)
        return header, rows[:80]

    def artist(self, ident: str, lang: str) -> tuple[dict, list[dict]]:
        if not valid_id(ident):
            raise BadRequest("bad artist id")
        with self.lock:
            raw = self._client(lang).get_artist(ident)
        if not isinstance(raw, dict):
            raise NotFound("artist")
        name = raw.get("name") or raw.get("title") or ""
        header = normalize_item({
            "browseId": ident, "artist": name, "name": name,
            "subscribers": raw.get("subscribers") or raw.get("monthlyListeners") or "",
            "thumbnails": raw.get("thumbnails"),
        }, "artist")
        if not header:
            raise NotFound("artist")
        rows = []
        songs = raw.get("songs")
        song_items = songs.get("results", []) if isinstance(songs, dict) else (songs or [])
        for track in song_items[:10]:
            if isinstance(track, dict):
                item = dict(track)
                if not item.get("artists") and not item.get("artist"):
                    item["artists"] = [{"name": name}]
                row = normalize_item(item, "song")
                if row:
                    rows.append(row)
        albums = raw.get("albums")
        album_items = albums.get("results", []) if isinstance(albums, dict) else (albums or [])
        singles = raw.get("singles")
        single_items = singles.get("results", []) if isinstance(singles, dict) else (singles or [])
        for group in (album_items, single_items):
            for album in group:
                if len(rows) >= 30:
                    break
                if isinstance(album, dict):
                    item = dict(album)
                    item.setdefault("artists", [{"name": name}])
                    row = normalize_item(item, "album")
                    if row:
                        rows.append(row)
        return header, rows[:30]


# ------------------------------------------------------------------ streams
class StreamResolver:
    """Resolves a video id with yt-dlp and remuxes to M4A with ffmpeg (audio copied, no re-encode)."""

    def __init__(self, ytdlp: str = "yt-dlp", ffmpeg: str = "ffmpeg", cookies: str | None = None):
        self.ytdlp = ytdlp
        self.ffmpeg = ffmpeg
        self.cookies = cookies

    def _run(self, video_id: str, dest: str, meta: dict, selector: str, copy_audio: bool) -> None:
        url = f"https://music.youtube.com/watch?v={video_id}"
        ytdlp = [self.ytdlp, "--no-playlist", "--no-warnings", "--quiet", "--no-progress", "-f", selector, "-o", "-", url]
        if self.cookies:
            ytdlp[1:1] = ["--cookies", self.cookies]
        ffmpeg = [
            self.ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-i", "pipe:0", "-vn", "-map", "0:a:0",
            "-c:a", "copy" if copy_audio else "aac",
        ]
        if not copy_audio:
            ffmpeg += ["-b:a", "128k"]
        for key, value in (("title", meta.get("title")), ("artist", meta.get("artist")), ("album", meta.get("album"))):
            if value:
                ffmpeg += ["-metadata", f"{key}={value}"]
        ffmpeg += ["-movflags", "+faststart", "-f", "ipod", dest]
        try:
            p1 = subprocess.Popen(ytdlp, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        except OSError as exc:
            raise StreamError(f"cannot run yt-dlp: {exc}") from exc
        try:
            p2 = subprocess.Popen(ffmpeg, stdin=p1.stdout, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        except OSError as exc:
            p1.kill()
            (p1.communicate() if p1.stdout else None)
            raise StreamError(f"cannot run ffmpeg: {exc}") from exc
        if p1.stdout:
            p1.stdout.close()
        _, ff_err = p2.communicate()
        _, yt_err = p1.communicate()
        if p1.returncode != 0 or p2.returncode != 0:
            raise StreamError((yt_err or ff_err or b"stream failed").decode("utf-8", "replace").strip()[:400])

    def __call__(self, video_id: str, dest: str, meta: dict) -> None:
        try:
            self._run(video_id, dest, meta, "140/139/bestaudio[ext=m4a]", True)
        except StreamError:
            try:
                os.unlink(dest)
            except OSError:
                pass
            self._run(video_id, dest, meta, "bestaudio", False)


class StreamCache:
    """One M4A per song under --cache, resolved lazily and evicted least-recently-used."""

    def __init__(self, cache_dir: str | os.PathLike, resolver, cap_bytes: int = 1 << 30):
        self.dir = Path(cache_dir)
        self.dir.mkdir(parents=True, exist_ok=True)
        self.resolver = resolver
        self.cap_bytes = max(64 << 20, int(cap_bytes))
        self._locks: dict[str, threading.Lock] = {}
        self._locks_mu = threading.Lock()

    def _lock_for(self, video_id: str) -> threading.Lock:
        with self._locks_mu:
            lock = self._locks.get(video_id)
            if lock is None:
                lock = self._locks[video_id] = threading.Lock()
            return lock

    def path_for(self, video_id: str) -> Path:
        return self.dir / f"{video_id}.m4a"

    def get(self, video_id: str, meta: dict) -> Path:
        if not valid_id(video_id):
            raise BadRequest("bad video id")
        dest = self.path_for(video_id)
        if dest.is_file() and dest.stat().st_size > 1024:
            try:
                os.utime(dest, None)
            except OSError:
                pass
            return dest
        with self._lock_for(video_id):
            if dest.is_file() and dest.stat().st_size > 1024:
                return dest
            fd, tmp = tempfile.mkstemp(prefix=f".{video_id}-", suffix=".m4a", dir=str(self.dir))
            os.close(fd)
            try:
                self.resolver(video_id, tmp, meta)
                if not os.path.isfile(tmp) or os.path.getsize(tmp) <= 1024:
                    raise StreamError("empty stream")
                os.replace(tmp, dest)
            finally:
                try:
                    if os.path.exists(tmp):
                        os.unlink(tmp)
                except OSError:
                    pass
        self.trim()
        return dest

    def trim(self) -> None:
        try:
            files = [(p, p.stat()) for p in self.dir.iterdir() if p.is_file() and p.suffix == ".m4a" and not p.name.startswith(".")]
        except OSError:
            return
        total = sum(st.st_size for _, st in files)
        if total <= self.cap_bytes:
            return
        files.sort(key=lambda pair: pair[1].st_mtime)
        for path, st in files:
            if total <= self.cap_bytes:
                break
            try:
                path.unlink()
                total -= st.st_size
            except OSError:
                pass


# ------------------------------------------------------------------ HTTP app
class HibytubeApp:
    def __init__(self, backend, streams):
        self.backend = backend
        self.streams = streams

    def search(self, query: str, kind: str, lang: str) -> tuple[int, str, bytes]:
        try:
            rows = self.backend.search(query, kind, lang)
            return 200, "text/tab-separated-values; charset=utf-8", rows_tsv(rows).encode("utf-8")
        except RelayError as exc:
            status = 400 if isinstance(exc, BadRequest) else 502
            return status, "text/tab-separated-values; charset=utf-8", err_tsv(exc.code).encode("utf-8")
        except Exception:
            return 502, "text/tab-separated-values; charset=utf-8", err_tsv("backend").encode("utf-8")

    def home(self, lang: str) -> tuple[int, str, bytes]:
        try:
            return 200, "text/tab-separated-values; charset=utf-8", home_tsv(self.backend.home(lang)).encode("utf-8")
        except RelayError as exc:
            return 502, "text/tab-separated-values; charset=utf-8", err_tsv(exc.code).encode("utf-8")
        except Exception:
            return 502, "text/tab-separated-values; charset=utf-8", err_tsv("backend").encode("utf-8")

    def detail(self, kind: str, ident: str, lang: str) -> tuple[int, str, bytes]:
        try:
            fn = {"album": self.backend.album, "playlist": self.backend.playlist, "artist": self.backend.artist}[kind]
            header, rows = fn(ident, lang)
            return 200, "text/tab-separated-values; charset=utf-8", detail_tsv(header, rows).encode("utf-8")
        except KeyError:
            return 400, "text/tab-separated-values; charset=utf-8", err_tsv("bad_request").encode("utf-8")
        except RelayError as exc:
            status = 400 if isinstance(exc, BadRequest) else 404 if isinstance(exc, NotFound) else 502
            return status, "text/tab-separated-values; charset=utf-8", err_tsv(exc.code).encode("utf-8")
        except Exception:
            return 404, "text/tab-separated-values; charset=utf-8", err_tsv("not_found").encode("utf-8")

    def stream_path(self, video_id: str, meta: dict) -> Path:
        return self.streams.get(video_id, meta)


def make_handler(app: HibytubeApp):
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        server_version = "hibytube/" + str(VERSION)

        def log_message(self, fmt, *args):  # keep the console quiet on every cover poll
            if os.environ.get("HIBYTUBE_VERBOSE"):
                super().log_message(fmt, *args)

        def send_body(self, status: int, ctype: str, body: bytes, extra: dict | None = None):
            self.send_response(status)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            self.end_headers()
            if self.command != "HEAD":
                self.wfile.write(body)

        def do_HEAD(self):
            self.do_GET()

        def do_GET(self):
            try:
                self._get()
            except (BrokenPipeError, ConnectionResetError):
                pass

        def _get(self):
            parsed = urllib.parse.urlsplit(self.path)
            path = urllib.parse.unquote(parsed.path)
            qs = urllib.parse.parse_qs(parsed.query, keep_blank_values=True)
            lang = (qs.get("lang") or ["en"])[0]
            if path == "/ping":
                self.send_body(200, "text/plain; charset=utf-8", f"hibytube {VERSION}\n".encode())
                return
            if path == "/":
                body = json.dumps({"name": "hibytube", "version": VERSION, "api": ["/ping", "/home", "/search?q=&type=", "/album/<id>", "/playlist/<id>", "/artist/<id>", "/stream/<id>.m4a"]}).encode()
                self.send_body(200, "application/json; charset=utf-8", body)
                return
            if path == "/home":
                status, ctype, body = app.home(lang)
                self.send_body(status, ctype, body)
                return
            if path == "/search":
                query = (qs.get("q") or [""])[0]
                kind = (qs.get("type") or ["songs"])[0]
                if not query.strip() or kind not in ALLOWED_TYPES:
                    self.send_body(400, "text/tab-separated-values; charset=utf-8", err_tsv("bad_request").encode())
                    return
                status, ctype, body = app.search(query, kind, lang)
                self.send_body(status, ctype, body)
                return
            parts = path.strip("/").split("/")
            if len(parts) == 2 and parts[0] in ("album", "playlist", "artist"):
                status, ctype, body = app.detail(parts[0], parts[1], lang)
                self.send_body(status, ctype, body)
                return
            if len(parts) == 2 and parts[0] == "stream":
                name = parts[1]
                if not name.endswith(".m4a"):
                    self.send_body(404, "text/plain; charset=utf-8", b"not found\n")
                    return
                video_id = name[:-4]
                meta = {
                    "title": (qs.get("title") or [""])[0],
                    "artist": (qs.get("artist") or [""])[0],
                    "album": (qs.get("album") or [""])[0],
                }
                try:
                    stream = app.stream_path(video_id, meta)
                except BadRequest:
                    self.send_body(400, "text/plain; charset=utf-8", b"bad id\n")
                    return
                except Exception as exc:
                    print(f"hibytube: stream {video_id}: {exc}", file=sys.stderr, flush=True)
                    self.send_body(502, "text/plain; charset=utf-8", b"stream error\n")
                    return
                self.serve_file(stream)
                return
            self.send_body(404, "text/plain; charset=utf-8", b"not found\n")

        def serve_file(self, path: Path):
            try:
                size = path.stat().st_size
            except OSError:
                self.send_body(404, "text/plain; charset=utf-8", b"not found\n")
                return
            start, end = 0, size - 1
            status = 200
            rng = self.headers.get("Range")
            if rng:
                m = re.match(r"^\s*bytes=(\d*)-(\d*)\s*$", rng)
                if not m or (not m.group(1) and not m.group(2)):
                    self.send_body(416, "text/plain; charset=utf-8", b"range\n", {"Content-Range": f"bytes */{size}"})
                    return
                if m.group(1):
                    start = int(m.group(1))
                    if m.group(2):
                        end = min(size - 1, int(m.group(2)))
                else:
                    length = int(m.group(2))
                    start = max(0, size - length)
                    end = size - 1
                if start > end or start >= size:
                    self.send_body(416, "text/plain; charset=utf-8", b"range\n", {"Content-Range": f"bytes */{size}"})
                    return
                status = 206
            length = end - start + 1
            self.send_response(status)
            self.send_header("Content-Type", "audio/mp4")
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Length", str(length))
            if status == 206:
                self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
            self.end_headers()
            if self.command == "HEAD":
                return
            with open(path, "rb") as f:
                f.seek(start)
                remain = length
                while remain > 0:
                    chunk = f.read(min(65536, remain))
                    if not chunk:
                        break
                    self.wfile.write(chunk)
                    remain -= len(chunk)

    return Handler


class HibytubeServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, addr, app: HibytubeApp):
        self.app = app
        super().__init__(addr, make_handler(app))


def build_server(host: str, port: int, app: HibytubeApp) -> HibytubeServer:
    return HibytubeServer((host, port), app)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="Optional relay for the Online Music app of ByOS (HiBy R3 II); connects to YouTube Music through ytmusicapi and yt-dlp")
    ap.add_argument("--host", default="0.0.0.0", help="bind address (default: all local interfaces)")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--cache", default=os.path.expanduser("~/.cache/hibytube"), help="M4A cache folder")
    ap.add_argument("--cap-mb", type=int, default=1024, help="cache size cap in MB (LRU)")
    ap.add_argument("--auth", default=None, help="ytmusicapi browser.json or oauth.json (optional, for your library/home)")
    ap.add_argument("--cookies", default=None, help="Netscape cookies.txt for yt-dlp (optional)")
    ap.add_argument("--ytdlp", default=os.environ.get("YTDLP", "yt-dlp"))
    ap.add_argument("--ffmpeg", default=os.environ.get("FFMPEG", "ffmpeg"))
    args = ap.parse_args(argv)
    backend = YtMusicBackend(auth=args.auth)
    resolver = StreamResolver(ytdlp=args.ytdlp, ffmpeg=args.ffmpeg, cookies=args.cookies)
    streams = StreamCache(args.cache, resolver, cap_bytes=args.cap_mb << 20)
    app = HibytubeApp(backend, streams)
    srv = build_server(args.host, args.port, app)
    print(f"hibytube {VERSION} ready on http://{args.host}:{args.port} (cache {args.cache}, {args.cap_mb} MB)", flush=True)
    print("In the HiBy: Online Music > ··· > Relay > http://<this-computer-ip>:%d" % args.port, flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        print("\nstopping", flush=True)
    finally:
        srv.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
