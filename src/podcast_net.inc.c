/* podcast_net.inc.c - Podcasts app: the engine (no drawing), shared by the shell (podcast.inc.c)
 * and the PC end-to-end test (tests/podcast_e2e.c, with PD_HOST defined and stubs for the player).
 *
 *   - two threads, started on first use: "net" (directory, feeds, covers, refresh, OPML import;
 *     a job queue) and "dl" (episode downloads, one at a time, streams first). Both run hibynet
 *     (a separate static binary: HTTPS, redirects, Range resume) at low priority and publish under
 *     pd_mu; pd_gen changes whenever something visible changed (the UI only polls it).
 *   - data: subscriptions and episode states in PD_DATA (internal flash, small); the parsed feeds
 *     (<id>.eps), covers and the listening cache on the card (SD/Podcasts/.byos, .stream); without
 *     a card the feed index goes to PD_CACHE_INT (a few shows) and nothing plays.
 *   - playing: a downloaded episode is sent to the stock player at once (pc_list_send_pos, from its
 *     saved position). Otherwise an MP3/AAC episode is streamed the way Radio does it: hibynet
 *     writes the file on the card under its final name (HIBYNET_PART) and the player opens it when
 *     30 s past the start point are written (pd_stream_lead); a .ok mark says it is complete. Other
 *     formats (M4A keeps its index at the end) are downloaded whole first.
 *   - pd_tick(): called by the app loop and by the shell's idle loop: hands a waiting stream to the
 *     player, saves the position of the episode that plays (every 10 s and at the end: played),
 *     restarts a stream the player ran out of, and schedules the background refresh (every 6 h,
 *     only with Wi-Fi up). */
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <utime.h>
#include "podcast_core.inc.c"
#ifndef NP_COVER
#define NP_COVER 160                  /* same as nowplaying.inc.c (sidecar cover size) */
#endif

#ifndef PD_DATA
#define PD_DATA "/usr/data/hibymod/appdata/podcasts"
#endif
#ifndef PD_CACHE_INT
#define PD_CACHE_INT "/usr/data/hibymod/cache/podcasts"
#endif
#define PD_MAXQ 40               /* download queue */
#define PD_TH 52                 /* row thumbnails (px) */
#define PD_NTH 40                /* thumbnails kept in memory while the app is open */
#define PD_REFRESH_S (6 * 3600)  /* background refresh period */
#define PD_STREAM_CAP (400LL << 20)   /* listening cache on the card */
#define PD_MAXDIR 100            /* directory rows of one list (search: the catalog's, then the directories') */
#ifndef PD_CATALOG
#define PD_CATALOG "/usr/data/hibymod/shell/podcasts/catalog.tsv"   /* tools/podcast_catalog.py */
#endif
extern char **environ;

static char pd_root[160] = "/usr/data/mnt/sd_0";   /* the card (tests: a folder) */
static char pd_data[160] = PD_DATA, pd_cint[160] = PD_CACHE_INT;
static const char *pd_netbin = "/usr/data/hibymod/shell/hibynet";
static char pd_catpath[200] = PD_CATALOG;
static char pd_ulang[8] = "es";                      /* the UI language (catalog codes): Apple's country */
#ifdef PD_HOST
static int pd_sd_ok(void) { return !access(pd_root, W_OK); }
static int mu_mem_avail_kb(void) { return 16384; }   /* PC tests: no memory guard */
#else
static int pd_sd_ok(void) { return sd_present(); }
#endif

static pthread_mutex_t pd_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pd_ncv = PTHREAD_COND_INITIALIZER, pd_dcv = PTHREAD_COND_INITIALIZER, pd_icv = PTHREAD_COND_INITIALIZER;
static volatile unsigned pd_gen;                     /* something visible changed */
static struct pd_subs *pd_S;                         /* subscriptions (loaded once, kept: ~110 KB) */
static struct pd_states *pd_T;                       /* episode states (~40 KB) */
static int pd_dirty_subs, pd_dirty_st;

/* ------------------------------------------------------------------ paths */
static void pd_cache_dir(char *o, int n) { if (pd_sd_ok()) snprintf(o, n, "%s/Podcasts/.byos", pd_root); else snprintf(o, n, "%s", pd_cint); }
static void pd_index_path(uint32_t id, char *o, int n) { char d[200]; pd_cache_dir(d, sizeof d); snprintf(o, n, "%s/%08x.eps", d, (unsigned)id); }
static void pd_img_path(const char *url, const char *ext, char *o, int n) { char d[200]; pd_cache_dir(d, sizeof d); snprintf(o, n, "%s/img/%08x%s", d, (unsigned)pd_hash(url), ext); }
static int pd_mkdir_p(const char *path)
{
    char t[600]; snprintf(t, sizeof t, "%s", path);
    for (char *p = t + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(t, 0755); *p = '/'; }
    return mkdir(t, 0755) && errno != EEXIST ? -1 : 0;
}
static void pd_dirs(void)
{
    char d[240]; pd_mkdir_p(pd_data);
    pd_cache_dir(d, sizeof d); pd_mkdir_p(d); strcat(d, "/img"); pd_mkdir_p(d);
    if (pd_sd_ok()) { snprintf(d, sizeof d, "%s/Podcasts/.stream", pd_root); pd_mkdir_p(d); }
}
static long long pd_free(const char *p) { struct statvfs v; return statvfs(p, &v) ? -1 : (long long)v.f_bavail * v.f_frsize; }
static long long pd_fsize(const char *p) { struct stat s; return stat(p, &s) ? -1 : (long long)s.st_size; }

/* ------------------------------------------------------------------ processes */
static void pd_lowprio(int nice)
{
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), nice);
#ifdef SYS_ioprio_set
    syscall(SYS_ioprio_set, 1, (int)syscall(SYS_gettid), nice >= 19 ? 3 << 13 : (2 << 13) | 7);
#endif
}
/* Ayudante que el usuario esta esperando (feed o busqueda de un podcast, descarga o
 * reproduccion en curso): el vigilante de memoria critica y hibyguard no deben cortarlo.
 * Mientras hay un trabajo en primer plano se le da oom_score_adj -700 (como al de la radio)
 * y se avisa al shell (pd_net_foreground) para que guard_tick no lo baje a 600. */
static volatile int pd_fg_net, pd_fg_dl;    /* un contador por hilo (net / dl): sin carreras */
static int pd_net_foreground(void) { return pd_fg_net > 0 || pd_fg_dl > 0; }
static void pd_helper_protect(pid_t pid)
{
    if (pid <= 0) return;
    char p[48]; snprintf(p, sizeof p, "/proc/%d/oom_score_adj", (int)pid);
    int f = open(p, O_WRONLY | O_CLOEXEC);
    if (f >= 0) { if (write(f, "-700", 4) != 4) {} close(f); }
}
/* hibynet with extra environment (NULL-terminated); errfd: its stderr (progress lines) */
static pid_t pd_spawn(char *const argv[], int *errfd, const char *const *extra, int protect)
{
    int fd[2] = { -1, -1 }; if (errfd && pipe(fd)) return -1;
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    if (errfd) { posix_spawn_file_actions_adddup2(&fa, fd[1], 2); posix_spawn_file_actions_addclose(&fa, fd[0]); posix_spawn_file_actions_addclose(&fa, fd[1]); }
    else posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    char *ev[100]; int ne = 0;
    for (char **e = environ; *e && ne < 90; e++) if (strncmp(*e, "HIBYNET_PART=", 13) && strncmp(*e, "HIBYNET_RESUME=", 15)) ev[ne++] = *e;
    ev[ne++] = (char *)"HIBYNET_UA=" PD_UA;
    for (int i = 0; extra && extra[i] && ne < 98; i++) ev[ne++] = (char *)extra[i];
    ev[ne] = 0;
    pid_t pid; int r = posix_spawn(&pid, argv[0], &fa, 0, argv, ev);
    posix_spawn_file_actions_destroy(&fa);
    if (errfd) { close(fd[1]); if (r) { close(fd[0]); return -1; } fcntl(fd[0], F_SETFL, O_NONBLOCK); *errfd = fd[0]; }
    if (!r && protect) pd_helper_protect(pid);
    return r ? -1 : pid;
}
static int pd_wait(pid_t pid)
{
    if (pid <= 0) return 99;
    int s; while (waitpid(pid, &s, 0) < 0) if (errno != EINTR) return 99;
    return WIFEXITED(s) ? WEXITSTATUS(s) : 98;
}
static int pd_get(const char *url, const char *out)
{
    char *argv[] = { (char *)pd_netbin, "get", (char *)url, (char *)out, 0 };
    unlink(out);
    int r = pd_wait(pd_spawn(argv, 0, 0, pd_net_foreground()));
    if (r) { char part[640]; snprintf(part, sizeof part, "%s.part", out); unlink(part); }
    return r;
}
static char *pd_slurp(const char *path, long max)
{
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
    char *b = n > 0 && n <= max ? malloc(n + 1) : 0;
    if (b && fread(b, 1, n, f) != (size_t)n) { free(b); b = 0; }
    if (b) b[n] = 0;
    fclose(f);
    return b;
}
/* Wi-Fi up = wlan0 has an IPv4 address */
static int pd_wifi_up(void)
{
#ifdef PD_HOST
    return 1;
#else
    struct ifaddrs *ia; int up = 0;
    if (getifaddrs(&ia)) return 0;
    for (struct ifaddrs *i = ia; i; i = i->ifa_next) if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && !strcmp(i->ifa_name, "wlan0") && (i->ifa_flags & IFF_UP)) up = 1;
    freeifaddrs(ia);
    return up;
