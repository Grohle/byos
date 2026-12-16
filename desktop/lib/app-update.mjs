// ByOS Desktop updates itself from the project's GitHub releases (docs/APP_UPDATES.md).
//
// The newest release of the repository is the ByOS firmware release, so the app lists the
// releases and takes the highest "desktop-vX.Y.Z" that carries byos-app-update.json (with the Beta
// Versions switch on, also the pre-releases tagged "desktop-vX.Y.Z-beta[.N]"). The same list is
// the version picker of About: any listed version can be installed when the user picks it, an
// older one too; the automatic check only ever offers a newer one. That index
// is signed with the project's Ed25519 release key (the format of docs/OTA.md: exactly one
// "signature": "ed25519:<128 hex>", signed over the file with those digits set to '0'). Nothing in
// a release is used before the signature is checked with the keys below; the index fixes the
// app, version, tag, file name, size and SHA-256, and the exe is kept only when it is exactly
// that file. Links are always built here from the fixed release address, never taken from the
// page or from GitHub's answer.
//
// Node.js only (fetch, crypto). The runner (server.mjs) drives one AppUpdater.

import { createHash, createPublicKey, verify as cryptoVerify } from 'node:crypto';
import { createReadStream, createWriteStream, existsSync, mkdirSync, readdirSync, readFileSync, renameSync, rmSync, statSync, writeFileSync } from 'node:fs';
import path from 'node:path';

// The release keys built into the player (src/ota_net.inc.c OTA_PUBKEY_HEX / OTA_PUBKEY2_HEX)
// and into ByOS Install (core btp/UpdatePackage.RELEASE_KEYS). test/app-update.test.mjs checks
// that the three lists agree.
export const RELEASE_KEYS = Object.freeze(['6d87851ece77b81547cfbde491d9c46494dc99e70922c48115bfe5d9e854e06e']);

export const APP_ID = 'byos-desktop-windows';
export const TAG_PREFIX = 'desktop-v';
export const INDEX_NAME = 'byos-app-update.json';
export const PRODUCT = 'byos-app-update';
export const FORMAT = 1;
export const RELEASES_API = 'https://api.github.com/repos/Grohle/hibyos/releases?per_page=100';
export const DOWNLOADS = 'https://github.com/Grohle/hibyos/releases/download/';
export const MAX_INDEX = 64 * 1024;
export const MAX_LIST = 8 * 1024 * 1024;
export const MAX_ASSET = 512 * 1024 * 1024;
export const DAY_MS = 24 * 3600 * 1000;
// The release file is "ByOS.exe" (the version is in its properties and in the signed index). A
// downloaded update is kept as updates\ByOS-<version>.exe: the names the launcher accepts
// (desktop/windows/launcher.c, update_version and forward_to_chosen).
export const EXE_RE = /^ByOS-(\d{1,6}(?:\.\d{1,6}){1,3}(?:-beta(?:\.\d{1,4})?)?)\.exe$/;
export const localName = (version) => `ByOS-${version}.exe`;
// updates\latest.txt: the exe the launcher hands over to, and after a version picked by hand that
// is older than the one that was running, "chosen <that version>" (forward_to_chosen).
export const LATEST_NAME = 'latest.txt';

// 1.2.0, 1.2.0-beta, 1.2.0-beta.2 (tools/app_release.py VERSION_RE)
const VERSION_RE = /^\d{1,6}(\.\d{1,6}){1,3}(-beta(\.\d{1,4})?)?$/;
const NAME_RE = /^[A-Za-z0-9][A-Za-z0-9._-]{0,99}$/;

export class UpdateError extends Error {
  // code: offline | http | rate_limited | untrusted | mismatch | storage | cancelled | unsupported
  constructor(code, message, extra = {}) {
    super(message);
    this.code = code;
    Object.assign(this, extra);
  }
}

