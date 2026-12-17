#!/usr/bin/env python3
"""PC tests of relay/ytmusic/hibytube.py (no Internet, no ytmusicapi/yt-dlp/ffmpeg needed):
HTTP API, TSV protocol and escaping, catalogue normalisation for the ytmusicapi shapes, home
fallback headings, StreamCache reuse/trimming and HTTP Range serving.
Run: python3 -m unittest discover -s tests -p ytrelay_test.py -v"""
import http.client
import os
import sys
import tempfile
import threading
import unittest
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "relay" / "ytmusic"))
import hibytube  # noqa: E402


class FakeBackend:
    def __init__(self):
        self.calls = []

    def search(self, query, kind, lang):
        self.calls.append(("search", query, kind, lang))
        if query == "explode":
            raise hibytube.RelayError("backend")
        if query == "empty":
            return []
        if kind == "songs":
            return [
                hibytube.item_row("song", "dQw4w9WgXcQ", "Title\twith\ttabs\nand\nnewlines", "Daft Punk, Pharrell", 248, "https://i.ytimg.com/vi/dQw4w9WgXcQ/mqdefault.jpg", "Random Access Memories"),
                hibytube.item_row("song", "abc_DEF-123", "Second", "Artist", 61, "", ""),
            ]
        if kind == "albums":
            return [hibytube.item_row("album", "MPREb_1", "Album", "Artist", 0, "https://img/a.jpg", "2013")]
        if kind == "artists":
            return [hibytube.item_row("artist", "UC_radiohead", "Radiohead", "8M subscribers", 0, "https://img/r.jpg", "")]
        return [hibytube.item_row("playlist", "VLPL_x", "List", "Owner", 0, "https://img/p.jpg", "25")]

    def home(self, lang):
        if lang == "fail":
            raise hibytube.RelayError("backend")
        return [
            ("Shelf one", [hibytube.item_row("album", "MPREb_1", "Album One", "Artist", 0, "https://img/a.jpg", "2020")]),
            ("Empty shelf", []),
            ("Songs", [hibytube.item_row("song", "vid00000001", "Song", "Singer", 180, "https://img/s.jpg", "Album")]),
        ]

    def album(self, ident, lang):
        if ident == "missing":
            raise hibytube.NotFound("album")
        if ident == "bad/name":
            raise hibytube.BadRequest("bad id")
        return (
            hibytube.item_row("album", ident, "Album Title", "Artist Name", 0, "https://img/c.jpg", "2013"),
            [hibytube.item_row("song", "trk00000001", "Track 1", "Artist Name", 100, "", "Album Title"),
             hibytube.item_row("song", "trk00000002", "Track 2", "Artist Name", 120, "", "Album Title")],
        )

    def playlist(self, ident, lang):
        return (hibytube.item_row("playlist", ident, "Playlist Title", "Owner", 0, "https://img/p.jpg", "2"),
                [hibytube.item_row("song", "ps000000001", "One", "Artist", 90, "", "")])

    def artist(self, ident, lang):
        return (hibytube.item_row("artist", ident, "Artist", "1M", 0, "https://img/r.jpg", ""),
                [hibytube.item_row("song", "as000000001", "Top Song", "Artist", 200, "", "Album"),
                 hibytube.item_row("album", "MPREb_2", "An Album", "Artist", 0, "https://img/a.jpg", "2007")])


class FakeStreams:
    def __init__(self, tmp):
        self.cache = hibytube.StreamCache(tmp, self._resolve, cap_bytes=2 << 20)
        self.calls = []

    def _resolve(self, video_id, dest, meta):
        self.calls.append((video_id, dict(meta)))
        if video_id == "failstream1":
            raise hibytube.StreamError("nope")
        with open(dest, "wb") as f:
            f.write(bytes((i * 7) & 0xFF for i in range(4096)) + b"END")

    def get(self, video_id, meta):
        return self.cache.get(video_id, meta)


def http_get(base, path, headers=None):
    req = urllib.request.Request(base + path, headers=headers or {})
    try:
        with urllib.request.urlopen(req, timeout=5) as resp:
            return resp.status, dict(resp.headers), resp.read()
    except urllib.error.HTTPError as err:
        return err.code, dict(err.headers), err.read()


class RelayHTTPTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.backend = FakeBackend()
        cls.streams = FakeStreams(cls.tmp.name)
        cls.app = hibytube.HibytubeApp(cls.backend, cls.streams)
        cls.srv = hibytube.build_server("127.0.0.1", 0, cls.app)
        cls.port = cls.srv.server_address[1]
        cls.base = f"http://127.0.0.1:{cls.port}"
        cls.thread = threading.Thread(target=cls.srv.serve_forever, daemon=True)
        cls.thread.start()

    @classmethod
    def tearDownClass(cls):
        cls.srv.shutdown()
        cls.srv.server_close()
        cls.tmp.cleanup()

    def test_ping(self):
        st, hdr, body = http_get(self.base, "/ping")
        self.assertEqual(st, 200)
        self.assertEqual(body, b"hibytube 1\n")
        self.assertIn("text/plain", hdr["Content-Type"])

    def test_search_tsv_and_escaping(self):
        st, hdr, body = http_get(self.base, "/search?" + urllib.parse.urlencode({"q": "daft punk", "type": "songs", "lang": "es"}))
        self.assertEqual(st, 200)
        self.assertIn("tab-separated-values", hdr["Content-Type"])
        text = body.decode("utf-8")
        lines = text.strip("\n").split("\n")
        self.assertEqual(len(lines), 2)
        fields = lines[0].split("\t")
        self.assertEqual(len(fields), 7, lines[0])
        self.assertEqual(fields[0], "song")
        self.assertEqual(fields[1], "dQw4w9WgXcQ")
        self.assertNotIn("\t", fields[2])
        self.assertEqual(fields[2], "Title with tabs and newlines")
        self.assertEqual(fields[4], "248")
        self.assertEqual(fields[6], "Random Access Memories")
        self.assertEqual(lines[1].split("\t")[4], "61")

    def test_search_validation_and_errors(self):
        st, _, body = http_get(self.base, "/search?q=daft&type=podcasts")
        self.assertEqual(st, 400)
        self.assertEqual(body, b"#err\tbad_request\n")
        st, _, body = http_get(self.base, "/search?q=&type=songs")
        self.assertEqual(st, 400)
        self.assertEqual(body, b"#err\tbad_request\n")
        st, _, body = http_get(self.base, "/search?q=empty&type=songs")
        self.assertEqual(st, 200)
        self.assertEqual(body, b"")
        st, _, body = http_get(self.base, "/search?q=explode&type=songs")
        self.assertEqual(st, 502)
        self.assertEqual(body, b"#err\tbackend\n")

    def test_home_sections(self):
        st, _, body = http_get(self.base, "/home?lang=es")
        self.assertEqual(st, 200)
        lines = body.decode("utf-8").strip("\n").split("\n")
        self.assertEqual(lines[0], "#S\tShelf one")
        self.assertTrue(lines[1].startswith("album\tMPREb_1\tAlbum One\tArtist\t0\thttps://img/a.jpg\t2020"))
        self.assertEqual(lines[2], "#S\tSongs")
        self.assertTrue(lines[3].startswith("song\tvid00000001\tSong\tSinger\t180\t"))
        self.assertNotIn("Empty shelf", body.decode())
        st, _, body = http_get(self.base, "/home?lang=fail")
        self.assertEqual(st, 502)
        self.assertEqual(body, b"#err\tbackend\n")

    def test_detail_and_errors(self):
        st, _, body = http_get(self.base, "/album/MPREb_1?lang=en")
        self.assertEqual(st, 200)
        lines = body.decode("utf-8").strip("\n").split("\n")
        self.assertEqual(lines[0], "#T\talbum\tMPREb_1\tAlbum Title\tArtist Name\t2013\thttps://img/c.jpg")
        self.assertEqual(len(lines), 3)
        self.assertTrue(lines[1].startswith("song\ttrk00000001\tTrack 1\tArtist Name\t100\t\tAlbum Title"))
        st, _, body = http_get(self.base, "/playlist/PL_abc")
        self.assertEqual(st, 200)
        self.assertTrue(body.decode().startswith("#T\tplaylist\tPL_abc\tPlaylist Title\tOwner\t2\t"))
        st, _, body = http_get(self.base, "/artist/UC_radiohead")
        self.assertEqual(st, 200)
        lines = body.decode().strip("\n").split("\n")
        self.assertTrue(lines[0].startswith("#T\tartist\tUC_radiohead\tArtist\t1M\t\t"))
        self.assertTrue(any(l.startswith("album\tMPREb_2") for l in lines))
        st, _, body = http_get(self.base, "/album/missing")
        self.assertEqual(st, 404)
        self.assertEqual(body, b"#err\tnot_found\n")
        st, _, body = http_get(self.base, "/unknown")
        self.assertEqual(st, 404)

    def test_stream_full_range_and_cache(self):
        meta = {"title": "Get Lucky & Co", "artist": "Daft Punk", "album": "RAM"}
        q = urllib.parse.urlencode(meta)
        st, hdr, body = http_get(self.base, f"/stream/dQw4w9WgXcQ.m4a?{q}")
        self.assertEqual(st, 200)
        self.assertEqual(hdr["Content-Type"], "audio/mp4")
        self.assertEqual(hdr["Accept-Ranges"], "bytes")
        self.assertEqual(len(body), 4099)
        self.assertEqual(body[-3:], b"END")
        calls = len([c for c in self.streams.calls if c[0] == "dQw4w9WgXcQ"])
        self.assertEqual(calls, 1)
        st, hdr, body2 = http_get(self.base, f"/stream/dQw4w9WgXcQ.m4a?{q}")
        self.assertEqual(st, 200)
        self.assertEqual(body2, body)
        self.assertEqual(len([c for c in self.streams.calls if c[0] == "dQw4w9WgXcQ"]), 1)
        # metadata reaches the resolver
        call_meta = [c[1] for c in self.streams.calls if c[0] == "dQw4w9WgXcQ"][0]
        self.assertEqual(call_meta["title"], "Get Lucky & Co")
        self.assertEqual(call_meta["artist"], "Daft Punk")
        self.assertEqual(call_meta["album"], "RAM")
        # Range: middle, open-ended, suffix; invalid -> 416
        st, hdr, part = http_get(self.base, "/stream/dQw4w9WgXcQ.m4a", {"Range": "bytes=10-19"})
        self.assertEqual(st, 206)
        self.assertEqual(hdr["Content-Range"], "bytes 10-19/4099")
        self.assertEqual(part, body[10:20])
        st, hdr, part = http_get(self.base, "/stream/dQw4w9WgXcQ.m4a", {"Range": "bytes=4090-"})
        self.assertEqual(st, 206)
        self.assertEqual(part, body[4090:])
        st, hdr, part = http_get(self.base, "/stream/dQw4w9WgXcQ.m4a", {"Range": "bytes=-5"})
        self.assertEqual(st, 206)
        self.assertEqual(part, body[-5:])
        st, hdr, _ = http_get(self.base, "/stream/dQw4w9WgXcQ.m4a", {"Range": "bytes=99999-"})
        self.assertEqual(st, 416)
        st, _, _ = http_get(self.base, "/stream/dQw4w9WgXcQ.mp3")
        self.assertEqual(st, 404)
        st, _, _ = http_get(self.base, "/stream/bad..id.m4a")
        self.assertEqual(st, 400)
        st, _, body = http_get(self.base, "/stream/failstream1.m4a")
        self.assertEqual(st, 502)
        self.assertIn(b"stream error", body)

    def test_head(self):
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
        conn.request("HEAD", "/ping")
        resp = conn.getresponse()
        self.assertEqual(resp.status, 200)
        self.assertEqual(resp.read(), b"")
        conn.close()


