package org.hibyos.install.connected

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.hibyos.install.ErrorInfo
import org.hibyos.install.R
import org.hibyos.install.core.Json
import org.hibyos.install.core.companion.AutoEq
import org.hibyos.install.core.companion.Http
import org.hibyos.install.core.companion.LibTrack
import org.hibyos.install.core.companion.MatchResult
import org.hibyos.install.core.companion.Matcher
import org.hibyos.install.core.companion.Mix
import org.hibyos.install.core.companion.Play
import org.hibyos.install.core.companion.PlaylistImport
import org.hibyos.install.core.companion.RecTrack
import org.hibyos.install.core.companion.Recommender
import org.hibyos.install.core.companion.SettingsBundle
import org.hibyos.install.core.companion.SpotifyApi
import org.hibyos.install.core.companion.SpotifyAuth
import org.hibyos.install.core.companion.SpotifyClientId
import org.hibyos.install.core.companion.SpotifyException
import org.hibyos.install.core.companion.SpotifyPlaylist
import org.hibyos.install.core.companion.SpotifyTrack
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileOutputStream
import java.security.MessageDigest

// ---- what the companion screens show ------------------------------------------------------------

/** The kinds of the Library tab besides Music (which has its own screens). */
enum class MediaKind(val folders: List<String>, val exts: Set<String>, val looseAtTop: Boolean) {
    PODCASTS(listOf("Podcasts"), AUDIO_EXT, false),
    AUDIOBOOKS(listOf("Audiobooks", "Audiolibros", "Livres audio", "Audio Books"), AUDIO_EXT, false),
    EBOOKS(listOf("Books", "Book", "eBooks", "Ebooks", "Libros", "Livres"), setOf("epub", "txt", "pdf", "fb2", "mobi"), true),
    VIDEOS(listOf("Videos", "Video", "Movies", "Películas", "Films"), setOf("mp4", "m4v", "mkv", "avi", "mov", "webm", "wmv", "flv", "3gp", "ts"), true),
}

private val AUDIO_EXT = setOf("mp3", "flac", "m4a", "m4b", "aac", "ogg", "oga", "opus", "wav", "ape", "wma", "dsf", "dff", "aiff", "aif", "wv")

/** A file of a kind, and the group it is shown in (the show, the book, the folder). */
data class MediaItem(val path: String, val name: String, val size: Long, val mtime: Long, val group: String)

sealed interface MediaPhase {
    data object Loading : MediaPhase
    data class Ready(val items: List<MediaItem>, val truncated: Boolean = false) : MediaPhase
    data class Failed(val error: ErrorInfo) : MediaPhase
}

/** Work of a companion screen: [label] is a string resource, [done]/[total] 0 when unknown. */
data class Work(val label: Int, val done: Int = 0, val total: Int = 0, val detail: String = "")

/** What Organize found and what it does. */
data class OrganizeState(
    /** null: not looked for yet. */
    val groups: List<org.hibyos.install.core.meta.ArtistGroup>? = null,
    /** The renames the user keeps ticked: a spelling -> the name its songs get. */
    val chosen: Map<String, String> = emptyMap(),
    /** Songs those renames change. */
    val artistChanges: Int = 0,
    /** Albums without artwork in their folder (null: not checked), and songs without an .lrc next to them. */
    val noCover: List<Album>? = null,
    val noLyrics: List<Track>? = null,
    val coversOn: Boolean = true,
    val lyricsOn: Boolean = true,
    val work: Work? = null,
    /** What the last "Send to HiBy" did. */
    val done: OrganizeDone? = null,
    val error: ErrorInfo? = null,
) {
    val pending: Boolean
        get() = artistChanges > 0 || (coversOn && !noCover.isNullOrEmpty()) || (lyricsOn && !noLyrics.isNullOrEmpty())
}

/** [staged]: the new library is waiting on the HiBy for its next start; [unsupported]: this ByOS cannot take a library from the phone. */
data class OrganizeDone(val renamed: Int, val covers: Int, val lyrics: Int, val staged: Boolean, val unsupported: Boolean)

data class MixesState(
    val mixes: List<Mix>? = null,
    val plays: Int = 0,
    val saved: Set<String> = emptySet(),
    val work: Work? = null,
    val error: ErrorInfo? = null,
)

/** One Spotify playlist being imported: its songs, their matches and the user's choices. */
data class SpotifyOpen(
    val playlist: SpotifyPlaylist,
    val tracks: List<SpotifyTrack>? = null,
    val results: List<MatchResult>? = null,
    /** Spotify track key -> card path, or "skip". */
    val choices: Map<String, String> = emptyMap(),
    val savedAs: String? = null,
)

data class SpotifyState(
    /** The Client ID the user typed (may be empty), and the one in use with its source ("user" / "byos"). */
    val clientId: String = "",
    val inUse: String? = null,
    val account: String? = null,
    val playlists: List<SpotifyPlaylist>? = null,
    val open: SpotifyOpen? = null,
    val work: Work? = null,
    /** A message of Spotify or of the sign-in, in English as Spotify gives it, or a resource. */
    val error: ErrorInfo? = null,
)

