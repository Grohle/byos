package org.hibyos.install.core.companion

import java.net.URLDecoder

/**
 * AutoEq (github.com/jaakkopasanen/AutoEq, MIT): headphone correction profiles as Equalizer APO
 * parametric EQs. The apps search its index by headphone name and send the chosen
 * `ParametricEQ.txt` to the HiBy as a PEQ filter (`/usr/data/peq/NAME.peq`; the ByOS PEQ editor and
 * HiBy both read the APO text in a .peq, sound_ed.inc.c sep_read).
 */
object AutoEq {
    const val RAW = "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/"
    const val INDEX = RAW + "INDEX.md"
    /** Measurement sources, best first, for ranking several profiles of one headphone. */
    private val SOURCE_RANK = listOf("oratory1990", "crinacle", "Rtings", "Innerfidelity", "HypetheSonics", "Headphone.com Legacy")

    class Entry(val name: String, val path: String, val source: String, val rig: String) {
        /** URL of the parametric EQ (`<path>/<name> ParametricEQ.txt`). */
        fun parametricUrl(base: String = RAW): String {
            val leaf = path.substringAfterLast('/')
            return base + path.removePrefix("./") + "/" + leaf + "%20ParametricEQ.txt"
        }
        fun toMap(): Map<String, Any?> = linkedMapOf("name" to name, "path" to path, "source" to source, "rig" to rig)
    }

    private val LINE = Regex("""^- \[(.+)]\((\./[^)]*(?:\([^)]*\)[^)]*)*)\) by (.+?)(?: on (.+))?$""")

    /** Entries of results/INDEX.md ("- [Name](./source/type/Name) by source [on rig]"). */
    fun parseIndex(md: String): List<Entry> = md.lineSequence().mapNotNull { l ->
        val m = LINE.find(l.trim()) ?: return@mapNotNull null
        Entry(m.groupValues[1], m.groupValues[2], m.groupValues[3].trim(), m.groupValues[4].trim())
    }.toList()

    private fun fold(s: String) = java.text.Normalizer.normalize(s, java.text.Normalizer.Form.NFKD).replace(Regex("\\p{M}+"), "")
        .lowercase().replace(Regex("[^a-z0-9]+"), " ").trim()

    /** Entries whose name contains every word of [query] (accents, case and punctuation ignored),
     *  best first: exact name, then the name starting with the query, then source rank, then shorter. */
    fun search(index: List<Entry>, query: String, max: Int = 30): List<Entry> {
        val q = fold(query); if (q.isEmpty()) return emptyList()
        val words = q.split(' ')
        val qn = q.replace(" ", "")
        return index.filter { e -> val n = fold(e.name); val nn = n.replace(" ", ""); words.all { n.contains(it) } || nn.contains(qn) }
            .sortedWith(compareBy<Entry>({ if (fold(it.name) == q) 0 else if (fold(it.name).startsWith(q)) 1 else 2 },
                { SOURCE_RANK.indexOf(it.source).let { r -> if (r < 0) 99 else r } }, { it.name.length }, { it.name }))
            .take(max)
    }

    fun decodePath(p: String): String = URLDecoder.decode(p.replace("+", "%2B"), "UTF-8")

    private val PRE = Regex("""^\s*Preamp:\s*(-?\d+(?:\.\d+)?)\s*dB""", RegexOption.IGNORE_CASE)
    private val FLT = Regex("""^\s*Filter\s*\d*:\s*(ON|OFF)\s+(PK|PEQ|LSC|LS|HSC|HS|LP|HP|LPQ|HPQ)\s+Fc\s+(\d+(?:\.\d+)?)\s*Hz(?:\s+Gain\s+(-?\d+(?:\.\d+)?)\s*dB)?(?:\s+Q\s+(\d+(?:\.\d+)?))?""", RegexOption.IGNORE_CASE)

    class Filter(val on: Boolean, val type: String, val fc: Double, val gain: Double, val q: Double)
    class Profile(val preamp: Double, val filters: List<Filter>)

    fun parseApo(text: String): Profile {
        var pre = 0.0; val fs = ArrayList<Filter>()
        for (l in text.lines()) {
            PRE.find(l)?.let { pre = it.groupValues[1].toDouble() }
            FLT.find(l)?.let { m ->
                fs += Filter(m.groupValues[1].equals("ON", true), m.groupValues[2].uppercase(), m.groupValues[3].toDouble(),
                    m.groupValues[4].toDoubleOrNull() ?: 0.0, m.groupValues[5].toDoubleOrNull() ?: 0.707)
            }
        }
        return Profile(pre, fs)
    }

