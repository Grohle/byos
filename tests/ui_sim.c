/* ui_sim.c - the whole ByOS shell (src/hibyshell.c, every app, compiled for the PC as it is) with a
 * simulated screen, touch and clock. A script gives the finger's movements; every frame the shell
 * presents is recorded with its time, so animations can be watched (tests/ui_sim_view.py) and checked
 * frame by frame, always the same. Time only passes when the shell waits (msleep, poll) or presents
 * a frame (next refresh of the panel: 44.3 Hz, docs/research_60fps.md; SIM_HZ). SIM_K=x also charges the drawing time of the PC, times x
 * (the player's CPU against this one), to see the animations at the rate the player can keep.
 * It runs in a chroot made by tests/ui_sim.sh, so the shell uses its own paths.
 *
 * Script: one command per line, in order (each one starts when the previous one ends). A height with a b (tap 160 440b) is
 * counted from the bottom of the screen: on the R1 it is 53 further down:
 *   tap X Y            press, 60 ms, lift           wait MS      nothing happens for MS
 *   down X Y | up      finger down / up             hold MS      finger still for MS
 *   move X Y MS        finger to X Y in MS (points every 10 ms, constant speed; "moves": slow at the ends)
 *   shot NAME          the panel as NAME.raw        rec NAME | stop   record every frame
 *   vol +|-            a click of the volume wheel  set WHAT N   bl, play, wide, bt... (sim_set)
 *                      the lock screen: set lock 1, set pin 1234, set grace 60; set blank 1|0 the panel goes off / on
 *                      (set bl 0|60: the same with a library older than hm_shared.h v11); set hiby 1|0 a HiBy screen,
 *                      set ext 1|0 a Store app in front (set held 0: as an older library left it after two minutes);
 *                      set boot 1 the player has just started; set busy MS work
 *                      that paints and does not look at the touch; set usb 1|0 the card goes to the computer (with
 *                      set hiby 1, HiBy's page for it) and comes back, 2 the notice about it; set scan 1|0 the
 *                      "updating the library" card; set buds 1 the headphones have connected (SIM_FILES with a
 *                      tmp/hibybuds.state); set dlg N one of HiBy's dialogs, by its number in dlgpop.inc.c, -1 it goes
 *                      set sbar M  HiBy's bar says 12:M; set batt N  with the theme's own battery at N % (R3 II)
 *   same A B [Y0 Y1]   the shots A and B must be equal in the rows Y0 to Y1 (default 30 to the last), or the run fails
 *   differ A B [Y0 Y1] the opposite: something must have changed there
 *   bar NAME | bar off in every frame in between the icons of the status bar must be whole, still and lit, whatever passes
 *                      behind them (the wallpaper, a page that opens, the switcher), and be those of HiBy's bar as it is (the ones of
 *                      before for half a second at most, when set sbar or set batt has just changed them), or the run fails. "bar NAME
 *                      icons": all but the clock, which the lock screen has elsewhere; "bar NAME light": the same while the panel
 *                      lights up (still, not yet lit)
 *   round deck|half|cc inside one of ByOS's apps: out to the app switcher and back by its card; the home gesture given
 *                      up half way; the Control Centre open and closed. The app must be as it was. Elsewhere (and with
 *                      SIM_NOROUND=1, to compare with) only a wait
 *   cuts NAME X0 Y0 X1 Y1 DX DY MS [MX MY [Y2 Y3]]
 *                      the panel goes off with a finger down, at every point of that grid (from X0 Y0 to X1 Y1, every DX, DY): it rests for MS (or
 *                      moves by MX, MY meanwhile), it leaves in the dark, and the lock screen is opened. The screen must be as it would be without
 *                      that finger (rows Y2 to Y3; default 30 to the last). Each point is tried on a copy of the process (fork): the page goes on as
 *                      if nothing had happened. When a point is wrong, cut_NAME_X_Y.raw is what it left (of the first three) and cut_NAME.raw what
 *                      there should be.
 *                      SIM_CUTS="DX DY MS [MX MY [Y0 Y1]]" does it at every shot of any script (Y0 Y1: only those rows of the grid)
 *                      SIM_CUTS_TAP=1: afterwards the same place is tapped, and that has to do what it does without the finger that was cut
 *   At every shot without a finger, the one HiBy believes to have must have been lifted too, or the run fails
 *   note TEXT          written to the log */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <limits.h>
#include <linux/fb.h>
#include <linux/futex.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <math.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/eventfd.h>
#include <sys/file.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/sendfile.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

static double now_ms(void);
static void msleep(int ms);
static void sim_cmd(char c);
static ssize_t sim_ts_read(struct input_event *e, size_t n);
static void sim_inj(const struct input_event *e, int n);
static int sim_poll(struct pollfd *f, nfds_t n, int timeout);
static time_t sim_time(time_t *t);
static int sim_no(const char *what, const char *arg);
#define poll(a, b, c) sim_poll(a, b, c)
#define sync() ((void)0)                /* not the whole computer */
#define usleep(us) msleep(((us) + 999) / 1000)
#define time(p) sim_time(p)
#define system(s) sim_no("system", s)
#define popen(s, m) ((FILE *)(intptr_t)(sim_no("popen", s), 0))
/* SIM_SPAWN=hibywall: that one program does run (SIM_FILES brings one made for this computer) */
static int sim_spawn(pid_t *p, const char *f, char *const *a, char **e)
{
    const char *ok = getenv("SIM_SPAWN"); if (ok && *ok && strstr(f, ok)) return posix_spawn(p, f, 0, 0, a, e);
    sim_no("spawn", f); return 1;
}
#define posix_spawn(p, f, a, b, c, d) sim_spawn(p, f, c, d)
#define posix_spawnp(p, f, a, b, c, d) (sim_no("spawnp", f), 1)
#define fork() ((pid_t)sim_no("fork", ""))
#define vfork() ((pid_t)sim_no("vfork", ""))
static int sim_kill(pid_t p, int s) { return s ? sim_no("kill", "") : kill(p, 0); }      /* (0: only whether it is alive) */
#define kill(p, s) sim_kill(p, s)
#define LK_NOW_S() (now_ms() / 1000)      /* the lock screen's clock and the cost of its code (lock.inc.c) */
#define LK_ROUNDS 1000
#define TS_NOW_MS() now_ms()              /* the touch events carry the script's time (read_pkt) */
#define main hibyshell_main
#include "hibyshell.c"                  /* the copy made by ui_sim.sh (clock, touch and FIFO hooked) */
#undef main
#include "hiby_dialogs.inc.c"
#undef poll
#undef usleep
#undef time

