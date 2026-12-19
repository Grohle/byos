#!/usr/bin/env node
// ByOS desktop scaffold: a tiny local runner. It serves the UI in ui/ on 127.0.0.1 and runs
// byos-cli for it (lib/cli.mjs). Node.js only, no packages. See README.md.
//
//   node server.mjs [--mock] [--cli PATH] [--port N] [--open] [--config DIR] [--adb PATH] [--log FILE]

import { randomBytes, timingSafeEqual } from 'node:crypto';
import {
  copyFileSync, createWriteStream, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, statSync, utimesSync, writeFileSync,
} from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import { pipeline } from 'node:stream/promises';
import { execFile, spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { buildArgs, cliConfigDir, DESKTOP_DIR, Job, resolveCli, UsageError } from './lib/cli.mjs';
import { checkPath } from './lib/btp-path.mjs';
import { parsePnp } from './lib/models.mjs';
import { AppUpdater, UpdateError } from './lib/app-update.mjs';
import { EXIT_PORT_TAKEN, EXIT_SOCKET_CLOSED, installCrashLogging, lifeLogger } from './lib/lifecycle.mjs';
import { permissionState, permissionsScript, RULE_NAME } from './lib/permissions.mjs';
import { DEMO_API, DEMO_DOWNLOADS, DEMO_OTHERS, demoRelease } from './mock/app-update-mock.mjs';
import {
  cacheFile, checkChanges, DEVICE_ID, defaultIncomingDir, defaultSettingsDir, imageType, incomingTarget, isDir, organizeFile, SESSION, Settings,
} from './lib/media-store.mjs';

const UI_DIR = path.join(DESKTOP_DIR, 'ui');
const STATIC = {
  '/': ['index.html', 'text/html; charset=utf-8'],
  '/app.js': ['app.js', 'text/javascript; charset=utf-8'],
  '/i18n.js': ['i18n.js', 'text/javascript; charset=utf-8'],
  '/app.css': ['app.css', 'text/css; charset=utf-8'],
  '/icon.svg': ['icon.svg', 'image/svg+xml'],
  '/icon-32.png': ['icon-32.png', 'image/png'],
  '/icon-192.png': ['icon-192.png', 'image/png'],
  '/icon-512.png': ['icon-512.png', 'image/png'],
  '/manifest.webmanifest': ['manifest.webmanifest', 'application/manifest+json'],
  // The same path rules as the runner, shared with the browser.
  '/btp-path.js': ['../lib/btp-path.mjs', 'text/javascript; charset=utf-8'],
  // The Updates page's build-and-install steps, shared with the tests.
  '/build-flow.js': ['../lib/build-flow.mjs', 'text/javascript; charset=utf-8'],
  // which player: the table's rules (shared with the tests)
  '/models.js': ['../lib/models.mjs', 'text/javascript; charset=utf-8'],
  // The Library and Music tabs, and their formatting rules (shared with the tests).
  '/media.js': ['media.js', 'text/javascript; charset=utf-8'],
  '/media-format.js': ['../lib/media-format.mjs', 'text/javascript; charset=utf-8'],
  // The Sync tab (linked folders) and its rules (shared with the tests).
  '/sync.js': ['sync.js', 'text/javascript; charset=utf-8'],
  '/sync-flow.js': ['../lib/sync-flow.mjs', 'text/javascript; charset=utf-8'],
  // Settings & Sound and Spotify tabs (companion sync, docs/COMPANION_SYNC.md)
  '/companion.js': ['companion.js', 'text/javascript; charset=utf-8'],
  '/backup.js': ['backup.js', 'text/javascript; charset=utf-8'],
  '/companion.css': ['companion.css', 'text/css; charset=utf-8'],
  // Library (podcasts, ebooks, videos), Playlists, Organize and Send to HiBy (the ByOS app's hub)
  '/hub.js': ['hub.js', 'text/javascript; charset=utf-8'],
  '/hub.css': ['hub.css', 'text/css; charset=utf-8'],
  // which HiBy the app shows: the remembered one stays when out of reach (shared with the tests)
  '/device-pick.js': ['../lib/device-pick.mjs', 'text/javascript; charset=utf-8'],
  // the page and its runner: failed requests, reconnecting (shared with the tests)
  '/runner-link.js': ['../lib/runner-link.mjs', 'text/javascript; charset=utf-8'],
};
const MAX_INCOMING = 4 * 1024 ** 3 - 1;
const MAX_UPLOAD = 4 * 1024 ** 3 - 1; // FAT32 file limit
const MAX_FIRMWARE = 512 * 1024 ** 2; // HiBy's official firmware is about 47 MB
// Commands that need no HiBy: they never wait behind a device's queue. "build-info" and
// "bundle-update --check" answer at once; the long ones (download, build) share one queue.
const INSTANT = new Set(['devices', 'build-info', 'model-detect']);
const LOCAL_QUEUE = '#local';
const LOCAL = new Set(['firmware-fetch', 'build', 'build-clean', 'bundle-update', 'music-scan',
  'settings-show', 'autoeq-search', 'spotify-client-id', 'spotify-login', 'spotify-status', 'spotify-logout', 'spotify-playlists']);
// Link commands with --device-id need no HiBy: they wait behind each other only.
const LINKS_QUEUE = '#links';
const LINK_COMMANDS = new Set(['link-ls', 'link-add', 'link-set', 'link-rm']);
const JOB_KEEP_MS = 10 * 60 * 1000;
const MAX_BODY = 64 * 1024;
// A job request may carry the Sync preview's choices: one short entry per file of a large plan.
const MAX_JOB_BODY = 16 * 1024 * 1024;
const CHOICES = new Set(['delete', 'keep', 'pull', 'computer', 'player', 'both', 'skip']);

const SECURITY_HEADERS = {
  'X-Content-Type-Options': 'nosniff',
  'Referrer-Policy': 'no-referrer',
  'Cache-Control': 'no-store',
  'Content-Security-Policy':
    "default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' data:; connect-src 'self'; frame-ancestors 'none'",
};

function safeEqual(a, b) {
  if (typeof a !== 'string' || typeof b !== 'string') return false;
  const x = Buffer.from(a);
  const y = Buffer.from(b);
  return x.length === y.length && timingSafeEqual(x, y);
}

// Get-PnpDevice for HiBy's vendor id (0x32BB) with the product string each device reported.
const USB_PS = "Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -like 'USB\\VID_32BB*' } | ForEach-Object { " +
  "$d = (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName 'DEVPKEY_Device_BusReportedDeviceDesc' -ErrorAction SilentlyContinue).Data; " +
  "[pscustomobject]@{ id = $_.InstanceId; cls = $_.Class; service = $_.Service; desc = $d } } | ConvertTo-Json -Compress";

export function windowsUsbQuery() {
  if (process.platform !== 'win32') return Promise.resolve(null);
  return new Promise((resolve) => {
    execFile('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command', USB_PS], { timeout: 8000, windowsHide: true },
      (err, stdout) => resolve(err ? null : String(stdout || '[]')));
  });
}

// The demo's own folders (byos-cli cache, settings, the made-up app update): one set per runner
// process, so demo runners never share state (the tests start several at once); a dead runner's
// set is removed by sweepStaleTemp.
function demoDir(kind) {
  return path.join(os.tmpdir(), `byos-desktop-mock-${process.pid}-${kind}`);
}

