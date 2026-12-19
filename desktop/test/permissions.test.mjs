// The page and its runner (lib/runner-link.mjs) and About › Permissions (lib/permissions.mjs).
import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, readFileSync, rmSync } from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { afterReconnect, failureCode, isUnreachable, retryDelay, UNREACHABLE } from '../lib/runner-link.mjs';
import { permissionState, permissionsScript, RULE_NAME } from '../lib/permissions.mjs';
import { createApp } from '../server.mjs';
import { STRINGS, setLang, errorMessage } from '../ui/i18n.js';

const DESKTOP = path.join(path.dirname(fileURLToPath(import.meta.url)), '..');

test('a request that got no answer is "runner_unreachable", never "usage" (the 0.10.0 Activity card)', () => {
  // what fetch() throws when nothing listens any more
  const failed = new TypeError('Failed to fetch');
  assert.ok(isUnreachable(failed));
  assert.equal(failureCode(Object.assign(new Error('x'), { unreachable: true })), UNREACHABLE);
  assert.ok(!isUnreachable(Object.assign(new Error('stop'), { name: 'AbortError' })));
  // answers keep their meaning
  assert.equal(failureCode({ status: 400 }), 'usage');
  assert.equal(failureCode({ status: 503 }), 'no_cli');
  assert.equal(failureCode({ status: 500 }), 'internal');
  assert.equal(failureCode({ status: 403 }), 'session');
  assert.equal(failureCode({ status: 409, code: 'plan_changed' }), 'plan_changed');
  assert.equal(failureCode(undefined), 'internal');
  // and the card says what happened, in every language
  for (const l of ['en', 'fr', 'es']) {
    setLang(l);
    assert.equal(errorMessage({ code: UNREACHABLE, message: 'Failed to fetch' }), STRINGS[l].err_runner_unreachable);
    assert.notEqual(errorMessage({ code: UNREACHABLE }), STRINGS[l].err_usage);
  }
  setLang('en');
});

test('after a reconnect: the same runner carries on, a new one reloads the page', () => {
  assert.equal(afterReconnect('aaaa', { boot: 'aaaa' }), 'resume');
  assert.equal(afterReconnect('aaaa', { boot: 'bbbb' }), 'reload');
  assert.equal(afterReconnect(null, { boot: 'bbbb' }), 'resume');
  assert.equal(afterReconnect('aaaa', { version: 'old runner, no boot id' }), 'resume');
  assert.deepEqual([0, 4, 5, 14, 15, 99].map(retryDelay), [500, 500, 1000, 1000, 3000, 3000]);
});

