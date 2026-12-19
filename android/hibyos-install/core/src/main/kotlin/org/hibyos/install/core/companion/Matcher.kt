package org.hibyos.install.core.companion

import org.hibyos.install.core.library.M3uWriter
import java.text.Normalizer

/**
 * Matches Spotify tracks to the songs on the HiBy (docs/COMPANION_SYNC.md §4.3). Every match has a
 * visible score, 0–100 %.
 *
 * 1. A remembered decision (the user accepted or rejected this pair before) wins: 100 % or missing.
 * 2. ISRC: equal ISRC (when the library has it) is 100 %.
 * 3. Otherwise title 55 %, artists 30 %, album 5 %, duration 10 %. Text is normalized: width
 *    (CJK full-width), case, accents, punctuation, "feat./ft./with", version notes ("Remastered
 *    2011", "Radio Edit", "(Deluxe)"...), leading track numbers, "The ", "&"/"and"/"y"/"et".
 *    Similarity is the best of token-set Jaccard, Levenshtein ratio and Jaro-Winkler. Duration
 *    within ±3 s scores full, ±10 s part. A version keyword (live, remix, instrumental,
 *    karaoke...) on one side only costs 15 points and is never above 89 %.
 * 4. ≥ 90 % (and duration within 10 s or unknown): matched. 60–89 %: suggested ("uncertain"; the
 *    best 3 candidates with their own %). Below 60 %: missing.
 */
class LibTrack(val path: String, val title: String, val artist: String, val albumArtist: String, val album: String,
               val durationMs: Long, val isrc: String? = null)

class MatchResult(val track: SpotifyTrack, val status: String, val path: String?, val score: Double, val candidates: List<Pair<LibTrack, Double>>,
                  val remembered: Boolean = false) {
    val pct: Int get() = Math.round(score * 100).toInt().coerceIn(0, 100)
    fun toMap(): Map<String, Any?> = linkedMapOf("track" to track.toMap(), "status" to status, "path" to path, "score" to Math.round(score * 100) / 100.0,
        "pct" to pct, "remembered" to remembered,
        "candidates" to candidates.map { (t, s) -> linkedMapOf("path" to t.path, "title" to t.title, "artist" to t.artist.ifEmpty { t.albumArtist },
            "album" to t.album, "duration" to t.durationMs, "score" to Math.round(s * 100) / 100.0, "pct" to Math.round(s * 100).toInt()) })
}

