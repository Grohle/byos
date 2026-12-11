#!/usr/bin/env python3
"""Flash bench: the same scenarios, step by step, with the library's 2 ms scan log
(src/hibymod_disp.c, /usr/data/hibymod/scanlog_on, player restarted). For every step it notes the
ring position, runs the actions, pulls the ring and counts flashes (a band that changes and
returns to its previous picture within 120 ms, see scanlog.py) in that step only. Used to compare
the legacy display path with the compositor (docs/research_display_ownership.md).

    python tools/ondevice/flashbench.py --label legacy [--dev SERIAL] [--rounds 2] [--out FILE.json]
Start on home page 1. Needs only adb; hibyctl is the one in /usr/bin.
"""
import argparse, json, os, struct, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from scanlog import REC, SRC, BANDS, flashes  # noqa: E402

ADB = os.path.expandvars(r"%LOCALAPPDATA%\platform-tools\adb.exe") if os.name == "nt" else "adb"
ENV = dict(os.environ, MSYS_NO_PATHCONV="1")
DEV = ""
HOME_UP = "swipe 160 478 160 200 250"
VOL = ["key 105 event3", "w 0.25"] * 3 + ["key 106 event3", "w 0.25"] * 3   # wheel: left x3, right x3 (back to the same level)

STEPS = {
    "idle_home":      ["w 4"],
    "home_pages":     ["swipe 280 250 40 250 250", "w 1.2", "swipe 40 250 280 250 250", "w 1.2"],
    "volume_home":    VOL + ["w 2.5"],
    "control_center": ["swipe 60 5 60 300 250", "w 1.5", "swipe 160 470 160 150 200", "w 1.5"],
    "settings":       ["tap 53 74", "w 2", "swipe 160 380 160 150 300", "w 1", *VOL, "w 2", HOME_UP, "w 1.5"],
    "music":          ["tap 268 420", "w 2.5", "swipe 160 380 160 150 300", "w 1", *VOL, "w 2", HOME_UP, "w 1.5"],
    "tidal_hiby":     ["tap 53 165", "w 3", *VOL, "w 2", HOME_UP, "w 2"],
}


def sh(cmd, timeout=60):
    r = subprocess.run([ADB, "-s", DEV, "shell", cmd], capture_output=True, text=True, timeout=timeout, env=ENV)
    return r.stdout


def ring_idx():
    out = sh("dd if=/dev/shm/hibymod_scan bs=16 count=1 2>/dev/null | od -An -tu4")
    v = out.split()
    if len(v) < 3 or int(v[0]) != 0x5343414E:
        sys.exit("no scan log: touch /usr/data/hibymod/scanlog_on and restart the player")
    return int(v[2]), int(v[1])


def pull_rows(since):
    path = os.path.join(tempfile.gettempdir(), "flashbench_scan.bin")
    subprocess.run([ADB, "-s", DEV, "pull", "/dev/shm/hibymod_scan", path], capture_output=True, env=ENV, check=True)
    b = open(path, "rb").read()
    _, n, idx, _ = struct.unpack_from("<IIII", b, 0)
    lost = idx - since > n
    rows = []
    for i in range(max(since, idx - n), idx):
        t, h0, h1, h2, h3, src, y, _p = REC.unpack_from(b, 16 + (i % n) * REC.size)
        rows.append((t / 10.0, (h0, h1, h2, h3), src))
    return rows, lost


def act(a):
    p = a.split()
    if p[0] == "w":
        time.sleep(float(p[1]))
    else:
        sh("/usr/bin/hibyctl " + a)


def main():
    global DEV
    ap = argparse.ArgumentParser()
    ap.add_argument("--dev", default=os.environ.get("HIBY_DEV", "HiBy R3II_2025"))
    ap.add_argument("--label", default="run")
    ap.add_argument("--rounds", type=int, default=2)
    ap.add_argument("--only", default="")
    ap.add_argument("--out")
    a = ap.parse_args(); DEV = a.dev
    names = [n for n in STEPS if not a.only or n in a.only.split(",")]
    res = {}
    for rnd in range(a.rounds):
        for name in names:
            i0, _ = ring_idx()
            for x in STEPS[name]:
                act(x)
            time.sleep(0.3)
            rows, lost = pull_rows(i0)
            fl = flashes(rows)
            ev = {}
            for _t, _h, s in rows:
                if s:
                    ev[SRC[s]] = ev.get(SRC[s], 0) + 1
            r = res.setdefault(name, {"flashes": 0, "by_band": {}, "samples": 0, "events": {}, "lost": False, "examples": []})
            r["flashes"] += len(fl); r["samples"] += sum(1 for x in rows if x[2] == 0); r["lost"] |= lost
            for f in fl:
                r["by_band"][f[1]] = r["by_band"].get(f[1], 0) + 1
            r["examples"] += [f"{f[1]} back after {f[2]} ms after {f[3]}" for f in fl[:4]]
            for k, v in ev.items():
                r["events"][k] = r["events"].get(k, 0) + v
            print(f"[{a.label}] round {rnd + 1} {name:15s} flashes {len(fl):3d} {dict((b, sum(1 for f in fl if f[1] == b)) for b in BANDS if any(f[1] == b for f in fl))}{' (ring wrapped)' if lost else ''}", flush=True)
    total = sum(r["flashes"] for r in res.values())
    print(f"[{a.label}] TOTAL flashes {total}")
    if a.out:
        json.dump({"label": a.label, "total": total, "steps": res}, open(a.out, "w"), indent=1)


if __name__ == "__main__":
    main()