data class EqState(
    val query: String = "",
    val results: List<AutoEq.Entry>? = null,
    /** The chosen profile, fitted to the HiBy PEQ (APO text). */
    val chosen: AutoEq.Entry? = null,
    val profile: String? = null,
    val work: Work? = null,
    /** The last thing sent: a string resource and the name it carried. */
    val sent: Pair<Int, String>? = null,
    val error: ErrorInfo? = null,
)

data class CompanionState(
    val media: Map<MediaKind, MediaPhase> = emptyMap(),
    val kind: MediaKind = MediaKind.PODCASTS,
    val organize: OrganizeState = OrganizeState(),
    val mixes: MixesState = MixesState(),
    val spotify: SpotifyState = SpotifyState(),
    val eq: EqState = EqState(),
) {
    val busy: Boolean get() = organize.work != null || mixes.work != null || spotify.work != null || eq.work != null
}

/** What the companion needs from Android (tests replace it). */
interface CompanionEnv {
    val http: Http
    /** The app's private storage (Spotify sign-in, decisions, mixes made). */
    val filesDir: File
    val cacheDir: File
    val userAgent: String
    val fromName: String
    fun post(f: () -> Unit)
    /** Runs network work that does not need the HiBy, off the main thread. */
    fun network(f: () -> Unit)
    fun openUrl(url: String)
    fun share(files: List<File>)
    fun now(): Long = System.currentTimeMillis()
    /** Waits between requests to a service that asks for it (tests do not wait). */
    fun pause(ms: Long) = Thread.sleep(ms)
}

/**
 * The companion features of the ByOS app on top of the connected player ([sync]): the other
 * kinds of the Library tab, Organize (artist names, covers, lyrics, a new library database for
 * the HiBy), mixes and Spotify import for the Playlists tab, and sound (AutoEq, EQ curves).
 * Everything that touches the card runs through [ConnectedModel.withSession], one request at a
 * time; network work of other services runs on [CompanionEnv.network].
 */
class CompanionModel(private val env: CompanionEnv, private val sync: ConnectedModel) {
    var state by mutableStateOf(CompanionState())
        private set

    /** Device › Backups: the HiBy's ByOS backups (Backups.kt). */
    val backups by lazy { BackupModel(env, sync) }

    private fun ui(f: (CompanionState) -> CompanionState) = env.post { state = f(state) }

    @Volatile
    private var stop = false

    fun cancel() {
        stop = true
    }

    private fun err(e: Throwable): ErrorInfo = when (e) {
        is SpotifyException -> ErrorInfo(R.string.byos_err_spotify, e.message)
        is SyncException -> sync.errorOf(e)
        is java.io.IOException -> ErrorInfo(R.string.byos_err_network, e.message ?: e.javaClass.simpleName, R.string.byos_hint_network)
        else -> sync.errorOf(e)
    }

    private fun bytesOf(s: SyncSession, path: String, max: Long = 8L shl 20): ByteArray? {
        val st = s.stat(path) ?: return null
        if (st.isFolder || st.size > max) return null
        val out = ByteArrayOutputStream()
        s.get(path, 0, out, { stop }) { _, _ -> }
        return out.toByteArray()
    }

    private fun putBytes(s: SyncSession, path: String, data: ByteArray, mode: PutMode = PutMode.REPLACE) {
        s.mkdir(SyncPaths.parent(path), true)
        s.put(Ns.SD, path, data.size.toLong(), MessageDigest.getInstance("SHA-256").digest(data), env.now() / 1000, mode,
            { off -> java.io.ByteArrayInputStream(data, off.toInt(), data.size - off.toInt()) }, { stop }) {}
    }

    // ---- Library: podcasts, audiobooks, ebooks, videos -------------------------------------------

    fun openKind(kind: MediaKind, reload: Boolean = false) {
        state = state.copy(kind = kind)
        if (!reload && state.media[kind] is MediaPhase.Ready) return
        state = state.copy(media = state.media + (kind to MediaPhase.Loading))
        sync.withSession({ e -> state = state.copy(media = state.media + (kind to MediaPhase.Failed(err(e)))) }) { s ->
            stop = false
            val (items, cut) = scanKind(s, kind)
            ui { it.copy(media = it.media + (kind to MediaPhase.Ready(items, cut))) }
        }
    }

