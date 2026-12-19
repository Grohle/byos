package org.hibyos.install

import org.hibyos.install.core.SendListener
import org.hibyos.install.core.Stage

enum class Screen {
    HOME, CHECK, FIRMWARE, PATCH, SEND, WIFI, MANUAL, INSTALL, ABOUT, LICENSES, LICENSE_TEXT,

    // the player to install for (step 1), and the warning of the optional ByOS kernel (step 2)
    MODEL, KERNEL,

    // ByOS connected: a player that already runs ByOS, over BTP/1
    SYNC, SYNC_SEND, SYNC_FILES, SYNC_LIBRARY, SYNC_UPDATE, SYNC_INSTALL,

    // the ByOS app's tabs (Library, Playlists, Organize; Device is SYNC) and their screens
    LIBRARY, MEDIA, PLAYLISTS, MIXES, SPOTIFY, SPOTIFY_PLAYLIST, ORGANIZE, SOUND,

    // Device › Backups (ui/BackupScreen.kt)
    BACKUP,
}

/** The tabs of the ByOS app, each with its first screen. */
enum class Tab(val root: Screen) {
    LIBRARY(Screen.LIBRARY), PLAYLISTS(Screen.PLAYLISTS), ORGANIZE(Screen.ORGANIZE), DEVICE(Screen.SYNC);

    companion object {
        /** The tab a screen belongs to (the install steps are under Device). */
        fun of(screen: Screen): Tab = when (screen) {
            Screen.LIBRARY, Screen.MEDIA, Screen.SYNC_LIBRARY -> LIBRARY
            Screen.PLAYLISTS, Screen.MIXES, Screen.SPOTIFY, Screen.SPOTIFY_PLAYLIST -> PLAYLISTS
            Screen.ORGANIZE -> ORGANIZE
            else -> DEVICE
        }
    }
}

/** An error ready to show: a headline and an advice from the resources, and the technical detail. */
data class ErrorInfo(val title: Int, val detail: String? = null, val hint: Int = 0, val hintArg: String? = null)

data class NoticeItem(val title: String, val entry: String)

/** What the screens need to know about the ByOS files in use. */
data class BundleInfo(
    val hibyosVersion: String,
    val generatedFrom: String,
    val builtIn: Boolean,
    val firmwareLabel: String,
    val firmwareVersion: String,
    val firmwareFile: String,
    val firmwareSize: Long,
    val firmwarePage: String?,
    val firmwareBuild: String? = null,
    val canDownload: Boolean,
    val outName: String,
    val overlayFiles: Int,
    val sdFiles: Int,
    val sdSize: Long,
    val port: Int,
    val notices: List<NoticeItem>,
    val canUpdate: Boolean,
    /** The official firmware's MD5 (shown with its size so the exact file is named up front). */
    val firmwareMd5: String = "",
    /** Every player ByOS knows (tools/models.json) and the one these ByOS files build for. */
    val models: List<ModelInfo> = emptyList(),
    val model: String = "r3ii_2025",
    /** The optional ByOS kernel these files carry for [model], or null. */
    val kernel: KernelOffer? = null,
)

/** One player of the table, as the screens show it. */
data class ModelInfo(
    val id: String,
    val name: String,
    /** False: "coming soon", never offered for an install. */
    val supported: Boolean,
    /** "none" (no button combination starts HiBy's recovery) or "vol_up". */
    val recovery: String?,
)

/** The ByOS kernel of the bundle: what the warning screen shows. */
data class KernelOffer(val version: String, val size: Long, val source: String?)

/**
 * Which player ByOS is installed for. Never guessed: [selected] is null until the user picks
 * one or a detection names it; a detection that disagrees with the choice is kept in [detected]
 * and shown. The user can always change it by hand.
 */
data class ModelChoice(
    val selected: String? = null,
    val manual: Boolean = false,
    /** What a detection named (the firmware file, the player on Wi-Fi), even when it differs. */
    val detected: String? = null,
    val detectedFrom: org.hibyos.install.core.ModelDetect.Source? = null,
    /** Two detections disagree, or one disagrees with the user's choice: the screens ask. */
    val conflict: Boolean = false,
)

