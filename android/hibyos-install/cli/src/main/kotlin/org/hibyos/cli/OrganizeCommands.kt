package org.hibyos.cli

import org.hibyos.install.core.Json
import org.hibyos.install.core.btp.Btp
import org.hibyos.install.core.btp.BtpException
import org.hibyos.install.core.btp.BtpPaths
import org.hibyos.install.core.btp.DataSink
import org.hibyos.install.core.library.LibraryEdits
import org.hibyos.install.core.library.LibraryIndex
import org.hibyos.install.core.library.LibraryListener
import org.hibyos.install.core.library.LibraryRefresh
import org.hibyos.install.core.meta.ArtistName
import org.hibyos.install.core.meta.ArtistNames
import org.hibyos.install.core.meta.MetaHttp
import org.hibyos.install.core.meta.MetaLookup
import java.io.ByteArrayInputStream
import java.io.File
import java.io.FileInputStream
import java.io.RandomAccessFile
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.security.MessageDigest

/**
 * The ByOS app's Library and Organize pages (docs/BYOS_CLI.md, "Library, organize and send"):
 *
 * - `media-ls`: what the HiBy's card holds besides the music library: podcasts (downloaded
 *   episodes per show, and the shows of `Podcasts/ByOS Podcasts.opml`), audiobooks, ebooks and
 *   videos. Writes `cache/content/<device>/content.json`.
 * - `org-scan`: from the HiBy's library index (lib-index), the artist names that are the same
 *   artist spelled differently (with a % of likeness), the albums without a cover and the songs
 *   without lyrics. Writes `cache/organize/<device>/scan.json`. No device and no network needed.
 * - `org-fetch --kind covers|lyrics --items FILE`: looks the chosen albums' covers and songs'
 *   lyrics up (iTunes, MusicBrainz + Cover Art Archive, LRCLIB) into the cache, for a preview.
 * - `org-apply --plan FILE`: puts the chosen covers (`cover.jpg` in the album's folder) and
 *   lyrics (`<song>.lrc` next to it) on the card, keeps the artist renames, and regenerates the
 *   HiBy's library database from a fresh snapshot (the old one is kept on this computer), then
 *   stages it on the HiBy (DB_STAGE with the snapshot's revision: refused, not overwritten, if
 *   the library changed meanwhile, for example during a scan). The HiBy uses it after a restart.
 *   Audio files are never changed.
 */
class OrganizeCommands(private val cli: Cli) {
    private val a get() = cli.a
    private val out get() = cli.out

    companion object {
        val PODCAST_ROOTS = listOf("Podcasts")
        val AUDIOBOOK_ROOTS = listOf("Audiobooks", "Audiolibros", "Livres audio", "Hörbücher", "Audiolibri", "Books")
        val EBOOK_ROOTS = listOf("Books", "Ebooks", "eBooks", "Libros", "Livres")
        val VIDEO_ROOTS = listOf("Video", "Videos", "Vídeos", "Movies", "Películas")
        val EBOOK_EXT = setOf("epub", "txt", "pdf", "mobi", "azw3", "fb2", "cbz")
        val VIDEO_EXT = setOf("mp4", "m4v", "mkv", "avi", "mov", "webm", "wmv", "flv", "3gp", "ts")
        val AUDIO_EXT = setOf("mp3", "m4a", "m4b", "aac", "ogg", "oga", "opus", "flac", "wav", "wma", "ape")
        const val MAX_FETCH = 500
        /** Old databases kept per HiBy in cache/organize/<device>/backup. */
        const val KEEP_BACKUPS = 5
        private val EPISODE = Regex("^(\\d{4}-\\d{2}-\\d{2}) (.+)$")
    }