    /** The files of [kind] in its folders (any case) and, for books and videos, at the top of the card. At most [MAX_ITEMS]. */
    fun scanKind(s: SyncSession, kind: MediaKind): Pair<List<MediaItem>, Boolean> {
        val top = try { s.list("") } catch (e: SyncException) { if (e.code == SyncException.E_NOT_FOUND) emptyList() else throw e }
        val roots = top.filter { it.isFolder && kind.folders.any { f -> f.equals(it.name, ignoreCase = true) } }.map { it.name }
        val out = ArrayList<MediaItem>()
        var cut = false
        fun want(name: String) = !name.startsWith(".") && name.substringAfterLast('.', "").lowercase() in kind.exts
        if (kind.looseAtTop) for (e in top) if (!e.isFolder && want(e.name)) out += MediaItem(e.name, e.name, e.size, e.mtime, "")
        fun walk(dir: String, group: String, depth: Int) {
            if (out.size >= MAX_ITEMS) { cut = true; return }
            val list = try { s.list(dir) } catch (e: SyncException) { if (e.code == SyncException.E_NOT_FOUND) return else throw e }
            for (e in ConnectedModel.sortEntries(list)) {
                if (stop) throw SyncException(SyncException.E_CANCELLED)
                if (e.name.startsWith(".")) continue
                val p = SyncPaths.join(dir, e.name)
                if (e.isFolder) { if (depth < 4) walk(p, group.ifEmpty { e.name }, depth + 1) }
                else if (want(e.name)) {
                    if (out.size >= MAX_ITEMS) { cut = true; return }
                    out += MediaItem(p, e.name, e.size, e.mtime, group)
                }
            }
        }
        for (r in roots) walk(r, "", 1)
        return out to cut
    }

    // ---- Organize ----------------------------------------------------------------------------

    private fun org(f: (OrganizeState) -> OrganizeState) = ui { it.copy(organize = f(it.organize)) }

    /** Looks for artist names written in several ways (no network, no card). */
    fun findArtists() {
        val lib = sync.library() ?: return
        val groups = Organizer.groups(lib.tracks)
        val chosen = Organizer.suggested(groups)
        state = state.copy(organize = state.organize.copy(groups = groups, chosen = chosen,
            artistChanges = Organizer.changes(lib.tracks, chosen), done = null, error = null))
    }

    private fun choose(f: (Map<String, String>) -> Map<String, String>) {
        val lib = sync.library() ?: return
        val c = f(state.organize.chosen)
        state = state.copy(organize = state.organize.copy(chosen = c, artistChanges = Organizer.changes(lib.tracks, c)))
    }

    /** Ticks or unticks one spelling of group [index]. */
    fun toggleVariant(index: Int, name: String) {
        val g = state.organize.groups?.getOrNull(index) ?: return
        choose { Organizer.toggle(g, name, it) }
    }

    /** Group [index]'s songs get [name] (one of its spellings); [all]: every spelling of the group. */
    fun nameGroup(index: Int, name: String, all: Boolean = false) {
        val g = state.organize.groups?.getOrNull(index) ?: return
        choose { Organizer.rename(g, name, it, all) }
    }

    /** Unticks every spelling of group [index]. */
    fun clearGroup(index: Int) {
        val g = state.organize.groups?.getOrNull(index) ?: return
        choose { c -> c - Organizer.members(g).toSet() }
    }

    fun setCovers(on: Boolean) { state = state.copy(organize = state.organize.copy(coversOn = on)) }
    fun setLyrics(on: Boolean) { state = state.copy(organize = state.organize.copy(lyricsOn = on)) }

    /**
     * Lists the folders of the library's songs on the card: albums whose folder has no picture,
     * songs without an .lrc beside them. One LIST per folder.
     */
    fun checkCard() {
        val lib = sync.library() ?: return
        if (state.organize.work != null) return
        stop = false
        val folders = lib.tracks.mapNotNull { Library.cardPath(it.path) }.map { SyncPaths.parent(it) }.distinct()
        state = state.copy(organize = state.organize.copy(work = Work(R.string.byos_org_checking, 0, folders.size), error = null, done = null))
        sync.withSession({ e -> org { it.copy(work = null, error = if (e is SyncException && e.code == SyncException.E_CANCELLED) null else err(e)) } }) { s ->
            val listing = HashMap<String, List<SyncEntry>>()
            for ((i, f) in folders.withIndex()) {
                if (stop) throw SyncException(SyncException.E_CANCELLED)
                listing[f.lowercase()] = try { s.list(f) } catch (e: SyncException) { if (e.code == SyncException.E_NOT_FOUND) emptyList() else throw e }
                if (i % 8 == 0) org { it.copy(work = Work(R.string.byos_org_checking, i, folders.size)) }
            }
            val noCover = lib.albums.filter { al ->
                val f = Library.artFolder(al) ?: return@filter false
                al.title.isNotBlank() && !al.title.equals("unknown", true) &&
                    Library.coverIn(listing[f.lowercase()] ?: listing[SyncPaths.parent(Library.cardPath(al.tracks[0].path) ?: "").lowercase()] ?: emptyList()) == null
            }
            val noLyrics = lib.tracks.filter { t ->
                val p = Library.cardPath(t.path) ?: return@filter false
                val stem = SyncPaths.name(p).substringBeforeLast('.')
                val names = listing[SyncPaths.parent(p).lowercase()] ?: return@filter false
                names.none { it.name.equals("$stem.lrc", ignoreCase = true) }
            }
            org { it.copy(work = null, noCover = noCover, noLyrics = noLyrics) }
        }
    }

