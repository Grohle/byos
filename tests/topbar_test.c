/* topbar_test.c - the R3 II's status bar at every charge, with the theme's own pictures (theme/topbar.py), as HiBy
 * composes it: the outline (normal, low, charging) and the white fill cut to 27 px x the charge from the left.
 *  - topbar_battery (src/topbar_batt.h) sees it at 0-100 %, on black and over a picture; and does not see it in a page
 *    without it, with only the fill, or with something else there;
 *  - the display library writes the "NN%" next to it at every charge (sb_fix of src/hibymod_disp.c), red with the low
 *    battery's outline, and nothing in a page without the bar.
 * argv[1]: the folder of the pictures. */
#include "../src/hibymod_disp.c"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "stb_image.h"
#define TW 320
#define TH 480
static uint16_t img[TW * TH]; static int bad;
static struct pic { unsigned char *p; int w, h; } bg[3], fill;
static const char *const names[] = { "battery_bg", "battery_low_bg", "battery_charge_bg" };
static uint16_t mix(uint16_t d, const unsigned char *s)
{
    unsigned a = s[3], n = 255 - a; return (uint16_t)(((d >> 11) * n + (s[0] >> 3) * a) / 255 << 11 | (((d >> 5 & 63) * n + (s[1] >> 2) * a) / 255) << 5 | ((d & 31) * n + (s[2] >> 3) * a) / 255);
}
static void put(const struct pic *q, int w)
{
    for (int y = 0; y < q->h; y++) for (int x = 0; x < w && x < q->w; x++) { uint16_t *d = &img[(TOPBAR_Y0 + y) * TW + TOPBAR_BATT_X + x]; *d = mix(*d, q->p + (y * q->w + x) * 4); }
}
static void back(int k)      /* 0 black, 1 a dark picture, 2 a light one, 3 stripes */
{
    for (int y = 0; y < TH; y++) for (int x = 0; x < TW; x++) {
        int v = k == 1 ? 40 + (x * 7 + y * 13) % 50 : k == 2 ? 215 + (x + y) % 30 : k == 3 ? (y / 3 & 1 ? 90 : 20) : 0;
        img[y * TW + x] = (uint16_t)(v >> 3 << 11 | v >> 2 << 5 | v >> 3);
    }
}
static void level(int v) { sb_t = np_now() - 1; sb_cap = v; }      /* as if the library had just read it */
static void ck(int ok, const char *what, int a, int b) { if (!ok) { bad++; printf("FAIL %s (%s, %d %%)\n", what, a >= 0 ? names[a] : "-", b); } }
int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    char p[600]; int n, seen = 0;
    for (int i = 0; i < 4; i++) {
        snprintf(p, sizeof p, "%s/%s.png", argv[1], i < 3 ? names[i] : "battery"); struct pic *q = i < 3 ? &bg[i] : &fill;
        q->p = stbi_load(p, &q->w, &q->h, &n, 4); if (!q->p) { printf("FAIL %s is missing\n", p); return 1; }
    }
    fline = TW * 2;
    for (int k = 0; k < 3; k++) for (int b = 0; b < 3; b++) for (int lv = 0; lv <= 100; lv++) {
        back(k); put(&bg[b], 99); int w = fill.w * lv / 100; put(&fill, w ? w : 1);
        if (k < 2) { ck(topbar_battery(img, TW), "the outline is not seen", b, lv); seen++; }
        if (k) continue;
        level(lv); sb_fix((unsigned char *)img);
        int white = 0, red = 0;
        for (int y = TOPBAR_Y0; y < TOPBAR_Y1; y++) for (int x = TOPBAR_PCT_X; x < TOPBAR_PCT_X + TOPBAR_PCT_W; x++) {
            uint16_t v = img[y * TW + x]; int r = v >> 11, g = v >> 5 & 63; white += r > 24 && g > 48; red += r > 24 && g < 30;
        }
        ck(white + red > 20, "the figures of the charge are missing", b, lv);
        ck(b == 1 ? red > 20 && !white : !red, "the figures have the wrong colour", b, lv);
    }
    /* pages without it */
    for (int k = 0; k < 4; k++) { back(k); ck(!topbar_battery(img, TW), "a battery is seen in a page without it", -1, k); if (k != 2) { level(50); uint16_t was[TW * 30]; memcpy(was, img, sizeof was); sb_fix((unsigned char *)img); ck(!memcmp(was, img, sizeof was), "figures in a page without the bar", -1, k); } }
    back(0); put(&fill, 27); ck(!topbar_battery(img, TW), "the fill alone is taken for the outline", -1, 100);
    back(0); for (int x = 200; x < 320; x++) img[9 * TW + x] = 0xFFFF; ck(!topbar_battery(img, TW), "a line is taken for the outline", -1, 0);
    back(0); for (int y = 0; y < 30; y++) for (int x = 270; x < 320; x++) img[y * TW + x] = 0x8410; ck(!topbar_battery(img, TW), "a grey box is taken for the outline", -1, 0);
    printf(bad ? "%d failures\n" : "ok: %d batteries seen, the figures of the charge at every level\n", bad ? bad : seen);
    return bad != 0;
}
