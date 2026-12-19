// ByOS backups card of the Settings & Sound tab (docs/COMPANION_SYNC.md "Backups"): the whole
// set-up of the HiBy in one file. The HiBy keeps its backups in ByOS/backup; here they are listed,
// copied to a folder of this computer (any folder: the user's Google Drive folder keeps them in the
// cloud), made, deleted, and sent back for the HiBy to restore after its user says yes.
// Every device action is one byos-cli command (BackupCommands.kt) through the runner.
// Names and dates from the HiBy are only ever inserted with textContent.

import { STRINGS } from '/i18n.js';

const S = {
  en: {
    bkTitle: 'ByOS Backups',
    bkBody: 'Everything you set up on the HiBy in one file: settings, the Home Screen and its order, Control Center, filters and EQ presets, music sources, radio stations, podcasts, app stores and headphones. The HiBy keeps its backups on its card; keep copies on this computer too.',
    bkNow: 'Back Up Now', bkMaking: 'The HiBy is making a backup…', bkFromFile: 'Restore from a File…',
    bkOnHiby: 'On the HiBy', bkRefresh: 'Refresh', bkLoading: 'Looking at the HiBy\'s backups…', bkNone: 'The HiBy has no backups yet.',
    bkSave: 'Save to This Computer', bkRestore: 'Restore', bkDelete: 'Delete', bkDeleteQ: 'Delete this backup from the HiBy? It cannot be undone.',
    bkFolder: 'Copies on this computer go to {path}.', bkFolderPick: 'Change Folder…', bkDrive: 'To keep them in Google Drive, choose your Google Drive folder (Google Drive for desktop).',
    bkSaved: 'Saved to {path}.', bkMade: 'Backup made on the HiBy and saved to {path}.',
    bkAuto: 'Weekly', bkBefore: 'Before a restore', bkUser: 'Yours', bkAccounts: 'with accounts',
    bkConfirm: 'Confirm on the HiBy', bkConfirmBody: 'The HiBy shows the backup and asks before it restores it. ByOS starts again afterwards.',
    bkRestored: 'Restored. ByOS is starting again on the HiBy.', bkPartial: 'Restored, but some settings could not be: {what}.',
    bkDeclined: 'Not restored: "Not now" was tapped on the HiBy.', bkPending: 'Sent. The HiBy will ask when it is on.',
    bkChecking: 'Checking the file…', bkSending: 'Sending the backup to the HiBy…', bkHolds: 'It holds: {what}.',
    bkNoSecrets: 'Backups made from here never include your account sign-ins. To include them, back up on the HiBy (Settings › General › Backup).',
    bk_home: 'Home and settings', bk_sound: 'sound', bk_filters: 'filters', bk_music_sources: 'music sources', bk_radio: 'radio', bk_podcasts: 'podcasts',
    bk_store: 'app stores', bk_headphones: 'headphones', bk_history: 'history', bk_wallpaper: 'wallpaper', bk_accounts: 'accounts', bk_apps: 'app data',
  },
  es: {
    bkTitle: 'Copias de seguridad de ByOS',
    bkBody: 'Todo lo que has configurado en el HiBy en un archivo: ajustes, la pantalla de inicio y su orden, el centro de control, filtros y ecualizadores, fuentes de música, emisoras, podcasts, tiendas de apps y auriculares. El HiBy guarda sus copias en su tarjeta; guarda copias también en este ordenador.',
    bkNow: 'Hacer copia ahora', bkMaking: 'El HiBy está haciendo la copia…', bkFromFile: 'Restaurar desde un archivo…',
    bkOnHiby: 'En el HiBy', bkRefresh: 'Actualizar', bkLoading: 'Mirando las copias del HiBy…', bkNone: 'El HiBy aún no tiene copias.',
    bkSave: 'Guardar en este ordenador', bkRestore: 'Restaurar', bkDelete: 'Eliminar', bkDeleteQ: '¿Eliminar esta copia del HiBy? No se puede deshacer.',
    bkFolder: 'Las copias de este ordenador van a {path}.', bkFolderPick: 'Cambiar carpeta…', bkDrive: 'Para tenerlas en Google Drive, elige tu carpeta de Google Drive (Google Drive para ordenadores).',
    bkSaved: 'Guardada en {path}.', bkMade: 'Copia hecha en el HiBy y guardada en {path}.',
    bkAuto: 'Semanal', bkBefore: 'Antes de restaurar', bkUser: 'Tuya', bkAccounts: 'con cuentas',
    bkConfirm: 'Confirma en el HiBy', bkConfirmBody: 'El HiBy muestra la copia y pregunta antes de restaurarla. Después ByOS se reinicia.',
    bkRestored: 'Restaurada. ByOS se está reiniciando en el HiBy.', bkPartial: 'Restaurada, pero algunos ajustes no se pudieron: {what}.',
    bkDeclined: 'No se ha restaurado: en el HiBy se pulsó «Ahora no».', bkPending: 'Enviada. El HiBy preguntará cuando esté encendido.',
    bkChecking: 'Comprobando el archivo…', bkSending: 'Enviando la copia al HiBy…', bkHolds: 'Contiene: {what}.',
    bkNoSecrets: 'Las copias hechas desde aquí nunca llevan tus sesiones de cuentas. Para incluirlas, haz la copia en el HiBy (Ajustes › General › Copia de seguridad).',
    bk_home: 'inicio y ajustes', bk_sound: 'sonido', bk_filters: 'filtros', bk_music_sources: 'fuentes de música', bk_radio: 'radio', bk_podcasts: 'podcasts',
    bk_store: 'tiendas de apps', bk_headphones: 'auriculares', bk_history: 'historial', bk_wallpaper: 'fondo', bk_accounts: 'cuentas', bk_apps: 'datos de apps',
  },
  fr: {
    bkTitle: 'Sauvegardes ByOS',
    bkBody: 'Tout ce que vous avez réglé sur le HiBy dans un fichier : réglages, écran d\'accueil et son ordre, centre de contrôle, filtres et égaliseurs, sources de musique, radios, podcasts, boutiques d\'apps et écouteurs. Le HiBy garde ses sauvegardes sur sa carte ; gardez-en aussi une copie sur cet ordinateur.',
    bkNow: 'Sauvegarder maintenant', bkMaking: 'Le HiBy fait la sauvegarde…', bkFromFile: 'Restaurer depuis un fichier…',
    bkOnHiby: 'Sur le HiBy', bkRefresh: 'Actualiser', bkLoading: 'Lecture des sauvegardes du HiBy…', bkNone: 'Le HiBy n\'a encore aucune sauvegarde.',
    bkSave: 'Enregistrer sur cet ordinateur', bkRestore: 'Restaurer', bkDelete: 'Supprimer', bkDeleteQ: 'Supprimer cette sauvegarde du HiBy ? Action irréversible.',
    bkFolder: 'Les copies de cet ordinateur vont dans {path}.', bkFolderPick: 'Changer de dossier…', bkDrive: 'Pour les garder dans Google Drive, choisissez votre dossier Google Drive (Google Drive pour ordinateur).',
    bkSaved: 'Enregistrée dans {path}.', bkMade: 'Sauvegarde faite sur le HiBy et enregistrée dans {path}.',
    bkAuto: 'Hebdomadaire', bkBefore: 'Avant une restauration', bkUser: 'La vôtre', bkAccounts: 'avec les comptes',
    bkConfirm: 'Confirmez sur le HiBy', bkConfirmBody: 'Le HiBy montre la sauvegarde et demande avant de la restaurer. ByOS redémarre ensuite.',
    bkRestored: 'Restaurée. ByOS redémarre sur le HiBy.', bkPartial: 'Restaurée, mais certains réglages n\'ont pas pu l\'être : {what}.',
    bkDeclined: 'Non restaurée : « Plus tard » a été touché sur le HiBy.', bkPending: 'Envoyée. Le HiBy demandera quand il sera allumé.',
    bkChecking: 'Vérification du fichier…', bkSending: 'Envoi de la sauvegarde au HiBy…', bkHolds: 'Elle contient : {what}.',
    bkNoSecrets: 'Les sauvegardes faites d\'ici n\'incluent jamais vos connexions aux comptes. Pour les inclure, sauvegardez sur le HiBy (Réglages › Général › Sauvegarde).',
    bk_home: 'accueil et réglages', bk_sound: 'son', bk_filters: 'filtres', bk_music_sources: 'sources de musique', bk_radio: 'radio', bk_podcasts: 'podcasts',
    bk_store: 'boutiques d\'apps', bk_headphones: 'écouteurs', bk_history: 'historique', bk_wallpaper: 'fond d\'écran', bk_accounts: 'comptes', bk_apps: 'données d\'apps',
  },
};
for (const l of Object.keys(S)) Object.assign(STRINGS[l], S[l]);