#endif
}

/* ------------------------------------------------------------------ recent listens (last 3 played) */
/* recent.tsv: the last three episodes played, newest first (minute/second saved and shown on the
 * show card); state.tsv still keeps every episode's position. */
#define PD_RECN 3
struct pd_rec { uint32_t key, sub; int pos, dur; char title[PD_TITLE], show[128], img[PD_URL]; };
static struct pd_rec pd_rec[PD_RECN]; static int pd_nrec, pd_dirty_rec, pd_rec_loaded;
static void pd_rec_load(void)
{
    if (pd_rec_loaded) return;
    pd_rec_loaded = 1; pd_nrec = 0;
    char p[240]; snprintf(p, sizeof p, "%s/recent.tsv", pd_data);
    FILE *f = fopen(p, "rb"); if (!f) return;
    char l[1400];
    while (fgets(l, sizeof l, f) && pd_nrec < PD_RECN) {
        char *fl[8]; int k = pd_split(l, fl, 8); if (k < 7) continue;
        struct pd_rec *r = &pd_rec[pd_nrec]; memset(r, 0, sizeof *r);
        r->key = (uint32_t)strtoul(fl[0], 0, 16); r->sub = (uint32_t)strtoul(fl[1], 0, 16);
        r->pos = atoi(fl[2]); r->dur = atoi(fl[3]);
        fm_cpy(r->title, sizeof r->title, fl[4]); fm_cpy(r->show, sizeof r->show, fl[5]); fm_cpy(r->img, sizeof r->img, fl[6]);
        if (r->key) pd_nrec++;
    }
    fclose(f);
}
static void pd_rec_save(void)
{
    char p[240], tmp[300]; snprintf(p, sizeof p, "%s/recent.tsv", pd_data); snprintf(tmp, sizeof tmp, "%s.tmp", p);
    FILE *f = fopen(tmp, "wb"); if (!f) return;
    for (int i = 0; i < pd_nrec; i++) {
        const struct pd_rec *r = &pd_rec[i];
        fprintf(f, "%08x\t%08x\t%d\t%d\t", (unsigned)r->key, (unsigned)r->sub, r->pos, r->dur);
        pd_tsv(f, r->title, 0); pd_tsv(f, r->show, 0); pd_tsv(f, r->img, 1);
    }
    if (fclose(f) || rename(tmp, p)) unlink(tmp);
}
/* call with pd_mu not held */
static void pd_rec_touch(uint32_t key, uint32_t sub, int pos, int dur, const char *title, const char *show, const char *img)
{
    if (!key) return;
    pthread_mutex_lock(&pd_mu); pd_rec_load();
    int at = -1; for (int i = 0; i < pd_nrec; i++) if (pd_rec[i].key == key) { at = i; break; }
    if (at < 0) {
        if (pd_nrec < PD_RECN) { at = pd_nrec++; } else at = PD_RECN - 1;   /* drop the oldest */
    }
    if (at > 0) { struct pd_rec r = pd_rec[at]; for (int j = at; j > 0; j--) pd_rec[j] = pd_rec[j - 1]; pd_rec[0] = r; }
    struct pd_rec *r = &pd_rec[0];
    r->key = key; if (sub) r->sub = sub;
    if (pos >= 0) r->pos = pos;
    if (dur > 0) r->dur = dur;
    if (title && *title) fm_cpy(r->title, sizeof r->title, title);
    if (show && *show) fm_cpy(r->show, sizeof r->show, show);
    if (img && *img) fm_cpy(r->img, sizeof r->img, img);
    pd_dirty_rec = 1; pd_gen++;
    pd_rec_save(); pd_dirty_rec = 0;
    pthread_mutex_unlock(&pd_mu);
}
/* check recent.tsv (loaded) */
static void pd_rec_for_sub(uint32_t sub, int *pos, int *dur, char *title, int tn)
{
    if (pos) *pos = 0;
    if (dur) *dur = 0;
    if (title && tn) title[0] = 0;
    if (!sub) return;
    pthread_mutex_lock(&pd_mu); pd_rec_load();
    for (int i = 0; i < pd_nrec; i++) if (pd_rec[i].sub == sub && pd_rec[i].pos > 0) {
        if (pos) *pos = pd_rec[i].pos;
        if (dur) *dur = pd_rec[i].dur;
        if (title && tn) fm_cpy(title, tn, pd_rec[i].title);
        break;
    }
    pthread_mutex_unlock(&pd_mu);
}
/* data of a recent episode by key (drop-in after the shell restarted with audio still playing) */
static int pd_rec_info(uint32_t key, uint32_t *sub, int *pos, int *dur, char *img, int in)
{
    int ok = 0;
    if (sub) *sub = 0;
    if (pos) *pos = 0;
    if (dur) *dur = 0;
    if (img && in) img[0] = 0;
    if (!key) return 0;
    pthread_mutex_lock(&pd_mu); pd_rec_load();
    for (int i = 0; i < pd_nrec; i++) if (pd_rec[i].key == key) {
        if (sub) *sub = pd_rec[i].sub;
        if (pos) *pos = pd_rec[i].pos;
        if (dur) *dur = pd_rec[i].dur;
        if (img && in) fm_cpy(img, in, pd_rec[i].img);
        ok = 1; break;
    }
    pthread_mutex_unlock(&pd_mu);
    return ok;
}

/* ------------------------------------------------------------------ stores */
static int pd_load(void)
{
    if (!pd_S) { struct pd_subs *s = calloc(1, sizeof *s); if (!s) return 0; char p[240]; snprintf(p, sizeof p, "%s/subs.tsv", pd_data); pd_subs_load(p, s); pd_S = s; }
    if (!pd_T) { struct pd_states *t = calloc(1, sizeof *t); if (!t) return 0; char p[240]; snprintf(p, sizeof p, "%s/state.tsv", pd_data); pd_st_load(p, t); pd_T = t; }
    pd_rec_load();
    return 1;
}
/* call with pd_mu held */
static void pd_save_locked(void)
{
    char p[240];
    if (pd_dirty_subs && pd_S) { pd_mkdir_p(pd_data); snprintf(p, sizeof p, "%s/subs.tsv", pd_data); if (!pd_subs_save(p, pd_S)) pd_dirty_subs = 0; }
    if (pd_dirty_st && pd_T) { pd_mkdir_p(pd_data); snprintf(p, sizeof p, "%s/state.tsv", pd_data); if (!pd_st_save(p, pd_T)) pd_dirty_st = 0; }
    if (pd_dirty_rec && pd_rec_loaded) { pd_mkdir_p(pd_data); pd_rec_save(); pd_dirty_rec = 0; }
}
static void pd_save(void) { pthread_mutex_lock(&pd_mu); pd_save_locked(); pthread_mutex_unlock(&pd_mu); }
/* state of an episode (copy; zeros if none) */
static struct pd_st pd_state(uint32_t key)
{
    struct pd_st r = { 0 };
    pthread_mutex_lock(&pd_mu); struct pd_st *s = pd_T ? pd_st_get(pd_T, key, 0) : 0; if (s) r = *s; pthread_mutex_unlock(&pd_mu);
    return r;
}
static void pd_state_set(uint32_t key, int pos_s, int dur_s, int played)   /* played: -1 keep */
{
    pthread_mutex_lock(&pd_mu);
    struct pd_st *s = pd_T ? pd_st_put(pd_T, key, (uint32_t)time(0)) : 0;
    if (s) {
        if (pos_s >= 0) s->pos = (uint32_t)pos_s;
        if (dur_s > 0) s->dur = (uint32_t)dur_s;
        s->flags |= PDS_STARTED;
        if (played == 1) { s->flags |= PDS_PLAYED; s->pos = 0; }
        else if (played == 0) { s->flags &= (uint8_t)~(PDS_PLAYED | PDS_STARTED); s->pos = 0; }
        pd_dirty_st = 1;
        pd_rec_load();
        for (int i = 0; i < pd_nrec; i++) if (pd_rec[i].key == key) {   /* keep the recent card in step */
            if (played >= 0) pd_rec[i].pos = 0;
            else if (pos_s >= 0) pd_rec[i].pos = pos_s;
            if (dur_s > 0) pd_rec[i].dur = dur_s;
            pd_dirty_rec = 1;
            break;
        }
    }
    pd_gen++;
    pthread_mutex_unlock(&pd_mu);
}
/* files.tsv: key -> downloaded file (the Downloads page, progress of files played from there) */
static void pd_files_add(uint32_t key, const char *path)
{
    char p[240]; snprintf(p, sizeof p, "%s/files.tsv", pd_data);
    FILE *f = fopen(p, "ab"); if (!f) return;
    fprintf(f, "%08x\t%s\n", (unsigned)key, path); fclose(f);
}
/* the key of a downloaded file (0 if unknown); drops entries whose file is gone */
static uint32_t pd_files_key(const char *path)
{
    char p[240]; snprintf(p, sizeof p, "%s/files.tsv", pd_data);
    FILE *f = fopen(p, "rb"); if (!f) return 0;
    char l[600]; uint32_t k = 0;
    while (fgets(l, sizeof l, f)) { char *t = strchr(l, '\t'); if (!t) continue; t[strcspn(t, "\r\n")] = 0; if (!strcmp(t + 1, path)) k = (uint32_t)strtoul(l, 0, 16); }
    fclose(f);
    return k;
}

