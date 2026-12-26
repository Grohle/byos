/* health.inc.c - a good start, and HiBy's settings kept safe.
 *
 * 1. Safe mode counts failed starts. The firmware's hiby_player.sh adds 1 to /data/.hibymod_bootfail
 *    at every start, before anything else, and only took it back when the player was still alive
 *    120 s later; 3 -> safe mode. A user who switches the player off three times in its first two
 *    minutes (holding the power button) got safe mode (owner, 19-12), and a fresh install used two
 *    of the three starts (its own restarts). Now a start is good as soon as ByOS is really up:
 *      - the shell is running with the display library (it only gets here if the library is
 *        active and its frames are mapped) and the player has drawn through it;
 *      - and the ByOS launcher has been on screen, or that has held for 20 s (no launcher, an app
 *        opened at once, HiBy's own screens, the screen switched off at once).
 *    Then the counter goes back to 0 and the value it had is kept in BOOT_OK, so a player that
 *    still dies in its first 120 s counts again: hibyguard.c writes it back (player crash loops
 *    stay caught, as before). Only with the guard running: without it, the firmware's 120 s
 *    rule stays the only one. A start that never gets here (player crashing, display library
 *    failing, shell crashing before it is up, a frozen screen the user switches off) still
 *    counts. Restarts that ByOS asks for itself (installer, first setup, guard requests) do not
 *    count either (health_uncount, hibyguard.c wd_reboot); clean power-offs never did (S95hibymod
 *    stop).
 *
 * 2. HiBy's settings (/usr/data/user.ini, the settings struct as is, 0xad0 bytes,
 *    docs/research_settings_api.md). hiby_player rewrites it in place on every change
 *    (fopen "wb" + fwrite + fclose, no fsync: settings_save 0x42a2a0) and /usr/data is mounted
 *    without -o sync (tools/build.py, for the music database): for a few seconds after each save
 *    only the truncation may be on flash, and a power cut then leaves it empty. At its next start
 *    the player finds no 0xff header (settings_load 0x42ae40), loads its defaults and saves them:
 *    light theme, first-run wizard, region and time zone gone (owner, 19-12, after forced
 *    power-offs). Here:
 *      - every time the player closes the file after writing it, it is flushed to flash (fsync;
 *        at once, at most once a second), so that window shrinks from ~5-8 s to about 1 s;
 *      - a last-known-good copy (state/user.ini.good) is kept, written atomically, after a good
 *        start and after the settings change (at most once a minute, once the file has been
 *        quiet for 3 s), only of a complete, configured file of this firmware's format and only
 *        if the installer checked the file before this start (userini_checked);
 *      - the installer puts it back before the player starts when the file is damaged or was
 *        reset to its defaults (hibyos_install.sh userini_guard, which defines both);
 *      - region and time zone are kept next to it.
 *    HiBy's own "Restore factory settings" deletes every non-dot entry of /data (recovery_all.sh),
 *    state/ included: a deliberate reset is never undone.
 *
 * 3. The theme: the installer turns the player's dark theme on at every start (dark_theme). If
 *    the user switches HiBy to its light theme in HiBy's own settings while ByOS runs (a valid,
 *    configured file whose theme byte goes 2 -> 1), that choice is remembered (state/theme_light)
 *    and respected from then on; switching back to dark forgets it. A light theme that comes from
 *    a reset to defaults is never taken as a choice (a reset file is not "configured"). */
#include <sys/inotify.h>

#define HL_BOOTFAIL   "/data/.hibymod_bootfail"
#define HL_BOOT_OK    "/tmp/hibymod/boot_ok"          /* this start no longer counts: the counter it had */
#define HL_DATA       "/usr/data"
#define HL_UI         HL_DATA "/user.ini"
#define HL_STATE      "/usr/data/hibymod/state"
#define HL_UI_GOOD    HL_STATE "/user.ini.good"
#define HL_REGION     HL_STATE "/region.good"
#define HL_TZ         HL_STATE "/localtime.good"
#define HL_LIGHT      HL_STATE "/theme_light"
#define HL_CHECKED    "/tmp/hibymod/userini_checked"  /* written by the installer's userini_guard this start */
#define UI_SIZE       0xad0
#define UI_VERSION    0x0134fe6eu                     /* hiby_player v1.3 (settings_load 0x42aee8) */
#define UI_THEME      0x1c                            /* 1 light (theme2), 2 dark (theme3) */
#define UI_REGION     0x814                           /* "US", "ES"...: set by the first-run wizard */

