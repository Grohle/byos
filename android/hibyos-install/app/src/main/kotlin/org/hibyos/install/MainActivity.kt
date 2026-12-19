package org.hibyos.install

import android.Manifest
import android.content.ActivityNotFoundException
import android.content.pm.PackageManager
import android.os.Build
import androidx.core.content.IntentCompat
import android.content.ClipData
import android.content.Intent
import android.graphics.Color
import android.net.Uri
import android.os.Bundle
import android.view.WindowManager
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.core.content.FileProvider
import org.hibyos.install.ui.App
import org.hibyos.install.ui.CompanionUi
import org.hibyos.install.ui.LocalCompanion
import org.hibyos.install.ui.LocalSync
import org.hibyos.install.ui.SyncUi
import java.io.File

class MainActivity : ComponentActivity(), Host {
    private val vm: InstallViewModel by viewModels()

    private val openFirmware = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) vm.importFirmware(uri)
    }

    private val openFolder = registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        if (uri != null) vm.saveTo(uri)
    }

    private val openSyncFiles = registerForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        if (uris.isNotEmpty()) vm.syncFilesPicked(uris)
    }

    private val openSyncFolder = registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        if (uri != null) vm.syncFolderPicked(uri)
    }

    private val openSyncUpdate = registerForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        if (uris.isNotEmpty()) vm.syncUpdatePicked(uris)
    }

    private val saveSyncFile = registerForActivityResult(ActivityResultContracts.CreateDocument("*/*")) { uri ->
        if (uri != null) vm.syncSaveTo(uri)
    }

    /** Android 8 and 9: where to save the checked APK of an older version (Android 10+ uses MediaStore's Downloads). */
    private val saveApk = registerForActivityResult(ActivityResultContracts.CreateDocument("application/vnd.android.package-archive")) { uri ->
        if (uri != null) vm.appApkSaveTo(uri)
    }

    override fun createApkDocument(name: String) {
        try {
            saveApk.launch(name)
        } catch (e: ActivityNotFoundException) {
            noApp()
        }
    }

    override fun createSyncDocument(name: String) {
        try {
            saveSyncFile.launch(name)
        } catch (e: ActivityNotFoundException) {
            noApp()
        }
    }

    private val askNotifications = registerForActivityResult(ActivityResultContracts.RequestPermission()) {
        // either way the transfer goes on; without the permission its notification is not shown
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge(SystemBarStyle.dark(Color.TRANSPARENT), SystemBarStyle.dark(Color.TRANSPARENT))
        super.onCreate(savedInstanceState)
        vm.host = this
        if (savedInstanceState == null) shared(intent)
        setContent {
            val s = vm.state
            val sync = vm.connected.state
            val busy = s.busy || sync.busy
            // while work is running "back" is held: the screen offers Cancel instead
            BackHandler(enabled = s.stack.size > 1 || busy) { vm.back() }
            LaunchedEffect(busy) {
                if (busy) window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                else window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
            }
            CompositionLocalProvider(LocalSync provides SyncUi(sync, vm.connected),
                LocalCompanion provides CompanionUi(vm.companion.state, vm.companion)) { App(s, vm) }
        }
        watchNetwork()
    }

    private var netCallback: android.net.ConnectivityManager.NetworkCallback? = null

    /** A Wi-Fi network that comes up (home, another room, the phone's hotspot): the remembered HiBy is looked for. */
    private fun watchNetwork() {
        val cm = getSystemService(android.net.ConnectivityManager::class.java) ?: return
        val cb = object : android.net.ConnectivityManager.NetworkCallback() {
            override fun onAvailable(network: android.net.Network) {
                runOnUiThread { vm.networkChanged() }
            }
        }
        try {
            cm.registerNetworkCallback(android.net.NetworkRequest.Builder()
                .addTransportType(android.net.NetworkCapabilities.TRANSPORT_WIFI).build(), cb)
            netCallback = cb
        } catch (e: Exception) {
            // without it the app still connects when it starts and comes back to the front
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        shared(intent)
    }

    /** Files shared from another app ("Share" › ByOS): they go to Send Files. Spotify's sign-in comes back here too. */
    private fun shared(intent: Intent?) {
        if (intent == null) return
        val data = intent.data
        if (intent.action == Intent.ACTION_VIEW && data != null && data.scheme == "byos-companion") {
            vm.spotifyRedirect(data.toString())
            return
        }
        val uris = ArrayList<Uri>()
        when (intent.action) {
            Intent.ACTION_SEND -> IntentCompat.getParcelableExtra(intent, Intent.EXTRA_STREAM, Uri::class.java)?.let { uris += it }
            Intent.ACTION_SEND_MULTIPLE -> IntentCompat.getParcelableArrayListExtra(intent, Intent.EXTRA_STREAM, Uri::class.java)?.let { uris += it }
            else -> return
        }
        if (uris.isEmpty()) {
            val clip = intent.clipData
            if (clip != null) for (i in 0 until clip.itemCount) clip.getItemAt(i).uri?.let { uris += it }
        }
        if (uris.isEmpty()) {
            Toast.makeText(this, R.string.sync_share_nothing, Toast.LENGTH_LONG).show()
            return
        }
        vm.syncShared(uris.distinct())
    }

    override fun askNotifications() {
        if (Build.VERSION.SDK_INT < 33) return
        if (checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED) return
        try {
            askNotifications.launch(Manifest.permission.POST_NOTIFICATIONS)
        } catch (e: Exception) {
            // no way to ask: the transfer goes on without its notification
        }
    }

    override fun onResume() {
        super.onResume()
        vm.resumed()
    }

    override fun canInstallPackages(): Boolean = packageManager.canRequestPackageInstalls()

    override fun askInstallPermission() {
        try {
            startActivity(Intent(android.provider.Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:$packageName")))
        } catch (e: ActivityNotFoundException) {
            noApp()
        }
    }

    /**
     * The system installer with the checked APK (from the app's own files, through the
     * FileProvider). Signed with the same key, it installs as an update of this app.
     */
    override fun installPackage(file: File): Boolean = try {
        val uri = FileProvider.getUriForFile(this, "$packageName.files", file)
        @Suppress("DEPRECATION")
        val i = Intent(Intent.ACTION_INSTALL_PACKAGE).apply {
            setDataAndType(uri, "application/vnd.android.package-archive")
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            putExtra(Intent.EXTRA_NOT_UNKNOWN_SOURCE, false)
            putExtra(Intent.EXTRA_RETURN_RESULT, false)
        }
        startActivity(i)
        true
    } catch (e: ActivityNotFoundException) {
        try {
            val uri = FileProvider.getUriForFile(this, "$packageName.files", file)
            startActivity(Intent(Intent.ACTION_VIEW).setDataAndType(uri, "application/vnd.android.package-archive")
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION))
            true
        } catch (e2: Exception) {
            false
        }
    } catch (e: IllegalArgumentException) {
        false
    }

    override fun onDestroy() {
        netCallback?.let { cb ->
            try {
                getSystemService(android.net.ConnectivityManager::class.java)?.unregisterNetworkCallback(cb)
            } catch (e: Exception) {
                // already gone
            }
        }
        netCallback = null
        if (vm.host === this) vm.host = null
        super.onDestroy()
    }

    private fun noApp() {
        Toast.makeText(this, R.string.err_no_app, Toast.LENGTH_LONG).show()
    }

    override fun pickFirmware() {
        try {
            openFirmware.launch(arrayOf("*/*"))
        } catch (e: ActivityNotFoundException) {
            noApp()
        }
    }

    override fun pickFolder() {
        try {
            openFolder.launch(null)
        } catch (e: ActivityNotFoundException) {
            noApp()
        }
    }

    override fun pickSyncFiles() {
        try {
            openSyncFiles.launch(arrayOf("*/*"))
        } catch (e: ActivityNotFoundException) {
            noApp()
        }
    }

    override fun pickSyncFolder() {
        try {
            openSyncFolder.launch(null)
        } catch (e: ActivityNotFoundException) {
            noApp()
        }
    }

    override fun pickSyncUpdate() {
        try {
            openSyncUpdate.launch(arrayOf("*/*"))
        } catch (e: ActivityNotFoundException) {
            noApp()
        }
    }

    override fun open(url: String): Boolean = try {
        startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url)))
        true
    } catch (e: ActivityNotFoundException) {
        noApp()
        false
    }

    override fun share(files: List<File>) {
        try {
            val uris = ArrayList<Uri>()
            for (f in files) uris += FileProvider.getUriForFile(this, "$packageName.files", f)
            val send = Intent(Intent.ACTION_SEND_MULTIPLE).apply {
                type = "application/octet-stream"
                putParcelableArrayListExtra(Intent.EXTRA_STREAM, uris)
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                // the grant travels with the clip data, also through the chooser
                clipData = ClipData.newRawUri(null, uris[0]).also { c ->
                    for (i in 1 until uris.size) c.addItem(ClipData.Item(uris[i]))
                }
            }
            startActivity(Intent.createChooser(send, null))
        } catch (e: ActivityNotFoundException) {
            noApp()
        } catch (e: IllegalArgumentException) {
            noApp()
        }
    }
}