let C = null; let rerender = () => {};
const bs = { list: null, loading: false, busy: false, msg: null, folder: null, loadedFor: null };
const t = (k, v) => C.t(k, v);
const el = (...a) => C.el(...a);
const token = () => document.querySelector('meta[name="byos-token"]')?.content ?? '';

function stampDate(stamp) {
  const m = /^(\d{4})(\d{2})(\d{2})-(\d{2})(\d{2})$/.exec(stamp ?? '');
  if (!m) return null;
  return new Date(+m[1], +m[2] - 1, +m[3], +m[4], +m[5]);
}
function whenText(d) { return d ? new Intl.DateTimeFormat(C.getLang(), { dateStyle: 'medium', timeStyle: 'short' }).format(d) : '—'; }
function contentsText(c) { return Object.keys(c ?? {}).map((k) => t(`bk_${k}`)).join(', '); }

async function loadFolder() {
  try { bs.folder = await C.api('/api/backup/folder'); } catch { bs.folder = null; }
}
async function loadList(force = false) {
  const d = C.selectedDevice();
  if (!d || d.reachable === false) { bs.list = null; return; }
  if (bs.loading || (!force && bs.loadedFor === d.id && bs.list)) return;
  bs.loading = true; rerender();
  const final = await C.runCli('backup-list', { device: C.deviceSpec(d) }, { quiet: true });
  bs.loading = false; bs.loadedFor = d.id;
  bs.list = final.ok ? final.backups : [];
  if (!final.ok) bs.msg = { kind: 'err', text: C.errorMessage(final) };
  rerender();
}

