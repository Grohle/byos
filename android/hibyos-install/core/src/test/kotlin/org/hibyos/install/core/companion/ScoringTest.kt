package org.hibyos.install.core.companion

import org.hibyos.install.core.library.M3uWriter
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** Match percentages on a labelled set of tricky pairs, exports, remembered decisions, recommendations. */
class ScoringTest {
    private fun lib(path: String, title: String, artist: String, album: String, ms: Long, isrc: String? = null) = LibTrack(path, title, artist, artist, album, ms, isrc)
    private fun sp(name: String, artist: String, album: String, ms: Long, isrc: String? = null, id: String? = "id-$name", pos: Int = 0) =
        SpotifyTrack(id, name, listOf(artist), album, ms, isrc, false, pos)

    /** (Spotify track, library track, expected % range, expected status) */
    private val cases = listOf(
        Triple(sp("Bohemian Rhapsody - Remastered 2011", "Queen", "A Night At The Opera (2011 Remaster)", 354_947), lib("a", "Bohemian Rhapsody", "Queen", "A Night at the Opera", 355_000), 90..100 to "matched"),
        Triple(sp("Get Lucky (feat. Pharrell Williams & Nile Rodgers)", "Daft Punk", "Random Access Memories", 369_626), lib("b", "Get Lucky", "Daft Punk", "Random Access Memories", 369_000), 90..100 to "matched"),
        Triple(sp("Hey Jude", "The Beatles", "1 (Remastered)", 431_000), lib("c", "03 - Hey Jude", "Beatles", "1", 431_500), 90..100 to "matched"),
        Triple(sp("Señorita", "Shawn Mendes", "Señorita", 190_000), lib("d", "Senorita", "SHAWN MENDES", "Senorita", 191_000), 90..100 to "matched"),
        Triple(sp("Ｂｌｕｅ　Ｍｏｎｄａｙ", "New Order", "Power, Corruption & Lies", 448_000), lib("e", "Blue Monday", "New Order", "Power Corruption and Lies", 448_000), 90..100 to "matched"),
        Triple(sp("Simon & Garfunkel", "Mrs. Robinson", "Bookends", 244_000), lib("f", "Mrs Robinson", "Simon and Garfunkel", "Bookends", 244_000), 0..89 to null),   // artist/title swapped: never auto
        Triple(sp("Dreams - Live", "Fleetwood Mac", "The Dance", 271_000), lib("g", "Dreams", "Fleetwood Mac", "Rumours", 257_000), 60..89 to "uncertain"),
        Triple(sp("Blinding Lights - Instrumental", "The Weeknd", "After Hours", 200_000), lib("h", "Blinding Lights", "The Weeknd", "After Hours", 200_000), 60..89 to "uncertain"),
        Triple(sp("Wish You Were Here", "Pink Floyd", "Wish You Were Here", 500_000), lib("i", "Wish You Were Here", "Pink Floyd", "Wish You Were Here", 335_000), 60..95 to "uncertain"),
        Triple(sp("Yesterday", "The Beatles", "Help!", 125_000), lib("j", "Yesterday", "Boyz II Men", "II", 186_000), 0..75 to null),
        Triple(sp("Halo", "Beyoncé", "I Am... Sasha Fierce", 261_000), lib("k", "Hello", "Adele", "25", 295_000), 0..59 to "missing"),
        Triple(sp("Formation (Explicit)", "Beyonce", "Lemonade", 206_000, isrc = "USSM11600592"), lib("l", "Formation", "Beyoncé", "Lemonade", 206_000, "USSM11600592"), 100..100 to "matched"),
    )

    @Test fun labelledPairs() {
        for ((s, l, exp) in cases) {
            val r = Matcher(listOf(l)).match(s)
            val (range, status) = exp
            val pct = if (r.status == "matched") r.pct else r.candidates.firstOrNull()?.second?.let { Math.round(it * 100).toInt() } ?: r.pct
            assertTrue("${s.name} / ${l.title}: $pct % not in $range (${r.status})", pct in range)
            if (status != null) assertEquals("${s.name} / ${l.title} ($pct %)", status, r.status)
        }
    }

