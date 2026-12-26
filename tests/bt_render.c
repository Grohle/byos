/* bt_render.c - Ajustes > Bluetooth de src/wireless.inc.c en el PC, como PNG de 320x480: el
 * codigo real de modelo y dibujo de las paginas (wl_build + wl_render, extraidos por
 * tests/bt_render.sh), con un estado de ejemplo (unos auriculares conectados por LDAC).
 * Falla (exit 1) si algun texto de la interfaz se corta.
 *   bash tests/bt_render.sh  ->  out/bt_render/<lang>_<pantalla>.png (o $BT_OUT) */
#define _GNU_SOURCE
#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#define W 320
#define H 480
#define HM_SB_H 30
struct sprite { int w, h; uint16_t *rgb; uint8_t *a; };
static inline uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }
static uint16_t fr0[W * H], status[W * H], *fr1 = status;
static double toast_until;
static void draw_toast(uint16_t *d) { (void)d; }
static void present(void) {}
static double now_ms(void) { return 100000; }              /* fijo: los indicadores no se mueven */
static double ease_out(double t) { return 1 - (1 - t) * (1 - t) * (1 - t); }
#include "motion.inc.c"
#include "i18n.inc.c"
#include "text.inc.c"
static int ncut; static const char *cur_lang = "", *cur_screen = "";
static int draw_text_chk(uint16_t *d, int x, int base, const char *s, int size, uint16_t col, int maxw, int y0, int y1)
{
    if (maxw > 0 && s && tw_n(s, size, -1) > maxw && base > 94 && base < H) { ncut++; printf("CUT [%s %s] \"%s\" (%d px in %d)\n", cur_lang, cur_screen, s, tw_n(s, size, -1), maxw); }
    return draw_text(d, x, base, s, size, col, maxw, y0, y1);
}
#define draw_text draw_text_chk
#include "wireless_parse.inc.c"
#include "bt_render_extract.inc"
#undef draw_text

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
static const char *outdir(void) { return getenv("BT_OUT") ? getenv("BT_OUT") : "out/bt_render"; }
static void save(const char *name)
{
    static unsigned char px[W * H * 3];
    for (int i = 0; i < W * H; i++) { uint16_t p = fr0[i]; px[i * 3] = (unsigned char)((p >> 11) * 255 / 31); px[i * 3 + 1] = (unsigned char)(((p >> 5) & 63) * 255 / 63); px[i * 3 + 2] = (unsigned char)((p & 31) * 255 / 31); }
    char p[300]; snprintf(p, sizeof p, "%s/%s_%s.png", outdir(), cur_lang, name);
    stbi_write_png(p, W, H, 3, px, W * 3);
}
static void fake_status(void)
{
    memset(status, 0, sizeof status);
    draw_text(status, 12, 21, "12:41", 16, 0xFFFF, 0, 0, 30);
    fill_rrect(status, 274, 9, 26, 13, 3, 0xFFFF, 255); fill_rrect(status, 276, 11, 22, 9, 2, 0, 255); fill_rrect(status, 277, 12, 16, 7, 1, 0xFFFF, 255);
    fill_rrect(status, 300, 13, 2, 5, 1, 0xFFFF, 255);
    draw_text(status, 232, 21, "76%", 15, 0xFFFF, 0, 0, 30);
}
static void dev(int i, const char *addr, const char *name, int paired, int connected, int audio, int rssi)
{
    struct wl_dev *d = &wv.devs[i]; memset(d, 0, sizeof *d);
    snprintf(d->addr, sizeof d->addr, "%s", addr); snprintf(d->name, sizeof d->name, "%s", name);
    snprintf(d->path, sizeof d->path, "/org/bluez/hci0/dev_%s", addr);
    for (char *p = d->path + 20; *p; p++) if (*p == ':') *p = '_';
    d->paired = paired; d->trusted = paired; d->connected = connected; d->audio = audio;
    if (rssi) { d->rssi = rssi; d->has_rssi = 1; }
    d->cls = audio ? 0x240404 : 0x5a020c;
    snprintf(d->icon, sizeof d->icon, "%s", audio ? "audio-headphones" : "phone");
}
static void state(int lib12)
{
    memset(&wv, 0, sizeof wv);
    wv.gen = 1; wv.wset = 1; wv.bset = 1;
    wv.ad.found = 1; wv.ad.powered = 1; snprintf(wv.ad.alias, sizeof wv.ad.alias, "HiBy R3II");
    dev(0, "00:1B:66:12:34:56", "Black Pearls", 1, 1, 1, -48);
    dev(1, "A0:B1:C2:D3:E4:F5", "WH-1000XM4", 1, 0, 1, 0);
    dev(2, "11:22:33:44:55:66", "JBL Flip 6", 0, 0, 1, -71);
    dev(3, "66:55:44:33:22:11", "Galaxy S23", 0, 0, 0, -80);
    wv.ndevs = 4;
    wv.hs_ok = 1;
    wv.btcodec = lib12 ? 2 : -1; wv.btvolsync = lib12 ? 1 : -1;
    snprintf(wv.acodec, sizeof wv.acodec, "LDAC"); snprintf(wv.acodec_dev, sizeof wv.acodec_dev, "00:1B:66:12:34:56");
}
/* pinta la pagina kind; at_end: desplazada hasta abajo */
static struct wpage pg;
static void shot(const char *name, int kind, const char *param, const char *back, int at_end)
{
    cur_screen = name;
    memset(&pg, 0, sizeof pg);
    wl_build(&pg, kind, param); pg.back = back;
    float maxs = wl_content_h(&pg) - (H - WL_TOP); if (maxs < 0) maxs = 0;
    wl_scroll = at_end ? maxs : 0;
    memset(fr0, 0, sizeof fr0); memset(sw_a, 0, sizeof sw_a);      /* a page never seen: its knobs are where they go */
    wl_render(fr0, &pg, -1);
    save(name);
}