    /**
     * "Send to HiBy": covers and lyrics found online are written next to the music (never over a
     * file that is there); then a new library database is made from a fresh snapshot with the
     * renamed artists and the new cover and lyrics paths (core LibraryRefresh), sent to NS_DB and
     * staged: the HiBy takes it at its next start. A HiBy that cannot take a database from the
     * phone gets the covers and lyrics through LIB_RESCAN of those songs, and no renames.
     */
    fun sendOrganize() {
        if (sync.library() == null) return
        val o = state.organize
        if (o.work != null || !o.pending) return
        stop = false
        val look = Organizer.lookup(env.http, env::pause)
        val covers = if (o.coversOn) o.noCover.orEmpty() else emptyList()
        val lyrics = if (o.lyricsOn) o.noLyrics.orEmpty().take(MAX_LYRICS) else emptyList()
        val aliases = org.hibyos.install.core.meta.ArtistNames.aliases(o.chosen)
        state = state.copy(organize = o.copy(work = Work(R.string.byos_org_working), error = null, done = null))
        sync.withSession({ e -> org { it.copy(work = null, error = if (e is SyncException && e.code == SyncException.E_CANCELLED) null else err(e)) } }) { s ->
            val coverFiles = LinkedHashMap<String, String>()
            val lyricFiles = LinkedHashMap<String, String>()
            for ((i, al) in covers.withIndex()) {
                if (stop) throw SyncException(SyncException.E_CANCELLED)
                org { it.copy(work = Work(R.string.byos_org_covers, i, covers.size, al.title)) }
                val folder = Library.artFolder(al) ?: continue
                val found = try { look.cover(al.artist, al.title) } catch (e: Exception) { null }
                if (i < covers.size - 1) env.pause(ITUNES_GAP_MS)
                if (found == null) continue
                val png = found.bytes[0] == 0x89.toByte()
                val path = SyncPaths.join(folder, if (png) "cover.png" else "cover.jpg")
                try {
                    putBytes(s, path, found.bytes, PutMode.CREATE)
                    coverFiles[folder] = path
                } catch (e: SyncException) {
                    if (e.code != SyncException.E_EXISTS) throw e
                }
            }
            for ((i, t) in lyrics.withIndex()) {
                if (stop) throw SyncException(SyncException.E_CANCELLED)
                org { it.copy(work = Work(R.string.byos_org_lyrics, i, lyrics.size, t.title)) }
                val p = Library.cardPath(t.path) ?: continue
                val artist = t.artist.ifEmpty { t.albumArtist }
                val found = try { look.lyrics(artist, t.title, t.album, 0) } catch (e: Exception) { null } ?: continue
                val lrc = p.substringBeforeLast('.') + ".lrc"
                try {
                    putBytes(s, lrc, org.hibyos.install.core.meta.MetaLookup.lrcText(found, artist, t.title, t.album).toByteArray(Charsets.UTF_8), PutMode.CREATE)
                    lyricFiles[p] = lrc
                } catch (e: SyncException) {
                    if (e.code != SyncException.E_EXISTS) throw e
                }
            }
            var renamed = 0
            var staged = false
            val canStage = s.info.can(SyncDeviceInfo.CAP_DB_SNAPSHOT) && s.info.can(SyncDeviceInfo.CAP_DB_STAGE)
            val edits = org.hibyos.install.core.library.LibraryEdits(aliases, coverFiles, lyricFiles)
            if (canStage && !edits.isEmpty) {
                org { it.copy(work = Work(R.string.byos_org_database)) }
                val r = stageLibrary(s, edits)
                renamed = r.first
                staged = r.second
            } else {
                // the player reads the new cover and lyrics paths of those songs (256 at a time)
                val lib = sync.library()
                val paths = (lyricFiles.keys + coverFiles.keys.flatMap { f ->
                    lib?.tracks.orEmpty().mapNotNull { Library.cardPath(it.path) }.filter { SyncPaths.parent(it).equals(f, ignoreCase = true) }
                }).distinct()
                for (chunk in paths.chunked(256)) try { s.libRescan(chunk) } catch (e: SyncException) { if (e.fatal) throw e }
            }
            val coversLeft = covers.filter { al -> Library.artFolder(al) !in coverFiles }
            val lyricsLeft = o.noLyrics.orEmpty().filter { t -> Library.cardPath(t.path) !in lyricFiles }
            org {
                it.copy(work = null, done = OrganizeDone(renamed, coverFiles.size, lyricFiles.size, staged, !canStage && aliases.isNotEmpty()),
                    chosen = if (staged) emptyMap() else it.chosen, artistChanges = if (staged) 0 else it.artistChanges,
                    groups = if (staged) null else it.groups,
                    noCover = if (o.coversOn) coversLeft else it.noCover, noLyrics = if (o.lyricsOn) lyricsLeft else it.noLyrics)
            }
        }
    }

