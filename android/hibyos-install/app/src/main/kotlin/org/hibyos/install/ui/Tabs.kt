package org.hibyos.install.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.selection.selectable
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.RoundRect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import org.hibyos.install.Actions
import org.hibyos.install.R
import org.hibyos.install.Screen
import org.hibyos.install.Tab
import org.hibyos.install.UiState
import org.hibyos.install.connected.CompanionModel
import org.hibyos.install.connected.CompanionState
import org.hibyos.install.connected.LibraryNav
import org.hibyos.install.connected.LibraryPhase
import org.hibyos.install.connected.Link
import org.hibyos.install.connected.MediaKind
import org.hibyos.install.connected.MediaPhase
import org.hibyos.install.connected.Organizer
import org.hibyos.install.connected.SyncDevice
import org.hibyos.install.connected.SyncPaths
import org.hibyos.install.connected.Work
import org.hibyos.install.connected.M3u

/** The state of the companion features and the model that runs them (null in previews and tests). */
class CompanionUi(val state: CompanionState, val model: CompanionModel?)

val LocalCompanion = compositionLocalOf { CompanionUi(CompanionState(), null) }

// ---- glyphs of the tabs ---------------------------------------------------------------------

private fun DrawScope.stroke(c: Color, w: Float = 2f, build: Path.() -> Unit) {
    val k = size.minDimension / 24f
    val p = Path().apply(build)
    scale(k, k, pivot = Offset.Zero) { drawPath(p, c, style = Stroke(width = w, cap = StrokeCap.Round, join = StrokeJoin.Round)) }
}

private fun DrawScope.fill(c: Color, build: Path.() -> Unit) {
    val k = size.minDimension / 24f
    val p = Path().apply(build)
    scale(k, k, pivot = Offset.Zero) { drawPath(p, c) }
}

private fun Path.rr(l: Float, t: Float, r: Float, b: Float, radius: Float) = addRoundRect(RoundRect(l, t, r, b, CornerRadius(radius, radius)))

