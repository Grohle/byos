package org.hibyos.install.core.companion

import org.hibyos.install.core.testing.MockSpotify
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import java.net.HttpURLConnection
import java.net.URI

class CompanionTest {
    // ------------------------------------------------------------------ settings bundle

    private val sample = """
        #BYOS-SETTINGS 1
        @meta from ByOS Desktop · ANA-PC
        @meta created 2026-12-15T13:00:00Z
        @section home
        layout 2
        icon 56
        dock music settings radio files
        page books tidal qobuz
        @section control_center
        cc v2 npwide airplane noise bt
        @section sound
        gain 1
        balance -2
        eqbands -20,0,10,0,0,0,0,10,20,30
        @section mseb_presets
        Warm	80	40,40,50,40,40,40,40,40,40,30
        @file peq/HD 650.peq
        Preamp: -6.1 dB
        Filter 1: ON LSC Fc 105 Hz Gain 6.4 dB Q 0.70
        @endfile
        @section spotify
        client_id 0123456789abcdef0123456789abcdef
        refresh_token abc
    """.trimIndent() + "\n"

    @Test fun bundleRoundTrip() {
        val b = SettingsBundle.parse(sample)
        assertEquals(listOf("home", "control_center", "sound", "peq_presets", "mseb_presets", "spotify"), b.sectionIds())
        val again = SettingsBundle.parse(SettingsBundle.write(b))
        assertEquals(SettingsBundle.write(b), SettingsBundle.write(again))
        assertEquals("Preamp: -6.1 dB\nFilter 1: ON LSC Fc 105 Hz Gain 6.4 dB Q 0.70\n", again.files["peq/HD 650.peq"])
        val noSecret = SettingsBundle.filter(b, b.sectionIds().toSet(), dropSensitive = true)
        assertFalse("spotify" in noSecret.sectionIds())
        val onlyCc = SettingsBundle.filter(b, setOf("control_center", "peq_presets"))
        assertEquals(listOf("control_center", "peq_presets"), onlyCc.sectionIds())
        val sum = SettingsBundle.summary(b).associateBy { it["id"] }
        assertEquals("HD 650", sum["peq_presets"]!!["detail"])
        assertEquals("Warm", sum["mseb_presets"]!!["detail"])
    }

    private fun refused(text: String, what: String) {
        try { SettingsBundle.parse(text); fail("accepted: $what") } catch (e: SettingsBundle.BundleException) { }
    }

    @Test fun bundleRefusesBadInput() {
        refused("hello\n", "no magic")
        refused("#BYOS-SETTINGS 2\n", "newer version")
        refused("#BYOS-SETTINGS 1\n@section nope\nx 1\n", "unknown section")
        refused("#BYOS-SETTINGS 1\n@section home\ncc v2\n", "cc line in home")
        refused("#BYOS-SETTINGS 1\n@section sound\nlineout 1\n", "line out is never restored")
        refused("#BYOS-SETTINGS 1\n@section sound\nvolume 200\n", "volume is never restored")
        refused("#BYOS-SETTINGS 1\n@section sound\ngain 7\n", "out of range")
        refused("#BYOS-SETTINGS 1\n@section sound\nmsebrange 50\n", "msebrange not 40/80/200")
        refused("#BYOS-SETTINGS 1\n@file ../etc/passwd.peq\nx\n@endfile\n", "path escape")
        refused("#BYOS-SETTINGS 1\n@file peq/a.sh\nx\n@endfile\n", "wrong extension")
        refused("#BYOS-SETTINGS 1\n@file peq/x.peq\nnot an eq\n@endfile\n", "not APO")
        refused("#BYOS-SETTINGS 1\n@file peq/x.peq\nPreamp: 1 dB\n", "no endfile")
        refused("#BYOS-SETTINGS 1\nlayout 2\n", "outside a section")
        refused("#BYOS-SETTINGS 1\n@section power\nmode 1\u0001\n", "control char")
        refused("#BYOS-SETTINGS 1\n@section mseb_presets\nX\t50\t1,2,3\n", "bad mseb")
    }

