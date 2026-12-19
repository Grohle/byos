// The runner never ends without a word (lib/lifecycle.mjs), and the launcher can start it again
// on the same address and session (--port, BYOS_SERVER_TOKEN) so the open window carries on.
// Seen 19-12 on ByOS 0.10.0: server.log had only the three start lines and the window showed
// "Failed to fetch" for good.
import test from 'node:test';
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { EventEmitter } from 'node:events';
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync } from 'node:fs';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { EXIT_CRASH, EXIT_PORT_TAKEN, EXIT_SOCKET_CLOSED, installCrashLogging, lifeLogger } from '../lib/lifecycle.mjs';

const SERVER = path.join(path.dirname(fileURLToPath(import.meta.url)), '..', 'server.mjs');
const tmp = mkdtempSync(path.join(os.tmpdir(), 'byos-lifecycle-test-'));
test.after(() => rmSync(tmp, { recursive: true, force: true }));

let n = 0;
// Starts the runner as the launcher does (--log, --url-file); resolves when its address is there.
function runner({ env = {}, args = [] } = {}) {
  const dir = path.join(tmp, `r${++n}`);
  mkdirSync(dir, { recursive: true });
  const log = path.join(dir, 'server.log');
  const urlFile = path.join(dir, 'url.txt');
  const child = spawn(process.execPath, [SERVER, '--mock', '--log', log, '--url-file', urlFile, ...args], {
    env: { ...process.env, BYOS_MOCK_STATE: path.join(dir, 'state.json'), ...env }, stdio: ['ignore', 'pipe', 'pipe'],
  });
  let out = '';
  child.stdout.on('data', (c) => { out += c; });
  child.stderr.on('data', (c) => { out += c; });
  const exited = new Promise((r) => child.on('exit', (code) => r(code)));
  const ready = new Promise((resolve, reject) => {
    const t0 = Date.now();
    const look = () => {
      if (existsSync(urlFile)) {
        const url = readFileSync(urlFile, 'utf8').trim();
        if (url) return resolve(url);
      }
      if (child.exitCode !== null) return reject(Object.assign(new Error(`runner ended: ${child.exitCode}`), { code: child.exitCode }));
      if (Date.now() - t0 > 15000) return reject(new Error('runner did not start'));
      setTimeout(look, 50);
    };
    look();
  });
  ready.catch(() => {}); // tests of a runner that ends at start do not wait for its address
  return { child, exited, ready, log: () => (existsSync(log) ? readFileSync(log, 'utf8') : ''), out: () => out, dir };
}

test('the log lines: time, who, what; a log that cannot be written never throws', () => {
  const lines = [];
  const log = lifeLogger(null, { pid: 42, now: () => new Date('2026-12-19T13:44:39.000Z'), write: (l) => lines.push(l) });
  log('start: x\nsecond line');
  assert.deepEqual(lines, ['2026-12-19T13:44:39.000Z [server 42] start: x\n    second line\n']);
  const broken = lifeLogger(path.join(tmp, 'no', 'such', 'dir', 'server.log'));
  assert.doesNotThrow(() => broken('nothing happens'));
});

test('every way the process can end is logged: exception, rejection, signal, exit', () => {
  const proc = new EventEmitter();
  const lines = [];
  const exits = [];
  const stops = [];
  proc.exit = (code) => exits.push(code);
  const off = installCrashLogging(proc, (m) => lines.push(m), { stop: (why) => stops.push(why), started: Date.now() - 5000 });
  proc.emit('unhandledRejection', new Error('a failed request'));
  assert.match(lines.at(-1), /promise rejection nobody handled \(the runner keeps running\): Error: a failed request/);
  assert.deepEqual(exits, []); // a rejection does not take the window down
  proc.emit('SIGHUP', 'SIGHUP');
  assert.match(lines.at(-1), /signal SIGHUP: stopping/);
  assert.deepEqual(stops, ['SIGHUP']);
  proc.emit('uncaughtException', new TypeError('boom'), 'uncaughtException');
  assert.match(lines.at(-1), /stopping: an exception nobody caught, 5 s after the start: TypeError: boom/);
  assert.deepEqual(exits, [EXIT_CRASH]);
  proc.emit('exit', 70);
  assert.match(lines.at(-1), /^exit, code 70, 5 s after the start$/);
  off();
  assert.equal(proc.listenerCount('uncaughtException'), 0);
});

