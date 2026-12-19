// The ByOS app's own pages in the sidebar (owner's request of 15 Dec 2026): Library (what is on
// the HiBy: music and audiobooks in the library panel; podcasts, ebooks and videos here),
// Playlists (the HiBy's lists, the mixes made on this computer, Spotify imports), Organize
// (artist names to unify with their % of likeness, missing covers, missing lyrics: preview,
// then choose) and Send to HiBy (covers and lyrics put on the card, the library database
// regenerated on this computer and staged on the HiBy, the old one kept here).
//
// Every device action is one byos-cli command through the runner (docs/BYOS_CLI.md, "Library,
// organize and send"). Names from the HiBy or from the internet are only inserted with textContent.

import { STRINGS } from '/i18n.js';

const S = {
  en: {
    hbSideLibrary: 'Library', hbSidePlaylists: 'Playlists', hbSideTools: 'Organize', hbSideComputer: 'On This Computer',
    hbMusic: 'Music', hbPodcasts: 'Podcasts', hbAudiobooks: 'Audiobooks', hbEbooks: 'Ebooks', hbVideos: 'Videos', hbPlaylists: 'All Playlists',
    hbOrganize: 'Organize Library', hbSend: 'Send to HiBy',
    hbOn: 'On {name}', hbOffline: '{name} is not connected: this is what it had {when}.', hbOfflineNever: '{name} is not connected. Connect it to see what it has.',
    hbNoDevice: 'Connect or pair your HiBy to see what it has.', hbRefresh: 'Refresh', hbReading: 'Reading the HiBy…', hbUpdated: 'Updated {when}',
    hbTryAgain: 'Try Again', hbReconnecting: 'Looking for {name}…',
    pdSummary: '{shows} shows · {eps} episodes · {size}', pdEmpty: 'No podcasts on the HiBy yet. Subscribe and download episodes in the Podcasts app on the HiBy.',
    pdEpisodes: '{n} episodes', pdEpisodes_one: '1 episode', pdNothing: 'Subscribed, nothing downloaded', pdSubscribed: 'Subscribed', pdAll: 'All Podcasts',
    pdFeed: 'Feed', pdManage: 'Subscriptions and downloads are managed in the Podcasts app on the HiBy.',
    ebSummary: '{n} ebooks · {size}', ebEmpty: 'No ebooks on the HiBy. Put EPUB or TXT files in the Books folder (Sync › Ebooks does it for you).',
    vdSummary: '{n} videos · {size}', vdEmpty: 'No videos on the HiBy. Put them in the Video folder.',
    colTitle: 'Title', colAuthor: 'Author', colFormat: 'Format', colSize: 'Size', colAdded: 'Added', colDate: 'Date', colFolder: 'Folder',
    plTitle: 'Playlists on the HiBy', plBody: 'Open one to see and change its songs in the library.', plEmpty: 'No playlists on the HiBy yet.',
    plMix: 'Mix', plOpen: 'Open', plSongs: 'Playlists', plSpotTitle: 'From Spotify', plSpotBody: 'Bring your Spotify playlists to the HiBy one by one: each song is matched to your files with a % of likeness, and you can export what is missing.',
    plSpotGo: 'Import from Spotify…', plLoading: 'Reading the HiBy\'s library…',
    orTitle: 'Organize Library', orArtists: 'Artist Names', orCovers: 'Covers', orLyrics: 'Lyrics',
    orLead: 'ByOS looks through the HiBy\'s library on this computer. Nothing changes until you send it.',
    orScan: 'Look Again', orScanning: 'Looking through the library…', orNeedIndex: 'Reading the HiBy\'s library first…',
    orNone: 'Nothing to organize: every artist is written one way.', orGroupKeep: 'Show as', orTracks: '{n} songs', orTracks_one: '1 song',
    orSuggested: 'Select Suggested', orClear: 'Clear', orPct: '{pct} %',
    rs_case: 'capital letters', rs_accents: 'accents', rs_punctuation: 'punctuation', rs_the: '"The"', rs_featuring: 'with "feat."', rs_similar: 'similar spelling',
    orArtistsLead: 'Spellings of the same artist. Ticked ones are shown under the name on the left; the HiBy\'s files are not changed.',
    orCoversLead: '{n} albums have no cover. ByOS looks them up on iTunes, MusicBrainz and the Cover Art Archive and puts cover.jpg in the album\'s folder.',
    orLyricsLead: '{n} songs have no lyrics. ByOS looks them up on LRCLIB (synced lyrics first) and puts a .lrc file next to each song.',
    orFindCovers: 'Find Covers', orFindLyrics: 'Find Lyrics', orFinding: 'Looking up {done} of {total}…', orFoundSum: '{found} found, {none} not found.',
    orNotFound: 'Not found', orNotLooked: 'Not looked up yet', orSynced: 'Synced', orPlain: 'Plain text', orFrom: 'from {src}',
    orUse: 'Use', orMore: 'Show {n} More', orNoCovers: 'Every album has a cover.', orNoLyrics: 'Every song has lyrics.',
    orPending: '{n} changes chosen', orPending_one: '1 change chosen', orReview: 'Review and Send…', orOnline: 'Looking things up needs an internet connection. Only the artist, album, song title and length are sent.',
    sdTitle: 'Send to HiBy', sdLead: 'Everything you chose in Organize, in one go.',
    sdRenames: '{n} artist spellings shown under one name', sdRenames_one: '1 artist spelling shown under one name',
    sdCovers: '{n} album covers', sdCovers_one: '1 album cover', sdLyrics: '{n} lyrics files', sdLyrics_one: '1 lyrics file',
    sdKept: 'Kept from before: {n} artist names unified', sdNothing: 'Nothing to send yet. Organize finds artist names to unify, missing covers and lyrics.',
    sdHow: 'What happens', sdStep1: 'The covers and lyrics are copied next to the songs on the card.', sdStep2: 'A copy of the HiBy\'s library is taken; it stays on this computer as a backup.',
    sdStep3: 'The library is regenerated here, with the names, covers and lyrics.', sdStep4: 'It is sent to the HiBy, which uses it after a restart. Songs and their files are never changed.',
    sdGo: 'Send to HiBy', sdRebuild: 'Regenerate the Library Now', sdBusy: 'Sending…', sdOffline: 'Connect the HiBy to send.',
    sdP_put_sidecars: 'Copying covers and lyrics', sdP_db_pull: 'Copying the library from the HiBy', sdP_refresh: 'Regenerating the library', sdP_write: 'Regenerating the library',
    sdP_put: 'Sending the library to the HiBy', sdP_db_stage: 'Handing it to the HiBy', sdP_hash: 'Checking the new library',
    sdDone: 'Done. Restart the HiBy to see the changes.', sdDoneDetail: '{covers} covers and {lyrics} lyrics put on the card; {renamed} songs now show the unified names.',
    sdBackup: 'The previous library is kept on this computer ({file}).', sdFailures: '{n} items could not be copied: {names}',
    sdStale: 'The HiBy changed its library meanwhile (it may be scanning). Wait until it finishes and send again.',
  },
  es: {
    hbSideLibrary: 'Biblioteca', hbSidePlaylists: 'Listas', hbSideTools: 'Organizar', hbSideComputer: 'En este ordenador',
    hbMusic: 'Música', hbPodcasts: 'Podcasts', hbAudiobooks: 'Audiolibros', hbEbooks: 'Libros electrónicos', hbVideos: 'Vídeos', hbPlaylists: 'Todas las listas',
    hbOrganize: 'Organizar biblioteca', hbSend: 'Enviar al HiBy',
    hbOn: 'En {name}', hbOffline: '{name} no está conectado: esto es lo que tenía {when}.', hbOfflineNever: '{name} no está conectado. Conéctalo para ver lo que tiene.',
    hbNoDevice: 'Conecta o vincula tu HiBy para ver lo que tiene.', hbRefresh: 'Actualizar', hbReading: 'Leyendo el HiBy…', hbUpdated: 'Actualizado {when}',
    hbTryAgain: 'Reintentar', hbReconnecting: 'Buscando {name}…',
    pdSummary: '{shows} programas · {eps} episodios · {size}', pdEmpty: 'Aún no hay podcasts en el HiBy. Suscríbete y descarga episodios en la app Podcasts del HiBy.',
    pdEpisodes: '{n} episodios', pdEpisodes_one: '1 episodio', pdNothing: 'Suscrito, nada descargado', pdSubscribed: 'Suscrito', pdAll: 'Todos los podcasts',
    pdFeed: 'Feed', pdManage: 'Las suscripciones y descargas se gestionan en la app Podcasts del HiBy.',
    ebSummary: '{n} libros · {size}', ebEmpty: 'No hay libros electrónicos en el HiBy. Pon archivos EPUB o TXT en la carpeta Books (Sincronizar › Libros lo hace por ti).',
    vdSummary: '{n} vídeos · {size}', vdEmpty: 'No hay vídeos en el HiBy. Ponlos en la carpeta Video.',
    colTitle: 'Título', colAuthor: 'Autor', colFormat: 'Formato', colSize: 'Tamaño', colAdded: 'Añadido', colDate: 'Fecha', colFolder: 'Carpeta',
    plTitle: 'Listas del HiBy', plBody: 'Abre una para ver y cambiar sus canciones en la biblioteca.', plEmpty: 'Aún no hay listas en el HiBy.',
    plMix: 'Mezcla', plOpen: 'Abrir', plSongs: 'Listas', plSpotTitle: 'Desde Spotify', plSpotBody: 'Trae tus listas de Spotify al HiBy una a una: cada canción se empareja con tus archivos con un % de parecido y puedes exportar las que faltan.',
    plSpotGo: 'Importar desde Spotify…', plLoading: 'Leyendo la biblioteca del HiBy…',
    orTitle: 'Organizar biblioteca', orArtists: 'Nombres de artistas', orCovers: 'Carátulas', orLyrics: 'Letras',
    orLead: 'ByOS revisa la biblioteca del HiBy en este ordenador. No cambia nada hasta que lo envíes.',
    orScan: 'Revisar de nuevo', orScanning: 'Revisando la biblioteca…', orNeedIndex: 'Leyendo primero la biblioteca del HiBy…',
    orNone: 'Nada que organizar: cada artista está escrito de una sola forma.', orGroupKeep: 'Mostrar como', orTracks: '{n} canciones', orTracks_one: '1 canción',
    orSuggested: 'Marcar sugeridas', orClear: 'Desmarcar', orPct: '{pct} %',
    rs_case: 'mayúsculas', rs_accents: 'tildes', rs_punctuation: 'puntuación', rs_the: '«The»', rs_featuring: 'con «feat.»', rs_similar: 'se escribe parecido',
    orArtistsLead: 'Formas de escribir el mismo artista. Las marcadas se muestran con el nombre de la izquierda; los archivos del HiBy no cambian.',
    orCoversLead: '{n} álbumes no tienen carátula. ByOS las busca en iTunes, MusicBrainz y Cover Art Archive y pone cover.jpg en la carpeta del álbum.',
    orLyricsLead: '{n} canciones no tienen letra. ByOS las busca en LRCLIB (primero las sincronizadas) y pone un archivo .lrc junto a cada canción.',
    orFindCovers: 'Buscar carátulas', orFindLyrics: 'Buscar letras', orFinding: 'Buscando {done} de {total}…', orFoundSum: '{found} encontradas, {none} sin encontrar.',
    orNotFound: 'No encontrada', orNotLooked: 'Sin buscar todavía', orSynced: 'Sincronizada', orPlain: 'Texto', orFrom: 'de {src}',
    orUse: 'Usar', orMore: 'Ver {n} más', orNoCovers: 'Todos los álbumes tienen carátula.', orNoLyrics: 'Todas las canciones tienen letra.',
    orPending: '{n} cambios elegidos', orPending_one: '1 cambio elegido', orReview: 'Revisar y enviar…', orOnline: 'Buscar necesita conexión a internet. Solo se envían el artista, el álbum, el título y la duración.',
    sdTitle: 'Enviar al HiBy', sdLead: 'Todo lo que elegiste en Organizar, de una vez.',
    sdRenames: '{n} formas de escribir artistas, unificadas', sdRenames_one: '1 forma de escribir un artista, unificada',
    sdCovers: '{n} carátulas', sdCovers_one: '1 carátula', sdLyrics: '{n} archivos de letras', sdLyrics_one: '1 archivo de letras',
    sdKept: 'De antes: {n} nombres de artista unificados', sdNothing: 'Aún no hay nada que enviar. Organizar encuentra nombres de artista que unificar, carátulas y letras que faltan.',
    sdHow: 'Qué pasa', sdStep1: 'Las carátulas y las letras se copian junto a las canciones en la tarjeta.', sdStep2: 'Se copia la biblioteca del HiBy; queda en este ordenador como copia de seguridad.',
    sdStep3: 'La biblioteca se regenera aquí, con los nombres, carátulas y letras.', sdStep4: 'Se envía al HiBy, que la usa al reiniciarse. Las canciones y sus archivos nunca se modifican.',
    sdGo: 'Enviar al HiBy', sdRebuild: 'Regenerar la biblioteca ahora', sdBusy: 'Enviando…', sdOffline: 'Conecta el HiBy para enviar.',
    sdP_put_sidecars: 'Copiando carátulas y letras', sdP_db_pull: 'Copiando la biblioteca del HiBy', sdP_refresh: 'Regenerando la biblioteca', sdP_write: 'Regenerando la biblioteca',
    sdP_put: 'Enviando la biblioteca al HiBy', sdP_db_stage: 'Entregándola al HiBy', sdP_hash: 'Comprobando la biblioteca nueva',
    sdDone: 'Hecho. Reinicia el HiBy para ver los cambios.', sdDoneDetail: '{covers} carátulas y {lyrics} letras en la tarjeta; {renamed} canciones muestran ya los nombres unificados.',
    sdBackup: 'La biblioteca anterior se guarda en este ordenador ({file}).', sdFailures: 'No se pudieron copiar {n} elementos: {names}',
    sdStale: 'El HiBy cambió su biblioteca mientras tanto (puede que esté escaneando). Espera a que termine y vuelve a enviar.',
  },
  fr: {
    hbSideLibrary: 'Bibliothèque', hbSidePlaylists: 'Playlists', hbSideTools: 'Organiser', hbSideComputer: 'Sur cet ordinateur',
    hbMusic: 'Musique', hbPodcasts: 'Podcasts', hbAudiobooks: 'Livres audio', hbEbooks: 'Livres numériques', hbVideos: 'Vidéos', hbPlaylists: 'Toutes les playlists',
    hbOrganize: 'Organiser la bibliothèque', hbSend: 'Envoyer au HiBy',
    hbOn: 'Sur {name}', hbOffline: '{name} n\'est pas connecté : voici ce qu\'il avait {when}.', hbOfflineNever: '{name} n\'est pas connecté. Connectez-le pour voir ce qu\'il contient.',
    hbNoDevice: 'Connectez ou associez votre HiBy pour voir ce qu\'il contient.', hbRefresh: 'Actualiser', hbReading: 'Lecture du HiBy…', hbUpdated: 'Mis à jour {when}',
    hbTryAgain: 'Réessayer', hbReconnecting: 'Recherche de {name}…',
    pdSummary: '{shows} émissions · {eps} épisodes · {size}', pdEmpty: 'Pas encore de podcasts sur le HiBy. Abonnez-vous et téléchargez des épisodes dans l\'app Podcasts du HiBy.',
    pdEpisodes: '{n} épisodes', pdEpisodes_one: '1 épisode', pdNothing: 'Abonné, rien de téléchargé', pdSubscribed: 'Abonné', pdAll: 'Tous les podcasts',
    pdFeed: 'Flux', pdManage: 'Les abonnements et téléchargements se gèrent dans l\'app Podcasts du HiBy.',
    ebSummary: '{n} livres · {size}', ebEmpty: 'Aucun livre numérique sur le HiBy. Mettez des fichiers EPUB ou TXT dans le dossier Books (Synchroniser › Livres le fait pour vous).',
    vdSummary: '{n} vidéos · {size}', vdEmpty: 'Aucune vidéo sur le HiBy. Mettez-les dans le dossier Video.',
    colTitle: 'Titre', colAuthor: 'Auteur', colFormat: 'Format', colSize: 'Taille', colAdded: 'Ajouté', colDate: 'Date', colFolder: 'Dossier',
    plTitle: 'Playlists du HiBy', plBody: 'Ouvrez-en une pour voir et modifier ses titres dans la bibliothèque.', plEmpty: 'Pas encore de playlists sur le HiBy.',
    plMix: 'Mix', plOpen: 'Ouvrir', plSongs: 'Playlists', plSpotTitle: 'Depuis Spotify', plSpotBody: 'Amenez vos playlists Spotify sur le HiBy une par une : chaque titre est rapproché de vos fichiers avec un % de ressemblance, et vous pouvez exporter ceux qui manquent.',
    plSpotGo: 'Importer depuis Spotify…', plLoading: 'Lecture de la bibliothèque du HiBy…',
    orTitle: 'Organiser la bibliothèque', orArtists: 'Noms d\'artistes', orCovers: 'Pochettes', orLyrics: 'Paroles',
    orLead: 'ByOS examine la bibliothèque du HiBy sur cet ordinateur. Rien ne change tant que vous n\'envoyez pas.',
    orScan: 'Examiner à nouveau', orScanning: 'Examen de la bibliothèque…', orNeedIndex: 'Lecture de la bibliothèque du HiBy d\'abord…',
    orNone: 'Rien à organiser : chaque artiste est écrit d\'une seule façon.', orGroupKeep: 'Afficher comme', orTracks: '{n} titres', orTracks_one: '1 titre',
    orSuggested: 'Cocher les suggestions', orClear: 'Tout décocher', orPct: '{pct} %',
    rs_case: 'majuscules', rs_accents: 'accents', rs_punctuation: 'ponctuation', rs_the: '« The »', rs_featuring: 'avec « feat. »', rs_similar: 'orthographe proche',
    orArtistsLead: 'Façons d\'écrire le même artiste. Celles cochées s\'affichent sous le nom de gauche ; les fichiers du HiBy ne changent pas.',
    orCoversLead: '{n} albums n\'ont pas de pochette. ByOS les cherche sur iTunes, MusicBrainz et Cover Art Archive et met cover.jpg dans le dossier de l\'album.',
    orLyricsLead: '{n} titres n\'ont pas de paroles. ByOS les cherche sur LRCLIB (paroles synchronisées d\'abord) et met un fichier .lrc à côté de chaque titre.',
    orFindCovers: 'Chercher les pochettes', orFindLyrics: 'Chercher les paroles', orFinding: 'Recherche {done} sur {total}…', orFoundSum: '{found} trouvées, {none} introuvables.',
    orNotFound: 'Introuvable', orNotLooked: 'Pas encore cherché', orSynced: 'Synchronisées', orPlain: 'Texte', orFrom: 'de {src}',
    orUse: 'Utiliser', orMore: 'Voir {n} de plus', orNoCovers: 'Chaque album a une pochette.', orNoLyrics: 'Chaque titre a des paroles.',
    orPending: '{n} changements choisis', orPending_one: '1 changement choisi', orReview: 'Vérifier et envoyer…', orOnline: 'La recherche demande une connexion internet. Seuls l\'artiste, l\'album, le titre et la durée sont envoyés.',
    sdTitle: 'Envoyer au HiBy', sdLead: 'Tout ce que vous avez choisi dans Organiser, en une fois.',
    sdRenames: '{n} graphies d\'artistes réunies', sdRenames_one: '1 graphie d\'artiste réunie',
    sdCovers: '{n} pochettes', sdCovers_one: '1 pochette', sdLyrics: '{n} fichiers de paroles', sdLyrics_one: '1 fichier de paroles',
    sdKept: 'Déjà fait : {n} noms d\'artistes réunis', sdNothing: 'Rien à envoyer pour l\'instant. Organiser trouve les noms d\'artistes à réunir, les pochettes et paroles manquantes.',
    sdHow: 'Ce qui se passe', sdStep1: 'Les pochettes et paroles sont copiées à côté des titres sur la carte.', sdStep2: 'Une copie de la bibliothèque du HiBy est prise ; elle reste sur cet ordinateur en sauvegarde.',
    sdStep3: 'La bibliothèque est régénérée ici, avec les noms, pochettes et paroles.', sdStep4: 'Elle est envoyée au HiBy, qui l\'utilise après un redémarrage. Les titres et leurs fichiers ne sont jamais modifiés.',
    sdGo: 'Envoyer au HiBy', sdRebuild: 'Régénérer la bibliothèque maintenant', sdBusy: 'Envoi…', sdOffline: 'Connectez le HiBy pour envoyer.',
    sdP_put_sidecars: 'Copie des pochettes et paroles', sdP_db_pull: 'Copie de la bibliothèque du HiBy', sdP_refresh: 'Régénération de la bibliothèque', sdP_write: 'Régénération de la bibliothèque',
    sdP_put: 'Envoi de la bibliothèque au HiBy', sdP_db_stage: 'Remise au HiBy', sdP_hash: 'Vérification de la nouvelle bibliothèque',
    sdDone: 'Terminé. Redémarrez le HiBy pour voir les changements.', sdDoneDetail: '{covers} pochettes et {lyrics} paroles sur la carte ; {renamed} titres affichent les noms réunis.',
    sdBackup: 'L\'ancienne bibliothèque est gardée sur cet ordinateur ({file}).', sdFailures: '{n} éléments n\'ont pas pu être copiés : {names}',
    sdStale: 'Le HiBy a changé sa bibliothèque entre-temps (il analyse peut-être). Attendez la fin et renvoyez.',
  },
};
for (const l of Object.keys(S)) Object.assign(STRINGS[l], S[l]);