    @Test fun thresholds() {
        assertEquals(0.90, Matcher.SURE, 0.0); assertEquals(0.60, Matcher.MAYBE, 0.0)
        val r = Matcher(listOf(lib("a", "Bohemian Rhapsody", "Queen", "A Night at the Opera", 355_000))).match(sp("Bohemian Rhapsody", "Queen", "A Night at the Opera", 355_000))
        assertEquals(100, r.pct)
        assertEquals(100, r.toMap()["pct"])
    }

    @Test fun rememberedDecisionsWin() {
        val libs = listOf(lib("Music/FM/Rumours/02 Dreams.flac", "Dreams", "Fleetwood Mac", "Rumours", 257_000))
        val live = sp("Dreams - Live", "Fleetwood Mac", "The Dance", 271_000, id = "t4")
        val r0 = Matcher(libs).match(live)
        assertEquals("uncertain", r0.status)
        val mem = PlaylistImport.memoryUpdates(listOf(r0), mapOf("t4" to "Music/FM/Rumours/02 Dreams.flac"))
        assertEquals(mapOf("sp:t4" to "Music/FM/Rumours/02 Dreams.flac"), mem)
        val r1 = Matcher(libs, mem).match(live)
        assertEquals("matched", r1.status); assertTrue(r1.remembered); assertEquals(100, r1.pct)
        val r2 = Matcher(libs, mapOf("sp:t4" to "skip")).match(live)
        assertEquals("missing", r2.status); assertTrue(r2.remembered)
        // a remembered file that left the HiBy is not used: matched again by score
        assertEquals("uncertain", Matcher(libs, mapOf("sp:t4" to "Music/gone.flac")).match(live).status)
    }

    @Test fun exportsRoundTrip() {
        val libs = listOf(lib("Music/Queen/Opera/11 Bohemian Rhapsody.flac", "Bohemian Rhapsody", "Queen", "A Night at the Opera", 355_000),
            lib("Music/FM/Rumours/02 Dreams.flac", "Dreams", "Fleetwood Mac", "Rumours", 257_000))
        val tracks = listOf(sp("Bohemian Rhapsody", "Queen", "A Night at the Opera", 355_000, pos = 0), sp("Dreams - Live", "Fleetwood Mac", "The Dance", 271_000, id = "t4", pos = 1),
            sp("Nothing Here", "Nobody", "None", 100_000, pos = 2))
        val r = Matcher(libs).matchAll(tracks)
        val ch = mapOf("t4" to "Music/FM/Rumours/02 Dreams.flac")
        val pl = M3uWriter.pathFor("Road Trip")
        val all = PlaylistImport.exportM3u8(r, ch, PlaylistImport.Which.ALL, pl)
        assertEquals(listOf("Music/Queen/Opera/11 Bohemian Rhapsody.flac", "Music/FM/Rumours/02 Dreams.flac"), M3uWriter.read(pl, all))
        assertTrue(all.contains("#EXTINF:100,Nobody - Nothing Here [not on the HiBy]"))
        val present = PlaylistImport.exportM3u8(r, ch, PlaylistImport.Which.PRESENT, pl)
        assertFalse(present.contains("not on the HiBy"))
        val missing = PlaylistImport.exportM3u8(r, ch, PlaylistImport.Which.MISSING, pl)
        assertTrue(M3uWriter.read(pl, missing).isEmpty())
        val csv = PlaylistImport.exportCsv(r, ch, PlaylistImport.Which.ALL).lines()
        assertEquals("﻿position,title,artist,album,duration,isrc,spotify,status,match,file", csv[0])
        assertTrue(csv[1], csv[1].endsWith(",on_hiby,100,Music/Queen/Opera/11 Bohemian Rhapsody.flac"))
        assertTrue(csv[2], csv[2].endsWith(",on_hiby,100,Music/FM/Rumours/02 Dreams.flac"))
        assertTrue(csv[3], csv[3].contains(",missing,"))
        assertEquals(2, PlaylistImport.exportCsv(r, ch, PlaylistImport.Which.MISSING).lines().count { it.isNotEmpty() })
    }