    @Test fun downloadedContentBundles() {
        val p = SettingsBundle.peqBundle("ByOS Desktop", "t", "Sennheiser HD 650 (oratory1990)", HD650)
        val b = SettingsBundle.parse(SettingsBundle.write(p))
        assertEquals(listOf("peq/Sennheiser HD 650 (oratory1990).peq"), b.files.keys.toList())
        assertEquals("Sennheiser HD 650 (oratory1990)", SettingsBundle.safeName("Sennheiser HD 650 (oratory1990)"))
        assertEquals("Beyerdynamic DT 770 Pro 80 Ohm", SettingsBundle.safeName("Beyerdynamic DT 770 Pro 80 Ohm"))
        assertEquals("Cafe", SettingsBundle.safeName("Café"))
        assertEquals(32, SettingsBundle.safeName("x".repeat(60)).length)
        val e = SettingsBundle.parse(SettingsBundle.write(SettingsBundle.eqCurveBundle("a", "t", "Bass", listOf(60, 40, 20, 0, 0, 0, 0, 0, 0, 0))))
        assertEquals(listOf("eq 1", "eqbands 60,40,20,0,0,0,0,0,0,0"), e.sections["sound"])
        val m = SettingsBundle.parse(SettingsBundle.write(SettingsBundle.msebBundle("a", "t", listOf("Vocal\t40\t20,20,20,20,30,20,20,20,20,20"))))
        assertEquals("mseb/presets.txt", m.files.keys.single())
    }

    // ------------------------------------------------------------------ AutoEq

    @Test fun autoEqIndexAndSearch() {
        val idx = AutoEq.parseIndex(INDEX)
        assertEquals(5, idx.size)
        assertEquals("./HypetheSonics/GRAS%20RA0045%20in-ear/1MORE%20Aero%20(ANC%20Off)", idx[1].path)
        assertEquals("GRAS RA0045", idx[1].rig)
        val r = AutoEq.search(idx, "hd650")
        assertEquals(listOf("oratory1990", "crinacle"), r.map { it.source })
        assertEquals("https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/oratory1990/over-ear/Sennheiser%20HD%20650/Sennheiser%20HD%20650%20ParametricEQ.txt",
            r[0].parametricUrl())
        assertEquals(1, AutoEq.search(idx, "aero anc off").size)
        assertTrue(AutoEq.search(idx, "  ").isEmpty())
    }

    @Test fun apoNormalizedToTheHibyRanges() {
        val n = AutoEq.normalizeApo(HD650 + "Filter 11: ON PK Fc 15 Hz Gain 14 dB Q 0.10\nFilter 12: ON LP Fc 18000 Hz Q 0.7\n")
        val p = AutoEq.parseApo(n)
        assertEquals(10, p.filters.size)            // the extra (smallest |gain|) and the low-pass are dropped
        assertTrue(p.filters.all { it.gain in -9.0..9.0 && it.fc in 30.0..20000.0 && it.q in 0.2..20.0 })
        assertEquals(-6.1, p.preamp, 1e-9)
        val flat = AutoEq.responseDb(AutoEq.Profile(0.0, listOf(AutoEq.Filter(true, "PK", 1000.0, 6.0, 1.0))), 1000.0)
        assertEquals(6.0, flat, 0.05)
    }

    // ------------------------------------------------------------------ matching

    private val lib = listOf(
        LibTrack("Music/Queen/A Night at the Opera/11 Bohemian Rhapsody.flac", "Bohemian Rhapsody", "Queen", "Queen", "A Night at the Opera", 355_000),
        LibTrack("Music/Eagles/Hotel California/01 Hotel California.flac", "Hotel California", "Eagles", "Eagles", "Hotel California", 390_000),
        LibTrack("Music/Pink Floyd/Wish You Were Here/04 Wish You Were Here.mp3", "Wish You Were Here", "Pink Floyd", "Pink Floyd", "Wish You Were Here", 335_000),
        LibTrack("Music/Fleetwood Mac/Rumours/02 Dreams.flac", "Dreams", "Fleetwood Mac", "Fleetwood Mac", "Rumours", 257_000),
        LibTrack("Music/Beyonce/Lemonade/Formation.flac", "Formation", "Beyoncé", "Beyoncé", "Lemonade", 206_000, "USSM11600592"),
        LibTrack("Music/Daft Punk/RAM/08 Get Lucky.flac", "Get Lucky (feat. Pharrell Williams & Nile Rodgers)", "Daft Punk", "Daft Punk", "Random Access Memories", 369_000),
    )
    private fun t(name: String, artist: String, album: String, ms: Long, isrc: String? = null, pos: Int = 0) =
        SpotifyTrack("id-$name", name, listOf(artist), album, ms, isrc, false, pos)

