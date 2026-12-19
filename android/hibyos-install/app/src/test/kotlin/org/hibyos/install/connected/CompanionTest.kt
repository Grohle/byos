package org.hibyos.install.connected

import org.hibyos.install.core.Json
import org.hibyos.install.core.SendItem
import org.hibyos.install.core.companion.Http
import org.hibyos.install.core.companion.SettingsBundle
import org.hibyos.install.core.companion.SpotifyPlaylist
import org.hibyos.install.core.library.SchemaEntry
import org.hibyos.install.core.library.SchemaSql
import org.hibyos.install.core.library.SqlRow
import org.hibyos.install.core.library.SqlText
import org.hibyos.install.core.library.SqliteReader
import org.hibyos.install.core.library.SqliteWriter
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.nio.file.Files

/** The ByOS app's companion features on a fake player: Library kinds, Organize, mixes, Spotify import, sound. */
class CompanionTest {
    private class SyncEnvT(val c: SyncConnector, var tracks: List<Track>) : SyncEnv {
        override fun connector(): SyncConnector = c
        override val clientName = "Test phone"
        override val cacheDir: File = Files.createTempDirectory("companion-sync").toFile()
        override fun post(f: () -> Unit) = f()
        override fun execute(f: () -> Unit) = f()
        override fun readLibrary(file: File): List<Track> = tracks
        override fun pickFiles() {}
        override fun pickFolder() {}
        override fun byosFiles(): List<SendItem>? = null
    }

    /** Answers by URL prefix; records the requests. */
    private class FakeHttp : Http {
        val routes = LinkedHashMap<String, (String) -> Http.Resp>()
        val asked = ArrayList<String>()
        fun on(prefix: String, code: Int = 200, body: String) { routes[prefix] = { Http.Resp(code, body.toByteArray(), mapOf("content-type" to "application/json")) } }
        fun onBytes(prefix: String, body: ByteArray) { routes[prefix] = { Http.Resp(200, body, mapOf("content-type" to "image/jpeg")) } }
        override fun request(method: String, url: String, headers: Map<String, String>, body: ByteArray?): Http.Resp {
            asked += url
            for ((p, f) in routes) if (url.startsWith(p)) return f(url)
            return Http.Resp(404, ByteArray(0), emptyMap())
        }
    }

    private class CompEnv(override val http: Http) : CompanionEnv {
        override val filesDir: File = Files.createTempDirectory("companion-files").toFile()
        override val cacheDir: File = Files.createTempDirectory("companion-cache").toFile()
        override val userAgent = "ByOS-Test"
        override val fromName = "ByOS Android · Test"
        val opened = ArrayList<String>()
        val shared = ArrayList<File>()
        val paused = ArrayList<Long>()
        override fun post(f: () -> Unit) = f()
        override fun network(f: () -> Unit) = f()
        override fun openUrl(url: String) { opened += url }
        override fun share(files: List<File>) { shared += files }
        override fun now(): Long = 1_765_800_000_000L
        override fun pause(ms: Long) { paused += ms }
    }

    private fun t(path: String, title: String, artist: String, album: String, genre: String = "Rock", year: Int = 2001, aa: String = "") =
        Track("a:\\" + path.replace('/', '\\'), title, artist, aa, album, genre, year)

    private val tracks = listOf(
        t("Music/ACDC/Back in Black/01 Hells Bells.flac", "Hells Bells", "AC/DC", "Back in Black"),
        t("Music/ACDC/Back in Black/02 Shoot.flac", "Shoot to Thrill", "AC/DC", "Back in Black"),
        t("Music/ACDC/Highway/01 Highway.flac", "Highway to Hell", "ACDC", "Highway to Hell"),
        t("Music/Beyonce/Halo.mp3", "Halo", "Beyonce", "I Am", "Pop", 2008),
        t("Music/Beyonce/Single Ladies.mp3", "Single Ladies", "Beyoncé", "I Am", "Pop", 2008),
        t("Music/Beyonce/If I Were a Boy.mp3", "If I Were a Boy", "Beyoncé", "I Am", "Pop", 2008),
        t("Music/Metallica/One.flac", "One", "Metallica", "Justice", "Metal", 1988),
        t("Music/Metallica/Blackened.flac", "Blackened", "Metalica", "Justice", "Metal", 1988),
    )

