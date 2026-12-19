package org.hibyos.install.core.backup

import java.io.ByteArrayOutputStream
import java.io.InputStream
import java.util.zip.CRC32

/**
 * ByOS backups (src/backup_core.inc.c on the HiBy, docs/COMPANION_SYNC.md "Backups"): one plain
 * ustar file the HiBy writes to `SD:/ByOS/backup/byos-backup-YYYYMMDD-HHMM.tar` with everything
 * the user set up (settings, Home and its order, Control Center, presets and AutoEq filters, music
 * sources, radio stations, podcasts, app-store repositories, headphones, history, wallpaper):
 *
 * ```
 * byos-backup.info          "#BYOS-BACKUP 1" + created / version / model / secrets
 * settings.byos-settings    the player settings (SettingsBundle format)
 * data/<path>               files of the HiBy's /usr/data, only the ones the HiBy allows
 * MANIFEST                  the info lines + "f <size> <crc32> <name>" for every entry above
 * ```
 *
 * The apps only move these files (list, download, upload, ask the HiBy to restore one) and check
 * them with the same rules as the HiBy, so a damaged copy is refused before it is sent. The HiBy
 * checks it again and asks the user before it restores anything.
 */
object ByosBackup {
    const val DIR = "ByOS/backup"
    const val MAGIC = "#BYOS-BACKUP"
    const val VERSION = 1
    const val MAX_FILE = 2 shl 20
    const val MAX_TOTAL = 16 shl 20
    const val MAX_SETTINGS = 256 * 1024
    const val MAX_MANIFEST = 128 * 1024
    const val MAX_ENTRIES = 800

    class BackupException(message: String) : Exception(message)

    data class Info(val created: String, val version: String, val model: String, val secrets: Boolean, val files: Int, val bytes: Long)
    data class Entry(val name: String, val size: Long, val crc: Long)
    /** A checked backup: its info, entries and what it holds, by [Kind] (counted in files). */
    data class Checked(val info: Info, val entries: List<Entry>, val contents: Map<Kind, Int>)

    /** What the files of a backup are, for the apps' summary ("Home and Control Center, 3 PEQ filters..."). */
    enum class Kind { HOME, SOUND, FILTERS, MUSIC_SOURCES, RADIO, PODCASTS, STORE, HEADPHONES, HISTORY, WALLPAPER, ACCOUNTS, APPS }

    /** The kind of backup by its name: the user's own, the weekly one or the copy kept before a restore. */
    enum class Origin { USER, AUTOMATIC, BEFORE_RESTORE }

    private class Item(val rel: String, val dir: Boolean = false, val secret: Boolean = false)
    /** The same list as BAK_ITEMS in src/backup_core.inc.c. */
    private val ITEMS = listOf(
        Item("hibymod/shell/launcher.conf"), Item("hibymod/shell/keyboard.conf"), Item("hibymod/shell/wall_custom.raw"),
        Item("hibymod/power.conf"), Item("hibymod/audio.conf"), Item("hibymod/vlim.state"), Item("hibymod/override", dir = true),
        Item("hibymod/mseb_presets.txt"), Item("hibymod/store_repos.conf"), Item("hibymod/history.tsv"), Item("hibymod/listen.dat"),
        Item("hibymod/scrobble.q"), Item("hibymod/backup.conf"), Item("hibymod/buds", dir = true), Item("hibymod/appdata", dir = true),
        Item("hibymod/fondos", dir = true), Item("peq", dir = true),
        Item("hibymod/scrobble.conf", secret = true), Item("hibymod/lastfm_api.txt", secret = true), Item("hibymod/spotify", dir = true, secret = true),
    )

    private val NAME = Regex("""^byos-backup(-auto|-before-restore)?-(\d{8})-(\d{4})(-\d{1,2})?\.tar$""")
    fun isBackupName(n: String) = NAME.matches(n)
    fun origin(n: String): Origin = when {
        n.startsWith("byos-backup-auto-") -> Origin.AUTOMATIC
        n.startsWith("byos-backup-before-restore-") -> Origin.BEFORE_RESTORE
        else -> Origin.USER
    }
    /** "20261215-1042" of a name, for sorting newest first; "" if the name has none. */
    fun stamp(n: String): String = NAME.matchEntire(n)?.let { "${it.groupValues[2]}-${it.groupValues[3]}" } ?: ""

    private fun junk(rel: String): Boolean {
        val leaf = rel.substringAfterLast('/')
        return leaf.startsWith('.') || leaf.endsWith(".tmp") || leaf.endsWith(".log") || leaf.endsWith(".bak") || leaf.endsWith(".pid") ||
            leaf == "log" || rel.contains("/cache/")
    }
    private fun secretName(rel: String): Boolean {
        val leaf = rel.substringAfterLast('/')
        if (rel.startsWith("hibymod/appdata/freemusic/") && (leaf == "jamendo_client_id" || leaf.startsWith("pw_"))) return true
        return "token" in leaf || "secret" in leaf || "password" in leaf
    }

