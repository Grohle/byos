package org.hibyos.install.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import org.hibyos.install.Actions
import org.hibyos.install.ErrorInfo
import org.hibyos.install.R
import org.hibyos.install.Screen
import org.hibyos.install.UiState
import org.hibyos.install.connected.HibyBackup
import org.hibyos.install.core.backup.ByosBackup
import java.text.DateFormat
import java.util.Calendar

private fun stampDate(stamp: String): String {
    val m = Regex("""^(\d{4})(\d{2})(\d{2})-(\d{2})(\d{2})$""").matchEntire(stamp) ?: return stamp
    val c = Calendar.getInstance().apply { set(m.groupValues[1].toInt(), m.groupValues[2].toInt() - 1, m.groupValues[3].toInt(), m.groupValues[4].toInt(), m.groupValues[5].toInt(), 0) }
    return DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT).format(c.time)
}
private fun kb(n: Long) = if (n >= 1 shl 20) "%.1f MB".format(n / 1048576.0) else "${(n + 1023) shr 10} KB"

@Composable
private fun originName(o: ByosBackup.Origin): String = stringResource(when (o) {
    ByosBackup.Origin.AUTOMATIC -> R.string.byos_bk_auto
    ByosBackup.Origin.BEFORE_RESTORE -> R.string.byos_bk_before
    ByosBackup.Origin.USER -> R.string.byos_bk_user
})

@Composable
private fun kindName(k: ByosBackup.Kind): String = stringResource(when (k) {
    ByosBackup.Kind.HOME -> R.string.byos_bk_k_home
    ByosBackup.Kind.SOUND -> R.string.byos_bk_k_sound
    ByosBackup.Kind.FILTERS -> R.string.byos_bk_k_filters
    ByosBackup.Kind.MUSIC_SOURCES -> R.string.byos_bk_k_sources
    ByosBackup.Kind.RADIO -> R.string.byos_bk_k_radio
    ByosBackup.Kind.PODCASTS -> R.string.byos_bk_k_podcasts
    ByosBackup.Kind.STORE -> R.string.byos_bk_k_store
    ByosBackup.Kind.HEADPHONES -> R.string.byos_bk_k_headphones
    ByosBackup.Kind.HISTORY -> R.string.byos_bk_k_history
    ByosBackup.Kind.WALLPAPER -> R.string.byos_bk_k_wallpaper
    ByosBackup.Kind.ACCOUNTS -> R.string.byos_bk_k_accounts
    ByosBackup.Kind.APPS -> R.string.byos_bk_k_apps
})

/**
 * Device › Backups: the HiBy's ByOS backups. Save one with the system's "save as" (Google Drive,
 * Files...) or share it; open a backup file (from Drive too) to restore it on the HiBy, which asks
 * its user first; make one now. Model: connected/Backups.kt.
 */