/** The optional ByOS kernel: off by default; on only after the warning was acknowledged. */
data class KernelChoice(val on: Boolean = false, val acknowledged: Boolean = false)

sealed interface FirmwareState {
    data object Idle : FirmwareState
    data class Downloading(val done: Long, val total: Long) : FirmwareState
    data class Checking(val fraction: Float) : FirmwareState
    data class Ready(val size: Long, val sha256: String) : FirmwareState

    /** Not the official firmware: [problem] says what it is (another player, version, a ByOS build...). */
    data class Wrong(val name: String?, val size: Long, val md5: String,
                     val problem: org.hibyos.install.core.FirmwareProblem? = null,
                     val fileModel: String? = null, val fileVersion: String? = null) : FirmwareState
    data class Failed(val error: ErrorInfo, val wasDownload: Boolean) : FirmwareState
}

sealed interface PatchState {
    data object Idle : PatchState
    data class Running(val stage: Stage, val overall: Float) : PatchState
    data class Done(val size: Long, val sha256: String, val buildId: String, val files: Int, val version: String,
                    /** The build carries the ByOS kernel (experimental). */
                    val byosKernel: Boolean = false) : PatchState
    data class Failed(val error: ErrorInfo) : PatchState
}

data class FoundPlayer(val host: String, val port: Int, val name: String?, val sdCard: Boolean)

sealed interface WifiPhase {
    data object Idle : WifiPhase
    data class Searching(val done: Int, val total: Int) : WifiPhase
    data object Connecting : WifiPhase
    data class Connected(val player: FoundPlayer) : WifiPhase
    data class Sending(val done: Long, val total: Long, val path: String, val phase: SendListener.Phase) : WifiPhase
    data class Done(val files: Int, val skipped: Int, val verified: Int, val sizesOnly: Boolean) : WifiPhase
    data class Failed(val error: ErrorInfo, val canRetrySend: Boolean) : WifiPhase
}

data class WifiState(
    val address: String = "",
    val found: List<FoundPlayer> = emptyList(),
    val player: FoundPlayer? = null,
    val phase: WifiPhase = WifiPhase.Idle,
)

sealed interface ManualState {
    data object Idle : ManualState
    data class Saving(val done: Long, val total: Long, val path: String) : ManualState
    data class Preparing(val fraction: Float) : ManualState
    data class Saved(val folder: String, val files: Int) : ManualState
    data class Failed(val error: ErrorInfo) : ManualState
}

sealed interface UpdateState {
    data object Idle : UpdateState
    data object Checking : UpdateState
    data class UpToDate(val version: String) : UpdateState
    data class Available(val version: String, val size: Long) : UpdateState
    data class Downloading(val version: String, val done: Long, val total: Long) : UpdateState
    data class Installed(val version: String) : UpdateState
    data class Failed(val error: ErrorInfo) : UpdateState
}

/** A published ByOS version in About ? ByOS versions. */
data class ByosVersionItem(
    val version: String,
    val beta: Boolean,
    val published: String?,
)

/** The list of published ByOS files versions (GitHub's release list, read once). */
sealed interface ByosVersionsState {
    data object Idle : ByosVersionsState
    data object Loading : ByosVersionsState
    data class Loaded(val items: List<ByosVersionItem>) : ByosVersionsState
    data object Failed : ByosVersionsState
}

sealed interface ByosPickPhase {
    /** Its signed index is being downloaded and checked. */
    data object Reading : ByosPickPhase
    data object Shown : ByosPickPhase
    data class Downloading(val done: Long, val total: Long) : ByosPickPhase
    data object Done : ByosPickPhase
    data class Failed(val error: ErrorInfo) : ByosPickPhase
}

/** One ByOS version picked in the list: its signed index, size and what can be done with it. */
data class ByosPick(
    val version: String,
    val beta: Boolean = false,
    /** The version shipped with the app: selecting it needs no download. */
    val included: Boolean = false,
    val size: Long = 0,
    val phase: ByosPickPhase = ByosPickPhase.Reading,
)

