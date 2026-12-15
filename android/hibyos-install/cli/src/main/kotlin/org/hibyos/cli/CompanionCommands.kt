package org.hibyos.cli

import org.hibyos.install.core.Json
import org.hibyos.install.core.JsonException
import org.hibyos.install.core.btp.Btp
import org.hibyos.install.core.btp.BtpException
import org.hibyos.install.core.companion.AutoEq
import org.hibyos.install.core.companion.Http
import org.hibyos.install.core.companion.LibTrack
import org.hibyos.install.core.companion.Matcher
import org.hibyos.install.core.companion.MatchResult
import org.hibyos.install.core.companion.PlaylistImport
import org.hibyos.install.core.companion.SettingsBundle
import org.hibyos.install.core.companion.SpotifyApi
import org.hibyos.install.core.companion.SpotifyAuth
import org.hibyos.install.core.companion.SpotifyClientId
import org.hibyos.install.core.companion.SpotifyException
import org.hibyos.install.core.companion.SpotifyTrack
import org.hibyos.install.core.library.M3uWriter
import java.io.ByteArrayInputStream
import java.io.File
import java.net.InetAddress
import java.net.ServerSocket
import java.net.SocketTimeoutException
import java.security.MessageDigest
import java.time.Instant

/**
 * Companion sync commands (docs/COMPANION_SYNC.md, docs/BYOS_CLI.md "Companion"): settings
 * backup/restore and downloaded audio content through the HiBy's Companion inbox on the card,
 * AutoEq search, and the Spotify playlist import.
 *
 * Device side (src/cfgsync.inc.c in the shell): the client PUTs `ByOS/Companion/inbox/<id>.byos-settings`
 * (or `<id>.export` to ask for a backup); the HiBy shows what arrived, asks the user, applies it and
 * answers `ByOS/Companion/outbox/<id>.result` (or `<id>.byos-settings` for a backup). Nothing
 * reaches /usr/data without the user's tap on the HiBy.
 */
class CompanionCommands(private val cli: Cli) {
    private val out get() = cli.out
    private val a get() = cli.a

    companion object {
        const val INBOX = "ByOS/Companion/inbox"
        const val OUTBOX = "ByOS/Companion/outbox"
        const val SPOTIFY_FILE = "spotify.json"
    }

    private fun now() = Instant.now().toString().substringBefore('.') + "Z"
    private fun fromName(): String = (a.opt("--name") ?: try { InetAddress.getLocalHost().hostName } catch (e: Exception) { "computer" })
        .let { "ByOS Desktop · $it" }
    private fun reqId(): String = java.lang.Long.toHexString(System.currentTimeMillis()) + "-" + (1000 + java.util.Random().nextInt(9000))

    private fun put(c: Conn, path: String, data: ByteArray) {
        val sha = MessageDigest.getInstance("SHA-256").digest(data)
        c.session.mkdir(path.substringBeforeLast('/'), parents = true)
        c.session.put(path, data.size.toLong(), sha, Btp.MODE_REPLACE, System.currentTimeMillis() / 1000, Btp.NS_SD, { cli.cancelled.get() }, null) { off ->
            ByteArrayInputStream(data, off.toInt(), data.size - off.toInt())
        }
    }

    private fun readCard(c: Conn, path: String): ByteArray? {
        val st = c.session.statOrNull(path) ?: return null
        if (st.size > SettingsBundle.MAX_BYTES * 2L) throw CliError("remote", "$path is too large")
        return LibraryCommands(cli).fetch(c, path, 0, st.size.toInt())
    }

    /** Waits for the HiBy's answer file, with a heartbeat; null on timeout. */
    private fun waitFor(c: Conn, path: String, op: String, maxMs: Long): ByteArray? {
        val t0 = System.currentTimeMillis()
        while (System.currentTimeMillis() - t0 < maxMs) {
            cli.checkCancel()
            out.progress(op, path, (System.currentTimeMillis() - t0) / 1000, maxMs / 1000, unit = "seconds")
            readCard(c, path)?.let { b ->
                try { c.session.delete(path, false) } catch (e: BtpException) { }
                return b
            }
            Thread.sleep(1000)
        }
        return null
    }

    private fun sectionsOpt(): Set<String>? = a.opt("--sections")?.split(',')?.map { it.trim() }?.filter { it.isNotEmpty() }?.toSet()?.also { s ->
        val bad = s - SettingsBundle.SECTION_IDS
        if (bad.isNotEmpty()) throw CliError("usage", "unknown sections: ${bad.joinToString()} (known: ${SettingsBundle.SECTION_IDS.joinToString()})")
    }

    private fun loadBundle(f: File): SettingsBundle.Bundle {
        if (!f.isFile) throw CliError("local_io", "${f.path} does not exist", path = f.path)
        return try { SettingsBundle.parse(f.readText()) } catch (e: SettingsBundle.BundleException) {
            throw CliError("invalid", "${f.name}: ${e.message}", path = f.path)
        }
    }

