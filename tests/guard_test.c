/* guard_test.c - hibyguard's memory-pressure policy on the PC (src/hibyguard.c, the real code, run()
 * as is) against scripted memory scenarios, on a virtual clock: /proc/meminfo, /proc/vmstat, the
 * process list, the shared state (shell heartbeat) and the files under /tmp/hibymod and /usr/data are
 * faked through linker wraps (tests/guard_test.sh). Does not touch the device.
 *
 * Scenarios (seconds of virtual time after boot):
 *   lowstable  the owner's 19-12 10:55-11:02 (guard_sd.log): music + Bluetooth, 3.0-3.7 MB free with
 *              few refaults (a short burst at the start), 12 min. Must never ask the shell to restart
 *              itself nor kill it; step 1 must slow down when it frees nothing.
 *   thrash     3.5 MB free and 5000 refaults/s for 50 min, shell 6.4 MB that keeps beating. Step 2
 *              (restart request) at most once per 10 min and spreading out; step 3 kills at least
 *              10 min apart.
 *   thrashsmall the same with a 5.0 MB shell: no restart request at all (it would not help).
 *   zram       the ByOS kernel (24-12): 2.5 MB of MemAvailable for 12 min, but 20 MB of zram swap
 *              free and few refaults. That is not pressure: no step at all, nothing cut, and
 *              /proc is not walked beyond the look for adbd every 2 min.
 *   asked      a restart that was asked for (an update, Settings) is no failed start, neither for safe mode's
 *              counter nor for the ByOS kernel's own; the guard's own restarts are; and seen from HiBy's
 *              kernel the kernel's counter is of another start. And the watchdog's registers (a file): 2 s
 *              left on the R3 II's, nothing touched if they are not what they should be. No virtual time:
 *              wd_reboot() itself.
 * Every other scenario also prints how many times /proc was walked (the guard before 24-12 walked it
 * more than once a second).
 * Exit 0 when every check passes. GUARD_OLD=1 (the old guard): prints what it does, no checks. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define main guard_main
#include GUARD_SRC
#undef main

/* ---------------------------------------------------------------- scenario */
struct phase { int secs; long avail_kb, rr, shell_kb, swap_kb; };   /* avail_kb: MemAvailable; swap_kb: SwapFree (0: no swap) */
static const struct phase SC_LOWSTABLE[] = {
    { 120, 9000, 100, 5900 },                /* after boot: calm */
    { 20, 3684, 2199, 5900 }, { 40, 3236, 1646, 5900 }, { 60, 2908, 884, 5900 },   /* the start of the episode */
    { 60, 3196, 174, 5900 }, { 60, 3144, 100, 5900 }, { 60, 3008, 3, 5900 }, { 60, 3100, 96, 5900 },
    { 240, 3150, 60, 5900 }, { 0, 0, 0, 0 } };
static const struct phase SC_THRASH[] = {
    { 120, 9000, 100, 6400 }, { 3000, 3500, 5000, 6400 }, { 0, 0, 0, 0 } };
static const struct phase SC_THRASHSMALL[] = {
    { 120, 9000, 100, 5000 }, { 1200, 3500, 5000, 5000 }, { 0, 0, 0, 0 } };
static const struct phase SC_ZRAM[] = {
    { 120, 9000, 100, 5900, 24000 }, { 720, 2500, 100, 5900, 20000 }, { 0, 0, 0, 0 } };
static const struct phase *sc; static const char *sc_name;
static double vt = 100.0;                    /* virtual CLOCK_MONOTONIC (s) */
static double sc_t0;
static long refaults;
static const struct phase *cur(void)
{
    double e = vt - sc_t0; const struct phase *p = sc;
    for (; p->secs; p++) { if (e < p->secs) return p; e -= p->secs; }
    return 0;
}
/* ---------------------------------------------------------------- what the guard did */
#define MAXEV 256
static double req_t[MAXEV]; static int nreq;      /* restart requests (rejuv_req created) */
static double kill_t[MAXEV]; static int nkill;    /* shell killed */
static int nhelper, nstep1, nwalk;                /* helpers cut, step 1 runs, passes over /proc */
static char tdir[256];
static uint32_t *beatp;
static int old_guard;
static int asked, byos_k;                    /* scenario "asked": /data has files, and which kernel runs */
static const char *cpuinfo;                  /* ... what /proc/cpuinfo says; /dev/mem is the file "mem" */
static jmp_buf paused;

