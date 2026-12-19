package org.hibyos.install.core.companion

import java.security.MessageDigest

/**
 * Playlists made on the computer or the phone from the HiBy's library and listening history
 * (docs/COMPANION_SYNC.md §6). Never on the HiBy. Deterministic (same input and date: same
 * output) and explainable (each mix says why).
 *
 *  - Daily mixes: one per main genre of what is played (or owned, without history), artists
 *    interleaved so the same artist never plays twice in a row.
 *  - Similar to <artist>: artists close to the most played one by shared genres, era and
 *    co-listening (played in the same session, 30 min gaps).
 *  - Rediscover: played often, not in the last 90 days.
 *  - Deep cuts: songs of the most played artists that were never played.
 *  - <decade>s: the decade played (or owned) most.
 */
class RecTrack(val path: String, val title: String, val artist: String, val album: String, val genre: String, val year: Int,
               val track: Int, val durationMs: Long)

class Play(val path: String, val time: Long)

class Mix(val id: String, val title: String, val reason: String, val paths: List<String>) {
    fun toMap(): Map<String, Any?> = linkedMapOf("id" to id, "title" to title, "reason" to reason, "tracks" to paths.size, "paths" to paths)
}

class Recommender(private val lib: List<RecTrack>, plays: List<Play>, private val now: Long, private val seed: String) {
    companion object {
        const val MIX_LEN = 40
        const val SESSION_GAP_S = 30 * 60L
        const val REDISCOVER_S = 90 * 24 * 3600L

        fun genres(g: String): List<String> = g.split(Regex("\\s*[;/,|]\\s*")).map { it.trim().lowercase() }.filter { it.isNotEmpty() && it != "unknown" && it != "other" }
        fun nice(g: String) = g.split(' ').joinToString(" ") { w -> w.replaceFirstChar { it.uppercase() } }

        /**
         * The HiBy's history file (history.tsv): one play per line, tab-separated. The fields are
         * found by their look, so small format changes do not break it: the card path (has a "/"
         * and an audio extension; /usr/data/mnt/sd_0/ prefix removed) and the time (epoch seconds
         * or ms). Lines without both are skipped.
         */
        fun parseHistory(tsv: String): List<Play> = tsv.lineSequence().mapNotNull { l ->
            if (l.isBlank() || l.startsWith("#")) return@mapNotNull null
            val f = l.split('\t')
            val p = f.firstOrNull { it.contains('/') && Regex("\\.(flac|mp3|m4a|aac|ogg|opus|wav|ape|wv|dsf|dff|aiff?|alac)$", RegexOption.IGNORE_CASE).containsMatchIn(it) } ?: return@mapNotNull null
            val t = f.mapNotNull { it.trim().toLongOrNull() }.firstOrNull { it > 946684800L } ?: return@mapNotNull null
            Play(p.removePrefix("/usr/data/mnt/sd_0/").removePrefix("/"), if (t > 100_000_000_000L) t / 1000 else t)
        }.toList()
    }

    private val byPath = lib.associateBy { it.path.lowercase() }
    private val plays = plays.filter { it.path.lowercase() in byPath }.sortedBy { it.time }
    private val count = HashMap<String, Int>().also { m -> for (p in this.plays) m.merge(p.path.lowercase(), 1, Int::plus) }
    private val last = HashMap<String, Long>().also { m -> for (p in this.plays) m[p.path.lowercase()] = p.time }
    private val hasHistory = this.plays.isNotEmpty()
    private fun plays(t: RecTrack) = count[t.path.lowercase()] ?: 0
    private fun artistKey(t: RecTrack) = Matcher.normArtist(t.artist).ifEmpty { "?" }
    /** a stable pseudo-random order per day */
    private fun jitter(s: String): Long { val d = MessageDigest.getInstance("SHA-1").digest(("$seed|$s").toByteArray()); var x = 0L; for (i in 0 until 8) x = x shl 8 or (d[i].toLong() and 0xff); return x }

