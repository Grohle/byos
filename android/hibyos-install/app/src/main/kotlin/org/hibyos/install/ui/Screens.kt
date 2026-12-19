package org.hibyos.install.ui

import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.core.CubicBezierEasing
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import org.hibyos.install.Actions
import org.hibyos.install.AppPick
import org.hibyos.install.AppPickKind
import org.hibyos.install.AppPickPhase
import org.hibyos.install.AppUpdateState
import org.hibyos.install.AppVersionItem
import org.hibyos.install.AppVersionsState
import org.hibyos.install.ErrorInfo
import org.hibyos.install.BundleInfo
import org.hibyos.install.ByosPick
import org.hibyos.install.ByosPickPhase
import org.hibyos.install.ByosVersionItem
import org.hibyos.install.ByosVersionsState
import org.hibyos.install.FirmwareState
import org.hibyos.install.ManualState
import org.hibyos.install.PatchState
import org.hibyos.install.R
import org.hibyos.install.Screen
import org.hibyos.install.UiState
import org.hibyos.install.UpdateState
import org.hibyos.install.WifiPhase
import org.hibyos.install.core.SendListener
import org.hibyos.install.core.Stage
import org.hibyos.install.core.FirmwareProblem as P
import org.hibyos.install.mb

const val PROJECT_URL = "https://github.com/Grohle/hibyos"

/** The whole app: the screen on top of the stack, sliding like the screens of ByOS do. */
@Composable
fun App(state: UiState, actions: Actions) {
    Column(Modifier.fillMaxSize().background(C.bg)) {
        // the tab bar keeps the system navigation bar's space below it: the pages above do not pad for it again
        Box(Modifier.weight(1f).fillMaxWidth().consumeWindowInsets(WindowInsets.navigationBars)) { Screens(state, actions) }
        AppUpdateBanner(state, actions)
        TabBar(state.tab) { actions.tab(it) }
    }
}

@Composable
private fun Screens(state: UiState, actions: Actions) {
    AnimatedContent(
        targetState = state.stack.size to state.screen,
        modifier = Modifier.fillMaxSize().background(C.bg),
        transitionSpec = {
            val slide = tween<IntOffset>(340, easing = CubicBezierEasing(0.2f, 0.85f, 0.25f, 1f))
            if (targetState.first >= initialState.first) {
                slideInHorizontally(slide) { it } togetherWith slideOutHorizontally(slide) { -it / 4 } + fadeOut(tween(340))
            } else {
                (slideInHorizontally(slide) { -it / 4 } + fadeIn(tween(220)) togetherWith slideOutHorizontally(slide) { it })
                    .apply { targetContentZIndex = -1f }
            }
        },
        label = "screen",
    ) { target -> ScreenContent(target.second, state, actions) }
}

@Composable
fun ScreenContent(screen: Screen, s: UiState, a: Actions) {
    when (screen) {
        Screen.HOME -> Home(s, a)
        Screen.CHECK -> Check(s, a)
        Screen.FIRMWARE -> Firmware(s, a)
        Screen.PATCH -> Patch(s, a)
        Screen.SEND -> Send(s, a)
        Screen.WIFI -> Wifi(s, a)
        Screen.MANUAL -> Manual(s, a)
        Screen.INSTALL -> Install(s, a)
        Screen.ABOUT -> About(s, a)
        Screen.LICENSES -> Licenses(s, a)
        Screen.LICENSE_TEXT -> LicenseText(s, a)
        Screen.MODEL -> ModelScreen(s, a)
        Screen.KERNEL -> KernelScreen(s, a)
        Screen.SYNC -> SyncHome(s, a)
        Screen.SYNC_SEND -> SyncSend(s, a)
        Screen.SYNC_FILES -> SyncFiles(s, a)
        Screen.SYNC_LIBRARY -> SyncLibrary(s, a)
        Screen.SYNC_UPDATE -> SyncUpdate(s, a)
        Screen.SYNC_INSTALL -> SyncInstall(s, a)
        Screen.LIBRARY -> LibraryHome(s, a)
        Screen.MEDIA -> MediaScreen(s, a)
        Screen.PLAYLISTS -> PlaylistsHome(s, a)
        Screen.MIXES -> MixesScreen(s, a)
        Screen.SPOTIFY -> SpotifyScreen(s, a)
        Screen.SPOTIFY_PLAYLIST -> SpotifyPlaylistScreen(s, a)
        Screen.ORGANIZE -> OrganizeHome(s, a)
        Screen.SOUND -> SoundScreen(s, a)
        Screen.BACKUP -> BackupScreen(s, a)
    }
}

private fun titleRes(screen: Screen): Int = when (screen) {
    Screen.HOME -> R.string.app_name
    Screen.CHECK -> R.string.check_title
    Screen.FIRMWARE -> R.string.fw_title
    Screen.PATCH -> R.string.patch_title
    Screen.SEND -> R.string.send_title
    Screen.WIFI -> R.string.wifi_title
    Screen.MANUAL -> R.string.manual_title
    Screen.INSTALL -> R.string.install_title
    Screen.ABOUT -> R.string.about_title
    Screen.LICENSES -> R.string.licenses_title
    Screen.LICENSE_TEXT -> R.string.licenses_title
    Screen.MODEL -> R.string.model_title
    Screen.KERNEL -> R.string.kernel_title
    Screen.SYNC, Screen.SYNC_SEND, Screen.SYNC_FILES, Screen.SYNC_LIBRARY, Screen.SYNC_UPDATE,
    Screen.SYNC_INSTALL -> syncTitleRes(screen)
    Screen.LIBRARY, Screen.MEDIA, Screen.PLAYLISTS, Screen.MIXES, Screen.SPOTIFY, Screen.SPOTIFY_PLAYLIST, Screen.ORGANIZE,
    Screen.SOUND, Screen.BACKUP -> companionTitle(screen)
}

private fun stepScreen(n: Int): Screen = when (n) {
    1 -> Screen.FIRMWARE
    2 -> Screen.PATCH
    3 -> Screen.SEND
    else -> Screen.INSTALL
}

private fun buttons(content: @Composable ColumnScope.() -> Unit): @Composable ColumnScope.() -> Unit = content

/** The label of "back": the title of the screen it returns to when that is short, as ByOS does. */
@Composable
private fun backLabel(s: UiState, screen: Screen): String {
    val previous = remember { s.stack.getOrNull(s.stack.indexOf(screen) - 1) }
    val title = if (previous == null || previous == Screen.HOME) null else stringResource(titleRes(previous))
    return if (title != null && title.length <= 10) title else stringResource(R.string.back)
}

@Composable
private fun Sub(s: UiState, a: Actions, screen: Screen, bottom: (@Composable ColumnScope.() -> Unit)? = null,
                content: @Composable ColumnScope.() -> Unit) {
    Page(title = AnnotatedString(stringResource(titleRes(screen))), back = backLabel(s, screen),
        onBack = if (s.busy) null else a::back, bottom = bottom, content = content)
}

@Composable
private fun Notice(text: String, onClick: () -> Unit) {
    Section {
        row { Item(title = text, icon = { IconTile(Glyphs.Alert, C.orange) }, chevron = true, onClick = onClick) }
    }
}

private fun checksum(hex: String): String = hex.chunked(32).joinToString("\n") { it.chunked(8).joinToString(" ") }

// ---- home -----------------------------------------------------------------------------------

@Composable
private fun StepRow(n: Int, title: String, sub: String, state: Int, status: String?, onClick: () -> Unit) {
    Item(title = title, subtitle = sub, icon = { StepBadge(n, state) }, chevron = true,
        value = status, valueColor = C.green, onClick = onClick)
}

