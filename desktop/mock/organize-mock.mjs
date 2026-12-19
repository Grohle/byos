// The ByOS app's Library, Organize and Send to HiBy commands of the fake byos-cli (media-ls,
// org-scan, org-fetch, org-apply: docs/BYOS_CLI.md, "Library, organize and send"). Made-up and
// offline, from the fake HiBy's library of library-fixture.mjs. Every name is invented.
//   BYOS_MOCK_SCENARIO=org_stale   org-apply: the HiBy's library changed meanwhile (E_DB_STALE)

import { createHash } from 'node:crypto';
import { existsSync, readFileSync, writeFileSync, renameSync } from 'node:fs';
import path from 'node:path';
import { coverPng, hibyIndex } from './library-fixture.mjs';

const key = (s) => createHash('sha1').update(s).digest('hex').slice(0, 16);
const DAY = 86400;

// Podcasts in Spanish, French and English, downloaded on the fake HiBy (invented shows).
const SHOWS = [
  ['Café con Ciencia', 'es', 6], ['Historias del Mediterráneo', 'es', 4], ['La Tertulia Digital', 'es', 0],
  ['Les Matins Sonores', 'fr', 3], ['Petites Histoires du Rail', 'fr', 2],
  ['The Long Signal', 'en', 5], ['Night Owls Radio', 'en', 3], ['Small Engines', 'en', 0],
];
const EP_WORDS = ['El origen', 'Los mares', 'Una cuestión', 'Le départ', 'La nuit', 'Episode', 'Interview', 'Special', 'Q&A', 'Part'];
const EBOOKS = [
  ['M. A. Holloway', 'The Lighthouse Keeper', 'EPUB'], ['Inés Carrera', 'Midnight in Valparaíso', 'EPUB'],
  ['Dana Whitfield', 'A Short History of Rivers', 'EPUB'], ['Théo Marchand', 'Le Jardin des Heures', 'EPUB'],
  ['', 'Notas del viaje', 'TXT'], ['Amara Nwosu', 'Letters from the Coast', 'PDF'], ['Lucía Prado', 'El Mapa de Sal', 'EPUB'],
];
const VIDEOS = [['Concerts', 'Live at the Glass Harbour', 'MP4'], ['Concerts', 'Aurora Fields — Session', 'MP4'],
  ['Clips', 'Neon Atlas - Orbit (video)', 'MKV'], ['Clips', 'Brass Meridian rehearsal', 'MP4'], ['Tutorials', 'ByOS tour', 'MP4']];

