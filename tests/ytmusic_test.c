/* ytmusic_test.c - PC tests of the Online Music app's pure parts (src/ytmusic_core.inc.c):
 * TSV protocol (items, home sections, detail header, #err codes), URL normalisation and
 * encoding, stream URL with metadata, the provider's folders and cache paths, the service
 * texts of a package (service.ini), config (direct / relay modes), durations and the small
 * thumbnail cache. ASan/UBSan.  Run: bash tests/ytmusic_test.sh [apps/ytmusic/service.ini] */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ytmusic_core.inc.c"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void t_urls(void)
{
    char o[240];
    CHECK(!ym_url_norm("192.168.1.20:8765", o, sizeof o) && !strcmp(o, "http://192.168.1.20:8765"), "adds scheme: %s", o);
    CHECK(!ym_url_norm("  http://192.168.1.20:8765/  ", o, sizeof o) && !strcmp(o, "http://192.168.1.20:8765"), "trims slash: %s", o);
    CHECK(!ym_url_norm("https://relay.example:8765//", o, sizeof o) && !strcmp(o, "https://relay.example:8765"), "https kept: %s", o);
    CHECK(!ym_url_norm("", o, sizeof o) && !o[0], "empty ok");
    CHECK(ym_url_norm("http://a b", o, sizeof o) == -1, "space refused");
    CHECK(ym_url_norm("http://", o, sizeof o) == -1, "scheme only refused");
    CHECK(ym_url_norm("http://x", o, 4) == -1, "short buffer refused");
    char e[200];
    CHECK(!ym_urlenc("Daft Punk & Pharrell / é", e, sizeof e) && !strcmp(e, "Daft%20Punk%20%26%20Pharrell%20%2F%20%C3%A9"), "urlenc: %s", e);
    CHECK(ym_urlenc("0123456789abcdef", e, 5) == -1 && !e[0], "urlenc truncation refused");
    CHECK(!ym_urlenc("A-z_0.9~", e, sizeof e) && !strcmp(e, "A-z_0.9~"), "unreserved kept: %s", e);
    /* the relay's answer to /ping: "<name> <version>", whatever the relay program is called */
    CHECK(ym_ping_ok("hibytube 1\n") && ym_ping_ok("hibytube 1") && ym_ping_ok("my-relay_2 12\r\n"), "ping accepted");
    CHECK(!ym_ping_ok("") && !ym_ping_ok(0) && !ym_ping_ok("hibytube") && !ym_ping_ok("hibytube \n") && !ym_ping_ok(" 1"), "ping: name and version needed");
    CHECK(!ym_ping_ok("<html><body>login</body></html>") && !ym_ping_ok("OK") && !ym_ping_ok("pong 1 extra") && !ym_ping_ok("Relay 1"), "ping: not a relay");
    CHECK(!ym_ping_ok("relay 12345") && !ym_ping_ok("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa 1") && !ym_ping_ok("relay 1\n#err\tbackend\n"), "ping: limits");
}