// Removes temporary upload folders left by runners that are no longer alive (a crash, or a
// kill during an upload). Each runner names its folders byos-desktop-<pid>-....
export function sweepStaleTemp(tmpdir = os.tmpdir()) {
  let removed = 0;
  let names = [];
  try { names = readdirSync(tmpdir); } catch { return 0; }
  for (const name of names) {
    const full = path.join(tmpdir, name);
    const m = /^byos-desktop-(\d+)-[A-Za-z0-9]{6}$/.exec(name) ?? /^byos-desktop-mock-(\d+)-(config|settings|home)$/.exec(name);
    if (m) {
      if (!pidGone(Number(m[1]))) continue;
    } else if (/^byos-desktop-[A-Za-z0-9]{6}$/.test(name)) {
      // The scaffold's first naming had no pid: only folders older than a day.
      try { if (Date.now() - statSync(full).mtimeMs < 86400000) continue; } catch { continue; }
    } else {
      continue;
    }
    try { rmSync(full, { recursive: true, force: true }); removed++; } catch { /* in use */ }
  }
  return removed;
}

function pidGone(pid) {
  if (pid === process.pid) return false;
  try {
    process.kill(pid, 0);
    return false;
  } catch (e) {
    return e.code === 'ESRCH';
  }
}

function send(res, status, body, type = 'application/json; charset=utf-8') {
  const data = typeof body === 'string' || Buffer.isBuffer(body) ? body : JSON.stringify(body);
  res.writeHead(status, { 'Content-Type': type, ...SECURITY_HEADERS });
  res.end(data);
}

async function readJson(req, limit = MAX_BODY) {
  let size = 0;
  const chunks = [];
  for await (const c of req) {
    size += c.length;
    if (size > limit) throw new UsageError('request too large');
    chunks.push(c);
  }
  if (!size) return {};
  try {
    const v = JSON.parse(Buffer.concat(chunks).toString('utf8'));
    if (v === null || typeof v !== 'object' || Array.isArray(v)) throw new Error();
    return v;
  } catch {
    throw new UsageError('body must be a JSON object');
  }
}

// The Sync preview's choices (DEC.json): item ids to a choice, and an optional policy per kind.
export function checkDecisions(d) {
  if (d === null || typeof d !== 'object' || Array.isArray(d)) throw new UsageError('decisions must be an object');
  const out = {};
  let n = 0;
  for (const [k, v] of Object.entries(d)) {
    if (k === 'policy') {
      if (v === null || typeof v !== 'object' || Array.isArray(v)) throw new UsageError('decisions.policy must be an object');
      const pol = {};
      for (const [kind, pv] of Object.entries(v)) {
        if (!['music', 'audiobooks', 'ebooks', 'video'].includes(kind) || !['keep', 'delete', 'ask'].includes(pv?.player_only)) {
          throw new UsageError('decisions.policy: {kind: {player_only: keep|delete|ask}}');
        }
        pol[kind] = { player_only: pv.player_only };
      }
      out.policy = pol;
      continue;
    }
    if (!/^[A-Za-z0-9_-]{1,64}$/.test(k) || !CHOICES.has(v)) throw new UsageError(`decisions: bad entry ${k.slice(0, 64)}`);
    if (++n > 500000) throw new UsageError('decisions: too many entries');
    out[k] = v;
  }
  return out;
}

