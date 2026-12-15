/* podcast_test.c - Podcasts app, pure logic (src/podcast_core.inc.c) on the PC:
 *   - feeds: RSS 2.0 with iTunes / Media RSS / CDATA / entities / comments / DOCTYPE, Atom with
 *     enclosure links, not-a-feed, a truncated feed, a feed of 5000 episodes written oldest first
 *     (only the newest PD_MAXEP kept, sorted newest first; memory does not grow with the file)
 *   - dates (RFC 822 with offsets and zone names, ISO 8601) and durations
 *   - fyyd.de and gpodder.net answers, URL normalisation
 *   - OPML import (nested folders, bad entries) and export round trip
 *   - subscriptions, episode index and episode state stores (save, load, prune)
 *   - file names on the card and the streaming lead
 *   bash tests/podcast_test.sh */
#define _GNU_SOURCE
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>
#include "freemusic_core.inc.c"
#include "podcast_core.inc.c"

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static const char *S = "tests/podcast_samples";
static char *slurp(const char *name)
{
    char p[300]; snprintf(p, sizeof p, "%s/%s", S, name);
    FILE *f = fopen(p, "rb"); if (!f) { printf("missing %s\n", p); exit(2); }
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
    char *b = malloc(n + 1); if (fread(b, 1, n, f) != (size_t)n) exit(2); b[n] = 0; fclose(f);
    return b;
}
static int parse_sample(const char *name, const char *url, struct pd_feed *f, struct pd_ep *e, int max)
{
    char p[300]; snprintf(p, sizeof p, "%s/%s", S, name);
    return pd_feed_parse_path(p, url, f, e, max);
}
/* a generated feed: n items, oldest first, ~1.2 KB of show notes each */
struct gen { int n, i, phase; char buf[4096]; int len, off; };
static int gen_rd(void *h, char *b, int cap)
{
    struct gen *g = h; int out = 0;
    while (out < cap) {
        if (g->off >= g->len) {
            if (g->phase == 2) return out;
            g->off = 0;
            if (g->phase == 0) { g->len = snprintf(g->buf, sizeof g->buf, "<?xml version=\"1.0\"?><rss><channel><title>Big</title>"); g->phase = 1; }
            else if (g->phase == 1 && g->i < g->n) {
                int d = g->i; char notes[1300]; memset(notes, 'x', sizeof notes - 1); notes[sizeof notes - 1] = 0;
                g->len = snprintf(g->buf, sizeof g->buf, "<item><title>Ep %d</title><guid>g%d</guid><pubDate>%s, %02d %s %d 10:00:00 GMT</pubDate>"
                                  "<description><![CDATA[<p>%s</p>]]></description><enclosure url=\"https://big.example/%d.mp3\" length=\"%d\" type=\"audio/mpeg\"/></item>",
                                  d, d, "Mon", 1 + d % 28, (const char *[]){ "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" }[(d / 28) % 12], 2000 + d / 336, notes, d, 1000 + d);
                g->i++;
            } else { g->len = snprintf(g->buf, sizeof g->buf, "</channel></rss>"); g->phase = 2; }
        }
        int k = g->len - g->off; if (k > cap - out) k = cap - out;
        memcpy(b + out, g->buf + g->off, k); g->off += k; out += k;
    }
    return out;
}
static int nop_n; static char nop_u[8][PD_URL], nop_t[8][128];
static void on_outline(void *u, const char *url, const char *title) { (void)u; if (nop_n < 8) { snprintf(nop_u[nop_n], PD_URL, "%s", url); snprintf(nop_t[nop_n], 128, "%s", title); } nop_n++; }
static long rss_kb(void) { struct rusage r; getrusage(RUSAGE_SELF, &r); return r.ru_maxrss; }