    /** null if [rel] (a path under /usr/data) may not be in a backup; else whether it is an account secret. */
    fun allowed(rel: String): Boolean? {
        if (rel.isEmpty() || rel.length > 200 || rel.startsWith('/') || rel.contains("//") || rel.endsWith('/')) return null
        if (rel.any { it.code < 32 || it == '\\' || it.code == 127 }) return null
        if (rel.split('/').any { it == ".." || it == "." }) return null
        if (junk(rel)) return null
        for (it in ITEMS) {
            if (!it.dir && rel == it.rel) return it.secret
            if (it.dir && rel.startsWith(it.rel + "/")) return it.secret || secretName(rel)
        }
        return null
    }

    fun kindOf(rel: String): Kind = when {
        allowed(rel) == true -> Kind.ACCOUNTS
        rel == "hibymod/shell/launcher.conf" || rel == "hibymod/shell/keyboard.conf" || rel == "hibymod/power.conf" || rel == "hibymod/backup.conf" -> Kind.HOME
        rel == "hibymod/shell/wall_custom.raw" || rel.startsWith("hibymod/fondos/") -> Kind.WALLPAPER
        rel.startsWith("peq/") || rel == "hibymod/mseb_presets.txt" -> Kind.FILTERS
        rel == "hibymod/audio.conf" || rel == "hibymod/vlim.state" || rel.startsWith("hibymod/override/") -> Kind.SOUND
        rel.startsWith("hibymod/appdata/freemusic/") -> Kind.MUSIC_SOURCES
        rel.startsWith("hibymod/appdata/radio/") -> Kind.RADIO
        rel.startsWith("hibymod/appdata/podcasts/") -> Kind.PODCASTS
        rel == "hibymod/store_repos.conf" -> Kind.STORE
        rel.startsWith("hibymod/buds/") -> Kind.HEADPHONES
        rel == "hibymod/history.tsv" || rel == "hibymod/listen.dat" || rel == "hibymod/scrobble.q" -> Kind.HISTORY
        else -> Kind.APPS
    }

    fun parseInfo(text: String): Info {
        val lines = text.lines()
        val head = lines.firstOrNull() ?: ""
        if (!head.startsWith("$MAGIC ") || head.substringAfter(' ').trim().toIntOrNull() != VERSION) throw BackupException("not a ByOS backup")
        fun v(k: String) = lines.firstOrNull { it.startsWith("$k ") }?.substring(k.length + 1)?.trim() ?: ""
        return Info(v("created"), v("version"), v("model"), v("secrets") == "1", v("files").toIntOrNull() ?: 0, v("bytes").toLongOrNull() ?: 0)
    }

    // ---- ustar
    private fun octal(b: ByteArray, off: Int, n: Int): Long {
        var i = off; var v = 0L
        while (i < off + n && b[i] == ' '.code.toByte()) i++
        while (i < off + n && b[i] in '0'.code.toByte()..'7'.code.toByte()) { v = v * 8 + (b[i] - '0'.code.toByte()); i++ }
        return v
    }
    private fun cstr(b: ByteArray, off: Int, n: Int): String {
        var e = off; while (e < off + n && b[e] != 0.toByte()) e++
        return String(b, off, e - off, Charsets.UTF_8)
    }
    private fun readFully(input: InputStream, b: ByteArray, n: Int): Boolean {
        var got = 0
        while (got < n) { val r = input.read(b, got, n - got); if (r < 0) return false; got += r }
        return true
    }
    private fun skip(input: InputStream, n: Long): Boolean {
        var left = n; val tmp = ByteArray(8192)
        while (left > 0) { val r = input.read(tmp, 0, minOf(left, tmp.size.toLong()).toInt()); if (r < 0) return false; left -= r }
        return true
    }

    /** Reads the info of a backup from its first bytes (1 KB is enough); null if it is not one. */
    fun peekInfo(head: ByteArray): Info? = try {
        if (head.size < 512) null else {
            val name = cstr(head, 0, 100); val size = octal(head, 124, 12)
            if (name != "byos-backup.info" || size > head.size - 512) null else parseInfo(String(head, 512, size.toInt(), Charsets.UTF_8))
        }
    } catch (e: BackupException) { null }

