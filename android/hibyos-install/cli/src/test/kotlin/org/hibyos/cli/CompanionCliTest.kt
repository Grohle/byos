package org.hibyos.cli

import com.sun.net.httpserver.HttpServer
import org.hibyos.install.core.Json
import org.hibyos.install.core.companion.SettingsBundle
import org.hibyos.install.core.testing.FakeDevice
import org.hibyos.install.core.testing.MockSpotify
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.PrintStream
import java.net.HttpURLConnection
import java.net.InetSocketAddress
import java.net.URI
import java.util.concurrent.atomic.AtomicReference

/**
 * Companion commands against the fake HiBy, a fake ByOS shell answering the Companion inbox
 * (what src/cfgsync.inc.c does on the device), a mock Spotify and a mock AutoEq.
 */
class CompanionCliTest {
    private lateinit var dir: File
    private lateinit var dev: FakeDevice
    private var port = 0
    private lateinit var cfg: File
    private lateinit var sp: MockSpotify
    private lateinit var aeq: HttpServer
    @Volatile private var shellOn = true
    /** What the fake shell answers to each bundle (first line of the .result). */
    @Volatile private var answer = "applied"
    private val received = AtomicReference<String?>(null)
    private lateinit var shell: Thread

    class Run(val code: Int, val lines: List<Map<String, Any?>>, val raw: String) {
        val last get() = lines.last()
        fun events(name: String) = lines.filter { it["event"] == name }
        override fun toString() = raw
    }

