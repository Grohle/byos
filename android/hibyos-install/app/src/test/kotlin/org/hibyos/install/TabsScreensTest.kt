package org.hibyos.install

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Modifier
import com.github.takahirom.roborazzi.RoborazziOptions
import com.github.takahirom.roborazzi.RoborazziTaskType
import com.github.takahirom.roborazzi.captureRoboImage
import org.hibyos.install.connected.Album
import org.hibyos.install.connected.CompanionState
import org.hibyos.install.connected.EqState
import org.hibyos.install.connected.Library
import org.hibyos.install.connected.LibraryPhase
import org.hibyos.install.connected.Link
import org.hibyos.install.connected.MediaItem
import org.hibyos.install.connected.MediaKind
import org.hibyos.install.connected.MediaPhase
import org.hibyos.install.connected.MixesState
import org.hibyos.install.connected.OrganizeDone
import org.hibyos.install.connected.OrganizeState
import org.hibyos.install.connected.Organizer
import org.hibyos.install.connected.PairedDevice
import org.hibyos.install.connected.Playlists
import org.hibyos.install.connected.SpotifyOpen
import org.hibyos.install.connected.SpotifyState
import org.hibyos.install.connected.SyncDevice
import org.hibyos.install.connected.SyncDeviceInfo
import org.hibyos.install.connected.SyncSpace
import org.hibyos.install.connected.SyncState
import org.hibyos.install.connected.Track
import org.hibyos.install.core.companion.AutoEq
import org.hibyos.install.core.companion.Matcher
import org.hibyos.install.core.companion.LibTrack
import org.hibyos.install.core.companion.Mix
import org.hibyos.install.core.companion.SpotifyPlaylist
import org.hibyos.install.core.companion.SpotifyTrack
import org.hibyos.install.ui.App
import org.hibyos.install.ui.C
import org.hibyos.install.ui.CompanionUi
import org.hibyos.install.ui.LocalCompanion
import org.hibyos.install.ui.LocalStill
import org.hibyos.install.ui.LocalSync
import org.hibyos.install.ui.NoSync
import org.hibyos.install.ui.SyncUi
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.File

/** Draws the ByOS app's tabs in their states (to build/screens/tabs, or HIBYOS_SHOTS/tabs). */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35], qualifiers = "w412dp-h892dp-xhdpi")
class TabsScreensTest {
    private val dir = File(File(System.getenv("HIBYOS_SHOTS") ?: "build/screens"), "tabs")

    @OptIn(com.github.takahirom.roborazzi.ExperimentalRoborazziApi::class)
    private val options = RoborazziOptions(taskType = RoborazziTaskType.Record)

    private val nothing = object : Actions {
        override fun go(screen: Screen) {}
        override fun back() {}
        override fun cancel() {}
        override fun openUrl(url: String) {}
        override fun downloadFirmware() {}
        override fun pickFirmware() {}
        override fun forgetFirmware() {}
        override fun patch() {}
        override fun setAddress(text: String) {}
        override fun findPlayers() {}
        override fun connect(player: FoundPlayer?) {}
        override fun changePlayer() {}
        override fun send() {}
        override fun saveToFolder() {}
        override fun share() {}
        override fun checkUpdate() {}
        override fun downloadUpdate() {}
        override fun openNotice(item: NoticeItem?) {}
        override fun cleanUp() {}
    }

    private val dev = SyncDevice("192.168.1.20", 7340, "0123456789abcdef", "R3II_2025", true, true, true)
    private val info = SyncDeviceInfo(dev.deviceId, "R3II_2025", "1.2.0", "ByOS 1.2.0", false, true, true, 0x1ff)
    private val space = SyncSpace(0, 1, 63_864_569_856, 21_474_836_480, 1L shl 30, 300L shl 20)

    private fun t(path: String, title: String, artist: String, album: String) = Track("a:\\" + path.replace('/', '\\'), title, artist, "", album, "Rock", 2001)
    private val tracks = listOf(
        t("Music/ACDC/Back in Black/01 Hells Bells.flac", "Hells Bells", "AC/DC", "Back in Black"),
        t("Music/ACDC/Back in Black/02 Shoot.flac", "Shoot to Thrill", "AC/DC", "Back in Black"),
        t("Music/ACDC/Highway/01 Highway.flac", "Highway to Hell", "ACDC", "Highway to Hell"),
        t("Music/Beyonce/Halo.mp3", "Halo", "Beyonce", "I Am"),
        t("Music/Beyonce/Single Ladies.mp3", "Single Ladies", "Beyoncé", "I Am"),
        t("Music/Metallica/One.flac", "One", "Metallica", "Justice"),
        t("Music/Metallica/Blackened.flac", "Blackened", "Metalica", "Justice"),
    )
    private val lib = Library.build(tracks)
    private val on = SyncState(available = true, link = Link.Connected(dev, info, space), paired = listOf(PairedDevice(dev.deviceId, dev.name, dev.host)),
        library = LibraryPhase.Ready(lib), playlists = Playlists(files = listOf("Playlists/Road Trip.m3u8", "Playlists/ByOS · Daily Mix 1 · Rock.m3u8")))
    private val off = SyncState(available = true, paired = listOf(PairedDevice(dev.deviceId, dev.name, dev.host)), autoMiss = dev.name)

    private fun shot(name: String, stack: List<Screen>, sync: SyncState, comp: CompanionState = CompanionState(), tall: Boolean = false) {
        RuntimeEnvironment.setQualifiers(if (tall) "w412dp-h1600dp-xhdpi" else "w412dp-h892dp-xhdpi")
        val s = UiState(stack = stack)
        captureRoboImage(File(dir, "$name.png").path, options) {
            CompositionLocalProvider(LocalSync provides SyncUi(sync, NoSync), LocalCompanion provides CompanionUi(comp, null), LocalStill provides true) {
                Box(Modifier.fillMaxSize().background(C.bg)) { App(s, nothing) }
            }
        }
    }

