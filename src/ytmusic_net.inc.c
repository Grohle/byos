/* ytmusic_net.inc.c - Online Music app: API jobs (the provider's backend program, or the optional
 * LAN relay), thumbnails
 * (low worker), streaming cache and play queue (download worker), and the config/cache files
 * on the card. Only compiled into hibyshell (not in the UI render test). */

#include <sys/wait.h>

/* how hibynet identifies itself for this app (covers, relay); a backend names itself */
static const char *YM_UA = "ByOS-OnlineMusic/1.0 (https://github.com/Grohle/byos)";

/* ------------------------------------------------------------------ files and dirs */
static void ym_mkdir_p(const char *path)
{
    if (!path || !*path) return;
    fm_mkdir_p(path);
}

static void ym_dirs(void)
{
    ym_mkdir_p(YM_DATA);
    ym_mkdir_p(YM_TMP);
    if (sd_present()) {
        ym_mkdir_p(YM_CACHE); ym_mkdir_p(YM_AUDIO); ym_mkdir_p(YM_THUMBS); ym_mkdir_p(YM_BIGDIR);
    }
}

static long long ym_file_size(const char *p)
{
    struct stat s;
    return !stat(p, &s) && S_ISREG(s.st_mode) ? (long long)s.st_size : -1;
}

static void ym_rm_tree(const char *path, int depth)
{
    DIR *d = opendir(path);
    if (!d) { unlink(path); return; }
    struct dirent *e; char p[520];
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(p, sizeof p, "%s/%s", path, e->d_name);
        struct stat s;
        if (!stat(p, &s) && S_ISDIR(s.st_mode)) { if (depth < 3) ym_rm_tree(p, depth + 1); else rmdir(p); }
        else unlink(p);
    }
    closedir(d);
    rmdir(path);
}

static long long ym_dir_usage(const char *path)
{
    DIR *d = opendir(path); if (!d) return 0;
    long long tot = 0; struct dirent *e; char p[520];
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(p, sizeof p, "%s/%s", path, e->d_name);
        struct stat s;
        if (stat(p, &s)) continue;
        if (S_ISDIR(s.st_mode)) tot += ym_dir_usage(p);
        else if (S_ISREG(s.st_mode)) tot += s.st_size;
    }
    closedir(d);
    return tot;
}

static void ym_cache_measure(void)
{
    ym_cache_used = ym_dir_usage(YM_AUDIO) + ym_dir_usage(YM_THUMBS) + ym_dir_usage(YM_BIGDIR);
}

static void ym_clear_cache(void)
{
    ym_rm_tree(YM_AUDIO, 0);
    ym_rm_tree(YM_THUMBS, 0);
    ym_rm_tree(YM_BIGDIR, 0);
    ym_rm_tree(YM_TMP, 0);
    ym_thumb_clear();
    ym_thumb_gen++;
    ym_dirs();
    ym_cache_used = 0;
}

/* ------------------------------------------------------------------ config */
static void ym_conf_load(void)
{
    ym_conf_default(&ym_conf);
    ym_mkdir_p(YM_DATA);
    char cf[200]; snprintf(cf, sizeof cf, "%s/config", YM_DATA);
    char *t = fm_slurp(cf, 4096, 0);
    if (t) { ym_conf_parse(&ym_conf, t); free(t); }
}

static void ym_conf_save(void)
{
    ym_mkdir_p(YM_DATA);
    char tmp[200], cf[200]; snprintf(tmp, sizeof tmp, "%s/config.tmp", YM_DATA); snprintf(cf, sizeof cf, "%s/config", YM_DATA);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    ym_conf_write(&ym_conf, f);
    int bad = ferror(f); bad |= fclose(f);
    if (bad) unlink(tmp); else rename(tmp, cf);
}

static const char *ym_lang_code(void)
{
    if (ui_lang < 0 || ui_lang >= LANG_N) return "en";
    return LANG_CODES[ui_lang];
}

/* ------------------------------------------------------------------ spawning helpers
 * hibynet or the provider's backend under our own environment (timeouts, resume, the firmware's
 * CA bundle), optionally protected from the memory guard (oom_score_adj -700) while the app is
 * open or a queue of this app is active. */
static pid_t ym_spawn(char *const argv[], int *errfd, const char *const *extra, int protect)
{
    int fd[2] = { -1, -1 }; if (errfd && pipe(fd)) return -1;
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    if (errfd) { posix_spawn_file_actions_adddup2(&fa, fd[1], 2); posix_spawn_file_actions_addclose(&fa, fd[0]); posix_spawn_file_actions_addclose(&fa, fd[1]); }
    else posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    char *ev[110]; int ne = 0;
    for (char **e = environ; *e && ne < 96; e++) {
        if (!strncmp(*e, "HIBYNET_", 8)) continue;
        ev[ne++] = *e;
    }
    char ua[220]; snprintf(ua, sizeof ua, "HIBYNET_UA=%s", YM_UA);
    ev[ne++] = ua;
    ev[ne++] = "HIBYNET_CA=" ASSETS "/cacert.pem";
    for (int i = 0; extra && extra[i] && ne < 108; i++) ev[ne++] = (char *)extra[i];
    ev[ne] = 0;
    pid_t pid; int r = posix_spawn(&pid, argv[0], &fa, 0, argv, ev);
    posix_spawn_file_actions_destroy(&fa);
    if (errfd) { close(fd[1]); if (r) { close(fd[0]); return -1; } fcntl(fd[0], F_SETFL, O_NONBLOCK); *errfd = fd[0]; }
    if (!r && protect) {
        char p[64]; snprintf(p, sizeof p, "/proc/%d/oom_score_adj", (int)pid);
        int f = open(p, O_WRONLY | O_CLOEXEC);
        if (f >= 0) { if (write(f, "-700", 4) != 4) {} close(f); }
    }
    return r ? -1 : pid;
}

static int ym_wait(pid_t pid)
{
    if (pid <= 0) return 99;
    int s; while (waitpid(pid, &s, 0) < 0) if (errno != EINTR) return 99;
    return WIFEXITED(s) ? WEXITSTATUS(s) : 98;
}

/* forward declaration: defined below with the queue */
static int ym_qs_on_check(void);

static int ym_net_foreground(void)
{
    return ym_app_open || ym_qs_on_check();
}

/* ------------------------------------------------------------------ API jobs */
enum { YJ_HOME = 1, YJ_SEARCH, YJ_DETAIL, YJ_PING, YJ_THUMB };