test('the page shows a reconnecting banner and follows a broken job stream to its end', () => {
  const html = readFileSync(path.join(DESKTOP, 'ui', 'index.html'), 'utf8');
  assert.match(html, /id="runner-banner"[^>]*role="status"[^>]*hidden/);
  assert.match(html, /id="pm-section"/);
  const app = readFileSync(path.join(DESKTOP, 'ui', 'app.js'), 'utf8');
  // the old mapping is gone: an error without a code was "usage"
  assert.doesNotMatch(app, /e\.status === 503 \? 'no_cli' : 'usage'/);
  assert.match(app, /code: failureCode\(e\)/);
  // a stream error closes the EventSource instead of letting it retry for ever
  assert.match(app, /es\.onerror = async \(\) => \{\s*es\.close\(\);/);
});

const rule = (action, profile, extra = {}) => ({ name: 'x', dir: 'Inbound', action, profile, enabled: 'True', ...extra });
const ADB = { id: 'USB\\VID_32BB&PID_0101&MI_01\\6&1&0001', cls: 'USBDevice', status: 'OK', service: 'WINUSB', problem: '', compat: 'USB\\COMPAT_VID_32bb&Class_ff&SubClass_42&Prot_01;USB\\Class_ff&SubClass_42&Prot_01;USB\\Class_ff' };
const STOR = { id: 'USB\\VID_32BB&PID_0101&MI_00\\6&1&0000', cls: 'USB', status: 'OK', service: 'USBSTOR', problem: '', compat: 'USB\\Class_08&SubClass_06&Prot_50' };

test('permissions: the firewall rule (a Block rule wins), the network type, the USB driver', () => {
  const nets = [{ alias: 'Wi-Fi', category: 'Private' }];
  assert.deepEqual(permissionState({ rules: [], nets, usb: [ADB, STOR] }),
    { firewall: 'missing', network: 'private', networks: [{ alias: 'Wi-Fi', category: 'private' }], usb: 'ready' });
  assert.equal(permissionState({ rules: [rule('Allow', 'Private')], nets, usb: [] }).firewall, 'allowed');
  // Windows' "Cancel" leaves Block rules on Private and Public: they beat our Allow rule
  assert.equal(permissionState({ rules: [rule('Allow', 'Private'), rule('Block', 'Private, Public')], nets, usb: [] }).firewall, 'blocked');
  // a rule for Public only, an outbound rule or a disabled one does not count
  assert.equal(permissionState({ rules: [rule('Allow', 'Public'), rule('Allow', 'Private', { dir: 'Outbound' }), rule('Allow', 'Private', { enabled: 'False' })], nets, usb: [] }).firewall, 'missing');
  // ConvertTo-Json writes one rule as an object, not an array
  assert.equal(permissionState(JSON.stringify({ rules: rule('Allow', 'Private'), nets: nets[0], usb: ADB })).firewall, 'allowed');
  assert.equal(permissionState({ rules: [], nets: [{ alias: 'Ethernet', category: 'Public' }], usb: [] }).network, 'public');
  assert.equal(permissionState({ rules: [], nets: [], usb: [] }).network, 'none');
  assert.equal(permissionState({ rules: [], nets, usb: [] }).usb, 'not_connected');
  assert.equal(permissionState({ rules: [], nets, usb: [STOR] }).usb, 'storage_only');
  assert.equal(permissionState({ rules: [], nets, usb: [{ ...ADB, status: 'Error', service: '', problem: 'CM_PROB_FAILED_INSTALL' }] }).usb, 'no_driver');
  assert.deepEqual(permissionState(null), { firewall: 'unknown', network: 'unknown', networks: [], usb: 'unknown' });
  assert.equal(permissionState('not json').firewall, 'unknown');
});

test('the permissions query names only the runner\'s own java.exe, quoted for PowerShell, and reads nothing else', () => {
  const s = permissionsScript("C:\\Users\\O'Brien\\AppData\\Local\\Programs\\ByOS\\runtime\\java\\bin\\java.exe");
  assert.match(s, /\$java = 'C:\\Users\\O''Brien\\AppData/);
  assert.match(s, /HNetCfg\.FwPolicy2/);
  assert.doesNotMatch(s, /New-NetFirewallRule|netsh|Set-|Remove-|Add-/); // read-only
  assert.equal(RULE_NAME, 'ByOS - find HiBy players on this network');
  // the helper's rule (launcher.h) has the same name
  const h = readFileSync(path.join(DESKTOP, 'windows', 'byos_win.h'), 'utf8');
  assert.match(h, new RegExp(`#define FIREWALL_RULE L"${RULE_NAME}"`));
});

test('the helper adds exactly one rule: inbound, UDP, private networks, local subnet, ByOS\'s java.exe', () => {
  const c = readFileSync(path.join(DESKTOP, 'windows', 'setup.c'), 'utf8');
  const add = /add rule name=\\"%ls\\" dir=in action=allow program=\\"%ls\\" protocol=UDP profile=private "\s*L"remoteip=localsubnet/;
  assert.match(c, add);
  assert.match(c, /delete rule name=all program=\\"%ls\\"/);
  // only for a ByOS folder: its java.exe and its app\server.mjs must be there
  assert.match(c, /if \(!exists\(java\) \|\| !exists\(server\)/);
  assert.doesNotMatch(c, /node\.exe/); // the runner listens on 127.0.0.1 only: no rule for it
});

test('/api/permissions: the state, the firewall fix and the two "open" targets; nothing else', async () => {
  const tmp = mkdtempSync(path.join(os.tmpdir(), 'byos-perm-test-'));
  const opened = [];
  let asked = 0;
  const app = createApp({
    mock: true, token: 'tok', env: { ...process.env, BYOS_MOCK_STATE: path.join(tmp, 's.json') },
    permissions: {
      status: async () => ({ supported: true, canFix: true, firewall: asked ? 'allowed' : 'missing', network: 'private', networks: [], usb: 'ready' }),
      allowFirewall: async () => { asked++; return { supported: true, firewall: 'allowed', result: 'done' }; },
      open: (w) => opened.push(w),
    },
  });
  const base = await app.listen(0);
  const H = { 'X-ByOS-Token': 'tok', 'Content-Type': 'application/json' };
  try {
    const s = await (await fetch(new URL('/api/permissions', base), { headers: H })).json();
    assert.equal(s.firewall, 'missing');
    assert.equal((await fetch(new URL('/api/permissions', base))).status, 403); // the token, as everywhere
    const fix = await (await fetch(new URL('/api/permissions/firewall', base), { method: 'POST', headers: H, body: '{}' })).json();
    assert.deepEqual([fix.result, fix.firewall, asked], ['done', 'allowed', 1]);
    assert.equal((await fetch(new URL('/api/permissions/open', base), { method: 'POST', headers: H, body: '{"what":"network"}' })).status, 200);
    assert.equal((await fetch(new URL('/api/permissions/open', base), { method: 'POST', headers: H, body: '{"what":"C:\\\\Windows\\\\regedit.exe"}' })).status, 400);
    assert.deepEqual(opened, ['network']);
    const info = await (await fetch(new URL('/api/info', base), { headers: H })).json();
    assert.match(info.boot, /^[0-9a-f]{16}$/);
  } finally {
    await app.close();
    rmSync(tmp, { recursive: true, force: true });
  }
});

test('the demo has a Permissions state too (Wi-Fi not allowed until Allow is pressed)', async () => {
  const tmp = mkdtempSync(path.join(os.tmpdir(), 'byos-perm-demo-'));
  const app = createApp({ mock: true, token: 'tok', env: { ...process.env, BYOS_MOCK_STATE: path.join(tmp, 's.json') } });
  const base = await app.listen(0);
  const H = { 'X-ByOS-Token': 'tok', 'Content-Type': 'application/json' };
  try {
    assert.equal((await (await fetch(new URL('/api/permissions', base), { headers: H })).json()).firewall, 'missing');
    assert.equal((await (await fetch(new URL('/api/permissions/firewall', base), { method: 'POST', headers: H, body: '{}' })).json()).firewall, 'allowed');
  } finally {
    await app.close();
    rmSync(tmp, { recursive: true, force: true });
  }
});

test('the reconnecting and Permissions texts exist in English, French and Spanish, with the same placeholders', () => {
  const keys = Object.keys(STRINGS.en).filter((k) => /^(pm[A-Z]|runner[A-Z]|err_runner_unreachable|err_session|pairFirewallHint)/.test(k));
  assert.ok(keys.length >= 30, `${keys.length} keys`);
  const ph = (s) => (s.match(/\{\w+\}/g) ?? []).sort().join();
  for (const l of ['fr', 'es']) {
    assert.deepEqual(keys.filter((k) => !Object.hasOwn(STRINGS[l], k)), [], l);
    for (const k of keys) assert.equal(ph(STRINGS[l][k]), ph(STRINGS.en[k]), `${l}.${k}`);
  }
});

test('the app window\'s Edge profile stays private: no sync, no sign-in with the Windows account', () => {
  const c = readFileSync(path.join(DESKTOP, 'windows', 'launcher.c'), 'utf8');
  const cmd = /--no-default-browser-check"\s*L" --disable-sync --disable-features=msImplicitSignin,AutofillServerCommunication %ls"/;
  assert.match(c, cmd);
});