async function makeNow() {
  const d = C.selectedDevice(); if (!d) return;
  bs.busy = true; bs.msg = { kind: 'wait', text: t('bkMaking') }; rerender();
  const final = await C.runCli('backup-create', { device: C.deviceSpec(d), pull: true }, { title: t('bkNow') });
  bs.busy = false;
  bs.msg = final.ok ? { kind: 'ok', text: t('bkMade', { path: final.file ?? final.path }), sub: final.contents ? t('bkHolds', { what: contentsText(final.contents) }) : null }
    : { kind: 'err', text: C.errorMessage(final) };
  await loadFolder(); await loadList(true);
}
async function save(b) {
  const d = C.selectedDevice(); if (!d) return;
  bs.busy = true; bs.msg = null; rerender();
  const final = await C.runCli('backup-pull', { device: C.deviceSpec(d), name: b.name }, { title: t('bkSave') });
  bs.busy = false;
  bs.msg = final.ok ? { kind: 'ok', text: t('bkSaved', { path: final.file }), sub: t('bkHolds', { what: contentsText(final.contents) }) } : { kind: 'err', text: C.errorMessage(final) };
  await loadFolder(); rerender();
}
function restoreMsg(final) {
  if (!final.ok) return { kind: 'err', text: C.errorMessage(final) };
  switch (final.state) {
    case 'applied': return { kind: 'ok', text: t('bkRestored') };
    case 'partial': return { kind: 'err', text: t('bkPartial', { what: final.detail ?? '' }) };
    case 'declined': return { kind: '', text: t('bkDeclined') };
    default: return { kind: '', text: t('bkPending') };
  }
}
async function restore(b) {
  const d = C.selectedDevice(); if (!d) return;
  bs.busy = true; bs.msg = { kind: 'wait', text: t('bkConfirm'), sub: t('bkConfirmBody') }; rerender();
  const final = await C.runCli('backup-restore', { device: C.deviceSpec(d), name: b.name }, { title: t('bkRestore') });
  bs.busy = false; bs.msg = restoreMsg(final); rerender();
}
async function remove(b) {
  const d = C.selectedDevice(); if (!d) return;
  if (!window.confirm(t('bkDeleteQ'))) return;
  const final = await C.runCli('backup-delete', { device: C.deviceSpec(d), name: b.name }, { quiet: true });
  if (!final.ok) bs.msg = { kind: 'err', text: C.errorMessage(final) };
  await loadList(true);
}
async function fromFile(file) {
  const d = C.selectedDevice(); if (!file || !d) return;
  bs.busy = true; bs.msg = { kind: 'wait', text: t('bkChecking') }; rerender();
  const res = await fetch('/api/backup/upload', { method: 'POST', headers: { 'X-ByOS-Token': token(), 'X-ByOS-Name': file.name }, body: file });
  const up = await res.json().catch(() => ({}));
  if (!res.ok) { bs.busy = false; bs.msg = { kind: 'err', text: up.error || res.statusText }; rerender(); return; }
  const shown = await C.runCli('backup-show', { file: up.token }, { quiet: true });
  if (!shown.ok) { bs.busy = false; bs.msg = { kind: 'err', text: C.errorMessage(shown) }; rerender(); return; }
  bs.msg = { kind: 'wait', text: t('bkConfirm'), sub: `${t('bkHolds', { what: contentsText(shown.contents) })} ${t('bkConfirmBody')}` }; rerender();
  const final = await C.runCli('backup-push', { device: C.deviceSpec(d), file: up.token, restore: true }, { title: t('bkSending') });
  bs.busy = false; bs.msg = restoreMsg(final);
  await loadList(true);
}
async function pickFolder() {
  try { bs.folder = await C.api('/api/backup/folder', { method: 'POST', body: {} }); } catch (e) { bs.msg = { kind: 'err', text: e.message }; }
  rerender();
}

