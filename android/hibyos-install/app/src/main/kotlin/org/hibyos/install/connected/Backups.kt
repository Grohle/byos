package org.hibyos.install.connected

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.hibyos.install.ErrorInfo
import org.hibyos.install.R
import org.hibyos.install.core.backup.ByosBackup
import java.io.ByteArrayOutputStream
import java.io.File
import java.security.MessageDigest

/** One backup in the HiBy's ByOS/backup folder (info read from its first KB; null if unreadable). */
data class HibyBackup(val name: String, val size: Long, val origin: ByosBackup.Origin, val stamp: String, val info: ByosBackup.Info?)

/** A backup taken from the HiBy, waiting to be saved where the user picks (Drive, Files...). */
data class FetchedBackup(val name: String, val data: ByteArray, val checked: ByosBackup.Checked) {
    override fun equals(other: Any?) = other is FetchedBackup && other.name == name && other.data.size == data.size
    override fun hashCode() = name.hashCode()
}

data class BackupState(
    /** null: not looked at yet. */
    val list: List<HibyBackup>? = null,
    val work: Work? = null,
    /** Ready to save: the screen opens the system's "save as" (Google Drive, Files...) for it. */
    val toSave: FetchedBackup? = null,
    /** A string resource and its argument: what the last action did. */
    val done: Pair<Int, String>? = null,
    val error: ErrorInfo? = null,
)

/**
 * ByOS backups on the phone (docs/COMPANION_SYNC.md "Backups", src/backup.inc.c on the HiBy):
 * the whole set-up of the HiBy in one file of its ByOS/backup folder. The HiBy makes them and
 * restores them (after its user says yes, through the Companion inbox); here they are listed,
 * taken to the phone to save with the system's picker (Google Drive, Files...) or share, and a
 * file the user opens goes back to the HiBy to restore. Files are checked with [ByosBackup]
 * before anything is sent. Card work runs through [ConnectedModel.withSession].
 */
class BackupModel(private val env: CompanionEnv, private val sync: ConnectedModel) {
    var state by mutableStateOf(BackupState())
        private set

    @Volatile private var stop = false
    private fun ui(f: (BackupState) -> BackupState) = env.post { state = f(state) }
    private fun fail(e: Throwable) = ui {
        it.copy(work = null, error = when (e) {
            is ByosBackup.BackupException -> ErrorInfo(R.string.byos_bk_err_bad, e.message)
            is SyncException -> if (e.code == SyncException.E_CANCELLED) null else sync.errorOf(e)
            else -> sync.errorOf(e)
        })
    }

    fun cancel() { stop = true }
    fun dismiss() { state = state.copy(done = null, error = null) }
    fun saved(ok: Boolean) { state = state.copy(toSave = null, done = if (ok) R.string.byos_bk_saved to (state.toSave?.name ?: "") else null) }

    private fun reqId(): String = java.lang.Long.toHexString(env.now()) + "-" + (1000 + java.util.Random().nextInt(9000))
    private fun bytes(s: SyncSession, path: String, max: Long): ByteArray {
        val out = ByteArrayOutputStream()
        val st = s.stat(path) ?: throw SyncException(SyncException.E_NOT_FOUND, path)
        if (st.size > max) throw ByosBackup.BackupException("too large")
        s.get(path, 0, out, { stop }) { done, total -> ui { it.copy(work = it.work?.copy(done = (done shr 10).toInt(), total = (total shr 10).toInt())) } }
        return out.toByteArray()
    }
    /** The first KB only: the GET stops once it has it. */
    private fun head(s: SyncSession, path: String): ByteArray? {
        val out = ByteArrayOutputStream()
        try { s.get(path, 0, out, { out.size() >= 1024 }) { _, _ -> } } catch (e: SyncException) {
            if (e.code != SyncException.E_CANCELLED && out.size() < 1024) return null
        }
        return out.toByteArray()
    }
    private fun put(s: SyncSession, path: String, data: ByteArray) {
        s.mkdir(SyncPaths.parent(path), true)
        s.put(Ns.SD, path, data.size.toLong(), MessageDigest.getInstance("SHA-256").digest(data), env.now() / 1000, PutMode.REPLACE,
            { off -> java.io.ByteArrayInputStream(data, off.toInt(), data.size - off.toInt()) }, { stop }) { done ->
            ui { it.copy(work = it.work?.copy(done = (done shr 10).toInt(), total = (data.size shr 10))) }
        }
    }
    /** Waits for the HiBy's answer in the Companion outbox (the user may take a while to tap). */
    private fun answer(s: SyncSession, path: String, maxMs: Long): String? {
        val t0 = env.now()
        while (env.now() - t0 < maxMs && !stop) {
            val st = s.stat(path)
            if (st != null && st.size in 1..4095) {
                val out = ByteArrayOutputStream(); s.get(path, 0, out, { stop }) { _, _ -> }
                try { s.delete(path, false) } catch (e: SyncException) { }
                return out.toString(Charsets.UTF_8.name()).trim()
            }
            env.pause(1000)
        }
        return null
    }

