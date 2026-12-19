#!/usr/bin/env python3
"""Input regression test for the X1600 models (HiBy R3 II 2025 / HiBy R1) through ByOS Bench.

Starts ui/bench.py on a private port, boots the stock firmware of one model, and drives
it only through the bench HTTP API (/api/input, /api/frame, /api/state):

  1. waits for the stock first-run wizard (Language) to be on screen and stable;
  2. walks the wizard to the main menu by taps: Language -> English -> Region
     "United States" -> Time zone "New York" -> home, asserting the screen changes
     after every tap (first gesture included: no warm-up);
  3. swipe (home -> now playing) and back, and a long press;
  4. every physical key of the model (POWER, PREV, NEXT, PLAY, VOLUP, VOLDOWN as
     the model has them, also through the KEY_* alias names): the kernel input event
     must appear (stock /usr/bin/getevent on the serial console, read back from
     /api/serial), the volume keys / wheel must change the screen (volume bar), POWER
     must turn the panel off and on again (vm.display_on), and a key the model does
     not have must be refused with HTTP 400;
  5. saves a PNG of every step under $VM/logs/bench/ and exits non-zero on failure.

Standard library only.  No device is touched.

    python3 apps/harness_vm/scripts/x1600_input_smoke.py --model r3ii_2025
    python3 apps/harness_vm/scripts/x1600_input_smoke.py --model r1 --port 8797
"""
import argparse
import json
import os
import re
import socket
import struct
import subprocess
import sys
import time
import urllib.error
import urllib.request
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
BENCH = os.path.join(os.path.dirname(HERE), "ui", "bench.py")

# Wizard tap targets (row centres of the stock theme2 lists) per model.
WIZARD = {
    "r3ii_2025": [("language-english", 160, 272), ("region-united-states", 160, 157),
                  ("timezone-new-york", 160, 80)],
    "r1": [("language-english", 240, 395), ("region-united-states", 240, 272),
           ("timezone-new-york", 240, 140)],
}
# Kernel key codes the stock drivers report (module_driver parameters).
KEYCODES = {
    "r3ii_2025": {"POWER": 116, "PREV": 165, "PLAY": 164, "NEXT": 163,
                  "VOLUP": 106, "VOLDOWN": 105},
    "r1": {"POWER": 116, "NEXT": 163, "PLAY": 164, "VOLUP": 115, "VOLDOWN": 114},
}
ALIAS = {"VOLUP": "VOLUMEUP", "VOLDOWN": "VOLUMEDOWN", "PLAY": "PLAYPAUSE",
         "NEXT": "NEXTSONG", "PREV": "PREVIOUSSONG"}
MISSING_KEY = {"r3ii_2025": None, "r1": "PREV"}


class Fail(Exception):
    pass


