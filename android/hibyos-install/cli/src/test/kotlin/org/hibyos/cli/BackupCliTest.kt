package org.hibyos.cli

import org.hibyos.install.core.Json
import org.hibyos.install.core.testing.FakeDevice
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.PrintStream

/**
 * Backup commands against the fake HiBy and a fake ByOS shell answering the Companion inbox the
 * way src/backup.inc.c does: ".backup-create" puts a backup in ByOS/backup (the one the HiBy's own
 * code made, sample.tar) and ".backup-restore" answers once the user said yes.
 */
class BackupCliTest {
    private lateinit var dir: File
    private lateinit var dev: FakeDevice
    private var port = 0
    private lateinit var cfg: File
    @Volatile private var shellOn = true
    @Volatile private var answer = "applied"
    @Volatile private var restored: String? = null
    private lateinit var shell: Thread
    private val sample: ByteArray = javaClass.getResourceAsStream("/backup/sample.tar")!!.readBytes()

    class Run(val code: Int, val lines: List<Map<String, Any?>>, val raw: String) {
        val last get() = lines.last()
        fun events(name: String) = lines.filter { it["event"] == name }
        override fun toString() = raw
    }

    @Before fun setUp() {
        dir = File(System.getProperty("java.io.tmpdir"), "byos-cli-baktest/${System.nanoTime()}"); dir.mkdirs()
        dev = FakeDevice(File(dir, "sd"), File(dir, "data")); port = dev.startLocal()
        cfg = File(dir, "config")
        shell = Thread {
            val inbox = File(dev.sd, CompanionCommands.INBOX); val outbox = File(dev.sd, CompanionCommands.OUTBOX)
            while (shellOn) {
                inbox.listFiles()?.filter { !it.name.startsWith(".") }?.forEach { f ->
                    val id = f.name.substringBefore('.')
                    outbox.mkdirs()
                    if (f.name.endsWith(".backup-create")) {
                        val d = File(dev.sd, "ByOS/backup"); d.mkdirs()
                        File(d, "byos-backup-20261215-2321.tar").writeBytes(sample)
                        File(outbox, "$id.result").writeText("created byos-backup-20261215-2321.tar ${sample.size}\n")
                    } else if (f.name.endsWith(".backup-restore")) {
                        restored = f.readText().trim()
                        File(outbox, "$id.result").writeText("$answer\n")
                    }
                    f.delete()
                }
                Thread.sleep(30)
            }
        }.apply { isDaemon = true; start() }
    }

    @After fun tearDown() { shellOn = false; shell.join(2000); dev.stop(); dir.deleteRecursively() }

    private fun run(vararg args: String): Run {
        val out = ByteArrayOutputStream()
        val cli = Cli(ByteArrayInputStream(ByteArray(0)), PrintStream(out, true, "UTF-8"), PrintStream(ByteArrayOutputStream()), emptyMap(),
            ProcessRunner { _, _ -> throw java.io.IOException("no programs in tests") }, retryDelaysMs = listOf(20, 20, 20), pollMs = 20)
        val all = arrayListOf("--config", cfg.path, "--device", "127.0.0.1:$port", "--name", "TESTPC") + args
        val code = cli.run(all.toTypedArray())
        val text = out.toString("UTF-8")
        val lines = text.lines().filter { it.isNotEmpty() }.map { Json.obj(Json.parse(it)) }
        assertEquals(text, if (code == 0) "result" else "error", lines.last()["event"])
        return Run(code, lines, text)
    }

    @Test fun createListPullShow() {
        assertEquals(0, (run("backup-list").last["backups"] as List<*>).size)
        val c = run("backup-create", "--pull", "--out", File(dir, "pc").path)
        assertEquals(c.raw, 0, c.code)
        assertEquals("byos-backup-20261215-2321.tar", c.last["name"])
        val pulled = File(c.last["file"] as String)
        assertTrue(pulled.isFile); assertEquals(sample.size.toLong(), pulled.length())
        assertEquals("ByOS 1.2.0", c.last["version"])
        val l = run("backup-list")
        val items = l.last["backups"] as List<*>
        assertEquals(1, items.size)
        val it0 = items[0] as Map<*, *>
        assertEquals(true, it0["valid"]); assertEquals("user", it0["origin"]); assertEquals("ByOS 1.2.0", it0["version"])
        val s = run("backup-show", pulled.path)
        assertEquals(1L, ((s.last["contents"] as Map<*, *>)["podcasts"] as Number).toLong())
    }

    @Test fun pushRestoresAfterTheHibysConfirmation() {
        val f = File(dir, "from-drive.tar").apply { writeBytes(sample) }
        val r = run("backup-push", f.path, "--restore")
        assertEquals(r.raw, 0, r.code)
        // a renamed file gets a backup name from its own date, so the HiBy lists it
        assertTrue((r.last["name"] as String).matches(Regex("""byos-backup-\d{8}-\d{4}\.tar""")))
        assertTrue(File(dev.sd, "ByOS/backup/${r.last["name"]}").isFile)
        assertEquals("applied", r.last["state"])
        assertEquals("file ${r.last["name"]}", restored)
        assertTrue(r.events("prompt_device").isNotEmpty())
        answer = "declined"
        assertEquals("declined", run("backup-restore", r.last["name"] as String).last["state"])
    }

    @Test fun damagedFilesNeverLeaveTheComputer() {
        val bad = File(dir, "byos-backup-20261215-2321.tar").apply { writeBytes(sample.copyOf(sample.size / 2)) }
        val r = run("backup-push", bad.path)
        assertEquals("invalid", r.last["code"])
        assertTrue(File(dev.sd, "ByOS/backup").listFiles().isNullOrEmpty())
        assertEquals("usage", run("backup-restore", "../etc/passwd").last["code"])
    }

    @Test fun delete() {
        run("backup-create")
        assertEquals(true, run("backup-delete", "byos-backup-20261215-2321.tar").last["deleted"])
        assertEquals(0, (run("backup-list").last["backups"] as List<*>).size)
    }
}
