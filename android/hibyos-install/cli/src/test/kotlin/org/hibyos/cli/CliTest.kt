package org.hibyos.cli

import org.hibyos.install.core.Json
import org.hibyos.install.core.library.SchemaEntry
import org.hibyos.install.core.library.SqlRow
import org.hibyos.install.core.library.SqlText
import org.hibyos.install.core.library.SqliteWriter
import org.hibyos.install.core.testing.FakeDevice
import org.hibyos.install.core.testing.SynthAudio
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Before
import org.junit.Test
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.InputStream
import java.io.PipedInputStream
import java.io.PipedOutputStream
import java.io.PrintStream
import java.net.ServerSocket
import java.security.KeyPairGenerator
import java.security.MessageDigest
import java.security.Signature

class CliTest {
    private lateinit var dir: File
    private lateinit var dev: FakeDevice
    private var usbPort = 0
    private var wifiPort = 0
    private lateinit var cfg: File

    class Run(val code: Int, val lines: List<Map<String, Any?>>, val raw: String) {
        val last get() = lines.last()
        fun events(name: String) = lines.filter { it["event"] == name }
        override fun toString() = raw
    }

    @Before
    fun setUp() {
        dir = File(System.getProperty("java.io.tmpdir"), "byos-cli-test/${System.nanoTime()}")
        dir.mkdirs()
        dev = FakeDevice(File(dir, "sd"), File(dir, "data"))
        usbPort = dev.startLocal()
        wifiPort = dev.startWifi()
        cfg = File(dir, "config")
    }

    @After
    fun tearDown() {
        dev.stop()
        dir.deleteRecursively()
    }

    private fun run(vararg args: String, stdin: InputStream = ByteArrayInputStream(ByteArray(0)), keys: List<String>? = null,
                    env: Map<String, String> = emptyMap(), runner: ProcessRunner = ProcessRunner { _, _ -> throw java.io.IOException("no programs in tests") },
                    device: String? = "127.0.0.1:$usbPort", heartbeatMs: Long = Out.HEARTBEAT_MS): Run {
        val bout = ByteArrayOutputStream()
        val ps = PrintStream(bout, true, "UTF-8")
        val cli = Cli(stdin, ps, PrintStream(ByteArrayOutputStream()), env, runner,
            keys ?: org.hibyos.install.core.btp.UpdatePackage.RELEASE_KEYS, listOf(20, 20, 20), 20, 3000, heartbeatMs)
        val all = ArrayList<String>()
        all += listOf("--config", cfg.path)
        if (device != null) all += listOf("--device", device)
        all += args
        val code = cli.run(all.toTypedArray())
        val text = bout.toString("UTF-8")
        val lines = text.lines().filter { it.isNotEmpty() }.map { Json.obj(Json.parse(it)) }
        // the contract: first line start, exactly one final result/error, every line versioned
        assertEquals(text, "start", lines.first()["event"])
        assertEquals(text, 1, lines.count { it["event"] == "result" || it["event"] == "error" })
        assertTrue(text, lines.last()["event"] == "result" || lines.last()["event"] == "error")
        assertTrue(lines.all { it["v"] == 1L && it["t"] is Long })
        assertEquals(text, if (code == 0) "result" else "error", lines.last()["event"])
        return Run(code, lines, text)
    }

    private fun sha(b: ByteArray) = MessageDigest.getInstance("SHA-256").digest(b).joinToString("") { "%02x".format(it) }
    private fun data(n: Int, seed: Int = 1) = ByteArray(n) { ((it * 31 + seed * 7) xor (it ushr 9)).toByte() }

    // ------------------------------------------------------------------ basics

    @Test
    fun dfAndJsonLines() {
        val r = run("df")
        assertEquals(0, r.code)
        val d = r.events("device").single()
        assertEquals("usb", d["transport"]); assertEquals("HiBy R3 II", d["name"]); assertEquals("mounted", d["sd_state"])
        assertEquals(true, r.last["ok"]); assertEquals("mounted", r.last["sd_state"]); assertEquals("exfat", r.last["sd_fs"])
        assertEquals(127865454592L, r.last["sd_total"])
    }

    @Test
    fun usageErrors() {
        val r = run("frobnicate")
        assertEquals(1, r.code); assertEquals("usage", r.last["code"])
        assertEquals(1, run("ls", "--bogus").code)
        assertEquals(1, run("put", "only-one").code)
        assertEquals(1, run("ls", "a/../b").code)
    }

    @Test
    fun noDevice() {
        val closed = ServerSocket(0).use { it.localPort }
        val r = run("df", device = "127.0.0.1:$closed")
        assertEquals(2, r.code); assertEquals("no_device", r.last["code"])
        val r2 = run("df", device = null) // no adb, nothing paired
        assertEquals(2, r2.code)
    }

    @Test
    fun humanOutput() {
        val bout = ByteArrayOutputStream()
        val code = Cli(ByteArrayInputStream(ByteArray(0)), PrintStream(bout, true, "UTF-8"), PrintStream(ByteArrayOutputStream()), emptyMap())
            .run(arrayOf("--config", cfg.path, "--device", "127.0.0.1:$usbPort", "--human", "df"))
        assertEquals(0, code)
        val t = bout.toString("UTF-8")
        assertFalse(t.trimStart().startsWith("{"))
        assertTrue(t.contains("Done."))
    }

    @Test
    fun fileOperations() {
        assertEquals(0, run("mkdir", "-p", "Music/New/Album").code)
        File(dev.sd, "Music/New/Album/a.flac").writeBytes(data(10))
        File(dev.sd, "Music/New/.hidden").writeBytes(data(1))
        val ls = run("ls", "Music", "--recursive")
        assertEquals(0, ls.code)
        assertEquals(listOf("Music/New", "Music/New/Album", "Music/New/Album/a.flac"), ls.events("entry").map { it["path"] })
        assertEquals("file", ls.events("entry")[2]["kind"]); assertEquals(10L, ls.events("entry")[2]["size"])
        assertEquals(4, run("ls", "Music/New", "--all").events("entry").size + 2)
        assertEquals(0, run("mv", "Music/New/Album/a.flac", "Music/b.flac").code)
        assertTrue(File(dev.sd, "Music/b.flac").isFile)
        val mvExists = run("mv", "Music/b.flac", "Music/b.flac")
        assertEquals(4, mvExists.code); assertEquals("E_EXISTS", (mvExists.last["btp"] as Map<*, *>)["name"])
        val notEmpty = run("rm", "Music/New")
        assertEquals("E_NOT_EMPTY", (notEmpty.last["btp"] as Map<*, *>)["name"])
        // -r asks first: "no" keeps the folder
        val no = run("rm", "-r", "Music/New", stdin = ByteArrayInputStream("no\n".toByteArray()))
        assertEquals(7, no.code)
        assertEquals("confirm", no.events("prompt").single()["kind"])
        assertTrue(File(dev.sd, "Music/New").isDirectory)
        val yes = run("rm", "-r", "Music/New", stdin = ByteArrayInputStream("{\"answer\": true}\n".toByteArray()))
        assertEquals(0, yes.code)
        assertFalse(File(dev.sd, "Music/New").exists())
        assertEquals(listOf("Music/b.flac"), run("rm", "Music/b.flac", "--yes").last["deleted"])
        val nf = run("rm", "nope")
        assertEquals(4, nf.code); assertEquals(33L, (nf.last["btp"] as Map<*, *>)["code"])
    }

    // ------------------------------------------------------------------ put / get

