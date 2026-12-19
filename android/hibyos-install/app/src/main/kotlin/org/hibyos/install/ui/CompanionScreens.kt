package org.hibyos.install.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import org.hibyos.install.Actions
import org.hibyos.install.R
import org.hibyos.install.Screen
import org.hibyos.install.UiState
import org.hibyos.install.connected.CompanionModel
import org.hibyos.install.connected.LibraryPhase
import org.hibyos.install.core.companion.AutoEq
import org.hibyos.install.core.companion.PlaylistImport
import org.hibyos.install.core.companion.SpotifyApi

// ---- Spotify --------------------------------------------------------------------------------

const val SPOTIFY_DASHBOARD = "https://developer.spotify.com/dashboard"

@Composable
fun SpotifyScreen(s: UiState, a: Actions) {
    val comp = LocalCompanion.current
    val sp = comp.state.spotify
    val m = comp.model
    var typed by remember { mutableStateOf(sp.clientId) }
    val signedIn = sp.account != null
    LaunchedEffect(signedIn) { if (signedIn && sp.playlists == null) m?.loadPlaylists() }
    val bottom: (@Composable ColumnScope.() -> Unit)? = when {
        sp.work != null -> null
        sp.inUse == null -> { { PrimaryButton(stringResource(R.string.byos_sp_save_id), enabled = typed.isNotBlank()) { m?.setClientId(typed) } } }
        !signedIn -> { { PrimaryButton(stringResource(R.string.byos_sp_sign_in), color = C.green) { m?.signIn() } } }
        else -> null
    }
    CompanionPage(s, a, Screen.SPOTIFY, busy = false, bottom = bottom) {
        sp.error?.let { ErrorSection(it) }
        sp.work?.let { WorkCard(it) }
        if (sp.inUse == null || !signedIn) {
            Section(header = stringResource(R.string.byos_sp_setup_h), footer = stringResource(R.string.byos_sp_setup_footer)) {
                row { StepText(1, stringResource(R.string.byos_sp_step1)) }
                row(stepInset) { StepText(2, stringResource(R.string.byos_sp_step2)) }
                row(stepInset) { StepText(3, stringResource(R.string.byos_sp_step3, org.hibyos.install.core.companion.SpotifyAuth.ANDROID_REDIRECT)) }
                row(stepInset) { StepText(4, stringResource(R.string.byos_sp_step4)) }
                row(stepInset) { StepText(5, stringResource(R.string.byos_sp_step5)) }
                row { Item(title = stringResource(R.string.byos_sp_open_dashboard), titleColor = C.blue, trailing = { Glyph(Glyphs.External, C.blue, 18.dp) }) { a.openUrl(SPOTIFY_DASHBOARD) } }
            }
            Section(header = stringResource(R.string.byos_sp_id_h), footer = stringResource(if (sp.inUse != null) R.string.byos_sp_id_ok else R.string.byos_sp_id_footer)) {
                row { Field(value = typed, hint = stringResource(R.string.byos_sp_id_hint), onGo = { m?.setClientId(typed) }, onChange = { typed = it.trim().take(64) }) }
            }
            return@CompanionPage
        }
        Section(header = stringResource(R.string.byos_sp_account_h)) {
            row {
                Item(title = sp.account!!.ifEmpty { "Spotify" }, icon = { IconTile(TabGlyphs.Waves, C.green) },
                    trailing = { NavAction(stringResource(R.string.byos_sp_sign_out)) { m?.signOut() } })
            }
        }
        val list = sp.playlists
        if (list != null) Section(header = stringResource(R.string.byos_sp_playlists_h), footer = stringResource(R.string.byos_sp_playlists_footer)) {
            for (p in list) row {
                val title = if (p.id == SpotifyApi.LIKED) stringResource(R.string.byos_sp_liked) else p.name
                Item(title = title, subtitle = listOfNotNull(songs(p.tracks), p.owner.takeIf { !p.own && it.isNotEmpty() }).joinToString("  ·  "),
                    icon = { IconTile(TabGlyphs.Playlists, if (p.id == SpotifyApi.LIKED) C.purple else C.green) }, chevron = true,
                    enabled = sp.work == null) {
                    m?.openSpotify(p)
                    a.go(Screen.SPOTIFY_PLAYLIST)
                }
            }
        }
    }
}