    // ---- a library database as the HiBy keeps it (only the tables Organize touches) ------------

    private val schema = listOf(
        "CREATE TABLE MEDIA_TABLE(id INT,path TEXT COLLATE NOCASE,name TEXT COLLATE NOCASE,album TEXT COLLATE NOCASE,artist TEXT COLLATE NOCASE,genre TEXT COLLATE NOCASE,year INT,has_child_file INT,album_pic_path TEXT COLLATE NOCASE,lrc_path TEXT COLLATE NOCASE,quality TEXT,ctime INT,mtime INT,album_artist TEXT)",
        "CREATE TABLE ARTIST_TABLE(id INT, artist TEXT COLLATE NOCASE,character TEXT COLLATE NOCASE, cn INT, ctime INT, mtime INT, pinyin_charater TEXT)",
        "CREATE TABLE ARTIST2_TABLE(id INT, artist TEXT COLLATE NOCASE,character TEXT COLLATE NOCASE, cn INT, ctime INT, mtime INT, pinyin_charater TEXT)",
        "CREATE TABLE ALBUM_ARTIST_TABLE(id INT, album_artist TEXT COLLATE NOCASE,character TEXT COLLATE NOCASE, cn INT, ctime INT, mtime INT,mqa INT,pinyin_charater TEXT)",
        "CREATE TABLE ALBUM_ARTIST2_TABLE(id INT, album_artist TEXT COLLATE NOCASE,character TEXT COLLATE NOCASE, cn INT, ctime INT, mtime INT,mqa INT,pinyin_charater TEXT)",
        "CREATE TABLE COUNT_TABLE( cn INT)",
        "CREATE TABLE VERSION_TABLE(version_id INT)",
    ).map { sql -> val n = sql.substringAfter("CREATE TABLE ").substringBefore('('); SchemaEntry("table", n, n, 1, sql) }

    private fun z(s: String) = SqlText(s + "\u0000")

    private fun libraryDb(): ByteArray {
        val f = Files.createTempFile("hiby", ".db").toFile()
        val media = tracks.mapIndexed { i, x ->
            SqlRow((i + 1).toLong(), listOf((i + 1).toLong(), z(x.path), z(x.title), z(x.album), z(x.artist), z(x.genre), x.year.toLong(), 0L,
                z(""), z(""), SqlText("2"), 1_700_000_000L, 1_700_000_000L, z(x.albumArtist)))
        }
        SqliteWriter(f).write(schema) { name ->
            when (name) {
                "MEDIA_TABLE" -> media
                "COUNT_TABLE" -> listOf(8L, 5L, 6L, 3L, 0L).mapIndexed { i, n -> SqlRow((i + 1).toLong(), listOf(n)) }
                "VERSION_TABLE" -> listOf(SqlRow(1, listOf(20181015L)))
                else -> emptyList()
            }
        }
        return f.readBytes().also { f.delete() }
    }

    private class Setup(val c: FakeConnector, val sync: ConnectedModel, val env: CompEnv, val http: FakeHttp, val model: CompanionModel)

    private fun setup(library: Boolean = true): Setup {
        val c = FakeConnector()
        c.pairedIds[c.device.deviceId] = PairedDevice(c.device.deviceId, c.device.name, c.device.host)
        c.card.db = libraryDb()
        for (x in tracks) {
            val p = Library.cardPath(x.path)!!
            c.card.files[p] = byteArrayOf(1, 2, 3)
            var acc = ""
            for (part in SyncPaths.parent(p).split('/')) { acc = SyncPaths.join(acc, part); if (acc !in c.card.folders) c.card.folders += acc }
        }
        val sync = ConnectedModel(SyncEnvT(c, tracks))
        sync.autoConnect(force = true)
        assertTrue(sync.state.link is Link.Connected)
        if (library) {
            sync.loadLibrary()
            assertTrue(sync.state.library is LibraryPhase.Ready)
        }
        val http = FakeHttp()
        val env = CompEnv(http)
        return Setup(c, sync, env, http, CompanionModel(env, sync))
    }

    // ---- Library kinds ------------------------------------------------------------------------

