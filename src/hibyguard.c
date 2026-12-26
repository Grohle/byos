/* hibyguard - ByOS stability guard.
 *
 * The R3 II has 57 MB of RAM and its kernel has no swap. When memory runs short the kernel does
 * not kill anything: it keeps evicting the program code of every process from the page cache and
 * reading it back from flash (workingset_refault climbs by thousands per second). Everything
 * crawls, adbd cannot fork, the player stutters and the device looks frozen, sometimes for
 * minutes, sometimes for good. HiBy's stock firmware does the same after long uptimes.
 *
 * This daemon is built to keep working while that happens:
 *   - all of it is locked in RAM (mlockall) and it runs at real-time priority, so it is never
 *     paged out or starved;
 *   - every second it reads MemAvailable and the refault rate (pages read back per second);
 *   - under pressure it escalates, each step with its own cool-down:
 *       1. cut ByOS's helpers (covers, tags, mixes, network unless the radio is playing) and free
 *          the reclaimable kernel objects (never the page cache: that is the code everyone needs);
 *          low free memory alone gets only this step, less often while it frees nothing;
 *       2. only while code is being re-read from flash (thrash) and only for a shell big enough to
 *          gain from it: ask the shell to restart itself in place (it does so at its idle home
 *          screen), at most once every 10 min and less often each time (SHELL_REJUV_KB, L2_GAP_*);
 *          under severe thrash the headphone helpers go too;
 *       3. kill the shell if it is still big and no longer beats, or near OOM (its supervisor
 *          restarts it; the screen keeps its last image meanwhile), at most every 10 min;
 *       4. only if the device is truly frozen (severe pressure AND the shell, which beats at
 *          least every 300 ms, has not beaten for a minute although it runs), let the hardware
 *          watchdog restart it: a restart in ~30 s beats a frozen player. Heavy but working use
 *          never gets here. The reason goes to the SD card.
 *   - the player (and whatever is playing) is never touched; it, adbd and this guard get the
 *     strongest protection from the kernel's OOM killer.
 *
 * Hardware watchdog: fed every second while this runs. Disable it with the file
 * /usr/data/hibymod/guard_nowd. Two watchdog restarts within 30 minutes disable it by themselves
 * (guard_reboots), so a bug can never cause a restart loop. Any signal that stops the guard
 * disarms the watchdog first (magic close). With the ByOS kernel its boot guard holds the
 * watchdog until the system is healthy (/proc/bootguard "armed"); the guard arms it only after
 * that, and an intentional restart first reports healthy so it does not count as a failed start.
 *
 * 24-12, the ByOS kernel has zram (compressed swap in RAM) and the guard must not cost anything
 * while the memory is fine:
 *   - "free" is MemAvailable + SwapFree everywhere below (sample()): what the kernel can still
 *     hand out by itself. With zram a low MemAvailable is the normal state, not pressure;
 *     counted alone it would have the guard cut helpers the user is waiting for. HiBy's kernel
 *     has no swap: SwapFree is 0 and every level means what it meant. The refault rate (file
 *     pages read back from flash) is unchanged: it is the stall itself, with or without swap;
 *   - nothing is written to /proc/sys/vm/drop_caches any more (step 1 wrote 2). It also throws
 *     away the cached pages of every file nobody has open, and they come back from the flash;
 *   - /proc is not walked while the memory is fine. It was, in full (one file per process):
 *     every second for the shell's heartbeat, every 10 s for the OOM protection and twice more
 *     every 30 s for the status line. The shell, the player and adbd are now found once and then
 *     checked by pid (pids_check); only steps 1 and 2 still walk it, to cut helpers;
 *   - after CALM_SLOW_S s of calm memory the loop runs every CALM_TICK s instead of every second
 *     (one read of /proc/meminfo and one of /proc/vmstat each time); the first look that is not
 *     calm brings it back to one second, which is what every counter below is in.
 *
 *   hibyguard            run (one instance; a second one exits)
 *   hibyguard reboot     restart the device through the watchdog (instead of "reboot", which
 *                        powers the R3 II off)
 *   hibyguard status     print the last status line
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/watchdog.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "hm_shared.h"

#define DIR_TMP     "/tmp/hibymod"
#define LOG_TMP     DIR_TMP "/guard.log"
#define STATUS      DIR_TMP "/guard.status"
#define LOCKF       DIR_TMP "/guard.lock"
#define REBOOT_REQ  DIR_TMP "/guard_reboot"
#define REJUV_REQ   DIR_TMP "/rejuv_req"
#define NOWD        "/usr/data/hibymod/guard_nowd"
#define REBOOTS     "/usr/data/hibymod/guard_reboots"
#define SD_LOGDIR   "/usr/data/mnt/sd_0/ByOS/logs"

/* thresholds (KB of MemAvailable, pages refaulted per second)
 * 17-12, calibrated on the device: idle sits at 4.3-6.2 MB free (player 12-13.5 MB, shell
 * 4.5-7.4 MB), so the old 6000/5000 counted normal browsing as permanent pressure and asked
 * the shell to restart every minute. Real thrash measured ~3.5 MB free with ~5000 refaults/s. */
