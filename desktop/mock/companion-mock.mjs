// The companion commands of the fake byos-cli (docs/COMPANION_SYNC.md): settings backup/restore,
// AutoEq, EQ curves and the Spotify import, all made up and offline. The fake HiBy "taps Apply"
// after BYOS_MOCK_CONFIRM_MS (default 900); BYOS_MOCK_SCENARIO=companion_declined makes it say
// "Not now". The fake Spotify account is "Ana"; its sign-in finishes by itself (no browser).

import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import path from 'node:path';

const SECTIONS = ['home', 'widgets', 'control_center', 'gestures', 'keyboard', 'interface', 'power', 'sound', 'peq_presets', 'mseb_presets'];
const AUTOEQ = [
  ['Sennheiser HD 650', 'oratory1990', ''], ['Sennheiser HD 650', 'crinacle', 'GRAS 43AG-7'], ['Sennheiser HD 600', 'oratory1990', ''],
  ['Sennheiser HD 660 S', 'oratory1990', ''], ['Moondrop Aria', 'crinacle', '711'], ['Moondrop Blessing 2', 'crinacle', '711'],
  ['Sony WH-1000XM4', 'oratory1990', ''], ['Apple AirPods Pro 2', 'Rtings', ''], ['Soundcore Life Q30', 'Rtings', ''],
  ['Beyerdynamic DT 770 Pro 80 Ohm', 'oratory1990', ''], ['HiFiMAN Sundara', 'oratory1990', ''], ['Truthear Zero', 'crinacle', '711'],
];
const CURVE = [[20, 6.6], [32, 6.4], [50, 5.9], [80, 4.4], [125, 1.8], [200, 0.1], [315, -0.6], [500, -0.4], [800, -0.2], [1250, -0.6],
  [2000, 0.6], [3150, -1.4], [5000, -0.8], [8000, 3.9], [12500, 1.2], [16000, -0.6], [20000, -1.9]];
const PLAYLISTS = [
  { id: 'liked', name: 'Liked Songs', owner: 'Ana', tracks: 412, own: true },
  { id: '3cEYpjA9oz9GiPac4AsH4n', name: 'Road Trip', owner: 'Ana', tracks: 58, own: true },
  { id: '1h0CEZCm6IbFTbxThn6Xcs', name: 'Sunday Jazz', owner: 'Ana', tracks: 37, own: true },
  { id: '6UeSakyzhiEt4NB3UAd6NQ', name: 'Running 170 BPM', owner: 'Ana', tracks: 92, own: true },
  { id: '37i9dQZF1DX0XUsuxWHRQd', name: 'RapCaviar', owner: 'Spotify', tracks: 50, own: false },
];