    @Test
    fun podcastsBooksAndVideosAreListedFromTheirFolders() {
        val s = setup(library = false)
        val card = s.c.card
        card.folders += listOf("podcasts", "podcasts/Radio Show", "podcasts/.stream", "Videos", "Books")
        card.files["podcasts/Radio Show/2026-12-01 Ep 1.mp3"] = ByteArray(10)
        card.files["podcasts/.stream/abcd.mp3"] = ByteArray(10)
        card.files["Videos/clip.mp4"] = ByteArray(10)
        card.files["Books/novel.epub"] = ByteArray(10)
        card.files["loose.epub"] = ByteArray(10)
        s.model.openKind(MediaKind.PODCASTS)
        val p = s.model.state.media[MediaKind.PODCASTS] as MediaPhase.Ready
        assertEquals(listOf("podcasts/Radio Show/2026-12-01 Ep 1.mp3"), p.items.map { it.path })
        assertEquals("Radio Show", p.items[0].group)
        s.model.openKind(MediaKind.VIDEOS)
        assertEquals(listOf("Videos/clip.mp4"), (s.model.state.media[MediaKind.VIDEOS] as MediaPhase.Ready).items.map { it.path })
        s.model.openKind(MediaKind.EBOOKS)
        assertEquals(setOf("loose.epub", "Books/novel.epub"), (s.model.state.media[MediaKind.EBOOKS] as MediaPhase.Ready).items.map { it.path }.toSet())
        s.model.openKind(MediaKind.AUDIOBOOKS)
        assertTrue((s.model.state.media[MediaKind.AUDIOBOOKS] as MediaPhase.Ready).items.isEmpty())
    }

    // ---- Organize -----------------------------------------------------------------------------

    @Test
    fun artistGroupsAndChoices() {
        val groups = Organizer.groups(tracks)
        val names = groups.associate { it.canonical to it.variants.map { v -> v.name } }
        assertEquals(listOf("ACDC"), names["AC/DC"])
        assertEquals(listOf("Beyonce"), names["Beyoncé"])
        // one song each: either spelling may lead; they are one group
        assertTrue(names.any { (k, v) -> (v + k).toSet() == setOf("Metallica", "Metalica") })
        val chosen = Organizer.suggested(groups)
        // punctuation and accents come ticked, a spelling suggestion is the user's call
        assertEquals(mapOf("ACDC" to "AC/DC", "Beyonce" to "Beyoncé"), chosen)
        assertEquals(2, Organizer.changes(tracks, chosen))
        val metal = groups.first { "Metalica" in Organizer.members(it) }
        val other = metal.variants.single().name
        val c2 = Organizer.toggle(metal, other, chosen)
        assertEquals(metal.canonical, c2[other])
        assertEquals(3, Organizer.changes(tracks, c2))
        // the group can take the other spelling
        val acdc = groups.first { it.canonical == "AC/DC" }
        val c3 = Organizer.rename(acdc, "ACDC", c2)
        assertEquals("ACDC", c3["AC/DC"])
        assertNull(c3["ACDC"])
        assertEquals("ACDC", Organizer.target(acdc, c3))
    }

