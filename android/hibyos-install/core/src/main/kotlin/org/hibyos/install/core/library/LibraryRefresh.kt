package org.hibyos.install.core.library

import java.io.File
import java.io.IOException
import java.security.MessageDigest

/**
 * What the organizer changes in the player's library (docs/SYNC_LIBRARY_DESIGN.md §5.1: overlay
 * first, database second, audio files never):
 * - [artistAliases]: a spelling -> the name to show instead, in `artist` and `album_artist`
 *   (equal text, or equal ignoring case and accents).
 * - [covers]: a card folder ("Music/ABBA/Gold") -> the cover file put there ("Music/ABBA/Gold/cover.jpg"),
 *   recorded for the tracks of that folder that have none.
 * - [lyrics]: a card track path -> its new `.lrc` (card path).
 */
class LibraryEdits(
    val artistAliases: Map<String, String> = emptyMap(),
    val covers: Map<String, String> = emptyMap(),
    val lyrics: Map<String, String> = emptyMap(),
) {
    val isEmpty get() = artistAliases.isEmpty() && covers.isEmpty() && lyrics.isEmpty()
}

class RefreshReport(val tracks: Int, val artistsRenamed: Int, val coversSet: Int, val lyricsSet: Int, val artists: Int,
                    val albumArtists: Int, val rebuiltTables: List<String>, val sha256: String, val size: Long) {
    fun toMap(): Map<String, Any?> = linkedMapOf("tracks" to tracks, "artists_renamed" to artistsRenamed, "covers_set" to coversSet,
        "lyrics_set" to lyricsSet, "artists" to artists, "album_artists" to albumArtists, "rebuilt" to rebuiltTables,
        "sha256" to sha256, "size" to size)
}

/**
 * Regenerates the player's library database from a snapshot (db-pull) with the organizer's
 * [LibraryEdits], without reading the audio files again: the snapshot already has every tag.
 * Track ids, "date added", history, favourites, playlists and the queue are untouched (only
 * text columns of MEDIA_TABLE change), so no other table needs new ids. The artist and
 * album-artist catalogues and COUNT_TABLE are rebuilt with the rules of [LibraryBuilder].
 * The result is pushed with db-push (DB_STAGE with the snapshot's revision, so a library the
 * HiBy changed in between, for example by a scan, is refused instead of overwritten).
 */
object LibraryRefresh {
    private fun z(s: String) = SqlText(s + "\u0000")
    private fun text(v: Any?) = LibraryIndex.clean(v)
    private fun dbPath(card: String) = "a:\\" + LibraryBuilder.nfc(card.replace('/', '\\'))

