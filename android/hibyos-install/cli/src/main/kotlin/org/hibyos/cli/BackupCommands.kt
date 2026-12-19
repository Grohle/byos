package org.hibyos.cli

import org.hibyos.install.core.backup.ByosBackup
import org.hibyos.install.core.btp.Btp
import org.hibyos.install.core.btp.BtpException
import java.io.ByteArrayInputStream
import java.io.File
import java.security.MessageDigest

/**
 * ByOS backups (docs/COMPANION_SYNC.md "Backups", src/backup.inc.c on the HiBy): the whole set-up
 * of a HiBy in one file of `SD:/ByOS/backup`. The apps list, download and upload those files with
 * ByOS Sync and check them with [ByosBackup] (the same rules as the HiBy); making one and restoring
 * one go through the Companion inbox, and the HiBy asks its user before it restores anything:
 *
 *  - `backup-list`                     the backups on the HiBy's card, newest first
 *  - `backup-create [--pull] [--out D]` the HiBy makes one now (never with account sign-ins)
 *  - `backup-pull NAME [--out D|F]`     downloads one, checked, to this computer
 *  - `backup-show FILE`                 what a backup file holds (no device)
 *  - `backup-push FILE [--restore]`     checks a file, uploads it to ByOS/backup, optionally restores it
 *  - `backup-restore NAME`              asks the HiBy to restore one of its own backups
 *  - `backup-delete NAME`               removes one from the card
 */
class BackupCommands(private val cli: Cli) {
    private val out get() = cli.out
    private val a get() = cli.a
    private val inbox = CompanionCommands.INBOX
    private val outbox = CompanionCommands.OUTBOX

    private fun reqId(): String = java.lang.Long.toHexString(System.currentTimeMillis()) + "-" + (1000 + java.util.Random().nextInt(9000))
    private fun localDir(): File = a.opt("--out")?.let { File(it) } ?: File(cli.config.dir, "backups")
    private fun name(): String {
        if (a.pos.size != 1) throw CliError("usage", "${a.command} needs NAME (a backup of ByOS/backup)")
        val n = a.pos[0].substringAfterLast('/')
        if (!ByosBackup.isBackupName(n)) throw CliError("usage", "$n is not the name of a ByOS backup")
        return n
    }

    private fun putBytes(c: Conn, path: String, data: ByteArray) {
        val sha = MessageDigest.getInstance("SHA-256").digest(data)
        c.session.mkdir(path.substringBeforeLast('/'), parents = true)
        val t0 = System.currentTimeMillis()
        c.session.put(path, data.size.toLong(), sha, Btp.MODE_REPLACE, System.currentTimeMillis() / 1000, Btp.NS_SD, { cli.cancelled.get() },
            { done, total -> out.progress("put", path, done, total, if (System.currentTimeMillis() > t0) done * 1000 / (System.currentTimeMillis() - t0) else 0) }) { off ->
            ByteArrayInputStream(data, off.toInt(), data.size - off.toInt())
        }
    }
    private fun fetchAll(c: Conn, path: String, size: Long): ByteArray {
        if (size > ByosBackup.MAX_TOTAL + 2L * 1024 * 1024) throw CliError("invalid", "$path is too large for a ByOS backup")
        out.progress("get", path, 0, size)
        return LibraryCommands(cli).fetch(c, path, 0, size.toInt())
    }
    private fun waitFor(c: Conn, path: String, op: String, maxMs: Long): String? {
        val t0 = System.currentTimeMillis()
        while (System.currentTimeMillis() - t0 < maxMs) {
            cli.checkCancel()
            out.progress(op, path, (System.currentTimeMillis() - t0) / 1000, maxMs / 1000, unit = "seconds")
            val st = c.session.statOrNull(path)
            if (st != null && st.size < 4096) {
                val b = LibraryCommands(cli).fetch(c, path, 0, st.size.toInt())
                try { c.session.delete(path, false) } catch (e: BtpException) { }
                return String(b, Charsets.UTF_8).trim()
            }
            Thread.sleep(1000)
        }
        return null
    }
    private fun summary(ch: ByosBackup.Checked): Map<String, Any?> = linkedMapOf(
        "created" to ch.info.created, "version" to ch.info.version, "model" to ch.info.model, "secrets" to ch.info.secrets,
        "files" to ch.entries.size, "bytes" to ch.entries.sumOf { it.size },
        "contents" to ch.contents.entries.associate { it.key.name.lowercase() to it.value })
    private fun check(data: ByteArray, what: String): ByosBackup.Checked = try { ByosBackup.check(data) } catch (e: ByosBackup.BackupException) {
        throw CliError("invalid", "$what is not a usable ByOS backup: ${e.message}")
    }

