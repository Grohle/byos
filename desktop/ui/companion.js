// Settings & Sound and Spotify tabs (docs/COMPANION_SYNC.md). Every device action is one byos-cli
// command through the runner; the HiBy asks the user before anything it receives is applied.
// Names from Spotify, AutoEq or the HiBy are only ever inserted with textContent.

import { STRINGS } from '/i18n.js';
import { demoBackup, renderBackupCard } from '/backup.js';

const S = {
  en: {
    tabCompanion: 'Settings & Sound', tabSpotify: 'Spotify', compCopy: 'Copy',
    cbTitle: 'Sound and system settings', cbBody: "Keep only the HiBy's settings on this computer, put them back later, or copy them to another HiBy.",
    cbBackup: 'Back Up Now', cbRestore: 'Restore from a File…', cbBacking: 'The HiBy is preparing its settings…',
    cbSaved: 'Backed up {when}', cbSaveCopy: 'Save a Copy…', cbNoSecret: 'Backups never include your Spotify sign-in.',
    cbChoose: 'Choose what to restore', cbSend: 'Send to the HiBy', cbConfirm: 'Confirm on the HiBy…',
    cbConfirmBody: 'The HiBy shows what arrived and asks before changing anything. Go to its home screen if it is inside an app.',
    cbApplied: 'Done: the HiBy applied {what}.', cbDeclined: 'The HiBy said "Not now". Nothing changed.',
    cbPending: 'Sent. The HiBy will ask when it is back on its home screen.', cbPartial: 'The HiBy applied part of it: {what} could not be set.',
    sec_home: 'Home Screen', sec_widgets: 'Widgets', sec_control_center: 'Control Center', sec_gestures: 'Gestures',
    sec_keyboard: 'Language and keyboard', sec_interface: 'Interface', sec_power: 'Battery and energy', sec_sound: 'Sound',
    sec_peq_presets: 'PEQ filters', sec_mseb_presets: 'MSEB presets', sec_spotify: 'Spotify sign-in',
    aeTitle: 'Headphone correction (AutoEq)', aeBody: 'Find your headphones and send their correction to the HiBy as a PEQ filter. Profiles from the AutoEq project (MIT licence).',
    aeSearch: 'Headphone name', aeFind: 'Search', aeNone: 'No profile for "{q}".', aeBy: 'measured by {src}',
    aeSend: 'Send to the HiBy', aeSent: '"{name}" is on the HiBy: Settings › Sound › Parametric EQ › Presets.',
    aePreamp: 'Preamp {db} dB · {n} filters',
    eqTitle: 'Equalizer curves', eqBody: 'Put one of these curves into the HiBy\'s custom equalizer.',
    eq_bass: 'Bass Boost', eq_vocal: 'Vocal', eq_treble: 'Treble', eq_loud: 'Loudness', eq_harman: 'Warm & Smooth',
    spSetupTitle: 'Connect ByOS to Spotify', spSetupBody: 'ByOS uses your own Spotify developer app: it takes about two minutes, once.',
    spStep1: 'Open developer.spotify.com/dashboard and sign in with your Spotify account (the owner of a developer app needs Spotify Premium).',
    spStep2: 'Press Create app. Name: "ByOS". Description: "Imports my playlists to my HiBy".',
    spStep3: 'Under Redirect URIs add both of these, exactly:', spStep4: 'Under "Which API/SDKs are you planning to use?" tick Web API. Accept the terms and press Save.',
    spStep5: 'Open the app\'s Settings, copy the Client ID and paste it here:',
    spStep6: 'In User Management add the email of your Spotify account. A development app works for you and up to five people you add there.',
    spClientId: 'Client ID', spCheck: 'Save and Sign In', spBadId: 'A Client ID is 32 letters and digits (0–9, a–f).',
    spBuiltin: 'Using ByOS\'s Spotify app.', spOwn: 'Use my own Client ID', spChangeId: 'Change Client ID',
    spSignIn: 'Sign In with Spotify', spSigningIn: 'Finish signing in in your browser…', spSignOut: 'Sign Out',
    spSignedAs: 'Signed in as {name}', spPlaylists: 'Your playlists', spLiked: 'Liked Songs', spSongs: '{n} songs',
    spOwnedBy: 'by {owner}', spNotImportable: 'Spotify only shares the songs of playlists you own. Save a copy of it in Spotify to import it.',
    spImported: 'On the HiBy · {missing} missing', spMatching: 'Looking for the songs on the HiBy…',
    spMatched: 'On the HiBy', spUncertain: 'Check these', spMissing: 'Not on the HiBy', spUse: 'Use', spSkip: 'Skip',
    spAcceptAll: 'Accept all from {pct} %', spName: 'Name on the HiBy', spImport: 'Import to the HiBy', spImportAgain: 'Update on the HiBy',
    spDone: '"{name}" is on the HiBy with {n} songs.', spDoneMissing: '{n} songs are not on the HiBy.', spSaveMissing: 'Save the Missing List (CSV)',
    spSendToken: 'Use This Account on the HiBy', spSendTokenBody: 'For Spotify on the HiBy: it gets read-only access to your playlists. The HiBy asks first.',
    spScore: '{pct} % match', spOn: 'on the HiBy:', spBack: 'All Playlists', spNeedLib: 'Reading the HiBy\'s library…',
    spRemembered: 'you chose it before', spExport: 'Export', spExMissing: 'Only missing', spExPresent: 'Only on the HiBy', spExAll: 'All',
    spExSave: 'Save on This Computer', spExHiby: 'Put on the HiBy', spExDone: 'On the HiBy: {path}', spExReady: 'Ready: {n} songs.',
    mxTitle: 'Mixes for you', mxBody: 'Playlists made on this computer from the HiBy\'s library and what you play on it, each with the reason. The HiBy does no work for them.',
    mxMake: 'Make Mixes', mxPush: 'Put Mixes on the HiBy', mxPushing: 'Making the mixes and putting them on the HiBy…', mxPushed: '{n} mixes are on the HiBy (Playlists › "ByOS · …"). They are replaced the next time.',
    mxNoHistory: 'Made from your library only: the HiBy has not shared what you play yet.',
  },
  es: {
    tabCompanion: 'Ajustes y sonido', tabSpotify: 'Spotify', compCopy: 'Copiar',
    cbTitle: 'Ajustes de sonido y sistema', cbBody: 'Guarda solo los ajustes del HiBy en este ordenador, recupéralos más tarde o cópialos a otro HiBy.',
    cbBackup: 'Hacer copia ahora', cbRestore: 'Restaurar desde un archivo…', cbBacking: 'El HiBy está preparando sus ajustes…',
    cbSaved: 'Copia hecha {when}', cbSaveCopy: 'Guardar una copia…', cbNoSecret: 'Las copias nunca incluyen tu sesión de Spotify.',
    cbChoose: 'Elige qué restaurar', cbSend: 'Enviar al HiBy', cbConfirm: 'Confirma en el HiBy…',
    cbConfirmBody: 'El HiBy enseña lo que ha llegado y pregunta antes de cambiar nada. Si está dentro de una app, vuelve a su inicio.',
    cbApplied: 'Listo: el HiBy aplicó {what}.', cbDeclined: 'El HiBy dijo «Ahora no». No cambió nada.',
    cbPending: 'Enviado. El HiBy preguntará cuando vuelva a su inicio.', cbPartial: 'El HiBy aplicó una parte: no se pudo poner {what}.',
    sec_home: 'Inicio', sec_widgets: 'Widgets', sec_control_center: 'Centro de control', sec_gestures: 'Gestos',
    sec_keyboard: 'Idioma y teclado', sec_interface: 'Interfaz', sec_power: 'Batería y energía', sec_sound: 'Sonido',
    sec_peq_presets: 'Filtros PEQ', sec_mseb_presets: 'Preajustes de MSEB', sec_spotify: 'Sesión de Spotify',
    aeTitle: 'Corrección de auriculares (AutoEq)', aeBody: 'Busca tus auriculares y envía su corrección al HiBy como filtro PEQ. Perfiles del proyecto AutoEq (licencia MIT).',
    aeSearch: 'Nombre de los auriculares', aeFind: 'Buscar', aeNone: 'No hay perfil para «{q}».', aeBy: 'medido por {src}',
    aeSend: 'Enviar al HiBy', aeSent: '«{name}» ya está en el HiBy: Ajustes › Sonido › EQ paramétrico › Preajustes.',
    aePreamp: 'Preamplificación {db} dB · {n} filtros',
    eqTitle: 'Curvas de ecualizador', eqBody: 'Pon una de estas curvas en el ecualizador personalizado del HiBy.',
    eq_bass: 'Refuerzo de graves', eq_vocal: 'Voces', eq_treble: 'Agudos', eq_loud: 'Loudness', eq_harman: 'Cálida y suave',
    spSetupTitle: 'Conecta ByOS con Spotify', spSetupBody: 'ByOS usa tu propia app de desarrollador de Spotify: son unos dos minutos, una sola vez.',
    spStep1: 'Abre developer.spotify.com/dashboard y entra con tu cuenta de Spotify (el dueño de una app de desarrollador necesita Spotify Premium).',
    spStep2: 'Pulsa Create app. Nombre: «ByOS». Descripción: «Importa mis listas a mi HiBy».',
    spStep3: 'En Redirect URIs añade estas dos, tal cual:', spStep4: 'En «Which API/SDKs are you planning to use?» marca Web API. Acepta las condiciones y pulsa Save.',
    spStep5: 'Abre Settings de la app, copia el Client ID y pégalo aquí:',
    spStep6: 'En User Management añade el correo de tu cuenta de Spotify. Una app en desarrollo funciona para ti y hasta cinco personas que añadas ahí.',
    spClientId: 'Client ID', spCheck: 'Guardar e iniciar sesión', spBadId: 'Un Client ID tiene 32 letras y números (0–9, a–f).',
    spBuiltin: 'Usando la app de Spotify de ByOS.', spOwn: 'Usar mi propio Client ID', spChangeId: 'Cambiar el Client ID',
    spSignIn: 'Iniciar sesión con Spotify', spSigningIn: 'Termina de iniciar sesión en el navegador…', spSignOut: 'Cerrar sesión',
    spSignedAs: 'Sesión de {name}', spPlaylists: 'Tus listas', spLiked: 'Canciones que te gustan', spSongs: '{n} canciones',
    spOwnedBy: 'de {owner}', spNotImportable: 'Spotify solo comparte las canciones de las listas que son tuyas. Guarda una copia en Spotify para importarla.',
    spImported: 'En el HiBy · faltan {missing}', spMatching: 'Buscando las canciones en el HiBy…',
    spMatched: 'En el HiBy', spUncertain: 'Revisa estas', spMissing: 'No están en el HiBy', spUse: 'Usar', spSkip: 'Saltar',
    spAcceptAll: 'Aceptar todas desde el {pct} %', spName: 'Nombre en el HiBy', spImport: 'Importar al HiBy', spImportAgain: 'Actualizar en el HiBy',
    spDone: '«{name}» ya está en el HiBy con {n} canciones.', spDoneMissing: 'Faltan {n} canciones en el HiBy.', spSaveMissing: 'Guardar la lista de las que faltan (CSV)',
    spSendToken: 'Usar esta cuenta en el HiBy', spSendTokenBody: 'Para Spotify en el HiBy: tendrá acceso de solo lectura a tus listas. El HiBy pregunta antes.',
    spScore: '{pct} % de coincidencia', spOn: 'en el HiBy:', spBack: 'Todas las listas', spNeedLib: 'Leyendo la biblioteca del HiBy…',
    spRemembered: 'lo elegiste antes', spExport: 'Exportar', spExMissing: 'Solo las que faltan', spExPresent: 'Solo las del HiBy', spExAll: 'Todas',
    spExSave: 'Guardar en este ordenador', spExHiby: 'Poner en el HiBy', spExDone: 'En el HiBy: {path}', spExReady: 'Listo: {n} canciones.',
    mxTitle: 'Mezclas para ti', mxBody: 'Listas hechas en este ordenador con la biblioteca del HiBy y lo que escuchas en él, cada una con su motivo. El HiBy no hace ningún trabajo.',
    mxMake: 'Hacer mezclas', mxPush: 'Poner mezclas en el HiBy', mxPushing: 'Haciendo las mezclas y poniéndolas en el HiBy…', mxPushed: 'Hay {n} mezclas en el HiBy (Listas › «ByOS · …»). Se sustituyen la próxima vez.',
    mxNoHistory: 'Hechas solo con tu biblioteca: el HiBy aún no ha compartido lo que escuchas.',
  },
  fr: {
    tabCompanion: 'Réglages et son', tabSpotify: 'Spotify', compCopy: 'Copier',
    cbTitle: 'Réglages du son et du système', cbBody: 'Gardez seulement les réglages du HiBy sur cet ordinateur, remettez-les plus tard ou copiez-les sur un autre HiBy.',
    cbBackup: 'Sauvegarder maintenant', cbRestore: 'Restaurer depuis un fichier…', cbBacking: 'Le HiBy prépare ses réglages…',
    cbSaved: 'Sauvegardé {when}', cbSaveCopy: 'Enregistrer une copie…', cbNoSecret: 'Les sauvegardes n\'incluent jamais votre connexion Spotify.',
    cbChoose: 'Choisissez quoi restaurer', cbSend: 'Envoyer au HiBy', cbConfirm: 'Confirmez sur le HiBy…',
    cbConfirmBody: 'Le HiBy montre ce qui est arrivé et demande avant de changer quoi que ce soit. S\'il est dans une app, revenez à son accueil.',
    cbApplied: 'C\'est fait : le HiBy a appliqué {what}.', cbDeclined: 'Le HiBy a répondu « Plus tard ». Rien n\'a changé.',
    cbPending: 'Envoyé. Le HiBy demandera quand il reviendra à son accueil.', cbPartial: 'Le HiBy en a appliqué une partie : {what} n\'a pas pu être réglé.',
    sec_home: 'Écran d\'accueil', sec_widgets: 'Widgets', sec_control_center: 'Centre de contrôle', sec_gestures: 'Gestes',
    sec_keyboard: 'Langue et clavier', sec_interface: 'Interface', sec_power: 'Batterie et énergie', sec_sound: 'Son',
    sec_peq_presets: 'Filtres PEQ', sec_mseb_presets: 'Préréglages MSEB', sec_spotify: 'Connexion Spotify',
    aeTitle: 'Correction du casque (AutoEq)', aeBody: 'Trouvez votre casque et envoyez sa correction au HiBy comme filtre PEQ. Profils du projet AutoEq (licence MIT).',
    aeSearch: 'Nom du casque', aeFind: 'Rechercher', aeNone: 'Aucun profil pour « {q} ».', aeBy: 'mesuré par {src}',
    aeSend: 'Envoyer au HiBy', aeSent: '« {name} » est sur le HiBy : Réglages › Son › EQ paramétrique › Préréglages.',
    aePreamp: 'Préampli {db} dB · {n} filtres',
    eqTitle: 'Courbes d\'égaliseur', eqBody: 'Mettez l\'une de ces courbes dans l\'égaliseur personnalisé du HiBy.',
    eq_bass: 'Basses renforcées', eq_vocal: 'Voix', eq_treble: 'Aigus', eq_loud: 'Loudness', eq_harman: 'Chaud et doux',
    spSetupTitle: 'Connecter ByOS à Spotify', spSetupBody: 'ByOS utilise votre propre app de développeur Spotify : environ deux minutes, une seule fois.',
    spStep1: 'Ouvrez developer.spotify.com/dashboard et connectez-vous avec votre compte Spotify (le propriétaire d\'une app de développeur doit avoir Spotify Premium).',
    spStep2: 'Appuyez sur Create app. Nom : « ByOS ». Description : « Importe mes playlists sur mon HiBy ».',
    spStep3: 'Dans Redirect URIs ajoutez ces deux adresses, telles quelles :', spStep4: 'Dans « Which API/SDKs are you planning to use? » cochez Web API. Acceptez les conditions et appuyez sur Save.',
    spStep5: 'Ouvrez Settings de l\'app, copiez le Client ID et collez-le ici :',
    spStep6: 'Dans User Management ajoutez l\'e-mail de votre compte Spotify. Une app en développement fonctionne pour vous et jusqu\'à cinq personnes ajoutées là.',
    spClientId: 'Client ID', spCheck: 'Enregistrer et se connecter', spBadId: 'Un Client ID compte 32 lettres et chiffres (0–9, a–f).',
    spBuiltin: 'Utilise l\'app Spotify de ByOS.', spOwn: 'Utiliser mon propre Client ID', spChangeId: 'Changer de Client ID',
    spSignIn: 'Se connecter avec Spotify', spSigningIn: 'Terminez la connexion dans le navigateur…', spSignOut: 'Se déconnecter',
    spSignedAs: 'Connecté : {name}', spPlaylists: 'Vos playlists', spLiked: 'Titres likés', spSongs: '{n} titres',
    spOwnedBy: 'par {owner}', spNotImportable: 'Spotify ne partage que les titres des playlists qui vous appartiennent. Enregistrez-en une copie dans Spotify pour l\'importer.',
    spImported: 'Sur le HiBy · {missing} manquants', spMatching: 'Recherche des titres sur le HiBy…',
    spMatched: 'Sur le HiBy', spUncertain: 'À vérifier', spMissing: 'Absents du HiBy', spUse: 'Utiliser', spSkip: 'Ignorer',
    spAcceptAll: 'Tout accepter dès {pct} %', spName: 'Nom sur le HiBy', spImport: 'Importer sur le HiBy', spImportAgain: 'Mettre à jour sur le HiBy',
    spDone: '« {name} » est sur le HiBy avec {n} titres.', spDoneMissing: '{n} titres ne sont pas sur le HiBy.', spSaveMissing: 'Enregistrer la liste des manquants (CSV)',
    spSendToken: 'Utiliser ce compte sur le HiBy', spSendTokenBody: 'Pour Spotify sur le HiBy : il aura un accès en lecture seule à vos playlists. Le HiBy demande d\'abord.',
    spScore: '{pct} % de correspondance', spOn: 'sur le HiBy :', spBack: 'Toutes les playlists', spNeedLib: 'Lecture de la bibliothèque du HiBy…',
    spRemembered: 'choisi auparavant', spExport: 'Exporter', spExMissing: 'Seulement les manquants', spExPresent: 'Seulement ceux du HiBy', spExAll: 'Tous',
    spExSave: 'Enregistrer sur cet ordinateur', spExHiby: 'Mettre sur le HiBy', spExDone: 'Sur le HiBy : {path}', spExReady: 'Prêt : {n} titres.',
    mxTitle: 'Mix pour vous', mxBody: 'Des playlists faites sur cet ordinateur à partir de la bibliothèque du HiBy et de ce que vous y écoutez, chacune avec sa raison. Le HiBy ne fait aucun calcul.',
    mxMake: 'Créer des mix', mxPush: 'Mettre les mix sur le HiBy', mxPushing: 'Création des mix et envoi au HiBy…', mxPushed: '{n} mix sont sur le HiBy (Playlists › « ByOS · … »). Ils sont remplacés la prochaine fois.',
    mxNoHistory: 'Faits uniquement à partir de votre bibliothèque : le HiBy n\'a pas encore partagé ce que vous écoutez.',
  },
};
for (const l of Object.keys(S)) Object.assign(STRINGS[l], S[l]);