export function installOrganize(commands, ctx) {
  const { opts, emit, Fail, tick, connect, requireSd, SCENARIO, DEVICE_ID, cachePath } = ctx;
  const writeJson = (f, v) => { writeFileSync(`${f}.tmp`, `${JSON.stringify(v)}\n`); renameSync(`${f}.tmp`, f); };
  const STEP = SCENARIO === 'slow' ? 150 : 10;
  const dev = () => opts['device-id'] || DEVICE_ID;
  const readJson = (f, d) => { try { return JSON.parse(readFileSync(f, 'utf8')); } catch { return d; } };

  function content() {
    const now = Math.floor(Date.UTC(2026, 11, 14) / 1000);
    const podcasts = SHOWS.map(([show, lang, n], si) => {
      const episodes = [];
      for (let k = 0; k < n; k++) {
        const t = now - (k * 7 + si) * DAY;
        const date = new Date(t * 1000).toISOString().slice(0, 10);
        const title = `${EP_WORDS[(si + k) % EP_WORDS.length]} ${n - k}`;
        episodes.push({ path: `Podcasts/${show}/${date} ${title}.mp3`, title, date, size: 24e6 + k * 3e6 + si * 1e6, mtime: t, format: 'MP3' });
      }
      return { show, folder: `Podcasts/${show}`, subscribed: true, feed: `https://feeds.example.com/${key(show)}.xml`, lang,
        episodes, size: episodes.reduce((s, e) => s + e.size, 0) };
    });
    const idx = hibyIndex();
    const audiobooks = idx.books.map((b) => ({ name: b.name, path: b.path, files: b.tracks.length, size: b.size, mtime: now - 30 * DAY }));
    const ebooks = EBOOKS.map(([author, title, fmt], i) => ({
      path: `Books/${author ? `${author} - ` : ''}${title}.${fmt.toLowerCase()}`, title, author, format: fmt, size: 400000 + i * 230000, mtime: now - i * 9 * DAY }));
    const videos = VIDEOS.map(([folder, title, fmt], i) => ({
      path: `Video/${folder}/${title}.${fmt.toLowerCase()}`, title, folder: `Video/${folder}`, format: fmt, size: 180e6 + i * 95e6, mtime: now - i * 4 * DAY }));
    return { format: 1, device: dev(), time: now, podcasts, audiobooks, ebooks, videos };
  }

  // the organizer's findings on the fake library: a few artist spellings, albums without a
  // cover and songs without lyrics
  function scanDoc() {
    const idx = hibyIndex();
    const music = idx.tracks.filter((t) => !t.book);
    const counts = new Map();
    for (const t of music) counts.set(t.artist, (counts.get(t.artist) ?? 0) + 1);
    const n = (a) => counts.get(a) ?? 0;
    const artists = [
      { canonical: 'The Midnight Static', tracks: n('The Midnight Static') + 9, variants: [
        { name: 'Midnight Static', tracks: 7, pct: 100, reason: 'the', suggested: true },
        { name: 'THE MIDNIGHT STATIC', tracks: 2, pct: 100, reason: 'case', suggested: true }] },
      { canonical: 'Matteo Brandão', tracks: n('Matteo Brandão') + 5, variants: [
        { name: 'Matteo Brandao', tracks: 5, pct: 100, reason: 'accents', suggested: true }] },
      { canonical: 'Coral & Ash', tracks: n('Coral & Ash') + 4, variants: [
        { name: 'Coral and Ash', tracks: 3, pct: 100, reason: 'punctuation', suggested: true },
        { name: 'Coral & Ash feat. Rue Monsoon', tracks: 1, pct: 100, reason: 'featuring', suggested: false }] },
      { canonical: 'Clémence Duval', tracks: n('Clémence Duval') + 2, variants: [
        { name: 'Clemence Duvall', tracks: 2, pct: 93, reason: 'similar', suggested: false }] },
      { canonical: 'Kazu Mori Trio', tracks: n('Kazu Mori Trio') + 1, variants: [
        { name: 'Kazu Mori Trío', tracks: 1, pct: 100, reason: 'accents', suggested: true }] },
    ];
    const covers = idx.albums.filter((_, i) => i % 6 === 2).map((a) => {
      const first = idx.tracks[a.tracks[0]];
      const folder = first.path.slice(0, first.path.lastIndexOf('/'));
      return { key: key(folder), folder, album: a.title, artist: a.artist, tracks: a.tracks.length, sample: first.path };
    });
    const lyrics = music.filter((_, i) => i % 3 !== 0).map((t) => ({
      key: key(t.path), path: t.path, title: t.title, artist: t.artist, album: t.album, duration: t.duration }));
    const aliases = readJson(cachePath('organize', dev(), 'aliases.json'), { aliases: {} }).aliases ?? {};
    return { format: 1, device: dev(), time: Math.floor(Date.now() / 1000), revision: idx.revision, threshold: 88,
      artists: artists.filter((g) => !g.variants.every((v) => aliases[v.name])), aliases, covers, lyrics, tracks: music.length };
  }

  Object.assign(commands, {
    async 'media-ls'() {
      connect();
      requireSd();
      for (let i = 0; i <= 4; i++) { await tick(STEP * 4); emit('progress', { op: 'list', path: null, done: i, total: 4, unit: 'none' }); }
      const doc = content();
      const f = cachePath('content', DEVICE_ID, 'content.json');
      writeJson(f, doc);
      return { file: f, device: DEVICE_ID, podcasts: doc.podcasts.length, episodes: doc.podcasts.reduce((s, p) => s + p.episodes.length, 0),
        audiobooks: doc.audiobooks.length, ebooks: doc.ebooks.length, videos: doc.videos.length };
    },

    async 'org-scan'() {
      if (!opts['device-id']) connect();
      await tick(STEP * 6);
      const doc = scanDoc();
      const f = cachePath('organize', dev(), 'scan.json');
      writeJson(f, doc);
      return { file: f, device: dev(), artist_groups: doc.artists.length, artist_variants: doc.artists.reduce((s, g) => s + g.variants.length, 0),
        covers_missing: doc.covers.length, lyrics_missing: doc.lyrics.length, aliases: Object.keys(doc.aliases).length, tracks: doc.tracks };
    },

    async 'org-fetch'() {
      const kind = opts.kind;
      if (kind !== 'covers' && kind !== 'lyrics') throw new Fail('usage', '--kind is covers or lyrics');
      const scan = readJson(cachePath('organize', dev(), 'scan.json'), null);
      if (!scan) throw new Fail('usage', 'run org-scan first', undefined, { hint: 'org-scan' });
      const wanted = opts.items ? new Set(readJson(opts.items, [])) : null;
      const items = scan[kind].filter((i) => !wanted || wanted.has(i.key)).slice(0, Number(opts.max || 500));
      const foundF = cachePath('organize', dev(), `found-${kind}.json`);
      const found = readJson(foundF, {});
      let ok = 0;
      for (const [i, it] of items.entries()) {
        await tick(STEP * 3);
        emit('progress', { op: `fetch_${kind}`, path: it.folder ?? it.path, done: i, total: items.length, unit: 'items' });
        const hit = createHash('sha1').update(it.key).digest()[0] % 7 !== 0; // about 6 in 7 found
        let e;
        if (!hit) e = { key: it.key, status: 'not_found' };
        else if (kind === 'covers') {
          writeFileSync(cachePath('organize', dev(), 'found', 'covers', `${it.key}.jpg`), coverPng(`${it.artist}/${it.album}/found`, 256).png);
          e = { key: it.key, status: 'found', source: it.key.charCodeAt(0) % 2 ? 'itunes' : 'coverartarchive', size: 48211, png: true };
        } else {
          const synced = it.key.charCodeAt(1) % 3 !== 0;
          const text = `[ar:${it.artist}]\n[ti:${it.title}]\n[by:ByOS · LRCLIB]\n${synced ? '[00:12.40]' : ''}${it.title}, all night\n${synced ? '[00:16.10]' : ''}under the ${it.album.toLowerCase()}\n`;
          writeFileSync(cachePath('organize', dev(), 'found', 'lyrics', `${it.key}.lrc`), text);
          e = { key: it.key, status: 'found', source: 'lrclib', synced, preview: `${it.title}, all night / under the ${it.album.toLowerCase()}` };
        }
        if (e.status === 'found') ok++;
        found[it.key] = e;
        emit('entry', { kind, ...e });
      }
      writeJson(foundF, found);
      return { kind, device: dev(), asked: items.length, found: ok, not_found: items.length - ok, file: foundF };
    },

    async 'org-apply'() {
      connect();
      requireSd();
      const plan = readJson(opts.plan, null);
      if (!plan) throw new Fail('usage', 'org-apply needs --plan FILE');
      const covers = plan.covers ?? []; const lyrics = plan.lyrics ?? [];
      const total = covers.length + lyrics.length;
      for (let i = 0; i <= total; i += Math.max(1, Math.ceil(total / 12))) {
        await tick(STEP * 3);
        emit('progress', { op: 'put_sidecars', path: null, done: Math.min(i, total), total, unit: 'items' });
      }
      const aF = cachePath('organize', dev(), 'aliases.json');
      const aliases = { ...(readJson(aF, { aliases: {} }).aliases ?? {}), ...(plan.aliases ?? {}) };
      writeJson(aF, { format: 1, aliases, time: Math.floor(Date.now() / 1000) });
      if (plan.rebuild === false) return { device: dev(), covers_put: covers.length, lyrics_put: lyrics.length, aliases: Object.keys(aliases).length, failures: [], staged: false };
      emit('progress', { op: 'db_pull', path: null, done: 0, total: 0, unit: 'none' });
      for (let i = 1; i <= 5; i++) { await tick(STEP * 3); emit('progress', { op: 'db_pull', path: null, done: i * 434995, total: 2174976, unit: 'bytes' }); }
      for (let i = 0; i <= 4; i++) { await tick(STEP * 2); emit('progress', { op: 'refresh', path: null, done: i * 100, total: 400, unit: 'items' }); }
      for (let i = 1; i <= 5; i++) { await tick(STEP * 3); emit('progress', { op: 'put', path: 'staged.db', done: i * 434995, total: 2174976, unit: 'bytes' }); }
      emit('progress', { op: 'db_stage', path: 'staged.db', done: 0, total: 0, unit: 'none' });
      await tick(STEP * 4);
      if (SCENARIO === 'org_stale') {
        throw new Fail('remote', 'The library changed on the HiBy meanwhile (a scan?); try again when it is done', { code: 45, name: 'E_DB_STALE' });
      }
      const backup = cachePath('organize', dev(), 'backup', 'usrlocal_media-2026-12-15T22-30-00.db');
      if (!existsSync(backup)) writeFileSync(backup, 'mock');
      return { device: dev(), covers_put: covers.length, lyrics_put: lyrics.length, aliases: Object.keys(aliases).length, failures: [],
        staged: true, sha256: 'cd'.repeat(32), backup: path.normalize(backup),
        refresh: { tracks: 400, artists_renamed: Object.keys(plan.aliases ?? {}).length * 4, covers_set: covers.length * 9, lyrics_set: lyrics.length, artists: 18 },
        restart_needed: true, message: 'Restart the HiBy to use the new library' };
    },
  });
}