export const HUB_PAGES = ['podcasts', 'ebooks', 'videos', 'playlists', 'organize', 'send'];
const LYRICS_PAGE = 300;
const FETCH_MAX = 500;

let C = null; let M = null;
const $ = (id) => document.getElementById(id);
const t = (k, v) => C.t(k, v);
const el = (...a) => C.el(...a);
const dev = () => C.selectedDevice();
const online = () => { const d = dev(); return !!d && d.reachable !== false && !d.state; };
const fmtCount = (n) => new Intl.NumberFormat(C.getLang()).format(n ?? 0);
const whenText = (sec) => new Intl.DateTimeFormat(C.getLang(), { dateStyle: 'medium', timeStyle: 'short' }).format(new Date(sec * 1000));
const dayText = (sec) => new Intl.DateTimeFormat(C.getLang(), { dateStyle: 'medium' }).format(new Date(sec * 1000));
// append without the empty parts (a missing note is null)
const put = (parent, ...nodes) => { parent.append(...nodes.filter(Boolean)); return parent; };
const hue = (s) => [...String(s)].reduce((a, ch) => (a * 31 + ch.charCodeAt(0)) % 360, 17);

const h = {
  page: 'podcasts', devId: null, ver: 0,
  content: null, contentBusy: false, contentErr: null,
  podOpen: null,
  index: null, indexBusy: false,
  org: { tab: 'artists', scan: null, found: { covers: {}, lyrics: {} }, busy: null, progress: null, err: null, msg: null, lyricsShown: LYRICS_PAGE },
  chosen: { aliases: {}, keep: {}, covers: [], lyrics: [] },
  send: { busy: false, op: null, progress: null, result: null, err: null },
  reconnecting: false,
};