object TabGlyphs {
    val Library: GlyphDraw = { c ->
        stroke(c) {
            moveTo(4f, 4f); lineTo(4f, 20f); moveTo(8.5f, 4f); lineTo(8.5f, 20f)
            moveTo(12.5f, 5f); lineTo(17f, 19.5f); lineTo(20.5f, 18.4f); lineTo(16f, 3.9f); close()
        }
    }
    val Playlists: GlyphDraw = { c ->
        stroke(c) {
            moveTo(3.5f, 6f); lineTo(15f, 6f); moveTo(3.5f, 11f); lineTo(15f, 11f); moveTo(3.5f, 16f); lineTo(10f, 16f)
            moveTo(17.5f, 18f); lineTo(17.5f, 9f); lineTo(21f, 8f)
        }
        fill(c) { addOval(Rect(Offset(15.6f, 18f), 2.2f)) }
    }
    val Organize: GlyphDraw = { c ->
        stroke(c) {
            moveTo(4f, 20f); lineTo(15f, 9f)
            moveTo(17f, 3f); lineTo(17f, 7f); moveTo(15f, 5f); lineTo(19f, 5f)
            moveTo(20f, 10f); lineTo(20f, 13f); moveTo(18.5f, 11.5f); lineTo(21.5f, 11.5f)
            moveTo(9f, 3.5f); lineTo(9f, 6.5f); moveTo(7.5f, 5f); lineTo(10.5f, 5f)
        }
    }
    val Device: GlyphDraw = { c ->
        stroke(c) {
            rr(6.5f, 2.5f, 17.5f, 21.5f, 2.6f)
            moveTo(9f, 6f); lineTo(15f, 6f)
        }
        fill(c) { addOval(Rect(Offset(12f, 15f), 2.6f)) }
    }
    val Mic: GlyphDraw = { c ->
        stroke(c) {
            rr(9f, 3f, 15f, 14f, 3f)
            moveTo(6f, 11f); cubicTo(6f, 19f, 18f, 19f, 18f, 11f)
            moveTo(12f, 17.5f); lineTo(12f, 21f)
        }
    }
    val Headphones: GlyphDraw = { c ->
        stroke(c) {
            moveTo(4f, 15f); lineTo(4f, 12f); cubicTo(4f, 2f, 20f, 2f, 20f, 12f); lineTo(20f, 15f)
            rr(3f, 13f, 8f, 20.5f, 2f)
            rr(16f, 13f, 21f, 20.5f, 2f)
        }
    }
    val Video: GlyphDraw = { c ->
        stroke(c) {
            rr(3f, 6f, 16f, 18f, 2.5f)
            moveTo(16f, 10.5f); lineTo(21f, 7.5f); lineTo(21f, 16.5f); lineTo(16f, 13.5f)
        }
    }
    val Sparkle: GlyphDraw = { c ->
        fill(c) {
            moveTo(12f, 2.5f); cubicTo(12.8f, 8.5f, 15.5f, 11.2f, 21.5f, 12f); cubicTo(15.5f, 12.8f, 12.8f, 15.5f, 12f, 21.5f)
            cubicTo(11.2f, 15.5f, 8.5f, 12.8f, 2.5f, 12f); cubicTo(8.5f, 11.2f, 11.2f, 8.5f, 12f, 2.5f); close()
        }
    }
    val Waves: GlyphDraw = { c ->
        stroke(c, 2.2f) {
            moveTo(5f, 9f); cubicTo(9f, 7f, 15f, 7f, 19f, 9.5f)
            moveTo(6f, 12.5f); cubicTo(9.5f, 11f, 14.5f, 11f, 18f, 13f)
            moveTo(7f, 16f); cubicTo(10f, 15f, 14f, 15f, 17f, 16.5f)
        }
    }
    val Sliders: GlyphDraw = { c ->
        stroke(c) {
            moveTo(6f, 3.5f); lineTo(6f, 20.5f); moveTo(12f, 3.5f); lineTo(12f, 20.5f); moveTo(18f, 3.5f); lineTo(18f, 20.5f)
        }
        fill(c) {
            addOval(Rect(Offset(6f, 15f), 2.6f)); addOval(Rect(Offset(12f, 8f), 2.6f)); addOval(Rect(Offset(18f, 13f), 2.6f))
        }
    }
}

// ---- the tab bar ----------------------------------------------------------------------------