static void finish(void);
/* ---------------------------------------------------------------- wraps */
static const char *redirect(const char *p, char *buf, size_t n)
{
    if (!strncmp(p, "/tmp/hibymod", 12)) { snprintf(buf, n, "%s/tmp%s", tdir, p + 12); return buf; }
    if (!strncmp(p, "/usr/data", 9)) { snprintf(buf, n, "%s/usr%s", tdir, p + 9); return buf; }
    if (asked && !strncmp(p, "/data", 5)) { snprintf(buf, n, "%s/data%s", tdir, p + 5); return buf; }
    if (!strcmp(p, HM_STATE)) { snprintf(buf, n, "%s/state", tdir); return buf; }
    return p;
}
int __real_open(const char *p, int fl, ...);
/* a file with s in it, already unlinked: what a /proc file read gives */
static int memfile(const char *s)
{
    char p[300]; snprintf(p, sizeof p, "%s/proc.tmp", tdir);
    int f = __real_open(p, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (f < 0) return -1;
    if (write(f, s, strlen(s)) < 0) {}
    lseek(f, 0, SEEK_SET);
    unlink(p);
    return f;
}
enum { P_SHELL = 100, P_PLAYER = 101, P_BUDS = 102, P_DBUS = 103 };
int __wrap_open(const char *p, int fl, ...)
{
    va_list a; va_start(a, fl); int mode = va_arg(a, int); va_end(a);
    char buf[400], s[600];
    const struct phase *ph = cur();
    if (!strcmp(p, "/proc/meminfo")) {
        int k = snprintf(s, sizeof s, "MemTotal: 56936 kB\nMemFree: 2000 kB\nMemAvailable: %ld kB\n", ph ? ph->avail_kb : 9000);
        if (ph && ph->swap_kb) snprintf(s + k, sizeof s - k, "SwapCached: 0 kB\nSwapTotal: 24572 kB\nSwapFree: %ld kB\n", ph->swap_kb);
        return memfile(s);
    }
    if (!strcmp(p, "/proc/vmstat")) { snprintf(s, sizeof s, "nr_free_pages 500\nworkingset_refault %ld\nworkingset_activate 1\n", refaults); return memfile(s); }
    if (!strcmp(p, "/proc/mounts")) return memfile("rootfs / rootfs rw 0 0\n");
    if (!strncmp(p, "/proc/", 6) && p[6] >= '0' && p[6] <= '9') {
        int pid = atoi(p + 6); const char *f = strchr(p + 6, '/'); f = f ? f + 1 : "";
        if (!strcmp(f, "comm")) return memfile(pid == P_SHELL ? "hibyshell\n" : pid == P_PLAYER ? "hiby_player\n" : pid == P_BUDS ? "hibybudsd\n" : "dbus-monitor\n");
        if (!strcmp(f, "statm")) { snprintf(s, sizeof s, "9000 %ld 300 100 0 500 0\n", pid == P_SHELL ? (ph ? ph->shell_kb : 5000) / 4 : 3000L); return memfile(s); }
        if (!strcmp(f, "oom_score_adj")) return (fl & O_ACCMODE) == O_RDONLY ? memfile("0\n") : __real_open("/dev/null", O_WRONLY);
        /* field 22: started 10 s after boot (crash_watch reads the player's; without it the old fake
         * had it look for the player, a walk, every 5 s for the whole run) */
        if (!strcmp(f, "stat")) { snprintf(s, sizeof s, "%d (x) S 1 1 1 0 -1 0 0 0 0 0 0 0 0 0 20 0 1 0 1000 0 0\n", pid); return memfile(s); }
        return -1;
    }
    if (!strcmp(p, "/proc/self/oom_score_adj") || !strncmp(p, "/proc/sys/", 10) || !strcmp(p, "/dev/null")) return __real_open("/dev/null", O_RDWR);
    if (!strcmp(p, HM_STATE)) { char b2[400]; return __real_open(redirect(p, b2, sizeof b2), fl, mode); }   /* the shared state (heartbeat) */
    if (cpuinfo && !strcmp(p, "/proc/cpuinfo")) return memfile(cpuinfo);
    if (cpuinfo && !strcmp(p, "/dev/mem")) { snprintf(buf, sizeof buf, "%s/mem", tdir); return __real_open(buf, O_RDWR); }
    if (!strncmp(p, "/dev/", 5) || !strncmp(p, "/proc/", 6) || !strncmp(p, "/sys/", 5) || (!asked && !strncmp(p, "/data/", 6))) { errno = ENOENT; return -1; }
    const char *q = redirect(p, buf, sizeof buf);
    if ((fl & O_CREAT) && strstr(p, "rejuv_req") && nreq < MAXEV) req_t[nreq++] = vt;
    return __real_open(q, fl, mode);
}
int __real_mkdir(const char *p, mode_t m);
int __wrap_mkdir(const char *p, mode_t m) { char b[400]; return __real_mkdir(redirect(p, b, sizeof b), m) && errno != EEXIST ? -1 : 0; }
int __real_access(const char *p, int m);
int __wrap_access(const char *p, int m) { char b[400]; if (!strcmp(p, "/sys/block/zram0") && byos_k) return 0; if (!strncmp(p, "/proc", 5) || !strncmp(p, "/dev", 4) || !strncmp(p, "/sys", 4) || (!asked && !strncmp(p, "/data", 5))) { errno = ENOENT; return -1; } return __real_access(redirect(p, b, sizeof b), m); }
int __real_stat(const char *p, struct stat *s);
int __wrap_stat(const char *p, struct stat *s) { char b[400]; return __real_stat(redirect(p, b, sizeof b), s); }
int __real_unlink(const char *p);
int __wrap_unlink(const char *p) { char b[400]; return __real_unlink(redirect(p, b, sizeof b)); }
int __real_rename(const char *a, const char *b);
int __wrap_rename(const char *a, const char *b) { char x[400], y[400]; return __real_rename(redirect(a, x, sizeof x), redirect(b, y, sizeof y)); }
static struct dirent de[4]; static int de_i; static DIR *fake_dir = (DIR *)&de;
DIR *__wrap_opendir(const char *p)
{
    if (strcmp(p, "/proc")) { errno = ENOENT; return 0; }
    nwalk++;
    int pids[4] = { P_SHELL, P_PLAYER, P_BUDS, P_DBUS };
    for (int i = 0; i < 4; i++) { memset(&de[i], 0, sizeof de[i]); snprintf(de[i].d_name, sizeof de[i].d_name, "%d", pids[i]); }
    de_i = 0; return fake_dir;
}
struct dirent *__wrap_readdir(DIR *d) { (void)d; return de_i < 4 ? &de[de_i++] : 0; }
int __wrap_closedir(DIR *d) { (void)d; return 0; }
int __wrap_kill(pid_t pid, int sig)
{
    if (sig != SIGKILL) return 0;
    if (pid == P_SHELL && nkill < MAXEV) kill_t[nkill++] = vt;
    else nhelper++;
    return 0;                                     /* helpers and the shell come back at once (their supervisors) */
}
int __wrap_clock_gettime(clockid_t c, struct timespec *t) { (void)c; t->tv_sec = (time_t)vt; t->tv_nsec = (long)((vt - (double)(time_t)vt) * 1e9); return 0; }
time_t __wrap_time(time_t *o) { time_t r = 1797000000 + (time_t)vt; if (o) *o = r; return r; }
int __wrap_nanosleep(const struct timespec *r, struct timespec *rem)
{
    (void)rem;
    double d = r->tv_sec + r->tv_nsec / 1e9;
    const struct phase *ph = cur();
    if (!ph) finish();
    refaults += (long)(ph->rr * d);
    vt += d;
    if (beatp) (*beatp)++;                          /* the shell beats (it is in use) */
    return 0;
}
unsigned __wrap_sleep(unsigned s) { struct timespec t = { s, 0 }; __wrap_nanosleep(&t, 0); return 0; }
int __wrap_mlockall(int f) { (void)f; return 0; }
long __wrap_syscall(long n, ...) { (void)n; return 0; }
int __wrap_dup2(int a, int b) { (void)a; (void)b; return b; }
pid_t __wrap_setsid(void) { return 1; }
int __real_close(int fd);
int __wrap_close(int fd) { return fd <= 2 ? 0 : __real_close(fd); }
int __wrap_ioctl(int fd, unsigned long r, ...) { (void)fd; (void)r; return -1; }
void __wrap_sync(void) {}
int __wrap_pause(void) { if (asked) longjmp(paused, 1); finish(); return 0; }

/* ---------------------------------------------------------------- checks */
static int fails;
static void check(int ok, const char *fmt, ...)
{
    va_list a; va_start(a, fmt); char m[300]; vsnprintf(m, sizeof m, fmt, a); va_end(a);
    printf("  %s %s\n", ok ? "ok  " : "FAIL", m); if (!ok) fails++;
}
static void finish(void)
{
    char p[300], line[600]; snprintf(p, sizeof p, "%s/tmp/guard.log", tdir);
    FILE *f = fopen(p, "r"); nstep1 = 0;
    printf("== %s (%s guard): %.0f s of virtual time\n", sc_name, old_guard ? "OLD" : "new", vt - sc_t0);
    while (f && fgets(line, sizeof line, f)) {
        if (strstr(line, "step 1")) { nstep1++; continue; }   /* counted, not printed */
        if (strstr(line, "free ") && strstr(line, "(min")) continue;
        printf("  | %s", line + 20);
    }
    if (f) fclose(f);
    printf("  step 1 runs: %d, helpers cut: %d, restart requests: %d, shell kills: %d, /proc walks: %d\n", nstep1, nhelper, nreq, nkill, nwalk);
    for (int i = 0; i < nreq; i++) printf("    request at %.0f s\n", req_t[i] - sc_t0);
    if (!old_guard) {
        double mingap = 1e9; for (int i = 1; i < nreq; i++) if (req_t[i] - req_t[i - 1] < mingap) mingap = req_t[i] - req_t[i - 1];
        double kgap = 1e9; for (int i = 1; i < nkill; i++) if (kill_t[i] - kill_t[i - 1] < kgap) kgap = kill_t[i] - kill_t[i - 1];
        if (!strcmp(sc_name, "lowstable")) {
            check(nreq == 0, "low but stable memory: no restart request (%d)", nreq);
            check(nkill == 0, "low but stable memory: shell never killed (%d)", nkill);
            check(nstep1 <= 20, "step 1 slows down when it frees nothing (%d runs in 12 min, was one per 20 s)", nstep1);
        } else if (!strcmp(sc_name, "thrash")) {
            check(nreq >= 1, "thrash with a big shell: a restart request (%d)", nreq);
            check(nreq <= 4, "at most 4 requests in 50 min (%d)", nreq);
            check(nreq < 2 || mingap >= 600, "requests at least 10 min apart (min gap %.0f s)", nreq < 2 ? 0 : mingap);
            check(nkill <= 1, "a shell that keeps beating is killed at most once per episode (%d kills)", nkill);
            check(nkill < 2 || kgap >= 600, "shell kills at least 10 min apart (%d kills, min gap %.0f s)", nkill, nkill < 2 ? 0 : kgap);
        } else if (!strcmp(sc_name, "zram")) {
            check(nstep1 == 0 && nhelper == 0, "little MemAvailable but 20 MB of swap free: no step 1, nothing cut (%d runs, %d cut)", nstep1, nhelper);
            check(nreq == 0 && nkill == 0, "... and the shell is left alone (%d requests, %d kills)", nreq, nkill);
            check(nwalk <= 10, "/proc walked only to look for adbd, every 2 min (%d walks in 14 min)", nwalk);
        } else {
            check(nreq == 0, "thrash with a small shell: no restart request (%d)", nreq);
        }
        if (!strcmp(sc_name, "lowstable")) check(nwalk <= 40, "/proc walked for step 1 and to look for adbd only (%d walks in 12 min, was more than one a second)", nwalk);
    }
    exit(fails ? 1 : 0);
}

/* scenario "asked": every state of the two counters, the two kernels, a good start already seen or not */
static void setf(const char *p, int v)       /* v < 0: no such file */
{
    char b[400], t[16]; const char *q = redirect(p, b, sizeof b);
    if (v < 0) { __real_unlink(q); return; }
    int f = __real_open(q, O_WRONLY | O_CREAT | O_TRUNC, 0644); int n = snprintf(t, sizeof t, "%d\n", v);
    if (f < 0 || write(f, t, n) != n) { perror(q); exit(2); }
    __real_close(f);
}
static int getf(const char *p) { char b[16]; return read_file(p, b, sizeof b) > 0 ? atoi(b) : -1; }
static int run_asked(void)
{
    char b[400]; snprintf(b, sizeof b, "%s/data", tdir); mkdir(b, 0755); snprintf(b, sizeof b, "%s/usr/hibymod/kernel", tdir); mkdir(b, 0755);
    printf("== asked: a restart asked for, and one of the guard's own\n"); asked = 1;
    for (int req = 1; req >= 0; req--) for (byos_k = 1; byos_k >= 0; byos_k--) for (int ok = 0; ok < 2; ok++) for (int t = -1; t < 3; t++) {
        setf(BOOTFAIL, ok ? 0 : 1); setf(BOOT_OK, ok ? 1 : -1); setf(KERNEL_TRIES, t); wd = -1;
        wd_reboot(req ? "requested (test)" : "frozen (test)");
        int f = getf(BOOTFAIL), k = getf(KERNEL_TRIES), wf = ok || req ? 0 : 1, wk = req && byos_k && t > 0 ? (t > 1 ? t - 1 : -1) : t;
        check(f == wf && k == wk, "%s, %s kernel, good start %s, kernel's count %d: %d (failed starts %d)", req ? "asked for" : "the guard's", byos_k ? "ByOS" : "HiBy's", ok ? "seen" : "not yet", t, k, f);
    }
    #define R3II "system type\t\t: XBurst-Based\nmachine\t\t\t: ingenic,x1600_halley6_module_base\n"
    static const struct { const char *cpu, *what; uint32_t r[4]; int hit; } W[] = {
        { R3II, "the R3 II's watchdog with its 30 s", { 0x0393055d, 1, 0x53, 0x2a }, 1 },
        { R3II, "one that is not counting", { 0x0393055d, 0, 0x53, 0x2a }, 0 },
        { R3II, "another clock", { 0x0393055d, 1, 0x53, 0x1a }, 0 },
        { R3II, "less than that left already", { 0x0026003c, 1, 0x13, 0x2a }, 0 },
        { "machine\t\t\t: ingenic,x2000\n", "another chip", { 0x0393055d, 1, 0x53, 0x2a }, 0 },
        { "", "a kernel that does not say which chip", { 0x0393055d, 1, 0x53, 0x2a }, 0 } };
    snprintf(b, sizeof b, "%s/mem", tdir); int f = __real_open(b, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (f < 0 || ftruncate(f, WDT_PHYS + 4096)) { perror(b); return 2; }
    uint32_t *m = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, f, WDT_PHYS); if (m == MAP_FAILED) { perror("mmap"); return 2; }
    for (unsigned i = 0; i < sizeof W / sizeof W[0]; i++) {
        memcpy(m, W[i].r, sizeof W[i].r); m[4] = 0x55; cpuinfo = W[i].cpu; wd = 1000;
        if (!setjmp(paused)) { wd_reboot("requested (test)"); check(0, "wd_reboot() came back"); }
        int same = !memcmp(m, W[i].r, sizeof W[i].r), set = (m[0] & 0xffff) == 92 && (m[0] >> 16) == 61 && m[1] == 1 && m[3] == 0x42a;
        check((W[i].hit ? set : same) && m[4] == 0x55, "%s: %s", W[i].what, set ? "2 s left" : same ? "left as it is" : "something else");
    }
    return fails ? 1 : 0;
}

int main(int argc, char **argv)
{
    sc_name = argc > 1 ? argv[1] : "lowstable";
    sc = !strcmp(sc_name, "thrash") ? SC_THRASH : !strcmp(sc_name, "thrashsmall") ? SC_THRASHSMALL : !strcmp(sc_name, "zram") ? SC_ZRAM : SC_LOWSTABLE;
    old_guard = getenv("GUARD_OLD") != 0;
    setvbuf(stdout, 0, _IONBF, 0);
    snprintf(tdir, sizeof tdir, "/tmp/guard_test.%d", getpid());
    char b[400];
    mkdir(tdir, 0755); snprintf(b, sizeof b, "%s/tmp", tdir); mkdir(b, 0755);
    snprintf(b, sizeof b, "%s/usr", tdir); mkdir(b, 0755); snprintf(b, sizeof b, "%s/usr/hibymod", tdir); mkdir(b, 0755);
    if (!strcmp(sc_name, "asked")) return run_asked();
    /* the shared state: magic and a heartbeat the shell keeps moving */
    snprintf(b, sizeof b, "%s/state", tdir);
    int f = __real_open(b, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (f < 0 || ftruncate(f, HM_STATE_SIZE)) { perror("state"); return 2; }
    struct hm_state *s = mmap(0, HM_STATE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0); close(f);
    if (s == MAP_FAILED) { perror("mmap"); return 2; }
    s->magic = HM_MAGIC; beatp = (uint32_t *)&s->shell_beat;
    sc_t0 = vt;
    return run();
}