    @Test
    fun organizeSendsCoversLyricsAndANewLibrary() {
        val s = setup()
        val m = s.model
        // the Highway album already has a cover; songs with an .lrc have lyrics
        s.c.card.files["Music/ACDC/Highway/folder.jpg"] = ByteArray(2000)
        s.c.card.files["Music/Metallica/One.lrc"] = "[00:01]x".toByteArray()
        m.findArtists()
        assertEquals(2, m.state.organize.artistChanges)
        m.checkCard()
        val o = m.state.organize
        assertNull(o.work)
        assertEquals(setOf("Back in Black", "I Am", "Justice"), o.noCover!!.map { it.title }.toSet())
        assertEquals(7, o.noLyrics!!.size)
        // iTunes has Back in Black only; LRCLIB has Hells Bells only
        val jpeg = ByteArray(3000).also { it[0] = 0xFF.toByte(); it[1] = 0xD8.toByte() }
        s.http.on("https://itunes.apple.com/search", body = """{"results":[{"artistName":"AC/DC","collectionName":"Back in Black","artworkUrl100":"https://is1.mzstatic.com/x/100x100bb.jpg"}]}""")
        s.http.onBytes("https://is1.mzstatic.com/x/600x600bb.jpg", jpeg)
        s.http.on("https://lrclib.net/api/get?artist_name=AC%2FDC&track_name=Hells+Bells", body = """{"trackName":"Hells Bells","artistName":"AC/DC","syncedLyrics":"[00:10.00] I'm a rolling thunder"}""")
        m.sendOrganize()
        val d = m.state.organize.done
        assertNotNull(m.state.organize.error?.detail, d)
        d!!
        assertEquals(1, d.covers)
        assertEquals(1, d.lyrics)
        assertTrue(d.staged)
        assertEquals(2, d.renamed)
        assertTrue(s.c.card.files.containsKey("Music/ACDC/Back in Black/cover.jpg"))
        val lrc = String(s.c.card.files["Music/ACDC/Back in Black/01 Hells Bells.lrc"]!!)
        assertTrue(lrc.contains("I'm a rolling thunder"))
        // the staged library: renamed artists, the new cover and lyrics paths, built on the snapshot's revision
        assertEquals(1, s.c.card.dbStages.size)
        val f = Files.createTempFile("staged", ".db").toFile()
        f.writeBytes(s.c.card.dbIncoming!!)
        SqliteReader(f).use { r ->
            val def = SchemaSql.parseTable(r.schema().first { it.name == "MEDIA_TABLE" }.sql!!)
            val rows = r.table("MEDIA_TABLE")
            fun text(row: SqlRow, col: String) = (row.values[def.col(col)] as SqlText).text.trimEnd('\u0000')
            val artists = rows.map { text(it, "artist") }.toSet()
            assertEquals(setOf("AC/DC", "Beyoncé", "Metallica", "Metalica"), artists)
            val hells = rows.first { text(it, "name") == "Hells Bells" }
            assertEquals("a:\\Music\\ACDC\\Back in Black\\cover.jpg", text(hells, "album_pic_path"))
            assertEquals("a:\\Music\\ACDC\\Back in Black\\01 Hells Bells.lrc", text(hells, "lrc_path"))
        }
        f.delete()
        // what was done is no longer pending; what was not found stays
        assertEquals(0, m.state.organize.artistChanges)
        assertEquals(setOf("I Am", "Justice"), m.state.organize.noCover!!.map { it.title }.toSet())
        assertEquals(6, m.state.organize.noLyrics!!.size)
        // iTunes was paced
        assertTrue(s.env.paused.contains(CompanionModel.ITUNES_GAP_MS))
    }

    @Test
    fun aCoverThatIsThereIsNeverReplaced() {
        val s = setup()
        val m = s.model
        m.checkCard()
        s.c.card.files["Music/ACDC/Back in Black/cover.jpg"] = byteArrayOf(9)
        val jpeg = ByteArray(3000).also { it[0] = 0xFF.toByte(); it[1] = 0xD8.toByte() }
        s.http.on("https://itunes.apple.com/search", body = """{"results":[{"artistName":"AC/DC","collectionName":"Back in Black","artworkUrl100":"https://is1.mzstatic.com/x/100x100bb.jpg"}]}""")
        s.http.onBytes("https://is1.mzstatic.com/x/600x600bb.jpg", jpeg)
        m.setLyrics(false)
        m.sendOrganize()
        assertEquals(byteArrayOf(9).toList(), s.c.card.files["Music/ACDC/Back in Black/cover.jpg"]!!.toList())
        assertEquals(0, m.state.organize.done!!.covers)
    }

    @Test
    fun aHibyThatCannotTakeALibraryGetsCoversAndLyricsByRescan() {
        val s = setup()
        val m = s.model
        // an older ByOS without DB_STAGE: its HELLO has fewer capabilities
        s.sync.disconnect()
        val old = FakeConnectorNoDb(s.c)
        val sync = ConnectedModel(SyncEnvT(old, tracks))
        sync.connectTo(SyncDevice(old.device.host, 7340, old.device.deviceId, old.device.name, false, true, true))
        sync.loadLibrary()
        val cm = CompanionModel(s.env, sync)
        cm.findArtists()
        cm.checkCard()
        s.http.on("https://lrclib.net/api/get?artist_name=AC%2FDC&track_name=Hells+Bells", body = """{"trackName":"Hells Bells","artistName":"AC/DC","plainLyrics":"I'm a rolling thunder"}""")
        cm.setCovers(false)
        cm.sendOrganize()
        val d = cm.state.organize.done!!
        assertFalse(d.staged)
        assertTrue(d.unsupported)
        assertEquals(1, d.lyrics)
        assertTrue(s.c.card.rescans.any { it == listOf("Music/ACDC/Back in Black/01 Hells Bells.flac") })
        assertNull(s.c.card.dbIncoming)
    }