    @Before fun setUp() {
        dir = File(System.getProperty("java.io.tmpdir"), "byos-cli-comptest/${System.nanoTime()}"); dir.mkdirs()
        dev = FakeDevice(File(dir, "sd"), File(dir, "data")); port = dev.startLocal()
        cfg = File(dir, "config")
        sp = MockSpotify()
        aeq = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0).apply {
            createContext("/") { ex ->
                val p = ex.requestURI.path
                val body = when {
                    p.endsWith("/INDEX.md") -> "# Index\n\n- [Sennheiser HD 650](./oratory1990/over-ear/Sennheiser%20HD%20650) by oratory1990\n- [Sennheiser HD 600](./oratory1990/over-ear/Sennheiser%20HD%20600) by oratory1990\n"
                    p.endsWith("Sennheiser HD 650 ParametricEQ.txt") -> "Preamp: -6.1 dB\nFilter 1: ON LSC Fc 105 Hz Gain 6.4 dB Q 0.70\nFilter 2: ON PK Fc 8800 Hz Gain 5.1 dB Q 1.42\n"
                    else -> null
                }
                if (body == null) { ex.sendResponseHeaders(404, -1); ex.close() } else { val b = body.toByteArray(); ex.sendResponseHeaders(200, b.size.toLong()); ex.responseBody.use { it.write(b) } }
            }
            start()
        }
        // the fake ByOS shell: answers the Companion inbox like cfgsync.inc.c
        shell = Thread {
            val inbox = File(dev.sd, CompanionCommands.INBOX); val outbox = File(dev.sd, CompanionCommands.OUTBOX)
            while (shellOn) {
                inbox.listFiles()?.filter { !it.name.startsWith(".") }?.forEach { f ->
                    val id = f.name.substringBefore('.')
                    outbox.mkdirs()
                    if (f.name.endsWith(".export")) {
                        File(outbox, "$id.byos-settings").writeText("#BYOS-SETTINGS 1\n@meta from HiBy R3 II\n@section control_center\ncc v2 npwide airplane bt\n" +
                            "@section sound\ngain 1\n@section spotify\nclient_id 0123456789abcdef0123456789abcdef\nrefresh_token secret\n")
                    } else if (f.name.endsWith(SettingsBundle.EXT)) {
                        received.set(f.readText())
                        File(outbox, "$id.result").writeText("$answer\n" + SettingsBundle.parse(f.readText()).sectionIds().joinToString("\n") + "\n")
                    }
                    f.delete()
                }
                Thread.sleep(30)
            }
        }.apply { isDaemon = true; start() }
    }

    @After fun tearDown() { shellOn = false; shell.join(2000); sp.close(); aeq.stop(0); dev.stop(); dir.deleteRecursively() }

    private fun cli(out: ByteArrayOutputStream) = Cli(ByteArrayInputStream(ByteArray(0)), PrintStream(out, true, "UTF-8"), PrintStream(ByteArrayOutputStream()),
        mapOf("BYOS_SPOTIFY_ACCOUNTS" to sp.accounts, "BYOS_SPOTIFY_API" to sp.api, "BYOS_AUTOEQ_RAW" to "http://127.0.0.1:${aeq.address.port}"),
        ProcessRunner { _, _ -> throw java.io.IOException("no programs in tests") }, retryDelaysMs = listOf(20, 20, 20), pollMs = 20)

    private fun run(vararg args: String, out: ByteArrayOutputStream = ByteArrayOutputStream()): Run {
        val all = arrayListOf("--config", cfg.path, "--device", "127.0.0.1:$port", "--name", "TESTPC") + args
        val code = cli(out).run(all.toTypedArray())
        val text = out.toString("UTF-8")
        val lines = text.lines().filter { it.isNotEmpty() }.map { Json.obj(Json.parse(it)) }
        assertEquals(text, if (code == 0) "result" else "error", lines.last()["event"])
        return Run(code, lines, text)
    }

    private fun bundleFile(text: String) = File(dir, "b${System.nanoTime()}.byos-settings").apply { writeText(text) }

    @Test fun restoreGoesThroughTheHibysConfirmation() {
        val f = bundleFile("#BYOS-SETTINGS 1\n@section home\nicon 64\n@section control_center\ncc v2 npwide bt\n@section sound\ngain 1\n")
        val r = run("settings-restore", f.path, "--sections", "control_center,sound")
        assertEquals(r.raw, 0, r.code)
        assertEquals("applied", r.last["state"])
        val sent = SettingsBundle.parse(received.get()!!)
        assertEquals(listOf("control_center", "sound"), sent.sectionIds())
        assertEquals("ByOS Desktop · TESTPC", sent.meta["from"])
        assertTrue(r.events("prompt_device").isNotEmpty())
        answer = "declined"
        assertEquals("declined", run("settings-restore", f.path).last["state"])
        answer = "invalid unknown key"
        assertEquals("invalid", run("settings-restore", f.path).last["code"])
        // a bad file never leaves the computer
        val bad = run("settings-restore", bundleFile("#BYOS-SETTINGS 1\n@section sound\nlineout 1\n").path)
        assertEquals("invalid", bad.last["code"])
        assertEquals(1, run("settings-restore", f.path, "--sections", "nope").code.let { if (it != 0) 1 else 0 })
    }

    @Test fun backupDropsTheSpotifySecret() {
        val out = File(dir, "backup.byos-settings")
        val r = run("settings-backup", "--out", out.path)
        assertEquals(r.raw, 0, r.code)
        val b = SettingsBundle.parse(out.readText())
        assertEquals(listOf("control_center", "sound"), b.sectionIds())
        assertFalse(out.readText().contains("secret"))
        val show = run("settings-show", out.path)
        assertEquals(2, (show.last["sections"] as List<*>).size)
    }

    @Test fun autoEqSearchAndSend() {
        val s = run("autoeq-search", "hd", "650")
        assertEquals(1, s.events("entry").size)
        assertEquals("./oratory1990/over-ear/Sennheiser%20HD%20650", s.events("entry")[0]["path"])
        val g = run("autoeq-get", "./oratory1990/over-ear/Sennheiser%20HD%20650", "--send")
        assertEquals(g.raw, 0, g.code)
        assertEquals("applied", (g.last["send"] as Map<*, *>)["state"])
        val sent = SettingsBundle.parse(received.get()!!)
        assertEquals(listOf("peq/Sennheiser HD 650 (oratory1990).peq"), sent.files.keys.toList())
        assertEquals(17, (g.last["curve"] as List<*>).size)
        val eq = run("audio-send", "--eq", "6,4,2,0,0,0,0,0,1,2", "--title", "Bass")
        assertEquals("applied", eq.last["state"])
        assertEquals(listOf("eq 1", "eqbands 60,40,20,0,0,0,0,0,10,20"), SettingsBundle.parse(received.get()!!).sections["sound"])
    }

    @Test fun spotifySignInMatchAndImport() {
        assertEquals("usage", run("spotify-client-id", "nope").last["code"])
        assertEquals("spotify_setup", run("spotify-playlists").last["code"].let { if (it == "spotify_setup" || it == "spotify_login") "spotify_setup" else it })
        val cid = run("spotify-client-id", MockSpotify.CLIENT)
        assertEquals("user", cid.last["source"])
        assertEquals("spotify_login", run("spotify-playlists").last["code"])
        // sign in: a "browser" follows the open_url line to the mock, which redirects to the CLI's loopback
        val buf = ByteArrayOutputStream()
        val browser = Thread {
            val t0 = System.currentTimeMillis()
            while (System.currentTimeMillis() - t0 < 10000) {
                val line = buf.toString("UTF-8").lines().firstOrNull { it.contains("\"open_url\"") }
                if (line != null) {
                    val url = Json.obj(Json.parse(line))["url"] as String
                    val c = URI(url).toURL().openConnection() as HttpURLConnection   // follows the 302 to 127.0.0.1:<port>/callback
                    c.inputStream.readBytes(); return@Thread
                }
                Thread.sleep(20)
            }
        }.apply { start() }
        val login = run("spotify-login", "--port", "0", out = buf)
        browser.join()
        assertEquals(login.raw, 0, login.code)
        assertEquals("Ana", (login.last["account"] as Map<*, *>)["name"])
        if (cfg.toPath().fileSystem.supportedFileAttributeViews().contains("posix"))
            assertEquals("rw-------", java.nio.file.attribute.PosixFilePermissions.toString(java.nio.file.Files.getPosixFilePermissions(File(cfg, "spotify.json").toPath())))
        val pls = run("spotify-playlists")
        assertEquals(listOf("liked", "road", "old", "theirs"), pls.events("entry").map { it["id"] })
        assertEquals(false, pls.events("entry")[3]["importable"])
        // the HiBy's library (as lib-index writes it)
        val idx = File(dir, "index.json")
        idx.writeText(org.hibyos.cli.JsonOut.encode(mapOf("tracks" to listOf(
            mapOf("path" to "Music/Queen/Opera/11 Bohemian Rhapsody.flac", "title" to "Bohemian Rhapsody", "artist" to "Queen", "albumArtist" to "Queen", "album" to "A Night at the Opera", "duration" to 355000),
            mapOf("path" to "Music/Eagles/HC/01 Hotel California.flac", "title" to "Hotel California", "artist" to "Eagles", "albumArtist" to "Eagles", "album" to "Hotel California", "duration" to 390000),
            mapOf("path" to "Music/Pink Floyd/WYWH/04 Wish You Were Here.mp3", "title" to "Wish You Were Here", "artist" to "Pink Floyd", "albumArtist" to "Pink Floyd", "album" to "Wish You Were Here", "duration" to 335000),
            mapOf("path" to "Music/Fleetwood Mac/Rumours/02 Dreams.flac", "title" to "Dreams", "artist" to "Fleetwood Mac", "albumArtist" to "Fleetwood Mac", "album" to "Rumours", "duration" to 257000)))))
        val m = run("spotify-match", "road", "--index", idx.path, "--device-id", "dev1")
        assertEquals(m.raw, 0, m.code)
        assertEquals(3L, m.last["matched"]); assertEquals(1L, m.last["uncertain"]); assertEquals(1L, m.last["missing"])
        val choices = File(dir, "choices.json").apply { writeText("{\"t4\": \"Music/Fleetwood Mac/Rumours/02 Dreams.flac\"}") }
        val imp = run("spotify-import", "road", "--title", "Road Trip", "--choices", choices.path, "--device-id", "dev1", "--index", idx.path)
        assertEquals(imp.raw, 0, imp.code)
        val m3u = File(dev.sd, "Playlists/Road Trip.m3u8").readText()
        assertEquals("#EXTM3U\r\n../Music/Queen/Opera/11 Bohemian Rhapsody.flac\r\n../Music/Eagles/HC/01 Hotel California.flac\r\n" +
            "../Music/Pink Floyd/WYWH/04 Wish You Were Here.mp3\r\n../Music/Fleetwood Mac/Rumours/02 Dreams.flac\r\n", m3u)
        assertTrue(File(imp.last["missing_csv"] as String).readText().contains("Some Song Not On The HiBy"))
        // importing again under another name replaces the earlier playlist
        val again = run("spotify-import", "road", "--title", "Road Trip 2026", "--device-id", "dev1", "--index", idx.path)
        assertEquals(again.raw, 0, again.code)
        assertFalse(File(dev.sd, "Playlists/Road Trip.m3u8").exists())
        assertEquals(3, File(dev.sd, "Playlists/Road Trip 2026.m3u8").readLines().size - 1)
        // the accepted pair is remembered: matching again does not ask about it
        val m2 = run("spotify-match", "road", "--index", idx.path, "--device-id", "dev1")
        assertEquals(4L, m2.last["matched"]); assertEquals(0L, m2.last["uncertain"])
        assertTrue(m2.events("entry").any { it["remembered"] == true && (it["pct"] as Number).toInt() == 100 })
        // exports: missing only as CSV on this computer, everything as .m3u8 on the HiBy
        val ex = run("spotify-export", "road", "--which", "missing", "--format", "csv", "--device-id", "dev1", "--index", idx.path)
        assertEquals(ex.raw, 0, ex.code)
        assertTrue(File(ex.last["file"] as String).readText().contains("Some Song Not On The HiBy"))
        val ex2 = run("spotify-export", "road", "--which", "all", "--format", "m3u8", "--to-hiby", "--device-id", "dev1", "--index", idx.path)
        assertEquals(ex2.raw, 0, ex2.code)
        val all = File(dev.sd, ex2.last["playlist"] as String).readText()
        assertTrue(all, all.contains("../Music/Fleetwood Mac/Rumours/02 Dreams.flac") && all.contains("[not on the HiBy]"))
        // mixes from the library (no history): on the HiBy as playlists, the old ones replaced
        val genres = listOf("Rock", "Jazz", "Pop")
        val big = (0 until 60).map { i -> mapOf("path" to "Music/A$i/Al/0${i % 9 + 1} S$i.flac", "title" to "S$i", "artist" to "Artist ${i % 12}", "albumArtist" to "Artist ${i % 12}",
            "album" to "Al ${i % 6}", "genre" to genres[i % 3], "year" to 1990 + i % 20, "track" to i % 9 + 1, "duration" to 200000) }
        val idx2 = File(dir, "index2.json").apply { writeText(org.hibyos.cli.JsonOut.encode(mapOf("tracks" to big))) }
        val recs = run("recs-build", "--index", idx2.path, "--device-id", "dev1", "--date", "2026-12-15", "--push")
        assertEquals(recs.raw, 0, recs.code)
        val pushed = (recs.last["pushed"] as List<*>).map { it as String }
        assertTrue(pushed.isNotEmpty() && pushed.all { File(dev.sd, it).isFile })
        assertEquals(recs.events("entry").map { it["paths"] }, run("recs-build", "--index", idx2.path, "--device-id", "dev1", "--date", "2026-12-15").events("entry").map { it["paths"] })
        // the sign-in handed to the HiBy (for an on-device Spotify client)
        val tok = run("spotify-send-token", "--yes")
        assertEquals(tok.raw, "applied", tok.last["state"])
        val sent = SettingsBundle.parse(received.get()!!)
        assertEquals(listOf("spotify"), sent.sectionIds())
        assertTrue(sent.sections["spotify"]!!.contains("refresh_token refresh-1"))
    }
}