/** The bar at the bottom of the app, as on iOS: four tabs with an icon and a short name. */
@Composable
fun TabBar(selected: Tab, onSelect: (Tab) -> Unit) {
    Column(Modifier.fillMaxWidth().background(Color(0xF0121214)).windowInsetsPadding(WindowInsets.navigationBars)) {
        Box(Modifier.fillMaxWidth().height(0.5.dp).background(C.sep))
        Row(Modifier.fillMaxWidth().heightIn(min = 50.dp), horizontalArrangement = Arrangement.SpaceEvenly) {
            for (t in Tab.entries) {
                val on = t == selected
                val color = if (on) C.blue else C.grey
                Column(Modifier.weight(1f).heightIn(min = 50.dp)
                    .selectable(selected = on, role = Role.Tab, interactionSource = remember { MutableInteractionSource() }, indication = null) { onSelect(t) }
                    .padding(top = 6.dp, bottom = 4.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                    Glyph(tabGlyph(t), color, 25.dp)
                    Txt(stringResource(tabName(t)), T.caption.copy(color = color, fontSize = 10.sp, lineHeight = 13.sp), Modifier.padding(top = 2.dp), maxLines = 1)
                }
            }
        }
    }
}

fun tabGlyph(t: Tab): GlyphDraw = when (t) {
    Tab.LIBRARY -> TabGlyphs.Library
    Tab.PLAYLISTS -> TabGlyphs.Playlists
    Tab.ORGANIZE -> TabGlyphs.Organize
    Tab.DEVICE -> TabGlyphs.Device
}

fun tabName(t: Tab): Int = when (t) {
    Tab.LIBRARY -> R.string.byos_tab_library
    Tab.PLAYLISTS -> R.string.byos_tab_playlists
    Tab.ORGANIZE -> R.string.byos_tab_organize
    Tab.DEVICE -> R.string.byos_tab_device
}

fun kindName(k: MediaKind): Int = when (k) {
    MediaKind.PODCASTS -> R.string.byos_kind_podcasts
    MediaKind.AUDIOBOOKS -> R.string.byos_kind_audiobooks
    MediaKind.EBOOKS -> R.string.byos_kind_ebooks
    MediaKind.VIDEOS -> R.string.byos_kind_videos
}

private fun kindGlyph(k: MediaKind): GlyphDraw = when (k) {
    MediaKind.PODCASTS -> TabGlyphs.Mic
    MediaKind.AUDIOBOOKS -> TabGlyphs.Headphones
    MediaKind.EBOOKS -> Glyphs.Book
    MediaKind.VIDEOS -> TabGlyphs.Video
}

private fun kindColor(k: MediaKind): Color = when (k) {
    MediaKind.PODCASTS -> C.purple
    MediaKind.AUDIOBOOKS -> C.orange
    MediaKind.EBOOKS -> Color(0xFFBF5AF2)
    MediaKind.VIDEOS -> C.cyan
}

/** The title of the companion screens. */
fun companionTitle(screen: Screen): Int = when (screen) {
    Screen.LIBRARY -> R.string.byos_tab_library
    Screen.PLAYLISTS -> R.string.byos_tab_playlists
    Screen.ORGANIZE -> R.string.byos_tab_organize
    Screen.MIXES -> R.string.byos_mixes_title
    Screen.SPOTIFY -> R.string.byos_sp_title
    Screen.SPOTIFY_PLAYLIST -> R.string.byos_sp_playlist_title
    Screen.SOUND -> R.string.byos_sound_title
    Screen.BACKUP -> R.string.byos_bk_title
    else -> R.string.byos_tab_library
}

// ---- shared parts ---------------------------------------------------------------------------

/** A tab's first screen (no "back"), or a screen pushed inside a tab. */
@Composable
internal fun CompanionPage(s: UiState, a: Actions, screen: Screen, title: String = stringResource(companionTitle(screen)), busy: Boolean = false,
                           trailing: (@Composable () -> Unit)? = null, bottom: (@Composable ColumnScope.() -> Unit)? = null,
                           content: @Composable ColumnScope.() -> Unit) {
    val at = s.stack.indexOf(screen)
    val prev = s.stack.getOrNull(at - 1)
    val back = prev?.let {
        val t = when (it) {
            Screen.SYNC -> stringResource(R.string.byos_tab_device)
            Screen.LIBRARY, Screen.PLAYLISTS, Screen.ORGANIZE, Screen.MIXES, Screen.SPOTIFY, Screen.SOUND -> stringResource(companionTitle(it))
            else -> stringResource(R.string.back)
        }
        if (t.length <= 12) t else stringResource(R.string.back)
    }
    Page(title = AnnotatedString(title), back = back, onBack = if (prev == null || busy) null else a::back, trailing = trailing, bottom = bottom, content = content)
}

/** A note under the lists, without a card. */
@Composable
internal fun FootNote(text: String) {
    Txt(rich(text), T.footer, Modifier.padding(start = 32.dp, end = 32.dp, bottom = 26.dp))
}

@Composable
internal fun WorkCard(w: Work, onCancel: (() -> Unit)? = null) {
    Section {
        row {
            Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 12.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Txt(stringResource(w.label), T.body, Modifier.weight(1f))
                    if (w.total > 0) Txt("${w.done} / ${w.total}", T.value) else Spinner()
                }
                if (w.detail.isNotEmpty()) Txt(w.detail, T.sub, Modifier.padding(top = 2.dp), maxLines = 1)
                if (w.total > 0) ProgressBar(w.done.toFloat() / w.total, Modifier.padding(top = 10.dp, bottom = 3.dp))
            }
        }
        if (onCancel != null) row { Item(title = stringResource(R.string.cancel), titleColor = C.blue, onClick = onCancel) }
    }
}

