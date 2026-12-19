#!/usr/bin/env python3
"""Builds shell/podcasts/catalog.tsv: the podcast catalog that ships inside ByOS, so the Podcasts
app shows popular shows at once and searches them without waiting for the network
(src/podcast_core.inc.c, pd_cat_*). Online directories are merged after it.

  python tools/podcast_catalog.py [--out shell/podcasts/catalog.tsv] [--workers 32]

Where the shows come from: Apple's public podcast charts per country
(itunes.apple.com/<cc>/rss/toppodcasts: the top 200 and the top 40 of every genre), their feed address, artwork and genre from the iTunes
lookup API. Every feed is then downloaded (its first 96 KB): it is kept only if it answers and is
an RSS/Atom feed, and its <language> decides the language of the row (the chart's country when the
feed says nothing). Rows are interleaved per language by chart position (round robin over the
countries of that language), so the order is a ranking. Quotas per language below: Spanish,
English and French first (the owner's request, 15-12-2026), a few of the other UI languages.

File (UTF-8, LF):
  #byos-podcasts<TAB>1<TAB>YYYY-MM-DD<TAB>rows
  title<TAB>author<TAB>lang<TAB>category<TAB>feed<TAB>image
lang: ISO 639-1 (es, en, fr, ... ca, pt). category: one letter (CATS below). image: "~" + the part
of an Apple artwork address that changes (the app rebuilds the 100x100 address), a full address,
or empty.
"""
import argparse, concurrent.futures as cf, datetime, json, os, re, sys, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
UA = "ByOS-podcast-catalog/1.0 (+https://github.com/Grohle/hibyos)"

# language -> (quota, chart countries in order of weight)
LANGS = {
    "es": (230, ["es", "mx", "ar", "co", "cl", "pe"]),
    "en": (210, ["us", "gb", "au", "ca", "ie"]),
    "fr": (180, ["fr", "be", "ch", "ca"]),
    "de": (30, ["de", "at", "ch"]),
    "it": (30, ["it", "ch"]),
    "ja": (15, ["jp"]),
    "ko": (15, ["kr"]),
    "pl": (15, ["pl"]),
    "ru": (15, ["ru", "kz"]),
    "zh": (15, ["tw", "hk"]),
    "th": (10, ["th"]),
    "uk": (10, ["ua"]),
}
# Apple genre ids (parents) -> one letter; the app translates the letters (podcast_ui.inc.c)
CATS = [("1489", "n"), ("1325", "n"), ("1488", "t"), ("1487", "h"), ("1303", "c"), ("1545", "p"), ("1321", "b"),
        ("1533", "x"), ("1318", "k"), ("1304", "e"), ("1512", "l"), ("1301", "a"), ("1310", "m"), ("1305", "f"),
        ("1309", "v"), ("1483", "i"), ("1314", "r"), ("1502", "o"), ("1324", "s")]
MZ = re.compile(r"^https://is\d-ssl\.mzstatic\.com/image/thumb/Podcasts(\d+)/v4/([0-9a-f]{2})/([0-9a-f]{2})/([0-9a-f]{2})/"
                r"(([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})[0-9a-f-]+)/([^/]+)/\d+x\d+bb\.(?:jpg|png|webp)$")