int main(void)
{
    (void)ui_lang_sys; (void)kb_cfg_height; (void)kb_cfg_numrow; (void)kb_cfg_layout; (void)kb_cfg_layouts;
    if (!text_init()) { printf("no font\n"); return 2; }
    mkdir(outdir(), 0755);
    fake_status();
    int nl = getenv("BT_ALL") ? LANG_N : 2;
    for (int li = 0; li < nl; li++) {
        static const char *const l2[] = { "es", "en" };
        cur_lang = nl == 2 ? l2[li] : LANG_CODES[li]; ui_lang = lang_from_code(cur_lang);
        state(1);
        shot("00_bluetooth", P_BT, 0, "Ajustes", 0);
        shot("01_bluetooth_audio", P_BT, 0, "Ajustes", 1);
        shot("02_codec", P_CODEC, 0, "Bluetooth", 0);
        shot("03_codec_fin", P_CODEC, 0, "Bluetooth", 1);
        wv.btcodec = 0; shot("04_codec_ldac_calidad", P_CODEC, 0, "Bluetooth", 0);
        wv.btcodec = 8; shot("05_codec_aac", P_CODEC, 0, "Bluetooth", 1);
        wv.btcodec = 2;
        shot("06_auriculares", P_DEV, "00:1B:66:12:34:56", "Bluetooth", 0);
        shot("07_auriculares_fin", P_DEV, "00:1B:66:12:34:56", "Bluetooth", 1);
        shot("08_no_conectados", P_DEV, "A0:B1:C2:D3:E4:F5", "Bluetooth", 0);
        state(0);
        shot("09_libreria_antigua", P_BT, 0, "Ajustes", 1);
        state(1); wv.ad.powered = 0; wv.bset = 0;
        shot("10_bluetooth_apagado", P_BT, 0, "Ajustes", 0);
    }
    /* las ayudas de pie de seccion se copian en wsec.foot: ninguna puede no caber (en ningun idioma) */
    struct wsec probe;
    for (unsigned i = 0; i < sizeof WTR / sizeof WTR[0]; i++) {
        if (strncmp(WTR[i][0], "WL_", 3)) continue;
        for (int l = 0; l < LANG_N; l++)
            if (strlen(WTR[i][1 + l]) >= sizeof probe.foot) { ncut++; printf("CUT [%s foot] %s: %zu bytes >= %zu\n", LANG_CODES[l], WTR[i][0], strlen(WTR[i][1 + l]), sizeof probe.foot); }
    }
    printf("%d textos cortados\n", ncut);
    return ncut != 0;
}