// ---- choices kept per HiBy (localStorage) -------------------------------------------------

function chosenKey() { return `byos.org.${h.devId}`; }
function loadChosen() {
  h.chosen = { aliases: {}, keep: {}, covers: [], lyrics: [] };
  if (!h.devId) return;
  try { Object.assign(h.chosen, JSON.parse(localStorage.getItem(chosenKey()) ?? '{}')); } catch { /* storage blocked */ }
}
function saveChosen() {
  if (!h.devId) return;
  try { localStorage.setItem(chosenKey(), JSON.stringify(h.chosen)); } catch { /* storage blocked */ }
  renderSideCount();
}
export function pendingCount() {
  const c = h.chosen;
  return Object.keys(c.aliases).length + c.covers.length + c.lyrics.length;
}
function renderSideCount() {
  const n = pendingCount();
  const b = $('hub-org-count');
  if (!b) return;
  b.hidden = !n;
  b.textContent = n ? fmtCount(n) : '';
}

// ---- page frame ------------------------------------------------------------------------------

const TITLES = { podcasts: 'hbPodcasts', ebooks: 'hbEbooks', videos: 'hbVideos', playlists: 'hbPlaylists', organize: 'orTitle', send: 'sdTitle' };
const THUMBS = { podcasts: 'ico-podcast', ebooks: 'ico-book', videos: 'ico-video', playlists: 'ico-list', organize: 'ico-wand', send: 'ico-send' };