static void t_items(void)
{
    struct ym_item it;
    char l1[] = "song\tdQw4w9WgXcQ\tGet Lucky\tDaft Punk\t248\thttps://img/x.jpg\tRandom Access Memories";
    CHECK(ym_parse_item_line(l1, &it) == 1 && it.kind == YMK_SONG && !strcmp(it.id, "dQw4w9WgXcQ") && !strcmp(it.title, "Get Lucky") &&
          !strcmp(it.artist, "Daft Punk") && it.dur == 248 && !strcmp(it.extra, "Random Access Memories"), "song line");
    char l2[] = "album\tMPREb_123\tAlbum\tArtist\t0\thttps://img/a.jpg\t2024\textra ignored";
    CHECK(ym_parse_item_line(l2, &it) == 1 && it.kind == YMK_ALBUM && !strcmp(it.id, "MPREb_123") && it.dur == 0 && !strcmp(it.thumb, "https://img/a.jpg") && !strcmp(it.extra, "2024"), "album fields: thumb %s", it.thumb);
    char l3[] = "playlist\tVLPL_x\tList\tOwner\t0\t\t25";
    CHECK(ym_parse_item_line(l3, &it) == 1 && it.kind == YMK_PLAYLIST && !strcmp(it.extra, "25"), "playlist");
    char l4[] = "artist\tUC_foo\tName\t3M subscribers\t0\t\t";
    CHECK(ym_parse_item_line(l4, &it) == 1 && it.kind == YMK_ARTIST && !strcmp(it.artist, "3M subscribers"), "artist");
    char bad1[] = "video\tid\ttitle\ta\t0\t\t"; CHECK(ym_parse_item_line(bad1, &it) == 0, "unknown kind skipped");
    char bad2[] = "song\t../etc\tTitle\ta\t1\t\t"; CHECK(ym_parse_item_line(bad2, &it) == 0, "path traversal id skipped");
    char bad3[] = "song\tid\t\tartist\t1\t\t"; CHECK(ym_parse_item_line(bad3, &it) == 0, "empty title skipped");
    char bad4[] = "song"; CHECK(ym_parse_item_line(bad4, &it) == 0, "short line skipped");
    char clean[] = "song\tid\t Title \t Artist\r\t42\t https://t/a \t Album ";
    CHECK(ym_parse_item_line(clean, &it) == 1 && !strcmp(it.title, "Title") && !strcmp(it.artist, "Artist") &&
          it.dur == 42 && !strcmp(it.thumb, "https://t/a") && !strcmp(it.extra, "Album"), "clean fields: '%s' '%s' '%s'", it.title, it.artist, it.extra);
    /* long UTF-8 title is cut on a code point boundary */
    char longt[512]; strcpy(longt, "song\tid\t");
    for (int i = 0; i < 60; i++) strcat(longt, "é");
    strcat(longt, "\ta\t1\t\tx");
    CHECK(ym_parse_item_line(longt, &it) == 1 && strlen(it.title) <= YM_ITEM_TITLE - 1, "long title truncated");
    size_t tl = strlen(it.title); bool ok = 1; for (size_t i = 0; i < tl; i++) { unsigned char c = (unsigned char)it.title[i]; if ((c & 0xC0) == 0x80 && (i == 0 || ((unsigned char)it.title[i - 1] & 0xC0) != 0xC0)) ok = 0; }
    CHECK(ok, "valid UTF-8 after truncation");
    CHECK(!ym_valid_id("") && !ym_valid_id("a/b") && !ym_valid_id("a.b") && ym_valid_id("dQw4w9WgXcQ") && ym_valid_id("MPREb_QtqX-td2xZMR"), "ids");
    CHECK(ym_kind_code("song") == YMK_SONG && ym_kind_code("playlist") == YMK_PLAYLIST && ym_kind_code("x") == YMK_UNKNOWN, "kinds");
    char d[16];
    ym_fmt_dur(d, sizeof d, 248); CHECK(!strcmp(d, "4:08"), "dur %s", d);
    ym_fmt_dur(d, sizeof d, 3725); CHECK(!strcmp(d, "1:02:05"), "dur hour %s", d);
    ym_fmt_dur(d, sizeof d, 0); CHECK(!d[0], "dur 0");
}

