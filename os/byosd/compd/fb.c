/* fb.c - framebuffer backend of byos-compd (see fb.h) */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include "fb.h"

#ifndef FBIO_WAITFORVSYNC
#define FBIO_WAITFORVSYNC _IOW('F', 0x20, uint32_t)
#endif

uint32_t px_hi[256], px_lo[256];
static struct fb_var_screeninfo g_var;        /* one real fbdev per process is enough */

double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
void sleep_until_ms(double t)
{
    struct timespec ts = { (time_t)(t / 1000), (long)((t - (double)(time_t)(t / 1000) * 1000) * 1e6) };
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
    if (ts.tv_nsec < 0) ts.tv_nsec = 0;
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, 0) == EINTR) {}
}

/* RGB565 -> XRGB8888 split by byte so that two 256-entry tables give the exact expansion:
 * r8 = r5<<3 | r5>>2 (high byte), b8 = b5<<3 | b5>>2 (low byte), and
 * g8 = g6<<2 | g6>>4 = (hi&7)<<5 | (hi&7)>>1 | (lo>>5)<<2 : the two halves OR together. */
void px_init(void)
{
    for (int v = 0; v < 256; v++) {
        unsigned r5 = (unsigned)v >> 3, gh = (unsigned)v & 7;
        px_hi[v] = (r5 << 3 | r5 >> 2) << 16 | (gh << 5 | gh >> 1) << 8;
        unsigned b5 = (unsigned)v & 31, gl = (unsigned)v >> 5;
        px_lo[v] = (gl << 2) << 8 | (b5 << 3 | b5 >> 2);
    }
}

const char *fb_edge_name(int e) { return e == EDGE_PAN ? "pan" : e == EDGE_VSYNC ? "vsync" : "timer"; }

uint8_t *fb_page(struct fbdev *f, int page) { return f->mem + (size_t)page * f->line * f->yres; }

void fb_geometry(struct fbdev *f)
{
    if (f->xres >= 2 * LW && f->yres >= 2 * LH) { f->scale = SC_2; f->outw = 2 * LW; f->outh = 2 * LH; }
    else if (f->xres >= LW * 3 / 2 && f->yres >= LH * 3 / 2) { f->scale = SC_3_2; f->outw = LW * 3 / 2; f->outh = LH * 3 / 2; }
    else { f->scale = SC_1; f->outw = LW; f->outh = LH; }
    f->offx = (f->xres - f->outw) / 2; if (f->offx < 0) f->offx = 0;
    f->offy = (f->yres - f->outh) / 2; if (f->offy < 0) f->offy = 0;
}

static int pan_to(struct fbdev *f, int page)
{
    if (f->is_file) { f->shown = page; return 0; }
    struct fb_var_screeninfo *v = f->var;
    v->xoffset = 0; v->yoffset = (uint32_t)(page * f->yres);
    int r = ioctl(f->fd, FBIOPAN_DISPLAY, v);
    if (!r) f->shown = page;
    return r;
}

static double next_edge(struct fbdev *f)
{
    double per = 1000.0 / f->hz, t = now_ms() - f->t_base;
    return f->t_base + ((double)(long long)(t / per) + 1) * per;
}

void fb_wait_edge(struct fbdev *f)
{
    if (f->edge == EDGE_PAN) { if (!pan_to(f, f->shown)) return; }
    else if (f->edge == EDGE_VSYNC) { uint32_t z = 0; if (!ioctl(f->fd, FBIO_WAITFORVSYNC, &z)) return; }
    sleep_until_ms(next_edge(f));
}

void fb_show(struct fbdev *f, int page)
{
    if (f->edge == EDGE_TIMER) { sleep_until_ms(next_edge(f)); pan_to(f, page); return; }
    if (pan_to(f, page)) { sleep_until_ms(next_edge(f)); return; }      /* the driver refused: keep the pace */
    if (f->edge == EDGE_VSYNC) { uint32_t z = 0; ioctl(f->fd, FBIO_WAITFORVSYNC, &z); }
}

int fb_query_page(struct fbdev *f)
{
    if (f->is_file) return f->shown;
    struct fb_var_screeninfo v;
    if (ioctl(f->fd, FBIOGET_VSCREENINFO, &v) || !f->yres) return -1;
    return (int)(v.yoffset / (uint32_t)f->yres);
}

void fb_clear_page(struct fbdev *f, int page) { memset(fb_page(f, page), 0, (size_t)f->line * f->yres); }

/* how this driver gives a frame edge: a pan that blocks until the end of the frame (Ingenic
 * soc_fb, like the stock panel), FBIO_WAITFORVSYNC, or neither (vfb, simplefb): a timer */