@Composable
private fun Home(s: UiState, a: Actions) {
    val b = s.bundle
    val v = b?.firmwareVersion ?: "1.3"
    val next = s.nextStep
    val bottom = if (b == null) null else buttons {
        PrimaryButton(stringResource(if (next == 1) R.string.home_start else R.string.go_on)) { a.go(stepScreen(next)) }
    }
    val first = s.stack.firstOrNull() == Screen.HOME
    Page(title = wordmark(), back = if (first) null else stringResource(R.string.byos_tab_device), onBack = if (first || s.busy) null else a::back,
        trailing = { NavAction(stringResource(R.string.about_open)) { a.go(Screen.ABOUT) } }, bottom = bottom) {
        if (b != null) {
            Txt(stringResource(R.string.home_subtitle, b.hibyosVersion), T.lead, Modifier.padding(start = 20.dp, end = 20.dp, bottom = 22.dp))
        } else if (s.startError != null) {
            Txt(stringResource(R.string.home_start_error), T.lead, Modifier.padding(start = 20.dp, end = 20.dp, bottom = 22.dp))
            ErrorSection(s.startError)
        } else {
            Row(Modifier.padding(start = 20.dp, end = 20.dp, bottom = 22.dp), verticalAlignment = Alignment.CenterVertically) {
                Spinner(18.dp)
                Txt(stringResource(R.string.home_loading), T.lead, Modifier.padding(start = 10.dp))
            }
        }
        AppUpdateNotice(s, a)
        Section(header = stringResource(R.string.home_before), footer = stringResource(R.string.home_before_footer, v)) {
            row {
                Item(title = stringResource(R.string.home_req_player), subtitle = stringResource(R.string.home_req_player_sub, v),
                    icon = { IconTile(Glyphs.Player, C.purple) })
            }
            row(iconInset) {
                Item(title = stringResource(R.string.home_req_card), subtitle = stringResource(R.string.home_req_card_sub),
                    icon = { IconTile(Glyphs.Card, C.orange) })
            }
            row(iconInset) {
                Item(title = stringResource(R.string.home_req_battery), subtitle = stringResource(R.string.home_req_battery_sub),
                    icon = { IconTile(Glyphs.Battery, C.green) })
            }
            row(iconInset) {
                Item(title = stringResource(R.string.home_check), icon = { IconTile(Glyphs.Info, C.blue) }, chevron = true) { a.go(Screen.CHECK) }
            }
        }
        if (b != null) {
            val fwDone = s.firmware is FirmwareState.Ready || s.patch is PatchState.Done
            val patchDone = s.patch is PatchState.Done
            Section(header = stringResource(R.string.home_steps), footer = stringResource(R.string.home_footer)) {
                row {
                    StepRow(1, stringResource(R.string.step1_title), stringResource(R.string.step1_sub, v),
                        if (fwDone) 2 else if (next == 1) 1 else 0, if (fwDone) stringResource(R.string.status_ready) else null) { a.go(Screen.FIRMWARE) }
                }
                row(iconInset) {
                    StepRow(2, stringResource(R.string.step2_title), stringResource(R.string.step2_sub),
                        if (patchDone) 2 else if (next == 2) 1 else 0, if (patchDone) stringResource(R.string.status_ready) else null) { a.go(Screen.PATCH) }
                }
                row(iconInset) {
                    StepRow(3, stringResource(R.string.step3_title), stringResource(R.string.step3_sub),
                        if (s.delivered) 2 else if (next == 3) 1 else 0, if (s.delivered) stringResource(R.string.status_done) else null) { a.go(Screen.SEND) }
                }
                row(iconInset) {
                    StepRow(4, stringResource(R.string.step4_title), stringResource(R.string.step4_sub),
                        if (next == 4) 1 else 0, null) { a.go(Screen.INSTALL) }
                }
            }
            ByosCheckSection(s, a)
        }
        Section(header = stringResource(R.string.sync_home_h), footer = stringResource(R.string.sync_home_footer)) {
            row {
                Item(title = stringResource(R.string.sync_title), subtitle = stringResource(R.string.sync_home_sub),
                    icon = { IconTile(Glyphs.Link, C.cyan) }, chevron = true) { a.go(Screen.SYNC) }
            }
        }
    }
}

// ---- before you start -----------------------------------------------------------------------

@Composable
private fun Check(s: UiState, a: Actions) {
    val b = s.bundle
    val v = b?.firmwareVersion ?: "1.3"
    val file = b?.firmwareFile ?: "r3ii_2025.upt"
    Sub(s, a, Screen.CHECK) {
        Section(header = stringResource(R.string.check_need_h)) {
            row { TextRow(stringResource(R.string.check_need, v)) }
        }
        Section(header = stringResource(R.string.check_how_h), footer = stringResource(R.string.menu_names_note)) {
            row { StepText(1, stringResource(R.string.check_how_1)) }
            row(stepInset) { StepText(2, stringResource(R.string.check_how_2)) }
            val build = b?.firmwareBuild
            row(stepInset) {
                StepText(3, if (build != null) stringResource(R.string.check_how_3_build, v, build) else stringResource(R.string.check_how_3, v))
            }
        }
        Section(header = stringResource(R.string.check_other_h), footer = stringResource(R.string.check_other_footer, v)) {
            row { StepText(1, stringResource(R.string.check_other_1)) }
            row(stepInset) { StepText(2, stringResource(R.string.check_other_2, v)) }
            row(stepInset) { StepText(3, stringResource(R.string.check_other_3, v, file)) }
            val page = b?.firmwarePage
            if (page != null) row {
                Item(title = stringResource(R.string.check_page), titleColor = C.blue,
                    trailing = { Glyph(Glyphs.External, C.blue, 18.dp) }) { a.openUrl(page) }
            }
        }
        Section(header = stringResource(R.string.check_card_h)) {
            row { TextRow(stringResource(R.string.check_card)) }
        }
    }
}

// ---- step 1 ---------------------------------------------------------------------------------

@Composable
private fun FirmwareChoices(b: BundleInfo, a: Actions) {
    Section(header = stringResource(R.string.fw_other_h), footer = stringResource(R.string.fw_get_footer, b.firmwareVersion)) {
        row {
            Item(title = stringResource(R.string.fw_pick), subtitle = stringResource(R.string.fw_pick_sub, b.firmwareFile),
                icon = { IconTile(Glyphs.Folder, C.blue) }, chevron = true) { a.pickFirmware() }
        }
        val page = b.firmwarePage
        if (page != null) row(iconInset) {
            Item(title = stringResource(R.string.fw_page), subtitle = stringResource(R.string.fw_page_sub),
                icon = { IconTile(Glyphs.External, C.purple) }, chevron = true) { a.openUrl(page) }
        }
    }
}

/** The display name of a player of the table ("HiBy R1"), or its id. */
private fun modelName(b: BundleInfo, id: String?): String = b.models.firstOrNull { it.id == id }?.name ?: id.orEmpty()

/** "Your player": the choice, where it comes from, and a disagreement, with the way to change it. */
@Composable
private fun PlayerSection(s: UiState, a: Actions, b: BundleInfo) {
    val m = s.model
    val sub = when {
        m.conflict && m.selected != null && m.detected != null -> stringResource(R.string.model_conflict, modelName(b, m.detected), modelName(b, m.selected))
        m.conflict -> stringResource(R.string.model_conflict_none)
        m.selected == null -> stringResource(R.string.model_none_sub)
        m.manual -> stringResource(R.string.model_by_you)
        m.detectedFrom == org.hibyos.install.core.ModelDetect.Source.WIFI -> stringResource(R.string.model_from_wifi)
        else -> stringResource(R.string.model_from_file)
    }
    Section {
        row {
            Item(title = if (m.selected != null && !m.conflict) modelName(b, m.selected) else stringResource(R.string.model_choose),
                subtitle = sub, icon = { IconTile(if (m.conflict) Glyphs.Alert else Glyphs.Player, if (m.conflict) C.orange else C.purple) },
                chevron = true) { a.go(Screen.MODEL) }
        }
    }
}

/** The exact official file a clean install starts from: named up front, with its size, MD5 and HiBy's page. */
@Composable
private fun StartsFrom(b: BundleInfo, a: Actions) {
    Section(header = stringResource(R.string.fw_from_h), footer = stringResource(R.string.fw_from_footer)) {
        row { TextRow("**" + b.firmwareLabel + "**") }
        row { Item(title = stringResource(R.string.fw_file), value = b.firmwareFile) }
        if (b.firmwareSize > 0) row { Item(title = stringResource(R.string.fw_size), value = mb(b.firmwareSize) + "  ·  " + "%,d".format(b.firmwareSize) + " B") }
        if (b.firmwareMd5.isNotEmpty()) row { CodeItem(stringResource(R.string.fw_md5), b.firmwareMd5) }
    }
}