/** Updates of this app from the project's releases (core AppUpdater). */
sealed interface AppUpdateState {
    data object Idle : AppUpdateState
    data object Checking : AppUpdateState
    data class UpToDate(val version: String) : AppUpdateState
    data class Available(val version: String, val size: Long, val notes: String) : AppUpdateState
    data class Downloading(val version: String, val done: Long, val total: Long, val notes: String) : AppUpdateState

    /** Downloaded and checked: the system installer is (or can be) shown. */
    data class Ready(val version: String, val notes: String) : AppUpdateState

    /** Downloaded and checked, but Android first needs "install unknown apps" for this app. */
    data class NeedsPermission(val version: String, val notes: String) : AppUpdateState
    data class Failed(val error: ErrorInfo) : AppUpdateState
}

/** A published version of this app in About › All Versions. */
data class AppVersionItem(
    val version: String,
    val tag: String,
    /** A beta (a pre-release with a beta tag): shown with a "Beta" badge. */
    val beta: Boolean,
    /** The day GitHub published it ("2026-12-10"), or null. */
    val published: String?,
    /** The version running now. */
    val installed: Boolean,
)

/** The list of published versions (from the same request to GitHub as the update check). */
sealed interface AppVersionsState {
    data object Idle : AppVersionsState
    data object Loading : AppVersionsState
    data class Loaded(val items: List<AppVersionItem>) : AppVersionsState
    data object Failed : AppVersionsState
}

/** How a version picked in the list relates to the installed app, by Android's versionCode. */
enum class AppPickKind { NEWER, INSTALLED, OLDER }

/** One version picked in About › All Versions: its signed notes and what can be done with it. */
data class AppPick(
    val version: String,
    val beta: Boolean = false,
    /** Known once its signed description is read. */
    val kind: AppPickKind? = null,
    val size: Long = 0,
    val notes: String = "",
    val phase: AppPickPhase = AppPickPhase.Reading,
)

sealed interface AppPickPhase {
    /** Its signed description is being downloaded and checked. */
    data object Reading : AppPickPhase
    data object Shown : AppPickPhase

    /** An older version is being downloaded (a newer one goes through [AppUpdateState]). */
    data class Downloading(val done: Long, val total: Long) : AppPickPhase

    /** The older APK was downloaded and checked: it can be saved to Downloads. */
    data class Checked(val name: String) : AppPickPhase
    data object Saving : AppPickPhase

    /** Saved; [name] is the file's name in Downloads (null: a place the user chose). */
    data class Saved(val name: String?) : AppPickPhase
    data class Failed(val error: ErrorInfo) : AppPickPhase
}

