/* hm_scale.h: HiBy R1 only (HM_MODEL_R1). The shell's logical 320x533 RGB565 screen and the
 * 480x800 panel, scale 1.5 (480 / 320 exactly; 800 / 1.5 = 533.3, so the last panel row repeats
 * logical row 532).
 *
 * Up (logical -> panel), per group of 2 logical pixels / rows -> 3 panel pixels / rows:
 *   a, b  ->  a, avg(a, b), b
 * The middle panel pixel sits exactly on the boundary of a and b (its centre maps to 1.0 in logical
 * space), so the average is the bilinear value there; the outer two map inside a and b. Sharp edges
 * stay sharp on 2 of 3 pixels, nothing is blurred more than half a pixel.
 * Down (panel -> logical): the inverse sampling, panel 3k -> logical 2k, 3k+2 -> 2k+1 (the rows and
 * columns the up-scaler copies verbatim), so up(down(up(x))) == up(x).
 *
 * Shared by the library (hibymod_disp.c) and the shell (hibyshell.c); header-only, no state. */
#ifndef HM_SCALE_H
#define HM_SCALE_H
#include <stdint.h>
#include <string.h>
#include "hm_shared.h"

#if HM_PW * 2 != HM_W * 3
#error "hm_scale.h: only the 1.5 scale (HM_PW = 1.5 * HM_W) is implemented"
#endif

/* average of two RGB565 pixels, per channel, rounded down (no carry between channels) */
static inline uint16_t hm_avg565(uint16_t a, uint16_t b) { return (uint16_t)((a & b) + (((a ^ b) & 0xF7DEu) >> 1)); }
static inline uint32_t hm_avg565x2(uint32_t a, uint32_t b) { return (a & b) + (((a ^ b) & 0xF7DEF7DEu) >> 1); }

/* one logical row (HM_W px) -> one panel row (HM_PW px). 4 logical pixels a b c e -> 6 panel pixels
 * a m b c n e (m = avg(a,b), n = avg(c,e)) with two 32-bit loads and three 32-bit stores: the
 * framebuffer is written in words, not halfwords (rows are 4-byte aligned: 640 and 960 bytes). */
static inline void hm_up_px(uint16_t *d, const uint16_t *s)
{
    const uint32_t *s32 = (const uint32_t *)s;
    uint32_t *d32 = (uint32_t *)d;
    for (int i = 0; i < HM_W / 4; i++, s32 += 2, d32 += 3) {
        uint32_t p = s32[0], q = s32[1];                       /* p = a | b << 16, q = c | e << 16 */
        uint32_t m = hm_avg565x2((p & 0xFFFFu) | (q << 16), (p >> 16) | (q & 0xFFFF0000u));
        d32[0] = (p & 0xFFFFu) | (m << 16);
        d32[1] = (p >> 16) | (q << 16);
        d32[2] = (m >> 16) | (q & 0xFFFF0000u);
    }
}

/* panel row Y of the logical image img (HM_W x HM_H) */
static inline void hm_up_line(uint16_t *d, const uint16_t *img, int Y)
{
    int k = Y / 3, r = Y - 3 * k, y = 2 * k;
    if (y >= HM_H) y = HM_H - 1;
    if (r == 0 || y + 1 >= HM_H) { hm_up_px(d, img + (size_t)y * HM_W); return; }
    if (r == 2) { hm_up_px(d, img + (size_t)(y + 1) * HM_W); return; }
    uint32_t t[HM_W / 2];
    const uint32_t *a = (const uint32_t *)(img + (size_t)y * HM_W), *b = (const uint32_t *)(img + (size_t)(y + 1) * HM_W);
    for (int i = 0; i < HM_W / 2; i++) t[i] = hm_avg565x2(a[i], b[i]);
    hm_up_px(d, (const uint16_t *)t);
}

/* whole logical image -> panel image with a line of dline BYTES */
static inline void hm_up_frame(unsigned char *d, size_t dline, const uint16_t *img)
{
    for (int Y = 0; Y < HM_PH; Y++) hm_up_line((uint16_t *)(d + (size_t)Y * dline), img, Y);
}

/* logical row y of a panel image whose line is sline BYTES */
static inline void hm_down_line(uint16_t *d, const unsigned char *pan, size_t sline, int y)
{
    int Y = (y >> 1) * 3 + ((y & 1) ? 2 : 0);
    if (Y >= HM_PH) Y = HM_PH - 1;
    const uint16_t *s = (const uint16_t *)(pan + (size_t)Y * sline);
    for (int i = 0; i < HM_W; i += 2, s += 3) { d[i] = s[0]; d[i + 1] = s[2]; }
}

static inline void hm_down_frame(uint16_t *d, const unsigned char *pan, size_t sline)
{
    for (int y = 0; y < HM_H; y++) hm_down_line(d + (size_t)y * HM_W, pan, sline, y);
}

/* logical rows [y0, y1) -> the panel rows they reach [*Y0, *Y1): logical 2k feeds panel 3k and
 * 3k+1, logical 2k+1 feeds 3k+1 and 3k+2 */
static inline void hm_rows_up(uint32_t y0, uint32_t y1, uint32_t *Y0, uint32_t *Y1)
{
    *Y0 = y0 * 3 / 2;
    *Y1 = (y1 * 3 + 1) / 2;
    if (*Y1 > HM_PH) *Y1 = HM_PH;
}
#endif