function msgNode(m) {
  if (!m) return document.createDocumentFragment();
  return el('div', { class: `comp-msg ${m.kind}` }, m.kind === 'wait' ? el('span', { class: 'spinner' }) : null,
    el('div', {}, el('p', { text: m.text }), m.sub ? el('p', { class: 'muted small-text', text: m.sub }) : null));
}

/** The card, for the Settings & Sound tab. ctx: the app's context; again(): draws the tab again. */
export function renderBackupCard(ctx, again) {
  C = ctx; rerender = again;
  const d = C.selectedDevice();
  const offline = !d || d.reachable === false;
  if (!bs.folder) loadFolder().then(() => rerender());
  if (!offline && !bs.loading && (bs.loadedFor !== d.id || !bs.list)) loadList();
  const card = el('section', { class: 'card comp-card bk-card' }, el('h3', { text: t('bkTitle') }), el('p', { class: 'muted comp-lead', text: t('bkBody') }));
  card.append(el('div', { class: 'comp-row' },
    el('button', { class: 'btn primary', text: bs.busy && bs.msg?.text === t('bkMaking') ? t('bkMaking') : t('bkNow'), disabled: offline || bs.busy, onclick: makeNow }),
    el('label', { class: `btn comp-file${offline || bs.busy ? ' disabled' : ''}` }, document.createTextNode(t('bkFromFile')),
      el('input', { type: 'file', accept: '.tar,application/x-tar', disabled: offline || bs.busy, onchange: (e) => { fromFile(e.target.files?.[0]); e.target.value = ''; } }))));
  if (bs.folder) {
    card.append(el('div', { class: 'bk-folder' },
      el('p', { class: 'small-text', text: t('bkFolder', { path: bs.folder.path }) }),
      el('button', { class: 'btn small', text: t('bkFolderPick'), onclick: pickFolder })),
      el('p', { class: 'muted small-text', text: t('bkDrive') }));
  }
  card.append(msgNode(bs.msg));
  const head = el('div', { class: 'bk-head' }, el('h4', { text: t('bkOnHiby') }),
    el('button', { class: 'btn small', text: t('bkRefresh'), disabled: offline || bs.loading, onclick: () => loadList(true) }));
  card.append(head);
  if (bs.loading && !bs.list) card.append(el('p', { class: 'muted', text: t('bkLoading') }));
  else if (bs.list && !bs.list.length) card.append(el('p', { class: 'muted', text: t('bkNone') }));
  else if (bs.list) {
    const ul = el('ul', { class: 'bk-list' });
    for (const b of bs.list) {
      const tag = b.origin === 'automatic' ? t('bkAuto') : b.origin === 'before_restore' ? t('bkBefore') : t('bkUser');
      const sub = [tag, b.version, C.fmtBytes ? C.fmtBytes(b.size) : `${Math.round(b.size / 1024)} KB`, b.secrets ? t('bkAccounts') : null].filter(Boolean).join(' · ');
      ul.append(el('li', { class: 'bk-item' },
        el('div', { class: 'bk-icon' }),
        el('div', { class: 'bk-text' }, el('strong', { text: whenText(stampDate(b.stamp)) }), el('span', { class: 'muted small-text', text: sub })),
        el('div', { class: 'bk-actions' },
          el('button', { class: 'btn small', text: t('bkSave'), disabled: offline || bs.busy || b.valid === false, onclick: () => save(b) }),
          el('button', { class: 'btn small', text: t('bkRestore'), disabled: offline || bs.busy || b.valid === false, onclick: () => restore(b) }),
          el('button', { class: 'btn small danger', text: t('bkDelete'), disabled: offline || bs.busy, onclick: () => remove(b) }))));
    }
    card.append(ul);
  }
  card.append(el('p', { class: 'muted small-text', text: t('bkNoSecrets') }));
  return card;
}