/** Title and text of a refused file, by what it is. */
@Composable
private fun wrongTexts(b: BundleInfo, w: FirmwareState.Wrong): Pair<String, String> {
    val label = b.firmwareLabel
    val other = w.fileModel ?: ""
    return when (w.problem) {
        P.WRONG_MODEL -> stringResource(R.string.fw_wrong_model_title, other) to stringResource(R.string.fw_wrong_model_text, label)
        P.MODEL_NOT_SUPPORTED -> stringResource(R.string.fw_soon_title, other) to stringResource(R.string.fw_soon_text, other)
        P.WRONG_VERSION -> stringResource(R.string.fw_version_title, w.fileVersion ?: "?") to stringResource(R.string.fw_version_text, label)
        P.BYOS_BUILD -> stringResource(R.string.fw_byos_title) to stringResource(R.string.fw_byos_text, label)
        P.MODIFIED -> stringResource(R.string.fw_modified_title) to stringResource(R.string.fw_modified_text, label)
        P.DAMAGED -> stringResource(R.string.fw_damaged_title) to stringResource(R.string.fw_damaged_text, label)
        P.UNKNOWN_MODEL -> stringResource(R.string.fw_unknown_title) to stringResource(R.string.fw_unknown_text, label)
        P.NOT_FIRMWARE -> stringResource(R.string.fw_notfw_title) to stringResource(R.string.fw_notfw_text, label)
        null -> stringResource(R.string.fw_wrong_title, b.firmwareVersion) to stringResource(R.string.fw_wrong_text, b.firmwareFile)
    }
}

@Composable
private fun Firmware(s: UiState, a: Actions) {
    val b = s.bundle
    val fw = s.firmware
    // the download is one player's official firmware: the player is chosen first (never guessed)
    val chosen = b != null && s.model.selected == b.model && !s.model.conflict
    val bottom = when {
        b == null -> null
        fw is FirmwareState.Downloading || fw is FirmwareState.Checking -> buttons { GreyButton(stringResource(R.string.cancel)) { a.cancel() } }
        fw is FirmwareState.Ready && chosen -> buttons { PrimaryButton(stringResource(R.string.go_on)) { a.go(Screen.PATCH) } }
        !chosen -> buttons { PrimaryButton(stringResource(R.string.model_choose_button)) { a.go(Screen.MODEL) } }
        fw is FirmwareState.Failed -> buttons {
            PrimaryButton(stringResource(R.string.try_again)) { if (fw.wasDownload) a.downloadFirmware() else a.pickFirmware() }
        }
        b.canDownload -> buttons { PrimaryButton(stringResource(R.string.fw_download)) { a.downloadFirmware() } }
        else -> null
    }
    Sub(s, a, Screen.FIRMWARE, bottom) {
        if (b != null && fw !is FirmwareState.Downloading && fw !is FirmwareState.Checking) PlayerSection(s, a, b)
        if (b != null) when (fw) {
            is FirmwareState.Downloading -> ProgressCard(
                title = stringResource(R.string.fw_downloading),
                fraction = if (fw.total > 0) fw.done.toFloat() / fw.total else 0f,
                detail = stringResource(R.string.fw_progress, mb(fw.done), mb(fw.total)),
                note = stringResource(R.string.keep_open),
            )
            is FirmwareState.Checking -> ProgressCard(title = stringResource(R.string.fw_checking), fraction = fw.fraction,
                detail = b.firmwareFile)
            is FirmwareState.Ready -> {
                Hero(Glyphs.Check, C.green, stringResource(R.string.fw_ready_title, b.firmwareVersion), stringResource(R.string.fw_ready_sub))
                Section {
                    row { Item(title = stringResource(R.string.fw_file), value = b.firmwareFile) }
                    row { Item(title = stringResource(R.string.fw_size), value = mb(fw.size)) }
                    row { CodeItem(stringResource(R.string.fw_sha), checksum(fw.sha256)) }
                }
            }
            is FirmwareState.Wrong -> {
                val (title, text) = wrongTexts(b, fw)
                Hero(Glyphs.Cross, C.red, title, text)
                Section(header = stringResource(R.string.fw_wrong_h)) {
                    if (fw.name != null) row { Item(title = stringResource(R.string.fw_wrong_name), value = fw.name) }
                    row { Item(title = stringResource(R.string.fw_size), value = mb(fw.size)) }
                    row { CodeItem(stringResource(R.string.fw_wrong_md5), fw.md5) }
                }
                StartsFrom(b, a)
                FirmwareChoices(b, a)
            }
            is FirmwareState.Failed -> {
                ErrorSection(fw.error)
                FirmwareChoices(b, a)
            }
            FirmwareState.Idle -> {
                StartsFrom(b, a)
                Section(footer = stringResource(R.string.fw_footer)) {
                    row { Item(title = stringResource(R.string.fw_version), value = b.firmwareVersion) }
                }
                FirmwareChoices(b, a)
            }
        }
    }
}

// ---- step 2 ---------------------------------------------------------------------------------

private fun stageRes(stage: Stage): Int = when (stage) {
    Stage.CHECK -> R.string.stage_check
    Stage.READ -> R.string.stage_read
    Stage.APPLY -> R.string.stage_apply
    Stage.BUILD -> R.string.stage_build
    Stage.VERIFY_ROOTFS -> R.string.stage_verify_rootfs
    Stage.WRITE -> R.string.stage_write
    Stage.VERIFY_UPT -> R.string.stage_verify_upt
}

@Composable
private fun StageRow(text: String, state: Int) {
    Row(Modifier.fillMaxWidth().heightIn(min = 42.dp).padding(horizontal = 16.dp, vertical = 9.dp), verticalAlignment = Alignment.CenterVertically) {
        Box(Modifier.size(22.dp), contentAlignment = Alignment.Center) {
            when (state) {
                2 -> Glyph(Glyphs.Check, C.green, 18.dp)
                1 -> Spinner(18.dp, C.blue)
                else -> Canvas(Modifier.size(8.dp)) { drawCircle(C.tertiary, style = Stroke(1.5.dp.toPx())) }
            }
        }
        Txt(text, T.callout.copy(color = when (state) {
            2 -> C.secondary
            1 -> C.label
            else -> C.tertiary
        }), Modifier.padding(start = 12.dp))
    }
}

@Composable
private fun Patch(s: UiState, a: Actions) {
    val b = s.bundle
    val p = s.patch
    val hasFirmware = s.firmware is FirmwareState.Ready
    val bottom = when {
        b == null -> null
        p is PatchState.Running -> buttons { GreyButton(stringResource(R.string.cancel)) { a.cancel() } }
        p is PatchState.Done -> buttons {
            PrimaryButton(stringResource(R.string.go_on)) { a.go(Screen.SEND) }
            if (hasFirmware) LinkButton(stringResource(R.string.patch_again)) { a.patch() }
        }
        !hasFirmware -> buttons { PrimaryButton(stringResource(R.string.step1_sub, b.firmwareVersion)) { a.go(Screen.FIRMWARE) } }
        p is PatchState.Failed -> buttons { PrimaryButton(stringResource(R.string.try_again)) { a.patch() } }
        else -> buttons { PrimaryButton(stringResource(R.string.patch_start, b.hibyosVersion)) { a.patch() } }
    }
    Sub(s, a, Screen.PATCH, bottom) {
        if (b != null) when (p) {
            is PatchState.Running -> {
                ProgressCard(title = stringResource(R.string.patch_running, b.hibyosVersion), fraction = p.overall,
                    note = stringResource(R.string.keep_open))
                Section {
                    for (st in Stage.entries) row(50.dp) {
                        StageRow(stringResource(stageRes(st)), if (st.ordinal < p.stage.ordinal) 2 else if (st == p.stage) 1 else 0)
                    }
                }
            }
            is PatchState.Done -> {
                Hero(Glyphs.Check, C.green, stringResource(R.string.patch_done_title, p.version), stringResource(R.string.patch_done_sub, p.files))
                Section(header = stringResource(R.string.patch_out_h)) {
                    row { Item(title = stringResource(R.string.fw_file), value = b.outName) }
                    row { Item(title = stringResource(R.string.fw_size), value = mb(p.size)) }
                    row { Item(title = stringResource(R.string.patch_row_build), value = p.buildId) }
                    row {
                        Item(title = stringResource(R.string.patch_kernel_row),
                            value = stringResource(if (p.byosKernel) R.string.patch_kernel_byos else R.string.patch_kernel_stock),
                            valueColor = if (p.byosKernel) C.orange else C.secondary)
                    }
                    row { CodeItem(stringResource(R.string.fw_sha), checksum(p.sha256)) }
                }
                ByosCheckSection(s, a)
                StartOverSection(s, a)
            }
            else -> {
                if (s.buildDiscarded) {
                    Section { row { Item(title = stringResource(R.string.build_discarded), icon = { IconTile(Glyphs.Info, C.blue) }) } }
                }
                if (p is PatchState.Failed) ErrorSection(p.error)
                if (!hasFirmware) {
                    Notice(stringResource(R.string.patch_need_fw)) { a.go(Screen.FIRMWARE) }
                } else {
                    Section(header = stringResource(R.string.patch_h)) {
                        row { TextRow(stringResource(R.string.patch_intro)) }
                    }
                }
                Section {
                    row { Item(title = stringResource(R.string.patch_row_version), value = b.hibyosVersion) }
                    row { Item(title = stringResource(R.string.patch_row_files), value = b.overlayFiles.toString()) }
                    row { Item(title = stringResource(R.string.patch_row_base), value = stringResource(R.string.patch_row_base_value, b.firmwareVersion)) }
                }
                KernelOption(s, a, b)
                ByosCheckSection(s, a)
                if (p is PatchState.Failed || s.buildDiscarded || s.startedOver) StartOverSection(s, a)
            }
        }
    }
}