    /** A fresh snapshot, the edits applied, the result sent to NS_DB and staged. Returns (rows renamed, staged). */
    private fun stageLibrary(s: SyncSession, edits: org.hibyos.install.core.library.LibraryEdits): Pair<Int, Boolean> {
        val dir = File(env.cacheDir, "organize").also { it.mkdirs() }
        val base = File(dir, "base.db")
        val out = File(dir, "staged.db")
        try {
            val rev = FileOutputStream(base).use { o -> s.dbSnapshot(o, { stop }) { _, _ -> } }
            val rep = org.hibyos.install.core.library.LibraryRefresh.refresh(base, out, edits)
            if (rep.artistsRenamed == 0 && rep.coversSet == 0 && rep.lyricsSet == 0) return 0 to false
            val sha = MessageDigest.getInstance("SHA-256").digest(out.readBytes())
            s.put(Ns.DB, "staged.db", out.length(), sha, env.now() / 1000, PutMode.REPLACE,
                { off -> java.io.FileInputStream(out).also { it.channel.position(off) } }, { stop }) {}
            return rep.artistsRenamed to s.dbStage(rev, false)
        } finally {
            base.delete()
            out.delete()
        }
    }

    // ---- Playlists: mixes made on the phone -------------------------------------------------

    private fun mx(f: (MixesState) -> MixesState) = ui { it.copy(mixes = f(it.mixes)) }

    private fun recTracks(lib: Library): List<RecTrack> = lib.tracks.mapNotNull { t ->
        val p = Library.cardPath(t.path) ?: return@mapNotNull null
        RecTrack(p, t.title, t.albumArtist.ifEmpty { t.artist }, t.album, t.genre, t.year, 0, 0)
    }

    /** Mixes from the library and the HiBy's play history (ByOS/Companion/outbox/history.tsv, when there is one). */
    fun makeMixes() {
        val lib = sync.library() ?: return
        if (state.mixes.work != null) return
        stop = false
        state = state.copy(mixes = state.mixes.copy(work = Work(R.string.byos_mix_making), error = null))
        sync.withSession({ e -> mx { it.copy(work = null, error = err(e)) } }) { s ->
            val hist = try { bytesOf(s, "$OUTBOX/history.tsv")?.toString(Charsets.UTF_8) } catch (e: SyncException) { if (e.fatal) throw e else null } ?: ""
            val plays: List<Play> = Recommender.parseHistory(hist)
            val date = java.time.LocalDate.now().toString()
            val mixes = Recommender(recTracks(lib), plays, env.now() / 1000, date).all()
            mx { it.copy(work = null, mixes = mixes, plays = plays.size) }
        }
    }

    private fun mixFile(id: String) = File(env.filesDir, "companion/mixes-$id.txt")

    /** Writes [mixes] as "Playlists/ByOS · TITLE.m3u8"; the ones written last time and not again are removed. */
    fun saveMixes(mixes: List<Mix>) {
        val dev = sync.device ?: return
        if (state.mixes.work != null || mixes.isEmpty()) return
        stop = false
        state = state.copy(mixes = state.mixes.copy(work = Work(R.string.byos_mix_saving, 0, mixes.size), error = null))
        sync.withSession({ e -> mx { it.copy(work = null, error = err(e)) } }) { s ->
            val f = mixFile(dev.deviceId)
            val old = if (f.isFile) f.readLines().filter { it.isNotBlank() } else emptyList()
            val written = ArrayList<String>()
            for ((i, x) in mixes.withIndex()) {
                val p = org.hibyos.install.core.library.M3uWriter.pathFor("ByOS · ${x.title}")
                putBytes(s, p, org.hibyos.install.core.library.M3uWriter.write(p, x.paths).toByteArray(Charsets.UTF_8))
                written += p
                mx { it.copy(work = Work(R.string.byos_mix_saving, i + 1, mixes.size)) }
            }
            // only a whole set replaces the last one: saving one mix keeps the others
            if (mixes.size == state.mixes.mixes?.size) for (p in old) if (p !in written) try { s.delete(p, false) } catch (e: SyncException) { if (e.fatal) throw e }
            f.parentFile?.mkdirs()
            f.writeText((if (mixes.size == state.mixes.mixes?.size) written else (old + written).distinct()).joinToString("\n"))
            mx { it.copy(work = null, saved = it.saved + mixes.map { m -> m.id }) }
        }
    }

    // ---- Playlists: Spotify import ------------------------------------------------------------

    private fun sp(f: (SpotifyState) -> SpotifyState) = ui { it.copy(spotify = f(it.spotify)) }
    private val spFile get() = File(env.filesDir, "companion/spotify.json")
    private val memFile get() = File(env.filesDir, "companion/spotify-memory.tsv")

    private fun spRead(): MutableMap<String, Any?> = try {
        if (spFile.isFile) LinkedHashMap(Json.obj(Json.parse(spFile.readText()))) else LinkedHashMap()
    } catch (e: Exception) {
        LinkedHashMap()
    }

    private fun spWrite(m: Map<String, Any?>) {
        spFile.parentFile?.mkdirs()
        val tmp = File(spFile.path + ".tmp")
        tmp.writeText(JsonText.encode(m))
        if (!tmp.renameTo(spFile)) { spFile.delete(); tmp.renameTo(spFile) }
    }

    private fun memory(): Map<String, String> = if (!memFile.isFile) emptyMap() else
        memFile.readLines().mapNotNull { l -> l.split('\t').takeIf { it.size == 2 }?.let { it[0] to it[1] } }.toMap()