    fun load() {
        stop = false
        state = state.copy(work = Work(R.string.byos_bk_loading), error = null)
        sync.withSession(::fail) { s ->
            val entries = try { s.list(ByosBackup.DIR) } catch (e: SyncException) { if (e.code == SyncException.E_NOT_FOUND) emptyList() else throw e }
            val list = entries.filter { !it.isFolder && ByosBackup.isBackupName(it.name) }
                .sortedWith(compareByDescending<SyncEntry> { ByosBackup.stamp(it.name) }.thenByDescending { it.name })
                .map { e -> HibyBackup(e.name, e.size, ByosBackup.origin(e.name), ByosBackup.stamp(e.name), head(s, "${ByosBackup.DIR}/${e.name}")?.let { ByosBackup.peekInfo(it) }) }
            ui { it.copy(list = list, work = null) }
        }
    }

    /** The HiBy makes a backup now (never with account sign-ins: it leaves the HiBy). */
    fun create() {
        stop = false
        state = state.copy(work = Work(R.string.byos_bk_making), error = null, done = null)
        sync.withSession(::fail) { s ->
            val id = reqId()
            put(s, "${CompanionModel.INBOX}/$id.backup-create", "secrets 0\n".toByteArray())
            val r = answer(s, "${CompanionModel.OUTBOX}/$id.result", 60_000)
            if (r == null) {
                try { s.delete("${CompanionModel.INBOX}/$id.backup-create", false) } catch (e: SyncException) { }
                ui { it.copy(work = null, error = ErrorInfo(R.string.byos_bk_err_noanswer, null, R.string.byos_bk_hint_update)) }
                return@withSession
            }
            val head = r.lineSequence().first()
            if (!head.startsWith("created ")) { ui { it.copy(work = null, error = ErrorInfo(R.string.byos_bk_err_make, head.substringAfter(' '))) }; return@withSession }
            val name = head.split(' ')[1]
            ui { it.copy(work = null, done = R.string.byos_bk_made to name) }
            env.post { load() }
        }
    }

    /** Takes a backup to the phone; the screen then opens the system's "save as" for it. */
    fun fetch(b: HibyBackup) {
        stop = false
        state = state.copy(work = Work(R.string.byos_bk_fetching, 0, (b.size shr 10).toInt()), error = null, done = null)
        sync.withSession(::fail) { s ->
            val data = bytes(s, "${ByosBackup.DIR}/${b.name}", ByosBackup.MAX_TOTAL + (2L shl 20))
            val checked = ByosBackup.check(data)
            ui { it.copy(work = null, toSave = FetchedBackup(b.name, data, checked)) }
        }
    }

    /** Shares a backup taken to the phone (mail, chat, a cloud app). */
    fun share(f: FetchedBackup) {
        val dir = File(env.cacheDir, "share"); dir.mkdirs()
        val file = File(dir, f.name); file.writeBytes(f.data)
        state = state.copy(toSave = null)
        env.share(listOf(file))
    }

    /** Asks the HiBy to restore one of its backups; it shows it and asks its user. */
    fun restore(b: HibyBackup) = askRestore(b.name, null)

    /** A file the user opened (Drive, Files...): checked here, uploaded to ByOS/backup, then restored after the HiBy asks. */
    fun restoreFile(fileName: String, data: ByteArray) {
        val checked = try { ByosBackup.check(data) } catch (e: ByosBackup.BackupException) { fail(e); return }
        val name = if (ByosBackup.isBackupName(fileName)) fileName else ByosBackup.importName(checked.info.created)
        askRestore(name, data)
    }

    private fun askRestore(name: String, upload: ByteArray?) {
        stop = false
        state = state.copy(work = Work(if (upload != null) R.string.byos_bk_sending else R.string.byos_bk_confirm, 0, ((upload?.size ?: 0) shr 10)), error = null, done = null)
        sync.withSession(::fail) { s ->
            if (upload != null) put(s, "${ByosBackup.DIR}/$name", upload)
            val id = reqId()
            ui { it.copy(work = Work(R.string.byos_bk_confirm)) }
            put(s, "${CompanionModel.INBOX}/$id.backup-restore", "file $name\n".toByteArray())
            val r = answer(s, "${CompanionModel.OUTBOX}/$id.result", 180_000)
            val head = r?.lineSequence()?.first() ?: ""
            ui {
                when (head.substringBefore(' ')) {
                    "applied" -> it.copy(work = null, done = R.string.byos_bk_restored to name)
                    "partial" -> it.copy(work = null, done = R.string.byos_bk_partial to head.substringAfter(' ', ""))
                    "declined" -> it.copy(work = null, done = R.string.byos_bk_declined to name)
                    "invalid" -> it.copy(work = null, error = ErrorInfo(R.string.byos_bk_err_bad, head.substringAfter(' ', "")))
                    else -> it.copy(work = null, done = R.string.byos_bk_pending to name)
                }
            }
        }
    }

    fun delete(b: HibyBackup) {
        state = state.copy(work = Work(R.string.byos_bk_loading), error = null, done = null)
        sync.withSession(::fail) { s ->
            s.delete("${ByosBackup.DIR}/${b.name}", false)
            ui { it.copy(work = null, list = it.list?.filter { x -> x.name != b.name }) }
        }
    }
}