    /** The same player, but its ByOS cannot snapshot or stage the library. */
    private class FakeConnectorNoDb(val inner: FakeConnector) : SyncConnector by inner {
        val device get() = inner.device
        override fun connect(host: String, port: Int, expectedId: String?, cancelled: () -> Boolean): SyncSession {
            val s = inner.connect(host, port, expectedId, cancelled)
            return object : SyncSession by s {
                override val info = s.info.copy(caps = s.info.caps and (SyncDeviceInfo.CAP_DB_STAGE).inv())
            }
        }
    }

    // ---- Playlists ----------------------------------------------------------------------------

    @Test
    fun mixesAreMadeOnThePhoneAndSavedAsPlaylists() {
        val s = setup()
        val many = (1..12).map { i -> t("Music/Band$i/song$i.flac", "Song $i", "Band ${i % 3}", "Album ${i % 4}", "Jazz", 1990 + i) }
        val sync = ConnectedModel(SyncEnvT(s.c, tracks + many))
        sync.autoConnect(force = true)
        sync.loadLibrary()
        val m = CompanionModel(s.env, sync)
        s.c.card.folders += listOf("ByOS", "ByOS/Companion", "ByOS/Companion/outbox")
        s.c.card.files["ByOS/Companion/outbox/history.tsv"] = "Music/Band1/song1.flac\t1765700000\nMusic/Band2/song2.flac\t1765700100\n".toByteArray()
        m.makeMixes()
        val mixes = m.state.mixes.mixes!!
        assertTrue(mixes.isNotEmpty())
        assertEquals(2, m.state.mixes.plays)
        m.saveMixes(mixes)
        val files = s.c.card.files.keys.filter { it.startsWith("Playlists/ByOS · ") }
        assertEquals(mixes.size, files.size)
        assertEquals(mixes.map { it.id }.toSet(), m.state.mixes.saved)
        val first = String(s.c.card.files[files[0]]!!)
        assertTrue(first.startsWith("#EXTM3U"))
        assertTrue(first.contains("../Music/"))
    }

    private fun signedIn(env: CompEnv) {
        File(env.filesDir, "companion").mkdirs()
        File(env.filesDir, "companion/spotify.json").writeText(JsonText.encode(linkedMapOf(
            "client_id" to "0123456789abcdef0123456789abcdef",
            "tokens" to linkedMapOf("access_token" to "AT", "expires_at" to 4_000_000_000_000L, "refresh_token" to "RT", "scope" to "x"),
            "tokens_client" to "0123456789abcdef0123456789abcdef", "account" to "Ana")))
    }

    @Test
    fun aSpotifyPlaylistIsMatchedReviewedSavedAndExported() {
        val s = setup()
        val m = s.model
        signedIn(s.env)
        m.loadSpotify()
        assertEquals("Ana", m.state.spotify.account)
        s.http.on("https://api.spotify.com/v1/playlists/p1/items", body = """{"total":3,"next":null,"items":[
            {"track":{"id":"t1","type":"track","name":"Hells Bells","artists":[{"name":"AC/DC"}],"album":{"name":"Back in Black"},"duration_ms":312000}},
            {"track":{"id":"t2","type":"track","name":"Single Ladies (Put a Ring on It)","artists":[{"name":"Beyoncé"}],"album":{"name":"I Am... Sasha Fierce"},"duration_ms":193000}},
            {"track":{"id":"t3","type":"track","name":"Bohemian Rhapsody","artists":[{"name":"Queen"}],"album":{"name":"A Night at the Opera"},"duration_ms":354000}}]}""")
        m.openSpotify(SpotifyPlaylist("p1", "Road Trip", "Ana", "ana", 3, null, true, false, null))
        val r = m.state.spotify.open!!.results!!
        assertEquals(3, r.size)
        assertEquals("matched", r[0].status)
        assertEquals("Music/ACDC/Back in Black/01 Hells Bells.flac", r[0].path)
        assertEquals("missing", r[2].status)
        // the suggested one is accepted (or it was found outright)
        m.acceptSuggested(60)
        m.saveSpotify()
        assertEquals("Playlists/Road Trip.m3u8", m.state.spotify.open!!.savedAs)
        val pl = String(s.c.card.files["Playlists/Road Trip.m3u8"]!!)
        assertTrue(pl.contains("../Music/ACDC/Back in Black/01 Hells Bells.flac"))
        assertFalse(pl.contains("Bohemian"))
        m.exportSpotify(org.hibyos.install.core.companion.PlaylistImport.Which.MISSING, csv = true)
        val csv = s.env.shared.last().readText()
        assertTrue(csv.contains("Bohemian Rhapsody"))
        assertFalse(csv.contains("Hells Bells"))
        assertTrue(s.env.shared.last().name.endsWith(".csv"))
    }