class Matcher(private val lib: List<LibTrack>, private val memory: Map<String, String> = emptyMap()) {
    companion object {
        const val SURE = 0.90
        const val MAYBE = 0.60
        const val DUR_FULL = 3000L
        const val DUR_AUTO = 10000L
        private val VERSION_WORDS = Regex("""\b(remaster(ed)?|\d{4} remaster(ed)?|remastered \d{4}|radio edit|single version|album version|mono|stereo|deluxe( edition| version)?|bonus track|expanded( edition)?|anniversary( edition)?|original mix|edit|version|explicit|clean|from .+ soundtrack)\b""")
        private val MARKERS = listOf("live", "acoustic", "remix", "instrumental", "demo", "karaoke", "unplugged", "orchestral", "sped up", "slowed", "cover")

        fun fold(s: String): String = Normalizer.normalize(Normalizer.normalize(s, Normalizer.Form.NFKC), Normalizer.Form.NFKD)
            .replace(Regex("\\p{M}+"), "").lowercase().replace('’', '\'').replace("&", " and ")

        /** The title without track number, featuring parts and version notes (keeps markers like "live"). */
        fun normTitle(s: String): String {
            var t = fold(s)
            t = t.replace(Regex("""^\s*\d{1,3}\s*[-.)]\s+"""), "")
            t = t.replace(Regex("""[(\[]\s*(feat\.?|ft\.?|featuring|with|con|avec)\s[^)\]]*[)\]]"""), " ")
            t = t.replace(Regex("""\s-\s*(feat\.?|ft\.?|featuring)\s.*$"""), " ")
            t = t.replace(Regex("""\s(feat\.?|ft\.?|featuring)\s.*$"""), " ")
            t = t.replace(Regex("""[(\[]([^)\]]*)[)\]]""")) { m -> if (MARKERS.any { m.groupValues[1].contains(it) }) " " + m.groupValues[1] + " " else if (VERSION_WORDS.containsMatchIn(m.groupValues[1])) " " else " " + m.groupValues[1] + " " }
            t = t.replace(Regex("""\s-\s(.*)$""")) { m -> if (MARKERS.any { m.groupValues[1].contains(it) }) " " + m.groupValues[1] else if (VERSION_WORDS.containsMatchIn(m.groupValues[1])) "" else " " + m.groupValues[1] }
            return clean(t)
        }
        fun normArtist(s: String): String = clean(fold(s).replace(Regex("""\b(feat\.?|ft\.?|featuring)\b.*$"""), " ").replace(Regex("^\\s*the\\s"), ""))
        fun normAlbum(s: String): String = normTitle(s)
        private fun clean(s: String) = s.replace(Regex("""\b(and|y|et|und|e)\b"""), " ").replace(Regex("[^\\p{L}\\p{N} ]+"), " ").replace(Regex("\\s+"), " ").trim()
        fun markers(s: String): Set<String> { val f = fold(s); return MARKERS.filter { Regex("\\b$it\\b").containsMatchIn(f) }.toSet() }

        /** Similarity 0..1: the best of token-set Jaccard, Levenshtein ratio and Jaro-Winkler. */
        fun sim(a: String, b: String): Double {
            if (a.isEmpty() || b.isEmpty()) return 0.0
            if (a == b) return 1.0
            val ta = a.split(' ').toSet(); val tb = b.split(' ').toSet()
            val j = ta.intersect(tb).size.toDouble() / ta.union(tb).size
            val l = 1.0 - lev(a, b).toDouble() / maxOf(a.length, b.length)
            val jw = if (minOf(a.length, b.length) >= 4) jaroWinkler(a, b) * 0.97 else 0.0     // a little below an exact token match
            return maxOf(j, l, jw)
        }
        private fun lev(a: String, b: String): Int {
            if (a.length > 120 || b.length > 120) return maxOf(a.length, b.length) - minOf(a.length, b.length) + 1
            var prev = IntArray(b.length + 1) { it }; var cur = IntArray(b.length + 1)
            for (i in 1..a.length) {
                cur[0] = i
                for (k in 1..b.length) cur[k] = minOf(prev[k] + 1, cur[k - 1] + 1, prev[k - 1] + if (a[i - 1] == b[k - 1]) 0 else 1)
                val t = prev; prev = cur; cur = t
            }
            return prev[b.length]
        }
        fun jaroWinkler(a: String, b: String): Double {
            val w = maxOf(a.length, b.length) / 2 - 1
            val ma = BooleanArray(a.length); val mb = BooleanArray(b.length)
            var m = 0
            for (i in a.indices) for (k in maxOf(0, i - w)..minOf(b.length - 1, i + w)) if (!mb[k] && a[i] == b[k]) { ma[i] = true; mb[k] = true; m++; break }
            if (m == 0) return 0.0
            var tr = 0; var k = 0
            for (i in a.indices) if (ma[i]) { while (!mb[k]) k++; if (a[i] != b[k]) tr++; k++ }
            val jaro = (m.toDouble() / a.length + m.toDouble() / b.length + (m - tr / 2.0) / m) / 3
            var p = 0; while (p < minOf(4, a.length, b.length) && a[p] == b[p]) p++
            return jaro + p * 0.1 * (1 - jaro)
        }

        /** The key a remembered decision is kept under: ISRC, else the Spotify id, else title|artist. */
        fun memoryKey(t: SpotifyTrack): String = t.isrc?.let { "isrc:$it" } ?: t.id?.let { "sp:$it" }
            ?: "t:${normTitle(t.name)}|${normArtist(t.artists.firstOrNull() ?: "")}"
    }