    private fun sha1(s: String) = MessageDigest.getInstance("SHA-1").digest(s.toByteArray(Charsets.UTF_8)).joinToString("") { "%02x".format(it) }.take(16)
    private fun ext(p: String) = p.substringAfterLast('.', "").lowercase()
    private fun stem(p: String) = p.substringAfterLast('/').substringBeforeLast('.')
    private fun dir(vararg parts: String) = File(cli.config.cache, parts.joinToString(File.separator)).also { it.mkdirs() }
    private fun deviceIdOpt(): String? = a.opt("--device-id")?.also { if (!Regex("[0-9a-f]{4,64}").matches(it)) throw CliError("usage", "--device-id needs a hex device id") }
    private fun connId(c: Conn) = c.session.device.deviceId?.let(Config::hexOf) ?: "unknown"
    private fun readJson(f: File): Map<String, Any?> = try { Json.obj(Json.parse(f.readText())) } catch (e: Exception) {
        throw CliError("local_io", "${f.path} is not valid JSON: ${e.message}", path = f.path)
    }

    private fun walk(c: Conn, root: String, maxDepth: Int = 6): List<CardFile> {
        val list = ArrayList<CardFile>()
        fun go(d: String, depth: Int) {
            cli.checkCancel()
            val entries = try { c.session.list(d) } catch (e: BtpException) { if (e.remote && e.code == Btp.E_NOT_FOUND) return else throw e }
            for (e in entries) {
                if (e.name.startsWith(".")) continue
                val p = BtpPaths.join(d, e.name)
                if (e.isDir) { if (depth < maxDepth) go(p, depth + 1) } else if (e.kind == 0) list += CardFile(p, e.size, e.mtime)
            }
        }
        go(root, 0)
        return list
    }

    /** The card's top folders, matched without regard to case (the card is FAT/exFAT). */
    private fun roots(top: List<String>, wanted: List<String>) = wanted.mapNotNull { w -> top.firstOrNull { it.equals(w, ignoreCase = true) } }.distinct()

    // ------------------------------------------------------------------ media-ls

