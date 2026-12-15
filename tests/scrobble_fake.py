#!/usr/bin/env python3
"""Fake Last.fm (/2.0/) and ListenBrainz (/lb/1/...) servers for tests/scrobble_test.sh.

Checks what ByOS sends the way the real services would: Last.fm's api_sig (md5 of the sorted
parameters + the shared secret), the POST form for write methods, the ListenBrainz token header
and JSON. Behaviour switches come from the control file given as argv[2] (one word per line):
  lfm_pending N    auth.getSession answers error 14 (not authorised yet) N times first
  lfm_ignore TRACK track.scrobble ignores plays of that title (ignoredMessage code 1)
  lfm_badsession   track.scrobble answers error 9 (invalid session key)
  lb_down          ListenBrainz answers 503
Every request is logged as one JSON line to argv[3].
  python3 tests/scrobble_fake.py PORT CTRL LOG
"""
import hashlib
import json
import sys
import urllib.parse
from http.server import BaseHTTPRequestHandler, HTTPServer

KEY = "b25b959554ed76058ac220b7b2e0a026"
SECRET = "425b55975eed76058ac220b7b2e0a026"
TOKEN = "0123456789abcdef0123456789abcdef"
SK = "d580d57f32848f5dcf574d1ce18d78b2"
LB_TOKEN = "6d5f1d2e-1b6c-4c29-9f3a-0123456789ab"
PORT, CTRL, LOG = int(sys.argv[1]), sys.argv[2], sys.argv[3]
state = {"pending_left": None}


def ctrl():
    try:
        return [l.split() for l in open(CTRL, encoding="utf-8") if l.strip()]
    except OSError:
        return []


def flag(name):
    return [c[1:] for c in ctrl() if c[0] == name]


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def reply(self, code, obj):
        b = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def log(self, rec):
        with open(LOG, "a", encoding="utf-8") as f:
            f.write(json.dumps(rec, ensure_ascii=False) + "\n")

    def do_GET(self):
        self.handle_any(None)

    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        self.handle_any(self.rfile.read(n).decode("utf-8"))

    def handle_any(self, body):
        u = urllib.parse.urlparse(self.path)
        if u.path.startswith("/2.0"):
            return self.lastfm(u, body)
        if u.path.startswith("/lb/"):
            return self.lb(u, body)
        self.reply(404, {})

    # ---------------------------------------------------------------- Last.fm
    def lastfm(self, u, body):
        q = urllib.parse.parse_qs(body if body is not None else u.query, keep_blank_values=True)
        p = {k: v[0] for k, v in q.items()}
        m = p.get("method", "")
        self.log({"svc": "lfm", "http": "POST" if body is not None else "GET", "method": m, "params": p})
        if p.get("format") != "json":
            return self.reply(400, {"error": 6, "message": "format"})
        sig = p.pop("api_sig", "")
        p.pop("format", None)
        want = hashlib.md5(("".join(k + p[k] for k in sorted(p)) + SECRET).encode("utf-8")).hexdigest()
        if p.get("api_key") != KEY:
            return self.reply(403, {"error": 10, "message": "Invalid API key"})
        if sig != want:
            return self.reply(403, {"error": 13, "message": "Invalid method signature supplied"})
        write = m in ("track.scrobble", "track.updateNowPlaying")
        if write and body is None:
            return self.reply(400, {"error": 3, "message": "write methods must be POST"})
        if m == "auth.getToken":
            return self.reply(200, {"token": TOKEN})
        if m == "auth.getSession":
            if p.get("token") != TOKEN:
                return self.reply(403, {"error": 4, "message": "Invalid token"})
            if state["pending_left"] is None:
                f = flag("lfm_pending")
                state["pending_left"] = int(f[0][0]) if f else 0
            if state["pending_left"] > 0:
                state["pending_left"] -= 1
                return self.reply(403, {"error": 14, "message": "Unauthorized Token"})
            return self.reply(200, {"session": {"name": "byos_tester", "key": SK, "subscriber": 0}})
        if p.get("sk") != SK or flag("lfm_badsession"):
            return self.reply(403, {"error": 9, "message": "Invalid session key"})
        if m == "track.updateNowPlaying":
            return self.reply(200, {"nowplaying": {"track": {"#text": p.get("track", "")}}})
        if m == "track.scrobble":
            ign = [x[0] for x in flag("lfm_ignore")]
            items, i = [], 0
            while f"artist[{i}]" in p:
                if f"track[{i}]" not in p or f"timestamp[{i}]" not in p:
                    return self.reply(400, {"error": 6, "message": "missing"})
                bad = p[f"track[{i}]"] in ign
                items.append({"track": {"#text": p[f"track[{i}]"]}, "ignoredMessage": {"code": "1" if bad else "0", "#text": ""}})
                i += 1
            if not items or i > 50:
                return self.reply(400, {"error": 6, "message": "batch"})
            acc = sum(1 for x in items if x["ignoredMessage"]["code"] == "0")
            sc = items[0] if len(items) == 1 else items
            return self.reply(200, {"scrobbles": {"scrobble": sc, "@attr": {"accepted": acc, "ignored": len(items) - acc}}})
        return self.reply(400, {"error": 3, "message": "Invalid method"})

    # ---------------------------------------------------------------- ListenBrainz
    def lb(self, u, body):
        auth = self.headers.get("Authorization", "")
        rec = {"svc": "lb", "path": u.path, "auth": auth}
        if body is not None:
            try:
                rec["json"] = json.loads(body)
            except ValueError:
                rec["json"] = None
        self.log(rec)
        if flag("lb_down"):
            return self.reply(503, {"code": 503, "error": "down"})
        if auth != "Token " + LB_TOKEN:
            return self.reply(401, {"code": 401, "error": "Invalid authorization token."})
        if u.path == "/lb/1/validate-token":
            return self.reply(200, {"code": 200, "message": "Token valid.", "valid": True, "user_name": "byos_lb"})
        if u.path == "/lb/1/submit-listens":
            j = rec.get("json")
            if not j or j.get("listen_type") not in ("single", "import", "playing_now") or not isinstance(j.get("payload"), list):
                return self.reply(400, {"code": 400, "error": "bad"})
            for li in j["payload"]:
                tm = li.get("track_metadata", {})
                if not tm.get("artist_name") or not tm.get("track_name"):
                    return self.reply(400, {"code": 400, "error": "metadata"})
                if (j["listen_type"] == "playing_now") == ("listened_at" in li):
                    return self.reply(400, {"code": 400, "error": "listened_at"})
            if j["listen_type"] == "single" and len(j["payload"]) != 1:
                return self.reply(400, {"code": 400, "error": "single"})
            return self.reply(200, {"status": "ok"})
        return self.reply(404, {})


HTTPServer(("127.0.0.1", PORT), H).serve_forever()