// Version order: 1.2.0-beta < 1.2.0-beta.2 < 1.2.0 < 1.2.1-beta ("-beta" counts as beta.0).
// The launcher compares the same way (launcher.c, version_cmp).
function versionParts(v) {
  const s = String(v ?? '').trim().replace(/^v/, '');
  const m = /^(\d+(?:\.\d+)*)-beta(?:\.(\d+))?$/.exec(s);
  const main = (m ? m[1] : s).split(/[.+-]/).map((x) => Number.parseInt(x, 10) || 0);
  return { main, beta: m ? Number(m[2] ?? 0) : null };
}

export function compareVersions(a, b) {
  const x = versionParts(a); const y = versionParts(b);
  for (let i = 0; i < Math.max(x.main.length, y.main.length); i++) {
    if ((x.main[i] ?? 0) !== (y.main[i] ?? 0)) return (x.main[i] ?? 0) > (y.main[i] ?? 0) ? 1 : -1;
  }
  if (x.beta === y.beta) return 0;
  if (x.beta === null) return 1;
  if (y.beta === null) return -1;
  return x.beta > y.beta ? 1 : -1;
}

export function isNewer(a, b) {
  return compareVersions(a, b) > 0;
}

export function isBeta(v) {
  return /-beta(\.\d+)?$/.test(String(v ?? ''));
}

export function tagVersion(tag) {
  if (typeof tag !== 'string' || !tag.startsWith(TAG_PREFIX)) return null;
  const v = tag.slice(TAG_PREFIX.length);
  return VERSION_RE.test(v) ? v : null;
}

// The published desktop releases with an index, newest first, from GitHub's release list (an
// array). A beta (a pre-release tagged desktop-vX.Y.Z-beta[.N]) only with betas on; a pre-release
// with a plain version, or a beta tag not marked pre-release, never.
export function releaseList(list, { betas = false } = {}) {
  if (!Array.isArray(list)) throw new UpdateError('http', "GitHub's list of releases cannot be read");
  const out = [];
  for (const r of list) {
    if (!r || typeof r !== 'object' || r.draft === true) continue;
    const version = tagVersion(r.tag_name);
    if (!version || !Array.isArray(r.assets) || !r.assets.some((a) => a && a.name === INDEX_NAME)) continue;
    const beta = isBeta(version);
    if (beta !== (r.prerelease === true) || (beta && !betas)) continue;
    if (out.some((x) => x.version === version)) continue;
    const published = typeof r.published_at === 'string' && /^\d{4}-\d\d-\d\d/.test(r.published_at) ? r.published_at.slice(0, 10) : null;
    out.push({ tag: r.tag_name, version, beta, published });
  }
  return out.sort((a, b) => compareVersions(b.version, a.version));
}

// The newest of them (null: none).
export function newestRelease(list, opts) {
  return releaseList(list, opts)[0] ?? null;
}

// updates\latest.txt: { name, version, chosen } (null: none or not readable)
export function parseLatest(text) {
  const lines = String(text ?? '').split(/\r?\n/).map((x) => x.trim());
  const m = EXE_RE.exec(lines[0] ?? '');
  if (!m) return null;
  const c = /^chosen (\S+)$/.exec(lines[1] ?? '');
  return { name: lines[0], version: m[1], chosen: c && VERSION_RE.test(c[1]) ? c[1] : null };
}

// Whether the launcher of version `running` hands over to (or is) the exe latest.txt names: a
// newer one always, an older one only when the user chose it over a version up to `running`'s
// (launcher.c forward_to_chosen does the same).
export function latestInEffect(latest, running) {
  if (!latest) return false;
  const c = compareVersions(latest.version, running);
  return c >= 0 || (!!latest.chosen && compareVersions(running, latest.chosen) <= 0);
}

function publicKey(hex) {
  return createPublicKey({ key: { kty: 'OKP', crv: 'Ed25519', x: Buffer.from(hex, 'hex').toString('base64url') }, format: 'jwk' });
}