function frame() {
  const d = dev();
  $('hub-title').textContent = t(TITLES[h.page] ?? 'hbPodcasts');
  const thumb = $('hub-thumb');
  thumb.className = `hub-thumb ${THUMBS[h.page] ?? ''}`;
  $('hub-sub').textContent = d ? t('hbOn', { name: d.name ?? 'HiBy' }) : '';
  const actions = $('hub-actions');
  actions.replaceChildren();
  const banner = $('hub-banner'); const bAct = $('hub-banner-action');
  bAct.hidden = true; bAct.onclick = null;
  let text = null;
  if (!d) text = t('hbNoDevice');
  else if (d.reachable === false) {
    const when = contentTime();
    text = h.reconnecting ? t('hbReconnecting', { name: d.name ?? 'HiBy' })
      : when ? t('hbOffline', { name: d.name ?? 'HiBy', when: C.ageText ? C.ageText(when) : whenText(when) }) : t('hbOfflineNever', { name: d.name ?? 'HiBy' });
    if (d.transport === 'wifi' && !h.reconnecting && C.reconnect) { bAct.hidden = false; bAct.textContent = t('hbTryAgain'); bAct.onclick = () => C.reconnect(); }
  }
  banner.hidden = !text;
  $('hub-banner-text').textContent = text ?? '';
  return actions;
}

function contentTime() {
  if (['podcasts', 'ebooks', 'videos'].includes(h.page)) return h.content?.time ?? null;
  if (h.page === 'organize' || h.page === 'send') return h.org.scan?.time ?? null;
  return h.index?.time ?? null;
}

function refreshBtn(onclick, busy) {
  return el('button', { class: 'btn', text: busy ? t('hbReading') : t('hbRefresh'), disabled: busy || !online(), onclick });
}

function messageCard(text) { return el('section', { class: 'card hub-empty' }, el('p', { class: 'muted', text })); }
function loadingCard(text) { return el('section', { class: 'card hub-empty' }, el('span', { class: 'spinner' }), el('p', { class: 'muted', text })); }
function errNote(e) { return e ? el('p', { class: 'comp-note err', text: e }) : null; }

// ---- content: podcasts, ebooks, videos (media-ls) -------------------------------------------

async function loadContent({ read = true, force = false } = {}) {
  const d = dev(); if (!d) return;
  const id = d.id;
  if (read && !h.content) {
    try { h.content = await C.api(`/api/content/${id}`); } catch { h.content = null; }
    if (h.devId !== id) return;
    draw();
  }
  const stale = !h.content || Date.now() / 1000 - (h.content.time ?? 0) > 600;
  if (!online() || h.contentBusy || (!force && !stale)) return;
  h.contentBusy = true; h.contentErr = null; draw();
  const final = await C.runCli('media-ls', { device: C.deviceSpec(d) }, { title: t('hbReading'), quiet: !force });
  h.contentBusy = false;
  if (h.devId !== id) return;
  if (final.ok) { try { h.content = await C.api(`/api/content/${id}`); } catch { /* shown below */ } }
  else h.contentErr = C.errorMessage(final);
  draw();
}

function table(cols, rows) {
  const tb = el('tbody');
  for (const r of rows) tb.append(el('tr', {}, ...r.map((c, i) => el('td', { class: cols[i].num ? 'num' : '', text: c ?? '' }))));
  return el('div', { class: 'hub-table-wrap' }, el('table', { class: 'file-table hub-table' },
    el('thead', {}, el('tr', {}, ...cols.map((c) => el('th', { class: c.num ? 'num' : '', text: t(c.k) })))), tb));
}

