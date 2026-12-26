/* bench_fx.c - what the shell's drawing costs on the player itself: ms per call of the primitives that the
 * animations use (panes of glass, blur, windows, layers). It draws in private memory: no screen, no player.
 *   tests/bench_fx.sh          builds bin/bench_fx for the player
 *   adb -d push bin/bench_fx /tmp && adb -d shell /tmp/bench_fx */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define W 320
#ifdef HM_MODEL_R1
#define H 533
#else
#define H 480
#endif
#define HM_SB_H 30
#define CB_N ((H + 7) / 8)
#define CB_ROWS (CB_N + 1)
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static inline uint16_t dim565(uint16_t p, int k) { uint32_t x = ((uint32_t)p | (uint32_t)p << 16) & 0x07E0F81Fu; x = (x * (uint32_t)k >> 5) & 0x07E0F81Fu; return (uint16_t)(x | x >> 16); }
static void dim_old(uint16_t *d, const uint16_t *s, int n, int k) { for (int i = 0; i < n; i++) d[i] = dim565(s[i], k); }
static inline uint16_t mix565(uint16_t c, uint16_t d, unsigned a)
{
    unsigned na = 255 - a;
    return (uint16_t)((((c >> 11) * a + (d >> 11) * na) / 255) << 11 | (((((c >> 5) & 63) * a + ((d >> 5) & 63) * na) / 255) << 5) | (((c & 31) * a + (d & 31) * na) / 255));
}
#define BENCH_FX
#include "glass.inc.c"
#include "window.inc.c"
static void *lazy_alloc(void **slot, size_t n, int zero) { return *slot = zero ? calloc(1, n) : malloc(n); }
#include "lockclock.inc.c"

static uint16_t A[W * H] __attribute__((aligned(32))), B[W * H] __attribute__((aligned(32))), D[W * H] __attribute__((aligned(32)));
static void near_old(uint16_t *d, const uint16_t *s, int rx, int ry, int rw, int rh)
{
    static int xm[W]; for (int x = 0; x < rw; x++) xm[x] = x * W / rw;
    for (int y = 0; y < rh; y++) { const uint16_t *q = s + y * H / rh * W; uint16_t *o = d + (ry + y) * W; for (int x = 0; x < rw; x++) o[rx + x] = q[xm[x]]; }
}
#define T(name, n, code) do { double t = now_ms(); for (int i = 0; i < (n); i++) { code; } printf("%-34s %6.2f ms\n", name, (now_ms() - t) / (n)); fflush(stdout); } while (0)
int main(void)
{
    for (int i = 0; i < W * H; i++) { A[i] = (uint16_t)(i * 2654435761u >> 16); B[i] = (uint16_t)(i * 40503u >> 3); }
    T("memcpy, a screen", 20, memcpy(D, A, sizeof A));
    T("dim_buf as it was, a screen", 10, dim_old(D, A, W * H, 20 + (i & 7)));
    T("tint_row black, a screen", 10, for (int y = 0; y < H; y++) tint_row(D + y * W, A + y * W, 0, W, 6 + (i & 7)));
    T("mix_row, a screen", 10, for (int y = 0; y < H; y++) mix_row(D + y * W, A + y * W, B + y * W, W, 5 + i));
    T("glass_blur, a screen", 4, glass_blur(A, D, 150, 230, 0, H));
    static const struct glass g = { 5, 5, 150, 9, 13, 0, 0 };
    T("glass_pane 288x84 r24", 10, glass_pane(D, A, 16, 60, 288, 84, 24, &g, 255, 0, H));
    T("glass_pane 288x84 r24, faded", 10, glass_pane(D, A, 16, 60, 288, 84, 24, &g, 128, 0, H));
    T("glass_pane 136x136 r28", 10, glass_pane(D, A, 16, 60, 136, 136, 28, &g, 255, 0, H));
    T("glass_shadow 288x84 reach 18", 10, glass_shadow(D, 16, 60, 288, 84, 24, 18, 10, 0, H));
    static const float hh[] = { 120, 200, 260 };             /* the clock of the lock screen */
    for (int k = 0; k < 3; k++) for (int st = 0; st < 2; st++) {
        char n[64]; struct ck_lay l; struct ck_ink q; memset(&q, 0, sizeof q); q.col = 0xFFFF; q.alpha = 255; q.shadow = 5; ck_layout(&l, "12:41", 0, hh[k], 50, W - 40, 20, 92, 1);
        if (st) { q.glass = 1; q.src = A; q.g = (struct glass){ 20, 14, 235, 7, 9, 0, 0 }; }
        snprintf(n, sizeof n, "clock %d px high, %s", (int)hh[k], st ? "glass" : "one colour"); T(n, 4, ck_draw(D, &l, &q));
    }
    static const float sc[] = { .97f, .85f, .62f, .40f };
    for (int k = 0; k < 4; k++) {
        float s = sc[k]; char n[64]; int w = (int)(W * s), h = (int)(H * s);
        snprintf(n, sizeof n, "nearest x%.2f", s); T(n, 6, near_old(D, A, (W - w) / 2, (H - h) / 2, w, h));
        snprintf(n, sizeof n, "layer_blit x%.2f", s); T(n, 6, layer_blit(D, A, 0, 0, W, H, 28, W / 2.f + i * .3f, H / 2.f, s, s, 255, 0, 0, H));
        snprintf(n, sizeof n, "win_page x%.2f", s); T(n, 6, win_page(D, A, (W - W * s) / 2 + i * .3f, (H - H * s) / 2, W * s, H * s, 24, 255));
    }
    printf("(%u)\n", D[1234]);
    return 0;
}