static void t_lists(void)
{
    char body[] =
        "#S\tFirst shelf\n"
        "song\tid1\tOne\tA\t200\t\tAlb\n"
        "album\tid2\tTwo\tB\t0\t\t2020\n"
        "bogus\tx\ty\tz\t0\t\t\n"
        "#S\tEmpty shelf\n"
        "#S\tSecond\n"
        "artist\tUC_a\tArtist\t1M\t0\t\t\n"
        "song\tbad/id\tBad\tA\t1\t\t\n"
        "song\tid3\tThree\tC\t30\t\thttps://t\tAlb3\n";
    struct ym_home *h = ym_home_new();
    CHECK(ym_parse_home_tsv(body, h) == 0, "home parse");
    CHECK(h->nsec == 2, "empty shelf removed (%d)", h->nsec);
    CHECK(!strcmp(h->sec[0].title, "First shelf") && h->sec[0].items.n == 2, "sec0 %s n=%d", h->sec[0].title, h->sec[0].items.n);
    CHECK(!strcmp(h->sec[1].title, "Second") && h->sec[1].items.n == 2, "sec1 n=%d", h->sec[1].items.n);
    CHECK(!strcmp(h->sec[1].items.it[0].id, "UC_a") && !strcmp(h->sec[1].items.it[1].title, "Three"), "items");
    ym_home_free(h);

    struct ym_list l = { 0 };
    char err[] = "#err\tno_auth\n";
    CHECK(ym_parse_items_tsv(err, &l) == YM_ERR_NOAUTH && l.n == 0, "no_auth error");
    char err2[] = "#err\tnot_found\n"; struct ym_list l2 = { 0 };
    CHECK(ym_parse_items_tsv(err2, &l2) == YM_ERR_NOTFOUND, "not_found error");
    char many[16384] = ""; for (int i = 0; i < 260; i++) { char x[96]; snprintf(x, sizeof x, "song\ts%d\tTitle %d\tArtist\t10\t\t\n", i, i); strcat(many, x); }
    struct ym_list l3 = { 0 };
    CHECK(ym_parse_items_tsv(many, &l3) == 0 && l3.n == 200, "items capped at 200 (%d)", l3.n);
    ym_list_free(&l3);

    struct ym_detail d; memset(&d, 0, sizeof d);
    char det[] =
        "#T\talbum\tMPREb_1\tAlbum Title\tArtist Name\t2013\thttps://c/1.jpg\n"
        "song\tt1\tTrack 1\tArtist Name\t100\t\t\n"
        "song\tt2\tTrack 2\tArtist Name\t120\t\t\n";
    CHECK(ym_parse_detail_tsv(det, &d) == 0 && d.hdr.kind == YMK_ALBUM && !strcmp(d.hdr.title, "Album Title") &&
          !strcmp(d.hdr.artist, "Artist Name") && !strcmp(d.hdr.extra, "2013") && !strcmp(d.hdr.thumb, "https://c/1.jpg") &&
          d.items.n == 2 && !strcmp(d.items.it[1].id, "t2"), "detail");
    ym_list_free(&d.items); memset(&d, 0, sizeof d);
    char det2[] = "#T\tsong\tx\tT\ta\t\t\n";
    CHECK(ym_parse_detail_tsv(det2, &d) == YM_ERR_BACKEND, "wrong header kind");
    char det3[] = "song\tt\tT\ta\t1\t\t\n";
    CHECK(ym_parse_detail_tsv(det3, &d) == YM_ERR_BACKEND, "missing header");
    char det4[] = "#err\tbackend\n";
    CHECK(ym_parse_detail_tsv(det4, &d) == YM_ERR_BACKEND, "detail error");
}

