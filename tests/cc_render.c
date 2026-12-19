/* cc_render.c - the Control Center panel (src/cc.inc.c cc_render, the real drawing code) on the PC,
 * as PNG: compact and wide Now Playing module, playing / paused / long titles / nothing playing,
 * over the blurred default wallpaper. Does not touch the device.
 *   bash tests/cc_render.sh  ->  out/sims/cc/ (or $CC_OUT) */
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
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
/* blur grid of the Control Centre background (hibyshell.c, follows H since the R1 port) */
#define CB_N (H / 8)
#define CB_ROWS ((((2 * H - 1) * 16 - 128) >> 8) + 2)
#define HM_FRAME_BYTES (W * H * 2)
#define HM_SB_H 30                                /* status bar rows (src/hm_shared.h, R3 II) */
#define ASSETS "shell"
#define NP_COVER 160
struct sprite { int w, h; uint16_t *rgb; uint8_t *a; };
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void lg(const char *f, ...) { (void)f; }
static inline uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }
static inline uint16_t dim565(uint16_t p, int k) { unsigned r = (p >> 11) * k >> 5, g = ((p >> 5) & 63) * k >> 5, b = (p & 31) * k >> 5; return (uint16_t)(r << 11 | g << 5 | b); }
static uint16_t fb0[W * H], fb1[W * H], *fr0 = fb0, *fr1 = fb1;
#include "i18n.inc.c"
#include "text.inc.c"
#include "cc_render_extract.inc"          /* fill_rrect, fill_circle, blit, blit_scaled, load_sprite, npx_blit_cover (as is) */
/* what cc_render needs from the rest of the shell */
struct np_info { int source, playing, stopped; char path[400]; char title[160], artist[128], album[128]; int duration_ms, position_ms, rate, bits, channels; uint32_t track_id; };
static struct np_info sim_ni; static uint16_t sim_cov[NP_COVER * NP_COVER]; static int sim_cok;
static void npx_snapshot(struct np_info *o, uint16_t *cov, int *cov_ok) { *o = sim_ni; if (cov) memcpy(cov, sim_cov, sizeof sim_cov); if (cov_ok) *cov_ok = sim_cok; }
static struct { struct sprite icon[3]; } apps[1];
static int app_by_id(const char *id) { (void)id; return -1; }
static int has_statusbar(const uint16_t *img) { (void)img; return 0; }
static void sbl_note(void (*fn)(uint16_t *), const uint16_t *d) { (void)fn; (void)d; }   /* live status bar (hibyshell.c) */
enum { PW_SAVE, PW_NORMAL, PW_PERF };
static int pw_mode = PW_NORMAL, pw_nocharge;
static int au_filt_cur;
static int ps_v[64];
static int sim_bl = 62;
#define BL_PATH "bl"
static int sysfs_get(const char *p, int d) { (void)p; (void)d; return sim_bl; }
static int hs_ini_get(const char *k, int *v) { (void)k; *v = 1; return 0; }
static int air_wifi_now(void) { return 1; }
static int cc_air_state(void) { return 0; }
static void cc_noise_tile(uint16_t *d, int x, int y);
#include "cc_render_cc.inc"               /* cc.inc.c from the top to cc_render, + cc_sun, cc_slider_paint */
static void cc_noise_tile(uint16_t *d, int x, int y)      /* (ccair.inc.c draws the headphones' mode figure) */
{
    cc_rrect(d, x, y, CC_T, CC_T, CC_T / 2.f, rgb(255, 255, 255), 26);
    const struct sprite *s = cc_icon("buds"); if (s && s->w) blit(d, s, x + (CC_T - s->w) / 2, y + (CC_T - s->h) / 2, 32, 150);
}
static void cc_bt_module(uint16_t *d, int x, int y, int w, int h, int pressed)   /* ccbt.inc.c, Bluetooth on, nothing connected */
{
    cc_rrect(d, x, y, w, h, 22, rgb(255, 255, 255), pressed == 1 ? 80 : 46);
    int cr = 22, cx = x + 10 + cr, cy = y + h / 2;
    cc_rrect(d, cx - cr, cy - cr, 2 * cr, 2 * cr, (float)cr, rgb(10, 132, 255), 255);
    const struct sprite *g = cc_icon("bt"); if (g && g->w) blit(d, g, cx - g->w / 2, cy - g->h / 2, 32, 255);
    int tx = cx + cr + 10, tw = x + w - 10 - tx;
    draw_text(d, tx, cy - 3, tr("Bluetooth"), 13, 0xFFFF, tw, 0, H);
    draw_text(d, tx, cy + 14, tr("Activado"), 11, rgb(200, 200, 206), tw, 0, H);
}

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
static const char *outdir(void) { return getenv("CC_OUT") ? getenv("CC_OUT") : "out/sims/cc"; }
static void save(const uint16_t *f, const char *name)
{
    static unsigned char px[W * H * 3];
    for (int i = 0; i < W * H; i++) { uint16_t p = f[i]; px[i * 3] = (unsigned char)((p >> 11) * 255 / 31); px[i * 3 + 1] = (unsigned char)(((p >> 5) & 63) * 255 / 63); px[i * 3 + 2] = (unsigned char)((p & 31) * 255 / 31); }
    char p[300]; snprintf(p, sizeof p, "%s/%s.png", outdir(), name);
    stbi_write_png(p, W, H, 3, px, W * 3);
}
static void fake_cover(uint16_t *c, int k)
{
    static const int pal[][6] = { { 236, 226, 205, 60, 60, 70 }, { 30, 60, 120, 240, 170, 60 }, { 150, 30, 40, 250, 220, 200 } };
    const int *q = pal[k % 3];
    for (int y = 0; y < 128; y++) for (int x = 0; x < 128; x++) {
        float t = (x + y) / 254.f, s = sinf(x * .09f + k) * cosf(y * .07f);
        int r = (int)(q[0] + (q[3] - q[0]) * t * .6f + 40 * s), g = (int)(q[1] + (q[4] - q[1]) * t * .6f + 40 * s), b = (int)(q[2] + (q[5] - q[2]) * t * .6f + 40 * s);
        if (abs(x - 64) < 34 && abs(y - 72) < 3) { r = q[3]; g = q[4]; b = q[5]; }
        r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
        c[y * 128 + x] = rgb(r, g, b);
    }
}
static uint16_t wall[W * H], blur[W * H], panel[W * H];
static void status_bar(uint16_t *d)
{
    draw_text(d, 14, 21, "12:41", 15, 0xFFFF, 80, 0, H);
    draw_text(d, W - 52, 21, "86%", 14, 0xFFFF, 60, 0, H);
    fill_rrect(d, W - 22, 10, 16, 9, 2, 0xFFFF, 255); fill_rrect(d, W - 21, 11, 14, 7, 1.5f, rgb(30, 30, 34), 255); fill_rrect(d, W - 20, 12, 10, 5, 1, 0xFFFF, 255);
}
static void shot(const char *name, int wide, int pressed)
{
    cc_np_wide = wide;
    double t0 = now_ms(); cc_render(panel, blur, pressed); double dt = now_ms() - t0;
    status_bar(panel);
    save(panel, name);
    printf("%-28s cc_render %.2f ms (PC)\n", name, dt);
}
int main(int argc, char **argv)
{
    (void)argc;
    if (!text_init()) { printf("no font\n"); return 2; }
    mkdir("out/sims", 0755); mkdir(outdir(), 0755);
    FILE *f = fopen(argv[1] ? argv[1] : "out/sd/ByOS/payload/shell/wall.raw", "rb");
    if (!f || fread(wall, 2, W * H, f) != W * H) { printf("no wall.raw\n"); return 2; }
    fclose(f);
    for (int i = 0; cc_ic_name[i]; i++) { char n[32]; snprintf(n, sizeof n, "cc_%s", cc_ic_name[i]); load_sprite(n, &cc_ic[i]); }
    cc_blur(wall, blur);
    /* default controls */
    fake_cover(sim_cov, 1); sim_cok = 1;
    sim_ni = (struct np_info){ .source = 1, .playing = 1, .duration_ms = 412000, .position_ms = 151000, .rate = 96000, .bits = 24, .channels = 2, .track_id = 3 };
    snprintf(sim_ni.title, 160, "So What"); snprintf(sim_ni.artist, 128, "Miles Davis"); snprintf(sim_ni.album, 128, "Kind of Blue");
    snprintf(sim_ni.path, 400, "/usr/data/mnt/sd_0/Miles Davis/Kind of Blue/01 So What.flac");
    for (int l = 0; l < 2; l++) {
        ui_lang = l ? LANG_EN : LANG_ES; const char *lc = l ? "en" : "es"; char n[64];
        snprintf(n, sizeof n, "%s_01_compacto", lc); shot(n, 0, -1);
        snprintf(n, sizeof n, "%s_02_ancho", lc); shot(n, 1, -1);
        struct np_info keep = sim_ni;
        sim_ni.playing = 0; sim_ni.position_ms = 23000; sim_ni.rate = 44100; sim_ni.bits = 16;
        snprintf(sim_ni.title, 160, "Prelude No. 1 in C Major, BWV 846 (Well-Tempered Clavier)"); snprintf(sim_ni.artist, 128, "Kimiko Ishizaka");
        snprintf(sim_ni.path, 400, "/usr/data/mnt/sd_0/Bach/WTC/01.mp3"); fake_cover(sim_cov, 0);
        snprintf(n, sizeof n, "%s_03_ancho_pausa", lc); shot(n, 1, -1);
        cc_np_pressed = 1; snprintf(n, sizeof n, "%s_04_ancho_pulsado", lc); shot(n, 1, -1); cc_np_pressed = 0;
        sim_ni.source = 0; sim_cok = 0;
        snprintf(n, sizeof n, "%s_05_ancho_sin_musica", lc); shot(n, 1, -1);
        sim_ni = keep; sim_cok = 1; fake_cover(sim_cov, 1);
        /* every optional control on: the 12 cells in the rows */
        int sv[CT_N], sn = cc_ntiles; memcpy(sv, cc_tiles, sizeof sv);
        static const int all[] = { CT_AIRPLANE, CT_NOISE, CT_BT, CT_WIRELESS, CT_NOCHARGE, CT_POWER, CT_DAC, CT_FILTER, CT_GAIN, CT_EQ, CT_SETTINGS };
        cc_ntiles = 0; for (unsigned i = 0; i < sizeof all / sizeof *all; i++) cc_tiles[cc_ntiles++] = all[i];
        printf("12 cells fit: compact %d, wide %d\n", cc_layout_fits(cc_tiles, cc_ntiles, 0), cc_layout_fits(cc_tiles, cc_ntiles, 1));
        snprintf(n, sizeof n, "%s_06_ancho_lleno", lc); shot(n, 1, -1);
        snprintf(n, sizeof n, "%s_07_compacto_lleno", lc); shot(n, 0, -1);
        cc_ntiles = sn; memcpy(cc_tiles, sv, sizeof sv);
    }
    return 0;
}
