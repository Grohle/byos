/* fake hibyshell for tests/display_sim: drives the library through the same FIFO and shared state
 * as src/hibyshell.c (src/hm_shared.h) and writes phase marks (CLOCK_MONOTONIC ms) to argv[1]:
 *   idle      player frames only
 *   overlay   a 30x100 overlay (the volume pill) that changes height every 100 ms ('O')
 *   capture   'C', then 60 shell frames (ids 0x8000|n), one 'P' per frame
 *   release   'R', player frames again
 *   hold      'H' for 300 ms, then 'R'
 *   app       'C' and a shell frame, 'H' for 300 ms (a program has the panel), then back to the shell with 'B': 60 ms later its
 *             first frame. The player's must not be seen at any moment (OLD_BACK=1: with 'R' and 'C', as it was before 'B')
 *   program   a shell frame, 'H' for longer than the player's thread waits (HOLD_MAX_S, 1 s here), with a program of the Store
 *             that draws in the buffers 0 and 1 (player.c), the panel off and on in between, and back with 'B'. Only the
 *             program is seen, and neither HiBy's buffer nor its picture in frames[1] keep any of it
 * argv[2]: the half of src/lock.inc.c that the library sees, while the player goes off and on (player.c):
 *   lock      arms the veil; when the panel goes off, up to 250 ms late (the longest wait of the real shell), it
 *             paints its lock screen (ids 0x9000|n), over HiBy's screen and over its own (0x8000|n) in turns
 *   noveil    the same without arming: what the veil is for
 *   old       an older shell, that knows nothing of all this */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "hm_shared.h"

#define PROG "/tmp/display_sim/program"
#define W HM_W
#define H HM_H
static struct hm_state *st;
static uint16_t *fr0;
static int fifo = -1;
static FILE *marks;

static long long ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
static void mark(const char *p) { fprintf(marks, "%lld %s\n", ms(), p); fflush(marks); }
static void cmd(char c) { if (write(fifo, &c, 1) != 1) perror("fifo"); }
static void msleep(int m) { usleep(m * 1000); }

static void set_overlay(int on, int h)
{
    st->ov_seq++; __sync_synchronize();
    st->ov_x = 280; st->ov_y = 100; st->ov_w = 30; st->ov_h = (uint32_t)h;
    for (int i = 0; i < 30 * h; i++) { st->ov_rgb[i] = 0xffff; st->ov_a[i] = (uint8_t)(i % 30 < 2 ? 128 : 255); }
    st->ov_on = (uint32_t)on;
    __sync_synchronize(); st->ov_seq++;
    cmd('O');
}

static int unveil;                       /* the frame that is being made is the first of the lock screen */
static void shell_frame(uint16_t id)
{
    st->fr0_seq++; __sync_synchronize();
    for (int y = 0; y < H; y++) {
        uint16_t *r = fr0 + y * W;
        for (int x = 0; x < 16; x++) r[x] = id;
        for (int x = 16; x < W; x++) r[x] = (uint16_t)(0x4000 | ((x * 3 + y + id) & 0x3f));
    }
    __sync_synchronize(); st->fr0_seq++;
    st->dirty_y0 = st->dirty_y1 = 0;
    if (unveil) { unveil = 0; __sync_synchronize(); st->lk_veil = 0; }
    uint32_t p0 = st->presents;
    cmd('P');
    long long t = ms();
    while (st->presents == p0 && ms() - t < 100) usleep(500);
}