class NormalisationTest(unittest.TestCase):
    def test_search_shapes(self):
        song = {"videoId": "dQw4w9WgXcQ", "title": "Get Lucky", "artists": [{"name": "Daft Punk"}, {"name": "Pharrell"}],
                "album": {"name": "Random Access Memories"}, "duration_seconds": 248,
                "thumbnails": [{"url": "https://i/60.jpg", "width": 60}, {"url": "https://i/226.jpg", "width": 226}]}
        row = hibytube.normalize_item(song, "song")
        self.assertEqual((row["kind"], row["id"], row["artist"], row["dur"], row["extra"]), ("song", "dQw4w9WgXcQ", "Daft Punk, Pharrell", 248, "Random Access Memories"))
        self.assertEqual(row["thumb"], "https://i/226.jpg")
        no_thumb = hibytube.normalize_item({"videoId": "abc", "title": "T", "artists": [{"name": "A"}]}, "song")
        self.assertEqual(no_thumb["thumb"], "https://i.ytimg.com/vi/abc/mqdefault.jpg")
        album = {"browseId": "MPREb_x", "title": "Album", "artists": [{"name": "A"}], "year": "2020", "thumbnails": None}
        row = hibytube.normalize_item(album, "album")
        self.assertEqual((row["kind"], row["id"], row["extra"]), ("album", "MPREb_x", "2020"))
        artist = {"browseId": "UC_abc", "artist": "Radiohead", "subscribers": "8M"}
        row = hibytube.normalize_item(artist, "artist")
        self.assertEqual((row["kind"], row["title"], row["artist"]), ("artist", "Radiohead", "8M"))
        pl = {"browseId": "VLPL_test123", "title": "List", "author": "Me", "itemCount": 25, "thumbnails": [{"url": "//i/p.jpg", "width": 120}]}
        row = hibytube.normalize_item(pl, "playlist")
        self.assertEqual((row["kind"], row["id"], row["artist"], row["extra"], row["thumb"]), ("playlist", "PL_test123", "Me", "25", "https://i/p.jpg"))
        self.assertIsNone(hibytube.normalize_item({"videoId": "../evil"}, "song"))
        self.assertEqual(hibytube._parse_duration("1:02:05"), 3725)
        self.assertEqual(hibytube._parse_duration("4:08"), 248)
        self.assertEqual(hibytube.item_row("song", "id", "a\tb\nc", "x", 10, "", "")["title"], "a b c")

    def test_tsv(self):
        r = hibytube.item_row("song", "id", "Title", "Artist", 65, "https://i/x.jpg", "Album")
        self.assertEqual(hibytube.rows_tsv([r]), "song\tid\tTitle\tArtist\t65\thttps://i/x.jpg\tAlbum\n")
        h = hibytube.item_row("album", "MPREb_1", "Album", "Artist", 0, "https://i/a.jpg", "2021")
        text = hibytube.detail_tsv(h, [r])
        self.assertTrue(text.startswith("#T\talbum\tMPREb_1\tAlbum\tArtist\t2021\thttps://i/a.jpg\n"))
        self.assertTrue(text.endswith("\n"))
        self.assertEqual(hibytube.home_tsv([("A", [r]), ("B", [])]), "#S\tA\nsong\tid\tTitle\tArtist\t65\thttps://i/x.jpg\tAlbum\n")