    private class Prep(val t: LibTrack, val title: String, val artists: List<String>, val album: String, val marks: Set<String>)
    private val prep = lib.map { Prep(it, normTitle(it.title.ifEmpty { it.path.substringAfterLast('/').substringBeforeLast('.') }),
        listOf(normArtist(it.artist), normArtist(it.albumArtist)).filter { it.isNotEmpty() }.distinct(), normAlbum(it.album), markers(it.title)) }
    private val byIsrc = lib.filter { !it.isrc.isNullOrBlank() }.associateBy { it.isrc!!.uppercase() }
    private val byPath = lib.associateBy { it.path.lowercase() }
    private val words = HashMap<String, MutableList<Int>>().also { m ->
        prep.forEachIndexed { i, p -> for (w in p.title.split(' ').filter { it.length >= 2 }.toSet()) m.getOrPut(w) { ArrayList() } += i }
    }

    fun score(s: SpotifyTrack, i: Int): Double {
        val p = prep[i]
        val ts = sim(normTitle(s.name), p.title)
        val sa = s.artists.map(::normArtist).filter { it.isNotEmpty() }
        val asim = if (sa.isEmpty() || p.artists.isEmpty()) 0.5 else sa.maxOf { x -> p.artists.maxOf { y ->
            maxOf(sim(x, y), y.split(Regex("\\s*[,;/]\\s*")).maxOf { sim(x, it) }, if (y.contains(x) || x.contains(y)) 0.9 else 0.0) } }
        val al = normAlbum(s.album)
        val alsim = if (al.isEmpty() || p.album.isEmpty()) 0.5 else sim(al, p.album)
        val d = if (s.durationMs > 0 && p.t.durationMs > 0) kotlin.math.abs(s.durationMs - p.t.durationMs) else -1L
        val dsim = when { d < 0 -> 0.5; d <= DUR_FULL -> 1.0; d <= DUR_AUTO -> 0.6; d <= 30000 -> 0.2; else -> 0.0 }
        var sc = 0.55 * ts + 0.30 * asim + 0.05 * alsim + 0.10 * dsim
        if (markers(s.name) != p.marks) sc = minOf(sc - 0.15, SURE - 0.01)
        return sc.coerceIn(0.0, 1.0)
    }

    fun match(s: SpotifyTrack): MatchResult {
        memory[memoryKey(s)]?.let { r ->
            if (r == "skip") return MatchResult(s, "missing", null, 0.0, emptyList(), remembered = true)
            byPath[r.lowercase()]?.let { return MatchResult(s, "matched", it.path, 1.0, emptyList(), remembered = true) }
        }
        s.isrc?.let { byIsrc[it] }?.let { return MatchResult(s, "matched", it.path, 1.0, emptyList()) }
        val st = normTitle(s.name)
        val cand = LinkedHashSet<Int>()
        for (w in st.split(' ').filter { it.length >= 2 }) words[w]?.let { cand.addAll(it) }
        if (cand.isEmpty() && st.isNotEmpty()) prep.indices.filter { prep[it].title.contains(st) || st.contains(prep[it].title) }.forEach { cand += it }
        val scored = cand.map { it to score(s, it) }.sortedByDescending { it.second }.take(3)
        val best = scored.firstOrNull()
        val dOk = best != null && (s.durationMs <= 0 || prep[best.first].t.durationMs <= 0 || kotlin.math.abs(s.durationMs - prep[best.first].t.durationMs) <= DUR_AUTO)
        val status = when {
            best == null -> "missing"
            best.second >= SURE && dOk -> "matched"
            best.second >= MAYBE -> "uncertain"
            else -> "missing"
        }
        return MatchResult(s, status, if (status == "matched") prep[best!!.first].t.path else null, best?.second ?: 0.0,
            if (status == "matched") emptyList() else scored.filter { it.second >= 0.45 }.map { prep[it.first].t to it.second })
    }

    fun matchAll(tracks: List<SpotifyTrack>): List<MatchResult> = tracks.map(::match)
}

/** What the import writes: the paths in Spotify's order (chosen ones for the suggested), the exports and the missing list. */
object PlaylistImport {
    /** [choices]: Spotify track key ("id" or "pos:N") to a card path, or "skip". */
    fun paths(results: List<MatchResult>, choices: Map<String, String>): List<String> = results.mapNotNull { chosen(it, choices) }.distinctBy { it.lowercase() }

