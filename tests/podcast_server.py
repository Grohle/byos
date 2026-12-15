#!/usr/bin/env python3
"""Fake podcast world for tests/podcast_e2e.c (no Internet): a fyyd.de-like directory (/fyyd),
a gpodder.net-like search (/gp), two RSS feeds, show covers (PNG) and episode files with Range
support, a throttled episode (to watch streaming start before the file is complete) and switches:
  /ctl/newep   feed A gains a third episode
  /ctl/cut     the next media answer is cut after 1 MB (the client must resume with Range)
  /ctl/lastrange  the Range header of the last media request
Usage: python3 tests/podcast_server.py PORT"""
import json, struct, sys, threading, time, zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

PORT = int(sys.argv[1])
BASE = "http://127.0.0.1:%d" % PORT
STATE = {"newep": False, "cut": False, "lastrange": ""}
LOCK = threading.Lock()
T0 = int(time.time()) // 3600 * 3600      # fixed: the same episode keeps its date between requests


def media(name, size):
    """deterministic bytes of an 'episode': an MP3 frame header every 418 bytes, the rest a pattern"""
    seed = sum(name.encode()) & 255
    b = bytearray((i * 31 + seed) & 255 for i in range(size))
    for o in range(0, size - 4, 418):
        b[o:o + 4] = b"\xff\xfb\x90\x64"
    return bytes(b)


SIZES = {"a1": 2_000_000, "a2": 3_000_000, "a3": 3_200_000, "b1": 1_500_000}
FILES = {k: media(k, v) for k, v in SIZES.items()}
THROTTLE = {"a3": 400_000}          # bytes/s


def png(w, h, rgb):
    raw = b"".join(b"\x00" + bytes(rgb) * w for _ in range(h))
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")


def feed_a():
    items = []
    ago = lambda days: time.strftime("%a, %d %b %Y %H:%M:%S GMT", time.gmtime(T0 - days * 86400))   # recent: Up Next shows the last 45 days
    eps = [("a1", "Primer episodio", ago(14), "10:00"), ("a2", "Segundo episodio", ago(7), "15:00")]
    if STATE["newep"]:
        eps.append(("a3", "Tercer episodio", ago(0.5), "16:40"))
    for k, t, d, dur in reversed(eps):
        items.append(f"<item><title>{t}</title><guid>{k}</guid><pubDate>{d}</pubDate><itunes:duration>{dur}</itunes:duration>"
                     f"<description><![CDATA[<p>Notas de <b>{t}</b></p>]]></description>"
                     f"<enclosure url=\"{BASE}/media/{k}.mp3\" length=\"{SIZES[k]}\" type=\"audio/mpeg\"/></item>")
    return ("<?xml version=\"1.0\"?><rss version=\"2.0\" xmlns:itunes=\"http://www.itunes.com/dtds/podcast-1.0.dtd\"><channel>"
            "<title>Ciencia de Prueba</title><itunes:author>Estudio Falso</itunes:author>"
            f"<itunes:image href=\"{BASE}/img/a.png\"/><description>Un programa de prueba.</description>" + "".join(items) + "</channel></rss>")


def feed_b():
    return ("<?xml version=\"1.0\"?><rss version=\"2.0\"><channel><title>Tech Test</title><managingEditor>t@example.org (Tech Team)</managingEditor>"
            f"<item><title>Only one</title><guid>b1</guid><pubDate>Tue, 03 Dec 2024 10:00:00 GMT</pubDate>"
            f"<enclosure url=\"{BASE}/media/b1.mp3\" length=\"{SIZES['b1']}\" type=\"audio/mpeg\"/></item></channel></rss>")


def dir_json(items):
    import json
    return json.dumps({"status": 1, "msg": "ok", "data": items})