static int hl_good;                    /* this start counted as good (or uncounted) */
static int starts_pending;             /* hibyshell.c: the shell's own count of short starts */
static void starts_write(int n);

static int hl_read_int(const char *p, int dflt)
{
    char b[16]; int f = open(p, O_RDONLY | O_CLOEXEC); if (f < 0) return dflt;
    int n = (int)read(f, b, sizeof b - 1); close(f);
    if (n <= 0) return dflt;
    b[n] = 0; if (b[0] < '0' || b[0] > '9') return dflt;
    return atoi(b);
}
/* write a small file atomically: .new, fsync, rename, fsync of the folder */
static int hl_put(const char *path, const void *buf, size_t n)
{
    char tmp[160]; snprintf(tmp, sizeof tmp, "%s.new", path);
    int f = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (f < 0) return -1;
    int ok = write(f, buf, n) == (ssize_t)n && !fsync(f);
    close(f);
    if (!ok || rename(tmp, path)) { unlink(tmp); return -1; }
    char dir[160]; snprintf(dir, sizeof dir, "%s", path);
    char *sl = strrchr(dir, '/'); if (sl) *sl = 0;
    int d = open(dir, O_RDONLY | O_CLOEXEC); if (d >= 0) { fsync(d); close(d); }
    return 0;
}
static void hl_set_bootfail(int n)
{
    char b[16]; int k = snprintf(b, sizeof b, "%d\n", n);
    if (hl_put(HL_BOOTFAIL, b, k)) lg("arranque: no se pudo escribir el contador (%s)", strerror(errno));
}
/* this start does not count (any more): the counter goes back to what it was before it, and
 * BOOT_OK keeps the value it had (hibyguard.c writes it back if the player still crashes early) */
static void hl_mark(int fails_now, int to)
{
    char b[16]; int k = snprintf(b, sizeof b, "%d\n", fails_now);
    mkdir("/tmp/hibymod", 0755);
    hl_put(HL_BOOT_OK, b, k);
    if (fails_now != to) hl_set_bootfail(to);
    hl_good = 1;
}
/* A restart that ByOS itself asks for (first setup, installer, Settings): this start must not
 * count as a failed one. Only the guard's own restart handles it otherwise (wd_reboot). */
static void health_uncount(const char *why)
{
    if (hl_good || !access(HL_BOOT_OK, F_OK)) return;
    int n = hl_read_int(HL_BOOTFAIL, 0);
    hl_mark(n, n > 0 ? n - 1 : 0);
    lg("arranque: reinicio pedido (%s), este arranque no cuenta (contador %d -> %d)", why, n, n > 0 ? n - 1 : 0);
}
/* by name in /proc (never by taking its lock: a guard starting at that moment would think
 * another one runs and leave) */