    @Test
    fun putModes() {
        val f = File(dir, "01 Waterloo.flac"); f.writeBytes(data(300_000))
        val r = run("put", f.path, "Music/ABBA/", "--mkdir")
        assertEquals(r.raw, 0, r.code)
        assertEquals(1L, r.last["written"]); assertEquals(300_000L, r.last["bytes"])
        assertArrayEquals(data(300_000), File(dev.sd, "Music/ABBA/01 Waterloo.flac").readBytes())
        assertTrue(r.events("progress").any { it["op"] == "hash" } && r.events("progress").any { it["op"] == "put" })
        assertEquals(f.lastModified() / 1000, File(dev.sd, "Music/ABBA/01 Waterloo.flac").lastModified() / 1000)
        // CREATE refuses to replace
        val again = run("put", f.path, "Music/ABBA/")
        assertEquals(4, again.code); assertEquals("E_EXISTS", (again.last["btp"] as Map<*, *>)["name"])
        assertEquals("exists", again.events("warn").single()["code"])
        assertEquals("failed", ((again.last["items"] as List<*>)[0] as Map<*, *>)["result"])
        // identical: skipped
        val skip = run("put", f.path, "Music/ABBA/", "--skip-identical")
        assertEquals(0, skip.code); assertEquals(1L, skip.last["skipped"])
        // changed content: skip-identical refuses, overwrite replaces
        f.writeBytes(data(1000, 2))
        assertEquals(4, run("put", f.path, "Music/ABBA/", "--skip-identical").code)
        val over = run("put", f.path, "Music/ABBA/", "--overwrite")
        assertEquals(0, over.code)
        assertArrayEquals(data(1000, 2), File(dev.sd, "Music/ABBA/01 Waterloo.flac").readBytes())
        // exact remote path for one file
        assertEquals(0, run("put", f.path, "Renamed.flac").code)
        assertTrue(File(dev.sd, "Renamed.flac").isFile)
    }

    @Test
    fun putRecursiveAndInvalidNames() {
        val src = File(dir, "Album"); File(src, "CD1").mkdirs()
        File(src, "CD1/01.flac").writeBytes(data(5000)); File(src, "cover.jpg").writeBytes(data(100))
        // decomposed name: sent as NFC
        File(src, "Cancio\u0301n.mp3").writeBytes(data(10))
        val r = run("put", src.path, "Music", "--recursive")
        assertEquals(r.raw, 0, r.code)
        assertEquals(3L, r.last["written"])
        assertTrue(File(dev.sd, "Music/Album/CD1/01.flac").isFile)
        assertTrue(File(dev.sd, "Music/Album").list()!!.any { it == "Canci\u00f3n.mp3" || it == "Cancio\u0301n.mp3" })
        File(src, ".secret").writeBytes(data(1))
        val bad = run("put", src.path, "Other", "--recursive")
        assertEquals(1, bad.code)
        assertEquals("hidden", ((bad.last["invalid"] as List<*>)[0] as Map<*, *>)["reason"])
        assertFalse(File(dev.sd, "Other").exists()) // nothing sent
    }

    @Test
    fun putResumesAfterDroppedConnection() {
        val content = data(1_000_000, 3)
        val f = File(dir, "big.flac"); f.writeBytes(content)
        dev.dropPutAfter = 200_000
        val r = run("put", f.path, "big.flac")
        assertEquals(r.raw, 0, r.code)
        val resumed = r.events("warn").single { it["code"] == "resumed" }
        assertEquals(262144L, resumed["offset"])
        assertTrue(r.events("warn").any { it["code"] == "reconnecting" })
        assertArrayEquals(content, File(dev.sd, "big.flac").readBytes())
        assertTrue(dev.log.any { it.startsWith("DROPPED") })
        assertTrue(dev.sd.list()!!.none { it.endsWith(".part") })
    }

    @Test
    fun sdUnavailable() {
        dev.sdState = 2
        val f = File(dir, "x.mp3"); f.writeBytes(data(10))
        val r = run("put", f.path, "x.mp3")
        assertEquals(4, r.code); assertEquals("E_SD_UNAVAILABLE", (r.last["btp"] as Map<*, *>)["name"])
        val df = run("df")
        assertEquals(0, df.code); assertEquals("usb_storage", df.last["sd_state"]); assertEquals(0L, df.last["sd_total"])
        assertEquals("unavailable", df.events("device").single()["sd_state"])
    }

    @Test
    fun getVerifiesAndResumes() {
        val content = data(400_000, 5)
        File(dev.sd, "Music").mkdirs()
        val remote = File(dev.sd, "Music/song.flac"); remote.writeBytes(content); remote.setLastModified(1767225600000)
        val dst = File(dir, "out/song.flac")
        val r = run("get", "Music/song.flac", dst.path)
        assertEquals(r.raw, 0, r.code)
        assertArrayEquals(content, dst.readBytes())
        assertEquals(sha(content), ((r.last["items"] as List<*>)[0] as Map<*, *>)["sha256"])
        assertEquals(1767225600000, dst.lastModified())
        // existing file is kept without --overwrite
        assertEquals(5, run("get", "Music/song.flac", dst.path).code)
        // a leftover part with the same remote size and mtime resumes
        dst.delete()
        val part = File(dst.path + ".byos-part"); part.writeBytes(content.copyOf(100_000))
        File(part.path + ".json").writeText("{\"path\":\"Music/song.flac\",\"size\":400000,\"mtime\":1767225600}")
        val r2 = run("get", "Music/song.flac", dst.path)
        assertEquals(0, r2.code)
        assertEquals(100000L, r2.events("warn").single { it["code"] == "resumed" }["offset"])
        assertArrayEquals(content, dst.readBytes())
        assertFalse(part.exists())
        // recursive into a folder
        val r3 = run("get", "Music", File(dir, "tree").path + File.separator, "--recursive")
        assertEquals(0, r3.code)
        assertArrayEquals(content, File(dir, "tree/Music/song.flac").readBytes())
    }

    @Test
    fun cancelDownload() {
        File(dev.sd, "huge.bin").writeBytes(data(4_000_000))
        dev.getDelayMs = 30
        val pin = PipedInputStream(); val pout = PipedOutputStream(pin)
        Thread { Thread.sleep(400); pout.write("{\"cancel\": true}\n".toByteArray()); pout.flush() }.start()
        val r = run("get", "huge.bin", File(dir, "huge.bin").path, stdin = pin)
        assertEquals(r.raw, 7, r.code)
        assertEquals("cancelled", r.last["code"])
        assertTrue(dev.log.contains("CANCEL"))
    }

    // ------------------------------------------------------------------ pairing and Wi-Fi

    private fun pair(code: (String) -> String): Run {
        val pin = PipedInputStream(); val pout = PipedOutputStream(pin)
        Thread {
            val deadline = System.currentTimeMillis() + 5000
            while (dev.lastSas == null && System.currentTimeMillis() < deadline) Thread.sleep(10)
            pout.write((code(dev.lastSas ?: "") + "\n").toByteArray()); pout.flush()
        }.start()
        return run("--name", "Test PC", "connect", "--pair", stdin = pin, device = "127.0.0.1:$wifiPort")
    }

