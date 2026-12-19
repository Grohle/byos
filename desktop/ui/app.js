// ByOS desktop scaffold UI. Plain ES modules, no framework. Every device operation is one
// byos-cli run through the local runner (server.mjs): POST /api/jobs, then server-sent events.
// Names from the device are only ever inserted with textContent.

import { t, setLang, getLang, detectLang, LANGS, errorMessage } from '/i18n.js';
import { checkPath } from '/btp-path.js';
import { emptyFlow, applyInfo, startStep, applyEvent, finishStep, fraction, STEPS } from '/build-flow.js';
import { adbSignals, buildParams, decideModel, modelById, modelsOf, usbSignals } from '/models.js';
import {
  ageText, computerOpened, demoMedia, ICONS, icon, initMedia, libraryChanged, mediaDeviceChanged, mediaLocation, mediaTabOpened,
  messageCard, readMediaLocation, renderMedia, setDeviceView, toast,
} from '/media.js';
import { demoSync, initSync, renderSync, syncDeviceChanged, syncKind, syncTabOpened } from '/sync.js';
import { companionTabOpened, demoCompanion, initCompanion, renderCompanion, renderMixesCard } from '/companion.js';
import { demoHub, demoHubAfter, hubLinkBack, hubOpened, hubPage, hubReconnecting, hubRedraw, HUB_PAGES, initHub, renderHub } from '/hub.js';
import { linkChange, mergeDevices, pickSelected } from '/device-pick.js';
import { afterReconnect, failureCode, isUnreachable, retryDelay, UNREACHABLE } from '/runner-link.js';

const TOKEN = document.querySelector('meta[name="byos-token"]').content;
const $ = (id) => document.getElementById(id);
const el = (tag, props = {}, ...children) => {
  const n = document.createElement(tag);
  for (const [k, v] of Object.entries(props)) {
    if (k === 'class') n.className = v;
    else if (k === 'text') n.textContent = v;
    else if (k === 'style') n.style.cssText = v; // CSSOM: allowed by the page's CSP, unlike style=""
    else if (k.startsWith('on')) n.addEventListener(k.slice(2), v);
    else if (v !== undefined && v !== null && v !== false) n.setAttribute(k, v === true ? '' : v);
  }
  for (const c of children) if (c) n.append(c);
  return n;
};

const state = {
  info: null,
  devices: [],
  selectedId: null,
  tab: 'summary',
  // "device": a HiBy's pages; "computer": the music on this computer; "hub": the sidebar's
  // Library, Playlists, Organize and Send to HiBy pages (hub.js)
  view: 'device',
  // the remembered HiBy is selected because nothing else was there: a HiBy in reach replaces it
  autoSelected: false,
  // the selected HiBy as the last refresh saw it (to notice it coming back or going away)
  prevSelected: null,
  reconnecting: false,
  reconnectTried: false,
  status: null,
  statusError: null,
  cwd: '',
  entries: [],
  selected: new Set(),
  showHidden: false,
  jobs: [],
  scanning: false,
  // Updates page: "build-info", the build-and-install steps, the job that runs now.
  upd: { info: null, flow: emptyFlow(), running: false, job: null, demo: null },
  // the player (chosen by hand, kept; or detected), and the optional ByOS kernel (off; on only after its warning)
  player: { manual: null, signals: [] },
  kernel: { on: false, acknowledged: false },
  // Updates page: the check for a newer ByOS (bundle-update)
  bc: { phase: 'idle' },
  // Updates page: the published ByOS versions (bundle-update --list / --pick) and the beta switch
  bv: { open: false, loading: false, list: null, error: null, sel: null, busy: false, betas: false, done: 0, total: 0, fail: null },
};

// ---- formatting -------------------------------------------------------------------------

function fmtBytes(n) {
  if (n === undefined || n === null) return '';
  const units = ['B', 'KB', 'MB', 'GB', 'TB'];
  let i = 0;
  let v = n;
  while (v >= 1000 && i < units.length - 1) { v /= 1000; i++; }
  const s = new Intl.NumberFormat(getLang(), { maximumFractionDigits: v < 10 && i > 0 ? 1 : 0 }).format(v);
  return `${s} ${units[i]}`;
}
function fmtDate(sec) {
  if (!sec) return '';
  return new Intl.DateTimeFormat(getLang(), { dateStyle: 'medium', timeStyle: 'short' }).format(new Date(sec * 1000));
}
function kindOf(entry) {
  if (entry.kind === 'dir') return t('folder');
  const dot = entry.name.lastIndexOf('.');
  return dot > 0 ? t('fileKind', { ext: entry.name.slice(dot + 1).toUpperCase() }) : '';
}

// ---- runner API --------------------------------------------------------------------------

async function api(path, { method = 'GET', body, raw } = {}) {
  let res;
  try {
    res = await fetch(path, {
      method,
      headers: { 'X-ByOS-Token': TOKEN, ...(raw ? {} : { 'Content-Type': 'application/json' }) },
      body: raw ?? (body === undefined ? undefined : JSON.stringify(body)),
    });
  } catch (e) {
    // no answer at all: the runner is not there (it stopped, or the launcher is starting it again)
    if (!isUnreachable(e)) throw e;
    runnerLost();
    throw Object.assign(new Error(t('err_runner_unreachable')), { code: UNREACHABLE, unreachable: true });
  }
  const data = await res.json().catch(() => ({}));
  if (!res.ok) throw Object.assign(new Error(data.error || res.statusText), { status: res.status, code: data.code });
  return data;
}

// ---- the runner: lost and found again ------------------------------------------------------------
// When a request gets no answer, the page says "Reconnecting to ByOS…" and looks for its runner.
// The launcher starts a runner that stopped again, on the same address and session: the same
// runner (same boot id) carries on; a new one means a reload (the old one's jobs are gone).

const link = { lost: false, attempt: 0, timer: 0, boot: null };

function runnerLost() {
  if (link.lost || au.restarting) return;
  link.lost = true;
  link.attempt = 0;
  renderRunnerBanner();
  clearTimeout(link.timer);
  link.timer = setTimeout(lookForRunner, retryDelay(0));
}

async function lookForRunner() {
  let info = null;
  try {
    const r = await fetch('/api/info', { headers: { 'X-ByOS-Token': TOKEN } });
    if (r.ok) info = await r.json();
  } catch { /* still away */ }
  if (!info) {
    link.attempt++;
    renderRunnerBanner();
    link.timer = setTimeout(lookForRunner, retryDelay(link.attempt));
    return;
  }
  if (afterReconnect(link.boot, info) === 'reload') { location.reload(); return; }
  link.lost = false;
  renderRunnerBanner();
  refreshDevices();
}

function renderRunnerBanner() {
  const b = $('runner-banner');
  if (!b) return;
  b.hidden = !link.lost;
  $('runner-banner-text').textContent = link.attempt >= 15 ? t('runnerGone') : t('runnerReconnecting');
}

// Follows one job to its end. Returns the final result/error line. A stream that breaks while
// the runner is away ends the job as "runner_unreachable": EventSource would otherwise try again
// for ever, and the device list said "Searching for your HiBy…" for good (seen 19-12 on 0.10.0).
function follow(id, job) {
  return new Promise((resolve) => {
    let seen = 0;
    const open = () => {
      let skip = seen; // a stream opened again sends the job's lines from the start
      const es = new EventSource(`/api/jobs/${id}/events?token=${encodeURIComponent(TOKEN)}`);
      es.onmessage = (m) => {
        if (skip > 0) { skip--; return; }
        seen++;
        onJobEvent(job, JSON.parse(m.data));
      };
      es.addEventListener('end', (m) => {
        es.close();
        resolve(JSON.parse(m.data));
      });
      es.onerror = async () => {
        es.close();
        // the same runner still has the job (a hiccup): follow it again; otherwise the job is lost
        try {
          const r = await fetch('/api/info', { headers: { 'X-ByOS-Token': TOKEN } });
          const info = r.ok ? await r.json() : null;
          if (info && afterReconnect(link.boot, info) === 'resume'
            && (await fetch(`/api/jobs/${id}`, { headers: { 'X-ByOS-Token': TOKEN } })).ok) {
            open();
            return;
          }
        } catch { runnerLost(); }
        resolve(link.lost
          ? { v: 1, event: 'error', ok: false, code: UNREACHABLE, message: t('err_runner_unreachable') }
          : { v: 1, event: 'error', ok: false, code: 'internal', message: 'Lost contact with the runner' });
      };
    };
    open();
  });
}

// Runs a byos-cli command. opts: title, quiet (not listed in Activity), onEvent, upload.
async function runCli(command, params, opts = {}) {
  const job = {
    title: opts.title ?? command, command, state: 'running', progress: null,
    final: null, quiet: !!opts.quiet, onEvent: opts.onEvent, warnings: [],
  };
  // Resolves when the job ends, so an open prompt sheet closes by itself (for example when
  // the runner gives up waiting for an answer).
  job.ended = new Promise((r) => { job.markEnded = r; });
  if (!job.quiet) state.jobs.unshift(job);
  state.jobs = state.jobs.slice(0, 30);
  renderLcd();
  try {
    const { id } = opts.upload
      ? await api(opts.upload, { method: 'POST', raw: opts.file })
      : await api('/api/jobs', { method: 'POST', body: { command, params } });
    job.id = id;
    opts.onStarted?.(job);
    job.final = await follow(id, job);
  } catch (e) {
    job.final = { v: 1, event: 'error', ok: false, code: failureCode(e), message: e.message };
  }
  job.state = job.final.ok ? 'done' : 'failed';
  job.markEnded();
  renderLcd();
  renderActivity();
  return job.final;
}

function onJobEvent(job, ev) {
  switch (ev.event) {
    case 'progress':
      job.progress = ev;
      renderLcd();
      break;
    case 'prompt':
      handlePrompt(job, ev);
      break;
    case 'warn':
      job.warnings.push(ev);
      break;
    default:
      break;
  }
  job.onEvent?.(ev);
}