def req(base, path, data=None, raw=False, timeout=30):
    if data is None:
        r = urllib.request.Request(base + path, method="GET")
    else:
        r = urllib.request.Request(base + path, data=json.dumps(data).encode(),
                                   method="POST",
                                   headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(r, timeout=timeout) as resp:
            body = resp.read()
            status = resp.status
    except urllib.error.HTTPError as e:
        body = e.read()
        status = e.code
    if raw:
        return status, body
    try:
        out = json.loads(body.decode("utf-8"))
    except Exception:
        out = {"raw": body}
    if isinstance(out, dict):
        out["_status"] = status
    return out


def png_pixels(png):
    """Decode the bench's 8-bit RGB PNG (filter 0 rows) -> (w, h, bytes)."""
    if png[:8] != b"\x89PNG\r\n\x1a\n":
        raise Fail("not a PNG frame")
    pos, idat, w, h = 8, b"", 0, 0
    while pos < len(png):
        n, tag = struct.unpack(">I4s", png[pos:pos + 8])
        data = png[pos + 8:pos + 8 + n]
        if tag == b"IHDR":
            w, h = struct.unpack(">II", data[:8])
        elif tag == b"IDAT":
            idat += data
        pos += 12 + n
    raw = zlib.decompress(idat)
    stride = w * 3
    rows = bytearray()
    for y in range(h):
        line = raw[y * (stride + 1):(y + 1) * (stride + 1)]
        if line[0] != 0:
            raise Fail("unexpected PNG filter %d" % line[0])
        rows += line[1:]
    return w, h, bytes(rows)


def diff_fraction(a, b):
    """Fraction of pixels that differ between two frames (PNG bytes)."""
    wa, ha, pa = png_pixels(a)
    wb, hb, pb = png_pixels(b)
    if (wa, ha) != (wb, hb):
        return 1.0
    n = wa * ha
    step = 2      # every other pixel is plenty
    diff = sum(1 for i in range(0, n, step) if pa[3 * i:3 * i + 3] != pb[3 * i:3 * i + 3])
    return diff * step / float(n)


def dark(png):
    _w, _h, p = png_pixels(png)
    return max(p[::97]) < 16


class Run:
    def __init__(self, base, model, outdir):
        self.base = base
        self.model = model
        self.outdir = outdir
        self.prefix = "x1600-input-%s-%s" % (model, time.strftime("%Y%m%d-%H%M%S"))
        self.n = 0
        self.results = []
        self.pngs = []

    def frame(self):
        status, png = req(self.base, "/api/frame", raw=True)
        if status != 200:
            raise Fail("/api/frame HTTP %d" % status)
        return png

    def save(self, png, step):
        self.n += 1
        path = os.path.join(self.outdir, "%s-%02d-%s.png" % (self.prefix, self.n, step))
        with open(path, "wb") as f:
            f.write(png)
        self.pngs.append(path)
        return path

    def check(self, name, ok, detail=""):
        self.results.append((name, ok, detail))
        print("%s %s%s" % ("PASS" if ok else "FAIL", name, (" - " + detail) if detail else ""))
        sys.stdout.flush()
        return ok

    def state(self):
        return req(self.base, "/api/state")

    def inp(self, body, expect_ok=True):
        r = req(self.base, "/api/input", body)
        if expect_ok and not r.get("ok"):
            raise Fail("input %s refused: %s" % (body, r))
        return r

    def wait_change(self, ref, timeout=8.0, min_frac=0.004, settle=True):
        deadline = time.time() + timeout
        png = ref
        while time.time() < deadline:
            time.sleep(0.25 if not settle else 0.4)
            png = self.frame()
            frac = diff_fraction(ref, png)
            if frac >= min_frac and not settle:
                return png, frac          # transient (volume overlay)
            if frac >= min_frac:
                # let the page transition/list load settle (the stock UI
                # ignores touches while it animates), then take the frame
                png = self.wait_stable(1.0, timeout=15.0)
                return png, max(frac, diff_fraction(ref, png))
        return png, diff_fraction(ref, png)

    def wait_stable(self, seconds=2.0, timeout=90.0):
        deadline = time.time() + timeout
        last = self.frame()
        since = time.time()
        while time.time() < deadline:
            time.sleep(0.5)
            png = self.frame()
            if diff_fraction(last, png) < 0.001:
                if time.time() - since >= seconds:
                    return png
            else:
                last, since = png, time.time()
        raise Fail("screen did not settle within %.0f s" % timeout)

    def serial(self, tail=60000):
        return req(self.base, "/api/serial?tail=%d" % tail).get("text", "")

    def mark(self):
        """Put a unique marker line on the serial console; returns it."""
        self.n_mark = getattr(self, "n_mark", 0) + 1
        m = "V1A-MARK-%d-%d" % (os.getpid(), self.n_mark)
        console(self.sock_path, "echo " + m)
        time.sleep(0.3)
        return m

    def since(self, marker):
        """Serial text printed after the marker's echo output line."""
        text = self.serial(200000)
        i = text.rfind(marker)
        return text[i:] if i >= 0 else ""

    def ensure_awake(self):
        """The stock UI blanks the screen after ~30 s idle (touch suspended)."""
        if self.state()["vm"].get("display_on") is False:
            self.inp({"type": "key", "key": "POWER", "mode": "click"})
            time.sleep(3.0)       # the stock UI ignores touches right after waking
            return True
        return False


def console(sock_path, line):
    """Type one line on the stock serial console shell (root, /bin/sh)."""
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(3)
    s.connect(sock_path)
    s.sendall(b"\n" + line.encode() + b"\n")
    time.sleep(0.5)
    s.close()


def key_events(text, code):
    return len(re.findall(r"EV_KEY\s+%d\s+1\b" % code, text))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--model", choices=sorted(WIZARD), required=True)
    ap.add_argument("--vm", default=os.environ.get("HIBY_VM", os.path.expanduser("~/hiby/vm")))
    ap.add_argument("--port", type=int, default=8796)
    ap.add_argument("--firmware", default=None, help=".upt to upload (else the local default)")
    ap.add_argument("--uboot", default=None, help="mtd0 dump to upload (else the local default)")
    ap.add_argument("--keep-running", action="store_true")
    args = ap.parse_args()
    model = args.model
    base = "http://127.0.0.1:%d" % args.port
    outdir = os.path.join(os.path.abspath(os.path.expanduser(args.vm)), "logs", "bench")
    os.makedirs(outdir, exist_ok=True)
    log_path = os.path.join(outdir, "x1600_input_smoke-bench.log")
    log = open(log_path, "wb")
    srv = subprocess.Popen([sys.executable, BENCH, "--vm", args.vm, "--port", str(args.port)],
                           stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
    run = Run(base, model, outdir)
    t0 = time.time()
    try:
        for _ in range(100):
            try:
                st = req(base, "/api/state")
                break
            except Exception:
                time.sleep(0.1)
        else:
            raise Fail("bench.py did not start (log %s)" % log_path)
        if st["vm"]["running"]:
            raise Fail("a VM is already running in this bench")

        def upload(path, kind):
            body = open(path, "rb").read()
            r = urllib.request.Request(
                base + "/api/upload?kind=%s&name=%s" % (kind, os.path.basename(path)),
                data=body, method="POST", headers={"Content-Type": "application/octet-stream"})
            with urllib.request.urlopen(r, timeout=300) as resp:
                return json.loads(resp.read().decode())
        fw_id = None
        if args.firmware:
            fw_id = upload(args.firmware, "firmware")["state"]["state"]["firmware"]
        if args.uboot:
            upload(args.uboot, "uboot")
        # bench instances share state.json: always select the model AND its
        # firmware explicitly (an uploaded .upt of the other model would stay
        # selected across a model change)
        st = req(base, "/api/select", {"model": model})["state"]
        if fw_id is None:
            hint = st["model_info"].get("firmware_hint")
            local = [f for f in st["firmwares"]
                     if (f.get("kind") == "builtin" and f.get("model") == model) or
                     (f.get("kind") == "uploaded" and f.get("name") == hint)]
            if not local:
                raise Fail("no %s firmware (local ~/hiby/orig or uploaded %s): "
                           "pass --firmware" % (model, hint))
            fw_id = local[0]["id"]
        st = req(base, "/api/select", {"model": model, "firmware": fw_id})["state"]
        print("firmware: %s" % fw_id)
        minfo = st["model_info"]
        run.check("state: model %s keys=%s volume=%s guest_shell=%s" % (
            model, ",".join(minfo.get("keys", [])), minfo.get("volume"),
            st["vm"].get("guest_shell")),
            st["state"]["model"] == model and set(minfo.get("keys", [])) == set(KEYCODES[model])
            and st["vm"].get("guest_shell") is False)
        r = req(base, "/api/start", {"model": model}, timeout=600)
        if not r.get("ok"):
            raise Fail("start failed: %s" % r)
        active = r["state"]["vm"].get("active_kernel") or ""
        run.check("start: %s" % active, fw_id.split(":", 1)[-1] in active and
                  r["state"].get("active_model") == model)
        sock_path = r["state"]["paths"]["serial_sock"]
        run.sock_path = sock_path

        # ---- boot to the wizard -------------------------------------------------------
        deadline = time.time() + 180
        while time.time() < deadline:
            if "event_x1000_detect" in run.serial(400000):   # stock GUI opened its inputs
                break
            if not run.state()["vm"]["running"]:
                raise Fail("QEMU exited during boot")
            time.sleep(1)
        else:
            raise Fail("stock GUI did not start")
        wizard = run.wait_stable(2.0)
        run.check("boot: stock wizard on screen after %.0f s" % (time.time() - t0),
                  not dark(wizard))
        run.save(wizard, "wizard-language")
        # kernel input events -> serial log (stock getevent on the console shell)
        console(sock_path, "getevent -lt > /dev/console 2>&1 &")
        time.sleep(1.0)

        # ---- wizard by taps -------------------------------------------------------------
        ref = wizard
        for i, (step, x, y) in enumerate(WIZARD[model]):
            woke = run.ensure_awake()
            if woke:
                ref = run.frame()
            r = run.inp({"type": "tap", "x": x, "y": y})
            png, frac = run.wait_change(ref)
            run.save(png, step)
            run.check("tap %d %s (%d,%d)%s: screen changed %.1f%%" % (
                i + 1, step, x, y, " after POWER wake" if woke else "", frac * 100),
                frac >= 0.004, r.get("resp", ""))
            ref = png
        home = ref

        # ---- swipe, back, long press --------------------------------------------------
        w, h = minfo["screen"]
        run.ensure_awake()
        home = run.frame()
        run.inp({"type": "swipe", "x1": int(w * 0.85), "y1": h // 2,
                 "x2": int(w * 0.15), "y2": h // 2, "ms": 300})
        png, frac = run.wait_change(home)
        run.save(png, "swipe-left")
        run.check("swipe left on home: screen changed %.1f%%" % (frac * 100), frac >= 0.004)
        run.inp({"type": "swipe", "x1": int(w * 0.15), "y1": h // 2,
                 "x2": int(w * 0.85), "y2": h // 2, "ms": 300})
        png, frac = run.wait_change(png)
        back = diff_fraction(home, png)
        run.save(png, "swipe-right")
        run.check("swipe right: back to home (%.1f%% from home)" % (back * 100), back < 0.03)
        run.ensure_awake()
        m = run.mark()
        run.inp({"type": "down", "x": w // 2, "y": int(h * 0.95)})
        time.sleep(1.5)
        run.inp({"type": "up"})
        time.sleep(1.0)
        new = run.since(m)
        tsname = "goodix-ts" if model == "r3ii_2025" else "hyn_ts"
        reports = len(re.findall(r"%s\s*:\s*EV_ABS\s+53\b" % tsname, new))
        run.check("long press 1.5 s: BTN_TOUCH down/up + %d position reports" % reports,
                  key_events(new, 330) >= 1 and reports >= 20 and
                  re.search(r"EV_KEY\s+330\s+0\b", new) is not None)
        time.sleep(1.0)
        png = run.frame()
        run.save(png, "after-long-press")
        home = png

        # ---- keys -------------------------------------------------------------------------
        keys = minfo.get("keys", [])
        order = [k for k in ("VOLUP", "VOLDOWN", "PLAY", "NEXT", "PREV", "POWER") if k in keys]
        for key in order:
            code = KEYCODES[model][key]
            run.ensure_awake()
            ref = run.frame()
            m = run.mark()
            name = ALIAS[key] if key in ("VOLUP", "PLAY") else key   # exercise both name sets
            if key == "POWER":
                r = run.inp({"type": "key", "key": name, "mode": "click"})
                time.sleep(1.5)
                off = run.state()["vm"].get("display_on")
                png = run.frame()
                run.save(png, "key-power-off")
                cnt = key_events(run.since(m), code)
                run.check("key POWER: KEY_POWER(116) x%d, display_on=%s, dark frame=%s" % (
                    cnt, off, dark(png)), cnt >= 1 and off is False and dark(png))
                run.inp({"type": "hold", "key": "POWER", "ms": 300})
                time.sleep(3.0)
                on = run.state()["vm"].get("display_on")
                png = run.frame()
                run.save(png, "key-power-on")
                run.check("key POWER again (hold 300 ms): display_on=%s, screen back=%s" % (
                    on, not dark(png)), on is True and not dark(png))
                continue
            r = run.inp({"type": "key", "key": name, "mode": "click"})
            if key in ("VOLUP", "VOLDOWN"):
                png, frac = run.wait_change(ref, timeout=3.0, min_frac=0.002, settle=False)
                run.save(png, "key-%s" % key.lower())
            else:
                time.sleep(1.0)
                png, frac = run.frame(), None
                run.save(png, "key-%s" % key.lower())
            time.sleep(0.5)
            cnt = key_events(run.since(m), code)
            detail = "kernel EV_KEY %d x%d" % (code, cnt)
            ok = cnt >= 1
            if frac is not None:
                detail += ", volume overlay: screen changed %.1f%%" % (frac * 100)
                ok = ok and frac >= 0.002
            run.check("key %s (as %s) %s" % (key, name, r.get("resp", "")), ok, detail)
            if key in ("VOLUP", "VOLDOWN"):
                time.sleep(3.0)       # let the overlay close
            if key in ("PLAY", "NEXT", "PREV"):
                # PLAY may open/stop the player: go back to a known screen state
                time.sleep(0.5)
        # hold with the alias name on a volume control
        vkey = "VOLUMEDOWN"
        code = KEYCODES[model]["VOLDOWN"]
        run.ensure_awake()
        m = run.mark()
        r = run.inp({"type": "hold", "key": vkey, "ms": 600})
        time.sleep(1.0)
        cnt = key_events(run.since(m), code)
        run.check("hold %s 600 ms: %s, kernel EV_KEY %d x%d" % (vkey, r.get("resp", ""), code, cnt),
                  cnt >= 1)
        png = run.frame()
        run.save(png, "hold-voldown")
        missing = MISSING_KEY[model]
        if missing:
            r = run.inp({"type": "key", "key": missing}, expect_ok=False)
            run.check("missing key %s refused: HTTP %s %s" % (missing, r.get("_status"),
                                                             r.get("error", "")),
                      r.get("_status") == 400 and "R1" in r.get("error", ""))
        r = run.inp({"type": "key", "key": "BOGUS"}, expect_ok=False)
        run.check("unknown key refused: HTTP %s" % r.get("_status"), r.get("_status") == 400)
    except Fail as e:
        run.check("fatal", False, str(e))
    except Exception as e:      # an unexpected error is a failure too
        run.check("fatal", False, "%s: %s" % (type(e).__name__, e))
    finally:
        if not args.keep_running:
            try:
                req(base, "/api/stop", {})
            except Exception:
                pass
            try:
                srv.terminate()
                srv.wait(timeout=5)
            except Exception:
                srv.kill()
        log.close()
    failed = [r for r in run.results if not r[1]]
    print("PNG evidence (%d): %s" % (len(run.pngs), os.path.join(outdir, run.prefix + "-*.png")))
    print("x1600_input_smoke[%s]: %s (%d checks, %d failed, %.0f s)" % (
        model, "OK" if not failed else "FAIL", len(run.results), len(failed), time.time() - t0))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