    private fun remember(updates: Map<String, String>) {
        if (updates.isEmpty()) return
        val m = LinkedHashMap(memory()); m.putAll(updates)
        memFile.parentFile?.mkdirs()
        memFile.writeText(m.entries.joinToString("") { "${it.key}\t${it.value}\n" })
    }

    /** Reads what is stored: the Client ID and whether a sign-in is kept. */
    fun loadSpotify() {
        val m = spRead()
        val typed = m["client_id"] as? String ?: ""
        val use = SpotifyClientId.resolve(typed)
        state = state.copy(spotify = state.spotify.copy(clientId = typed, inUse = use?.first,
            account = if (m["tokens"] != null && m["tokens_client"] == use?.first) (m["account"] as? String ?: "") else null))
    }

    fun setClientId(text: String) {
        val t = text.trim().take(64)
        val m = spRead()
        if (t.isEmpty()) m.remove("client_id") else m["client_id"] = t
        spWrite(m)
        loadSpotify()
    }

    private var verifier: String? = null
    private var authState: String? = null

    /** Opens Spotify's sign-in in the browser; it comes back through [spotifyRedirect]. */
    fun signIn() {
        val id = state.spotify.inUse ?: run {
            state = state.copy(spotify = state.spotify.copy(error = ErrorInfo(R.string.byos_sp_need_id, null)))
            return
        }
        val v = SpotifyAuth.verifier()
        val st = SpotifyAuth.state()
        verifier = v
        authState = st
        // kept for a process the system restarted while the browser was in front
        spWrite(spRead().apply { put("pending_verifier", v); put("pending_state", st) })
        state = state.copy(spotify = state.spotify.copy(error = null))
        env.openUrl(SpotifyAuth.authorizeUrl(id, SpotifyAuth.ANDROID_REDIRECT, SpotifyAuth.challenge(v), st))
    }

    /** The browser came back to `byos-companion://spotify-callback?...`. */
    fun spotifyRedirect(uri: String) {
        val q = SpotifyAuth.parseRedirect(uri)
        val m = spRead()
        val v = verifier ?: m["pending_verifier"] as? String
        val st = authState ?: m["pending_state"] as? String
        val id = state.spotify.inUse ?: SpotifyClientId.resolve(m["client_id"] as? String)?.first
        if (q["error"] != null || v == null || id == null || q["state"] != st || q["code"] == null) {
            state = state.copy(spotify = state.spotify.copy(error = ErrorInfo(R.string.byos_sp_signin_failed, q["error"])))
            return
        }
        state = state.copy(spotify = state.spotify.copy(work = Work(R.string.byos_sp_signing_in), error = null))
        env.network {
            try {
                val t = SpotifyAuth.exchange(env.http, id, q["code"]!!, SpotifyAuth.ANDROID_REDIRECT, v)
                val api = SpotifyApi(env.http, id, t)
                val me = api.me()
                val name = me["display_name"] as? String ?: me["id"] as? String ?: ""
                spWrite(spRead().apply {
                    put("tokens", t.toMap()); put("tokens_client", id); put("account", name)
                    remove("pending_verifier"); remove("pending_state")
                })
                verifier = null
                sp { it.copy(work = null, account = name) }
                loadPlaylistsNow()
            } catch (e: Exception) {
                sp { it.copy(work = null, error = err(e)) }
            }
        }
    }

    fun signOut() {
        spWrite(spRead().apply { remove("tokens"); remove("tokens_client"); remove("account") })
        state = state.copy(spotify = state.spotify.copy(account = null, playlists = null, open = null))
    }

    private fun api(): SpotifyApi {
        val m = spRead()
        val id = state.spotify.inUse ?: throw SpotifyException("setup", "no Client ID")
        @Suppress("UNCHECKED_CAST")
        val t = (m["tokens"] as? Map<String, Any?>)?.let { SpotifyAuth.Tokens.fromMap(it) } ?: throw SpotifyException("login", "Sign in with Spotify first")
        return SpotifyApi(env.http, id, t, onTokens = { nt -> spWrite(spRead().apply { put("tokens", nt.toMap()) }) })
    }

    fun loadPlaylists() {
        if (state.spotify.work != null || state.spotify.account == null) return
        state = state.copy(spotify = state.spotify.copy(work = Work(R.string.byos_sp_loading), error = null))
        env.network { loadPlaylistsNow() }
    }

    private fun loadPlaylistsNow() {
        try {
            val list = api().playlists()
            sp { it.copy(work = null, playlists = list) }
        } catch (e: Exception) {
            sp { it.copy(work = null, error = err(e)) }
        }
    }

    /** Reads a playlist's songs; [matchOpen] then compares them with the HiBy's library. */
    fun openSpotify(p: SpotifyPlaylist) {
        if (state.spotify.work != null) return
        state = state.copy(spotify = state.spotify.copy(open = SpotifyOpen(p), work = Work(R.string.byos_sp_reading, 0, p.tracks), error = null))
        env.network {
            try {
                val tracks = api().tracks(p.id) { d, t -> sp { it.copy(work = Work(R.string.byos_sp_reading, d, t)) } }
                sp { it.copy(work = null, open = it.open?.takeIf { o -> o.playlist.id == p.id }?.copy(tracks = tracks)) }
                env.post { matchOpen() }
            } catch (e: Exception) {
                sp { it.copy(work = null, error = err(e)) }
            }
        }
    }