/* ------------------------------------------------------------------ jobs (net thread) */
enum { PJ_DIR, PJ_FEED, PJ_IMG, PJ_REFRESH, PJ_OPML, PJ_UPNEXT };
struct pd_job { int type, slot, bg; uint32_t id; char arg[PD_URL]; struct pd_job *next; };
static struct pd_job *pd_jq;
static int pd_threads;
/* directory lists: 0 = search results (the catalog's at once, the directories' merged as they
 * answer), 1 = Discover (rows of the catalog: ci; or fyyd's popular shows without it), 2 = a source
 * the user added (Discover › Sources) */
#define PD_NLIST 3
struct pd_list { int state /* 0 nothing, 1 loading (rows may be there already), 2 done, 3 error, 4 it is a feed */, n; unsigned gen; char q[PD_URL]; struct pd_dir *it; int *ci; };
static struct pd_list pd_ls[PD_NLIST];
static unsigned pd_lgen[PD_NLIST];
/* covers: their own thread and queue (newest first: what is on screen now), so a search or a show
 * never waits behind a screenful of pictures */
struct pd_ij { struct pd_ij *next; char url[PD_URL]; };
static struct pd_ij *pd_iq; static int pd_iqn; static volatile int pd_img_busy;
/* the catalog that ships with ByOS (read while the app is open) and the sources */
static struct pd_cat pd_C; static int pd_C_st;           /* 0 not read, 1 read, -1 none */
static struct pd_srcs pd_SR; static int pd_SR_ok;
/* the show the UI shows: its feed is (re)read into the index, the UI reloads it on show_gen */
static struct { uint32_t id; int state /* 0, 1 loading, 2 ok, 3 error, 4 not a feed */; unsigned gen; char url[PD_URL]; } pd_shw;
static volatile int pd_refreshing, pd_ref_done, pd_ref_total;
static double pd_last_bg_check; static int64_t pd_last_refresh;
/* "Up next": the newest unplayed episodes of all the shows */
#define PD_NUP 12
struct pd_up { struct pd_ep e; uint32_t sub; };
static struct pd_up *pd_upv; static int pd_nup, pd_up_state; static unsigned pd_up_gen;

static void *pd_net_main(void *a);
static void *pd_dl_main(void *a);
static void *pd_img_main(void *a);
static void pd_threads_start(void)
{
    if (pd_threads) return;
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 256 << 10); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    if (!pthread_create(&t, &at, pd_net_main, 0) && !pthread_create(&t, &at, pd_dl_main, 0) && !pthread_create(&t, &at, pd_img_main, 0)) pd_threads = 1;
    pthread_attr_destroy(&at);
}
static void pd_img_add(const char *url)
{
    pthread_mutex_lock(&pd_mu);
    for (struct pd_ij *j = pd_iq; j; j = j->next) if (!strcmp(j->url, url)) { pthread_mutex_unlock(&pd_mu); return; }
    struct pd_ij *j = calloc(1, sizeof *j);
    if (j) {
        snprintf(j->url, sizeof j->url, "%s", url); j->next = pd_iq; pd_iq = j;
        if (++pd_iqn > 120) {                                  /* long gone from the screen: forget the oldest */
            struct pd_ij **q = &pd_iq; while ((*q)->next) q = &(*q)->next;
            free(*q); *q = 0; pd_iqn--;
        }
        pthread_cond_signal(&pd_icv);
    }
    pthread_mutex_unlock(&pd_mu);
}
/* user jobs (a search, a show) before the rest (refresh, OPML, up next), background work last */
static int pd_job_prio(const struct pd_job *j) { return j->bg ? 2 : j->type == PJ_DIR || j->type == PJ_FEED ? 0 : 1; }
static void pd_job_add(int type, int slot, uint32_t id, const char *arg, int bg)
{
    pd_threads_start();
    if (type == PJ_IMG) { if (arg && *arg) pd_img_add(arg); return; }
    struct pd_job *j = calloc(1, sizeof *j); if (!j) return;
    j->type = type; j->slot = slot; j->id = id; j->bg = bg; snprintf(j->arg, sizeof j->arg, "%s", arg ? arg : "");
    pthread_mutex_lock(&pd_mu);
    struct pd_job **q = &pd_jq; int pr = pd_job_prio(j);
    while (*q && pd_job_prio(*q) <= pr) q = &(*q)->next;
    j->next = *q; *q = j;
    pthread_cond_signal(&pd_ncv);
    pthread_mutex_unlock(&pd_mu);
}
/* the catalog and the sources */
static void pd_cat_open(void) { if (!pd_C_st) pd_C_st = pd_cat_load(pd_catpath, &pd_C) > 0 ? 1 : -1; }
static void pd_cat_close(void) { pd_cat_free(&pd_C); pd_C_st = 0; }
static void pd_srcs_path(char *o, int n) { snprintf(o, n, "%s/sources.tsv", pd_data); }
static void pd_srcs_get(void) { if (!pd_SR_ok) { char p[240]; pd_srcs_path(p, sizeof p); pd_srcs_load(p, &pd_SR); pd_SR_ok = 1; } }
static int pd_srcs_put(void) { char p[240]; pd_mkdir_p(pd_data); pd_srcs_path(p, sizeof p); pthread_mutex_lock(&pd_mu); int r = pd_srcs_save(p, &pd_SR); pthread_mutex_unlock(&pd_mu); return r; }
static int pd_dir_on(int k) { pthread_mutex_lock(&pd_mu); int r = pd_SR_ok ? pd_SR.on[k] : 1; pthread_mutex_unlock(&pd_mu); return r; }
/* a new list for slot: empties it, returns its generation (the job that fills it carries it) */
static unsigned pd_list_begin(int slot, const char *q, int state)
{
    pthread_mutex_lock(&pd_mu);
    struct pd_list *l = &pd_ls[slot];
    if (!l->it) l->it = malloc(sizeof *l->it * PD_MAXDIR);
    free(l->ci); l->ci = 0;
    l->n = 0; l->state = state; snprintf(l->q, sizeof l->q, "%s", q ? q : "");
    unsigned g = ++pd_lgen[slot]; pd_gen++;
    pthread_mutex_unlock(&pd_mu);
    return g;
}
/* one directory request into it[] (capacity max); -1 no answer */
static int pd_dir_get_json(const char *url, const char *tmp, int (*parse)(const char *, struct pd_dir *, int), struct pd_dir *it, int max)
{
    int n = -1;
    if (!pd_get(url, tmp)) { char *js = pd_slurp(tmp, 2 << 20); if (js) n = parse(js, it, max); free(js); }
    unlink(tmp);
    return n;
}
/* merges rows into list slot if it is still the one the UI wants; final: the last source */
static void pd_list_publish(int slot, unsigned g, const struct pd_dir *add, int m, int final, int any_ok)
{
    pthread_mutex_lock(&pd_mu);
    struct pd_list *l = &pd_ls[slot];
    if ((unsigned)g == pd_lgen[slot] && l->it) {
        if (m > 0) l->n = pd_dir_merge(l->it, l->n, PD_MAXDIR, add, m);
        if (final) l->state = l->n > 0 || any_ok ? 2 : 3;
        pd_gen++;
    }
    pthread_mutex_unlock(&pd_mu);
}
static void pd_run_dir(struct pd_job *j)
{
    struct pd_dir *it = malloc(sizeof *it * PD_MAXDIR); int n = -1;
    char u[PD_URL + 200], tmp[240]; snprintf(tmp, sizeof tmp, "%s/q.json", pd_cint); pd_mkdir_p(pd_cint);
    /* the cache lives on the card: without it (lent to a computer over USB, measured 15-12) the
     * answer goes to RAM, it is a few KB and is read at once */
    if (access(pd_cint, W_OK)) { mkdir("/tmp/hibymod", 0755); snprintf(tmp, sizeof tmp, "/tmp/hibymod/pd_q.json"); }
    if (!it) { pd_list_publish(j->slot, j->id, 0, 0, 1, 0); return; }
    if (j->slot == 0) {
        /* search: Apple's directory and fyyd, each merged as it answers (the catalog's rows are
         * there already); gpodder.net when both found nothing */
        int any = 0, found = 0;
        if (pd_dir_on(PDS_APPLE)) {
            pd_itunes_search_url(j->arg, pd_ulang, u, sizeof u);
            n = pd_dir_get_json(u, tmp, pd_dir_parse_itunes, it, PD_MAXDIR);
            if (n >= 0) { any = 1; found += n; pd_list_publish(0, j->id, it, n, 0, 1); }
        }
        if (pd_dir_on(PDS_FYYD)) {
            pd_fyyd_search_url(j->arg, u, sizeof u);
            n = pd_dir_get_json(u, tmp, pd_dir_parse_fyyd, it, PD_MAXDIR);
            if (n >= 0) { any = 1; found += n; pd_list_publish(0, j->id, it, n, 0, 1); }
        }
        if (!found && pd_dir_on(PDS_GPODDER)) {
            pd_gpodder_search_url(j->arg, u, sizeof u);
            n = pd_dir_get_json(u, tmp, pd_dir_parse_gpodder, it, PD_MAXDIR);
            if (n >= 0) { any = 1; pd_list_publish(0, j->id, it, n, 0, 1); }
        }
        pd_list_publish(0, j->id, 0, 0, 1, any);
    } else if (j->slot == 1) {
        /* Discover without the catalog: fyyd's popular shows in the language */
        pd_fyyd_hot_url(j->arg, u, sizeof u);
        n = pd_dir_get_json(u, tmp, pd_dir_parse_fyyd, it, PD_MAXDIR);
        if (n >= 0) pd_list_publish(1, j->id, it, n, 0, 1);
        if (n < 8 && j->arg[0]) {                           /* few shows in this language: the whole directory */
            pd_fyyd_hot_url("", u, sizeof u);
            int m = pd_dir_get_json(u, tmp, pd_dir_parse_fyyd, it, PD_MAXDIR);
            if (m >= 0) { pd_list_publish(1, j->id, it, m, 0, 1); if (n < 0) n = m; }
        }
        pd_list_publish(1, j->id, 0, 0, 1, n >= 0);
    } else {
        /* a source the user added: OPML, a list of addresses or a directory's JSON */
        char lp[240]; snprintf(lp, sizeof lp, "%s.list", tmp);
        int r = pd_get(j->arg, lp) ? -1 : pd_list_parse(lp, it, PD_MAXDIR);
        unlink(lp);
        if (r == -2) { pthread_mutex_lock(&pd_mu); if (j->id == pd_lgen[2]) { pd_ls[2].state = 4; pd_gen++; } pthread_mutex_unlock(&pd_mu); }
        else { if (r > 0) pd_list_publish(2, j->id, it, r, 0, 1); pd_list_publish(2, j->id, 0, 0, 1, r >= 0); }
    }
    free(it);
}
/* fetch + parse one feed into its index; for a subscription, update it. Returns 1 ok, 0 no
 * connection, -1 not a feed */