@Composable
fun SpotifyPlaylistScreen(s: UiState, a: Actions) {
    val ui = LocalSync.current
    val comp = LocalCompanion.current
    val m = comp.model
    val sp = comp.state.spotify
    val o = sp.open
    NeedLibrary()
    val libReady = ui.state.library is LibraryPhase.Ready
    LaunchedEffect(libReady, o?.tracks != null) { if (libReady) m?.matchOpen() }
    val r = o?.results
    val bottom: (@Composable ColumnScope.() -> Unit)? = if (r == null || sp.work != null) null else { {
        PrimaryButton(stringResource(R.string.byos_sp_save), enabled = ui.state.connected != null) { m?.saveSpotify() }
    } }
    CompanionPage(s, a, Screen.SPOTIFY_PLAYLIST, title = o?.playlist?.let { if (it.id == SpotifyApi.LIKED) stringResource(R.string.byos_sp_liked) else it.name }
        ?: stringResource(R.string.byos_sp_playlist_title), busy = sp.work != null, bottom = bottom) {
        sp.error?.let { ErrorSection(it) }
        sp.work?.let { WorkCard(it) }
        if (ui.state.connected == null) ConnectionCard(a) else LibraryStatus()
        if (o == null || r == null) return@CompanionPage
        val c = PlaylistImport.counts(r, o.choices)
        o.savedAs?.let { f ->
            Section { row { Item(title = stringResource(R.string.byos_sp_saved, f), icon = { IconTile(Glyphs.Check, C.green) }) } }
        }
        Section(header = stringResource(R.string.byos_sp_result_h), footer = stringResource(R.string.byos_sp_result_footer)) {
            row { Item(title = stringResource(R.string.byos_sp_matched), value = c["matched"].toString(), valueColor = C.green) }
            row { Item(title = stringResource(R.string.byos_sp_suggested), value = c["uncertain"].toString(), valueColor = C.orange) }
            row { Item(title = stringResource(R.string.byos_sp_missing), value = c["missing"].toString(), valueColor = C.red) }
            if ((c["uncertain"] ?: 0) > 0) row {
                Item(title = stringResource(R.string.byos_sp_accept, 75), titleColor = C.blue) { m?.acceptSuggested(75) }
            }
        }
        Section(header = stringResource(R.string.byos_sp_songs_h)) {
            for (res in r.take(500)) row {
                val key = PlaylistImport.key(res.track)
                val choice = o.choices[key]
                val path = PlaylistImport.chosen(res, o.choices)
                val status = when {
                    choice == "skip" -> stringResource(R.string.byos_sp_skipped)
                    path != null -> stringResource(R.string.byos_sp_on_hiby, if (choice != null) 100 else res.pct) + "  ·  " + path.substringAfterLast('/')
                    res.status == "uncertain" -> stringResource(R.string.byos_sp_maybe, res.pct) + (res.candidates.firstOrNull()?.let { "  ·  " + it.first.title + " — " + it.first.artist } ?: "")
                    else -> stringResource(R.string.byos_sp_not_on_hiby)
                }
                val color = when {
                    path != null -> C.green
                    res.status == "uncertain" && choice == null -> C.orange
                    else -> C.red
                }
                Item(title = res.track.name, subtitle = res.track.artists.joinToString(", ") + "\n" + status,
                    icon = { Glyph(if (path != null) Glyphs.Check else if (res.status == "uncertain" && choice == null) Glyphs.Info else Glyphs.Cross, color, 18.dp) },
                    trailing = when {
                        res.status == "uncertain" && choice == null && res.candidates.isNotEmpty() -> ({
                            NavAction(stringResource(R.string.byos_sp_use)) { m?.choose(key, res.candidates[0].first.path) }
                        })
                        choice != null -> ({ NavAction(stringResource(R.string.byos_sp_undo)) { m?.choose(key, null) } })
                        path != null -> ({ NavAction(stringResource(R.string.byos_sp_skip)) { m?.choose(key, "skip") } })
                        else -> null
                    })
            }
        }
        if (r.size > 500) FootNote(stringResource(R.string.byos_media_more, 500))
        Section(header = stringResource(R.string.byos_sp_export_h), footer = stringResource(R.string.byos_sp_export_footer)) {
            row { Item(title = stringResource(R.string.byos_sp_ex_missing_csv), icon = { IconTile(Glyphs.Share, C.blue) }) { m?.exportSpotify(PlaylistImport.Which.MISSING, true) } }
            row(iconInset) { Item(title = stringResource(R.string.byos_sp_ex_missing_m3u), icon = { IconTile(Glyphs.Share, C.blue) }) { m?.exportSpotify(PlaylistImport.Which.MISSING, false) } }
            row(iconInset) { Item(title = stringResource(R.string.byos_sp_ex_present_m3u), icon = { IconTile(Glyphs.Share, C.blue) }) { m?.exportSpotify(PlaylistImport.Which.PRESENT, false) } }
            row(iconInset) { Item(title = stringResource(R.string.byos_sp_ex_all_csv), icon = { IconTile(Glyphs.Share, C.blue) }) { m?.exportSpotify(PlaylistImport.Which.ALL, true) } }
        }
    }
}