    @Test
    fun pairingThenEncryptedSessions() {
        // not paired: refused before anything else
        val before = run("df", device = "127.0.0.1:$wifiPort")
        assertEquals(3, before.code); assertEquals("auth", before.last["code"])
        // pairing closed on the HiBy
        val closed = pair { it }
        assertEquals(4, closed.code); assertEquals("E_PAIR_CLOSED", (closed.last["btp"] as Map<*, *>)["name"])
        dev.lastSas = null
        dev.pairingOpen = true
        val p = pair { it }
        assertEquals(p.raw, 0, p.code)
        val prompt = p.events("prompt").single()
        assertEquals("pair_code", prompt["kind"]); assertEquals(6L, prompt["digits"]); assertEquals("HiBy R3 II", prompt["device"])
        assertEquals("pair_wait", p.events("progress").single()["op"])
        assertEquals(true, p.last["paired"]); assertEquals(true, p.last["encrypted"]); assertEquals("wifi", p.last["transport"])
        assertTrue(dev.log.contains("PAIRED Test PC"))
        val devices = Json.arr(Json.parse(File(cfg, "devices.json").readText()))
        assertEquals(1, devices.size)
        assertEquals(dev.deviceId.joinToString("") { "%02x".format(it) }, Json.obj(devices[0])["id"])
        assertTrue(File(cfg, "client.key").length() == 32L)
        // reconnect: AUTH, encrypted file operations
        val f = File(dir, "w.flac"); f.writeBytes(data(150_000, 9))
        val put = run("put", f.path, "w.flac", device = "127.0.0.1:$wifiPort")
        assertEquals(put.raw, 0, put.code)
        assertArrayEquals(data(150_000, 9), File(dev.sd, "w.flac").readBytes())
        val st = run("status", device = "127.0.0.1:$wifiPort")
        assertEquals(0, st.code); assertEquals(true, st.last["encrypted"]); assertEquals("wifi", st.last["transport"])
        assertEquals(87L, st.last["battery"])
        // discovery finds it; --device wifi uses the announce
        val udp = dev.startDiscovery(wifiPort)
        val list = run("devices", "--wifi-only", "--wait", "500", "--discovery", "127.0.0.1:$udp", device = null)
        assertEquals(0, list.code)
        val d = list.events("device").single()
        assertEquals(true, d["paired"]); assertEquals(true, d["reachable"]); assertEquals(1L, list.last["count"])
        val w = run("df", "--discovery", "127.0.0.1:$udp", device = "wifi")
        assertEquals(w.raw, 0, w.code)
        assertEquals("wifi", w.events("device").single()["transport"])
        // the default device is the most recently used paired one
        assertEquals(0, run("df", "--discovery", "127.0.0.1:$udp", device = null).code)
        // forget: the next connection needs pairing again
        assertEquals(0, run("connect", "--forget", device = null).code)
        assertEquals(3, run("df", device = "127.0.0.1:$wifiPort").code)
    }

    @Test
    fun pairingWrongCodeAndDeny() {
        dev.pairingOpen = true
        val wrong = pair { if (it == "000000") "111111" else "000000" }
        assertEquals(3, wrong.code); assertEquals("code does not match", wrong.last["message"])
        Thread.sleep(100)
        assertTrue(dev.log.contains("PAIRFAIL mismatch"))
        assertFalse(File(cfg, "devices.json").exists())
        dev.lastSas = null
        dev.allowPairing = false
        val denied = pair { it }
        assertEquals(8, denied.code); assertEquals("rejected", denied.last["code"])
    }

    // ------------------------------------------------------------------ trust comes from the transport, not from the device

    private fun pairOk() {
        dev.pairingOpen = true
        val p = pair { it }
        assertEquals(p.raw, 0, p.code)
        dev.pairingOpen = false
    }

    private fun deadUdpPort() = java.net.DatagramSocket(0).use { it.localPort }

    @Test
    fun impostorClaimingUsbOverWifiIsRefused() {
        pairOk()
        val udp = dev.startDiscovery(wifiPort)
        dev.claimLocal = true // a device on the network that says "local": no AUTH and cleartext, if believed
        val f = File(dir, "secret.flac"); f.writeBytes(data(5000))
        dev.log.clear()
        val r = run("put", f.path, "secret.flac", "--discovery", "127.0.0.1:$udp", device = "wifi")
        assertEquals(r.raw, 4, r.code)
        assertEquals("E_PROTO", (r.last["btp"] as Map<*, *>)["name"])
        assertTrue(r.raw, (r.last["message"] as String).contains("claims a USB session"))
        assertFalse(dev.log.contains("PUT_BEGIN"))
        assertFalse(File(dev.sd, "secret.flac").exists())
        // the default device (the paired one, found by discovery) and pairing over Wi-Fi: refused too
        assertEquals(4, run("df", "--discovery", "127.0.0.1:$udp", device = null).code)
        assertEquals(4, run("connect", "--pair", "--discovery", "127.0.0.1:$udp", device = "wifi").code)
        // an explicit loopback address is the adb-forward path: it may run without AUTH
        val usb = run("df", device = "127.0.0.1:$wifiPort")
        assertEquals(usb.raw, 0, usb.code)
        assertEquals("usb", usb.events("device").single()["transport"])
    }

    @Test
    fun anotherDeviceAtTheStoredAddressIsRefused() {
        pairOk()
        val other = FakeDevice(File(dir, "sd2"), File(dir, "data2"))
        try {
            val otherPort = other.startWifi()
            val devices = File(cfg, "devices.json")
            devices.writeText(devices.readText().replace("127.0.0.1:$wifiPort", "127.0.0.1:$otherPort"))
            val r = run("df", "--discovery", "127.0.0.1:${deadUdpPort()}", device = "wifi")
            assertEquals(r.raw, 3, r.code)
            assertTrue(r.raw, (r.last["message"] as String).contains("different device"))
            assertFalse(other.log.contains("AUTH_INIT"))
        } finally {
            other.stop()
        }
    }

    @Test
    fun identityChangedOnlyWhenAuthFinishDoesNotOpen() {
        pairOk()
        dev.failAuthFinish = true
        val bad = run("df", device = "127.0.0.1:$wifiPort")
        assertEquals(bad.raw, 3, bad.code)
        assertTrue(bad.raw, (bad.last["message"] as String).contains("could not prove its identity"))
        // a link that stalls after AUTH_FINISH is a timeout, not an impostor
        dev.failAuthFinish = false
        dev.stallAfterAuthFinish = true
        val slow = run("--timeout", "800", "df", device = "127.0.0.1:$wifiPort")
        assertEquals(slow.raw, 9, slow.code)
        assertEquals("timeout", slow.last["code"])
    }

    @Test
    fun firmwareAtTheRootOnlyOverUsb() {
        val fw = File(dir, "r3ii_2025.UPT"); fw.writeBytes(data(3000))
        // known to be Wi-Fi before connecting: refused before hashing or connecting
        val w = run("put", fw.path, "/", "--discovery", "127.0.0.1:${deadUdpPort()}", device = "wifi")
        assertEquals(w.raw, 1, w.code); assertEquals("usage", w.last["code"])
        assertTrue(w.events("progress").isEmpty())
        // a network session found out only after connecting: refused before any PUT
        pairOk()
        dev.log.clear()
        val w2 = run("put", fw.path, "/", device = "127.0.0.1:$wifiPort")
        assertEquals(w2.raw, 1, w2.code)
        assertFalse(dev.log.contains("PUT_BEGIN"))
        // in a folder over Wi-Fi: allowed; at the root over USB: allowed
        assertEquals(0, run("put", fw.path, "Backup/", "--mkdir", device = "127.0.0.1:$wifiPort").code)
        val u = run("put", fw.path, "/")
        assertEquals(u.raw, 0, u.code)
        assertTrue(File(dev.sd, "r3ii_2025.UPT").isFile)
    }