    fun looksLikeApo(text: String): Boolean = parseApo(text).filters.isNotEmpty()

    /**
     * The profile as the HiBy PEQ takes it: at most 10 filters, peaking and shelves only (low/high
     * pass have no HiBy mode and are dropped), the editor's ranges (30–20000 Hz, ±9 dB, Q 0.2–20,
     * preamp −9..+2 dB). Extra filters beyond 10 are the smallest by |gain|. Returns APO text.
     */
    fun normalizeApo(text: String): String {
        val p = parseApo(text)
        val usable = p.filters.filter { it.type in setOf("PK", "PEQ", "LSC", "LS", "HSC", "HS") }
        val keep = if (usable.size <= 10) usable else usable.sortedByDescending { kotlin.math.abs(it.gain) }.take(10).let { k -> usable.filter { it in k } }
        val sb = StringBuilder()
        sb.append("Preamp: ").append(fmt(p.preamp.coerceIn(-9.0, 2.0))).append(" dB\n")
        keep.forEachIndexed { i, f ->
            val t = when (f.type) { "LS", "LSC" -> "LSC"; "HS", "HSC" -> "HSC"; else -> "PK" }
            sb.append("Filter ").append(i + 1).append(": ").append(if (f.on) "ON" else "OFF").append(' ').append(t)
                .append(" Fc ").append(fmt(f.fc.coerceIn(30.0, 20000.0), 0)).append(" Hz Gain ").append(fmt(f.gain.coerceIn(-9.0, 9.0)))
                .append(" dB Q ").append(fmt(f.q.coerceIn(0.2, 20.0), 2)).append('\n')
        }
        return sb.toString()
    }

    private fun fmt(v: Double, dec: Int = 1): String = String.format(java.util.Locale.ROOT, "%.${dec}f", v)

    /** Response in dB of the profile at [hz] (RBJ biquads at 48 kHz), for the apps' curve preview. */
    fun responseDb(p: Profile, hz: Double, fs: Double = 48000.0): Double {
        var db = p.preamp
        for (f in p.filters) if (f.on) db += biquadDb(f, hz, fs)
        return db
    }

    private fun biquadDb(f: Filter, hz: Double, fs: Double): Double {
        val a = Math.pow(10.0, f.gain / 40); val w0 = 2 * Math.PI * f.fc / fs; val cw = Math.cos(w0); val sw = Math.sin(w0)
        val alpha = sw / (2 * f.q)
        val (b0, b1, b2, a0, a1, a2) = when (f.type) {
            "LS", "LSC" -> { val s = 2 * Math.sqrt(a) * alpha
                Six(a * ((a + 1) - (a - 1) * cw + s), 2 * a * ((a - 1) - (a + 1) * cw), a * ((a + 1) - (a - 1) * cw - s),
                    (a + 1) + (a - 1) * cw + s, -2 * ((a - 1) + (a + 1) * cw), (a + 1) + (a - 1) * cw - s) }
            "HS", "HSC" -> { val s = 2 * Math.sqrt(a) * alpha
                Six(a * ((a + 1) + (a - 1) * cw + s), -2 * a * ((a - 1) + (a + 1) * cw), a * ((a + 1) + (a - 1) * cw - s),
                    (a + 1) - (a - 1) * cw + s, 2 * ((a - 1) - (a + 1) * cw), (a + 1) - (a - 1) * cw - s) }
            else -> Six(1 + alpha * a, -2 * cw, 1 - alpha * a, 1 + alpha / a, -2 * cw, 1 - alpha / a)
        }
        val w = 2 * Math.PI * hz / fs
        fun mag(c0: Double, c1: Double, c2: Double): Double {
            val re = c0 + c1 * Math.cos(w) + c2 * Math.cos(2 * w); val im = -(c1 * Math.sin(w) + c2 * Math.sin(2 * w))
            return Math.sqrt(re * re + im * im)
        }
        return 20 * Math.log10(mag(b0, b1, b2) / mag(a0, a1, a2))
    }

    private data class Six(val a: Double, val b: Double, val c: Double, val d: Double, val e: Double, val f: Double)
}
