package org.hibyos.install.core.companion

import org.hibyos.install.core.Json
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URI
import java.net.URLEncoder
import java.security.MessageDigest
import java.security.SecureRandom
import java.util.Base64

/**
 * Spotify Web API for playlist import (docs/COMPANION_SYNC.md §4). Authorization Code with PKCE,
 * no client secret anywhere. Only what the import needs: the user's profile, their playlists
 * (GET /me/playlists), a playlist's items (GET /playlists/{id}/items, the February 2026
 * replacement of /tracks; /tracks is tried when /items is not there) and Liked Songs
 * (GET /me/tracks). Base URLs are parameters so tests run against a local mock.
 */
object SpotifyAuth {
    const val ACCOUNTS = "https://accounts.spotify.com"
    const val API = "https://api.spotify.com/v1"
    /** Read-only scopes: own and collaborative playlists and Liked Songs. */
    const val SCOPES = "playlist-read-private playlist-read-collaborative user-library-read"
    /** Path of the desktop loopback redirect (any port: Spotify accepts any port on a loopback URI with PKCE). */
    const val LOOPBACK_PATH = "/callback"
    /** The Android app's redirect (custom scheme only the ByOS app uses). */
    const val ANDROID_REDIRECT = "byos-companion://spotify-callback"
    /** The loopback URI to register in the Spotify dashboard for the desktop app. */
    const val DESKTOP_REDIRECT_REGISTERED = "http://127.0.0.1:43821/callback"
    const val DESKTOP_PORT = 43821

    private val rnd = SecureRandom()
    private fun b64(b: ByteArray) = Base64.getUrlEncoder().withoutPadding().encodeToString(b)

    /** A PKCE code verifier: 64 URL-safe characters (RFC 7636: 43–128). */
    fun verifier(): String = b64(ByteArray(48).also(rnd::nextBytes))
    fun challenge(verifier: String): String = b64(MessageDigest.getInstance("SHA-256").digest(verifier.toByteArray(Charsets.US_ASCII)))
    fun state(): String = b64(ByteArray(18).also(rnd::nextBytes))

    fun authorizeUrl(clientId: String, redirect: String, challenge: String, state: String, accounts: String = ACCOUNTS): String =
        "$accounts/authorize?" + form(linkedMapOf("client_id" to clientId, "response_type" to "code", "redirect_uri" to redirect,
            "code_challenge_method" to "S256", "code_challenge" to challenge, "state" to state, "scope" to SCOPES))

    fun form(m: Map<String, String>) = m.entries.joinToString("&") { URLEncoder.encode(it.key, "UTF-8") + "=" + URLEncoder.encode(it.value, "UTF-8") }

    /** Token response: access token, its expiry (epoch ms), the refresh token (kept if Spotify sends none). */
    class Tokens(val access: String, val expiresAt: Long, val refresh: String?, val scope: String?) {
        fun toMap(): Map<String, Any?> = linkedMapOf("access_token" to access, "expires_at" to expiresAt, "refresh_token" to refresh, "scope" to scope)
        companion object {
            fun fromMap(m: Map<String, Any?>) = Tokens(m["access_token"] as String, (m["expires_at"] as Number).toLong(), m["refresh_token"] as String?, m["scope"] as String?)
        }
    }

    fun exchange(http: Http, clientId: String, code: String, redirect: String, verifier: String, accounts: String = ACCOUNTS, now: Long = System.currentTimeMillis()): Tokens =
        token(http, accounts, linkedMapOf("grant_type" to "authorization_code", "code" to code, "redirect_uri" to redirect,
            "client_id" to clientId, "code_verifier" to verifier), null, now)

    fun refresh(http: Http, clientId: String, refresh: String, accounts: String = ACCOUNTS, now: Long = System.currentTimeMillis()): Tokens =
        token(http, accounts, linkedMapOf("grant_type" to "refresh_token", "refresh_token" to refresh, "client_id" to clientId), refresh, now)

    private fun token(http: Http, accounts: String, body: Map<String, String>, oldRefresh: String?, now: Long): Tokens {
        val r = http.request("POST", "$accounts/api/token", mapOf("Content-Type" to "application/x-www-form-urlencoded"), form(body).toByteArray())
        val m = try { Json.obj(Json.parse(r.text())) } catch (e: Exception) { emptyMap() }
        if (r.code != 200) {
            val err = m["error"] as? String ?: "http_${r.code}"
            val desc = m["error_description"] as? String ?: ""
            throw SpotifyException(err, when {
                err == "invalid_client" -> "Spotify does not know this Client ID (check it in your Spotify developer dashboard)"
                desc.contains("redirect", true) -> "The Redirect URI is not registered in your Spotify app: add ${body["redirect_uri"] ?: "it"}"
                err == "invalid_grant" -> "Spotify refused the sign-in (expired or already used). Sign in again"
                else -> "Spotify sign-in failed: $err $desc".trim()
            })
        }
        val access = m["access_token"] as? String ?: throw SpotifyException("bad_token", "Spotify sent no access token")
        val exp = (m["expires_in"] as? Number)?.toLong() ?: 3600
        return Tokens(access, now + exp * 1000 - 60_000, m["refresh_token"] as? String ?: oldRefresh, m["scope"] as? String)
    }

