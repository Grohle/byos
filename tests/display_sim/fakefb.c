/* fakefb.so - the HiBy R3 II display, on a PC, for tests/display_sim (docs/research_display_ownership.md).
 *
 * Preloaded AFTER hibymod_disp.so (LD_PRELOAD="hibymod_disp.so fakefb.so"), so the library's
 * dlsym(RTLD_NEXT, "open"/"ioctl") lands here. It emulates what research_60fps.md measured:
 *  - /dev/fb0: 320x480 RGB565, FAKEFB_N buffers (soc_fb frame_num), FBIOGET_*SCREENINFO;
 *  - FBIOPAN_DISPLAY: the new address is latched at the next frame start and the call returns
 *    then (end-of-frame interrupt); pans are serialised (the driver's mutex);
 *  - the panel has no memory: a "DPU" thread scans the latched buffer row by row at 44.3 Hz
 *    (22.573 ms, 507 lines of 44.5 us, visible lines 8..487).
 * Every scanned frame is analysed: the test images carry an id in pixel x=4 of every row
 * (player frames 1..1023, shell frames 0x8000|n), so a frame with two ids is a tear, and a single
 * different frame between two equal ones is a flash. Report: FAKEFB_OUT (on SIGTERM or exit).
 * The panel goes off and on (FBIOBLANK, and FAKE_LIGHT for the backlight): "ms EV what" lines in the
 * sequence, and OFF on the frames that were not scanned whole with the panel on.
 * Paths under /usr/data/hibymod are redirected to FAKE_DATA. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define W 320
#define H 480
#define FR (W * H * 2)
#define PERIOD_NS 22573000LL
#define LINE_NS (PERIOD_NS / 507)
#define VIS0 8

static int nbuf = 2, memfd = -1, fbfds[64];
static uint8_t *mem;
static pthread_mutex_t pan_mu = PTHREAD_MUTEX_INITIALIZER, st_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t eof_cv = PTHREAD_COND_INITIALIZER;
static volatile uint32_t pend_y, frame_no;
static long long t0;
#define FAKE_LIGHT 0x46ff               /* a request of the fake player: its backlight */
static volatile int fb_blank, fb_blanks;
static int (*r_open)(const char *, int, ...), (*r_openat)(int, const char *, int, ...), (*r_access)(const char *, int);
static FILE *(*r_fopen)(const char *, const char *);
static int (*r_ioctl)(int, unsigned long, ...);

/* ---- statistics */
struct stats { long frames, torn, flashes, by_buf[8], shell_ids, player_ids, unknown, pans, pan_bad; } S;
static uint16_t prev2, prev1;          /* ids of the last two whole frames (0 = mixed) */
static FILE *seqf;

static long long now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void sleep_until(long long t) { struct timespec s = { t / 1000000000LL, t % 1000000000LL }; while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &s, 0) == EINTR) {} }

static int fakefb_ioctl(unsigned long req, void *arg);
static const char *redir(const char *p, char *buf, size_t n)
{
    const char *d = getenv("FAKE_DATA");
    if (p && d && !strncmp(p, "/usr/data/hibymod", 17)) { snprintf(buf, n, "%s%s", d, p + 17); return buf; }
    return p;
}

static void report(void)
{
    const char *o = getenv("FAKEFB_OUT");
    FILE *f = o ? fopen(o, "w") : stderr;
    if (!f) return;
    pthread_mutex_lock(&st_mu);
    fprintf(f, "buffers=%d frames=%ld torn=%ld flashes=%ld player_frames=%ld shell_frames=%ld unknown=%ld pans=%ld bad_pans=%ld scanned_by_buffer=",
            nbuf, S.frames, S.torn, S.flashes, S.player_ids, S.shell_ids, S.unknown, S.pans, S.pan_bad);
    for (int i = 0; i < nbuf; i++) fprintf(f, "%s%ld", i ? "/" : "", S.by_buf[i]);
    fprintf(f, "\n");
    pthread_mutex_unlock(&st_mu);
    if (f != stderr) fclose(f);
    if (seqf) fflush(seqf);
}
static void on_term(int s) { (void)s; report(); _exit(0); }