    // ------------------------------------------------------------------ settings

    /** settings-backup [--out FILE] [--sections a,b] [--wait-max MS] */
    fun settingsBackup(): Map<String, Any?> {
        val keep = sectionsOpt()
        return cli.withConn { c ->
            val id = reqId()
            put(c, "$INBOX/$id.export", "sections ${keep?.joinToString(",") ?: "all"}\n".toByteArray())
            out.event("notice", linkedMapOf("kind" to "device", "message" to "The HiBy is preparing its settings"))
            val data = waitFor(c, "$OUTBOX/$id.byos-settings", "device_export", a.int("--wait-max", 30000).toLong())
            if (data == null) {
                try { c.session.delete("$INBOX/$id.export", false) } catch (e: BtpException) { }
                throw CliError("timeout", "The HiBy did not answer. Update it to ByOS 1.1 or newer, and keep it on (screen on is fine)",
                    extra = mapOf("hint" to "update_byos"))
            }
            val b = try { SettingsBundle.parse(String(data, Charsets.UTF_8)) } catch (e: SettingsBundle.BundleException) {
                throw CliError("invalid", "The HiBy sent an unreadable backup: ${e.message}")
            }
            // a file keeps no account secrets (the Spotify hand-off only ever goes straight to a HiBy)
            val clean = SettingsBundle.filter(b, keep ?: b.sectionIds().toSet(), dropSensitive = true)
            clean.meta["from"] = b.meta["from"] ?: "HiBy"
            val f = a.opt("--out")?.let { File(it) } ?: File(File(cli.config.dir, "backups"), "HiBy ${now().replace(':', '-')}${SettingsBundle.EXT}")
            f.absoluteFile.parentFile?.mkdirs()
            f.writeText(SettingsBundle.write(clean))
            linkedMapOf("file" to f.path.replace('\\', '/'), "sections" to SettingsBundle.summary(clean), "bytes" to f.length())
        }
    }

    /** settings-show FILE: what a backup holds (no device). */
    fun settingsShow(): Map<String, Any?> {
        if (a.pos.size != 1) throw CliError("usage", "settings-show needs FILE")
        val b = loadBundle(File(a.pos[0]))
        return linkedMapOf("meta" to b.meta, "sections" to SettingsBundle.summary(b))
    }

    /** settings-restore FILE [--sections a,b] [--no-wait] [--wait-max MS]: sends it; the HiBy asks the user. */
    fun settingsRestore(): Map<String, Any?> {
        if (a.pos.size != 1) throw CliError("usage", "settings-restore needs FILE")
        val b = loadBundle(File(a.pos[0]))
        val keep = sectionsOpt() ?: b.sectionIds().toSet()
        val send = SettingsBundle.filter(b, keep)
        if (send.isEmpty()) throw CliError("usage", "nothing to send: none of the chosen sections is in the file")
        send.meta["from"] = fromName(); send.meta["created"] = b.meta["created"] ?: now()
        return sendBundle(send, "restore")
    }

    /** Puts a bundle in the HiBy's inbox and (unless --no-wait) waits for the user's answer there. */
    internal fun sendBundle(b: SettingsBundle.Bundle, kind: String): Map<String, Any?> = cli.withConn { c ->
        val id = reqId()
        b.meta["kind"] = b.meta["kind"] ?: kind
        put(c, "$INBOX/$id${SettingsBundle.EXT}", SettingsBundle.write(b).toByteArray(Charsets.UTF_8))
        val base = linkedMapOf<String, Any?>("id" to id, "sections" to SettingsBundle.summary(b))
        if (a.has("--no-wait")) return@withConn base.apply { put("state", "sent") }
        out.event("prompt_device", linkedMapOf("message" to "Confirm on the HiBy", "id" to id))
        val r = waitFor(c, "$OUTBOX/$id.result", "device_confirm", a.int("--wait-max", 120000).toLong())
        if (r == null) {
            // still in the inbox: the HiBy will ask when it is next on; say so instead of failing
            return@withConn base.apply { put("state", "pending") }
        }
        val text = String(r, Charsets.UTF_8).trim()
        val head = text.lineSequence().first()
        val state = head.substringBefore(' ')
        base.apply {
            put("state", state)                     // applied | partial | declined | invalid
            put("detail", text.lineSequence().drop(1).toList())
            if (state == "invalid") throw CliError("invalid", "The HiBy refused the file: ${head.substringAfter(' ', "")}")
        }
    }

    // ------------------------------------------------------------------ audio content