struct ym_job {
    struct ym_job *next;
    int kind, uid, gen, lang, type, big, local, nav_idx;
    int rc, mode;                  /* mode: ym_conf.mode when submitted (a tab switch must not change it) */
    char url[760];
    char id[YM_ITEM_ID];
    char q[80], lang_code[16];
    int dkind;
    struct ym_home *home;
    struct ym_detail *det;
    struct ym_list items;
};

static pthread_mutex_t ym_jmu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ym_jcv = PTHREAD_COND_INITIALIZER;
static struct ym_job *ym_hi, *ym_lo, *ym_done;
static int ym_jobs_on, ym_job_uid;
/* one sequence for every UI request (home, search, detail, ping): it never restarts, so an answer
 * that arrives after the page was closed, the tab was switched or the page slot was reused can
 * never be taken for the current one (per-object counters restarted at 1 on every visit) */
static int ym_req_seq;
static volatile int ym_home_want, ym_search_want, ym_ping_want;
static volatile int ym_thumb_pending_gen;

/* pending thumbnails (hash+big already queued): avoids one hibynet per frame while a cover loads */
struct ym_pend { uint32_t hash; int big; };
static struct ym_pend ym_pend[96]; static int ym_npend;
struct ym_tfail { uint32_t hash; int big; double until; };
static struct ym_tfail ym_tfail[32]; static int ym_ntfail;

static void ym_job_free(struct ym_job *j)
{
    if (!j) return;
    if (j->home) ym_home_free(j->home);
    if (j->det) { ym_list_free(&j->det->items); free(j->det); }
    ym_list_free(&j->items);
    free(j);
}

static struct ym_job *ym_job_new(int kind)
{
    struct ym_job *j = calloc(1, sizeof *j);
    if (j) { j->kind = kind; j->uid = ++ym_job_uid; j->mode = ym_conf.mode == 1 ? 1 : 0; }
    return j;
}

static void ym_submit(struct ym_job *j, int lo)
{
    if (!j) return;
    pthread_mutex_lock(&ym_jmu);
    if (lo) { j->next = 0; if (!ym_lo) ym_lo = j; else { struct ym_job *q = ym_lo; while (q->next) q = q->next; q->next = j; } }
    else { j->next = ym_hi; ym_hi = j; }
    pthread_cond_broadcast(&ym_jcv);
    pthread_mutex_unlock(&ym_jmu);
}

static struct ym_job *ym_job_pop(int lo)
{
    struct ym_job **q = lo ? &ym_lo : &ym_hi;
    struct ym_job *j = *q;
    if (j) *q = j->next;
    return j;
}

/* temp file for an API response (RAM is precious: they go to appdata, and are removed at once) */
static void ym_req_file(int uid, char *o, int n) { snprintf(o, n, "%s/r%d.tmp", YM_TMP, uid); }

/* runs hibynet req GET url out; returns YM_ERR_* */
static int ym_http_get(const char *url, const char *out, int protect)
{
    unlink(out);
    char *argv[] = { NETBIN, "req", "GET", (char *)url, (char *)out, 0 };
    const char *env[] = { "HIBYNET_TIMEOUT=25", 0 };
    pid_t pid = ym_spawn(argv, 0, env, protect);
    int rc = ym_wait(pid);
    if (rc != 0) { unlink(out); return YM_ERR_NET; }
    return YM_ERR_NONE;
}

static char *ym_slurp_tmp(const char *path, long max, long *len)
{
    char *b = fm_slurp(path, max, len);
    unlink(path);
    return b;
}

/* runs the provider's backend for one direct-mode API job; returns YM_ERR_*.
 * Contract (docs/APP_FORMAT.md): <exec> home LANG OUT | search TYPE LANG QUERY OUT |
 * album|playlist|artist LANG ID OUT; exit 0 = OUT written, 1 = not found, other = network. */
static int ym_direct_api(struct ym_job *j, char *out, int n)
{
    ym_req_file(j->uid, out, n);
    char lang[16];
    ym_cpy(lang, sizeof lang, j->lang_code[0] ? j->lang_code : "en");
    char *argv[10]; int na = 0;
    char exe[sizeof ym_prov.exe]; ym_cpy(exe, sizeof exe, ym_prov.exe);
    if (!exe[0] || access(exe, X_OK)) return YM_ERR_BACKEND;     /* package gone, or its SD card is out */
    argv[na++] = exe;
    if (j->kind == YJ_HOME) {
        argv[na++] = "home"; argv[na++] = lang; argv[na++] = out;
    } else if (j->kind == YJ_SEARCH) {
        static const char *const TY[4] = { "songs", "albums", "artists", "playlists" };
        int t = j->type; if (t < 0 || t > 3) t = 0;
        argv[na++] = "search"; argv[na++] = (char *)TY[t]; argv[na++] = lang; argv[na++] = j->q; argv[na++] = out;
    } else if (j->kind == YJ_DETAIL) {
        const char *kn = j->dkind == YMK_ALBUM ? "album" : j->dkind == YMK_ARTIST ? "artist" : "playlist";
        argv[na++] = (char *)kn; argv[na++] = lang; argv[na++] = j->id; argv[na++] = out;
    } else return YM_ERR_BAD;
    argv[na] = 0;
    unlink(out);
    const char *env[] = { "HIBYNET_TIMEOUT=25", 0 };
    pid_t pid = ym_spawn(argv, 0, env, ym_net_foreground());
    if (pid <= 0) return YM_ERR_NET;
    int rc = ym_wait(pid);
    if (rc != 0) { unlink(out); return rc == 1 ? YM_ERR_NOTFOUND : YM_ERR_NET; }
    return YM_ERR_NONE;
}

/* leaves a failed result in the job so the UI leaves the loading state */
static void ym_job_fail(struct ym_job *j, int rc)
{
    j->rc = rc;
    if (j->kind == YJ_HOME) {
        struct ym_home *h = ym_home_new();
        if (h) { h->gen = j->gen; h->state = 3; h->rc = rc; j->home = h; }
    } else if (j->kind == YJ_DETAIL) {
        struct ym_detail *d = calloc(1, sizeof *d);
        if (d) {
            d->kind = j->dkind; d->gen = j->gen; d->state = 3; d->rc = rc;
            ym_cpy(d->hdr.id, sizeof d->hdr.id, j->id);
            j->det = d;
        }
    }
}