static void event(const char *what) { if (seqf) fprintf(seqf, "%lld EV %s\n", now_ns() / 1000000, what); }
static void analyse(const uint16_t *img, int buf, int off)
{
    uint16_t id = 0; int mixed = 0;
    for (int y = 0; y < H; y++) {
        uint16_t v = img[y * W + 4];
        if (!v) continue;
        if (!id) id = v; else if (v != id) mixed = 1;
    }
    pthread_mutex_lock(&st_mu);
    S.frames++;
    if (buf >= 0 && buf < 8) S.by_buf[buf]++;
    if (mixed) S.torn++;
    else if (!id) S.unknown++;
    else if (id & 0x8000) S.shell_ids++;
    else S.player_ids++;
    uint16_t cur = mixed ? 0xffff : id;
    if (prev2 && prev1 != prev2 && cur == prev2 && prev1 != 0xffff && cur != 0xffff) S.flashes++;
    prev2 = prev1; prev1 = cur;
    pthread_mutex_unlock(&st_mu);
    int ov = img[150 * W + 295] == 0xffff;     /* the fake shell's overlay (x 280-309, y 100-159) */
    if (seqf) fprintf(seqf, "%lld %d %04x %d%s%s\n", now_ns() / 1000000, buf, id, ov, mixed ? " TORN" : "", off ? " OFF" : "");
}

/* the DPU: scans the latched buffer continuously */
static void *dpu(void *a)
{
    (void)a;
    static uint16_t img[W * H];
    long long start = now_ns();
    t0 = start;
    for (long k = 0;; k++) {
        long long fs = start + k * PERIOD_NS;
        sleep_until(fs);
        pthread_mutex_lock(&st_mu);
        uint32_t y = pend_y;             /* descriptor latched at frame start */
        frame_no++;
        pthread_cond_broadcast(&eof_cv); /* the previous frame ended: pans waiting for it return */
        pthread_mutex_unlock(&st_mu);
        const uint8_t *b = mem + (size_t)y * W * 2;
        int row = 0, off = fb_blank, blanks = fb_blanks;
        while (row < H) {                /* read each row once its scan time has passed */
            long long t = now_ns(), due = fs + (VIS0 + row) * LINE_NS;
            if (t < due) { sleep_until(due < t + 300000 ? due : t + 300000); continue; }
            int upto = (int)((t - fs) / LINE_NS) - VIS0 + 1; if (upto > H) upto = H;
            for (; row < upto; row++) memcpy(img + row * W, b + (size_t)row * W * 2, W * 2);
        }
        analyse(img, (int)(y / H), off || fb_blank || blanks != fb_blanks);
    }
    return 0;
}

__attribute__((constructor)) static void init(void)
{
    r_open = dlsym(RTLD_NEXT, "open"); r_openat = dlsym(RTLD_NEXT, "openat");
    r_access = dlsym(RTLD_NEXT, "access"); r_fopen = dlsym(RTLD_NEXT, "fopen"); r_ioctl = dlsym(RTLD_NEXT, "ioctl");
    const char *n = getenv("FAKEFB_N"); if (n) nbuf = atoi(n); if (nbuf < 1) nbuf = 1; if (nbuf > 8) nbuf = 8;
    memfd = memfd_create("fakefb", 0);
    if (memfd < 0 || ftruncate(memfd, (off_t)nbuf * FR)) { perror("fakefb"); exit(2); }
    mem = mmap(0, (size_t)nbuf * FR, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, 0);
    const char *seq = getenv("FAKEFB_SEQ"); if (seq) seqf = fopen(seq, "w");
    signal(SIGTERM, on_term);
    atexit(report);
    pthread_t t; pthread_create(&t, 0, dpu, 0); pthread_detach(t);
}