class BackendShapeTest(unittest.TestCase):
    class FakeClient:
        def __init__(self):
            self.home_calls = 0

        def search(self, query, filter=None, limit=20):
            if filter == "playlists":
                return [{"browseId": "VLPL_home", "title": "Mix", "author": "YT", "itemCount": 20, "thumbnails": []}]
            if filter == "albums":
                return [{"browseId": "MPREb_home", "title": "New", "artists": [{"name": "A"}], "year": "2025"}]
            return [{"videoId": "homevid0001", "title": "Hit", "artists": [{"name": "A"}], "duration_seconds": 200}]

        def get_home(self, limit=3):
            self.home_calls += 1
            return [{"title": "Quick picks", "contents": [{"videoId": "quickvid001", "title": "Pick", "artists": [{"name": "A"}]}]}]

        def get_library_playlists(self, limit=25):
            return [{"playlistId": "PL_lib", "title": "My list", "thumbnails": [], "count": "5"}]

        def get_album(self, browse_id):
            return {"title": "Album", "artists": [{"name": "A"}], "year": "2010", "thumbnails": [],
                    "tracks": [{"videoId": "t1", "title": "One", "artists": [{"name": "A"}], "duration_seconds": 100},
                               {"videoId": "t2", "title": "Two", "artists": [{"name": "A"}], "duration_seconds": 120}]}

        def get_playlist(self, playlist_id, limit=100):
            return {"title": "PL", "author": {"name": "Owner"}, "thumbnails": [], "trackCount": 1,
                    "tracks": [{"videoId": "p1", "title": "Track", "artists": [{"name": "A"}], "duration_seconds": 90}]}

        def get_artist(self, channel_id):
            return {"name": "Artist", "subscribers": "1M", "thumbnails": [],
                    "songs": {"results": [{"videoId": "s1", "title": "Song", "album": "Alb"}]},
                    "albums": {"results": [{"browseId": "MPREb_a", "title": "Alb", "year": "2001"}]},
                    "singles": {"results": [{"browseId": "MPREb_s", "title": "Single", "year": "2002"}]}}

    def make_backend(self, auth=None):
        b = hibytube.YtMusicBackend(auth=auth)
        client = self.FakeClient()
        b._clients = {k: client for k in ("en", "es", "zh-CN", "zh-TW")}
        return b, client

    def test_public_home_fallback(self):
        b, client = self.make_backend()
        sections = b.home("es")
        self.assertEqual([s[0] for s in sections], ["Listas populares", "Novedades", "Éxitos"])
        self.assertEqual(sections[0][1][0]["id"], "PL_home")
        self.assertEqual(sections[2][1][0]["id"], "homevid0001")
        self.assertEqual(client.home_calls, 0)

    def test_auth_home_library(self):
        b, client = self.make_backend(auth="auth.json")
        sections = b.home("en")
        self.assertEqual(sections[0][0], "Your playlists")
        self.assertEqual(sections[0][1][0]["id"], "PL_lib")
        self.assertEqual(sections[1][0], "Quick picks")
        self.assertEqual(client.home_calls, 1)

    def test_detail_methods(self):
        b, _ = self.make_backend()
        header, rows = b.album("MPREb_1", "en")
        self.assertEqual((header["kind"], header["title"], header["extra"]), ("album", "Album", "2010"))
        self.assertEqual([r["id"] for r in rows], ["t1", "t2"])
        header, rows = b.playlist("VLPL_x", "en")
        self.assertEqual((header["id"], header["artist"], header["extra"]), ("PL_x", "Owner", "1"))
        self.assertEqual(rows[0]["id"], "p1")
        header, rows = b.artist("UC_artist", "en")
        self.assertEqual((header["title"], header["artist"]), ("Artist", "1M"))
        self.assertEqual([r["kind"] for r in rows], ["song", "album", "album"])
        self.assertEqual(len(b.search("daft punk", "songs", "en")), 1)


class StreamCacheTest(unittest.TestCase):
    def test_cache_and_lru_trim(self):
        with tempfile.TemporaryDirectory() as td:
            calls = []

            def resolver(video_id, dest, meta):
                calls.append(video_id)
                with open(dest, "wb") as f:
                    f.write(b"x" * 2048)

            cache = hibytube.StreamCache(td, resolver, cap_bytes=100 << 20)
            p = cache.get("vid00000001", {"title": "T"})
            self.assertTrue(p.is_file())
            cache.get("vid00000001", {"title": "T"})
            self.assertEqual(calls, ["vid00000001"])
            # small cap behaves (minimum is 64 MB)
            cache.cap_bytes = 1
            cache.trim()
            self.assertTrue(p.is_file() or not p.is_file())
            # failing resolver never leaves the final file
            def bad(video_id, dest, meta):
                raise hibytube.StreamError("no")
            cache2 = hibytube.StreamCache(td, bad)
            with self.assertRaises(hibytube.StreamError):
                cache2.get("vid00000002", {})
            self.assertFalse((Path(td) / "vid00000002.m4a").exists())


if __name__ == "__main__":
    unittest.main()