/** The optional ByOS kernel: a switch that is off; turning it on opens the warning first. */
@Composable
private fun KernelOption(s: UiState, a: Actions, b: BundleInfo) {
    val k = b.kernel
    Section(header = stringResource(R.string.kernel_h)) {
        row {
            Item(title = stringResource(R.string.kernel_row),
                subtitle = stringResource(if (k == null) R.string.kernel_row_none else R.string.kernel_row_sub),
                icon = { IconTile(Glyphs.Alert, if (k == null) C.fill else C.orange) }, enabled = k != null,
                trailing = { Toggle(s.kernel.on, enabled = k != null, label = stringResource(R.string.kernel_row)) { a.setKernel(it) } })
        }
    }
}

/** Which player: every one ByOS knows; one "coming soon" is shown but cannot be chosen. */
@Composable
private fun ModelScreen(s: UiState, a: Actions) {
    val b = s.bundle
    Sub(s, a, Screen.MODEL) {
        if (b == null) return@Sub
        val m = s.model
        if (m.conflict) {
            Section {
                row {
                    Item(title = if (m.selected != null && m.detected != null) stringResource(R.string.model_conflict,
                        modelName(b, m.detected), modelName(b, m.selected)) else stringResource(R.string.model_conflict_none),
                        icon = { IconTile(Glyphs.Alert, C.orange) })
                }
            }
        }
        Section(header = stringResource(R.string.model_h), footer = stringResource(R.string.model_footer)) {
            b.models.forEachIndexed { i, x ->
                row(if (i == 0) 16.dp else iconInset) {
                    val sub = when {
                        !x.supported -> stringResource(R.string.model_soon_sub)
                        m.detected == x.id && m.detectedFrom == org.hibyos.install.core.ModelDetect.Source.WIFI -> stringResource(R.string.model_from_wifi)
                        m.detected == x.id -> stringResource(R.string.model_from_file)
                        else -> null
                    }
                    val mark: (@Composable () -> Unit)? = if (x.supported && m.selected == x.id) { { Glyph(Glyphs.Check, C.blue, 18.dp) } } else null
                    Item(title = x.name, subtitle = sub, icon = { IconTile(Glyphs.Player, if (x.supported) C.purple else C.fill) },
                        value = if (!x.supported) stringResource(R.string.model_soon) else null, enabled = x.supported,
                        trailing = mark, onClick = if (x.supported) ({ a.chooseModel(x.id) }) else null)
                }
            }
        }
    }
}

/** The warning of the ByOS kernel: what it does, the risk on each player, the source code, an explicit yes. */
@Composable
private fun KernelScreen(s: UiState, a: Actions) {
    val b = s.bundle
    val k = b?.kernel
    val bottom = if (k == null) null else buttons {
        PrimaryButton(stringResource(R.string.kernel_use), enabled = s.kernel.acknowledged, color = C.orange) { a.confirmKernel() }
        LinkButton(stringResource(R.string.kernel_keep)) { a.setKernel(false); a.back() }
    }
    Sub(s, a, Screen.KERNEL, bottom) {
        if (b == null || k == null) return@Sub
        Hero(Glyphs.Alert, C.orange, stringResource(R.string.kernel_hero_title), stringResource(R.string.kernel_hero_text))
        // the recovery depends on the player: the R3 II has none, the R1 has Vol+ (the player built for first)
        val none = stringResource(R.string.kernel_risk_r3)
        val volUp = stringResource(R.string.kernel_risk_r1)
        val recovery = b.models.sortedBy { if (it.id == b.model) 0 else 1 }.mapNotNull {
            when (it.recovery) {
                "none" -> none
                "vol_up" -> volUp
                else -> null
            }
        }.distinct()
        val risk1 = stringResource(R.string.kernel_risk_1)
        val risk2 = stringResource(R.string.kernel_risk_2)
        Section(header = stringResource(R.string.kernel_risk_h)) {
            row { StepText(1, risk1) }
            row(stepInset) { StepText(2, risk2) }
            recovery.forEachIndexed { i, text -> row(stepInset) { StepText(3 + i, text) } }
        }
        Section {
            row {
                Item(title = stringResource(R.string.kernel_ack),
                    icon = {
                        Box(Modifier.size(26.dp).clip(RoundedCornerShape(7.dp)).background(if (s.kernel.acknowledged) C.orange else C.fill),
                            contentAlignment = Alignment.Center) {
                            if (s.kernel.acknowledged) Glyph(Glyphs.Check, Color.White, 18.dp)
                        }
                    }) { a.acknowledgeKernel(!s.kernel.acknowledged) }
            }
        }
        Section {
            row { Item(title = stringResource(R.string.kernel_version), value = k.version.removePrefix("Linux version ").substringBefore(" (gcc")) }
            row { Item(title = stringResource(R.string.kernel_size), value = mb(k.size)) }
        }
        Section(header = stringResource(R.string.kernel_source_h)) {
            row { TextRow(stringResource(R.string.kernel_source)) }
            val src = k.source ?: "$PROJECT_URL/tree/main/os/kernel44"
            row {
                Item(title = stringResource(R.string.kernel_source_open), titleColor = C.blue,
                    trailing = { Glyph(Glyphs.External, C.blue, 18.dp) }) { a.openUrl(src) }
            }
        }
    }
}

// ---- step 3 ---------------------------------------------------------------------------------

@Composable
private fun WhatGoes(b: BundleInfo, size: Long, footer: String?) {
    Section(header = stringResource(R.string.send_what_h), footer = footer) {
        row {
            Item(title = b.outName, subtitle = stringResource(R.string.send_item_fw_sub, mb(size)), icon = { IconTile(Glyphs.Doc, C.blue) })
        }
        row(iconInset) {
            Item(title = stringResource(R.string.send_item_folder), subtitle = stringResource(R.string.send_item_folder_sub, b.sdFiles, mb(b.sdSize)),
                icon = { IconTile(Glyphs.Folder, C.cyan) })
        }
    }
}

@Composable
private fun Send(s: UiState, a: Actions) {
    val b = s.bundle
    val p = s.patch
    Sub(s, a, Screen.SEND) {
        if (b != null) {
            if (p !is PatchState.Done) {
                Notice(stringResource(R.string.send_need_patch)) { a.go(Screen.PATCH) }
            } else {
                WhatGoes(b, p.size, stringResource(R.string.send_what_footer))
                Section(header = stringResource(R.string.send_how_h), footer = stringResource(R.string.send_how_footer)) {
                    row {
                        Item(title = stringResource(R.string.send_wifi), subtitle = stringResource(R.string.send_wifi_sub),
                            icon = { IconTile(Glyphs.Wifi, C.blue) }, chevron = true) { a.go(Screen.WIFI) }
                    }
                    row(iconInset) {
                        Item(title = stringResource(R.string.send_manual), subtitle = stringResource(R.string.send_manual_sub),
                            icon = { IconTile(Glyphs.Card, C.orange) }, chevron = true) { a.go(Screen.MANUAL) }
                    }
                }
            }
        }
    }
}

private fun phaseRes(phase: SendListener.Phase): Int = when (phase) {
    SendListener.Phase.PREPARE -> R.string.phase_prepare
    SendListener.Phase.SEND -> R.string.phase_send
    SendListener.Phase.CHECK -> R.string.phase_check
}