// docs/OTA.md: true if one of keys made the signature of this JSON text.
export function verifySignedJson(buf, keys) {
  const text = buf.toString('latin1');
  if ((text.match(/"signature"/g) ?? []).length !== 1) return false;
  const m = /"signature"\s*:\s*"ed25519:([0-9A-Fa-f]{128})"/.exec(text);
  if (!m) return false;
  const start = m.index + m[0].indexOf(m[1]);
  const sig = Buffer.from(m[1], 'hex');
  const msg = Buffer.from(buf);
  msg.fill('0'.charCodeAt(0), start, start + 128);
  for (const k of keys) {
    if (!/^[0-9A-Fa-f]{64}$/.test(k) || /^0+$/.test(k)) continue;
    try {
      if (cryptoVerify(null, msg, publicKey(k.toLowerCase()), sig)) return true;
    } catch { /* a key that is not a point */ }
  }
  return false;
}

// Checks the signature first, then reads the index of the release `tag`.
export function parseIndex(buf, keys, tag, downloads = DOWNLOADS) {
  const bad = (why) => new UpdateError('untrusted', why);
  if (buf.length > MAX_INDEX) throw bad('the update description is too large');
  if (!verifySignedJson(buf, keys)) throw bad('the update description is not signed by ByOS');
  let m;
  try { m = JSON.parse(buf.toString('utf8')); } catch { throw bad('the update description is not valid JSON'); }
  if (!m || typeof m !== 'object' || Array.isArray(m)) throw bad('the update description is not valid');
  if (m.product !== PRODUCT) throw bad('this is not an app update description');
  if (m.format !== FORMAT) throw bad('this update needs a newer version of the app to be read');
  if (m.app !== APP_ID) throw bad('the update description is for another app');
  if (typeof m.version !== 'string' || !VERSION_RE.test(m.version)) throw bad('the update description has no valid version');
  if (m.tag !== tag || tagVersion(m.tag) !== m.version) throw bad('the update description belongs to another release');
  if (typeof m.asset !== 'string' || !NAME_RE.test(m.asset) || !m.asset.endsWith('.exe') || m.asset.includes('..')) {
    throw bad('unexpected file name in the update description');
  }
  if (!Number.isSafeInteger(m.size) || m.size <= 0 || m.size > MAX_ASSET) throw bad('unexpected size in the update description');
  if (typeof m.sha256 !== 'string' || !/^[0-9a-fA-F]{64}$/.test(m.sha256)) throw bad('unexpected SHA-256 in the update description');
  if (m.min_os !== undefined && (typeof m.min_os !== 'string' || !/^\d{1,6}(\.\d{1,6}){0,3}$/.test(m.min_os))) throw bad('unexpected minimum system');
  const notes = {};
  if (m.notes && typeof m.notes === 'object') {
    for (const [k, v] of Object.entries(m.notes)) if (/^[a-z]{2}$/.test(k) && typeof v === 'string') notes[k] = v.slice(0, 4000);
  }
  return {
    version: m.version, tag: m.tag, asset: m.asset, size: m.size, sha256: m.sha256.toLowerCase(),
    minOs: m.min_os ?? null, published: typeof m.published === 'string' ? m.published.slice(0, 32) : null, notes,
    url: `${downloads}${m.tag}/${m.asset}`,
  };
}

export async function fileSha256(file) {
  const h = createHash('sha256');
  for await (const c of createReadStream(file)) h.update(c);
  return h.digest('hex');
}

// Windows' own version, "10.0.19045" (null elsewhere).
export function osVersionOk(minOs, release) {
  if (!minOs) return true;
  return !isNewer(minOs, release);
}

export class AppUpdater {
  // options: version (this app; null = not the Windows program), home (%LOCALAPPDATA%\ByOS Desktop),
  // keys, api, downloads, fetch, osRelease, now
  constructor(o = {}) {
    this.version = o.version ?? null;
    this.home = o.home ?? null;
    this.dir = this.home ? path.join(this.home, 'updates') : null;
    this.keys = o.keys ?? RELEASE_KEYS;
    this.api = o.api ?? RELEASES_API;
    this.downloads = o.downloads ?? DOWNLOADS;
    this.fetch = o.fetch ?? globalThis.fetch;
    this.osRelease = o.osRelease ?? null;
    this.now = o.now ?? (() => Date.now());
    this.state = 'idle'; // idle | checking | uptodate | available | downloading | ready | failed
    this.release = null;
    this.file = null;
    this.done = 0;
    this.total = 0;
    this.error = null;
    this.abort = null;
    this.busy = null;
    this.picked = false; // the release was chosen in the version list (may be older)
    this.list = null; // GitHub's release list, as last read (the check and the version list share it)
    this.listAt = 0;
    this.listError = null;
    this.indexes = new Map(); // tag -> its checked index
  }