int main(void)
{
    setvbuf(stdout, 0, _IONBF, 0);
    static struct pd_ep E[PD_MAXEP]; struct pd_feed F;
    /* ---- RSS with iTunes */
    int n = parse_sample("rss_itunes.xml", "https://example.org/feed.xml", &F, E, PD_MAXEP);
    CHECK(n == 3, "rss episodes %d (want 3: video and text-only items are not episodes)", n);
    CHECK(F.items == 5, "items seen %d", F.items);
    CHECK(!strcmp(F.title, "Historias & Ciencia"), "title '%s'", F.title);
    CHECK(!strcmp(F.author, "Radio Ejemplo"), "author '%s'", F.author);
    CHECK(!strcmp(F.img, "https://example.org/covers/show.jpg"), "img '%s' (itunes:image wins, resolved)", F.img);
    CHECK(!strcmp(F.desc, "Un programa semanal sobre ciencia & historia."), "desc '%s'", F.desc);
    CHECK(!strcmp(F.lang, "es"), "lang '%s'", F.lang);
    CHECK(!strcmp(F.link, "https://example.org/historias"), "link '%s'", F.link);
    if (n == 3) {
        CHECK(!strcmp(E[0].title, "Episodio 3: El átomo — “cuántico”"), "e0 title '%s'", E[0].title);
        CHECK(E[0].dur == 3723, "e0 dur %d", E[0].dur);
        CHECK(E[0].size == 59571200, "e0 size %lld", (long long)E[0].size);
        CHECK(E[0].date == pd_days(2024, 10, 2) * 86400 + 11 * 3600, "e0 date %lld", (long long)E[0].date);
        CHECK(!strcmp(E[0].desc, "Notas del episodio con enlace y <texto>."), "e0 desc '%s'", E[0].desc);
        CHECK(!strcmp(E[0].url, "https://cdn.example.org/hc/003.mp3?ref=rss"), "e0 url '%s'", E[0].url);
        CHECK(!strcmp(pd_ext(E[0].type, E[0].url), "mp3") && pd_streamable(&E[0]), "e0 ext");
        CHECK(!strcmp(E[1].title, "Episodio 2"), "e1 title '%s'", E[1].title);
        CHECK(!strcmp(E[1].url, "https://cdn.example.org/hc/002.m4a") && E[1].size == 30000000 && E[1].dur == 2723, "e1 media:content fallback '%s' %lld %d", E[1].url, (long long)E[1].size, E[1].dur);
        CHECK(!strcmp(E[1].desc, "Resumen corto."), "e1 desc '%s' (itunes:summary first)", E[1].desc);
        CHECK(E[1].date == pd_days(2024, 9, 24) * 86400 + 15 * 3600, "e1 date (PDT) %lld", (long long)E[1].date);
        CHECK(!strcmp(pd_ext(E[1].type, E[1].url), "m4a") && !pd_streamable(&E[1]), "e1 m4a not streamable");
        CHECK(!strcmp(E[2].url, "https://example.org/hc/001.mp3"), "e2 relative url '%s'", E[2].url);
        CHECK(E[2].dur == 2710 && E[2].date == pd_days(2024, 9, 16) * 86400 + 13 * 3600, "e2 dur %d date %lld (EST)", E[2].dur, (long long)E[2].date);
        CHECK(E[0].key == pd_hash2("https://example.org/feed.xml", "hc-003"), "key from guid");
        CHECK(E[2].key == pd_hash2("https://example.org/feed.xml", "https://example.org/hc/001.mp3"), "key from url when no guid");
    }
    /* ---- Atom */
    n = parse_sample("atom.xml", "https://atom.example.net/feed.atom", &F, E, PD_MAXEP);
    CHECK(n == 2 && F.atom, "atom %d", n);
    CHECK(!strcmp(F.title, "Atom Cast") && !strcmp(F.author, "Ada Example") && !strcmp(F.desc, "Short talks."), "atom show '%s' '%s' '%s'", F.title, F.author, F.desc);
    CHECK(!strcmp(F.img, "https://atom.example.net/logo.png") && !strcmp(F.link, "https://atom.example.net/"), "atom img '%s' link '%s'", F.img, F.link);
    if (n == 2) {
        CHECK(!strcmp(E[0].title, "Talk B") && E[0].date == pd_days(2025, 3, 1) * 86400 + 8 * 3600 + 30 * 60, "atom e0 '%s' %lld (published wins)", E[0].title, (long long)E[0].date);
        CHECK(!strcmp(E[0].url, "https://atom.example.net/media/b.ogg") && E[0].size == 1234567 && !strcmp(E[0].desc, "Second talk"), "atom e0 '%s' '%s'", E[0].url, E[0].desc);
        CHECK(!strcmp(pd_ext(E[0].type, E[0].url), "ogg"), "ogg");
        CHECK(!strcmp(E[1].url, "https://atom.example.net/media/a.mp3"), "atom e1 '%s'", E[1].url);
    }
    /* ---- not a feed, truncated feed */
    CHECK(parse_sample("not_a_feed.html", "https://x.example/", &F, E, PD_MAXEP) == -1, "html is not a feed");
    {
        char *b = slurp("rss_itunes.xml"); char *cut = strstr(b, "<item>"); cut = strstr(cut + 1, "<item>"); cut[40] = 0;   /* in the middle of the 2nd item */
        struct pd_mem m = { b, (int)strlen(b), 0 };
        n = pd_feed_parse(pd_rd_mem, &m, "https://example.org/feed.xml", &F, E, PD_MAXEP);
        CHECK(n == 1 && !strcmp(F.title, "Historias & Ciencia"), "truncated feed: %d", n);
        free(b);
    }
    /* ---- big feed, oldest first: the newest PD_MAXEP, newest first, bounded memory */
    {
        long kb0 = rss_kb();
        struct gen g = { 5000, 0, 0, "", 0, 0 };
        n = pd_feed_parse(gen_rd, &g, "https://big.example/feed", &F, E, PD_MAXEP);
        long kb1 = rss_kb();
        CHECK(n == PD_MAXEP && F.items == 5000, "big: %d of %d", n, F.items);
        int sorted = 1; for (int i = 1; i < n; i++) if (E[i].date > E[i - 1].date) sorted = 0;
        CHECK(sorted, "big: newest first");
        CHECK(!strcmp(E[0].title, "Ep 4999") && !strcmp(E[n - 1].title, "Ep 4800"), "big: kept %s .. %s", E[0].title, E[n - 1].title);
#ifndef __SANITIZE_ADDRESS__                                         /* (ASan's quarantine makes RSS meaningless: the .sh runs a plain build too) */
        CHECK(kb1 - kb0 < 512, "big: memory grew %ld KB for a ~7 MB feed", kb1 - kb0);
#endif
        printf("big feed (%d items, ~%d MB) parsed with +%ld KB peak RSS\n", F.items, 5000 * 1500 >> 20, kb1 - kb0);
    }
    /* ---- dates, durations */
    CHECK(pd_parse_date("Wed, 02 Oct 2002 13:00:00 GMT") == pd_days(2002, 10, 2) * 86400 + 13 * 3600, "rfc gmt");
    CHECK(pd_parse_date("Wed, 2 Oct 2002 13:00:00 -0530") == pd_days(2002, 10, 2) * 86400 + 18 * 3600 + 30 * 60, "rfc -0530");
    CHECK(pd_parse_date("2 Oct 02 13:00 CEST") == pd_days(2002, 10, 2) * 86400 + 11 * 3600, "rfc 2-digit year, no seconds, CEST");
    CHECK(pd_parse_date("Thu, 01 January 2015 00:00:00 +0000") == pd_days(2015, 1, 1) * 86400, "long month name");
    CHECK(pd_parse_date("2024-02-29T23:59:59Z") == pd_days(2024, 2, 29) * 86400 + 86399, "iso Z");
    CHECK(pd_parse_date("2024-02-29") == pd_days(2024, 2, 29) * 86400, "iso date");
    CHECK(pd_parse_date("2024-03-01T01:00:00+02:00") == pd_days(2024, 2, 29) * 86400 + 23 * 3600, "iso offset");
    CHECK(pd_parse_date("yesterday") == 0 && pd_parse_date("") == 0 && pd_parse_date("Mon, 99 Foo 2020") == 0, "bad dates");
    CHECK(pd_parse_dur("1:02:03") == 3723 && pd_parse_dur("62:03") == 3723 && pd_parse_dur("3723") == 3723 && pd_parse_dur("3723.6") == 3723 && pd_parse_dur("") == 0 && pd_parse_dur("abc") == 0, "durations");
    /* ---- directory */
    {
        struct pd_dir D[10]; char *js = slurp("fyyd_search.json");
        n = pd_dir_parse_fyyd(js, D, 10);
        CHECK(n == 2, "fyyd %d", n);
        CHECK(!strcmp(D[0].title, "Ciencia en Pocas Palabras") && !strcmp(D[0].url, "https://feeds.example.org/cpp.xml") && !strcmp(D[0].img, "https://img.example.org/small/11.png") && D[0].neps == 214 && !strcmp(D[0].lang, "es"), "fyyd 0");
        CHECK(!strcmp(D[1].title, "Tech & Code") && !strcmp(D[1].author, "tech.example.com") && !strcmp(D[1].img, "https://img.example.org/14.jpg"), "fyyd 1 '%s' '%s'", D[1].title, D[1].author);
        free(js); js = slurp("gpodder_search.json");
        n = pd_dir_parse_gpodder(js, D, 10);
        CHECK(n == 1 && !strcmp(D[0].author, "Studio") && !strcmp(D[0].img, "https://gpodder.example/logo/64/gp1"), "gpodder %d '%s'", n, D[0].author);
        free(js);
        CHECK(pd_dir_parse_fyyd("<html>", D, 10) < 0 && pd_dir_parse_gpodder("{}", D, 10) < 0, "bad answers");
        char u[400]; pd_fyyd_search_url("ciencia & más", u, sizeof u);
        CHECK(!strcmp(u, "https://api.fyyd.de/0.2/search/podcast?term=ciencia+%26+m%C3%A1s&count=40"), "fyyd url '%s'", u);
    }
    {
        char o[PD_URL];
        CHECK(!pd_url_norm(" example.org/feed.xml ", o, sizeof o) && !strcmp(o, "https://example.org/feed.xml"), "norm 1 '%s'", o);
        CHECK(!pd_url_norm("feed://example.org/rss", o, sizeof o) && !strcmp(o, "https://example.org/rss"), "norm feed:// '%s'", o);
        CHECK(!pd_url_norm("itpc://pod.example.com/x", o, sizeof o) && !strcmp(o, "https://pod.example.com/x"), "norm itpc");
        CHECK(!pd_url_norm("http://a.example/x", o, sizeof o) && !strcmp(o, "http://a.example/x"), "norm http kept");
        CHECK(pd_url_norm("hello", o, sizeof o) < 0 && pd_url_norm("", o, sizeof o) < 0, "norm bad");
    }
    /* ---- OPML */
    {
        char p[300]; snprintf(p, sizeof p, "%s/subs.opml", S);
        n = pd_opml_read(p, on_outline, 0);
        CHECK(n == 3 && nop_n == 3, "opml %d", n);
        CHECK(!strcmp(nop_u[0], "https://news.example.com/rss") && !strcmp(nop_t[0], "Daily & News"), "opml 0 '%s' '%s'", nop_u[0], nop_t[0]);
        CHECK(!strcmp(nop_t[1], "Tech Talk") && !strcmp(nop_u[2], "https://science.example.org/podcast"), "opml 1/2");
        static struct pd_subs SS; SS.n = 0;
        pd_sub_add(&SS, "https://a.example/rss?x=1&y=2", "A \"quoted\" & <b>", "", "");
        pd_sub_add(&SS, "https://b.example/feed", "B", "", "");
        const char *out = "/tmp/podcast_test_export.opml";
        CHECK(pd_opml_write(out, &SS) == 2, "opml write");
        nop_n = 0; n = pd_opml_read(out, on_outline, 0);
        CHECK(n == 2 && !strcmp(nop_u[0], "https://a.example/rss?x=1&y=2") && !strcmp(nop_t[0], "A \"quoted\" & <b>"), "opml round trip '%s' '%s'", nop_u[0], nop_t[0]);
        unlink(out);
    }
    /* ---- subscriptions */
    {
        static struct pd_subs SS; SS.n = 0;
        struct pd_sub *a = pd_sub_add(&SS, "https://example.org/feed.xml", "x", "", "");
        CHECK(a && pd_sub_add(&SS, "https://example.org/feed.xml", "y", "", "") == a && SS.n == 1, "sub add dedup");
        n = parse_sample("rss_itunes.xml", "https://example.org/feed.xml", &F, E, PD_MAXEP);
        pd_sub_update(a, &F, E, n, 1000);
        CHECK(a->nnew == 0 && a->seen_pub == E[0].date && a->neps == 3 && !strcmp(a->title, "Historias & Ciencia"), "first refresh: nothing new");
        a->seen_pub = E[2].date;                                     /* the user had seen up to the oldest */
        pd_sub_update(a, &F, E, n, 2000);
        CHECK(a->nnew == 2 && a->checked == 2000, "two new %d", a->nnew);
        for (int i = 0; i < 120; i++) { char u[64]; snprintf(u, sizeof u, "https://s%d.example/rss", i); pd_sub_add(&SS, u, u, "", ""); }
        CHECK(SS.n == PD_MAXSUB, "cap %d", SS.n);
        const char *p = "/tmp/podcast_test_subs.tsv";
        CHECK(!pd_subs_save(p, &SS), "subs save");
        static struct pd_subs S2; pd_subs_load(p, &S2);
        CHECK(S2.n == PD_MAXSUB && S2.s[0].nnew == 2 && S2.s[0].seen_pub == E[2].date && !strcmp(S2.s[0].title, "Historias & Ciencia") && S2.s[0].id == a->id, "subs load %d", S2.n);
        pd_sub_del(&S2, 0); CHECK(S2.n == PD_MAXSUB - 1 && pd_sub_find(&S2, a->id) < 0, "sub del");
        unlink(p);
    }
    /* ---- episode index */
    {
        n = parse_sample("rss_itunes.xml", "https://example.org/feed.xml", &F, E, PD_MAXEP);
        const char *p = "/tmp/podcast_test.eps";
        CHECK(!pd_index_write(p, &F, E, n), "index write");
        static struct pd_ep E2[PD_MAXEP]; struct pd_feed F2;
        int m = pd_index_read(p, &F2, E2, PD_MAXEP);
        CHECK(m == n && !strcmp(F2.title, F.title) && !strcmp(F2.desc, F.desc) && !strcmp(F2.img, F.img), "index read %d", m);
        int same = 1; for (int i = 0; i < m; i++) same &= E2[i].key == E[i].key && E2[i].date == E[i].date && E2[i].dur == E[i].dur && E2[i].size == E[i].size && !strcmp(E2[i].title, E[i].title) && !strcmp(E2[i].url, E[i].url) && !strcmp(E2[i].desc, E[i].desc);
        CHECK(same, "index round trip");
        CHECK(pd_index_read(p, 0, E2, 1) == 1 && E2[0].key == E[0].key, "index head");
        CHECK(pd_index_read("/tmp/podcast_none.eps", 0, E2, 4) == -1, "no index");
        unlink(p);
    }
    /* ---- episode state */
    {
        static struct pd_states ST; memset(&ST, 0, sizeof ST);
        struct pd_st *s = pd_st_put(&ST, 0xabc, 10); s->pos = 300; s->dur = 3600; s->flags = PDS_STARTED;
        CHECK(pd_st_get(&ST, 0xabc, 0) == s && !pd_st_get(&ST, 0xdef, 0), "state get");
        for (uint32_t k = 1; k <= 5000; k++) { struct pd_st *x = pd_st_put(&ST, 0x10000 + k, 100 + k); CHECK(x != 0, "put %u", k); if (!x) break; x->flags = PDS_PLAYED; }
        CHECK(ST.n <= PD_NST * 3 / 4 && pd_st_get(&ST, 0x10000 + 5000, 0), "state pruned to %d, newest kept", ST.n);
        CHECK(!pd_st_get(&ST, 0xabc, 0), "oldest dropped");
        const char *p = "/tmp/podcast_test_state.tsv";
        CHECK(!pd_st_save(p, &ST), "state save");
        static struct pd_states S2; int m = pd_st_load(p, &S2);
        CHECK(m == ST.n && pd_st_get(&S2, 0x10000 + 5000, 0) && pd_st_get(&S2, 0x10000 + 5000, 0)->flags == PDS_PLAYED, "state load %d", m);
        unlink(p);
        CHECK(pd_is_done(3580, 3600) && pd_is_done(3430, 3600) && !pd_is_done(3000, 3600) && !pd_is_done(10, 0), "done rule");
    }
    /* ---- files on the card */
    {
        n = parse_sample("rss_itunes.xml", "https://example.org/feed.xml", &F, E, PD_MAXEP);
        char o[600];
        pd_ep_path("/sd", "Historias & Ciencia: T1/2", &E[0], o, sizeof o);
        CHECK(!strcmp(o, "/sd/Podcasts/Historias & Ciencia T1 2/2024-10-02 Episodio 3 El átomo — “cuántico”.mp3"), "ep path '%s'", o);
        pd_stream_path("/sd", &E[1], o, sizeof o);
        char want[80]; snprintf(want, sizeof want, "/sd/Podcasts/.stream/%08x.m4a", (unsigned)E[1].key);
        CHECK(!strcmp(o, want), "stream path '%s'", o);
        CHECK(pd_stream_lead(57600000, 3600, 0) == 16000LL * 30 + 65536 + 0 || pd_stream_lead(57600000, 3600, 0) == (1 << 20), "lead small -> 1 MB");
        CHECK(pd_stream_lead(57600000, 3600, 600) == 16000LL * 630 + 65536, "lead resume %lld", pd_stream_lead(57600000, 3600, 600));
        CHECK(pd_stream_lead(0, 0, 0) == (1 << 20) && pd_stream_lead(0, 0, 100) == 24000LL * 130 + 65536, "lead unknown");
    }
    printf("%s: %d checks, %d failures\n", fails ? "FAIL" : "OK", checks, fails);
    return fails ? 1 : 0;
}
