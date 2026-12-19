package org.hibyos.install.core.meta

import org.hibyos.install.core.companion.Matcher
import org.hibyos.install.core.library.LibraryIndex

/** One spelling of an artist in the library, with the number of its tracks. */
class ArtistName(val name: String, val tracks: Int)

/**
 * A spelling that the organizer proposes to replace by the group's [ArtistGroup.canonical] name.
 * [pct] is how alike the two names are once normalized (100 = they differ only in case, accents,
 * punctuation or a leading "The"). [reason] says why they were grouped: `case`, `accents`,
 * `punctuation`, `the`, `featuring` (the other name adds "feat. X") or `similar` (a spelling
 * mistake, by the text similarity of the Spotify matcher). [suggested] is the organizer's default
 * choice: only certain and lossless merges are suggested; "feat." and "similar" ones are offered
 * but left for the user to tick.
 */
class ArtistVariant(val name: String, val tracks: Int, val pct: Int, val reason: String, val suggested: Boolean)

class ArtistGroup(val canonical: String, val tracks: Int, val variants: List<ArtistVariant>) {
    fun toMap(): Map<String, Any?> = linkedMapOf("canonical" to canonical, "tracks" to tracks,
        "variants" to variants.map { linkedMapOf("name" to it.name, "tracks" to it.tracks, "pct" to it.pct, "reason" to it.reason, "suggested" to it.suggested) })
}

/**
 * Finds artist names that are the same artist written differently ("AC/DC", "ACDC", "Ac/Dc";
 * "Beyoncé", "Beyonce"; "The Beatles", "Beatles"; "Daft Punk feat. Pharrell"), for the
 * organizer of the ByOS app (desktop Organize, Android Library). Deterministic, no network.
 *
 * Names are compared on Matcher.normArtist (case, accents, punctuation, "the", "&/and/y/et",
 * "feat. ..." removed) with spaces dropped. Equal keys always group; different keys group when
 * [Matcher.sim] is at least [threshold], both keys have at least 5 letters and their digits are
 * the same (so "Blink-182" never meets "Blink-183", nor "Area 11" "Area 51").
 */
object ArtistNames {
    const val DEFAULT_THRESHOLD = 0.88

    private fun key(s: String) = Matcher.normArtist(s).replace(" ", "")
    private fun digits(s: String) = s.filter { it.isDigit() }
    private val FEAT = Regex("""(?i)\b(feat\.?|ft\.?|featuring)\s""")

    fun fromIndex(idx: LibraryIndex): List<ArtistName> {
        val m = LinkedHashMap<String, Int>()
        for (t in idx.tracks) {
            if (t.book) continue
            if (t.artist.isNotEmpty()) m[t.artist] = (m[t.artist] ?: 0) + 1
            if (t.albumArtist.isNotEmpty() && t.albumArtist != t.artist) m.putIfAbsent(t.albumArtist, 0)
        }
        return m.map { ArtistName(it.key, it.value) }
    }

    fun groups(names: List<ArtistName>, threshold: Double = DEFAULT_THRESHOLD): List<ArtistGroup> {
        // merge equal spellings first (the same text twice adds up)
        val byName = LinkedHashMap<String, Int>()
        for (n in names) if (n.name.isNotBlank()) byName[n.name] = (byName[n.name] ?: 0) + n.tracks
        val list = byName.entries.map { ArtistName(it.key, it.value) }
        val keys = list.map { key(it.name) }
        val parent = IntArray(list.size) { it }
        fun find(x: Int): Int { var r = x; while (parent[r] != r) r = parent[r]; var y = x; while (parent[y] != r) { val n = parent[y]; parent[y] = r; y = n }; return r }
        fun union(a: Int, b: Int) { val ra = find(a); val rb = find(b); if (ra != rb) parent[maxOf(ra, rb)] = minOf(ra, rb) }
        // 1. equal keys
        val byKey = HashMap<String, Int>()
        for (i in list.indices) {
            if (keys[i].isEmpty()) continue
            val j = byKey.putIfAbsent(keys[i], i)
            if (j != null) union(i, j)
        }
        // 2. similar keys, compared inside buckets of the same first letter
        val buckets = byKey.keys.groupBy { it.first() }
        for (bucket in buckets.values) {
            val ks = bucket.sorted()
            for (x in ks.indices) for (y in x + 1 until ks.size) {
                val a = ks[x]; val b = ks[y]
                if (a.length < 5 || b.length < 5 || kotlin.math.abs(a.length - b.length) > 3 || digits(a) != digits(b)) continue
                if (Matcher.sim(a, b) >= threshold) union(byKey[a]!!, byKey[b]!!)
            }
        }
        val groups = list.indices.groupBy { find(it) }.values.filter { g -> g.map { list[it].name }.distinct().size > 1 }
        return groups.map { g ->
            val members = g.map { list[it] }
            val canonical = members.sortedWith(compareByDescending<ArtistName> { it.tracks }
                .thenBy { FEAT.containsMatchIn(it.name) } // "X feat. Y" is never the name to keep
                .thenByDescending { it.name.count { c -> c.isUpperCase() } > 0 && it.name != it.name.uppercase() } // "Ac/Dc" or "AC/DC" over "ac/dc"
                .thenByDescending { it.name.any { c -> c.code > 127 } } // keeps the accents
                .thenBy { it.name }).first()
            val ck = key(canonical.name)
            val variants = members.filter { it !== canonical }.map { v ->
                val vk = key(v.name)
                val reason = when {
                    FEAT.containsMatchIn(v.name) && !FEAT.containsMatchIn(canonical.name) -> "featuring"
                    vk != ck -> "similar"
                    v.name.equals(canonical.name, ignoreCase = true) -> "case"
                    LibraryIndex.fold(v.name) == LibraryIndex.fold(canonical.name) -> "accents"
                    Regex("(?i)^the\\s").containsMatchIn(v.name) != Regex("(?i)^the\\s").containsMatchIn(canonical.name) -> "the"
                    else -> "punctuation"
                }
                val pct = if (vk == ck) 100 else Math.round(Matcher.sim(vk, ck) * 100).toInt().coerceIn(0, 99)
                ArtistVariant(v.name, v.tracks, pct, reason, reason != "featuring" && reason != "similar")
            }.sortedWith(compareByDescending<ArtistVariant> { it.pct }.thenByDescending { it.tracks })
            ArtistGroup(canonical.name, members.sumOf { it.tracks }, variants)
        }.sortedWith(compareByDescending<ArtistGroup> { it.tracks }.thenBy { it.canonical })
    }

    /**
     * The renames the user chose, as variant -> canonical; a variant that is itself the target
     * of another rename follows it (no chains), and a name never maps to itself.
     */
    fun aliases(chosen: Map<String, String>): Map<String, String> {
        val out = LinkedHashMap<String, String>()
        for ((from, to) in chosen) {
            var t = to
            val seen = HashSet<String>()
            while (chosen[t] != null && seen.add(t)) t = chosen[t]!!
            if (from != t) out[from] = t
        }
        return out
    }
}
