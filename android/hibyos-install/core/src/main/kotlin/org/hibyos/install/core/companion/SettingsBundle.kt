package org.hibyos.install.core.companion

/**
 * ByOS settings bundle (docs/COMPANION_SYNC.md): the one format the companion apps and the HiBy
 * exchange for settings backups, restores and downloaded audio content (PEQ filters, MSEB
 * presets, EQ curves) and the Spotify hand-off. Plain UTF-8 text, so the device's C parser stays
 * tiny and a person can read a backup:
 *
 * ```
 * #BYOS-SETTINGS 1
 * @meta from ByOS Desktop · ANA-PC
 * @meta created 2026-12-15T13:00:00Z
 * @section control_center
 * cc v2 npwide airplane noise bt
 * @section sound
 * gain 1
 * eqbands -20,0,10,0,0,0,0,10,20,30
 * @file peq/Sennheiser HD 650.peq
 * Preamp: -6.1 dB
 * Filter 1: ON LSC Fc 105 Hz Gain 6.4 dB Q 0.70
 * @endfile
 * ```
 *
 * Rules (the device checks the same ones and refuses the whole bundle otherwise): first line
 * exactly the magic and a version this side knows; `@meta KEY VALUE`, `@section ID` with a known
 * id, `@file NAME` (a known folder, a safe name) up to `@endfile`; section lines never start with
 * `@`; at most [MAX_BYTES]; no NUL or other control characters but tab.
 */
object SettingsBundle {
    const val MAGIC = "#BYOS-SETTINGS"
    const val VERSION = 1
    const val MAX_BYTES = 256 * 1024
    const val EXT = ".byos-settings"

    /**
     * What a bundle can carry. [keys]: the launcher.conf keys a section owns (merged line by line
     * on the device); empty for the other sections. [sensitive]: never in a backup made for a
     * file, only sent straight to one HiBy.
     */
    class Section(val id: String, val title: String, val keys: Set<String> = emptySet(), val sensitive: Boolean = false)

    val SECTIONS: List<Section> = listOf(
        Section("home", "Home Screen layout and wallpaper", setOf("layout", "order", "icon", "cols", "wall", "dock", "page", "removed", "look")),
        Section("widgets", "Widgets", setOf("widgets")),
        Section("control_center", "Control Center", setOf("cc")),
        Section("gestures", "Gestures", setOf("gesture")),
        Section("keyboard", "Language and keyboard", setOf("lang", "kb", "kbs")),
        Section("interface", "Interface (corners, volume indicator, Wi-Fi sync)", setOf("corners", "volui", "sync")),
        Section("power", "Battery and energy"),
        Section("sound", "Sound (gain, balance, filter, EQ, MSEB, PEQ)"),
        Section("peq_presets", "PEQ filters"),
        Section("mseb_presets", "MSEB presets"),
        Section("spotify", "Spotify account (for the HiBy)", sensitive = true),
    )
    val SECTION_IDS: Set<String> = SECTIONS.map { it.id }.toSet()
    fun section(id: String): Section? = SECTIONS.firstOrNull { it.id == id }

    /** Player settings a bundle may set (the 'S' settings API names). Line Out and the volume are
     *  deliberately absent: restoring Line Out at full level could hurt headphones. */
    val SOUND_KEYS: Map<String, IntRange> = linkedMapOf(
        "gain" to 0..1, "balance" to -10..10, "gapless" to 0..1, "fade" to 0..1, "filter" to 0..1, "mseb" to 0..1, "playmode" to 0..3,
        "eq" to 0..1, "eqpreset" to 0..9, "replaygain" to 0..2, "msebrange" to 40..200, "peqon" to 0..1,
        "dac_filter" to 0..7,                       // the ES9219 digital filter (ByOS audio.conf, amixer)
    )
    /** Sound vectors: name to (count, allowed range of each value). */
    val SOUND_VECTORS: Map<String, Pair<Int, ClosedFloatingPointRange<Double>>> = linkedMapOf(
        "eqbands" to (10 to -200.0..200.0),         // 0.1 dB, the Custom style of the graphic EQ (hibysetctl setv eqbands)
        "msebv" to (10 to 0.0..200.0),              // 0..msebrange (hibysetctl setv msebv)
    )
    /** Folders `@file` may name, and the extension each requires. */
    val FILE_DIRS: Map<String, String> = linkedMapOf("peq" to ".peq", "mseb" to ".txt")

