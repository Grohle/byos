package org.hibyos.install.core.companion

import java.text.Normalizer

/**
 * Matches Spotify tracks to the songs on the HiBy (docs/COMPANION_SYNC.md §4.3).
 *
 * 1. ISRC: equal ISRC (when the library has it) is a match.
 * 2. Otherwise a score from the normalized title (0.55), artists (0.30), album (0.05) and duration
 *    (0.10). Normalizing lowercases, removes accents, "feat./ft./with" parts and version notes
 *    ("Remastered 2011", "Radio Edit", "Deluxe"...), and treats "&"/"and"/"y"/"et" alike.
 *    A "Live", "Acoustic", "Remix", "Instrumental" or "Demo" version on one side only is
 *    never a sure match.
 * 3. matched: score ≥ 0.86 and duration within 4 s (or unknown); uncertain: ≥ 0.6 (the best 3
 *    candidates are offered); missing: below.
 */
class LibTrack(val path: String, val title: String, val artist: String, val albumArtist: String, val album: String,
               val durationMs: Long, val isrc: String? = null)

class MatchResult(val track: SpotifyTrack, val status: String, val path: String?, val score: Double, val candidates: List<Pair<LibTrack, Double>>) {
    fun toMap(): Map<String, Any?> = linkedMapOf("track" to track.toMap(), "status" to status, "path" to path, "score" to Math.round(score * 100) / 100.0,
        "candidates" to candidates.map { (t, s) -> linkedMapOf("path" to t.path, "title" to t.title, "artist" to t.artist.ifEmpty { t.albumArtist },
            "album" to t.album, "duration" to t.durationMs, "score" to Math.round(s * 100) / 100.0) })
}