/* a newer request of the same kind replaced this one: no point in a network round trip */
static int ym_job_stale(const struct ym_job *j)
{
    if (j->kind == YJ_SEARCH) return j->gen != ym_search_want;
    if (j->kind == YJ_HOME) return j->gen != ym_home_want;
    if (j->kind == YJ_PING) return j->gen != ym_ping_want;
    return 0;
}

static void ym_run_api(struct ym_job *j)
{
    if (j->kind == YJ_THUMB) return;
    if (ym_job_stale(j)) { j->rc = YM_ERR_BAD; return; }
    char out[220]; ym_req_file(j->uid, out, sizeof out);
    ym_dirs();
    int direct = j->mode != 1 && j->kind != YJ_PING;
    if (!direct && access(NETBIN, X_OK)) { ym_job_fail(j, YM_ERR_NET); return; }
    if (direct) {
        int rc = ym_direct_api(j, out, sizeof out);
        if (rc) { ym_job_fail(j, rc); return; }
    } else {
        int rc = ym_http_get(j->url, out, ym_net_foreground());
        if (rc) { ym_job_fail(j, rc); return; }
    }
    char *body = ym_slurp_tmp(out, 256 * 1024, 0);
    if (!body) { ym_job_fail(j, YM_ERR_NET); return; }
    if (j->kind == YJ_PING) {
        j->rc = ym_ping_ok(body) ? 0 : YM_ERR_BACKEND;
    } else if (j->kind == YJ_HOME) {
        struct ym_home *h = ym_home_new();
        if (!h) { j->rc = YM_ERR_BACKEND; free(body); return; }
        h->gen = j->gen;
        int err = ym_parse_home_tsv(body, h);
        if (err == YM_ERR_NORES) err = 0;            /* empty home: "nothing to show", not an error */
        h->rc = err; h->state = err ? 3 : 2;
        j->rc = err; j->home = h;
    } else if (j->kind == YJ_SEARCH) {
        int err = ym_parse_items_tsv(body, &j->items);
        j->rc = err == YM_ERR_NORES ? 0 : err;       /* "#err no_results" is an empty list */
    } else if (j->kind == YJ_DETAIL) {
        struct ym_detail *d = calloc(1, sizeof *d);
        if (!d) { j->rc = YM_ERR_BACKEND; free(body); return; }
        d->kind = j->dkind; d->gen = j->gen;
        ym_cpy(d->hdr.id, sizeof d->hdr.id, j->id);
        int err = ym_parse_detail_tsv(body, d);
        d->rc = err; d->state = err ? 3 : 2;
        j->rc = err; j->det = d;
    }
    free(body);
}

static void *ym_api_worker(void *arg)
{
    (void)arg;
    fm_lowprio(10);
    for (;;) {
        pthread_mutex_lock(&ym_jmu);
        struct ym_job *j;
        while (!(j = ym_job_pop(0))) pthread_cond_wait(&ym_jcv, &ym_jmu);
        pthread_mutex_unlock(&ym_jmu);
        ym_run_api(j);
        pthread_mutex_lock(&ym_jmu);
        j->next = ym_done; ym_done = j;
        pthread_mutex_unlock(&ym_jmu);
    }
    return 0;
}

/* ------------------------------------------------------------------ thumbnails */
static int ym_pend_has(uint32_t h, int big)
{
    for (int i = 0; i < ym_npend; i++) if (ym_pend[i].hash == h && ym_pend[i].big == big) return 1;
    return 0;
}
static void ym_pend_add(uint32_t h, int big)
{
    if (ym_npend < (int)(sizeof ym_pend / sizeof *ym_pend)) { ym_pend[ym_npend].hash = h; ym_pend[ym_npend].big = big; ym_npend++; }
}
static void ym_pend_del(uint32_t h, int big)
{
    for (int i = 0; i < ym_npend; i++) if (ym_pend[i].hash == h && ym_pend[i].big == big) { ym_pend[i] = ym_pend[--ym_npend]; return; }
}
static int ym_tfail_hit(uint32_t h, int big)
{
    double t = now_ms();
    for (int i = 0; i < ym_ntfail; i++) if (ym_tfail[i].hash == h && ym_tfail[i].big == big) return ym_tfail[i].until > t;
    return 0;
}
static void ym_tfail_add(uint32_t h, int big)
{
    double t = now_ms() + 20000;
    for (int i = 0; i < ym_ntfail; i++) if (ym_tfail[i].hash == h && ym_tfail[i].big == big) { ym_tfail[i].until = t; return; }
    int k = ym_ntfail < (int)(sizeof ym_tfail / sizeof *ym_tfail) ? ym_ntfail++ : (int)(ym_hash((char *)&h) % (sizeof ym_tfail / sizeof *ym_tfail));
    ym_tfail[k] = (struct ym_tfail){ h, big, t };
}

/* called from the UI thread on a cache miss */
static void ym_thumb_want(const char *url, int big)
{
    if (!url || !*url || !sd_present()) return;
    uint32_t h = ym_hash(url);
    char raw[300], none[300];
    ym_thumb_path(url, big, raw, sizeof raw); ym_thumb_none_path(url, big, none, sizeof none);
    if (ym_pend_has(h, big)) return;
    if (ym_npend >= (int)(sizeof ym_pend / sizeof *ym_pend)) return;   /* full: asked again later */
    if (!access(none, F_OK)) return;
    if (access(raw, F_OK) && ym_tfail_hit(h, big)) return;
    struct ym_job *j = ym_job_new(YJ_THUMB);
    if (!j) return;
    j->big = big; j->local = !access(raw, F_OK) ? 1 : 0;
    ym_cpy(j->url, sizeof j->url, url);
    pthread_mutex_lock(&ym_jmu);
    ym_pend_add(h, big);
    pthread_mutex_unlock(&ym_jmu);
    ym_submit(j, 1);
}

static void ym_install_thumb(const char *url, int big)
{
    char raw[300]; ym_thumb_path(url, big, raw, sizeof raw);
    long want = (big ? 128 : 96), len = 0;
    char *b = fm_slurp(raw, want * want * 2, &len);
    if (!b) return;
    if (len != want * want * 2) { free(b); unlink(raw); return; }   /* truncated (card pulled, full): fetch again */
    ym_thumb_put(url, big, (uint16_t *)b);
    ym_thumb_gen++;
}