    private fun autoEqIndex(): List<AutoEq.Entry> {
        val dir = File(cli.config.cache, "autoeq").also { it.mkdirs() }
        val f = File(dir, "INDEX.md")
        if (!f.isFile || System.currentTimeMillis() - f.lastModified() > 7L * 24 * 3600 * 1000 || a.has("--refresh")) {
            val url = cli.env["BYOS_AUTOEQ_RAW"]?.let { "$it/INDEX.md" } ?: AutoEq.INDEX
            out.progress("autoeq_index", null, 0, 0, unit = "none")
            try {
                val r = http().request("GET", url, emptyMap(), null)
                if (r.code != 200) throw CliError("network", "AutoEq's index could not be downloaded (HTTP ${r.code})")
                f.writeBytes(r.body)
            } catch (e: java.io.IOException) {
                if (!f.isFile) throw CliError("network", "AutoEq's index could not be downloaded: ${e.message}")
            }
        }
        return AutoEq.parseIndex(f.readText())
    }

    /** autoeq-search QUERY [--max N] [--refresh] */
    fun autoEqSearch(): Map<String, Any?> {
        if (a.pos.isEmpty()) throw CliError("usage", "autoeq-search needs QUERY")
        val idx = autoEqIndex()
        val r = AutoEq.search(idx, a.pos.joinToString(" "), a.int("--max", 30))
        for (e in r) out.event("entry", e.toMap())
        return linkedMapOf("count" to r.size, "index_size" to idx.size)
    }

    /** autoeq-get PATH [--out FILE] [--send] [--title NAME]: downloads one profile; --send gives it to the HiBy as a PEQ filter. */
    fun autoEqGet(): Map<String, Any?> {
        if (a.pos.size != 1) throw CliError("usage", "autoeq-get needs the PATH from autoeq-search")
        val path = a.pos[0]
        if (!path.startsWith("./") || path.contains("..")) throw CliError("usage", "not an AutoEq index path: $path")
        val e = autoEqIndex().firstOrNull { it.path == path } ?: throw CliError("not_found", "no AutoEq profile at $path")
        val base = cli.env["BYOS_AUTOEQ_RAW"]?.let { "$it/" } ?: AutoEq.RAW
        val r = http().request("GET", e.parametricUrl(base), emptyMap(), null)
        if (r.code != 200) throw CliError("network", "the profile could not be downloaded (HTTP ${r.code})")
        val text = r.text()
        if (!AutoEq.looksLikeApo(text)) throw CliError("invalid", "AutoEq sent something that is not a parametric EQ")
        val norm = AutoEq.normalizeApo(text)
        val prof = AutoEq.parseApo(norm)
        val curve = listOf(20, 32, 50, 80, 125, 200, 315, 500, 800, 1250, 2000, 3150, 5000, 8000, 12500, 16000, 20000)
            .map { hz -> listOf(hz, Math.round(AutoEq.responseDb(prof, hz.toDouble()) * 10) / 10.0) }
        val title = a.opt("--title") ?: (e.name + if (e.source.isNotEmpty()) " (${e.source})" else "")
        val res = linkedMapOf<String, Any?>("name" to e.name, "source" to e.source, "title" to SettingsBundle.safeName(title),
            "preamp" to prof.preamp, "filters" to prof.filters.size, "curve" to curve, "text" to norm)
        a.opt("--out")?.let { File(it).apply { absoluteFile.parentFile?.mkdirs(); writeText(norm) }; res["file"] = it }
        if (a.has("--send")) res["send"] = sendBundle(SettingsBundle.peqBundle(fromName(), now(), title, norm), "peq")
        return res
    }

    /** audio-send --peq FILE [--title NAME] | --eq b0,...,b9 --title NAME | --mseb FILE: gives audio content to the HiBy. */
    fun audioSend(): Map<String, Any?> {
        val title = a.opt("--title")
        val b = when {
            a.opt("--peq") != null -> {
                val f = File(a.opt("--peq")!!); if (!f.isFile) throw CliError("local_io", "${f.path} does not exist")
                val t = f.readText(); if (!AutoEq.looksLikeApo(t)) throw CliError("invalid", "${f.name} is not an Equalizer APO parametric EQ")
                SettingsBundle.peqBundle(fromName(), now(), title ?: f.nameWithoutExtension.removeSuffix(" ParametricEQ"), t)
            }
            a.opt("--eq") != null -> {
                val v = a.opt("--eq")!!.split(',').map { it.trim().toDoubleOrNull() ?: throw CliError("usage", "--eq takes 10 numbers in dB") }
                if (v.size != 10) throw CliError("usage", "--eq takes 10 numbers in dB (31 Hz .. 16 kHz)")
                SettingsBundle.eqCurveBundle(fromName(), now(), title ?: "Curve", v.map { Math.round(it * 10).toInt() })
            }
            a.opt("--mseb") != null -> {
                val ls = File(a.opt("--mseb")!!).readLines().filter { it.isNotBlank() }
                try { SettingsBundle.msebBundle(fromName(), now(), ls) } catch (e: SettingsBundle.BundleException) { throw CliError("invalid", e.message ?: "bad MSEB presets") }
            }
            else -> throw CliError("usage", "audio-send needs --peq FILE, --eq VALUES or --mseb FILE")
        }
        return sendBundle(b, b.meta["kind"] ?: "audio")
    }

