// Companion commands from the UI: only checked arguments reach byos-cli; the fake CLI answers them.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdtempSync, writeFileSync } from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { buildArgs, MOCK_CLI, UsageError } from '../lib/cli.mjs';

const abs = path.resolve(os.tmpdir(), 'x.byos-settings');

test('companion arguments are checked', () => {
  assert.deepEqual(buildArgs('settings-backup', { device: 'usb', sections: ['home', 'sound'], out: abs }),
    ['--device', 'usb', 'settings-backup', '--sections', 'home,sound', '--out', abs]);
  assert.deepEqual(buildArgs('settings-restore', { file: abs, sections: ['control_center'] }),
    ['settings-restore', '--sections', 'control_center', '--', abs]);
  assert.throws(() => buildArgs('settings-restore', { file: 'relative.txt' }), UsageError);
  assert.throws(() => buildArgs('settings-backup', { sections: ['spotify'] }), UsageError);   // never asked for from the page
  assert.deepEqual(buildArgs('autoeq-search', { query: ' HD 650 ' }), ['autoeq-search', '--max', '40', '--', 'HD 650']);
  assert.throws(() => buildArgs('autoeq-get', { path: 'https://evil/x' }), UsageError);
  assert.throws(() => buildArgs('autoeq-get', { path: './a/../../b' }), UsageError);
  assert.deepEqual(buildArgs('audio-send', { eq: [6, 5, 4, 2, 0, 0, 0, 0, 0, 0], title: 'Bass' }),
    ['audio-send', '--eq', '6,5,4,2,0,0,0,0,0,0', '--title', 'Bass']);
  assert.throws(() => buildArgs('audio-send', { eq: [30, 0, 0, 0, 0, 0, 0, 0, 0, 0] }), UsageError);
  assert.deepEqual(buildArgs('spotify-client-id', { id: '0123456789ABCDEF0123456789abcdef' }), ['spotify-client-id', '0123456789abcdef0123456789abcdef']);
  assert.throws(() => buildArgs('spotify-client-id', { id: 'nope' }), UsageError);
  assert.deepEqual(buildArgs('spotify-match', { playlist: 'liked', deviceId: '0123456789abcdef' }), ['spotify-match', '--device-id', '0123456789abcdef', '--', 'liked']);
  assert.throws(() => buildArgs('spotify-match', { playlist: '../x' }), UsageError);
  assert.deepEqual(buildArgs('spotify-import', { playlist: '3cEYpjA9oz9GiPac4AsH4n', title: 'Road Trip', choices: abs }),
    ['spotify-import', '--title', 'Road Trip', '--choices', abs, '--', '3cEYpjA9oz9GiPac4AsH4n']);
  assert.throws(() => buildArgs('spotify-import', { playlist: '3cEYpjA9oz9GiPac4AsH4n', title: 'a/b' }), UsageError);
  assert.deepEqual(buildArgs('spotify-send-token', {}), ['spotify-send-token', '--yes']);
  assert.deepEqual(buildArgs('spotify-export', { playlist: 'liked', which: 'missing', format: 'csv' }), ['spotify-export', '--which', 'missing', '--format', 'csv', '--', 'liked']);
  assert.deepEqual(buildArgs('spotify-export', { playlist: 'liked', toHiby: true }), ['spotify-export', '--which', 'all', '--format', 'm3u8', '--to-hiby', '--', 'liked']);
  assert.throws(() => buildArgs('spotify-export', { playlist: 'liked', format: 'exe' }), UsageError);
  assert.deepEqual(buildArgs('recs-build', { push: true }), ['recs-build', '--push']);
});

function mock(args, env = {}) {
  const r = spawnSync(process.execPath, [MOCK_CLI, ...args], { encoding: 'utf8', env: { ...process.env, BYOS_MOCK_CONFIRM_MS: '0', ...env } });
  return r.stdout.trim().split('\n').map((l) => JSON.parse(l));
}

test('the fake CLI walks the companion flows', () => {
  const cfg = mkdtempSync(path.join(os.tmpdir(), 'byos-comp-'));
  const g = ['--config', cfg];
  assert.equal(mock([...g, 'spotify-playlists']).at(-1).code, 'spotify_login');
  assert.equal(mock([...g, 'spotify-client-id', '0123456789abcdef0123456789abcdef']).at(-1).source, 'user');
  const login = mock([...g, 'spotify-login']);
  assert.ok(login.some((l) => l.event === 'open_url'));
  assert.equal(login.at(-1).account.name, 'Ana');
  const pls = mock([...g, 'spotify-playlists']).filter((l) => l.event === 'entry');
  assert.equal(pls[0].id, 'liked');
  assert.equal(pls.find((p) => p.name === 'RapCaviar').importable, false);
  const m = mock([...g, 'spotify-match', '--', pls[1].id]);
  assert.equal(m.filter((l) => l.event === 'entry').length, 6);
  assert.equal(mock([...g, 'spotify-import', '--title', 'Road Trip', '--', pls[1].id]).at(-1).tracks, 5);
  assert.deepEqual(mock([...g, 'spotify-playlists']).find((l) => l.id === pls[1].id).imported, { name: 'Road Trip', missing: 1 });
  const f = path.join(cfg, 'b.byos-settings');
  writeFileSync(f, '#BYOS-SETTINGS 1\n@section sound\ngain 1\n');
  assert.deepEqual(mock([...g, 'settings-show', '--', f]).at(-1).sections.map((s) => s.id), ['sound']);
  assert.equal(mock([...g, 'settings-restore', '--sections', 'sound', '--', f]).at(-1).state, 'applied');
  assert.equal(mock([...g, 'settings-restore', '--', f], { BYOS_MOCK_SCENARIO: 'companion_declined' }).at(-1).state, 'declined');
  assert.equal(mock([...g, 'autoeq-search', '--', 'hd 650']).filter((l) => l.event === 'entry').length, 2);
});