    class Bundle(
        val meta: LinkedHashMap<String, String> = LinkedHashMap(),
        val sections: LinkedHashMap<String, MutableList<String>> = LinkedHashMap(),
        val files: LinkedHashMap<String, String> = LinkedHashMap(),
    ) {
        /** Section ids present, files counted under their section (peq/ → peq_presets, mseb/ → mseb_presets). */
        fun sectionIds(): List<String> {
            val s = LinkedHashSet(sections.keys)
            for (f in files.keys) s += fileSection(f)
            return SECTIONS.map { it.id }.filter { it in s }
        }
        fun isEmpty() = sections.values.all { it.isEmpty() } && files.isEmpty()
    }

    class BundleException(message: String) : Exception(message)

    fun fileSection(name: String): String = when (name.substringBefore('/')) { "peq" -> "peq_presets"; else -> "mseb_presets" }

    /** A preset name the device accepts as a file name (sound_ed.inc.c se_safe_name): printable ASCII, no / \, ≤ 32. */
    fun safeName(raw: String): String {
        val ascii = java.text.Normalizer.normalize(raw, java.text.Normalizer.Form.NFKD).replace(Regex("\\p{M}+"), "")
        val s = ascii.map { c -> if (c.code in 32..126 && c != '/' && c != '\\' && c != ':' && c != '*' && c != '?' && c != '"' && c != '<' && c != '>' && c != '|') c else ' ' }
            .joinToString("").replace(Regex("\\s+"), " ").trim().trimStart('.')
        val t = s.take(32).trim()
        return if (t.isEmpty() || t.equals("none", ignoreCase = true)) "Preset" else t
    }

    fun parse(text: String): Bundle {
        if (text.toByteArray(Charsets.UTF_8).size > MAX_BYTES) throw BundleException("the settings file is larger than ${MAX_BYTES / 1024} KB")
        val lines = text.removePrefix("﻿").replace("\r\n", "\n").split('\n')
        val head = lines.firstOrNull()?.trim() ?: ""
        if (!head.startsWith(MAGIC)) throw BundleException("not a ByOS settings file")
        val ver = head.removePrefix(MAGIC).trim().toIntOrNull() ?: throw BundleException("no version in the first line")
        if (ver < 1 || ver > VERSION) throw BundleException("settings file version $ver is newer than this app understands ($VERSION)")
        val b = Bundle()
        var cur: MutableList<String>? = null
        var file: String? = null
        val fb = StringBuilder()
        for ((n, raw) in lines.withIndex().drop(1)) {
            val l = raw
            if (l.any { it.code < 32 && it != '\t' }) throw BundleException("line ${n + 1} has a control character")
            if (file != null) {
                if (l == "@endfile") { b.files[file] = fb.toString(); file = null; fb.setLength(0) } else fb.append(l).append('\n')
                continue
            }
            if (l.isBlank()) continue
            when {
                l.startsWith("@meta ") -> { val kv = l.removePrefix("@meta ").trim(); b.meta[kv.substringBefore(' ')] = kv.substringAfter(' ', "") }
                l.startsWith("@section ") -> {
                    val id = l.removePrefix("@section ").trim()
                    if (id !in SECTION_IDS || id == "peq_presets") throw BundleException("unknown section \"$id\"")
                    cur = b.sections.getOrPut(id) { ArrayList() }
                }
                l.startsWith("@file ") -> {
                    val name = l.removePrefix("@file ").trim()
                    checkFileName(name)
                    if (name in b.files) throw BundleException("file \"$name\" twice")
                    file = name; cur = null
                }
                l.startsWith("@") -> throw BundleException("unknown line \"${l.take(40)}\"")
                else -> (cur ?: throw BundleException("line ${n + 1} is outside a section")) += l
            }
        }
        if (file != null) throw BundleException("file \"$file\" has no @endfile")
        validate(b)
        return b
    }