    fun mediaLs(): Map<String, Any?> = cli.withConn { c ->
        val dev = connId(c)
        val top = try { c.session.list("").filter { it.isDir }.map { it.name } } catch (e: BtpException) {
            if (e.remote && e.code == Btp.E_SD_UNAVAILABLE) throw CliError("remote", "The HiBy's card is not available (USB storage mode?)", e.code, e.codeName) else throw e
        }
        out.progress("list", null, 0, 4, unit = "none")
        // podcasts: Podcasts/<show>/<yyyy-mm-dd> <title>.<ext>
        val shows = LinkedHashMap<String, MutableList<Map<String, Any?>>>()
        var opml: String? = null
        for (r in roots(top, PODCAST_ROOTS)) for (f in walk(c, r, 2)) {
            val rel = f.path.substring(r.length + 1)
            if (!rel.contains('/')) { if (ext(f.path) == "opml") opml = f.path; continue }
            if (ext(f.path) !in AUDIO_EXT && ext(f.path) !in VIDEO_EXT) continue
            val show = rel.substringBefore('/')
            val m = EPISODE.find(stem(f.path))
            shows.getOrPut(show) { ArrayList() } += linkedMapOf("path" to f.path, "title" to (m?.groupValues?.get(2) ?: stem(f.path)),
                "date" to m?.groupValues?.get(1), "size" to f.size, "mtime" to f.mtime, "format" to ext(f.path).uppercase())
        }
        val subscribed = LinkedHashMap<String, String?>()
        opml?.let { p ->
            val text = try { LibraryCommands(cli).fetch(c, p, 0, 1 shl 20).toString(Charsets.UTF_8) } catch (e: Exception) { "" }
            for (m in Regex("<outline\\b[^>]*>").findAll(text)) {
                fun attr(n: String) = Regex("\\b$n=\"([^\"]*)\"").find(m.value)?.groupValues?.get(1)?.let(::xmlText)
                val title = attr("text") ?: attr("title") ?: continue
                subscribed[title] = attr("xmlUrl")
            }
        }
        val podcasts = (shows.keys + subscribed.keys).distinct().map { show ->
            val eps = (shows[show] ?: emptyList<Map<String, Any?>>()).sortedByDescending { (it["date"] as? String) ?: "" }
            linkedMapOf("show" to show, "folder" to (roots(top, PODCAST_ROOTS).firstOrNull()?.let { "$it/$show" }), "subscribed" to (show in subscribed),
                "feed" to subscribed[show], "episodes" to eps, "size" to eps.sumOf { it["size"] as Long })
        }.sortedWith(compareBy(LibraryIndex.collator) { it["show"] as String })
        out.progress("list", null, 1, 4, unit = "none")
        // audiobooks: a folder of audio files, or one .m4b
        val books = LinkedHashMap<String, MutableList<CardFile>>()
        val ebooks = ArrayList<Map<String, Any?>>()
        val bookRoots = roots(top, AUDIOBOOK_ROOTS); val ebookRoots = roots(top, EBOOK_ROOTS)
        val seenEbooks = HashSet<String>()
        for (r in (bookRoots + ebookRoots).distinct()) for (f in walk(c, r, 4)) {
            val x = ext(f.path)
            if (x in AUDIO_EXT && r in bookRoots) {
                val key = if (x == "m4b") f.path else f.path.substringBeforeLast('/').let { if (it == r) f.path else it }
                books.getOrPut(key) { ArrayList() } += f
            } else if (x in EBOOK_EXT && seenEbooks.add(f.path.lowercase())) {
                val name = stem(f.path)
                val (author, title) = if (name.contains(" - ")) name.substringBefore(" - ").trim() to name.substringAfter(" - ").trim() else "" to name
                ebooks += linkedMapOf("path" to f.path, "title" to title, "author" to author, "format" to x.uppercase(), "size" to f.size, "mtime" to f.mtime)
            }
        }
        val audiobooks = books.map { (key, files) ->
            linkedMapOf("name" to (if (files.size == 1 && key == files[0].path) stem(key) else key.substringAfterLast('/')), "path" to key,
                "files" to files.size, "size" to files.sumOf { it.size }, "mtime" to files.maxOf { it.mtime })
        }.sortedWith(compareBy(LibraryIndex.collator) { it["name"] as String })
        out.progress("list", null, 2, 4, unit = "none")
        val videos = roots(top, VIDEO_ROOTS).flatMap { r -> walk(c, r, 4) }.filter { ext(it.path) in VIDEO_EXT }.map { f ->
            linkedMapOf("path" to f.path, "title" to stem(f.path), "folder" to f.path.substringBeforeLast('/'), "format" to ext(f.path).uppercase(),
                "size" to f.size, "mtime" to f.mtime)
        }.sortedWith(compareBy(LibraryIndex.collator) { it["title"] as String })
        out.progress("list", null, 4, 4, unit = "none")
        val doc = linkedMapOf("format" to 1, "device" to dev, "time" to System.currentTimeMillis() / 1000,
            "podcasts" to podcasts, "audiobooks" to audiobooks, "ebooks" to ebooks.sortedWith(compareBy(LibraryIndex.collator) { it["title"] as String }),
            "videos" to videos)
        val f = File(dir("content", dev), "content.json")
        cli.writeJson(f, doc)
        linkedMapOf("file" to f.path, "device" to dev, "podcasts" to podcasts.size, "episodes" to podcasts.sumOf { (it["episodes"] as List<*>).size },
            "audiobooks" to audiobooks.size, "ebooks" to ebooks.size, "videos" to videos.size)
    }

    private fun xmlText(s: String) = s.replace("&quot;", "\"").replace("&apos;", "'").replace("&lt;", "<").replace("&gt;", ">").replace("&amp;", "&")

    // ------------------------------------------------------------------ org-scan

    private fun indexFor(dev: String): File = a.opt("--index")?.let { File(it) } ?: File(File(File(cli.config.cache, "library"), dev), "index.json")

    private fun deviceForLocal(): String = deviceIdOpt() ?: cli.withConn(quiet = true) { c -> connId(c) }