    /** Matches the open playlist against the library (once both are there). */
    fun matchOpen() {
        val o = state.spotify.open ?: return
        val tracks = o.tracks ?: return
        val lib = sync.library() ?: return
        if (o.results != null || state.spotify.work != null) return
        state = state.copy(spotify = state.spotify.copy(work = Work(R.string.byos_sp_matching)))
        env.network {
            val libTracks = lib.tracks.mapNotNull { t ->
                LibTrack(Library.cardPath(t.path) ?: return@mapNotNull null, t.title, t.artist, t.albumArtist, t.album, 0)
            }
            val results = Matcher(libTracks, memory()).matchAll(tracks)
            sp { it.copy(work = null, open = it.open?.takeIf { x -> x.playlist.id == o.playlist.id }?.copy(results = results)) }
        }
    }

    /** [path]: a card path for this song, or "skip"; null forgets the choice. */
    fun choose(key: String, path: String?) {
        val o = state.spotify.open ?: return
        val c = if (path == null) o.choices - key else o.choices + (key to path)
        state = state.copy(spotify = state.spotify.copy(open = o.copy(choices = c)))
    }

    /** Every suggested song (60–89 %) at or above [minPct] takes its best candidate. */
    fun acceptSuggested(minPct: Int) {
        val o = state.spotify.open ?: return
        val r = o.results ?: return
        val add = r.filter { it.status == "uncertain" && it.pct >= minPct && it.candidates.isNotEmpty() && PlaylistImport.key(it.track) !in o.choices }
            .associate { PlaylistImport.key(it.track) to it.candidates[0].first.path }
        state = state.copy(spotify = state.spotify.copy(open = o.copy(choices = o.choices + add)))
    }

    /** Writes the playlist (the songs on the HiBy, in Spotify's order) as Playlists/NAME.m3u8 and remembers the choices. */
    fun saveSpotify() {
        val o = state.spotify.open ?: return
        val r = o.results ?: return
        if (state.spotify.work != null) return
        stop = false
        val paths = PlaylistImport.paths(r, o.choices)
        val file = org.hibyos.install.core.library.M3uWriter.pathFor(o.playlist.name)
        state = state.copy(spotify = state.spotify.copy(work = Work(R.string.byos_sp_saving), error = null))
        sync.withSession({ e -> sp { it.copy(work = null, error = err(e)) } }) { s ->
            putBytes(s, file, org.hibyos.install.core.library.M3uWriter.write(file, paths).toByteArray(Charsets.UTF_8))
            remember(PlaylistImport.memoryUpdates(r, o.choices))
            sp { it.copy(work = null, open = it.open?.copy(savedAs = file)) }
        }
    }

    /** Shares the list as .m3u8 or .csv ([which]: missing, on the HiBy, all). */
    fun exportSpotify(which: PlaylistImport.Which, csv: Boolean) {
        val o = state.spotify.open ?: return
        val r = o.results ?: return
        val name = org.hibyos.install.core.library.SyncPlanner.cleanName(o.playlist.name, "Playlist")
        val suffix = when (which) { PlaylistImport.Which.MISSING -> " (missing)"; PlaylistImport.Which.PRESENT -> " (on the HiBy)"; else -> "" }
        val dir = File(env.cacheDir, "share").also { it.mkdirs() }
        val f = File(dir, name + suffix + if (csv) ".csv" else ".m3u8")
        f.writeText(if (csv) PlaylistImport.exportCsv(r, o.choices, which)
            else PlaylistImport.exportM3u8(r, o.choices, which, org.hibyos.install.core.library.M3uWriter.pathFor(o.playlist.name)))
        env.share(listOf(f))
    }

    fun closeSpotify() {
        state = state.copy(spotify = state.spotify.copy(open = null))
    }

    // ---- Device: sound (AutoEq, EQ curves) ----------------------------------------------------

    private fun eq(f: (EqState) -> EqState) = ui { it.copy(eq = f(it.eq)) }

    private fun autoEqIndex(): List<AutoEq.Entry> {
        val f = File(env.cacheDir, "autoeq/INDEX.md")
        if (!f.isFile || env.now() - f.lastModified() > 7L * 24 * 3600 * 1000) {
            try {
                val r = env.http.request("GET", AutoEq.INDEX, mapOf("User-Agent" to env.userAgent), null)
                if (r.code != 200) throw java.io.IOException("AutoEq: HTTP ${r.code}")
                f.parentFile?.mkdirs()
                f.writeBytes(r.body)
            } catch (e: java.io.IOException) {
                if (!f.isFile) throw e
            }
        }
        return AutoEq.parseIndex(f.readText())
    }

    fun searchEq(text: String) {
        val q = text.trim()
        state = state.copy(eq = state.eq.copy(query = text, error = null, sent = null))
        if (q.length < 2 || state.eq.work != null) return
        state = state.copy(eq = state.eq.copy(work = Work(R.string.byos_eq_searching)))
        env.network {
            try {
                val r = AutoEq.search(autoEqIndex(), q, 40)
                eq { it.copy(work = null, results = r) }
            } catch (e: Exception) {
                eq { it.copy(work = null, error = err(e)) }
            }
        }
    }

