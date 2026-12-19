package org.hibyos.install.core.meta

import org.hibyos.install.core.Json
import org.hibyos.install.core.companion.Matcher
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URI
import java.net.URLEncoder

/** One HTTP answer. */
class HttpReply(val status: Int, val body: ByteArray, val type: String? = null) {
    val text: String get() = body.toString(Charsets.UTF_8)
}

/** GET with headers; null when the network failed. Replaced in tests. */
fun interface MetaHttp {
    fun get(url: String, headers: Map<String, String>): HttpReply?

    companion object {
        /** HttpURLConnection, 10 s timeouts, at most [maxBytes] read. */
        fun system(maxBytes: Int = 8 shl 20) = MetaHttp { url, headers ->
            try {
                val c = URI(url).toURL().openConnection() as HttpURLConnection
                c.connectTimeout = 10000; c.readTimeout = 15000; c.instanceFollowRedirects = true
                for ((k, v) in headers) c.setRequestProperty(k, v)
                val code = c.responseCode
                val s = if (code in 200..299) c.inputStream else c.errorStream
                val out = ByteArrayOutputStream()
                s?.use { input ->
                    val b = ByteArray(1 shl 16)
                    while (true) { val n = input.read(b); if (n < 0) break; out.write(b, 0, n); if (out.size() > maxBytes) throw IOException("answer too large") }
                }
                HttpReply(code, out.toByteArray(), c.contentType)
            } catch (e: IOException) {
                null
            } catch (e: IllegalArgumentException) {
                null
            }
        }
    }
}

class FoundLyrics(val synced: String?, val plain: String?, val source: String) {
    val isSynced get() = !synced.isNullOrBlank()
}

class FoundCover(val bytes: ByteArray, val source: String, val url: String)

/**
 * Covers and lyrics from public services, for the organizer (owner decision of 12 Nov 2026:
 * MusicBrainz, Cover Art Archive and LRCLIB approved, opt-in and rate-limited; the iTunes Search
 * API is the first cover source because it answers in one request). Every request carries
 * [USER_AGENT]. Nothing is sent but the artist, album, title and duration being looked up.
 *
 * - Lyrics: LRCLIB `/api/get` (exact artist, title, album, duration), then `/api/search` with the
 *   best title and artist match. Synced lyrics are preferred.
 * - Covers: iTunes Search (entity album, best artist and album match at least [MIN_MATCH]),
 *   600x600; then MusicBrainz release search (score >= 90) and the Cover Art Archive's 500 px
 *   front. Only JPEG and PNG are accepted.
 */