test('a runner that crashes says so in server.log, with the time and exit code 70', async () => {
  const r = runner({ env: { BYOS_TEST_CRASH: 'throw' } });
  const code = await r.exited;
  assert.equal(code, EXIT_CRASH);
  const log = r.log();
  assert.match(log, /^\d{4}-\d\d-\d\dT[\d:.]+Z \[server \d+\] start: ByOS dev/m);
  assert.match(log, /listening on http:\/\/127\.0\.0\.1:\d+\//);
  assert.match(log, /stopping: an exception nobody caught, \d+ s after the start: Error: test crash/);
  assert.match(log, /exit, code 70/);
});

test('a promise rejection nobody handled is logged and the runner keeps serving', async () => {
  const r = runner({ env: { BYOS_TEST_CRASH: 'reject' } });
  const url = await r.ready;
  await new Promise((res) => setTimeout(res, 300));
  const token = new URL(url).searchParams.get('t');
  const info = await fetch(new URL('/api/info', url), { headers: { 'X-ByOS-Token': token } });
  assert.equal(info.status, 200);
  assert.match(r.log(), /promise rejection nobody handled \(the runner keeps running\): Error: test rejection/);
  r.child.kill();
  await r.exited;
});

test('a listening socket that closes by itself ends the runner (exit 75), so the launcher starts it again', async () => {
  const r = runner({ env: { BYOS_TEST_CRASH: 'close' } });
  assert.equal(await r.exited, EXIT_SOCKET_CLOSED);
  assert.match(r.log(), /the listening socket closed by itself/);
  assert.match(r.log(), /exit, code 75/);
});

test('started again on the same address and session, the window\'s cookie still works; the page sees a new boot id', async () => {
  const a = runner();
  const url = await a.ready;
  const port = Number(new URL(url).port);
  const token = new URL(url).searchParams.get('t');
  // the window's first visit: the token becomes an HttpOnly cookie
  const first = await fetch(url, { redirect: 'manual' });
  const cookie = first.headers.get('set-cookie').split(';')[0];
  const bootA = (await (await fetch(new URL('/api/info', url), { headers: { Cookie: cookie } })).json()).boot;
  assert.match(bootA, /^[0-9a-f]{16}$/);
  // with --url-file the token is only in that file: not in the output, not in the log
  assert.ok(!a.out().includes(token), 'token printed');
  assert.ok(!a.log().includes(token), 'token logged');
  a.child.kill();
  await a.exited;

  const b = runner({ args: ['--port', String(port)], env: { BYOS_SERVER_TOKEN: token } });
  const url2 = await b.ready;
  assert.equal(url2, url); // the same address, the same session
  const info = await fetch(new URL('/api/info', url), { headers: { Cookie: cookie } });
  assert.equal(info.status, 200);
  const bootB = (await info.json()).boot;
  assert.notEqual(bootB, bootA); // the page reloads (lib/runner-link.mjs afterReconnect)
  assert.match(b.log(), /start: .*port \d+ asked, same session as before/);
  assert.ok(!b.log().includes(token));
  b.child.kill();
  await b.exited;
});

test('a token that is not one is ignored (a new session), and a taken port ends with 76', async () => {
  const blocker = net.createServer();
  await new Promise((r) => blocker.listen(0, '127.0.0.1', r));
  const port = blocker.address().port;
  const r = runner({ args: ['--port', String(port)], env: { BYOS_SERVER_TOKEN: 'not a token' } });
  assert.equal(await r.exited, EXIT_PORT_TAKEN);
  assert.match(r.log(), new RegExp(`cannot listen on port ${port}: EADDRINUSE`));
  assert.doesNotMatch(r.log(), /same session as before/);
  blocker.close();
});
