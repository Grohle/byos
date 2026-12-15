/* podcast_test.c - Podcasts app, pure logic (src/podcast_core.inc.c) on the PC:
 *   - feeds: RSS 2.0 with iTunes / Media RSS / CDATA / entities / comments / DOCTYPE, Atom with
 *     enclosure links, not-a-feed, a truncated feed, a feed of 5000 episodes written oldest first
 *     (only the newest PD_MAXEP kept, sorted newest first; memory does not grow with the file)
 *   - dates (RFC 822 with offsets and zone names, ISO 8601) and durations
 *   - fyyd.de and gpodder.net answers, URL normalisation
 *   - OPML import (nested folders, bad entries) and export round trip
 *   - subscriptions, episode index and episode state stores (save, load, prune)
 *   - file names on the card and the streaming lead
 *   - search folding, the catalog (parse, lists, search; the shipped shell/podcasts/catalog.tsv),
 *     Apple's directory, merging directories, sources (sources.tsv), what a source returns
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
    /* ---- text folding */
    {
        char o[200];
        pd_fold("Économie ÀÉÎÕÜ ñ Ç ß Łódź Šta", o, sizeof o);
        CHECK(!strcmp(o, "economie aeiou n c s lodz sta"), "fold latin '%s'", o);
        pd_fold("Подкаст ИСТОРИЯ", o, sizeof o);
        CHECK(!strcmp(o, "подкаст история"), "fold cyrillic '%s'", o);
        pd_fold("日本語 Podcast", o, sizeof o);
        CHECK(!strcmp(o, "日本語 podcast"), "fold cjk '%s'", o);
    }
    /* ---- the catalog: parse, Apple's artwork, lists by language and category, search */
    {
        static const char cat[] = "#byos-podcasts\t1\t2026-12-15\t7\n"
            "Nadie Sabe Nada\tSER Podcast\tes\tc\thttps://a.example/nsn.xml\t~221/60f19580-54c2-cad7-7180-1210e04531d2/mza_940870946245686152.jpeg\n"
            "La Historia Secreta\tPodium\tes\th\thttps://a.example/hs.xml\t\n"
            "Les Grosses Têtes\tRTL\tfr\tc\thttps://a.example/gt.xml\thttps://img.example/gt.jpg\n"
            "The Rest Is History\tGoalhanger\ten\th\thttps://a.example/rih.xml\t\n"
            "Économie à la loupe\tFrance Inter\tfr\tb\thttps://a.example/eco.xml\t\n"
            "Historia de España\tRNE\tes\th\thttps://a.example/he.xml\t\n"
            "bad row without a feed\tx\tes\tc\tnot-a-url\t\n";
        char *b = strdup(cat); struct pd_cat C;
        int n = pd_cat_parse(b, (long)strlen(b), &C);
        CHECK(n == 6 && !strcmp(C.date, "2026-12-15"), "catalog rows %d date '%s'", n, C.date);
        struct pd_dir d; pd_cat_dir(&C.e[0], &d);
        CHECK(!strcmp(d.img, "https://is1-ssl.mzstatic.com/image/thumb/Podcasts221/v4/60/f1/95/60f19580-54c2-cad7-7180-1210e04531d2/mza_940870946245686152.jpeg/100x100bb.jpg"), "artwork '%s'", d.img);
        pd_cat_dir(&C.e[2], &d); CHECK(!strcmp(d.img, "https://img.example/gt.jpg") && !strcmp(d.lang, "fr"), "full artwork address");
        int ix[16];
        int m = pd_cat_list(&C, "es", 0, "es", ix, 16);
        CHECK(m == 3 && ix[0] == 0 && ix[1] == 1 && ix[2] == 5, "list es %d", m);
        m = pd_cat_list(&C, "es", 'h', "es", ix, 16);
        CHECK(m == 2 && ix[0] == 1 && ix[1] == 5, "list es history %d", m);
        m = pd_cat_list(&C, "", 0, "fr", ix, 16);           /* all: rank 0 of every language first, the user's language before */
        CHECK(m == 6 && ix[0] == 2 && C.e[ix[1]].rk == 0 && C.e[ix[3]].rk == 1 && !strcmp(C.e[ix[3]].lang, "fr"), "list all %d: %d %d %d", m, ix[0], ix[1], ix[3]);
        m = pd_cat_search(&C, "historia", "es", ix, 16);
        CHECK(m == 2 && ix[0] == 5 && ix[1] == 1, "search historia %d (%d %d)", m, ix[0], ix[1]);    /* starts with the query first */
        m = pd_cat_search(&C, "HISTORY", "es", ix, 16);
        CHECK(m == 1 && ix[0] == 3, "search folded case %d", m);
        m = pd_cat_search(&C, "economie", "es", ix, 16);
        CHECK(m == 1 && ix[0] == 4, "search without accents %d", m);
        m = pd_cat_search(&C, "ser nada", "es", ix, 16);
        CHECK(m == 1 && ix[0] == 0, "search title + author words %d", m);
        m = pd_cat_search(&C, "rtl", "es", ix, 16);
        CHECK(m == 1 && ix[0] == 2, "search by author %d", m);
        CHECK(pd_cat_search(&C, "zzzz", "es", ix, 16) == 0 && pd_cat_search(&C, "  ", "es", ix, 16) == 0, "search nothing");
        pd_cat_free(&C);
        /* the catalog that ships */
        struct pd_cat R; int rn = pd_cat_load("shell/podcasts/catalog.tsv", &R);
        CHECK(rn >= 500, "shipped catalog: %d shows", rn);
        if (rn > 0) {
            int nes = 0, nen = 0, nfr = 0, bad = 0;
            for (int i = 0; i < R.n; i++) { nes += !strcmp(R.e[i].lang, "es"); nen += !strcmp(R.e[i].lang, "en"); nfr += !strcmp(R.e[i].lang, "fr"); bad += !strchr(PD_CATS, R.e[i].cat) || !fm_url_ok(R.e[i].u); }
            CHECK(nes >= 150 && nen >= 150 && nfr >= 120 && !bad, "shipped catalog languages es %d en %d fr %d, bad %d", nes, nen, nfr, bad);
            int *big = malloc(sizeof *big * 64);
            m = pd_cat_search(&R, "historia", "es", big, 64); CHECK(m >= 3, "shipped: historia %d", m);
            m = pd_cat_search(&R, "the daily", "en", big, 64); CHECK(m >= 1, "shipped: the daily %d", m);
            free(big);
            for (int i = 0; i < R.n; i++) { struct pd_dir x; pd_cat_dir(&R.e[i], &x); if (R.e[i].img[0] && strncmp(x.img, "https://", 8)) { bad++; printf("  bad artwork row %d '%s'\n", i, R.e[i].img); break; } }
            CHECK(!bad, "shipped artwork addresses");
            pd_cat_free(&R);
        }
        CHECK(pd_cat_load("/nonexistent/catalog.tsv", &R) < 0, "no catalog");
    }
    /* ---- Apple's directory, merging two directories */
    {
        static const char js[] = "{\"resultCount\":3,\"results\":[{\"collectionName\":\"Nadie Sabe Nada\",\"artistName\":\"SER Podcast\",\"feedUrl\":\"https://fapi.example/nsn.xml\",\"artworkUrl100\":\"https://img.example/nsn100.jpg\",\"trackCount\":525},"
            "{\"collectionName\":\"Sin feed\",\"artistName\":\"X\"},{\"collectionName\":\"La Ruina\",\"artistName\":\"Ignasi Taltavull\",\"feedUrl\":\"http://www.ruina.example/feed/\",\"trackCount\":300}]}";
        struct pd_dir a[8];
        int n = pd_dir_parse_itunes(js, a, 8);
        CHECK(n == 2 && !strcmp(a[0].title, "Nadie Sabe Nada") && a[0].neps == 525 && !strcmp(a[0].img, "https://img.example/nsn100.jpg") && !strcmp(a[1].author, "Ignasi Taltavull"), "itunes %d", n);
        CHECK(pd_dir_parse_itunes("{\"error\":1}", a, 8) == -1, "itunes not an answer");
        char u[600]; pd_itunes_search_url("la ruina", "fr", u, sizeof u);
        CHECK(strstr(u, "country=fr") && (strstr(u, "term=la%20ruina") || strstr(u, "term=la+ruina")) && strstr(u, "media=podcast"), "itunes url '%s'", u);
        pd_itunes_search_url("x", "zh", u, sizeof u); CHECK(strstr(u, "country=tw") != 0, "itunes zh -> tw");
        struct pd_dir b[3]; memset(b, 0, sizeof b);
        snprintf(b[0].title, sizeof b[0].title, "La Ruina"); snprintf(b[0].author, sizeof b[0].author, "Otro"); snprintf(b[0].url, sizeof b[0].url, "https://ruina.example/feed");  /* same feed */
        snprintf(b[1].title, sizeof b[1].title, "NADIE SABE NADA"); snprintf(b[1].author, sizeof b[1].author, "SER Podcast"); snprintf(b[1].url, sizeof b[1].url, "https://mirror.example/nsn");  /* same show */
        snprintf(b[2].title, sizeof b[2].title, "Nueva"); snprintf(b[2].url, sizeof b[2].url, "https://n.example/f");
        struct pd_dir all[8]; memcpy(all, a, sizeof a[0] * 2);
        int m = pd_dir_merge(all, 2, 8, b, 3);
        CHECK(m == 3 && !strcmp(all[2].title, "Nueva"), "merge %d", m);
        CHECK(pd_dir_merge(all, m, 3, b, 3) == 3, "merge: full list");
    }
    /* ---- sources: defaults, add, errors, save and load */
    {
        struct pd_srcs S; pd_srcs_default(&S);
        CHECK(S.on[PDS_CATALOG] && S.on[PDS_APPLE] && S.on[PDS_FYYD] && S.on[PDS_GPODDER] && !S.n && !S.filt, "sources default");
        CHECK(pd_src_add(&S, "", "feeds.example/list.opml") == 0 && !strcmp(S.s[0].url, "https://feeds.example/list.opml") && !strcmp(S.s[0].name, "feeds.example"), "source add '%s' '%s'", S.s[0].url, S.s[0].name);
        CHECK(pd_src_add(&S, "", "http://www.feeds.example/list.opml/") == -2, "source already there");
        CHECK(pd_src_add(&S, "", "not an address") == -1, "source bad address");
        CHECK(pd_src_add(&S, "Mi lista", "https://l.example/x.txt") == 1, "source 2");
        S.on[PDS_APPLE] = 0; S.filt = 1; snprintf(S.lang, sizeof S.lang, "fr"); S.cat = 'h';
        const char *p = "/tmp/podcast_test_sources.tsv";
        CHECK(!pd_srcs_save(p, &S), "sources save");
        struct pd_srcs T; pd_srcs_load(p, &T);
        CHECK(T.n == 2 && !strcmp(T.s[1].name, "Mi lista") && !T.on[PDS_APPLE] && T.on[PDS_FYYD] && T.filt && !strcmp(T.lang, "fr") && T.cat == 'h', "sources load");
        pd_src_del(&T, 0); CHECK(T.n == 1 && !strcmp(T.s[0].name, "Mi lista"), "source delete");
        T.cat = 0; T.lang[0] = 0; pd_srcs_save(p, &T); pd_srcs_load(p, &S);
        CHECK(S.filt && !S.lang[0] && !S.cat, "filter all languages, all categories");
        for (int i = 0; i < PD_MAXSRC + 2; i++) { char u[80]; snprintf(u, sizeof u, "https://s%d.example/l", i); pd_src_add(&S, "", u); }
        CHECK(S.n == PD_MAXSRC && pd_src_add(&S, "", "https://more.example/") == -3, "sources full");
        unlink(p);
        CHECK(pd_srcs_load("/nonexistent/sources.tsv", &T) == 0 && T.on[PDS_CATALOG] && T.n == 0, "no sources file: defaults");
    }
    /* ---- what a source returns: OPML, a list of addresses, a directory's JSON, a feed, a page */
    {
        struct pd_dir o[16]; const char *p = "/tmp/podcast_test_list.txt"; FILE *f;
        f = fopen(p, "wb"); fputs("<?xml version=\"1.0\"?><opml><body><outline text=\"Uno\" xmlUrl=\"https://u.example/1.xml\"/><outline text=\"Grupo\"><outline title=\"Dos\" xmlUrl=\"https://u.example/2.xml\"/></outline></body></opml>", f); fclose(f);
        int n = pd_list_parse(p, o, 16);
        CHECK(n == 2 && !strcmp(o[0].title, "Uno") && !strcmp(o[1].url, "https://u.example/2.xml"), "list: OPML %d", n);
        f = fopen(p, "wb"); fputs("\xEF\xBB\xBF# my shows\nhttps://a.example/feed.xml  Show A\n\n  feed://b.example/rss\nnot a url\nc.example/podcast.rss\n", f); fclose(f);
        n = pd_list_parse(p, o, 16);
        CHECK(n == 3 && !strcmp(o[0].title, "Show A") && !strcmp(o[1].url, "https://b.example/rss") && !strcmp(o[1].title, "b.example") && !strcmp(o[2].url, "https://c.example/podcast.rss"), "list: text %d '%s'", n, n > 1 ? o[1].url : "");
        f = fopen(p, "wb"); fputs("[{\"url\":\"https://g.example/f\",\"title\":\"GP\",\"author\":\"x\"}]", f); fclose(f);
        CHECK(pd_list_parse(p, o, 16) == 1 && !strcmp(o[0].title, "GP"), "list: gpodder JSON");
        f = fopen(p, "wb"); fputs("{\"resultCount\":1,\"results\":[{\"collectionName\":\"AP\",\"feedUrl\":\"https://ap.example/f\"}]}", f); fclose(f);
        CHECK(pd_list_parse(p, o, 16) == 1 && !strcmp(o[0].title, "AP"), "list: iTunes JSON");
        f = fopen(p, "wb"); fputs("<?xml version=\"1.0\"?>\n<rss version=\"2.0\"><channel><title>T</title></channel></rss>", f); fclose(f);
        CHECK(pd_list_parse(p, o, 16) == -2, "list: a single feed");
        f = fopen(p, "wb"); fputs("<!DOCTYPE html><html><body>hi</body></html>", f); fclose(f);
        CHECK(pd_list_parse(p, o, 16) == -1, "list: a web page");
        CHECK(pd_list_parse("/nonexistent/x", o, 16) == -1, "list: unreadable");
        unlink(p);
    }
    printf("%s: %d checks, %d failures\n", fails ? "FAIL" : "OK", checks, fails);
    return fails ? 1 : 0;
}