function renderPodcasts(body, actions) {
  actions.append(refreshBtn(() => loadContent({ force: true }), h.contentBusy));
  const pods = h.content?.podcasts;
  if (!pods) { put(body, h.contentBusy || online() ? loadingCard(t('hbReading')) : null); return; }
  put(body, errNote(h.contentErr));
  if (!pods.length) { put(body, messageCard(t('pdEmpty'))); return; }
  const open = h.podOpen && pods.find((p) => p.show === h.podOpen);
  if (open) {
    const head = el('div', { class: 'hub-pod-head' },
      el('button', { class: 'btn link', text: `‹ ${t('pdAll')}`, onclick: () => { h.podOpen = null; draw(); } }),
      el('div', { class: 'hub-pod-title' }, art(open.show, 'hub-pod-art big'),
        el('div', {}, el('h2', { text: open.show }),
          el('p', { class: 'muted', text: [open.subscribed ? t('pdSubscribed') : null, t('pdEpisodes', { n: fmtCount(open.episodes.length), count: open.episodes.length }), C.fmtBytes(open.size)].filter(Boolean).join(' · ') }),
          open.feed ? el('p', { class: 'muted small-text hub-feed', text: `${t('pdFeed')}: ${open.feed}` }) : null)));
    put(body, head);
    if (open.episodes.length) {
      put(body, table([{ k: 'colDate' }, { k: 'colTitle' }, { k: 'colFormat' }, { k: 'colSize', num: true }],
        open.episodes.map((e) => [e.date ? dayText(Date.parse(`${e.date}T12:00:00Z`) / 1000) : '', e.title, e.format, C.fmtBytes(e.size)])));
    } else put(body, messageCard(t('pdNothing')));
    put(body, el('p', { class: 'muted small-text hub-foot', text: t('pdManage') }));
    return;
  }
  const eps = pods.reduce((s, p) => s + p.episodes.length, 0);
  const size = pods.reduce((s, p) => s + (p.size ?? 0), 0);
  put(body, el('p', { class: 'muted hub-summary', text: t('pdSummary', { shows: fmtCount(pods.length), eps: fmtCount(eps), size: C.fmtBytes(size) }) }));
  const grid = el('div', { class: 'hub-grid' });
  for (const p of pods) {
    grid.append(el('button', { class: 'hub-tile', onclick: () => { h.podOpen = p.show; draw(); } },
      art(p.show, 'hub-pod-art'),
      el('strong', { text: p.show }),
      el('span', { class: 'muted small-text', text: p.episodes.length ? t('pdEpisodes', { n: fmtCount(p.episodes.length), count: p.episodes.length }) : t('pdNothing') }),
      p.lang ? el('span', { class: 'hub-chip', text: p.lang.toUpperCase() }) : null));
  }
  put(body, grid, el('p', { class: 'muted small-text hub-foot', text: t('pdManage') }));
}

function art(name, cls) {
  const words = String(name).split(/\s+/).filter((w) => /\p{L}/u.test(w));
  const initials = (words[0]?.[0] ?? '?') + (words[1]?.[0] ?? '');
  return el('span', { class: cls, style: `--h:${hue(name)}` }, el('span', { text: initials.toUpperCase() }));
}

function renderEbooks(body, actions) {
  actions.append(refreshBtn(() => loadContent({ force: true }), h.contentBusy));
  const list = h.content?.ebooks;
  if (!list) { put(body, h.contentBusy || online() ? loadingCard(t('hbReading')) : null); return; }
  put(body, errNote(h.contentErr));
  if (!list.length) { put(body, messageCard(t('ebEmpty'))); return; }
  put(body, el('p', { class: 'muted hub-summary', text: t('ebSummary', { n: fmtCount(list.length), size: C.fmtBytes(list.reduce((s, e) => s + e.size, 0)) }) }));
  const shelf = el('div', { class: 'hub-shelf' });
  for (const b of list.slice(0, 18)) {
    shelf.append(el('div', { class: 'hub-book', style: `--h:${hue(b.title)}` },
      el('span', { class: 'hub-book-title', text: b.title }), el('span', { class: 'hub-book-author', text: b.author }), el('span', { class: 'hub-book-fmt', text: b.format })));
  }
  put(body, shelf, table([{ k: 'colTitle' }, { k: 'colAuthor' }, { k: 'colFormat' }, { k: 'colSize', num: true }, { k: 'colAdded' }],
    list.map((b) => [b.title, b.author, b.format, C.fmtBytes(b.size), b.mtime ? dayText(b.mtime) : ''])));
}

function renderVideos(body, actions) {
  actions.append(refreshBtn(() => loadContent({ force: true }), h.contentBusy));
  const list = h.content?.videos;
  if (!list) { put(body, h.contentBusy || online() ? loadingCard(t('hbReading')) : null); return; }
  put(body, errNote(h.contentErr));
  if (!list.length) { put(body, messageCard(t('vdEmpty'))); return; }
  put(body, el('p', { class: 'muted hub-summary', text: t('vdSummary', { n: fmtCount(list.length), size: C.fmtBytes(list.reduce((s, e) => s + e.size, 0)) }) }));
  const grid = el('div', { class: 'hub-grid videos' });
  for (const v of list) {
    grid.append(el('div', { class: 'hub-tile video' }, el('span', { class: 'hub-video-art', style: `--h:${hue(v.title)}` }, el('span', { class: 'hub-play' })),
      el('strong', { text: v.title }), el('span', { class: 'muted small-text', text: `${v.format} · ${C.fmtBytes(v.size)}` })));
  }
  put(body, grid, table([{ k: 'colTitle' }, { k: 'colFolder' }, { k: 'colFormat' }, { k: 'colSize', num: true }, { k: 'colAdded' }],
    list.map((v) => [v.title, v.folder, v.format, C.fmtBytes(v.size), v.mtime ? dayText(v.mtime) : ''])));
}

// ---- playlists ------------------------------------------------------------------------------

async function loadIndex({ force = false } = {}) {
  const d = dev(); if (!d) return;
  const id = d.id;
  if (!h.index) { try { h.index = await C.api(`/api/library/${id}`); } catch { h.index = null; } if (h.devId !== id) return; draw(); }
  if ((h.index && !force) || !online() || h.indexBusy) return;
  h.indexBusy = true; draw();
  const final = await C.runCli('lib-index', { device: C.deviceSpec(d) }, { title: t('plLoading'), quiet: true });
  h.indexBusy = false;
  if (h.devId !== id) return;
  if (final.ok) { try { h.index = await C.api(`/api/library/${id}`); } catch { /* none */ } }
  draw();
}

function renderPlaylists(body, actions) {
  actions.append(refreshBtn(() => loadIndex({ force: true }), h.indexBusy));
  const card = el('section', { class: 'card comp-card' }, el('h3', { text: t('plTitle') }), el('p', { class: 'muted comp-lead', text: t('plBody') }));
  const pls = h.index?.playlists;
  if (!pls) put(card, h.indexBusy || online() ? el('p', { class: 'muted', text: t('plLoading') }) : null);
  else if (!pls.length) put(card, el('p', { class: 'muted', text: t('plEmpty') }));
  else {
    const list = el('div', { class: 'hub-pl-list' });
    for (const p of pls) {
      const mix = /^ByOS · /.test(p.name);
      list.append(el('button', { class: 'hub-pl', onclick: () => C.openPlaylists?.() },
        art(p.name.replace(/^ByOS · /, ''), 'hub-pl-art'), el('span', { class: 'hub-pl-name', text: p.name.replace(/^ByOS · /, '') }),
        mix ? el('span', { class: 'hub-chip', text: t('plMix') }) : null, el('span', { class: 'muted small-text', text: p.path })));
    }
    put(card, list);
  }
  put(body, card);
  // the mixes made on this computer (recs-build), as in the Spotify tab
  if (M?.renderMixes) M.renderMixes(body);
  put(body, el('section', { class: 'card comp-card' }, el('h3', { text: t('plSpotTitle') }), el('p', { class: 'muted comp-lead', text: t('plSpotBody') }),
    el('div', { class: 'comp-row' }, el('button', { class: 'btn', text: t('plSpotGo'), disabled: !dev(), onclick: () => C.setTab('spotify') }))));
}

// ---- organize -------------------------------------------------------------------------------

async function readScan() {
  const id = h.devId;
  try { h.org.scan = await C.api(`/api/organize/${id}/scan`); } catch { h.org.scan = null; }
  for (const k of ['covers', 'lyrics']) { try { h.org.found[k] = await C.api(`/api/organize/${id}/found-${k}`); } catch { h.org.found[k] = {}; } }
  if (h.devId === id) draw();
}