const SECTIONS = ['home', 'widgets', 'control_center', 'gestures', 'keyboard', 'interface', 'power', 'sound', 'peq_presets', 'mseb_presets'];
const EQ_CURVES = {   // 31 Hz .. 16 kHz, dB
  bass: [6, 5, 4, 2, 0, 0, 0, 0, 0, 0], vocal: [-2, -1, 0, 1, 3, 3, 2, 1, 0, -1], treble: [0, 0, 0, 0, 0, 1, 2, 3, 4, 4],
  loud: [5, 4, 2, 0, -1, -1, 0, 1, 3, 4], harman: [4, 3, 1, 0, -1, -1, 0, -1, -2, -3],
};
const REDIRECTS = ['http://127.0.0.1:43821/callback', 'byos-companion://spotify-callback'];

let C = null; let M = null;
const $ = (id) => document.getElementById(id);
const cs = {
  backup: null, backing: false, restore: null, restoreMsg: null,
  aeQuery: '', aeResults: null, aeSel: null, aeProfile: null, aeBusy: false, aeMsg: null, eqMsg: null,
  sp: null, spIdErr: null, signingIn: false, playlists: null, plBusy: false,
  match: null, matching: false, choices: {}, title: '', importing: false, done: null, err: null, tokenMsg: null,
};