/* for a program that draws in the panel's buffers by itself (player.c, "program"): not through the library's ioctl */
uint8_t *fakefb_mem(uint32_t *y) { *y = pend_y; return mem; }
int fakefb_pan(uint32_t y) { struct fb_var_screeninfo v; memset(&v, 0, sizeof v); v.yoffset = y; return fakefb_ioctl(FBIOPAN_DISPLAY, &v); }

static int is_fb(int fd) { return fd >= 0 && fd < 64 && fbfds[fd]; }
static int fb_open(void) { int fd = dup(memfd); if (fd >= 0 && fd < 64) fbfds[fd] = 1; return fd; }

int open(const char *p, int fl, ...)
{
    mode_t m = 0; if (fl & O_CREAT) { va_list a; va_start(a, fl); m = va_arg(a, int); va_end(a); }
    if (p && !strcmp(p, "/dev/fb0")) return fb_open();
    char b[512]; return r_open(redir(p, b, sizeof b), fl, m);
}
int open64(const char *p, int fl, ...)
{
    mode_t m = 0; if (fl & O_CREAT) { va_list a; va_start(a, fl); m = va_arg(a, int); va_end(a); }
    return open(p, fl, m);
}
int openat(int d, const char *p, int fl, ...)
{
    mode_t m = 0; if (fl & O_CREAT) { va_list a; va_start(a, fl); m = va_arg(a, int); va_end(a); }
    if (p && !strcmp(p, "/dev/fb0")) return fb_open();
    char b[512]; return r_openat(d, redir(p, b, sizeof b), fl, m);
}
int access(const char *p, int m) { char b[512]; return r_access(redir(p, b, sizeof b), m); }
FILE *fopen(const char *p, const char *m) { char b[512]; return r_fopen(redir(p, b, sizeof b), m); }
FILE *fopen64(const char *p, const char *m) { return fopen(p, m); }

int ioctl(int fd, unsigned long req, ...)
{
    va_list a; va_start(a, req); void *arg = va_arg(a, void *); va_end(a);
    return is_fb(fd) ? fakefb_ioctl(req, arg) : r_ioctl(fd, req, arg);
}
static int fakefb_ioctl(unsigned long req, void *arg)
{
    if (req == FBIOGET_VSCREENINFO) {
        struct fb_var_screeninfo *v = arg; memset(v, 0, sizeof *v);
        v->xres = v->xres_virtual = W; v->yres = H; v->yres_virtual = H * nbuf; v->bits_per_pixel = 16;
        v->yoffset = pend_y; v->red.offset = 11; v->red.length = 5; v->green.offset = 5; v->green.length = 6; v->blue.length = 5;
        return 0;
    }
    if (req == FBIOGET_FSCREENINFO) {
        struct fb_fix_screeninfo *x = arg; memset(x, 0, sizeof *x);
        strcpy(x->id, "fakefb"); x->smem_len = nbuf * FR; x->line_length = W * 2; x->ypanstep = 1;
        return 0;
    }
    if (req == FBIOPAN_DISPLAY) {
        struct fb_var_screeninfo *v = arg;
        if (v->xoffset || v->yoffset % H || v->yoffset / H >= (unsigned)nbuf) { S.pan_bad++; errno = EINVAL; return -1; }
        pthread_mutex_lock(&pan_mu);      /* jzfb: one pan at a time, each waits for its frame end */
        pthread_mutex_lock(&st_mu);
        S.pans++;
        pend_y = v->yoffset;
        uint32_t f0 = frame_no;
        while (frame_no == f0) pthread_cond_wait(&eof_cv, &st_mu);
        pthread_mutex_unlock(&st_mu);
        pthread_mutex_unlock(&pan_mu);
        return 0;
    }
    if (req == FBIOBLANK) { int on = !(int)(intptr_t)arg; if (on) { event("unblank"); fb_blank = 0; } else { fb_blank = 1; fb_blanks++; event("blank"); } }
    if (req == FAKE_LIGHT) event(arg ? "light" : "dark");
    return 0;                              /* and the rest */
}
