/* wavify_render.c - mock-ups of the Spotify app (src/wavify.inc.c drawing, the shell's own fill_rrect,
 * fill_circle, text and QR code) as 320x480 PNGs, plus the home screen icon. Does not touch the device.
 *   bash tests/wavify_render.sh  ->  out/sims/wavify/ (or $SP_OUT) */
#define _GNU_SOURCE
#include <ctype.h>
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define W 320
#define H 480
/* layouts that follow the screen height (hibyshell.c, since the R1 port); at H = 480 both are y */
#define YB(y) ((y) + (H - 480))
#define YM(y) ((y) + (H - 480) / 2)
struct sprite { int w, h; uint16_t *rgb; uint8_t *a; };
static void lg(const char *f, ...) { (void)f; }
static inline uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }
static inline uint16_t dim565(uint16_t p, int k) { unsigned r = (p >> 11) * k >> 5, g = ((p >> 5) & 63) * k >> 5, b = (p & 31) * k >> 5; return (uint16_t)(r << 11 | g << 5 | b); }
#include "i18n.inc.c"
#include "text.inc.c"
#include "qr.inc.c"
#include "sp_render_extract.inc"          /* fill_rrect, fill_circle, blit, load_sprite (as is) */
#define SP_RENDER_ONLY 1
#include "wavify.inc.c"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
static const char *outdir(void) { return getenv("SP_OUT") ? getenv("SP_OUT") : "out/sims/wavify"; }
static void save(const uint16_t *f, const char *name, int w, int h)
{
    unsigned char *px = malloc((size_t)w * h * 3);
    for (int i = 0; i < w * h; i++) { uint16_t p = f[i]; px[i * 3] = (unsigned char)((p >> 11) * 255 / 31); px[i * 3 + 1] = (unsigned char)(((p >> 5) & 63) * 255 / 63); px[i * 3 + 2] = (unsigned char)((p & 31) * 255 / 31); }
    char p[300]; snprintf(p, sizeof p, "%s/%s.png", outdir(), name);
    stbi_write_png(p, w, h, 3, px, w * 3); free(px);
}
static uint16_t covers[8][128 * 128];
static const int pal[8][6] = { { 236, 226, 205, 60, 60, 70 }, { 30, 60, 120, 240, 170, 60 }, { 150, 30, 40, 250, 220, 200 }, { 20, 90, 70, 200, 230, 120 },
                               { 90, 40, 140, 250, 120, 180 }, { 40, 40, 44, 230, 90, 40 }, { 200, 120, 40, 60, 30, 20 }, { 10, 40, 90, 120, 200, 255 } };