const t = (k, v) => C.t(k, v);
const el = (...a) => C.el(...a);
const dev = () => C.selectedDevice();

function card(title, body, ...kids) {
  return el('section', { class: 'card comp-card' }, el('h3', { text: title }), body ? el('p', { class: 'muted comp-lead', text: body }) : null, ...kids);
}
function note(text, kind = '') { return text ? el('p', { class: `comp-note ${kind}`, text }) : null; }
function whenText(d) { return new Intl.DateTimeFormat(C.getLang(), { dateStyle: 'medium', timeStyle: 'short' }).format(d); }
function secNames(list) { return list.map((s) => t(`sec_${s}`)).join(', '); }

// ---- the curve preview (SVG, drawn from the points) ----
function curveSvg(points, w = 260, h = 70) {
  const ns = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(ns, 'svg');
  svg.setAttribute('viewBox', `0 0 ${w} ${h}`); svg.setAttribute('class', 'comp-curve');
  const lx = (hz) => (Math.log10(hz) - Math.log10(20)) / (Math.log10(20000) - Math.log10(20)) * w;
  const ly = (db) => h / 2 - db / 12 * (h / 2 - 4);
  const mid = document.createElementNS(ns, 'line');
  mid.setAttribute('x1', 0); mid.setAttribute('x2', w); mid.setAttribute('y1', h / 2); mid.setAttribute('y2', h / 2); mid.setAttribute('class', 'comp-zero');
  svg.append(mid);
  const p = document.createElementNS(ns, 'path');
  p.setAttribute('d', points.map(([hz, db], i) => `${i ? 'L' : 'M'}${lx(hz).toFixed(1)},${ly(db).toFixed(1)}`).join(' '));
  svg.append(p);
  return svg;
}
const EQ_HZ = [31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000];