    private fun aliasesFile(dev: String) = File(dir("organize", dev), "aliases.json")

    private fun savedAliases(dev: String): Map<String, String> = aliasesFile(dev).takeIf { it.isFile }?.let { f ->
        try { Json.obj(Json.obj(Json.parse(f.readText()))["aliases"]).mapValues { it.value as String } } catch (e: Exception) { emptyMap() }
    } ?: emptyMap()

    fun scan(): Map<String, Any?> {
        val dev = deviceForLocal()
        val idxF = indexFor(dev)
        if (!idxF.isFile) throw CliError("usage", "the HiBy's library index is missing: run lib-index first", extra = mapOf("hint" to "lib-index"))
        val threshold = (a.opt("--threshold")?.toIntOrNull() ?: 88).coerceIn(70, 100) / 100.0
        val idx = readJson(idxF)
        val tracks = Json.arr(idx["tracks"] ?: emptyList<Any?>()).mapNotNull { it as? Map<String, Any?> }.filter { it["book"] != true }
        // artist names, counted per track (album artists too)
        val counts = LinkedHashMap<String, Int>()
        for (t in tracks) {
            val ar = t["artist"] as? String ?: ""; val aa = t["albumArtist"] as? String ?: ""
            if (ar.isNotEmpty()) counts[ar] = (counts[ar] ?: 0) + 1
            if (aa.isNotEmpty() && aa != ar) counts.putIfAbsent(aa, 0)
        }
        val aliases = savedAliases(dev)
        val groups = ArtistNames.groups(counts.map { ArtistName(it.key, it.value) }, threshold)
        // albums whose songs have no cover at all (one entry per folder)
        val albums = LinkedHashMap<String, MutableList<Map<String, Any?>>>()
        for (t in tracks) {
            val p = t["path"] as? String ?: continue
            albums.getOrPut(p.substringBeforeLast('/', "")) { ArrayList() } += t
        }
        val covers = albums.filter { (folder, list) -> folder.isNotEmpty() && list.none { it["art"] == true } }.map { (folder, list) ->
            val first = list.first()
            linkedMapOf("key" to sha1(folder), "folder" to folder, "album" to (first["album"] as? String ?: ""),
                "artist" to ((first["albumArtist"] as? String)?.ifEmpty { null } ?: first["artist"] as? String ?: ""), "tracks" to list.size, "sample" to first["path"])
        }.sortedWith(compareBy(LibraryIndex.collator) { (it["artist"] as String) + "\u0000" + it["album"] })
        val lyrics = tracks.filter { it["lrc"] != true }.mapNotNull { t ->
            val p = t["path"] as? String ?: return@mapNotNull null
            linkedMapOf("key" to sha1(p), "path" to p, "title" to (t["title"] as? String ?: stem(p)), "artist" to (t["artist"] as? String ?: ""),
                "album" to (t["album"] as? String ?: ""), "duration" to ((t["duration"] as? Number)?.toLong() ?: 0L))
        }.sortedWith(compareBy(LibraryIndex.collator) { (it["artist"] as String) + "\u0000" + it["album"] + "\u0000" + it["title"] })
        val doc = linkedMapOf("format" to 1, "device" to dev, "time" to System.currentTimeMillis() / 1000, "revision" to idx["revision"],
            "threshold" to Math.round(threshold * 100), "artists" to groups.map { it.toMap() }, "aliases" to aliases,
            "covers" to covers, "lyrics" to lyrics, "tracks" to tracks.size)
        val f = File(dir("organize", dev), "scan.json")
        cli.writeJson(f, doc)
        return linkedMapOf("file" to f.path, "device" to dev, "artist_groups" to groups.size,
            "artist_variants" to groups.sumOf { it.variants.size }, "covers_missing" to covers.size, "lyrics_missing" to lyrics.size,
            "aliases" to aliases.size, "tracks" to tracks.size)
    }

    // ------------------------------------------------------------------ org-fetch