/**
 * Where the remembered HiBy stands, on the tabs that need it: connecting by itself, not found
 * on this Wi-Fi (with Try Again), or never paired (Device opens).
 */
@Composable
internal fun ConnectionCard(a: Actions) {
    val ui = LocalSync.current
    val st = ui.state
    val x = ui.actions
    val link = st.link
    val p = st.paired.lastOrNull()
    Section(footer = stringResource(if (p == null) R.string.byos_conn_none_footer else R.string.byos_conn_footer)) {
        row {
            when {
                link is Link.Connecting -> Item(title = link.device.name.ifEmpty { link.device.host }, subtitle = stringResource(R.string.byos_conn_connecting),
                    icon = { IconTile(Glyphs.Player, C.green) }, trailing = { Spinner() })
                link is Link.Pairing -> Item(title = link.device.name, subtitle = stringResource(R.string.byos_conn_pairing),
                    icon = { IconTile(Glyphs.Player, C.purple) }, chevron = true) { a.tab(Tab.DEVICE) }
                p != null -> Item(title = p.name, subtitle = stringResource(if (st.autoMiss != null) R.string.byos_conn_missing else R.string.byos_conn_idle),
                    icon = { IconTile(Glyphs.Player, C.grey) }, value = stringResource(R.string.byos_conn_connect), valueColor = C.blue) {
                    x.connectTo(SyncDevice(p.lastHost ?: "", 7340, p.deviceId, p.name, false, true, true))
                }
                else -> Item(title = stringResource(R.string.byos_conn_none), icon = { IconTile(Glyphs.Link, C.blue) }, chevron = true) { a.tab(Tab.DEVICE) }
            }
        }
    }
}

/** Reads the library once per connection when a screen needs it. */
@Composable
internal fun NeedLibrary() {
    val ui = LocalSync.current
    val connected = ui.state.connected != null
    val idle = ui.state.library is LibraryPhase.Idle
    LaunchedEffect(connected, idle) { if (connected && idle && !ui.state.busy) ui.actions.loadLibrary() }
}

@Composable
internal fun LibraryStatus() {
    val ui = LocalSync.current
    when (val l = ui.state.library) {
        is LibraryPhase.Loading -> ProgressCard(title = stringResource(R.string.sync_library_loading),
            fraction = if (l.total > 0) l.done.toFloat() / l.total else 0f)
        is LibraryPhase.Failed -> {
            ErrorSection(l.error)
            Section { row { Item(title = stringResource(R.string.try_again), titleColor = C.blue) { ui.actions.loadLibrary() } } }
        }
        else -> {}
    }
}

// ---- Library --------------------------------------------------------------------------------