// ---- Settings & Sound -------------------------------------------------------------------

async function backupNow() {
  const d = dev(); if (!d) return;
  cs.backing = true; cs.restoreMsg = null; render();
  const final = await C.runCli('settings-backup', { device: C.deviceSpec(d) }, { title: t('cbBackup') });
  cs.backing = false;
  if (final.ok) cs.backup = { file: final.file, sections: final.sections, when: new Date() };
  else cs.restoreMsg = { kind: 'err', text: C.errorMessage(final) };
  render();
}

async function pickRestore(file) {
  if (!file) return;
  const res = await fetch('/api/companion/upload', { method: 'POST', headers: { 'X-ByOS-Token': document.querySelector('meta[name="byos-token"]').content }, body: file });
  const up = await res.json().catch(() => ({}));
  if (!res.ok) { cs.restoreMsg = { kind: 'err', text: up.error || res.statusText }; render(); return; }
  const final = await C.runCli('settings-show', { file: up.token }, { quiet: true });
  if (!final.ok) { cs.restoreMsg = { kind: 'err', text: C.errorMessage(final) }; render(); return; }
  cs.restore = { token: up.token, name: file.name, meta: final.meta, sections: final.sections, chosen: new Set(final.sections.map((s) => s.id).filter((s) => SECTIONS.includes(s))) };
  render();
}

async function sendRestore() {
  const d = dev(); if (!d || !cs.restore) return;
  const chosen = [...cs.restore.chosen];
  cs.restore.sending = true; cs.restoreMsg = { kind: 'wait', text: t('cbConfirm'), sub: t('cbConfirmBody') }; render();
  const final = await C.runCli('settings-restore', { device: C.deviceSpec(d), file: cs.restore.token, sections: chosen }, { title: t('cbSend') });
  cs.restore.sending = false;
  cs.restoreMsg = resultMsg(final, chosen);
  if (final.ok && final.state === 'applied') cs.restore = null;
  render();
}

function resultMsg(final, chosen) {
  if (!final.ok) return { kind: 'err', text: C.errorMessage(final) };
  switch (final.state) {
    case 'applied': return { kind: 'ok', text: t('cbApplied', { what: secNames(chosen) }) };
    case 'declined': return { kind: '', text: t('cbDeclined') };
    case 'partial': return { kind: 'err', text: t('cbPartial', { what: (final.detail ?? []).join(', ') }) };
    default: return { kind: '', text: t('cbPending') };
  }
}

async function aeSearch() {
  const q = cs.aeQuery.trim(); if (!q) return;
  cs.aeBusy = true; cs.aeResults = null; cs.aeSel = null; cs.aeProfile = null; cs.aeMsg = null; render();
  const found = [];
  const final = await C.runCli('autoeq-search', { query: q }, { quiet: true, onEvent: (ev) => { if (ev.event === 'entry') found.push(ev); } });
  cs.aeBusy = false;
  cs.aeResults = final.ok ? found : [];
  if (!final.ok) cs.aeMsg = { kind: 'err', text: C.errorMessage(final) };
  render();
}

async function aeSend(entry) {
  const d = dev(); if (!d) return;
  cs.aeSel = entry.path; cs.aeBusy = true; cs.aeMsg = { kind: 'wait', text: t('cbConfirm'), sub: t('cbConfirmBody') }; render();
  const final = await C.runCli('autoeq-get', { device: C.deviceSpec(d), path: entry.path, send: true }, { title: t('aeSend') });
  cs.aeBusy = false;
  if (final.ok) {
    cs.aeProfile = final;
    const st = final.send?.state;
    cs.aeMsg = st === 'applied' ? { kind: 'ok', text: t('aeSent', { name: final.title }) } : resultMsg({ ok: true, state: st }, ['peq_presets']);
  } else cs.aeMsg = { kind: 'err', text: C.errorMessage(final) };
  render();
}

async function eqSend(key) {
  const d = dev(); if (!d) return;
  cs.eqMsg = { kind: 'wait', text: t('cbConfirm'), sub: t('cbConfirmBody'), key }; render();
  const final = await C.runCli('audio-send', { device: C.deviceSpec(d), eq: EQ_CURVES[key], title: t(`eq_${key}`) }, { title: t('eqTitle') });
  cs.eqMsg = { ...resultMsg(final, ['sound']), key };
  render();
}

function msgNode(m) {
  if (!m) return document.createDocumentFragment();   // append(null) would print "null"
  return el('div', { class: `comp-msg ${m.kind}` }, m.kind === 'wait' ? el('span', { class: 'spinner' }) : null,
    el('div', {}, el('p', { text: m.text }), m.sub ? el('p', { class: 'muted small-text', text: m.sub }) : null));
}

function renderCompanionTab(body) {
  const d = dev();
  const offline = !d || d.reachable === false;
  // backup and restore
  const bk = card(t('cbTitle'), t('cbBody'));
  const row = el('div', { class: 'comp-row' },
    el('button', { class: 'btn primary', text: cs.backing ? t('cbBacking') : t('cbBackup'), disabled: offline || cs.backing, onclick: backupNow }),
    el('label', { class: 'btn comp-file' }, document.createTextNode(t('cbRestore')),
      el('input', { type: 'file', accept: '.byos-settings,text/plain', onchange: (e) => pickRestore(e.target.files?.[0]) })));
  bk.append(row);
  if (cs.backup) {
    const name = cs.backup.file.split('/').pop();
    bk.append(el('div', { class: 'comp-backup' },
      el('div', { class: 'comp-backup-icon' }),
      el('div', { class: 'comp-backup-text' }, el('strong', { text: t('cbSaved', { when: whenText(cs.backup.when) }) }),
        el('span', { class: 'muted', text: secNames(cs.backup.sections.map((s) => s.id)) })),
      el('a', { class: 'btn', href: `/api/companion/file?kind=backup&name=${encodeURIComponent(name)}`, download: name, text: t('cbSaveCopy') })));
  }
  if (cs.restore) {
    const list = el('div', { class: 'comp-sections' });
    for (const s of cs.restore.sections) {
      if (!SECTIONS.includes(s.id)) continue;
      const cb = el('input', { type: 'checkbox', checked: cs.restore.chosen.has(s.id),
        onchange: (e) => { if (e.target.checked) cs.restore.chosen.add(s.id); else cs.restore.chosen.delete(s.id); render(); } });
      list.append(el('label', { class: 'comp-sec' }, cb, el('span', { text: t(`sec_${s.id}`) }), s.detail ? el('span', { class: 'muted', text: s.detail }) : null));
    }
    bk.append(el('div', { class: 'comp-restore' },
      el('h4', { text: `${t('cbChoose')} · ${cs.restore.name}` }), list,
      el('div', { class: 'comp-row' }, el('button', { class: 'btn', text: t('cancel'), onclick: () => { cs.restore = null; render(); } }),
        el('button', { class: 'btn primary', text: t('cbSend'), disabled: offline || !cs.restore.chosen.size || cs.restore.sending, onclick: sendRestore }))));
  }
  bk.append(cs.restoreMsg ? msgNode(cs.restoreMsg) : note(t('cbNoSecret'), 'muted small-text'));
  body.append(renderBackupCard(C, render));   // ByOS backups: the whole set-up in one file (backup.js)
  body.append(bk);

  // AutoEq
  const ae = card(t('aeTitle'), t('aeBody'));
  const input = el('input', { type: 'search', class: 'search-field comp-search', placeholder: t('aeSearch'), value: cs.aeQuery,
    oninput: (e) => { cs.aeQuery = e.target.value; }, onkeydown: (e) => { if (e.key === 'Enter') aeSearch(); } });
  ae.append(el('div', { class: 'comp-row' }, input, el('button', { class: 'btn', text: t('aeFind'), disabled: cs.aeBusy, onclick: aeSearch })));
  if (cs.aeResults) {
    if (!cs.aeResults.length) ae.append(note(t('aeNone', { q: cs.aeQuery })));
    const ul = el('ul', { class: 'comp-list' });
    for (const r of cs.aeResults.slice(0, 12)) {
      const sel = cs.aeSel === r.path;
      ul.append(el('li', { class: sel ? 'sel' : '' },
        el('div', { class: 'comp-li-text' }, el('strong', { text: r.name }), el('span', { class: 'muted', text: t('aeBy', { src: r.rig ? `${r.source} · ${r.rig}` : r.source }) })),
        sel && cs.aeProfile ? el('div', { class: 'comp-li-curve' }, curveSvg(cs.aeProfile.curve), el('span', { class: 'muted small-text', text: t('aePreamp', { db: cs.aeProfile.preamp, n: cs.aeProfile.filters }) })) : null,
        el('button', { class: 'btn', text: t('aeSend'), disabled: offline || cs.aeBusy, onclick: () => aeSend(r) })));
    }
    ae.append(ul);
  }
  ae.append(msgNode(cs.aeMsg));
  body.append(ae);

  // EQ curves
  const eq = card(t('eqTitle'), t('eqBody'));
  const grid = el('div', { class: 'comp-eq-grid' });
  for (const k of Object.keys(EQ_CURVES)) {
    grid.append(el('div', { class: 'comp-eq' }, curveSvg(EQ_HZ.map((hz, i) => [hz, EQ_CURVES[k][i]]), 150, 54),
      el('strong', { text: t(`eq_${k}`) }), el('button', { class: 'btn', text: t('aeSend'), disabled: offline, onclick: () => eqSend(k) })));
  }
  eq.append(grid, msgNode(cs.eqMsg));
  body.append(eq);
  renderMixes(body);
}