static void ym_run_thumb(struct ym_job *j)
{
    uint32_t h = ym_hash(j->url);
    char raw[300], none[300];
    ym_thumb_path(j->url, j->big, raw, sizeof raw); ym_thumb_none_path(j->url, j->big, none, sizeof none);
    if (!access(raw, F_OK)) { j->rc = 0; return; }
    if (!j->big && !access(none, F_OK)) { j->rc = 1; return; }
    if (!sd_present()) { j->rc = YM_ERR_SD; return; }
    if (!ym_app_open && !ym_qs_on_check()) { j->rc = 1; return; }
    ym_dirs();
    /* temp files live in the destination folder: /usr/data (ext4) and the SD card (exFAT) are
     * different file systems, so rename() across them fails with EXDEV. */
    const char *tdir = j->big ? YM_BIGDIR : YM_THUMBS;
    char jpg[240], th[240], rtmp[240], jraw[240];
    snprintf(jpg, sizeof jpg, "%s/.t%08x.jpg", tdir, h);
    snprintf(th, sizeof th, "%s/.t%08x.thumb.raw", tdir, h);
    snprintf(rtmp, sizeof rtmp, "%s/.t%08x.big.raw", tdir, h);
    snprintf(jraw, sizeof jraw, "%s/.t%08x.raw", tdir, h);
    unlink(jpg); unlink(th); unlink(rtmp); unlink(jraw);
    char sz[8]; snprintf(sz, sizeof sz, "%d", j->big ? 400 : 160);
    char *argv[] = { NETBIN, "cover-get", j->url, jpg, sz, 0 };
    const char *env[] = { "HIBYNET_TIMEOUT=20", 0 };
    pid_t pid = ym_spawn(argv, 0, env, ym_net_foreground());
    int rc = pid > 0 ? ym_wait(pid) : 2;
    if (rc == 0) {
        if (!j->big) {
            if (!rename(th, raw)) j->rc = 0; else j->rc = YM_ERR_NET;
            unlink(jpg);
        } else {
            int ok = 0;
            if (!access(ASSETS "/hibywall", X_OK)) {
                char *argv2[] = { ASSETS "/hibywall", jpg, rtmp, "128", "128", 0 };
                pid_t p2 = ym_spawn(argv2, 0, 0, 0);
                if (p2 > 0 && ym_wait(p2) == 0 && ym_file_size(rtmp) == 128 * 128 * 2) ok = !rename(rtmp, raw);
            }
            if (!ok) {   /* no hibywall: up-scale the 96 px thumbnail */
                long n = 0; char *tb = fm_slurp(th, 96 * 96 * 2, &n);
                if (tb && n == 96 * 96 * 2) {
                    uint16_t *up = malloc(128 * 128 * 2);
                    if (up) {
                        fm_upscale565((uint16_t *)tb, 96, up, 128);
                        int f = open(raw, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                        if (f >= 0) { ok = write(f, up, 128 * 128 * 2) == 128 * 128 * 2; close(f); }
                        free(up);
                    }
                }
                free(tb);
            }
            j->rc = ok ? 0 : YM_ERR_NET;
            unlink(jpg); unlink(rtmp);
        }
        unlink(th); unlink(jraw);
        if (j->rc == 0) return;
    } else {
        unlink(jpg); unlink(th); unlink(rtmp); unlink(jraw);
        if (rc == 5 || rc == 1 || rc == 4) { FILE *f = fopen(none, "wb"); if (f) fclose(f); }
        pthread_mutex_lock(&ym_jmu); ym_tfail_add(h, j->big); pthread_mutex_unlock(&ym_jmu);
        j->rc = YM_ERR_NET;
    }
}

static void *ym_thumb_worker(void *arg)
{
    (void)arg;
    fm_lowprio(19);
    for (;;) {
        pthread_mutex_lock(&ym_jmu);
        struct ym_job *j;
        while (!(j = ym_job_pop(1))) pthread_cond_wait(&ym_jcv, &ym_jmu);
        pthread_mutex_unlock(&ym_jmu);
        ym_run_thumb(j);
        pthread_mutex_lock(&ym_jmu);
        j->next = ym_done; ym_done = j;
        pthread_mutex_unlock(&ym_jmu);
    }
    return 0;
}

static void ym_jobs_start(void)
{
    if (ym_jobs_on) return;
    pthread_t t; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 256 << 10); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    int a = pthread_create(&t, &at, ym_api_worker, 0);
    if (!a) a = pthread_create(&t, &at, ym_thumb_worker, 0);
    if (!a) ym_jobs_on = 1;
    pthread_attr_destroy(&at);
}

/* ------------------------------------------------------------------ requests */
static void ym_url_home(char *o, int n)
{
    snprintf(o, n, "%s/home?lang=%s", ym_conf.url, ym_lang_code());
}

static void ym_req_home(void)
{
    int direct = ym_conf.mode != 1;
    if (!direct && !ym_conf.url[0]) return;
    int gen = ++ym_req_seq;
    ym_home_want = gen;
    if (ym_home) { ym_home->gen = gen; ym_home->state = 1; ym_home->rc = 0; }
    struct ym_job *j = ym_job_new(YJ_HOME);
    if (!j) { if (ym_home) ym_home->state = 3; return; }
    j->gen = gen;
    ym_cpy(j->lang_code, sizeof j->lang_code, ym_lang_code());
    if (!direct) ym_url_home(j->url, sizeof j->url);
    if (!ym_home) { ym_home = ym_home_new(); if (ym_home) { ym_home->state = 1; ym_home->gen = gen; } }
    ym_submit(j, 0);
}

static void ym_req_search(const char *q, int type)
{
    if (ym_conf.mode == 1 && !ym_conf.url[0]) {
        ym_list_free(&ym_search.items);
        ym_search.state = 3; ym_search.rc = YM_ERR_BACKEND;
        return;
    }
    int gen = ++ym_req_seq;
    ym_search.gen = gen; ym_search_want = gen;
    ym_search.state = 1; ym_search.rc = 0; ym_search.type = type;
    ym_cpy(ym_search.qsent, sizeof ym_search.qsent, q);
    static const char *const TY[4] = { "songs", "albums", "artists", "playlists" };
    if (type < 0 || type > 3) type = 0;
    char eq[300];
    if (ym_urlenc(q, eq, sizeof eq)) { ym_search.state = 3; ym_search.rc = YM_ERR_BAD; return; }
    struct ym_job *j = ym_job_new(YJ_SEARCH);
    if (!j) { ym_search.state = 3; ym_search.rc = YM_ERR_BACKEND; return; }
    j->gen = gen; j->type = type;
    ym_cpy(j->q, sizeof j->q, q);
    ym_cpy(j->lang_code, sizeof j->lang_code, ym_lang_code());
    if (ym_conf.mode == 1)
        snprintf(j->url, sizeof j->url, "%s/search?q=%s&type=%s&lang=%s", ym_conf.url, eq, TY[type], ym_lang_code());
    ym_submit(j, 0);
}