async function scan({ quiet = false } = {}) {
  const d = dev(); if (!d || h.org.busy) return;
  const id = d.id;
  h.org.busy = 'scan'; h.org.err = null; draw();
  let final = await C.runCli('org-scan', { device: online() ? C.deviceSpec(d) : undefined, deviceId: id }, { title: t('orScanning'), quiet });
  if (!final.ok && final.hint === 'lib-index' && online()) {
    h.org.busy = 'index'; draw();
    const idx = await C.runCli('lib-index', { device: C.deviceSpec(d) }, { title: t('orNeedIndex'), quiet });
    if (idx.ok) final = await C.runCli('org-scan', { deviceId: id }, { title: t('orScanning'), quiet });
    else final = idx;
  }
  h.org.busy = null;
  if (h.devId !== id) return;
  if (!final.ok) h.org.err = C.errorMessage(final);
  await readScan();
}

async function lookUp(kind) {
  const d = dev(); if (!d || h.org.busy) return;
  const id = d.id;
  const items = (h.org.scan?.[kind] ?? []).filter((i) => !h.org.found[kind]?.[i.key]).slice(0, FETCH_MAX);
  if (!items.length) return;
  h.org.busy = kind; h.org.progress = { done: 0, total: items.length }; h.org.msg = null; h.org.err = null; draw();
  const final = await C.runCli('org-fetch', { kind, deviceId: id, keys: items.map((i) => i.key) }, {
    title: t(kind === 'covers' ? 'orFindCovers' : 'orFindLyrics'),
    onEvent: (ev) => {
      if (ev.event === 'progress' && ev.op === `fetch_${kind}`) { h.org.progress = { done: ev.done, total: ev.total }; draw(); }
      if (ev.event === 'entry' && ev.status === 'found') {
        h.org.found[kind][ev.key] = ev;
        const list = h.chosen[kind];
        if (!list.includes(ev.key)) list.push(ev.key);
      } else if (ev.event === 'entry') h.org.found[kind][ev.key] = ev;
    },
  });
  h.org.busy = null; h.org.progress = null;
  if (h.devId !== id) return;
  saveChosen();
  if (final.ok) h.org.msg = t('orFoundSum', { found: fmtCount(final.found), none: fmtCount(final.not_found) });
  else h.org.err = C.errorMessage(final);
  draw();
}

function groupKeep(g) { return h.chosen.keep[g.canonical] ?? g.canonical; }
function members(g) { return [{ name: g.canonical, tracks: g.tracks - g.variants.reduce((s, v) => s + v.tracks, 0) }, ...g.variants]; }
function aliasOn(name) { return Object.hasOwn(h.chosen.aliases, name); }
function setGroup(g, keep, ticked) {
  // every spelling of the group that is ticked maps to the name kept; the kept one never maps
  for (const m of members(g)) delete h.chosen.aliases[m.name];
  h.chosen.keep[g.canonical] = keep;
  for (const m of members(g)) if (m.name !== keep && ticked.has(m.name)) h.chosen.aliases[m.name] = keep;
  saveChosen();
}
function tickedOf(g) { return new Set(members(g).filter((m) => aliasOn(m.name)).map((m) => m.name)); }

function renderArtists(body) {
  const groups = h.org.scan?.artists ?? [];
  if (!groups.length) { put(body, messageCard(t('orNone'))); return; }
  put(body, el('div', { class: 'hub-org-tools' }, el('p', { class: 'muted', text: t('orArtistsLead') }), el('span', { class: 'spacer' }),
    el('button', { class: 'btn', text: t('orSuggested'), onclick: () => {
      for (const g of groups) { const keep = groupKeep(g); const ticked = tickedOf(g); for (const v of g.variants) if (v.suggested) ticked.add(v.name); setGroup(g, keep, ticked); }
      draw();
    } }),
    el('button', { class: 'btn', text: t('orClear'), onclick: () => { for (const g of groups) setGroup(g, groupKeep(g), new Set()); draw(); } })));
  const list = el('div', { class: 'hub-groups' });
  for (const g of groups) {
    const keep = groupKeep(g);
    const ticked = tickedOf(g);
    const sel = el('select', { class: 'hub-keep', 'aria-label': t('orGroupKeep'), onchange: (e) => { const tk = tickedOf(g); tk.delete(e.target.value); if (keep !== e.target.value) tk.add(keep); setGroup(g, e.target.value, tk); draw(); } });
    for (const m of members(g)) sel.append(el('option', { value: m.name, text: m.name, selected: m.name === keep }));
    const rows = el('div', { class: 'hub-variants' });
    for (const m of members(g)) {
      if (m.name === keep) continue;
      const v = g.variants.find((x) => x.name === m.name) ?? { pct: 100, reason: 'similar' };
      rows.append(el('label', { class: 'hub-variant' },
        el('input', { type: 'checkbox', checked: ticked.has(m.name), onchange: (e) => { const tk = tickedOf(g); if (e.target.checked) tk.add(m.name); else tk.delete(m.name); setGroup(g, keep, tk); draw(); } }),
        el('span', { class: 'hub-variant-name', text: m.name }),
        el('span', { class: `hub-pct${v.pct >= 100 ? ' full' : v.pct >= 90 ? ' high' : ''}`, text: t('orPct', { pct: v.pct }) }),
        el('span', { class: 'hub-chip', text: t(`rs_${v.reason}`) }),
        el('span', { class: 'muted small-text', text: t('orTracks', { n: fmtCount(m.tracks), count: m.tracks }) })));
    }
    list.append(el('div', { class: 'hub-group' },
      el('div', { class: 'hub-group-head' }, el('span', { class: 'muted small-text', text: t('orGroupKeep') }), sel,
        el('span', { class: 'muted small-text', text: t('orTracks', { n: fmtCount(g.tracks), count: g.tracks }) })), rows));
  }
  put(body, list);
}

function progressNote() {
  const p = h.org.progress;
  if (!p) return null;
  return el('div', { class: 'hub-progress' }, el('span', { class: 'spinner' }), el('span', { text: t('orFinding', { done: fmtCount(p.done), total: fmtCount(p.total) }) }),
    el('div', { class: 'step-bar' }, el('span', { style: `width:${p.total ? (100 * p.done) / p.total : 0}%` })));
}

function toggle(kind, key, on) {
  const list = h.chosen[kind];
  const i = list.indexOf(key);
  if (on && i < 0) list.push(key);
  if (!on && i >= 0) list.splice(i, 1);
  saveChosen();
}

function renderCovers(body) {
  const list = h.org.scan?.covers ?? [];
  if (!list.length) { put(body, messageCard(t('orNoCovers'))); return; }
  const left = list.filter((i) => !h.org.found.covers[i.key]).length;
  put(body, el('div', { class: 'hub-org-tools' }, el('p', { class: 'muted', text: t('orCoversLead', { n: fmtCount(list.length) }) }), el('span', { class: 'spacer' }),
    el('button', { class: 'btn primary', text: t('orFindCovers'), disabled: !!h.org.busy || !left, onclick: () => lookUp('covers') })));
  put(body, el('p', { class: 'muted small-text', text: t('orOnline') }), progressNote(), h.org.busy === null && h.org.msg ? el('p', { class: 'comp-note ok', text: h.org.msg }) : null);
  const grid = el('div', { class: 'hub-grid covers' });
  for (const a of list) {
    const f = h.org.found.covers[a.key];
    const found = f?.status === 'found';
    const pic = found ? el('img', { class: 'hub-cover', alt: '', loading: 'lazy', src: `/api/organize/${h.devId}/cover/${a.key}?v=${f.size ?? 0}` })
      : el('span', { class: 'hub-cover none', style: `--h:${hue(a.album)}` }, el('span', { text: f ? '∅' : '?' }));
    grid.append(el('div', { class: `hub-tile hub-covertile${found && h.chosen.covers.includes(a.key) ? ' on' : ''}` }, pic,
      el('strong', { text: a.album || a.folder.split('/').pop() }), el('span', { class: 'muted small-text', text: a.artist }),
      found ? el('label', { class: 'hub-use' }, el('input', { type: 'checkbox', checked: h.chosen.covers.includes(a.key), onchange: (e) => { toggle('covers', a.key, e.target.checked); draw(); } }),
        el('span', { text: t('orUse') }), el('span', { class: 'muted', text: t('orFrom', { src: f.source === 'itunes' ? 'iTunes' : 'Cover Art Archive' }) }))
        : el('span', { class: 'muted small-text', text: f ? t('orNotFound') : t('orNotLooked') })));
  }
  put(body, grid);
}