    @Test fun matchingRules() {
        val m = Matcher(lib)
        assertEquals("matched", m.match(t("Bohemian Rhapsody - Remastered 2011", "Queen", "A Night at the Opera (2011 Remaster)", 354_947)).status)
        assertEquals("matched", m.match(t("Hotel California - 2013 Remaster", "Eagles", "Hotel California (2013 Remaster)", 391_376)).status)
        assertEquals("matched", m.match(t("Get Lucky", "Daft Punk", "Random Access Memories", 369_626)).status)
        // ISRC wins even with a different title
        assertEquals("Music/Beyonce/Lemonade/Formation.flac", m.match(t("Formation (Explicit)", "Beyonce", "Lemonade", 206_000, "USSM11600592")).path)
        // accents and case
        assertEquals("matched", m.match(t("formation", "BEYONCE", "Lemonade", 206_500)).status)
        // a live version on Spotify, the studio one on the HiBy: ask, never silently match
        val live = m.match(t("Dreams - Live", "Fleetwood Mac", "The Dance", 271_000))
        assertEquals("uncertain", live.status)
        assertEquals("Music/Fleetwood Mac/Rumours/02 Dreams.flac", live.candidates.first().first.path)
        // same title, very different duration: not sure
        assertEquals("uncertain", m.match(t("Wish You Were Here", "Pink Floyd", "Wish You Were Here", 500_000)).status)
        assertEquals("missing", m.match(t("Some Song Not On The HiBy", "Nobody", "Nowhere", 200_000)).status)
        assertNull(m.match(t("Some Song Not On The HiBy", "Nobody", "Nowhere", 200_000)).path)
    }

    @Test fun importPathsAndMissingCsv() {
        val m = Matcher(lib)
        val tracks = listOf(t("Bohemian Rhapsody", "Queen", "A Night at the Opera", 355_000, pos = 0), t("Dreams - Live", "Fleetwood Mac", "The Dance", 271_000, pos = 1),
            t("Nope, Nothing", "Nobody", "None", 100_000, pos = 2), t("Bohemian Rhapsody", "Queen", "A Night at the Opera", 355_000, pos = 3))
        val r = m.matchAll(tracks)
        assertEquals(listOf("Music/Queen/A Night at the Opera/11 Bohemian Rhapsody.flac"), PlaylistImport.paths(r, emptyMap()))   // duplicates once
        val choices = mapOf("id-Dreams - Live" to "Music/Fleetwood Mac/Rumours/02 Dreams.flac")
        assertEquals(2, PlaylistImport.paths(r, choices).size)
        assertEquals(mapOf("matched" to 3, "uncertain" to 0, "missing" to 1, "total" to 4), PlaylistImport.counts(r, choices))
        val csv = PlaylistImport.missingCsv(r, choices)
        assertTrue(csv, csv.contains("3,\"Nope, Nothing\",Nobody,None,1:40,,https://open.spotify.com/track/id-Nope, Nothing,missing,"))
        assertFalse(csv.contains("Dreams"))
    }

    // ------------------------------------------------------------------ Spotify against the mock