    fun refresh(base: File, out: File, edits: LibraryEdits, listener: LibraryListener = object : LibraryListener {}): RefreshReport {
        SqliteReader(base).use { r ->
            val schema = r.schema()
            val tables = schema.filter { it.type == "table" && it.rootPage > 0 }
            val defs = HashMap<String, TableDef>()
            for (t in tables) defs[t.name.uppercase()] = SchemaSql.parseTable(t.sql ?: throw LibraryException("table ${t.name} has no SQL"))
            val media = defs["MEDIA_TABLE"] ?: throw LibraryException("the base is not a HiBy library database (no MEDIA_TABLE)")
            fun col(n: String) = media.col(n)
            val cId = col("id"); val cPath = col("path"); val cArtist = col("artist"); val cAA = col("album_artist")
            val cPic = col("album_pic_path"); val cLrc = col("lrc_path"); val cQ = col("quality"); val cCt = col("ctime"); val cMt = col("mtime")
            if (cId < 0 || cPath < 0 || cArtist < 0) throw LibraryException("MEDIA_TABLE has no id, path or artist column")

            // aliases by exact text, then by case- and accent-insensitive text
            val exact = edits.artistAliases
            val folded = edits.artistAliases.entries.associate { LibraryIndex.fold(it.key) to it.value }
            fun alias(v: String): String? = exact[v] ?: folded[LibraryIndex.fold(v)]?.takeIf { it != v }
            val coversByDir = edits.covers.entries.associate { it.key.lowercase() to it.value }
            val lyricsByPath = edits.lyrics.entries.associate { it.key.lowercase() to it.value }

            val src = r.table("MEDIA_TABLE")
            var renamed = 0; var coversSet = 0; var lyricsSet = 0
            val rows = src.mapIndexed { i, row ->
                if (i % 1000 == 0) listener.progress("refresh", i, src.size, null)
                val v = row.values.toMutableList()
                var changed = false
                val a = text(v.getOrNull(cArtist))
                alias(a)?.let { v[cArtist] = z(it); changed = true }
                if (cAA >= 0) { val aa = text(v.getOrNull(cAA)); if (aa.isNotEmpty()) alias(aa)?.let { v[cAA] = z(it); changed = true } }
                if (changed) renamed++
                val card = LibraryIndex.cardPath(text(v.getOrNull(cPath)))
                if (card != null) {
                    if (cPic >= 0 && text(v.getOrNull(cPic)).isEmpty()) {
                        coversByDir[card.substringBeforeLast('/', "").lowercase()]?.let { v[cPic] = z(dbPath(it)); coversSet++ }
                    }
                    if (cLrc >= 0) lyricsByPath[card.lowercase()]?.let { v[cLrc] = z(dbPath(it)); lyricsSet++ }
                }
                SqlRow(row.rowid, v)
            }
            listener.progress("refresh", src.size, src.size, null)

            val out2 = HashMap<String, List<SqlRow>>()
            out2["MEDIA_TABLE"] = rows
            val rebuilt = arrayListOf("MEDIA_TABLE")
            // catalogues of the names that may have changed, as LibraryBuilder writes them. cn is the number of
            // the value's tracks, also for artists (HiBy's own database, 16-12: 21, 7 and 1 for artists of one album each)
            class T(val id: Long, val artist: String, val albumArtist: String, val album: String, val ctime: Long, val mtime: Long, val mqa: Boolean)
            val byId = rows.map { row ->
                val v = row.values
                T(v.getOrNull(cId) as? Long ?: 0L, text(v.getOrNull(cArtist)), if (cAA >= 0) text(v.getOrNull(cAA)) else "",
                    text(v.getOrNull(col("album"))), v.getOrNull(cCt) as? Long ?: 0L, v.getOrNull(cMt) as? Long ?: 0L,
                    cQ >= 0 && text(v.getOrNull(cQ)) == "18")
            }.sortedBy { it.id }
            class Agg(val value: String, val first: T) { var tracks = 0; val albums = HashSet<String>() }
            fun key(s: String) = buildString(s.length) { for (c in s) append(if (c in 'A'..'Z') c + 32 else c) }
            fun aggregate(sel: (T) -> String): List<Agg> {
                val m = LinkedHashMap<String, Agg>()
                for (t in byId) {
                    val value = sel(t)
                    if (value.isEmpty()) continue
                    val a = m.getOrPut(key(value)) { Agg(value, t) }
                    a.tracks++
                    a.albums += key(t.album)
                }
                return m.values.toList()
            }
            fun rowFor(def: TableDef, values: Map<String, Any?>) = def.columns.map { c -> values[c.name] ?: values[c.name.lowercase()] }
            fun put(table: String, list: List<Map<String, Any?>>) {
                val def = defs[table] ?: return
                out2[table] = list.mapIndexed { i, m -> SqlRow((i + 1).toLong(), rowFor(def, m)) }
                rebuilt += table
            }
            fun catalogue(table: String, col: String, aggs: List<Agg>, mqa: Boolean) {
                val list = aggs.map { a ->
                    val m = linkedMapOf<String, Any?>(
                        "id" to a.first.id, col to z(a.value), "character" to SqlText(LibraryBuilder.character(a.value)),
                        "cn" to a.tracks.toLong(), "ctime" to a.first.ctime, "mtime" to a.first.mtime,
                        "pinyin_charater" to z(LibraryBuilder.asciiUpper(a.value)))
                    if (mqa) m["mqa"] = if (a.first.mqa) 1L else 0L
                    a to m
                }
                put(table, list.sortedWith(Comparator<Pair<Agg, Map<String, Any?>>> { x, y -> LibraryBuilder.stockOrder.compare(x.first.value, y.first.value) }
                    .thenBy { it.first.first.id }).map { it.second })
                put(table.replace("_TABLE", "2_TABLE"), list.sortedBy { it.first.first.id }.map { it.second })
            }
            val artists = aggregate { it.artist }
            val albumArtists = aggregate { it.albumArtist }
            if (edits.artistAliases.isNotEmpty()) {
                catalogue("ARTIST_TABLE", "artist", artists, mqa = false)
                catalogue("ALBUM_ARTIST_TABLE", "album_artist", albumArtists, mqa = true)
                // COUNT_TABLE: tracks, albums, artists, genres, album artists (the order LibraryBuilder writes)
                defs["COUNT_TABLE"]?.let { def ->
                    val old = r.table("COUNT_TABLE")
                    val cn = def.col("cn")
                    if (cn >= 0 && old.size >= 5) {
                        out2["COUNT_TABLE"] = old.mapIndexed { i, row ->
                            val v = row.values.toMutableList()
                            if (i == 2) v[cn] = artists.size.toLong()
                            if (i == 4) v[cn] = albumArtists.size.toLong()
                            SqlRow(row.rowid, v)
                        }
                        rebuilt += "COUNT_TABLE"
                    }
                }
            }
            listener.progress("write", 0, 1, null)
            val tmp = File(out.path + ".tmp")
            SqliteWriter(tmp, r.pageSize, r.userVersion, r.applicationId).write(schema) { name ->
                out2[name.uppercase()] ?: r.rows(schema.first { it.name == name }.rootPage)
            }
            out.delete()
            if (!tmp.renameTo(out)) throw IOException("cannot write ${out.path}")
            listener.progress("write", 1, 1, null)
            val md = MessageDigest.getInstance("SHA-256")
            out.inputStream().use { s -> val b = ByteArray(1 shl 16); while (true) { val k = s.read(b); if (k < 0) break; md.update(b, 0, k) } }
            return RefreshReport(rows.size, renamed, coversSet, lyricsSet, artists.size, albumArtists.size, rebuilt,
                md.digest().joinToString("") { "%02x".format(it) }, out.length())
        }
    }
}