function renderLyrics(body) {
  const list = h.org.scan?.lyrics ?? [];
  if (!list.length) { put(body, messageCard(t('orNoLyrics'))); return; }
  const left = list.filter((i) => !h.org.found.lyrics[i.key]).length;
  put(body, el('div', { class: 'hub-org-tools' }, el('p', { class: 'muted', text: t('orLyricsLead', { n: fmtCount(list.length) }) }), el('span', { class: 'spacer' }),
    el('button', { class: 'btn primary', text: t('orFindLyrics'), disabled: !!h.org.busy || !left, onclick: () => lookUp('lyrics') })));
  put(body, el('p', { class: 'muted small-text', text: t('orOnline') }), progressNote(), h.org.busy === null && h.org.msg ? el('p', { class: 'comp-note ok', text: h.org.msg }) : null);
  const rows = el('div', { class: 'hub-lyrics' });
  for (const s of list.slice(0, h.org.lyricsShown)) {
    const f = h.org.found.lyrics[s.key];
    const found = f?.status === 'found';
    rows.append(el('div', { class: `hub-lyric${found ? ' found' : ''}` },
      found ? el('input', { type: 'checkbox', checked: h.chosen.lyrics.includes(s.key), 'aria-label': t('orUse'), onchange: (e) => { toggle('lyrics', s.key, e.target.checked); draw(); } }) : el('span', { class: 'hub-dot' }),
      el('div', { class: 'hub-lyric-main' }, el('strong', { text: s.title }), el('span', { class: 'muted small-text', text: [s.artist, s.album].filter(Boolean).join(' — ') }),
        found && f.preview ? el('span', { class: 'hub-lyric-preview', text: f.preview }) : null),
      el('span', { class: `hub-chip${found ? (f.synced ? ' synced' : '') : ' off'}`, text: found ? t(f.synced ? 'orSynced' : 'orPlain') : f ? t('orNotFound') : t('orNotLooked') })));
  }
  put(body, rows);
  if (list.length > h.org.lyricsShown) {
    const more = Math.min(LYRICS_PAGE, list.length - h.org.lyricsShown);
    put(body, el('button', { class: 'btn link hub-more', text: t('orMore', { n: fmtCount(more) }), onclick: () => { h.org.lyricsShown += LYRICS_PAGE; draw(); } }));
  }
}

function renderOrganize(body, actions) {
  actions.append(el('button', { class: 'btn', text: h.org.busy === 'scan' || h.org.busy === 'index' ? t('orScanning') : t('orScan'), disabled: !!h.org.busy || !dev(), onclick: () => scan() }));
  const s = h.org.scan;
  if (!s) {
    put(body, h.org.busy ? loadingCard(t(h.org.busy === 'index' ? 'orNeedIndex' : 'orScanning')) : messageCard(dev() ? t('orLead') : t('hbNoDevice')));
    put(body, errNote(h.org.err));
    return;
  }
  put(body, errNote(h.org.err));
  const tabs = el('div', { class: 'segmented small hub-tabs', role: 'tablist' });
  for (const [k, n] of [['artists', s.artists.length], ['covers', s.covers.length], ['lyrics', s.lyrics.length]]) {
    tabs.append(el('button', { role: 'tab', 'aria-selected': String(h.org.tab === k), onclick: () => { h.org.tab = k; h.org.msg = null; draw(); } },
      el('span', { text: t(`or${k[0].toUpperCase()}${k.slice(1)}`) }), el('span', { class: 'hub-tab-n', text: fmtCount(n) })));
  }
  put(body, el('div', { class: 'hub-org-head' }, tabs, el('span', { class: 'muted small-text', text: t('orLead') })));
  if (h.org.tab === 'artists') renderArtists(body);
  else if (h.org.tab === 'covers') renderCovers(body);
  else renderLyrics(body);
  const n = pendingCount();
  if (n) put(body, el('div', { class: 'hub-sendbar' }, el('span', { text: t('orPending', { n: fmtCount(n), count: n }) }), el('span', { class: 'spacer' }),
    el('button', { class: 'btn primary', text: t('orReview'), onclick: () => C.showHub('send') })));
}

// ---- send to HiBy (org-apply) ---------------------------------------------------------------

const STEP_OPS = [['put_sidecars'], ['db_pull'], ['refresh', 'write', 'hash'], ['put', 'db_stage']];

async function sendNow() {
  const d = dev(); if (!d || !online() || h.send.busy) return;
  const id = d.id;
  const c = h.chosen;
  h.send = { busy: true, op: null, progress: null, result: null, err: null };
  draw();
  const final = await C.runCli('org-apply', { device: C.deviceSpec(d), deviceId: id, changes: { aliases: c.aliases, covers: c.covers, lyrics: c.lyrics, rebuild: true } }, {
    title: t('sdTitle'),
    onEvent: (ev) => { if (ev.event === 'progress') { h.send.op = ev.op; h.send.progress = ev; draw(); } },
  });
  h.send.busy = false;
  if (h.devId !== id) return;
  if (final.ok) {
    h.send.result = final;
    // what was sent is done: the next scan no longer lists it
    h.chosen = { aliases: {}, keep: {}, covers: [], lyrics: [] };
    saveChosen();
    h.index = null;
    C.libraryChanged?.();
    scan({ quiet: true });
  } else h.send.err = final.btp?.name === 'E_DB_STALE' ? t('sdStale') : C.errorMessage(final);
  draw();
}