static void lock_shell(const char *how, int secs)
{
    uint32_t seq = st->blank_seq; int n = 0, own = 0; long long end = ms() + secs * 1000LL;
    st->input_mode = 2; if (!strcmp(how, "lock")) st->lk_arm = 1;
    mark("start");
    while (ms() < end) {
        msleep(rand() % 250);
        if (!strcmp(how, "old") || st->blank_seq == seq) continue;
        seq = st->blank_seq;
        if (!st->capture) { cmd('C'); long long t = ms(); while (!st->capture && ms() - t < 200) msleep(2); }
        msleep(40);                                       /* it paints */
        unveil = 1; shell_frame((uint16_t)(0x9000 | ++n)); mark("locked");
        while (st->blank_on) msleep(5);
        for (long long t = ms() + 350 + rand() % 250; ms() < t; msleep(30)) shell_frame((uint16_t)(0x9000 | ++n));
        mark("open");
        if ((own = !own)) shell_frame((uint16_t)(0x8000 | n)); else cmd('R');
    }
    mark("end");
}

int main(int argc, char **argv)
{
    marks = fopen(argc > 1 ? argv[1] : "/dev/stderr", "w");
    for (int i = 0; i < 300; i++) {
        int f = open(HM_STATE, O_RDWR);
        if (f >= 0) {
            void *m = mmap(0, HM_STATE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0); close(f);
            if (m != MAP_FAILED && ((struct hm_state *)m)->magic == HM_MAGIC) { st = m; break; }
        }
        msleep(10);
    }
    if (!st) { fprintf(stderr, "shell: no library state\n"); return 1; }
    int f = open(HM_FRAMES, O_RDWR | O_CREAT, 0644);
    if (f < 0 || ftruncate(f, 2 * HM_FRAME_BYTES)) { perror("frames"); return 1; }
    fr0 = mmap(0, 2 * HM_FRAME_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0); close(f);
    fifo = open(HM_FIFO, O_WRONLY);
    if (fifo < 0) { perror("fifo"); return 1; }
    fprintf(stderr, "shell: compositor=%u\n", st->comp_on);
    if (argc > 3) { lock_shell(argv[2], atoi(argv[3])); return 0; }

    mark("idle"); msleep(1000);
    mark("overlay");
    for (int i = 0; i < 10; i++) { set_overlay(1, i % 2 ? 60 : 100); msleep(100); }
    set_overlay(0, 60);
    msleep(300);
    mark("capture");
    cmd('C'); msleep(30);
    for (int n = 1; n <= 60; n++) shell_frame((uint16_t)(0x8000 | n));
    mark("release");
    cmd('R'); msleep(1000);
    mark("hold");
    cmd('H'); msleep(300); cmd('R'); msleep(500);
    cmd('C'); msleep(30); shell_frame(0xA001); msleep(60);
    mark("app");
    cmd('H'); msleep(300);
    if (getenv("OLD_BACK")) { cmd('R'); msleep(4); cmd('C'); } else cmd('B');
    msleep(60); if (!st->capture) fprintf(stderr, "shell: DEFECT: the screen did not come back\n");
    for (int n = 2; n <= 40; n++) shell_frame((uint16_t)(0xA000 | n));
    mark("back");
    cmd('R'); msleep(500);
    cmd('C'); msleep(30); shell_frame(0xA101); msleep(60);
    mark("program");
    st->input_mode = 2; st->shell_pid = (uint32_t)getpid();
    cmd('H'); msleep(100); close(open(PROG, O_WRONLY | O_CREAT, 0644)); msleep(2700);
    if (!st->held) fprintf(stderr, "shell: DEFECT: the hold ended by itself\n");
    unlink(PROG); msleep(80);
    mark("after");
    cmd('B'); msleep(60); if (!st->capture) fprintf(stderr, "shell: DEFECT: the screen did not come back from the program\n");
    for (int n = 2, bad = 0; n <= 30; n++) {
        shell_frame((uint16_t)(0xA100 | n));
        for (int y = 0; y < H; y++) if (fr0[W * H + y * W + 4] & 0x8000 && !bad++) fprintf(stderr, "shell: DEFECT: HiBy's picture has the pixels of a program\n");
    }
    mark("player");
    cmd('R'); msleep(500);
    mark("end");
    fprintf(stderr, "shell: comp_us=%u max=%u presents=%u foreign=%u\n", st->comp_us, st->comp_us_max, st->comp_presents, st->comp_foreign);
    return 0;
}