static int pd_fetch_feed(const char *url, uint32_t id, int *nnew_out)
{
    char tmp[240], idx[240]; snprintf(tmp, sizeof tmp, "%s/feed.%08x.xml", pd_cint, (unsigned)id);
    pd_mkdir_p(pd_cint);
    if (pd_sd_ok()) { char d[200]; pd_cache_dir(d, sizeof d); snprintf(tmp, sizeof tmp, "%s/feed.%08x.xml", d, (unsigned)id); }   /* big feeds: on the card */
    pd_index_path(id, idx, sizeof idx);
    if (pd_get(url, tmp)) { unlink(tmp); return 0; }
    struct pd_ep *eps = malloc(sizeof *eps * PD_MAXEP); struct pd_feed *f = malloc(sizeof *f);
    int n = eps && f ? pd_feed_parse_path(tmp, url, f, eps, PD_MAXEP) : -2;
    unlink(tmp);
    int r = n == -2 ? 0 : n < 0 ? -1 : 1;
    if (n >= 0) {
        pd_index_write(idx, f, eps, n);
        pthread_mutex_lock(&pd_mu);
        int i = pd_S ? pd_sub_find(pd_S, id) : -1;
        if (i >= 0) { pd_sub_update(&pd_S->s[i], f, eps, n, (int64_t)time(0)); pd_dirty_subs = 1; if (nnew_out) *nnew_out = pd_S->s[i].nnew; }
        pd_gen++;
        pthread_mutex_unlock(&pd_mu);
    } else {
        pthread_mutex_lock(&pd_mu);
        int i = pd_S ? pd_sub_find(pd_S, id) : -1;
        if (i >= 0) { pd_S->s[i].err = n == -2 || r == 0 ? 1 : 2; pd_dirty_subs = 1; }
        pthread_mutex_unlock(&pd_mu);
    }
    free(eps); free(f);
    return r;
}
static void pd_run_upnext(void)
{
    struct pd_up *v = calloc(PD_NUP, sizeof *v); int n = 0;
    struct pd_ep *e = malloc(sizeof *e * 3);
    pthread_mutex_lock(&pd_mu); int ns = pd_S ? pd_S->n : 0; uint32_t ids[PD_MAXSUB]; for (int i = 0; i < ns; i++) ids[i] = pd_S->s[i].id; pthread_mutex_unlock(&pd_mu);
    int64_t old = (int64_t)time(0) - 45 * 86400;
    for (int s = 0; v && e && s < ns; s++) {
        char p[240]; pd_index_path(ids[s], p, sizeof p);
        int m = pd_index_read(p, 0, e, 3);
        for (int k = 0; k < m; k++) {
            if (e[k].date < old) break;
            struct pd_st st = pd_state(e[k].key);
            if (st.flags & PDS_PLAYED) continue;
            /* insert by date (newest first), at most PD_NUP */
            int at = n; while (at > 0 && v[at - 1].e.date < e[k].date) at--;
            if (at >= PD_NUP) continue;
            if (n < PD_NUP) n++;
            memmove(&v[at + 1], &v[at], sizeof *v * (size_t)(n - 1 - at));
            v[at].e = e[k]; v[at].sub = ids[s];
            break;                                            /* one per show */
        }
    }
    free(e);
    pthread_mutex_lock(&pd_mu); free(pd_upv); pd_upv = v; pd_nup = v ? n : 0; pd_up_state = 2; pd_up_gen++; pd_gen++; pthread_mutex_unlock(&pd_mu);
}
static void pd_run_urgent(void);
static void pd_run_refresh(int bg)
{
    uint32_t *ids = malloc(sizeof *ids * PD_MAXSUB); char (*urls)[PD_URL] = malloc(PD_URL * PD_MAXSUB);
    if (!ids || !urls) { free(ids); free(urls); return; }
    pthread_mutex_lock(&pd_mu); int ns = pd_S ? pd_S->n : 0;
    for (int i = 0; i < ns; i++) { ids[i] = pd_S->s[i].id; snprintf(urls[i], PD_URL, "%s", pd_S->s[i].url); }
    pd_refreshing = 1; pd_ref_done = 0; pd_ref_total = ns; pd_gen++;
    pthread_mutex_unlock(&pd_mu);
    int news = 0, fails = 0;
    for (int i = 0; i < ns; i++) {
        if (bg && !pd_wifi_up()) break;
        pd_run_urgent();
        int nn = 0, r = pd_fetch_feed(urls[i], ids[i], &nn);
        news += nn; fails += r <= 0; pd_ref_done = i + 1; pd_gen++;
    }
    free(ids); free(urls);
    pthread_mutex_lock(&pd_mu); pd_refreshing = 0; pd_last_refresh = (int64_t)time(0); pd_save_locked(); pd_gen++; pthread_mutex_unlock(&pd_mu);
    { char p[240]; snprintf(p, sizeof p, "%s/last_refresh", pd_data); FILE *f = fopen(p, "wb"); if (f) { fprintf(f, "%lld\n", (long long)pd_last_refresh); fclose(f); } }
    lg("podcasts: actualizados %d programas (%d con episodios nuevos, %d fallos)%s", ns, news, fails, bg ? " en segundo plano" : "");
    pd_run_upnext();
}
static void pd_img_fetch(const char *url)
{
    char raw[240], jpg[240], th[260]; pd_img_path(url, ".raw", raw, sizeof raw);
    if (!access(raw, F_OK)) return;
    snprintf(jpg, sizeof jpg, "%.*s.jpg", (int)strlen(raw) - 4, raw); snprintf(th, sizeof th, "%.*s.thumb.raw", (int)strlen(raw) - 4, raw);
    char *argv[] = { (char *)pd_netbin, "cover-get", (char *)url, jpg, "160", 0 };
    int rc = pd_wait(pd_spawn(argv, 0, 0, 0));
    if (!rc) rename(th, raw);
    else { FILE *o = fopen(raw, "wb"); if (o) fclose(o); }          /* empty: known to have no picture */
    unlink(jpg); unlink(th);
}
static void pd_opml_cb(void *u, const char *url, const char *title)
{
    int *added = u;
    pthread_mutex_lock(&pd_mu);
    int had = pd_S->n; struct pd_sub *s = pd_sub_add(pd_S, url, title, "", "");
    if (s && pd_S->n > had) { (*added)++; pd_dirty_subs = 1; }
    pthread_mutex_unlock(&pd_mu);
}
static volatile int pd_opml_result = -2;              /* last import: shows added (-1 unreadable) */
static void pd_run_job(struct pd_job *j)
{
    int fg = !j->bg; if (fg) pd_fg_net++;
    switch (j->type) {
    case PJ_DIR: pd_run_dir(j); break;
    case PJ_FEED: {
        int r = pd_fetch_feed(j->arg, j->id, 0);
        pthread_mutex_lock(&pd_mu);
        if (pd_shw.id == j->id) { pd_shw.state = r > 0 ? 2 : r < 0 ? 4 : 3; pd_shw.gen++; }
        pd_gen++; pd_save_locked();
        pthread_mutex_unlock(&pd_mu);
        if (r > 0 && j->slot) pd_run_upnext();
        break; }
    case PJ_REFRESH: pd_run_refresh(j->bg); break;
    case PJ_UPNEXT: pd_run_upnext(); break;
    case PJ_OPML: {
        int added = 0, n = pd_opml_read(j->arg, pd_opml_cb, &added);
        pd_opml_result = n < 0 ? -1 : added;
        pd_save();
        lg("podcasts: OPML %s: %d programas, %d nuevos", j->arg, n, added);
        if (added) pd_run_refresh(0); else { pthread_mutex_lock(&pd_mu); pd_gen++; pthread_mutex_unlock(&pd_mu); }
        break; }
    }
    if (fg) pd_fg_net--;
}
/* while a refresh goes through the shows: what the user asks meanwhile (a search, a show) runs
 * between two feeds instead of after all of them */