@Composable
private fun Wifi(s: UiState, a: Actions) {
    val b = s.bundle
    val p = s.patch
    val w = s.wifi
    val ph = w.phase
    val total = if (b != null && p is PatchState.Done) p.size + b.sdSize else 0L
    // the player on Wi-Fi says it is another model than the build: nothing is sent
    val other = s.model.detected?.takeIf { b != null && s.model.detectedFrom == org.hibyos.install.core.ModelDetect.Source.WIFI && it != b.model }
    val bottom = when {
        b == null || p !is PatchState.Done -> null
        ph is WifiPhase.Searching || ph is WifiPhase.Sending -> buttons { GreyButton(stringResource(R.string.cancel)) { a.cancel() } }
        ph is WifiPhase.Connecting -> null
        ph is WifiPhase.Connected -> buttons {
            PrimaryButton(stringResource(R.string.wifi_send, mb(total)), enabled = other == null) { a.send() }
            LinkButton(stringResource(R.string.wifi_change)) { a.changePlayer() }
        }
        ph is WifiPhase.Done -> buttons { PrimaryButton(stringResource(R.string.go_on)) { a.go(Screen.INSTALL) } }
        ph is WifiPhase.Failed && ph.canRetrySend -> buttons {
            PrimaryButton(stringResource(R.string.try_again)) { a.send() }
            LinkButton(stringResource(R.string.wifi_use_manual)) { a.go(Screen.MANUAL) }
        }
        else -> buttons { PrimaryButton(stringResource(R.string.wifi_connect), enabled = w.address.isNotBlank()) { a.connect() } }
    }
    Sub(s, a, Screen.WIFI, bottom) {
        if (b == null) return@Sub
        if (p !is PatchState.Done) {
            Notice(stringResource(R.string.send_need_patch)) { a.go(Screen.PATCH) }
            return@Sub
        }
        when (ph) {
            is WifiPhase.Sending -> ProgressCard(
                title = stringResource(R.string.wifi_sending),
                fraction = if (ph.total > 0) ph.done.toFloat() / ph.total else 0f,
                detail = stringResource(phaseRes(ph.phase)),
                detail2 = ph.path.ifEmpty { " " },
                note = stringResource(R.string.wifi_sending_note),
            )
            is WifiPhase.Done -> {
                val text = (if (ph.sizesOnly) stringResource(R.string.wifi_done_sizes, ph.files)
                else stringResource(R.string.wifi_done_verified, ph.files, ph.verified)) +
                    (if (ph.skipped > 0) " " + stringResource(R.string.wifi_done_skipped, ph.skipped) else "")
                Hero(Glyphs.Check, C.green, stringResource(R.string.wifi_done_title), text)
                WhatGoes(b, p.size, null)
            }
            is WifiPhase.Connected -> {
                val name = ph.player.name ?: stringResource(R.string.wifi_player_default)
                Hero(Glyphs.Wifi, C.blue, stringResource(R.string.wifi_connected_title, name),
                    ph.player.host + ":" + ph.player.port + "  ·  " + stringResource(R.string.wifi_card_ok))
                if (other != null) {
                    Section {
                        row {
                            Item(title = stringResource(R.string.wifi_model_conflict, modelName(b, other), modelName(b, b.model)),
                                icon = { IconTile(Glyphs.Alert, C.red) })
                        }
                    }
                }
                WhatGoes(b, p.size, stringResource(R.string.send_what_footer))
            }
            is WifiPhase.Connecting -> Section {
                row { Item(title = stringResource(R.string.wifi_connecting), subtitle = w.address, trailing = { Spinner() }) }
            }
            else -> {
                val failed = ph as? WifiPhase.Failed
                if (failed != null) ErrorSection(failed.error)
                if (failed != null && failed.canRetrySend) {
                    Section {
                        row {
                            Item(title = stringResource(R.string.wifi_change), titleColor = C.blue) { a.changePlayer() }
                        }
                    }
                    return@Sub
                }
                val searching = ph as? WifiPhase.Searching
                Section(header = stringResource(R.string.wifi_player_h), footer = stringResource(R.string.wifi_player_footer)) {
                    row { StepText(1, stringResource(R.string.wifi_p1)) }
                    row(stepInset) { StepText(2, stringResource(R.string.wifi_p2)) }
                    row(stepInset) { StepText(3, stringResource(R.string.wifi_p3, b.port)) }
                }
                Section(header = stringResource(R.string.wifi_phone_h), footer = stringResource(R.string.wifi_phone_footer, b.port)) {
                    row {
                        Field(value = w.address, hint = stringResource(R.string.wifi_address_hint), enabled = searching == null,
                            onGo = { a.connect() }, onChange = { a.setAddress(it) })
                    }
                    row {
                        if (searching != null) {
                            Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 11.dp)) {
                                Row(verticalAlignment = Alignment.CenterVertically) {
                                    Txt(stringResource(R.string.wifi_searching), T.body, Modifier.weight(1f))
                                    Txt(stringResource(R.string.percent, if (searching.total > 0) searching.done * 100 / searching.total else 0), T.value)
                                }
                                ProgressBar(if (searching.total > 0) searching.done.toFloat() / searching.total else 0f, Modifier.padding(top = 10.dp, bottom = 3.dp))
                            }
                        } else {
                            Item(title = stringResource(R.string.wifi_find), titleColor = C.blue,
                                trailing = { Glyph(Glyphs.Search, C.blue, 20.dp) }) { a.findPlayers() }
                        }
                    }
                }
                if (w.found.isNotEmpty()) {
                    Section(header = stringResource(R.string.wifi_found_h)) {
                        w.found.forEachIndexed { i, player ->
                            row(if (i == 0) 16.dp else iconInset) {
                                Item(title = player.name ?: player.host,
                                    subtitle = player.host + "  ·  " + stringResource(if (player.sdCard) R.string.wifi_card_ok else R.string.wifi_card_none),
                                    icon = { IconTile(Glyphs.Player, C.purple) }, chevron = true, enabled = searching == null) { a.connect(player) }
                            }
                        }
                    }
                }
                if (failed != null) {
                    Section {
                        row { Item(title = stringResource(R.string.wifi_use_manual), titleColor = C.blue, chevron = true) { a.go(Screen.MANUAL) } }
                    }
                }
            }
        }
    }
}

@Composable
private fun Manual(s: UiState, a: Actions) {
    val b = s.bundle
    val p = s.patch
    val m = s.manual
    val bottom = when {
        b == null || p !is PatchState.Done -> null
        m is ManualState.Saving || m is ManualState.Preparing -> buttons { GreyButton(stringResource(R.string.cancel)) { a.cancel() } }
        else -> buttons {
            PrimaryButton(stringResource(if (m is ManualState.Saved) R.string.go_on else R.string.manual_next)) { a.go(Screen.INSTALL) }
        }
    }
    Sub(s, a, Screen.MANUAL, bottom) {
        if (b == null) return@Sub
        if (p !is PatchState.Done) {
            Notice(stringResource(R.string.send_need_patch)) { a.go(Screen.PATCH) }
            return@Sub
        }
        when (m) {
            is ManualState.Saving -> ProgressCard(title = stringResource(R.string.manual_saving),
                fraction = if (m.total > 0) m.done.toFloat() / m.total else 0f, detail2 = m.path.ifEmpty { " " },
                note = stringResource(R.string.keep_open))
            is ManualState.Preparing -> ProgressCard(title = stringResource(R.string.manual_preparing), fraction = m.fraction,
                note = stringResource(R.string.keep_open))
            else -> {
                if (m is ManualState.Saved) {
                    Hero(Glyphs.Check, C.green, stringResource(R.string.manual_saved_title, m.folder),
                        stringResource(R.string.manual_saved_sub, b.outName, b.sdFiles))
                }
                if (m is ManualState.Failed) ErrorSection(m.error)
                Section(header = stringResource(R.string.manual_save_h), footer = stringResource(R.string.manual_save_footer)) {
                    row {
                        Item(title = stringResource(R.string.manual_save), subtitle = stringResource(R.string.manual_save_sub),
                            icon = { IconTile(Glyphs.Folder, C.blue) }, chevron = true) { a.saveToFolder() }
                    }
                    row(iconInset) {
                        Item(title = stringResource(R.string.manual_share), subtitle = stringResource(R.string.manual_share_sub, b.outName),
                            icon = { IconTile(Glyphs.Share, C.green) }, chevron = true) { a.share() }
                    }
                }
                Section(header = stringResource(R.string.manual_card_h)) {
                    row { StepText(1, stringResource(R.string.manual_c1, b.outName)) }
                    row(stepInset) { StepText(2, stringResource(R.string.manual_c2)) }
                    row(stepInset) { StepText(3, stringResource(R.string.manual_c3, b.outName)) }
                    row(stepInset) { StepText(4, stringResource(R.string.manual_c4)) }
                }
            }
        }
    }
}

// ---- step 4 ---------------------------------------------------------------------------------