SHOWS = [
    {"title": "Ciencia de Prueba", "xmlURL": f"{BASE}/feed/a.xml", "smallImageURL": f"{BASE}/img/a.png", "author": "Estudio Falso", "language": "es", "episode_count": 2},
    {"title": "Tech Test", "xmlURL": f"{BASE}/feed/b.xml", "imgURL": f"{BASE}/img/b.png", "author": "", "language": "en", "episode_count": 1},
]


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def send(self, code, body, ctype="application/octet-stream", extra=None):
        if isinstance(body, str):
            body = body.encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        u = urlparse(self.path); q = parse_qs(u.query); p = u.path
        if p == "/ctl/newep": STATE["newep"] = True; return self.send(200, "ok", "text/plain")
        if p == "/ctl/cut": STATE["cut"] = True; return self.send(200, "ok", "text/plain")
        if p == "/ctl/lastrange": return self.send(200, STATE["lastrange"], "text/plain")
        if p == "/fyyd/search/podcast":
            term = q.get("term", [""])[0].lower()
            return self.send(200, dir_json([s for s in SHOWS if term in s["title"].lower()] if term != "nada" else []), "application/json")
        if p == "/fyyd/feature/podcast/hot":
            lang = q.get("language", [""])[0]
            return self.send(200, dir_json([s for s in SHOWS if not lang or s["language"] == lang]), "application/json")
        if p == "/gp/search.json":
            return self.send(200, '[{"url": "%s/feed/b.xml", "title": "Tech Test (gpodder)", "author": "GP", "logo_url": "%s/img/b.png"}]' % (BASE, BASE), "application/json")
        if p == "/itunes/search":                         # Apple's directory: the same show as fyyd (merged) and one of its own
            term = q.get("term", [""])[0].lower()
            res = [] if term == "nada" else [
                {"collectionName": "Ciencia de Prueba", "artistName": "Estudio Falso", "feedUrl": f"{BASE}/feed/a.xml", "artworkUrl100": f"{BASE}/img/a.png", "trackCount": 2},
                {"collectionName": "Ciencia Apple", "artistName": "Manzana", "feedUrl": f"{BASE}/feed/apple.xml", "trackCount": 9}]
            return self.send(200, json.dumps({"resultCount": len(res), "results": [r for r in res if term in r["collectionName"].lower()]}), "application/json")
        if p == "/list.txt": return self.send(200, "# a list\n%s/feed/a.xml Ciencia\n%s/feed/b.xml\n" % (BASE, BASE), "text/plain")
        if p == "/list.opml": return self.send(200, f'<opml><body><outline text="B" xmlUrl="{BASE}/feed/b.xml"/></body></opml>', "text/x-opml")
        if p.startswith("/feed/slow"): time.sleep(1.2); return self.send(200, feed_b(), "application/rss+xml")
        if p == "/feed/a.xml": return self.send(200, feed_a(), "application/rss+xml")
        if p == "/feed/b.xml": return self.send(200, feed_b(), "application/rss+xml")
        if p == "/feed/html": return self.send(200, "<html><head><title>x</title></head></html>", "text/html")
        if p in ("/img/a.png", "/img/b.png"): return self.send(200, png(300, 300, (200, 60, 90) if "a" in p else (40, 90, 200)), "image/png")
        if p.startswith("/media/") and p.endswith(".mp3"):
            k = p[7:-4]
            if k not in FILES: return self.send(404, "no")
            data = FILES[k]; rng = self.headers.get("Range", ""); STATE["lastrange"] = rng
            start = 0
            if rng.startswith("bytes="):
                start = int(rng[6:].split("-")[0] or 0)
                if start >= len(data): return self.send(416, "", "text/plain")
            body = data[start:]
            self.send_response(206 if start else 200)
            self.send_header("Content-Type", "audio/mpeg")
            self.send_header("Content-Length", str(len(body)))
            if start: self.send_header("Content-Range", "bytes %d-%d/%d" % (start, len(data) - 1, len(data)))
            self.end_headers()
            with LOCK:
                cut = STATE["cut"]; STATE["cut"] = False
            rate = THROTTLE.get(k); sent = 0
            try:
                while sent < len(body):
                    n = min(32768, len(body) - sent)
                    if cut and sent + n > 1_000_000:
                        self.wfile.write(body[sent:1_000_000]); self.wfile.flush(); self.close_connection = True
                        return
                    self.wfile.write(body[sent:sent + n]); sent += n
                    if rate: time.sleep(n / rate)
            except (BrokenPipeError, ConnectionResetError):
                pass
            return
        self.send(404, "not found", "text/plain")


ThreadingHTTPServer(("127.0.0.1", PORT), H).serve_forever()