@Composable
fun LibraryHome(s: UiState, a: Actions) {
    val ui = LocalSync.current
    val st = ui.state
    val cm = LocalCompanion.current.model
    NeedLibrary()
    CompanionPage(s, a, Screen.LIBRARY) {
        if (st.connected == null) {
            ConnectionCard(a)
            Section(footer = stringResource(R.string.byos_library_offline_footer)) {
                row { TextRow(stringResource(R.string.byos_library_offline)) }
            }
            return@CompanionPage
        }
        LibraryStatus()
        val lib = (st.library as? LibraryPhase.Ready)?.library
        Section(header = stringResource(R.string.byos_library_on_hiby, st.connected!!.device.name)) {
            row {
                Item(title = stringResource(R.string.byos_kind_music),
                    subtitle = lib?.let { pluralStringResource(R.plurals.byos_artists, it.artists.size, it.artists.size) + ", " + songs(it.tracks.size) },
                    icon = { IconTile(Glyphs.Music, C.pink) }, chevron = true) {
                    ui.actions.libraryNav(LibraryNav())
                    a.go(Screen.SYNC_LIBRARY)
                }
            }
            for (k in MediaKind.entries) row(iconInset) {
                val ph = LocalCompanion.current.state.media[k]
                val sub = when (ph) {
                    is MediaPhase.Ready -> pluralStringResource(R.plurals.byos_files, ph.items.size, ph.items.size)
                    else -> null
                }
                Item(title = stringResource(kindName(k)), subtitle = sub, icon = { IconTile(kindGlyph(k), kindColor(k)) }, chevron = true) {
                    cm?.openKind(k)
                    a.go(Screen.MEDIA)
                }
            }
        }
        if (lib != null) Section(header = stringResource(R.string.byos_library_more)) {
            row {
                Item(title = stringResource(R.string.byos_tab_organize), subtitle = stringResource(R.string.byos_org_sub),
                    icon = { IconTile(TabGlyphs.Organize, C.green) }, chevron = true) { a.tab(Tab.ORGANIZE) }
            }
        }
        RescanSection(st, ui.actions, st.transfer.newMusic)
    }
}

@Composable
fun MediaScreen(s: UiState, a: Actions) {
    val ui = LocalSync.current
    val comp = LocalCompanion.current
    val kind = comp.state.kind
    val ph = comp.state.media[kind]
    CompanionPage(s, a, Screen.MEDIA, title = stringResource(kindName(kind)),
        trailing = { NavAction(stringResource(R.string.byos_refresh)) { comp.model?.openKind(kind, reload = true) } }) {
        Segments(MediaKind.entries.map { stringResource(kindName(it)) }, kind.ordinal) { comp.model?.openKind(MediaKind.entries[it]) }
        if (ui.state.connected == null) {
            ConnectionCard(a)
            return@CompanionPage
        }
        when (ph) {
            null, MediaPhase.Loading -> Section { row { Item(title = stringResource(R.string.byos_media_reading), trailing = { Spinner() }) } }
            is MediaPhase.Failed -> ErrorSection(ph.error)
            is MediaPhase.Ready -> {
                if (ph.items.isEmpty()) {
                    Hero(kindGlyph(kind), kindColor(kind), stringResource(R.string.byos_media_empty, stringResource(kindName(kind))),
                        stringResource(R.string.byos_media_empty_text, kind.folders.first()))
                    return@CompanionPage
                }
                val shown = ph.items.take(MEDIA_SHOWN)
                for ((group, items) in shown.groupBy { it.group }) {
                    Section(header = group.ifEmpty { null }) {
                        for (m in items) row {
                            Item(title = m.name.substringBeforeLast('.'), subtitle = listOf(m.name.substringAfterLast('.', "").uppercase(), size(m.size)).joinToString("  ·  "),
                                chevron = true) {
                                ui.actions.openFolder(SyncPaths.parent(m.path))
                                a.go(Screen.SYNC_FILES)
                            }
                        }
                    }
                }
                if (ph.items.size > MEDIA_SHOWN || ph.truncated) FootNote(stringResource(R.string.byos_media_more, MEDIA_SHOWN))
                FootNote(stringResource(R.string.byos_media_footer))
            }
        }
    }
}

private const val MEDIA_SHOWN = 400

// ---- Playlists ------------------------------------------------------------------------------