static void ym_req_detail(int nav_idx, int kind, const char *id)
{
    if (nav_idx < 0 || nav_idx >= YM_PAGE_MAX) return;
    if (ym_conf.mode == 1 && !ym_conf.url[0]) return;
    struct ym_nav *nav = &ym_navs[nav_idx];
    int gen = ++ym_req_seq;
    nav->det.gen = gen;
    nav->det.state = 1; nav->det.rc = 0; nav->det.kind = kind;
    ym_cpy(nav->det.hdr.id, sizeof nav->det.hdr.id, id);
    const char *kn = kind == YMK_ALBUM ? "album" : kind == YMK_ARTIST ? "artist" : "playlist";
    struct ym_job *j = ym_job_new(YJ_DETAIL);
    if (!j) { nav->det.state = 3; nav->det.rc = YM_ERR_BACKEND; return; }
    j->gen = gen; j->dkind = kind; j->nav_idx = nav_idx;
    ym_cpy(j->id, sizeof j->id, id);
    ym_cpy(j->lang_code, sizeof j->lang_code, ym_lang_code());
    if (ym_conf.mode == 1)
        snprintf(j->url, sizeof j->url, "%s/%s/%s?lang=%s", ym_conf.url, kn, id, ym_lang_code());
    ym_submit(j, 0);
}

static void ym_req_ping(void)
{
    if (!ym_conf.url[0]) return;
    ym_ping_state = 1;
    struct ym_job *j = ym_job_new(YJ_PING);
    if (!j) { ym_ping_state = 3; return; }
    j->gen = ym_ping_want = ++ym_req_seq;
    snprintf(j->url, sizeof j->url, "%s/ping", ym_conf.url);
    ym_submit(j, 0);
}

/* ------------------------------------------------------------------ play queue and stream cache
 * Each queued song is cached whole on the card under ByOS/cache/<package id>/audio/<id>/track.m4a
 * (with cover.jpg beside it). The stock player opens M4A files from the SD card; hibytag reads
 * the tags the relay wrote into the M4A, and Now Playing finds cover.jpg in the folder. */
enum { YQ_NONE = 0, YQ_QUEUED, YQ_RUN, YQ_DONE, YQ_FAIL };

struct ym_qitem {
    struct ym_item it;
    char path[340];
    unsigned char state, err, tries, direct;
    long long got, total;
    double last_fail;
};

static struct {
    int on, started, sent_id, n, cur, mode;
    unsigned gen;
    struct ym_qitem *q;
    char title[72];
    double t0;
} ym_qs;

static pthread_mutex_t ym_qmu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ym_qcv = PTHREAD_COND_INITIALIZER;
static int ym_dl_on;

static int ym_qs_on_check(void)
{
    pthread_mutex_lock(&ym_qmu);
    int on = ym_qs.on;
    pthread_mutex_unlock(&ym_qmu);
    return on;
}

static const char *ym_err_tag(int err)
{
    switch (err) {
    case YM_ERR_SD: return "nosd";
    case YM_ERR_SPACE: return "space";
    case YM_ERR_PLAYER: return "player";
    case YM_ERR_BACKEND: return "backend";
    case YM_ERR_NOTFOUND: return "notfound";
    default: return "net";
    }
}

/* size of the cache folders (used by the LRU and by Settings) */
static void ym_q_free_locked(void)
{
    free(ym_qs.q); ym_qs.q = 0;
    ym_qs.n = ym_qs.cur = 0; ym_qs.on = 0; ym_qs.started = 0;
}

static void ym_q_mark_fail(int idx, unsigned gen, int err)
{
    pthread_mutex_lock(&ym_qmu);
    if (ym_qs.gen == gen && idx >= 0 && idx < ym_qs.n) {
        struct ym_qitem *q = &ym_qs.q[idx];
        q->state = YQ_FAIL; q->err = (unsigned char)err; q->tries++; q->last_fail = now_ms();
    }
    pthread_mutex_unlock(&ym_qmu);
}

static void ym_send_play_locked(void)
{
    if (!ym_qs.on || ym_qs.n <= 0) return;
    char **pp = calloc((size_t)ym_qs.n, sizeof *pp);
    if (!pp) return;
    for (int i = 0; i < ym_qs.n; i++) {
        pp[i] = malloc(420);
        if (pp[i]) fm_player_path(ym_qs.q[i].path, pp[i], 420);
    }
    unlink(PC_RES);
    ym_qs.sent_id = pc_list_send((const char *const *)pp, ym_qs.n, ym_qs.cur, ym_qs.title, PC_UNSCANNED | ym_qs.mode);
    lg("musica online: reproducir %d pistas desde %d -> %d", ym_qs.n, ym_qs.cur, ym_qs.sent_id);
    for (int i = 0; i < ym_qs.n; i++) free(pp[i]);
    free(pp);
    if (ym_qs.sent_id > 0) {
        ym_qs.started = 1;
        ym_qs.t0 = now_ms();
        struct utimbuf ut = { time(0), time(0) };
        utime(ym_qs.q[ym_qs.cur].path, &ut);
    }
}

/* keeps the queue in step with the stock player (called from the app loop with update_now=1
 * and from the download worker with update_now=0) */