class Matcher(private val lib: List<LibTrack>) {
    companion object {
        const val SURE = 0.86
        const val MAYBE = 0.60
        const val DUR_MS = 4000L
        private val VERSION_WORDS = Regex("""\b(remaster(ed)?|\d{4} remaster(ed)?|remastered \d{4}|radio edit|single version|album version|mono|stereo|deluxe( edition)?|bonus track|expanded( edition)?|anniversary( edition)?|original mix|edit|version|from .+ soundtrack)\b""")
        private val MARKERS = listOf("live", "acoustic", "remix", "instrumental", "demo", "karaoke", "unplugged", "orchestral", "sped up", "slowed")

        fun fold(s: String): String = Normalizer.normalize(s, Normalizer.Form.NFKD).replace(Regex("\\p{M}+"), "").lowercase()
            .replace('’', '\'').replace("&", " and ")

        /** The title without featuring parts and version notes (keeps markers like "live"). */
        fun normTitle(s: String): String {
            var t = fold(s)
            t = t.replace(Regex("""[(\[]\s*(feat\.?|ft\.?|featuring|with|con|avec)\s[^)\]]*[)\]]"""), " ")
            t = t.replace(Regex("""\s-\s*(feat\.?|ft\.?|featuring)\s.*$"""), " ")
            t = t.replace(Regex("""\s(feat\.?|ft\.?|featuring)\s.*$"""), " ")
            // " - Remastered 2011", "(Radio Edit)" ...: drop the version note but keep markers
            t = t.replace(Regex("""[(\[]([^)\]]*)[)\]]""")) { m -> if (MARKERS.any { m.groupValues[1].contains(it) }) " " + m.groupValues[1] + " " else if (VERSION_WORDS.containsMatchIn(m.groupValues[1])) " " else " " + m.groupValues[1] + " " }
            t = t.replace(Regex("""\s-\s(.*)$""")) { m -> if (MARKERS.any { m.groupValues[1].contains(it) }) " " + m.groupValues[1] else if (VERSION_WORDS.containsMatchIn(m.groupValues[1])) "" else " " + m.groupValues[1] }
            return clean(t)
        }
        fun normArtist(s: String): String = clean(fold(s).replace(Regex("""\b(feat\.?|ft\.?|featuring)\b.*$"""), " ").replace(Regex("^the\\s"), ""))
        private fun clean(s: String) = s.replace(Regex("""\b(and|y|et|und|e)\b"""), " ").replace(Regex("[^a-z0-9 ]+"), " ").replace(Regex("\\s+"), " ").trim()
        fun markers(s: String): Set<String> { val f = fold(s); return MARKERS.filter { Regex("\\b$it\\b").containsMatchIn(f) }.toSet() }

        /** Similarity 0..1: max of token Jaccard and edit-distance ratio. */
        fun sim(a: String, b: String): Double {
            if (a.isEmpty() || b.isEmpty()) return 0.0
            if (a == b) return 1.0
            val ta = a.split(' ').toSet(); val tb = b.split(' ').toSet()
            val j = ta.intersect(tb).size.toDouble() / ta.union(tb).size
            val l = 1.0 - lev(a, b).toDouble() / maxOf(a.length, b.length)
            return maxOf(j, l)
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
    }

    private class Prep(val t: LibTrack, val title: String, val artists: List<String>, val album: String, val marks: Set<String>)
    private val prep = lib.map { Prep(it, normTitle(it.title.ifEmpty { it.path.substringAfterLast('/').substringBeforeLast('.') }),
        listOf(normArtist(it.artist), normArtist(it.albumArtist)).filter { it.isNotEmpty() }.distinct(), clean(fold(it.album)), markers(it.title)) }
    private val byIsrc = lib.filter { !it.isrc.isNullOrBlank() }.associateBy { it.isrc!!.uppercase() }
    /** Title words to library rows, so a track is only compared with plausible candidates. */
    private val words = HashMap<String, MutableList<Int>>().also { m ->
        prep.forEachIndexed { i, p -> for (w in p.title.split(' ').filter { it.length >= 2 }.toSet()) m.getOrPut(w) { ArrayList() } += i }
    }

    fun score(s: SpotifyTrack, i: Int): Double {
        val p = prep[i]
        val st = normTitle(s.name)
        val ts = sim(st, p.title)
        val sa = s.artists.map(::normArtist).filter { it.isNotEmpty() }
        val asim = if (sa.isEmpty() || p.artists.isEmpty()) 0.5 else sa.maxOf { x -> p.artists.maxOf { y ->
            // "Artist A, Artist B" in one tag: compare with each part too
            maxOf(sim(x, y), y.split(Regex("\\s*[,;/]\\s*")).maxOf { sim(x, it) }, if (y.contains(x) || x.contains(y)) 0.9 else 0.0) } }
        val al = clean(fold(s.album))
        val alsim = if (al.isEmpty() || p.album.isEmpty()) 0.5 else sim(al, p.album)
        val d = if (s.durationMs > 0 && p.t.durationMs > 0) kotlin.math.abs(s.durationMs - p.t.durationMs) else -1L
        val dsim = when { d < 0 -> 0.5; d <= 2000 -> 1.0; d <= DUR_MS -> 0.8; d <= 15000 -> 0.4; else -> 0.0 }
        var sc = 0.55 * ts + 0.30 * asim + 0.05 * alsim + 0.10 * dsim
        if (markers(s.name) != p.marks) sc = minOf(sc, SURE - 0.01)          // live vs studio: ask
        return sc
    }

    fun match(s: SpotifyTrack): MatchResult {
        s.isrc?.let { byIsrc[it] }?.let { return MatchResult(s, "matched", it.path, 1.0, emptyList()) }
        val st = normTitle(s.name)
        val cand = LinkedHashSet<Int>()
        for (w in st.split(' ').filter { it.length >= 2 }) words[w]?.let { cand.addAll(it) }
        if (cand.isEmpty() && st.isNotEmpty()) prep.indices.filter { prep[it].title.contains(st) || st.contains(prep[it].title) }.forEach { cand += it }
        val scored = cand.map { it to score(s, it) }.sortedByDescending { it.second }.take(3)
        val best = scored.firstOrNull()
        val dOk = best != null && (s.durationMs <= 0 || prep[best.first].t.durationMs <= 0 || kotlin.math.abs(s.durationMs - prep[best.first].t.durationMs) <= DUR_MS)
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

/** What the import writes: the paths in Spotify's order (chosen ones for the uncertain), and the missing list. */
object PlaylistImport {
    /** [choices]: Spotify track key ("id" or "pos:N") to a card path, or "skip". */
    fun paths(results: List<MatchResult>, choices: Map<String, String>): List<String> = results.mapNotNull { r ->
        when (val c = choices[key(r.track)]) {
            "skip" -> null
            null -> r.path
            else -> c
        }
    }.distinctBy { it.lowercase() }

    fun key(t: SpotifyTrack) = t.id ?: "pos:${t.position}"

    /** The tracks not on the HiBy (missing, or uncertain and not chosen), as CSV (UTF-8, header). */
    fun missingCsv(results: List<MatchResult>, choices: Map<String, String>): String {
        val sb = StringBuilder("\uFEFFposition,title,artists,album,duration,isrc,spotify\r\n")
        for (r in results) {
            val c = choices[key(r.track)]
            val missing = (r.status == "missing" && c == null) || (r.status == "uncertain" && (c == null || c == "skip")) || (r.status == "matched" && c == "skip")
            if (!missing) continue
            val t = r.track
            sb.append(t.position + 1).append(',').append(csv(t.name)).append(',').append(csv(t.artists.joinToString(", "))).append(',')
                .append(csv(t.album)).append(',').append(fmtDur(t.durationMs)).append(',').append(t.isrc ?: "").append(',')
                .append(t.id?.let { "https://open.spotify.com/track/$it" } ?: "").append("\r\n")
        }
        return sb.toString()
    }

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
