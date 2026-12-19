#!/usr/bin/env python3
"""Demo/mock hibytube relay for the QEMU harness and for trying the app without YouTube:
serves fixed shelves/search/album/playlist/artist data, generated JPEG covers and M4A stand-ins
that are NOT real audio (the VM has no player for it). The HiBy reaches the host at 10.0.2.2.

Usage: python3 tests/ytrelay_mock.py [--port 8765] [--base http://10.0.2.2:8765] [--cache DIR]
"""
import argparse
import base64
import io
import os
import sys
import tempfile
import threading
from http.server import ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "relay" / "ytmusic"))
import hibytube  # noqa: E402

try:
    from PIL import Image, ImageDraw
except Exception:
    Image = None

# a valid 1x1 red JPEG, fallback when Pillow is not installed
TINY_JPEG = base64.b64decode(
    "/9j/4AAQSkZJRgABAQEASABIAAD/2wBDAP//////////////////////////////////////////////////////////////////////////////////////wgALCAABAAEBAREA/8QAFBABAAAAAAAAAAAAAAAAAAAAAP/aAAgBAQABPxA="
)

SONGS = [
    ("dQw4w9WgXcQ", "Get Lucky", "Daft Punk · Pharrell Williams", 248, "Random Access Memories"),
    ("kJQP7kiw5Fk", "Anti-Hero", "Taylor Swift", 200, "Midnights"),
    ("9bZkp7q19f0", "Creep", "Radiohead", 238, "Pablo Honey"),
    ("JGwWNGJdvx8", "Blinding Lights", "The Weeknd", 200, "After Hours"),
    ("OPf0YbXqDm0", "Uptown Funk", "Mark Ronson · Bruno Mars", 270, "Uptown Special"),
    ("fJ9rUzIMcZQ", "Bohemian Rhapsody", "Queen", 355, "A Night at the Opera"),
]
ALBUMS = [
    ("MPREb_1", "Random Access Memories", "Daft Punk", "2013"),
    ("MPREb_2", "Midnights", "Taylor Swift", "2022"),
    ("MPREb_3", "In Rainbows", "Radiohead", "2007"),
    ("MPREb_4", "After Hours", "The Weeknd", "2020"),
]
ARTISTS = [("UC_radiohead", "Radiohead", "8,4 M suscriptores"), ("UC_daft", "Daft Punk", "5,1 M suscriptores")]
PLAYLISTS = [("VLPL_1", "Éxitos del momento", "YouTube Music", "50"), ("VLPL_2", "Lo-fi para estudiar", "Chill Lab", "84")]


class DemoBackend:
    def __init__(self, base: str):
        self.base = base
        self.started = threading.Event()

    def thumb(self, ident: str) -> str:
        return f"{self.base}/cover/{ident}.jpg"

    def song(self, ident, title, artist, dur, album):
        return hibytube.item_row("song", ident, title, artist, dur, self.thumb(ident), album)

    def album_row(self, ident, title, artist, year):
        return hibytube.item_row("album", ident, title, artist, 0, self.thumb(ident), year)

    def home(self, lang):
        return [
            ("Escuchado hoy", [self.album_row(*a) for a in ALBUMS] + [hibytube.item_row("playlist", p[0], p[1], p[2], 0, self.thumb(p[0]), p[3]) for p in PLAYLISTS]),
            ("Mezclas para ti", [self.song(*s) for s in SONGS]),
            ("Artistas", [hibytube.item_row("artist", i, n, sub, 0, self.thumb(i), "") for i, n, sub in ARTISTS]),
        ]

    def search(self, query, kind, lang):
        if query == "vacio":
            return []
        if kind == "songs":
            return [self.song(*s) for s in SONGS]
        if kind == "albums":
            return [self.album_row(*a) for a in ALBUMS]
        if kind == "artists":
            return [hibytube.item_row("artist", i, n, sub, 0, self.thumb(i), "") for i, n, sub in ARTISTS]
        return [hibytube.item_row("playlist", p[0], p[1], p[2], 0, self.thumb(p[0]), p[3]) for p in PLAYLISTS]

    def album(self, ident, lang):
        if ident == "MPREb_missing":
            raise hibytube.NotFound("album")
        header = self.album_row(ident, "Random Access Memories", "Daft Punk", "2013")
        tracks = [self.song(s[0], s[1], s[2], s[3], "Random Access Memories") for s in SONGS[:8]]
        return header, tracks

    def playlist(self, ident, lang):
        header = hibytube.item_row("playlist", hibytube.safe_playlist_id(ident), "Éxitos del momento", "YouTube Music", 0, self.thumb("VLPL_1"), str(len(SONGS)))
        return header, [self.song(*s) for s in SONGS]

    def artist(self, ident, lang):
        header = hibytube.item_row("artist", ident, "Radiohead", "8,4 M suscriptores", 0, self.thumb("UC_radiohead"), "")
        rows = [self.song(*s) for s in SONGS if "Radiohead" in s[2]] + [self.album_row("MPREb_3", "In Rainbows", "Radiohead", "2007"), self.album_row("MPREb_5", "OK Computer", "Radiohead", "1997")]
        return header, rows


class DemoStreams:
    def __init__(self, tmp):
        self.cache = hibytube.StreamCache(tmp, self._resolve, cap_bytes=128 << 20)

    @staticmethod
    def _resolve(video_id, dest, meta):
        with open(dest, "wb") as f:
            f.write(b"\x00\x00\x00\x18ftypM4A " + b"\x00" * 8180 + b"demo-stream")

    def get(self, video_id, meta):
        return self.cache.get(video_id, meta)


def cover_jpeg(ident: str) -> bytes:
    if Image is None:
        return TINY_JPEG
    pal = [(220, 70, 90), (250, 150, 60), (245, 200, 80), (80, 190, 120), (60, 170, 210), (70, 110, 220), (150, 95, 215), (230, 90, 160)]
    c = pal[sum(map(ord, ident)) % len(pal)]
    im = Image.new("RGB", (160, 160))
    d = ImageDraw.Draw(im)
    for y in range(160):
        k = 0.35 + 0.65 * (1 - y / 160)
        d.line((0, y, 159, y), fill=(int(c[0] * k), int(c[1] * k), int(c[2] * k)))
    d.ellipse((48, 46, 112, 110), fill=(246, 242, 236))
    d.ellipse((64, 62, 96, 94), fill=c)
    out = io.BytesIO()
    im.save(out, format="JPEG", quality=85)
    return out.getvalue()


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--base", default="http://10.0.2.2:8765", help="URL the HiBy uses for cover links")
    ap.add_argument("--cache", default=os.path.join(tempfile.gettempdir(), "hibytube-mock"))
    args = ap.parse_args(argv)
    backend = DemoBackend(args.base)
    app = hibytube.HibytubeApp(backend, DemoStreams(args.cache))
    BaseHandler = hibytube.make_handler(app)

    class MockHandler(BaseHandler):
        def _get(self):
            import urllib.parse
            path = urllib.parse.unquote(urllib.parse.urlsplit(self.path).path)
            if path.startswith("/cover/") and path.endswith(".jpg"):
                ident = path[len("/cover/"):-4]
                body = cover_jpeg(ident)
                self.send_response(200)
                self.send_header("Content-Type", "image/jpeg")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                if self.command != "HEAD":
                    self.wfile.write(body)
                return
            return super()._get()

    srv = ThreadingHTTPServer((args.host, args.port), MockHandler)
    srv.daemon_threads = True
    print(f"mock hibytube on :{args.port}, covers at {args.base}/cover/", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        srv.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
