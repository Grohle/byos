package org.hibyos.install.connected

import org.hibyos.install.R
import org.hibyos.install.core.SendItem
import org.hibyos.install.core.backup.ByosBackup
import org.hibyos.install.core.companion.Http
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.nio.file.Files

/**
 * Device › Backups on a fake player whose fake ByOS shell answers the Companion inbox like
 * src/backup.inc.c: list, make, take to the phone, share, restore one of the HiBy's and one
 * opened from a file (Drive), and a damaged file that never reaches the HiBy.
 */
class BackupModelTest {
    private val sample: ByteArray = javaClass.getResourceAsStream("/backup/sample.tar")!!.readBytes()

    private class SyncEnvT(val c: SyncConnector) : SyncEnv {
        override fun connector(): SyncConnector = c
        override val clientName = "Test phone"
        override val cacheDir: File = Files.createTempDirectory("backup-sync").toFile()
        override fun post(f: () -> Unit) = f()
        override fun execute(f: () -> Unit) = f()
        override fun readLibrary(file: File): List<Track> = emptyList()
        override fun pickFiles() {}
        override fun pickFolder() {}
        override fun byosFiles(): List<SendItem>? = null
    }

    /** The phone side; each pause lets the fake HiBy shell look at its inbox. */
    private class Env(val shell: () -> Unit) : CompanionEnv {
        override val http: Http = object : Http { override fun request(method: String, url: String, headers: Map<String, String>, body: ByteArray?) = Http.Resp(404, ByteArray(0), emptyMap()) }
        override val filesDir: File = Files.createTempDirectory("backup-files").toFile()
        override val cacheDir: File = Files.createTempDirectory("backup-cache").toFile()
        override val userAgent = "ByOS-Test"
        override val fromName = "ByOS Android · Test"
        val shared = ArrayList<File>()
        override fun post(f: () -> Unit) = f()
        override fun network(f: () -> Unit) = f()
        override fun openUrl(url: String) {}
        override fun share(files: List<File>) { shared += files }
        override fun now(): Long = 1_765_800_000_000L
        override fun pause(ms: Long) = shell()
    }

    private class Setup(val c: FakeConnector, val env: Env, val m: BackupModel)

    private var answer = "applied"
    private var restored: String? = null

    private fun setup(): Setup {
        val c = FakeConnector()
        c.pairedIds[c.device.deviceId] = PairedDevice(c.device.deviceId, c.device.name, c.device.host)
        val card = c.card
        // the fake ByOS shell (cfgsync.inc.c + backup.inc.c)
        val shell = {
            for (k in card.files.keys.filter { it.startsWith("ByOS/Companion/inbox/") }) {
                val id = SyncPaths.name(k).substringBefore('.')
                val body = String(card.files.remove(k)!!)
                for (d in listOf("ByOS", "ByOS/Companion", "ByOS/Companion/outbox", "ByOS/backup")) card.folders += d
                if (k.endsWith(".backup-create")) {
                    card.files["ByOS/backup/byos-backup-20261215-2321.tar"] = sample
                    card.files["ByOS/Companion/outbox/$id.result"] = "created byos-backup-20261215-2321.tar ${sample.size}\n".toByteArray()
                } else if (k.endsWith(".backup-restore")) {
                    restored = body.trim()
                    card.files["ByOS/Companion/outbox/$id.result"] = "$answer\n".toByteArray()
                }
            }
        }
        val sync = ConnectedModel(SyncEnvT(c))
        sync.autoConnect(force = true)
        assertTrue(sync.state.link is Link.Connected)
        val env = Env(shell)
        return Setup(c, env, BackupModel(env, sync))
    }

    @Test
    fun listMakeFetchAndShare() {
        val s = setup()
        s.m.load()
        assertEquals(emptyList<HibyBackup>(), s.m.state.list)
        s.c.card.folders += listOf("ByOS", "ByOS/backup")
        s.c.card.files["ByOS/backup/byos-backup-auto-20261208-2100.tar"] = sample
        s.c.card.files["ByOS/backup/notes.txt"] = ByteArray(3)
        s.m.create()
        assertEquals(R.string.byos_bk_made to "byos-backup-20261215-2321.tar", s.m.state.done)
        val list = s.m.state.list!!
        assertEquals(listOf("byos-backup-20261215-2321.tar", "byos-backup-auto-20261208-2100.tar"), list.map { it.name })
        assertEquals(ByosBackup.Origin.AUTOMATIC, list[1].origin)
        assertEquals("ByOS 1.2.0", list[0].info?.version)
        s.m.fetch(list[0])
        val f = s.m.state.toSave
        assertNotNull(f)
        assertEquals(sample.size, f!!.data.size)
        assertEquals(1, f.checked.contents[ByosBackup.Kind.PODCASTS])
        s.m.share(f)
        assertEquals("byos-backup-20261215-2321.tar", s.env.shared.single().name)
        assertNull(s.m.state.toSave)
        s.m.delete(list[1])
        assertEquals(1, s.m.state.list!!.size)
        assertNull(s.c.card.files["ByOS/backup/byos-backup-auto-20261208-2100.tar"])
    }

    @Test
    fun restoreOneOfTheHibysAndOneFromAFile() {
        val s = setup()
        s.c.card.folders += listOf("ByOS", "ByOS/backup")
        s.c.card.files["ByOS/backup/byos-backup-20261215-2321.tar"] = sample
        s.m.load()
        s.m.restore(s.m.state.list!![0])
        assertEquals("file byos-backup-20261215-2321.tar", restored)
        assertEquals(R.string.byos_bk_restored, s.m.state.done?.first)
        // from Google Drive, renamed: uploaded under a backup name, then restored
        answer = "declined"
        s.m.restoreFile("My HiBy backup.tar", sample)
        val name = restored!!.removePrefix("file ")
        assertTrue(ByosBackup.isBackupName(name))
        assertTrue(s.c.card.files.containsKey("ByOS/backup/$name"))
        assertEquals(R.string.byos_bk_declined, s.m.state.done?.first)
    }

    @Test
    fun aDamagedFileNeverReachesTheHiby() {
        val s = setup()
        s.m.restoreFile("byos-backup-20261215-2321.tar", sample.copyOf(sample.size / 2))
        assertEquals(R.string.byos_bk_err_bad, s.m.state.error?.title)
        assertNull(restored)
        assertTrue(s.c.card.files.keys.none { it.startsWith("ByOS/") })
    }
}