static void ym_q_sync(const struct np_info *ni, int update_now)
{
    int changed = 0;
    struct ym_now nw; memset(&nw, 0, sizeof nw);
    pthread_mutex_lock(&ym_qmu);
    if (!ym_qs.on || ym_qs.n <= 0) {
        if (update_now && ym_now.have) changed = 1;
        if (update_now) { memset(&ym_now, 0, sizeof ym_now); }
        pthread_mutex_unlock(&ym_qmu);
        return;
    }
    if (ym_qs.started && ni) {
        int found = -1;
        for (int i = 0; i < ym_qs.n; i++) if (!strcmp(ni->path, ym_qs.q[i].path)) { found = i; break; }
        if (found >= 0) {
            if (found != ym_qs.cur) {
                ym_qs.cur = found;
                ym_qs.t0 = now_ms() - (ni->position_ms > 0 ? ni->position_ms : 0);
            }
        } else if (now_ms() - ym_qs.t0 > 12000) {
            /* the player went back to local music: end the session quietly */
            lg("musica online: el reproductor dejo la cola (path %s)", ni->path);
            ym_qs.on = 0; ym_qs.started = 0;
            if (update_now) memset(&ym_now, 0, sizeof ym_now);
            pthread_mutex_unlock(&ym_qmu);
            return;
        }
    }
    if (update_now) {
        nw.have = 1;
        nw.cur = ym_qs.q[ym_qs.cur].it;
        if (!ym_qs.started) {
            struct ym_qitem *q = &ym_qs.q[ym_qs.cur];
            if (q->state == YQ_FAIL) { nw.state = YM_NOW_ERR; ym_cpy(nw.err, sizeof nw.err, ym_err_tag(q->err)); }
            else {
                nw.state = YM_NOW_PREP;
                nw.pct = q->total > 0 ? (int)(q->got * 100 / q->total) : 0;
                if (nw.pct < 0) nw.pct = 0; if (nw.pct > 100) nw.pct = 100;
            }
        } else {
            int match = ni && !strcmp(ni->path, ym_qs.q[ym_qs.cur].path);
            if (match) nw.state = ni->playing ? YM_NOW_PLAY : YM_NOW_PAUSE;
            else nw.state = YM_NOW_PLAY;      /* list accepted; the player is opening it */
        }
        if (memcmp(&nw, &ym_now, sizeof nw)) { ym_now = nw; changed = 1; }
    }
    pthread_mutex_unlock(&ym_qmu);
    (void)changed;
}

static int ym_now_refresh(void)
{
    struct np_info ni; memset(&ni, 0, sizeof ni); np_get(&ni);
    int before = ym_now.state; char before_id[YM_ITEM_ID]; ym_cpy(before_id, sizeof before_id, ym_now.cur.id);
    int bh = ym_now.have, bp = ym_now.pct;
    ym_q_sync(&ni, 1);
    if (bh != ym_now.have || bp != ym_now.pct || before != ym_now.state || strcmp(before_id, ym_now.cur.id)) return 1;
    return 0;
}

static int ym_q_in_session_locked(const char *path)
{
    for (int i = 0; i < ym_qs.n; i++) if (!strcmp(ym_qs.q[i].path, path)) return 1;
    return 0;
}