static int probe_edge(struct fbdev *f)
{
    double t0, d1, d2;
    pan_to(f, f->shown);
    t0 = now_ms(); pan_to(f, f->shown); d1 = now_ms() - t0;
    t0 = now_ms(); pan_to(f, f->shown); d2 = now_ms() - t0;
    if (d1 > 4 && d2 > 4 && d1 < 80 && d2 < 80) return EDGE_PAN;
    uint32_t z = 0;
    if (!ioctl(f->fd, FBIO_WAITFORVSYNC, &z)) {
        t0 = now_ms(); int a = ioctl(f->fd, FBIO_WAITFORVSYNC, &z); d1 = now_ms() - t0;
        t0 = now_ms(); int b = ioctl(f->fd, FBIO_WAITFORVSYNC, &z); d2 = now_ms() - t0;
        if (!a && !b && d1 > 4 && d2 > 4 && d1 < 80 && d2 < 80) return EDGE_VSYNC;
    }
    return EDGE_TIMER;
}

int fb_open(struct fbdev *f, const char *path, double hz, int force_edge, int want_pages)
{
    memset(f, 0, sizeof *f);
    snprintf(f->path, sizeof f->path, "%s", path);
    f->fd = open(path, O_RDWR | O_CLOEXEC);
    if (f->fd < 0) { fprintf(stderr, "compd: %s: %s\n", path, strerror(errno)); return -1; }
    struct fb_var_screeninfo v; struct fb_fix_screeninfo x;
    if (ioctl(f->fd, FBIOGET_VSCREENINFO, &v) || ioctl(f->fd, FBIOGET_FSCREENINFO, &x)) { fprintf(stderr, "compd: %s: no screeninfo\n", path); close(f->fd); return -1; }
    if (want_pages >= 2 && v.yres_virtual < 2 * v.yres && x.smem_len >= 2u * x.line_length * v.yres) {
        struct fb_var_screeninfo w = v; w.yres_virtual = 2 * v.yres; w.yoffset = 0; w.activate = FB_ACTIVATE_NOW;
        if (!ioctl(f->fd, FBIOPUT_VSCREENINFO, &w)) { ioctl(f->fd, FBIOGET_VSCREENINFO, &v); ioctl(f->fd, FBIOGET_FSCREENINFO, &x); }
    }
    if (v.bits_per_pixel != 16 && v.bits_per_pixel != 32) { fprintf(stderr, "compd: %s: %u bpp not supported\n", path, v.bits_per_pixel); close(f->fd); return -1; }
    if (v.bits_per_pixel == 16 && (v.red.offset != 11 || v.green.offset != 5 || v.blue.offset != 0))
        fprintf(stderr, "compd: %s: 16 bpp but not RGB565 (r%u g%u b%u): colours will be wrong\n", path, v.red.offset, v.green.offset, v.blue.offset);
    if (v.bits_per_pixel == 32 && (v.red.offset != 16 || v.green.offset != 8 || v.blue.offset != 0))
        fprintf(stderr, "compd: %s: 32 bpp but not XRGB8888 (r%u g%u b%u): colours will be wrong\n", path, v.red.offset, v.green.offset, v.blue.offset);
    f->xres = (int)v.xres; f->yres = (int)v.yres; f->bpp = (int)v.bits_per_pixel; f->line = (int)x.line_length;
    f->len = x.smem_len;
    int pv = (int)(v.yres_virtual / v.yres), pm = (int)(x.smem_len / ((size_t)x.line_length * v.yres));
    f->pages = pv < pm ? pv : pm; if (f->pages < 1) f->pages = 1;
    f->mem = mmap(0, f->len, PROT_READ | PROT_WRITE, MAP_SHARED, f->fd, 0);
    if (f->mem == MAP_FAILED) { fprintf(stderr, "compd: mmap %s: %s\n", path, strerror(errno)); close(f->fd); return -1; }
    g_var = v; f->var = &g_var;
    f->shown = (int)(v.yoffset / v.yres); if (f->shown >= f->pages) f->shown = 0;
    f->hz = hz; f->t_base = now_ms();
    f->edge = force_edge >= 0 ? force_edge : probe_edge(f);
    fb_geometry(f);
    return 0;
}

