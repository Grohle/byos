// The ByOS app's Library, Playlists, Organize and Send pages (hub.js), and the remembered HiBy
// ("ByOS link", device-pick.mjs): arguments, files, the fake CLI's flows and the decisions.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdtempSync, readFileSync, existsSync } from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { buildArgs, MOCK_CLI, UsageError } from '../lib/cli.mjs';
import { checkChanges, organizeFile } from '../lib/media-store.mjs';
import { linkChange, mergeDevices, pickSelected } from '../lib/device-pick.mjs';

const ID = '0123456789abcdef';
const abs = path.resolve(os.tmpdir(), 'plan.json');

test('library, organize and send arguments are checked', () => {
  assert.deepEqual(buildArgs('media-ls', { device: 'usb' }), ['--device', 'usb', 'media-ls']);
  assert.deepEqual(buildArgs('org-scan', { deviceId: ID, threshold: 90 }), ['org-scan', '--device-id', ID, '--threshold', '90']);
  assert.throws(() => buildArgs('org-scan', { threshold: 10 }), UsageError);
  assert.deepEqual(buildArgs('org-fetch', { kind: 'lyrics', deviceId: ID, items: abs, max: 50 }),
    ['org-fetch', '--kind', 'lyrics', '--device-id', ID, '--items', abs, '--max', '50']);
  assert.throws(() => buildArgs('org-fetch', { kind: 'exe' }), UsageError);
  assert.throws(() => buildArgs('org-fetch', { kind: 'covers', items: 'relative.json' }), UsageError);
  assert.deepEqual(buildArgs('org-apply', { device: `wifi:${ID}`, plan: abs, deviceId: ID }),
    ['--device', `wifi:${ID}`, 'org-apply', '--plan', abs, '--device-id', ID]);
  assert.throws(() => buildArgs('org-apply', { plan: 'x.json' }), UsageError);
  assert.deepEqual(buildArgs('devices', { wait: 1500, noStart: true }), ['devices', '--wait', '1500', '--no-start']);
});

test('the page names the changes, never a file; only known files are served', () => {
  const c = checkChanges({ aliases: { ACDC: 'AC/DC', Same: 'Same' }, covers: ['00112233aabbccdd', '00112233aabbccdd'], lyrics: [] });
  assert.deepEqual(c, { aliases: { ACDC: 'AC/DC' }, covers: ['00112233aabbccdd'], lyrics: [], rebuild: true });
  assert.equal(checkChanges({ rebuild: false }).rebuild, false);
  assert.throws(() => checkChanges({ covers: ['../../etc/passwd'] }), UsageError);
  assert.throws(() => checkChanges({ aliases: { a: '' } }), UsageError);
  assert.throws(() => checkChanges({ aliases: { a: 'b\u0000' } }), UsageError);
  assert.throws(() => checkChanges([]), UsageError);
  const cache = path.resolve(os.tmpdir(), 'cache');
  assert.equal(organizeFile(cache, 'content', ID), path.join(cache, 'content', ID, 'content.json'));
  assert.equal(organizeFile(cache, 'organize', ID, 'scan'), path.join(cache, 'organize', ID, 'scan.json'));
  assert.equal(organizeFile(cache, 'organize', ID, 'cover', '00112233aabbccdd'), path.join(cache, 'organize', ID, 'found', 'covers', '00112233aabbccdd.jpg'));
  assert.equal(organizeFile(cache, 'organize', ID, 'cover', '../x'), null);
  assert.equal(organizeFile(cache, 'organize', '../..', 'scan'), null);
  assert.equal(organizeFile(cache, 'organize', ID, 'aliases'), null);   // not served
  assert.equal(organizeFile(cache, 'content', ID, 'scan'), null);
});

// ---- the remembered HiBy ("ByOS link") ------------------------------------------------------

const usb = { id: ID, name: 'HiBy R3 II', transport: 'usb', reachable: true, paired: true, byos_version: '1.2.0' };
const wifiOff = { id: ID, name: 'HiBy R3 II', transport: 'wifi', reachable: false, paired: true, last_seen: 1000 };
const other = { id: 'fedcba9876543210', name: 'Bedroom', transport: 'wifi', reachable: false, paired: true, last_seen: 500 };

test('one entry per HiBy: the one in reach wins and keeps what the other knew', () => {
  const m = mergeDevices([wifiOff, usb, other]);
  assert.equal(m.length, 2);
  assert.equal(m[0].transport, 'usb');
  assert.equal(m[0].last_seen, 1000);
  assert.equal(m[0].paired, true);
  // a HiBy on USB with ByOS Sync stopped and no id (older byos-cli) is still listed
  assert.equal(mergeDevices([{ transport: 'usb', serial: 'X', reachable: false, state: 'sync_not_running' }, wifiOff]).length, 2);
});

test('the remembered HiBy stays selected when out of reach, and gives way to one in reach', () => {
  // before: the selection was dropped and the app showed "Connect your HiBy"
  assert.deepEqual(pickSelected([wifiOff, other], null), { id: ID, auto: true });       // most recently seen
  assert.deepEqual(pickSelected([wifiOff], ID), { id: ID, auto: false });               // chosen by the user: kept
  const online = { ...other, reachable: true };
  assert.deepEqual(pickSelected([wifiOff, online], ID, { auto: true }), { id: other.id, auto: false });
  assert.deepEqual(pickSelected([wifiOff, online], ID, { auto: false }), { id: ID, auto: false });
  assert.deepEqual(pickSelected([online, wifiOff], null), { id: other.id, auto: false });
  assert.deepEqual(pickSelected([], ID), { id: null, auto: false });
  assert.deepEqual(pickSelected([{ ...wifiOff, paired: false }], null), { id: null, auto: false });
});