async function handlePrompt(job, ev) {
  let answer = null;
  if (ev.kind === 'pair_code') {
    const r = await pairCodeSheet(ev, job.ended);
    answer = r.ok ? r.code : null;
  } else if (ev.kind === 'confirm') {
    const r = await sheet({ title: t('deleteTitle'), body: ev.message, okText: t('ok'), danger: true, abort: job.ended });
    answer = r.ok;
  } else if (ev.kind === 'confirm_mass_delete') {
    // the count, typed (design 3.3.3)
    const r = await sheet({
      title: t('pvMassTitle', { n: ev.count }), body: t('pvMassBody', { n: ev.count, size: fmtBytes(ev.bytes ?? 0) }), okText: t('deleteAction'),
      danger: true, input: '', abort: job.ended,
      validate: (v) => (String(v ?? '').replace(/[\s.,\u00a0\u202f']/g, '') === String(ev.count) ? null : t('pvTypeWrong', { n: ev.count })),
    });
    answer = r.ok ? r.value : null;
  }
  if (job.final) return; // ended while the sheet was open
  if (answer === null) {
    await api(`/api/jobs/${job.id}/cancel`, { method: 'POST', body: {} }).catch(() => {});
  } else {
    await api(`/api/jobs/${job.id}/answer`, { method: 'POST', body: { answer } }).catch(() => {});
  }
}

// ---- devices ------------------------------------------------------------------------------

function deviceSpec(d) {
  if (!d) return undefined;
  if (d.transport === 'usb') return d.serial ? `usb:${d.serial}` : 'usb';
  return `wifi:${d.id}`;
}
const selectedDevice = () => state.devices.find((d) => d.id === state.selectedId) ?? null;

async function refreshDevices() {
  if (state.scanning || link.lost) return;
  state.scanning = true;
  renderDeviceList();
  const found = [];
  const final = await runCli('devices', { wait: 1500 }, {
    quiet: true,
    onEvent: (ev) => { if (ev.event === 'device') found.push(ev); },
  });
  state.scanning = false;
  if (final.ok) state.devices = mergeDevices(found);
  else if (final.code === 'no_cli') state.devices = [];
  // the remembered HiBy stays selected while it is out of reach (device-pick.mjs)
  const pick = pickSelected(state.devices, state.selectedId, { auto: state.autoSelected });
  if (pick.id !== state.selectedId) {
    state.selectedId = null;
    if (pick.id) selectDevice(pick.id);
  }
  state.autoSelected = pick.auto;
  const now = selectedDevice();
  const before = state.prevSelected;
  const change = before && now && before.id === now.id ? linkChange(before, now) : null;
  state.prevSelected = now ? { ...now } : null;
  if (change === 'back') {
    // it came back (USB, Wi-Fi at a new address, ByOS Sync started): read it again
    state.statusError = null; state.status = null;
    loadStatus();
    mediaDeviceChanged();
    syncDeviceChanged();
    hubLinkBack();
    if (state.view === 'device' && state.tab === 'library') mediaTabOpened('library');
  } else if (change === 'lost') state.status = null;
  $('empty-status').textContent = final.ok ? '' : errorMessage(final);
  renderDeviceList();
  renderMain();
  // a remembered Wi-Fi HiBy not found at its last address: look for it once (it may have a
  // new address; byos-cli then searches the network for it by its id)
  if (now && now.reachable === false && now.paired && now.transport === 'wifi' && !state.reconnectTried) {
    state.reconnectTried = true;
    reconnect(true);
  }
}

// Looks for the remembered HiBy over Wi-Fi: discovery, its last address, then the neighbouring
// addresses (byos-cli "connect"); byos-cli keeps the address where it answered.
async function reconnect(quiet = false) {
  const d = selectedDevice();
  if (!d || state.reconnecting) return;
  state.reconnecting = true;
  hubReconnecting(true);
  renderBanner();
  const final = await runCli('connect', { device: `wifi:${d.id}` }, { quiet: true });
  state.reconnecting = false;
  hubReconnecting(false);
  state.reconnectError = final.ok || quiet ? null : errorMessage(final);
  await refreshDevices();
  renderBanner();
}

function selectDevice(id) {
  if (state.selectedId === id) return;
  state.selectedId = id;
  state.autoSelected = false;
  state.reconnectTried = false;
  state.reconnectError = null;
  state.prevSelected = selectedDevice() ? { ...selectedDevice() } : null;
  state.status = null;
  state.statusError = null;
  state.cwd = '';
  state.entries = [];
  state.selected.clear();
  renderDeviceList();
  renderMain();
  loadStatus();
  if (state.tab === 'files') {
    loadFolder(state.pendingPath ?? '');
    state.pendingPath = null;
  }
  if (state.tab === 'updates') { loadBuildInfo(); loadByosBetas().then(() => renderByosCheck()); }
  mediaDeviceChanged();
  syncDeviceChanged();
  if (state.view === 'device') {
    if (state.tab === 'library') mediaTabOpened(state.tab);
    if (state.tab === 'sync') syncTabOpened();
  }
  renderHub();
}

// The sidebar's Library, Playlists, Organize and Send pages of the selected (or remembered) HiBy.
// Music and Audiobooks are the HiBy's library panel; the others are hub.js pages.
function showHub(page) {
  if (page === 'music' || page === 'audiobooks') {
    setDeviceView(page === 'music' ? 'albums' : 'books');
    showDevice('library');
    return;
  }
  state.view = 'hub';
  renderDeviceList();
  renderMain();
  hubOpened(page);
  saveLocation();
}

// Library › Playlists: a playlist opens in the HiBy's library panel.
function openPlaylists() {
  setDeviceView('playlists');
  showDevice('library');
}

// The sidebar's Library: the computer's music, whatever HiBy is selected.
function showComputer(view) {
  state.view = 'computer';
  renderDeviceList();
  renderMain();
  computerOpened(view);
  saveLocation();
}

// Back to the selected HiBy's pages (from the computer's library).
function showDevice(tab) {
  state.view = 'device';
  renderDeviceList();
  if (tab) setTab(tab);
  else { renderMain(); saveLocation(); }
}

// "Sync Music" in the computer's library: the HiBy's Sync tab, then the sync of that kind.
function syncFromComputer(kind) {
  if (!selectedDevice()) return;
  showDevice('sync');
  syncKind(kind);
}

// Switches the device page to a tab and loads what it shows.
function setTab(tab) {
  state.tab = tab;
  state.view = 'device';
  saveLocation();
  renderMain();
  if (tab === 'files' && !state.entries.length) loadFolder(state.cwd);
  if (tab === 'updates') { loadBuildInfo(); loadByosBetas().then(() => renderByosCheck()); }
  if (tab === 'sync') syncTabOpened();
  if (tab === 'companion' || tab === 'spotify') companionTabOpened(tab);
  mediaTabOpened(tab);
}

// The address keeps the tab and folder (#files/Music/ABBA), so a reload comes back to them.
// Each folder name is percent-encoded, because names such as "100% Hits" are valid.
function saveLocation() {
  const folder = state.tab === 'files' && state.cwd
    ? `/${state.cwd.split('/').map(encodeURIComponent).join('/')}` : '';
  const hash = state.view === 'computer' ? `#computer${mediaLocation()}` : state.view === 'hub' ? `#hub/${hubPage()}`
    : `#${state.tab}${folder}${mediaLocation()}`;
  try { history.replaceState(null, '', hash); } catch { /* not important */ }
}

// A hand-edited or old address that does not decode leaves the app at the start.
function readLocation() {
  const raw = location.hash.slice(1);
  if (!raw) return;
  const i = raw.indexOf('/');
  let tab;
  let folder = null;
  try {
    tab = decodeURIComponent(i < 0 ? raw : raw.slice(0, i));
    if (i > 0) folder = raw.slice(i + 1).split('/').map(decodeURIComponent).join('/');
  } catch {
    return;
  }
  if (tab === 'music') tab = 'sync'; // the Music tab became Sync
  if (tab === 'hub') {
    if (HUB_PAGES.includes(folder)) { state.view = 'hub'; state.hubStart = folder; }
    return;
  }
  if (tab === 'computer') {
    state.view = 'computer';
    if (folder) readMediaLocation(folder, true);
    return;
  }
  if (document.querySelector(`#tabs button[data-tab="${CSS.escape(tab)}"]`)) state.tab = tab;
  if (tab === 'files' && folder && !checkPath(folder)) state.pendingPath = folder;
  if (tab === 'library' && folder) readMediaLocation(folder);
}

async function loadStatus(start = false) {
  const d = selectedDevice();
  if (!d || d.reachable === false) return;
  let daemonDown = false;
  const final = await runCli('status', { device: deviceSpec(d), start }, {
    quiet: true,
    onEvent: (ev) => { if (ev.event === 'warn' && ev.code === 'daemon_not_running') daemonDown = true; },
  });
  if (state.selectedId !== d.id) return;
  if (final.ok) {
    state.status = final;
    state.statusError = null;
    // ByOS Sync was just started over USB: the device list catches up at once
    if (start || d.state === 'sync_not_running') setTimeout(() => refreshDevices(), 300);
  } else {
    state.status = null;
    state.statusError = { ...final, daemonDown };
  }
  renderMain();
}

// ---- files ----------------------------------------------------------------------------------

async function loadFolder(path) {
  const d = selectedDevice();
  if (!d) return;
  const entries = [];
  $('files-status').textContent = t('loadingFolder');
  const final = await runCli('ls', { device: deviceSpec(d), path, all: state.showHidden }, {
    quiet: true,
    onEvent: (ev) => { if (ev.event === 'entry') entries.push(ev); },
  });
  if (final.ok) {
    state.cwd = path;
    state.entries = entries.sort((a, b) =>
      (a.kind === 'dir' ? 0 : 1) - (b.kind === 'dir' ? 0 : 1) || a.name.localeCompare(b.name, getLang()));
    state.selected.clear();
    $('files-status').textContent = t('itemsCount', { n: entries.length });
    saveLocation();
  } else {
    $('files-status').textContent = errorMessage(final);
  }
  renderFiles();
}

function nameProblem(name) {
  if (name.includes('/')) return t('bad_forbidden_char');
  const reason = checkPath(name.normalize('NFC'));
  if (!reason) return null;
  const key = `bad_${reason}`;
  const msg = t(key);
  return msg === key ? t('bad_other') : msg;
}

async function newFolder() {
  const r = await sheet({
    title: t('newFolderTitle'), body: t('newFolderPrompt'), okText: t('create'),
    input: '', validate: (v) => nameProblem(v.trim()),
  });
  if (!r.ok) return;
  const p = state.cwd ? `${state.cwd}/${r.value.trim()}` : r.value.trim();
  const final = await runCli('mkdir', { device: deviceSpec(selectedDevice()), paths: [p] }, { title: t('creating') });
  if (!final.ok) $('files-status').textContent = errorMessage(final);
  await loadFolder(state.cwd);
}

async function renameSelected() {
  const [p] = [...state.selected];
  const entry = state.entries.find((e) => e.path === p);
  if (!entry) return;
  const r = await sheet({
    title: t('renameTitle'), body: t('renamePrompt'), okText: t('ok'),
    input: entry.name, validate: (v) => nameProblem(v.trim()),
  });
  if (!r.ok || r.value.trim() === entry.name) return;
  const dst = state.cwd ? `${state.cwd}/${r.value.trim()}` : r.value.trim();
  const final = await runCli('mv', { device: deviceSpec(selectedDevice()), src: p, dst }, { title: t('rename') });
  if (!final.ok) $('files-status').textContent = errorMessage(final);
  await loadFolder(state.cwd);
}

async function deleteSelected() {
  const items = state.entries.filter((e) => state.selected.has(e.path));
  if (!items.length) return;
  const anyDir = items.some((e) => e.kind === 'dir');
  const what = items.length === 1 ? `“${items[0].name}”` : t('itemsCount', { n: items.length });
  const r = await sheet({
    title: t('deleteTitle'),
    body: anyDir && items.length === 1 ? t('deleteFolderBody', { what }) : t('deleteBody', { what }),
    okText: t('deleteAction'), danger: true,
  });
  if (!r.ok) return;
  // The user agreed here, so the CLI does not need to ask again (--yes).
  const final = await runCli('rm', {
    device: deviceSpec(selectedDevice()), paths: items.map((e) => e.path), recursive: anyDir, yes: true,
  }, { title: t('deleting') });
  if (!final.ok) $('files-status').textContent = errorMessage(final);
  await loadFolder(state.cwd);
}

async function uploadFiles(files) {
  const d = selectedDevice();
  if (!d || !files.length || !state.cwd) return;
  let copied = 0;
  for (const file of files) {
    const name = file.name.normalize('NFC');
    const problem = nameProblem(name);
    if (problem) {
      $('files-status').textContent = `${name}: ${problem}`;
      continue;
    }
    const q = new URLSearchParams({ dir: state.cwd, name, device: deviceSpec(d), mode: 'skip-identical' });
    // The original modification time, so the copy on the HiBy keeps it (not the upload time).
    if (Number.isSafeInteger(file.lastModified) && file.lastModified > 0) q.set('mtime', String(file.lastModified));
    const final = await runCli('put', null, {
      title: t('copying', { name }), upload: `/api/upload?${q}`, file,
    });
    if (final.ok) copied += final.written ?? 0;
    else { $('files-status').textContent = `${name}: ${errorMessage(final)}`; break; }
  }
  if (copied) $('files-status').textContent = t('copied', { n: copied });
  await loadFolder(state.cwd);
}

// ---- pairing ----------------------------------------------------------------------------------

async function pairFlow() {
  const r = await sheet({ title: t('pairTitle'), body: t('pairStep1'), okText: t('pair') });
  if (!r.ok) return;
  const final = await runCli('connect', { device: 'wifi', pair: true }, { title: t('pairTitle') });
  if (final.ok) {
    $('empty-status').textContent = t('paired', { name: final.name });
    // the same HiBy may already be selected: selectDevice() would keep its old "not paired"
    // error, so the app kept saying the HiBy did not know this computer after pairing again
    state.statusError = null; state.status = null;
    await refreshDevices();
    if (state.selectedId) loadStatus();
  } else if (final.code !== 'cancelled') {
    // no HiBy heard on the network: on Windows the firewall may keep its answers out
    const hint = final.code === 'no_device' && state.info?.platform === 'win32' ? ` ${t('pairFirewallHint')}` : '';
    await sheet({ title: t('pairTitle'), body: `${errorMessage(final)}${hint}`, okText: t('ok'), noCancel: true });
  }
}

// Forget the selected HiBy on this computer (its key is deleted here); pair again from the list.
async function unpairFlow() {
  const d = selectedDevice();
  if (!d) return;
  const r = await sheet({ title: t('unpairTitle'), body: t('unpairConfirm', { name: d.name ?? 'HiBy' }), okText: t('unpairBtn') });
  if (!r.ok) return;
  const final = await runCli('connect', { device: `wifi:${d.id}`, forget: true }, { quiet: true });
  if (!final.ok) {
    await sheet({ title: t('unpairTitle'), body: errorMessage(final), okText: t('ok'), noCancel: true });
    return;
  }
  state.status = null; state.statusError = null; state.selectedId = null;
  $('empty-status').textContent = t('unpaired', { name: d.name ?? 'HiBy' });
  await refreshDevices();
}

// ---- updates: build ByOS on this computer and install it over the cable ------------------------
// Four byos-cli runs (docs/DESKTOP_APP.md 5.7): firmware-fetch (or a picked file), build,
// build-send --install. lib/build-flow.mjs turns their lines into the four steps.

const isUsb = (d) => !!d && d.transport === 'usb' && d.reachable !== false && state.upd.demo?.usb !== false;

function versionNewer(a, b) {
  const p = (v) => String(v ?? '').split(/[.+-]/).map((x) => Number.parseInt(x, 10) || 0);
  const x = p(a); const y = p(b);
  for (let i = 0; i < Math.max(x.length, y.length); i++) {
    if ((x[i] ?? 0) !== (y[i] ?? 0)) return (x[i] ?? 0) > (y[i] ?? 0);
  }
  return false;
}

async function loadBuildInfo() {
  if (state.upd.demo || state.upd.running) return;
  const final = await runCli('build-info', {}, { quiet: true });
  if (state.upd.running) return;
  state.upd.info = final.ok ? final : null;
  state.upd.infoError = final.ok ? null : final;
  // A finished install stays on screen; otherwise the steps start from what is already there.
  if (state.upd.flow.phase !== 'done') state.upd.flow = applyInfo(emptyFlow(), final);
  renderUpdates();
  detectPlayer();
}

// ---- which player: chosen by hand (kept), or detected; never guessed -------------------------------
// Windows' USB descriptors (DAC mode names the model; storage mode does not) and, for a HiBy on the
// cable with ByOS, its own files over adb (byos-cli model-detect).

function playerChoice() {
  return decideModel(state.player.signals, state.player.manual);
}

async function detectPlayer() {
  if (state.upd.demo) return;
  const models = modelsOf(state.upd.info);
  if (!models.length) return;
  const signals = [];
  try {
    const r = await api('/api/usb-players');
    signals.push(...usbSignals(r.devices ?? [], models));
  } catch { /* no USB answer: nothing detected */ }
  const d = selectedDevice();
  if (isUsb(d) && !state.upd.running) {
    const final = await runCli('model-detect', { device: deviceSpec(d) }, { quiet: true });
    if (final.ok) signals.push(...adbSignals(final));
  }
  state.player.signals = signals;
  renderUpdates();
}

function choosePlayer(id) {
  state.player.manual = id || null;
  try { if (id) localStorage.setItem('byos.model', id); else localStorage.removeItem('byos.model'); } catch { /* storage may be blocked */ }
  renderUpdates();
}

// The sheet that asks which player, when nothing named it or what was found disagrees.
async function askPlayer() {
  const models = modelsOf(state.upd.info);
  const c = playerChoice();
  let picked = c.model && modelById(models, c.model)?.supported ? c.model : null;
  const r = await sheet({
    title: t('mdAskTitle'),
    body: c.conflict ? conflictText(c, models) : t('mdAskBody'),
    okText: t('mdUse'),
    extra: (box) => {
      for (const m of models) {
        const id = `md-pick-${m.id}`;
        const input = el('input', { type: 'radio', name: 'md-pick', id, value: m.id });
        input.checked = m.id === picked;
        input.disabled = !m.supported;
        input.addEventListener('change', () => { picked = m.id; });
        box.append(el('label', { class: `md-option${m.supported ? '' : ' soon'}`, for: id }, input,
          el('span', { text: m.supported ? m.name : `${m.name} · ${t('mdSoon')}` })));
      }
    },
    collect: () => picked,
    validate: (v) => (v ? null : t('mdAskBody')),
  });
  if (r.ok && r.value) choosePlayer(r.value);
  return r.ok && !!r.value;
}

function conflictText(c, models) {
  const name = (id) => modelById(models, id)?.name ?? id;
  return c.manual && c.detected ? t('mdConflict', { found: name(c.detected), chosen: name(c.model) }) : t('mdConflictNone');
}

// ---- the optional ByOS kernel: its warning and an explicit yes ------------------------------------
async function kernelSheet() {
  const info = state.upd.info;
  const k = info?.kernel;
  if (!k) return false;
  let ack = false;
  const r = await sheet({
    title: t('kWarnTitle'),
    body: t('kWarnLead'),
    okText: t('kUse'),
    danger: true,
    extra: (box) => {
      const ul = el('ul', { class: 'k-risks' });
      for (const key of ['kRisk1', 'kRisk2', 'kRiskR3', 'kRiskR1']) ul.append(el('li', { text: t(key) }));
      box.append(ul, el('p', { class: 'muted small-text', text: t('kSource', { url: k.source ?? 'https://github.com/Grohle/hibyos' }) }));
      const input = el('input', { type: 'checkbox', id: 'k-ack' });
      input.addEventListener('change', () => { ack = input.checked; });
      box.append(el('label', { class: 'k-ack', for: 'k-ack' }, input, el('span', { text: t('kAck') })));
    },
    collect: () => ack,
    validate: (v) => (v ? null : t('kAckNeeded')),
  });
  return r.ok && r.value === true;
}

async function setKernel(on) {
  if (state.upd.running) return;
  if (on) {
    const yes = await kernelSheet();
    state.kernel = yes ? { on: true, acknowledged: true } : { on: false, acknowledged: false };
  } else state.kernel = { on: false, acknowledged: false };
  // a build made with the other kernel no longer counts
  const built = state.upd.info?.build;
  if (built && (built.kernel === 'byos') !== state.kernel.on) Object.assign(state.upd.flow.steps.build, { status: 'todo', detail: null });
  renderUpdates();
}

// The player, the exact official firmware it starts from, and the kernel switch (above the steps).
function renderPlayer() {
  const box = $('upd-model');
  if (!box) return;
  const info = state.upd.info;
  const models = modelsOf(info);
  box.replaceChildren();
  box.hidden = !models.length;
  if (!models.length) return;
  const c = playerChoice();
  const sel = el('select', { id: 'md-select', 'aria-label': t('mdPlayer') });
  sel.append(el('option', { value: '', text: t('mdChoose') }));
  for (const m of models) {
    const o = el('option', { value: m.id, text: m.supported ? m.name : `${m.name} · ${t('mdSoon')}` });
    o.disabled = !m.supported;
    sel.append(o);
  }
  sel.value = c.model && modelById(models, c.model)?.supported ? c.model : '';
  sel.disabled = !!state.upd.running;
  sel.addEventListener('change', () => choosePlayer(sel.value));
  const how = c.conflict ? conflictText(c, models)
    : !c.model ? t('mdNone')
      : c.manual ? t('mdByYou')
        : c.sources.includes('adb') ? t('mdFromAdb') : t('mdFromUsb');
  box.append(el('div', { class: `md-row${c.conflict ? ' warn' : ''}` },
    el('label', { for: 'md-select', text: t('mdPlayer') }), sel, el('span', { class: 'muted small-text', text: how })));
  const m = modelById(models, c.model) ?? models.find((x) => x.buildable);
  const s = m?.stock;
  if (s) {
    box.append(el('div', { class: 'md-stock' },
      el('strong', { text: t('mdStartsFrom') }), el('span', { text: s.label }),
      el('span', { class: 'muted small-text', text: t('mdStockFile', { file: s.file, size: Number(s.size).toLocaleString(), md5: s.md5 }) }),
      el('span', { class: 'muted small-text', text: t('mdStockPage', { page: s.page }) })));
  }
  const k = info?.kernel;
  const cb = el('input', { type: 'checkbox', id: 'k-switch' });
  cb.checked = !!state.kernel.on;
  cb.disabled = !k || !!state.upd.running;
  cb.addEventListener('change', () => setKernel(cb.checked));
  box.append(el('label', { class: `k-row${k ? '' : ' off'}`, for: 'k-switch' }, cb,
    el('span', {}, el('strong', { text: t('kRow') }), el('span', { class: 'muted small-text', text: k ? t('kRowSub') : t('kRowNone') }))));
}

// Runs one byos-cli job for one step and follows it into the flow.
async function runStep(name, command, params, opts = {}) {
  const f = state.upd.flow;
  startStep(f, name);
  renderUpdates();
  const final = await runCli(command, params, {
    ...opts,
    onStarted: (job) => { state.upd.job = job; },
    onEvent: (ev) => {
      if (ev.event === 'progress' || ev.event === 'warn') {
        applyEvent(f, name, ev);
        renderUpdates();
      }
    },
  });
  state.upd.job = null;
  finishStep(f, name, final);
  renderUpdates();
  return final;
}

function resetFailed() {
  const f = state.upd.flow;
  if (f.phase === 'done') state.upd.flow = applyInfo(emptyFlow(), state.upd.info ?? {});
  for (const s of STEPS) if (state.upd.flow.steps[s].status === 'failed') state.upd.flow.steps[s].status = 'todo';
  state.upd.flow.error = null;
  state.upd.flow.errorStep = null;
}

// The whole flow, hands-free after the one confirmation: firmware, build, copy, install.
async function buildAndInstall() {
  const u = state.upd;
  if (u.running || u.demo) return;
  // the player is named first (never guessed): asked when nothing named it or what was found disagrees
  let choice = playerChoice();
  if (!choice.model || choice.ask || !modelById(modelsOf(u.info), choice.model)?.supported) {
    if (!(await askPlayer())) return;
    choice = playerChoice();
    if (!choice.model || choice.ask) return;
  }
  resetFailed();
  u.running = true;
  u.flow.phase = 'running';
  renderUpdates();
  try {
    const f = u.flow;
    if (f.steps.firmware.status !== 'done') {
      if (!(await runStep('firmware', 'firmware-fetch', { model: choice.model }, { title: t('updJobFirmware') })).ok) return;
    }
    if (f.steps.build.status !== 'done') {
      if (!(await runStep('build', 'build', buildParams(choice, state.kernel), { title: t('updJobBuild') })).ok) return;
    }
    const d = selectedDevice();
    if (!isUsb(d)) {
      f.phase = 'idle';
      return;
    }
    const v = u.info?.hibyos_version ?? '';
    const ok = await sheet({ title: t('updConfirmTitle', { v }), body: t('updConfirmBody'), okText: t('updInstall') });
    if (!ok.ok) {
      f.phase = 'idle';
      return;
    }
    const final = await runStep('send', 'build-send', { device: deviceSpec(d), install: true, yes: true }, { title: t('updJobInstall', { v }) });
    if (final.ok) {
      refreshDevices();
      loadStatus();
    }
  } finally {
    u.running = false;
    u.job = null;
    renderUpdates();
  }
}

// A firmware file the user already has (for example from HiBy's page): byos-cli checks it.
async function useFirmwareFile(file) {
  const u = state.upd;
  if (u.running || u.demo || !file) return;
  resetFailed();
  u.running = true;
  try {
    const m = playerChoice().model;
    await runStep('firmware', 'firmware-fetch', null, { title: t('updJobCheckFile'),
      upload: m ? `/api/firmware?model=${encodeURIComponent(m)}` : '/api/firmware', file });
    if (u.flow.phase !== 'failed') u.flow.phase = 'idle';
  } finally {
    u.running = false;
    renderUpdates();
  }
}

function cancelUpdate() {
  const job = state.upd.job;
  if (job?.id) api(`/api/jobs/${job.id}/cancel`, { method: 'POST', body: {} }).catch(() => {});
}

function stepTitle(name, info) {
  const v = info?.hibyos_version ?? '';
  switch (name) {
    case 'firmware': return t('updStepFirmware', { v: info?.firmware?.version ?? '' });
    case 'build': return t('updStepBuild', { v });
    case 'send': return t('updStepSend');
    default: return t('updStepInstall');
  }
}

const MD_REASONS = {
  not_firmware: 'mdWhy_not_firmware', damaged: 'mdWhy_damaged', unknown_model: 'mdWhy_unknown_model',
  wrong_model: 'mdWhy_wrong_model', model_not_supported: 'mdWhy_model_not_supported', byos_build: 'mdWhy_byos_build',
  wrong_version: 'mdWhy_wrong_version', modified: 'mdWhy_modified', no_kernel: 'mdWhy_no_kernel',
};

function stepDetail(name, s, info, flow) {
  const d = selectedDevice();
  if (s.status === 'failed') {
    const e = flow.error;
    // what the refused file is (another player, another version, a ByOS build...), from byos-cli
    if (e?.reason && Object.hasOwn(MD_REASONS, e.reason)) {
      return t(MD_REASONS[e.reason], { label: info?.firmware?.label ?? '', file: info?.firmware?.file ?? 'r3ii_2025.upt' });
    }
    if (name === 'firmware' && e?.code === 'verify') return t('updFwWrong', { file: info?.firmware?.file ?? 'r3ii_2025.upt' });
    if (name === 'firmware' && e?.code === 'no_device') return t('updFwOffline');
    if (name === 'build') return `${t('updBuildFailed')} ${e?.message ?? ''}`.trim();
    if (name === 'install' && e?.btp?.name !== 'E_BATTERY' && e?.code === 'remote') return `${t('updRefused')} ${e?.message ?? ''}`.trim();
    return errorMessage(e);
  }
  const fw = info?.firmware;
  if (name === 'firmware') {
    if (s.status === 'active') {
      return s.phase === 'check' ? t('updFwChecking')
        : s.total ? t('updFwDownloading', { done: fmtBytes(s.done), total: fmtBytes(s.total) }) : t('updFwStarting');
    }
    if (s.status === 'done') return s.detail === 'file' ? t('updFwFromFile') : t('updFwReady');
    return t('updFwTodo', { size: fmtBytes(fw?.size) });
  }
  if (name === 'build') {
    if (s.status === 'active') return t(`stage_${s.phase ?? 'check'}`);
    if (s.status === 'done') return t('updBuildDone', { size: fmtBytes(flow.buildSize || null) || '' });
    return t('updBuildTodo');
  }
  if (name === 'send') {
    if (s.status === 'active') {
      return s.phase === 'put' && s.total ? t('updSendPut', { done: fmtBytes(s.done), total: fmtBytes(s.total) }) : t('updSendHash');
    }
    if (s.status === 'done') return flow.parked.length ? `${t('updSendDone')} ${t('updParked', { names: flow.parked.join(', ') })}` : t('updSendDone');
    return isUsb(d) ? t('updSendTodo') : t('updNeedsUsb');
  }
  if (s.status === 'active') return s.phase === 'reconnect' ? t('updInstallReconnect') : t('updInstallReboot');
  if (s.status === 'done') return t('updInstallDone', { v: flow.result?.version ?? info?.hibyos_version ?? '' });
  return t('updInstallTodo');
}

const SVG_NS = 'http://www.w3.org/2000/svg';
const MARKS = { done: 'M3.5 8.5 6.5 11.5 12.5 4.5', failed: 'M4.5 4.5l7 7M11.5 4.5l-7 7' };

function stepMark(s, i) {
  const m = el('span', { class: 'mark' });
  if (s.status === 'active') m.append(el('span', { class: 'spinner' }));
  else if (MARKS[s.status]) {
    const svg = document.createElementNS(SVG_NS, 'svg');
    svg.setAttribute('viewBox', '0 0 16 16');
    svg.setAttribute('aria-hidden', 'true');
    const path = document.createElementNS(SVG_NS, 'path');
    for (const [k, v] of Object.entries({ d: MARKS[s.status], fill: 'none', stroke: 'currentColor', 'stroke-width': '2', 'stroke-linecap': 'round', 'stroke-linejoin': 'round' })) path.setAttribute(k, v);
    svg.append(path);
    m.append(svg);
  } else m.textContent = String(i + 1);
  return m;
}

function renderUpdates() {
  const u = state.upd;
  const d = selectedDevice();
  const info = u.info;
  const f = u.flow;
  // after an install, the new version (the device list catches up on its next refresh)
  const installed = f.phase === 'done' && f.result?.version ? f.result.version : d?.byos_version ?? null;
  $('upd-title').textContent = installed ? t('updInstalled', { v: installed }) : t('updTitleNoDevice');
  const pill = $('upd-pill');
  if (info) {
    const newer = installed && versionNewer(info.hibyos_version, installed);
    $('upd-sub').textContent = newer
      ? t('updNewer', { v: info.hibyos_version, fw: info.firmware?.version ?? '' })
      : t('updSame', { v: info.hibyos_version, fw: info.firmware?.version ?? '' });
    pill.hidden = !newer && f.phase !== 'done';
    pill.textContent = f.phase === 'done' ? t('updPillDone') : t('updPillNew');
    pill.className = `pill${f.phase === 'done' ? ' ok' : ''}`;
  } else {
    $('upd-sub').textContent = u.infoError ? errorMessage(u.infoError) : t('updLoading');
    pill.hidden = true;
  }

  const list = $('upd-steps');
  list.replaceChildren();
  STEPS.forEach((name, i) => {
    const s = f.steps[name];
    const frac = fraction(s);
    const li = el('li', { class: `step ${s.status}` },
      stepMark(s, i),
      el('div', { class: 'step-body' },
        el('div', { class: 'step-title', text: stepTitle(name, info) }),
        el('div', { class: 'step-detail', text: stepDetail(name, s, info, f) }),
        s.status === 'active'
          ? el('div', { class: `step-bar${frac === null ? ' wait' : ''}` }, el('span', { style: frac === null ? '' : `width:${(frac * 100).toFixed(1)}%` }))
          : null));
    list.append(li);
  });

  const res = $('upd-result');
  res.hidden = !(f.phase === 'done' || (f.phase === 'failed' && f.error?.code !== 'cancelled'));
  res.className = `upd-result${f.phase === 'done' ? ' ok' : ' fail'}`;
  res.replaceChildren();
  if (f.phase === 'done') {
    res.append(el('strong', { text: t('updDoneTitle', { v: f.result?.version ?? info?.hibyos_version ?? '' }) }), el('span', { text: t('updDoneBody') }));
  } else if (!res.hidden) {
    res.append(el('strong', { text: t('updFailTitle') }), el('span', { text: errorMessage(f.error) }));
    if (f.error?.page) res.append(el('span', { class: 'muted', text: t('updPage', { page: f.error.page }) }));
  }

  const go = $('btn-upd-go');
  const usb = isUsb(d);
  go.hidden = u.running || f.phase === 'done';
  go.disabled = !info;
  if (f.phase === 'failed') go.textContent = t('retry');
  else if (!usb) go.textContent = f.steps.build.status === 'done' ? t('updConnectUsb') : t('updBuildOnly');
  else go.textContent = installed && info && installed === info.hibyos_version ? t('updReinstall') : t('updGo');
  if (!usb && f.steps.build.status === 'done') go.disabled = true;
  $('btn-upd-cancel').hidden = !u.running;
  // the user can always pick the official firmware by hand (as in the Android app), also to
  // replace one already checked
  $('btn-fw-file').hidden = !!u.running;
  $('btn-fw-file').textContent = t(f.steps.firmware.status === 'done' ? 'updPickOther' : 'updPickFile');
  // Start Over: when there is a build, or a step failed (never while something runs)
  $('btn-upd-clean').hidden = !!u.running || !info || !(f.steps.build.status === 'done' || f.phase === 'failed' || f.phase === 'done');
  renderPlayer();
  renderByosCheck();
}

// Demo mode only (?demo=NAME): a fixed picture of one state, for screenshots and design review.
function demoUpdates(name) {
  const info = {
    ok: true, hibyos_version: '0.9.0', bundle: 'builtin',
    firmware: { version: '1.3', file: 'r3ii_2025.upt', size: 46759936, can_download: true },
    firmware_ready: false, build: null,
  };
  const f = emptyFlow();
  const doneTo = (n) => { for (const s of STEPS.slice(0, n)) Object.assign(f.steps[s], { status: 'done', detail: 'download' }); };
  f.sendTotal = 47845376 + 8063528;
  f.buildSize = 47845376;
  const usb = name !== 'wifi';
  switch (name) {
    case 'downloading': f.phase = 'running'; Object.assign(f.steps.firmware, { status: 'active', phase: 'download', done: 19 * 1024 ** 2, total: 46759936, unit: 'bytes' }); break;
    case 'building': f.phase = 'running'; doneTo(1); Object.assign(f.steps.build, { status: 'active', phase: 'verify_rootfs', done: 560, total: 1000, unit: 'permille' }); break;
    case 'sending': f.phase = 'running'; doneTo(2); Object.assign(f.steps.send, { status: 'active', phase: 'put', done: 31 * 1024 ** 2, total: f.sendTotal, unit: 'bytes' }); break;
    case 'installing': f.phase = 'running'; doneTo(3); Object.assign(f.steps.install, { status: 'active', phase: 'reboot' }); break;
    case 'done': f.phase = 'done'; doneTo(4); f.result = { version: '0.9.0', state: 'installed' }; break;
    case 'failed': f.phase = 'failed'; doneTo(2); f.steps.send.status = 'done'; f.steps.install.status = 'failed'; f.errorStep = 'install';
      f.error = { ok: false, code: 'remote', message: "the HiBy's battery is at 12 %", btp: { code: 67, name: 'E_BATTERY' } }; break;
    case 'wifi': doneTo(2); break;
    case 'ready': doneTo(1); break;
    default: break;
  }
  if (['building', 'sending', 'installing', 'done', 'failed', 'wifi', 'ready', 'bc-available', 'bc-downloading'].includes(name)) info.firmware_ready = true;
  // the players and the optional kernel (demo "player": nothing named it; "conflict": an R1 on the
  // cable while the R3 II was chosen; "kernel": the ByOS kernel switched on after its warning)
  info.model = 'r3ii_2025';
  info.models = [
    { id: 'r3ii_2025', name: 'HiBy R3 II (2025)', supported: true, buildable: true, recovery: 'none',
      stock: { label: 'HiBy R3 II (2025), official firmware v1.3 of 2 March 2026', version: '1.3', file: 'r3ii_2025.upt', size: 46759936,
        md5: '0d16d09c1458dd2f2cdaf38d0047917a', page: 'https://store.hiby.com/apps/help-center' },
      identify: { usb_audio_product: 'R3II_2025' } },
    { id: 'r1', name: 'HiBy R1', supported: false, buildable: false, recovery: 'vol_up', stock: null, identify: { usb_audio_product: 'R1' } },
  ];
  info.firmware.label = 'HiBy R3 II (2025), official firmware v1.3 of 2 March 2026';
  state.player = { manual: name === 'player' ? null : 'r3ii_2025',
    signals: name === 'player' ? [{ source: 'usb', model: null, detail: 'USB storage product=R1' }]
      : name === 'conflict' ? [{ source: 'adb', model: 'r1', detail: 'usr/share/web/hostname=R1' }] : [] };
  if (name === 'kernel' || name === 'kernel-off' || name === 'kernel-sheet') {
    info.kernel = { model: 'r3ii_2025', version: 'Linux version 4.4.94+ (byos@k4)', size: 3776576, source: 'https://github.com/Grohle/hibyos/tree/v0.9.0/os/kernel44' };
  }
  state.kernel = name === 'kernel' ? { on: true, acknowledged: true } : { on: false, acknowledged: false };
  // the two questions, open as they appear (for screenshots)
  if (name === 'kernel-sheet') setTimeout(() => { kernelSheet(); }, 300);
  if (name === 'player-sheet') { state.player = { manual: null, signals: [] }; setTimeout(() => { askPlayer(); }, 300); }
  // the ByOS check above the steps
  if (name === 'bc-available') { doneTo(2); state.bc = { phase: 'available', current: '0.9.0', latest: '0.9.1', size: 5514631 }; }
  if (name === 'bc-downloading') state.bc = { phase: 'downloading', current: '0.9.0', latest: '0.9.1', done: 2200000, total: 5514631 };
  state.upd = { info, flow: f, running: f.phase === 'running', job: null, demo: { name, usb } };
  state.tab = 'updates';
}

// ---- the Updates tab: a newer ByOS (bundle-update), ByOS versions and Start Over (build-clean) -------

// Beta Versions: the one switch in About (app updates and ByOS files); the Updates tab shows the same one.
async function loadByosBetas() {
  if (!au.s) {
    try { au.s = await api('/api/app-update'); } catch { /* the switch stays off */ }
  }
  state.bv.betas = !!au.s?.betas;
  renderByosBetaSwitch();
  return state.bv.betas;
}

function renderByosBetaSwitch() {
  const cb = $('bc-betas');
  if (!cb) return;
  cb.checked = !!state.bv.betas;
  cb.disabled = !!state.upd.running || state.bv.busy || state.bv.loading || (!!au.s && !au.s.supported);
}

async function setByosBetas(on) {
  state.bv.betas = !!on;
  try {
    au.s = await api('/api/app-update/betas', { method: 'POST', body: { on: !!on } });
    state.bv.betas = !!au.s?.betas;
  } catch { /* keep the old choice */ }
  if (!state.bv.betas && state.bc.phase === 'available' && /-beta/.test(state.bc.latest ?? '')) state.bc = { phase: 'idle', betas: false };
  renderByosCheck();
  if (state.bv.open) await loadByosVersions();
}

async function checkByos() {
  const u = state.upd;
  if (u.running || u.demo || ['checking', 'downloading'].includes(state.bc.phase)) return;
  const betas = await loadByosBetas();
  state.bc = { phase: 'checking', betas };
  renderByosCheck();
  const final = await runCli('bundle-update', { check: true, betas }, { quiet: true });
  if (!final.ok) state.bc = { phase: 'failed', error: final, betas };
  else if (final.available) state.bc = { phase: 'available', current: final.current, latest: final.latest, size: final.size, betas };
  else state.bc = { phase: 'uptodate', current: final.current, betas };
  renderByosCheck();
}

// Downloads the newer ByOS files (signed and checked by byos-cli) and makes them the ones to build.
async function getByos() {
  const u = state.upd;
  const bc = state.bc;
  if (u.running || u.demo || bc.phase !== 'available') return;
  u.running = true;
  state.bc = { ...bc, phase: 'downloading', done: 0, total: bc.size ?? 0 };
  renderByosCheck();
  renderUpdates();
  try {
    const final = await runCli('bundle-update', { pick: bc.latest }, {
      title: t('bcGet', { latest: bc.latest }),
      onStarted: (job) => { u.job = job; },
      onEvent: (ev) => {
        if (ev.event === 'progress' && ev.total > 0) {
          state.bc.done = ev.done;
          state.bc.total = ev.total;
          renderByosCheck();
        }
      },
    });
    if (final.ok) {
      state.bc = { phase: 'done', current: final.current, betas: bc.betas };
      // the build of the older files no longer counts: the steps start again from build-info
      state.upd.flow = emptyFlow();
    } else state.bc = final.code === 'cancelled' ? { ...bc, phase: 'available' } : { phase: 'failed', error: final, betas: bc.betas };
  } finally {
    u.running = false;
    u.job = null;
    renderByosCheck();
    await loadBuildInfo();
    if (state.bv.open) await loadByosVersions();
  }
}

async function loadByosVersions() {
  const b = state.bv;
  if (b.loading || b.busy) return;
  b.open = true;
  b.loading = true; b.error = null;
  renderByosCheck();
  let final;
  try {
    const betas = await loadByosBetas();
    final = await runCli('bundle-update', { list: true, betas }, { quiet: true });
  } catch (e) {
    final = { ok: false, code: e.code ?? 'internal', message: e.message };
  }
  b.loading = false;
  if (!final.ok) { b.error = final; b.list = null; }
  else {
    b.list = Array.isArray(final.versions) ? final.versions : [];
    b.error = null;
    if (b.sel && !b.list.some((x) => x.version === b.sel)) b.sel = null;
  }
  renderByosCheck();
}

async function pickByosVersion(version) {
  const u = state.upd;
  const b = state.bv;
  if (u.running || u.demo || b.busy || b.loading) return;
  const fw = u.info?.firmware?.version ?? '';
  const ok = await sheet({ title: t('bcPickTitle', { v: version }), body: t('bcPickBody', { v: version, fw }), okText: t('bcUse', { v: version }) });
  if (!ok.ok) return;
  u.running = true; b.busy = true; b.sel = version; b.done = 0; b.total = 0; b.fail = null;
  renderByosCheck();
  renderUpdates();
  let picked = false;
  try {
    const final = await runCli('bundle-update', { pick: version }, {
      title: t('bcPickJob', { v: version }),
      onStarted: (job) => { u.job = job; },
      onEvent: (ev) => {
        if (ev.event === 'progress' && ev.total > 0) {
          b.done = ev.done; b.total = ev.total;
          renderByosCheck();
        }
      },
    });
    if (final.ok) {
      state.bc = { phase: 'done', current: final.current, betas: b.betas };
      state.upd.flow = emptyFlow();
      b.sel = null; b.fail = null;
      picked = true;
    } else if (final.code !== 'cancelled') {
      b.fail = final;
    }
  } finally {
    u.running = false; u.job = null; b.busy = false;
    renderByosCheck();
    renderUpdates();
  }
  if (picked) await loadBuildInfo();
  if (picked && state.bv.open) await loadByosVersions();
}

function cancelByosPick() {
  const job = state.upd.job;
  if (job?.id) api(`/api/jobs/${job.id}/cancel`, { method: 'POST', body: {} }).catch(() => {});
}

// "Start Over": the build steps go (byos-cli build-clean); the checked official firmware stays.
async function startOver() {
  const u = state.upd;
  if (u.running || u.demo) return;
  const fw = u.info?.firmware?.version ?? '';
  const ok = await sheet({ title: t('soTitle'), body: t('soBody', { fw }), okText: t('soStart'), danger: true });
  if (!ok.ok) return;
  const final = await runCli('build-clean', {}, { title: t('soStart') });
  state.upd.flow = emptyFlow();
  await loadBuildInfo();
  if (final.ok) toast(t('soDone'));
  else toast(errorMessage(final), 'error');
}

function renderByosCheck() {
  const bc = state.bc;
  const info = state.upd.info;
  const p = $('bc-status');
  const v = bc.current ?? info?.hibyos_version ?? '';
  p.className = 'muted small-text';
  const bar = $('bc-bar');
  bar.hidden = bc.phase !== 'downloading';
  switch (bc.phase) {
    case 'checking': p.textContent = t('bcChecking'); break;
    case 'available': p.textContent = t('bcAvailable', { latest: bc.latest, v }); break;
    case 'uptodate': p.textContent = t('bcUpToDate', { v }); break;
    case 'downloading': {
      const pct = bc.total > 0 ? Math.floor((bc.done * 100) / bc.total) : 0;
      p.textContent = t('bcDownloading', { latest: bc.latest, pct });
      $('bc-fill').style.width = `${pct}%`;
      break;
    }
    case 'done': p.textContent = t('bcDone', { v }); p.className = 'small-text ok'; break;
    case 'failed': p.textContent = t('bcFailed', { msg: errorMessage(bc.error) }); p.className = 'small-text fail'; break;
    default: p.textContent = info ? t('bcCurrent', { v }) : t('updLoading');
  }
  const check = $('btn-bc-check');
  check.hidden = ['available', 'downloading'].includes(bc.phase);
  check.disabled = bc.phase === 'checking' || state.upd.running || !!state.upd.demo;
  const get = $('btn-bc-get');
  get.hidden = bc.phase !== 'available';
  get.disabled = state.upd.running;
  if (bc.phase === 'available') get.textContent = t('bcGet', { latest: bc.latest });
  renderByosBetaSwitch();
  renderByosVersions();
}

function renderByosVersions() {
  const b = state.bv;
  const details = $('bc-versions');
  if (!details) return;
  if (details.open !== !!b.open) details.open = !!b.open;
  const st = $('bv-status');
  const list = $('bv-list');
  const current = state.upd.info?.hibyos_version ?? state.bc.current ?? '';
  st.className = 'au-vstatus';
  if (b.loading && !b.list) st.textContent = t('bcVersionsLoading');
  else if (!b.list && b.error) { st.textContent = t('bcListFailed', { msg: errorMessage(b.error) }); st.className = 'au-vstatus fail'; }
  else if (b.list && !b.list.length) st.textContent = t('bcVersionsNone');
  else st.textContent = '';
  const rows = (b.list ?? []).map((x) => {
    const row = el('button', { class: 'au-vrow', type: 'button', role: 'option', 'aria-selected': String(x.version === b.sel) },
      el('span', { class: 'v', text: x.version }));
    if (x.beta) row.append(el('span', { class: 'badge', text: t('auBeta') }));
    if (x.version === current) row.append(el('span', { class: 'inst', text: t('bcBadgeActive') }));
    const day = fmtDay(x.published);
    if (day) row.append(el('span', { class: 'd', text: day }));
    row.disabled = b.loading || b.busy;
    row.addEventListener('click', () => {
      b.sel = b.sel === x.version ? null : x.version;
      b.fail = null;
      renderByosVersions();
    });
    return row;
  });
  list.replaceChildren(...rows);
  const sel = b.list?.find((x) => x.version === b.sel) ?? null;
  const det = $('bv-detail');
  det.hidden = !sel;
  if (!sel) {
    $('bv-use').disabled = true;
    $('bv-cancel').hidden = true;
    return;
  }
  const active = sel.version === current;
  const picking = b.busy && b.sel === sel.version;
  $('bv-title').textContent = t('auVersionTitle', { v: sel.version });
  $('bv-notes').textContent = t('bcPickHint');
  const pct = b.total > 0 ? Math.floor((b.done * 100) / b.total) : 0;
  $('bv-bar').hidden = !picking;
  if (picking) $('bv-fill').style.width = `${pct}%`;
  const hint = $('bv-hint');
  hint.className = 'au-vhint';
  if (b.fail && !b.busy) { hint.textContent = errorMessage(b.fail); hint.className = 'au-vhint fail'; }
  else if (picking) hint.textContent = t('bcPicking', { v: sel.version, pct });
  else if (active) hint.textContent = t('bcPickActive');
  else hint.textContent = '';
  const use = $('bv-use');
  use.hidden = picking || active;
  use.disabled = b.loading || b.busy || state.upd.running;
  use.textContent = t('bcUse', { v: sel.version });
  $('bv-cancel').hidden = !picking;
}

// ---- About ByOS Desktop: its own update (server.mjs /api/app-update) ------------------------------

const au = { s: null, poll: 0, restarting: false };

async function auCall(p, body) {
  try {
    au.s = body === undefined ? await api(p) : await api(p, { method: 'POST', body });
  } catch (e) {
    au.s = { ...(au.s ?? {}), state: 'failed', error: { code: e.code ?? 'http', message: e.message } };
  }
  if (au.s && typeof au.s.betas === 'boolean') state.bv.betas = !!au.s.betas;
  renderAbout();
  renderByosCheck();
  clearTimeout(au.poll);
  if (au.s?.state === 'downloading' || au.s?.state === 'checking') au.poll = setTimeout(() => auCall('/api/app-update'), 300);
  return au.s;
}

async function auMain() {
  const s = au.s;
  if (!s) return;
  if (s.state === 'available') return auCall('/api/app-update/download', {});
  if (s.state === 'downloading') return auCall('/api/app-update/cancel', {});
  if (s.state === 'ready') {
    if (state.jobs.some((j) => j.state === 'running') || state.upd.running) {
      $('au-status').textContent = t('auBusy');
      return undefined;
    }
    try {
      const r = await api('/api/app-update/install', { method: 'POST', body: {} });
      au.restarting = r.restarting ? 'restart' : 'demo';
      au.s = r;
    } catch (e) {
      au.s = { ...s, state: 'failed', error: { code: e.code ?? 'mismatch', message: e.message } };
    }
    renderAbout();
  }
  return undefined;
}

function renderAppBanner() {
  const banner = $('app-banner');
  if (!banner) return;
  const s = au.s;
  const show = !!s && !au.restarting && (s.state === 'available' || s.state === 'ready');
  banner.hidden = !show;
  if (!show) return;
  $('app-banner-text').textContent = s.state === 'available'
    ? t('auBannerAvailable', { v: s.latest, cur: s.current ?? '' })
    : t('auBannerReady', { v: s.latest });
  $('app-banner-action').textContent = t('auBannerAction');
}

function renderAbout() {
  const s = au.s;
  renderAppBanner();
  $('about-dot').hidden = !(s && (s.state === 'available' || s.state === 'ready'));
  if (!$('about').open && !s) return;
  $('au-version').textContent = s?.current ? t('auVersion', { v: s.current }) : '';
  const st = $('au-status');
  st.className = '';
  const main = $('au-main');
  main.hidden = true;
  main.disabled = false;
  const check = $('au-check');
  check.hidden = !s?.supported || ['available', 'downloading', 'ready'].includes(s.state);
  check.disabled = s?.state === 'checking';
  $('au-auto').checked = s?.auto !== false;
  $('au-auto').disabled = !s?.supported;
  $('au-betas').checked = !!s?.betas;
  $('au-betas').disabled = !s?.supported;
  $('au-versions').hidden = !s?.supported;
  renderVersions();
  $('au-bar').hidden = s?.state !== 'downloading';
  const notes = s?.notes ? (s.notes[getLang()] ?? s.notes.en ?? '') : '';
  $('au-notes').hidden = !notes || !['available', 'downloading', 'ready'].includes(s?.state);
  $('au-notes-text').textContent = notes;
  if (!s || !s.supported) {
    st.textContent = t('auDev');
    return;
  }
  if (au.restarting) {
    st.textContent = au.restarting === 'restart' ? t('auRestarting') : t('auDemoRestart');
    st.className = 'ok';
    check.hidden = true;
    return;
  }
  const when = s.lastCheck ? new Date(s.lastCheck).toLocaleString(getLang()) : null;
  switch (s.state) {
    case 'checking': st.textContent = t('auChecking'); break;
    case 'uptodate': st.textContent = `${t('auUpToDate', { v: s.current })} ${when ? t('auLast', { when }) : ''}`.trim(); break;
    case 'available':
      st.textContent = t('auAvailable', { v: s.latest });
      main.hidden = false;
      main.textContent = t('auDownload', { size: fmtBytes(s.size) });
      break;
    case 'downloading':
      st.textContent = t('auDownloading', { v: s.latest, done: fmtBytes(s.done), total: fmtBytes(s.total) });
      $('au-fill').style.width = `${s.total ? Math.min(100, (s.done * 100) / s.total).toFixed(1) : 0}%`;
      main.hidden = false;
      main.textContent = t('cancel');
      break;
    case 'ready':
      st.textContent = t('auReady', { v: s.latest });
      main.hidden = false;
      // a version picked in the list (an older one too): "Restart to Use 0.8.0"
      main.textContent = s.picked ? t('auRestartTo', { v: s.latest }) : t('auRestart');
      break;
    case 'failed': {
      const e = s.error ?? {};
      const key = `auErr_${e.code}`;
      st.textContent = t(Object.hasOwn(STRINGS_KEYS, key) ? key : 'auErr_internal', { min: e.minutes ?? 60 });
      st.className = 'fail';
      break;
    }
    default: st.textContent = when ? t('auLast', { when }) : '';
  }
}

const STRINGS_KEYS = Object.fromEntries(['offline', 'http', 'rate_limited', 'untrusted', 'mismatch', 'storage', 'unsupported', 'unknown', 'installed', 'busy']
  .map((c) => [`auErr_${c}`, 1]));
const auErr = (e) => t(Object.hasOwn(STRINGS_KEYS, `auErr_${e?.code}`) ? `auErr_${e.code}` : 'auErr_internal', { min: e?.minutes ?? 60 });

// Beta Versions: turned on, the check runs again so a newer beta shows at once.
async function auBetas(on) {
  const s = await auCall('/api/app-update/betas', { on });
  if (!on && state.bc.phase === 'available' && /-beta/.test(state.bc.latest ?? '')) state.bc = { phase: 'idle', betas: false };
  if (on && s?.supported && ['idle', 'uptodate', 'failed'].includes(s.state)) await auCall('/api/app-update/check', {});
  renderByosCheck();
  if (state.bv.open) await loadByosVersions();
}

// All Versions: GitHub's list (read once with the check), a version's notes from its signed index.
const auv = { sel: null, info: null, loading: false };

async function auVersionsOpened() {
  if (!$('au-versions').open || au.s?.versions || auv.loading) return;
  auv.loading = true;
  renderVersions();
  await auCall('/api/app-update/versions', {});
  auv.loading = false;
  renderVersions();
}

async function auSelect(version) {
  auv.sel = version;
  auv.info = null;
  renderVersions();
  let info;
  try {
    info = await api('/api/app-update/version', { method: 'POST', body: { version } });
  } catch (e) {
    info = { version, error: { code: e.code, message: e.message } };
  }
  if (auv.sel === version) { auv.info = info; renderVersions(); }
}

async function auInstallPicked() {
  const s = au.s;
  const v = auv.sel;
  if (!v) return;
  // the picked version is downloaded: Restart to Use it
  if (s?.picked && s.latest === v && s.state === 'ready') { auMain(); return; }
  try {
    au.s = await api('/api/app-update/pick', { method: 'POST', body: { version: v } });
    renderAbout();
    clearTimeout(au.poll);
    if (au.s?.state === 'downloading') au.poll = setTimeout(() => auCall('/api/app-update'), 300);
  } catch (e) {
    auv.info = { ...(auv.info ?? { version: v }), error: { code: e.code, message: e.message } };
    renderVersions();
  }
}

function fmtDay(d) {
  const m = /^(\d{4})-(\d\d)-(\d\d)$/.exec(d ?? '');
  return m ? new Date(Number(m[1]), Number(m[2]) - 1, Number(m[3])).toLocaleDateString(getLang(), { year: 'numeric', month: 'short', day: 'numeric' }) : '';
}

function renderVersions() {
  const s = au.s;
  const list = s?.versions ?? null;
  const st = $('au-vstatus');
  const box = $('au-vlist');
  st.className = 'au-vstatus';
  if (auv.loading && !list) st.textContent = t('auVersionsLoading');
  else if (!list && s?.listError) { st.textContent = auErr(s.listError); st.className = 'au-vstatus fail'; }
  else if (list && !list.length) st.textContent = t('auVersionsNone');
  else st.textContent = '';
  if (auv.sel && list && !list.some((v) => v.version === auv.sel)) { auv.sel = null; auv.info = null; }
  box.replaceChildren(...(list ?? []).map((v) => {
    const row = el('button', { class: 'au-vrow', type: 'button', role: 'option', 'aria-selected': String(v.version === auv.sel) },
      el('span', { class: 'v', text: v.version }));
    if (v.beta) row.append(el('span', { class: 'badge', text: t('auBeta') }));
    if (v.installed) row.append(el('span', { class: 'inst', text: t('auInstalled') }));
    row.append(el('span', { class: 'd', text: fmtDay(v.published) }));
    row.addEventListener('click', () => auSelect(v.version));
    return row;
  }));
  const det = $('au-vdetail');
  det.hidden = !auv.sel;
  if (!auv.sel) return;
  const info = auv.info;
  const cur = list?.find((v) => v.version === auv.sel);
  $('au-vtitle').textContent = t('auVersionTitle', { v: auv.sel });
  $('au-vnotes').textContent = !info ? t('auVersionsLoading') : (info.notes?.[getLang()] ?? info.notes?.en ?? '');
  const hint = $('au-vhint');
  hint.className = 'au-vhint';
  const btn = $('au-vinstall');
  $('au-vdrop').hidden = true;
  btn.hidden = true;
  btn.disabled = false;
  btn.className = 'btn';
  if (cur?.installed) { hint.textContent = t('auPickInstalled'); return; }
  if (info?.error) { hint.textContent = auErr(info.error); hint.className = 'au-vhint fail'; }
  else if (info && !info.supported) { hint.textContent = t('auErr_unsupported'); hint.className = 'au-vhint fail'; return; }
  else hint.textContent = info && !info.newer ? t('auPickOlder', { v: auv.sel, cur: s.current }) : '';
  if (!info || info.error?.code === 'untrusted') return;
  btn.hidden = false;
  const mine = s?.picked && s.latest === auv.sel;
  if (mine && s.state === 'downloading') {
    btn.disabled = true;
    btn.textContent = t('auPickDownloading', { pct: s.total ? Math.floor((s.done * 100) / s.total) : 0 });
  } else if (mine && s.state === 'ready') {
    btn.className = 'btn primary';
    btn.textContent = t('auRestartTo', { v: auv.sel });
    $('au-vdrop').hidden = false; // stay on the running version: the download is dropped
  } else {
    btn.disabled = ['checking', 'downloading'].includes(s?.state) || !!au.restarting;
    btn.textContent = t('auPickInstall', { v: auv.sel });
  }
}

// ---- About › Permissions: what Windows lets ByOS do (server.mjs /api/permissions) ---------------
// Wi-Fi (Windows Firewall), the network type, USB (the HiBy's ADB interface). Read when the
// section is opened; each problem has one fix, and only the firewall one asks Windows (UAC).

const pm = { s: null, loading: false, busy: null };

async function pmLoad() {
  if (pm.loading) return;
  pm.loading = true;
  renderPermissions();
  try {
    pm.s = await api('/api/permissions');
  } catch (e) {
    pm.s = { error: e.message };
  }
  pm.loading = false;
  renderPermissions();
}

async function pmFix(what) {
  pm.busy = what;
  renderPermissions();
  try {
    if (what === 'firewall') pm.s = await api('/api/permissions/firewall', { method: 'POST', body: {} });
    else await api('/api/permissions/open', { method: 'POST', body: { what } });
  } catch (e) {
    pm.s = { ...(pm.s ?? {}), result: 'failed' };
  }
  pm.busy = null;
  renderPermissions();
}

function renderPermissions() {
  const st = $('pm-status');
  const list = $('pm-list');
  if (!st || !list) return;
  const s = pm.s;
  st.className = 'au-vstatus';
  list.replaceChildren();
  list.hidden = true;
  if (!s) { st.textContent = pm.loading ? t('pmChecking') : ''; return; }
  if (s.error) { st.textContent = s.error; st.className = 'au-vstatus fail'; return; }
  if (!s.supported) { st.textContent = t('pmUnsupported'); return; }
  st.textContent = pm.loading ? t('pmChecking') : s.result === 'cancelled' ? t('pmCancelled') : s.result === 'failed' ? t('pmFailed') : '';
  if (s.result === 'failed' || s.result === 'cancelled') st.className = 'au-vstatus fail';
  list.hidden = false;
  const row = (title, help, stateText, cls, fix) => {
    const r = el('div', { class: 'pm-row' },
      el('h4', { text: title }),
      el('span', { class: `pm-state ${cls}`, text: stateText }),
      el('p', { text: help }));
    if (fix) {
      r.append(el('button', {
        class: 'btn', type: 'button', text: pm.busy === fix.what ? t('pmWaiting') : fix.text, disabled: !!pm.busy,
        onclick: () => pmFix(fix.what),
      }));
    }
    list.append(r);
  };
  const fw = {
    allowed: [t('pmAllowed'), 'ok'], missing: [t('pmNotAllowed'), ''], blocked: [t('pmBlocked'), 'fail'], unknown: [t('pmUnknown'), ''],
  }[s.firewall] ?? [t('pmUnknown'), ''];
  row(t('pmWifi'), `${t('pmWifiHelp')}${s.install === 'portable' ? ` ${t('pmWifiPortable')}` : ''}`, fw[0], fw[1],
    s.firewall !== 'allowed' && s.canFix ? { what: 'firewall', text: t('pmAllow') } : null);
  const net = {
    private: [t('pmPrivate'), 'ok'], public: [t('pmPublic'), 'fail'], none: [t('pmNoNetwork'), ''], unknown: [t('pmUnknown'), ''],
  }[s.network] ?? [t('pmUnknown'), ''];
  row(t('pmNetwork'), s.network === 'public' ? t('pmPublicHelp') : t('pmNetworkHelp'), net[0], net[1],
    s.network === 'public' ? { what: 'network', text: t('pmOpenNetwork') } : null);
  const usb = {
    ready: [t('pmUsbReady'), 'ok'], no_driver: [t('pmUsbNoDriver'), 'fail'], storage_only: [t('pmUsbStorage'), ''],
    not_connected: [t('pmUsbNone'), ''], unknown: [t('pmUnknown'), ''],
  }[s.usb] ?? [t('pmUnknown'), ''];
  row(t('pmUsb'), s.usb === 'no_driver' ? t('pmUsbDriverHelp') : s.usb === 'storage_only' ? t('bannerUsbStorage') : t('pmUsbHelp'), usb[0], usb[1],
    s.usb === 'no_driver' ? { what: 'devices', text: t('pmOpenDevices') } : null);
}

// ---- sheets -------------------------------------------------------------------------------------

let sheetBusy = Promise.resolve();

// A modal sheet. Options: title, body, okText, danger, input (initial text), validate(v),
// extra(container), collect() for custom values, noCancel. Resolves { ok, value }.
function sheet(o) {
  const run = () => new Promise((resolve) => {
    const dlg = $('sheet');
    $('sheet-title').textContent = o.title ?? '';
    $('sheet-body').textContent = o.body ?? '';
    const extra = $('sheet-extra');
    extra.replaceChildren();
    $('sheet-error').textContent = '';
    let input = null;
    if (o.input !== undefined) {
      input = el('input', { type: 'text', value: o.input, spellcheck: 'false', autocomplete: 'off' });
      extra.append(input);
    }
    o.extra?.(extra);
    const okBtn = $('sheet-ok');
    okBtn.textContent = o.okText ?? t('ok');
    okBtn.className = `btn primary${o.danger ? ' danger' : ''}`;
    $('sheet-cancel').textContent = t('cancel');
    $('sheet-cancel').hidden = !!o.noCancel;
    const onSubmit = (e) => {
      if (e.submitter?.value !== 'ok') return;
      const value = o.collect ? o.collect() : input?.value ?? null;
      const problem = o.validate?.(value);
      if (problem) {
        e.preventDefault();
        $('sheet-error').textContent = problem;
      }
    };
    $('sheet-form').addEventListener('submit', onSubmit);
    let mine = true; // this sheet is still the one on screen
    dlg.addEventListener('close', () => {
      mine = false;
      $('sheet-form').removeEventListener('submit', onSubmit);
      const ok = dlg.returnValue === 'ok';
      resolve({ ok, value: ok ? (o.collect ? o.collect() : input?.value ?? null) : null });
    }, { once: true });
    dlg.returnValue = '';
    dlg.showModal();
    o.abort?.then(() => { if (mine && dlg.open) dlg.close(''); });
    (input ?? extra.querySelector('input') ?? okBtn).focus();
    if (input) input.select();
  });
  sheetBusy = sheetBusy.then(run, run);
  return sheetBusy;
}

async function pairCodeSheet(ev, abort) {
  const boxes = [];
  const r = await sheet({
    abort,
    title: ev.device ?? t('pairTitle'),
    body: t('pairCode'),
    okText: t('pair'),
    extra: (c) => {
      const row = el('div', { class: 'code-boxes' });
      for (let i = 0; i < (ev.digits ?? 6); i++) {
        const b = el('input', { type: 'text', inputmode: 'numeric', maxlength: '1', 'aria-label': `Digit ${i + 1}` });
        b.addEventListener('input', () => {
          b.value = b.value.replace(/\D/g, '').slice(-1);
          if (b.value && boxes[i + 1]) boxes[i + 1].focus();
        });
        b.addEventListener('keydown', (e) => {
          if (e.key === 'Backspace' && !b.value && boxes[i - 1]) boxes[i - 1].focus();
        });
        b.addEventListener('paste', (e) => {
          const digits = (e.clipboardData?.getData('text') ?? '').replace(/\D/g, '');
          if (digits.length > 1) {
            e.preventDefault();
            boxes.forEach((x, j) => { x.value = digits[j] ?? ''; });
            boxes[Math.min(digits.length, boxes.length) - 1].focus();
          }
        });
        boxes.push(b);
        row.append(b);
      }
      c.append(row);
    },
    collect: () => boxes.map((b) => b.value).join(''),
    validate: (v) => (/^\d{6}$/.test(v) ? null : t('pairCode')),
  });
  return { ok: r.ok, code: r.value };
}

// ---- rendering ----------------------------------------------------------------------------------

function applyStaticText() {
  document.documentElement.lang = getLang();
  for (const n of document.querySelectorAll('[data-i18n]')) n.textContent = t(n.dataset.i18n);
  for (const n of document.querySelectorAll('[data-i18n-title]')) n.title = t(n.dataset.i18nTitle);
  for (const n of document.querySelectorAll('[data-later]')) {
    n.replaceChildren(el('p', { text: t(n.dataset.later) }), el('p', { class: 'small-text', text: t('later', { m: n.dataset.m }) }));
  }
  $('files-empty').textContent = t('emptyFolder');
}

function renderDeviceList() {
  const list = $('device-list');
  list.replaceChildren();
  if (!state.devices.length) {
    list.append(el('li', { class: 'side-item disabled' },
      state.scanning ? el('span', { class: 'spinner' }) : null,
      el('span', { text: state.scanning ? t('searching') : t('noDevices') })));
    return;
  }
  for (const d of state.devices) {
    const offline = d.reachable === false;
    const busy = state.jobs.some((j) => j.state === 'running') && d.id === state.selectedId;
    const li = el('li', {},
      el('button', {
        class: `side-item device${d.id === state.selectedId && state.view === 'device' ? ' selected' : ''}${offline ? ' offline' : ''}`,
        onclick: () => { selectDevice(d.id); showDevice(); },
        title: offline ? t('notConnected') : '',
      },
      el('span', { class: `ico ${d.transport === 'wifi' ? 'ico-wifi' : 'ico-usb'}` }),
      el('span', { class: 'dev-name', text: d.name ?? 'HiBy' }),
      busy ? el('span', { class: 'spinner' }) : offline ? el('span', { class: 'dev-meta', text: '—' }) : null));
    list.append(li);
  }
}

function renderMain() {
  const d = selectedDevice();
  const pc = state.view === 'computer';
  const hub = state.view === 'hub';
  $('computer-view').hidden = !pc;
  $('hub-view').hidden = !hub;
  $('empty-state').hidden = pc || hub || !!d;
  $('device-view').hidden = pc || hub || !d;
  if (!hub) for (const b of document.querySelectorAll('.side-hub')) b.classList.remove('selected');
  if (pc) { renderMedia(); return; }
  if (hub) { renderHub(); return; }
  if (!d) return;
  $('dev-name').textContent = d.name;
  const parts = [`${t('byosVersion')} ${d.byos_version ?? '?'}`, d.transport === 'wifi' ? t('wifi') : t('usb')];
  if (d.reachable === false) parts.push(d.last_seen ? `${t('notConnected')} (${ageText(d.last_seen)})` : t('notConnected'));
  $('dev-sub').textContent = parts.join(' · ');
  for (const b of document.querySelectorAll('#tabs button')) {
    b.setAttribute('aria-selected', String(b.dataset.tab === state.tab));
  }
  for (const p of document.querySelectorAll('.tab-panel')) p.hidden = p.dataset.panel !== state.tab;
  renderBanner();
  renderSummary();
  renderFiles();
  renderUpdates();
  renderMedia();
  renderSync();
  renderCompanion();
}

function renderBanner() {
  const banner = $('banner');
  const action = $('banner-action');
  action.hidden = true;
  action.onclick = null;
  let text = null;
  const s = state.status;
  const sd = s?.sd?.sd_state ?? selectedDevice()?.sd_state;
  const sel = selectedDevice();
  if (sel && sel.reachable === false) {
    // the remembered HiBy, out of reach: its pages show what was last read from it
    text = state.reconnecting ? t('hbReconnecting', { name: sel.name ?? 'HiBy' })
      : state.reconnectError ? `${t('hbOfflineNever', { name: sel.name ?? 'HiBy' })} ${state.reconnectError}` : t('hbOfflineNever', { name: sel.name ?? 'HiBy' });
    if (sel.transport === 'wifi' && !state.reconnecting) {
      action.hidden = false;
      action.textContent = t('hbTryAgain');
      action.onclick = () => reconnect();
    }
  } else if (sel && sel.state === 'sync_not_running' && !state.statusError) {
    text = t('err_daemon_not_running');
    action.hidden = false;
    action.textContent = t('startSync');
    action.onclick = () => loadStatus(true);
  } else if (state.statusError) {
    text = state.statusError.daemonDown ? t('err_daemon_not_running') : errorMessage(state.statusError);
    if (state.statusError.daemonDown && selectedDevice()?.transport === 'usb') {
      action.hidden = false;
      action.textContent = t('startSync');
      action.onclick = () => loadStatus(true);
    }
  } else if (sd === 'usb_storage') text = t('bannerUsbStorage');
  else if (sd === 'no_card') text = t('bannerNoCard');
  else if (['staged', 'waiting_user', 'restart_pending'].includes(s?.update?.state)) text = t('bannerUpdate');   // 'idle' = nothing waiting
  else if (s?.db?.staged) text = t('bannerDbStaged');
  banner.hidden = !text;
  $('banner-text').textContent = text ?? '';
}

function capacityBar(container, parts, total) {
  container.replaceChildren();
  for (const [cls, value] of parts) {
    const span = el('span', { class: cls });
    if (value > 0) span.style.minWidth = '4px';   // a few MB on a 128 GB card still shows
    container.append(span);
    requestAnimationFrame(() => { span.style.flexBasis = `${total ? (100 * value) / total : 0}%`; });
  }
}

function renderSummary() {
  const s = state.status;
  const d = selectedDevice();
  const sd = s?.sd;
  if (sd && sd.sd_total) {
    const usedBytes = sd.sd_total - sd.sd_free;
    capacityBar($('capacity'), [['used', usedBytes]], sd.sd_total);
    $('capacity-legend').replaceChildren(
      el('span', {}, el('i', { style: 'background:var(--accent)' }), t('used'), el('span', { class: 'v', text: fmtBytes(usedBytes) })),
      el('span', {}, el('i', { style: 'background:var(--cap-free)' }), t('freeLabel'), el('span', { class: 'v', text: fmtBytes(sd.sd_free) })),
      el('span', { class: 'muted', text: t('totalCap', { size: fmtBytes(sd.sd_total) }) }),
    );
  } else {
    capacityBar($('capacity'), [], 1);
    $('capacity-legend').replaceChildren();
  }
  if (sd && sd.data_total) {
    capacityBar($('internal'), [['used', sd.data_total - sd.data_free]], sd.data_total);
    $('internal-legend').textContent = `${t('free', { size: fmtBytes(sd.data_free) })} · ${fmtBytes(sd.data_total)}`;
  } else {
    capacityBar($('internal'), [], 1);
    $('internal-legend').textContent = '';
  }

  const facts = $('facts');
  facts.replaceChildren();
  const add = (k, v) => { if (v !== undefined && v !== null && v !== '') facts.append(el('dt', { text: k }), el('dd', { text: String(v) })); };
  if (d) {
    add(t('byosVersion'), d.byos_version);
    add(t('firmware'), d.firmware);
    if (d.serial) add(t('serial'), d.serial);
    add(t('deviceId'), d.id);
    add(t('connection'), `${d.transport === 'wifi' ? t('wifi') : t('usb')}${s?.encrypted ? ` (${t('encrypted')})` : ''}`);
  }
  if (s) {
    if (typeof s.battery === 'number') add(t('battery'), `${s.battery} %${s.charging ? ` (${t('charging')})` : ''}`);
    const sdName = { mounted: t('sdMounted'), usb_storage: t('sdUsbStorage'), no_card: t('sdNoCard'), read_only: t('sdReadOnly') };
    if (sd) add(t('card'), `${sdName[sd.sd_state] ?? sd.sd_state}${sd.sd_fs ? ` · ${sd.sd_fs}` : ''}`);
  }
}

function renderFiles() {
  const crumbs = $('crumbs');
  crumbs.replaceChildren();
  const parts = state.cwd ? state.cwd.split('/') : [];
  crumbs.append(el('button', { text: t('sdRoot'), onclick: () => loadFolder('') }));
  parts.forEach((p, i) => {
    const target = parts.slice(0, i + 1).join('/');
    crumbs.append(el('span', { class: 'sep', text: '›' }), el('button', { text: p, onclick: () => loadFolder(target) }));
  });
  $('btn-up').disabled = !state.cwd;
  $('btn-upload').disabled = !state.cwd;
  $('btn-upload').title = state.cwd ? '' : t('err_E_BAD_PATH');
  $('btn-delete').disabled = state.selected.size === 0;
  $('btn-rename').disabled = state.selected.size !== 1;

  const rows = $('file-rows');
  rows.replaceChildren();
  state.entries.forEach((e, i) => {
    const tr = el('tr', {
      class: `${e.kind === 'dir' ? 'dir' : 'file'}${state.selected.has(e.path) ? ' selected' : ''}`,
      style: `animation-delay:${Math.min(i, 20) * 12}ms`,
      onclick: (ev) => {
        if (!(ev.ctrlKey || ev.metaKey)) state.selected.clear();
        if (state.selected.has(e.path)) state.selected.delete(e.path); else state.selected.add(e.path);
        renderFiles();
      },
      ondblclick: () => { if (e.kind === 'dir') loadFolder(e.path); },
    },
    el('td', {}, el('span', { class: 'fname', text: e.name })),
    el('td', { class: 'num', text: e.kind === 'dir' ? '—' : fmtBytes(e.size) }),
    el('td', { text: kindOf(e) }),
    el('td', { text: fmtDate(e.mtime) }));
    rows.append(tr);
  });
  $('files-empty').hidden = state.entries.length > 0;
}

function renderLcd() {
  const lcd = $('lcd');
  const running = state.jobs.find((j) => j.state === 'running');
  const bar = $('lcd-bar');
  if (running) {
    lcd.classList.add('busy');
    $('lcd-title').textContent = running.progress?.op === 'pair_wait' ? t('pairAllow') : running.title;
    const p = running.progress;
    if (p && p.total > 0) {
      bar.hidden = false;
      $('lcd-fill').style.width = `${Math.min(100, (100 * p.done) / p.total)}%`;
    } else bar.hidden = true;
  } else {
    lcd.classList.remove('busy');
    bar.hidden = true;
    const d = selectedDevice();
    $('lcd-title').textContent = d ? d.name : t('idle');
    const last = state.jobs[0];
    $('lcd-sub').textContent = last ? `${last.title} — ${last.state === 'done' ? t('done') : t('failed')}` : '';
  }
  renderDeviceList();
}

function renderActivity() {
  const list = $('activity-list');
  list.replaceChildren();
  if (!state.jobs.length) {
    list.append(el('li', { class: 'muted', text: t('noActivity') }));
    return;
  }
  for (const j of state.jobs) {
    const stateText = j.state === 'running' ? '…' : j.state === 'done' ? t('done') : errorMessage(j.final);
    const li = el('li', {},
      el('div', { class: 'job-head' },
        el('span', { text: j.title }),
        el('span', { class: `job-state${j.state === 'failed' ? ' fail' : ''}`, text: stateText })));
    if (j.state === 'running' && j.id) {
      li.append(el('button', {
        class: 'btn', text: t('cancel'),
        onclick: () => api(`/api/jobs/${j.id}/cancel`, { method: 'POST', body: {} }).catch(() => {}),
      }));
    }
    if (j.state === 'failed' && j.final) {
      li.append(el('details', {}, el('summary', { text: t('details') }), el('pre', { text: JSON.stringify(j.final, null, 1) })));
    }
    list.append(li);
  }
}

// ---- wiring ------------------------------------------------------------------------------------------

function wire() {
  const sel = $('lang-select');
  for (const [code, label] of Object.entries(LANGS)) sel.append(el('option', { value: code, text: label }));
  sel.value = getLang();
  sel.addEventListener('change', () => {
    setLang(sel.value);
    try { localStorage.setItem('byos.lang', sel.value); } catch { /* storage may be blocked */ }
    applyStaticText();
    renderDeviceList();
    renderMain();
    renderLcd();
    renderAbout();
    renderPermissions();
    renderRunnerBanner();
  });

  $('btn-refresh-devices').addEventListener('click', () => refreshDevices());
  $('btn-pair').addEventListener('click', () => pairFlow());
  $('btn-unpair').addEventListener('click', () => unpairFlow());
  $('lcd').addEventListener('click', () => { renderActivity(); $('activity').showModal(); });
  $('activity').addEventListener('click', (e) => { if (e.target === $('activity')) $('activity').close(); });

  for (const b of document.querySelectorAll('#tabs button')) {
    b.addEventListener('click', () => setTab(b.dataset.tab));
  }

  $('btn-upd-go').addEventListener('click', () => buildAndInstall());
  $('btn-bc-check').addEventListener('click', () => checkByos());
  $('btn-bc-get').addEventListener('click', () => getByos());
  $('bc-betas').addEventListener('change', (e) => setByosBetas(e.target.checked));
  $('bc-versions').addEventListener('toggle', (e) => {
    state.bv.open = e.target.open;
    if (state.bv.open && !state.bv.list && !state.bv.loading && !state.bv.busy) loadByosVersions();
    else renderByosVersions();
  });
  $('bv-use').addEventListener('click', () => { if (state.bv.sel) pickByosVersion(state.bv.sel); });
  $('bv-cancel').addEventListener('click', () => cancelByosPick());
  $('btn-upd-clean').addEventListener('click', () => startOver());

  // About ByOS Desktop
  $('btn-about').addEventListener('click', () => {
    renderAbout();
    $('about').showModal();
    if (!au.s) auCall('/api/app-update');
  });
  $('app-banner-action').addEventListener('click', () => $('btn-about').click());
  $('au-close').addEventListener('click', () => $('about').close());
  $('about').addEventListener('click', (e) => { if (e.target === $('about')) $('about').close(); });
  $('au-check').addEventListener('click', () => auCall('/api/app-update/check', {}));
  $('au-main').addEventListener('click', () => auMain());
  $('au-auto').addEventListener('change', (e) => auCall('/api/app-update/auto', { on: e.target.checked }));
  $('au-betas').addEventListener('change', (e) => auBetas(e.target.checked));
  $('au-versions').addEventListener('toggle', () => auVersionsOpened());
  // About › Permissions: read again each time it is opened (the user may have changed Windows' settings)
  $('pm-section').addEventListener('toggle', (e) => { if (e.target.open) pmLoad(); });
  $('au-vinstall').addEventListener('click', () => auInstallPicked());
  $('au-vdrop').addEventListener('click', () => auCall('/api/app-update/cancel', {}));
  $('btn-upd-cancel').addEventListener('click', () => cancelUpdate());
  $('btn-fw-file').addEventListener('click', () => $('fw-input').click());
  $('fw-input').addEventListener('change', (e) => { useFirmwareFile(e.target.files?.[0]); e.target.value = ''; });

  $('btn-up').addEventListener('click', () => {
    const i = state.cwd.lastIndexOf('/');
    loadFolder(i < 0 ? '' : state.cwd.slice(0, i));
  });
  $('chk-hidden').addEventListener('change', (e) => { state.showHidden = e.target.checked; loadFolder(state.cwd); });
  $('btn-newfolder').addEventListener('click', () => newFolder());
  $('btn-rename').addEventListener('click', () => renameSelected());
  $('btn-delete').addEventListener('click', () => deleteSelected());
  $('btn-upload').addEventListener('click', () => $('file-input').click());
  $('file-input').addEventListener('change', (e) => { uploadFiles([...e.target.files]); e.target.value = ''; });

  const zone = $('drop-zone');
  zone.addEventListener('dragover', (e) => {
    if (!state.cwd || !e.dataTransfer?.types.includes('Files')) return;
    e.preventDefault();
    zone.classList.add('dragging');
  });
  zone.addEventListener('dragleave', (e) => { if (!zone.contains(e.relatedTarget)) zone.classList.remove('dragging'); });
  zone.addEventListener('drop', (e) => {
    e.preventDefault();
    zone.classList.remove('dragging');
    uploadFiles([...(e.dataTransfer?.files ?? [])]);
  });

  document.addEventListener('keydown', (e) => {
    if (state.tab !== 'files' || document.querySelector('dialog[open]')) return;
    if (e.key === 'Delete' && state.selected.size) deleteSelected();
    if (e.key === 'F2' && state.selected.size === 1) renameSelected();
    if (e.key === 'Backspace' && state.cwd) $('btn-up').click();
  });

  // Look for devices again every 5 s while the window is visible and nothing is running.
  setInterval(() => {
    if (document.hidden || state.jobs.some((j) => j.state === 'running') || document.querySelector('dialog[open]')) return;
    refreshDevices();
  }, 5000);
}

async function main() {
  let saved = null;
  try { saved = localStorage.getItem('byos.lang'); } catch { /* storage may be blocked */ }
  // the player chosen by hand earlier (a detection never overwrites it)
  try { state.player.manual = localStorage.getItem('byos.model') || null; } catch { /* storage may be blocked */ }
  const forced = new URLSearchParams(location.search).get('lang');
  setLang(forced ?? saved ?? detectLang(navigator.languages));
  readLocation();
  applyStaticText();
  wire();
  const ctx = {
    t, el, getLang, api, runCli, sheet, errorMessage, selectedDevice, deviceSpec, fmtBytes, setTab, saveLocation, appState: state,
    showComputer, showDevice, syncFromComputer, libraryChanged, showHub, openPlaylists, reconnect, ageText, hubRedraw,
  };
  initMedia(ctx);
  initSync(ctx, { icon, ICONS, toast, messageCard, ageText });
  initCompanion(ctx, { icon, ICONS, toast, messageCard });
  initHub(ctx, { renderMixes: renderMixesCard });
  try {
    state.info = await api('/api/info');
    link.boot = state.info.boot ?? null;
    const badge = $('mode-badge');
    if (state.info.mock) { badge.hidden = false; badge.textContent = t('mockBadge'); }
    if (state.info.error) { badge.hidden = false; badge.className = 'badge warn'; badge.textContent = t('cliMissing'); badge.title = state.info.error; }
    // Demo mode only: ?demo=NAME shows one fixed state of the Updates page (README, screenshots).
    const demo = new URLSearchParams(location.search).get('demo');
    if (state.info.mock && demo) {
      const params = new URLSearchParams(location.search);
      // ?frame=MS: every animation stopped MS after it starts, for a frame-by-frame review
      if (params.has('frame')) {
        const ms = Math.max(0, Number(params.get('frame')) || 0);
        const sheet = [...document.styleSheets].find((x) => (x.href ?? '').endsWith('/app.css'));
        // only the element under review (?framesel=CSS), the rest of the page as it really is by then
        const sel = params.get('framesel') || '*';
        const target = sel.split(',').map((x) => `${x}, ${x} *, ${x}::backdrop`).join(', ');
        sheet?.insertRule(`${target} { animation-play-state: paused !important; animation-delay: -${ms}ms !important; }`, sheet.cssRules.length);
      }
      const tab = demo.startsWith('sync-') ? await demoSync(demo, params)
        : demo.startsWith('hub-') ? await demoHub(demo, params)
        : demo.startsWith('comp-') || demo.startsWith('spot-') ? await demoCompanion(demo, params) : await demoMedia(demo, params);
      if (tab === 'computer') state.view = 'computer';
      else if (tab === 'hub') { state.view = 'hub'; state.hubStart = demo.replace(/^hub-/, ''); }
      else if (tab) { state.tab = tab; state.view = 'device'; }
      else demoUpdates(demo);
    }
  } catch { /* shown by the device list */ }
  renderLcd();
  renderMain();
  if (state.view === 'computer') computerOpened();
  await refreshDevices();
  if (state.view === 'hub') { hubOpened(state.hubStart ?? 'podcasts'); demoHubAfter(); }
  // the app's own update: at most once a day, silent unless a newer version is found
  const demo = state.info?.mock ? new URLSearchParams(location.search).get('demo') : null;
  if (demo === 'about') {
    // demo mode only: About with the made-up update found (README, screenshots). &beta=0|1 sets
    // Beta Versions, &versions=1 opens All Versions, &pick=VERSION selects one in it, &install=1
    // installs it (download and check: Restart to Use).
    const params = new URLSearchParams(location.search);
    if (params.has('beta')) await auCall('/api/app-update/betas', { on: params.get('beta') === '1' });
    await auCall('/api/app-update/check', {});
    renderAbout();
    $('about').showModal();
    if (params.get('versions') === '1' || params.has('pick')) {
      $('au-versions').open = true;
      await auVersionsOpened();
      if (params.has('pick')) await auSelect(params.get('pick'));
      if (params.has('pick') && params.get('install') === '1') await auInstallPicked();
    }
  } else auCall('/api/app-update/check', { quiet: true });
}

main();