    // ------------------------------------------------------------------ Spotify

    private fun http(): Http = Http.DEFAULT
    private val accounts get() = cli.env["BYOS_SPOTIFY_ACCOUNTS"] ?: SpotifyAuth.ACCOUNTS
    private val apiBase get() = cli.env["BYOS_SPOTIFY_API"] ?: SpotifyAuth.API
    private val spFile get() = File(cli.config.dir, SPOTIFY_FILE)

    private fun spRead(): MutableMap<String, Any?> = try {
        if (spFile.isFile) LinkedHashMap(Json.obj(Json.parse(spFile.readText()))) else LinkedHashMap()
    } catch (e: JsonException) { LinkedHashMap() }

    private fun spWrite(m: Map<String, Any?>) {
        spFile.absoluteFile.parentFile?.mkdirs()
        val tmp = File(spFile.path + ".tmp")
        tmp.writeText(JsonOut.encode(m) + "\n"); cli.config.restrict(tmp)
        java.nio.file.Files.move(tmp.toPath(), spFile.toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING)
        cli.config.restrict(spFile)
    }

    private fun clientId(): Pair<String, String> = SpotifyClientId.resolve(spRead()["client_id"] as? String)
        ?: throw CliError("spotify_setup", "Add your Spotify Client ID first (spotify-client-id ID): see the setup steps", extra = mapOf("hint" to "setup"))

    private fun api(): SpotifyApi {
        val m = spRead()
        val t = (m["tokens"] as? Map<String, Any?>)?.let { SpotifyAuth.Tokens.fromMap(it) }
            ?: throw CliError("spotify_login", "Sign in with Spotify first (spotify-login)", extra = mapOf("hint" to "login"))
        val (id, _) = clientId()
        if (m["tokens_client"] != id) throw CliError("spotify_login", "The Client ID changed: sign in with Spotify again", extra = mapOf("hint" to "login"))
        return SpotifyApi(http(), id, t, apiBase, accounts, onTokens = { nt -> spWrite(spRead().apply { put("tokens", nt.toMap()) }) })
    }

    private fun spCall(f: () -> Map<String, Any?>): Map<String, Any?> = try { f() } catch (e: SpotifyException) {
        throw CliError("spotify", e.message ?: e.code, extra = mapOf("spotify" to e.code))
    }

    /** spotify-client-id [ID] [--clear]: the user's own Client ID (wins over the built-in one). */
    fun spotifyClientId(): Map<String, Any?> {
        val m = spRead()
        if (a.has("--clear")) { m.remove("client_id"); m.remove("tokens"); m.remove("tokens_client"); spWrite(m) }
        else if (a.pos.isNotEmpty()) {
            val id = a.pos[0].trim().lowercase()
            if (!SpotifyClientId.valid(id)) throw CliError("usage", "a Spotify Client ID is 32 letters and digits (0-9, a-f): copy it from your app's Settings in the Spotify developer dashboard")
            if (m["client_id"] != id) { m["client_id"] = id; m.remove("tokens"); m.remove("tokens_client") }
            spWrite(m)
        }
        val r = SpotifyClientId.resolve(spRead()["client_id"] as? String)
        return linkedMapOf("client_id" to r?.first, "source" to r?.second, "builtin" to (SpotifyClientId.builtIn() != null),
            "redirect_uri" to SpotifyAuth.DESKTOP_REDIRECT_REGISTERED, "android_redirect_uri" to SpotifyAuth.ANDROID_REDIRECT,
            "scopes" to SpotifyAuth.SCOPES)
    }