@Composable
fun PlaylistsHome(s: UiState, a: Actions) {
    val ui = LocalSync.current
    val cm = LocalCompanion.current.model
    val st = ui.state
    val x = ui.actions
    NeedLibrary()
    val connected = st.connected != null
    LaunchedEffect(connected) { if (connected && st.playlists.files == null && !st.busy) x.loadPlaylists() }
    CompanionPage(s, a, Screen.PLAYLISTS) {
        if (!connected) ConnectionCard(a)
        else {
            LibraryStatus()
            val files = st.playlists.files
            Section(header = stringResource(R.string.byos_pl_on_hiby), footer = stringResource(R.string.byos_pl_on_hiby_footer)) {
                when {
                    files == null -> row { Item(title = stringResource(R.string.byos_media_reading), trailing = { Spinner() }) }
                    files.isEmpty() -> row { TextRow(stringResource(R.string.byos_pl_none), T.sub) }
                    else -> for (f in files) row {
                        Item(title = M3u.title(f), icon = { IconTile(TabGlyphs.Playlists, C.pink) }, chevron = true,
                            enabled = st.library is LibraryPhase.Ready) {
                            x.libraryNav(LibraryNav(tab = 3, playlist = f))
                            x.openPlaylist(f)
                            a.go(Screen.SYNC_LIBRARY)
                        }
                    }
                }
            }
        }
        Section(header = stringResource(R.string.byos_pl_made)) {
            row {
                Item(title = stringResource(R.string.byos_mixes_title), subtitle = stringResource(R.string.byos_mixes_sub),
                    icon = { IconTile(TabGlyphs.Sparkle, C.purple) }, chevron = true) { a.go(Screen.MIXES) }
            }
            row(iconInset) {
                Item(title = stringResource(R.string.byos_sp_title), subtitle = stringResource(R.string.byos_sp_sub),
                    icon = { IconTile(TabGlyphs.Waves, C.green) }, chevron = true) {
                    cm?.loadSpotify()
                    a.go(Screen.SPOTIFY)
                }
            }
        }
    }
}

@Composable
fun MixesScreen(s: UiState, a: Actions) {
    val ui = LocalSync.current
    val comp = LocalCompanion.current
    val m = comp.state.mixes
    NeedLibrary()
    val ready = ui.state.library is LibraryPhase.Ready && ui.state.connected != null
    val bottom: (@Composable ColumnScope.() -> Unit)? = when {
        m.work != null -> null
        m.mixes.isNullOrEmpty() -> { { PrimaryButton(stringResource(R.string.byos_mix_make), enabled = ready) { comp.model?.makeMixes() } } }
        else -> { {
            PrimaryButton(stringResource(R.string.byos_mix_save_all)) { comp.model?.saveMixes(m.mixes) }
            LinkButton(stringResource(R.string.byos_mix_again)) { comp.model?.makeMixes() }
        } }
    }
    CompanionPage(s, a, Screen.MIXES, busy = m.work != null, bottom = bottom) {
        if (ui.state.connected == null) ConnectionCard(a) else LibraryStatus()
        m.error?.let { ErrorSection(it) }
        m.work?.let { WorkCard(it) }
        val list = m.mixes
        if (list == null) {
            Section(footer = stringResource(R.string.byos_mixes_footer)) { row { TextRow(stringResource(R.string.byos_mixes_text)) } }
        } else if (list.isEmpty()) {
            Section { row { TextRow(stringResource(R.string.byos_mixes_none)) } }
        } else {
            Section(header = stringResource(R.string.byos_mixes_made), footer = if (m.plays > 0) pluralStringResource(R.plurals.byos_plays, m.plays, m.plays)
                else stringResource(R.string.byos_mixes_no_history)) {
                for (x in list) row {
                    val saved = x.id in m.saved
                    Item(title = x.title, subtitle = x.reason + "  ·  " + songs(x.paths.size), icon = { IconTile(TabGlyphs.Sparkle, C.purple) },
                        value = stringResource(if (saved) R.string.byos_saved else R.string.byos_save), valueColor = if (saved) C.green else C.blue,
                        enabled = m.work == null) { if (!saved) comp.model?.saveMixes(listOf(x)) }
                }
            }
        }
    }
}

