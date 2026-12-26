/* hiby_player (fake) for tests/display_sim: draws like HiBy's hgl_fb (player at 0x489080 / 0x488b60).
 *  - buffers = smem_len / (yres * line_length); draws into buffer 'cur', pans it, cur = (cur+1) % n;
 *  - a frame is written progressively (the DMA of its rectangles takes ~2 ms);
 *  - every PARTIAL_EVERY-th frame is redrawn into the buffer that is ON SCREEN and followed by a
 *    pan of that same buffer: the "same_pans" the library counts on the device (hm_state.same_pans).
 * Each frame's id goes in every row's x=0..15 (ids 1..1023: dark, never trips the status bar fixes).
 * Runs for argv[1] seconds. The executable must be called hiby_player (the library checks comm).
 * argv[2] "OFF-ON,OFF-ON..." (ms from the start): the power button, from another thread, as the R3 II's player
 * does it: backlight to 0 and FBIOBLANK; FBIOBLANK 0 and a pan, and the backlight 100 ms later. */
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

#define PARTIAL_EVERY 5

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
    last = v; pthread_t key; if (argc > 2) pthread_create(&key, 0, power_key, argv[2]);
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    double t_end = ts.tv_sec + ts.tv_nsec / 1e9 + secs;
    for (uint16_t id = 1;; id = id % 1023 + 1) {
        clock_gettime(CLOCK_MONOTONIC, &ts);
        if (ts.tv_sec + ts.tv_nsec / 1e9 > t_end) break;
        int b = cur;
        if (id % PARTIAL_EVERY == 0) b = shown;   /* redraw into what is on screen (the whole frame, so
                                                   * that a correct display never shows two ids) */
        draw_rows(m + (size_t)b * v.yres * x.line_length, x.line_length, 0, v.yres, id, 200);
        v.yoffset = b * v.yres; v.xoffset = 0;
        if (ioctl(fd, FBIOPAN_DISPLAY, &v)) perror("pan");
        shown = b;
        if (b == cur) cur = (cur + 1) % n;
    }
    return 0;
}