data class UiState(
    /** Where the user is: the last one is on screen, "back" drops it. */
    val stack: List<Screen> = listOf(Screen.HOME),
    val bundle: BundleInfo? = null,
    val startError: ErrorInfo? = null,
    val appVersion: String = "",
    val firmware: FirmwareState = FirmwareState.Idle,
    val model: ModelChoice = ModelChoice(),
    val kernel: KernelChoice = KernelChoice(),
    val patch: PatchState = PatchState.Idle,
    val wifi: WifiState = WifiState(),
    val manual: ManualState = ManualState.Idle,
    val update: UpdateState = UpdateState.Idle,
    val appUpdate: AppUpdateState = AppUpdateState.Idle,
    /** The quiet check for app updates, at most once a day when the app starts. */
    val appUpdateAuto: Boolean = true,
    /** Beta Versions: betas count for the update checks of the app and of the ByOS files, and are listed. */
    val appBetas: Boolean = false,
    /** About › All Versions: open or closed, the list, and the version picked in it. */
    val appVersionsOpen: Boolean = false,
    val appVersions: AppVersionsState = AppVersionsState.Idle,
    val appPick: AppPick? = null,
    /** ByOS files version list (published ByOS releases, betas with Beta Versions on) and the one picked. */
    val byosVersionsOpen: Boolean = false,
    val byosVersions: ByosVersionsState = ByosVersionsState.Idle,
    val byosPick: ByosPick? = null,
    /** An earlier build that no longer fits (other ByOS files, another app version, stopped half way) was removed. */
    val buildDiscarded: Boolean = false,
    /** "Start Over" removed the build in this session. */
    val startedOver: Boolean = false,
    /** The files were sent or saved in this session. */
    val delivered: Boolean = false,
    val storageUsed: Long = 0,
    val licenseTitle: String = "",
    val licenseText: List<String> = emptyList(),
) {
    val screen: Screen get() = stack.last()

    /** The tab of the screen on top (the tab bar shows it selected). */
    val tab: Tab get() = Tab.of(stack.first())
    val previous: Screen? get() = stack.getOrNull(stack.size - 2)

    /** Work is running: leaving the screen is held back until it ends or is cancelled. */
    val busy: Boolean
        get() = firmware is FirmwareState.Downloading || firmware is FirmwareState.Checking ||
            patch is PatchState.Running ||
            wifi.phase is WifiPhase.Searching || wifi.phase is WifiPhase.Connecting || wifi.phase is WifiPhase.Sending ||
            manual is ManualState.Saving || manual is ManualState.Preparing ||
            update is UpdateState.Checking || update is UpdateState.Downloading ||
            byosPick?.phase is ByosPickPhase.Downloading

    /** The step the user should do next: 1..4, or 5 when everything was done here. */
    val nextStep: Int
        get() = when {
            firmware !is FirmwareState.Ready && patch !is PatchState.Done -> 1
            patch !is PatchState.Done -> 2
            !delivered -> 3
            else -> 4
        }
}

/** Everything the screens can ask for. */
interface Actions {
    fun go(screen: Screen)

    /** Opens a tab at its first screen (refused while work runs). */
    fun tab(tab: Tab) {}
    fun back()
    fun cancel()
    fun openUrl(url: String)

    fun downloadFirmware()
    fun pickFirmware()
    fun forgetFirmware()

    /** The user picks their player by hand (always possible; a player "coming soon" cannot be picked). */
    fun chooseModel(id: String) {}

    /** The ByOS kernel switch: on opens the warning (nothing changes until it is confirmed), off turns it off. */
    fun setKernel(on: Boolean) {}

    /** The acknowledgement box of the warning. */
    fun acknowledgeKernel(checked: Boolean) {}

    /** "Use the ByOS Kernel" on the warning, once acknowledged. */
    fun confirmKernel() {}

    fun patch()

    fun setAddress(text: String)
    fun findPlayers()
    fun connect(player: FoundPlayer? = null)
    fun changePlayer()
    fun send()

    fun saveToFolder()
    fun share()

    fun checkUpdate()
    fun downloadUpdate()

    /** "Start Over": removes the build steps, keeps the official firmware. */
    fun startOver() {}

    fun checkAppUpdate() {}
    fun downloadAppUpdate() {}
    fun installAppUpdate() {}
    fun setAppUpdateAuto(on: Boolean) {}

    /** Beta Versions switch in About. */
    fun setAppBetas(on: Boolean) {}

    /** Opens or closes About › All Versions (the list is read from GitHub the first time). */
    fun toggleAppVersions() {}

    /** Picks a version in the list (again: closes it): its signed notes are read. */
    fun pickAppVersion(version: String) {}

    /** The button of the picked version: a newer one is downloaded and installed, an older one downloaded and checked. */
    fun getAppVersion() {}

    /** Opens or closes About ? ByOS versions (the published ByOS releases, read the first time). */
    fun toggleByosVersions() {}

    /** Picks a published ByOS version (again: closes it): its signed index is read and checked. */
    fun pickByosVersion(version: String) {}

    /** Downloads and checks the picked ByOS version (or returns to the built-in one) for building/reinstalling. */
    fun getByosVersion() {}

    /** Saves the checked APK of an older version to Downloads. */
    fun saveAppVersion() {}
    fun openNotice(item: NoticeItem?)
    fun cleanUp()
}