    /** backup-list: name, size, origin and (from its first KB) the info of each backup on the card. */
    fun list(): Map<String, Any?> = cli.withConn { c ->
        val entries = try { c.session.list(ByosBackup.DIR) } catch (e: BtpException) { if (e.code == Btp.E_NOT_FOUND) emptyList() else throw e }
        val items = entries.filter { !it.isDir && ByosBackup.isBackupName(it.name) }
            .sortedWith(compareByDescending<org.hibyos.install.core.btp.ListEntry> { ByosBackup.stamp(it.name) }.thenByDescending { it.name })
            .map { e ->
                val info = try { ByosBackup.peekInfo(LibraryCommands(cli).fetch(c, "${ByosBackup.DIR}/${e.name}", 0, minOf(e.size, 1024L).toInt())) } catch (x: BtpException) { null }
                linkedMapOf<String, Any?>("name" to e.name, "size" to e.size, "mtime" to e.mtime, "origin" to ByosBackup.origin(e.name).name.lowercase(),
                    "stamp" to ByosBackup.stamp(e.name), "created" to info?.created, "version" to info?.version, "secrets" to info?.secrets, "valid" to (info != null))
                    .also { out.event("backup", it) }
            }
        linkedMapOf("dir" to ByosBackup.DIR, "backups" to items)
    }

    /** backup-create [--pull] [--out DIR] [--wait-max MS] */
    fun create(): Map<String, Any?> = cli.withConn { c ->
        val id = reqId()
        putBytes(c, "$inbox/$id.backup-create", "secrets 0\n".toByteArray())
        out.event("notice", linkedMapOf("kind" to "device", "message" to "The HiBy is making a backup"))
        val r = waitFor(c, "$outbox/$id.result", "device_backup", a.int("--wait-max", 60000).toLong())
        if (r == null) {
            try { c.session.delete("$inbox/$id.backup-create", false) } catch (e: BtpException) { }
            throw CliError("timeout", "The HiBy did not answer. Update it to ByOS 1.2 or newer, and keep it on", extra = mapOf("hint" to "update_byos"))
        }
        val head = r.lineSequence().first()
        if (!head.startsWith("created ")) throw CliError("remote", "The HiBy could not make the backup: ${head.substringAfter(' ', head)}")
        val p = head.split(' ')
        val name = p.getOrNull(1) ?: throw CliError("remote", "unexpected answer: $head")
        val res = linkedMapOf<String, Any?>("name" to name, "size" to p.getOrNull(2)?.toLongOrNull(), "path" to "${ByosBackup.DIR}/$name")
        if (a.has("--pull")) res.putAll(pullInto(c, name))
        res
    }