static void pd_run_urgent(void)
{
    for (;;) {
        pthread_mutex_lock(&pd_mu);
        struct pd_job *j = pd_jq;
        if (!j || pd_job_prio(j) != 0) { pthread_mutex_unlock(&pd_mu); return; }
        pd_jq = j->next;
        pthread_mutex_unlock(&pd_mu);
        pd_run_job(j); free(j);
    }
}
static void *pd_net_main(void *a)
{
    (void)a; pd_lowprio(5);
    for (;;) {
        pthread_mutex_lock(&pd_mu);
        while (!pd_jq) pthread_cond_wait(&pd_ncv, &pd_mu);
        struct pd_job *j = pd_jq; pd_jq = j->next;
        pthread_mutex_unlock(&pd_mu);
        if (j->bg) pd_lowprio(19);
        pd_dirs();                                    /* the card may have come back since the app opened (15-12: no folders = no feed, no covers) */
        pd_run_job(j);
        if (j->bg) pd_lowprio(5);
        free(j);
    }
    return 0;
}
static void *pd_img_main(void *a)
{
    (void)a; pd_lowprio(7);
    for (;;) {
        pthread_mutex_lock(&pd_mu);
        while (!pd_iq) pthread_cond_wait(&pd_icv, &pd_mu);
        struct pd_ij *j = pd_iq; pd_iq = j->next; pd_iqn--; pd_img_busy = 1;
        pthread_mutex_unlock(&pd_mu);
        pd_img_fetch(j->url);
        pthread_mutex_lock(&pd_mu); pd_img_busy = 0; pd_gen++; pthread_mutex_unlock(&pd_mu);
        free(j);
    }
    return 0;
}

/* ------------------------------------------------------------------ downloads (dl thread) */
enum { PQ_QUEUED, PQ_RUN, PQ_DONE, PQ_FAIL, PQ_CANCEL };
struct pd_dl {
    uint32_t key, sub; int dur, uid; uint8_t state, stream, err, cancel;   /* err: 1 net, 2 space, 3 no card */
    long long got, total, size;
    char url[PD_URL], dest[480], title[PD_TITLE], show[128], img[PD_URL];
};
static struct pd_dl pd_q[PD_MAXQ]; static int pd_nq, pd_uid;
static void pd_q_save_locked(void)
{
    char p[240]; snprintf(p, sizeof p, "%s/queue.tsv", pd_data);
    FILE *f = fopen(p, "wb"); if (!f) return;
    for (int i = 0; i < pd_nq; i++) {
        const struct pd_dl *d = &pd_q[i];
        if (d->stream || (d->state != PQ_QUEUED && d->state != PQ_RUN)) continue;   /* only downloads the user asked for survive a restart */
        fprintf(f, "%08x\t%08x\t%d\t%lld\t", (unsigned)d->key, (unsigned)d->sub, d->dur, d->size);
        pd_tsv(f, d->url, 0); pd_tsv(f, d->dest, 0); pd_tsv(f, d->title, 0); pd_tsv(f, d->show, 0); pd_tsv(f, d->img, 1);
    }
    fclose(f);
}
static void pd_q_load(void)
{
    static int done; if (done) return; done = 1;
    char p[240]; snprintf(p, sizeof p, "%s/queue.tsv", pd_data);
    FILE *f = fopen(p, "rb"); if (!f) return;
    char *l = malloc(2048);
    while (l && fgets(l, 2048, f) && pd_nq < PD_MAXQ) {
        char *fl[10]; int k = pd_split(l, fl, 10); if (k < 9) continue;
        struct pd_dl *d = &pd_q[pd_nq]; memset(d, 0, sizeof *d);
        d->key = (uint32_t)strtoul(fl[0], 0, 16); d->sub = (uint32_t)strtoul(fl[1], 0, 16); d->dur = atoi(fl[2]); d->size = atoll(fl[3]);
        fm_cpy(d->url, sizeof d->url, fl[4]); fm_cpy(d->dest, sizeof d->dest, fl[5]); fm_cpy(d->title, sizeof d->title, fl[6]); fm_cpy(d->show, sizeof d->show, fl[7]); fm_cpy(d->img, sizeof d->img, fl[8]);
        d->uid = ++pd_uid; d->state = PQ_QUEUED;
        if (d->key && d->url[0]) pd_nq++;
    }
    free(l); fclose(f);
}
static int pd_q_find_locked(uint32_t key) { for (int i = 0; i < pd_nq; i++) if (pd_q[i].key == key) return i; return -1; }
static void pd_q_compact_locked(void)
{
    /* finished entries go when the queue fills (newest kept) */
    if (pd_nq < PD_MAXQ) return;
    int w = 0; for (int i = 0; i < pd_nq; i++) if (pd_q[i].state == PQ_QUEUED || pd_q[i].state == PQ_RUN || i >= pd_nq - 8) pd_q[w++] = pd_q[i];
    pd_nq = w;
}
/* a copy of the queue entry of an episode (0 if none) */
static int pd_q_get(uint32_t key, struct pd_dl *o)
{
    pthread_mutex_lock(&pd_mu); int i = pd_q_find_locked(key); if (i >= 0 && o) *o = pd_q[i]; pthread_mutex_unlock(&pd_mu);
    return i >= 0;
}
/* the episode's files: downloaded (show folder) and listening cache */
static void pd_paths(const char *show, const struct pd_ep *e, char *dl, char *st, int n) { if (dl) pd_ep_path(pd_root, show, e, dl, n); if (st) pd_stream_path(pd_root, e, st, n); }
static int pd_is_downloaded(const char *show, const struct pd_ep *e) { char p[600]; pd_paths(show, e, p, 0, sizeof p); return !access(p, R_OK); }
static int pd_stream_complete(uint32_t key) { char m[300]; pd_stream_mark(pd_root, key, m, sizeof m); return !access(m, F_OK); }
/* sidecar beside an episode file: episode title and show, for Now Playing (np_read_meta) */
static void pd_meta_path(const char *path, char *o, int n) { snprintf(o, n, "%s.meta", path); }
static void pd_meta_clean(const char *s, char *o, int n)
{
    int k = 0; for (; s && *s && k < n - 1; s++) { char c = *s; if (c == '\r' || c == '\n' || c == '\t') c = ' '; o[k++] = c; }
    while (k > 0 && o[k - 1] == ' ') k--;
    o[k] = 0;
}
static void pd_meta_write(const char *path, const char *show, const char *title, int dur_s)
{
    if (!path || !path[0] || !title || !title[0]) return;
    char mp[620], t[PD_TITLE + 1], s[129];
    pd_meta_path(path, mp, sizeof mp); pd_meta_clean(title, t, sizeof t); pd_meta_clean(show ? show : "", s, sizeof s);
    FILE *f = fopen(mp, "wb"); if (!f) return;
    fprintf(f, "%s\n%s\n%d\n", t, s, dur_s > 0 ? dur_s : 0); fclose(f);
}
/* queue a download (stream: the listening cache, first in line). 1 queued, 0 already, <0 error */
static int pd_enqueue(const struct pd_ep *e, uint32_t sub, const char *show, const char *img, int stream)
{
    if (!pd_sd_ok()) return -3;
    pd_dirs(); pd_q_load(); pd_threads_start();
    pthread_mutex_lock(&pd_mu);
    int i = pd_q_find_locked(e->key);
    if (i >= 0 && (pd_q[i].state == PQ_QUEUED || pd_q[i].state == PQ_RUN)) {
        if (!stream && pd_q[i].stream) { pd_q[i].stream = 0; pd_paths(show, e, pd_q[i].dest, 0, sizeof pd_q[i].dest); }   /* keep it: becomes a download */
        pthread_mutex_unlock(&pd_mu); return 0;
    }
    if (i < 0) { pd_q_compact_locked(); if (pd_nq >= PD_MAXQ) { pthread_mutex_unlock(&pd_mu); return -1; } i = pd_nq++; }
    struct pd_dl *d = &pd_q[i]; memset(d, 0, sizeof *d);
    d->key = e->key; d->sub = sub; d->dur = e->dur; d->size = e->size; d->stream = (uint8_t)stream; d->uid = ++pd_uid; d->state = PQ_QUEUED;
    fm_cpy(d->url, sizeof d->url, e->url); fm_cpy(d->title, sizeof d->title, e->title); fm_cpy(d->show, sizeof d->show, show); fm_cpy(d->img, sizeof d->img, img ? img : "");
    pd_paths(show, e, stream ? 0 : d->dest, stream ? d->dest : 0, sizeof d->dest);
    if (stream && i > 0) { struct pd_dl t = *d; memmove(&pd_q[1], &pd_q[0], sizeof *d * (size_t)i); pd_q[0] = t; }   /* listening goes first */
    pd_q_save_locked();
    pthread_cond_broadcast(&pd_dcv); pd_gen++;
    pthread_mutex_unlock(&pd_mu);
    return 1;
}
static void pd_cancel(uint32_t key)
{
    pthread_mutex_lock(&pd_mu);
    int i = pd_q_find_locked(key);
    if (i >= 0) { if (pd_q[i].state == PQ_RUN) pd_q[i].cancel = 1; else if (pd_q[i].state == PQ_QUEUED) pd_q[i].state = PQ_CANCEL; pd_q_save_locked(); pd_gen++; }
    pthread_mutex_unlock(&pd_mu);
}
/* listening cache over its cap: the least recently used files go (never `keep`) */
static void pd_stream_trim(const char *keep)
{
    char dir[240]; snprintf(dir, sizeof dir, "%s/Podcasts/.stream", pd_root);
    for (int guard = 0; guard < 64; guard++) {
        DIR *d = opendir(dir); if (!d) return;
        long long tot = 0; time_t oldest = 0; char victim[300] = ""; struct dirent *e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.' || strstr(e->d_name, ".ok") || strstr(e->d_name, ".meta")) continue;
            char p[300]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name); struct stat s;
            if (stat(p, &s)) continue;
            tot += s.st_size;
            if (strcmp(p, keep ? keep : "") && (!victim[0] || s.st_mtime < oldest)) { oldest = s.st_mtime; snprintf(victim, sizeof victim, "%s", p); }
        }
        closedir(d);
        if (tot <= PD_STREAM_CAP || !victim[0]) return;
        unlink(victim);
        char m[310], x[340]; snprintf(m, sizeof m, "%.*s.ok", (int)(strrchr(victim, '.') - victim), victim); unlink(m);
        pd_meta_path(victim, x, sizeof x); unlink(x);
    }
}
static void pd_show_cover(const char *dest, const char *img)
{
    if (!img || !img[0]) return;
    char c[500]; snprintf(c, sizeof c, "%s", dest); char *s = strrchr(c, '/'); if (!s) return;
    snprintf(s, sizeof c - (size_t)(s - c), "/cover.jpg");
    if (!access(c, F_OK)) return;
    char *argv[] = { (char *)pd_netbin, "cover-get", (char *)img, c, "500", 0 };
    pd_wait(pd_spawn(argv, 0, 0, 0));
    char th[520]; snprintf(th, sizeof th, "%.*s.thumb.raw", (int)strlen(c) - 4, c); unlink(th);
}
/* sidecar cover for a streamed episode: <audio>.cover (RGB565 NP_COVER x NP_COVER) made from the
 * show's 160 px cache image, so Now Playing always has artwork even in the shared .stream folder */