#define CALM_KB     4800    /* was 6000: the idle level was always "pressure" */
#define PRESS_KB    4000    /* was 5000: below the normal idle level */
#define SEV_KB      3000    /* unchanged: genuinely little margin left */
#define L3_HARD     150     /* s of severe pressure after which even a busy shell is restarted */
#define CRIT_KB     2048    /* below this a busy shell is restarted anyway (the kernel OOM killer is next) */
#define PRESS_RR    900     /* was 600: ordinary code re-reads hovered around it */
#define SEV_RR      2000    /* was 1500; the measured stall was ~5000/s */
#define L1_AFTER    3       /* s of pressure */
#define L2_AFTER    10      /* (the old step 2: s of pressure; now L2_THRASH_S of heavy thrash) */
#define L3_AFTER    40      /* s of severe pressure */
#define L4_STALL    60      /* s without a shell heartbeat (while it runs) under severe pressure */
#define SHELL_BIG_KB 6000
/* 19-12 (owner, 1.2.5, music + Bluetooth): 10:58-11:02 MemAvailable sat at 3.0-3.2 MB with only
 * 3-174 refaults/s: little free memory, but no thrash (the working set fits, nothing is re-read
 * from flash). Every second under PRESS_KB counted as pressure, so step 2 asked the shell to
 * restart once a minute for five minutes (and cut the headphone daemon, which the shell starts
 * again: churn); the owner saw ByOS freeze and restart on every return to the home screen. Restarting a ~6 MB
 * shell gains ~1-1.5 MB for a few minutes (fresh it is ~4.5 MB and it reloads fonts, icons and the
 * wallpaper from flash, which under real pressure means more refaults). So:
 *   - thrash (refaults) is what escalates; a low MemAvailable alone only runs step 1 (helpers,
 *     kernel objects), whose interval doubles while it frees nothing;
 *   - step 2 needs L2_THRASH_S s of heavy thrash (above SEV_RR: the 10:55 start of the episode,
 *     ~2200 then ~1600 refaults/s for a minute, is not that) AND a shell big enough for a restart
 *     to gain something (SHELL_REJUV_KB), then backs off: 10 min, 20, 40, 60 between requests
 *     (back to 10 after 30 min calm); its helper cuts at most once a minute. The shell restarts only on its home screen with nobody touching it for 20 s
 *     (hibyshell.c maybe_rejuvenate): never inside an app, never under the user's finger;
 *   - the headphone helpers (hibybudsd, dbus-monitor) are cut only under severe thrash;
 *   - step 3 (kill a shell that is big and no longer beats, or near OOM) at most every 10 min; a
 *     shell that still beats is killed after L3_HARD s of severe thrash only once until the memory
 *     is calm again (guard_test: 5 kills in 50 min of continuous thrash before, 1 now). */
#define L2_THRASH_S     30   /* s of heavy thrash (refaults above SEV_RR) before step 2 */
#define SHELL_REJUV_KB  5600 /* below this a restart frees < ~1 MB: not worth a visible restart */
#define L1_GAP_MIN      20   /* s between step 1 runs while they free something */
#define L1_GAP_MAX      300  /* ... and at most this when they free nothing */
#define L1_USEFUL_KB    256  /* step 1 "freed something": a helper cut or this much more available */
#define L2_GAP_FIRST    600  /* s after a step 2 request before the next one; doubles each time */
#define L2_GAP_MAX      3600
#define L3_GAP          600  /* s between two step 3 kills */
#define CALM_RESET_S    1800 /* s of calm after which the back-offs start again from the beginning */
#define CALM_SLOW_S     10   /* s of calm after which the loop slows down ... */
#define CALM_TICK       3    /* ... to one look every this many s (the watchdog's timeout is 30 s) */
#define PIDS_GAP        10   /* s between two walks of /proc while the shell or the player is not found */
#define PIDS_GAP_ADBD   120  /* ... while only adbd is not (with ADB off it never appears) */

static int wd = -1;
static volatile sig_atomic_t stopping;
static const volatile struct hm_state *hs;   /* the shell/library heartbeat and PCM state (hm_shared.h) */

static double mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

static void wd_disarm(void)
{
    if (wd >= 0) { if (write(wd, "V", 1) != 1) {} close(wd); wd = -1; }
}
static void on_signal(int s)
{
    wd_disarm();
    if (s == SIGTERM || s == SIGINT || s == SIGHUP) { stopping = 1; _exit(0); }
    signal(s, SIG_DFL); raise(s);
}