    private fun http(): MetaHttp = if (cli.env["BYOS_META_OFFLINE"] == "1") MetaHttp { _, _ -> null } else MetaHttp.system()

    fun fetch(): Map<String, Any?> {
        val kind = a.opt("--kind") ?: throw CliError("usage", "org-fetch needs --kind covers or lyrics")
        if (kind != "covers" && kind != "lyrics") throw CliError("usage", "--kind is covers or lyrics")
        val dev = deviceForLocal()
        val scanF = File(dir("organize", dev), "scan.json")
        if (!scanF.isFile) throw CliError("usage", "run org-scan first", extra = mapOf("hint" to "org-scan"))
        val scan = readJson(scanF)
        val keys = a.opt("--items")?.let { f -> Json.arr(Json.parse(File(f).readText())).map { it.toString() } }
        val max = (a.opt("--max")?.toIntOrNull() ?: MAX_FETCH).coerceIn(1, MAX_FETCH)
        val all = Json.arr(scan[kind] ?: emptyList<Any?>()).mapNotNull { it as? Map<String, Any?> }
        val items = (if (keys == null) all else all.filter { it["key"] in keys }).take(max)
        val look = MetaLookup(http())
        val foundDir = dir("organize", dev, "found", kind)
        val foundF = File(dir("organize", dev), "found-$kind.json")
        val found = LinkedHashMap<String, Any?>(foundF.takeIf { it.isFile }?.let { try { Json.obj(Json.parse(it.readText())) } catch (e: Exception) { null } } ?: emptyMap())
        var ok = 0; var none = 0
        for ((i, it) in items.withIndex()) {
            cli.checkCancel()
            val key = it["key"] as String
            out.progress("fetch_$kind", (it["folder"] ?: it["path"]) as String?, i.toLong(), items.size.toLong(), unit = "items")
            val entry: Map<String, Any?> = if (kind == "covers") {
                val c = look.cover(it["artist"] as String, it["album"] as String)
                if (c == null) linkedMapOf("key" to key, "status" to "not_found")
                else {
                    File(foundDir, "$key.jpg").writeBytes(c.bytes)
                    linkedMapOf("key" to key, "status" to "found", "source" to c.source, "size" to c.bytes.size, "png" to (c.bytes[0] == 0x89.toByte()))
                }
            } else {
                val l = look.lyrics(it["artist"] as String, it["title"] as String, it["album"] as String, (it["duration"] as? Number)?.toLong() ?: 0L)
                if (l == null) linkedMapOf("key" to key, "status" to "not_found")
                else {
                    val text = MetaLookup.lrcText(l, it["artist"] as String, it["title"] as String, it["album"] as String)
                    File(foundDir, "$key.lrc").writeText(text)
                    linkedMapOf("key" to key, "status" to "found", "source" to l.source, "synced" to l.isSynced,
                        "preview" to (l.synced ?: l.plain ?: "").lines().map { s -> s.replace(Regex("^\\[[0-9:.]+\\]"), "").trim() }.filter { s -> s.isNotEmpty() }.take(3).joinToString(" / "))
                }
            }
            if (entry["status"] == "found") ok++ else none++
            found[key] = entry
            out.event("entry", linkedMapOf("kind" to kind) + entry)
        }
        out.progress("fetch_$kind", null, items.size.toLong(), items.size.toLong(), unit = "items")
        cli.writeJson(foundF, found)
        return linkedMapOf("kind" to kind, "device" to dev, "asked" to items.size, "found" to ok, "not_found" to none, "file" to foundF.path)
    }

    // ------------------------------------------------------------------ org-apply

    private fun putBytes(c: Conn, path: String, data: ByteArray) {
        val sha = MessageDigest.getInstance("SHA-256").digest(data)
        c.session.mkdir(path.substringBeforeLast('/'), parents = true)
        c.session.put(path, data.size.toLong(), sha, Btp.MODE_REPLACE, System.currentTimeMillis() / 1000, Btp.NS_SD, { cli.cancelled.get() }, null) { off ->
            ByteArrayInputStream(data, off.toInt(), data.size - off.toInt())
        }
    }