export function createApp(options = {}) {
  const token = options.token ?? randomBytes(24).toString('hex');
  const resolved = resolveCli({ cli: options.cli, mock: options.mock, env: options.env });
  // The demo keeps its own byos-cli folder, so it never mixes with a real HiBy's cache.
  const config = options.config ?? (options.mock ? demoDir('config') : undefined);
  const globals = { config, adb: options.adb };
  const cache = path.join(config ?? cliConfigDir(options.env ?? process.env), 'cache');
  const settings = new Settings(options.settingsDir ?? (options.mock ? demoDir('settings') : defaultSettingsDir(options.env ?? process.env)));
  const incoming = options.incomingDir ?? defaultIncomingDir(options.env ?? process.env);
  const pickFolder = options.pickFolder ?? (options.mock ? demoFolder : windowsFolderPicker);
  const configDir = config ?? cliConfigDir(options.env ?? process.env);
  // Folders chosen in this window, by an opaque token: the page names a folder for link-add or
  // link-set only by its token, never by a path (design 10.2: the page never posts a path).
  const folders = new Map();
  const folderToken = (p) => {
    for (const [k, v] of folders) if (v === p) return k;
    const k = randomBytes(12).toString('hex');
    folders.set(k, p);
    return k;
  };
  // The app's own update: only the Windows program knows its version and home (the launcher
  // passes --app-version and --app-home); the demo uses a made-up release served from memory.
  const updater = options.updater ?? (options.mock
    ? demoUpdater()
    : new AppUpdater({ version: options.appVersion ?? null, home: options.appHome ?? null, osRelease: process.platform === 'win32' ? os.release() : null }));
  updater.cleanup();
  // The USB devices of HiBy's vendor id with the product string the player reported (Windows:
  // "bus reported device description"); null where it cannot be asked. The demo answers with a
  // player in storage mode, which names no model (both models report "R1" there).
  const usbQuery = options.usbQuery ?? (options.mock
    ? async () => JSON.stringify([{ id: 'USB\\VID_32BB&PID_0004\\HiBy_R1', cls: 'USB', service: 'USBSTOR', desc: 'R1' }])
    : windowsUsbQuery);
  // About › Permissions: what Windows lets ByOS do (lib/permissions.mjs)
  const permissions = options.permissions ?? (options.mock ? demoPermissions() : windowsPermissions(options, resolved));
  // This runner's id: a page that sees another one after a reconnect loads again (its jobs are gone)
  const boot = randomBytes(8).toString('hex');
  const jobs = new Map();
  // One queue per device spec: hibysync serves one session, so jobs for the same HiBy run one
  // at a time, while another HiBy is not held up. "devices" (discovery) needs no session and
  // runs at once. The spec is the text the UI sent ("" = byos-cli's default device).
  const queues = new Map(); // spec -> { running, waiting: [] }
  let port = 0;
  const jobOptions = {
    timeoutMs: options.timeoutMs, opTimeoutsMs: options.opTimeoutsMs,
    promptTimeoutMs: options.promptTimeoutMs, killGraceMs: options.killGraceMs, env: options.env,
  };
  for (const k of Object.keys(jobOptions)) if (jobOptions[k] === undefined) delete jobOptions[k];

  function pump(spec) {
    const q = queues.get(spec);
    if (!q || q.running) return;
    const job = q.waiting.shift();
    if (!job) { queues.delete(spec); return; }
    q.running = job;
    job.once('end', () => {
      q.running = null;
      pump(spec);
    });
    job.start();
  }

  function startJob(command, params, cleanup) {
    if (resolved.error) throw Object.assign(new Error(resolved.error), { status: 503 });
    const args = buildArgs(command, params, globals);
    const job = new Job(resolved, args, jobOptions);
    job.command = command;
    job.spec = LOCAL.has(command) ? LOCAL_QUEUE
      : LINK_COMMANDS.has(command) && params.deviceId ? LINKS_QUEUE
        : typeof params.device === 'string' ? params.device : '';
    job.state = 'queued';
    if (cleanup) job.once('end', cleanup);
    // Every job, however it ends (run, cancelled while queued, shut down), is forgotten later.
    job.once('end', () => setTimeout(() => jobs.delete(job.id), options.jobKeepMs ?? JOB_KEEP_MS).unref());
    jobs.set(job.id, job);
    // Spotify sign-in: the runner opens Spotify's own page in the user's browser (never another
    // address); the browser comes back to byos-cli's loopback listener.
    if (command === 'spotify-login') {
      job.on('event', (ev) => {
        if (ev.event !== 'open_url' || typeof ev.url !== 'string') return;
        if (/^https:\/\/accounts\.spotify\.com\/authorize\?/.test(ev.url)) (options.openUrl ?? openWindow)(ev.url);
      });
    }
    if (INSTANT.has(command)) {
      job.start();
      return job;
    }
    if (!queues.has(job.spec)) queues.set(job.spec, { running: null, waiting: [] });
    queues.get(job.spec).waiting.push(job);
    pump(job.spec);
    return job;
  }

  // Ends a job that never started (cancel while queued, shutdown).
  function dropQueued(job, message) {
    const q = queues.get(job.spec);
    if (q) {
      const i = q.waiting.indexOf(job);
      if (i >= 0) q.waiting.splice(i, 1);
    }
    job.state = 'done';
    job.final = { v: 1, event: 'error', t: 0, ok: false, code: 'cancelled', message };
    job.events.push(job.final);
    job.emit('event', job.final);
    job.emit('end', job.final);
  }

  function hostOk(req) {
    const host = req.headers.host ?? '';
    return host === `127.0.0.1:${port}` || host === `localhost:${port}`;
  }

  // The cookie name carries the port, because browsers share cookies between ports.
  const cookieName = () => `byos_${port}`;

  function cookieOk(req) {
    const want = `${cookieName()}=${token}`;
    return (req.headers.cookie ?? '').split(/;\s*/).some((c) => safeEqual(c, want));
  }

  function tokenOk(req, url) {
    return safeEqual(req.headers['x-byos-token'], token) ||
      safeEqual(url.searchParams.get('token'), token) || cookieOk(req);
  }

  async function handle(req, res) {
    const url = new URL(req.url, 'http://127.0.0.1');
    if (!hostOk(req)) return send(res, 421, { error: 'wrong host' });

    // The page itself holds the token, so it is only served to whoever already has it: the
    // window opens /?t=TOKEN, which sets an HttpOnly cookie and redirects to /.
    if (req.method === 'GET' && url.pathname === '/') {
      if (url.searchParams.has('t')) {
        if (!safeEqual(url.searchParams.get('t'), token)) return send(res, 403, 'Wrong or old address. Use the one the runner printed.', 'text/plain; charset=utf-8');
        // Other query parameters (?lang=, ?demo=) are kept; the address fragment is kept by the browser.
        const rest = new URLSearchParams(url.searchParams);
        rest.delete('t');
        const query = rest.toString();
        res.writeHead(303, {
          Location: query ? `/?${query}` : '/',
          'Set-Cookie': `${cookieName()}=${token}; HttpOnly; SameSite=Strict; Path=/`,
          ...SECURITY_HEADERS,
        });
        return res.end();
      }
      if (!cookieOk(req)) return send(res, 403, 'Open the address the runner printed (it ends in ?t=...).', 'text/plain; charset=utf-8');
    }

    if (req.method === 'GET' && Object.hasOwn(STATIC, url.pathname)) {
      const [file, type] = STATIC[url.pathname];
      let body = readFileSync(path.join(UI_DIR, file));
      if (file === 'index.html') body = body.toString('utf8').replace('__BYOS_TOKEN__', token);
      return send(res, 200, body, type);
    }
    if (!url.pathname.startsWith('/api/')) return send(res, 404, { error: 'not found' });
    if (!tokenOk(req, url)) return send(res, 403, { error: 'bad token' });
    const origin = req.headers.origin;
    if (origin && origin !== `http://127.0.0.1:${port}` && origin !== `http://localhost:${port}`) {
      return send(res, 403, { error: 'bad origin' });
    }

    const m = url.pathname.match(/^\/api\/jobs\/(\d+)(\/events|\/answer|\/cancel)?$/);
    try {
      if (req.method === 'GET' && url.pathname === '/api/info') {
        return send(res, 200, {
          cli: resolved.error ? null : { kind: resolved.kind, where: resolved.where },
          error: resolved.error ?? null,
          mock: !!options.mock,
          platform: process.platform,
          version: updater.version,
          boot,
          // the Windows program: "installed" (ByOS-Setup.exe) or "portable" (ByOS.exe alone)
          install: options.installMode ?? null,
        });
      }
      // ---- About › Permissions: the state of each (read-only), and the fixes the page may ask for.
      // The page names no program, rule or path: only which fix.
      if (url.pathname.startsWith('/api/permissions')) {
        if (req.method === 'GET' && url.pathname === '/api/permissions') return send(res, 200, await permissions.status());
        if (req.method !== 'POST') return send(res, 404, { error: 'not found' });
        const body = await readJson(req);
        if (url.pathname === '/api/permissions/firewall') return send(res, 200, await permissions.allowFirewall());
        if (url.pathname === '/api/permissions/open') {
          if (!['network', 'devices'].includes(body.what)) throw new UsageError('what: network or devices');
          permissions.open(body.what);
          return send(res, 200, { ok: true });
        }
        return send(res, 404, { error: 'not found' });
      }
      // ---- the app's own update (lib/app-update.mjs). The page only says what to do: no path,
      // link or file name is ever taken from it.
      if (url.pathname.startsWith('/api/app-update')) {
        if (req.method === 'GET' && url.pathname === '/api/app-update') return send(res, 200, updater.status());
        if (req.method !== 'POST') return send(res, 404, { error: 'not found' });
        const body = await readJson(req);
        switch (url.pathname) {
          case '/api/app-update/check':
            // quiet: the daily check when the window opens; nothing happens if it is not due
            if (body.quiet === true && !updater.due()) return send(res, 200, updater.status());
            return send(res, 200, await updater.check({ quiet: body.quiet === true }));
          case '/api/app-update/download':
            updater.download().catch(() => {});
            return send(res, 202, updater.status());
          case '/api/app-update/cancel':
            updater.cancel();
            return send(res, 200, updater.status());
          case '/api/app-update/auto':
            if (typeof body.on !== 'boolean') throw new UsageError('on must be true or false');
            updater.saveSettings({ auto: body.on });
            return send(res, 200, updater.status());
          case '/api/app-update/betas':
            if (typeof body.on !== 'boolean') throw new UsageError('on must be true or false');
            return send(res, 200, updater.setBetas(body.on));
          // the version list of About (GitHub's list, read once for the check and the list)
          case '/api/app-update/versions':
            return send(res, 200, await updater.listVersions());
          // one listed version, from its signed index (the page names it only by its version)
          case '/api/app-update/version':
            if (typeof body.version !== 'string') throw new UsageError('version must be a string');
            return send(res, 200, await updater.versionInfo(body.version));
          // install exactly that version (an older one too): checked like an update, then downloaded
          case '/api/app-update/pick':
            if (typeof body.version !== 'string') throw new UsageError('version must be a string');
            return send(res, 202, await updater.pick(body.version));
          case '/api/app-update/install': {
            const r = await updater.apply();
            // the demo has no launcher: the files are written, nothing restarts
            const restarting = !options.mock && !!options.appHome;
            send(res, 200, { ...updater.status(), restarting, version: r.version });
            if (restarting) setTimeout(() => options.onRestart?.(), 300).unref?.();
            return undefined;
          }
          default:
            return send(res, 404, { error: 'not found' });
        }
      }
      if (req.method === 'POST' && url.pathname === '/api/companion/upload') return await companionUpload(req, res);
      // ---- ByOS backups: the folder they are kept in (any folder, Google Drive's too), a file to restore
      if (req.method === 'GET' && url.pathname === '/api/backup/folder') return send(res, 200, backupFolderInfo());
      if (req.method === 'POST' && url.pathname === '/api/backup/folder') {
        const picked = await pickFolder('backup');
        if (picked) { const v = settings.read(); v.backupFolder = picked; settings.write(v); }
        return send(res, 200, backupFolderInfo());
      }
      if (req.method === 'POST' && url.pathname === '/api/backup/upload') return await backupUpload(req, res);
      if (req.method === 'GET' && url.pathname === '/api/companion/file') return companionFile(res, url.searchParams.get('kind'), url.searchParams.get('name'));
      if (req.method === 'POST' && url.pathname === '/api/jobs') {
        const body = await readJson(req, MAX_JOB_BODY);
        if (body.command === 'put') throw new UsageError('use /api/upload');
        if (body.command === 'firmware-fetch' && body.params?.from !== undefined) throw new UsageError('use /api/firmware');
        const command = String(body.command ?? '');
        const job = startJob(command, mediaParams(command, body.params ?? {}));
        return send(res, 202, { id: job.id });
      }
      // ---- Library and Music tabs: the files byos-cli made in its cache, the music folders
      const cm = url.pathname.match(/^\/api\/(library|art)\/([^/]+)$/);
      if (req.method === 'GET' && (cm || url.pathname === '/api/catalog' || url.pathname === '/api/plan')) {
        // /api/plan?check=1: the idle check's own plan (it never replaces the plan of the preview)
        const kind = cm ? cm[1] : url.pathname === '/api/plan' && url.searchParams.get('check') === '1' ? 'plan-check' : url.pathname.slice(5);
        const file = cacheFile(cache, kind, cm ? decodeURIComponent(cm[2]) : undefined);
        if (!file) return send(res, 400, { error: 'bad name' });
        let buf;
        try { buf = readFileSync(file); } catch { return send(res, 404, { error: 'none yet' }); }
        if (kind !== 'art') return send(res, 200, buf);
        const type = imageType(buf);
        if (!type) return send(res, 404, { error: 'not an image' });
        res.writeHead(200, { 'Content-Type': type, ...SECURITY_HEADERS, 'Cache-Control': 'private, max-age=604800' });
        return res.end(buf);
      }
      // ---- Library (podcasts, audiobooks, ebooks, videos) and Organize: byos-cli's files, by device id
      const om = url.pathname.match(/^\/api\/(content|organize)\/([0-9a-f]{4,64})(?:\/([a-z-]+)(?:\/([0-9a-f]{16}))?)?$/);
      if (req.method === 'GET' && om) {
        const file = organizeFile(cache, om[1], om[2], om[3], om[4]);
        if (!file) return send(res, 400, { error: 'bad name' });
        let buf;
        try { buf = readFileSync(file); } catch { return send(res, 404, { error: 'none yet' }); }
        if (file.endsWith('.json')) return send(res, 200, buf);
        if (file.endsWith('.lrc')) { res.writeHead(200, { 'Content-Type': 'text/plain; charset=utf-8', ...SECURITY_HEADERS }); return res.end(buf); }
        const type = imageType(buf);
        if (!type) return send(res, 404, { error: 'not an image' });
        res.writeHead(200, { 'Content-Type': type, ...SECURITY_HEADERS, 'Cache-Control': 'no-cache' });
        return res.end(buf);
      }
      if (req.method === 'GET' && url.pathname === '/api/sources') return send(res, 200, { sources: settings.sources() });
      // ---- Sync tab: a folder for a link (by token), and the Music tab's folders to migrate
      if (req.method === 'POST' && url.pathname === '/api/links/pick') {
        // the kind only words the dialog ("Choose your music folder"); the folder is the user's choice
        const { kind } = await readJson(req);
        const picked = await pickFolder(FOLDER_KINDS[kind] ? kind : 'music');
        if (!picked) return send(res, 200, { folder: null });
        return send(res, 200, { folder: folderToken(picked), name: path.basename(picked) || picked, path: picked });
      }
      if (req.method === 'GET' && url.pathname === '/api/migration') {
        const id = url.searchParams.get('device') ?? '';
        if (!DEVICE_ID.test(id)) throw new UsageError('device: a device id');
        const done = (settings.read().migrated ?? []).includes(id);
        const sources = settings.sources().map((s) => ({ ...s, folder: s.exists ? folderToken(s.path) : null, name: path.basename(s.path) }));
        return send(res, 200, { migrated: done, sources });
      }
      if (req.method === 'POST' && url.pathname === '/api/migration/done') {
        const body = await readJson(req);
        if (!DEVICE_ID.test(body.device ?? '')) throw new UsageError('device: a device id');
        const v = settings.read();
        v.migrated = [...new Set([...(Array.isArray(v.migrated) ? v.migrated : []), body.device])];
        settings.write(v);
        return send(res, 200, { ok: true });
      }
      if (req.method === 'POST' && url.pathname === '/api/pick-folder') {
        const picked = await pickFolder();
        if (!picked) return send(res, 200, { picked: null, sources: settings.sources() });
        return send(res, 200, { picked, sources: settings.addSource(picked) });
      }
      if (req.method === 'DELETE' && url.pathname === '/api/sources') {
        const body = await readJson(req);
        const gone = settings.sources().find((s) => s.path === body.path);
        const list = settings.removeSource(body.path);
        // a folder of dropped files belongs to the runner: removed with its entry
        if (gone?.temp && gone.path.startsWith(incoming + path.sep)) rmSync(gone.path, { recursive: true, force: true });
        return send(res, 200, { sources: list });
      }
      if (req.method === 'POST' && url.pathname === '/api/incoming') return await incomingFile(req, res, url);
      if (req.method === 'POST' && url.pathname === '/api/incoming/done') {
        const session = url.searchParams.get('session') ?? '';
        if (!SESSION.test(session)) throw new UsageError('bad session');
        const dir = path.join(incoming, session);
        if (!isDir(dir)) throw new UsageError('nothing was dropped');
        return send(res, 200, { sources: settings.addSource(dir, true) });
      }
      if (req.method === 'POST' && url.pathname === '/api/upload') {
        return await upload(req, res, url);
      }
      if (req.method === 'POST' && url.pathname === '/api/firmware') {
        return await firmwareUpload(req, res, url);
      }
      // the HiBy players on USB as Windows describes them (model detection in storage/DAC mode)
      if (req.method === 'GET' && url.pathname === '/api/usb-players') {
        const text = await usbQuery();
        return send(res, 200, { supported: text !== null, devices: text === null ? [] : parsePnp(text) });
      }
      if (m) {
        const job = jobs.get(m[1]);
        if (!job) return send(res, 404, { error: 'no such job' });
        if (req.method === 'GET' && m[2] === '/events') return streamEvents(job, req, res);
        if (req.method === 'GET' && !m[2]) {
          return send(res, 200, { id: job.id, state: job.state, final: job.final, events: job.events });
        }
        if (req.method === 'POST' && m[2] === '/answer') {
          const body = await readJson(req);
          return send(res, job.answer(body.answer ?? null) ? 200 : 409, { ok: true });
        }
        if (req.method === 'POST' && m[2] === '/cancel') {
          if (job.state === 'queued') {
            dropQueued(job, 'Cancelled before it started');
            return send(res, 200, { ok: true });
          }
          return send(res, job.cancel() ? 200 : 409, { ok: true });
        }
      }
      return send(res, 404, { error: 'not found' });
    } catch (e) {
      if (e instanceof UsageError) return send(res, e.code === 'plan_changed' ? 409 : 400, e.code ? { error: e.message, code: e.code } : { error: e.message });
      if (e instanceof UpdateError) return send(res, 409, { error: e.message, code: e.code });
      return send(res, e.status ?? 500, { error: e.message });
    }
  }

  // Server-sent events: everything so far, then live events, then "end".
  function streamEvents(job, req, res) {
    res.writeHead(200, {
      'Content-Type': 'text/event-stream; charset=utf-8',
      Connection: 'keep-alive',
      ...SECURITY_HEADERS,
    });
    const write = (ev) => res.write(`data: ${JSON.stringify(ev)}\n\n`);
    const end = () => {
      res.write(`event: end\ndata: ${JSON.stringify(job.final)}\n\n`);
      res.end();
    };
    res.write(`event: state\ndata: ${JSON.stringify({ state: job.state })}\n\n`);
    for (const ev of job.events) write(ev);
    if (job.state === 'done') return end();
    job.on('event', write);
    job.once('end', end);
    req.on('close', () => {
      job.off('event', write);
      job.off('end', end);
    });
  }

  // Receives one file from the browser into a private temporary folder, then runs
  // "byos-cli put" on it. The temporary copy is deleted when the job ends.
  async function upload(req, res, url) {
    const name = (url.searchParams.get('name') ?? '').normalize('NFC');
    const dir = url.searchParams.get('dir') ?? '';
    const device = url.searchParams.get('device') ?? undefined;
    const mode = url.searchParams.get('mode') ?? 'skip-identical';
    if (checkPath(name) || name.includes('/')) throw new UsageError(`invalid file name "${name}"`);
    const length = Number(req.headers['content-length']);
    if (!Number.isFinite(length) || length < 0 || length > MAX_UPLOAD) throw new UsageError('bad Content-Length');
    // The original file's modification time (File.lastModified, ms), so byos-cli sends that
    // and not the time of the temporary copy (music sync compares mtimes).
    let mtimeMs = null;
    if (url.searchParams.has('mtime')) {
      mtimeMs = Number(url.searchParams.get('mtime'));
      if (!Number.isSafeInteger(mtimeMs) || mtimeMs < 0 || mtimeMs > 4102444800000) {
        throw new UsageError('mtime: milliseconds since 1970, up to 2100');
      }
    }
    // Check everything before taking the body, so nothing is written for a refused request.
    if (resolved.error) throw Object.assign(new Error(resolved.error), { status: 503 });
    buildArgs('put', { local: [path.join(os.tmpdir(), 'x')], dir, device, mode }, globals);
    const tmp = mkdtempSync(path.join(os.tmpdir(), `byos-desktop-${process.pid}-`));
    const cleanup = () => rmSync(tmp, { recursive: true, force: true });
    const local = path.join(tmp, name);
    let job;
    try {
      await pipeline(req, createWriteStream(local, { flags: 'wx' }));
      if (mtimeMs !== null) utimesSync(local, new Date(), new Date(mtimeMs));
      job = startJob('put', { local: [local], dir, device, mode }, cleanup);
    } catch (e) {
      cleanup();
      throw e;
    }
    return send(res, 202, { id: job.id });
  }

  // The page never names files on this computer: music folders come from the links (or the
  // settings), a link's folder from a picked token, the plan and decisions live in the cache.
  function mediaParams(command, p) {
    if (p === null || typeof p !== 'object' || Array.isArray(p)) throw new UsageError('params must be an object');
    const { catalog: _c, plan: _p, sources: _s, local: _l, out: _o, decisions, folder, check, runId, ...rest } = p;
    switch (command) {
      case 'music-scan': {
        const dirs = musicFolders();
        if (!dirs.length) throw new UsageError('choose a music folder first');
        return { ...rest, sources: dirs };
      }
      case 'link-add':
      case 'link-set': {
        const out = { ...rest };
        if (folder !== undefined && folder !== null) {
          const dir = typeof folder === 'string' ? folders.get(folder) : undefined;
          if (!dir) throw new UsageError('folder: choose the folder again');
          out.local = dir;
        } else if (command === 'link-add') throw new UsageError('link-add: choose a folder first');
        return out;
      }
      case 'sync-plan': {
        // linked folders; the plan goes to the runner's cache, where /api/plan reads it. The Sync
        // tab's quiet idle check ({check: true}) writes its own file: only the plan the user opened
        // in the preview is the one sync-apply reads.
        const { select: _x, selection: _y, dest: _d, layout: _la, covers: _co, removeUnselected: _r, ...keep } = rest;
        const out = { ...keep, out: cacheFile(cache, check === true ? 'plan-check' : 'plan') };
        mkdirSync(path.dirname(out.out), { recursive: true });
        return out;
      }
      case 'sync-apply': {
        // The choices name items of one plan (i1, i2… are numbered per plan): they are only sent
        // with the plan they were made on. The page names it by its run_id; the plan is copied
        // first, so a later sync-plan cannot change it under byos-cli.
        const hasChoices = decisions !== undefined && decisions !== null && Object.keys(decisions).some((k) => k !== 'policy');
        if (hasChoices && runId === undefined) throw new UsageError('sync-apply: runId (the plan the choices were made on) is required with decisions');
        let planFile = cacheFile(cache, 'plan');
        if (runId !== undefined) {
          if (typeof runId !== 'string' || !/^[A-Za-z0-9_.:-]{1,80}$/.test(runId)) throw new UsageError('runId: the run_id of the plan');
          let cur = null;
          try { cur = JSON.parse(readFileSync(planFile, 'utf8'))?.run_id ?? null; } catch { /* no plan */ }
          if (cur !== runId) {
            throw Object.assign(new UsageError('the changes were looked up again since this preview was made; review them again'), { code: 'plan_changed' });
          }
          const copy = cacheFile(cache, 'plan-apply');
          mkdirSync(path.dirname(copy), { recursive: true });
          copyFileSync(planFile, copy);
          planFile = copy;
        }
        const out = { ...rest, linked: true, plan: planFile };
        if (decisions !== undefined) {
          const f = path.join(cache, 'sync', 'decisions.json');
          mkdirSync(path.dirname(f), { recursive: true });
          writeFileSync(f, JSON.stringify(checkDecisions(decisions)));
          out.decisions = f;
        }
        return out;
      }
      // ---- companion sync: a backup to restore is named by the token /api/companion/upload gave;
      // the import's choices are written to the runner's cache.
      // ---- ByOS backups: pulled into the backup folder; a file to check or send by its upload token
      case 'backup-create': {
        if (!rest.pull) return rest;
        const { pull: _p, ...keep } = rest;
        return { ...keep, out: backupFolder() };
      }
      case 'backup-pull':
        return { ...rest, out: backupFolder() };
      case 'backup-show':
      case 'backup-push': {
        const { file, ...keep } = rest;
        const f = typeof file === 'string' ? uploads.get(file) : undefined;
        if (!f) throw new UsageError('choose the backup file again');
        return { ...keep, file: f };
      }
      case 'settings-show':
      case 'settings-restore': {
        const { file, ...keep } = rest;
        const f = typeof file === 'string' ? uploads.get(file) : undefined;
        if (!f) throw new UsageError('choose the backup file again');
        return { ...keep, file: f };
      }
      case 'settings-backup': {
        const dir = path.join(configDir, 'backups');
        mkdirSync(dir, { recursive: true });
        const stamp = new Date().toISOString().replace(/:/g, '-').replace(/\..*$/, '');
        return { ...rest, out: path.join(dir, `HiBy ${stamp}.byos-settings`) };
      }
      // ---- Organize: the items to look up and the changes to send are written to the cache
      case 'org-fetch': {
        const { keys, ...keep } = rest;
        if (keys === undefined) return keep;
        if (!Array.isArray(keys) || keys.length > 500 || keys.some((k) => typeof k !== 'string' || !/^[0-9a-f]{16}$/.test(k))) throw new UsageError('keys: up to 500 item keys');
        const f = path.join(cache, 'organize', `items-${keep.kind === 'lyrics' ? 'lyrics' : 'covers'}.json`);
        mkdirSync(path.dirname(f), { recursive: true });
        writeFileSync(f, JSON.stringify(keys));
        return { ...keep, items: f };
      }
      case 'org-apply': {
        const { changes, ...keep } = rest;
        const f = path.join(cache, 'organize', 'plan.json');
        mkdirSync(path.dirname(f), { recursive: true });
        writeFileSync(f, JSON.stringify(checkChanges(changes)));
        return { ...keep, plan: f };
      }
      case 'spotify-import': {
        const { choices, ...keep } = rest;
        if (choices === undefined || choices === null) return keep;
        if (typeof choices !== 'object' || Array.isArray(choices)) throw new UsageError('choices: an object');
        const clean = {};
        for (const [k, v] of Object.entries(choices)) {
          if (!/^(pos:\d{1,6}|[A-Za-z0-9]{10,40})$/.test(k) || typeof v !== 'string' || (v !== 'skip' && checkPath(v))) throw new UsageError('choices: bad entry');
          clean[k] = v;
        }
        const f = path.join(cache, 'spotify', 'choices.json');
        mkdirSync(path.dirname(f), { recursive: true });
        writeFileSync(f, JSON.stringify(clean));
        return { ...keep, choices: f };
      }
      default:
        return rest;
    }
  }

  // Backups the user picked in this window, by an opaque token (the page never names a file).
  const uploads = new Map();
  // ByOS backups: the folder the user chose (remembered in the settings), else config/backups
  function backupFolder() {
    const chosen = settings.read().backupFolder;
    const dir = typeof chosen === 'string' && path.isAbsolute(chosen) && isDir(chosen) ? chosen : path.join(configDir, 'backups');
    mkdirSync(dir, { recursive: true });
    return dir;
  }
  function backupFolderInfo() {
    const chosen = settings.read().backupFolder;
    const ok = typeof chosen === 'string' && path.isAbsolute(chosen) && isDir(chosen);
    const dir = backupFolder();
    let files = [];
    try {
      files = readdirSync(dir).filter((n) => /^byos-backup.*\.tar$/.test(n)).map((n) => ({ name: n, size: statSync(path.join(dir, n)).size }))
        .sort((x, y) => (y.name.replace(/^\D+/, '') > x.name.replace(/^\D+/, '') ? 1 : -1)).slice(0, 50);
    } catch { /* none */ }
    return { path: dir, chosen: ok, name: path.basename(dir), files };
  }
  async function backupUpload(req, res) {
    const length = Number(req.headers['content-length']);
    if (!Number.isFinite(length) || length <= 0 || length > 20 * 1024 * 1024) throw new UsageError('a ByOS backup is at most 20 MB');
    const dir = path.join(os.tmpdir(), `byos-desktop-${process.pid}-companion`);
    mkdirSync(dir, { recursive: true });
    const k = randomBytes(12).toString('hex');
    const name = String(req.headers['x-byos-name'] ?? '');
    const f = path.join(dir, /^byos-backup(-auto|-before-restore)?-\d{8}-\d{4}(-\d{1,2})?\.tar$/.test(name) ? `${k}-${name}` : `${k}.tar`);
    await pipeline(req, createWriteStream(f, { flags: 'wx' }));
    uploads.set(k, f);
    return send(res, 200, { token: k });
  }
  async function companionUpload(req, res) {
    const length = Number(req.headers['content-length']);
    if (!Number.isFinite(length) || length <= 0 || length > 512 * 1024) throw new UsageError('a settings backup is at most 512 KB');
    const dir = path.join(os.tmpdir(), `byos-desktop-${process.pid}-companion`);
    mkdirSync(dir, { recursive: true });
    const k = randomBytes(12).toString('hex');
    const f = path.join(dir, `${k}.byos-settings`);
    await pipeline(req, createWriteStream(f, { flags: 'wx' }));
    uploads.set(k, f);
    return send(res, 200, { token: k });
  }

  // A file byos-cli made for the user: a backup (config/backups) or a missing-songs list
  // (cache/spotify), by plain name only, inside those folders.
  function companionFile(res, kind, name) {
    const dir = kind === 'backup' ? path.join(configDir, 'backups') : kind === 'missing' ? path.join(cache, 'spotify') : null;
    if (!dir || typeof name !== 'string' || !/^[^\\/:*?"<>|]{1,200}$/.test(name) || name.startsWith('.')) return send(res, 400, { error: 'bad name' });
    let body;
    try { body = readFileSync(path.join(dir, name)); } catch { return send(res, 404, { error: 'not found' }); }
    const type = kind === 'backup' ? 'text/plain; charset=utf-8' : name.endsWith('.m3u8') ? 'audio/x-mpegurl; charset=utf-8' : 'text/csv; charset=utf-8';
    res.writeHead(200, { ...SECURITY_HEADERS, 'Content-Type': type,
      'Content-Disposition': `attachment; filename*=UTF-8''${encodeURIComponent(name)}` });
    return res.end(body);
  }

  // The music and audiobook folders of every HiBy's links (byos-cli's links.json files), for the
  // computer's library in the sidebar; before any link, the Music tab's folders.
  function musicFolders() {
    const dirs = [];
    const seen = new Set();
    const add = (p) => {
      if (typeof p !== 'string' || !path.isAbsolute(p) || !isDir(p)) return;
      const k = path.resolve(p).toLowerCase();
      if (!seen.has(k)) { seen.add(k); dirs.push(p); }
    };
    let devs = [];
    try { devs = readdirSync(path.join(configDir, 'sync')); } catch { /* no links yet */ }
    for (const d of devs) {
      if (!DEVICE_ID.test(d)) continue;
      let lf;
      try { lf = JSON.parse(readFileSync(path.join(configDir, 'sync', d, 'links.json'), 'utf8')); } catch { continue; }
      for (const l of Array.isArray(lf?.links) ? lf.links : []) {
        if (!l || l.enabled === false || !['music', 'audiobooks'].includes(l.kind)) continue;
        add(typeof l.local === 'string' ? l.local : l.local?.path);
      }
    }
    if (!dirs.length) for (const s of settings.sources()) if (s.exists) add(s.path);
    return dirs.slice(0, 32);
  }

  // One file dropped on the Music tab, streamed into the drop's own folder under "incoming"
  // (the browser has no paths: the folder then becomes a temporary music source).
  async function incomingFile(req, res, url) {
    const target = incomingTarget(incoming, url.searchParams.get('session'), url.searchParams.get('rel'));
    if (!target) throw new UsageError('bad session or name');
    const length = Number(req.headers['content-length']);
    if (!Number.isFinite(length) || length < 0 || length > MAX_INCOMING) throw new UsageError('bad Content-Length');
    mkdirSync(path.dirname(target.full), { recursive: true });
    try {
      await pipeline(req, createWriteStream(target.full, { flags: 'w' }));
      if (url.searchParams.has('mtime')) {
        const ms = Number(url.searchParams.get('mtime'));
        if (Number.isSafeInteger(ms) && ms > 0 && ms < 4102444800000) utimesSync(target.full, new Date(), new Date(ms));
      }
    } catch (e) {
      rmSync(target.full, { force: true });
      throw e;
    }
    return send(res, 200, { ok: true });
  }

  // Receives an official firmware file the user picked into a private temporary folder, then
  // runs "byos-cli firmware-fetch --from" on it: byos-cli checks it (size, MD5, SHA-256) and
  // keeps its own copy. The temporary copy is deleted when the job ends.
  async function firmwareUpload(req, res, url) {
    // the player the user chose: byos-cli then says when the file is another player's firmware
    const model = url?.searchParams.get('model') || undefined;
    if (model !== undefined && !/^[a-z0-9_]{1,32}$/.test(model)) throw new UsageError('model: a player id');
    const length = Number(req.headers['content-length']);
    if (!Number.isFinite(length) || length <= 0 || length > MAX_FIRMWARE) throw new UsageError('bad Content-Length');
    if (resolved.error) throw Object.assign(new Error(resolved.error), { status: 503 });
    const tmp = mkdtempSync(path.join(os.tmpdir(), `byos-desktop-${process.pid}-`));
    const cleanup = () => rmSync(tmp, { recursive: true, force: true });
    const local = path.join(tmp, 'firmware.upt');
    let job;
    try {
      await pipeline(req, createWriteStream(local, { flags: 'wx' }));
      job = startJob('firmware-fetch', { from: local, model }, cleanup);
    } catch (e) {
      cleanup();
      throw e;
    }
    return send(res, 202, { id: job.id });
  }

  const server = http.createServer((req, res) => {
    handle(req, res).catch((e) => {
      if (!res.headersSent) send(res, 500, { error: e.message });
      else res.destroy();
    });
  });

  return {
    server,
    token,
    boot,
    resolved,
    updater,
    jobs,
    cache,
    settings,
    listen(p = 0, host = '127.0.0.1') {
      return new Promise((resolve, reject) => {
        server.once('error', reject);
        server.listen(p, host, () => {
          port = server.address().port;
          resolve(`http://127.0.0.1:${port}/`);
        });
      });
    },
    // Stops every job and waits until each one has ended (and its temporary upload is gone),
    // at most until the kill grace period is over, then closes the server.
    async close() {
      const ending = [];
      for (const job of jobs.values()) {
        if (job.state === 'queued') dropQueued(job, 'The runner was closed');
        else if (job.state === 'running') {
          ending.push(new Promise((r) => job.once('end', r)));
          job.cancel('shutdown');
        }
      }
      const grace = (options.killGraceMs ?? 5000) + 2000;
      await Promise.race([Promise.all(ending), new Promise((r) => setTimeout(r, grace).unref())]);
      await new Promise((resolve) => {
        server.close(() => resolve());
        server.closeAllConnections?.(); // open event streams
      });
    },
  };
}

const FOLDER_KINDS = {
  music: ['Music', 'Choose your music folder for ByOS'],
  backup: ['ByOS backups', 'Choose where to keep your ByOS backups (for example your Google Drive folder)'],
  audiobooks: ['Audiobooks', 'Choose your audiobooks folder for ByOS'],
  ebooks: ['Books', 'Choose your books folder for ByOS'],
  video: ['Videos', 'Choose your video folder for ByOS'],
};

// Windows' own folder dialog, through PowerShell (no extra package). Resolves the chosen
// folder, or null when the user closed the dialog.
function windowsFolderPicker(kind = 'music') {
  if (process.platform !== 'win32') return Promise.resolve(null);
  const script = [
    'Add-Type -AssemblyName System.Windows.Forms',
    '[Console]::OutputEncoding = [Text.Encoding]::UTF8',
    '$owner = New-Object System.Windows.Forms.Form -Property @{ TopMost = $true; ShowInTaskbar = $false }',
    '$d = New-Object System.Windows.Forms.FolderBrowserDialog',
    `$d.Description = "${FOLDER_KINDS[kind]?.[1] ?? FOLDER_KINDS.music[1]}"`,
    '$d.ShowNewFolderButton = $false',
    'if ($d.ShowDialog($owner) -eq [System.Windows.Forms.DialogResult]::OK) { Write-Output $d.SelectedPath }',
  ].join('; ');
  return new Promise((resolve) => {
    const child = spawn('powershell.exe', ['-NoProfile', '-STA', '-NonInteractive', '-Command', script], { windowsHide: true });
    let out = '';
    child.stdout.on('data', (c) => { out += c.toString('utf8'); });
    child.on('error', () => resolve(null));
    child.on('close', () => {
      const p = out.trim().split(/\r?\n/).pop()?.trim();
      resolve(p && path.isAbsolute(p) && isDir(p) ? p : null);
    });
  });
}

// The demo's "folder picker": a folder in the temporary folder (the fake byos-cli invents its music).
function demoFolder(kind = 'music') {
  const d = path.join(os.tmpdir(), 'byos-demo-music', FOLDER_KINDS[kind]?.[0] ?? 'Music');
  mkdirSync(d, { recursive: true });
  return Promise.resolve(d);
}

// The demo's app update: version 0.9.0 finds a signed 0.9.1 served from memory (no network); the
// list also has two betas of 0.10.0 (pre-releases) and an older 0.8.0, for the Beta Versions
// switch and the version list. BYOS_MOCK_APP_UPDATE=none: the demo app is already the newest.
// BYOS_MOCK_APP_VERSION=0.10.0-beta: the demo app says it is that version (a beta: betas on).
function demoUpdater() {
  const none = process.env.BYOS_MOCK_APP_UPDATE === 'none';
  const current = /^\d+\.\d+\.\d+(-beta(\.\d+)?)?$/.test(process.env.BYOS_MOCK_APP_VERSION ?? '') ? process.env.BYOS_MOCK_APP_VERSION : '0.9.0';
  const others = DEMO_OTHERS.filter((v) => v.version !== current);
  const d = demoRelease({ current, latest: none ? current : '0.9.1', others });
  const home = demoDir('home');
  rmSync(path.join(home, 'updates'), { recursive: true, force: true });
  return new AppUpdater({ version: d.current, home, keys: [d.key.pub], api: DEMO_API, downloads: DEMO_DOWNLOADS, fetch: d.fetch });
}

// About › Permissions on Windows. javaPath: the java.exe byos-cli runs on (the program's own
// runtime). The fix runs the program's elevated helper, "ByOS.exe --firewall add": one UAC prompt,
// one fixed rule (lib/permissions.mjs, desktop/windows/launcher.c firewall_helper).
function windowsPermissions(options, resolved) {
  const appDir = options.appDir ?? null;
  const javaPath = appDir ? path.join(appDir, 'runtime', 'java', 'bin', 'java.exe')
    : resolved.kind === 'jar' && path.isAbsolute(resolved.program ?? '') ? `${resolved.program.replace(/\.exe$/i, '')}.exe` : null;
  const ps = (script, timeout) => new Promise((resolve) => {
    execFile('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command', script], { timeout, windowsHide: true, maxBuffer: 1 << 20 },
      (err, stdout) => resolve({ err, code: err?.code ?? 0, out: String(stdout ?? '') }));
  });
  async function status() {
    if (process.platform !== 'win32' || !javaPath) return { supported: false };
    const r = await ps(permissionsScript(javaPath), 30000);
    const st = permissionState(r.err && !r.out ? null : r.out.trim() || null);
    return { supported: true, canFix: !!options.launcher, install: options.installMode ?? null, rule: RULE_NAME, ...st };
  }
  return {
    status,
    async allowFirewall() {
      if (process.platform !== 'win32' || !options.launcher || !appDir) throw new UsageError('only the Windows program can ask Windows for this');
      const q = (x) => `'${String(x).replace(/'/g, "''")}'`;
      // -Verb RunAs: Windows' own permission prompt (UAC). Declined: 1223 (ERROR_CANCELLED).
      const script = `try { $p = Start-Process -FilePath ${q(options.launcher)} -ArgumentList @('--firewall','add','--app-dir',${q(`"${appDir}"`)}) -Verb RunAs -Wait -PassThru -WindowStyle Hidden; exit $p.ExitCode } catch { exit 1223 }`;
      const r = await ps(script, 180000);
      const code = typeof r.code === 'number' ? r.code : 1;
      return { ...(await status()), result: code === 0 ? 'done' : code === 1223 ? 'cancelled' : 'failed' };
    },
    open(what) {
      if (process.platform !== 'win32') return;
      const [cmd, args] = what === 'network' ? ['explorer.exe', ['ms-settings:network-status']] : ['mmc.exe', ['devmgmt.msc']];
      const c = spawn(cmd, args, { detached: true, stdio: 'ignore' });
      c.on('error', () => {});
      c.unref();
    },
  };
}

// The demo: Wi-Fi not allowed yet until "Allow" is pressed, a private network, the HiBy on USB.
function demoPermissions() {
  let firewall = process.env.BYOS_MOCK_FIREWALL ?? 'missing';
  const status = () => ({ supported: true, canFix: true, install: 'installed', rule: RULE_NAME, firewall, network: 'private', networks: [{ alias: 'Wi-Fi', category: 'private' }], usb: 'ready' });
  return {
    status: async () => status(),
    async allowFirewall() { firewall = 'allowed'; return { ...status(), result: 'done' }; },
    open() {},
  };
}

function parseArgs(argv) {
  const o = { port: 0 }; // a random free port unless --port is given
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === '--mock') o.mock = true;
    else if (a === '--open') o.open = true;
    else if (a === '--port') o.port = Number(argv[++i]);
    else if (a === '--cli') o.cli = argv[++i];
    else if (a === '--config') o.config = argv[++i];
    else if (a === '--adb') o.adb = argv[++i];
    else if (a === '--url-file') o.urlFile = argv[++i];
    // given by the Windows launcher: this program's version and %LOCALAPPDATA%\ByOS Desktop
    else if (a === '--app-version') o.appVersion = argv[++i];
    else if (a === '--app-home') o.appHome = argv[++i];
    // also from the launcher: where this runner writes how it starts and ends (appending), the
    // program (for its elevated firewall helper), its folder, and how it was installed
    else if (a === '--log') o.log = argv[++i];
    else if (a === '--launcher') o.launcher = argv[++i];
    else if (a === '--app-dir') o.appDir = argv[++i];
    else if (a === '--install-mode') o.installMode = argv[++i] === 'installed' ? 'installed' : 'portable';
    else if (a === '--help' || a === '-h') o.help = true;
    else throw new Error(`unknown option ${a}`);
  }
  return o;
}