    /** Reads `code` and `state` of a redirect (query string), or the `error` Spotify sent. */
    fun parseRedirect(uri: String): Map<String, String> {
        val q = URI(uri).rawQuery ?: return emptyMap()
        return q.split('&').filter { it.contains('=') }.associate {
            java.net.URLDecoder.decode(it.substringBefore('='), "UTF-8") to java.net.URLDecoder.decode(it.substringAfter('='), "UTF-8")
        }
    }
}

class SpotifyException(val code: String, message: String) : IOException(message)

/** HTTP seam: the default uses HttpURLConnection; tests and Android may pass their own. */
fun interface Http {
    class Resp(val code: Int, val body: ByteArray, val headers: Map<String, String>) { fun text() = String(body, Charsets.UTF_8) }
    fun request(method: String, url: String, headers: Map<String, String>, body: ByteArray?): Resp

    companion object {
        val DEFAULT = Http { method, url, headers, body ->
            val c = URI(url).toURL().openConnection() as HttpURLConnection
            c.requestMethod = method; c.connectTimeout = 15000; c.readTimeout = 30000; c.instanceFollowRedirects = true
            c.setRequestProperty("User-Agent", "ByOS-Companion")
            headers.forEach { (k, v) -> c.setRequestProperty(k, v) }
            if (body != null) { c.doOutput = true; c.outputStream.use { it.write(body) } }
            val code = c.responseCode
            val s = (if (code >= 400) c.errorStream else c.inputStream)
            val bytes = s?.use { ins -> ByteArrayOutputStream().also { ins.copyTo(it) }.toByteArray() } ?: ByteArray(0)
            val h = c.headerFields.filterKeys { it != null }.mapKeys { it.key.lowercase() }.mapValues { it.value.firstOrNull() ?: "" }
            Http.Resp(code, bytes, h)
        }
    }
}

/** One playlist entry, as the matcher wants it. */
class SpotifyTrack(val id: String?, val name: String, val artists: List<String>, val album: String, val durationMs: Long,
                   val isrc: String?, val isLocal: Boolean, val position: Int) {
    fun toMap(): Map<String, Any?> = linkedMapOf("id" to id, "name" to name, "artists" to artists, "album" to album, "duration" to durationMs,
        "isrc" to isrc, "local" to isLocal, "pos" to position)
}

class SpotifyPlaylist(val id: String, val name: String, val owner: String, val ownerId: String, val tracks: Int,
                      val snapshot: String?, val own: Boolean, val collaborative: Boolean, val image: String?) {
    fun toMap(): Map<String, Any?> = linkedMapOf("id" to id, "name" to name, "owner" to owner, "tracks" to tracks, "snapshot" to snapshot,
        "own" to own, "collaborative" to collaborative, "image" to image)
}

/**
 * Calls with a valid access token. [onTokens] is told when the token was refreshed (to save it).
 * 429: waits Retry-After (at most 30 s, 3 times); quota errors are not retried (Spotify asks so).
 */