/* the card really mounted (in USB storage mode the empty mount point is internal storage) */
static int sd_mounted(void)
{
    static char b[4096]; int f = open("/proc/mounts", O_RDONLY | O_CLOEXEC); if (f < 0) return 0;
    int n = (int)read(f, b, sizeof b - 1); close(f); if (n <= 0) return 0; b[n] = 0;
    return strstr(b, " /usr/data/mnt/sd_0 ") || strstr(b, " /data/mnt/sd_0 ");
}
static void logl(int to_sd, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
static void logl(int to_sd, const char *fmt, ...)
{
    char msg[400]; va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    char line[480]; time_t now = time(0); struct tm tm; localtime_r(&now, &tm);
    struct timespec up; clock_gettime(CLOCK_MONOTONIC, &up);
    int n = snprintf(line, sizeof line, "%04d-%02d-%02d %02d:%02d:%02d up %ld %s\n", tm.tm_year + 1900, tm.tm_mon + 1,
                     tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, (long)up.tv_sec, msg);
    struct stat sb;
    if (!stat(LOG_TMP, &sb) && sb.st_size > 96 * 1024) rename(LOG_TMP, LOG_TMP ".old");
    int f = open(LOG_TMP, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (f >= 0) { if (write(f, line, n) != n) {} close(f); }
    if (to_sd && sd_mounted()) { mkdir("/usr/data/mnt/sd_0/ByOS", 0755); mkdir(SD_LOGDIR, 0755); }
    if (to_sd && sd_mounted() && !stat(SD_LOGDIR, &sb)) {
        if (!stat(SD_LOGDIR "/guard.log", &sb) && sb.st_size > 256 * 1024) rename(SD_LOGDIR "/guard.log", SD_LOGDIR "/guard.log.old");
        f = open(SD_LOGDIR "/guard.log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        if (f >= 0) { if (write(f, line, n) != n) {} fsync(f); close(f); }
    }
}

static int read_file(const char *p, char *b, int cap)
{
    int f = open(p, O_RDONLY | O_CLOEXEC); if (f < 0) return -1;
    int n = (int)read(f, b, cap - 1); close(f); if (n < 0) return -1; b[n] = 0; return n;
}
static int write_str(const char *p, const char *s)
{
    int f = open(p, O_WRONLY | O_CLOEXEC); if (f < 0) return -1;
    int r = (int)write(f, s, strlen(s)); close(f); return r;
}
static long field(const char *b, const char *key)
{
    const char *m = strstr(b, key); return m ? atol(m + strlen(key)) : -1;
}

/* avail: MemAvailable + SwapFree, the level every threshold is compared with; swap: SwapFree
 * alone (0 without swap: HiBy's kernel), for the log */
struct sample { long avail, swap, refault; };
static int sample(struct sample *s)
{
    static char b[2048];
    if (read_file("/proc/meminfo", b, sizeof b) <= 0) return -1;
    s->avail = field(b, "MemAvailable:");
    s->swap = field(b, "SwapFree:"); if (s->swap < 0) s->swap = 0;
    if (s->avail >= 0) s->avail += s->swap;
    if (read_file("/proc/vmstat", b, sizeof b) <= 0) return -1;
    s->refault = field(b, "workingset_refault ");
    return s->avail < 0 ? -1 : 0;
}

/* processes by name; act() returns 1 when it did something to that pid */
typedef int (*proc_fn)(int pid, const char *comm, void *ctx);
static int for_procs(proc_fn fn, void *ctx)
{
    DIR *d = opendir("/proc"); if (!d) return 0;
    struct dirent *e; int n = 0; char p[64], comm[32];
    while ((e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        int k = read_file(p, comm, sizeof comm); if (k <= 0) continue;
        if (comm[k - 1] == '\n') comm[k - 1] = 0;
        n += fn(atoi(e->d_name), comm, ctx);
    }
    closedir(d);
    return n;
}
static int oom_adj_of(int pid)
{
    char p[64], b[16]; snprintf(p, sizeof p, "/proc/%d/oom_score_adj", pid);
    return read_file(p, b, sizeof b) > 0 ? atoi(b) : 0;
}
static int rss_kb_of(int pid)
{
    char p[64], b[96]; snprintf(p, sizeof p, "/proc/%d/statm", pid);
    long sz, res; if (read_file(p, b, sizeof b) <= 0 || sscanf(b, "%ld %ld", &sz, &res) != 2) return -1;
    return (int)(res * 4);
}
static int set_adj(int pid, int v)
{
    char p[64], b[16]; snprintf(p, sizeof p, "/proc/%d/oom_score_adj", pid); snprintf(b, sizeof b, "%d", v);
    return write_str(p, b) > 0;
}

static int is_in(const char *c, const char *const *list) { for (; *list; list++) if (!strcmp(c, *list)) return 1; return 0; }

static const char *const HELPERS[] = { "hibywall", "hibytag", "hibymix", 0 };
static const char *const HELPERS2[] = { "hibybudsd", "dbus-monitor", 0 };
struct cut { int lvl, severe; };
static int kill_helpers(int pid, const char *comm, void *ctx)
{
    const struct cut *c = ctx; int lvl = c->lvl;
    /* hibytag con -700: esta copiando o cambiando la base de datos de la biblioteca (dbsnapshot,
     * apply-staged): cortarlo a medias dejaba una copia rota y la sincronizacion caia */
    int victim = (is_in(comm, HELPERS) && !(!strcmp(comm, "hibytag") && oom_adj_of(pid) <= -500)) || (lvl >= 2 && is_in(comm, HELPERS2))
              || (!strcmp(comm, "hibynet") && oom_adj_of(pid) > -500)    /* radio: the shell gives it -700 */
              /* ByOS Sync: -700 while a client is connected or pairing (never cut then). Idle it
               * holds ~300 KB: cutting it freed nothing that mattered and, with Wi-Fi sync on,
               * made the player vanish from the network every 20 s at the 4.6-5 MB this device
               * usually has free (it was cut over and over while browsing normally). 17-12: only
               * under SEVERE pressure and only if it holds more than 1 MB; the shell no longer
               * cuts it at all (sync.inc.c). */
              || (!strcmp(comm, "hibysync") && oom_adj_of(pid) > -500 && c->severe && rss_kb_of(pid) * (sysconf(_SC_PAGESIZE) / 4096) > 1024);
    return victim && kill(pid, SIGKILL) == 0;
}
/* The three processes the guard looks at, by pid: found once (the first of each name), then
 * checked through their own comm file, which also tells a pid that went to someone else. /proc
 * is walked again only when one of them is gone, and then at most every PIDS_GAP s (every
 * PIDS_GAP_ADBD s when only adbd is missing). 0 = not running, as far as the last walk saw. */
static int pid_shell, pid_player, pid_adbd; static double pids_t = -1e9;
static int pid_is(int pid, const char *a, const char *b)
{
    char p[64], c[32];
    if (pid <= 0) return 0;
    snprintf(p, sizeof p, "/proc/%d/comm", pid);
    int k = read_file(p, c, sizeof c); if (k <= 0) return 0;
    if (c[k - 1] == '\n') c[k - 1] = 0;
    return !strcmp(c, a) || (b && !strcmp(c, b));
}
static int pids_find(int pid, const char *comm, void *ctx)
{
    (void)ctx;
    if (!strcmp(comm, "hibyshell")) { if (!pid_shell) pid_shell = pid; }
    else if (!strcmp(comm, "hiby_player") || !strcmp(comm, "system_main_thr")) { if (!pid_player) pid_player = pid; }
    else if (!strcmp(comm, "adbd")) { if (!pid_adbd) pid_adbd = pid; }
    return 0;
}
static void pids_check(double t)
{
    if (!pid_is(pid_shell, "hibyshell", 0)) pid_shell = 0;
    if (!pid_is(pid_player, "hiby_player", "system_main_thr")) pid_player = 0;
    if (!pid_is(pid_adbd, "adbd", 0)) pid_adbd = 0;
    if (pid_shell && pid_player && pid_adbd) return;
    if (t - pids_t < (pid_shell && pid_player ? PIDS_GAP_ADBD : PIDS_GAP)) return;
    pids_t = t; for_procs(pids_find, 0);
}
static int find_player(int pid, const char *comm, void *ctx)
{
    if (!strcmp(comm, "hiby_player") || !strcmp(comm, "system_main_thr")) { *(int *)ctx = pid; return 1; }
    return 0;
}
/* the strongest OOM protection for what must live: the player, adbd and ourselves.
 * 17-12 (dynamic budget): the player keeps -1000 only while it is actually sounding (the shared
 * state says its PCM was written less than 2 s ago); paused/stopped it drops to -500, so its
 * 12-13.5 MB (mostly mapped code/libraries the kernel can reclaim) is available to the
 * foreground app, and a true OOM takes it after the ByOS helpers and before the shell. When
 * play resumes it is back to -1000 within 10 s. Killing a stopped player still restarts the
 * device (HiBy quirk, rc=255 -> USB screen), so this is the last resort, not the first: helpers
 * (600) and BT daemons (-400) go first, and the shell's watchers trim caches and canvases long
 * before anyone is killed. Unknown state (no shared state mapped yet): protect fully. */
#define PLAYER_IDLE_ADJ (-500)
#define PCM_SOUNDING_MS 2000
static long mono_ms(void)
{
    struct timespec up; clock_gettime(CLOCK_MONOTONIC, &up);
    return (long)up.tv_sec * 1000 + up.tv_nsec / 1000000;
}
static int player_sounding(void)
{
    return hs && hs->pcm_open && hs->pcm_last_ms && mono_ms() - (long)hs->pcm_last_ms < PCM_SOUNDING_MS;
}
static void protect(double t)
{
    pids_check(t);
    if (pid_player) {
        int v = player_sounding() ? -1000 : PLAYER_IDLE_ADJ;
        if (oom_adj_of(pid_player) != v) set_adj(pid_player, v);
    }
    if (pid_adbd && oom_adj_of(pid_adbd) > -800) set_adj(pid_adbd, -800);
}

/* boot-loop breaker: two watchdog restarts within 30 minutes switch the watchdog off */
static int recent_reboots(time_t now)
{
    char b[512]; if (read_file(REBOOTS, b, sizeof b) <= 0) return 0;
    int n = 0; for (char *s = strtok(b, "\n"); s; s = strtok(0, "\n")) { long t = atol(s); if (t > 0 && now - t < 1800) n++; }
    return n;
}
/* The ByOS kernel's boot guard (os/kernel44/patches/0006) owns the hardware watchdog from its
 * first second until userland reports healthy (/tmp/bootguard.healthy); /proc/bootguard then
 * says "released". One owner at a time: the guard is not armed here before that. HiBy's own
 * kernel has no /proc/bootguard, so nothing changes there. */
#define BG_PROC    "/proc/bootguard"
#define BG_HEALTHY "/tmp/bootguard.healthy"
static int wd_wait_bg;                        /* arming deferred until the boot guard lets go */
static int bg_holds(void)
{
    char b[64];
    return read_file(BG_PROC, b, sizeof b) > 0 && !strncmp(b, "armed", 5);
}
static void wd_open(void)
{
    if (bg_holds()) {
        if (!wd_wait_bg) logl(0, "watchdog: held by the kernel's boot guard until the system is healthy");
        wd_wait_bg = 1;
        return;
    }
    wd_wait_bg = 0;
    if (!access(NOWD, F_OK)) { logl(0, "watchdog: off (%s)", NOWD); return; }
    time_t now = time(0);
    if (recent_reboots(now) >= 2) {
        int f = open(NOWD, O_WRONLY | O_CREAT | O_CLOEXEC, 0644); if (f >= 0) close(f);
        logl(1, "watchdog: two restarts by the guard within 30 min -> watchdog switched off (delete %s to re-enable)", NOWD);
        return;
    }
    wd = open("/dev/watchdog", O_WRONLY | O_CLOEXEC);
    if (wd < 0) { logl(0, "watchdog: cannot open (%s)", strerror(errno)); return; }
    int to = 30; ioctl(wd, WDIOC_SETTIMEOUT, &to);
    to = 0; ioctl(wd, WDIOC_GETTIMEOUT, &to);
    logl(0, "watchdog: armed, timeout %d s", to);
}
static void wd_feed(void) { if (wd >= 0) { if (ioctl(wd, WDIOC_KEEPALIVE, 0) < 0 && write(wd, "1", 1) != 1) {} } }
/* ---- safe-mode counter (/data/.hibymod_bootfail; the firmware's hiby_player.sh adds 1 at every
 * start, 3 -> safe mode). The shell takes the start back as soon as ByOS is really up and keeps
 * the value the counter had in BOOT_OK (src/health.inc.c). Here:
 *   - a restart someone asked for (installer, first setup, Settings) does not count either;
 *   - a player that still dies in its first 120 s (crash: hiby_player.sh leaves crash_reboot
 *     before restarting) counts again, so player crash loops still lead to safe mode, as with the
 *     firmware's own 120 s rule. A clean power-off never leaves crash_reboot (S95hibymod stop). */
#define BOOTFAIL    "/data/.hibymod_bootfail"
#define BOOT_OK     DIR_TMP "/boot_ok"
#define CRASH_MARK  DIR_TMP "/crash_reboot"
static void put_small(const char *path, const char *s)
{
    char tmp[96]; snprintf(tmp, sizeof tmp, "%s.new", path);
    int f = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644); if (f < 0) return;
    int ok = write(f, s, strlen(s)) == (ssize_t)strlen(s) && !fsync(f);
    close(f);
    if (!ok || rename(tmp, path)) { unlink(tmp); return; }
    int d = open(strstr(path, "/data/") == path ? "/data" : DIR_TMP, O_RDONLY | O_CLOEXEC); if (d >= 0) { fsync(d); close(d); }
}
static void boot_uncount(void)
{
    char b[16];
    if (!access(BOOT_OK, F_OK)) return;            /* already taken back (good start) */
    int n = read_file(BOOTFAIL, b, sizeof b) > 0 && b[0] >= '0' && b[0] <= '9' ? atoi(b) : 0;
    snprintf(b, sizeof b, "%d\n", n); put_small(BOOT_OK, b);
    if (n > 0) { snprintf(b, sizeof b, "%d\n", n - 1); put_small(BOOTFAIL, b); }
    logl(0, "restart asked for: this start does not count (counter %d -> %d)", n, n > 0 ? n - 1 : 0);
}
/* The ByOS kernel counts its starts too (os/kernel44/ramboot/byoskernel.sh): +1 each time it is started, forgotten
 * once the player has been up for 30 s, and with two that were never confirmed HiBy's kernel stays. A restart asked
 * for earlier than that (26-12: an update left for the next start asks for it 12 s after the player) is no failed
 * start of it either: the next one was the last attempt, and a power cut in it left the player without zram. Only
 * when that kernel is the one running (it is the one with zram: the script tells them apart the same way): seen from
 * HiBy's, the count is of a start that did fail. */
#define KERNEL_TRIES "/usr/data/hibymod/kernel/tries"
#define KERNEL_BYOS  "/sys/block/zram0"
static void kernel_uncount(void)
{
    char b[16];
    if (access(KERNEL_BYOS, F_OK) || read_file(KERNEL_TRIES, b, sizeof b) <= 0 || b[0] < '1' || b[0] > '9') return;
    int n = atoi(b) - 1;
    if (n > 0) { snprintf(b, sizeof b, "%d\n", n); put_small(KERNEL_TRIES, b); }
    else unlink(KERNEL_TRIES);
    logl(0, "restart asked for: nor does this start of the ByOS kernel (unconfirmed starts %d -> %d)", n + 1, n);
}
static int pl_pid; static double pl_t0, pl_gone_t;
/* the clock of /proc/<pid>/stat's start time (it includes suspend) */
static double boottime(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void crash_watch(void)
{
    double t = boottime();
    if (pl_gone_t > 0) {                           /* the player is gone: crash or shutdown? */
        if (!access(CRASH_MARK, F_OK)) {
            double age = pl_gone_t - pl_t0;
            char b[16];
            if (age < 120 && read_file(BOOT_OK, b, sizeof b) > 0 && b[0] >= '0' && b[0] <= '9') {
                put_small(BOOTFAIL, b); unlink(BOOT_OK);
                logl(1, "player crashed %.0f s after it started: this start counts again (failed starts: %d)", age, atoi(b));
            }
            pl_gone_t = -1;                        /* once */
        } else if (t - pl_gone_t > 30) pl_gone_t = -1;   /* its crash report takes a few s first */
        return;
    }
    if (pl_gone_t < 0) return;
    if (pl_pid > 0) {
        if (kill(pl_pid, 0) && errno == ESRCH) { pl_gone_t = t; pl_pid = 0; }
        return;
    }
    static double next; if (t < next) return; next = t + 5;
    int p = 0; for_procs(find_player, &p); if (!p) return;
    /* its age from /proc/<pid>/stat: field 22 = start time in clock ticks since boot */
    char path[48], b[512]; snprintf(path, sizeof path, "/proc/%d/stat", p);
    if (read_file(path, b, sizeof b) <= 0) return;
    char *s = strrchr(b, ')'); if (!s) return;
    unsigned long long start = 0; int fld = 2;
    for (char *q = s + 1; *q && fld < 22; q++) if (*q == ' ') { fld++; if (fld == 22) start = strtoull(q + 1, 0, 10); }
    long hz = sysconf(_SC_CLK_TCK); if (hz <= 0) hz = 100;
    double age = t - (double)start / hz; if (age < 0) age = 0;
    pl_pid = p; pl_t0 = t - age;
}

/* The time left for a restart. The watchdog driver of these kernels takes only the first time it is given: it compares
 * the one it has with the one the core has, which are the same, and not with the new one. The 5 s that wd_reboot() asks
 * for were still the 30 of wd_open(): 28 s from the request to the restart (R3 II, 26-12, both kernels have that
 * driver). So what the driver should write is written here: only on this chip, and only if the registers are those of
 * a watchdog that is counting with the driver's clock. If anything is different, the 30 s of before. */
#define WDT_PHYS  0x10002000                  /* X1600: TDR (limit), TCER (on), TCNT (count), TCSR (clock) */
#define WDT_CLOCK 0x2a                        /* the driver's: RTC clock / 1024, 46 counts a second */
#define WDT_LAST  92                          /* 2 s: what the flash still has to erase after the sync ends in that time */
static void wd_last(void)
{
    char b[600];
    if (read_file("/proc/cpuinfo", b, sizeof b) <= 0 || !strstr(b, "x1600")) return;
    int f = open("/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC); if (f < 0) return;
    volatile uint32_t *r = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, f, WDT_PHYS); close(f);
    if (r == MAP_FAILED) return;
    if (r[1] != 1 || (r[3] & 0x3ff) != WDT_CLOCK || (r[0] & 0xffff) <= WDT_LAST) return;
    r[1] = 0; r[0] = (WDT_LAST * 2 / 3) << 16 | WDT_LAST; r[3] = 0x400 | WDT_CLOCK; r[1] = 1;   /* 0x400: the count from 0 */
}

static void wd_reboot(const char *why)
{
    logl(1, "RESTART through the watchdog: %s", why);
    if (strstr(why, "requested")) { boot_uncount(); kernel_uncount(); }
    if (strstr(why, "requested") == 0) {
        int f = open(REBOOTS, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        if (f >= 0) { char b[32]; int n = snprintf(b, sizeof b, "%ld\n", (long)time(0)); if (write(f, b, n) != n) {} fsync(f); close(f); }
    }
    sync();
    if (bg_holds()) {                         /* an intentional restart: the system did come up */
        int f = open(BG_HEALTHY, O_WRONLY | O_CREAT | O_CLOEXEC, 0644); if (f >= 0) close(f);
        for (int i = 0; i < 50 && bg_holds(); i++) { struct timespec ts = { 0, 100000000 }; nanosleep(&ts, 0); }
        if (bg_holds()) { logl(1, "boot guard did not release the watchdog: SoC reset"); write_str("/proc/jz/reset/reset", "wdt"); }
        logl(0, "boot guard released the watchdog for the restart");
    }
    if (wd < 0) { wd = open("/dev/watchdog", O_WRONLY | O_CLOEXEC); if (wd < 0) { logl(1, "watchdog unavailable: no restart"); return; } }
    int to = 5; ioctl(wd, WDIOC_SETTIMEOUT, &to);
    wd_last();
    for (;;) pause();                         /* not fed any more: the hardware restarts the device */
}

/* ADB over USB (Settings > Developer > ADB: USB). On unplug the player unbinds the USB device
 * controller and on re-plug it never binds it again: the gadget (mass storage + ADB) stays
 * configured, adbd stays alive, but the controller is "powered" and the PC sees nothing until
 * the mode is chosen again by hand (owner 15-12; measured with a 0.5 s log: on=1, UDC empty,
 * state "powered" for minutes). Bind it again after 2 s in that state. Never in USB DAC mode
 * (uac function present) nor when adbd is not ready (hibymod_adb.sh handles that). */
#define GADGET "/sys/kernel/config/usb_gadget/android0"
static int adb_n;                             /* looks in a row in that state (not 0: the loop stays at one second) */
static void adb_usb_keep(void)
{
    char b[64];
    if (read_file("/data/.hibymod_adbmode", b, sizeof b) <= 0 || strncmp(b, "usb", 3)) { adb_n = 0; return; }
    if (read_file("/sys/class/power_supply/usb/online", b, sizeof b) <= 0 || b[0] != '1') { adb_n = 0; return; }
    if (access(GADGET "/configs/c.1/ffs.adb", F_OK) || !access(GADGET "/functions/uac_sa.a", F_OK) || access("/dev/usb-ffs/adb/ep1", F_OK)) { adb_n = 0; return; }
    if (read_file(GADGET "/UDC", b, sizeof b) > 0 && (unsigned char)b[0] > ' ') { adb_n = 0; return; }
    if (++adb_n < 2) return;
    adb_n = -8;                                   /* then wait before trying again */
    char udc[64] = ""; DIR *d = opendir("/sys/class/udc"); struct dirent *e;
    while (d && (e = readdir(d))) if (e->d_name[0] != '.') { snprintf(udc, sizeof udc, "%s", e->d_name); break; }
    if (d) closedir(d);
    if (!udc[0]) return;
    if (write_str(GADGET "/UDC", udc) > 0) logl(0, "adb usb: USB controller bound again after plug-in (%s)", udc);
    else logl(0, "adb usb: could not bind %s (%s)", udc, strerror(errno));
}

static int run(void)
{
    mkdir(DIR_TMP, 0755);
    int lk = open(LOCKF, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) return 0;          /* already running */
    for (int fd = 3; fd < 256; fd++) if (fd != lk) close(fd);
    { int n = open("/dev/null", O_RDWR); if (n >= 0) { dup2(n, 0); dup2(n, 1); dup2(n, 2); if (n > 2) close(n); } }
    setsid();
    char me[16]; snprintf(me, sizeof me, "%d", getpid());
    { int f = open("/proc/self/oom_score_adj", O_WRONLY); if (f >= 0) { if (write(f, "-1000", 5) != 5) {} close(f); } }
    int sigs[] = { SIGTERM, SIGINT, SIGHUP, SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE, SIGQUIT };
    for (unsigned i = 0; i < sizeof sigs / sizeof sigs[0]; i++) signal(sigs[i], on_signal);
    signal(SIGPIPE, SIG_IGN);
    struct sched_param sp = { .sched_priority = 20 };
    /* musl's sched_setscheduler() is a stub (ENOSYS) by design: the system call itself */
    int rt = syscall(SYS_sched_setscheduler, 0, SCHED_FIFO, &sp) == 0;
    int locked = mlockall(MCL_CURRENT | MCL_FUTURE) == 0;
    logl(0, "start pid %s, real-time %s, locked in RAM %s", me, rt ? "yes" : "no", locked ? "yes" : "no");
    wd_open();

    struct sample prev; while (sample(&prev)) sleep(1);
    double t_prev = mono(), last_l1 = -1e9, last_l2 = -1e9, last_l3 = -1e9, last_kill = -1e9, last_status = 0, last_protect = -1e9;
    int press_s = 0, sev_s = 0, stall_s = 0, calm_s = 0;
    int l1_gap = L1_GAP_MIN, l2_gap = L2_GAP_FIRST;
    double last_l2_skip_log = -1e9, last_l2_try = -1e9;
    int hthr_s = 0, hard_done = 0;              /* s of heavy thrash; a busy shell was killed (step 3) */
    uint32_t beat = 0; double beat_t = mono();
    long rr_acc = 0; int rr_n = 0, avail_min = 1 << 30;
    for (;;) {
        /* one second, the unit of every counter below; CALM_TICK s once the memory has been calm
         * for CALM_SLOW_S s (then only calm_s counts, in seconds) and nothing else needs the second */
        int tick = calm_s >= CALM_SLOW_S && !adb_n && !wd_wait_bg ? CALM_TICK : 1;
        struct timespec ts = { tick, 0 }; nanosleep(&ts, 0);
        if (wd_wait_bg && !bg_holds()) wd_open();   /* the boot guard let it go: ours now */
        wd_feed();
        if (!access(REBOOT_REQ, F_OK)) { unlink(REBOOT_REQ); wd_reboot("requested (hibyguard reboot)"); }
        crash_watch();                        /* safe-mode counter: early player crashes count */
        struct sample s; if (sample(&s)) continue;
        double t = mono(), dt = t - t_prev; if (dt <= 0) dt = 1;
        long rr = s.refault >= prev.refault ? (long)((s.refault - prev.refault) / dt) : 0;
        prev = s; t_prev = t;
        rr_acc += rr; rr_n++; if (s.avail < avail_min) avail_min = (int)s.avail;

        int press = s.avail < PRESS_KB || rr > PRESS_RR;           /* step 1: cheap, invisible */
        int thr = rr > PRESS_RR;                                   /* thrash: code re-read from flash */
        /* severe: heavy thrash, thrash with little left, or near the kernel's OOM killer */
        int sev3 = rr > SEV_RR || (thr && s.avail < SEV_KB) || s.avail < CRIT_KB;
        int sev = s.avail < SEV_KB || rr > SEV_RR;                 /* step 4 (frozen + watchdog): as before */
        if (s.avail >= CALM_KB && rr < PRESS_RR / 2) {
            press_s = 0; sev_s = 0; hthr_s = 0; hard_done = 0;
            if (calm_s < CALM_RESET_S) calm_s += tick;
            if (calm_s >= CALM_RESET_S) { l1_gap = L1_GAP_MIN; l2_gap = L2_GAP_FIRST; }
        }
        else {
            calm_s = 0;
            if (press) press_s++; else if (press_s > 0) press_s--;
            if (sev3) sev_s++; else if (sev_s > 0) sev_s--;
            if (rr > SEV_RR) hthr_s++; else if (hthr_s > 0) hthr_s--;
        }

        /* frozen? the shell's heartbeat (shared with the display library). Mapped before the
         * protect pass below: protect() needs it to tell "sounding" from "paused". */
        if (!hs) {
            int f = open(HM_STATE, O_RDONLY | O_CLOEXEC);
            if (f >= 0) { void *m = mmap(0, HM_STATE_SIZE, PROT_READ, MAP_SHARED, f, 0); close(f); if (m != MAP_FAILED) { hs = m; beat = hs->shell_beat; beat_t = t; } }
        }
        adb_usb_keep();                       /* ADB over USB back after a re-plug (also during boot) */
        if (t - last_protect > 10) { last_protect = t; protect(t); }
        /* boot: everything is loading (many normal re-reads); no action in the first 90 s */
        { struct timespec up; clock_gettime(CLOCK_MONOTONIC, &up); if (up.tv_sec < 90) { press_s = sev_s = 0; continue; } }

        if (press_s >= L1_AFTER && t - last_l1 > l1_gap) {
            last_l1 = t; struct cut c = { 1, sev3 };
            int k = for_procs(kill_helpers, &c);
            /* (no drop_caches here any more, not even "2": with the kernel's file objects go the
             * cached pages of every file nobody has open, and they come back from the flash) */
            struct sample a; long gain = sample(&a) ? 0 : a.avail - s.avail;
            /* nothing to cut and nothing freed: the memory is simply in use. Run it less often */
            int was = l1_gap;
            l1_gap = k || gain >= L1_USEFUL_KB ? L1_GAP_MIN : l1_gap * 2 > L1_GAP_MAX ? L1_GAP_MAX : l1_gap * 2;
            logl(0, "pressure: %ld KB free, %ld refaults/s -> step 1: %d helpers cut (+%ld KB)%s", s.avail, rr, k, gain,
                 l1_gap != was ? (l1_gap > was ? ", next step 1 later" : ", next step 1 sooner") : "");
        }
        if (hthr_s >= L2_THRASH_S && t - last_l2 > l2_gap && t - last_l2_try >= 60) {
            last_l2_try = t;                                       /* the helpers at most once a minute here */
            pids_check(t); int sh = pid_shell;
            int rss = sh ? rss_kb_of(sh) : -1;
            struct cut c = { sev3 ? 2 : 1, sev3 };                 /* headphone helpers: only when severe */
            int k = for_procs(kill_helpers, &c);
            if (sh && rss >= SHELL_REJUV_KB) {
                last_l2 = t;
                int f = open(REJUV_REQ, O_WRONLY | O_CREAT | O_CLOEXEC, 0644); if (f >= 0) close(f);
                logl(1, "thrash for %d s: %ld KB free, %ld refaults/s -> step 2: shell (%d KB) asked to restart itself at its idle home screen, %d helpers cut; next request not before %d min",
                     hthr_s, s.avail, rr, rss, k, l2_gap / 60);
                l2_gap = l2_gap * 2 > L2_GAP_MAX ? L2_GAP_MAX : l2_gap * 2;
            } else if (t - last_l2_skip_log > 300) {
                last_l2_skip_log = t;
                logl(1, "thrash for %d s: %ld KB free, %ld refaults/s -> step 2 skipped: the shell holds %d KB, a restart would not help; %d helpers cut",
                     hthr_s, s.avail, rr, rss, k);
            }
        }
        if (sev_s >= L3_AFTER && t - last_l3 > 120 && t - last_kill > L3_GAP) {
            pids_check(t); int sh = pid_shell;
            int rss = sh ? rss_kb_of(sh) : -1;
            /* A shell that still beats is in use (the user may be inside an app): killing it was a
             * "sudden close" (measured: Settings vanished 48 s after turning Bluetooth on, which
             * makes the player grow 3 MB). Step 2 already asked it to restart itself at a safe
             * point; kill only near OOM or when it no longer beats. */
            int beating = hs && t - beat_t < 5;
            /* ...but not forever: with Bluetooth on (player +3 MB) and the BT page open the device
             * thrashed for 10+ min (3.5 MB free, ~5000 refaults/s, adb could not even fork) while
             * the shell kept beating inside the app and never reached its safe restart point. */
            if (sh && rss > SHELL_BIG_KB && beating && s.avail >= CRIT_KB && (sev_s < L3_HARD || hard_done)) {
                /* the restart request is step 2's (with its back-off), not one every second here */
                if (t - last_l3 > 60) { last_l3 = t - 60; logl(0, "severe for %d s: %ld KB free, %ld refaults/s -> shell in use, not restarted", sev_s, s.avail, rr); }
            } else if (sh && rss > SHELL_BIG_KB) {
                last_l3 = t; last_kill = t;
                if (beating && s.avail >= CRIT_KB) hard_done = 1;     /* killing it again would not help */
                kill(sh, SIGKILL);
                logl(1, "severe for %d s: %ld KB free, %ld refaults/s -> step 3: shell (%d KB) restarted", sev_s, s.avail, rr, rss);
            }
        }
        /* whether the shell runs only matters while its heartbeat stands still (a shell that is
         * not there is not a frozen one): it beats every 300 ms, so this is hardly ever asked */
        int still = hs && hs->shell_beat == beat;
        if (still) pids_check(t);
        if (!still || !pid_shell) { if (hs) beat = hs->shell_beat; beat_t = t; }
        if (sev && t - beat_t >= L4_STALL) stall_s++; else stall_s = 0;
        if (stall_s >= 5) {
            char why[200]; snprintf(why, sizeof why, "frozen: no shell heartbeat for %.0f s, %ld KB free, %ld refaults/s", t - beat_t, s.avail, rr);
            wd_reboot(why);
        }

        if (t - last_status >= 30) {
            pids_check(t); int sh = pid_shell, pl = pid_player;
            char sw[48] = ""; if (s.swap > 0) snprintf(sw, sizeof sw, ", %ld KB of it swap", s.swap);
            char st[240]; int n = snprintf(st, sizeof st, "free %ld KB (min %d)%s, refaults %ld/s avg, shell %d KB, player %d KB, watchdog %s",
                                           s.avail, avail_min, sw, rr_n ? rr_acc / rr_n : 0, sh ? rss_kb_of(sh) : -1, pl ? rss_kb_of(pl) : -1, wd >= 0 ? "on" : "off");
            int f = open(STATUS, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644); if (f >= 0) { if (write(f, st, n) != n) {} close(f); }
            if (t - last_status >= 300 || press_s) logl(0, "%s", st);
            if (t - last_status >= 300) { rr_acc = 0; rr_n = 0; avail_min = 1 << 30; }
            last_status = t;
        }
    }
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "reboot")) {
        mkdir(DIR_TMP, 0755);
        int lk = open(LOCKF, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (lk >= 0 && flock(lk, LOCK_EX | LOCK_NB) == 0) {   /* no guard running: do it ourselves */
            wd_reboot("requested (hibyguard reboot, no guard running)");
            return 1;
        }
        int f = open(REBOOT_REQ, O_WRONLY | O_CREAT | O_CLOEXEC, 0644); if (f >= 0) close(f);
        printf("restart requested: the player restarts within a minute (the card is flushed first)\n");
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "status")) {
        char b[256]; if (read_file(STATUS, b, sizeof b) > 0) printf("%s\n", b); else printf("no status yet\n");
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "run")) { fprintf(stderr, "usage: hibyguard [run|reboot|status]\n"); return 2; }
    if (fork() > 0) return 0;                 /* detach: the caller never waits for us */
    return run();
}