function renderSend(body) {
  const c = h.chosen;
  const kept = Object.keys(h.org.scan?.aliases ?? {}).length;
  const renames = Object.keys(c.aliases).length;
  const card = el('section', { class: 'card comp-card' }, el('h3', { text: t('sdLead') }));
  const items = [];
  if (renames) items.push(t('sdRenames', { n: fmtCount(renames), count: renames }));
  if (c.covers.length) items.push(t('sdCovers', { n: fmtCount(c.covers.length), count: c.covers.length }));
  if (c.lyrics.length) items.push(t('sdLyrics', { n: fmtCount(c.lyrics.length), count: c.lyrics.length }));
  if (items.length) put(card, el('ul', { class: 'hub-send-list' }, ...items.map((x) => el('li', { text: x }))));
  else if (!h.send.result) put(card, el('p', { class: 'muted', text: t('sdNothing') }));
  if (kept) put(card, el('p', { class: 'muted small-text', text: t('sdKept', { n: fmtCount(kept) }) }));
  const can = online() && !h.send.busy && (items.length || kept);
  put(card, el('div', { class: 'comp-row' },
    el('button', { class: 'btn primary big', text: h.send.busy ? t('sdBusy') : items.length ? t('sdGo') : t('sdRebuild'), disabled: !can, onclick: sendNow }),
    !online() ? el('span', { class: 'muted small-text', text: t('sdOffline') }) : null));
  if (h.send.busy || h.send.result || h.send.err) {
    const at = STEP_OPS.findIndex((ops) => ops.includes(h.send.op));
    const steps = el('ol', { class: 'hub-steps' });
    ['sdP_put_sidecars', 'sdP_db_pull', 'sdP_refresh', 'sdP_put'].forEach((k, i) => {
      const st = h.send.result ? 'done' : h.send.err ? (i < at ? 'done' : i === at ? 'failed' : 'todo') : i < at ? 'done' : i === at ? 'running' : 'todo';
      const p = i === at && h.send.progress?.total ? ` ${Math.round((100 * h.send.progress.done) / h.send.progress.total)} %` : '';
      steps.append(el('li', { class: `hub-step ${st}` }, el('span', { class: 'hub-step-dot' }), el('span', { text: t(k) + (st === 'running' ? p : '') })));
    });
    put(card, steps);
  }
  if (h.send.result) {
    const r = h.send.result;
    put(card, el('p', { class: 'comp-note ok', text: t('sdDone') }),
      el('p', { class: 'muted small-text', text: t('sdDoneDetail', { covers: fmtCount(r.covers_put ?? 0), lyrics: fmtCount(r.lyrics_put ?? 0), renamed: fmtCount(r.refresh?.artists_renamed ?? 0) }) }));
    if (r.backup) put(card, el('p', { class: 'muted small-text', text: t('sdBackup', { file: String(r.backup).split(/[\\/]/).pop() }) }));
    if (r.failures?.length) put(card, el('p', { class: 'comp-note err', text: t('sdFailures', { n: r.failures.length, names: r.failures.slice(0, 3).map((f) => f.path).join(', ') }) }));
  }
  put(card, errNote(h.send.err));
  put(body, card);
  put(body, el('section', { class: 'card comp-card' }, el('h3', { text: t('sdHow') }),
    el('ol', { class: 'hub-how' }, ...['sdStep1', 'sdStep2', 'sdStep3', 'sdStep4'].map((k) => el('li', { text: t(k) })))));
}

// ---- entry points ---------------------------------------------------------------------------

function draw() {
  if (!C || C.appState.view !== 'hub') return;
  const body = $('hub-body');
  const actions = frame();
  body.replaceChildren();
  body.className = `hub-body page-${h.page}`;
  switch (h.page) {
    case 'podcasts': renderPodcasts(body, actions); break;
    case 'ebooks': renderEbooks(body, actions); break;
    case 'videos': renderVideos(body, actions); break;
    case 'playlists': renderPlaylists(body, actions); break;
    case 'organize': renderOrganize(body, actions); break;
    case 'send': renderSend(body); break;
    default: break;
  }
  for (const b of document.querySelectorAll('.side-hub')) b.classList.toggle('selected', b.dataset.hub === h.page);
}

function deviceCheck() {
  const id = dev()?.id ?? null;
  if (id === h.devId) return false;
  const first = h.devId === null;
  h.devId = id;
  h.content = null; h.contentErr = null; h.index = null;
  if (!first) h.podOpen = null; // the show opened before the first HiBy was known (a link, the demo) stays
  h.org = { tab: h.org.tab, scan: null, found: { covers: {}, lyrics: {} }, busy: null, progress: null, err: null, msg: null, lyricsShown: LYRICS_PAGE };
  h.send = { busy: false, op: null, progress: null, result: null, err: null };
  loadChosen();
  renderSideCount();
  return true;
}

export function initHub(ctx, media) {
  C = ctx; M = media;
  for (const b of document.querySelectorAll('.side-hub')) b.addEventListener('click', () => C.showHub(b.dataset.hub));
}

// Opens one page (the app sets its view to "hub" first).
export function hubOpened(page) {
  if (HUB_PAGES.includes(page)) h.page = page;
  deviceCheck();
  h.ver++;
  draw();
  if (!dev()) return;
  if (['podcasts', 'ebooks', 'videos'].includes(h.page)) loadContent();
  if (h.page === 'playlists') loadIndex();
  if ((h.page === 'organize' || h.page === 'send') && !h.org.scan && !h.org.busy) readScan().then(() => { if (!h.org.scan && h.page === 'organize' && dev()) scan(); });
}

export function hubPage() { return h.page; }

export function hubRedraw() { h.ver++; draw(); }

// The app re-renders every few seconds: the page is drawn again only when what it shows changed.
let key = '';
export function renderHub() {
  if (!C) return;
  const changed = deviceCheck();
  const d = dev();
  const k = JSON.stringify([C.getLang(), h.page, h.ver, d?.id, d?.reachable, d?.state, h.reconnecting]);
  renderSideCount();
  if (!changed && k === key) return;
  key = k;
  if (changed && C.appState.view === 'hub') { hubOpened(h.page); return; }
  draw();
}

// The remembered HiBy came back: what is on screen is read again.
export function hubLinkBack() {
  h.content = h.content ? { ...h.content, time: 0 } : null;
  h.ver++;
  if (C?.appState.view === 'hub') hubOpened(h.page);
}

export function hubReconnecting(on) { h.reconnecting = on; h.ver++; if (C?.appState.view === 'hub') draw(); }

// Demo mode (?demo=hub-PAGE): the pages with the fake HiBy's data, for the README and screenshots.
export async function demoHub(name, params) {
  const page = name.replace(/^hub-/, '');
  if (!HUB_PAGES.includes(page)) return null;
  h.page = page;
  const pod = params.get('show'); if (pod) h.podOpen = pod;
  const tab = params.get('tab'); if (tab) h.org.tab = tab;
  if (page === 'organize' || page === 'send') {
    const id = '0123456789abcdef';
    await C.runCli('org-scan', { deviceId: id }, { quiet: true });
    if (params.get('found') === '1') {
      for (const kind of ['covers', 'lyrics']) {
        let scanDoc = null; try { scanDoc = await C.api(`/api/organize/${id}/scan`); } catch { /* demo */ }
        const keys = (scanDoc?.[kind] ?? []).slice(0, kind === 'covers' ? 40 : 60).map((i) => i.key);
        await C.runCli('org-fetch', { kind, deviceId: id, keys }, { quiet: true });
      }
    }
    if (params.get('chosen') === '1' || page === 'send') {
      h.devId = id; loadChosen();
      let s = null; try { s = await C.api(`/api/organize/${id}/scan`); } catch { /* demo */ }
      if (s) {
        for (const g of s.artists) for (const v of g.variants) if (v.suggested) h.chosen.aliases[v.name] = g.canonical;
        let fc = {}; let fl = {};
        try { fc = await C.api(`/api/organize/${id}/found-covers`); } catch { /* none */ }
        try { fl = await C.api(`/api/organize/${id}/found-lyrics`); } catch { /* none */ }
        h.chosen.covers = Object.values(fc).filter((e) => e.status === 'found').map((e) => e.key);
        h.chosen.lyrics = Object.values(fl).filter((e) => e.status === 'found').map((e) => e.key);
        saveChosen();
      }
      h.devId = null;
    }
    if (params.get('sent') === '1') {
      h.afterOpen = async () => { await sendNow(); };
    }
  }
  return 'hub';
}

export function demoHubAfter() {
  if (h.afterOpen && dev()) { const f = h.afterOpen; h.afterOpen = null; f(); }
}