class SpotifyApi(
    private val http: Http,
    private val clientId: String,
    private var tokens: SpotifyAuth.Tokens,
    private val api: String = SpotifyAuth.API,
    private val accounts: String = SpotifyAuth.ACCOUNTS,
    private val onTokens: (SpotifyAuth.Tokens) -> Unit = {},
    private val clock: () -> Long = System::currentTimeMillis,
    private val sleep: (Long) -> Unit = { Thread.sleep(it) },
) {
    companion object { const val LIKED = "liked" }

    private fun fresh(): String {
        if (clock() >= tokens.expiresAt) {
            val r = tokens.refresh ?: throw SpotifyException("expired", "The Spotify sign-in expired: sign in again")
            tokens = SpotifyAuth.refresh(http, clientId, r, accounts, clock()); onTokens(tokens)
        }
        return tokens.access
    }

    fun get(pathOrUrl: String): Map<String, Any?> {
        val url = if (pathOrUrl.startsWith("http")) pathOrUrl else api + pathOrUrl
        var tries = 0
        while (true) {
            val r = http.request("GET", url, mapOf("Authorization" to "Bearer ${fresh()}", "Accept" to "application/json"), null)
            when {
                r.code == 200 -> return Json.obj(Json.parse(r.text()))
                r.code == 401 && tries == 0 && tokens.refresh != null -> {
                    tokens = SpotifyAuth.refresh(http, clientId, tokens.refresh!!, accounts, clock()); onTokens(tokens); tries++
                }
                r.code == 429 && tries < 3 -> { sleep(((r.headers["retry-after"]?.toLongOrNull() ?: 2) * 1000).coerceAtMost(30_000)); tries++ }
                else -> {
                    val msg = try { (Json.obj(Json.parse(r.text()))["error"] as? Map<*, *>)?.get("message") as? String } catch (e: Exception) { null }
                    throw SpotifyException("http_${r.code}", when (r.code) {
                        403 -> "Spotify refused (${msg ?: "forbidden"}). In development mode only the accounts added under User Management in your Spotify app can sign in"
                        404 -> "Not found on Spotify"
                        429 -> "Spotify's request limit was reached: try again later"
                        else -> "Spotify error ${r.code}${msg?.let { ": $it" } ?: ""}"
                    })
                }
            }
        }
    }

    fun me(): Map<String, Any?> = get("/me")

    /** The user's playlists (own, followed, collaborative) with Liked Songs first. */
    fun playlists(): List<SpotifyPlaylist> {
        val me = me(); val myId = me["id"] as? String ?: ""
        val out = ArrayList<SpotifyPlaylist>()
        val liked = get("/me/tracks?limit=1")
        out += SpotifyPlaylist(LIKED, "Liked Songs", (me["display_name"] as? String) ?: myId, myId, (liked["total"] as? Number)?.toInt() ?: 0, null, true, false, null)
        var next: String? = "/me/playlists?limit=50"
        while (next != null) {
            val page = get(next)
            for (it in Json.arr(page["items"] ?: emptyList<Any?>())) {
                val p = it as? Map<String, Any?> ?: continue
                val owner = p["owner"] as? Map<String, Any?> ?: emptyMap()
                val tr = (p["items"] ?: p["tracks"]) as? Map<String, Any?>
                val img = (p["images"] as? List<*>)?.firstOrNull() as? Map<*, *>
                out += SpotifyPlaylist(p["id"] as String, p["name"] as? String ?: "", owner["display_name"] as? String ?: owner["id"] as? String ?: "",
                    owner["id"] as? String ?: "", (tr?.get("total") as? Number)?.toInt() ?: 0, p["snapshot_id"] as? String,
                    owner["id"] == myId, p["collaborative"] == true, img?.get("url") as? String)
            }
            next = page["next"] as? String
        }
        return out
    }

    /** Every track of a playlist (or of Liked Songs with [LIKED]), in order. Podcast episodes are skipped. */
    fun tracks(playlistId: String, progress: (Int, Int) -> Unit = { _, _ -> }): List<SpotifyTrack> {
        val out = ArrayList<SpotifyTrack>()
        var next: String? = if (playlistId == LIKED) "/me/tracks?limit=50" else "/playlists/$playlistId/items?limit=100"
        var triedOld = false
        var pos = 0
        while (next != null) {
            val page = try { get(next) } catch (e: SpotifyException) {
                if (e.code == "http_404" && !triedOld && playlistId != LIKED) { triedOld = true; next = "/playlists/$playlistId/tracks?limit=100"; continue }
                throw e
            }
            val total = (page["total"] as? Number)?.toInt() ?: 0
            for (it in Json.arr(page["items"] ?: emptyList<Any?>())) {
                val row = it as? Map<String, Any?> ?: continue
                val t = (row["track"] ?: row["item"]) as? Map<String, Any?> ?: continue
                if (t["type"] != null && t["type"] != "track") continue
                val album = t["album"] as? Map<String, Any?> ?: emptyMap()
                val ext = t["external_ids"] as? Map<String, Any?> ?: emptyMap()
                out += SpotifyTrack(t["id"] as? String, t["name"] as? String ?: "",
                    (t["artists"] as? List<*>)?.mapNotNull { (it as? Map<*, *>)?.get("name") as? String } ?: emptyList(),
                    album["name"] as? String ?: "", (t["duration_ms"] as? Number)?.toLong() ?: 0, (ext["isrc"] as? String)?.uppercase(),
                    t["is_local"] == true || row["is_local"] == true, pos++)
            }
            progress(out.size, total)
            next = page["next"] as? String
        }
        return out
    }
}

/**
 * Which Client ID the apps use (owner decision 15-12): the one the user pasted wins; otherwise the
 * ByOS Client ID built into this build (a resource generated at build time from a file outside the
 * repo, never committed); otherwise none, and the apps show the setup guide.
 */
object SpotifyClientId {
    const val RESOURCE = "/org/hibyos/companion/spotify_client_id.txt"
    private val VALID = Regex("^[0-9a-f]{32}$")
    fun valid(id: String?) = id != null && VALID.matches(id.trim().lowercase())
    fun builtIn(): String? = try {
        SpotifyClientId::class.java.getResourceAsStream(RESOURCE)?.use { it.readBytes().toString(Charsets.UTF_8).trim().lowercase() }?.takeIf(::valid)
    } catch (e: IOException) { null }
    /** (id, source) with source "user" or "byos", or null. */
    fun resolve(user: String?): Pair<String, String>? = when {
        valid(user) -> user!!.trim().lowercase() to "user"
        else -> builtIn()?.let { it to "byos" }
    }
}
