#!/usr/bin/env python3
"""ui_apps.py OUT_DIR [SONGS] - the files of the simulated player for tests/ui_apps.sh: a music library of SONGS songs, books, audiobooks,
a service of online music and the answers of the network (sim/net, given by tests/ui_apps.c instead of hibynet). Every name is invented."""
import json, math, os, random, shutil, struct, sys
out, songs = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 400
repo = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'); rnd = random.Random(7)
SD, MOD, NET = 'usr/data/mnt/sd_0/', 'usr/data/hibymod/', 'sim/net/'
def put(name, o):
    p = os.path.join(out, name); os.makedirs(os.path.dirname(p), exist_ok=True)
    if not isinstance(o, (str, bytes)): o = json.dumps(o, ensure_ascii=False)
    with open(p, 'wb') as f: f.write(o if isinstance(o, bytes) else o.encode())
shutil.rmtree(out, ignore_errors=True)
A = 'Quiet Paper Northern Small Hollow Glass Second Distant Amber Early Wooden Silver Copper Slow Hidden Open Blue Winter'.split()
B = 'Harbour Lanterns Orchard Letters Clocks Rivers Garden Stations Fields Windows Bridges Seasons Signals Engines Echoes Maps Tides Towers'.split()
W1, W2 = 'Ana Iris Tomas Nora Leo Clara Hugo Mara Oscar Lena'.split(), 'Varga Lindt Moreau Costa Brandt Silva Novak Ferrer Hale Quist'.split()
def title(i): return A[i * 7 % 18] + ' ' + B[(i * 5 + i // 18) % 18]
def who(i): return W1[i * 3 % 10] + ' ' + W2[(i * 7 + i // 10) % 10]
TXT = 'The road went on between the trees and nobody in the village could say where it ended. She had walked it as a child, and once more in the winter of the long snow, when the river stood still and the bridge was only a white line. '

# the home, with the two installed apps on its first page
put(MOD + 'shell/launcher.conf', 'layout 2\norder 3\nicon 56\ncols 4\nwall -\ndock books nowplaying music\npage settings files radio appstore tidal qobuz gutenberg freemusic dac podcasts x.org.example.onlinemusic x.org.example.plain\n')
def app(name, title, more): put(MOD + 'apps/org.example.%s/manifest.ini' % name, 'id=org.example.%s\nversion=1.0.0\nmin_hibymod=0.2.0\nname=%s\ndescription=For the simulator\nexec=bin/app\narch=mipsel-hf\ninput=touch\nstop_player=0\nram_kb=2000\nauthor=test\n%s' % (name, title, more)); put(MOD + 'apps/org.example.%s/bin/app' % name, '#!/bin/sh\nexit 2\n')
app('onlinemusic', 'Test Music', 'category=music\nprovides=onlinemusic\n'); app('plain', 'Test App', 'category=tools\n')
put(MOD + 'appdata/org.example.onlinemusic/config', 'url=http://relay.example:8765\nmode=relay\n')
put('dev/null', ''); put('dev/uinput', ''); os.makedirs(os.path.join(out, 'sys/class/input/input9/event9'))      # (/dev/null: the helpers get it as input and output)

# Music's library as the shell keeps it: hibymix cannot run here, so the database is a link to nothing ("0 0" in the header)
os.makedirs(os.path.join(out, 'usr/data')) if not os.path.isdir(os.path.join(out, 'usr/data')) else 0; os.symlink('/nonexistent', os.path.join(out, 'usr/data/usrlocal_media.db'))
def fnv(s):
    v = 0
    for c in s.encode(): v = ((v ^ c) * 16777619) & 0xffffffff
    return v
def raw(seed, s):                                    # a cover: two colours and a disc
    r = random.Random(seed); a = [r.randint(30, 230) for _ in range(3)]; b = [r.randint(10, 200) for _ in range(3)]
    ca, sa, cx, cy, rr = math.cos(seed), math.sin(seed), r.uniform(.3, .7), r.uniform(.3, .7), r.uniform(.15, .35); o = bytearray()
    for y in range(s):
        for x in range(s):
            u, v = x / s, y / s; k = min(1, max(0, (u * ca + v * sa) * .5 + .5)); c = [int(p * (1 - k) + q * k) for p, q in zip(a, b)]
            if (u - cx) ** 2 + (v - cy) ** 2 < rr * rr: c = [255 - i // 2 for i in c]
            o += struct.pack('<H', (c[0] >> 3) << 11 | (c[1] >> 2) << 5 | c[2] >> 3)
    return bytes(o)
L, n, alb = [], 0, 0
while n < songs:
    art, year, gen = title(rnd.randrange(324)), rnd.randint(1968, 2026), rnd.choice('Ambient Classical Electronic Folk Jazz Pop Rock Soul'.split())
    for _ in range(rnd.choice([1, 1, 2, 3])):
        if n >= songs: break
        t = title(rnd.randrange(324)); k = min(rnd.choice([4, 8, 10, 11, 12, 14]), songs - n); d = 'Music/%s/%s %d' % (art, t, alb)
        L.append('A\t%s\t%s\t%d\t0\t%d\t%s' % (t, art, year, 1700000000 + rnd.randint(0, 50000000), gen))
        for i in range(k): L.append('T\t%d\t1\t%d\t%d\t%s\t%s\ta:\\%s\\%02d.flac' % (alb, i + 1, rnd.randint(95, 420), title(rnd.randrange(324)), art, d.replace('/', '\\'), i + 1))
        if alb < 50:
            for c, s in (('m', 140), ('s', 48)) + ((('b', 232),) if alb < 4 else ()): put(SD + 'ByOS/cache/music/%08x_%s.raw' % (fnv('/' + SD + d), c), raw(alb + 1, s))
        n += k; alb += 1
b = ('\n'.join(L) + '\n').encode(); put(SD + 'ByOS/cache/music/lib.tsv', b'#mulib2 0 0 %d\n' % len(b) + b)

# books and audiobooks (some with every chapter on the card, some with half of them)
for i in range(11): put(SD + 'Books/%s.txt' % title(i), ''.join('CHAPTER %d\n\n' % (c + 1) + ''.join(TXT * (1 + (p + c) % 3) + '\n\n' for p in range(14)) for c in range(3 + i % 4)))
for i in range(9):
    d, n = SD + 'Audiobooks/%s - The %s/' % (who(i), title(i + 20)), 6 + i * 4
    put(d + 'book.json', dict(format='hibyos-audiobook-1', source='librivox', id='test_book_%02d' % i, title='The ' + title(i + 20), author=who(i), language='English', runtime='05:10:00', description='A book that does not exist. ' + TXT * (1 + i % 3),
        sections=[dict(title='Chapter %02d - %s' % (k + 1, title(k + i)), file='%02d - chapter.mp3' % (k + 1), remote='c%02d_64kb.mp3' % (k + 1), size=4000000 + k * 1000, duration=900 + 37 * k) for k in range(n)]))
    for k in range(n if i % 2 == 0 else n // 2): put(d + '%02d - chapter.mp3' % (k + 1), bytes(64))

# lyrics of the song that is playing (tests/ui_sim.c) and what a search for them, or for covers, finds
verse = [' '.join(TXT.split()[(k * 11) % 40:][:3 + k * 5 % 7]).strip('.,').capitalize() for k in range(48)]
lrc = ''.join('[%02d:%05.2f]%s\n' % (k * 5.2 // 60, k * 5.2 % 60, v) for k, v in enumerate(verse, 1))
put(SD + 'Music/Kimiko Ishizaka/Open Goldberg Variations/01 Aria.lrc', lrc); put(NET + 'lyrics.lrc', lrc); put(NET + 'lyrics.txt', '\n'.join(verse) + '\n')
put(NET + 'lyrics.tsv', ''.join('%s%d\t%s\tAria\t%s\t%d\t%d\t%s\n' % ('txt' if k % 4 == 3 else 'id', 100 + k, who(k), title(k), 405 + k * 7 % 20, k % 4 != 3, verse[k]) for k in range(14)))
put(NET + 'covers.tsv', ''.join('%s\thttp://sim.example/cover%d.jpg\t%s\t%s\t%d\n' % (['Deezer', 'iTunes', 'MusicBrainz'][k % 3], k, who(k), title(k), 1990 + k) for k in range(9)))

rules = []
def ans(part, name, o=None):                         # an address that has "part" in it -> the file "name"
    rules.append(part + '\t' + name)
    if o is not None: put(NET + name, o)
# Vinyl: searches in pages of 50, an album of 40 songs in three formats. Audiobooks: another search of the same place
ans('librivoxaudio', 'ab.json', dict(response=dict(numFound=80, start=0, docs=[dict(identifier='test_book_%d_librivox' % i, title=title(i + 50), creator=who(i + 9), runtime='%d:%02d:11' % (2 + i % 9, i * 7 % 60), language='eng') for i in range(40)])))
fmt = [(['Flac', 'VBR MP3', 'Ogg Vorbis']), (['24bit Flac', 'VBR MP3']), (['320Kbps MP3'])]
def ia(a): return dict(response=dict(numFound=1234, start=a, docs=[dict(identifier='test-item-%04d' % i, title=title(i) + (' (live at the old theatre, second night)' if i % 9 == 4 else ''), creator=who(i), date='%d-05-01T00:00:00Z' % (1978 + i % 45), downloads=900000 // (i + 1),
    format=fmt[i % 3], item_size=300000000 + i * 1234567, licenseurl='http://creativecommons.org/licenses/by-nc/3.0/', collection=['netlabels']) for i in range(a, a + 50)]))
fl = [dict(name='cover.jpg', source='original', format='JPEG', size='54321')]
for t in range(1, 41):
    b = '%02d %s' % (t, title(t + 30)); c = dict(title=title(t + 30), track=str(t), length=str(180 + t * 7 % 200), creator=who(4), album=title(0))
    fl += [dict(c, name=b + '.flac', source='original', format='24bit Flac', size=str(30000000 + t)), dict(c, name=b + '.mp3', source='derivative', original=b + '.flac', format='VBR MP3', size=str(6000000 + t))]
ans('/files', 'ia_files.json', dict(result=fl))
ans('archive.org/metadata/', 'ia_meta.json', dict(result=dict(identifier='test-item-0000', mediatype='audio', collection=['netlabels'], title=title(0), creator=who(0), date='1998-05-01', licenseurl='http://creativecommons.org/licenses/by-nc/3.0/', description=TXT * 3)))
ans('&page=3&', 'ia3.json', ia(100)); ans('&page=2&', 'ia2.json', ia(50)); ans('advancedsearch.php', 'ia1.json', ia(0))
# Radio: countries, and stations in pages of 60
CC = 'AR AT AU BE BR CA CH CL CO CZ DE DK EE ES FI FR GB GR HR HU IE IN IS IT JP KR LT LU LV MX NL NO NZ PE PL PT RO RS SE SI SK TR UA US UY ZA'.split()
ans('/json/countries', 'countries.json', [dict(name='Country of ' + c, iso_3166_1=c, stationcount=5000 - 90 * k) for k, c in enumerate(CC)])
def st(a): return [dict(stationuuid='00000000-0000-0000-0000-%012d' % i, name=title(i) + ' FM', url='http://radio.example/%d.mp3' % i, url_resolved='http://radio.example/%d.mp3' % i, tags='jazz,talk,night music', countrycode=CC[i * 7 % len(CC)], codec='AAC' if i % 3 == 0 else 'MP3', bitrate=[64, 128, 192, 320][i % 4], hls=0) for i in range(a, a + 60)]
ans('offset=120', 'st2.json', st(120)); ans('offset=60', 'st1.json', st(60)); ans('/json/stations/', 'st0.json', st(0))
# Podcasts: a directory of 40, a show with 120 episodes
ans('feature/podcast', 'shows.json'); ans('search/podcast', 'shows.json', dict(status=1, data=[dict(title=title(i + 11) + ' Talks', id=i, xmlURL='https://feeds.example/%d.xml' % i, imgURL='https://img.example/%d.jpg' % i, smallImageURL='https://img.example/s%d.jpg' % i, author=who(i + 3), language='es', episode_count=20 + i) for i in range(40)]))
ans('feeds.', 'feed.xml', '<?xml version="1.0" encoding="UTF-8"?>\n<rss version="2.0" xmlns:itunes="http://www.itunes.com/dtds/podcast-1.0.dtd"><channel><title>Blue Lantern Talks</title><link>https://example.org</link><language>es</language><description>' + TXT + '</description><itunes:author>Nora Quist</itunes:author><itunes:image href="https://img.example/show.jpg"/>\n' +
    '\n'.join('<item><title>%d. %s</title><guid>ep-%d</guid><pubDate>%02d %s %d 08:00:00 GMT</pubDate><itunes:duration>%d</itunes:duration><description>%s</description><enclosure url="https://cdn.example/%d.mp3" length="%d" type="audio/mpeg"/></item>' % (e, title(e + 5), e, 1 + e % 28,
    'Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec'.split()[e // 4 % 12], 2023 + e // 48, 1500 + e * 13, TXT, e, 20000000 + e) for e in range(120, 0, -1)) + '\n</channel></rss>\n')
# the store: 24 apps with the icons of the real one
ic = sorted(f for f in os.listdir(os.path.join(repo, 'repo/icons')) if f.endswith('.png'))
for f in ic: ans('icons/' + f, f, open(os.path.join(repo, 'repo/icons', f), 'rb').read())
ans('repo/index.json', 'store.json', dict(format=1, name=dict(en='ByOS'), homepage='https://example.org', apps=[dict(id='org.example.app%02d' % i, version='1.%d.0' % i, min_hibymod='0.1.0', name=dict(en=title(i + 21)), desc=dict(en='An app for the simulator, with a description that takes two long lines'), author=who(i),
    category=['internet', 'music', 'games', 'tools'][i % 4], ram_kb=3000 + i * 100, featured=i < 5, size=1000000 + i * 54321, icon='icons/' + ic[i % len(ic)], hpk='pkg/%d.hpk' % i, sha256='%064x' % i) for i in range(24)]))
# Explore: the books of the public domain, 25 in a page
def opds(p): return '<?xml version="1.0" encoding="utf-8"?>\n<feed xmlns="http://www.w3.org/2005/Atom"><title>Books</title>\n<link rel="next" type="application/atom+xml;profile=opds-catalog" href="/ebooks/search.opds/?start_index=%d"/>\n' % (p * 25 + 26) + ''.join('<entry><id>https://www.gutenberg.org/ebooks/%d.opds</id><title>%s</title><content type="text">%s</content><link type="application/atom+xml;profile=opds-catalog" rel="subsection" href="/ebooks/%d.opds"/></entry>\n' % (90000 + k, title(k + 3), who(k), 90000 + k) for k in range(p * 25, p * 25 + 25)) + '</feed>\n'
ans('start_index=51', 'gut2.xml', opds(2)); ans('start_index=26', 'gut1.xml', opds(1)); ans('search.opds', 'gut0.xml', opds(0))
# the service of online music: its pages as the relay of a provider speaks them
def it(k, i): return '\t'.join([k, '%s%05d' % (k[:3], i), title(i) + ('' if i % 6 else ' and the very long name of a thing'), who(i), str(150 + i * 13 % 240) if k == 'song' else '0', 'https://img.example/ym%d.jpg' % i, title(i + 9) if k == 'song' else str(1970 + i % 50) if k == 'album' else str(20 + i) if k == 'playlist' else ''])
def many(k, a, n): return '\n'.join(it(k[j % len(k)], a + j) for j in range(n)) + '\n'
ans('8765/home', 'home.tsv', '#S\tHeard Today\n' + many(['album', 'playlist', 'artist'], 0, 6) + '#S\tMixes for You\n' + many(['song'], 20, 6) + '#S\tNew Albums\n' + many(['album'], 40, 9) + '#S\tQuiet Evenings\n' + many(['playlist'], 60, 6))
for k in ('song', 'album', 'artist', 'playlist'): ans('type=%ss' % k, k + '.tsv', many([k], 100, 40))
ans('8765/artist/', 'p_artist.tsv', '#T\tartist\tart00002\tNora Costa\t12 K\t\thttps://img.example/ym2.jpg\n' + many(['song'], 300, 8) + many(['album'], 320, 8))
ans('8765/album/', 'p_album.tsv', '#T\talbum\talb00000\t%s\t%s\t1998\thttps://img.example/ym0.jpg\n' % (title(0), who(0)) + many(['song'], 200, 24)); ans('8765/playlist/', 'p_album.tsv')
put(NET + 'rules', '\n'.join(rules) + '\n')
print('%s: %d albums, %d songs, %d answers' % (out, alb, songs, len(rules)))