// ---- Spotify ---------------------------------------------------------------------------

async function spLoad() {
  const final = await C.runCli('spotify-status', {}, { quiet: true });
  cs.sp = final.ok ? final : { client_source: null };
  render();
  if (cs.sp.signed_in && !cs.playlists) spPlaylists();
}

async function spSaveId(id) {
  if (!/^[0-9a-fA-F]{32}$/.test(id.trim())) { cs.spIdErr = t('spBadId'); render(); return; }
  cs.spIdErr = null;
  const final = await C.runCli('spotify-client-id', { id: id.trim() }, { quiet: true });
  if (!final.ok) { cs.spIdErr = C.errorMessage(final); render(); return; }
  cs.sp = { ...cs.sp, client_source: final.source };
  await spSignIn();
}

async function spSignIn() {
  cs.signingIn = true; cs.err = null; render();
  const final = await C.runCli('spotify-login', {}, { title: t('spSignIn') });
  cs.signingIn = false;
  if (!final.ok) cs.err = C.errorMessage(final);
  await spLoad();
}

async function spSignOut() {
  await C.runCli('spotify-logout', {}, { quiet: true });
  cs.playlists = null; cs.match = null; await spLoad();
}

async function spPlaylists() {
  cs.plBusy = true; render();
  const pls = [];
  const final = await C.runCli('spotify-playlists', {}, { quiet: true, onEvent: (ev) => { if (ev.event === 'entry') pls.push(ev); } });
  cs.plBusy = false;
  if (final.ok) cs.playlists = pls; else cs.err = C.errorMessage(final);
  render();
}

async function spMatch(pl) {
  const d = dev(); if (!d) return;
  cs.match = { pl, results: null }; cs.choices = {}; cs.done = null; cs.err = null; cs.matching = true;
  cs.title = pl.id === 'liked' ? t('spLiked') : pl.name;
  render();
  // the HiBy's library first (the matcher reads byos-cli's index)
  await C.runCli('lib-index', { device: C.deviceSpec(d) }, { quiet: true });
  const rows = [];
  const final = await C.runCli('spotify-match', { device: C.deviceSpec(d), playlist: pl.id }, { title: t('spMatching'), onEvent: (ev) => { if (ev.event === 'entry') rows.push(ev); } });
  cs.matching = false;
  if (final.ok) cs.match = { pl, results: rows, counts: final }; else { cs.err = C.errorMessage(final); cs.match = null; }
  render();
}

const keyOf = (r) => r.track.id ?? `pos:${r.track.pos}`;

async function spImport() {
  const d = dev(); if (!d || !cs.match) return;
  cs.importing = true; render();
  const choices = {};
  for (const r of cs.match.results) {
    const c = cs.choices[keyOf(r)];
    if (c) choices[keyOf(r)] = c;
  }
  const final = await C.runCli('spotify-import', { device: C.deviceSpec(d), playlist: cs.match.pl.id, title: cs.title, choices }, { title: t('spImport') });
  cs.importing = false;
  if (final.ok) { cs.done = final; cs.playlists = null; spPlaylists(); } else cs.err = C.errorMessage(final);
  render();
}

async function spSendToken() {
  const d = dev(); if (!d) return;
  cs.tokenMsg = { kind: 'wait', text: t('cbConfirm'), sub: t('cbConfirmBody') }; render();
  const final = await C.runCli('spotify-send-token', { device: C.deviceSpec(d) }, { title: t('spSendToken') });
  cs.tokenMsg = resultMsg(final, ['spotify']);
  render();
}

function spotifyMark(cls = '') {
  return el('span', { class: `comp-spotify-mark ${cls}` });
}

function renderSetup(body) {
  const c = el('section', { class: 'card comp-card comp-setup' },
    el('div', { class: 'comp-setup-head' }, spotifyMark('big'), el('div', {}, el('h3', { text: t('spSetupTitle') }), el('p', { class: 'muted', text: t('spSetupBody') }))));
  const ol = el('ol', { class: 'comp-steps' });
  ol.append(el('li', {}, el('p', { text: t('spStep1') }), el('a', { href: 'https://developer.spotify.com/dashboard', target: '_blank', rel: 'noopener', text: 'developer.spotify.com/dashboard' })));
  ol.append(el('li', { text: t('spStep2', { who: C.appState.info?.user ?? 'Ana' }) }));
  const uris = el('div', { class: 'comp-uris' });
  for (const u of REDIRECTS) uris.append(el('div', { class: 'comp-uri' }, el('code', { text: u }), el('button', { class: 'btn', text: t('compCopy'), onclick: () => navigator.clipboard?.writeText(u).catch(() => {}) })));
  ol.append(el('li', {}, el('p', { text: t('spStep3') }), uris));
  ol.append(el('li', { text: t('spStep4') }));
  const inp = el('input', { type: 'text', class: 'search-field comp-id', placeholder: '0123456789abcdef0123456789abcdef', spellcheck: 'false', autocomplete: 'off', id: 'comp-id' });
  ol.append(el('li', {}, el('p', { text: t('spStep5') }), el('div', { class: 'comp-row' }, inp,
    el('button', { class: 'btn primary', text: cs.signingIn ? t('spSigningIn') : t('spCheck'), disabled: cs.signingIn, onclick: () => spSaveId($('comp-id').value) })),
  cs.spIdErr ? note(cs.spIdErr, 'err') : null));
  ol.append(el('li', { text: t('spStep6') }));
  c.append(ol);
  if (cs.err) c.append(note(cs.err, 'err'));
  body.append(c);
}

