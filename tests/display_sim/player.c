/* hiby_player (fake) for tests/display_sim: draws like HiBy's hgl_fb (player at 0x489080 / 0x488b60).
 *  - buffers = smem_len / (yres * line_length); draws into buffer 'cur', pans it, cur = (cur+1) % n;
 *  - a frame is written progressively (the DMA of its rectangles takes ~2 ms);
 *  - every PARTIAL_EVERY-th frame is redrawn into the buffer that is ON SCREEN and followed by a
 *    pan of that same buffer: the "same_pans" the library counts on the device (hm_state.same_pans).
 * Each frame's id goes in every row's x=0..15 (ids 1..1023: dark, never trips the status bar fixes).
 * Runs for argv[1] seconds. The executable must be called hiby_player (the library checks comm).
 * While the file PROG exists (shell.c, phase "program") another thread is a program of the Store: it draws in the buffers 0 and
 * 1 with ids 0xC000|n, as src/sdk/hm_app.h does; after 30 frames it stays as it is, on buffer 1, and the panel goes off and on.
 * argv[2] "OFF-ON,OFF-ON..." (ms from the start): the power button, from another thread, as the R3 II's player
 * does it: backlight to 0 and FBIOBLANK; FBIOBLANK 0 and a pan, and the backlight 100 ms later. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "hm_shared.h"

#define PARTIAL_EVERY 5
#define PROG "/tmp/display_sim/program"

static void draw_rows(uint8_t *b, int line, int y0, int y1, uint16_t id, int spread_us)
{
    for (int y = y0; y < y1; y++) {
        uint16_t *r = (uint16_t *)(b + (size_t)y * line);
        for (int x = 0; x < 16; x++) r[x] = id;
        for (int x = 16; x < 320; x++) r[x] = (uint16_t)((x + y + id) & 0x0f);
        if (spread_us && !(y % 40)) usleep(spread_us);
    }
}

static int fd; static struct fb_var_screeninfo last;
static void *power_key(void *a)
{
    int t = 0, off, on, n;
    for (const char *s = a; sscanf(s, "%d-%d%n", &off, &on, &n) == 2; s += n + (s[n] == ',')) {
        usleep((off - t) * 1000); ioctl(fd, 0x46ff, 0); ioctl(fd, FBIOBLANK, 4);
        usleep((on - off) * 1000); ioctl(fd, FBIOBLANK, 0); struct fb_var_screeninfo v = last; ioctl(fd, FBIOPAN_DISPLAY, &v);
        usleep(100000); ioctl(fd, 0x46ff, 1); t = on + 100;
    }
    return 0;
}

static struct hm_state *st;
static void *program(void *a)
{
    (void)a;
    uint8_t *(*mem)(uint32_t *) = (uint8_t *(*)(uint32_t *))dlsym(RTLD_DEFAULT, "fakefb_mem"); int (*pan)(uint32_t) = (int (*)(uint32_t))dlsym(RTLD_DEFAULT, "fakefb_pan");
    for (int n = 0;; usleep(1000)) {
        if (access(PROG, F_OK)) continue;
        uint32_t y; uint8_t *m = mem(&y); int back = y ? 0 : 1, k = 0;
        while (!access(PROG, F_OK)) {
            if (k < 30 || back == 1) {
                draw_rows(m + (size_t)back * 480 * 640, 640, 0, 480, (uint16_t)(0xC000 | (++n & 0x3ff)), 0);
                pan((uint32_t)back * 480); back = !back;
            }
            usleep(20000);
            if (++k == 60) { ioctl(fd, 0x46ff, 0); ioctl(fd, FBIOBLANK, 4); }
            if (k == 68) { ioctl(fd, FBIOBLANK, 0); ioctl(fd, 0x46ff, 1); }
        }
    }
    return 0;
}
/* its buffer has nobody else's pixels: a program had it, and it only draws what changes */
static int foreign(const uint8_t *b, int line)
{
    for (int y = 0; y < 480; y++) if (((const uint16_t *)(b + (size_t)y * line))[4] & 0x8000) return 1;
    return 0;
}

int main(int argc, char **argv)
{
    double secs = argc > 1 ? atof(argv[1]) : 6;
    fd = open("/dev/fb0", O_RDWR);
    struct fb_fix_screeninfo x; struct fb_var_screeninfo v;
    if (fd < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &x) || ioctl(fd, FBIOGET_VSCREENINFO, &v)) { perror("fb"); return 1; }
    uint8_t *m = mmap(0, x.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (m == MAP_FAILED) { perror("mmap"); return 1; }
    int n = (int)(x.smem_len / (v.yres * x.line_length)), cur = 0, shown = 0;
    fprintf(stderr, "player: %d buffer(s)\n", n);
    { int f = open(HM_STATE, O_RDWR); void *q = f < 0 ? MAP_FAILED : mmap(0, HM_STATE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0); if (q != MAP_FAILED) st = q; if (f >= 0) close(f); }
    pthread_t prog; pthread_create(&prog, 0, program, 0); int bad = 0;
    last = v; pthread_t key; if (argc > 2) pthread_create(&key, 0, power_key, argv[2]);
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    double t_end = ts.tv_sec + ts.tv_nsec / 1e9 + secs;
    for (uint16_t id = 1;; id = id % 1023 + 1) {
        clock_gettime(CLOCK_MONOTONIC, &ts);
        if (ts.tv_sec + ts.tv_nsec / 1e9 > t_end) break;
        int b = cur;
        if (id % PARTIAL_EVERY == 0) b = shown;   /* redraw into what is on screen (the whole frame, so
                                                   * that a correct display never shows two ids) */
        /* (while a program has the panel, only what changes in its page, a clock: the rest of the buffer has to be there afterwards) */
        draw_rows(m + (size_t)b * v.yres * x.line_length, x.line_length, 0, st && st->comp_on && st->held ? 20 : v.yres, id, 200);
        v.yoffset = b * v.yres; v.xoffset = 0;
        if (ioctl(fd, FBIOPAN_DISPLAY, &v)) perror("pan");
        if (st && st->comp_on && !st->held && foreign(m, x.line_length) && !bad++) fprintf(stderr, "player: DEFECT: its buffer has the pixels of a program\n");
        shown = b;
        if (b == cur) cur = (cur + 1) % n;
    }
    return 0;
}
