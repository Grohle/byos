package org.hibyos.install.core.meta

import org.hibyos.install.core.library.LibraryBuilder
import org.hibyos.install.core.library.LibraryEdits
import org.hibyos.install.core.library.LibraryIndex
import org.hibyos.install.core.library.LibraryOptions
import org.hibyos.install.core.library.LibraryRefresh
import org.hibyos.install.core.library.SchemaEntry
import org.hibyos.install.core.library.SchemaSql
import org.hibyos.install.core.library.SqlRow
import org.hibyos.install.core.library.SqlText
import org.hibyos.install.core.library.SqliteReader
import org.hibyos.install.core.library.SqliteWriter
import org.hibyos.install.core.testing.SynthAudio
import org.hibyos.install.core.testing.SynthAudio.Tags
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class OrganizeTest {
    // ------------------------------------------------------------------ artist names

    @Test
    fun groupsSpellingsOfTheSameArtist() {
        val g = ArtistNames.groups(listOf(
            ArtistName("AC/DC", 40), ArtistName("ACDC", 3), ArtistName("Ac/Dc", 1),
            ArtistName("Beyoncé", 20), ArtistName("Beyonce", 2),
            ArtistName("The Beatles", 30), ArtistName("Beatles", 5),
            ArtistName("Daft Punk", 25), ArtistName("Daft Punk feat. Pharrell Williams", 1),
            ArtistName("Metallica", 12), ArtistName("Metalica", 1),
            ArtistName("Blink-182", 9), ArtistName("Blink-183", 1),
            ArtistName("Muse", 10),
        ))
        val by = g.associateBy { it.canonical }
        assertEquals(setOf("ACDC", "Ac/Dc"), by["AC/DC"]!!.variants.map { it.name }.toSet())
        assertTrue(by["AC/DC"]!!.variants.all { it.pct == 100 && it.suggested })
        val bey = by["Beyoncé"]!!.variants.single()
        assertEquals("accents", bey.reason); assertTrue(bey.suggested)
        assertEquals("the", by["The Beatles"]!!.variants.single().reason)
        val feat = by["Daft Punk"]!!.variants.single()
        assertEquals("featuring", feat.reason); assertFalse(feat.suggested) // offered, not ticked
        val typo = by["Metallica"]!!.variants.single()
        assertEquals("similar", typo.reason); assertTrue(typo.pct in 88..99); assertFalse(typo.suggested)
        // different digits are different artists; a lone name is no group
        assertNull(by["Blink-182"]); assertNull(by["Muse"])
        assertEquals(43 + 1, by["AC/DC"]!!.tracks + 0) // 40 + 3 + 1
    }

    @Test
    fun aliasesFollowChains() {
        assertEquals(mapOf("a" to "c", "b" to "c"), ArtistNames.aliases(mapOf("a" to "b", "b" to "c", "c" to "c")))
    }

    // ------------------------------------------------------------------ covers and lyrics lookups

    private class FakeHttp(val routes: Map<String, HttpReply>) : MetaHttp {
        val asked = ArrayList<String>()
        override fun get(url: String, headers: Map<String, String>): HttpReply? {
            asked += url
            assertEquals(MetaLookup.USER_AGENT, headers["User-Agent"])
            return routes.entries.firstOrNull { url.startsWith(it.key) }?.value ?: HttpReply(404, ByteArray(0))
        }
    }

    private val jpeg = byteArrayOf(0xff.toByte(), 0xd8.toByte(), 0xff.toByte(), 0xe0.toByte(), 0, 16, 'J'.code.toByte(), 'F'.code.toByte(), 0, 0)

    @Test
    fun lyricsPreferExactThenSearch() {
        val exact = FakeHttp(mapOf("https://lrclib.net/api/get" to HttpReply(200,
            """{"trackName":"Song","artistName":"Band","syncedLyrics":"[00:01.00]hello","plainLyrics":"hello"}""".toByteArray())))
        val l = MetaLookup(exact).lyrics("Band", "Song", "LP", 200_000)!!
        assertTrue(l.isSynced)
        assertTrue(exact.asked.single().contains("duration=200"))
        val lrc = MetaLookup.lrcText(l, "Band", "Song", "LP")
        assertTrue(lrc.startsWith("[ar:Band]\n[ti:Song]\n[al:LP]\n")); assertTrue(lrc.endsWith("[00:01.00]hello\n"))
        val search = FakeHttp(mapOf("https://lrclib.net/api/search" to HttpReply(200, """[
            {"trackName":"Other","artistName":"Band","plainLyrics":"no","duration":200},
            {"trackName":"Song (Remastered 2011)","artistName":"The Band","plainLyrics":"yes","duration":201},
            {"trackName":"Song","artistName":"Band","plainLyrics":"too long","duration":400}]""".toByteArray())))
        assertEquals("yes", MetaLookup(search).lyrics("Band", "Song", "", 200_000)!!.plain)
        assertNull(MetaLookup(FakeHttp(emptyMap())).lyrics("Band", "Song", "", 0))
    }

    @Test
    fun coverFromItunesThenCoverArtArchive() {
        val it = FakeHttp(mapOf(
            "https://itunes.apple.com/search" to HttpReply(200, """{"results":[
                {"artistName":"Someone Else","collectionName":"Gold","artworkUrl100":"https://img/x/100x100bb.jpg"},
                {"artistName":"ABBA","collectionName":"Gold: Greatest Hits","artworkUrl100":"https://img/abba/100x100bb.jpg"}]}""".toByteArray()),
            "https://img/abba/600x600bb.jpg" to HttpReply(200, jpeg)))
        val c = MetaLookup(it).cover("ABBA", "Gold - Greatest Hits")!!
        assertEquals("itunes", c.source); assertEquals("https://img/abba/600x600bb.jpg", c.url)
        var slept = 0L
        val mb = FakeHttp(mapOf(
            "https://itunes.apple.com/search" to HttpReply(200, """{"results":[]}""".toByteArray()),
            "https://musicbrainz.org/ws/2/release/" to HttpReply(200, """{"releases":[{"id":"low","score":50},{"id":"r1","score":100}]}""".toByteArray()),
            "https://coverartarchive.org/release/r1/front-500" to HttpReply(200, jpeg)))
        val lk = MetaLookup(mb, sleep = { slept += it }, clock = { 1000L })
        assertEquals("coverartarchive", lk.cover("Band", "LP")!!.source)
        assertFalse(mb.asked.any { it.contains("/low/") })
        // a second MusicBrainz request within a second waits (one request per second)
        lk.cover("Band", "LP 2")
        assertTrue(slept >= MetaLookup.MB_GAP_MS - 1)
        // not an image: refused
        val html = FakeHttp(mapOf("https://itunes.apple.com/search" to HttpReply(200, """{"results":[{"artistName":"Band","collectionName":"LP","artworkUrl100":"https://img/b/100x100bb.jpg"}]}""".toByteArray()),
            "https://img/b/600x600bb.jpg" to HttpReply(200, "<html>".toByteArray())))
        assertNull(MetaLookup(html, sleep = {}).cover("", "LP"))
    }

    // ------------------------------------------------------------------ the regenerated database

    private fun schema(): List<SchemaEntry> {
        val text = javaClass.getResource("/library/r3ii_2025_schema.sql")!!.readText()
        return text.lines().filter { it.isNotEmpty() }.chunked(2).map { (h, s) -> val p = h.removePrefix("-- ").split(' '); SchemaEntry(p[0], p[1], p[2], 1, s.removeSuffix(";").ifEmpty { null }) }
    }

    @Test
    fun refreshRenamesArtistsAndRecordsSidecarsWithoutTouchingIds() {
        val dir = File(System.getProperty("java.io.tmpdir"), "hibyos-organize-test/${System.nanoTime()}").apply { mkdirs() }
        try {
            val sch = schema()
            val base = File(dir, "base.db")
            SqliteWriter(base).write(sch) { if (it == "VERSION_TABLE") listOf(SqlRow(1, listOf(20181015L))) else emptyList() }
            val root = File(dir, "sd")
            SynthAudio.write(root, "Music/ACDC/Back/01 Hells.flac", SynthAudio.flac(Tags("Hells Bells", "ACDC", "Back in Black", "ACDC", "Rock", "1980", "1")), 1710000000)
            SynthAudio.write(root, "Music/AC-DC/Back/02 Shoot.flac", SynthAudio.flac(Tags("Shoot", "AC/DC", "Back in Black", "AC/DC", "Rock", "1980", "2")), 1710000001)
            SynthAudio.write(root, "Music/Muse/Abs/01 Apo.flac", SynthAudio.flac(Tags("Apocalypse", "Muse", "Absolution", null, "Rock", "2003", "1")), 1710000002)
            val built = File(dir, "built.db")
            LibraryBuilder.build(base, built, LibraryOptions(root, now = 1800000000))
            val before = LibraryIndex.fromSnapshot(built, null)
            assertEquals(3, before.artists.size)
            val out = File(dir, "new.db")
            val rep = LibraryRefresh.refresh(built, out, LibraryEdits(
                artistAliases = ArtistNames.aliases(mapOf("ACDC" to "AC/DC")),
                covers = mapOf("Music/Muse/Abs" to "Music/Muse/Abs/cover.jpg"),
                lyrics = mapOf("Music/ACDC/Back/01 Hells.flac" to "Music/ACDC/Back/01 Hells.lrc")))
            assertEquals(3, rep.tracks); assertEquals(1, rep.artistsRenamed); assertEquals(1, rep.coversSet); assertEquals(1, rep.lyricsSet)
            assertEquals(2, rep.artists)
            val after = LibraryIndex.fromSnapshot(out, null)
            assertEquals(listOf("AC/DC", "Muse"), after.artists.map { it.name })
            // ids and dates are those of the base
            assertEquals(before.tracks.associate { it.path to it.id }, after.tracks.associate { it.path to it.id })
            assertTrue(after.tracks.first { it.path.endsWith("Apo.flac") }.hasArt)
            assertTrue(after.tracks.first { it.path.endsWith("Hells.flac") }.lyrics)
            assertFalse(after.tracks.first { it.path.endsWith("Shoot.flac") }.lyrics)
            SqliteReader(out).use { r ->
                val def = SchemaSql.parseTable(r.schema().first { it.name == "ARTIST_TABLE" }.sql!!)
                assertEquals(listOf("AC/DC\u0000", "Muse\u0000"), r.table("ARTIST_TABLE").map { (it.values[def.col("artist")] as SqlText).text })
                // cn: tracks per artist, as HiBy writes it (AC/DC: 2 songs of one album)
                assertEquals(listOf(2L, 1L), r.table("ARTIST_TABLE").map { it.values[def.col("cn")] })
                val cdef = SchemaSql.parseTable(r.schema().first { it.name == "COUNT_TABLE" }.sql!!)
                assertEquals(2L, r.table("COUNT_TABLE")[2].values[cdef.col("cn")])
                val m = SchemaSql.parseTable(r.schema().first { it.name == "MEDIA_TABLE" }.sql!!)
                val hells = r.table("MEDIA_TABLE").first { (it.values[m.col("path")] as SqlText).text.contains("Hells") }
                assertEquals("a:\\Music\\ACDC\\Back\\01 Hells.lrc\u0000", (hells.values[m.col("lrc_path")] as SqlText).text)
            }
            assertNotNull(rep.sha256)
        } finally {
            dir.deleteRecursively()
        }
    }
}
