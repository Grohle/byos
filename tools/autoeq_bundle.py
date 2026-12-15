#!/usr/bin/env python3
"""Builds shell/autoeq/: the AutoEq profiles that ship inside ByOS, so the PEQ's AutoEq search has
them at once and without Wi-Fi (src/autoeq.inc.c reads shell/autoeq/INDEX first).

  python tools/autoeq_bundle.py [--list tools/autoeq_bundle.txt] [--index INDEX.md]

For every name in the list, the best measurement in AutoEq's results/INDEX.md is chosen (sources in
SOURCES order, the plain name before "(passive)"/target variants) and its "<Name> ParametricEQ.txt"
is downloaded to shell/autoeq/<file>.txt. shell/autoeq/INDEX: one line per profile,
"name<TAB>source<TAB>file". AutoEq: github.com/jaakkopasanen/AutoEq, MIT licence (Jaakko Pasanen),
measurements by oratory1990, crinacle, Rtings and others (see THIRD_PARTY_NOTICES.md).
"""
import argparse, os, re, sys, urllib.parse, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
RAW = "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results"
SOURCES = ["oratory1990", "crinacle", "Rtings", "Innerfidelity", "Super Review", "HypetheSonics", "Headphone.com Legacy"]
LINE = re.compile(r"^- \[(.+?)\]\(\./(.+?)\) by (.+?)(?: on .+)?$")


def fetch(url):
    with urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "ByOS-autoeq-bundle"}), timeout=60) as r:
        return r.read()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--list", default=os.path.join(HERE, "autoeq_bundle.txt"))
    ap.add_argument("--index", help="a local copy of results/INDEX.md (default: download it)")
    ap.add_argument("--out", default=os.path.join(ROOT, "shell", "autoeq"))
    a = ap.parse_args()
    idx = open(a.index, encoding="utf-8").read() if a.index else fetch(RAW + "/INDEX.md").decode("utf-8")
    entries = {}
    for l in idx.splitlines():
        m = LINE.match(l.strip())
        if m: entries.setdefault(m.group(1), []).append((m.group(3), urllib.parse.unquote(m.group(2))))
    names = [l.strip() for l in open(a.list, encoding="utf-8") if l.strip() and not l.startswith("#")]
    os.makedirs(a.out, exist_ok=True)
    for f in os.listdir(a.out): os.remove(os.path.join(a.out, f))
    rows, missing = [], []
    for n in names:
        cands = entries.get(n)
        if not cands: missing.append(n); continue
        cands.sort(key=lambda c: SOURCES.index(c[0]) if c[0] in SOURCES else len(SOURCES))
        src, path = cands[0]
        url = RAW + "/" + urllib.parse.quote(path) + "/" + urllib.parse.quote(n + " ParametricEQ.txt")
        try: txt = fetch(url)
        except Exception as e: missing.append(f"{n} ({e})"); continue
        if b"Filter" not in txt: missing.append(f"{n} (no filters)"); continue
        fn = re.sub(r"[^A-Za-z0-9._-]", "_", n)[:60] + ".txt"   # installer-safe: no spaces
        open(os.path.join(a.out, fn), "wb").write(txt.replace(b"\r\n", b"\n"))
        rows.append(f"{n}\t{src}\t{fn}")
        print(f"  {n:42s} {src}")
    open(os.path.join(a.out, "INDEX"), "w", encoding="utf-8", newline="\n").write("\n".join(rows) + "\n")
    print(f"{len(rows)} profiles in {a.out}")
    if missing: print("not found:", "; ".join(missing))


if __name__ == "__main__":
    main()
