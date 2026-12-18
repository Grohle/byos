/* scalebench: cost of the R1 x1.5 present vs plain copies (RGB565). Build with -DHM_MODEL_R1 -I src */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "hm_scale.h"
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static volatile uint32_t sink;
int main(int argc, char **argv)
{
    int N = argc > 1 ? atoi(argv[1]) : 200;
    uint16_t *log = malloc(HM_W * HM_H * 2), *logb = malloc(HM_W * HM_H * 2);
    unsigned char *pan = malloc(HM_PW * HM_PH * 2), *pan2 = malloc(HM_PW * HM_PH * 2);
    uint16_t *r3a = malloc(320 * 480 * 2), *r3b = malloc(320 * 480 * 2);
    for (int i = 0; i < HM_W * HM_H; i++) log[i] = (uint16_t)(i * 2654435761u >> 7);
    memset(pan2, 1, HM_PW * HM_PH * 2); memset(r3a, 2, 320 * 480 * 2);
    {   /* correctness: hm_up_px against the plain definition a, avg(a,b), b; down(up(x)) == x */
        uint16_t ref[HM_PW], got[HM_PW]; int bad = 0;
        for (int y = 0; y < HM_H; y++) {
            const uint16_t *s = log + y * HM_W;
            for (int i = 0; i < HM_W; i += 2) { ref[i / 2 * 3] = s[i]; ref[i / 2 * 3 + 1] = hm_avg565(s[i], s[i + 1]); ref[i / 2 * 3 + 2] = s[i + 1]; }
            hm_up_px(got, s); bad += memcmp(ref, got, sizeof ref) != 0;
        }
        hm_up_frame(pan, HM_PW * 2, log); hm_down_frame(logb, pan, HM_PW * 2);
        printf("check: up rows wrong %d, down(up(x)) == x: %s\n", bad, memcmp(log, logb, HM_W * HM_H * 2) ? "NO" : "yes");
    }
    double t;
    t = now(); for (int k = 0; k < N; k++) { memcpy(r3b, r3a, 320 * 480 * 2); sink += r3b[k]; } double c_r3 = (now() - t) / N;
    t = now(); for (int k = 0; k < N; k++) { memcpy(pan, pan2, HM_PW * HM_PH * 2); sink += pan[k]; } double c_nat = (now() - t) / N;
    t = now(); for (int k = 0; k < N; k++) { log[k] ^= 1; hm_up_frame(pan, HM_PW * 2, log); sink += pan[k]; } double c_up = (now() - t) / N;
    t = now(); for (int k = 0; k < N; k++) { hm_down_frame(logb, pan2, HM_PW * 2); sink += logb[k]; } double c_down = (now() - t) / N;
    /* dirty rows: a 40-row logical strip (e.g. a list row or the status bar) */
    t = now(); for (int k = 0; k < N; k++) { uint32_t Y0, Y1; hm_rows_up(200, 240, &Y0, &Y1); for (uint32_t Y = Y0; Y < Y1; Y++) hm_up_line((uint16_t *)(pan + Y * HM_PW * 2), log, (int)Y); sink += pan[k]; } double c_strip = (now() - t) / N;
    t = now(); for (int k = 0; k < N; k++) { memcpy(pan + 300 * HM_PW * 2, pan2 + 300 * HM_PW * 2, 60 * HM_PW * 2); sink += pan[k]; } double c_strip_nat = (now() - t) / N;
    printf("per frame, ms (N=%d)\n", N);
    printf("  R3 II full copy 320x480 (307,200 B)      %.3f\n", c_r3);
    printf("  R1 native full copy 480x800 (768,000 B)  %.3f\n", c_nat);
    printf("  R1 x1.5 up 320x533 -> 480x800            %.3f\n", c_up);
    printf("  R1 x1.5 down 480x800 -> 320x533          %.3f\n", c_down);
    printf("  R1 x1.5 up, 40 logical rows (60 panel)   %.3f\n", c_strip);
    printf("  R1 native copy, 60 panel rows            %.3f\n", c_strip_nat);
    printf("  ratios: up/native %.2f  up/r3 %.2f  native/r3 %.2f\n", c_up / c_nat, c_up / c_r3, c_nat / c_r3);
    return (int)(sink & 0);
}