static void fake_cover(uint16_t *c, int k)
{
    const int *q = pal[k % 8];
    for (int y = 0; y < 128; y++) for (int x = 0; x < 128; x++) {
        float t = (x + y) / 254.f, s = (k & 1) ? sinf(x * .09f + k) * cosf(y * .07f) : ((x / 16 + y / 16) & 1) * .25f;
        int r = (int)(q[0] + (q[3] - q[0]) * t * .6f + 40 * s), g = (int)(q[1] + (q[4] - q[1]) * t * .6f + 40 * s), b = (int)(q[2] + (q[5] - q[2]) * t * .6f + 40 * s);
        if ((k % 3) == 0 && abs(x - 64) < 30 && abs(y - 70) < 4) { r = q[3]; g = q[4]; b = q[5]; }
        r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
        c[y * 128 + x] = rgb(r, g, b);
    }
}
static const uint16_t *cover_of(int id) { return id >= 0 && id < 8 ? covers[id] : 0; }
static uint16_t fr[W * H];
/* status bar like ByOS's on a light app (dark glyphs) or a dark one */
static void sbar(uint16_t *d, int dark)
{
    uint16_t bg = dark ? d[40 * W + 5] : rgb(255, 255, 255), ink = dark ? 0xFFFF : 0;
    for (int i = 0; i < 30 * W; i++) d[i] = bg;
    draw_text(d, 14, 21, "12:41", 15, ink, 80, 0, H);
    draw_text(d, W - 56, 21, "86%", 14, ink, 60, 0, H);
    fill_rrect(d, W - 24, 10, 18, 10, 2.5f, ink, 255); fill_rrect(d, W - 23, 11, 16, 8, 2, bg, 255); fill_rrect(d, W - 22, 12, 12, 6, 1, ink, 255);
}
int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (!text_init()) { printf("no font\n"); return 2; }
    mkdir("out", 0755); mkdir("out/sims", 0755); mkdir(outdir(), 0755);
    for (int i = 0; i < 8; i++) fake_cover(covers[i], i);
    sp_cover = cover_of;
    static const struct sp_list ls[] = {
        { "Canciones que te gustan", "Tú", 1284, -1, 1 }, { "Jazz para estudiar", "Tú", 86, 1, 0 }, { "Discover Weekly", "Spotify", 30, 7, 0 },
        { "Indie en español", "Tú", 142, 4, 0 }, { "Clásica para concentrarse", "Spotify", 120, 0, 0 }, { "Road trip 2026", "Ana", 58, 6, 0 },
    };
    static const struct sp_track tr_[] = {
        { "So What", "Miles Davis", "Kind of Blue", 562000, 1, 1 }, { "Blue in Green", "Miles Davis", "Kind of Blue", 337000, 1, 1 },
        { "Take Five", "The Dave Brubeck Quartet", "Time Out", 324000, 1, 3 }, { "Naima", "John Coltrane", "Giant Steps", 261000, 0, 5 },
        { "Peace Piece", "Bill Evans", "Everybody Digs Bill Evans", 402000, 1, 2 }, { "Moanin'", "Art Blakey & The Jazz Messengers", "Moanin'", 575000, 0, 6 },
        { "Autumn Leaves", "Cannonball Adderley", "Somethin' Else", 660000, 1, 4 },
    };
    for (int l = 0; l < 2; l++) {
        ui_lang = l ? LANG_EN : LANG_ES; const char *lc = l ? "en" : "es"; char n[64];
        memset(fr, 0, sizeof fr); sp_draw_connect(fr, "HiBy R3 II"); sbar(fr, 0); snprintf(n, sizeof n, "%s_01_connect_listo", lc); save(fr, n, W, H);
        memset(fr, 0, sizeof fr); sp_draw_playing(fr, &tr_[0], 151000, 1, l ? "Alberto’s iPhone" : "iPhone de Alberto", 0x1E3C78); sbar(fr, 1); snprintf(n, sizeof n, "%s_02_sonando_en_hiby", lc); save(fr, n, W, H);
        memset(fr, 0, sizeof fr); sp_draw_lists(fr, ls, 6); sbar(fr, 0); snprintf(n, sizeof n, "%s_03_tus_listas", lc); save(fr, n, W, H);
        memset(fr, 0, sizeof fr); sp_draw_list(fr, &ls[1], tr_, 7); sbar(fr, 0); snprintf(n, sizeof n, "%s_04_lista_importar", lc); save(fr, n, W, H);
        memset(fr, 0, sizeof fr); sp_draw_list(fr, &ls[1], tr_, 7); sbar(fr, 0); sp_draw_imported(fr, ls[1].name, 71, 86); snprintf(n, sizeof n, "%s_05_importada", lc); save(fr, n, W, H);
        memset(fr, 0, sizeof fr); sp_draw_lists(fr, ls, 6); sbar(fr, 0);
        sp_draw_link(fr, "https://byos.link/s?h=7Q4K2M&p=482913", "482913", 1); snprintf(n, sizeof n, "%s_06_conectar_qr", lc); save(fr, n, W, H);
        memset(fr, 0, sizeof fr); sp_draw_noclient(fr); sbar(fr, 0); snprintf(n, sizeof n, "%s_07_sin_client_id", lc); save(fr, n, W, H);
    }
    /* the home icon on the real default wallpaper (shell/icons/wavify_64.ov, from theme/launcher_icons.js) */
    {
        static uint16_t wall[W * H]; FILE *f = fopen("out/sd/ByOS/payload/shell/wall.raw", "rb");
        if (f && fread(wall, 2, W * H, f) == W * H) {
            struct sprite s = { 0 };
            if (load_sprite("wavify_64", &s)) {
                for (int i = 0; i < W * H; i++) fr[i] = wall[i];
                blit(fr, &s, 128, 150, 32, 255);
                const char *lbl = "Wavify"; draw_text(fr, 160 - tw_n(lbl, 12, -1) / 2, 230, lbl, 12, 0xFFFF, 100, 0, H);
                static uint16_t crop[160 * 120]; for (int y = 0; y < 120; y++) for (int x = 0; x < 160; x++) crop[y * 160 + x] = fr[(130 + y) * W + 80 + x];
                static uint16_t big[480 * 360]; for (int y = 0; y < 360; y++) for (int x = 0; x < 480; x++) big[y * 480 + x] = crop[(y / 3) * 160 + x / 3];
                save(big, "00_icono_inicio_3x", 480, 360);
            } else printf("no wavify_64.ov\n");
        } else printf("no wall.raw (icon shot skipped)\n");
        if (f) fclose(f);
    }
    printf("OK: wavify mock-ups in %s\n", outdir());
    return 0;
}
