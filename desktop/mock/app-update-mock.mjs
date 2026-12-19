// Demo mode's GitHub for the app's own update (server.mjs --mock, and the tests): a release list,
// a signed index and a small "ByOS.exe", served from memory, signed with a key made at start.
// Nothing here touches the network.

import { createHash, generateKeyPairSync, sign } from 'node:crypto';

export const DEMO_API = 'https://api.github.invalid/repos/demo/releases?per_page=100';
export const DEMO_DOWNLOADS = 'https://github.invalid/demo/releases/download/';

// Fills in the "ed25519:" + 128 zeros placeholder of a JSON text (docs/OTA.md).
export function signJson(text, privateKey) {
  const zeros = '0'.repeat(128);
  const at = text.indexOf(`ed25519:${zeros}`);
  if (at < 0) throw new Error('no signature placeholder');
  const sig = sign(null, Buffer.from(text, 'utf8'), privateKey).toString('hex');
  return Buffer.from(text.replace(`ed25519:${zeros}`, `ed25519:${sig}`), 'utf8');
}

export function newKey() {
  const { publicKey, privateKey } = generateKeyPairSync('ed25519');
  const pub = Buffer.from(publicKey.export({ format: 'jwk' }).x, 'base64url').toString('hex');
  return { pub, privateKey };
}

export function indexText({ version, tag = `desktop-v${version}`, asset = 'ByOS.exe', size, sha256, app = 'byos-desktop-windows',
  product = 'byos-app-update', format = 1, minOs = '10.0.17134', notes, published = '2026-11-12' } = {}) {
  return `${JSON.stringify({
    format, product, app, version, tag, asset, size, sha256, min_os: minOs, published,
    notes: notes ?? {
      en: 'Faster sync and a Check for Updates button.',
      es: 'Sincronización más rápida y un botón Buscar actualizaciones.',
      fr: 'Synchro plus rapide et un bouton Rechercher des mises à jour.',
    },
    signature: `ed25519:${'0'.repeat(128)}`,
  }, null, 1)}\n`;
}

// A fetch() that answers like GitHub. files: url -> Buffer; api: the release list (array).
export function fakeGitHub({ files = new Map(), releases = [], apiStatus = 200, apiHeaders = {}, delayMs = 0, chunk = 65536 } = {}) {
  const calls = [];
  const fake = async (url, opts = {}) => {
    calls.push(String(url));
    if (delayMs) await new Promise((r) => setTimeout(r, delayMs));
    if (opts.signal?.aborted) throw Object.assign(new Error('aborted'), { name: 'AbortError' });
    const api = String(url) === fake.api;
    if (api && fake.apiStatus !== 200) return new Response(null, { status: fake.apiStatus, headers: fake.apiHeaders });
    const body = api ? Buffer.from(JSON.stringify(fake.releases)) : fake.files.get(String(url));
    if (!body) return new Response('Not Found', { status: 404 });
    let sent = 0;
    const stream = new ReadableStream({
      async pull(c) {
        if (opts.signal?.aborted) { c.error(Object.assign(new Error('aborted'), { name: 'AbortError' })); return; }
        if (sent >= body.length) { c.close(); return; }
        if (delayMs) await new Promise((r) => setTimeout(r, delayMs));
        c.enqueue(new Uint8Array(body.subarray(sent, sent + chunk)));
        sent += chunk;
      },
    });
    return new Response(stream, { status: 200, headers: { 'content-length': String(body.length), 'content-type': api ? 'application/json' : 'application/octet-stream' } });
  };
  Object.assign(fake, { files, releases, apiStatus, apiHeaders, calls, api: DEMO_API });
  return fake;
}

// The other versions of the demo's release list (server.mjs --mock): two betas of the next version
// (pre-releases) and an older stable one, so the Beta Versions switch and the version list of
// About can be tried without network.
export const DEMO_OTHERS = Object.freeze([
  {
    version: '0.10.0-beta.2', published: '2026-12-10',
    notes: {
      en: 'Beta 2: a Beta Versions switch and a list of all versions in About.',
      es: 'Beta 2: un interruptor Versiones beta y una lista de todas las versiones en Acerca de.',
      fr: 'Bêta 2 : un bouton Versions bêta et la liste de toutes les versions dans À propos.',
    },
  },
  {
    version: '0.10.0-beta', published: '2026-12-01',
    notes: {
      en: 'First beta of 0.10: test versions can be installed from About.',
      es: 'Primera beta de la 0.10: las versiones de prueba se pueden instalar desde Acerca de.',
      fr: 'Première bêta de la 0.10 : les versions de test s\'installent depuis À propos.',
    },
  },
  {
    version: '0.8.0', published: '2026-09-20',
    notes: {
      en: 'The first version with Sync and the Library.',
      es: 'La primera versión con Sincronizar y la Biblioteca.',
      fr: 'La première version avec la Synchro et la Bibliothèque.',
    },
  },
]);

// The whole demo: ByOS Desktop `latest` signed and served (the demo app says it is `current`), and
// `others` ([{ version, prerelease (default: a -beta version), published, notes }]): every listed
// version has its signed index and its own small "ByOS.exe".
export function demoRelease({ current = '0.9.0', latest = '0.9.1', size = 3 * 1024 * 1024, delayMs = 15, others = [] } = {}) {
  const key = newKey();
  const files = new Map();
  const exes = new Map();
  const releases = [{ tag_name: 'v0.9.1', draft: false, prerelease: false, published_at: '2026-11-12T10:00:00Z', assets: [{ name: 'hibyos-update.json' }] }];
  const all = [{ version: latest, published: '2026-11-12' }, { version: current, published: '2026-10-15' }, ...others];
  all.forEach((v, i) => {
    if (exes.has(v.version)) return;
    const exe = Buffer.alloc(size, 7 + i);
    exe.write(`MZ demo ByOS.exe ${v.version}`, 0);
    const sha256 = createHash('sha256').update(exe).digest('hex');
    const tag = `desktop-v${v.version}`;
    exes.set(v.version, exe);
    files.set(`${DEMO_DOWNLOADS}${tag}/byos-app-update.json`,
      signJson(indexText({ version: v.version, size: exe.length, sha256, published: v.published, notes: v.notes }), key.privateKey));
    files.set(`${DEMO_DOWNLOADS}${tag}/ByOS.exe`, exe);
    releases.push({
      tag_name: tag, draft: false, prerelease: v.prerelease ?? /-beta/.test(v.version), published_at: `${v.published ?? '2026-11-12'}T10:00:00Z`,
      assets: [{ name: 'ByOS.exe' }, { name: 'byos-app-update.json' }],
    });
  });
  const exe = exes.get(latest);
  const sha256 = createHash('sha256').update(exe).digest('hex');
  return { key, exe, exes, sha256, fetch: fakeGitHub({ files, releases, delayMs, chunk: 128 * 1024 }), current, latest };
}