    private val artistPlays: Map<String, Int> = lib.groupBy(::artistKey).mapValues { (_, ts) -> ts.sumOf(::plays) }
    private val artistName: Map<String, String> = lib.groupBy(::artistKey).mapValues { (_, ts) -> ts.groupingBy { it.artist }.eachCount().maxByOrNull { it.value }!!.key }
    private val artistGenres: Map<String, Set<String>> = lib.groupBy(::artistKey).mapValues { (_, ts) -> ts.flatMap { genres(it.genre) }.toSet() }
    private val artistYear: Map<String, Double> = lib.groupBy(::artistKey).mapValues { (_, ts) -> ts.filter { it.year > 1800 }.map { it.year.toDouble() }.average().let { if (it.isNaN()) 0.0 else it } }
    /** artists listened to in the same session (pairs, symmetric counts) */
    private val coListen: Map<Pair<String, String>, Int> = HashMap<Pair<String, String>, Int>().also { m ->
        var session = ArrayList<String>(); var lastT = Long.MIN_VALUE
        fun flush() { val a = session.distinct(); for (i in a.indices) for (k in a.indices) if (i != k) m.merge(a[i] to a[k], 1, Int::plus); session = ArrayList() }
        for (p in this.plays) { if (p.time - lastT > SESSION_GAP_S) flush(); session += artistKey(byPath[p.path.lowercase()]!!); lastT = p.time }
        flush()
    }

    /** Orders [ts] by [weight] (then the day's jitter) and spreads artists: never two in a row when avoidable. */
    private fun arrange(ts: List<RecTrack>, weight: (RecTrack) -> Double, n: Int = MIX_LEN): List<String> {
        val pool = ts.distinctBy { it.path.lowercase() }.sortedWith(compareByDescending<RecTrack> { weight(it) }.thenBy { jitter(it.path) }).take(n)
        // per artist queues in weight order; each step the artist with most songs left that did not
        // just play (ties: the better song first), so artists spread evenly
        val rank = pool.withIndex().associate { it.value.path to it.index }
        val queues = LinkedHashMap<String, ArrayDeque<RecTrack>>()
        for (t in pool) queues.getOrPut(artistKey(t)) { ArrayDeque() }.addLast(t)
        val out = ArrayList<RecTrack>()
        var lastA: String? = null
        while (out.size < n && queues.isNotEmpty()) {
            val pickFrom = queues.entries.filter { it.key != lastA }.ifEmpty { queues.entries.toList() }
            val e = pickFrom.maxWithOrNull(compareBy<Map.Entry<String, ArrayDeque<RecTrack>>> { it.value.size }.thenByDescending { rank[it.value.first().path] })!!
            out += e.value.removeFirst(); lastA = e.key
            if (e.value.isEmpty()) queues.remove(e.key)
        }
        return out.map { it.path }
    }

    fun dailyMixes(max: Int = 4): List<Mix> {
        val gw = HashMap<String, Double>()
        for (t in lib) for (g in genres(t.genre)) gw.merge(g, 1.0 + 3.0 * plays(t), Double::plus)
        return gw.entries.sortedWith(compareByDescending<Map.Entry<String, Double>> { it.value }.thenBy { it.key }).take(max).mapIndexedNotNull { i, (g, _) ->
            val ts = lib.filter { g in genres(it.genre) }
            if (ts.size < 8 || ts.map(::artistKey).distinct().size < 3) return@mapIndexedNotNull null   // one artist is not a mix
            val top = ts.groupBy(::artistKey).entries.sortedWith(compareByDescending<Map.Entry<String, List<RecTrack>>> { e -> e.value.sumOf(::plays) * 10 + e.value.size }.thenBy { it.key })
                .take(2).map { artistName[it.key]!! }
            Mix("daily-${i + 1}", "Daily Mix ${i + 1} · ${nice(g)}",
                (if (hasHistory) "Because you listen to ${nice(g)}" else "From your ${nice(g)}") + ": ${top.joinToString(", ")} and more",
                arrange(ts, { t -> 2.0 * plays(t) + (artistPlays[artistKey(t)] ?: 0) * 0.05 }))
        }
    }