    @Test fun pkceSignInPlaylistsAndItems() {
        MockSpotify().use { sp ->
            val v = SpotifyAuth.verifier(); assertTrue(v.length in 43..128)
            val state = SpotifyAuth.state()
            val redirect = "http://127.0.0.1:43821/callback"
            val url = SpotifyAuth.authorizeUrl(MockSpotify.CLIENT, redirect, SpotifyAuth.challenge(v), state, sp.accounts)
            val c = URI(url).toURL().openConnection() as HttpURLConnection; c.instanceFollowRedirects = false
            assertEquals(302, c.responseCode)
            val back = SpotifyAuth.parseRedirect(c.getHeaderField("Location"))
            assertEquals(state, back["state"])
            try { SpotifyAuth.exchange(Http.DEFAULT, MockSpotify.CLIENT, back["code"]!!, redirect, SpotifyAuth.verifier(), sp.accounts); fail("wrong verifier accepted") }
            catch (e: SpotifyException) { assertEquals("invalid_grant", e.code) }
            val c2 = URI(SpotifyAuth.authorizeUrl(MockSpotify.CLIENT, redirect, SpotifyAuth.challenge(v), state, sp.accounts)).toURL().openConnection() as HttpURLConnection
            c2.instanceFollowRedirects = false
            val tok = SpotifyAuth.exchange(Http.DEFAULT, MockSpotify.CLIENT, SpotifyAuth.parseRedirect(c2.getHeaderField("Location"))["code"]!!, redirect, v, sp.accounts)
            assertEquals("refresh-1", tok.refresh)
            var saved = 0
            val api = SpotifyApi(Http.DEFAULT, MockSpotify.CLIENT, tok, sp.api, sp.accounts, onTokens = { saved++ })
            val pls = api.playlists()
            assertEquals(listOf("liked", "road", "old", "theirs"), pls.map { it.id })
            assertEquals(listOf(true, true, true, false), pls.map { it.own })
            assertEquals(2, pls[0].tracks)
            val road = api.tracks("road")
            assertEquals(5, road.size)                      // three pages of 2 items ("item" rows)
            assertEquals("GBUM71029604", road[0].isrc)
            assertEquals(listOf(0, 1, 2, 3, 4), road.map { it.position })
            assertEquals(1, api.tracks("old").size)         // /items 404 -> /tracks
            assertEquals(2, api.tracks(SpotifyApi.LIKED).size)
            try { api.tracks("theirs"); fail() } catch (e: SpotifyException) { assertEquals("http_403", e.code) }
            // an expired access token is refreshed once and saved
            val old = SpotifyApi(Http.DEFAULT, MockSpotify.CLIENT, SpotifyAuth.Tokens("dead", 0, "refresh-1", null), sp.api, sp.accounts, onTokens = { saved++ })
            assertEquals("ana", old.me()["id"]); assertEquals(1, sp.refreshes); assertEquals(1, saved)
            try { SpotifyAuth.refresh(Http.DEFAULT, "badc0000000000000000000000000000", "refresh-1", sp.accounts); fail() }
            catch (e: SpotifyException) { assertEquals("invalid_client", e.code); assertTrue(e.message!!.contains("Client ID")) }
        }
    }

    @Test fun clientIdResolution() {
        assertTrue(SpotifyClientId.valid("0123456789ABCDEF0123456789abcdef"))
        assertFalse(SpotifyClientId.valid("not-an-id"))
        assertEquals("0123456789abcdef0123456789abcdef" to "user", SpotifyClientId.resolve(" 0123456789abcdef0123456789abcdef "))
        // without a built-in ID in this build, no ID is null: the apps show the setup guide
        if (SpotifyClientId.builtIn() == null) assertNull(SpotifyClientId.resolve(null))
    }

    companion object {
        val HD650 = """
            Preamp: -6.1 dB
            Filter 1: ON LSC Fc 105 Hz Gain 6.4 dB Q 0.70
            Filter 2: ON PK Fc 8800 Hz Gain 5.1 dB Q 1.42
            Filter 3: ON PK Fc 118 Hz Gain -3.1 dB Q 0.50
            Filter 4: ON PK Fc 37 Hz Gain 0.7 dB Q 3.96
            Filter 5: ON PK Fc 3169 Hz Gain -1.7 dB Q 3.89
            Filter 6: ON HSC Fc 10000 Hz Gain -2.1 dB Q 0.70
            Filter 7: ON PK Fc 1227 Hz Gain -1.2 dB Q 2.53
            Filter 8: ON PK Fc 2055 Hz Gain 1.2 dB Q 3.23
            Filter 9: ON PK Fc 587 Hz Gain 0.4 dB Q 1.19
            Filter 10: ON PK Fc 5332 Hz Gain -1.1 dB Q 5.75
        """.trimIndent() + "\n"
        val INDEX = """
            # Index
            This is a list of all equalization profiles.

            - [1Custom SA02](./crinacle/711%20in-ear/1Custom%20SA02) by crinacle on 711
            - [1MORE Aero (ANC Off)](./HypetheSonics/GRAS%20RA0045%20in-ear/1MORE%20Aero%20(ANC%20Off)) by HypetheSonics on GRAS RA0045
            - [Sennheiser HD 650](./crinacle/GRAS%2043AG-7%20over-ear/Sennheiser%20HD%20650) by crinacle on GRAS 43AG-7
            - [Sennheiser HD 650](./oratory1990/over-ear/Sennheiser%20HD%20650) by oratory1990
            - [Sennheiser HD 660 S](./oratory1990/over-ear/Sennheiser%20HD%20660%20S) by oratory1990
        """.trimIndent()
    }
}