test('coming back and going away are noticed', () => {
  assert.equal(linkChange(wifiOff, usb), 'back');
  assert.equal(linkChange(usb, wifiOff), 'lost');
  assert.equal(linkChange(usb, { ...usb }), null);
  assert.equal(linkChange({ ...wifiOff, reachable: true, address: '192.168.1.5:7340' }, { ...wifiOff, reachable: true, address: '192.168.1.9:7340' }), 'back');
  const stopped = { ...usb, state: 'sync_not_running' };
  assert.equal(linkChange(stopped, usb), 'back');     // ByOS Sync started over USB
  assert.equal(linkChange(usb, stopped), 'lost');
  assert.equal(linkChange(null, usb), 'back');
});

// ---- the fake CLI's flows -------------------------------------------------------------------

function mock(args, env = {}) {
  const r = spawnSync(process.execPath, [MOCK_CLI, ...args], { encoding: 'utf8', env: { ...process.env, BYOS_MOCK_STEP_MS: '1', ...env } });
  return r.stdout.trim().split('\n').map((l) => JSON.parse(l));
}

test('the fake CLI lists podcasts, ebooks and videos, organizes and sends', () => {
  const cfg = mkdtempSync(path.join(os.tmpdir(), 'byos-hub-'));
  const g = ['--config', cfg, '--device', 'usb'];
  const ls = mock([...g, 'media-ls']).at(-1);
  assert.equal(ls.ok, true);
  const doc = JSON.parse(readFileSync(ls.file, 'utf8'));
  assert.ok(doc.podcasts.some((p) => p.lang === 'es') && doc.podcasts.some((p) => p.lang === 'fr') && doc.podcasts.some((p) => p.lang === 'en'));
  assert.ok(doc.ebooks.length && doc.videos.length && doc.audiobooks.length);
  const scan = mock(['--config', cfg, 'org-scan', '--device-id', ID]).at(-1);
  assert.ok(scan.artist_groups > 0 && scan.covers_missing > 0 && scan.lyrics_missing > 0);
  const s = JSON.parse(readFileSync(scan.file, 'utf8'));
  assert.ok(s.artists.every((gr) => gr.variants.every((v) => v.pct >= 0 && v.pct <= 100)));
  const fetch = mock(['--config', cfg, 'org-fetch', '--kind', 'covers', '--device-id', ID]);
  assert.equal(fetch.at(-1).asked, s.covers.length);
  const found = fetch.filter((l) => l.event === 'entry' && l.status === 'found');
  assert.ok(found.length > 0);
  assert.ok(existsSync(path.join(cfg, 'cache', 'organize', ID, 'found', 'covers', `${found[0].key}.jpg`)));
  const planF = path.join(cfg, 'plan.json');
  const plan = { aliases: { 'Midnight Static': 'The Midnight Static' }, covers: [found[0].key], lyrics: [], rebuild: true };
  spawnSync(process.execPath, ['-e', `require('fs').writeFileSync(${JSON.stringify(planF)}, ${JSON.stringify(JSON.stringify(plan))})`]);
  const ap = mock([...g, 'org-apply', '--plan', planF]);
  const r = ap.at(-1);
  assert.equal(r.ok, true); assert.equal(r.staged, true); assert.equal(r.restart_needed, true); assert.equal(r.covers_put, 1);
  assert.ok(['put_sidecars', 'db_pull', 'refresh', 'put', 'db_stage'].every((op) => ap.some((l) => l.event === 'progress' && l.op === op)));
  // the renames are kept: the next scan no longer offers that group
  const again = JSON.parse(readFileSync(mock(['--config', cfg, 'org-scan', '--device-id', ID]).at(-1).file, 'utf8'));
  assert.equal(again.aliases['Midnight Static'], 'The Midnight Static');
  const stale = mock([...g, 'org-apply', '--plan', planF], { BYOS_MOCK_SCENARIO: 'org_stale' }).at(-1);
  assert.equal(stale.ok, false); assert.equal(stale.btp.name, 'E_DB_STALE');
});

test('the new pages exist in English, French and Spanish', () => {
  const src = readFileSync(new URL('../ui/hub.js', import.meta.url), 'utf8');
  const obj = src.slice(src.indexOf('const S = ') + 10, src.indexOf('};\nfor (const l of Object.keys(S))') + 1);
  const S = new Function(`return ${obj}`)();
  const en = Object.keys(S.en).sort();
  for (const l of ['es', 'fr']) assert.deepEqual(Object.keys(S[l]).sort(), en, l);
  // every key the page uses is defined
  const used = new Set([...src.matchAll(/\bt\('([a-zA-Z_]+)'/g)].map((m) => m[1]));
  const html = readFileSync(new URL('../ui/index.html', import.meta.url), 'utf8');
  for (const m of html.matchAll(/data-i18n="(hb[A-Za-z]+)"/g)) used.add(m[1]);
  for (const k of used) assert.ok(S.en[k] || ['startSync', 'err_daemon_not_running', 'notConnected'].includes(k), k);
  for (const r of ['case', 'accents', 'punctuation', 'the', 'featuring', 'similar']) assert.ok(S.es[`rs_${r}`], r);
});