/* ------------------------------------------------------------------ clock */
static double sim_now = 1000, sim_vsync, sim_k, sim_ms = 1000 / 44.3; static pthread_t sim_main;
static int is_main(void) { return pthread_equal(pthread_self(), sim_main); }
static double now_ms(void) { if (is_main()) sim_now += 0.0005; return sim_now; }
static double cpu_ms(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static time_t sim_time(time_t *t) { time_t v = 1798202460 + (time_t)(sim_now / 1000); if (t) *t = v; return v; }   /* 2026-12-25 12:41 */
static int sim_no(const char *what, const char *arg) { if (getenv("SIM_V")) fprintf(stderr, "[%8.0f] %s not run: %s\n", sim_now, what, arg ? arg : ""); return -1; }

/* ------------------------------------------------------------------ script */
enum { E_DOWN, E_MOVE, E_UP, E_SHOT, E_REC, E_STOP, E_SET, E_NOTE, E_VOL, E_SAME, E_DIFFER, E_BAR, E_IF, E_ENDIF, E_CUTS, E_CUT, E_END };
struct sev { double t; int type, x, y; char s[96]; };
static struct sev *ev; static int nev, cev, iev;
static void ev_add(double t, int type, int x, int y, const char *s)
{
    if (nev == cev) ev = realloc(ev, sizeof *ev * (size_t)(cev = cev ? cev * 2 : 1024));
    struct sev *e = &ev[nev++]; memset(e, 0, sizeof *e); e->t = t; e->type = type; e->x = x; e->y = y; if (s) snprintf(e->s, sizeof e->s, "%s", s);
}
static double sim_move(double t, int x0, int y0, int x1, int y1, double ms)
{
    int n = (int)(ms / 10); for (int i = 1; i <= n; i++) ev_add(t + ms * i / n, E_MOVE, x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, 0);
    return t + ms;
}
static double sim_round(double t, const char *what)
{
    const int foot = H - 4;
    ev_add(t, E_IF, 0, 0, what);                          /* everything up to E_ENDIF only happens inside an app */
    if (!strcmp(what, "deck")) {
        ev_add(t, E_DOWN, 160, foot, 0); t = sim_move(t, 160, foot, 172, H - 190, 260); ev_add(t += 700, E_UP, 0, 0, 0);
        ev_add(t += 1100, E_DOWN, 160, H / 2, 0); ev_add(t += 60, E_UP, 0, 0, 0); t += 1200;
    } else if (!strcmp(what, "half")) {
        ev_add(t, E_DOWN, 160, foot, 0); t = sim_move(t, 160, foot, 164, H - 60, 200); t = sim_move(t, 164, H - 60, 162, H - 14, 150); ev_add(t += 20, E_UP, 0, 0, 0); t += 900;
    } else {
        ev_add(t, E_DOWN, 60, 6, 0); t = sim_move(t, 60, 6, 60, 300, 200); ev_add(t, E_UP, 0, 0, 0);
        ev_add(t += 1100, E_DOWN, 160, foot, 0); t = sim_move(t, 160, foot, 160, 60, 160); ev_add(t, E_UP, 0, 0, 0); t += 1100;
    }
    ev_add(t, E_ENDIF, 0, 0, 0);
    return t;
}
static int at_y(const char *s) { const size_t n = strlen(s); return atoi(s) + (n && s[n - 1] == 'b' ? H - 480 : 0); }
static int load_script(const char *path, double t)
{
    FILE *f = fopen(path, "r"); if (!f) return 0;
    char l[256]; int cx = 0, cy = 0;
    while (fgets(l, sizeof l, f)) {
        char c[32], a[64] = "", b[64] = "", d[64] = "", g[64] = ""; if (l[0] == '#' || sscanf(l, "%31s %63s %63s %63s %63s", c, a, b, d, g) < 1) continue;
        if (!strcmp(c, "wait") || !strcmp(c, "hold")) t += atof(a);
        else if (!strcmp(c, "tap")) { ev_add(t, E_DOWN, atoi(a), at_y(b), 0); ev_add(t + 60, E_UP, 0, 0, 0); t += 60; }
        else if (!strcmp(c, "down")) ev_add(t, E_DOWN, cx = atoi(a), cy = at_y(b), 0);
        else if (!strcmp(c, "up")) ev_add(t, E_UP, 0, 0, 0);
        else if (!strcmp(c, "move") || !strcmp(c, "moves")) {
            int x = atoi(a), y = at_y(b); double ms = atof(d); int n = (int)(ms / 10); if (n < 1) n = 1;
            for (int i = 1; i <= n; i++) { double u = (double)i / n; if (c[4]) u = u * u * (3 - 2 * u); ev_add(t + ms * i / n, E_MOVE, (int)lround(cx + (x - cx) * u), (int)lround(cy + (y - cy) * u), 0); }
            t += ms; cx = x; cy = y;
        }
        else if (!strcmp(c, "shot")) ev_add(t, E_SHOT, 0, 0, a);
        else if (!strcmp(c, "rec")) ev_add(t, E_REC, 0, 0, a);
        else if (!strcmp(c, "stop")) ev_add(t, E_STOP, 0, 0, 0);
        else if (!strcmp(c, "vol")) ev_add(t, E_VOL, a[0] == '-' ? -1 : 1, 0, 0);
        else if (!strcmp(c, "set")) ev_add(t, E_SET, atoi(b), 0, a);
        else if (!strcmp(c, "same") || !strcmp(c, "differ")) { char q[64]; snprintf(q, sizeof q, "%.30s %.30s", a, b); ev_add(t, *c == 's' ? E_SAME : E_DIFFER, *d ? atoi(d) : HM_SB_H, *g ? atoi(g) : H, q); }
        else if (!strcmp(c, "bar")) ev_add(t, E_BAR, !strcmp(b, "icons") ? 1 : !strcmp(b, "light") ? 2 : 0, 0, a);
        else if (!strcmp(c, "round")) t = sim_round(t, a);
        else if (!strcmp(c, "cuts")) ev_add(t, E_CUTS, 0, 0, l + 5);
        else if (!strcmp(c, "note")) { l[strcspn(l, "\n")] = 0; ev_add(t, E_NOTE, 0, 0, l + 5); }
        else fprintf(stderr, "ui_sim: unknown command: %s", l);
    }
    ev_add(t + 200, E_END, 0, 0, 0);
    fclose(f); return 1;
}

/* ------------------------------------------------------------------ panel */
static uint16_t sim_panel[W * H]; static FILE *rec; static char recname[80]; static int nrec, frames_all;
static double last_cpu, busy_sum, busy_max; static int nbusy;
static void put_file(const char *name, const void *p, size_t n) { char q[200]; snprintf(q, sizeof q, "/out/%s", name); FILE *f = fopen(q, "wb"); if (f) { fwrite(p, 1, n, f); fclose(f); } else fprintf(stderr, "ui_sim: %s: %s\n", q, strerror(errno)); }
static void rec_stop(void)
{
    if (!rec) return;
    fclose(rec); rec = 0;
    printf("%-26s %4d frames, drawing %.2f ms on average, %.2f at most (PC)\n", recname, nrec, nbusy ? busy_sum / nbusy : 0, busy_max);
}
static int sim_dark, sim_ext, sim_page;  /* the panel is off; there is a Store app in front (its page: fb); and the panel shows it, until the library gives it to somebody else */
static void sim_show(void)              /* what the library gives to the panel */
{
    if (sim_dark || st->lk_veil) memset(sim_panel, 0, sizeof sim_panel);
    else if (st->held || sim_page) fb_get(sim_panel);
    else memcpy(sim_panel, st->capture ? fr0_shm : fr1, HM_FRAME_BYTES);
}
static int sim_bad, sim_rounds;
static char bar_name[64]; static int bar_n, bar_wrong, bar_worst, bar_how; static double bar_t0, bar_t1;      /* "bar NAME": since when, the first wrong frame */
static int bar_lum(uint16_t p) { return ((p >> 11) * 24 + ((p >> 5) & 63) * 24 + (p & 31) * 8) / 10; }
static int bar_red(uint16_t p) { return p >> 11 > 26 && (p >> 5 & 63) < 24 && (p & 31) < 12; }           /* the figures of a battery that ends */
static struct bar_pts { int n, cw, at[HM_SB_H * W], l[HM_SB_H * W], r[HM_SB_H * W]; uint8_t red[HM_SB_H * W]; } bar_pt[2]; static double bar_since;      /* the solid points of the icons: of HiBy's bar as it is, as it was before */
static void bar_points(void)            /* HiBy has painted its bar: light on black */
{
    struct bar_pts *q = &bar_pt[0]; bar_pt[1] = bar_pt[0]; bar_since = sim_now; q->n = 0; q->cw = sb_clock_w(fr1);
    for (int i = 0; i < HM_SB_H * W; i++) if (bar_lum(fr1[i]) >= 225 || bar_red(fr1[i])) {
        const int y0 = i - i % W, y1 = y0 + W - 1; int a = i, b = i; while (a > y0 && bar_lum(fr1[a]) > 8) a--; while (b < y1 && bar_lum(fr1[b]) > 8) b++;
        q->at[q->n] = i; q->red[q->n] = (uint8_t)bar_red(fr1[i]); q->l[q->n] = a > y0 ? a - 1 : a; q->r[q->n++] = b < y1 ? b + 1 : b;
    }
}
static int bar_gap(uint16_t a, uint16_t b, int red)
{
    if (!red) return abs(bar_lum(a) - bar_lum(b));
    int r = abs((a >> 11) - (b >> 11)) * 8, g = abs((a >> 5 & 63) - (b >> 5 & 63)) * 4, u = abs((a & 31) - (b & 31)) * 8; return r > g ? (r > u ? r : u) : g > u ? g : u;
}
static int bar_whole(const struct bar_pts *q)      /* how many of a hundred stand out from what is just beside the icon */
{
    int ok = 0, m = 0, top = 0; const int cw = bar_how ? q->cw : 0;
    if (bar_how > 1) for (int i = 0; i < q->n; i++) if (q->at[i] % W >= cw && bar_lum(sim_panel[q->at[i]]) > top) top = bar_lum(sim_panel[q->at[i]]);
    const int far = bar_how > 1 && top < 240 ? top / 4 : 60;
    for (int i = 0; i < q->n; i++) { if (q->at[i] % W < cw) continue; const uint16_t c = sim_panel[q->at[i]]; m++; ok += bar_gap(c, sim_panel[q->l[i]], q->red[i]) >= far || bar_gap(c, sim_panel[q->r[i]], q->red[i]) >= far; }
    return m && far ? ok * 100 / m : 0;
}
static void bar_look(void)              /* one frame */
{
    if (!*bar_name) return;
    int ok = bar_whole(&bar_pt[0]); if (ok < 97 && bar_pt[1].n && sim_now - bar_since < 500) { int o = bar_whole(&bar_pt[1]); if (o > ok) ok = o; }
    bar_n++; if (ok < 97) { if (!bar_wrong++) bar_t1 = sim_now; if (ok < bar_worst) bar_worst = ok; }
}
static void bar_end(void)
{
    if (!*bar_name) return;
    bar_look();                          /* (a page that is still presents nothing: what is there now counts too) */
    if (bar_wrong) { printf("FAIL bar, %s: the icons are not whole in %d of %d frames, from %.0f ms on (%d%% of them at worst)\n", bar_name, bar_wrong, bar_n, bar_t1 - bar_t0, bar_worst); sim_bad++; }
    else printf("ok   bar, %s: %d frames\n", bar_name, bar_n);
    *bar_name = 0;
}
static void bar_begin(const char *name, int how) { bar_end(); bar_how = how; if (!strcmp(name, "off")) return; snprintf(bar_name, sizeof bar_name, "%s", name); bar_n = bar_wrong = 0; bar_worst = 100; bar_t0 = sim_now; bar_look(); }
static void sim_rec(double busy)
{
    if (!rec) return;
    fwrite(&sim_now, sizeof sim_now, 1, rec); fwrite(&busy, sizeof busy, 1, rec); fwrite(sim_panel, 1, HM_FRAME_BYTES, rec); nrec++; busy_sum += busy; nbusy++; if (busy > busy_max) busy_max = busy;
}
static void sim_frame(void)
{
    double c = cpu_ms(), busy = c - last_cpu;
    if (frames_all++) sim_now += busy * sim_k;
    double v = ceil((sim_now - sim_vsync) / sim_ms); if (v < 1) v = 1;
    sim_vsync += v * sim_ms; if (sim_now < sim_vsync) sim_now = sim_vsync;
    sim_show(); sim_rec(busy); bar_look();
    last_cpu = cpu_ms();
}
static void sim_cmd(char c)
{
    if (c == 'C' || c == 'R' || c == 'B') sim_page = 0;
    if (c == 'C') { if (!st->capture && !st->held) memcpy(fr0_shm, sim_panel, HM_FRAME_BYTES); st->capture = 1; }      /* the library keeps what was on the panel */
    else if (c == 'H') { st->capture = 0; st->held = 1; }
    else if (c == 'B') { if (st->held) { st->held = 0; st->capture = 1; } }
    else if (c == 'R') { st->capture = st->held = 0; if (is_main()) sim_frame(); }
    else if (c == 'P') { if (is_main()) sim_frame(); st->presents++; }
}

/* ------------------------------------------------------------------ touch */
static struct input_event tq[16]; static int tq_n, tq_i; static double tq_t;      /* tq_t: when, for the kernel */
static void tq_put(int type, int code, int v) { memset(&tq[tq_n], 0, sizeof tq[0]); tq[tq_n].input_event_sec = (long)(tq_t / 1000); tq[tq_n].input_event_usec = (long)(fmod(tq_t, 1000) * 1000); tq[tq_n].type = (uint16_t)type; tq[tq_n].code = (uint16_t)code; tq[tq_n++].value = v; }
static ssize_t sim_ts_read(struct input_event *e, size_t n) { if (tq_i >= tq_n) return -1; *e = tq[tq_i++]; return (ssize_t)n; }
static void sim_set(const char *w, int v);
static int sim_key;                      /* a key has just arrived: whoever waits wakes up */
static uint16_t *dlg_keep; static int dlg_on; static double dlg_tap, dlg_t;       /* a dialog of HiBy's is open: what was below; the last touch it had; since when */
static void sim_dialog(void)            /* the player goes on drawing: a countdown, and a tap that closes it */
{
    if (!dlg_keep) return;
    st->frames++;
    if (dlg_on && hiby_touch_ms != dlg_tap) { sim_set("dlg", -1); return; }
    int s = 28 - (int)((sim_now - dlg_t) / 1000); if (dlg_on == HD_PWRSAVE + 1 && s != stock_secs && s >= 0) { stock_secs = s; stock(HD_PWRSAVE, fr1, dlg_keep); st->fr1_seq += 2; }
}
static void sim_same(const char *ab, int y0, int y1, int want)      /* want 1: equal */
{
    char a[32] = "", b[32] = "", q[2][64]; static uint16_t p[2][W * H]; int n = 0, fy = -1, ly = -1, fx = W, lx = -1; sscanf(ab, "%31s %31s", a, b);
    snprintf(q[0], sizeof q[0], "/out/%s.raw", a); snprintf(q[1], sizeof q[1], "/out/%s.raw", b);
    for (int i = 0; i < 2; i++) { FILE *f = fopen(q[i], "rb"); if (!f || fread(p[i], 1, sizeof p[i], f) != sizeof p[i]) n = -1; if (f) fclose(f); }
    if (n < 0) { printf("FAIL same: %s or %s is missing\n", a, b); sim_bad++; return; }
    for (int y = y0; y < y1; y++) for (int x = 0; x < W; x++) if (p[0][y * W + x] != p[1][y * W + x]) { n++; if (fy < 0) fy = y; ly = y; if (x < fx) fx = x; if (x > lx) lx = x; }
    if (!want) { printf(n ? "ok   %s is not %s\n" : "FAIL %s and %s are the same\n", a, b); sim_bad += !n; return; }
    if (n) { printf("FAIL %s and %s differ in %d px (%d,%d to %d,%d)\n", a, b, n, fx, fy, lx, ly); sim_bad++; } else printf("ok   %s = %s\n", a, b);
}
/* cuts: every point of the grid on a copy of this process, that only goes on with that finger. The first copy has no finger: what the others must end
 * like (SIM_CUTS_TAP: one before each point, with the same tap at the end) */
static struct { char name[96]; int x, y, y0, y1, bad, ref, tap; uint16_t *want; } cut;      /* bad: points that were wrong before this one; ref: the copy without the finger */
static void sim_cut_copy(int x, int y, int ms, int mx, int my)      /* in the copy */
{
    const int tx = x; if (cut.ref) x = -1;
    alarm(60); rec = 0; *bar_name = 0; cut.x = x; cut.y = y; nev = iev = 0; double t = sim_now + 5; LK.on = 1; LK.code_n = 0; lk_apply();
    if (x >= 0) ev_add(t, E_DOWN, x, y, 0); if (x >= 0 && (mx || my)) t = sim_move(t, x, y, x + mx, y + my, ms); else t += ms;
    ev_add(t, E_SET, 1, 0, "blank"); t += 500; if (x >= 0) ev_add(t, E_UP, 0, 0, 0); ev_add(t += 60, E_SET, 0, 0, "blank"); t += 600;
    ev_add(t, E_DOWN, 160, H - 40, 0); t = sim_move(t, 160, H - 40, 160, H - 240, 130); ev_add(t, E_UP, 0, 0, 0);
    if (cut.tap) { ev_add(t += 1500, E_DOWN, tx, y, 0); ev_add(t += 60, E_UP, 0, 0, 0); }
    ev_add(t += 4200, E_CUT, 0, 0, 0);
}
static void sim_cuts(const char *s)
{
    char q[6][16] = { "" }, yy[2][16] = { "", "" }; int x0, x1, dx, dy, ms, mx = 0, my = 0, n = 0, bad = 0, w = 0;
    if (sscanf(s, "%95s %d %15s %d %15s %d %d %d %d %d %15s %15s", cut.name, &x0, q[0], &x1, q[1], &dx, &dy, &ms, &mx, &my, yy[0], yy[1]) < 8) { fprintf(stderr, "ui_sim: cuts %s?\n", s); sim_bad++; return; }
    cut.y0 = *yy[0] ? at_y(yy[0]) : HM_SB_H; cut.y1 = *yy[1] ? at_y(yy[1]) : H; fflush(0);
    if (!cut.want && (cut.want = mmap(0, HM_FRAME_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0)) == MAP_FAILED) { perror("mmap"); _exit(9); }
    cut.tap = getenv("SIM_CUTS_TAP") != 0; cut.ref = 1;
    for (int y = at_y(q[0]), x = x0; y <= at_y(q[1]);) {
        cut.bad = bad; const pid_t pid = (fork)(); if (pid < 0) { perror("fork"); _exit(9); }
        if (!pid) { sim_cut_copy(x, y, ms, mx, my); return; }
        const int gone = waitpid(pid, &w, 0) != pid || !WIFEXITED(w); n += !cut.ref;
        if (gone || WEXITSTATUS(w)) { bad++; if (gone) { printf("FAIL cut, %s: at %d,%d it did not come back (signal %d)\n", cut.name, x, y, WTERMSIG(w)); fflush(0); } if (cut.ref) break; }
        if (cut.ref) cut.ref = 0; else { if ((x += dx) > x1) { x = x0; y += dy; } cut.ref = cut.tap; }
    }
    printf("%s cuts, %s: %d of %d points\n", bad ? "FAIL" : "ok  ", cut.name, bad ? bad : n, n); sim_bad += bad;
}
static void sim_cut_end(void)            /* the copy: as the one without a finger? */
{
    int n = 0, fx = W, fy = -1, lx = -1, ly = -1; if (st->held || sim_page) sim_show();
    if (cut.x < 0) memcpy(cut.want, sim_panel, sizeof sim_panel);
    else for (int y = cut.y0; y < cut.y1; y++) for (int x = 0; x < W; x++) if (cut.want[y * W + x] != sim_panel[y * W + x]) { n++; if (fy < 0) fy = y; ly = y; if (x < fx) fx = x; if (x > lx) lx = x; }
    if (n && cut.bad < 3) { char f[140]; snprintf(f, sizeof f, "cut_%s_%d_%d.raw", cut.name, cut.x, cut.y); put_file(f, sim_panel, sizeof sim_panel); snprintf(f, sizeof f, "cut_%s.raw", cut.name); put_file(f, cut.want, HM_FRAME_BYTES); }
    if (n) printf("FAIL cut, %s: a finger at %d,%d has changed %d px (%d,%d to %d,%d)\n", cut.name, cut.x, cut.y, n, fx, fy, lx, ly);
    fflush(0); _exit(n ? 3 : 0);
}
/* what the shell sends to HiBy's own touch: has HiBy a finger down? */
static int sim_hiby, sim_finger;
static void sim_inj(const struct input_event *e, int n)
{
    int at = 0, end = 0;
    for (int i = 0; i < n; i++) { at |= e[i].type == EV_ABS && e[i].code == ABS_MT_POSITION_X; end |= e[i].type == EV_SYN && e[i].code == SYN_MT_REPORT; }
    if (at) sim_hiby = 1; else if (end) sim_hiby = 0;
}
static void sim_shot_cuts(const char *name)      /* SIM_CUTS="DX DY MS [MX MY [Y0 Y1]]": that grid at every shot, wherever a script goes; it starts somewhere else at each one */
{
    const char *c = getenv("SIM_CUTS"); int dx, dy, ms, mx = 0, my = 0, ya = 0, yb = H - 4; char q[200]; if (!c || sscanf(c, "%d %d %d %d %d %d %d", &dx, &dy, &ms, &mx, &my, &ya, &yb) < 3 || cur_down || lk_on || sim_ext || sim_dark || (tq_i < tq_n)) return;
    unsigned h = 2166136261u; for (const char *k = name; *k; k++) h = (h ^ (unsigned char)*k) * 16777619u;
    snprintf(q, sizeof q, "%s %d %d %d %d %d %d %d %d %d", name, 4 + (int)(h % (unsigned)dx), (ya ? ya : 6) + (int)(h / 977 % (unsigned)dy), W - 3, yb, dx, dy, ms, mx, my); sim_cuts(q);
}
/* what is due: panel commands are carried out, a touch goes to the queue (1: there is one to read) */
static int sim_due(void)
{
    sim_dialog();
    if (tq_i < tq_n) return 1;
    while (iev < nev && ev[iev].t <= sim_now) {
        struct sev *e = &ev[iev++]; tq_t = e->t;
        switch (e->type) {
        case E_DOWN: case E_MOVE:
            tq_n = tq_i = 0; sim_finger = 1;
            if (e->type == E_DOWN) tq_put(EV_KEY, BTN_TOUCH, 1);
            tq_put(EV_ABS, ABS_MT_POSITION_X, TS_OUT(e->x)); tq_put(EV_ABS, ABS_MT_POSITION_Y, TS_OUT(e->y));
            tq_put(EV_SYN, SYN_MT_REPORT, 0); tq_put(EV_SYN, SYN_REPORT, 0); return 1;
        case E_UP: tq_n = tq_i = 0; sim_finger = 0; tq_put(EV_KEY, BTN_TOUCH, 0); tq_put(EV_SYN, SYN_MT_REPORT, 0); tq_put(EV_SYN, SYN_REPORT, 0); return 1;
        case E_SHOT: { char n[80]; snprintf(n, sizeof n, "%s.raw", e->s); if (st->held || sim_page) sim_show(); put_file(n, sim_panel, sizeof sim_panel);
            if (sim_hiby && !sim_finger) { printf("FAIL %s: HiBy has a finger down that nobody lifts\n", e->s); sim_bad++; sim_hiby = 0; }
            sim_shot_cuts(e->s); break; }
        case E_REC: { rec_stop(); char q[200]; snprintf(recname, sizeof recname, "%s", e->s); snprintf(q, sizeof q, "/out/%s.rec", e->s); rec = fopen(q, "wb"); nrec = nbusy = 0; busy_sum = busy_max = 0;
            if (rec) { int hd[2] = { W, H }; fwrite(hd, sizeof hd, 1, rec); double z = 0; fwrite(&sim_now, sizeof sim_now, 1, rec); fwrite(&z, sizeof z, 1, rec); fwrite(sim_panel, 1, HM_FRAME_BYTES, rec); nrec++; } break; }
        case E_STOP: rec_stop(); break;
        case E_SET: sim_set(e->s, e->x); break;
        case E_VOL: if (st->vol_now) st->vol_now += (uint32_t)e->x; hud_key(e->x > 0 ? HM_KEY_VUP : HM_KEY_VDN); sim_key = 1; break;
        case E_SAME: case E_DIFFER: sim_same(e->s, e->x, e->y, e->type == E_SAME); break;
        case E_BAR: bar_begin(e->s, e->x); break;
        case E_IF: if (hb_apps > 0 && !hb_block && !sp_on && !getenv("SIM_NOROUND")) { fprintf(stderr, "[%8.0f] round %s\n", sim_now, e->s); sim_rounds++; break; }
            while (iev < nev && ev[iev].type != E_ENDIF) iev++;                          /* (not in an app: nothing of it) */
            break;
        case E_ENDIF: break;
        case E_CUTS: sim_cuts(e->s); break;
        case E_CUT: sim_cut_end(); break;
        case E_NOTE: lg("---- %s", e->s); fprintf(stderr, "[%8.0f] %s\n", sim_now, e->s); break;
        case E_END: rec_stop(); bar_end(); if (getenv("SIM_BT")) { void *b[48]; int n = backtrace(b, 48); for (int i = 0; i < n; i++) fprintf(stderr, "BT %p\n", b[i]); }
            if (sim_rounds) printf("%d rounds\n", sim_rounds);
#ifdef __SANITIZE_ADDRESS__                                                                    /* memory nobody can free any more: 10 KB went at each app switcher once */
            { extern int __lsan_do_recoverable_leak_check(void); if (__lsan_do_recoverable_leak_check()) { printf("MEMORY LOST: the list is above\n"); sim_bad = 1; } }
#endif
            fflush(0); _exit(sim_bad ? 3 : 0);
        }
    }
    return 0;
}
static int sim_wait(double ms)          /* 1: a touch arrived */
{
    double end = sim_now + ms;
    for (;;) {
        sim_key = 0; if (sim_due()) return 1; if (sim_key) return 0;
        double nx = iev < nev ? ev[iev].t : end + 1;
        if (nx > end) { if (end > sim_now) sim_now = end; return 0; }
        if (nx > sim_now) sim_now = nx;
    }
}
static void msleep(int ms)
{
    if (!is_main()) { struct timespec t = { 0, 1000000L }; nanosleep(&t, 0); return; }
    double end = sim_now + ms;          /* panel commands on time; a touch waits in the queue */
    while (iev < nev && tq_i >= tq_n && ev[iev].t <= end) { if (ev[iev].t > sim_now) sim_now = ev[iev].t; if (sim_due()) break; }
    if (end > sim_now) sim_now = end;
    last_cpu = cpu_ms();
}
static int sim_poll(struct pollfd *f, nfds_t n, int timeout)
{
    for (nfds_t i = 0; i < n; i++) f[i].revents = 0;
    int k = -1; for (nfds_t i = 0; i < n; i++) if (f[i].fd == ts) k = (int)i;
    if (k < 0) return poll(f, n, timeout);
    if (timeout > 0) { struct timespec t = { 0, 300000L }; nanosleep(&t, 0); }     /* let the shell's threads work */
    int r = timeout > 0 ? sim_wait(timeout) : sim_due();
    if (timeout > 0) last_cpu = cpu_ms();
    if (r) f[k].revents = POLLIN;
    return r;
}

/* ------------------------------------------------------------------ the player around the shell */
static int sim_min = 41, sim_batt = -1;
static void sim_png(uint16_t *t, const char *n, int cut)      /* one of the theme's pictures of the battery (theme/topbar.py), its first `cut` columns */
{
    char p[80]; static unsigned char f[8192]; int w, h, c, len = 0; snprintf(p, sizeof p, "/sim/%s.png", n); FILE *fp = fopen(p, "rb"); if (fp) { len = (int)fread(f, 1, sizeof f, fp); fclose(fp); }
    unsigned char *q = len ? stbi_load_from_memory(f, len, &w, &h, &c, 4) : 0; if (!q) { fprintf(stderr, "ui_sim: %s?\n", p); return; }
    for (int y = 0; y < h; y++) for (int x = 0; x < w && x < cut; x++) { const unsigned char *s = q + (y * w + x) * 4; uint16_t *d = t + (5 + y) * W + 279 + x; *d = blend565(*d, rgb(s[0], s[1], s[2]), s[3] >> 3); }
    stbi_image_free(q);
}
static void sim_statusbar(void)         /* HiBy's bar: black, light figures. set sbar M: the minute; set batt N: the theme's own battery with that charge (-1: a drawing of it) */
{
    static uint16_t t[W * H]; char b[16];
    fill_rrect(t, 0, 0, W, HM_SB_H, 0, 0, 255);
    snprintf(b, sizeof b, "12:%02d", sim_min); draw_text(t, 10, 21, b, 14, 0xFFFF, 80, 0, H);
    fill_rrect(t, 58, 11, 4, 8, 1, 0xFFFF, 255); for (int i = 0; i < 5; i++) fill_rrect(t, 62 + i, 10 - i, 1, 10 + 2 * i, 0, 0xFFFF, 255);
    draw_text(t, 72, 21, "26", 13, 0xFFFF, 60, 0, H);
    if (sim_batt >= 0) {                /* (as HiBy: the outline, red at the end, and the white fill cut to the charge) */
        snprintf(b, sizeof b, "%d%%", sim_batt); draw_text(t, W - 74, 21, b, 13, sim_batt < 20 ? rgb(255, 69, 58) : 0xFFFF, 60, 0, H);
        sim_png(t, sim_batt < 20 ? "battery_low_bg" : "battery_bg", 99); sim_png(t, "battery", 27 * sim_batt / 100);
        memcpy(fr1, t, HM_SB_H * W * 2); st->fr1_seq += 2; st->cap_frames++; bar_points(); return;
    }
    draw_text(t, W - 60, 21, "86", 13, 0xFFFF, 60, 0, H);
    fill_rrect(t, W - 34, 9, 24, 12, 3, 0xFFFF, 255); fill_rrect(t, W - 33, 10, 22, 10, 2, 0, 255); fill_rrect(t, W - 31, 12, 15, 6, 1, 0xFFFF, 255); fill_rrect(t, W - 9, 13, 2, 4, 1, 0xFFFF, 255);
    memcpy(fr1, t, HM_SB_H * W * 2); st->fr1_seq += 2; st->cap_frames++; bar_points();
}
static void put_str(const char *path, const char *s) { FILE *f = fopen(path, "w"); if (f) { fputs(s, f); fclose(f); } }
static void sim_cover(void)
{
    FILE *f = fopen("/sim/cover.raw", "rb"); if (!f) return;
    npx_cov_ok = fread(npx_cov, 1, sizeof npx_cov, f) == sizeof npx_cov; npx_cov_track = 3; fclose(f);
}
static void sim_set(const char *w, int v)
{
    char b[32]; snprintf(b, sizeof b, "%d\n", v);
    if (!strcmp(w, "bl")) { put_str(BL_PATH, b); if (sim_dark != !v) { sim_dark = !v; sim_show(); sim_rec(0); } }
    else if (!strcmp(w, "blank")) {
        st->caps |= HM_CAP_BLANK; st->blank_on = v; if (v) { st->blank_seq++; if (st->lk_arm) st->lk_veil = 1; }
        sim_set("bl", v ? 0 : 60);
    }
    else if (!strcmp(w, "volui")) vol_ui = v;                                                    /* 1: the wheel shows ByOS's pill */
    else if (!strcmp(w, "nueva")) { snprintf(ota_st.info.version, sizeof ota_st.info.version, "1.2.%d", v); ota_st.tell = ota_st.news = 1; }      /* the daily check has found it (ota.inc.c) */
    else if (!strcmp(w, "apagar")) { pwr_fd = -1; pwr_down = v; pwr_t0 = now_ms(); }                                /* the power button, held */
    else if (!strcmp(w, "vol")) { st->vol_now = (uint32_t)v + 1; st->vol_max = 101; }                                 /* the player's volume, 0-100 */
    else if (!strcmp(w, "limite")) { vl_loaded = 1; vl_on = vl_warn = 1; vl_ack = 0; vl_pop_req = now_ms(); vl_pop_rearm = 0; }      /* the wheel at the volume limit (vollimit.inc.c) */
    else if (!strcmp(w, "scan")) { st->lib_scan = (uint32_t)v; if (v) st->lib_scan_seq++; }      /* the library's card (libpop.inc.c) */
    else if (!strcmp(w, "buds")) {
        if (!BUn) { buds_preload(); for (int i = 0; i < 400 && !BUn; i++) { struct timespec q = { 0, 5000000L }; nanosleep(&q, 0); } }
        if (BUn > 0) { buds_cpy(bu_pop_addr, 18, BU[v % BUn].addr); bu_pop_t = now_ms(); bu_pop_on = 1; bu_pop_gen++; } else fprintf(stderr, "ui_sim: set buds: no headphones\n");
    }
    else if (!strcmp(w, "dlg")) {
        if (!dlg_keep) dlg_keep = malloc(HM_FRAME_BYTES);
        if (v >= 0 && v < HD_N) { if (!dlg_on) memcpy(dlg_keep, fr1, HM_FRAME_BYTES); dlg_t = sim_now; stock_secs = 28; stock(v, fr1, dlg_keep); dlg_on = v + 1; dlg_tap = hiby_touch_ms; vlog_push(hd_defs[v].file); }
        else if (dlg_on) { memcpy(fr1, dlg_keep, HM_FRAME_BYTES); dlg_on = 0; }
        st->fr1_seq += 2; st->frames++;
    }
    else if (!strcmp(w, "lock")) { LK.on = v; lk_save(); }
    else if (!strcmp(w, "pin")) { snprintf(b, sizeof b, "%04d", v); lk_set_code(v ? b : 0); }
    else if (!strcmp(w, "grace")) { LK.grace = v; lk_save(); }
    else if (!strcmp(w, "boot")) { unlink(LK_MARK); lk_boot(); }
    else if (!strcmp(w, "usb")) {                                                              /* the card is lent to the computer (usbpop.inc.c) */
        char p[] = USB_LUN; for (char *q = p + 1; (q = strchr(q, '/')); q++) { *q = 0; mkdir(p, 0755); *q = '/'; }
        put_str(USB_LUN, v ? "/dev/mmcblk0\n" : "\n"); if (v == 2) usb_pop_req = 1;              /* 2: and HiBy's back arrow was tapped, but the computer does not let it go */
    }
    else if (!strcmp(w, "sas")) { if (v) { snprintf(SY.sas, sizeof SY.sas, "%06d", v); snprintf(SY.sas_name, sizeof SY.sas_name, "Pixel 9"); SY.sas_sid = 1; SY.sas_t = now_ms(); SY.sas_end = 0; SY.sas_pending = 1; } else SY.sas_end = 1; }      /* a phone asks to be paired with this code (sync.inc.c) */
    else if (!strcmp(w, "busy")) { double t = now_ms(); while (now_ms() - t < v) { present(); msleep(30); } }      /* v ms of work that paints and does not look at the touch */
    else if (!strcmp(w, "hiby")) {
        st->frames = 1; launcher_on = !v; st->capture = !v; st->fr1_seq += 2;
        if (v) { static uint16_t t[W * H]; fill_rrect(t, 0, 0, W, H, 0, rgb(30, 60, 90), 255); draw_text(t, 60, 200, "HiBy", 40, 0xFFFF, W, 0, H); memcpy(fr1 + HM_SB_H * W, t + HM_SB_H * W, (size_t)(H - HM_SB_H) * W * 2); sim_frame(); }
        else launcher_present();
    }
    else if (!strcmp(w, "ext")) {
        static uint16_t *pg; if (!pg) pg = calloc(1, HM_PFRAME_BYTES);                           /* the app's own page of the panel */
        fb = v || HM_PFRAME_BYTES > HM_FRAME_BYTES ? pg : fr0_shm; sim_ext = sim_page = v; st->held = v; st->capture = !v; launcher_on = 1; ext_app_pid = v ? 4242 : 0;
        if (v) { static uint16_t t[W * H]; fill_rrect(t, 0, 0, W, H, 0, rgb(120, 40, 60), 255); draw_text(t, 40, 200, "Store app", 36, 0xFFFF, W, 0, H); fb_put(t); sim_show(); } else launcher_present();
    }
    else if (!strcmp(w, "held")) st->held = v;                                                 /* 0, with a Store app in front: a library that has let the player go on (hibymod_disp.c, HOLD_MAX_S) */
    else if (!strcmp(w, "play")) { npx.playing = v; npx_changed = 1; }
    else if (!strcmp(w, "wide")) cc_np_wide = v;
    else if (!strcmp(w, "music")) music_on = v && !getenv("SIM_CUTS");
    else if (!strcmp(w, "widgets")) { wg_page_on = v; }
    else if (!strcmp(w, "edit")) { V.edit = v; }
    else if (!strcmp(w, "toast")) { toast(tr("Modo avión activado")); }
    else if (!strcmp(w, "page")) { cur_page = v; V.scroll = v * W; }
    else if (!strcmp(w, "sbar")) { sim_min = v > 0 ? v : 41; sim_statusbar(); }
#ifndef HM_MODEL_R1                       /* (its firmware's battery is another one: there this does nothing) */
    else if (!strcmp(w, "batt")) { sim_batt = v; sim_statusbar(); }
#else
    else if (!strcmp(w, "batt")) ;
#endif
    else fprintf(stderr, "ui_sim: set %s?\n", w);
}

#ifndef SIM_NO_MAIN                       /* (a test that uses the shell in its own way: tests/dialogs_render.c) */
int main(int argc, char **argv)
{
    sim_main = pthread_self(); sim_vsync = sim_now;
    setvbuf(stdout, 0, _IOLBF, 0);
    const char *lang = getenv("SIM_LANG"); sim_k = getenv("SIM_K") ? atof(getenv("SIM_K")) : 0; if (getenv("SIM_HZ") && atof(getenv("SIM_HZ")) > 1) sim_ms = 1000 / atof(getenv("SIM_HZ"));
    if (argc < 2) return 2;
    logfp = fopen("/out/shell.log", "w");
    st = calloc(1, HM_STATE_SIZE); st->magic = HM_MAGIC; st->input_mode = 2; st->capture = 1; st->caps = HM_CAP_ACTIVITY;
    uint16_t *fr = calloc(2, HM_FRAME_BYTES); fr0_shm = fr; fr1 = fr + W * H; fr0 = calloc(1, HM_FRAME_BYTES);
    static uint16_t *volatile pf; pf = calloc(1, HM_PFRAME_BYTES);     /* the panel (kept here too: "set ext" puts another one in fb) */
    fb = HM_PFRAME_BYTES > HM_FRAME_BYTES ? pf : fr0_shm; ts = 1000; keys = -1; fifo = -1; shell_t0 = now_ms();
    if (!text_init()) { fprintf(stderr, "ui_sim: no font\n"); return 2; }
    load_sprite("chevron", &spr_chev); load_sprite("home_bar", &spr_bar);
    register_installed_apps();
    lconf_load();
    if (lang) { int l = lang_from_code(lang); if (l >= 0) { ui_lang = l; ui_lang_sys = 0; } }
    pw_load(); load_wall(); load_icons(); relabel_apps();
    sim_statusbar();
    pthread_t th; pthread_create(&th, 0, nav_thread, 0);
    npx.source = 1; npx.playing = 1; npx.duration_ms = 412000; npx.position_ms = 151000; npx.rate = 96000; npx.bits = 24; npx.channels = 2; npx.track_id = 3;
    snprintf(npx.title, sizeof npx.title, "Aria"); snprintf(npx.artist, sizeof npx.artist, "Kimiko Ishizaka"); snprintf(npx.album, sizeof npx.album, "Open Goldberg Variations");
    snprintf(npx.path, sizeof npx.path, "/usr/data/mnt/sd_0/Music/Kimiko Ishizaka/Open Goldberg Variations/01 Aria.flac");
    sim_cover(); music_on = !getenv("SIM_CUTS");      /* (the lock screen looks for the real sound: the home would lose its arrow, with a finger or without it) */
    launcher_on = 1; V.pressed_app = -1; V.drag_app = -1; V.scroll = 0; have_cache_home = 0;
    lk_boot();
    if (!load_script(argv[1], sim_now + 100)) { fprintf(stderr, "ui_sim: script %s\n", argv[1]); return 2; }
    launcher_present(); last_cpu = cpu_ms(); uint32_t last_cap = st->cap_frames;
    /* the shell's main loop, the part that runs with its home on screen */
    for (;;) {
        struct pollfd pf[1] = { { ts, POLLIN, 0 } };
        if (sim_ext) { struct pkt p; if (ext_app_quit) { ext_app_quit = 0; sim_set("ext", 0); } else read_pkt(&p, 50); continue; }      /* run_ext_app's loop */
        if (lk_main()) continue;
        if (sp_open_req) { int r = sp_open_req; sp_open_req = 0; if (r < 0) cc_open_app("music"); else cc_open_settings(r - 1); continue; }
        int pr = sim_poll(pf, 1, hud_active || (pend_kind && !fake_home_req) ? 0 : sp_on ? sp_slice() : !launcher_on ? 60 : home_moves() ? 0 : toast_state() == 2 ? 1 : toast_state() ? 50 : 250);
        if (usb_lent_tick()) {
            syspop_tick(); struct pkt q;
            if (pr > 0 && read_pkt(&q, 300) && q.n) { if (q.down && usb_back_hit(q.x, q.y) && !usb_release()) { drain_until_up(); usb_pop_req = 1; } else fwd(&q); }
            continue;
        }
        usb_gone_tick();
        if (hud_active) { hud_main = 1; hud_step(); hud_main = 0; }
        syspop_tick();
        if (sp_on && (sp_modal || sp_cap || !launcher_on)) { if (pr > 0) { struct pkt sp; read_pkt(&sp, 0); } continue; }
        if (!launcher_on) { struct pkt q; if (pr > 0 && read_pkt(&q, 300)) { fwd(&q); while (cur_down && read_pkt(&q, 5000)) fwd(&q); } continue; }      /* a HiBy screen: everything is the player's */
        if (st->cap_frames != last_cap) { last_cap = st->cap_frames; launcher_statusbar(); }
        else if (home_moves() || home_badge_new()) launcher_present();
        else if (toast_state() == 2) toast_tick();
        else if (widgets_on && npx_changed) launcher_present();
        if (pend_kind && !fake_home_req && launcher_on) { int k = pend_kind; pend_kind = 0; if (k == 1) cc_open_app(pend_id); else cc_open_settings(pend_start); continue; }
        if (pr <= 0) { if (!cur_down) lconf_service(); continue; }
        struct pkt p; if (!read_pkt(&p, 300)) continue;
        if (p.down && p.n) { launcher_touch(&p); last_cap = st->cap_frames; }
    }
}
#endif