static uint16_t pd_mix565(uint16_t c, uint16_t d, unsigned a)
{
    unsigned na = 255 - a;
    return (uint16_t)((((c >> 11) * a + (d >> 11) * na) / 255) << 11 | (((((c >> 5) & 63) * a + ((d >> 5) & 63) * na) / 255) << 5) | (((c & 31) * a + (d & 31) * na) / 255));
}
static void pd_cover_sidecar(const char *dest, const char *img)
{
    if (!dest || !dest[0] || !img || !img[0] || !strstr(dest, "/.stream/")) return;
    char cov[540]; snprintf(cov, sizeof cov, "%s.cover", dest);
    if (!access(cov, R_OK)) return;
    char raw[260]; pd_img_path(img, ".raw", raw, sizeof raw);
    long long sz = pd_fsize(raw);
    if (sz != 96 * 96 * 2) { if (sz == 0) pd_img_add(img); return; }
    FILE *f = fopen(raw, "rb"); if (!f) return;
    uint16_t *src = malloc(96 * 96 * 2), *dst = malloc(NP_COVER * NP_COVER * 2);
    if (!src || !dst || fread(src, 2, 96 * 96, f) != 96 * 96) { fclose(f); free(src); free(dst); return; }
    fclose(f);
    for (int y = 0; y < NP_COVER; y++) {
        float sy = (y + .5f) * 96 / NP_COVER - .5f; if (sy < 0) sy = 0;
        int y0 = (int)sy, y1 = y0 + 1 < 96 ? y0 + 1 : y0; unsigned fy = (unsigned)((sy - y0) * 255);
        for (int x = 0; x < NP_COVER; x++) {
            float sx = (x + .5f) * 96 / NP_COVER - .5f; if (sx < 0) sx = 0;
            int xa = (int)sx, xb = xa + 1 < 96 ? xa + 1 : xa; unsigned fx = (unsigned)((sx - xa) * 255);
            uint16_t a = pd_mix565(src[y0 * 96 + xb], src[y0 * 96 + xa], fx), b = pd_mix565(src[y1 * 96 + xb], src[y1 * 96 + xa], fx);
            dst[y * NP_COVER + x] = pd_mix565(b, a, fy);
        }
    }
    free(src);
    char tmp[600]; snprintf(tmp, sizeof tmp, "%s.tmp", cov);
    FILE *o = fopen(tmp, "wb"); int ok = o && fwrite(dst, 2, NP_COVER * NP_COVER, o) == NP_COVER * NP_COVER;
    if (o && fclose(o)) ok = 0;
    free(dst);
    if (ok) { if (rename(tmp, cov)) { unlink(tmp); ok = 0; } } else unlink(tmp);
    if (ok) {
#ifndef PD_HOST
        npx_cover_forget();
#endif
        lg("podcasts: caratula lateral para %s", dest);
    }
}
static void pd_run_dl(int uid)
{
    pthread_mutex_lock(&pd_mu);
    int ix = -1; for (int i = 0; i < pd_nq; i++) if (pd_q[i].uid == uid) ix = i;
    if (ix < 0) { pthread_mutex_unlock(&pd_mu); return; }
    struct pd_dl d = pd_q[ix];
    pthread_mutex_unlock(&pd_mu);
    int ok = 0, err = 0;
    char dir[480]; snprintf(dir, sizeof dir, "%s", d.dest); char *sl = strrchr(dir, '/'); if (sl) *sl = 0;
    if (!pd_sd_ok() || pd_mkdir_p(dir)) err = 3;
    else {
        if (d.stream) pd_stream_trim(d.dest);
        long long have = d.stream ? pd_fsize(d.dest) : -1; if (have < 0) { char part[500]; snprintf(part, sizeof part, "%s.part", d.dest); have = pd_fsize(part); }
        long long need = d.size > (have > 0 ? have : 0) ? d.size - (have > 0 ? have : 0) : 0, fr = pd_free(dir);
        if (fr >= 0 && fr < need + (16LL << 20)) err = 2;
    }
    if (!err) {
        char penv[520]; snprintf(penv, sizeof penv, "HIBYNET_PART=%s", d.dest);
        const char *env[] = { "HIBYNET_RESUME=1", d.stream ? penv : 0, 0 };
        char *argv[] = { (char *)pd_netbin, "get", d.url, d.dest, 0 };
        int efd = -1;
        pd_fg_dl++;
        pid_t pid = pd_spawn(argv, &efd, env, 1);
        char line[128]; int ln = 0, killed = 0;
        while (pid > 0) {
            int st; pid_t w = waitpid(pid, &st, WNOHANG);
            char b[256]; ssize_t n;
            while (efd >= 0 && (n = read(efd, b, sizeof b)) > 0)
                for (int k = 0; k < n; k++) {
                    if (b[k] != '\n') { if (ln < (int)sizeof line - 1) line[ln++] = b[k]; continue; }
                    line[ln] = 0; ln = 0; long long g, t;
                    if (sscanf(line, "progress %lld %lld", &g, &t) == 2) {
                        pthread_mutex_lock(&pd_mu);
                        for (int i = 0; i < pd_nq; i++) if (pd_q[i].uid == uid) { pd_q[i].got = g; if (t > 0) pd_q[i].total = t; }
                        pd_gen++;
                        pthread_mutex_unlock(&pd_mu);
                    }
                }
            if (w == pid) { ok = WIFEXITED(st) && WEXITSTATUS(st) == 0; break; }
            pthread_mutex_lock(&pd_mu); int cancel = 0; for (int i = 0; i < pd_nq; i++) if (pd_q[i].uid == uid) cancel = pd_q[i].cancel; pthread_mutex_unlock(&pd_mu);
            if (cancel && !killed) { kill(pid, SIGTERM); killed = 1; }
            usleep(100000);
        }
        if (pid <= 0) err = 1;
        if (efd >= 0) close(efd);
        pd_fg_dl--;
        if (killed) { ok = 0; if (!d.stream) { char part[500]; snprintf(part, sizeof part, "%s.part", d.dest); unlink(part); } }
        else if (!ok) err = 1;
    }
    if (ok) {
        pd_meta_write(d.dest, d.show, d.title, d.dur);
        if (d.stream) { char m[300]; snprintf(m, sizeof m, "%.*s.ok", (int)(strrchr(d.dest, '.') - d.dest), d.dest); FILE *o = fopen(m, "wb"); if (o) fclose(o); }
    }
    if (ok && !d.stream) { pd_files_add(d.key, d.dest); pd_show_cover(d.dest, d.img); }
    else if (ok && d.stream) pd_cover_sidecar(d.dest, d.img);
    pthread_mutex_lock(&pd_mu);
    for (int i = 0; i < pd_nq; i++) if (pd_q[i].uid == uid) {
        struct pd_dl *q = &pd_q[i];
        q->state = ok ? PQ_DONE : q->cancel ? PQ_CANCEL : PQ_FAIL; q->err = (uint8_t)err;
        if (ok) { long long s = pd_fsize(q->dest); if (s > 0) q->got = q->total = s; }
        /* it became a download while it streamed: move it from the listening cache */
        if (ok && d.stream && !q->stream) {
            char st[480]; snprintf(st, sizeof st, "%s", d.dest);
            char dir2[480]; snprintf(dir2, sizeof dir2, "%s", q->dest); char *s2 = strrchr(dir2, '/'); if (s2) { *s2 = 0; pd_mkdir_p(dir2); }
            if (!rename(st, q->dest)) {
                char m[300]; snprintf(m, sizeof m, "%.*s.ok", (int)(strrchr(st, '.') - st), st); unlink(m);
                char oldm[620], newm[620]; pd_meta_path(st, oldm, sizeof oldm); pd_meta_path(q->dest, newm, sizeof newm); unlink(oldm);
                pd_meta_write(q->dest, q->show, q->title, q->dur);
                pd_files_add(q->key, q->dest);
            }
        }
    }
    pd_q_save_locked(); pd_gen++;
    pthread_mutex_unlock(&pd_mu);
}
static void *pd_dl_main(void *a)
{
    (void)a; pd_lowprio(19);
    for (;;) {
        pthread_mutex_lock(&pd_mu);
        int uid = 0;
        for (int pass = 0; pass < 2 && !uid; pass++)
            for (int i = 0; i < pd_nq; i++) if (pd_q[i].state == PQ_QUEUED && (pass || pd_q[i].stream)) { pd_q[i].state = PQ_RUN; pd_q[i].cancel = 0; uid = pd_q[i].uid; break; }
        if (!uid) { pthread_cond_wait(&pd_dcv, &pd_mu); pthread_mutex_unlock(&pd_mu); continue; }
        pd_gen++;
        pthread_mutex_unlock(&pd_mu);
        if (access(pd_netbin, X_OK)) { pthread_mutex_lock(&pd_mu); for (int i = 0; i < pd_nq; i++) if (pd_q[i].uid == uid) { pd_q[i].state = PQ_FAIL; pd_q[i].err = 1; } pthread_mutex_unlock(&pd_mu); continue; }
        pd_run_dl(uid);
    }
    return 0;
}
/* delete a downloaded episode (and its listening copy) */
static void pd_delete(const char *show, const struct pd_ep *e)
{
    char dl[600], st[600], m[300], x[620]; pd_paths(show, e, dl, st, sizeof dl); pd_stream_mark(pd_root, e->key, m, sizeof m);
    pd_cancel(e->key);
    unlink(dl); unlink(st); unlink(m);
    pd_meta_path(dl, x, sizeof x); unlink(x); pd_meta_path(st, x, sizeof x); unlink(x);
    pthread_mutex_lock(&pd_mu); int i = pd_q_find_locked(e->key); if (i >= 0) { pd_q[i].state = PQ_CANCEL; pd_q_save_locked(); } pd_gen++; pthread_mutex_unlock(&pd_mu);
}