    private fun checkFileName(name: String) {
        val dir = name.substringBefore('/', "")
        val leaf = name.substringAfter('/', "")
        val ext = FILE_DIRS[dir] ?: throw BundleException("files may only go to ${FILE_DIRS.keys.joinToString()} (got \"$name\")")
        if (!leaf.endsWith(ext) || leaf.contains('/') || safeName(leaf.removeSuffix(ext)) != leaf.removeSuffix(ext))
            throw BundleException("unsafe file name \"$name\"")
    }

    /** The checks of each section's content (the device repeats them). */
    fun validate(b: Bundle) {
        for ((id, ls) in b.sections) {
            val sec = section(id)!!
            when {
                sec.keys.isNotEmpty() -> for (l in ls) {
                    val k = l.trim().substringBefore(' ')
                    if (k !in sec.keys) throw BundleException("\"$k\" does not belong to $id")
                    if (l.length > 500) throw BundleException("a $id line is too long")
                }
                id == "power" -> for (l in ls) {
                    val p = l.trim().split(Regex("\\s+"))
                    if (p.size != 2 || p[0] !in setOf("mode", "nocharge") || p[1].toIntOrNull() == null) throw BundleException("bad power line \"$l\"")
                }
                id == "sound" -> for (l in ls) {
                    val k = l.trim().substringBefore(' '); val v = l.trim().substringAfter(' ', "").trim()
                    val r = SOUND_KEYS[k]; val vec = SOUND_VECTORS[k]
                    when {
                        r != null -> { val x = v.toIntOrNull(); if (x == null || x !in r || (k == "msebrange" && x !in setOf(40, 80, 200))) throw BundleException("sound $k must be ${r.first}..${r.last}") }
                        vec != null -> {
                            val xs = v.split(',').map { it.trim().toDoubleOrNull() }
                            if (xs.size != vec.first || xs.any { it == null || it !in vec.second }) throw BundleException("sound $k needs ${vec.first} values")
                        }
                        else -> throw BundleException("unknown sound setting \"$k\"")
                    }
                }
                id == "mseb_presets" -> for (l in ls) checkMsebLine(l)
                id == "spotify" -> for (l in ls) {
                    val k = l.substringBefore(' ')
                    if (k !in setOf("client_id", "refresh_token", "account", "scope", "link")) throw BundleException("unknown spotify line \"$k\"")
                }
                id == "peq_presets" -> if (ls.isNotEmpty()) throw BundleException("PEQ filters travel as @file peq/NAME.peq")
            }
        }
        for ((name, body) in b.files) {
            if (body.length > 16 * 1024) throw BundleException("$name is too large")
            if (name.startsWith("peq/") && !AutoEq.looksLikeApo(body)) throw BundleException("$name is not a parametric EQ (Preamp/Filter lines)")
            if (name.startsWith("mseb/")) body.lines().filter { it.isNotBlank() }.forEach(::checkMsebLine)
        }
    }

    /** "name<TAB>range<TAB>v0,...,v9" (sound_ed.inc.c sem_preset_io). */
    fun checkMsebLine(l: String) {
        val p = l.split('\t')
        val r = p.getOrNull(1)?.toIntOrNull()
        val v = p.getOrNull(2)?.split(',')?.map { it.trim().toIntOrNull() }
        if (p.size != 3 || safeName(p[0]) != p[0] || r !in setOf(40, 80, 200) || v == null || v.size != 10 || v.any { it == null || it < 0 || it > r!! })
            throw BundleException("bad MSEB preset line \"${l.take(40)}\"")
    }

