// Which player (lib/models.mjs), the build arguments of the player and the optional ByOS kernel
// (lib/cli.mjs), the USB route of the runner, and the texts in every language.
import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { adbSignals, buildParams, decideModel, modelsOf, parsePnp, usbSignals } from '../lib/models.mjs';
import { buildArgs } from '../lib/cli.mjs';
import { createApp } from '../server.mjs';
import { STRINGS } from '../ui/i18n.js';

const MODELS = [
  { id: 'r3ii_2025', name: 'HiBy R3 II (2025)', supported: true, identify: { usb_audio_product: 'R3II_2025' } },
  { id: 'r1', name: 'HiBy R1', supported: false, identify: { usb_audio_product: 'R1' } },
];

const pnp = (...devs) => JSON.stringify(devs);

test('USB: DAC mode names the player, storage mode does not (both models say "R1")', () => {
  const dac = parsePnp(pnp(
    { id: 'USB\\VID_32BB&PID_0004\\0123', cls: 'USB', service: 'usbccgp', desc: 'R3II_2025' },
    { id: 'USB\\VID_32BB&PID_0004&MI_00\\6&1', cls: 'MEDIA', service: 'usbaudio', desc: 'R3II_2025' }));
  assert.deepEqual(dac.map((d) => d.kind), ['other', 'audio']);
  const s = usbSignals(dac, MODELS);
  assert.equal(s.length, 1);
  assert.equal(s[0].model, 'r3ii_2025');

  const r1 = usbSignals(parsePnp(pnp({ id: 'USB\\VID_32BB&PID_0004&MI_00\\x', cls: 'MEDIA', service: 'usbaudio', desc: 'R1' })), MODELS);
  assert.equal(r1[0].model, 'r1');

  // an R3 II in storage mode reports "R1": never taken for a model
  const storage = usbSignals(parsePnp(pnp({ id: 'USB\\VID_32BB&PID_0004\\HiBy_R1', cls: 'USB', service: 'USBSTOR', desc: 'R1' })), MODELS);
  assert.equal(storage.length, 1);
  assert.equal(storage[0].model, null);
  const d = decideModel(storage, null);
  assert.equal(d.model, null);
  assert.equal(d.ask, true);

  // other vendors, bad JSON, a single object
  assert.deepEqual(usbSignals(parsePnp(pnp({ id: 'USB\\VID_18D1&PID_D002\\x', service: 'usbaudio', desc: 'R1' })), MODELS), []);
  assert.deepEqual(parsePnp('not json'), []);
  assert.equal(parsePnp(JSON.stringify({ id: 'USB\\VID_32BB&PID_0004\\a', service: 'USBSTOR', desc: 'R1' })).length, 1);
});

test('the choice: agreement, disagreement, nothing, and the user\'s own choice', () => {
  const adbR3 = adbSignals({ signals: [{ source: 'adb', model: 'r3ii_2025', detail: 'web' }, { source: 'adb', model: 'r3ii_2025', detail: 'cfg' }] });
  const agree = decideModel(adbR3, null);
  assert.deepEqual([agree.model, agree.ask, agree.conflict, agree.sources], ['r3ii_2025', false, false, ['adb']]);

  const both = decideModel([...adbR3, { source: 'usb', model: 'r1', detail: '' }], null);
  assert.equal(both.model, null);
  assert.equal(both.conflict, true);
  assert.equal(both.ask, true);

  const none = decideModel([], null);
  assert.equal(none.model, null);
  assert.equal(none.ask, true);

  const kept = decideModel([{ source: 'adb', model: 'r1', detail: '' }], 'r3ii_2025');
  assert.equal(kept.model, 'r3ii_2025');   // the user's choice stays...
  assert.equal(kept.detected, 'r1');       // ...what was seen is shown
  assert.equal(kept.conflict, true);
  assert.equal(decideModel(adbR3, 'r3ii_2025').ask, false);
  assert.equal(decideModel([], 'r3ii_2025').ask, false);
  assert.deepEqual(modelsOf({ models: MODELS }).map((m) => m.id), ['r3ii_2025', 'r1']);
  assert.deepEqual(modelsOf(null), []);
});

test('build arguments: the player, and the ByOS kernel only with its acknowledgement', () => {
  assert.deepEqual(buildParams({ model: 'r3ii_2025' }, { on: false }), { model: 'r3ii_2025' });
  assert.deepEqual(buildParams({ model: 'r3ii_2025' }, { on: true, acknowledged: true }),
    { model: 'r3ii_2025', kernel: 'byos', acceptKernelRisk: true });
  assert.throws(() => buildParams({ model: 'r3ii_2025' }, { on: true, acknowledged: false }));

  assert.deepEqual(buildArgs('build', { model: 'r3ii_2025', kernel: 'byos', acceptKernelRisk: true }),
    ['build', '--model', 'r3ii_2025', '--kernel', 'byos', '--accept-kernel-risk']);
  assert.deepEqual(buildArgs('build', { kernel: 'stock' }), ['build']);
  assert.throws(() => buildArgs('build', { kernel: 'byos' }), /acknowledgement/);
  assert.throws(() => buildArgs('build', { kernel: 'mine', acceptKernelRisk: true }));
  assert.throws(() => buildArgs('build', { model: '../r1' }));
  assert.deepEqual(buildArgs('firmware-fetch', { model: 'r1' }), ['firmware-fetch', '--model', 'r1']);
  assert.deepEqual(buildArgs('model-detect', { device: 'usb:HiBy' }), ['--device', 'usb:HiBy', 'model-detect']);
});

test('the runner lists the HiBy players on USB, and the page gets the same rules', async () => {
  const mtmp = mkdtempSync(path.join(os.tmpdir(), 'byos-models-test-'));
  const app = createApp({
    mock: true, token: 'tok', settingsDir: path.join(mtmp, 'settings'), config: path.join(mtmp, 'config'), incomingDir: path.join(mtmp, 'in'),
    // no app updater is needed for these routes
    updater: { cleanup() {}, status() { return {}; } },
    usbQuery: async () => pnp({ id: 'USB\\VID_32BB&PID_0004&MI_00\\x', cls: 'MEDIA', service: 'usbaudio', desc: 'R3II_2025' }),
  });
  const base = await app.listen(0);
  try {
    const H = { Cookie: `byos_${new URL(base).port}=tok`, 'X-ByOS-Token': 'tok' };
    const r = await (await fetch(new URL('/api/usb-players', base), { headers: H })).json();
    assert.equal(r.supported, true);
    assert.deepEqual(r.devices, [{ vid: 0x32bb, pid: 4, product: 'R3II_2025', kind: 'audio' }]);
    const mod = await fetch(new URL('/models.js', base), { headers: H });
    assert.equal(mod.status, 200);
    assert.match(await mod.text(), /export function decideModel/);
  } finally {
    await app.close();
    rmSync(mtmp, { recursive: true, force: true });
  }
});

test('every player and kernel text exists in English, French and Spanish', () => {
  const keys = Object.keys(STRINGS.en).filter((k) => /^(md|k)[A-Z_]/.test(k));
  assert.ok(keys.length > 30);
  for (const l of ['fr', 'es']) {
    for (const k of keys) {
      assert.ok(STRINGS[l][k], `${l}: ${k}`);
      const vars = (s) => [...s.matchAll(/\{(\w+)\}/g)].map((m) => m[1]).sort().join(',');
      assert.equal(vars(STRINGS[l][k]), vars(STRINGS.en[k]), `${l}: ${k} placeholders`);
    }
  }
});