function plTile(pl) {
  const name = pl.id === 'liked' ? t('spLiked') : pl.name;
  const hue = [...pl.id].reduce((a, ch) => (a * 31 + ch.charCodeAt(0)) % 360, 7);
  const art = el('div', { class: `comp-pl-art ${pl.id === 'liked' ? 'liked' : ''}`, style: pl.id === 'liked' ? '' : `--h:${hue}` }, el('span', { text: name.slice(0, 1).toUpperCase() }));
  const sub = pl.imported ? t('spImported', { missing: pl.imported.missing ?? 0 }) : pl.id === 'liked' ? t('spSongs', { n: pl.tracks }) : `${t('spOwnedBy', { owner: pl.owner })} · ${t('spSongs', { n: pl.tracks })}`;
  return el('button', { class: `comp-pl ${pl.importable === false ? 'off' : ''} ${pl.imported ? 'imported' : ''}`, title: pl.importable === false ? t('spNotImportable') : name,
    disabled: pl.importable === false, onclick: () => spMatch(pl) }, art, el('strong', { text: name }), el('span', { class: 'muted', text: sub }));
}

function matchRow(r) {
  const tr = r.track;
  const k = keyOf(r);
  const c = cs.choices[k];
  const pct = r.pct ?? Math.round((r.score ?? 0) * 100);
  const li = el('li', { class: `comp-m ${r.status}` });
  li.append(el('div', { class: 'comp-m-sp' }, el('strong', { text: tr.name }), el('span', { class: 'muted', text: `${tr.artists.join(', ')} · ${tr.album}` })));
  if (r.status === 'uncertain' && r.candidates?.length) {
    const cand = r.candidates.find((x) => x.path === c) ?? r.candidates[0];
    const cp = cand.pct ?? Math.round(cand.score * 100);
    li.append(el('div', { class: 'comp-m-lib' }, el('span', { class: `comp-pct p${cp >= 80 ? 'hi' : cp >= 70 ? 'mid' : 'lo'}`, text: t('spScore', { pct: cp }) }),
      el('span', { text: `${t('spOn')} ${cand.title} — ${cand.artist} · ${cand.album}` })));
    li.append(el('div', { class: 'segmented small comp-m-seg' },
      el('button', { 'aria-selected': c && c !== 'skip' ? 'true' : 'false', text: t('spUse'), onclick: () => { cs.choices[k] = cand.path; render(); } }),
      el('button', { 'aria-selected': c === 'skip' ? 'true' : 'false', text: t('spSkip'), onclick: () => { cs.choices[k] = 'skip'; render(); } })));
  } else if (r.status === 'matched') {
    li.append(el('div', { class: 'comp-m-lib' }, el('span', { class: 'comp-pct phi', text: `${pct} %` }),
      el('span', { class: 'muted', text: (r.remembered ? `${t('spRemembered')} · ` : '') + r.path.split('/').slice(-1)[0] })));
  }
  return li;
}

function renderMatch(body) {
  const m = cs.match;
  const c = el('section', { class: 'card comp-card comp-match' });
  c.append(el('div', { class: 'comp-row comp-match-head' }, el('button', { class: 'btn', text: `‹ ${t('spBack')}`, onclick: () => { cs.match = null; cs.done = null; render(); } }),
    el('h3', { text: m.pl.id === 'liked' ? t('spLiked') : m.pl.name })));
  if (!m.results) { c.append(msgNode({ kind: 'wait', text: t('spMatching') })); body.append(c); return; }
  const groups = { uncertain: [], missing: [], matched: [] };
  for (const r of m.results) groups[r.status]?.push(r);
  const n = m.results.length || 1;
  const bar = el('div', { class: 'comp-bar' });
  for (const [k, cls] of [['matched', 'ok'], ['uncertain', 'mid'], ['missing', 'lo']]) bar.append(el('span', { class: cls, style: `flex-basis:${(groups[k].length / n * 100).toFixed(1)}%` }));
  c.append(bar, el('div', { class: 'comp-legend' },
    el('span', { class: 'ok', text: `${t('spMatched')} ${groups.matched.length}` }), el('span', { class: 'mid', text: `${t('spUncertain')} ${groups.uncertain.length}` }),
    el('span', { class: 'lo', text: `${t('spMissing')} ${groups.missing.length}` })));
  if (groups.uncertain.length) {
    const lim = cs.acceptPct ?? 80;
    const slider = el('input', { type: 'range', min: '60', max: '89', step: '1', value: String(lim), class: 'comp-slider', 'aria-label': t('spAcceptAll', { pct: lim }),
      oninput: (e) => { cs.acceptPct = Number(e.target.value); const b = e.target.nextSibling; if (b) b.textContent = t('spAcceptAll', { pct: cs.acceptPct }); } });
    c.append(el('div', { class: 'comp-group-head' }, el('h4', { text: t('spUncertain') }),
      el('div', { class: 'comp-row' }, slider, el('button', { class: 'btn', text: t('spAcceptAll', { pct: lim }), onclick: () => {
        for (const r of groups.uncertain) { const cd = r.candidates?.[0]; if (cd && (cd.pct ?? Math.round(cd.score * 100)) >= (cs.acceptPct ?? 80)) cs.choices[keyOf(r)] = cd.path; }
        render();
      } }))));
    const ul = el('ul', { class: 'comp-mlist' }); for (const r of groups.uncertain) ul.append(matchRow(r)); c.append(ul);
  }
  if (groups.missing.length) {
    c.append(el('h4', { text: t('spMissing') }));
    const ul = el('ul', { class: 'comp-mlist' }); for (const r of groups.missing.slice(0, 50)) ul.append(matchRow(r)); c.append(ul);
  }
  if (groups.matched.length) {
    const det = el('details', { class: 'comp-matched' }, el('summary', { text: `${t('spMatched')} · ${groups.matched.length}` }));
    const ul = el('ul', { class: 'comp-mlist' }); for (const r of groups.matched.slice(0, 200)) ul.append(matchRow(r)); det.append(ul); c.append(det);
  }
  const name = el('input', { type: 'text', class: 'search-field comp-title', value: cs.title, oninput: (e) => { cs.title = e.target.value; } });
  c.append(el('div', { class: 'comp-import' }, el('label', { class: 'muted', text: t('spName') }), name,
    el('button', { class: 'btn primary', text: m.pl.imported ? t('spImportAgain') : t('spImport'), disabled: cs.importing || !cs.title.trim(), onclick: spImport })));
  if (cs.done) {
    const miss = cs.done.missing_csv ? cs.done.missing_csv.split('/').pop() : null;
    c.append(el('div', { class: 'comp-msg ok' }, el('div', {}, el('p', { text: t('spDone', { name: cs.title, n: cs.done.tracks }) }),
      cs.done.missing ? el('p', { class: 'muted small-text', text: t('spDoneMissing', { n: cs.done.missing }) }) : null,
      miss && cs.done.missing ? el('a', { class: 'btn', href: `/api/companion/file?kind=missing&name=${encodeURIComponent(miss)}`, download: miss, text: t('spSaveMissing') }) : null)));
  }
  // exports: only missing / only on the HiBy / all, as .m3u8 or .csv, here or on the HiBy
  const ex = cs.export ?? (cs.export = { which: 'missing', format: 'csv' });
  const sel = (v, opts, set) => el('select', { class: 'comp-select', onchange: (e) => { set(e.target.value); } },
    ...opts.map(([val, label]) => el('option', { value: val, selected: val === v, text: label })));
  c.append(el('div', { class: 'comp-export' }, el('span', { class: 'muted', text: t('spExport') }),
    sel(ex.which, [['missing', t('spExMissing')], ['present', t('spExPresent')], ['all', t('spExAll')]], (v) => { ex.which = v; }),
    sel(ex.format, [['csv', 'CSV'], ['m3u8', 'M3U8']], (v) => { ex.format = v; }),
    el('button', { class: 'btn', text: t('spExSave'), disabled: !m.pl.imported && !cs.done, onclick: () => spExport(false) }),
    el('button', { class: 'btn', text: t('spExHiby'), disabled: !m.pl.imported && !cs.done, onclick: () => spExport(true) })));
  if (cs.exMsg) c.append(cs.exMsg.file
    ? el('div', { class: 'comp-msg ok' }, el('div', {}, el('p', { text: cs.exMsg.text }), el('a', { class: 'btn', href: `/api/companion/file?kind=missing&name=${encodeURIComponent(cs.exMsg.file)}`, download: cs.exMsg.file, text: t('spExSave') })))
    : msgNode(cs.exMsg));
  if (cs.err) c.append(note(cs.err, 'err'));
  body.append(c);
}