/* ------------------------------------------------------------------ playing */
/* what the player reports (shell: npx_snapshot; test: a stub) */
struct pd_npi { int ok, playing, stopped, pos_ms, dur_ms; char path[400]; };
static void pd_np(struct pd_npi *o);
static int pd_player_send(const char *path, const char *title, int pos_ms);   /* <0 error */
static struct {
    uint32_t key, sub; int waiting, sent, pos0, dur, ended; long long lead;
    char path[480], dl[480], title[PD_TITLE], show[128], img[PD_URL];
    double t_sent, t_saved; int last_pos, last_saved;
} pd_cur;
static pthread_mutex_t pd_cur_mu = PTHREAD_MUTEX_INITIALIZER;
/* bytes of ID3v2 tag at the start of a growing stream (not audio: the lead must add them) */
static long long pd_id3_head(const char *path)
{
    if (!path || !path[0]) return 0;
    int f = open(path, O_RDONLY); if (f < 0) return 0;
    unsigned char h[10]; ssize_t n = read(f, h, 10); close(f);
    if (n != 10 || h[0] != 'I' || h[1] != 'D' || h[2] != '3') return 0;
    long long sz = ((long long)(h[6] & 127) << 21) | ((long long)(h[7] & 127) << 14) | ((long long)(h[8] & 127) << 7) | (h[9] & 127);
    return 10 + sz + ((h[5] & 0x10) ? 10 : 0);
}
static long long pd_stream_need(const char *path, long long lead)
{
    long long h = pd_id3_head(path);
    if (lead <= 0) return lead;
    return lead + h;
}
/* play an episode: 1 sent to the player, 2 waiting for the stream to fill, <0 error
 * (-3 no card, -1 queue full) */