/** Demo mode (?demo=comp-backup): a fixed state for the screenshots. */
export function demoBackup(ctx) {
  C = ctx;
  bs.folder = { path: 'G:\\Mi unidad\\ByOS', chosen: true, name: 'ByOS', files: [] };
  bs.list = [
    { name: 'byos-backup-20261215-1042.tar', size: 331264, origin: 'user', stamp: '20261215-1042', version: 'ByOS 1.2.0', secrets: false, valid: true },
    { name: 'byos-backup-before-restore-20261214-1810.tar', size: 344064, origin: 'before_restore', stamp: '20261214-1810', version: 'ByOS 1.2.0', secrets: true, valid: true },
    { name: 'byos-backup-auto-20261208-2100.tar', size: 327680, origin: 'automatic', stamp: '20261208-2100', version: 'ByOS 1.1.1', secrets: false, valid: true },
  ];
  bs.loadedFor = ctx.selectedDevice()?.id ?? null;
  bs.msg = { kind: 'ok', text: t('bkSaved', { path: 'G:\\Mi unidad\\ByOS\\byos-backup-20261215-1042.tar' }), sub: t('bkHolds', { what: contentsText({ home: 3, sound: 2, filters: 4, music_sources: 2, radio: 1, podcasts: 2, store: 1, headphones: 1 }) }) };
}
