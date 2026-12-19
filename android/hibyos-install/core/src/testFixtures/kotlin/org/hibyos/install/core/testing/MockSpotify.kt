package org.hibyos.install.core.testing

import com.sun.net.httpserver.HttpExchange
import com.sun.net.httpserver.HttpServer
import org.hibyos.install.core.Json
import java.net.InetSocketAddress
import java.net.URLDecoder
import java.util.Collections

/**
 * A local stand-in for accounts.spotify.com and api.spotify.com (the parts the playlist import
 * uses), for the core, CLI and app tests. `/authorize` answers with a 302 to the redirect URI
 * (as if the user tapped Agree); the token endpoint checks the PKCE verifier against the
 * challenge; `/v1/playlists/{id}/items` pages 2 at a time; playlist "old" only has the
 * pre-2026 `/tracks`. Client ID "badc..." is refused like an unknown app.
 */
class MockSpotify : AutoCloseable {
    val server: HttpServer = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0)
    val base get() = "http://127.0.0.1:${server.address.port}"
    val accounts get() = base
    val api get() = "$base/v1"
    val calls: MutableList<String> = Collections.synchronizedList(ArrayList())
    var accessTtlS = 3600
    var refreshes = 0
    private val codes = HashMap<String, Pair<String, String>>()   // code -> (challenge, redirect)
    private var tokenN = 0

    companion object {
        const val CLIENT = "0123456789abcdef0123456789abcdef"
        fun track(id: String, name: String, artist: String, album: String, ms: Long, isrc: String? = null) = linkedMapOf<String, Any?>(
            "type" to "track", "id" to id, "name" to name, "artists" to listOf(mapOf("name" to artist)), "album" to mapOf("name" to album),
            "duration_ms" to ms, "external_ids" to (if (isrc != null) mapOf("isrc" to isrc) else emptyMap()), "is_local" to false)
        val ROAD = listOf(
            track("t1", "Bohemian Rhapsody - Remastered 2011", "Queen", "A Night at the Opera (2011 Remaster)", 354_947, "GBUM71029604"),
            track("t2", "Hotel California - 2013 Remaster", "Eagles", "Hotel California (2013 Remaster)", 391_376),
            track("t3", "Wish You Were Here", "Pink Floyd", "Wish You Were Here", 334_743),
            track("t4", "Dreams - Live", "Fleetwood Mac", "The Dance", 271_000),
            track("t5", "Some Song Not On The HiBy", "Nobody", "Nowhere", 200_000),
        )
        val LIKED = listOf(track("l1", "So What", "Miles Davis", "Kind of Blue", 562_000), track("l2", "Blue in Green", "Miles Davis", "Kind of Blue", 337_000))
    }

    init {
        server.createContext("/") { ex -> try { handle(ex) } catch (e: Exception) { send(ex, 500, mapOf("error" to e.toString())) } }
        server.start()
    }

    private fun send(ex: HttpExchange, code: Int, body: Any?, headers: Map<String, String> = emptyMap()) {
        val b = Json.write(body).toByteArray()
        ex.responseHeaders.add("Content-Type", "application/json"); headers.forEach { (k, v) -> ex.responseHeaders.add(k, v) }
        ex.sendResponseHeaders(code, if (b.isEmpty()) -1 else b.size.toLong()); if (b.isNotEmpty()) ex.responseBody.use { it.write(b) } else ex.close()
    }

    private fun query(s: String?): Map<String, String> = (s ?: "").split('&').filter { it.contains('=') }
        .associate { URLDecoder.decode(it.substringBefore('='), "UTF-8") to URLDecoder.decode(it.substringAfter('='), "UTF-8") }

    private fun page(ex: HttpExchange, items: List<Any?>, limit: Int, offset: Int, path: String) {
        val slice = items.drop(offset).take(limit)
        val next = if (offset + limit < items.size) "$base$path?limit=$limit&offset=${offset + limit}" else null
        send(ex, 200, linkedMapOf("items" to slice, "total" to items.size, "next" to next, "offset" to offset, "limit" to limit))
    }

    private val tokens = HashMap<String, Long>()

    private fun handle(ex: HttpExchange) {
        val path = ex.requestURI.path; val q = query(ex.requestURI.rawQuery)
        calls += "${ex.requestMethod} $path"
        when {
            path == "/authorize" -> {
                if (q["client_id"]!!.startsWith("badc")) { send(ex, 400, mapOf("error" to "invalid_client")); return }
                val code = "code" + (codes.size + 1)
                codes[code] = q["code_challenge"]!! to q["redirect_uri"]!!
                ex.responseHeaders.add("Location", q["redirect_uri"] + "?code=$code&state=" + java.net.URLEncoder.encode(q["state"], "UTF-8"))
                ex.sendResponseHeaders(302, -1); ex.close()
            }
            path == "/api/token" -> {
                val f = query(String(ex.requestBody.readBytes()))
                if (f["client_id"]!!.startsWith("badc")) { send(ex, 400, mapOf("error" to "invalid_client")); return }
                when (f["grant_type"]) {
                    "authorization_code" -> {
                        val (ch, redir) = codes.remove(f["code"]) ?: run { send(ex, 400, mapOf("error" to "invalid_grant")); return }
                        val calc = java.util.Base64.getUrlEncoder().withoutPadding().encodeToString(java.security.MessageDigest.getInstance("SHA-256").digest(f["code_verifier"]!!.toByteArray()))
                        if (calc != ch) { send(ex, 400, mapOf("error" to "invalid_grant", "error_description" to "code_verifier was incorrect")); return }
                        if (redir != f["redirect_uri"]) { send(ex, 400, mapOf("error" to "invalid_grant", "error_description" to "Invalid redirect URI")); return }
                    }
                    "refresh_token" -> { if (f["refresh_token"] != "refresh-1") { send(ex, 400, mapOf("error" to "invalid_grant")); return }; refreshes++ }
                    else -> { send(ex, 400, mapOf("error" to "unsupported_grant_type")); return }
                }
                val tok = "access-" + (++tokenN); tokens[tok] = System.currentTimeMillis() + accessTtlS * 1000L
                send(ex, 200, linkedMapOf("access_token" to tok, "token_type" to "Bearer", "expires_in" to accessTtlS, "refresh_token" to "refresh-1", "scope" to "playlist-read-private"))
            }
            path.startsWith("/v1/") -> {
                val auth = ex.requestHeaders.getFirst("Authorization")?.removePrefix("Bearer ")
                val exp = tokens[auth]
                if (exp == null || exp < System.currentTimeMillis()) { send(ex, 401, mapOf("error" to mapOf("status" to 401, "message" to "The access token expired"))); return }
                val limit = q["limit"]?.toInt() ?: 20; val offset = q["offset"]?.toInt() ?: 0
                when (path) {
                    "/v1/me" -> send(ex, 200, linkedMapOf("id" to "ana", "display_name" to "Ana", "product" to "premium"))
                    "/v1/me/tracks" -> page(ex, LIKED.map { linkedMapOf("added_at" to "2026-01-01T00:00:00Z", "track" to it) }, minOf(limit, 50), offset, path)
                    "/v1/me/playlists" -> page(ex, listOf(
                        linkedMapOf("id" to "road", "name" to "Road Trip", "snapshot_id" to "s1", "collaborative" to false, "owner" to mapOf("id" to "ana", "display_name" to "Ana"),
                            "items" to mapOf("total" to ROAD.size), "images" to emptyList<Any>()),
                        linkedMapOf("id" to "old", "name" to "Old API", "snapshot_id" to "s9", "collaborative" to false, "owner" to mapOf("id" to "ana", "display_name" to "Ana"),
                            "tracks" to mapOf("total" to 1), "images" to emptyList<Any>()),
                        linkedMapOf("id" to "theirs", "name" to "Today's Top Hits", "snapshot_id" to "s2", "collaborative" to false, "owner" to mapOf("id" to "spotify", "display_name" to "Spotify"),
                            "items" to mapOf("total" to 50), "images" to emptyList<Any>())), minOf(limit, 50), offset, path)
                    "/v1/playlists/road/items" -> page(ex, ROAD.map { linkedMapOf("added_at" to "x", "item" to it) }, 2, offset, path)
                    "/v1/playlists/old/tracks" -> page(ex, listOf(linkedMapOf("track" to LIKED[0])), limit, offset, path)
                    "/v1/playlists/theirs/items" -> send(ex, 403, mapOf("error" to mapOf("status" to 403, "message" to "Forbidden")))
                    else -> send(ex, 404, mapOf("error" to mapOf("status" to 404, "message" to "Not found")))
                }
            }
            else -> send(ex, 404, mapOf("error" to "not found"))
        }
    }

    override fun close() = server.stop(0)
}