/* LRU: delete oldest audio folders until need bytes fit under cache_mb; never a queued track */
static void ym_audio_evict(long long need)
{
    long long cap = (long long)(ym_conf.cache_mb > 0 ? ym_conf.cache_mb : 300) << 20;
    for (int guard = 0; guard < 200; guard++) {
        DIR *d = opendir(YM_AUDIO); if (!d) return;
        long long tot = 0; time_t oldest = 0; char victim[400] = ""; int nv = 0; struct dirent *e;
        while ((e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            char dir[420], tr[460]; snprintf(dir, sizeof dir, "%s/%s", YM_AUDIO, e->d_name);
            struct stat s;
            int have_tr = 0;
            snprintf(tr, sizeof tr, "%s/track.m4a", dir);
            if (!stat(tr, &s) && S_ISREG(s.st_mode)) have_tr = 1;
            else {
                snprintf(tr, sizeof tr, "%s/track.aac", dir);
                if (!stat(tr, &s) && S_ISREG(s.st_mode)) have_tr = 1;
            }
            if (!have_tr) { if (!stat(dir, &s) && S_ISDIR(s.st_mode)) tot += ym_dir_usage(dir); continue; }
            tot += ym_dir_usage(dir);
            pthread_mutex_lock(&ym_qmu); int keep = ym_q_in_session_locked(tr); pthread_mutex_unlock(&ym_qmu);
            if (!keep && (!victim[0] || s.st_mtime < oldest)) { oldest = s.st_mtime; ym_cpy(victim, sizeof victim, dir); nv = 1; }
        }
        closedir(d);
        if (tot + need <= cap || !nv) return;
        ym_rm_tree(victim, 0);
    }
}

static int ym_fetch_cover(const char *id, const char *thumb, int protect)
{
    if (!thumb || !*thumb || !ym_valid_id(id)) return 0;
    char cov[340]; ym_cover_path(id, cov, sizeof cov);
    if (!access(cov, F_OK)) return 0;
    char dir[340]; ym_audio_dir(id, dir, sizeof dir); ym_mkdir_p(dir);
    char th[360]; snprintf(th, sizeof th, "%s", cov);
    char *dot = strrchr(th, '.');
    if (dot) *dot = 0;
    strncat(th, ".thumb.raw", sizeof th - strlen(th) - 1);
    unlink(th);
    char *argv[] = { NETBIN, "cover-get", (char *)thumb, cov, "400", 0 };
    const char *env[] = { "HIBYNET_TIMEOUT=20", 0 };
    pid_t pid = ym_spawn(argv, 0, env, protect);
    int rc = pid > 0 ? ym_wait(pid) : -1;
    unlink(th);
    if (rc == 5 || rc == 1) return 0;       /* strip / not found: play without cover */
    return rc == 0 ? 0 : -1;
}

/* downloads one queue item; returns 0 ok, or a YM_ERR_* code. gen/idx identify the queue entry. */
static int ym_dl_item(int idx, unsigned gen, const struct ym_item *it, const char *path, int direct)
{
    if (!sd_present()) return YM_ERR_SD;
    ym_dirs();
    char dir[340]; ym_audio_dir(it->id, dir, sizeof dir);
    ym_mkdir_p(dir);
    if (access(dir, F_OK)) return YM_ERR_SD;
    int prot = ym_net_foreground();
    if (!access(path, R_OK) && ym_file_size(path) > 1024) goto have_audio;
    ym_audio_evict(direct ? 8LL << 20 : 12LL << 20);
    long long fr = free_bytes(YM_AUDIO);
    if (fr >= 0 && fr < (16LL << 20)) return YM_ERR_SPACE;
    char part[360]; snprintf(part, sizeof part, "%s.part", path);
    char url[900] = "", lang[16] = "";
    char *rargv[5] = { 0 };
    char *dargv[11] = { 0 }; char dexe[sizeof ym_prov.exe];
    const char *env_res[] = { "HIBYNET_RESUME=1", "HIBYNET_TIMEOUT=90", 0 };
    const char *env_dir[] = { "HIBYNET_TIMEOUT=60", 0 };
    char **argv; const char *const *env;
    if (direct) {
        ym_cpy(lang, sizeof lang, ym_lang_code());
        /* <exec> play LANG ID OUT TITLE ARTIST ALBUM: writes OUT (its temporary files are
         * OUT.*.part), "progress GOT TOTAL" lines on stderr */
        ym_cpy(dexe, sizeof dexe, ym_prov.exe);
        if (!dexe[0] || access(dexe, X_OK)) return YM_ERR_BACKEND;
        dargv[0] = dexe; dargv[1] = "play"; dargv[2] = lang;
        dargv[3] = (char *)it->id; dargv[4] = (char *)path;
        dargv[5] = (char *)it->title; dargv[6] = (char *)it->artist; dargv[7] = (char *)it->extra; dargv[8] = 0;
        argv = dargv; env = env_dir;
    } else {
        if (ym_stream_url(ym_conf.url, it, url, sizeof url)) return YM_ERR_BAD;
        rargv[0] = NETBIN; rargv[1] = "get"; rargv[2] = url; rargv[3] = (char *)path; rargv[4] = 0;
        argv = rargv; env = env_res;
    }
    int efd = -1;
    pid_t pid = ym_spawn(argv, &efd, env, prot);
    if (pid <= 0) return YM_ERR_NET;
    char line[128]; int ln = 0, killed = 0, exit_ok = 0;
    while (1) {
        int st; pid_t w = waitpid(pid, &st, WNOHANG);
        if (efd >= 0) {
            char b[256]; ssize_t n;
            while ((n = read(efd, b, sizeof b)) > 0)
                for (int k = 0; k < (int)n; k++) {
                    if (b[k] != '\n') { if (ln < (int)sizeof line - 1) line[ln++] = b[k]; continue; }
                    line[ln] = 0; ln = 0;
                    long long g, t;
                    if (sscanf(line, "progress %lld %lld", &g, &t) == 2) {
                        pthread_mutex_lock(&ym_qmu);
                        if (ym_qs.gen == gen && idx >= 0 && idx < ym_qs.n) {
                            struct ym_qitem *q = &ym_qs.q[idx];
                            q->got = g; if (t > 0) q->total = t;
                        }
                        pthread_mutex_unlock(&ym_qmu);
                    }
                }
        }
        if (w == pid) { exit_ok = WIFEXITED(st) && WEXITSTATUS(st) == 0; break; }
        if (w < 0 && errno != EINTR) break;           /* child already reaped: treat as failed */
        pthread_mutex_lock(&ym_qmu);
        int cancel = (ym_qs.gen != gen) || !ym_qs.on;
        pthread_mutex_unlock(&ym_qmu);
        if (cancel && !killed) { kill(pid, SIGTERM); killed = 1; }
        usleep(80000);
    }
    if (efd >= 0) close(efd);
    if (killed) {
        if (direct) {
            char t[400];
            snprintf(t, sizeof t, "%s.m4a.part", path); unlink(t);
            snprintf(t, sizeof t, "%s.aac.part", path); unlink(t);
        } else unlink(part);
        return YM_ERR_BAD;
    }
    if (!exit_ok) return YM_ERR_NET;                  /* relay: the .part stays for HIBYNET_RESUME */
    if (!access(path, R_OK) && ym_file_size(path) > 1024) goto have_audio;
    if (!access(part, R_OK) && ym_file_size(part) > 1024) {
        if (!rename(part, path)) goto have_audio;
    }
    return YM_ERR_NET;
have_audio:
    ym_fetch_cover(it->id, it->thumb, prot);
    pthread_mutex_lock(&ym_qmu);
    if (ym_qs.gen == gen && idx >= 0 && idx < ym_qs.n) {
        struct ym_qitem *q = &ym_qs.q[idx];
        long long sz = ym_file_size(q->path);
        q->state = YQ_DONE; q->err = 0; q->got = q->total = sz > 0 ? sz : 1;
        if (!ym_qs.started && idx == ym_qs.cur) {
            ym_send_play_locked();
        }
    }
    pthread_mutex_unlock(&ym_qmu);
    return YM_ERR_NONE;
}

static void *ym_dl_worker(void *arg)
{
    (void)arg;
    fm_lowprio(15);
    for (;;) {
        struct np_info ni; memset(&ni, 0, sizeof ni); np_get(&ni);
        ym_q_sync(&ni, 0);

        int target = -1, target_direct = 0; unsigned gen = 0; struct ym_item it; char path[340];
        pthread_mutex_lock(&ym_qmu);
        if (ym_qs.on && ym_qs.n > 0) {
            int c = ym_qs.cur;
            if (c < 0) c = ym_qs.cur = 0;
            double now = now_ms();
            /* choose current if it still needs downloading, otherwise the next one */
            for (int pass = 0; pass < 2 && target < 0; pass++) {
                int i = pass == 0 ? c : c + 1;
                if (i < 0 || i >= ym_qs.n) continue;
                struct ym_qitem *q = &ym_qs.q[i];
                int have = q->path[0] && !access(q->path, R_OK) && ym_file_size(q->path) > 1024;
                if (have) {
                    if (q->state != YQ_DONE) { q->state = YQ_DONE; q->err = 0; }
                    if (i == c && !ym_qs.started) ym_send_play_locked();
                    continue;
                }
                if (q->state == YQ_DONE) q->state = YQ_QUEUED;      /* file removed from the card */
                if (q->state == YQ_RUN) continue;
                if (q->state == YQ_FAIL) {
                    if (q->tries >= 2 || now - q->last_fail < 2500) continue;
                    q->state = YQ_QUEUED;
                }
                if (q->state == YQ_QUEUED) {
                    q->state = YQ_RUN; q->err = 0; q->got = q->total = 0;
                    target = i; gen = ym_qs.gen; it = q->it; target_direct = q->direct;
                    ym_cpy(path, sizeof path, q->path);
                    break;
                }
            }
        }
        pthread_mutex_unlock(&ym_qmu);

        if (target < 0) {
            struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_nsec += 250 * 1000000L;
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
            pthread_mutex_lock(&ym_qmu);
            pthread_cond_timedwait(&ym_qcv, &ym_qmu, &ts);
            pthread_mutex_unlock(&ym_qmu);
            continue;
        }
        int rc = ym_dl_item(target, gen, &it, path, target_direct);
        if (rc) ym_q_mark_fail(target, gen, rc);
        else ym_cache_measure();
    }
    return 0;
}

static void ym_dl_start(void)
{
    if (ym_dl_on) return;
    pthread_t t; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 256 << 10); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (!pthread_create(&t, &at, ym_dl_worker, 0)) ym_dl_on = 1;
    pthread_attr_destroy(&at);
}