    fun key(t: SpotifyTrack) = t.id ?: "pos:${t.position}"

    /** The card file a result ends on after the user's choices, or null (missing / skipped / not decided). */
    fun chosen(r: MatchResult, choices: Map<String, String>): String? = when (val c = choices[key(r.track)]) {
        "skip" -> null
        null -> if (r.status == "matched") r.path else null
        else -> c
    }

    /** The decisions to remember (memory key -> path or "skip") from this import's choices. */
    fun memoryUpdates(results: List<MatchResult>, choices: Map<String, String>): Map<String, String> =
        results.mapNotNull { r -> choices[key(r.track)]?.let { Matcher.memoryKey(r.track) to it } }.toMap()

    /** "missing" (not on the HiBy), "present" (on it), "all". */
    enum class Which { MISSING, PRESENT, ALL }

    /**
     * The playlist as .m3u8 for the card: present songs as paths relative to [playlistPath]'s
     * folder (M3uWriter rules); with ALL or MISSING the missing ones are `#EXTINF` comment lines
     * (players skip them, a person can read them).
     */
    fun exportM3u8(results: List<MatchResult>, choices: Map<String, String>, which: Which, playlistPath: String = M3uWriter.pathFor("export")): String {
        val sb = StringBuilder("#EXTM3U\r\n")
        for (r in results) {
            val p = chosen(r, choices)
            val t = r.track
            val info = "#EXTINF:${if (t.durationMs > 0) t.durationMs / 1000 else -1},${t.artists.joinToString(", ")} - ${t.name}"
            if (p != null && which != Which.MISSING) {
                val rel = M3uWriter.write(playlistPath, listOf(p)).lines()[1]
                sb.append(info).append("\r\n").append(rel).append("\r\n")
            } else if (p == null && which != Which.PRESENT) sb.append(info).append(" [not on the HiBy]\r\n")
        }
        return sb.toString()
    }

    /** CSV (UTF-8 with BOM, header): title, artist, album, duration, ISRC, Spotify URL, status, match %, matched file. */
    fun exportCsv(results: List<MatchResult>, choices: Map<String, String>, which: Which): String {
        val sb = StringBuilder("\uFEFFposition,title,artist,album,duration,isrc,spotify,status,match,file\r\n")
        for (r in results) {
            val p = chosen(r, choices)
            if (which == Which.MISSING && p != null || which == Which.PRESENT && p == null) continue
            val t = r.track
            val st = when { p != null -> "on_hiby"; choices[key(t)] == "skip" -> "skipped"; r.status == "uncertain" -> "suggested"; else -> "missing" }
            sb.append(t.position + 1).append(',').append(csv(t.name)).append(',').append(csv(t.artists.joinToString(", "))).append(',')
                .append(csv(t.album)).append(',').append(fmtDur(t.durationMs)).append(',').append(t.isrc ?: "").append(',')
                .append(t.id?.let { "https://open.spotify.com/track/$it" } ?: "").append(',').append(st).append(',')
                .append(if (p != null && choices[key(t)] != null) 100 else r.pct).append(',').append(csv(p ?: "")).append("\r\n")
        }
        return sb.toString()
    }

    /** The tracks not on the HiBy, as CSV (the import's own missing list). */
    fun missingCsv(results: List<MatchResult>, choices: Map<String, String>): String = exportCsv(results, choices, Which.MISSING)

    private fun csv(s: String) = if (s.any { it == ',' || it == '"' || it == '\n' }) "\"" + s.replace("\"", "\"\"") + "\"" else s
    private fun fmtDur(ms: Long) = if (ms <= 0) "" else "%d:%02d".format(ms / 60000, ms / 1000 % 60)

    fun counts(results: List<MatchResult>, choices: Map<String, String>): Map<String, Int> {
        var m = 0; var u = 0; var x = 0
        for (r in results) {
            val c = choices[key(r.track)]
            when {
                c == "skip" -> x++
                c != null -> m++
                r.status == "matched" -> m++
                r.status == "uncertain" -> u++
                else -> x++
            }
        }
        return linkedMapOf("matched" to m, "uncertain" to u, "missing" to x, "total" to results.size)
    }
}