// ---- Organize -------------------------------------------------------------------------------

private const val GROUPS_SHOWN = 60

@Composable
fun OrganizeHome(s: UiState, a: Actions) {
    val ui = LocalSync.current
    val comp = LocalCompanion.current
    val o = comp.state.organize
    NeedLibrary()
    val lib = (ui.state.library as? LibraryPhase.Ready)?.library
    val ready = lib != null && ui.state.connected != null
    val bottom: (@Composable ColumnScope.() -> Unit)? = when {
        !ready -> null
        o.work != null -> { { GreyButton(stringResource(R.string.cancel)) { comp.model?.cancel() } } }
        else -> { { PrimaryButton(stringResource(R.string.byos_org_send), enabled = o.pending) { comp.model?.sendOrganize() } } }
    }
    CompanionPage(s, a, Screen.ORGANIZE, busy = o.work != null, bottom = bottom) {
        if (ui.state.connected == null) {
            ConnectionCard(a)
            Section(footer = stringResource(R.string.byos_org_footer)) { row { TextRow(stringResource(R.string.byos_org_text)) } }
            return@CompanionPage
        }
        LibraryStatus()
        o.work?.let { WorkCard(it) }
        o.error?.let { ErrorSection(it) }
        o.done?.let { d ->
            Section(footer = stringResource(when {
                d.staged -> R.string.byos_org_done_restart
                d.unsupported -> R.string.byos_org_done_unsupported
                else -> R.string.byos_org_done_footer
            })) {
                row { Item(title = stringResource(R.string.byos_org_done), icon = { IconTile(Glyphs.Check, C.green) }) }
                if (d.renamed > 0) row(iconInset) { Item(title = stringResource(R.string.byos_org_done_artists), value = d.renamed.toString()) }
                row(iconInset) { Item(title = stringResource(R.string.byos_org_done_covers), value = d.covers.toString()) }
                row(iconInset) { Item(title = stringResource(R.string.byos_org_done_lyrics), value = d.lyrics.toString()) }
            }
        }
        if (lib == null) return@CompanionPage

        // artists
        val groups = o.groups
        if (groups == null) {
            Section(header = stringResource(R.string.byos_org_artists_h), footer = stringResource(R.string.byos_org_artists_footer)) {
                row {
                    Item(title = stringResource(R.string.byos_org_find_artists), icon = { IconTile(TabGlyphs.Organize, C.green) },
                        chevron = true, enabled = o.work == null) { comp.model?.findArtists() }
                }
            }
        } else if (groups.isEmpty()) {
            Section(header = stringResource(R.string.byos_org_artists_h)) {
                row { Item(title = stringResource(R.string.byos_org_artists_none), icon = { IconTile(Glyphs.Check, C.green) }) }
            }
        } else {
            Section(header = stringResource(R.string.byos_org_artists_h), footer = stringResource(R.string.byos_org_groups_footer)) {
                row {
                    Item(title = pluralStringResource(R.plurals.byos_org_groups, groups.size, groups.size),
                        value = pluralStringResource(R.plurals.byos_org_songs_change, o.artistChanges, o.artistChanges))
                }
            }
            groups.take(GROUPS_SHOWN).forEachIndexed { gi, g ->
                val target = Organizer.target(g, o.chosen)
                Section(header = target) {
                    for (name in Organizer.members(g)) {
                        val v = g.variants.firstOrNull { it.name == name }
                        val isTarget = name == target
                        val on = isTarget || o.chosen.containsKey(name)
                        val songsN = v?.tracks ?: (g.tracks - g.variants.sumOf { it.tracks })
                        row {
                            val pct = if (v == null || isTarget) null else stringResource(R.string.byos_org_pct, v.pct)
                            Item(title = name, subtitle = listOfNotNull(songs(songsN), pct, v?.let { reason(it.reason) }).joinToString("  ·  "),
                                icon = { Glyph(if (on) Glyphs.Check else Glyphs.Plus, if (isTarget) C.green else if (on) C.blue else C.tertiary, 20.dp) },
                                trailing = if (isTarget) null else ({ NavAction(stringResource(R.string.byos_org_use_name)) { comp.model?.nameGroup(gi, name) } }),
                                enabled = o.work == null) { if (!isTarget) comp.model?.toggleVariant(gi, name) }
                        }
                    }
                }
            }
            if (groups.size > GROUPS_SHOWN) FootNote(stringResource(R.string.byos_org_more_groups, groups.size - GROUPS_SHOWN))
        }

        // covers and lyrics
        Section(header = stringResource(R.string.byos_org_media_h), footer = stringResource(R.string.byos_org_media_footer)) {
            if (o.noCover == null) row {
                Item(title = stringResource(R.string.byos_org_check), icon = { IconTile(Glyphs.Picture, C.orange) }, chevron = true,
                    enabled = o.work == null) { comp.model?.checkCard() }
            } else {
                row {
                    Item(title = stringResource(R.string.byos_org_no_cover), subtitle = pluralStringResource(R.plurals.byos_albums, o.noCover.size, o.noCover.size),
                        icon = { IconTile(Glyphs.Picture, C.orange) },
                        trailing = { Toggle(o.coversOn, o.work == null && o.noCover.isNotEmpty(), stringResource(R.string.byos_org_no_cover)) { comp.model?.setCovers(it) } })
                }
                row(iconInset) {
                    val n = o.noLyrics?.size ?: 0
                    Item(title = stringResource(R.string.byos_org_no_lyrics), subtitle = songs(n), icon = { IconTile(Glyphs.Doc, C.blue) },
                        trailing = { Toggle(o.lyricsOn, o.work == null && n > 0, stringResource(R.string.byos_org_no_lyrics)) { comp.model?.setLyrics(it) } })
                }
                row(iconInset) {
                    Item(title = stringResource(R.string.byos_org_check_again), titleColor = C.blue, enabled = o.work == null) { comp.model?.checkCard() }
                }
            }
        }
    }
}

