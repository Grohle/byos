/* yt_cmd.inc.c - the commands of the backend program of the package org.byos.onlinemusic.yt
 * (included by backend.c, after src/hibynet_core.inc.c).
 *
 *   omusic-yt search songs|albums|artists|playlists LANG QUERY OUT.tsv
 *   omusic-yt home LANG OUT.tsv
 *   omusic-yt album|playlist|artist LANG ID OUT.tsv
 *   omusic-yt play LANG VIDEOID OUT.aac [TITLE ARTIST ALBUM]
 *
 * This is the service side of the Online Music UI of ByOS (docs/YT_MUSIC.md): the device talks
 * to the internal API of YouTube Music (InnerTube WEB_REMIX for the catalogue and IOS_PRODUCER /
 * IOS / ANDROID_VR for the player) and writes the TSV pages the UI reads, or remuxes the
 * fragmented M4A (AAC) into ADTS .aac with ID3 tags for the stock player. No relay, no computer,
 * no account. It ships only inside the package; the ByOS firmware has no copy of this code.
 * Memory: one bounded JSON buffer (1.2 MB at most) that is freed when the TSV is written; the
 * audio always goes to the card, never to a buffer in RAM. */
#include "yt_inner.inc.c"

#define YTY_CAP (1200 * 1024)
#define YTY_PLAYER_CAP (700 * 1024)
#define YTY_WEB_REMIX_VER "1.20260304.03.00"
#define YTY_ANDROID_VR_VER "1.60.19"

static char yty_tmp1[560], yty_tmp2[560];
static void yty_cleanup_sig(int sig)
{
    (void)sig;
    if (yty_tmp1[0]) unlink(yty_tmp1);
    if (yty_tmp2[0]) unlink(yty_tmp2);
    _exit(1);
}
/* chunk sink: writes sequentially and reports absolute progress against the track size */
struct yty_sink { FILE *f; http_info *info; long long base, got, last, total; int err; };
static int yty_sink_fn(void *ctx, const unsigned char *d, int n)
{
    struct yty_sink *s = ctx;
    if (s->info && (s->info->status < 200 || s->info->status >= 300)) return 0;
    if (fwrite(d, 1, (size_t)n, s->f) != (size_t)n) { s->err = 1; return -1; }
    s->got += n;
    if (s->got - s->last >= 65536) {
        s->last = s->got;
        fprintf(stderr, "progress %lld %lld\n", s->base + s->got, s->total > 0 ? s->total : -1);
    }
    return 0;
}

static int yty_valid_tag(const char *s)
{
    if (!s || !*s) return 0;
    for (const char *p = s; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')) return 0;
    }
    return strlen(s) < 12;
}
static void yty_lang(const char *in, char *hl, int hcap, char *gl, int gcap)
{
    const char *h = in && yty_valid_tag(in) ? in : "en";
    if (!strcmp(h, "zh-Hans")) h = "zh-CN";
    else if (!strcmp(h, "zh-Hant")) h = "zh-TW";
    snprintf(hl, (size_t)hcap, "%s", h);
    static const struct { const char *l, *g; } M[] = {
        { "es", "ES" }, { "en", "US" }, { "fr", "FR" }, { "de", "DE" }, { "it", "IT" },
        { "ja", "JP" }, { "ko", "KR" }, { "pl", "PL" }, { "ru", "RU" }, { "zh-CN", "US" },
        { "zh-TW", "HK" }, { "th", "TH" }, { "uk", "UA" },
    };
    const char *g = "US";
    for (unsigned i = 0; i < sizeof M / sizeof M[0]; i++) if (!strcmp(hl, M[i].l)) { g = M[i].g; break; }
    snprintf(gl, (size_t)gcap, "%s", g);
}
static char *yty_escape(const char *s)
{
    size_t n = strlen(s ? s : "");
    char *o = malloc(n * 6 + 1);
    if (!o) return 0;
    char *w = o;
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        if (*p == '"' || *p == '\\') { *w++ = '\\'; *w++ = (char)*p; }
        else if (*p < 0x20) { w += sprintf(w, "\\u%04x", *p); }
        else *w++ = (char)*p;
    }
    *w = 0;
    return o;
}
static int yty_post(const char *url, const char *body, size_t cap, mbuf *m)
{
    memset(m, 0, sizeof *m); m->max = cap;
    g_range = 0;
    g_body = body; g_body_len = strlen(body); g_ctype = "application/json"; g_auth = 0;
    int st = http_req("POST", url, 1, sink_mem, m, NULL, NULL, 0);
    g_body = 0; g_body_len = 0; g_ctype = 0;
    if (st < 200 || st >= 300) {
        logf_("yt: HTTP %d en %s", st, url);
        free(m->p); m->p = 0; m->n = m->cap = 0;
        return -1;
    }
    if (!m->p) { m->p = calloc(1, 1); }
    return m->p ? 0 : -1;
}
static int yty_ctx(char *o, size_t cap, const char *hl, const char *gl)
{
    return snprintf(o, cap,
        "\"context\":{\"client\":{\"clientName\":\"WEB_REMIX\",\"clientVersion\":\"%s\",\"hl\":\"%s\",\"gl\":\"%s\"}}",
        YTY_WEB_REMIX_VER, hl, gl) < (int)cap ? 0 : -1;
}