// Opens the UI in its own window when Microsoft Edge is there (app mode), otherwise in the
// default browser. This only opens a page on this computer.
function openWindow(url) {
  if (process.platform === 'win32') {
    const edge = path.join(process.env['ProgramFiles(x86)'] ?? 'C:\\Program Files (x86)', 'Microsoft', 'Edge', 'Application', 'msedge.exe');
    const child = spawn(edge, [`--app=${url}`, '--window-size=1180,760'], { detached: true, stdio: 'ignore' });
    child.on('error', () => spawn('cmd', ['/c', 'start', '', url], { detached: true, stdio: 'ignore', windowsHide: true }).unref());
    child.unref();
  } else {
    const opener = process.platform === 'darwin' ? 'open' : 'xdg-open';
    spawn(opener, [url], { detached: true, stdio: 'ignore' }).unref();
  }
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  let o;
  try {
    o = parseArgs(process.argv.slice(2));
  } catch (e) {
    console.error(e.message);
    process.exit(1);
  }
  if (o.help) {
    console.log('node server.mjs [--mock] [--cli PATH] [--port N] [--open] [--config DIR] [--adb PATH] [--url-file PATH] [--log FILE] [--app-version V --app-home DIR]');
    process.exit(0);
  }
  // How this runner starts and ends, appended to --log (server.log next to the Windows program):
  // never again a runner that is gone without a word (lib/lifecycle.mjs).
  const log = lifeLogger(o.log);
  const started = Date.now();
  let stopping = false;
  let app = null;
  const stop = (why = 'asked to stop') => {
    if (stopping) return;
    stopping = true;
    log(`stopping: ${why}`);
    (app ? app.close() : Promise.resolve()).then(() => process.exit(0), () => process.exit(0));
  };
  installCrashLogging(process, log, { stop, started });
  // The launcher starts the runner again on the same address after it stopped: the same token
  // (passed in the environment, not on the command line) keeps the window's session valid.
  const tokenEnv = process.env.BYOS_SERVER_TOKEN;
  delete process.env.BYOS_SERVER_TOKEN; // byos-cli never sees it
  if (typeof tokenEnv === 'string' && /^[0-9a-f]{32,128}$/.test(tokenEnv)) o.token = tokenEnv;
  log(`start: ByOS ${o.appVersion ?? 'dev'}, Node.js ${process.version}, ${o.installMode ?? 'not the Windows program'}${o.port ? `, port ${o.port} asked` : ''}${o.token ? ', same session as before' : ''}`);
  const swept = sweepStaleTemp();
  if (swept) console.log(`Removed ${swept} temporary upload folder(s) left by an earlier run.`);
  // "Restart to Update": this runner ends; the launcher sees updates\restart and starts the new program
  o.onRestart = () => stop('restart to update');
  app = createApp(o);
  if (app.resolved.error) console.warn(`Warning: ${app.resolved.error}`);
  let base;
  try {
    base = await app.listen(o.port);
  } catch (e) {
    log(`cannot listen on port ${o.port || 'any'}: ${e.code ?? e.message}`);
    process.exit(e.code === 'EADDRINUSE' ? EXIT_PORT_TAKEN : 1);
  }
  // After the start, an error or a close of the listening socket is said, and a socket that
  // closed by itself ends the runner (the launcher starts it again) instead of leaving a runner
  // that answers nobody.
  app.server.on('error', (e) => log(`server error: ${e.code ?? ''} ${e.message}`));
  app.server.on('close', () => {
    if (stopping) return;
    log('the listening socket closed by itself');
    process.exit(EXIT_SOCKET_CLOSED);
  });
  // The address carries the token once; the page then keeps it in an HttpOnly cookie.
  const url = `${base}?t=${app.token}`;
  // With --url-file (the Windows launcher), the token is only in that file, not in the log.
  console.log(`ByOS: ${o.urlFile ? base : url}  (byos-cli: ${app.resolved.kind ?? 'missing'})`);
  console.log('Keep this address private: it gives full access to the connected HiBy.');
  console.log('Press Ctrl+C to stop.');
  log(`listening on ${base}`);
  if (o.open) openWindow(url);
  // The Windows launcher (desktop/windows/launcher.c) reads the address from here; only this user can read it.
  if (o.urlFile) writeFileSync(o.urlFile, `${url}\n`, { mode: 0o600 });
  // BYOS_TEST_CRASH (tests only): how a runner that fails is logged
  const crash = process.env.BYOS_TEST_CRASH;
  if (crash === 'throw') setTimeout(() => { throw new Error('test crash'); }, 50);
  if (crash === 'reject') setTimeout(() => { Promise.reject(new Error('test rejection')); }, 50);
  if (crash === 'close') setTimeout(() => app.server.close(), 50);
}
