/* podcast_e2e.c - the Podcasts engine (src/podcast_net.inc.c) end to end on the PC with the real x86
 * hibynet against tests/podcast_server.py (PD_BASE): directory search (+ gpodder fallback) and
 * popular, subscribe + feed index, cover thumbnail, download (+ the show's cover.jpg), a cut
 * download resumed with Range, streaming (the player gets the file at the lead while it still
 * grows; complete mark), position saving and "played", a new episode found by the refresh (also
 * from the background tick), Up Next, OPML import/export, delete; Apple's directory merged with
 * fyyd's and turned off, sources (a text list, an OPML, a feed, nothing), a search that does not wait
 * for a refresh of slow feeds. The player is a stub.
 *   bash tests/podcast_test.sh */
#define _GNU_SOURCE
#define PD_HOST 1
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void lg(const char *f, ...) { va_list a; va_start(a, f); printf("  log: "); vprintf(f, a); printf("\n"); va_end(a); }
#include "freemusic_core.inc.c"
#include "podcast_net.inc.c"

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
/* the player stub */
static char sent_path[600]; static int sent_pos = -1, nsent; static long long sent_size;
static struct pd_npi fake;
static void pd_np(struct pd_npi *o) { *o = fake; }
static int pd_player_send(const char *path, const char *title, int pos_ms) { (void)title; snprintf(sent_path, sizeof sent_path, "%s", path); sent_pos = pos_ms; nsent++; sent_size = pd_fsize(path); return 1; }
static const char *base;
static void ctl(const char *what) { char u[300], o[300]; snprintf(u, sizeof u, "%s/ctl/%s", base, what); snprintf(o, sizeof o, "%s/ctl.txt", pd_cint); pd_get(u, o); }
static char *ctl_get(const char *what) { char u[300], o[300]; snprintf(u, sizeof u, "%s/ctl/%s", base, what); snprintf(o, sizeof o, "%s/ctl.txt", pd_cint); pd_get(u, o); char *b = pd_slurp(o, 4096); return b ? b : strdup(""); }
static int wait_for(int (*cond)(void), int ms) { double t = now_ms(); while (now_ms() - t < ms) { if (cond()) return 1; usleep(20000); } return cond(); }
static int list0_done(void) { pthread_mutex_lock(&pd_mu); int s = pd_ls[0].state; pthread_mutex_unlock(&pd_mu); return s >= 2; }
static int list1_done(void) { pthread_mutex_lock(&pd_mu); int s = pd_ls[1].state; pthread_mutex_unlock(&pd_mu); return s >= 2; }
static int show_done(void) { pthread_mutex_lock(&pd_mu); int s = pd_shw.state; pthread_mutex_unlock(&pd_mu); return s >= 2; }
static uint32_t wkey; static int dl_state(void) { struct pd_dl q; return pd_q_get(wkey, &q) ? q.state : -1; }
static int dl_finished(void) { int s = dl_state(); return s == PQ_DONE || s == PQ_FAIL || s == PQ_CANCEL; }
static int jobs_idle(void) { pthread_mutex_lock(&pd_mu); int b = pd_jq != 0 || pd_refreshing || pd_iq != 0 || pd_img_busy; pthread_mutex_unlock(&pd_mu); return !b; }
static int list2_done(void) { pthread_mutex_lock(&pd_mu); int s = pd_ls[2].state; pthread_mutex_unlock(&pd_mu); return s >= 2; }
static int sent_cond(void) { pd_tick(); return nsent > 0 || pd_cur.ended; }
static void search(int slot, const char *q)
{
    unsigned g = pd_list_begin(slot, q, 1);
    pd_job_add(PJ_DIR, slot, g, q, 0);
    wait_for(slot == 2 ? list2_done : slot ? list1_done : list0_done, 10000);
}
static int same_bytes(const char *path, const char *name, long long size)
{
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    int seed = 0; for (const char *s = name; *s; s++) seed += (unsigned char)*s; seed &= 255;
    long long i = 0; int c, ok = 1;
    static const int hd[4] = { 0xff, 0xfb, 0x90, 0x64 };
    while ((c = fgetc(f)) != EOF) {
        int want = (int)((i * 31 + seed) & 255), m = (int)(i % 418);
        if (m < 4 && i - m < size - 4) want = hd[m];
        if (c != want) { ok = 0; break; }
        i++;
    }
    fclose(f);
    return ok && i == size;
}
int main(void)
{
    setvbuf(stdout, 0, _IONBF, 0);
    base = getenv("PD_BASE"); const char *nb = getenv("PD_NETBIN");
    if (!base || !nb) { printf("PD_BASE / PD_NETBIN\n"); return 2; }
    pd_netbin = nb;
    static char fy[200], gp[200]; snprintf(fy, sizeof fy, "%s/fyyd", base); snprintf(gp, sizeof gp, "%s/gp", base);
    static char it[200]; snprintf(it, sizeof it, "%s/itunes", base);
    pd_fyyd_base = fy; pd_gpodder_base = gp; pd_itunes_base = it;
    char tmp[] = "/dev/shm/podcast_e2e.XXXXXX"; if (!mkdtemp(tmp)) return 2;
    snprintf(pd_root, sizeof pd_root, "%s/sd", tmp); snprintf(pd_data, sizeof pd_data, "%s/data", tmp); snprintf(pd_cint, sizeof pd_cint, "%s/cache", tmp);
    pd_mkdir_p(pd_root); pd_mkdir_p(pd_cint);
    CHECK(pd_load(), "load");
    pd_dirs();

    printf("1. directory\n");
    search(0, "ciencia");                                    /* Apple's answer, then fyyd's merged (the same show once) */
    CHECK(pd_ls[0].state == 2 && pd_ls[0].n == 2 && !strcmp(pd_ls[0].it[0].title, "Ciencia de Prueba") && !strcmp(pd_ls[0].it[1].title, "Ciencia Apple"), "search %d %d", pd_ls[0].state, pd_ls[0].n);
    pd_SR_ok = 1; pd_srcs_default(&pd_SR); pd_SR.on[PDS_APPLE] = 0;          /* Apple turned off in Sources */
    search(0, "ciencia");
    CHECK(pd_ls[0].state == 2 && pd_ls[0].n == 1 && !strcmp(pd_ls[0].it[0].title, "Ciencia de Prueba"), "search without Apple %d", pd_ls[0].n);
    pd_SR.on[PDS_APPLE] = 1;
    search(0, "nada");                                       /* fyyd finds nothing: gpodder.net */
    CHECK(pd_ls[0].state == 2 && pd_ls[0].n == 1 && !strcmp(pd_ls[0].it[0].title, "Tech Test (gpodder)") && !strcmp(pd_ls[0].it[0].author, "GP"), "gpodder fallback %d '%s'", pd_ls[0].n, pd_ls[0].n ? pd_ls[0].it[0].title : "");
    search(1, "es");                                         /* popular in Spanish: 1 show (< 8): the whole list joins */
    CHECK(pd_ls[1].state == 2 && pd_ls[1].n == 2 && !strcmp(pd_ls[1].it[0].title, "Ciencia de Prueba") && pd_ls[1].it[1].author[0], "popular %d", pd_ls[1].n);

    { char u[300]; snprintf(u, sizeof u, "%s/list.txt", base); search(2, u);        /* a source the user added: a text list */
      CHECK(pd_ls[2].state == 2 && pd_ls[2].n == 2 && !strcmp(pd_ls[2].it[0].title, "Ciencia") && !strncmp(pd_ls[2].it[1].title, "127.0.0.1", 9), "source list %d %d '%s'", pd_ls[2].state, pd_ls[2].n, pd_ls[2].n > 1 ? pd_ls[2].it[1].title : "");
      snprintf(u, sizeof u, "%s/list.opml", base); search(2, u);
      CHECK(pd_ls[2].state == 2 && pd_ls[2].n == 1, "source OPML %d", pd_ls[2].n);
      snprintf(u, sizeof u, "%s/feed/a.xml", base); search(2, u);
      CHECK(pd_ls[2].state == 4, "source that is a feed %d", pd_ls[2].state);
      snprintf(u, sizeof u, "%s/nothing", base); search(2, u);
      CHECK(pd_ls[2].state == 3, "source that does not answer %d", pd_ls[2].state); }

    printf("2. subscribe and read the feed\n");
    char fa[300]; snprintf(fa, sizeof fa, "%s/feed/a.xml", base);
    pthread_mutex_lock(&pd_mu); struct pd_sub *s = pd_sub_add(pd_S, fa, "Ciencia de Prueba", "", ""); uint32_t ida = s->id; pd_dirty_subs = 1;
    pd_shw.id = ida; pd_shw.state = 1; pthread_mutex_unlock(&pd_mu);
    pd_job_add(PJ_FEED, 1, ida, fa, 0);
    wait_for(show_done, 10000);
    CHECK(pd_shw.state == 2, "feed state %d", pd_shw.state);
    char idx[300]; pd_index_path(ida, idx, sizeof idx);
    static struct pd_ep E[PD_MAXEP]; struct pd_feed F;
    int n = pd_index_read(idx, &F, E, PD_MAXEP);
    CHECK(n == 2 && !strcmp(F.title, "Ciencia de Prueba") && !strcmp(F.author, "Estudio Falso") && !strcmp(E[0].title, "Segundo episodio") && E[0].dur == 900, "index %d '%s'", n, F.title);
    CHECK(pd_S->s[0].neps == 2 && pd_S->s[0].nnew == 0 && !strcmp(pd_S->s[0].author, "Estudio Falso"), "sub after refresh");
    { char p[300]; snprintf(p, sizeof p, "%s/subs.tsv", pd_data); CHECK(!access(p, F_OK), "subs saved"); }
    /* not a feed */
    { char u[300]; snprintf(u, sizeof u, "%s/feed/html", base); uint32_t id = pd_hash(u); pd_shw.id = id; pd_shw.state = 1; pd_job_add(PJ_FEED, 0, id, u, 0); wait_for(show_done, 10000); CHECK(pd_shw.state == 4, "html: not a feed (%d)", pd_shw.state); }

    printf("3. cover thumbnail\n");
    pd_job_add(PJ_IMG, 0, 0, F.img, 0); wait_for(jobs_idle, 10000); usleep(200000);
    { char raw[300]; pd_img_path(F.img, ".raw", raw, sizeof raw); CHECK(pd_fsize(raw) == 96 * 96 * 2, "thumb %lld", pd_fsize(raw)); }

    printf("4. download (+ cover.jpg, files.tsv)\n");
    wkey = E[1].key;
    CHECK(pd_enqueue(&E[1], ida, F.title, F.img, 0) == 1, "enqueue");
    wait_for(dl_finished, 20000);
    char dl[600]; pd_paths(F.title, &E[1], dl, 0, sizeof dl);
    CHECK(dl_state() == PQ_DONE && same_bytes(dl, "a1", 2000000), "downloaded %d %s", dl_state(), dl);
    CHECK(pd_is_downloaded(F.title, &E[1]) && pd_files_key(dl) == E[1].key, "downloaded + files.tsv");
    { char c[600]; snprintf(c, sizeof c, "%s", dl); *strrchr(c, '/') = 0; strcat(c, "/cover.jpg"); CHECK(pd_fsize(c) > 0, "show cover.jpg"); }

    printf("5. a cut download resumes with Range\n");
    ctl("cut"); wkey = E[0].key;
    pd_enqueue(&E[0], ida, F.title, F.img, 0); wait_for(dl_finished, 20000);
    char part[620]; pd_paths(F.title, &E[0], dl, 0, sizeof dl); snprintf(part, sizeof part, "%s.part", dl);
    CHECK(dl_state() == PQ_FAIL && pd_fsize(part) == 1000000, "cut: %d, part %lld", dl_state(), pd_fsize(part));
    pd_enqueue(&E[0], ida, F.title, F.img, 0); wait_for(dl_finished, 20000);
    char *lr = ctl_get("lastrange");
    CHECK(dl_state() == PQ_DONE && same_bytes(dl, "a2", 3000000) && !strcmp(lr, "bytes=1000000-"), "resumed: %d range '%s'", dl_state(), lr);
    free(lr);

    printf("6. a new episode, background refresh, Up Next\n");
    ctl("newep");
    pd_last_refresh = 1; pd_last_bg_check = now_ms() - 61000;
    pd_bg_tick();
    usleep(100000); wait_for(jobs_idle, 20000);
    n = pd_index_read(idx, &F, E, PD_MAXEP);
    CHECK(n == 3 && !strcmp(E[0].title, "Tercer episodio") && pd_S->s[0].nnew == 1, "new episode %d nnew %d", n, pd_S->s[0].nnew);
    CHECK(pd_nup == 1 && pd_upv && pd_upv[0].e.key == E[0].key, "up next %d", pd_nup);

    printf("7. streaming: played while it downloads\n");
    nsent = 0; wkey = E[0].key;
    int r = pd_play(&E[0], ida, F.title, F.img);
    CHECK(r == 2 && pd_cur.waiting && pd_cur.lead > 0, "play -> wait (%d)", r);
    wait_for(sent_cond, 20000);
    char sp[600]; pd_paths(F.title, &E[0], 0, sp, sizeof sp);
    CHECK(nsent == 1 && !strcmp(sent_path, sp) && sent_pos == 0, "sent %d '%s'", nsent, sent_path);
    CHECK(sent_size >= pd_cur.lead && sent_size < 3200000 && dl_state() == PQ_RUN, "announced at the lead while growing: %lld (lead %lld) state %d", sent_size, pd_cur.lead, dl_state());
    { char mp[620]; snprintf(mp, sizeof mp, "%s.meta", sp); CHECK(pd_fsize(mp) > 0, "stream metadata sidecar"); }
    wait_for(dl_finished, 30000);
    CHECK(dl_state() == PQ_DONE && pd_stream_complete(E[0].key) && same_bytes(sp, "a3", 3200000), "stream complete");
    /* the player plays it: position saved, then played */
    fake.ok = 1; fake.playing = 1; snprintf(fake.path, sizeof fake.path, "%s", sp); fake.pos_ms = 120000; fake.dur_ms = 1000000;
    pd_cur.t_saved = 0; pd_tick();
    struct pd_st st = pd_state(E[0].key);
    CHECK(st.pos == 120 && (st.flags & PDS_STARTED) && !(st.flags & PDS_PLAYED), "position %u flags %d", st.pos, st.flags);
    fake.pos_ms = 990000; pd_cur.t_saved = 0; pd_tick();
    st = pd_state(E[0].key);
    CHECK(st.flags & PDS_PLAYED, "played at the end");
    /* played again: from the cache file, at once */
    nsent = 0; r = pd_play(&E[0], ida, F.title, F.img);
    CHECK(r == 1 && nsent == 1 && !strcmp(sent_path, sp) && sent_pos == 0, "replay from cache %d", r);
    /* resume position of a started episode */
    pd_state_set(E[1].key, 300, 600, -1);
    nsent = 0; r = pd_play(&E[1], ida, F.title, F.img);
    pd_paths(F.title, &E[1], dl, 0, sizeof dl);
    CHECK(r == 1 && !strcmp(sent_path, dl) && sent_pos == 297000, "resume downloaded at %d", sent_pos);

    printf("7b. an orphan complete mark (.ok without audio) downloads again\n");
    unlink(sp);
    CHECK(pd_stream_complete(E[0].key), "orphan mark still there");
    nsent = 0; r = pd_play(&E[0], ida, F.title, F.img);
    CHECK(r == 2 && pd_cur.waiting, "orphan mark re-enqueues (%d)", r);
    wait_for(sent_cond, 20000);
    CHECK(nsent == 1 && !strcmp(sent_path, sp), "orphan re-stream sent %d '%s'", nsent, sent_path);
    wait_for(dl_finished, 30000);
    CHECK(dl_state() == PQ_DONE && pd_stream_complete(E[0].key) && same_bytes(sp, "a3", 3200000), "orphan re-download");

    printf("8. OPML\n");
    char op[300]; snprintf(op, sizeof op, "%s/in.opml", tmp);
    FILE *o = fopen(op, "wb"); fprintf(o, "<opml><body><outline text=\"B\" xmlUrl=\"%s/feed/b.xml\"/><outline text=\"A again\" xmlUrl=\"%s\"/></body></opml>", base, fa); fclose(o);
    pd_opml_result = -2; pd_job_add(PJ_OPML, 0, 0, op, 0); usleep(100000); wait_for(jobs_idle, 20000);
    CHECK(pd_opml_result == 1 && pd_S->n == 2 && !strcmp(pd_S->s[1].title, "Tech Test") && !strcmp(pd_S->s[1].author, "Tech Team"), "opml import %d subs %d '%s' '%s'", pd_opml_result, pd_S->n, pd_S->s[1].title, pd_S->s[1].author);
    char ex[300]; snprintf(ex, sizeof ex, "%s/Podcasts/ByOS.opml", pd_root);
    CHECK(pd_opml_write(ex, pd_S) == 2, "opml export");

    printf("9. a search while the shows refresh runs between two feeds\n");
    { pthread_mutex_lock(&pd_mu);
      for (int k = 0; k < 4; k++) { char u[300]; snprintf(u, sizeof u, "%s/feed/slow%d.xml", base, k); pd_sub_add(pd_S, u, "Slow", "", ""); }
      pthread_mutex_unlock(&pd_mu);
      pd_job_add(PJ_REFRESH, 0, 0, "", 0); usleep(300000);
      double t0 = now_ms();
      unsigned g = pd_list_begin(0, "ciencia", 1); pd_job_add(PJ_DIR, 0, g, "ciencia", 0);
      wait_for(list0_done, 20000);
      double ts = now_ms() - t0; int still = pd_refreshing;
      CHECK(pd_ls[0].n == 2 && still && ts < 3000, "search during a refresh: %.0f ms, refreshing %d", ts, still);
      wait_for(jobs_idle, 30000);
      pthread_mutex_lock(&pd_mu); while (pd_S->n > 2) pd_sub_del(pd_S, pd_S->n - 1); pd_dirty_subs = 1; pthread_mutex_unlock(&pd_mu); }

    printf("10. delete\n");
    pd_delete(F.title, &E[1]); pd_paths(F.title, &E[1], dl, 0, sizeof dl);
    CHECK(access(dl, F_OK) && !pd_is_downloaded(F.title, &E[1]), "deleted");
    pd_save();
    { static struct pd_subs S2; char p[300]; snprintf(p, sizeof p, "%s/subs.tsv", pd_data); pd_subs_load(p, &S2); CHECK(S2.n == 2, "subs persisted %d", S2.n); }
    { static struct pd_states T2; char p[300]; snprintf(p, sizeof p, "%s/state.tsv", pd_data); pd_st_load(p, &T2); struct pd_st *x = pd_st_get(&T2, E[0].key, 0); CHECK(x && (x->flags & PDS_PLAYED), "states persisted"); }

    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf %s", tmp); if (system(cmd)) {}
    printf("%s: %d checks, %d failures\n", fails ? "FAIL" : "OK", checks, fails);
    return fails ? 1 : 0;
}