@Composable
private fun reason(r: String): String = stringResource(when (r) {
    "case" -> R.string.byos_org_r_case
    "accents" -> R.string.byos_org_r_accents
    "the" -> R.string.byos_org_r_the
    "punctuation" -> R.string.byos_org_r_punct
    "featuring" -> R.string.byos_org_r_feat
    else -> R.string.byos_org_r_similar
})

// ---- Device: what the tab adds to the connection screen --------------------------------------

/** Rows of the Device tab while a HiBy is connected: sound content, and installing ByOS on another HiBy. */
@Composable
internal fun DeviceExtras(a: Actions) {
    Section(header = stringResource(R.string.byos_dev_hiby_h)) {
        row {
            Item(title = stringResource(R.string.byos_sound_title), subtitle = stringResource(R.string.byos_sound_sub),
                icon = { IconTile(TabGlyphs.Sliders, C.red) }, chevron = true) { a.go(Screen.SOUND) }
        }
        row {
            Item(title = stringResource(R.string.byos_bk_title), subtitle = stringResource(R.string.byos_bk_sub),
                icon = { IconTile(Glyphs.Folder, C.grey) }, chevron = true) { a.go(Screen.BACKUP) }
        }
    }
    InstallEntry(a)
}

/** "Install ByOS on a HiBy": the first-time steps (firmware, build, send, install). */
@Composable
internal fun InstallEntry(a: Actions) {
    Section(footer = stringResource(R.string.byos_dev_install_footer)) {
        row {
            Item(title = stringResource(R.string.byos_dev_install), subtitle = stringResource(R.string.byos_dev_install_sub),
                icon = { IconTile(Glyphs.Download, C.blue) }, chevron = true) { a.go(Screen.HOME) }
        }
    }
}