  get supported() {
    return !!(this.version && this.dir);
  }

  // auto: the daily check; betas: the Beta Versions switch (null until the user flips it)
  settings() {
    const d = { auto: true, lastCheck: 0, betas: null };
    if (!this.dir) return d;
    try {
      const s = JSON.parse(readFileSync(path.join(this.dir, 'settings.json'), 'utf8'));
      return { auto: s.auto !== false, lastCheck: Number(s.lastCheck) || 0, betas: typeof s.betas === 'boolean' ? s.betas : null };
    } catch { return d; }
  }

  // Beta Versions: the user's choice, else on when this app is itself a beta.
  betas() {
    return this.settings().betas ?? isBeta(this.version);
  }

  // The switch. Turned off, a beta found by the check is no longer offered.
  setBetas(on) {
    this.saveSettings({ betas: !!on });
    if (!on && this.state === 'available' && !this.picked && isBeta(this.release?.version)) {
      this.release = null;
      this.state = 'idle';
    }
    return this.status();
  }

  // The versions the list shows (with the switch as it is), newest first.
  versions() {
    if (!this.list) return null;
    return releaseList(this.list, { betas: this.betas() }).map((r) => ({ ...r, installed: r.version === this.version }));
  }

  saveSettings(patch) {
    if (!this.dir) return this.settings();
    const s = { ...this.settings(), ...patch };
    try {
      mkdirSync(this.dir, { recursive: true });
      writeFileSync(path.join(this.dir, 'settings.json'), JSON.stringify(s));
    } catch { /* read-only profile: the next start checks again */ }
    return s;
  }

  // What the page shows. Nothing in it is a path.
  status() {
    const s = this.settings();
    const r = this.release;
    return {
      supported: this.supported, current: this.version, state: this.state, auto: s.auto, lastCheck: s.lastCheck || null,
      betas: s.betas ?? isBeta(this.version),
      latest: r?.version ?? null, size: r?.size ?? null, notes: r?.notes ?? null, published: r?.published ?? null,
      picked: !!(r && this.picked), done: this.done, total: this.total, error: this.error,
      versions: this.versions()?.map(({ tag, ...v }) => v) ?? null, listError: this.listError,
    };
  }

  // The daily check is due (auto on and the last one more than a day ago).
  due() {
    const s = this.settings();
    return this.supported && s.auto && !(this.now() - s.lastCheck >= 0 && this.now() - s.lastCheck < DAY_MS);
  }