    /**
     * Checks a whole backup the way the HiBy does before restoring: every entry listed in the
     * MANIFEST with its size and CRC-32, only allowed names, within the limits. Throws
     * [BackupException] with the reason otherwise. [onSettings] gets the settings bundle text.
     */
    fun check(input: InputStream, onSettings: ((String) -> Unit)? = null): Checked {
        val h = ByteArray(512); val buf = ByteArray(16384)
        val entries = ArrayList<Entry>(); var manifest: String? = null; var total = 0L
        while (true) {
            if (!readFully(input, h, 512)) throw BackupException("cut short")
            if (h.all { it == 0.toByte() }) break
            var sum = 0L; for (i in 0 until 512) sum += if (i in 148..155) 32 else (h[i].toInt() and 255)
            if (octal(h, 148, 8) != sum || cstr(h, 257, 5) != "ustar") throw BackupException("damaged archive")
            if (h[156] != '0'.code.toByte() && h[156] != 0.toByte()) throw BackupException("damaged archive")
            val pre = cstr(h, 345, 155); val nm = cstr(h, 0, 100)
            val name = if (pre.isNotEmpty()) "$pre/$nm" else nm
            val size = octal(h, 124, 12)
            if (manifest != null) throw BackupException("data after the manifest")
            if (name == "MANIFEST") {
                if (size > MAX_MANIFEST) throw BackupException("bad manifest")
                val b = ByteArray(size.toInt()); if (!readFully(input, b, b.size)) throw BackupException("cut short")
                manifest = String(b, Charsets.UTF_8)
            } else {
                val isData = name.startsWith("data/")
                if (!isData && name != "byos-backup.info" && name != "settings.byos-settings") throw BackupException("unexpected entry $name")
                if (isData && allowed(name.substring(5)) == null) throw BackupException("not allowed: $name")
                total += size
                if (size > (if (isData) MAX_FILE else MAX_SETTINGS).toLong() || entries.size >= MAX_ENTRIES || total > MAX_TOTAL) throw BackupException("too large: $name")
                if (entries.any { it.name == name }) throw BackupException("twice: $name")
                if (entries.isEmpty() && name != "byos-backup.info") throw BackupException("not a ByOS backup")
                val crc = CRC32(); var left = size
                val keep = if (name == "settings.byos-settings" && onSettings != null) ByteArrayOutputStream() else null
                while (left > 0) {
                    val k = minOf(left, buf.size.toLong()).toInt()
                    if (!readFully(input, buf, k)) throw BackupException("cut short")
                    crc.update(buf, 0, k); keep?.write(buf, 0, k); left -= k
                }
                entries += Entry(name, size, crc.value)
                keep?.let { onSettings?.invoke(it.toString(Charsets.UTF_8.name())) }
            }
            if (size % 512 != 0L && !skip(input, 512 - size % 512)) throw BackupException("cut short")
        }
        val man = manifest ?: throw BackupException("no manifest")
        val info = parseInfo(man)
        var listed = 0
        for (l in man.lines()) {
            if (!l.startsWith("f ")) continue
            val p = l.substring(2).split(' ', limit = 3)
            if (p.size < 3) throw BackupException("bad manifest line")
            val size = p[0].toLongOrNull() ?: throw BackupException("bad manifest line")
            val crc = p[1].toLongOrNull(16) ?: throw BackupException("bad manifest line")
            val e = entries.firstOrNull { it.name == p[2] } ?: throw BackupException("missing: ${p[2]}")
            if (e.size != size || e.crc != crc) throw BackupException("changed: ${p[2]}")
            listed++
        }
        if (listed != entries.size) throw BackupException("entries not in the manifest")
        if (info.files != 0 && info.files != entries.size) throw BackupException("file count")
        val contents = sortedMapOf<Kind, Int>()
        for (e in entries) if (e.name.startsWith("data/")) contents.merge(kindOf(e.name.substring(5)), 1, Int::plus)
        if (entries.any { it.name == "settings.byos-settings" }) contents.merge(Kind.SOUND, 1, Int::plus)
        return Checked(info, entries, contents)
    }

    fun check(bytes: ByteArray, onSettings: ((String) -> Unit)? = null): Checked = check(bytes.inputStream(), onSettings)

    /** A name for a backup brought from elsewhere (a file renamed by the user or a cloud drive). */
    fun importName(created: String, now: java.time.LocalDateTime = java.time.LocalDateTime.now()): String {
        val d = Regex("""^(\d{4})-(\d{2})-(\d{2})T(\d{2}):(\d{2})""").find(created)
        return if (d != null) "byos-backup-${d.groupValues[1]}${d.groupValues[2]}${d.groupValues[3]}-${d.groupValues[4]}${d.groupValues[5]}.tar"
        else "byos-backup-%04d%02d%02d-%02d%02d.tar".format(now.year, now.monthValue, now.dayOfMonth, now.hour, now.minute)
    }
}