    /**
     * spotify-login [--port N] [--wait-max MS]: PKCE through a loopback server on 127.0.0.1. Prints
     * `open_url {"url"}` for the app (or the user) to open, waits for the redirect, exchanges the
     * code, checks /me and stores the tokens (owner-only file).
     */
    fun spotifyLogin(): Map<String, Any?> = spCall {
        val (id, src) = clientId()
        val port0 = a.int("--port", SpotifyAuth.DESKTOP_PORT)
        val server = (port0 until port0 + 10).firstNotNullOfOrNull { p ->
            try { ServerSocket(p, 4, InetAddress.getByName("127.0.0.1")) } catch (e: java.io.IOException) { null }
        } ?: throw CliError("local_io", "no free port near $port0 on 127.0.0.1 for the Spotify sign-in")
        server.use { ss ->
            val redirect = "http://127.0.0.1:${ss.localPort}${SpotifyAuth.LOOPBACK_PATH}"
            val verifier = SpotifyAuth.verifier(); val state = SpotifyAuth.state()
            val url = SpotifyAuth.authorizeUrl(id, redirect, SpotifyAuth.challenge(verifier), state, accounts)
            out.event("open_url", linkedMapOf("url" to url, "redirect_uri" to redirect, "client_source" to src))
            ss.soTimeout = 1000
            val t0 = System.currentTimeMillis(); val max = a.int("--wait-max", 300000)
            var q: Map<String, String>? = null
            while (q == null) {
                cli.checkCancel()
                if (System.currentTimeMillis() - t0 > max) throw CliError("timeout", "The Spotify sign-in was not finished in the browser")
                out.progress("spotify_browser", null, (System.currentTimeMillis() - t0) / 1000, max / 1000L, unit = "seconds")
                val s = try { ss.accept() } catch (e: SocketTimeoutException) { continue }
                s.use { sock ->
                    sock.soTimeout = 5000
                    val line = sock.getInputStream().bufferedReader().readLine() ?: return@use
                    val target = line.split(' ').getOrNull(1) ?: return@use
                    if (!target.startsWith(SpotifyAuth.LOOPBACK_PATH)) { sock.getOutputStream().write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".toByteArray()); return@use }
                    val p = SpotifyAuth.parseRedirect("http://x$target")
                    val ok = p["state"] == state && p["code"] != null
                    val html = page(ok, p["error"])
                    sock.getOutputStream().write(("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: ${html.size}\r\nConnection: close\r\n\r\n").toByteArray() + html)
                    if (p["state"] == state) q = p
                }
            }
            q!!["error"]?.let { throw CliError("spotify", if (it == "access_denied") "You did not allow ByOS on Spotify" else "Spotify said: $it", extra = mapOf("spotify" to it)) }
            val tok = SpotifyAuth.exchange(http(), id, q!!["code"]!!, redirect, verifier, accounts)
            val me = SpotifyApi(http(), id, tok, apiBase, accounts).me()
            val m = spRead(); m["tokens"] = tok.toMap(); m["tokens_client"] = id
            m["account"] = linkedMapOf("id" to me["id"], "name" to (me["display_name"] ?: me["id"]), "product" to me["product"]); spWrite(m)
            linkedMapOf("account" to m["account"], "client_source" to src)
        }
    }

    private fun page(ok: Boolean, err: String?): ByteArray {
        val title = if (ok) "ByOS is connected to Spotify" else "Spotify did not connect"
        val body = if (ok) "You can close this tab and go back to ByOS." else "Go back to ByOS and try again${err?.let { " ($it)" } ?: ""}."
        return ("<!DOCTYPE html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width'><title>$title</title>" +
            "<style>body{font:17px system-ui,sans-serif;background:#f2f2f7;color:#1c1c1e;display:grid;place-items:center;height:100vh;margin:0}" +
            "div{background:#fff;border-radius:18px;padding:32px 40px;text-align:center;box-shadow:0 8px 30px #0001}h1{font-size:22px;margin:0 0 8px}" +
            "@media(prefers-color-scheme:dark){body{background:#000;color:#f2f2f7}div{background:#1c1c1e}}</style></head>" +
            "<body><div><h1>$title</h1><p>$body</p></div></body></html>").toByteArray()
    }

    /** spotify-status: Client ID source, account, whether signed in (checks /me with --check). */
    fun spotifyStatus(): Map<String, Any?> {
        val m = spRead(); val r = SpotifyClientId.resolve(m["client_id"] as? String)
        val res = linkedMapOf<String, Any?>("client_source" to r?.second, "builtin" to (SpotifyClientId.builtIn() != null),
            "signed_in" to (m["tokens"] != null && m["tokens_client"] == r?.first), "account" to m["account"],
            "redirect_uri" to SpotifyAuth.DESKTOP_REDIRECT_REGISTERED)
        if (a.has("--check") && res["signed_in"] == true) spCall { linkedMapOf("me" to api().me()) }.let { res["checked"] = true }
        return res
    }

    fun spotifyLogout(): Map<String, Any?> {
        val m = spRead(); m.remove("tokens"); m.remove("tokens_client"); m.remove("account"); spWrite(m)
        return linkedMapOf("signed_in" to false)
    }

    /** spotify-playlists: one `entry` per playlist, Liked Songs first. */
    fun spotifyPlaylists(): Map<String, Any?> = spCall {
        val pls = api().playlists()
        val imp = imports()
        for (p in pls) out.event("entry", LinkedHashMap(p.toMap()).apply {
            (imp[p.id] as? Map<*, *>)?.let { put("imported", it) }
            // Spotify only gives the songs of playlists the user owns or collaborates on (February 2026 rules)
            put("importable", p.own || p.collaborative)
        })
        linkedMapOf("count" to pls.size)
    }

    private fun importsFile(dev: String) = File(File(cli.config.cache, "spotify"), "imports-$dev.json")
    private var devId: String? = null
    private fun imports(): Map<String, Any?> {
        val f = File(cli.config.cache, "spotify").listFiles { x -> x.name.startsWith("imports-") }?.maxByOrNull { it.lastModified() } ?: return emptyMap()
        return try { Json.obj(Json.parse(f.readText()))["playlists"] as? Map<String, Any?> ?: emptyMap() } catch (e: JsonException) { emptyMap() }
    }

    private fun libTracks(indexFile: File): List<LibTrack> {
        if (!indexFile.isFile) throw CliError("usage", "the HiBy's library index is missing: run lib-index first", extra = mapOf("hint" to "lib-index"))
        val m = Json.obj(Json.parse(indexFile.readText()))
        return Json.arr(m["tracks"] ?: emptyList<Any?>()).mapNotNull { x ->
            val t = x as? Map<String, Any?> ?: return@mapNotNull null
            if (t["book"] == true) return@mapNotNull null
            LibTrack(t["path"] as? String ?: return@mapNotNull null, t["title"] as? String ?: "", t["artist"] as? String ?: "",
                t["albumArtist"] as? String ?: "", t["album"] as? String ?: "", (t["duration"] as? Number)?.toLong() ?: 0, t["isrc"] as? String)
        }
    }

    private fun matchFile(dev: String, plId: String) = File(File(File(cli.config.cache, "spotify"), dev), "match-$plId.json")

    /** The device's id (from the connection) and its cached library index. */
    private fun deviceAndIndex(): Pair<String, File> {
        a.opt("--index")?.let { return (a.opt("--device-id") ?: "local") to File(it) }
        val id = a.opt("--device-id") ?: cli.withConn { c -> c.session.device.deviceId?.let(Config::hexOf) ?: "unknown" }
        return id to File(File(File(cli.config.cache, "library"), id), "index.json")
    }

    /** spotify-match PLAYLIST_ID [--index FILE] [--device-id ID]: matches a playlist against the HiBy's library. */
    fun spotifyMatch(): Map<String, Any?> = spCall {
        if (a.pos.size != 1) throw CliError("usage", "spotify-match needs PLAYLIST_ID (or \"liked\")")
        val pl = a.pos[0]
        val (dev, idx) = deviceAndIndex()
        val lib = libTracks(idx)
        val tracks = api().tracks(pl) { d, t -> out.progress("spotify_tracks", null, d.toLong(), t.toLong(), unit = "tracks") }
        val results = Matcher(lib, memory()).matchAll(tracks)
        val f = matchFile(dev, pl); f.parentFile.mkdirs()
        cli.writeJson(f, linkedMapOf("playlist" to pl, "time" to now(), "index" to idx.path, "results" to results.map { it.toMap() }))
        for (r in results) out.event("entry", r.toMap())                 // every track, in Spotify's order (the apps list them)
        linkedMapOf("playlist" to pl, "file" to f.path.replace('\\', '/'), "library" to lib.size) + PlaylistImport.counts(results, emptyMap())
    }

    /**
     * spotify-import PLAYLIST_ID --title NAME [--choices FILE] [--missing-out FILE] [--device-id ID]:
     * writes `Playlists/NAME.m3u8` on the card (replacing an earlier import of the same Spotify
     * playlist, in Spotify's order) from the last spotify-match, with the user's choices for the
     * uncertain tracks (JSON {"<spotify id or pos:N>": "card path" | "skip"}), and the missing list.
     */
    fun spotifyImport(): Map<String, Any?> {
        if (a.pos.size != 1) throw CliError("usage", "spotify-import needs PLAYLIST_ID")
        val pl = a.pos[0]
        val name = a.opt("--title") ?: throw CliError("usage", "spotify-import needs --title NAME (the playlist's name on the HiBy)")
        val (dev, _) = deviceAndIndex()
        val results = lastMatch(dev, pl)
        val choices = choicesOpt()
        val paths = PlaylistImport.paths(results, choices)
        val counts = PlaylistImport.counts(results, choices)
        if (paths.isEmpty()) throw CliError("usage", "none of this playlist's songs is on the HiBy: nothing to import")
        val impF = importsFile(dev); impF.parentFile.mkdirs()
        val imp = try { if (impF.isFile) LinkedHashMap(Json.obj(Json.parse(impF.readText()))["playlists"] as Map<String, Any?>) else LinkedHashMap() } catch (e: Exception) { LinkedHashMap<String, Any?>() }
        val target = M3uWriter.pathFor(name)
        val res = cli.withConn { c ->
            val prev = (imp[pl] as? Map<*, *>)?.get("path") as? String
            if (prev != null && !prev.equals(target, true)) try { c.session.delete(prev, false) } catch (e: BtpException) { }
            val existed = c.session.statOrNull(target) != null
            c.session.mkdir(M3uWriter.DIR, parents = true)
            put(c, target, M3uWriter.write(target, paths).toByteArray(Charsets.UTF_8))
            linkedMapOf<String, Any?>("playlist" to target, "tracks" to paths.size, "replaced" to existed)
        }
        val csv = PlaylistImport.missingCsv(results, choices)
        val miss = a.opt("--missing-out")?.let { File(it) } ?: File(File(cli.config.cache, "spotify"), "missing-${M3uWriter.pathFor(name).substringAfterLast('/').removeSuffix(".m3u8")}.csv")
        miss.absoluteFile.parentFile?.mkdirs(); miss.writeText(csv)
        imp[pl] = linkedMapOf("name" to name, "path" to target, "time" to now(), "matched" to counts["matched"], "missing" to counts["missing"], "choices" to choices)
        cli.writeJson(impF, linkedMapOf("format" to 1, "device" to dev, "playlists" to imp))
        // accepted and rejected pairs are remembered: a re-import does not ask again
        val mem = LinkedHashMap(memory()); mem.putAll(PlaylistImport.memoryUpdates(results, choices)); saveMemory(mem)
        return res + counts + linkedMapOf("missing_csv" to miss.path.replace('\\', '/'))
    }

    // ---- remembered decisions (cache/spotify/memory.json: memory key -> card path | "skip")
    private val memFile get() = File(File(cli.config.cache, "spotify"), "memory.json")
    private fun memory(): Map<String, String> = try {
        if (memFile.isFile) Json.obj(Json.parse(memFile.readText()))["pairs"].let { Json.obj(it).mapValues { e -> e.value as String } } else emptyMap()
    } catch (e: Exception) { emptyMap() }
    private fun saveMemory(m: Map<String, String>) { memFile.parentFile.mkdirs(); cli.writeJson(memFile, linkedMapOf("format" to 1, "pairs" to m)) }

    private fun choicesOpt(): Map<String, String> = a.opt("--choices")?.let { f -> Json.obj(Json.parse(File(f).readText())).mapValues { it.value as String } } ?: emptyMap()

    /** The results of the last spotify-match of [pl] on [dev] (the candidates are not needed after it). */
    private fun lastMatch(dev: String, pl: String): List<MatchResult> {
        val mf = matchFile(dev, pl)
        if (!mf.isFile) throw CliError("usage", "match the playlist first (spotify-match $pl)")
        val mm = Json.obj(Json.parse(mf.readText()))
        return Json.arr(mm["results"]).map { r -> r as Map<String, Any?>
            val t = r["track"] as Map<String, Any?>
            MatchResult(SpotifyTrack(t["id"] as String?, t["name"] as String, (t["artists"] as List<*>).map { it as String }, t["album"] as String,
                (t["duration"] as Number).toLong(), t["isrc"] as String?, t["local"] == true, (t["pos"] as Number).toInt()),
                r["status"] as String, r["path"] as String?, (r["score"] as Number).toDouble(), emptyList(), r["remembered"] == true)
        }
    }

    /**
     * spotify-export PLAYLIST_ID --which missing|present|all --format m3u8|csv [--choices FILE]
     * [--out FILE] [--to-hiby --title NAME]: the last match as a file on this computer and/or on the
     * HiBy (Playlists/NAME.m3u8 or .csv). Choices default to those of the last import.
     */
    fun spotifyExport(): Map<String, Any?> {
        if (a.pos.size != 1) throw CliError("usage", "spotify-export needs PLAYLIST_ID")
        val pl = a.pos[0]
        val which = when (a.opt("--which") ?: "all") { "missing" -> PlaylistImport.Which.MISSING; "present" -> PlaylistImport.Which.PRESENT; "all" -> PlaylistImport.Which.ALL
            else -> throw CliError("usage", "--which is missing, present or all") }
        val fmt = a.opt("--format") ?: "m3u8"
        if (fmt != "m3u8" && fmt != "csv") throw CliError("usage", "--format is m3u8 or csv")
        val (dev, _) = deviceAndIndex()
        val results = lastMatch(dev, pl)
        val prev = ((Json.obj(Json.parse(importsFile(dev).takeIf { it.isFile }?.readText() ?: "{}"))["playlists"] as? Map<*, *>)?.get(pl) as? Map<*, *>)
        val choices = if (a.opt("--choices") != null) choicesOpt() else (prev?.get("choices") as? Map<*, *>)?.entries?.associate { it.key as String to it.value as String } ?: emptyMap()
        val title = a.opt("--title") ?: (prev?.get("name") as? String) ?: "Spotify $pl"
        val suffix = when (which) { PlaylistImport.Which.MISSING -> " (missing)"; PlaylistImport.Which.PRESENT -> " (on the HiBy)"; else -> " (all)" }
        val cardPath = M3uWriter.pathFor(title + suffix).let { if (fmt == "csv") it.removeSuffix(".m3u8") + ".csv" else it }
        val text = if (fmt == "csv") PlaylistImport.exportCsv(results, choices, which) else PlaylistImport.exportM3u8(results, choices, which, cardPath)
        val res = linkedMapOf<String, Any?>("which" to which.name.lowercase(), "format" to fmt, "lines" to text.lines().count { it.isNotBlank() } - 1)
        val outF = a.opt("--out")?.let { File(it) } ?: if (!a.has("--to-hiby")) File(File(cli.config.cache, "spotify"), cardPath.substringAfterLast('/')) else null
        outF?.let { it.absoluteFile.parentFile?.mkdirs(); it.writeText(text); res["file"] = it.path.replace('\\', '/') }
        if (a.has("--to-hiby")) cli.withConn { c -> c.session.mkdir(M3uWriter.DIR, parents = true); put(c, cardPath, text.toByteArray(Charsets.UTF_8)); res["playlist"] = cardPath }
        return res
    }

    // ------------------------------------------------------------------ recommendations (on this computer)

    /**
     * recs-build [--index FILE] [--history FILE] [--device-id ID] [--date YYYY-MM-DD] [--push]:
     * mixes from the HiBy's library index and, when there is one, its play history (a file, or
     * the HiBy's ByOS/Companion/outbox/history.tsv). --push writes them to the HiBy as
     * "Playlists/ByOS · TITLE.m3u8", replacing the ones made last time.
     */
    fun recsBuild(): Map<String, Any?> {
        val (dev, idx) = deviceAndIndex()
        if (!idx.isFile) throw CliError("usage", "the HiBy's library index is missing: run lib-index first", extra = mapOf("hint" to "lib-index"))
        val m = Json.obj(Json.parse(idx.readText()))
        val lib = Json.arr(m["tracks"] ?: emptyList<Any?>()).mapNotNull { x ->
            val t = x as? Map<String, Any?> ?: return@mapNotNull null
            if (t["book"] == true) return@mapNotNull null
            org.hibyos.install.core.companion.RecTrack(t["path"] as? String ?: return@mapNotNull null, t["title"] as? String ?: "",
                (t["albumArtist"] as? String)?.ifEmpty { null } ?: t["artist"] as? String ?: "", t["album"] as? String ?: "", t["genre"] as? String ?: "",
                (t["year"] as? Number)?.toInt() ?: 0, (t["track"] as? Number)?.toInt() ?: 0, (t["duration"] as? Number)?.toLong() ?: 0)
        }
        val hist = when {
            a.opt("--history") != null -> File(a.opt("--history")!!).readText()
            a.opt("--index") == null -> try { cli.withConn { c -> readCard(c, "$OUTBOX/history.tsv")?.toString(Charsets.UTF_8) } } catch (e: CliError) { null }
            else -> null
        } ?: ""
        val plays = org.hibyos.install.core.companion.Recommender.parseHistory(hist)
        val date = a.opt("--date") ?: java.time.LocalDate.now().toString()
        val mixes = org.hibyos.install.core.companion.Recommender(lib, plays, System.currentTimeMillis() / 1000, date).all()
        for (x in mixes) out.event("entry", x.toMap())
        val res = linkedMapOf<String, Any?>("mixes" to mixes.size, "library" to lib.size, "plays" to plays.size, "date" to date)
        if (a.has("--push")) {
            val f = File(File(cli.config.cache, "spotify"), "mixes-$dev.json")
            val old = try { Json.arr(Json.obj(Json.parse(f.readText()))["paths"]).map { it as String } } catch (e: Exception) { emptyList() }
            val written = ArrayList<String>()
            cli.withConn { c ->
                c.session.mkdir(M3uWriter.DIR, parents = true)
                for (x in mixes) { val p = M3uWriter.pathFor("ByOS · ${x.title}"); put(c, p, M3uWriter.write(p, x.paths).toByteArray(Charsets.UTF_8)); written += p }
                for (p in old) if (p !in written) try { c.session.delete(p, false) } catch (e: BtpException) { }
            }
            f.parentFile.mkdirs(); cli.writeJson(f, linkedMapOf("format" to 1, "paths" to written))
            res["pushed"] = written
        }
        return res
    }

    /**
     * spotify-send-token [--yes]: hands the Spotify sign-in to the HiBy (for an on-device Spotify
     * client): a bundle with only the `spotify` section; the HiBy asks the user and keeps it in
     * /usr/data/hibymod/spotify/token.conf (0600), never on the card after reading it.
     */
    fun spotifySendToken(): Map<String, Any?> {
        val m = spRead()
        val t = (m["tokens"] as? Map<String, Any?>)?.let { SpotifyAuth.Tokens.fromMap(it) }
            ?: throw CliError("spotify_login", "Sign in with Spotify first (spotify-login)", extra = mapOf("hint" to "login"))
        val (id, _) = clientId()
        if (!a.has("--yes") && !cli.confirm("Give this HiBy access to your Spotify account?", mapOf("kind_detail" to "spotify_token"))) throw CliError("cancelled", "not sent")
        val acc = (m["account"] as? Map<*, *>)?.get("name") as? String ?: ""
        val b = SettingsBundle.newBundle(fromName(), now())
        b.sections["spotify"] = arrayListOf("client_id $id", "refresh_token ${t.refresh ?: throw CliError("spotify", "Spotify gave no refresh token: sign in again")}",
            "account $acc", "scope ${SpotifyAuth.SCOPES}")
        b.meta["kind"] = "spotify"
        return sendBundle(b, "spotify")
    }
}