    @Test
    fun getRefusesNamesThatLeaveTheFolder() {
        File(dev.sd, "Music").mkdirs(); File(dev.sd, "Music/a.flac").writeBytes(data(10))
        for (evil in listOf("..", "..\\..\\evil.bat", "x/../../evil.bat", "C:evil.bat")) {
            dev.extraListName = evil
            val r = run("get", "Music", File(dir, "tree").path + File.separator, "--recursive")
            assertEquals(r.raw, 4, r.code)
            assertEquals("E_PROTO", (r.last["btp"] as Map<*, *>)["name"])
        }
        assertFalse(File(dir, "evil.bat").exists()); assertFalse(File(dir.parentFile, "evil.bat").exists())
        // hidden names are fine in a listing
        dev.extraListName = ".hidden"
        assertEquals(0, run("ls", "Music", "--all").code)
        for (ok in listOf("a.flac", ".x", "Canción")) assertNull(ok, org.hibyos.install.core.btp.BtpPaths.checkName(ok))
        for (bad in listOf("", ".", "..", "...", "a/b", "a\\b", "c:", "a\u0001")) assertNotNull(bad, org.hibyos.install.core.btp.BtpPaths.checkName(bad))
    }

    @Test
    fun pingDuringUploadDoesNotStall() {
        dev.pingDuringPut = true
        val f = File(dir, "p.flac"); f.writeBytes(data(1_000_000, 7))
        val r = run("--timeout", "3000", "put", f.path, "p.flac")
        assertEquals(r.raw, 0, r.code)
        assertTrue(r.events("warn").none { it["code"] == "reconnecting" })
        assertTrue(dev.log.contains("PING")); assertTrue(dev.log.contains("PONG"))
        assertArrayEquals(data(1_000_000, 7), File(dev.sd, "p.flac").readBytes())
    }

    @Test
    fun heartbeatRepeatsProgressDuringLongWaits() {
        dev.putReadyDelayMs = 900
        val f = File(dir, "h.flac"); f.writeBytes(data(1000))
        val r = run("put", f.path, "h.flac", heartbeatMs = 100)
        assertEquals(r.raw, 0, r.code)
        val waits = r.events("progress").filter { it["op"] == "put" && it["done"] == 0L }
        assertTrue(r.raw, waits.size >= 4)
        assertEquals("result", r.lines.last()["event"])
    }

    // ------------------------------------------------------------------ USB through adb

    @Test
    fun usbThroughAdb() {
        val calls = ArrayList<List<String>>()
        val runner = ProcessRunner { cmd, _ ->
            calls += cmd
            when (cmd.drop(1).filter { it != "-s" && it != "SER123" }.firstOrNull()) {
                "devices" -> 0 to "List of devices attached\nSER123\tdevice product:r3 model:R3II transport_id:1\n\n"
                "forward" -> 0 to ""
                "shell" -> 0 to ""
                else -> 1 to "?"
            }
        }
        val env = mapOf("ADB" to "fake-adb")
        val r = run("--local-port", usbPort.toString(), "df", env = env, runner = runner, device = "usb")
        assertEquals(r.raw, 0, r.code)
        val d = r.events("device").single()
        assertEquals("usb", d["transport"]); assertEquals("SER123", d["serial"])
        assertTrue(calls.any { it.containsAll(listOf("forward", "tcp:$usbPort", "tcp:7340")) })
        assertTrue(calls.any { it.contains("--remove") })
        // default device: the one USB device
        assertEquals(0, run("--local-port", usbPort.toString(), "df", env = env, runner = runner, device = null).code)
        // nothing listening: daemon not running
        val closed = ServerSocket(0).use { it.localPort }
        val nr = run("--local-port", closed.toString(), "df", env = env, runner = runner, device = "usb")
        assertEquals(2, nr.code)
        assertEquals("daemon_not_running", nr.events("warn").single()["code"])
        // adb missing
        val na = run("df", device = "usb")
        assertEquals(2, na.code)
        assertTrue((na.last["message"] as String).contains("adb"))
    }

    // ------------------------------------------------------------------ the remembered HiBy ("ByOS link")

    /** adb as the HiBy answers it: [port] is what `forward tcp:0` gives, `hibysync id` prints the id. */
    private fun adbRunner(calls: MutableList<List<String>>, port: () -> Int, onServe: () -> Unit = {}) = ProcessRunner { cmd, _ ->
        calls += cmd
        val args = cmd.drop(1).filter { it != "-s" && it != "SER123" }
        when (args.firstOrNull()) {
            "devices" -> 0 to "List of devices attached\nSER123\tdevice product:r3 model:R3II transport_id:1\n\n"
            "forward" -> 0 to if (args.contains("--remove")) "" else "${port()}\n"
            "shell" -> when {
                args[1].contains("exec \$b id") -> 0 to dev.deviceId.joinToString("") { "%02x".format(it) } + "\n"
                args[1].contains("serve") -> { onServe(); 0 to "" }
                else -> 0 to ""
            }
            else -> 1 to "?"
        }
    }

    @Test
    fun usbHibyWithSyncStoppedIsListedByItsId() {
        // before: no id, "reachable": false, so the app showed an unusable second entry
        val closed = ServerSocket(0).use { it.localPort }
        val calls = ArrayList<List<String>>()
        val r = run("devices", "--usb-only", env = mapOf("ADB" to "fake-adb"), runner = adbRunner(calls, { closed }), device = null)
        assertEquals(r.raw, 0, r.code)
        val d = r.events("device").single()
        assertEquals(dev.deviceId.joinToString("") { "%02x".format(it) }, d["id"])
        assertEquals(true, d["reachable"]); assertEquals(false, d["paired"]); assertEquals("sync_not_running", d["state"])
        // not remembered: ByOS Sync is not started behind the user's back
        assertFalse(calls.any { c -> c.any { it.contains("serve") } })
    }

    @Test
    fun rememberedUsbHibyGetsSyncStartedAndIsListedOnce() {
        pairOk()
        val closed = ServerSocket(0).use { it.localPort }
        var running = false
        val calls = ArrayList<List<String>>()
        val runner = adbRunner(calls, { if (running) usbPort else closed }) { running = true }
        val r = run("devices", "--wait", "300", "--discovery", "127.0.0.1:${deadUdpPort()}", env = mapOf("ADB" to "fake-adb"), runner = runner, device = null)
        assertEquals(r.raw, 0, r.code)
        val list = r.events("device")
        // one entry: the USB one, not also the remembered Wi-Fi record "not connected"
        assertEquals(r.raw, 1, list.size)
        val d = list.single()
        assertEquals("usb", d["transport"]); assertEquals(true, d["reachable"]); assertEquals(true, d["paired"])
        assertEquals(true, d["started"]); assertNull(d["state"]); assertEquals("mounted", d["sd_state"])
        assertTrue(calls.any { c -> c.any { it.contains("serve --idle-exit 300 --detach") } })
        // --no-start leaves it as it is
        running = false
        val n = run("devices", "--usb-only", "--no-start", env = mapOf("ADB" to "fake-adb"), runner = runner, device = null)
        assertEquals("sync_not_running", n.events("device").single()["state"])
        assertFalse(running)
    }

    @Test
    fun rememberedWifiHibyIsCheckedAtItsLastAddress() {
        pairOk()
        // no UDP answer (a firewall, or broadcasts dropped): before, always "not connected"
        val r = run("devices", "--wifi-only", "--wait", "300", "--discovery", "127.0.0.1:${deadUdpPort()}", device = null)
        assertEquals(r.raw, 0, r.code)
        val d = r.events("device").single()
        assertEquals(true, d["reachable"]); assertEquals(true, d["paired"]); assertEquals("127.0.0.1:$wifiPort", d["address"])
        assertEquals("mounted", d["sd_state"]); assertTrue(d["last_seen"] is Long)
        // gone from its address: still listed (remembered), not reachable
        val closed = ServerSocket(0).use { it.localPort }
        val devices = File(cfg, "devices.json")
        devices.writeText(devices.readText().replace("127.0.0.1:$wifiPort", "127.0.0.1:$closed"))
        val off = run("devices", "--wifi-only", "--wait", "300", "--discovery", "127.0.0.1:${deadUdpPort()}", device = null)
        val o = off.events("device").single()
        assertEquals(false, o["reachable"]); assertEquals(true, o["paired"]); assertEquals("HiBy R3 II", o["name"])
    }