static int hl_guard_running(void)
{
    DIR *d = opendir("/proc"); if (!d) return 0;
    struct dirent *e; int found = 0; char p[64], c[32];
    while (!found && (e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        int f = open(p, O_RDONLY | O_CLOEXEC); if (f < 0) continue;
        int n = (int)read(f, c, sizeof c - 1); close(f);
        if (n > 0) { c[n] = 0; if (c[n - 1] == '\n') c[n - 1] = 0; found = !strcmp(c, "hibyguard"); }
    }
    closedir(d);
    return found;
}

/* ---- user.ini */
static uint32_t hl_u32(const unsigned char *b, int off) { return b[off] | b[off + 1] << 8 | b[off + 2] << 16 | (uint32_t)b[off + 3] << 24; }
/* complete, this firmware's format, and configured (first-run wizard done) */
static int hl_ui_ok(const unsigned char *b, ssize_t n)
{
#ifdef HM_MODEL_R1
    /* HiBy R1 V2.0: another settings struct (fields past 0x111c), not this format; the installer's
     * user.ini guard and stock mode are R3 II only (hibyos_install.sh UI_GUARD, STOCK_MODE) */
    (void)b; (void)n; return 0;
#endif
    return n == UI_SIZE && hl_u32(b, 0) == 0xff && hl_u32(b, 4) == UI_VERSION && hl_u32(b, UI_REGION) != 0;
}
static ssize_t hl_read(const char *p, unsigned char *b, size_t cap)
{
    int f = open(p, O_RDONLY | O_CLOEXEC); if (f < 0) return -1;
    ssize_t n = 0, k;
    while ((size_t)n < cap && (k = read(f, b + n, cap - n)) > 0) n += k;
    if ((size_t)n == cap) { char x; if (read(f, &x, 1) > 0) n++; }   /* longer than expected: not ours to judge */
    close(f);
    return n;
}
static int hl_prev_theme = -1, hl_snaps, hl_syncs;
static double hl_dirty_t, hl_snap_t = -1e9;
static void hl_snapshot(void)
{
    static unsigned char a[UI_SIZE + 1], b2[UI_SIZE + 1], g[UI_SIZE + 1];
    ssize_t n = hl_read(HL_UI, a, UI_SIZE);
    if (!hl_ui_ok(a, n)) return;
    msleep(50);
    if (hl_read(HL_UI, b2, UI_SIZE) != n || memcmp(a, b2, n)) { hl_dirty_t = now_ms(); return; }   /* being written: later */
    /* the theme the user picks in HiBy's settings (see 3. above) */
    int th = (int)hl_u32(a, UI_THEME);
    if (hl_prev_theme == 2 && th == 1) {
        int f = open(HL_LIGHT, O_WRONLY | O_CREAT | O_CLOEXEC, 0644); if (f >= 0) { fsync(f); close(f); }
        lg("ajustes de HiBy: tema claro elegido en HiBy, se respeta en los arranques siguientes");
    } else if (hl_prev_theme == 1 && th == 2 && !access(HL_LIGHT, F_OK)) {
        unlink(HL_LIGHT);
        lg("ajustes de HiBy: vuelta al tema oscuro");
    }
    if (th == 1 || th == 2) hl_prev_theme = th;
    if (hl_read(HL_UI_GOOD, g, UI_SIZE) == n && !memcmp(a, g, n)) return;
    if (hl_put(HL_UI_GOOD, a, n)) { lg("ajustes de HiBy: no se pudo guardar la copia (%s)", strerror(errno)); return; }
    hl_snaps++; hl_snap_t = now_ms();
    /* region and time zone (a file and a symlink of their own) */
    char r[64]; ssize_t rn = hl_read(HL_DATA "/region", (unsigned char *)r, sizeof r - 1);
    if (rn > 0 && rn < (ssize_t)sizeof r - 1) {
        char o[64]; ssize_t on = hl_read(HL_REGION, (unsigned char *)o, sizeof o - 1);
        if (on != rn || memcmp(o, r, rn)) hl_put(HL_REGION, r, rn);
    }
    char tz[128]; ssize_t tn = readlink(HL_DATA "/localtime", tz, sizeof tz - 1);
    if (tn > 0 && !strncmp(tz, "/usr/share/zoneinfo/", 20)) {
        char o[128]; ssize_t on = hl_read(HL_TZ, (unsigned char *)o, sizeof o - 1);
        if (on != tn || memcmp(o, tz, tn)) hl_put(HL_TZ, tz, tn);
    }
    if (hl_snaps == 1 || hl_snaps % 20 == 0) lg("ajustes de HiBy: copia buena guardada (%d en este arranque, %d escrituras de HiBy aseguradas)", hl_snaps, hl_syncs);
}
static void hl_flush_ui(void)
{
    int f = open(HL_UI, O_RDONLY | O_CLOEXEC);
    if (f >= 0) { fsync(f); close(f); hl_syncs++; }
}

static void *health_thread(void *arg)
{
    (void)arg;
    double t0 = now_ms();
    int in = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (in >= 0 && inotify_add_watch(in, HL_DATA, IN_CLOSE_WRITE | IN_MOVED_TO) < 0) { close(in); in = -1; }
    int checked = !access(HL_CHECKED, F_OK), seen_launcher = 0;
    mkdir(HL_STATE, 0755);
    if (!access(HL_BOOT_OK, F_OK)) hl_good = 1;     /* a shell restarted in this start: already done */
    int decided = hl_good;
    double flush_due = 0, flush_last = -1e9;   /* at most one fsync a second (the volume wheel saves ~20/s) */
    for (;;) {
        struct pollfd p = { in, POLLIN, 0 };
        int wait = 1000;
        if (flush_due > 0) { double d = flush_due - now_ms(); wait = d < 0 ? 0 : d < 1000 ? (int)d + 1 : 1000; }
        int r = in >= 0 ? poll(&p, 1, wait) : (msleep(wait), 0);
        double t = now_ms();
        if (r > 0) {
            char buf[1024] __attribute__((aligned(__alignof__(struct inotify_event))));
            ssize_t n;
            while ((n = read(in, buf, sizeof buf)) > 0) {
                for (char *q = buf; q < buf + n; ) {
                    struct inotify_event *e = (struct inotify_event *)q;
                    if (e->len && !strcmp(e->name, "user.ini")) {
                        hl_dirty_t = t;
                        if (flush_due <= 0) flush_due = flush_last + 1000 > t ? flush_last + 1000 : t;
                    }
                    q += sizeof *e + e->len;
                }
            }
        }
        if (flush_due > 0 && now_ms() >= flush_due) { hl_flush_ui(); flush_last = now_ms(); flush_due = 0; }
        /* 1. a good start */
        if (!decided && !access(HL_BOOT_OK, F_OK)) { hl_good = decided = 1; hl_dirty_t = t; }   /* taken back already (a restart asked for) */
        if (!decided) {
            if (launcher_on) seen_launcher = 1;
#ifdef HM_LOCK
            if (lk_seen) seen_launcher = 1;       /* it started locked: the lock screen is up and running (lock.inc.c) */
#endif
            int drawn = st->frames != 0 || st->cap_frames != 0;   /* through the library (counted since the player started) */
            int alive = player_pid > 0 ? kill(player_pid, 0) == 0 : 1;
            if (drawn && alive && (seen_launcher || t - t0 > 20000)) {
                decided = 1; hl_dirty_t = t;          /* and a first copy of HiBy's settings */
                if (!hl_guard_running()) {
                    /* nobody would count a later player crash again: the firmware's 120 s rule stays */
                    lg("arranque: sin hibyguard, cuenta la regla de 120 s del firmware");
                } else {
                    int n = hl_read_int(HL_BOOTFAIL, 0);
                    hl_mark(n, 0);
                    /* the shell's own self-repair counter (hibyshell.c self_heal: starts shorter than
                     * 25 s) also took forced power-offs for a crash loop: after the 4th the user's home
                     * layout was set aside (VM 19-12). A start that got this far is not one; shells
                     * restarted later in this start still count (hl_good is already set for them). */
                    starts_pending = 0; starts_write(0);
                    lg("arranque: bueno a los %.1f s del shell (%s), contador de fallos %d -> 0", (t - t0) / 1000, seen_launcher ? "launcher" : "pantalla estable", n);
                }
            }
        }
        /* 2. last-known-good copy of user.ini */
        if (checked && decided && hl_dirty_t > 0 && t - hl_dirty_t > 3000 && t - hl_snap_t > 60000) {
            hl_dirty_t = 0;
            hl_snapshot();
        }
    }
    return 0;
}
static void health_start(void)
{
    pthread_t th; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 64 * 1024);
    if (!pthread_create(&th, &a, health_thread, 0)) pthread_detach(th);
    pthread_attr_destroy(&a);
}