class MetaLookup(private val http: MetaHttp = MetaHttp.system(), private val sleep: (Long) -> Unit = { Thread.sleep(it) },
                 private val clock: () -> Long = System::currentTimeMillis) {
    companion object {
        const val USER_AGENT = "ByOS/1.2 (https://github.com/Grohle/hibyos)"
        const val MIN_MATCH = 0.80
        /** MusicBrainz allows one request per second. */
        const val MB_GAP_MS = 1100L

        private fun q(s: String) = URLEncoder.encode(s, "UTF-8")

        fun lrclibGetUrl(artist: String, title: String, album: String, durationS: Long): String =
            "https://lrclib.net/api/get?artist_name=${q(artist)}&track_name=${q(title)}" +
                (if (album.isNotEmpty()) "&album_name=${q(album)}" else "") + (if (durationS > 0) "&duration=$durationS" else "")

        fun lrclibSearchUrl(artist: String, title: String): String = "https://lrclib.net/api/search?track_name=${q(title)}&artist_name=${q(artist)}"

        fun itunesUrl(artist: String, album: String): String =
            "https://itunes.apple.com/search?term=${q("$artist $album")}&entity=album&limit=10"

        fun mbUrl(artist: String, album: String): String {
            fun lucene(s: String) = s.replace(Regex("""([+\-!(){}\[\]^"~*?:\\/]|&&|\|\|)"""), "\\\\$1")
            return "https://musicbrainz.org/ws/2/release/?query=${q("release:\"${lucene(album)}\" AND artist:\"${lucene(artist)}\"")}&fmt=json&limit=5"
        }

        fun caaUrl(releaseId: String) = "https://coverartarchive.org/release/$releaseId/front-500"

        fun isImage(b: ByteArray) = (b.size > 8 && b[0] == 0xff.toByte() && b[1] == 0xd8.toByte()) ||
            (b.size > 8 && b[0] == 0x89.toByte() && b[1] == 'P'.code.toByte() && b[2] == 'N'.code.toByte() && b[3] == 'G'.code.toByte())

        private fun sim(a: String, b: String) = Matcher.sim(Matcher.normTitle(a), Matcher.normTitle(b))
        private fun simArtist(a: String, b: String) = Matcher.sim(Matcher.normArtist(a), Matcher.normArtist(b))

        /** One LRCLIB record (an object of /api/get or of the /api/search array). */
        fun lyricsOf(m: Map<String, Any?>): FoundLyrics? {
            if (m["instrumental"] == true) return null
            val synced = (m["syncedLyrics"] as? String)?.takeIf { it.isNotBlank() }
            val plain = (m["plainLyrics"] as? String)?.takeIf { it.isNotBlank() }
            if (synced == null && plain == null) return null
            return FoundLyrics(synced, plain, "lrclib")
        }

        /** The .lrc text to write next to the track: synced as it is; plain lines without times. */
        fun lrcText(l: FoundLyrics, artist: String, title: String, album: String): String {
            val head = buildString {
                if (artist.isNotEmpty()) append("[ar:$artist]\n")
                if (title.isNotEmpty()) append("[ti:$title]\n")
                if (album.isNotEmpty()) append("[al:$album]\n")
                append("[by:ByOS · LRCLIB]\n")
            }
            val body = (l.synced ?: l.plain ?: "").replace("\r\n", "\n").trimEnd()
            return head + body + "\n"
        }

        /** The best iTunes album for [artist] - [album]: its artwork at 600 px, or null. */
        fun itunesArt(json: String, artist: String, album: String): String? {
            val res = try { Json.arr(Json.obj(Json.parse(json))["results"] ?: return null) } catch (e: Exception) { return null }
            return res.mapNotNull { it as? Map<String, Any?> }.mapNotNull { r ->
                val a = r["artistName"] as? String ?: return@mapNotNull null
                val c = r["collectionName"] as? String ?: return@mapNotNull null
                val art = r["artworkUrl100"] as? String ?: return@mapNotNull null
                val s = 0.4 * simArtist(a, artist) + 0.6 * sim(c, album)
                if (simArtist(a, artist) < MIN_MATCH || sim(c, album) < MIN_MATCH) null else s to art.replace("100x100bb", "600x600bb")
            }.maxByOrNull { it.first }?.second
        }

        /** MusicBrainz release ids with a score of at least 90, best first. */
        fun mbReleases(json: String): List<String> = try {
            Json.arr(Json.obj(Json.parse(json))["releases"] ?: emptyList<Any?>()).mapNotNull { it as? Map<String, Any?> }
                .filter { ((it["score"] as? Number)?.toInt() ?: 0) >= 90 }.mapNotNull { it["id"] as? String }
        } catch (e: Exception) { emptyList() }
    }

    private val headers = mapOf("User-Agent" to USER_AGENT, "Accept" to "application/json")
    private var lastMb = 0L

    fun lyrics(artist: String, title: String, album: String, durationMs: Long): FoundLyrics? {
        if (artist.isBlank() || title.isBlank()) return null
        http.get(lrclibGetUrl(artist, title, album, (durationMs + 500) / 1000), headers)?.let { r ->
            if (r.status == 200) try { lyricsOf(Json.obj(Json.parse(r.text)))?.let { return it } } catch (e: Exception) { }
        }
        val r = http.get(lrclibSearchUrl(artist, title), headers) ?: return null
        if (r.status != 200) return null
        val list = try { Json.arr(Json.parse(r.text)).mapNotNull { it as? Map<String, Any?> } } catch (e: Exception) { return null }
        return list.mapNotNull { m ->
            val t = m["trackName"] as? String ?: return@mapNotNull null
            val a = m["artistName"] as? String ?: return@mapNotNull null
            val d = ((m["duration"] as? Number)?.toDouble() ?: 0.0) * 1000
            if (sim(t, title) < MIN_MATCH || simArtist(a, artist) < MIN_MATCH) return@mapNotNull null
            if (durationMs > 0 && d > 0 && kotlin.math.abs(d - durationMs) > 8000) return@mapNotNull null
            val l = lyricsOf(m) ?: return@mapNotNull null
            (sim(t, title) + simArtist(a, artist) + if (l.isSynced) 0.5 else 0.0) to l
        }.maxByOrNull { it.first }?.second
    }

    fun cover(artist: String, album: String): FoundCover? {
        if (album.isBlank()) return null
        http.get(itunesUrl(artist, album), headers)?.takeIf { it.status == 200 }?.let { r ->
            itunesArt(r.text, artist, album)?.let { url ->
                http.get(url, mapOf("User-Agent" to USER_AGENT))?.takeIf { it.status == 200 && isImage(it.body) }?.let { return FoundCover(it.body, "itunes", url) }
            }
        }
        if (artist.isBlank()) return null
        val wait = lastMb + MB_GAP_MS - clock()
        if (wait > 0) sleep(wait)
        lastMb = clock()
        val r = http.get(mbUrl(artist, album), headers)?.takeIf { it.status == 200 } ?: return null
        for (id in mbReleases(r.text).take(2)) {
            val url = caaUrl(id)
            http.get(url, mapOf("User-Agent" to USER_AGENT))?.takeIf { it.status == 200 && isImage(it.body) }?.let { return FoundCover(it.body, "coverartarchive", url) }
        }
        return null
    }
}
