/* sbar.c - the status bar of the "player" frame (frames[1] rows 0-29).
 *
 * On the HiBy the shell takes its clock/battery bar from the stock player's frame: an opaque
 * black strip with light icons that the shell composes transparently over its own wallpaper
 * (launcher.inc.c compose_statusbar_on / sb_source, hibyshell.c statusbar_tint, has_statusbar).
 * There is no player any more, so compd draws that strip itself, with the same glyphs the shim
 * used for the battery percentage (src/batt_glyphs.h, src/topbar_layout.h). The layout keeps the
 * properties the shell tests: >= 80 % black samples (sb_source) and a bright battery icon inside
 * x 286-318, y 8-22 (has_statusbar). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "batt_glyphs.h"
#include "topbar_layout.h"
#include "sbar.h"

#define W 320
static inline uint16_t mix(uint16_t bg, uint16_t fg, unsigned a)
{
    unsigned r = ((bg >> 11) * (255 - a) + (fg >> 11) * a) / 255, g = (((bg >> 5) & 63) * (255 - a) + ((fg >> 5) & 63) * a) / 255;
    unsigned b = ((bg & 31) * (255 - a) + (fg & 31) * a) / 255;
    return (uint16_t)(r << 11 | g << 5 | b);
}
static int glyph(uint16_t *bar, int x, int g, uint16_t col)
{
    for (int y = 0; y < BG_H && TOPBAR_Y0 + y < 30; y++)
        for (int gx = 0; gx < BG_W[g]; gx++) {
            unsigned a = BG_A[g][y][gx];
            if (a && x + gx >= 0 && x + gx < W) { uint16_t *p = &bar[(TOPBAR_Y0 + y) * W + x + gx]; *p = mix(*p, col, a); }
        }
    return BG_W[g];
}
static void rect(uint16_t *bar, int x0, int y0, int x1, int y1, uint16_t c)
{
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) bar[y * W + x] = c;
}

/* bar: W x 30 RGB565. cap: 0..100 or -1 (unknown: outline only); charging: bolt-like notch */
void sbar_draw(uint16_t *bar, int hh, int mm, int cap, int charging)
{
    memset(bar, 0, W * 30 * 2);
    const uint16_t white = 0xFFFF;
    /* clock "HH:MM" at the left */
    int x = 12;
    x += glyph(bar, x, hh / 10, white); x += glyph(bar, x, hh % 10, white);
    rect(bar, x + 1, 11, x + 3, 13, white); rect(bar, x + 1, 17, x + 3, 19, white); x += 5;
    x += glyph(bar, x, mm / 10, white); glyph(bar, x, mm % 10, white);
    /* battery icon: body 24x13 at TOPBAR_BATT_X, y 8..21, nub on the right */
    int bx = TOPBAR_BATT_X + 2, by = 8, bw = 24, bh = 13;
    uint16_t frame = cap >= 0 && cap <= 15 && !charging ? BG_RED : 0xC618;
    rect(bar, bx, by, bx + bw, by + 1, frame); rect(bar, bx, by + bh - 1, bx + bw, by + bh, frame);
    rect(bar, bx, by, bx + 1, by + bh, frame); rect(bar, bx + bw - 1, by, bx + bw, by + bh, frame);
    rect(bar, bx + bw, by + 4, bx + bw + 2, by + bh - 4, frame);
    if (cap >= 0) {
        int fw = (bw - 4) * (cap > 100 ? 100 : cap) / 100;
        rect(bar, bx + 2, by + 2, bx + 2 + fw, by + bh - 2, charging ? 0x37E6 : white);
        /* percentage right-aligned before the icon, like the shim's sb_fix */
        char t[4]; int n = snprintf(t, sizeof t, "%d", cap > 100 ? 100 : cap);
        int x1 = TOPBAR_PCT_X + TOPBAR_PCT_W, x0 = x1 - n * TOPBAR_DW - BG_W[10];
        for (int i = 0; i <= n; i++) x0 += glyph(bar, x0, i < n ? t[i] - '0' : 10, white);
    }
}