@Composable
private fun Install(s: UiState, a: Actions) {
    val b = s.bundle
    val v = b?.firmwareVersion ?: "1.3"
    val out = b?.outName ?: "r3ii_2025.upt"
    val file = b?.firmwareFile ?: "r3ii_2025.upt"
    Sub(s, a, Screen.INSTALL, buttons { PrimaryButton(stringResource(R.string.install_done)) { a.go(Screen.HOME) } }) {
        Section(header = stringResource(R.string.install_check_h)) {
            row { CheckText(stringResource(R.string.install_k1, out)) }
            row(stepInset) { CheckText(stringResource(R.string.install_k2)) }
            row(stepInset) { CheckText(stringResource(R.string.install_k3, v)) }
        }
        Section(header = stringResource(R.string.install_h),
            footer = stringResource(R.string.install_footer, out) + " " + stringResource(R.string.menu_names_note)) {
            row { StepText(1, stringResource(R.string.install_1)) }
            row(stepInset) { StepText(2, stringResource(R.string.install_2)) }
            row(stepInset) { StepText(3, stringResource(R.string.install_3)) }
            row(stepInset) { StepText(4, stringResource(R.string.install_4)) }
            row(stepInset) { StepText(5, stringResource(R.string.install_5)) }
        }
        Section(header = stringResource(R.string.install_back_h)) {
            row { TextRow(stringResource(R.string.install_back, file)) }
        }
        if (s.storageUsed > 0 && !s.busy) {
            Section {
                row {
                    Item(title = stringResource(R.string.install_cleanup, mb(s.storageUsed)), subtitle = stringResource(R.string.install_cleanup_sub),
                        icon = { IconTile(Glyphs.Trash, C.grey) }) { a.cleanUp() }
                }
            }
        }
    }
}

// ---- newer ByOS, app updates, start over ----------------------------------------------------

/** A row with a title, a percentage and a bar. */
@Composable
private fun ProgressRow(title: String, done: Long, total: Long) {
    Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 11.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Txt(title, T.body, Modifier.weight(1f))
            Txt(stringResource(R.string.percent, if (total > 0) (done * 100 / total).toInt() else 0), T.value)
        }
        ProgressBar(if (total > 0) done.toFloat() / total else 0f, Modifier.padding(top = 10.dp, bottom = 3.dp))
    }
}

/**
 * "Check for a Newer ByOS" right on the home and build screens: the same signed check and
 * download of the ByOS files as in About, with the result in place.
 */
@Composable
private fun ByosCheckSection(s: UiState, a: Actions) {
    val b = s.bundle ?: return
    if (!b.canUpdate) return
    val u = s.update
    Section(header = stringResource(R.string.bcheck_h), footer = stringResource(R.string.bcheck_footer)) {
        when (u) {
            UpdateState.Checking -> row { Item(title = stringResource(R.string.bcheck_checking), trailing = { Spinner() }) }
            is UpdateState.Available -> {
                row {
                    Item(title = stringResource(R.string.bcheck_available, u.version), subtitle = stringResource(R.string.bcheck_available_sub, b.hibyosVersion),
                        icon = { IconTile(Glyphs.Download, C.green) })
                }
                row(iconInset) {
                    Item(title = stringResource(R.string.bcheck_download, u.version, mb(u.size)), titleColor = C.blue) { a.downloadUpdate() }
                }
            }
            is UpdateState.Downloading -> row { ProgressRow(stringResource(R.string.bcheck_downloading, u.version), u.done, u.total) }
            else -> {
                row {
                    Item(title = stringResource(R.string.bcheck_check), subtitle = stringResource(R.string.bcheck_current, b.hibyosVersion),
                        titleColor = C.blue, icon = { IconTile(Glyphs.Refresh, C.blue) }) { a.checkUpdate() }
                }
                if (u is UpdateState.UpToDate) row(iconInset) { TextRow(stringResource(R.string.bcheck_uptodate, u.version), T.sub) }
                if (u is UpdateState.Installed) row(iconInset) { TextRow(stringResource(R.string.bcheck_done, u.version), T.sub.copy(color = C.green)) }
            }
        }
        row {
            Item(title = stringResource(R.string.byos_betas), subtitle = stringResource(R.string.byos_betas_sub), trailing = {
                Toggle(s.appBetas, label = stringResource(R.string.byos_betas)) { a.setAppBetas(it) }
            })
        }
        byosBetaRows(s, a)
    }
    if (u is UpdateState.Failed) ErrorSection(u.error)
}

/** The published ByOS versions list, shared by the ByOS check sections. */
private fun Rows.byosBetaRows(s: UiState, a: Actions) {
    row {
        Item(title = stringResource(R.string.byos_versions), trailing = {
            Glyph(Glyphs.Chevron, C.tertiary, 14.dp, Modifier.rotate(if (s.byosVersionsOpen) 90f else 0f))
        }) { a.toggleByosVersions() }
    }
    if (s.byosVersionsOpen) byosVersionRows(s, a)
}

private fun Rows.byosVersionRows(s: UiState, a: Actions) {
    when (val vs = s.byosVersions) {
        is ByosVersionsState.Loaded -> {
            if (vs.items.isEmpty()) row { TextRow(stringResource(R.string.byos_versions_none), T.sub) }
            for (v in vs.items) {
                val active = s.bundle?.hibyosVersion == v.version
                val picked = s.byosPick?.takeIf { it.version == v.version }
                row { ByosVersionRow(v, active, picked != null) { a.pickByosVersion(v.version) } }
                if (picked != null) pickByosRows(picked, active, a)
            }
        }
        ByosVersionsState.Failed -> row { TextRow(stringResource(R.string.byos_versions_failed), T.sub) }
        else -> row { Item(title = stringResource(R.string.byos_versions_loading), titleColor = C.secondary, trailing = { Spinner() }) }
    }
}

/** One published ByOS version: its number, a "Beta" badge, the day, "In use" on the current one. */
@Composable
private fun ByosVersionRow(v: ByosVersionItem, active: Boolean, selected: Boolean, onClick: () -> Unit) {
    val (click, pressed) = pressable(onClick)
    Row(Modifier.fillMaxWidth().background(if (pressed) C.pressed else Color.Transparent).then(click).heightIn(min = 44.dp)
        .padding(horizontal = 16.dp, vertical = 9.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Txt(v.version, T.body)
                if (v.beta) Pill(stringResource(R.string.appupd_badge_beta), C.orange, Modifier.padding(start = 8.dp))
            }
            val day = day(v.published)
            if (day != null) Txt(day, T.sub, Modifier.padding(top = 1.dp))
        }
        if (active) Txt(stringResource(R.string.byos_badge_active), T.value, Modifier.padding(start = 12.dp))
        Glyph(Glyphs.Chevron, C.tertiary, 14.dp, Modifier.padding(start = 8.dp).rotate(if (selected) 90f else 0f))
    }
}

/** The ByOS version picked in the list: its signed size and the action to use/reinstall it. */
private fun Rows.pickByosRows(p: ByosPick, active: Boolean, a: Actions) {
    val ph = p.phase
    if (ph is ByosPickPhase.Reading) {
        row { Item(title = stringResource(R.string.byos_pick_reading, p.version), titleColor = C.secondary, trailing = { Spinner() }) }
        return
    }
    if (ph is ByosPickPhase.Failed) row { InlineError(ph.error) }
    if (ph is ByosPickPhase.Done) {
        row { TextRow(stringResource(R.string.bcheck_done, p.version), T.sub.copy(color = C.green)) }
        return
    }
    if (ph is ByosPickPhase.Downloading) {
        row { ProgressRow(stringResource(R.string.byos_pick_downloading, p.version), ph.done, ph.total) }
        return
    }
    if (active) {
        row { TextRow(stringResource(R.string.byos_pick_active), T.sub) }
        return
    }
    row {
        val label = if (p.included) stringResource(R.string.byos_pick_use_app, p.version) else stringResource(R.string.byos_pick_use, p.version)
        Item(title = label, subtitle = if (!p.included && p.size > 0) mb(p.size) else null, titleColor = C.blue,
            icon = { IconTile(Glyphs.Download, C.green) }) { a.getByosVersion() }
    }
}

/** A banner above the tab bar on every screen (except Home and About, which show their own): a newer app version. */
@Composable
private fun AppUpdateBanner(s: UiState, a: Actions) {
    if (s.screen == Screen.HOME || s.screen == Screen.ABOUT) return
    val title = when (val u = s.appUpdate) {
        is AppUpdateState.Available -> stringResource(R.string.appupd_banner, u.version)
        is AppUpdateState.Downloading -> stringResource(R.string.appupd_banner_downloading, u.version)
        is AppUpdateState.Ready -> stringResource(R.string.appupd_banner_ready, u.version)
        is AppUpdateState.NeedsPermission -> stringResource(R.string.appupd_banner_ready, u.version)
        else -> return
    }
    Box(Modifier.fillMaxWidth().background(C.bg).padding(start = 12.dp, end = 12.dp, top = 4.dp, bottom = 4.dp)) {
        Column(Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).background(C.card)) {
            Item(title = title, subtitle = stringResource(R.string.appupd_banner_sub), icon = { IconTile(Glyphs.Download, C.green) },
                chevron = true) { a.go(Screen.ABOUT) }
        }
    }
}

