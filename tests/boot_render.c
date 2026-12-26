/* The start animation on the PC: src/hibyboot.c as it is, over a framebuffer in memory and a clock of its own.
 *   boot_render MODE W H [OUTDIR STEP]
 *     install  an installation that ends without a restart, then a normal end of the start
 *     late     the installation begins when the animation is started (it had already ended)
 *     normal   a start with nothing to install
 * Every frame is checked when it is shown; with OUTDIR one frame out of STEP is written (raw RGB565). */
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <linux/fb.h>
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

#define FB 1000
static int W, H, late, normal, step, frames, shown, bad; static uint16_t *mem; static double clk; static const char *out;
static int bar_last = -1, cap_seen, cap_first = -1, cap_gone = -1;

/* the installation: seconds -> percentage (-1: no file) */
static int script(double s)
{
    if (normal) return -1;
    if (late) s += 13;
    if (s < 13 || s >= 58) return -1;
    if (s < 16) return 2;
    if (s < 17) return 10;
    if (s < 30) return 15;
    if (s < 50) return 40 + (int)((s - 30) * 52 / 20);
    return s < 54 ? 96 : 100;
}
static double stop_at(void) { return normal ? 9 : late ? 48 : 61; }

static int t_open(const char *p, int fl, ...)
{
    if (!strcmp(p, "/dev/fb0")) return FB;
    if (!strcmp(p, "/tmp/hibyos_boot")) return open("/dev/null", O_WRONLY);
    if (!strcmp(p, "/usr/share/hibyos/install.png")) return open("overlay/usr/share/hibyos/install.png", O_RDONLY);
    if (!strcmp(p, "/tmp/hibyos_boot_install")) {
        int v = script(clk / 1000), f; char b[8]; static int n;
        if (v < 0) return -1;
        f = memfd_create("pct", 0);
        if (++n % 5) { int l = snprintf(b, sizeof b, "%d\n", v); if (write(f, b, l) != l) exit(9); lseek(f, 0, SEEK_SET); }   /* one read in five falls between truncate and write */
        return f;
    }
    return open(p, fl);
}
static uint16_t *page(int b) { return mem + b * W * H; }
static int lit(const uint16_t *f, int y0, int y1) { int n = 0; for (int i = y0 * W; i < y1 * W; i++) n += f[i] != 0; return n; }
static void say(const char *m) { if (bad++ < 12) printf("  FAIL %.2f s: %s\n", clk / 1000, m); }

static void pan(int yo)
{
    const uint16_t *f = page(yo / H); int by = 194, be = by + 102, cy = be + 22, ce = cy + 46, by0 = ce + 16, x0 = (W - 140) / 2;
    int cap = lit(f, cy, ce), bar = lit(f, by0, by0 + 4), pct = script(clk / 1000), n = 0;
    frames++;
    if (clk > 1000 && lit(f, 0, by)) say("something over the animation");
    if (lit(f, be, cy) || lit(f, ce, by0) || lit(f, by0 + 4, H)) say("something outside the lines and the bar");
    for (int i = 0; i < 140; i++) n += (f[(by0 + 1) * W + x0 + i] >> 11) > 20;                  /* filled columns */
    if (cap && !bar) say("lines without the bar");
    if (cap && cap_first < 0) cap_first = frames;
    if (cap) { cap_seen++; if (clk / 1000 < stop_at() && pct >= 0) { if (n < bar_last) say("the bar goes back"); bar_last = n; } }
    if (!cap && cap_seen && cap_gone < 0) cap_gone = frames;
    if (cap && cap_gone >= 0) say("the lines came back");
    if (out && frames % step == 0) {
        char p[512]; snprintf(p, sizeof p, "%s/%04d.raw", out, shown++); FILE *o = fopen(p, "wb"); if (!o) exit(9);
        fwrite(f, 2, (size_t)W * H, o); fclose(o);
    }
}
static int t_ioctl(int fd, unsigned long rq, void *a)
{
    if (fd != FB) return -1;
    if (rq == FBIOGET_VSCREENINFO) { struct fb_var_screeninfo *v = a; memset(v, 0, sizeof *v); v->xres = W; v->yres = H; v->yres_virtual = 2 * H; v->bits_per_pixel = 16; }
    else if (rq == FBIOGET_FSCREENINFO) { struct fb_fix_screeninfo *x = a; memset(x, 0, sizeof *x); x->line_length = W * 2; x->smem_len = W * H * 4; }
    else if (rq == FBIOPAN_DISPLAY) pan(((struct fb_var_screeninfo *)a)->yoffset);
    return 0;
}
static void *t_mmap(void *p, size_t n, int pr, int fl, int fd, off_t o) { return fd == FB ? (void *)mem : mmap(p, n, pr, fl, fd, o); }
static int t_clock(clockid_t c, struct timespec *t) { (void)c; t->tv_sec = (time_t)(clk / 1000); t->tv_nsec = (long)((clk - t->tv_sec * 1e3) * 1e6); return 0; }
static int t_usleep(useconds_t u) { clk += u / 1e3; return 0; }
static int t_access(const char *p, int m) { return !strcmp(p, "/tmp/hibyos_boot_stop") ? (clk / 1000 >= stop_at() ? 0 : -1) : access(p, m); }
static DIR *t_opendir(const char *p) { (void)p; return 0; }
static int t_unlink(const char *p) { (void)p; return 0; }

#define open t_open
#define ioctl t_ioctl
#define mmap t_mmap
#define clock_gettime t_clock
#define usleep t_usleep
#define access t_access
#define opendir t_opendir
#define unlink t_unlink
#define main hibyboot_main
#include "../src/hibyboot.c"
#undef main

int main(int argc, char **argv)
{
    if (argc < 4) return 2;
    late = !strcmp(argv[1], "late"); normal = !strcmp(argv[1], "normal"); W = atoi(argv[2]); H = atoi(argv[3]);
    if (argc > 5) { out = argv[4]; step = atoi(argv[5]); }
    mem = calloc((size_t)W * H * 2, 2);
    if (late) for (int b = 0; b < 2; b++) for (int y = 220; y < 270; y++) for (int x = 90; x < 230; x++) page(b)[y * W + x] = 0xffff;   /* the logo at rest */
    char *a[] = { "hibyboot", "overlay/usr/share/hibyos/hibyos.hba", 0 };
    int r = hibyboot_main(2, a);
    if (r) say("it did not run");
    if (memcmp(page(0), page(1), (size_t)W * H * 2)) say("the two buffers differ at the end");
    if (!lit(page(0), 194, 296)) say("no logo at the end");
    if (lit(page(0), 0, 194) || lit(page(0), 296, H)) say("not only the logo at the end");
    if (!normal && (!cap_seen || cap_gone < 0)) say("the lines did not come and go");
    if (normal && cap_seen) say("lines without an installation");
    if (!normal && bar_last < 135) say("the bar did not fill");
    double e = clk / 1000 - stop_at(); if (e < 0 || e > 1.2) say("it did not end when asked");
    printf("%s %dx%d: %d frames, %.1f s, bar %d of 140, %d problems\n", argv[1], W, H, frames, clk / 1000, bar_last < 0 ? 0 : bar_last, bad);
    return bad != 0;
}