    // ------------------------------------------------------------------ library database

    private fun schema(): List<SchemaEntry> {
        val text = javaClass.getResource("/library/r3ii_2025_schema.sql")?.readText()
            ?: File(System.getenv("HIBYOS_REPO_HINT") ?: "../../..", "android/hibyos-install/core/src/test/resources/library/r3ii_2025_schema.sql").readText()
        val lines = text.lines().filter { it.isNotEmpty() }
        return lines.chunked(2).map { (h, s) -> val p = h.removePrefix("-- ").split(' '); SchemaEntry(p[0], p[1], p[2], 1, s.removeSuffix(";").ifEmpty { null }) }
    }

    @Test
    fun libraryRoundTrip() {
        // the device's live library
        dev.liveDb.parentFile.mkdirs()
        SqliteWriter(dev.liveDb).write(schema()) { if (it == "VERSION_TABLE") listOf(SqlRow(1, listOf(20181015L))) else if (it == "M3U_TABLE")
            listOf(SqlRow(1, listOf(1L, SqlText("a:\\Mezclas\\m.m3u\u0000"), SqlText("m.m3u\u0000"), SqlText("M")))) else emptyList() }
        val snap = File(dir, "snap.db")
        val pull = run("db-pull", snap.path)
        assertEquals(pull.raw, 0, pull.code)
        assertEquals(sha(dev.liveDb.readBytes()), pull.last["sha256"])
        assertTrue(File(snap.path + ".json").isFile)
        // build from synthetic music
        val music = File(dir, "card")
        SynthAudio.write(music, "Band/LP/01.flac", SynthAudio.flac(SynthAudio.Tags("One", "Band", "LP")))
        SynthAudio.write(music, "Band/LP/02.mp3", SynthAudio.mp3(SynthAudio.Tags("Two", "Band", "LP")))
        SynthAudio.write(music, "x.ogg", ByteArray(10))
        val newDb = File(dir, "new.db")
        val b = run("db-build", "--base", snap.path, "--music", music.path, "--out", newDb.path, "--report", File(dir, "rep.json").path, device = null)
        assertEquals(b.raw, 0, b.code)
        assertEquals(3L, b.last["tracks"]); assertEquals(2L, b.last["albums"]); assertEquals(pull.last["sha256"], b.last["base_sha256"])
        assertEquals("no_tags", b.events("warn").single()["code"])
        assertTrue(b.events("progress").any { it["op"] == "scan" })
        assertTrue(File(dir, "rep.json").readText().contains("kept_tables"))
        // push: stages it
        val push = run("db-push", newDb.path)
        assertEquals(push.raw, 0, push.code)
        assertEquals(true, push.last["staged"]); assertEquals(true, push.last["restart_needed"])
        assertArrayEquals(newDb.readBytes(), File(dev.data, "hibymod/sync/db/staged.db").readBytes())
        // the library changed on the HiBy: stale
        dev.liveDb.appendBytes(ByteArray(4096))
        val stale = run("db-push", newDb.path)
        assertEquals(4, stale.code)
        assertEquals("E_DB_STALE", (stale.last["btp"] as Map<*, *>)["name"])
        assertTrue((stale.last["message"] as String).contains("pull and build again"))
        assertEquals(0, run("db-push", newDb.path, "--force").code)
        // no base revision at all
        File(newDb.path + ".json").delete()
        assertEquals(1, run("db-push", newDb.path).code)
        val st = run("status")
        assertEquals(true, (st.last["db"] as Map<*, *>)["staged"])
    }

    // ------------------------------------------------------------------ Library, Organize and Send to HiBy (OrganizeCommands)

    @Test
    fun mediaListsPodcastsBooksAndVideos() {
        SynthAudio.write(dev.sd, "Podcasts/Radio Show/2026-12-01 First one.mp3", ByteArray(1000))
        SynthAudio.write(dev.sd, "Podcasts/Radio Show/2026-12-08 Second one.mp3", ByteArray(2000))
        SynthAudio.write(dev.sd, "Podcasts/.stream/0000abcd.mp3", ByteArray(10))
        SynthAudio.write(dev.sd, "Podcasts/ByOS Podcasts.opml", """<opml><body><outline type="rss" text="Radio Show" xmlUrl="https://x/feed"/>
            <outline type="rss" text="Not &amp; Downloaded" xmlUrl="https://y/feed"/></body></opml>""".toByteArray())
        SynthAudio.write(dev.sd, "Audiobooks/Dune/01.mp3", ByteArray(500))
        SynthAudio.write(dev.sd, "Audiobooks/Dune/02.mp3", ByteArray(500))
        SynthAudio.write(dev.sd, "Audiobooks/Single.m4b", ByteArray(700))
        SynthAudio.write(dev.sd, "Books/Frank Herbert - Dune.epub", ByteArray(300))
        SynthAudio.write(dev.sd, "Books/notes.txt", ByteArray(30))
        SynthAudio.write(dev.sd, "Video/Clips/Concert.mp4", ByteArray(900))
        val r = run("media-ls")
        assertEquals(r.raw, 0, r.code)
        assertEquals(2L, r.last["podcasts"]); assertEquals(2L, r.last["episodes"]); assertEquals(2L, r.last["audiobooks"])
        assertEquals(2L, r.last["ebooks"]); assertEquals(1L, r.last["videos"])
        val doc = Json.obj(Json.parse(File(r.last["file"] as String).readText()))
        val pods = Json.arr(doc["podcasts"]).map { Json.obj(it) }
        val show = pods.first { it["show"] == "Radio Show" }
        assertEquals(true, show["subscribed"]); assertEquals("https://x/feed", show["feed"])
        val eps = Json.arr(show["episodes"]).map { Json.obj(it) }
        assertEquals(listOf("Second one", "First one"), eps.map { it["title"] }); assertEquals("2026-12-08", eps[0]["date"])
        assertEquals(0, Json.arr(pods.first { it["show"] == "Not & Downloaded" }["episodes"]).size)
        val eb = Json.arr(doc["ebooks"]).map { Json.obj(it) }.first { it["format"] == "EPUB" }
        assertEquals("Frank Herbert", eb["author"]); assertEquals("Dune", eb["title"])
        assertEquals(setOf("Dune", "Single"), Json.arr(doc["audiobooks"]).map { Json.obj(it)["name"] }.toSet())
    }