enum { YTY_HOME, YTY_SEARCH, YTY_ALBUM, YTY_PLAYLIST, YTY_ARTIST, YTY_PLAY };
static int yty_api(int kind, const char *lang, const char *arg, const char *out)
{
    char hl[16], gl[8], ctx[512];
    yty_lang(lang, hl, sizeof hl, gl, sizeof gl);
    if (yty_ctx(ctx, sizeof ctx, hl, gl)) return E_USAGE;
    char *body = 0;
    const char *url = "https://music.youtube.com/youtubei/v1/browse?prettyPrint=false";
    if (kind == YTY_HOME) {
        body = malloc(strlen(ctx) + 64);
        if (body) sprintf(body, "{%s,\"browseId\":\"FEmusic_home\"}", ctx);
    } else if (kind >= YTY_ALBUM && kind <= YTY_ARTIST) {
        int code = kind == YTY_ALBUM ? YTK_ALBUM : kind == YTY_PLAYLIST ? YTK_PLAYLIST : YTK_ARTIST;
        if (!yt_id_ok_prefix(code, arg)) return E_USAGE;
        body = malloc(strlen(ctx) + strlen(arg) + 64);
        if (body) sprintf(body, "{%s,\"browseId\":\"%s\"}", ctx, arg);
    }
    if (!body) return E_IO;
    mbuf m;
    int rc = E_NET;
    if (!yty_post(url, body, YTY_CAP, &m)) {
        FILE *fo = fopen(out, "wb");
        if (!fo) { free(m.p); free(body); return E_IO; }
        int w = 0;
        if (kind == YTY_HOME) w = yt_write_home(fo, m.p);
        else if (kind == YTY_ALBUM) w = yt_write_browse_album(fo, m.p, arg);
        else if (kind == YTY_PLAYLIST) w = yt_write_browse_playlist(fo, m.p, arg);
        else w = yt_write_browse_artist(fo, m.p, arg);
        if (fclose(fo)) w = -1;
        if (w < 0 && !(kind >= YTY_ALBUM && kind <= YTY_ARTIST)) unlink(out);
        /* an API-level "#err\tnot_found" file is a valid answer (the app shows the error) */
        rc = E_OK;
        free(m.p);
    }
    free(body);
    return rc;
}
static int yty_search(const char *type, const char *lang, const char *query, const char *out)
{
    int kind;
    if (!strcmp(type, "songs")) kind = YTK_SONG;
    else if (!strcmp(type, "albums")) kind = YTK_ALBUM;
    else if (!strcmp(type, "artists")) kind = YTK_ARTIST;
    else if (!strcmp(type, "playlists")) kind = YTK_PLAYLIST;
    else return E_USAGE;
    char hl[16], gl[8], ctx[512];
    yty_lang(lang, hl, sizeof hl, gl, sizeof gl);
    if (yty_ctx(ctx, sizeof ctx, hl, gl)) return E_USAGE;
    char *eq = yty_escape(query);
    if (!eq) return E_IO;
    size_t n = strlen(ctx) + strlen(eq) + 128;
    char *body = malloc(n);
    if (!body) { free(eq); return E_IO; }
    snprintf(body, n, "{%s,\"query\":\"%s\",\"params\":\"%s\"}", ctx, eq, YT_SEARCH_PARAMS[kind]);
    free(eq);
    const char *url = "https://music.youtube.com/youtubei/v1/search?prettyPrint=false";
    mbuf m;
    int rc = E_NET;
    if (!yty_post(url, body, YTY_CAP, &m)) {
        FILE *fo = fopen(out, "wb");
        if (!fo) { free(m.p); free(body); return E_IO; }
        yt_write_search(fo, m.p, kind);
        if (fclose(fo)) { unlink(out); rc = E_IO; } else rc = E_OK;
        free(m.p);
    }
    free(body);
    return rc;
}
static int yty_play(const char *lang, const char *vid, const char *out, const char *title, const char *artist, const char *album)
{
    if (!yt_valid_id(vid) || strlen(vid) > 20) return E_USAGE;
    char hl[16], gl[8];
    yty_lang(lang, hl, sizeof hl, gl, sizeof gl);
    mbuf m; memset(&m, 0, sizeof m);
    int got = 0, rc = E_NET;
    char url[4096], mime[96]; long long clen = 0;
    /* IOS_PRODUCER returns direct AAC .m4a URLs (itag 140) that are not capped at 1 MiB
     * and does not need a login/PoToken; IOS is the second try and ANDROID_VR the last. */
    for (int attempt = 0; attempt < 3 && !got; attempt++) {
        char client[384], *body;
        if (attempt == 0)
            snprintf(client, sizeof client,
                "\"client\":{\"clientName\":\"IOS_PRODUCER\",\"clientVersion\":\"0.147.945\",\"hl\":\"%s\",\"gl\":\"%s\","
                "\"osName\":\"iPhone\",\"osVersion\":\"18.3.2.22D82\",\"deviceMake\":\"Apple\",\"deviceModel\":\"iPhone16,2\"}",
                hl, gl);
        else if (attempt == 1)
            snprintf(client, sizeof client,
                "\"client\":{\"clientName\":\"IOS\",\"clientVersion\":\"20.10.4\",\"hl\":\"%s\",\"gl\":\"%s\","
                "\"osName\":\"iPhone\",\"osVersion\":\"18.3.2.22D82\",\"deviceMake\":\"Apple\",\"deviceModel\":\"iPhone16,2\"}",
                hl, gl);
        else
            snprintf(client, sizeof client,
                "\"client\":{\"clientName\":\"ANDROID_VR\",\"clientVersion\":\"%s\",\"hl\":\"%s\",\"gl\":\"%s\","
                "\"androidSdkVersion\":32,\"osName\":\"Android\",\"osVersion\":\"12\",\"deviceMake\":\"Oculus\",\"deviceModel\":\"Quest 3\"}",
                YTY_ANDROID_VR_VER, hl, gl);
        size_t n = strlen(client) + strlen(vid) + 160;
        body = malloc(n);
        if (!body) return E_IO;
        snprintf(body, n, "{\"context\":{%s},\"videoId\":\"%s\",\"contentCheckOk\":true,\"racyCheckOk\":true}", client, vid);
        if (!yty_post("https://www.youtube.com/youtubei/v1/player?prettyPrint=false", body, YTY_PLAYER_CAP, &m)) {
            if (yt_pick_audio_url(m.p, url, sizeof url, mime, sizeof mime, &clen) == 0) got = 1;
            free(m.p); m.p = 0;
        }
        free(body);
    }
    if (!got) {
        logf_("yt: sin audio AAC para %s", vid);
        return E_NONE;
    }
    snprintf(yty_tmp1, sizeof yty_tmp1, "%s.m4a.part", out);
    snprintf(yty_tmp2, sizeof yty_tmp2, "%s.aac.part", out);
    unlink(yty_tmp1); unlink(yty_tmp2);
    signal(SIGTERM, yty_cleanup_sig); signal(SIGINT, yty_cleanup_sig); signal(SIGALRM, yty_cleanup_sig);
    alarm(240);
    FILE *df = fopen(yty_tmp1, "wb");
    if (!df) rc = E_IO;
    else {
        /* googlevideo rejects a Range that covers the whole file or is open ended: fetch in
         * bounded 1 MiB chunks (bytes=N-M), appending to the same .m4a.part */
        const long long chunk = 1024 * 1024;
        long long off = 0, total = clen > 0 ? clen : 0;
        int ok = 1, done = 0;
        g_idle = 1;
        while (!done && (total <= 0 || off < total)) {
            long long end = off + chunk - 1;
            if (total > 0 && end >= total) end = total - 1;
            http_info info; memset(&info, 0, sizeof info);
            struct yty_sink ys = { df, &info, off, 0, 0, total, 0 };
            g_range = off; g_range_to = end; g_range_forced = 1;
            int st = http_req("GET", url, 1, yty_sink_fn, &ys, &info, NULL, 0);
            g_range_forced = 0; g_range = 0; g_range_to = -1;
            if (st == 206) {
                if (ys.got <= 0 || ys.err) { ok = 0; break; }
                off += ys.got;
                long long asked = end - (off - ys.got) + 1;
                if (ys.got < asked) done = 1;              /* short chunk: end of file */
            } else if (st == 200 && off == 0) {
                off = ys.got; total = off; done = 1;      /* server ignored Range: full body */
            } else if (st == 416 && off > 0) {
                done = 1;
            } else {
                logf_("yt: descarga fallida (HTTP %d, %lld bytes)", st, off + ys.got);
                ok = 0; break;
            }
        }
        g_idle = 0;
        int cerr = fclose(df);
        if (!ok || cerr || off <= 0) {
            rc = E_NET;
        } else {
            fprintf(stderr, "progress %lld %lld\n", off, off);
            if (yt_remux_m4a_adts(yty_tmp1, yty_tmp2, title, artist, album) != 0) {
                logf_("yt: fallo al convertir M4A de %s a ADTS", vid);
                rc = E_IO;
            } else {
                unlink(yty_tmp1);
                if (rename(yty_tmp2, out)) { logf_("yt: rename: %s", strerror(errno)); rc = E_IO; }
                else { rc = E_OK; printf("%s\t%lld\n", out, off); }
            }
        }
    }
    alarm(0);
    unlink(yty_tmp1); unlink(yty_tmp2);
    yty_tmp1[0] = yty_tmp2[0] = 0;
    signal(SIGTERM, SIG_DFL); signal(SIGINT, SIG_DFL); signal(SIGALRM, SIG_DFL);
    return rc;
}
static int cmd_yt(int argc, char **argv)
{
    if (argc < 1) return E_USAGE;
    const char *c = argv[0];
    alarm(45);
    if (!strcmp(c, "search")) {
        if (argc < 5) return E_USAGE;
        return yty_search(argv[1], argv[2], argv[3], argv[4]);
    }
    if (!strcmp(c, "home")) {
        if (argc < 3) return E_USAGE;
        return yty_api(YTY_HOME, argv[1], 0, argv[2]);
    }
    if (!strcmp(c, "album")) {
        if (argc < 4) return E_USAGE;
        return yty_api(YTY_ALBUM, argv[1], argv[2], argv[3]);
    }
    if (!strcmp(c, "playlist")) {
        if (argc < 4) return E_USAGE;
        return yty_api(YTY_PLAYLIST, argv[1], argv[2], argv[3]);
    }
    if (!strcmp(c, "artist")) {
        if (argc < 4) return E_USAGE;
        return yty_api(YTY_ARTIST, argv[1], argv[2], argv[3]);
    }
    if (!strcmp(c, "play")) {
        if (argc < 4) return E_USAGE;
        alarm(240);
        return yty_play(argv[1], argv[2], argv[3], argc > 4 ? argv[4] : "", argc > 5 ? argv[5] : "", argc > 6 ? argv[6] : "");
    }
    return E_USAGE;
}