/** A newer version of this app was found (by the daily check or by hand): a row that leads to About. */
@Composable
private fun AppUpdateNotice(s: UiState, a: Actions) {
    val version = when (val u = s.appUpdate) {
        is AppUpdateState.Available -> u.version
        is AppUpdateState.Ready -> u.version
        is AppUpdateState.NeedsPermission -> u.version
        is AppUpdateState.Downloading -> u.version
        else -> return
    }
    Section {
        row {
            Item(title = stringResource(R.string.appupd_available, version), subtitle = stringResource(R.string.appupd_available_sub, s.appVersion),
                icon = { IconTile(Glyphs.Download, C.green) }, chevron = true) { a.go(Screen.ABOUT) }
        }
    }
}

/** About: this app's version, its updates (with notes, download, install) and the daily check. */
@Composable
private fun AppUpdateSection(s: UiState, a: Actions) {
    val u = s.appUpdate
    Section(header = stringResource(R.string.appupd_h), footer = stringResource(R.string.appupd_footer)) {
        when (u) {
            AppUpdateState.Checking -> row { Item(title = stringResource(R.string.appupd_checking), trailing = { Spinner() }) }
            is AppUpdateState.Available -> {
                row { Item(title = stringResource(R.string.appupd_available, u.version), icon = { IconTile(Glyphs.Download, C.green) }) }
                row(iconInset) { Item(title = stringResource(R.string.appupd_download, mb(u.size)), titleColor = C.blue) { a.downloadAppUpdate() } }
            }
            is AppUpdateState.Downloading -> row { ProgressRow(stringResource(R.string.appupd_downloading, u.version), u.done, u.total) }
            is AppUpdateState.NeedsPermission -> row {
                Item(title = stringResource(R.string.appupd_permission), subtitle = stringResource(R.string.appupd_permission_sub),
                    titleColor = C.blue, icon = { IconTile(Glyphs.Alert, C.orange) }, chevron = true) { a.installAppUpdate() }
            }
            is AppUpdateState.Ready -> row {
                Item(title = stringResource(R.string.appupd_install, u.version), subtitle = stringResource(R.string.appupd_ready_sub),
                    titleColor = C.blue, icon = { IconTile(Glyphs.Download, C.green) }) { a.installAppUpdate() }
            }
            else -> {
                row {
                    Item(title = stringResource(R.string.appupd_check), titleColor = C.blue,
                        icon = { IconTile(Glyphs.Refresh, C.blue) }) { a.checkAppUpdate() }
                }
                if (u is AppUpdateState.UpToDate) row(iconInset) { TextRow(stringResource(R.string.appupd_uptodate, u.version), T.sub) }
            }
        }
        row {
            Item(title = stringResource(R.string.appupd_auto), trailing = {
                Toggle(s.appUpdateAuto, label = stringResource(R.string.appupd_auto)) { a.setAppUpdateAuto(it) }
            })
        }
        row {
            Item(title = stringResource(R.string.appupd_betas), subtitle = stringResource(R.string.appupd_betas_sub), trailing = {
                Toggle(s.appBetas, label = stringResource(R.string.appupd_betas)) { a.setAppBetas(it) }
            })
        }
        row {
            Item(title = stringResource(R.string.appupd_versions), trailing = {
                Glyph(Glyphs.Chevron, C.tertiary, 14.dp, Modifier.rotate(if (s.appVersionsOpen) 90f else 0f))
            }) { a.toggleAppVersions() }
        }
        if (s.appVersionsOpen) versionRows(s, a)
    }
    val notes = when (u) {
        is AppUpdateState.Available -> u.version to u.notes
        is AppUpdateState.Downloading -> u.version to u.notes
        is AppUpdateState.Ready -> u.version to u.notes
        is AppUpdateState.NeedsPermission -> u.version to u.notes
        else -> null
    }
    if (notes != null && notes.second.isNotBlank()) {
        Section(header = stringResource(R.string.appupd_notes_h, notes.first)) {
            row { TextRow(notes.second, T.sub.copy(fontSize = T.callout.fontSize, lineHeight = T.callout.lineHeight)) }
        }
    }
    if (u is AppUpdateState.Failed) ErrorSection(u.error)
}

/** About › All Versions, open: the published versions (betas with the switch on), newest first, and the one picked. */
private fun Rows.versionRows(s: UiState, a: Actions) {
    when (val vs = s.appVersions) {
        is AppVersionsState.Loaded -> {
            if (vs.items.isEmpty()) row { TextRow(stringResource(R.string.appupd_versions_none), T.sub) }
            for (v in vs.items) {
                val picked = s.appPick?.takeIf { it.version == v.version }
                row { VersionRow(v, picked != null) { a.pickAppVersion(v.version) } }
                if (picked != null) pickRows(picked, a)
            }
        }
        AppVersionsState.Failed -> row { TextRow(stringResource(R.string.appupd_versions_failed), T.sub) }
        else -> row { Item(title = stringResource(R.string.appupd_versions_loading), titleColor = C.secondary, trailing = { Spinner() }) }
    }
}

/** The version picked in the list: its signed notes and exactly one thing to do with it. */
private fun Rows.pickRows(p: AppPick, a: Actions) {
    val ph = p.phase
    if (ph == AppPickPhase.Reading) {
        row { Item(title = stringResource(R.string.appupd_pick_reading, p.version), titleColor = C.secondary, trailing = { Spinner() }) }
        return
    }
    if (p.notes.isNotBlank()) row { TextRow(p.notes, T.sub.copy(fontSize = T.callout.fontSize, lineHeight = T.callout.lineHeight)) }
    if (ph is AppPickPhase.Failed) {
        row { InlineError(ph.error) }
        return
    }
    when (p.kind) {
        AppPickKind.INSTALLED -> row { TextRow(stringResource(R.string.appupd_pick_installed), T.sub) }
        AppPickKind.NEWER -> row {
            Item(title = stringResource(R.string.appupd_pick_install, p.version), subtitle = mb(p.size), titleColor = C.blue,
                icon = { IconTile(Glyphs.Download, C.green) }) { a.getAppVersion() }
        }
        AppPickKind.OLDER -> {
            // Android installs an older version only after the app is uninstalled: say so before anything is downloaded
            row { NoteRow(stringResource(R.string.appupd_pick_older, p.version)) }
            when (ph) {
                is AppPickPhase.Downloading -> row { ProgressRow(stringResource(R.string.appupd_downloading, p.version), ph.done, ph.total) }
                is AppPickPhase.Checked -> row {
                    Item(title = stringResource(if (android.os.Build.VERSION.SDK_INT >= 29) R.string.appupd_pick_save else R.string.appupd_pick_save_as),
                        subtitle = stringResource(R.string.appupd_pick_checked), titleColor = C.blue,
                        icon = { IconTile(Glyphs.Download, C.green) }) { a.saveAppVersion() }
                }
                AppPickPhase.Saving -> row { Item(title = stringResource(R.string.appupd_pick_saving), titleColor = C.secondary, trailing = { Spinner() }) }
                is AppPickPhase.Saved -> row {
                    TextRow(if (ph.name != null) stringResource(R.string.appupd_pick_saved, ph.name) else stringResource(R.string.appupd_pick_saved_any),
                        T.sub.copy(color = C.green))
                }
                else -> row {
                    Item(title = stringResource(R.string.appupd_pick_download, p.version), subtitle = mb(p.size), titleColor = C.blue,
                        icon = { IconTile(Glyphs.Download, C.grey) }) { a.getAppVersion() }
                }
            }
        }
        null -> {}
    }
}

/** One published version: its number, a "Beta" badge, the day it came out, "Installed" on the running one. */
@Composable
private fun VersionRow(v: AppVersionItem, selected: Boolean, onClick: () -> Unit) {
    val (click, pressed) = pressable(onClick)
    Row(Modifier.fillMaxWidth().background(if (pressed) C.pressed else Color.Transparent).then(click).heightIn(min = 44.dp)
        .padding(horizontal = 16.dp, vertical = 9.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Txt(v.version, T.body)
                if (v.beta) Pill(stringResource(R.string.appupd_badge_beta), C.orange, Modifier.padding(start = 8.dp))
            }
            val day = day(v.published)
            if (day != null) Txt(day, T.sub, Modifier.padding(top = 1.dp))
        }
        if (v.installed) Txt(stringResource(R.string.appupd_badge_installed), T.value, Modifier.padding(start = 12.dp))
        Glyph(Glyphs.Chevron, C.tertiary, 14.dp, Modifier.padding(start = 8.dp).rotate(if (selected) 90f else 0f))
    }
}

