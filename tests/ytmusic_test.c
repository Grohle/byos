/* ytmusic_test.c - PC tests of the YouTube Music app's pure parts (src/ytmusic_core.inc.c):
 * relay TSV protocol (items, home sections, detail header, #err codes), URL normalisation and
 * encoding, stream URL with metadata, cache paths, config, durations and the small thumbnail
 * cache. ASan/UBSan.  Run: bash tests/ytmusic_test.sh */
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
    ym_conf_parse(&c, "url=192.168.1.50:8765/\ncache_mb=512\nmode=1\n");
    CHECK(!strcmp(c.url, "http://192.168.1.50:8765") && c.cache_mb == 512 && c.mode == 1, "conf parse %s %d mode %d", c.url, c.cache_mb, c.mode);
    ym_conf_parse(&c, "mode=0\n");
    CHECK(c.mode == 0, "mode relay");
    char wbuf[128]; FILE *wf = tmpfile(); ym_conf_write(&c, wf); rewind(wf); size_t wn = fread(wbuf, 1, sizeof wbuf - 1, wf); wbuf[wn] = 0; fclose(wf);
    CHECK(strstr(wbuf, "mode=0\n") != 0, "conf write mode: %s", wbuf);
    {
        char t[96], a[96], al[64];
        ym_local_defaults("/usr/data/mnt/sd_0/Music/YouTube/Daft Punk/Random Access Memories/07 - Get Lucky.m4a", t, sizeof t, a, sizeof a, al, sizeof al);
        CHECK(!strcmp(t, "Get Lucky") && !strcmp(a, "Daft Punk") && !strcmp(al, "Random Access Memories"), "local defaults 3 dirs: '%s' '%s' '%s'", t, a, al);
        ym_local_defaults("/usr/data/mnt/sd_0/Music/YouTube/04. One More Time.flac", t, sizeof t, a, sizeof a, al, sizeof al);
        CHECK(!strcmp(t, "One More Time") && !strcmp(a, "") && !strcmp(al, ""), "local defaults flat: '%s' '%s'", t, al);
        struct ym_local x; memset(&x, 0, sizeof x); strcpy(x.title, "Get Lucky"); strcpy(x.artist, "Daft Punk"); strcpy(x.album, "RAM");
        CHECK(ym_local_match(&x, "daft") && ym_local_match(&x, "GET") && ym_local_match(&x, "") && !ym_local_match(&x, "queen"), "local match");
        struct ym_local_list L; memset(&L, 0, sizeof L); for (int i = 0; i < 400; i++) ym_local_add(&L, &x);
        CHECK(L.n == YM_LOCAL_CAP, "local cap %d", L.n); free(L.it);
    }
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
    char p[340];
    ym_track_path("abc_DEF-123", p, sizeof p);
    CHECK(!strcmp(p, YM_AUDIO "/abc_DEF-123/track.m4a"), "track path %s", p);
    ym_cover_path("abc_DEF-123", p, sizeof p);
    CHECK(!strcmp(p, YM_AUDIO "/abc_DEF-123/cover.jpg"), "cover path %s", p);
    ym_track_path("../x", p, sizeof p);
    CHECK(!p[0], "unsafe id path refused");
    char th[300]; ym_thumb_path("https://img/1.jpg", 0, th, sizeof th);
    CHECK(strstr(th, YM_THUMBS "/") == th && strlen(th) > strlen(YM_THUMBS) + 5, "thumb path %s", th);
    char th2[300]; ym_thumb_path("https://img/1.jpg", 0, th2, sizeof th2);
    CHECK(!strcmp(th, th2), "thumb path deterministic");
    char thb[300]; ym_thumb_path("https://img/1.jpg", 1, thb, sizeof thb);
    CHECK(strstr(thb, YM_BIGDIR "/") == thb, "big path %s", thb);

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

int main(void)
{
    t_urls(); t_items(); t_lists(); t_conf_paths(); t_thumb_cache();
    printf("ytmusic_test: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