@Composable
fun BackupScreen(s: UiState, a: Actions) {
    val ui = LocalSync.current
    val m = LocalCompanion.current.model?.backups
    val st = m?.state ?: org.hibyos.install.connected.BackupState()
    val connected = ui.state.connected != null
    val ctx = LocalContext.current
    var asking by remember { mutableStateOf<HibyBackup?>(null) }
    var openErr by remember { mutableStateOf<ErrorInfo?>(null) }

    val saveAs = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/x-tar")) { uri ->
        val f = m?.state?.toSave
        if (uri == null || f == null) return@rememberLauncherForActivityResult   // cancelled: Save and Share stay offered
        val ok = try { ctx.contentResolver.openOutputStream(uri, "wt")?.use { it.write(f.data) } != null } catch (e: Exception) { false }
        if (ok) m?.saved(true) else openErr = ErrorInfo(R.string.byos_bk_err_save)
    }
    val open = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null || m == null) return@rememberLauncherForActivityResult
        try {
            val name = ctx.contentResolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
                if (c.moveToFirst()) c.getString(0) else null
            } ?: "backup.tar"
            val data = ctx.contentResolver.openInputStream(uri)?.use { inp ->
                val out = java.io.ByteArrayOutputStream(); val buf = ByteArray(65536); var total = 0
                while (true) { val n = inp.read(buf); if (n < 0) break; total += n; if (total > ByosBackup.MAX_TOTAL + (2 shl 20)) throw java.io.IOException("too large"); out.write(buf, 0, n) }
                out.toByteArray()
            } ?: throw java.io.IOException("unreadable")
            openErr = null
            m.restoreFile(name, data)
        } catch (e: Exception) {
            openErr = ErrorInfo(R.string.byos_bk_err_bad, e.message)
        }
    }
    LaunchedEffect(connected) { if (connected && m != null && m.state.list == null) m.load() }
    val pending = st.toSave
    LaunchedEffect(pending) { if (pending != null) saveAs.launch(pending.name) }

    CompanionPage(s, a, Screen.BACKUP, busy = st.work != null) {
        if (!connected) ConnectionCard(a)
        (openErr ?: st.error)?.let { ErrorSection(it) }
        st.work?.let { WorkCard(it, if (it.label == R.string.byos_bk_confirm || it.label == R.string.byos_bk_fetching) ({ m?.cancel() }) else null) }
        st.done?.let { (res, what) ->
            Section {
                row { Item(title = stringResource(res, what), icon = { IconTile(Glyphs.Check, C.green) }, onClick = { m?.dismiss() }) }
            }
        }
        val ask = asking
        if (ask != null) {
            Section(header = stampDate(ask.stamp), footer = stringResource(R.string.byos_bk_restore_footer)) {
                row { Item(title = stringResource(R.string.byos_bk_restore_this), titleColor = C.blue, enabled = connected && st.work == null) { asking = null; m?.restore(ask) } }
                row { Item(title = stringResource(R.string.byos_bk_save_phone), titleColor = C.blue, enabled = connected && st.work == null) { asking = null; m?.fetch(ask) } }
                row { Item(title = stringResource(R.string.byos_bk_delete), titleColor = C.red, enabled = connected && st.work == null) { asking = null; m?.delete(ask) } }
                row { Item(title = stringResource(R.string.cancel), onClick = { asking = null }) }
            }
            return@CompanionPage
        }
        Section(footer = stringResource(R.string.byos_bk_footer)) {
            row {
                Item(title = stringResource(R.string.byos_bk_now), icon = { IconTile(Glyphs.Upload, C.blue) }, enabled = connected && st.work == null) { m?.create() }
            }
            row {
                Item(title = stringResource(R.string.byos_bk_open), subtitle = stringResource(R.string.byos_bk_open_sub), icon = { IconTile(Glyphs.Folder, C.orange) },
                    enabled = connected && st.work == null) { open.launch(arrayOf("application/x-tar", "application/octet-stream", "*/*")) }
            }
        }
        val list = st.list
        if (list != null) {
            Section(header = stringResource(R.string.byos_bk_on_hiby), footer = stringResource(R.string.byos_bk_list_footer)) {
                if (list.isEmpty()) row { TextRow(stringResource(R.string.byos_bk_none), T.sub) }
                for (b in list) row {
                    val sub = listOfNotNull(originName(b.origin), b.info?.version, kb(b.size), if (b.info?.secrets == true) stringResource(R.string.byos_bk_with_accounts) else null)
                        .joinToString("  ·  ")
                    Item(title = stampDate(b.stamp), subtitle = sub, chevron = true, enabled = st.work == null) { asking = b }
                }
            }
        }
        val saved = st.toSave
        if (saved != null) {
            Section(footer = stringResource(R.string.byos_bk_holds, saved.checked.contents.keys.map { kindName(it) }.joinToString(", "))) {
                row { Item(title = stringResource(R.string.byos_bk_save_as), icon = { IconTile(Glyphs.Download, C.blue) }) { saveAs.launch(saved.name) } }
                row { Item(title = stringResource(R.string.byos_bk_share), icon = { IconTile(Glyphs.Share, C.blue) }) { m?.share(saved) } }
            }
        }
        FootNote(stringResource(R.string.byos_bk_no_secrets))
    }
}