static void t_conf_paths(void)
{
    struct ym_conf c;
    ym_conf_default(&c);
    CHECK(c.mode == -1 && c.cache_mb == 300, "default mode unset");
    ym_conf_parse(&c, "url=192.168.1.50:8765/\ncache_mb=512\nmode=relay\n");
    CHECK(!strcmp(c.url, "http://192.168.1.50:8765") && c.cache_mb == 512 && c.mode == 1, "conf parse %s %d mode %d", c.url, c.cache_mb, c.mode);
    ym_conf_parse(&c, "mode=direct\n");
    CHECK(c.mode == 0, "mode direct");
    ym_conf_parse(&c, "mode=0\n");
    CHECK(c.mode == 0, "legacy numeric mode becomes direct");
    ym_conf_parse(&c, "mode=1\n");
    CHECK(c.mode == 0, "legacy local mode becomes direct");
    char wbuf[128]; FILE *wf = tmpfile(); ym_conf_write(&c, wf); rewind(wf); size_t wn = fread(wbuf, 1, sizeof wbuf - 1, wf); wbuf[wn] = 0; fclose(wf);
    CHECK(strstr(wbuf, "mode=direct\n") != 0, "conf write mode: %s", wbuf);
    ym_conf_parse(&c, "mode=relay\n"); ym_conf_default(&c); c.mode = 1;
    wf = tmpfile(); ym_conf_write(&c, wf); rewind(wf); wn = fread(wbuf, 1, sizeof wbuf - 1, wf); wbuf[wn] = 0; fclose(wf);
    CHECK(strstr(wbuf, "mode=relay\n") != 0, "conf write relay: %s", wbuf);
    ym_conf_parse(&c, "url=http://x\nmode=0\n");
    ym_conf_parse(&c, "url=http://x\ncache_mb=2\n");
    CHECK(c.cache_mb == 64, "cache clamp low %d", c.cache_mb);
    ym_conf_parse(&c, "url=http://x\ncache_mb=99999\n");
    CHECK(c.cache_mb == 2048, "cache clamp high %d", c.cache_mb);
    ym_conf_parse(&c, "url=http://a b\n");
    CHECK(!c.url[0] && c.cache_mb == 300, "bad url ignored");
    char buf[256]; FILE *f = fopen("/tmp/ym_conf_test", "w");
    fprintf(f, "url=%s\ncache_mb=%d\n", "http://10.0.0.2:8765", 400); fclose(f);
    f = fopen("/tmp/ym_conf_test", "r"); size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; fclose(f);
    ym_conf_parse(&c, buf);
    CHECK(!strcmp(c.url, "http://10.0.0.2:8765") && c.cache_mb == 400, "roundtrip");
    /* every path hangs from the provider package's id: nothing is fixed in the shell */
    ym_prov_paths(&ym_prov, "org.byos.onlinemusic.yt");
    CHECK(!strcmp(YM_DATA, "/usr/data/hibymod/appdata/org.byos.onlinemusic.yt"), "data dir %s", YM_DATA);
    CHECK(!strcmp(YM_TMP, "/usr/data/hibymod/appdata/org.byos.onlinemusic.yt/tmp"), "tmp dir %s", YM_TMP);
    CHECK(!strcmp(YM_CACHE, "/usr/data/mnt/sd_0/ByOS/cache/org.byos.onlinemusic.yt"), "cache dir %s", YM_CACHE);
    CHECK(!strcmp(YM_AUDIO, "/usr/data/mnt/sd_0/ByOS/cache/org.byos.onlinemusic.yt/audio"), "audio dir %s", YM_AUDIO);
    {   /* the longest id the installer accepts (48) still fits */
        struct ym_prov lp; memset(&lp, 0, sizeof lp);
        char id48[49]; memset(id48, 'a', 48); id48[48] = 0;
        ym_prov_paths(&lp, id48);
        CHECK(strlen(lp.id) == 48 && strlen(lp.big) == strlen("/usr/data/mnt/sd_0/ByOS/cache/") + 48 + 4 && strlen(lp.tmp) == strlen("/usr/data/hibymod/appdata/") + 48 + 4, "long id paths");
    }
    char p[340], want[340];
    ym_track_path("abc_DEF-123", p, sizeof p); snprintf(want, sizeof want, "%s/abc_DEF-123/track.m4a", YM_AUDIO);
    CHECK(!strcmp(p, want), "track path %s", p);
    ym_track_path_for("abc_DEF-123", 0, p, sizeof p); snprintf(want, sizeof want, "%s/abc_DEF-123/track.aac", YM_AUDIO);
    CHECK(!strcmp(p, want), "direct track path %s", p);
    ym_track_path_for("abc_DEF-123", 1, p, sizeof p); snprintf(want, sizeof want, "%s/abc_DEF-123/track.m4a", YM_AUDIO);
    CHECK(!strcmp(p, want), "relay track path %s", p);
    ym_cover_path("abc_DEF-123", p, sizeof p); snprintf(want, sizeof want, "%s/abc_DEF-123/cover.jpg", YM_AUDIO);
    CHECK(!strcmp(p, want), "cover path %s", p);
    ym_track_path("../x", p, sizeof p);
    CHECK(!p[0], "unsafe id path refused");
    ym_track_path_for("../x", 0, p, sizeof p);
    CHECK(!p[0], "unsafe direct id path refused");
    char th[300]; ym_thumb_path("https://img/1.jpg", 0, th, sizeof th);
    CHECK(strstr(th, YM_THUMBS) == th && th[strlen(YM_THUMBS)] == '/' && strlen(th) > strlen(YM_THUMBS) + 5, "thumb path %s", th);
    char th2[300]; ym_thumb_path("https://img/1.jpg", 0, th2, sizeof th2);
    CHECK(!strcmp(th, th2), "thumb path deterministic");
    char thb[300]; ym_thumb_path("https://img/1.jpg", 1, thb, sizeof thb);
    CHECK(strstr(thb, YM_BIGDIR) == thb && thb[strlen(YM_BIGDIR)] == '/', "big path %s", thb);

    struct ym_item it; memset(&it, 0, sizeof it);
    it.kind = YMK_SONG; strcpy(it.id, "dQw4w9WgXcQ"); strcpy(it.title, "A & B / C"); strcpy(it.artist, "Daft Punk"); strcpy(it.extra, "Album Name");
    char u[900];
    CHECK(!ym_stream_url("http://relay:8765", &it, u, sizeof u) &&
          !strcmp(u, "http://relay:8765/stream/dQw4w9WgXcQ.m4a?title=A%20%26%20B%20%2F%20C&artist=Daft%20Punk&album=Album%20Name"), "stream url %s", u);
    it.id[0] = 0;
    CHECK(ym_stream_url("http://relay:8765", &it, u, sizeof u) == -1, "stream needs id");
}