    @Test
    fun organizeScanFetchApplyStagesTheRegeneratedLibrary() {
        // a library as the HiBy built it, with two spellings of one artist
        dev.liveDb.parentFile.mkdirs()
        SqliteWriter(dev.liveDb).write(schema()) { if (it == "VERSION_TABLE") listOf(SqlRow(1, listOf(20181015L))) else emptyList() }
        val base = File(dir, "base.db")
        run("db-pull", base.path)
        val music = File(dir, "card")
        SynthAudio.write(music, "Music/ACDC/Back/01.flac", SynthAudio.flac(SynthAudio.Tags("Hells Bells", "ACDC", "Back in Black")))
        SynthAudio.write(music, "Music/ACDC/Back/02.flac", SynthAudio.flac(SynthAudio.Tags("Shoot", "AC/DC", "Back in Black")))
        SynthAudio.write(music, "Music/Muse/Abs/01.flac", SynthAudio.flac(SynthAudio.Tags("Apocalypse", "Muse", "Absolution")))
        val built = File(dir, "built.db")
        assertEquals(0, run("db-build", "--base", base.path, "--music", music.path, "--sd-root", music.path, "--out", built.path, device = null).code)
        built.copyTo(dev.liveDb, overwrite = true)
        music.copyRecursively(dev.sd, overwrite = true)
        val idx = run("lib-index", "--pull")
        assertEquals(idx.raw, 0, idx.code)
        val id = dev.deviceId.joinToString("") { "%02x".format(it) }
        // scan: no device needed with --device-id
        val scan = run("org-scan", "--device-id", id, device = null)
        assertEquals(scan.raw, 0, scan.code)
        assertEquals(1L, scan.last["artist_groups"]); assertEquals(2L, scan.last["covers_missing"]); assertEquals(3L, scan.last["lyrics_missing"])
        val doc = Json.obj(Json.parse(File(scan.last["file"] as String).readText()))
        val g = Json.obj(Json.arr(doc["artists"]).single())
        assertEquals(100L, Json.obj(Json.arr(g["variants"]).single())["pct"])
        // fetch without network: every item "not_found", nothing breaks
        val fetch = run("org-fetch", "--kind", "lyrics", "--device-id", id, env = mapOf("BYOS_META_OFFLINE" to "1"), device = null)
        assertEquals(fetch.raw, 0, fetch.code); assertEquals(3L, fetch.last["not_found"]); assertEquals(3, fetch.events("entry").size)
        // a cover and lyrics as if found
        val covers = Json.arr(doc["covers"]).map { Json.obj(it) }
        val muse = covers.first { it["folder"] == "Music/Muse/Abs" }
        File(cfg, "cache/organize/$id/found/covers").mkdirs()
        File(cfg, "cache/organize/$id/found/covers/${muse["key"]}.jpg").writeBytes(byteArrayOf(0xff.toByte(), 0xd8.toByte(), 1, 2, 3, 4, 5, 6, 7, 8))
        val song = Json.arr(doc["lyrics"]).map { Json.obj(it) }.first { (it["path"] as String).endsWith("Back/01.flac") }
        File(cfg, "cache/organize/$id/found/lyrics").mkdirs()
        File(cfg, "cache/organize/$id/found/lyrics/${song["key"]}.lrc").writeText("[00:01.00]Hells bells\n")
        // a song whose .lrc is already on the card (the Music app's) but not in the database: kept, only linked
        val song2 = Json.arr(doc["lyrics"]).map { Json.obj(it) }.first { (it["path"] as String).endsWith("Back/02.flac") }
        File(cfg, "cache/organize/$id/found/lyrics/${song2["key"]}.lrc").writeText("[00:01.00]found online\n")
        File(dev.sd, "Music/ACDC/Back/02.lrc").writeText("[00:01.00]the user's own\n")
        val g1 = Json.obj(Json.arr(g["variants"]).single())["name"] as String
        val plan = File(dir, "plan.json")
        plan.writeText(JsonOut.encode(linkedMapOf("aliases" to mapOf(g1 to g["canonical"]), "covers" to listOf(muse["key"]), "lyrics" to listOf(song["key"], song2["key"]))))
        val liveBefore = dev.liveDb.readBytes()
        val ap = run("org-apply", "--plan", plan.path)
        assertEquals(ap.raw, 0, ap.code)
        assertEquals(true, ap.last["staged"]); assertEquals(true, ap.last["restart_needed"]); assertEquals(1L, ap.last["covers_put"]); assertEquals(1L, ap.last["lyrics_put"]); assertEquals(1L, ap.last["lyrics_kept"])
        assertTrue(File(dev.sd, "Music/Muse/Abs/cover.jpg").isFile)
        assertEquals("[00:01.00]Hells bells\n", File(dev.sd, "Music/ACDC/Back/01.lrc").readText())
        assertEquals("[00:01.00]the user's own\n", File(dev.sd, "Music/ACDC/Back/02.lrc").readText())
        // the old library is kept on this computer, the live one untouched until the restart
        assertArrayEquals(liveBefore, File(ap.last["backup"] as String).readBytes())
        assertArrayEquals(liveBefore, dev.liveDb.readBytes())
        val staged = File(dev.data, "hibymod/sync/db/staged.db")
        val after = org.hibyos.install.core.library.LibraryIndex.fromSnapshot(staged, null)
        assertEquals(2, after.artists.size)
        assertTrue(after.tracks.first { it.path.endsWith("Abs/01.flac") }.hasArt)
        assertTrue(after.tracks.first { it.path.endsWith("Back/01.flac") }.lyrics)
        assertTrue(after.tracks.first { it.path.endsWith("Back/02.flac") }.lyrics)
        // the app's cached index already shows it; the renames are kept for the next time
        assertTrue(File(cfg, "cache/library/$id/index.json").readText().contains("\"lrc\":true"))
        assertTrue(File(cfg, "cache/organize/$id/aliases.json").readText().contains(g1.replace("/", "\\/")) ||
            File(cfg, "cache/organize/$id/aliases.json").readText().contains(g1))
        // a plan made for another HiBy is refused
        assertEquals(1, run("org-apply", "--plan", plan.path, "--device-id", "0000000000000000").code)
    }

    // ------------------------------------------------------------------ updates

    private fun signedRelease(version: String, tar: ByteArray, keyHex: (String) -> Unit, restart: String = "shell"): ByteArray {
        val kp = KeyPairGenerator.getInstance("Ed25519").generateKeyPair()
        val pub = kp.public.encoded.takeLast(32).toByteArray()
        keyHex(pub.joinToString("") { "%02x".format(it) })
        val zeros = "0".repeat(128)
        val text = """{"format": 1, "product": "hibyos", "version": "$version", "min_version": "0.6.0", "restart": "$restart",
 "payload": {"name": "hibyos-payload-$version.tar", "url": "https://github.com/Grohle/hibyos/releases/download/v$version/hibyos-payload-$version.tar",
 "size": ${tar.size}, "sha256": "${sha(tar)}", "compression": "none"}, "signature": "ed25519:$zeros"}"""
        val sig = Signature.getInstance("Ed25519").apply { initSign(kp.private); update(text.toByteArray()) }.sign()
        return text.replace(zeros, sig.joinToString("") { "%02x".format(it) }).toByteArray()
    }

    @Test
    fun updateSendAndInstall() {
        val tar = data(200_000, 4)
        var key = ""
        val json = signedRelease("0.8.1", tar, { key = it })
        dev.updateKeys = listOf(key)
        val jf = File(dir, "hibyos-update.json"); jf.writeBytes(json)
        val tf = File(dir, "hibyos-payload-0.8.1.tar"); tf.writeBytes(tar)
        // a wrong key: refused locally, nothing sent
        val bad = run("update-send", jf.path, tf.path)
        assertEquals(6, bad.code); assertEquals("verify", bad.last["code"])
        assertFalse(dev.log.contains("PUT_BEGIN"))
        // a damaged payload: refused locally
        val tf2 = File(dir, "damaged.tar"); tf2.writeBytes(data(200_000, 5))
        assertEquals(6, run("update-send", jf.path, tf2.path, keys = listOf(key)).code)
        // staged and installed with the shell restart
        val r = run("update-send", jf.path, tf.path, "--install", "--no-confirm", keys = listOf(key))
        assertEquals(r.raw, 0, r.code)
        assertEquals("0.8.1", r.last["version"]); assertEquals("shell", r.last["restart"]); assertEquals("installed", r.last["state"])
        assertEquals(false, r.last["needs_firmware"])
        assertTrue(r.events("progress").any { it["op"] == "install" && it["unit"] == "permille" })
        assertEquals("0.8.1", dev.byosVersion)
        assertTrue(File(dev.sd, "ByOS/ota/hibyos-update.json").isFile)
        assertArrayEquals(tar, File(dev.sd, "ByOS/ota/hibyos-payload-0.8.1.tar").readBytes())
        // same version again: downgrade refused by the device
        val again = run("update-send", jf.path, tf.path, keys = listOf(key))
        assertEquals(4, again.code); assertEquals("E_DOWNGRADE", (again.last["btp"] as Map<*, *>)["name"])
        // nothing staged anymore after an install? the staged JSON is still there: install is possible with --allow-downgrade
        assertEquals(0, run("update-install", "--no-wait", "--allow-downgrade", keys = listOf(key)).code)
    }