/** A small coloured label ("Beta"). */
@Composable
private fun Pill(text: String, color: Color, modifier: Modifier = Modifier) {
    Box(modifier.clip(RoundedCornerShape(5.dp)).background(color.copy(alpha = 0.18f)).padding(horizontal = 6.dp, vertical = 1.dp)) {
        Txt(text, T.caption.copy(color = color, fontWeight = FontWeight.SemiBold))
    }
}

/** "2026-12-10" in the phone's language ("10 dic 2026"); the text itself when it is not a date. */
@Composable
private fun day(iso: String?): String? {
    if (iso == null) return null
    val locale = LocalConfiguration.current.locales[0]
    return try {
        java.time.LocalDate.parse(iso).format(java.time.format.DateTimeFormatter.ofLocalizedDate(java.time.format.FormatStyle.MEDIUM).withLocale(locale))
    } catch (e: Exception) {
        iso
    }
}

/** A warning inside a card: an orange sign and the text. */
@Composable
private fun NoteRow(text: String) {
    Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 13.dp)) {
        IconTile(Glyphs.Alert, C.orange)
        Txt(rich(text), T.sub.copy(color = Color(0xFFD1D1D6)), Modifier.padding(start = 12.dp).weight(1f))
    }
}

/** An error inside a card (the picked version could not be read, downloaded or saved). */
@Composable
private fun InlineError(e: ErrorInfo) {
    val advice = hint(e)
    Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 13.dp)) {
        IconTile(Glyphs.Alert, C.red)
        Column(Modifier.padding(start = 12.dp).weight(1f)) {
            Txt(stringResource(e.title), T.body)
            if (advice != null) Txt(advice, T.sub, Modifier.padding(top = 3.dp))
            if (e.detail != null) Txt(e.detail, T.caption, Modifier.padding(top = 5.dp), maxLines = 4, overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis)
        }
    }
}

/** "Start Over" on the build screen: the build goes, the checked official firmware stays. */
@Composable
private fun StartOverSection(s: UiState, a: Actions) {
    val b = s.bundle ?: return
    Section(footer = stringResource(R.string.startover_sub, b.firmwareVersion)) {
        row {
            Item(title = stringResource(R.string.startover), titleColor = C.red, icon = { IconTile(Glyphs.Trash, C.red) }) { a.startOver() }
        }
        if (s.startedOver) row(iconInset) { TextRow(stringResource(R.string.startover_done), T.sub.copy(color = C.green)) }
    }
}

// ---- about ----------------------------------------------------------------------------------

@Composable
private fun About(s: UiState, a: Actions) {
    val b = s.bundle
    Sub(s, a, Screen.ABOUT) {
        Section {
            row { Item(title = stringResource(R.string.about_app_version), value = s.appVersion) }
            if (b != null) {
                row {
                    Item(title = stringResource(R.string.about_hibyos_version), value = b.hibyosVersion,
                        subtitle = stringResource(if (b.builtIn) R.string.about_builtin else R.string.about_updated))
                }
                row { Item(title = stringResource(R.string.about_source), value = b.generatedFrom) }
            }
        }
        if (b != null && b.canUpdate) {
            val u = s.update
            Section(footer = stringResource(R.string.about_update_footer)) {
                when (u) {
                    UpdateState.Checking -> row { Item(title = stringResource(R.string.update_checking), trailing = { Spinner() }) }
                    is UpdateState.Available -> {
                        row { Item(title = stringResource(R.string.update_available, u.version), icon = { IconTile(Glyphs.Download, C.green) }) }
                        row(iconInset) {
                            Item(title = stringResource(R.string.update_download, u.version, mb(u.size)), titleColor = C.blue) { a.downloadUpdate() }
                        }
                    }
                    is UpdateState.Downloading -> row {
                        Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 11.dp)) {
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                Txt(stringResource(R.string.update_downloading, u.version), T.body, Modifier.weight(1f))
                                Txt(stringResource(R.string.percent, if (u.total > 0) (u.done * 100 / u.total).toInt() else 0), T.value)
                            }
                            ProgressBar(if (u.total > 0) u.done.toFloat() / u.total else 0f, Modifier.padding(top = 10.dp, bottom = 3.dp))
                        }
                    }
                    else -> {
                        row {
                            Item(title = stringResource(R.string.about_update), titleColor = C.blue,
                                icon = { IconTile(Glyphs.Refresh, C.blue) }) { a.checkUpdate() }
                        }
                        if (u is UpdateState.UpToDate) row(iconInset) { TextRow(stringResource(R.string.update_uptodate, u.version), T.sub) }
                        if (u is UpdateState.Installed) row(iconInset) { TextRow(stringResource(R.string.update_installed, u.version), T.sub.copy(color = C.green)) }
                    }
                }
                byosBetaRows(s, a)
            }
            if (u is UpdateState.Failed) ErrorSection(u.error)
        }
        AppUpdateSection(s, a)
        Section(header = stringResource(R.string.about_net_h), footer = stringResource(R.string.about_net_footer)) {
            row { TextRow(stringResource(R.string.about_net_1), T.sub.copy(fontSize = T.callout.fontSize, lineHeight = T.callout.lineHeight)) }
            row { TextRow(stringResource(R.string.about_net_2), T.sub.copy(fontSize = T.callout.fontSize, lineHeight = T.callout.lineHeight)) }
            row { TextRow(stringResource(R.string.about_net_3), T.sub.copy(fontSize = T.callout.fontSize, lineHeight = T.callout.lineHeight)) }
        }
        Section {
            row {
                Item(title = stringResource(R.string.about_licenses), icon = { IconTile(Glyphs.Book, C.grey) }, chevron = true) { a.go(Screen.LICENSES) }
            }
            row(iconInset) {
                Item(title = stringResource(R.string.about_project), subtitle = stringResource(R.string.about_project_value),
                    icon = { IconTile(Glyphs.External, C.purple) }, chevron = true) { a.openUrl(PROJECT_URL) }
            }
        }
        if (s.storageUsed > 0 && !s.busy) {
            Section {
                row {
                    Item(title = stringResource(R.string.about_storage), subtitle = stringResource(R.string.about_storage_sub, mb(s.storageUsed)),
                        icon = { IconTile(Glyphs.Trash, C.red) }) { a.cleanUp() }
                }
            }
        }
        Txt(stringResource(R.string.about_legal), T.footer.copy(textAlign = TextAlign.Center),
            Modifier.fillMaxWidth().padding(start = 32.dp, end = 32.dp, bottom = 16.dp))
    }
}

@Composable
private fun Licenses(s: UiState, a: Actions) {
    val notices = s.bundle?.notices ?: emptyList()
    Sub(s, a, Screen.LICENSES) {
        Section(header = stringResource(R.string.licenses_hibyos_h), footer = stringResource(R.string.licenses_hibyos_footer)) {
            if (notices.isEmpty()) row { TextRow(stringResource(R.string.licenses_none), T.sub) }
            for (n in notices) row { Item(title = n.title, chevron = true) { a.openNotice(n) } }
        }
        Section(header = stringResource(R.string.licenses_app_h)) {
            row {
                Item(title = stringResource(R.string.licenses_android), subtitle = stringResource(R.string.licenses_android_sub), chevron = true) { a.openNotice(null) }
            }
        }
    }
}

@Composable
private fun LicenseText(s: UiState, a: Actions) {
    val list = rememberLazyListState()
    val collapsed by remember { derivedStateOf { list.firstVisibleItemIndex > 0 || list.firstVisibleItemScrollOffset > 80 } }
    PageFrame(AnnotatedString(s.licenseTitle), backLabel(s, Screen.LICENSE_TEXT), a::back, collapsed) {
        LazyColumn(Modifier.fillMaxSize(), state = list, contentPadding = PaddingValues(start = 20.dp, end = 20.dp, bottom = 28.dp)) {
            item { Txt(s.licenseTitle, T.largeTitle, Modifier.padding(top = 2.dp, bottom = 14.dp)) }
            items(s.licenseText.size) { i ->
                val p = s.licenseText[i]
                if (p.startsWith("# ")) Txt(p.substring(2), T.headline, Modifier.padding(top = 12.dp, bottom = 8.dp))
                else Txt(p, T.license, Modifier.padding(bottom = 11.dp))
            }
        }
    }
}

@Suppress("unused")
private val unusedSpacer: @Composable () -> Unit = { Spacer(Modifier.width(0.dp)) }