/* start playing a list of song items from index `start` */
static int ym_play_list(const struct ym_item *items, int n, int start, const char *title, int shuffle)
{
    if (ym_conf.mode == 1 && !ym_conf.url[0]) return -1;
    if (!sd_present()) return YM_ERR_SD;
    int nsong = 0;
    for (int i = 0; i < n; i++) if (items[i].kind == YMK_SONG && ym_valid_id(items[i].id)) nsong++;
    if (nsong <= 0) return -1;
    struct ym_qitem *nq = calloc((size_t)nsong, sizeof *nq);
    if (!nq) return -1;
    int k = 0, cur = -1;
    for (int i = 0; i < n; i++) {
        if (items[i].kind != YMK_SONG || !ym_valid_id(items[i].id)) continue;
        nq[k].it = items[i]; nq[k].state = YQ_QUEUED; nq[k].tries = 0;
        nq[k].direct = (unsigned char)(ym_conf.mode != 1);
        ym_track_path_for(items[i].id, ym_conf.mode, nq[k].path, sizeof nq[k].path);
        if (cur < 0 && i >= start) cur = k;
        k++;
    }
    if (cur < 0) cur = 0;
    ym_dirs();
    pthread_mutex_lock(&ym_qmu);
    ym_q_free_locked();
    ym_qs.q = nq; ym_qs.n = nsong; ym_qs.cur = cur; ym_qs.on = 1;
    ym_qs.gen++;
    ym_qs.mode = shuffle ? 2 : 0xff;
    ym_qs.started = 0; ym_qs.sent_id = 0; ym_qs.t0 = now_ms();
    ym_cpy(ym_qs.title, sizeof ym_qs.title, title && *title ? title : tr("Música online"));
    if (nq[cur].path[0] && !access(nq[cur].path, R_OK) && ym_file_size(nq[cur].path) > 1024) {
        nq[cur].state = YQ_DONE;
        ym_send_play_locked();
    }
    pthread_cond_broadcast(&ym_qcv);
    pthread_mutex_unlock(&ym_qmu);
    ym_dl_start();
    ym_now_refresh();
    return 0;
}

static void ym_queue_toggle(void)
{
    if (!ym_now.have) return;
    if (ym_now.state == YM_NOW_PLAY || ym_now.state == YM_NOW_PAUSE) { pc_toggle(); return; }
    if (ym_now.state == YM_NOW_ERR) {
        pthread_mutex_lock(&ym_qmu);
        if (ym_qs.on && ym_qs.cur >= 0 && ym_qs.cur < ym_qs.n) {
            struct ym_qitem *q = &ym_qs.q[ym_qs.cur];
            q->state = YQ_QUEUED; q->err = 0; q->tries = 0;
        }
        pthread_cond_broadcast(&ym_qcv);
        pthread_mutex_unlock(&ym_qmu);
        return;
    }
    if (ym_now.state == YM_NOW_PREP) {   /* cancel while preparing */
        pthread_mutex_lock(&ym_qmu);
        ym_qs.on = 0; ym_qs.started = 0; ym_qs.gen++;
        pthread_cond_broadcast(&ym_qcv);
        pthread_mutex_unlock(&ym_qmu);
        ym_now_refresh();
    }
}

/* ------------------------------------------------------------------ poll (app thread) */
static int ym_poll(void)
{
    int changed = 0;
    struct ym_job *list = 0;
    pthread_mutex_lock(&ym_jmu);
    list = ym_done; ym_done = 0;
    pthread_mutex_unlock(&ym_jmu);
    while (list) {
        struct ym_job *j = list; list = j->next;
        switch (j->kind) {
        case YJ_HOME:
            if (j->home && j->gen == ym_home_want) {
                if (ym_home && ym_home->nsec > 0 && j->home->state == 3) {
                    /* a refresh failed: keep the shelves on screen, just say so */
                    ym_home->state = 2;
                    toast(tr("No se pudo cargar"));
                } else { if (ym_home) ym_home_free(ym_home); ym_home = j->home; j->home = 0; }
                changed = 1;
            }
            break;
        case YJ_SEARCH:
            if (j->gen == ym_search.gen) {
                ym_list_free(&ym_search.items);
                ym_search.items = j->items; j->items = (struct ym_list){ 0, 0, 0 };
                ym_search.rc = j->rc; ym_search.state = j->rc ? 3 : 2;
                changed = 1;
            }
            break;
        case YJ_DETAIL:
            if (j->det && j->nav_idx >= 0 && j->nav_idx < YM_PAGE_MAX && j->nav_idx <= ym_sp) {
                struct ym_nav *nav = &ym_navs[j->nav_idx];
                if (nav->page == YP_DETAIL && nav->det.gen == j->gen && nav->det.kind == j->dkind && !strcmp(nav->det.hdr.id, j->id)) {
                    ym_list_free(&nav->det.items);
                    if (j->det->state == 3) {
                        /* failed: keep the header we already show (title, cover) under the retry */
                        nav->det.state = 3; nav->det.rc = j->det->rc;
                    } else {
                        nav->det = *j->det;
                    }
                    j->det->items = (struct ym_list){ 0, 0, 0 };
                    changed = 1;
                }
            }
            break;
        case YJ_PING:
            if (j->gen == ym_ping_want) { ym_ping_state = j->rc ? 3 : 2; changed = 1; }
            break;
        case YJ_THUMB: {
            uint32_t h = ym_hash(j->url);
            pthread_mutex_lock(&ym_jmu); ym_pend_del(h, j->big); pthread_mutex_unlock(&ym_jmu);
            if (j->rc == 0) { ym_install_thumb(j->url, j->big); changed = 1; }
            break; }
        }
        ym_job_free(j);
    }
    return changed;
}

/* drop UI-only results on exit (queue and workers stay alive) */
static void ym_jobs_clear(void)
{
    struct ym_job *list = 0; struct ym_job *hi = 0, *lo = 0;
    pthread_mutex_lock(&ym_jmu);
    list = ym_done; ym_done = 0;
    hi = ym_hi; ym_hi = 0;
    lo = ym_lo; ym_lo = 0;
    ym_npend = 0;
    ym_home_want = ym_search_want = ym_ping_want = 0;   /* answers still in flight are dropped */
    pthread_mutex_unlock(&ym_jmu);
    while (list) { struct ym_job *n = list->next; ym_job_free(list); list = n; }
    while (hi) { struct ym_job *n = hi->next; ym_job_free(hi); hi = n; }
    while (lo) { struct ym_job *n = lo->next; ym_job_free(lo); lo = n; }
}