    @Test
    fun updateInstallWithoutStaging() {
        val r = run("update-install")
        assertEquals(4, r.code)
        assertEquals("E_NOT_STAGED", (r.last["btp"] as Map<*, *>)["name"])
    }

    @Test
    fun patchRefusesWrongFirmware() {
        val bundle = File(System.getenv("HIBYOS_REPO_HINT") ?: "../../..", "android/hibyos-install/app/src/main/assets/hibyos-bundle.zip")
        assumeTrue("the ByOS bundle is not built", bundle.isFile)
        val fw = File(dir, "junk.upt"); fw.writeBytes(data(100_000))
        val r = run("patch", "--firmware", fw.path, "--bundle", bundle.path, "--out", File(dir, "o.upt").path, device = null)
        assertEquals(r.raw, 6, r.code)
        assertEquals("verify", r.last["code"])
        assertFalse(File(dir, "o.upt").exists())
    }

    @Test
    fun firmwareFetchMissingBundle() {
        val r = run("firmware-fetch", "--bundle", File(dir, "none.zip").path, device = null)
        assertEquals(5, r.code)
        assertNull(r.last["btp"])
        assertNotNull(r.last["message"])
    }

    // ------------------------------------------------------------------ ByOS build (no network, no real firmware)

    @Test
    fun buildInfoUsesTheBuiltInBundle() {
        val r = run("build-info", device = null)
        assertEquals(r.raw, 0, r.code)
        assertEquals("builtin", r.last["bundle"])
        assertTrue((r.last["hibyos_version"] as String).isNotEmpty())
        assertEquals(false, r.last["firmware_ready"])
        assertNull(r.last["build"])
        val fw = r.last["firmware"] as Map<*, *>
        assertTrue((fw["file"] as String).endsWith(".upt"))
        // unpacked once into the cache, like the Android app does
        assertTrue(File(cfg, "cache/bundle/builtin.zip").isFile)
    }

    @Test
    fun firmwareFromAWrongFileIsRefused() {
        val junk = File(dir, "junk.upt"); junk.writeBytes(data(70_000))
        val r = run("firmware-fetch", "--from", junk.path, device = null)
        assertEquals(r.raw, 6, r.code)
        assertEquals("verify", r.last["code"])
        assertNotNull(r.last["md5"])
        assertFalse(File(cfg, "cache/firmware/firmware.ok").exists())
        assertEquals(false, run("build-info", device = null).last["firmware_ready"])
    }

    // ------------------------------------------------------------------ players and the optional ByOS kernel

    @Test
    fun buildInfoNamesThePlayersAndTheExactOfficialFirmware() {
        val r = run("build-info", device = null)
        assertEquals(r.raw, 0, r.code)
        assertEquals("r3ii_2025", r.last["model"])
        val models = (r.last["models"] as List<*>).map { it as Map<*, *> }
        val r3 = models.first { it["id"] == "r3ii_2025" }
        assertEquals(true, r3["supported"])
        assertEquals(true, r3["buildable"])
        val stock = r3["stock"] as Map<*, *>
        assertEquals("HiBy R3 II (2025), official firmware v1.3 of 2 March 2026", stock["label"])
        assertEquals("0d16d09c1458dd2f2cdaf38d0047917a", stock["md5"])
        assertEquals(46759936L, stock["size"])
        assertTrue((stock["page"] as String).startsWith("https://store.hiby.com/"))
        val r1 = models.first { it["id"] == "r1" }
        assertEquals(false, r1["supported"])
        assertNull("nothing is offered for a player coming soon", r1["stock"])
        assertEquals("vol_up", r1["recovery"])
    }

    @Test
    fun aWrongFileSaysWhatItIs() {
        val junk = File(dir, "notes.upt"); junk.writeBytes(data(70_000))
        val r = run("firmware-fetch", "--from", junk.path, device = null)
        assertEquals(r.raw, 6, r.code)
        assertEquals("not_firmware", r.last["reason"])
        assertEquals("HiBy R3 II (2025), official firmware v1.3 of 2 March 2026", r.last["expected"])
        assertTrue(r.raw, r.last["message"].toString().contains("not a HiBy firmware file"))
    }

    @Test
    fun theR1IsComingSoonAndNothingIsBuiltForIt() {
        for (cmd in listOf("firmware-fetch", "build")) {
            val r = run(cmd, "--model", "r1", device = null)
            assertEquals(r.raw, 6, r.code)
            assertEquals("model_not_supported", r.last["reason"])
            assertTrue(r.raw, r.last["message"].toString().contains("coming soon"))
        }
        val unknown = run("build", "--model", "r9", device = null)
        assertEquals("usage", unknown.last["code"])
        assertEquals("unknown_model", unknown.last["reason"])
    }

    @Test
    fun theByosKernelNeedsAnExplicitYes() {
        val r = run("build", "--kernel", "byos", device = null)
        assertEquals(r.raw, "usage", r.last["code"])
        assertEquals("kernel_not_accepted", r.last["reason"])
        assertTrue(r.last["message"].toString().contains("not recommended"))
        val bad = run("build", "--kernel", "other", device = null)
        assertEquals("usage", bad.last["code"])
        val stray = run("build", "--kernel-image", File(dir, "x").path, device = null)
        assertEquals("usage", stray.last["code"])
        val accepted = run("build", "--kernel", "byos", "--accept-kernel-risk", device = null)
        if (run("build-info", device = null).last["kernel"] == null) {
            // these ByOS files carry no ByOS kernel: said so before anything is built
            assertEquals(accepted.raw, "no_kernel", accepted.last["reason"])
        } else {
            // the built-in ByOS files carry one (a release bundle given with -PhibyosBundle): the
            // kernel is accepted and the build stops only because there is no firmware yet
            assertEquals(accepted.raw, "usage", accepted.last["code"])
            assertTrue(accepted.raw, accepted.last["message"].toString().contains("no official firmware"))
        }
    }

    private fun probe(web: String, res: String, device: String) =
        "@@BYOS@@ /usr/share/web/hostname\n$web\n\n@@BYOS@@ /usr/resource/hostname\n$res\n@@BYOS@@ /usr/resource/config.json\n" +
            "{\"company\":\"HiBy\",\"device\":\"$device\",\"version\":\"1.3\"}\n@@BYOS@@ /etc/hibymod_build\n\n@@BYOS@@ end\n"

    private fun detect(answer: String): Run = run("model-detect", "--adb", "adb", device = null, runner = ProcessRunner { cmd, _ ->
        when {
            "devices" in cmd -> 0 to "List of devices attached\nHiBy R3II_2025\tdevice usb:1-1 product:x model:R3II_2025\n"
            "shell" in cmd -> 0 to answer
            else -> 1 to "unexpected"
        }
    })