static int pd_play_locked(const struct pd_ep *e, uint32_t sub, const char *show, const char *img)
{
    struct pd_st st = pd_state(e->key);
    int pos = (st.flags & PDS_PLAYED) ? 0 : (int)st.pos; if (pos > 3) pos -= 3;   /* a little before where it stopped */
    char dl[600], sp[600]; pd_paths(show, e, dl, sp, sizeof dl);
    memset(&pd_cur, 0, sizeof pd_cur);
    pd_cur.key = e->key; pd_cur.sub = sub; pd_cur.pos0 = pos; pd_cur.dur = e->dur; pd_cur.last_pos = -1; pd_cur.last_saved = pos;
    fm_cpy(pd_cur.title, sizeof pd_cur.title, e->title); fm_cpy(pd_cur.show, sizeof pd_cur.show, show); fm_cpy(pd_cur.img, sizeof pd_cur.img, img ? img : "");
    snprintf(pd_cur.dl, sizeof pd_cur.dl, "%s", dl);
    pd_rec_touch(e->key, sub, pos, e->dur, e->title, show, img);
    int have_dl = !access(dl, R_OK), have_stream = pd_stream_complete(e->key) && !access(sp, R_OK);
    if (pd_stream_complete(e->key) && !have_stream) {          /* marca .ok sin audio (cache borrada a mano): rehacer */
        char m[300]; pd_stream_mark(pd_root, e->key, m, sizeof m); unlink(m);
        lg("podcasts: marca completa sin audio para %08x; se vuelve a bajar", e->key);
    }
    if (have_dl || have_stream) {
        snprintf(pd_cur.path, sizeof pd_cur.path, "%s", have_dl ? dl : sp);
        pd_meta_write(pd_cur.path, show, e->title, e->dur);
        if (!have_dl) { struct utimbuf ut = { time(0), time(0) }; utime(sp, &ut); pd_cover_sidecar(sp, img); }
        if (pd_player_send(pd_cur.path, e->title, pos * 1000) < 0) { pd_cur.key = 0; return -2; }
        pd_cur.sent = 1; pd_cur.t_sent = now_ms(); pd_state_set(e->key, pos, e->dur, -1); pd_save();
        return 1;
    }
    struct pd_dl q; int inq = pd_q_get(e->key, &q) && (q.state == PQ_QUEUED || q.state == PQ_RUN);
    int stream = !inq || q.stream;
    int r = pd_enqueue(e, sub, show, img, stream || !inq);
    if (r < 0) { pd_cur.key = 0; return r; }
    snprintf(pd_cur.path, sizeof pd_cur.path, "%s", inq && !q.stream ? dl : sp);
    pd_meta_write(pd_cur.path, show, e->title, e->dur);
    if (pd_cur.path[0] && strstr(pd_cur.path, "/.stream/")) pd_cover_sidecar(pd_cur.path, img);
    /* the whole file first when the player cannot follow it growing, or when it is a download in progress (.part) */
    pd_cur.lead = pd_streamable(e) && !(inq && !q.stream) ? pd_stream_lead(e->size, e->dur, pos) : -1;
    pd_cur.waiting = 1;
    pd_state_set(e->key, pos, e->dur, -1); pd_save();
    lg("podcasts: escuchar %s (%s, espera %lld bytes)", e->title, pd_cur.path, pd_cur.lead);
    return 2;
}
static int pd_play(const struct pd_ep *e, uint32_t sub, const char *show, const char *img)
{
    pthread_mutex_lock(&pd_cur_mu); int r = pd_play_locked(e, sub, show, img); pthread_mutex_unlock(&pd_cur_mu);
    return r;
}
/* while waiting: how far (0..1); -1 failed */
static double pd_wait_frac(void)
{
    if (!pd_cur.waiting) return 1;
    struct pd_dl q; if (!pd_q_get(pd_cur.key, &q)) return 0;
    if (q.state == PQ_FAIL || q.state == PQ_CANCEL) return -1;
    if (q.state == PQ_DONE) return 1;
    long long need = pd_cur.lead > 0 ? pd_stream_need(pd_cur.path, pd_cur.lead) : q.total > 0 ? q.total : q.size;
    if (need <= 0) return 0;
    double f = (double)q.got / (double)need; return f > 1 ? 1 : f < 0 ? 0 : f;
}
static int pd_np_is_cur(const struct pd_npi *n) { return pd_cur.key && n->ok && (!strcmp(n->path, pd_cur.path) || !strcmp(n->path, pd_cur.dl)); }
/* app loop and idle loop: 1 if something visible changed */
static int pd_tick_locked(void)
{
    int ch = 0;
    double t = now_ms();
    if (pd_cur.key && pd_cur.sent && pd_cur.img[0] && strstr(pd_cur.path, "/.stream/")) {
        static double last_cov;
        if (t - last_cov > 1000) { last_cov = t; pd_cover_sidecar(pd_cur.path, pd_cur.img); }
    }
    if (pd_cur.key && pd_cur.waiting) {
        struct pd_dl q; int have = pd_q_get(pd_cur.key, &q);
        if (have && (q.state == PQ_FAIL || q.state == PQ_CANCEL)) { pd_cur.waiting = 0; pd_cur.ended = 2; ch = 1; lg("podcasts: no se pudo bajar %s (err %d)", pd_cur.title, q.err); }
        /* the lead is measured on the card (hibynet's progress counts bytes not yet flushed) */
        else if (have && (q.state == PQ_DONE || (q.state == PQ_RUN && pd_cur.lead > 0 && q.got >= pd_stream_need(pd_cur.path, pd_cur.lead) && pd_fsize(pd_cur.path) >= pd_stream_need(pd_cur.path, pd_cur.lead)))) {
            if (q.state == PQ_DONE && access(pd_cur.path, R_OK) && !access(pd_cur.dl, R_OK)) snprintf(pd_cur.path, sizeof pd_cur.path, "%s", pd_cur.dl);
            if (strstr(pd_cur.path, "/.stream/")) pd_cover_sidecar(pd_cur.path, pd_cur.img);
            if (pd_player_send(pd_cur.path, pd_cur.title, pd_cur.pos0 * 1000) >= 0) {
                pd_cur.sent = 1; pd_cur.t_sent = now_ms(); pd_cur.ended = 0; pd_cur.last_pos = pd_cur.pos0; pd_cur.last_saved = pd_cur.pos0; pd_save();
                lg("podcasts: al reproductor con %lld bytes", q.got);
            }
            else pd_cur.ended = 2;
            pd_cur.waiting = 0; ch = 1;
        }
    }
    if (pd_cur.key && pd_cur.sent) {
        if (t - pd_cur.t_saved > 2000) {
            pd_cur.t_saved = t;
            struct pd_npi n; pd_np(&n);
            if (pd_np_is_cur(&n) && (n.pos_ms >= 0 || n.stopped || pd_cur.last_pos > 0)) {
                int pos = n.pos_ms >= 0 ? n.pos_ms / 1000 : pd_cur.last_pos;
                if (n.stopped && pos <= 0 && pd_cur.last_pos > 0) pos = pd_cur.last_pos;
                if (pos < 0) pos = 0;
                struct pd_dl q; int streaming = pd_q_get(pd_cur.key, &q) && q.state == PQ_RUN;
                int ndur = n.dur_ms > 0 ? n.dur_ms / 1000 : 0;
                int dur = pd_cur.dur > 0 ? pd_cur.dur : ndur;
                if (ndur > 0 && !streaming && (dur <= 0 || abs(ndur - dur) > 5)) { dur = ndur; pd_cur.dur = dur; }
                int changed = 0;
                if (!streaming && pd_is_done(pos, dur)) { pd_state_set(pd_cur.key, 0, dur, 1); changed = 1; ch = 1; }
                else if (pos != pd_cur.last_pos) { pd_state_set(pd_cur.key, pos, streaming ? 0 : dur, -1); changed = 1; ch = 1; }
                if (changed && (abs(pos - pd_cur.last_saved) >= 30 || n.stopped || !n.playing || pos == 0)) { pd_save(); pd_cur.last_saved = pos; }
                else if (!n.playing && !n.stopped && pos != pd_cur.last_saved) { pd_save(); pd_cur.last_saved = pos; }
                /* the player ran out of a file that is still growing: start it again where it was */
                if (n.stopped && streaming && t - pd_cur.t_sent > 2000 && (pos > 0 || n.pos_ms > 0 || pd_cur.last_pos > 0)) {
                    int rp = n.pos_ms > 0 ? (n.pos_ms + 500) / 1000 : pd_cur.last_pos; if (rp < 0) rp = 0;
                    pd_cur.pos0 = rp;
                    pd_cur.lead = pd_stream_lead(q.size, dur, rp) + (1 << 20);
                    pd_cur.waiting = 1; pd_cur.sent = 0; pd_cur.ended = 0;
                    lg("podcasts: el reproductor llego al final de lo bajado (%d s): esperar mas", rp);
                    ch = 1;
                }
                pd_cur.last_pos = pos;
            } else if (n.ok && !pd_np_is_cur(&n) && t - pd_cur.t_sent > 20000) {
                if (pd_cur.last_pos >= 0 && pd_cur.dur > 0 && pd_is_done(pd_cur.last_pos + 15, pd_cur.dur)) { pd_state_set(pd_cur.key, 0, pd_cur.dur, 1); pd_save(); }
                pd_cur.sent = 0; pd_cur.ended = 1; ch = 1;                   /* other music now */
            }
        }
    }
    return ch;
}
static int pd_tick(void)
{
    pthread_mutex_lock(&pd_cur_mu); int ch = pd_tick_locked(); pthread_mutex_unlock(&pd_cur_mu);
    return ch;
}
/* the shell's idle loop: progress + background refresh (every PD_REFRESH_S with Wi-Fi up).
 * 17-12: not with little memory (the cover threads of Music and this job would fight for the
 * same 1-2 MB of margin; the refresh can wait). */
static void pd_bg_tick(void)
{
    if (pd_cur.key) pd_tick();
    double t = now_ms();
    if (t - pd_last_bg_check < 60000) return;
    pd_last_bg_check = t;
    if (!pd_S) {
        char p[240]; snprintf(p, sizeof p, "%s/subs.tsv", pd_data);
        if (access(p, F_OK) || !pd_load()) return;                  /* never used: nothing to do */
    }
    if (!pd_S->n || pd_refreshing) return;
    if (mu_mem_avail_kb() < 6144) return;                           /* poca memoria ahora: otro dia/rato */
    if (!pd_last_refresh) { char p[240]; snprintf(p, sizeof p, "%s/last_refresh", pd_data); FILE *f = fopen(p, "rb"); long long v = 0; if (f) { if (fscanf(f, "%lld", &v) != 1) v = 0; fclose(f); } pd_last_refresh = v ? v : 1; }
    if ((int64_t)time(0) - pd_last_refresh < PD_REFRESH_S || !pd_wifi_up()) return;
    pd_last_refresh = (int64_t)time(0);                              /* one try per period even if it fails */
    lg("podcasts: actualizacion en segundo plano (%d programas)", pd_S->n);
    pd_job_add(PJ_REFRESH, 0, 0, "", 1);
}