// ---- Sound: AutoEq and EQ curves ------------------------------------------------------------

private val curveNames = linkedMapOf("bass" to R.string.byos_eq_bass, "vocal" to R.string.byos_eq_vocal, "treble" to R.string.byos_eq_treble,
    "loud" to R.string.byos_eq_loud, "warm" to R.string.byos_eq_warm)

@Composable
fun SoundScreen(s: UiState, a: Actions) {
    val ui = LocalSync.current
    val comp = LocalCompanion.current
    val m = comp.model
    val eq = comp.state.eq
    val connected = ui.state.connected != null
    val bottom: (@Composable ColumnScope.() -> Unit)? = if (eq.profile == null || eq.chosen == null || eq.work != null) null else { {
        PrimaryButton(stringResource(R.string.byos_eq_send, eq.chosen.name), enabled = connected) { m?.sendEqProfile() }
        LinkButton(stringResource(R.string.cancel)) { m?.chooseEq(null) }
    } }
    CompanionPage(s, a, Screen.SOUND, bottom = bottom) {
        if (!connected) ConnectionCard(a)
        eq.error?.let { ErrorSection(it) }
        eq.work?.let { WorkCard(it) }
        eq.sent?.let { (res, what) ->
            Section(footer = stringResource(R.string.byos_eq_sent_footer)) {
                row { Item(title = stringResource(res, what), icon = { IconTile(Glyphs.Check, C.green) }) }
            }
        }
        val chosen = eq.chosen
        val profile = eq.profile
        if (chosen != null && profile != null) {
            val p = remember(profile) { AutoEq.parseApo(profile) }
            Section(header = chosen.name, footer = stringResource(R.string.byos_eq_profile_footer, chosen.source, p.filters.size, p.preamp.toString())) {
                row { Curve(p) }
            }
            return@CompanionPage
        }
        Txt(stringResource(R.string.byos_eq_autoeq_h).uppercase(), T.header, Modifier.padding(start = 32.dp, end = 32.dp, bottom = 7.dp))
        SearchBar(eq.query, stringResource(R.string.byos_eq_search_hint)) { m?.searchEq(it) }
        val res = eq.results
        if (res != null && eq.query.trim().length >= 2) {
            if (res.isEmpty()) Section { row { TextRow(stringResource(R.string.byos_eq_none), T.sub) } }
            else Section(footer = stringResource(R.string.byos_eq_autoeq_footer)) {
                for (e in res) row {
                    Item(title = e.name, subtitle = listOf(e.source, e.rig).filter { it.isNotEmpty() }.joinToString("  ·  "), chevron = true,
                        enabled = eq.work == null) { m?.chooseEq(e) }
                }
            }
        } else FootNote(stringResource(R.string.byos_eq_autoeq_footer))
        Section(header = stringResource(R.string.byos_eq_curves_h), footer = stringResource(R.string.byos_eq_curves_footer)) {
            for ((key, name) in curveNames) row {
                val title = stringResource(name)
                Item(title = title, icon = { IconTile(TabGlyphs.Sliders, C.red) }, value = stringResource(R.string.byos_eq_send_short), valueColor = C.blue,
                    enabled = connected && eq.work == null) { m?.sendCurve(key, title) }
            }
        }
    }
}

/** The profile's response from 20 Hz to 20 kHz, ±12 dB. */
@Composable
private fun Curve(p: AutoEq.Profile) {
    Canvas(Modifier.fillMaxWidth().height(140.dp).padding(16.dp)) {
        val w = size.width
        val h = size.height
        fun y(db: Double) = (h / 2 - (db / 12.0 * h / 2)).toFloat().coerceIn(0f, h)
        for (db in listOf(-12.0, -6.0, 0.0, 6.0, 12.0)) drawLine(if (db == 0.0) C.tertiary else C.sep, Offset(0f, y(db)), Offset(w, y(db)), 1f)
        val path = Path()
        val n = 120
        for (i in 0..n) {
            val hz = 20.0 * Math.pow(1000.0, i.toDouble() / n)
            val x = w * i / n
            val v = y(AutoEq.responseDb(p, hz))
            if (i == 0) path.moveTo(x, v) else path.lineTo(x, v)
        }
        drawPath(path, C.blue, style = Stroke(width = 2.5f))
    }
}