    @Test
    fun library() {
        shot("library_1_connected", listOf(Screen.LIBRARY), on, CompanionState(media = mapOf(MediaKind.PODCASTS to MediaPhase.Ready(
            listOf(MediaItem("Podcasts/Radio/2026-12-01 Ep 1.mp3", "2026-12-01 Ep 1.mp3", 30_000_000, 0, "Radio"))))))
        shot("library_2_not_found", listOf(Screen.LIBRARY), off)
        shot("library_3_podcasts", listOf(Screen.LIBRARY, Screen.MEDIA), on, CompanionState(kind = MediaKind.PODCASTS, media = mapOf(MediaKind.PODCASTS to MediaPhase.Ready(listOf(
            MediaItem("Podcasts/Radio/2026-12-01 Ep 1.mp3", "2026-12-01 Ep 1.mp3", 30_000_000, 0, "Radio"),
            MediaItem("Podcasts/Radio/2026-12-08 Ep 2.mp3", "2026-12-08 Ep 2.mp3", 31_000_000, 0, "Radio"),
            MediaItem("Podcasts/Science/Black holes.m4a", "Black holes.m4a", 21_000_000, 0, "Science"))))))
        shot("library_4_videos_empty", listOf(Screen.LIBRARY, Screen.MEDIA), on, CompanionState(kind = MediaKind.VIDEOS, media = mapOf(MediaKind.VIDEOS to MediaPhase.Ready(emptyList()))))
    }

    @Test
    fun playlists() {
        shot("playlists_1", listOf(Screen.PLAYLISTS), on)
        val mixes = listOf(Mix("daily-rock", "Daily Mix 1 · Rock", "Rock you play most", tracks.map { Library.cardPath(it.path)!! }),
            Mix("decade", "2000s", "Your decade", tracks.take(5).map { Library.cardPath(it.path)!! }))
        shot("playlists_2_mixes", listOf(Screen.PLAYLISTS, Screen.MIXES), on, CompanionState(mixes = MixesState(mixes = mixes, plays = 120, saved = setOf("decade"))))
        shot("playlists_3_spotify_setup", listOf(Screen.PLAYLISTS, Screen.SPOTIFY), on, CompanionState(), tall = true)
        val pls = listOf(SpotifyPlaylist("liked", "Liked Songs", "Ana", "ana", 412, null, true, false, null),
            SpotifyPlaylist("p1", "Road Trip", "Ana", "ana", 3, null, true, false, null))
        shot("playlists_4_spotify", listOf(Screen.PLAYLISTS, Screen.SPOTIFY), on,
            CompanionState(spotify = SpotifyState(clientId = "x", inUse = "0123456789abcdef0123456789abcdef", account = "Ana", playlists = pls)))
        val lt = tracks.map { LibTrack(Library.cardPath(it.path)!!, it.title, it.artist, it.albumArtist, it.album, 0) }
        val st = listOf(SpotifyTrack("t1", "Hells Bells", listOf("AC/DC"), "Back in Black", 312000, null, false, 0),
            SpotifyTrack("t2", "Single Ladies (Put a Ring on It)", listOf("Beyoncé"), "I Am... Sasha Fierce", 193000, null, false, 1),
            SpotifyTrack("t3", "Bohemian Rhapsody", listOf("Queen"), "A Night at the Opera", 354000, null, false, 2))
        val res = Matcher(lt).matchAll(st)
        shot("playlists_5_spotify_match", listOf(Screen.PLAYLISTS, Screen.SPOTIFY, Screen.SPOTIFY_PLAYLIST), on,
            CompanionState(spotify = SpotifyState(inUse = "x", account = "Ana", open = SpotifyOpen(pls[1], st, res))), tall = true)
    }

    @Test
    fun organize() {
        shot("organize_1_start", listOf(Screen.ORGANIZE), on)
        val groups = Organizer.groups(tracks)
        val chosen = Organizer.suggested(groups)
        shot("organize_2_found", listOf(Screen.ORGANIZE), on, CompanionState(organize = OrganizeState(groups = groups, chosen = chosen,
            artistChanges = Organizer.changes(tracks, chosen), noCover = lib.albums.take(2), noLyrics = tracks.take(5))), tall = true)
        shot("organize_3_done", listOf(Screen.ORGANIZE), on, CompanionState(organize = OrganizeState(done = OrganizeDone(2, 1, 4, true, false))))
        shot("organize_4_offline", listOf(Screen.ORGANIZE), off)
    }

    @Test
    fun device() {
        shot("device_1_connected", listOf(Screen.SYNC), on, tall = true)
        shot("device_2_remembered", listOf(Screen.SYNC), off, tall = true)
        shot("device_3_first_time", listOf(Screen.SYNC), SyncState(available = true), tall = true)
        val e = AutoEq.Entry("Truthear Hexa", "./crinacle/711 in-ear/Truthear Hexa", "crinacle", "711")
        shot("device_4_sound", listOf(Screen.SYNC, Screen.SOUND), on, CompanionState(eq = EqState(query = "hexa", results = listOf(e))), tall = true)
        shot("device_5_sound_profile", listOf(Screen.SYNC, Screen.SOUND), on, CompanionState(eq = EqState(chosen = e,
            profile = "Preamp: -5.4 dB\nFilter 1: ON LSC Fc 105 Hz Gain 4.5 dB Q 0.70\nFilter 2: ON PK Fc 2000 Hz Gain -3.0 dB Q 1.20\nFilter 3: ON HSC Fc 10000 Hz Gain 2.0 dB Q 0.70\n")))
    }
}