async function spExport(toHiby) {
  const d = dev(); if (!d || !cs.match) return;
  const final = await C.runCli('spotify-export', { device: C.deviceSpec(d), playlist: cs.match.pl.id, which: cs.export.which, format: cs.export.format, toHiby }, { title: t('spExport') });
  if (!final.ok) cs.exMsg = { kind: 'err', text: C.errorMessage(final) };
  else if (toHiby) cs.exMsg = { kind: 'ok', text: t('spExDone', { path: final.playlist }) };
  else cs.exMsg = { kind: 'ok', text: t('spExReady', { n: final.lines }), file: String(final.file).split('/').pop() };
  render();
}

// ---- mixes made on this computer (recs-build) ----
async function mixesBuild(push) {
  const d = dev(); if (!d) return;
  cs.mixBusy = true; cs.mixMsg = push ? { kind: 'wait', text: t('mxPushing') } : null; render();
  await C.runCli('lib-index', { device: C.deviceSpec(d) }, { quiet: true });
  const mixes = [];
  const final = await C.runCli('recs-build', { device: C.deviceSpec(d), push }, { title: t('mxTitle'), onEvent: (ev) => { if (ev.event === 'entry') mixes.push(ev); } });
  cs.mixBusy = false;
  if (final.ok) { cs.mixes = mixes; cs.mixMsg = push ? { kind: 'ok', text: t('mxPushed', { n: (final.pushed ?? []).length }) } : (final.plays ? null : { kind: '', text: t('mxNoHistory') }); }
  else cs.mixMsg = { kind: 'err', text: C.errorMessage(final) };
  render();
}

function renderMixes(body) {
  const d = dev(); const offline = !d || d.reachable === false;
  const c = card(t('mxTitle'), t('mxBody'), el('div', { class: 'comp-row' },
    el('button', { class: 'btn', text: t('mxMake'), disabled: offline || cs.mixBusy, onclick: () => mixesBuild(false) }),
    el('button', { class: 'btn primary', text: t('mxPush'), disabled: offline || cs.mixBusy, onclick: () => mixesBuild(true) })));
  if (cs.mixes?.length) {
    const g = el('div', { class: 'comp-mix-grid' });
    for (const mx of cs.mixes) {
      const hue = [...mx.id].reduce((a, ch) => (a * 31 + ch.charCodeAt(0)) % 360, 11);
      g.append(el('div', { class: 'comp-mix' }, el('div', { class: 'comp-pl-art', style: `--h:${hue}` }, el('span', { text: mx.title.replace(/^Daily Mix /, '').slice(0, 1) })),
        el('strong', { text: mx.title }), el('span', { class: 'muted', text: mx.reason }), el('span', { class: 'muted small-text', text: t('spSongs', { n: mx.tracks }) })));
    }
    c.append(g);
  }
  c.append(msgNode(cs.mixMsg));
  body.append(c);
}

function renderSpotifyTab(body) {
  if (!cs.sp) { body.append(msgNode({ kind: 'wait', text: '…' })); return; }
  if (!cs.sp.client_source) { renderSetup(body); return; }
  if (cs.match) { renderMatch(body); return; }
  const head = el('section', { class: 'card comp-card comp-sp-head' }, spotifyMark());
  if (cs.sp.signed_in) {
    head.append(el('div', { class: 'comp-sp-who' }, el('strong', { text: t('spSignedAs', { name: cs.sp.account?.name ?? '' }) }),
      el('span', { class: 'muted small-text', text: cs.sp.client_source === 'byos' ? t('spBuiltin') : `${t('spClientId')} ✓` })),
    el('span', { class: 'spacer' }), el('button', { class: 'btn', text: t('spChangeId'), onclick: async () => { await C.runCli('spotify-client-id', { clear: true }, { quiet: true }); cs.playlists = null; spLoad(); } }),
    el('button', { class: 'btn', text: t('spSignOut'), onclick: spSignOut }));
  } else {
    head.append(el('div', { class: 'comp-sp-who' }, el('strong', { text: t('spSetupTitle') }), el('span', { class: 'muted small-text', text: cs.sp.client_source === 'byos' ? t('spBuiltin') : `${t('spClientId')} ✓` })),
      el('span', { class: 'spacer' }), el('button', { class: 'btn primary', text: cs.signingIn ? t('spSigningIn') : t('spSignIn'), disabled: cs.signingIn, onclick: spSignIn }));
  }
  body.append(head);
  if (cs.err) body.append(note(cs.err, 'err'));
  if (!cs.sp.signed_in) return;
  const pc = card(t('spPlaylists'), null);
  if (!cs.playlists) pc.append(msgNode({ kind: 'wait', text: '…' }));
  else { const g = el('div', { class: 'comp-pl-grid' }); for (const p of cs.playlists) g.append(plTile(p)); pc.append(g); }
  body.append(pc);
  const tk = card(t('spSendToken'), t('spSendTokenBody'), el('div', { class: 'comp-row' }, el('button', { class: 'btn', text: t('spSendToken'), disabled: !dev() || dev().reachable === false, onclick: spSendToken })));
  tk.append(msgNode(cs.tokenMsg));
  body.append(tk);
}

// ---- tab plumbing -----------------------------------------------------------------------

function render() {
  if (C.appState.view === 'hub') C.hubRedraw?.(); // Library › Playlists shows the mixes too
  const a = $('comp-body'); const b = $('spot-body');
  if (a && C.appState.tab === 'companion') { a.replaceChildren(); renderCompanionTab(a); }
  if (b && C.appState.tab === 'spotify') { b.replaceChildren(); renderSpotifyTab(b); }
}

export function initCompanion(ctx, media) { C = ctx; M = media; }
export function renderCompanion() { if (C) render(); }
// The mixes card, for the sidebar's Playlists page (hub.js).
export function renderMixesCard(body) { renderMixes(body); }
export function companionTabOpened(tab) {
  if (tab === 'spotify' && !cs.sp) spLoad();
  render();
}