    @Test
    fun modelDetectReadsThePlayersOwnFiles() {
        val r3 = detect(probe("R3II_2025", "HiBy R3II", "R3II_2025"))
        assertEquals(r3.raw, 0, r3.code)
        assertEquals("r3ii_2025", r3.last["model"])
        assertEquals(false, r3.last["ask"])
        assertEquals(true, r3.last["supported"])
        assertEquals("HiBy R3II_2025", r3.last["serial"])
        assertEquals(3, (r3.last["signals"] as List<*>).size)

        val r1 = detect(probe("R1", "HiBy R1", "R1"))
        assertEquals("r1", r1.last["model"])
        assertEquals(false, r1.last["supported"])

        // files that disagree, or nothing readable: never guessed
        val mixed = detect(probe("R1", "HiBy R3II", "R3II_2025"))
        assertNull(mixed.last["model"])
        assertEquals(true, mixed.last["conflict"])
        assertEquals(true, mixed.last["ask"])
        val none = detect("sh: cat: not found\n")
        assertNull(none.last["model"])
        assertEquals(true, none.last["ask"])
        assertEquals(false, none.last["conflict"])
    }

    @Test
    fun buildNeedsTheFirmwareFirst() {
        val r = run("build", device = null)
        assertEquals(1, r.code)
        assertTrue(r.last["message"].toString().contains("firmware-fetch"))
    }

    /** A made-up build folder as `build` leaves it (the patch itself is tested in :core). */
    private fun fakeBuild(version: String = "9.9.9"): File {
        val out = File(dir, "build")
        val files = linkedMapOf("ByOS/payload/apps/a.bin" to data(150_000, 3), "ByOS/payload/MANIFEST.md5" to "x  apps/a.bin\n".toByteArray(),
            "ByOS/payload/VERSION" to "$version\n".toByteArray())
        for ((p, b) in files) File(out, p).apply { parentFile.mkdirs(); writeBytes(b) }
        val upt = data(300_000, 5)
        File(out, "r3ii_2025.upt").writeBytes(upt)
        val list = files.entries.joinToString(",") { (p, b) -> """{"path":"$p","size":${b.size},"sha256":"${sha(b)}"}""" }
        File(out, "build.json").writeText("""{"format":1,"hibyos_version":"$version","upt":"r3ii_2025.upt","size":${upt.size},""" +
            """"md5":"00","sha256":"${sha(upt)}","build_id":"b1","files":[$list]}""")
        return out
    }

    @Test
    fun buildCleanStartsOverAndKeepsTheFirmware() {
        val out = File(cfg, "cache/build")
        out.mkdirs()
        val fwDir = File(cfg, "cache/firmware").apply { mkdirs() }
        File(fwDir, "r3ii_2025.upt").writeBytes(data(5000, 1))
        File(fwDir, "firmware.ok").writeText("5000\n" + "ab".repeat(32) + "\n")
        // what a build stopped half way leaves
        File(out, "build.stamp").writeText("format 1\nbyos 0.0.1\n")
        File(out, "r3ii_2025.upt.part").writeBytes(data(1000, 2))
        File(out, ".work/rootfs.new").apply { parentFile.mkdirs(); writeBytes(data(1000, 3)) }
        File(out, "ByOS/payload/VERSION").apply { parentFile.mkdirs(); writeText("0.0.1\n") }
        val r = run("build-clean", device = null)
        assertEquals(r.raw, 0, r.code)
        assertEquals(true, r.last["firmware_kept"])
        assertTrue(out.list()!!.isEmpty())
        assertTrue(File(fwDir, "r3ii_2025.upt").isFile)
        assertTrue(File(fwDir, "firmware.ok").isFile)
        // a build without the stamp of this byos-cli and these ByOS files is not offered as ready
        val built = fakeBuild()
        assertNull(run("build-info", "--dir", built.path, device = null).last["build"])
    }

    @Test
    fun buildSendCopiesParksAndInstalls() {
        val out = fakeBuild()
        File(dev.sd, "update.upt").writeBytes(data(1000, 9)) // would be flashed first by the recovery
        val calls = ArrayList<List<String>>()
        val runner = ProcessRunner { cmd, _ ->
            calls += cmd
            if (cmd.last().contains("reinstall")) dev.byosVersion = "9.9.9" // the HiBy restarts with the new ByOS
            0 to "arrancando el recovery oficial para reinstalar el .upt de la SD...\n"
        }
        val r = run("build-send", "--dir", out.path, "--install", "--yes", "--adb", "fake-adb", runner = runner)
        assertEquals(r.raw, 0, r.code)
        assertEquals("installed", r.last["state"])
        assertEquals("9.9.9", r.last["version"])
        assertEquals(listOf("update.upt"), r.last["parked"])
        assertEquals(4L, r.last["files"])
        assertTrue(File(dev.sd, "ByOS/firmware/parked/update.upt").isFile)
        assertFalse(File(dev.sd, "update.upt").exists())
        assertArrayEquals(File(out, "r3ii_2025.upt").readBytes(), File(dev.sd, "r3ii_2025.upt").readBytes())
        assertArrayEquals(File(out, "ByOS/payload/apps/a.bin").readBytes(), File(dev.sd, "ByOS/payload/apps/a.bin").readBytes())
        assertEquals(listOf("fake-adb", "shell", "/usr/bin/hibymod reinstall --yes"), calls.single())
        // the version file is copied after the rest of the payload, the firmware last
        val puts = r.events("progress").filter { it["op"] == "put" }.map { it["path"] }.distinct()
        assertEquals(listOf("ByOS/payload/apps/a.bin", "ByOS/payload/MANIFEST.md5", "ByOS/payload/VERSION", "r3ii_2025.upt"), puts)
        // a second send skips what is already there
        val again = run("build-send", "--dir", out.path)
        assertEquals("sent", again.last["state"]); assertEquals(3L, again.last["skipped"])
    }

    @Test
    fun buildSendRefusesWhatIsNotSafe() {
        val out = fakeBuild()
        // over Wi-Fi: never
        assertEquals(1, run("build-send", "--dir", out.path, device = "wifi").code)
        // low battery and not charging: nothing is restarted
        dev.battery = 12; dev.charging = false
        val low = run("build-send", "--dir", out.path, "--install", "--yes", "--adb", "fake-adb",
            runner = ProcessRunner { _, _ -> throw AssertionError("must not run adb") })
        assertEquals(low.raw, 4, low.code)
        assertEquals("E_BATTERY", (low.last["btp"] as Map<*, *>)["name"])
        // the HiBy's own checks refuse: reported, not waited for
        dev.battery = 80
        val refused = run("build-send", "--dir", out.path, "--install", "--yes", "--adb", "fake-adb",
            runner = ProcessRunner { _, _ -> 1 to "recovery: kernel2=00 rootfs2=00\nabortado: el recovery no parece valido\n" })
        assertEquals(refused.raw, 4, refused.code)
        assertTrue(refused.last["message"].toString().contains("abortado"))
        // a file changed after the build: nothing is sent
        File(out, "ByOS/payload/VERSION").writeText("other\n")
        val changed = run("build-send", "--dir", out.path)
        assertEquals(6, changed.code)
        // no build at all
        assertEquals(1, run("build-send", "--dir", File(dir, "nothing").path).code)
    }

    @Test
    fun buildSendAsksBeforeInstalling() {
        val out = fakeBuild()
        val r = run("build-send", "--dir", out.path, "--install", "--adb", "fake-adb",
            stdin = ByteArrayInputStream("{\"answer\": false}\n".toByteArray()),
            runner = ProcessRunner { _, _ -> throw AssertionError("must not run adb") })
        assertEquals(7, r.code)
        assertEquals("confirm", r.events("prompt").single()["kind"])
        assertTrue(File(dev.sd, "r3ii_2025.upt").isFile) // copied, not installed
    }
}
