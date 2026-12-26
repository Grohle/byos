/* ui_sim.c - the whole ByOS shell (src/hibyshell.c, every app, compiled for the PC as it is) with a
 * simulated screen, touch and clock. A script gives the finger's movements; every frame the shell
 * presents is recorded with its time, so animations can be watched (tests/ui_sim_view.py) and checked
 * frame by frame, always the same. Time only passes when the shell waits (msleep, poll) or presents
 * a frame (next refresh of the panel: 44.3 Hz, docs/research_60fps.md; SIM_HZ). SIM_K=x also charges the drawing time of the PC, times x
 * (the player's CPU against this one), to see the animations at the rate the player can keep.
 * It runs in a chroot made by tests/ui_sim.sh, so the shell uses its own paths.
 *
 * Script: one command per line, in order (each one starts when the previous one ends):
 *   tap X Y            press, 60 ms, lift           wait MS      nothing happens for MS
 *   down X Y | up      finger down / up             hold MS      finger still for MS
 *   move X Y MS        finger to X Y in MS (points every 10 ms, constant speed; "moves": slow at the ends)
 *   shot NAME          the panel as NAME.raw        rec NAME | stop   record every frame
 *   vol +|-            a click of the volume wheel  set WHAT N   bl, play, wide, bt... (sim_set)
 *                      the lock screen: set lock 1, set pin 1234, set grace 60; set blank 1|0 the panel goes off / on
 *                      (set bl 0|60: the same with a library older than hm_shared.h v11); set hiby 1|0 a HiBy screen,
 *                      set ext 1|0 a Store app in front; set boot 1 the player has just started; set busy MS work
 *                      that paints and does not look at the touch; set usb 1|0 the card goes to the computer (with
 *                      set hiby 1, HiBy's page for it) and comes back, 2 the notice about it; set scan 1|0 the
 *                      "updating the library" card; set buds 1 the headphones have connected (SIM_FILES with a
 *                      tmp/hibybuds.state); set dlg N one of HiBy's dialogs, by its number in dlgpop.inc.c, -1 it goes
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
enum { E_DOWN, E_MOVE, E_UP, E_SHOT, E_REC, E_STOP, E_SET, E_NOTE, E_VOL, E_END };
struct sev { double t; int type, x, y; char s[64]; };
static struct sev *ev; static int nev, cev, iev;
static void ev_add(double t, int type, int x, int y, const char *s)
{
    if (nev == cev) ev = realloc(ev, sizeof *ev * (size_t)(cev = cev ? cev * 2 : 1024));
    struct sev *e = &ev[nev++]; memset(e, 0, sizeof *e); e->t = t; e->type = type; e->x = x; e->y = y; if (s) snprintf(e->s, sizeof e->s, "%s", s);
}
static int load_script(const char *path, double t)
{
    FILE *f = fopen(path, "r"); if (!f) return 0;
    char l[256]; int cx = 0, cy = 0;
    while (fgets(l, sizeof l, f)) {
        char c[32], a[64] = "", b[64] = "", d[64] = ""; if (l[0] == '#' || sscanf(l, "%31s %63s %63s %63s", c, a, b, d) < 1) continue;
        if (!strcmp(c, "wait") || !strcmp(c, "hold")) t += atof(a);
        else if (!strcmp(c, "tap")) { ev_add(t, E_DOWN, atoi(a), atoi(b), 0); ev_add(t + 60, E_UP, 0, 0, 0); t += 60; }
        else if (!strcmp(c, "down")) ev_add(t, E_DOWN, cx = atoi(a), cy = atoi(b), 0);
        else if (!strcmp(c, "up")) ev_add(t, E_UP, 0, 0, 0);
        else if (!strcmp(c, "move") || !strcmp(c, "moves")) {
            int x = atoi(a), y = atoi(b); double ms = atof(d); int n = (int)(ms / 10); if (n < 1) n = 1;
            for (int i = 1; i <= n; i++) { double u = (double)i / n; if (c[4]) u = u * u * (3 - 2 * u); ev_add(t + ms * i / n, E_MOVE, (int)lround(cx + (x - cx) * u), (int)lround(cy + (y - cy) * u), 0); }
            t += ms; cx = x; cy = y;
        }
        else if (!strcmp(c, "shot")) ev_add(t, E_SHOT, 0, 0, a);
        else if (!strcmp(c, "rec")) ev_add(t, E_REC, 0, 0, a);
        else if (!strcmp(c, "stop")) ev_add(t, E_STOP, 0, 0, 0);
        else if (!strcmp(c, "vol")) ev_add(t, E_VOL, a[0] == '-' ? -1 : 1, 0, 0);
        else if (!strcmp(c, "set")) ev_add(t, E_SET, atoi(b), 0, a);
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
static int sim_dark, sim_ext;            /* the panel is off; a Store app has it (its page: fb) */
static void sim_show(void)              /* what the library gives to the panel */
{
    if (sim_dark || st->lk_veil) memset(sim_panel, 0, sizeof sim_panel);
    else if (st->held) fb_get(sim_panel);
    else memcpy(sim_panel, st->capture ? fr0_shm : fr1, HM_FRAME_BYTES);
}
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
    sim_show(); sim_rec(busy);
    last_cpu = cpu_ms();
}
static void sim_cmd(char c)
{
    if (c == 'C') { if (!st->capture && !st->held) memcpy(fr0_shm, sim_panel, HM_FRAME_BYTES); st->capture = 1; }      /* the library keeps what was on the panel */
    else if (c == 'R') { st->capture = 0; if (is_main()) sim_frame(); }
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
/* what is due: panel commands are carried out, a touch goes to the queue (1: there is one to read) */
static int sim_due(void)
{
    sim_dialog();
    if (tq_i < tq_n) return 1;
    while (iev < nev && ev[iev].t <= sim_now) {
        struct sev *e = &ev[iev++]; tq_t = e->t;
        switch (e->type) {
        case E_DOWN: case E_MOVE:
            tq_n = tq_i = 0;
            if (e->type == E_DOWN) tq_put(EV_KEY, BTN_TOUCH, 1);
            tq_put(EV_ABS, ABS_MT_POSITION_X, TS_OUT(e->x)); tq_put(EV_ABS, ABS_MT_POSITION_Y, TS_OUT(e->y));
            tq_put(EV_SYN, SYN_MT_REPORT, 0); tq_put(EV_SYN, SYN_REPORT, 0); return 1;
        case E_UP: tq_n = tq_i = 0; tq_put(EV_KEY, BTN_TOUCH, 0); tq_put(EV_SYN, SYN_MT_REPORT, 0); tq_put(EV_SYN, SYN_REPORT, 0); return 1;
        case E_SHOT: { char n[80]; snprintf(n, sizeof n, "%s.raw", e->s); if (st->held) sim_show(); put_file(n, sim_panel, sizeof sim_panel); break; }
        case E_REC: { rec_stop(); char q[200]; snprintf(recname, sizeof recname, "%s", e->s); snprintf(q, sizeof q, "/out/%s.rec", e->s); rec = fopen(q, "wb"); nrec = nbusy = 0; busy_sum = busy_max = 0;
            if (rec) { int hd[2] = { W, H }; fwrite(hd, sizeof hd, 1, rec); double z = 0; fwrite(&sim_now, sizeof sim_now, 1, rec); fwrite(&z, sizeof z, 1, rec); fwrite(sim_panel, 1, HM_FRAME_BYTES, rec); nrec++; } break; }
        case E_STOP: rec_stop(); break;
        case E_SET: sim_set(e->s, e->x); break;
        case E_VOL: if (st->vol_now) st->vol_now += (uint32_t)e->x; hud_key(e->x > 0 ? HM_KEY_VUP : HM_KEY_VDN); sim_key = 1; break;
        case E_NOTE: lg("---- %s", e->s); fprintf(stderr, "[%8.0f] %s\n", sim_now, e->s); break;
        case E_END: rec_stop(); if (getenv("SIM_BT")) { void *b[48]; int n = backtrace(b, 48); for (int i = 0; i < n; i++) fprintf(stderr, "BT %p\n", b[i]); }
            fflush(0); _exit(0);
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
static void sim_statusbar(void)         /* HiBy's bar: black, light figures */
{
    static uint16_t t[W * H];
    fill_rrect(t, 0, 0, W, HM_SB_H, 0, 0, 255);
    draw_text(t, 10, 21, "12:41", 14, 0xFFFF, 80, 0, H);
    fill_rrect(t, 58, 11, 4, 8, 1, 0xFFFF, 255); for (int i = 0; i < 5; i++) fill_rrect(t, 62 + i, 10 - i, 1, 10 + 2 * i, 0, 0xFFFF, 255);
    draw_text(t, 72, 21, "26", 13, 0xFFFF, 60, 0, H);
    draw_text(t, W - 60, 21, "86", 13, 0xFFFF, 60, 0, H);
    fill_rrect(t, W - 34, 9, 24, 12, 3, 0xFFFF, 255); fill_rrect(t, W - 33, 10, 22, 10, 2, 0, 255); fill_rrect(t, W - 31, 12, 15, 6, 1, 0xFFFF, 255); fill_rrect(t, W - 9, 13, 2, 4, 1, 0xFFFF, 255);
    memcpy(fr1, t, HM_SB_H * W * 2); st->fr1_seq += 2;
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
        fb = v || HM_PFRAME_BYTES > HM_FRAME_BYTES ? pg : fr0_shm; sim_ext = v; st->held = v; st->capture = !v; launcher_on = 1; ext_app_pid = v ? 4242 : 0;
        if (v) { static uint16_t t[W * H]; fill_rrect(t, 0, 0, W, H, 0, rgb(120, 40, 60), 255); draw_text(t, 40, 200, "Store app", 36, 0xFFFF, W, 0, H); fb_put(t); sim_show(); } else launcher_present();
    }
    else if (!strcmp(w, "play")) { npx.playing = v; npx_changed = 1; }
    else if (!strcmp(w, "wide")) cc_np_wide = v;
    else if (!strcmp(w, "music")) music_on = v;
    else if (!strcmp(w, "widgets")) { wg_page_on = v; }
    else if (!strcmp(w, "edit")) { V.edit = v; }
    else if (!strcmp(w, "toast")) { toast(tr("Modo avión activado")); }
    else if (!strcmp(w, "page")) { cur_page = v; V.scroll = v * W; }
    else if (!strcmp(w, "sbar")) sim_statusbar();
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
    fb = HM_PFRAME_BYTES > HM_FRAME_BYTES ? calloc(1, HM_PFRAME_BYTES) : fr0_shm; ts = 1000; keys = -1; fifo = -1; shell_t0 = now_ms();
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
    sim_cover(); music_on = 1;
    launcher_on = 1; V.pressed_app = -1; V.drag_app = -1; V.scroll = 0; have_cache_home = 0;
    lk_boot();
    if (!load_script(argv[1], sim_now + 100)) { fprintf(stderr, "ui_sim: script %s\n", argv[1]); return 2; }
    launcher_present(); last_cpu = cpu_ms();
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
        if (!launcher_on) { struct pkt q; if (pr > 0 && read_pkt(&q, 300)) fwd(&q); continue; }      /* a HiBy screen: everything is the player's */
        if (home_moves() || home_badge_new()) launcher_present();
        else if (toast_state() == 2) toast_tick();
        else if (widgets_on && npx_changed) launcher_present();
        if (pend_kind && !fake_home_req && launcher_on) { int k = pend_kind; pend_kind = 0; if (k == 1) cc_open_app(pend_id); else cc_open_settings(pend_start); continue; }
        if (pr <= 0) { if (!cur_down) lconf_service(); continue; }
        struct pkt p; if (!read_pkt(&p, 300)) continue;
        if (p.down && p.n) launcher_touch(&p);
    }
}
#endif