export function installCompanion(commands, ctx) {
  const { opts, emit, Fail, tick, connect, requireSd, SCENARIO, configDir, cachePath } = ctx;
  const confirmMs = Number(process.env.BYOS_MOCK_CONFIRM_MS || 900);
  const spFile = () => path.join(configDir(), 'spotify-mock.json');
  const sp = () => { try { return JSON.parse(readFileSync(spFile(), 'utf8')); } catch { return {}; } };
  const spSave = (m) => { mkdirSync(configDir(), { recursive: true }); writeFileSync(spFile(), JSON.stringify(m)); };
  const summary = (ids) => ids.map((id) => ({ id, title: id, count: 1, detail: id === 'peq_presets' ? 'HD 650' : '', sensitive: false }));

  async function deviceAnswer(id) {
    emit('prompt_device', { message: 'Confirm on the HiBy', id });
    for (let s = 0; s * 300 < confirmMs; s++) { emit('progress', { op: 'device_confirm', done: s, total: 120, unit: 'seconds' }); await tick(300); }
    return SCENARIO === 'companion_declined' ? 'declined' : 'applied';
  }

  // ByOS backups (BackupCommands.kt): a made-up ByOS/backup folder kept in the mock's config
  const bkFile = () => path.join(configDir(), 'backups-mock.json');
  const bkList = () => { try { return JSON.parse(readFileSync(bkFile(), 'utf8')); } catch {
    return [
      { name: 'byos-backup-20261215-1042.tar', size: 331264, origin: 'user', stamp: '20261215-1042', created: '2026-12-15T09:42:00Z', version: 'ByOS 1.2.0', secrets: false, valid: true },
      { name: 'byos-backup-auto-20261208-2100.tar', size: 327680, origin: 'automatic', stamp: '20261208-2100', created: '2026-12-08T20:00:00Z', version: 'ByOS 1.1.1', secrets: false, valid: true },
    ];
  } };
  const bkSave = (l) => { mkdirSync(configDir(), { recursive: true }); writeFileSync(bkFile(), JSON.stringify(l)); };
  const BK_CONTENTS = { home: 3, sound: 2, filters: 4, music_sources: 2, radio: 1, podcasts: 2, store: 1, headphones: 1, history: 2, wallpaper: 1 };
  const bkPull = (name) => {
    const file = path.join(opts.out || path.join(configDir(), 'backups'), name);
    mkdirSync(path.dirname(file), { recursive: true });
    writeFileSync(file, 'mock backup');
    return { file: file.replace(/\\/g, '/'), bytes: 331264, created: '2026-12-15T09:42:00Z', version: 'ByOS 1.2.0', model: 'HiBy R3 II', secrets: false, files: 24, contents: BK_CONTENTS };
  };
  Object.assign(commands, {
    async 'backup-list'() { connect(); requireSd(); await tick(200); return { dir: 'ByOS/backup', backups: bkList() }; },
    async 'backup-create'() {
      connect(); requireSd();
      emit('notice', { kind: 'device', message: 'The HiBy is making a backup' });
      await tick(700);
      const d = new Date(); const p2 = (n) => String(n).padStart(2, '0');
      const stamp = `${d.getFullYear()}${p2(d.getMonth() + 1)}${p2(d.getDate())}-${p2(d.getHours())}${p2(d.getMinutes())}`;
      const name = `byos-backup-${stamp}.tar`;
      bkSave([{ name, size: 331264, origin: 'user', stamp, created: d.toISOString(), version: 'ByOS 1.2.0', secrets: false, valid: true }, ...bkList().filter((b) => b.name !== name)]);
      const res = { name, size: 331264, path: `ByOS/backup/${name}` };
      return opts.pull ? { ...res, ...bkPull(name) } : res;
    },
    async 'backup-pull'(args) { connect(); await tick(400); if (!bkList().some((b) => b.name === args[0])) throw new Fail('not_found', `ByOS/backup/${args[0]} is not on the HiBy`); return { name: args[0], ...bkPull(args[0]) }; },
    async 'backup-show'(args) {
      const text = readFileSync(args[0], 'utf8');
      if (!text.startsWith('mock backup')) throw new Fail('invalid', `${path.basename(args[0])} is not a usable ByOS backup: not a ByOS backup`);
      return { file: args[0], created: '2026-12-15T09:42:00Z', version: 'ByOS 1.2.0', model: 'HiBy R3 II', secrets: false, files: 24, bytes: 331264, contents: BK_CONTENTS };
    },
    async 'backup-push'(args) {
      connect(); requireSd();
      const text = readFileSync(args[0], 'utf8');
      if (!text.startsWith('mock backup')) throw new Fail('invalid', `${path.basename(args[0])} is not a usable ByOS backup: damaged archive`);
      await tick(500);
      const name = 'byos-backup-20261201-0915.tar';
      bkSave([...bkList().filter((b) => b.name !== name), { name, size: 320000, origin: 'user', stamp: '20261201-0915', created: '2026-12-01T08:15:00Z', version: 'ByOS 1.1.1', secrets: false, valid: true }]);
      const res = { name, path: `ByOS/backup/${name}`, contents: BK_CONTENTS };
      return opts.restore ? { ...res, id: 'm9', state: await deviceAnswer('m9') } : res;
    },
    async 'backup-restore'(args) { connect(); requireSd(); return { id: 'm8', name: args[0], state: await deviceAnswer('m8') }; },
    async 'backup-delete'(args) { connect(); bkSave(bkList().filter((b) => b.name !== args[0])); return { name: args[0], deleted: true }; },
    async 'settings-backup'() {
      connect(); requireSd();
      emit('notice', { kind: 'device', message: 'The HiBy is preparing its settings' });
      await tick(600);
      const file = opts.out || path.join(configDir(), 'backups', 'HiBy.byos-settings');
      mkdirSync(path.dirname(file), { recursive: true });
      writeFileSync(file, '#BYOS-SETTINGS 1\n@meta from HiBy R3 II\n@section control_center\ncc v2 npwide airplane noise bt\n@section sound\ngain 1\n');
      return { file: file.replace(/\\/g, '/'), sections: summary(SECTIONS.slice(0, 9)), bytes: 4096 };
    },
    async 'settings-show'(args) {
      const text = readFileSync(args[0], 'utf8');
      if (!text.startsWith('#BYOS-SETTINGS')) throw new Fail('invalid', 'not a ByOS settings file');
      const ids = [...text.matchAll(/^@section (\S+)$/gm)].map((m) => m[1]);
      if (/^@file peq\//m.test(text)) ids.push('peq_presets');
      return { meta: { from: 'HiBy R3 II' }, sections: summary(SECTIONS.filter((s) => ids.includes(s))) };
    },
    async 'settings-restore'() {
      connect(); requireSd();
      const state = await deviceAnswer('m1');
      return { id: 'm1', sections: summary((opts.sections ?? '').split(',').filter(Boolean)), state, detail: [] };
    },
    async 'autoeq-search'(args) {
      await tick(250);
      const q = args.join(' ').toLowerCase().replace(/[^a-z0-9]+/g, '');
      const r = AUTOEQ.filter(([n]) => n.toLowerCase().replace(/[^a-z0-9]+/g, '').includes(q));
      for (const [name, source, rig] of r) emit('entry', { name, path: `./${source}/over-ear/${encodeURIComponent(name)}`, source, rig });
      return { count: r.length, index_size: 8854 };
    },
    async 'autoeq-get'(args) {
      const e = AUTOEQ.find(([n, s]) => args[0] === `./${s}/over-ear/${encodeURIComponent(n)}`);
      if (!e) throw new Fail('not_found', 'no AutoEq profile there');
      await tick(300);
      const title = `${e[0]} (${e[1]})`;
      const res = { name: e[0], source: e[1], title, preamp: -6.1, filters: 10, curve: CURVE, text: 'Preamp: -6.1 dB\n' };
      if (opts.send) { connect(); res.send = { id: 'm2', state: await deviceAnswer('m2'), sections: summary(['peq_presets']) }; }
      return res;
    },
    async 'audio-send'() {
      connect();
      return { id: 'm3', sections: summary(['sound']), state: await deviceAnswer('m3') };
    },
    async 'spotify-client-id'(args) {
      const m = sp();
      if (opts.clear) { delete m.client_id; delete m.signed_in; } else if (args[0]) { m.client_id = args[0]; delete m.signed_in; }
      spSave(m);
      return { client_id: m.client_id ?? null, source: m.client_id ? 'user' : null, builtin: false, redirect_uri: 'http://127.0.0.1:43821/callback' };
    },
    async 'spotify-status'() {
      const m = sp();
      return { client_source: m.client_id ? 'user' : null, builtin: false, signed_in: !!m.signed_in, account: m.signed_in ? { id: 'ana', name: 'Ana', product: 'premium' } : null };
    },
    async 'spotify-login'() {
      const m = sp();
      if (!m.client_id) throw new Fail('spotify_setup', 'Add your Spotify Client ID first', undefined, { hint: 'setup' });
      emit('open_url', { url: 'http://127.0.0.1:43821/demo-authorize', redirect_uri: 'http://127.0.0.1:43821/callback', client_source: 'user' });
      for (let i = 0; i < 4; i++) { emit('progress', { op: 'spotify_browser', done: i, total: 300, unit: 'seconds' }); await tick(400); }
      m.signed_in = true; spSave(m);
      return { account: { id: 'ana', name: 'Ana', product: 'premium' }, client_source: 'user' };
    },
    async 'spotify-logout'() { const m = sp(); delete m.signed_in; spSave(m); return { signed_in: false }; },
    async 'spotify-playlists'() {
      if (!sp().signed_in) throw new Fail('spotify_login', 'Sign in with Spotify first', undefined, { hint: 'login' });
      await tick(300);
      const imp = sp().imported ?? {};
      for (const p of PLAYLISTS) emit('entry', { ...p, importable: p.own, ...(imp[p.id] ? { imported: imp[p.id] } : {}) });
      return { count: PLAYLISTS.length };
    },
    async 'spotify-match'(args) {
      connect();
      const tracks = [
        ['Bohemian Rhapsody - Remastered 2011', 'Queen', 'A Night at the Opera', 'matched', 0.97], ['Hotel California - 2013 Remaster', 'Eagles', 'Hotel California', 'matched', 0.95],
        ['Dreams - Live', 'Fleetwood Mac', 'The Dance', 'uncertain', 0.78], ['Wish You Were Here', 'Pink Floyd', 'Wish You Were Here', 'uncertain', 0.84],
        ['Some Song Not On The HiBy', 'Nobody', 'Nowhere', 'missing', 0.2], ['Africa', 'TOTO', 'Toto IV', 'matched', 0.99],
      ];
      for (let i = 0; i < tracks.length; i++) {
        const [name, artist, album, status, score] = tracks[i];
        emit('progress', { op: 'spotify_tracks', done: i + 1, total: tracks.length, unit: 'tracks' });
        await tick(60);
        emit('entry', { track: { id: `mock${i}track00`, name, artists: [artist], album, duration: 240000, pos: i }, status, score,
          path: status === 'matched' ? `Music/${artist}/${album}/${name}.flac` : null,
          candidates: status === 'uncertain' ? [{ path: `Music/${artist}/x/${name.replace(/ - .*/, '')}.flac`, title: name.replace(/ - .*/, ''), artist, album: 'Studio', duration: 240000, score }] : [] });
      }
      return { playlist: args[0], file: cachePath('spotify', 'match.json'), library: 412, matched: 3, uncertain: 2, missing: 1, total: 6 };
    },
    async 'spotify-import'(args) {
      connect(); requireSd();
      await tick(300);
      const m = sp(); (m.imported ??= {})[args[0]] = { name: opts.title, missing: 1 }; spSave(m);
      const csv = cachePath('spotify', `missing-${opts.title}.csv`);
      mkdirSync(path.dirname(csv), { recursive: true });
      if (!existsSync(csv)) writeFileSync(csv, 'position,title,artists,album,duration,isrc,spotify\r\n5,Some Song Not On The HiBy,Nobody,Nowhere,4:00,,\r\n');
      return { playlist: `Playlists/${opts.title}.m3u8`, tracks: 5, replaced: false, matched: 5, uncertain: 0, missing: 1, total: 6, missing_csv: csv.replace(/\\/g, '/') };
    },
    async 'spotify-export'(args) {
      await tick(200);
      const title = opts.title ?? 'Road Trip';
      const suffix = opts.which === 'missing' ? ' (missing)' : opts.which === 'present' ? ' (on the HiBy)' : ' (all)';
      const name = `${title}${suffix}.${opts.format === 'csv' ? 'csv' : 'm3u8'}`;
      if (opts['to-hiby']) { connect(); requireSd(); return { which: opts.which, format: opts.format, lines: 3, playlist: `Playlists/${name}` }; }
      const f = cachePath('spotify', name);
      mkdirSync(path.dirname(f), { recursive: true });
      writeFileSync(f, opts.format === 'csv' ? 'position,title,artist\r\n5,Some Song Not On The HiBy,Nobody\r\n' : '#EXTM3U\r\n');
      return { which: opts.which, format: opts.format, lines: 1, file: f.replace(/\\/g, '/'), playlist_id: args[0] };
    },
    async 'recs-build'() {
      connect();
      await tick(400);
      const mixes = [['daily-1', 'Daily Mix 1 · Rock', 'From your Rock: ABBA, Queen and more'], ['similar', 'Similar to Queen', 'Because you play Queen: ABBA, Eagles'],
        ['deep-cuts', 'Deep Cuts', 'Songs you have not played yet by Queen, ABBA'], ['decade', 'Your 70s', 'The decade you have most of']];
      for (const [id, title, reason] of mixes) emit('entry', { id, title, reason, tracks: 30, paths: [] });
      return { mixes: mixes.length, library: 400, plays: 0, date: '2026-12-15', ...(opts.push ? { pushed: mixes.map(([, t]) => `Playlists/ByOS · ${t}.m3u8`) } : {}) };
    },
    async 'spotify-send-token'() {
      connect();
      return { id: 'm4', sections: summary(['spotify']), state: await deviceAnswer('m4') };
    },
  });
}