    private fun pullInto(c: Conn, name: String): Map<String, Any?> {
        val remote = "${ByosBackup.DIR}/$name"
        val st = c.session.statOrNull(remote) ?: throw CliError("not_found", "$remote is not on the HiBy", path = remote)
        val data = fetchAll(c, remote, st.size)
        val ch = check(data, name)
        val o = localDir()
        val dst = if (o.isDirectory || a.opt("--out") == null || o.path.endsWith("/") || o.path.endsWith("\\") || !o.name.endsWith(".tar")) File(o, name) else o
        dst.absoluteFile.parentFile?.mkdirs()
        if (dst.exists() && !a.has("--overwrite") && dst.length() != data.size.toLong()) throw CliError("local_io", "${dst.path} exists (use --overwrite)", path = dst.path)
        val tmp = File(dst.path + ".byos-part")
        tmp.writeBytes(data)
        if (dst.exists()) dst.delete()
        if (!tmp.renameTo(dst)) throw CliError("local_io", "cannot write ${dst.path}", path = dst.path)
        return linkedMapOf("file" to dst.path.replace('\\', '/'), "bytes" to data.size) + summary(ch)
    }

    /** backup-pull NAME [--out DIR|FILE] [--overwrite] */
    fun pull(): Map<String, Any?> { val n = name(); return cli.withConn { c -> linkedMapOf<String, Any?>("name" to n) + pullInto(c, n) } }

    /** backup-show FILE */
    fun show(): Map<String, Any?> {
        if (a.pos.size != 1) throw CliError("usage", "backup-show needs FILE")
        val f = File(a.pos[0]); if (!f.isFile) throw CliError("local_io", "${f.path} does not exist", path = f.path)
        if (f.length() > ByosBackup.MAX_TOTAL + 2L * 1024 * 1024) throw CliError("invalid", "${f.name} is too large for a ByOS backup")
        return linkedMapOf<String, Any?>("file" to f.path.replace('\\', '/')) + summary(check(f.readBytes(), f.name))
    }

    private fun askRestore(c: Conn, name: String): Map<String, Any?> {
        val id = reqId()
        putBytes(c, "$inbox/$id.backup-restore", "file $name\n".toByteArray())
        val base = linkedMapOf<String, Any?>("id" to id, "name" to name)
        if (a.has("--no-wait")) return base.apply { put("state", "sent") }
        out.event("prompt_device", linkedMapOf("message" to "Confirm on the HiBy", "id" to id))
        val r = waitFor(c, "$outbox/$id.result", "device_confirm", a.int("--wait-max", 120000).toLong())
            ?: return base.apply { put("state", "pending") }
        val head = r.lineSequence().first(); val state = head.substringBefore(' ')
        if (state == "invalid") throw CliError("invalid", "The HiBy refused the backup: ${head.substringAfter(' ', "")}")
        return base.apply { put("state", state); if (state == "partial") put("detail", head.substringAfter(' ', "")) }
    }

    /** backup-push FILE [--restore] [--no-wait] [--wait-max MS] */
    fun push(): Map<String, Any?> {
        if (a.pos.size != 1) throw CliError("usage", "backup-push needs FILE")
        val f = File(a.pos[0]); if (!f.isFile) throw CliError("local_io", "${f.path} does not exist", path = f.path)
        if (f.length() > ByosBackup.MAX_TOTAL + 2L * 1024 * 1024) throw CliError("invalid", "${f.name} is too large for a ByOS backup")
        val data = f.readBytes()
        val ch = check(data, f.name)
        val name = if (ByosBackup.isBackupName(f.name)) f.name else ByosBackup.importName(ch.info.created)
        return cli.withConn { c ->
            val remote = "${ByosBackup.DIR}/$name"
            putBytes(c, remote, data)
            val res = linkedMapOf<String, Any?>("name" to name, "path" to remote) + summary(ch)
            if (a.has("--restore")) res + askRestore(c, name) else res
        }
    }

    /** backup-restore NAME [--no-wait] [--wait-max MS] */
    fun restore(): Map<String, Any?> { val n = name(); return cli.withConn { c -> askRestore(c, n) } }

    /** backup-delete NAME */
    fun delete(): Map<String, Any?> {
        val n = name()
        return cli.withConn { c -> c.session.delete("${ByosBackup.DIR}/$n", false); linkedMapOf("name" to n, "deleted" to true) }
    }
}