int fb_open_file(struct fbdev *f, const char *path, int w, int h, int bpp, int pages, double hz)
{
    memset(f, 0, sizeof *f);
    snprintf(f->path, sizeof f->path, "%s", path);
    f->is_file = 1; f->xres = w; f->yres = h; f->bpp = bpp; f->line = w * bpp / 8; f->pages = pages < 1 ? 1 : pages;
    f->len = (size_t)f->line * h * f->pages;
    f->fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (f->fd < 0 || ftruncate(f->fd, (off_t)f->len)) { fprintf(stderr, "compd: %s: %s\n", path, strerror(errno)); return -1; }
    f->mem = mmap(0, f->len, PROT_READ | PROT_WRITE, MAP_SHARED, f->fd, 0);
    if (f->mem == MAP_FAILED) return -1;
    f->hz = hz; f->t_base = now_ms(); f->edge = EDGE_TIMER;
    fb_geometry(f);
    return 0;
}

/* ---------------------------------------------------------------- pixel paths */
static uint16_t hb0[LW * 2], hb2[LW * 2];             /* line buffers for the 1.5x scaler (cached RAM) */

static inline void expand3_2(uint16_t *o, const uint16_t *s)      /* 320 -> 480: A, (A+B)/2, B */
{
    for (int i = 0; i < LW / 2; i++) {
        uint16_t a = s[2 * i], b = s[2 * i + 1];
        o[3 * i] = a; o[3 * i + 1] = avg565(a, b); o[3 * i + 2] = b;
    }
}
static inline void put_line(const struct fbdev *f, uint8_t *row, const uint16_t *s, int n)
{
    if (f->bpp == 16) memcpy(row, s, (size_t)n * 2);
    else { uint32_t *d = (uint32_t *)row; for (int i = 0; i < n; i++) d[i] = px32(s[i]); }
}

void fb_put_rows(struct fbdev *f, uint8_t *page, const uint16_t *src, int y0, int y1)
{
    if (y0 < 0) y0 = 0;
    if (y1 > LH) y1 = LH;
    if (y0 >= y1) return;
    int bypp = f->bpp / 8;
    if (f->scale == SC_1) {
        if (f->bpp == 16 && f->line == LW * 2 && !f->offx) { memcpy(page + (size_t)(f->offy + y0) * f->line, src + y0 * LW, (size_t)(y1 - y0) * LW * 2); return; }
        for (int y = y0; y < y1; y++) put_line(f, page + (size_t)(f->offy + y) * f->line + (size_t)f->offx * bypp, src + y * LW, LW);
        return;
    }
    if (f->scale == SC_2) {
        for (int y = y0; y < y1; y++) {
            const uint16_t *s = src + y * LW;
            for (int i = 0; i < LW; i++) hb0[2 * i] = hb0[2 * i + 1] = s[i];
            for (int k = 0; k < 2; k++) put_line(f, page + (size_t)(f->offy + 2 * y + k) * f->line + (size_t)f->offx * bypp, hb0, 2 * LW);
        }
        return;
    }
    /* 1.5x: rows in pairs (2 logical rows -> 3 panel rows: a, (a+b)/2, b, each expanded 2 -> 3) */
    int p0 = y0 / 2, p1 = (y1 + 1) / 2;
    for (int p = p0; p < p1; p++) {
        expand3_2(hb0, src + 2 * p * LW);
        expand3_2(hb2, src + (2 * p + 1) * LW);
        uint8_t *o = page + (size_t)(f->offy + 3 * p) * f->line + (size_t)f->offx * bypp;
        put_line(f, o, hb0, LW * 3 / 2);
        put_line(f, o + 2 * (size_t)f->line, hb2, LW * 3 / 2);
        for (int i = 0; i < LW * 3 / 2; i++) hb0[i] = avg565(hb0[i], hb2[i]);
        put_line(f, o + f->line, hb0, LW * 3 / 2);
    }
}

int fb_panel_to_logical(const struct fbdev *f, int px, int py, int *lx, int *ly)
{
    int x = px - f->offx, y = py - f->offy, bar = 0;
    if (x < 0 || y < 0 || x >= f->outw || y >= f->outh) bar = 1;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= f->outw) x = f->outw - 1;
    if (y >= f->outh) y = f->outh - 1;
    if (f->scale == SC_3_2) { x = x * 2 / 3; y = y * 2 / 3; }
    else if (f->scale == SC_2) { x /= 2; y /= 2; }
    *lx = x; *ly = y;
    return bar;
}

void fb_logical_to_panel(const struct fbdev *f, int lx, int ly, int *px, int *py)
{
    if (f->scale == SC_3_2) { *px = f->offx + (lx * 3 + 1) / 2; *py = f->offy + (ly * 3 + 1) / 2; }
    else if (f->scale == SC_2) { *px = f->offx + lx * 2; *py = f->offy + ly * 2; }
    else { *px = f->offx + lx; *py = f->offy + ly; }
}