  async #get(url, max, signal, api = false) {
    let res;
    try {
      res = await this.fetch(url, {
        signal, redirect: 'follow',
        headers: api
          ? { 'User-Agent': 'ByOS-Desktop', Accept: 'application/vnd.github+json', 'X-GitHub-Api-Version': '2022-11-28' }
          : { 'User-Agent': 'ByOS-Desktop', 'Accept-Encoding': 'identity' },
      });
    } catch (e) {
      if (signal?.aborted) throw new UpdateError('cancelled', 'cancelled');
      throw new UpdateError('offline', `no connection: ${e.cause?.code ?? e.message}`);
    }
    if (api && (res.status === 429 || (res.status === 403 && res.headers.get('x-ratelimit-remaining') === '0'))) {
      const retry = Number(res.headers.get('retry-after'));
      const reset = Number(res.headers.get('x-ratelimit-reset'));
      const wait = Number.isFinite(retry) && retry > 0 ? retry : Number.isFinite(reset) && reset > 0 ? reset - Math.floor(this.now() / 1000) : 3600;
      const minutes = Math.max(1, Math.ceil(wait / 60));
      throw new UpdateError('rate_limited', `GitHub limits how often it can be asked; try again in ${minutes} min`, { minutes });
    }
    if (res.status !== 200) throw new UpdateError('http', `${api ? 'GitHub' : 'the server'} answered ${res.status}`, { status: res.status });
    const len = Number(res.headers.get('content-length'));
    if (Number.isFinite(len) && len > max) throw new UpdateError('http', 'the answer is too long');
    const chunks = [];
    let n = 0;
    for await (const c of res.body) {
      n += c.length;
      if (n > max) throw new UpdateError('http', 'the answer is too long');
      chunks.push(Buffer.from(c));
    }
    return Buffer.concat(chunks);
  }

  // Looks for a newer version. Resolves the status; failures become state "failed" (quiet: no change).
  async check({ quiet = false } = {}) {
    if (!this.supported) return this.status();
    if (this.state === 'checking' || this.state === 'downloading') return this.status();
    if (this.state === 'ready') return this.status();
    const before = { state: this.state, error: this.error };
    this.state = 'checking';
    this.error = null;
    this.abort = new AbortController();
    try {
      const newest = newestRelease(await this.#releases(this.abort.signal), { betas: this.betas() });
      let r = null;
      // the check only ever offers a newer version (an older one only when picked in the list)
      if (newest && isNewer(newest.version, this.version)) {
        r = await this.#index(newest, this.abort.signal);
        if (!isNewer(r.version, this.version)) r = null;
      }
      this.saveSettings({ lastCheck: this.now() });
      if (r && this.osRelease && !osVersionOk(r.minOs, this.osRelease)) {
        throw new UpdateError('unsupported', `ByOS Desktop ${r.version} needs Windows ${r.minOs} or newer`);
      }
      this.release = r;
      this.picked = false;
      this.state = r ? 'available' : 'uptodate';
      if (r) this.#readyIfThere(r);
      else this.cleanup();
    } catch (e) {
      if (quiet) Object.assign(this, before);
      else {
        this.state = 'failed';
        this.error = { code: e.code ?? 'internal', message: e.message, minutes: e.minutes };
      }
    } finally {
      this.abort = null;
    }
    return this.status();
  }

  // GitHub's release list: one request serves the check and the version list. fresh: read it
  // again (the check); otherwise a list read in the last 10 minutes is used.
  async #releases(signal, fresh = true) {
    if (!fresh && this.list && this.now() - this.listAt >= 0 && this.now() - this.listAt < 10 * 60 * 1000) return this.list;
    const buf = await this.#get(this.api, MAX_LIST, signal, true);
    let parsed;
    try { parsed = JSON.parse(buf.toString('utf8')); } catch { throw new UpdateError('http', "GitHub's list of releases cannot be read"); }
    releaseList(parsed); // an array, or the error
    this.list = parsed;
    this.listAt = this.now();
    return parsed;
  }

  // The checked index of a listed release (read once per tag).
  async #index(rel, signal) {
    if (this.indexes.has(rel.tag)) return this.indexes.get(rel.tag);
    const idx = await this.#get(`${this.downloads}${rel.tag}/${INDEX_NAME}`, MAX_INDEX, signal);
    const r = parseIndex(idx, this.keys, rel.tag, this.downloads);
    this.indexes.set(rel.tag, r);
    return r;
  }

  // The version list of About (the list read by the check when there is one).
  async listVersions() {
    if (!this.supported) return this.status();
    try {
      await this.#releases(undefined, false);
      this.listError = null;
    } catch (e) {
      this.listError = { code: e.code ?? 'internal', message: e.message, minutes: e.minutes };
    }
    return this.status();
  }

  // One listed version, from its signed index: what the list shows when it is selected.
  async versionInfo(version) {
    const { rel, r } = await this.#listed(version);
    return {
      version: r.version, beta: rel.beta, published: rel.published ?? r.published, notes: r.notes, size: r.size,
      installed: r.version === this.version, newer: isNewer(r.version, this.version),
      supported: !this.osRelease || osVersionOk(r.minOs, this.osRelease), minOs: r.minOs,
    };
  }

  async #listed(version) {
    if (!this.supported) throw new UpdateError('unsupported', 'updates come with the Windows program');
    if (typeof version !== 'string' || !VERSION_RE.test(version)) throw new UpdateError('unknown', 'not a version');
    const rel = (this.versions() ?? []).find((x) => x.version === version);
    if (!rel) throw new UpdateError('unknown', `ByOS ${version} is not in the list of versions`);
    const r = await this.#index(rel);
    // the signed index must be the one of the version picked (parseIndex checked its tag)
    if (r.version !== version) throw new UpdateError('untrusted', 'the update description belongs to another release');
    return { rel, r };
  }

  // Installs exactly the version picked in the list, an older one too: its signed index is checked
  // like the check's (keys, tag), and it must be the version picked. Then the same download.
  async pick(version) {
    if (!this.supported) return this.status();
    if (['checking', 'downloading'].includes(this.state)) throw new UpdateError('busy', 'wait until the update in progress ends');
    const { r } = await this.#listed(version);
    if (r.version === this.version) throw new UpdateError('installed', `ByOS ${version} is the version in use`);
    if (this.osRelease && !osVersionOk(r.minOs, this.osRelease)) {
      throw new UpdateError('unsupported', `ByOS Desktop ${r.version} needs Windows ${r.minOs} or newer`);
    }
    if (this.release?.version !== r.version || !['available', 'ready'].includes(this.state)) {
      this.release = r;
      this.file = null;
      this.done = this.total = 0;
      this.state = 'available';
      this.#readyIfThere(r);
    }
    this.picked = true;
    this.error = null;
    if (this.busy) await this.busy;
    if (this.state === 'available') this.download().catch(() => {});
    return this.status();
  }

  // A file left by an earlier run that is already the signed one.
  #readyIfThere(r) {
    const f = path.join(this.dir, localName(r.version));
    try {
      if (statSync(f).size !== r.size) return;
    } catch { return; }
    this.busy = fileSha256(f).then((sha) => {
      if (sha === r.sha256 && this.release === r && this.state === 'available') {
        this.file = f;
        this.state = 'ready';
        this.done = this.total = r.size;
      }
    }).catch(() => {}).finally(() => { this.busy = null; });
  }

  // Downloads the newer exe into updates\ and checks its size and SHA-256 against the signed index.
  async download() {
    const r = this.release;
    if (!this.supported || !r || this.state !== 'available') return this.status();
    this.state = 'downloading';
    this.error = null;
    this.done = 0;
    this.total = r.size;
    this.abort = new AbortController();
    const dest = path.join(this.dir, localName(r.version));
    const part = `${dest}.part`;
    try {
      mkdirSync(this.dir, { recursive: true });
      let res;
      try {
        res = await this.fetch(r.url, { signal: this.abort.signal, redirect: 'follow', headers: { 'User-Agent': 'ByOS-Desktop', 'Accept-Encoding': 'identity' } });
      } catch (e) {
        if (this.abort.signal.aborted) throw new UpdateError('cancelled', 'cancelled');
        throw new UpdateError('offline', `no connection: ${e.cause?.code ?? e.message}`);
      }
      if (res.status !== 200) throw new UpdateError('http', `the server answered ${res.status}`, { status: res.status });
      if ((res.headers.get('content-type') ?? '').toLowerCase().startsWith('text/html')) throw new UpdateError('mismatch', 'the link shows a web page instead of the file');
      const len = Number(res.headers.get('content-length'));
      if (Number.isFinite(len) && res.headers.has('content-length') && len !== r.size) {
        throw new UpdateError('mismatch', `the link offers a file of ${len} bytes, not the signed ${r.size}`);
      }
      const h = createHash('sha256');
      const out = createWriteStream(part);
      const closed = new Promise((resolve, reject) => { out.on('close', resolve); out.on('error', reject); });
      try {
        for await (const c of res.body) {
          this.done += c.length;
          if (this.done > r.size) throw new UpdateError('mismatch', 'the server sends more than the signed file');
          h.update(c);
          if (!out.write(c)) await new Promise((resolve) => out.once('drain', resolve));
        }
      } catch (e) {
        if (this.abort.signal.aborted) throw new UpdateError('cancelled', 'cancelled');
        if (e instanceof UpdateError) throw e;
        throw new UpdateError('offline', `the connection broke after ${this.done} bytes`);
      } finally {
        out.end();
        await closed.catch(() => {});
      }
      if (this.done !== r.size || h.digest('hex') !== r.sha256) throw new UpdateError('mismatch', `the downloaded file is not the signed ${r.asset}`);
      rmSync(dest, { force: true });
      renameSync(part, dest);
      this.file = dest;
      this.state = 'ready';
    } catch (e) {
      rmSync(part, { force: true });
      if (e.code === 'cancelled') this.state = 'available';
      else {
        this.state = 'failed';
        this.error = { code: e instanceof UpdateError ? e.code : 'storage', message: e.message };
      }
    } finally {
      this.abort = null;
    }
    return this.status();
  }

  // Stops a download. A version picked in the list and already downloaded is dropped (its file goes),
  // so the user can stay on the running version without closing the app (seen 16-12: after picking
  // an older version there was no way back but closing the window).
  cancel() {
    if (this.abort) { this.abort.abort(); return; }
    if (this.picked && this.state === 'ready') {
      if (this.file) rmSync(this.file, { force: true });
      this.file = null;
      this.release = null;
      this.picked = false;
      this.done = this.total = 0;
      this.state = 'idle';
    }
  }

  // On confirm: the exe is checked once more, then named for the launcher (updates\latest.txt) and
  // the restart is asked for (updates\restart). The launcher starts it once this runner has ended.
  async apply() {
    if (this.busy) await this.busy;
    const r = this.release;
    if (!this.supported || this.state !== 'ready' || !r || !this.file) throw new UpdateError('mismatch', 'no checked update to install');
    let size = -1;
    try { size = statSync(this.file).size; } catch { /* gone */ }
    if (size !== r.size || (await fileSha256(this.file)) !== r.sha256) {
      this.state = 'failed';
      this.error = { code: 'mismatch', message: 'the downloaded update changed; download it again' };
      throw new UpdateError('mismatch', this.error.message);
    }
    // an older version picked by hand: "chosen <this version>" lets the launcher of this version
    // (or an older one) hand over to it, so it is not undone by starting the newer copy again
    const chosen = this.picked && isNewer(this.version, r.version) ? `chosen ${this.version}\n` : '';
    writeFileSync(path.join(this.dir, LATEST_NAME), `${localName(r.version)}\n${chosen}`);
    writeFileSync(path.join(this.dir, 'restart'), `${r.version}\n`);
    return { version: r.version };
  }

  // updates\latest.txt as the launcher reads it (null: none)
  latest() {
    if (!this.dir) return null;
    try { return parseLatest(readFileSync(path.join(this.dir, LATEST_NAME), 'utf8')); } catch { return null; }
  }

  // Leftovers in updates\: the exe latest.txt names stays while the launcher of this version would
  // run it (it is this version, a newer one, or an older one the user chose); otherwise it goes
  // with latest.txt. Other exes go, except a newer one already downloaded (none after a choice).
  cleanup() {
    if (!this.dir || !this.version) return 0;
    let n = 0;
    let names = [];
    try { names = readdirSync(this.dir); } catch { return 0; }
    let latest = this.latest();
    if (latest && !existsSync(path.join(this.dir, latest.name))) latest = null;
    const keep = latestInEffect(latest, this.version) ? latest : null;
    for (const name of names) {
      const m = EXE_RE.exec(name.replace(/\.part$/, ''));
      if (!m) continue;
      const part = name.endsWith('.part');
      if (!part && keep && name === keep.name) continue;
      if (!part && !keep?.chosen && isNewer(m[1], this.version)) continue;
      try { rmSync(path.join(this.dir, name), { force: true }); n++; } catch { /* in use */ }
    }
    if (!keep) rmSync(path.join(this.dir, LATEST_NAME), { force: true });
    return n;
  }
}