def get(url, limit=None, timeout=20):
    req = urllib.request.Request(url, headers={"User-Agent": UA, "Accept": "*/*"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return (r.read(limit) if limit else r.read()), r.geturl()


def _legacy(cc, genre=None, n=200):
    g = f"/genre={genre}" if genre else ""
    for k in range(4):
        try:
            b, _ = get(f"https://itunes.apple.com/{cc}/rss/toppodcasts/limit={n}{g}/json", timeout=30)
            return [e["id"]["attributes"]["im:id"] for e in json.loads(b)["feed"].get("entry", [])]
        except Exception as e:  # noqa: BLE001
            err = e; time.sleep(2 + 3 * k)
    print(f"  chart {cc} {genre or ''}: {err}", file=sys.stderr)
    return []


def chart(cc):
    """the country's top 200, then the top 40 of every genre, interleaved (a ranking with every
    category in it)"""
    ids = _legacy(cc)
    with cf.ThreadPoolExecutor(4) as ex:
        per = list(ex.map(lambda g: _legacy(cc, g, 40), sorted({g for g, _ in CATS})))
    for i in range(40):
        for lst in per:
            if i < len(lst):
                ids.append(lst[i])
    seen, out = set(), []
    for i in ids:
        if i not in seen:
            seen.add(i); out.append(i)
    return out


def lookup(ids, cc):
    out = {}
    for i in range(0, len(ids), 150):
        part = ids[i:i + 150]
        for _ in range(3):
            try:
                b, _ = get(f"https://itunes.apple.com/lookup?country={cc}&id=" + ",".join(part), timeout=40)
                for x in json.loads(b).get("results", []):
                    if x.get("feedUrl"):
                        out[str(x["collectionId"])] = x
                break
            except Exception as e:  # noqa: BLE001
                print(f"  lookup {cc}: {e}", file=sys.stderr); time.sleep(3)
        time.sleep(1.0)
    return out


# Apple's sub-genres -> their parent (the first of genreIds is the show's primary genre)
SUB = {"1489": "1526 1527 1528 1529 1530 1531 1532", "1324": "1302 1320 1443 1539 1543",
       "1303": "1495 1496 1497", "1301": "1306 1482 1402 1459 1405 1406",
       "1321": "1410 1412 1491 1492 1493 1494", "1304": "1468 1469 1470 1500",
       "1483": "1484 1485 1486", "1512": "1513 1514 1515 1516 1517 1518",
       "1305": "1519 1520 1521 1522", "1502": "1503 1504 1505 1506 1507 1508 1509 1510 1511",
       "1314": "1438 1439 1440 1441 1444 1463 1464", "1533": "1534 1535 1536 1537 1538 1540 1541 1542 1544",
       "1545": "1546 1547 1548 1549 1550 1551 1552 1553 1554 1555 1556 1557 1558 1559 1560",
       "1309": "1561 1562 1563 1564 1565", "1310": "1523 1524 1525"}
PARENT = {sub: par for par, subs in SUB.items() for sub in subs.split()}


def cat_of(x):
    letters = dict(CATS)
    for g in [str(v) for v in x.get("genreIds", [])]:
        g = PARENT.get(g, g)
        if g in letters:
            return letters[g]
    return "s"


def img_of(x):
    u = x.get("artworkUrl100") or x.get("artworkUrl60") or ""
    m = MZ.match(u)
    if m and (m.group(2), m.group(3), m.group(4)) == (m.group(6), m.group(7), m.group(8)):
        return f"~{m.group(1)}/{m.group(5)}/{m.group(9)}"
    return u if u.startswith("http") else ""


def clean(s):
    return re.sub(r"\s+", " ", (s or "").replace("\t", " ")).strip()


LANG_RE = re.compile(rb"<language>\s*([A-Za-z]{2,3})", re.I)


def check_feed(url):
    """(ok, language or '', final url)"""
    try:
        b, final = get(url, limit=96 << 10, timeout=25)
    except Exception:  # noqa: BLE001
        return False, "", url
    head = b[:96 << 10].lstrip()
    if not (b"<rss" in head[:4096] or b"<feed" in head[:4096] or b"<channel" in head):
        return False, "", url
    m = LANG_RE.search(head)
    lang = m.group(1).decode().lower()[:2] if m else ""
    if not final.startswith("http"):
        final = url
    return True, lang, final


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(ROOT, "shell", "podcasts", "catalog.tsv"))
    ap.add_argument("--workers", type=int, default=32)
    ap.add_argument("--cache", help="JSON file: keep the downloaded charts and feed checks (a second run only rebuilds the file)")
    a = ap.parse_args()
    if a.cache and os.path.isfile(a.cache):
        with open(a.cache, encoding="utf-8") as f:
            c = json.load(f)
        return build(a, c["ranked"], {k: tuple(v) for k, v in c["feeds"].items()})

    countries = []
    for lang, (_, ccs) in LANGS.items():
        for cc in ccs:
            if cc not in countries:
                countries.append(cc)
    ranked = {}            # cc -> [collection dicts in chart order]
    for cc in countries:
        ids = chart(cc)
        info = lookup(ids, cc) if ids else {}
        ranked[cc] = [dict(info[i], _cc=cc) for i in ids if i in info]
        print(f"{cc}: {len(ids)} in the chart, {len(ranked[cc])} with a feed", file=sys.stderr)

    feeds = {}
    for rows in ranked.values():
        for x in rows:
            feeds.setdefault(x["feedUrl"], None)
    print(f"checking {len(feeds)} feeds...", file=sys.stderr)
    with cf.ThreadPoolExecutor(a.workers) as ex:
        for url, res in zip(feeds, ex.map(check_feed, list(feeds))):
            feeds[url] = res
    ok = sum(1 for r in feeds.values() if r and r[0])
    print(f"{ok} of {len(feeds)} feeds answer", file=sys.stderr)
    if a.cache:
        with open(a.cache, "w", encoding="utf-8") as f:
            json.dump({"ranked": ranked, "feeds": feeds}, f)
    build(a, ranked, feeds)


def build(a, ranked, feeds):

    country_lang = {}
    for lang, (_, ccs) in LANGS.items():
        for cc in ccs:
            country_lang.setdefault(cc, lang)
    country_lang["ca"] = "en"; country_lang["ch"] = "de"
    seen, out = set(), []
    for lang, (quota, ccs) in LANGS.items():
        queues = [[x for x in ranked.get(cc, [])] for cc in ccs]
        n = 0
        while n < quota and any(queues):
            for q in queues:
                while q:
                    x = q.pop(0)
                    r = feeds.get(x["feedUrl"])
                    if not r or not r[0]:
                        continue
                    flang = r[1] or country_lang.get(x.get("_cc", ""), lang)
                    if flang != lang:
                        continue
                    key = r[2].split("://", 1)[-1].rstrip("/").lower()
                    tkey = (clean(x.get("collectionName")).lower(), clean(x.get("artistName")).lower())
                    if key in seen or tkey in seen:
                        continue
                    seen.add(key); seen.add(tkey)
                    out.append((clean(x.get("collectionName")), clean(x.get("artistName")), lang, cat_of(x), r[2], img_of(x)))
                    n += 1
                    break
                if n >= quota:
                    break
        print(f"{lang}: {n} of {quota}", file=sys.stderr)

    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    with open(a.out, "w", encoding="utf-8", newline="\n") as f:
        f.write(f"#byos-podcasts\t1\t{datetime.date.today().isoformat()}\t{len(out)}\n")
        for row in out:
            if row[0] and row[4]:
                f.write("\t".join(row) + "\n")
    print(f"{a.out}: {len(out)} shows, {os.path.getsize(a.out)} bytes", file=sys.stderr)


if __name__ == "__main__":
    main()