    @Test
    fun spotifySignInChecksTheStateAndKeepsTheTokensPrivate() {
        val s = setup(library = false)
        val m = s.model
        m.setClientId("0123456789ABCDEF0123456789ABCDEF")
        assertEquals("0123456789abcdef0123456789abcdef", m.state.spotify.inUse)
        m.signIn()
        val url = s.env.opened.single()
        assertTrue(url.startsWith("https://accounts.spotify.com/authorize?"))
        assertTrue(url.contains("redirect_uri=byos-companion%3A%2F%2Fspotify-callback"))
        val state = Regex("state=([^&]+)").find(url)!!.groupValues[1]
        // a redirect with another state is refused
        m.spotifyRedirect("byos-companion://spotify-callback?code=abc&state=nope")
        assertNotNull(m.state.spotify.error)
        assertNull(m.state.spotify.account)
        s.http.on("https://accounts.spotify.com/api/token", body = """{"access_token":"AT","expires_in":3600,"refresh_token":"RT","scope":"x"}""")
        s.http.on("https://api.spotify.com/v1/me/tracks", body = """{"total":0,"items":[]}""")
        s.http.on("https://api.spotify.com/v1/me/playlists", body = """{"items":[],"next":null}""")
        s.http.on("https://api.spotify.com/v1/me", body = """{"id":"ana","display_name":"Ana"}""")
        m.spotifyRedirect("byos-companion://spotify-callback?code=abc&state=" + java.net.URLDecoder.decode(state, "UTF-8"))
        assertEquals("Ana", m.state.spotify.account)
        assertEquals(listOf("Liked Songs"), m.state.spotify.playlists!!.map { it.name })
        val saved = Json.obj(Json.parse(File(s.env.filesDir, "companion/spotify.json").readText()))
        assertEquals("RT", (saved["tokens"] as Map<*, *>)["refresh_token"])
        assertNull(saved["pending_verifier"])
        m.signOut()
        assertNull(m.state.spotify.account)
    }

    // ---- sound --------------------------------------------------------------------------------

    @Test
    fun soundContentGoesToTheInboxAsAValidBundle() {
        val s = setup(library = false)
        val m = s.model
        m.sendCurve("bass", "Bass Boost")
        val f = s.c.card.files.keys.single { it.startsWith("ByOS/Companion/inbox/") }
        assertTrue(f.endsWith(SettingsBundle.EXT))
        val b = SettingsBundle.parse(String(s.c.card.files[f]!!))
        assertTrue(b.sectionIds().contains("sound"))
        assertNotNull(m.state.eq.sent)

        s.http.on("https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/INDEX.md",
            body = "- [Truthear Hexa](./crinacle/711 in-ear/Truthear Hexa) by crinacle on 711\n")
        m.searchEq("hexa")
        val e = m.state.eq.results!!.single()
        s.http.on("https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/crinacle/",
            body = "Preamp: -5.4 dB\nFilter 1: ON LSC Fc 105 Hz Gain 4.5 dB Q 0.70\nFilter 2: ON PK Fc 2000 Hz Gain -3.0 dB Q 1.20\n")
        m.chooseEq(e)
        assertNotNull(m.state.eq.profile)
        m.sendEqProfile()
        val files = s.c.card.files.keys.filter { it.startsWith("ByOS/Companion/inbox/") }
        assertEquals(2, files.size)
        val peq = files.map { SettingsBundle.parse(String(s.c.card.files[it]!!)) }.first { it.files.isNotEmpty() }
        assertTrue(peq.files.keys.single().startsWith("peq/Truthear Hexa"))
    }
}