    fun apply(): Map<String, Any?> {
        val planF = File(a.opt("--plan") ?: throw CliError("usage", "org-apply needs --plan FILE"))
        val plan = readJson(planF)
        val chosenAliases = (plan["aliases"] as? Map<*, *>)?.entries?.associate { (k, v) -> k.toString() to v.toString() } ?: emptyMap()
        for ((k, v) in chosenAliases) if (k.isBlank() || v.isBlank() || k.length > 300 || v.length > 300) throw CliError("usage", "aliases: names of 1 to 300 characters")
        val coverKeys = (plan["covers"] as? List<*>)?.map { it.toString() } ?: emptyList()
        val lyricKeys = (plan["lyrics"] as? List<*>)?.map { it.toString() } ?: emptyList()
        val rebuild = plan["rebuild"] != false && !a.has("--no-rebuild")
        return cli.withConn { c ->
            val dev = connId(c)
            deviceIdOpt()?.let { if (it != dev) throw CliError("usage", "this plan is for another HiBy ($it); this one is $dev") }
            val scanF = File(dir("organize", dev), "scan.json")
            val scan = if (scanF.isFile) readJson(scanF) else emptyMap()
            fun items(kind: String) = Json.arr(scan[kind] ?: emptyList<Any?>()).mapNotNull { it as? Map<String, Any?> }.associateBy { it["key"] as String }
            val coverItems = items("covers"); val lyricItems = items("lyrics")
            val covers = LinkedHashMap<String, String>()
            val lyrics = LinkedHashMap<String, String>()
            val failures = ArrayList<Map<String, Any?>>()
            val total = (coverKeys.size + lyricKeys.size).toLong()
            var done = 0L
            var lyricsKept = 0
            for (k in coverKeys) {
                cli.checkCancel()
                val it = coverItems[k] ?: continue
                val f = File(dir("organize", dev, "found", "covers"), "$k.jpg")
                val folder = it["folder"] as String
                out.progress("put_sidecars", folder, done++, total, unit = "items")
                if (!f.isFile) { failures += linkedMapOf("key" to k, "path" to folder, "reason" to "not_fetched"); continue }
                val bytes = f.readBytes()
                val name = if (bytes[0] == 0x89.toByte()) "cover.png" else "cover.jpg"
                try {
                    val existing = c.session.statOrNull("$folder/$name")
                    if (existing == null) putBytes(c, "$folder/$name", bytes)
                    covers[folder] = "$folder/$name"
                } catch (e: BtpException) { failures += linkedMapOf("key" to k, "path" to folder, "reason" to (e.codeName ?: e.message)) }
            }
            for (k in lyricKeys) {
                cli.checkCancel()
                val it = lyricItems[k] ?: continue
                val f = File(dir("organize", dev, "found", "lyrics"), "$k.lrc")
                val track = it["path"] as String
                out.progress("put_sidecars", track, done++, total, unit = "items")
                if (!f.isFile) { failures += linkedMapOf("key" to k, "path" to track, "reason" to "not_fetched"); continue }
                val lrc = track.substringBeforeLast('.') + ".lrc"
                // a .lrc already next to the song (the Music app's, the user's) is kept: only the database learns it.
                // The scan reads the library database, which may not know that file (seen on the device 16-12).
                try {
                    if (c.session.statOrNull(lrc) == null) putBytes(c, lrc, f.readBytes()) else lyricsKept++
                    lyrics[track] = lrc
                } catch (e: BtpException) {
                    failures += linkedMapOf("key" to k, "path" to track, "reason" to (e.codeName ?: e.message))
                }
            }
            out.progress("put_sidecars", null, total, total, unit = "items")
            // the renames are kept: every later rebuild (and sync --then rebuild) applies them again
            val aliases = ArtistNames.aliases(savedAliases(dev) + chosenAliases)
            cli.writeJson(aliasesFile(dev), linkedMapOf("format" to 1, "aliases" to aliases, "time" to System.currentTimeMillis() / 1000))
            val res = linkedMapOf<String, Any?>("device" to dev, "covers_put" to covers.size, "lyrics_put" to lyrics.size - lyricsKept, "lyrics_kept" to lyricsKept,
                "aliases" to aliases.size, "failures" to failures)
            if (!rebuild) return@withConn res + ("staged" to false)
            // 1. a fresh snapshot, kept as the backup of the library as it was
            val backups = dir("organize", dev, "backup")
            val stamp = java.time.LocalDateTime.now().toString().replace(':', '-').substringBefore('.')
            val snap = File(backups, "usrlocal_media-$stamp.db")
            val baseSha = pull(c, snap)
            backups.listFiles { f -> f.name.endsWith(".db") }?.sortedByDescending { it.name }?.drop(KEEP_BACKUPS)?.forEach { it.delete() }
            // 2. the regenerated database
            val newDb = File(dir("organize", dev), "new.db")
            val rep = LibraryRefresh.refresh(snap, newDb, LibraryEdits(aliases, covers, lyrics), object : LibraryListener {
                override fun progress(op: String, done: Int, total: Int, path: String?) = out.progress(op, path, done.toLong(), total.toLong(), unit = "items")
            })
            // 3. staged on the HiBy against the snapshot's revision
            val sha = cli.sha256File(newDb, "hash", "staged.db")
            val t0 = System.currentTimeMillis()
            c.session.put("staged.db", newDb.length(), sha, Btp.MODE_REPLACE, 0, Btp.NS_DB, { cli.cancelled.get() },
                { d, t -> out.progress("put", "staged.db", d, t, cli.rate(d, t0)) }) { off -> FileInputStream(newDb).also { it.channel.position(off) } }
            out.progress("db_stage", "staged.db", 0, 0, unit = "none")
            val st = try { c.session.dbStage(DeviceRecord.hex(baseSha), false) } catch (e: BtpException) {
                if (e.remote && e.code == Btp.E_DB_STALE) throw CliError("remote", "The library changed on the HiBy meanwhile (a scan?); try again when it is done", e.code, e.codeName)
                if (e.remote && e.code == Btp.E_NO_SPACE) throw CliError("remote", "Not enough space on the HiBy for the new library", e.code, e.codeName)
                throw e
            }
            // 4. the app's index shows the result at once
            val idx = LibraryIndex.fromSnapshot(newDb, cli.hex(sha))
            cli.writeJson(File(dir("library", dev), "index.json"), idx.toMap())
            res + linkedMapOf("staged" to (st.staged == 1), "sha256" to cli.hex(sha), "backup" to snap.path, "refresh" to rep.toMap(),
                "restart_needed" to true, "message" to "Restart the HiBy to use the new library")
        }
    }

    /** DB_SNAPSHOT into [dst]; returns its SHA-256 (hex), the base revision for DB_STAGE. */
    private fun pull(c: Conn, dst: File): String {
        val part = File(dst.path + ".byos-part")
        part.delete()
        val md = MessageDigest.getInstance("SHA-256")
        val t0 = System.currentTimeMillis()
        var f: RandomAccessFile? = null
        out.progress("db_pull", null, 0, 0, unit = "none")
        val res = try {
            c.session.dbSnapshot({ cli.cancelled.get() }, { d, t -> out.progress("db_pull", null, d, t, cli.rate(d, t0)) }) {
                val raf = RandomAccessFile(part, "rw"); f = raf
                DataSink { b, o, n -> raf.write(b, o, n); md.update(b, o, n) }
            }
        } finally { f?.close() }
        if (!md.digest().contentEquals(res.sha256)) { part.delete(); throw CliError("verify", "the snapshot did not arrive intact") }
        Files.move(part.toPath(), dst.toPath(), StandardCopyOption.REPLACE_EXISTING)
        return cli.hex(res.sha256)
    }
}