    // ------------------------------------------------------------------ recommendations

    private val recLib: List<RecTrack> by lazy {
        val out = ArrayList<RecTrack>()
        val artists = listOf(Triple("Miles Davis", "Jazz", 1959), Triple("John Coltrane", "Jazz", 1961), Triple("Bill Evans", "Jazz", 1961), Triple("Chet Baker", "Jazz", 1956),
            Triple("Radiohead", "Alternative Rock", 2000), Triple("Muse", "Alternative Rock", 2003), Triple("Arcade Fire", "Indie Rock; Alternative Rock", 2004),
            Triple("Daft Punk", "Electronic", 2001), Triple("Justice", "Electronic", 2007), Triple("Air", "Electronic", 1998))
        for ((a, g, y) in artists) for (al in 1..2) for (n in 1..6)
            out += RecTrack("Music/$a/Album $al/0$n Song $n.flac", "Song $n", a, "Album $al", g, y + al, n, 240_000)
        out
    }

    @Test fun recommendationsWithoutHistory() {
        val r = Recommender(recLib, emptyList(), 1_800_000_000, "2026-12-15")
        val mixes = r.all()
        assertTrue(mixes.map { it.id }.containsAll(listOf("daily-1", "daily-2", "daily-3", "similar", "deep-cuts", "decade")))
        assertFalse(mixes.any { it.id == "rediscover" })                // needs history
        assertEquals(mixes.map { it.toMap() }, Recommender(recLib, emptyList(), 1_800_000_000, "2026-12-15").all().map { it.toMap() })   // deterministic
        for (m in mixes) {
            assertTrue(m.reason.isNotBlank())
            assertEquals(m.paths.size, m.paths.toSet().size)
            // the same artist never twice in a row when others are there
            val art = m.paths.map { it.split('/')[1] }
            assertTrue("${m.title}: $art", art.zipWithNext().count { (a, b) -> a == b } <= m.paths.size / 6)
        }
    }

    @Test fun recommendationsFromHistory() {
        val t0 = 1_780_000_000L; val now = t0 + 200L * 86400
        val plays = ArrayList<Play>()
        // Radiohead and Muse played together in sessions (long ago and lately)
        for (d in 0 until 20) for (k in 1..3) {
            plays += Play("Music/Radiohead/Album 1/0$k Song $k.flac", t0 + d * 86400L + k * 300)
            plays += Play("Music/Muse/Album 1/0$k Song $k.flac", t0 + d * 86400L + k * 300 + 120)
        }
        for (d in 180 until 190) plays += Play("Music/Radiohead/Album 2/01 Song 1.flac", t0 + d * 86400L)
        val tsv = plays.joinToString("\n") { "${it.time}\t/usr/data/mnt/sd_0/${it.path}\t240000" }
        val parsed = Recommender.parseHistory("# history\n$tsv\nbad line\n")
        assertEquals(plays.size, parsed.size)
        val r = Recommender(recLib, parsed, now, "2026-12-15")
        val mixes = r.all().associateBy { it.id }
        assertTrue(mixes["daily-1"]!!.title.contains("Alternative Rock"))
        assertTrue(mixes["similar"]!!.title.contains("Radiohead"))
        assertTrue(mixes["similar"]!!.reason.contains("Muse"))
        assertTrue(mixes["rediscover"]!!.paths.any { it.startsWith("Music/Muse/Album 1/") })     // played a lot, not since day 20
        assertFalse(mixes["deep-cuts"]!!.paths.any { it.startsWith("Music/Radiohead/Album 1/0") && it.contains("Song 1.") })
    }
}