static void t_thumb_cache(void)
{
    ym_thumb_clear();
    uint16_t *a = malloc(96 * 96 * 2), *b = malloc(96 * 96 * 2);
    memset(a, 1, 96 * 96 * 2); memset(b, 2, 96 * 96 * 2);
    ym_thumb_put("https://x/a", 0, a);
    CHECK(ym_thumb_get("https://x/a", 0) == a, "cache hit");
    CHECK(ym_thumb_get("https://x/a", 1) == 0, "big separate");
    ym_thumb_put("https://x/a", 0, b);              /* replaces, frees old */
    CHECK(ym_thumb_get("https://x/a", 0) == b, "cache replace");
    for (int i = 0; i < YM_TCACHE_N + 4; i++) {
        uint16_t *p = malloc(96 * 96 * 2); memset(p, 0, 96 * 96 * 2);
        char u[32]; snprintf(u, sizeof u, "https://x/%d", i);
        ym_thumb_put(u, 0, p);
    }
    CHECK(ym_thumb_get("https://x/a", 0) == 0, "LRU evicted old");
    ym_thumb_clear();
    CHECK(ym_thumb_get("https://x/0", 0) == 0, "cleared");
}

/* the service's texts come from the package (service.ini), never from the shell */
static void t_service(const char *pkg_ini)
{
    char *t[YS_N] = { 0 };
    const char *ini =
        "\xEF\xBB\xBF# comment\r\n"
        "orphan=ignored\n"
        "[es]\r\n"
        "source = Servicio \r\n"
        "help=Ayuda en espa\xC3\xB1ol\n"
        "notice=Aviso\n"
        "[en]\n"
        "source=Service\n"
        "help=English help\n"
        "relay=Relay card\n"
        "unknown=x\n"
        "[de]\n"
        "source=Dienst\n"
        "notice=Hinweis mit = Zeichen\n";
    ym_svc_parse(ini, "de", t);
    CHECK(t[YS_SOURCE] && !strcmp(t[YS_SOURCE], "Dienst"), "own language first: %s", t[YS_SOURCE]);
    CHECK(t[YS_NOTICE] && !strcmp(t[YS_NOTICE], "Hinweis mit = Zeichen"), "value keeps '=': %s", t[YS_NOTICE]);
    CHECK(t[YS_HELP] && !strcmp(t[YS_HELP], "English help"), "missing key falls back to [en]: %s", t[YS_HELP]);
    CHECK(t[YS_RELAY] && !strcmp(t[YS_RELAY], "Relay card"), "relay from [en]");
    ym_svc_parse(ini, "es", t);
    CHECK(t[YS_SOURCE] && !strcmp(t[YS_SOURCE], "Servicio"), "trimmed value, CRLF: [%s]", t[YS_SOURCE]);
    CHECK(t[YS_HELP] && !strcmp(t[YS_HELP], "Ayuda en espa\xC3\xB1ol"), "UTF-8 kept");
    ym_svc_parse(ini, "ja", t);
    CHECK(t[YS_SOURCE] && !strcmp(t[YS_SOURCE], "Service") && t[YS_NOTICE] && !strcmp(t[YS_NOTICE], "Aviso"), "unknown language: [en], then the first section that has the key");
    ym_svc_parse("[fr]\nsource=Un\n[it]\nsource=Due\n", "ja", t);
    CHECK(t[YS_SOURCE] && !strcmp(t[YS_SOURCE], "Un") && !t[YS_HELP], "no [en]: first section; missing key stays empty");
    ym_svc_parse("", "en", t);
    CHECK(!t[YS_SOURCE] && !t[YS_HELP] && !t[YS_NOTICE] && !t[YS_RELAY], "empty file");
    ym_svc_parse(0, "en", t);
    CHECK(!t[YS_SOURCE], "no file");
    {   /* a value longer than the cap is cut on a character boundary, never overflows */
        size_t n = YM_SVC_MAX + 500; char *big = malloc(n + 32);
        strcpy(big, "[en]\nhelp=");
        size_t o = strlen(big);
        for (size_t i = 0; i + 1 < n; i += 2) { big[o + i] = '\xC3'; big[o + i + 1] = '\xB1'; }
        big[o + n] = 0;
        ym_svc_parse(big, "en", t);
        CHECK(t[YS_HELP] && strlen(t[YS_HELP]) <= YM_SVC_MAX && strlen(t[YS_HELP]) % 2 == 0, "long value capped at %zu", t[YS_HELP] ? strlen(t[YS_HELP]) : 0);
        free(big);
    }
    /* ym_svc: the package's text, or the interface's fallback */
    ym_svc_free(ym_prov.txt);
    CHECK(!strcmp(ym_svc(YS_SOURCE, "fallback"), "fallback") && !strcmp(ym_svc(YS_HELP, ""), ""), "fallback without a provider");
    ym_svc_parse("[en]\nsource=Svc\n", "en", ym_prov.txt);
    CHECK(!strcmp(ym_svc(YS_SOURCE, "fallback"), "Svc") && !strcmp(ym_svc(YS_NOTICE, "none"), "none") && !strcmp(ym_svc(99, "none"), "none"), "ym_svc");
    ym_svc_free(ym_prov.txt);
    ym_svc_free(t);

    /* the real package: the 4 texts in each of the 13 languages, each from its own section */
    if (pkg_ini) {
        static const char *const LC[13] = { "es", "en", "fr", "de", "it", "ja", "ko", "pl", "ru", "zh-Hans", "th", "zh-Hant", "uk" };
        FILE *f = fopen(pkg_ini, "rb");
        CHECK(f != 0, "cannot open %s", pkg_ini);
        if (f) {
            static char buf[96 * 1024]; size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; fclose(f);
            CHECK(n > 1000 && n < sizeof buf - 1, "service.ini size %zu (the shell reads at most 96 KB)", n);
            char *en[YS_N] = { 0 };
            ym_svc_parse(buf, "en", en);
            for (int l = 0; l < 13; l++) {
                char sec[24]; snprintf(sec, sizeof sec, "\n[%s]\n", LC[l]);
                CHECK(strstr(buf, sec) != 0, "service.ini has no section [%s]", LC[l]);
                ym_svc_parse(buf, LC[l], t);
                for (int k = 0; k < YS_N; k++) {
                    CHECK(t[k] && t[k][0], "service.ini [%s] %s missing", LC[l], YM_SVC_KEYS[k]);
                    if (k != YS_SOURCE && l != 1 && t[k] && en[k]) CHECK(strcmp(t[k], en[k]) != 0, "service.ini [%s] %s is the English text", LC[l], YM_SVC_KEYS[k]);
                    if (t[k]) CHECK((int)strlen(t[k]) < YM_SVC_MAX, "service.ini [%s] %s too long", LC[l], YM_SVC_KEYS[k]);
                }
            }
            ym_svc_free(en); ym_svc_free(t);
        }
    }
}

int main(int argc, char **argv)
{
    t_urls(); t_items(); t_lists(); t_conf_paths(); t_thumb_cache();
    t_service(argc > 1 ? argv[1] : 0);
    printf("ytmusic_test: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