// Demo mode (?demo=comp-...): fixed states for the README and the screenshots.
export async function demoCompanion(name) {
  const now = new Date(2026, 11, 15, 13, 5);
  const pick = (i) => ({ path: `./${i[1]}/over-ear/${encodeURIComponent(i[0])}`, name: i[0], source: i[1], rig: i[2] ?? '' });
  const curve = [[20, 6.6], [32, 6.4], [50, 5.9], [80, 4.4], [125, 1.8], [200, 0.1], [315, -0.6], [500, -0.4], [800, -0.2], [1250, -0.6], [2000, 0.6], [3150, -1.4], [5000, -0.8], [8000, 3.9], [12500, 1.2], [16000, -0.6], [20000, -1.9]];
  switch (name) {
    case 'comp-settings':
      cs.backup = { file: 'backups/HiBy 2026-12-15T13-05-00.byos-settings', sections: SECTIONS.slice(0, 9).map((id) => ({ id })), when: now };
      cs.aeQuery = 'HD 650';
      cs.aeResults = [['Sennheiser HD 650', 'oratory1990'], ['Sennheiser HD 650', 'crinacle', 'GRAS 43AG-7'], ['Sennheiser HD 650', 'Rtings'], ['Sennheiser HD 660 S', 'oratory1990']].map(pick);
      cs.aeSel = cs.aeResults[0].path; cs.aeProfile = { curve, preamp: -6.1, filters: 10, title: 'Sennheiser HD 650 (oratory1990)' };
      cs.aeMsg = { kind: 'ok', text: t('aeSent', { name: 'Sennheiser HD 650 (oratory1990)' }) };
      return 'companion';
    case 'comp-backup':
      demoBackup(C);
      return 'companion';
    case 'comp-restore':
      cs.restore = { token: 'x', name: 'HiBy 2026-12-01.byos-settings', meta: {}, sections: ['home', 'widgets', 'control_center', 'gestures', 'keyboard', 'sound', 'peq_presets', 'mseb_presets'].map((id) => ({ id, detail: id === 'peq_presets' ? 'HD 650, Moondrop Aria' : id === 'mseb_presets' ? 'Warm, Vocal' : '' })), chosen: new Set(['home', 'control_center', 'sound', 'peq_presets']) };
      cs.restoreMsg = { kind: 'wait', text: t('cbConfirm'), sub: t('cbConfirmBody') };
      return 'companion';
    case 'spot-setup':
      cs.sp = { client_source: null };
      return 'spotify';
    case 'spot-playlists':
      cs.sp = { client_source: 'user', signed_in: true, account: { name: 'Ana' } };
      cs.playlists = [
        { id: 'liked', name: 'Liked Songs', owner: 'Ana', tracks: 412, importable: true },
        { id: '3cEYpjA9oz9GiPac4AsH4n', name: 'Road Trip', owner: 'Ana', tracks: 58, importable: true, imported: { missing: 4 } },
        { id: '1h0CEZCm6IbFTbxThn6Xcs', name: 'Sunday Jazz', owner: 'Ana', tracks: 37, importable: true },
        { id: '6UeSakyzhiEt4NB3UAd6NQ', name: 'Running 170 BPM', owner: 'Ana', tracks: 92, importable: true },
        { id: '37i9dQZF1DX0XUsuxWHRQd', name: 'RapCaviar', owner: 'Spotify', tracks: 50, importable: false },
        { id: '2Ab8oEEeDSqA0ZsyaVUZ0r', name: 'Indie Mornings', owner: 'Marco', tracks: 120, importable: true },
      ];
      return 'spotify';
    case 'spot-match': {
      cs.sp = { client_source: 'user', signed_in: true, account: { name: 'Ana' } };
      const tr = (name, artist, album, pos, id) => ({ name, artists: [artist], album, duration: 240000, pos, id });
      const res = [
        { track: tr('Dreams - Live', 'Fleetwood Mac', 'The Dance', 3, 't4'), status: 'uncertain', score: 0.78, candidates: [{ path: 'Music/Fleetwood Mac/Rumours/02 Dreams.flac', title: 'Dreams', artist: 'Fleetwood Mac', album: 'Rumours', score: 0.78 }] },
        { track: tr('Wish You Were Here', 'Pink Floyd', 'Wish You Were Here', 2, 't3'), status: 'uncertain', score: 0.84, candidates: [{ path: 'Music/Pink Floyd/WYWH/04 Wish You Were Here.mp3', title: 'Wish You Were Here (2011 Remaster)', artist: 'Pink Floyd', album: 'Wish You Were Here (Experience)', score: 0.84 }] },
        { track: tr('Let It Happen', 'Tame Impala', 'Currents', 7, 't7'), status: 'uncertain', score: 0.66, candidates: [{ path: 'Music/Tame Impala/Currents/01 Let It Happen.flac', title: 'Let It Happen (Soulwax Remix)', artist: 'Tame Impala', album: 'Let It Happen (Remixes)', score: 0.66 }] },
        { track: tr('Some Song Not On The HiBy', 'Nobody', 'Nowhere', 4, 't5'), status: 'missing', score: 0.2, candidates: [] },
        { track: tr('Midnight City', 'M83', "Hurry Up, We're Dreaming", 9, 't9'), status: 'missing', score: 0.3, candidates: [] },
        ...Array.from({ length: 48 }, (_, i) => ({ track: tr(['Bohemian Rhapsody', 'Hotel California', 'Go Your Own Way', 'Africa', 'Take On Me', 'Everybody Wants to Rule the World'][i % 6], ['Queen', 'Eagles', 'Fleetwood Mac', 'TOTO', 'a-ha', 'Tears for Fears'][i % 6], 'Greatest Hits', 10 + i, `m${i}`), status: 'matched', score: 0.97, path: `Music/x/${i}.flac`, candidates: [] })),
      ];
      cs.match = { pl: { id: '3cEYpjA9oz9GiPac4AsH4n', name: 'Road Trip', imported: null }, results: res };
      cs.title = 'Road Trip'; cs.choices = { t3: 'Music/Pink Floyd/WYWH/04 Wish You Were Here.mp3', t7: 'skip' };
      return 'spotify';
    }
    case 'spot-done':
      await demoCompanion('spot-match');
      cs.done = { tracks: 50, missing: 3, missing_csv: 'cache/spotify/missing-Road Trip.csv' };
      cs.export = { which: 'missing', format: 'csv' };
      cs.exMsg = { kind: 'ok', text: t('spExReady', { n: 3 }), file: 'Road Trip (missing).csv' };
      return 'spotify';
    case 'comp-mixes':
      cs.mixes = [
        { id: 'daily-1', title: 'Daily Mix 1 · Jazz', reason: 'Because you listen to Jazz: Miles Davis, Bill Evans and more', tracks: 40 },
        { id: 'daily-2', title: 'Daily Mix 2 · Alternative Rock', reason: 'Because you listen to Alternative Rock: Radiohead, Muse and more', tracks: 40 },
        { id: 'similar', title: 'Similar to Radiohead', reason: 'Because you play Radiohead: Muse, Arcade Fire, Portishead', tracks: 32 },
        { id: 'rediscover', title: 'Rediscover', reason: 'Songs you played a lot, not in the last 3 months', tracks: 28 },
        { id: 'deep-cuts', title: 'Deep Cuts', reason: 'Songs you have not played yet by Radiohead, Miles Davis, Muse', tracks: 30 },
        { id: 'decade', title: 'Your 2000s', reason: 'The decade you play most', tracks: 40 },
      ];
      cs.mixMsg = { kind: 'ok', text: t('mxPushed', { n: 6 }) };
      return 'companion';
    default:
      return null;
  }
}