    fun similarToTopArtist(): Mix? {
        val seedA = artistPlays.entries.sortedWith(compareByDescending<Map.Entry<String, Int>> { it.value }.thenByDescending { e -> lib.count { artistKey(it) == e.key } }.thenBy { it.key })
            .firstOrNull()?.key ?: return null
        val g0 = artistGenres[seedA].orEmpty(); val y0 = artistYear[seedA] ?: 0.0
        val sim = artistGenres.keys.filter { it != seedA }.map { a ->
            val g = artistGenres[a].orEmpty()
            val j = if (g0.isEmpty() || g.isEmpty()) 0.0 else g.intersect(g0).size.toDouble() / g.union(g0).size
            val y = artistYear[a] ?: 0.0
            val era = if (y0 > 0 && y > 0) Math.exp(-Math.abs(y - y0) / 10) else 0.3
            val co = (coListen[seedA to a] ?: 0).toDouble()
            a to (j * 0.6 + era * 0.25 + minOf(co, 5.0) / 5 * 0.15)
        }.filter { it.second > 0.2 }.sortedWith(compareByDescending<Pair<String, Double>> { it.second }.thenBy { it.first }).take(8)
        if (sim.isEmpty()) return null
        val ts = sim.flatMap { (a, _) -> lib.filter { artistKey(it) == a }.sortedWith(compareByDescending<RecTrack> { plays(it) }.thenBy { jitter(it.path) }).take(4) }
        val name = artistName[seedA]!!
        return Mix("similar", "Similar to $name", "Because you play $name: ${sim.take(3).joinToString(", ") { artistName[it.first]!! }}",
            arrange(ts, { t -> sim.first { it.first == artistKey(t) }.second + plays(t) * 0.01 }))
    }

    fun rediscover(): Mix? {
        if (!hasHistory) return null
        val ts = lib.filter { plays(it) >= 3 && now - (last[it.path.lowercase()] ?: now) > REDISCOVER_S }
        if (ts.size < 5) return null
        return Mix("rediscover", "Rediscover", "Songs you played a lot, not in the last 3 months", arrange(ts, { plays(it).toDouble() }))
    }

    fun deepCuts(): Mix? {
        val top = artistPlays.entries.sortedWith(compareByDescending<Map.Entry<String, Int>> { if (hasHistory) it.value else lib.count { t -> artistKey(t) == it.key } }.thenBy { it.key }).take(5).map { it.key }.toSet()
        val ts = lib.filter { artistKey(it) in top && plays(it) == 0 && it.track != 1 }
        if (ts.size < 5) return null
        return Mix("deep-cuts", "Deep Cuts", "Songs you have not played yet by ${top.take(3).joinToString(", ") { artistName[it]!! }}", arrange(ts, { -jitter(it.path).toDouble() / Long.MAX_VALUE }, 30))
    }

    fun decade(): Mix? {
        val dw = HashMap<Int, Double>()
        for (t in lib) if (t.year > 1900) dw.merge(t.year / 10 * 10, 1.0 + 3.0 * plays(t), Double::plus)
        val d = dw.entries.sortedWith(compareByDescending<Map.Entry<Int, Double>> { it.value }.thenBy { it.key }).firstOrNull()?.key ?: return null
        val ts = lib.filter { it.year / 10 * 10 == d }
        if (ts.size < 8) return null
        val label = if (d >= 2000) "${d}s" else "${d % 100}s"
        return Mix("decade", "Your $label", if (hasHistory) "The decade you play most" else "The decade you have most of", arrange(ts, { 2.0 * plays(it) }))
    }

    fun all(): List<Mix> = (dailyMixes() + listOfNotNull(similarToTopArtist(), rediscover(), deepCuts(), decade())).filter { it.paths.size >= 5 }
}