    fun chooseEq(e: AutoEq.Entry?) {
        state = state.copy(eq = state.eq.copy(chosen = e, profile = null, sent = null, error = null))
        if (e == null) return
        state = state.copy(eq = state.eq.copy(work = Work(R.string.byos_eq_downloading, 0, 0, e.name)))
        env.network {
            try {
                val r = env.http.request("GET", e.parametricUrl(), mapOf("User-Agent" to env.userAgent), null)
                if (r.code != 200) throw java.io.IOException("AutoEq: HTTP ${r.code}")
                val text = r.text()
                if (!AutoEq.looksLikeApo(text)) throw java.io.IOException("AutoEq sent something that is not a parametric EQ")
                val norm = AutoEq.normalizeApo(text)
                eq { if (it.chosen == e) it.copy(work = null, profile = norm) else it.copy(work = null) }
            } catch (x: Exception) {
                eq { it.copy(work = null, error = err(x)) }
            }
        }
    }

    private fun stamp(): String = java.time.Instant.ofEpochMilli(env.now()).toString().substringBefore('.') + "Z"
    private fun reqId(): String = java.lang.Long.toHexString(env.now()) + "-" + (1000 + java.util.Random().nextInt(9000))

    /** Puts a settings bundle in the HiBy's Companion inbox; the HiBy asks before applying it. */
    private fun sendBundle(b: SettingsBundle.Bundle, what: String) {
        if (state.eq.work != null) return
        state = state.copy(eq = state.eq.copy(work = Work(R.string.byos_eq_sending, 0, 0, what), error = null, sent = null))
        sync.withSession({ e -> eq { it.copy(work = null, error = err(e)) } }) { s ->
            putBytes(s, "$INBOX/${reqId()}${SettingsBundle.EXT}", SettingsBundle.write(b).toByteArray(Charsets.UTF_8))
            eq { it.copy(work = null, sent = R.string.byos_eq_sent to what) }
        }
    }

    fun sendEqProfile() {
        val e = state.eq.chosen ?: return
        val p = state.eq.profile ?: return
        val title = SettingsBundle.safeName(e.name + if (e.source.isNotEmpty()) " (${e.source})" else "")
        sendBundle(SettingsBundle.peqBundle(env.fromName, stamp(), title, p), title)
    }

    fun sendCurve(key: String, title: String) {
        val v = EQ_CURVES[key] ?: return
        sendBundle(SettingsBundle.eqCurveBundle(env.fromName, stamp(), title, v.map { it * 10 }), title)
    }

    companion object {
        const val INBOX = "ByOS/Companion/inbox"
        const val OUTBOX = "ByOS/Companion/outbox"
        const val MAX_ITEMS = 3000
        /** Lyrics looked up in one go (LRCLIB asks apps to be reasonable). */
        const val MAX_LYRICS = 300
        /** iTunes asks for about 20 calls a minute. */
        const val ITUNES_GAP_MS = 3_000L

        /** The five curves of the desktop app (dB, 31 Hz .. 16 kHz). */
        val EQ_CURVES: Map<String, List<Int>> = linkedMapOf(
            "bass" to listOf(6, 5, 4, 2, 0, 0, 0, 0, 0, 0),
            "vocal" to listOf(-2, -1, 0, 1, 3, 3, 2, 1, 0, -1),
            "treble" to listOf(0, 0, 0, 0, 0, 1, 2, 3, 4, 4),
            "loud" to listOf(5, 4, 2, 0, -1, -1, 0, 1, 3, 4),
            "warm" to listOf(4, 3, 1, 0, -1, -1, 0, -1, -2, -3),
        )
    }
}

/** A small JSON writer for the app's own files (maps, lists, strings, numbers, booleans). */
object JsonText {
    fun encode(v: Any?): String = StringBuilder().also { write(it, v) }.toString()

    private fun write(sb: StringBuilder, v: Any?) {
        when (v) {
            null -> sb.append("null")
            is String -> {
                sb.append('"')
                for (c in v) when {
                    c == '"' -> sb.append("\\\"")
                    c == '\\' -> sb.append("\\\\")
                    c < ' ' -> sb.append("\\u%04x".format(c.code))
                    else -> sb.append(c)
                }
                sb.append('"')
            }
            is Boolean, is Int, is Long -> sb.append(v.toString())
            is Number -> sb.append(v.toDouble().toString())
            is Map<*, *> -> {
                sb.append('{')
                var first = true
                for ((k, x) in v) {
                    if (!first) sb.append(',')
                    first = false
                    write(sb, k.toString()); sb.append(':'); write(sb, x)
                }
                sb.append('}')
            }
            is Iterable<*> -> {
                sb.append('[')
                var first = true
                for (x in v) { if (!first) sb.append(','); first = false; write(sb, x) }
                sb.append(']')
            }
            else -> write(sb, v.toString())
        }
    }
}