    fun write(b: Bundle): String {
        val sb = StringBuilder("$MAGIC $VERSION\n")
        for ((k, v) in b.meta) sb.append("@meta ").append(k).append(' ').append(v.replace('\n', ' ')).append('\n')
        for (s in SECTIONS) {
            val ls = b.sections[s.id] ?: continue
            if (ls.isEmpty()) continue
            sb.append("@section ").append(s.id).append('\n')
            for (l in ls) sb.append(l).append('\n')
        }
        for ((name, body) in b.files) {
            sb.append("@file ").append(name).append('\n')
            for (l in body.trimEnd('\n').split('\n')) { require(l != "@endfile"); sb.append(l).append('\n') }
            sb.append("@endfile\n")
        }
        return sb.toString()
    }

    /** Only the sections in [keep] (files follow their section); [dropSensitive] for backups to a file. */
    fun filter(b: Bundle, keep: Set<String>, dropSensitive: Boolean = false): Bundle {
        val ok = keep.filter { id -> !(dropSensitive && section(id)?.sensitive == true) }.toSet()
        val o = Bundle(LinkedHashMap(b.meta))
        for ((id, ls) in b.sections) if (id in ok) o.sections[id] = ArrayList(ls)
        for ((n, body) in b.files) if (fileSection(n) in ok) o.files[n] = body
        return o
    }

    /** What the bundle holds, for the apps' lists: id, title, count of lines or files, and a short detail. */
    fun summary(b: Bundle): List<Map<String, Any?>> = b.sectionIds().map { id ->
        val s = section(id)!!
        val files = b.files.keys.filter { fileSection(it) == id }
        val lines = b.sections[id].orEmpty()
        val detail = when (id) {
            "peq_presets" -> files.map { it.substringAfter('/').removeSuffix(".peq") }.joinToString(", ")
            "mseb_presets" -> (lines + files.flatMap { b.files[it]!!.lines() }).filter { it.isNotBlank() }.map { it.substringBefore('\t') }.joinToString(", ")
            "sound" -> lines.map { it.substringBefore(' ') }.joinToString(", ")
            "spotify" -> lines.firstOrNull { it.startsWith("account ") }?.substringAfter(' ') ?: ""
            else -> ""
        }
        linkedMapOf("id" to id, "title" to s.title, "count" to (if (files.isNotEmpty()) files.size else lines.size), "detail" to detail, "sensitive" to s.sensitive)
    }

    // ------------------------------------------------------------------ builders for downloaded content

    fun newBundle(from: String, created: String): Bundle = Bundle().apply { meta["from"] = from; meta["created"] = created }

    /** A bundle that adds one PEQ filter (Equalizer APO / AutoEq text) under [name]. */
    fun peqBundle(from: String, created: String, name: String, apoText: String): Bundle = newBundle(from, created).apply {
        val n = safeName(name)
        val body = AutoEq.normalizeApo(apoText)
        files["peq/$n.peq"] = body
        meta["kind"] = "peq"; meta["title"] = n
    }

    /** A bundle that sets the graphic EQ's Custom curve ([tenthsDb]: 10 values in 0.1 dB) and turns the EQ on. */
    fun eqCurveBundle(from: String, created: String, name: String, tenthsDb: List<Int>): Bundle = newBundle(from, created).apply {
        require(tenthsDb.size == 10)
        sections["sound"] = arrayListOf("eq 1", "eqbands " + tenthsDb.joinToString(",") { it.coerceIn(-200, 200).toString() })
        meta["kind"] = "eq"; meta["title"] = safeName(name)
    }

    /** A bundle that adds MSEB presets ("name\trange\tv0..v9" lines). */
    fun msebBundle(from: String, created: String, lines: List<String>): Bundle = newBundle(from, created).apply {
        lines.forEach(::checkMsebLine)
        files["mseb/presets.txt"] = lines.joinToString("\n") + "\n"
        meta["kind"] = "mseb"
    }
}
