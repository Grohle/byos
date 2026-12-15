/* dialogs_render.c - HiBy's dialogs and the ByOS sheets that replace them (src/dlgpop.inc.c), on
 * the PC, as PNG. For each dialog: a stock frame drawn from its .dlg layout (geometry and colours
 * of /usr/resource/layout/theme3/dialog/<name>.dlg, HiBy's Spanish texts, the firmware font), then the
 * ByOS sheet over the screen that was showing (texts HiBy builds at run time are lifted from the
 * stock frame, as on the device). Checks:
 *   - detection: each dialog's signature matches its own stock frame and no other one, and never
 *     a plain ByOS or HiBy screen;
 *   - the vlog flow: the dialog file in the library's log + its frame -> needed; the same file
 *     with a plain frame -> not needed;
 *   - a button taps HiBy's button at the right place;
 *   - 13 languages: no button label or title cut.
 *   bash tests/dialogs_render.sh  ->  out/dialogs_render/ (or $DLG_OUT) */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define W 320
#define H 480
struct sprite { int w, h; uint16_t *rgb; uint8_t *a; };
#include <sys/mman.h>
#include <pthread.h>
static double fake_t = 100000;
static double now_ms(void) { return fake_t; }
static void msleep(int ms) { fake_t += ms; }
static void lg(const char *f, ...) { va_list a; va_start(a, f); if (getenv("DLG_LOG")) { vprintf(f, a); printf("\n"); } va_end(a); }
static inline uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }
static inline uint16_t mix565(uint16_t c, uint16_t d, unsigned a)
{
    unsigned na = 255 - a;
    return (uint16_t)((((c >> 11) * a + (d >> 11) * na) / 255) << 11 | (((((c >> 5) & 63) * a + ((d >> 5) & 63) * na) / 255) << 5) | (((c & 31) * a + (d & 31) * na) / 255));
}
static inline int lum(uint16_t p) { return ((p >> 11) * 8 * 3 + ((p >> 5) & 63) * 4 * 6 + (p & 31) * 8) / 10; }
static inline uint16_t dim565(uint16_t p, int k)
{
    uint32_t x = ((uint32_t)p | (uint32_t)p << 16) & 0x07E0F81Fu;
    x = (x * (uint32_t)k >> 5) & 0x07E0F81Fu;
    return (uint16_t)(x | x >> 16);
}
static void dim_buf(uint16_t *dst, const uint16_t *src, int n, int k)
{
    if (k >= 32) { if (dst != src) memcpy(dst, src, (size_t)n * 2); return; }
    if (k <= 0) { memset(dst, 0, (size_t)n * 2); return; }
    for (int i = 0; i < n; i++) dst[i] = dim565(src[i], k);
}
#include "hm_shared.h"
static struct hm_state st_mem, *st = &st_mem;
static uint16_t fb1[W * H], *fr1 = fb1, scr[W * H], bg[W * H];
static void drop_pages(void *p, size_t n) { memset(p, 0, n); }
static int launcher_on, sp_on;
static int pwr_down; static double pwr_t0;
static void pwr_poll(void) {}
static int fake_batt = 14;
static int sysfs_get(const char *p, int def) { return strstr(p, "capacity") ? fake_batt : def; }
static int tap_x, tap_y, ntaps; static char last_cmd;
static void inj_tap(int x, int y) { tap_x = x; tap_y = y; ntaps++; }
static void cmd(char c) { last_cmd = c; }
#include "i18n.inc.c"
#include "text.inc.c"
#include "dialogs_render_extract.inc"     /* fill_rrect, draw_wrapped, is_hiby_modal... (from the shell, as is) */
#include "dlgpop.inc.c"

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
static const char *outdir(void) { return getenv("DLG_OUT") ? getenv("DLG_OUT") : "out/dialogs_render"; }
static int nfail;
static void save(const uint16_t *src, const char *name)
{
    static unsigned char px[W * H * 3];
    for (int i = 0; i < W * H; i++) { uint16_t p = src[i]; px[i * 3] = (unsigned char)((p >> 11) * 255 / 31); px[i * 3 + 1] = (unsigned char)(((p >> 5) & 63) * 255 / 63); px[i * 3 + 2] = (unsigned char)((p & 31) * 255 / 31); }
    char p[300]; snprintf(p, sizeof p, "%s/%s.png", outdir(), name);
    stbi_write_png(p, W, H, 3, px, W * 3);
}
static int load_png(const char *f, uint16_t *d)
{
    int w, h, n; unsigned char *p = stbi_load(f, &w, &h, &n, 3);
    if (!p || w != W || h != H) { if (p) stbi_image_free(p); return 0; }
    for (int i = 0; i < W * H; i++) d[i] = rgb(p[i * 3], p[i * 3 + 1], p[i * 3 + 2]);
    stbi_image_free(p); return 1;
}
/* ---- HiBy's stock dialogs, from their .dlg (screen y = layout y + hglview_y) */
static const uint16_t C_BOX = 0x18E3;     /* 0x1C1C1E */
static void rect(uint16_t *d, int x, int y, int w, int h, uint16_t c) { for (int j = y; j < y + h && j < H; j++) for (int i = x; i < x + w && i < W; i++) d[j * W + i] = c; }
static void statusbar(uint16_t *d)
{
    rect(d, 0, 0, W, 30, 0);
    draw_text(d, 128, 22, "19:47", 17, 0xFFFF, 0, 0, H);
    draw_text(d, 4, 22, "30", 15, 0xFFFF, 0, 0, H);
    rect(d, 290, 9, 24, 13, 0xFFFF); rect(d, 314, 13, 2, 5, 0xFFFF);     /* the battery (has_statusbar) */
    draw_text(d, 248, 22, "100%", 15, 0xFFFF, 0, 0, H);
}
/* text centred in the box (x, y, w, h), as HiBy's roll|center textviews */
static void tc(uint16_t *d, int x, int y, int w, int h, const char *t, int size)
{
    int tw = tw_n(t, size, -1); if (tw > w) tw = w;
    draw_text(d, x + (w - tw) / 2, y + h / 2 + size * 7 / 20, t, size, 0xFFFF, w, 0, H);
}
static void page_black(uint16_t *d) { rect(d, 0, 0, W, H, 0); statusbar(d); }
static void cancel_ok(uint16_t *d, const char *no, const char *yes)
{
    rect(d, 0, 416, 160, 64, C_BOX); rect(d, 160, 416, 160, 64, rgb(0, 0x9f, 0xf6));
    tc(d, 0, 416, 160, 64, no, 18); tc(d, 160, 416, 160, 64, yes, 18);
}
static void stock(int k, uint16_t *d, const uint16_t *under)
{
    switch (k) {
    case HD_CONFIRM: page_black(d); tc(d, 4, 165, 312, 30, "Temporizador de despertador", 18); tc(d, 4, 195, 312, 30, "alcanzado. ¿Apagar?", 18); cancel_ok(d, "Cancelar", "OK"); break;
    case HD_PWRSAVE: page_black(d); tc(d, 4, 166, 312, 40, "Apagado del tiempo de espera de ahorro de energía", 18); tc(d, 4, 210, 312, 40, "28s", 18); cancel_ok(d, "Cancelar", "OK"); break;
    case HD_LINEOUT:
        page_black(d); wrap_cw = 304;
        draw_wrapped(d, 8, 120, 304, "Está a punto de cambiar su salida a Salida de línea, esto podría implicar un cambio sustancial en el volumen de salida, asegúrese de haber desconectado sus auriculares y de haber conectado el reproductor a la zona correcta. Quieres proceder?", 18, 0xFFFF, 24, 1);
        wrap_cw = 0; cancel_ok(d, "Cancelar", "OK"); break;
    case HD_NOTICE: memcpy(d, under, sizeof fb1); rect(d, 30, 151, 260, 178, C_BOX); tc(d, 30, 151, 260, 178, "Añadido a Mis favoritos", 18); break;
    case HD_NOSUPPORT: page_black(d); rect(d, 20, 120, 280, 220, C_BOX); tc(d, 20, 134, 280, 60, "03 - Smells Like Teen Spirit.dsf", 18);
        tc(d, 20, 184, 280, 50, "Reproducción fallida", 18); tc(d, 20, 234, 280, 84, "Formato no compatible", 16); break;
    case HD_WORKING: rect(d, 0, 0, W, H, 0); rect(d, 10, 125, 300, 200, C_BOX); tc(d, 10, 125, 300, 200, "Trabajando... Por favor espere", 18); break;
    case HD_SHUTDOWN: page_black(d); rect(d, 10, 163, 300, 200, C_BOX); tc(d, 30, 203, 250, 40, "Apagando", 18); tc(d, 30, 263, 250, 40, "3", 18); break;
    case HD_LOWBATT: memcpy(d, under, sizeof fb1); break;            /* notice_second: invisible in the ByOS theme */
    }
}
static const char *const kname[HD_N] = { "confirm", "power_save", "line_out", "notice", "song_nosupport", "working", "shutdown", "low_battery" };
/* the sheet at progress p over base, as syspop presents it */
static void sheet(int k, const uint16_t *base, float p, uint16_t *out)
{
    hd_k = k; hd_lift_frames = ~0u; hd_lift(k);
    memcpy(out, base, sizeof fb1);
    hd_popup_draw(out, p);
}
static void vlog_push(const char *name) { uint32_t s = st->vlog_seq; snprintf(st->vlog[s % HM_VLOG], sizeof st->vlog[0], "%s", name); st->vlog_seq = s + 1; }

int main(void)
{
    if (!text_init()) { printf("no font\n"); return 2; }
    mkdir(outdir(), 0755);
    static uint16_t home[W * H], hiby[W * H], player[W * H], wall[W * H];
    { FILE *f = fopen("out/sd/ByOS/payload/shell/wall.raw", "rb"); if (!f || fread(wall, 2, W * H, f) != W * H) { printf("no wall.raw\n"); return 2; } fclose(f); }
    if (!load_png("docs/media/shots/01_home.png", home) || !load_png("docs/capturas/11_ajustes_musica.png", hiby) || !load_png("docs/media/shots/13_player.png", player)) { printf("no background shots\n"); return 2; }
    ui_lang = 0;   /* es */
    hd_off = 0;
    /* ---- detection matrix */
    printf("detection (rows: stock frame of; columns: signature of)\n%16s", "");
    for (int j = 0; j < HD_N; j++) printf(" %-6.6s", kname[j]);
    printf("\n");
    const uint16_t *plain[] = { home, hiby, player, wall };
    for (int i = 0; i < HD_N; i++) {
        stock(i, fb1, hiby);
        printf("%-16s", kname[i]);
        for (int j = 0; j < HD_N; j++) {
            int m = hd_defs[j].sig ? hd_sig(j, fb1) : 0;
            /* the confirm family (same page, same buttons) is told apart by the file name, not pixels */
            int fam_i = hd_defs[i].sig == 1 || hd_defs[i].sig == 4, fam_j = hd_defs[j].sig == 1 || hd_defs[j].sig == 4;
            int want = hd_defs[j].sig && (i == j || (fam_i && fam_j));
            if (i == HD_LINEOUT && hd_defs[j].sig == 1) want = m;       /* its long text may reach is_hiby_modal's dark points: either way */
            if (i == HD_LOWBATT) want = 0;
            printf(" %-6s", m ? (want ? "yes" : "FALSE+") : (want ? "MISS" : "-"));
            if (m != want) nfail++;
        }
        printf("\n");
    }
    for (unsigned s = 0; s < sizeof plain / sizeof *plain; s++)
        for (int j = 0; j < HD_N; j++) if (hd_defs[j].sig && hd_sig(j, plain[s])) { printf("FAIL: %s signature on plain screen %u\n", kname[j], s); nfail++; }
    /* ---- vlog flow: file + frame -> needed; file + plain frame -> not; expires after 1.5 s */
    hd_vseq = st->vlog_seq;
    stock(HD_PWRSAVE, fb1, hiby); vlog_push("power_save_shutdown_timer.dlg");
    if (!hd_popup_needed() || hd_cand != HD_PWRSAVE) { printf("FAIL: vlog flow (power save not needed)\n"); nfail++; }
    hd_popup_ack();
    if (hd_k != HD_PWRSAVE || !hd_mw) { printf("FAIL: ack/lift\n"); nfail++; }
    { /* its "Apagar" button taps HiBy's OK (240,448); "No apagar" its Cancel (80,448) */
      const char *ti = hd_title(); char mb[200]; const char *msg = hd_msg(mb, sizeof mb); struct hd_lay L; hd_layout(&L, ti, msg, 2);
      int h0 = hd_popup_hit(L.ax + 40, L.by + 20, 1), h1 = hd_popup_hit(L.ax + HD_AW - 40, L.by + 20, 1), h3 = hd_popup_hit(160, 40, 1);
      ntaps = 0; hd_popup_tap(h0);
      if (h0 != 1 || h1 != 2 || h3 != 3 || ntaps != 1 || tap_x != 240 || tap_y != 448) { printf("FAIL: buttons (%d %d %d, tap %d,%d)\n", h0, h1, h3, tap_x, tap_y); nfail++; }
      ntaps = 0; hd_popup_tap(h1); if (tap_x != 80 || tap_y != 448) { printf("FAIL: cancel tap\n"); nfail++; } }
    if (hd_popup_expired()) { printf("FAIL: expired with the dialog up\n"); nfail++; }
    memcpy(fb1, hiby, sizeof fb1); st->frames++; hd_popup_expired(); st->frames++;
    if (!hd_popup_expired()) { printf("FAIL: not expired after the dialog went\n"); nfail++; }
    hd_release();
    vlog_push("notice.dlg"); memcpy(fb1, hiby, sizeof fb1);
    if (hd_popup_needed()) { printf("FAIL: notice.dlg in the log but not on screen -> needed\n"); nfail++; }
    fake_t += 1600; hd_popup_needed();
    if (hd_cand >= 0) { printf("FAIL: candidate did not expire\n"); nfail++; }
    /* a hold the library made for nothing is given back */
    st->dlg_holds++; st->capture = 1; last_cmd = 0; hd_popup_needed(); fake_t += 600; hd_popup_needed();
    if (last_cmd != 'R') { printf("FAIL: idle hold not released\n"); nfail++; }
    st->capture = 0; hd_held = 0;
    /* low battery: only below 20 % and without the power button */
    vlog_push("notice_second.dlg"); fake_batt = 14; if (!hd_popup_needed()) { printf("FAIL: low battery\n"); nfail++; }
    hd_cand = -1; vlog_push("notice_second.dlg"); fake_batt = 64; if (hd_popup_needed()) { printf("FAIL: battery 64 %% shown\n"); nfail++; }
    hd_cand = -1; vlog_push("notice_second.dlg"); fake_batt = 14; pwr_down = 1; if (hd_popup_needed()) { printf("FAIL: power button shown as battery\n"); nfail++; }
    pwr_down = 0; hd_cand = -1;
    printf("flow checks done\n");

    /* ---- pictures: stock, ByOS over the screen it froze, and the entry animation */
    struct { int k; const uint16_t *under; const char *where; int batt; } shots[] = {
        { HD_PWRSAVE, home, "home", 0 }, { HD_CONFIRM, player, "player", 0 }, { HD_LINEOUT, hiby, "hiby", 0 }, { HD_NOTICE, hiby, "hiby", 0 },
        { HD_NOSUPPORT, player, "player", 0 }, { HD_WORKING, hiby, "hiby", 0 }, { HD_SHUTDOWN, home, "home", 0 },
        { HD_LOWBATT, home, "home", 14 }, { HD_LOWBATT, player, "player", 2 },
    };
    for (unsigned i = 0; i < sizeof shots / sizeof *shots; i++) {
        int k = shots[i].k; char n[96];
        if (shots[i].batt) hd_batt = shots[i].batt;
        stock(k, fb1, shots[i].under);
        snprintf(n, sizeof n, "%s%s_1_stock", kname[k], shots[i].batt == 2 ? "_empty" : ""); save(fb1, n);
        sheet(k, shots[i].under, 1, scr);
        snprintf(n, sizeof n, "%s%s_2_byos", kname[k], shots[i].batt == 2 ? "_empty" : ""); save(scr, n);
        if (k == HD_CONFIRM) { sheet(k, shots[i].under, .45f, scr); save(scr, "confirm_3_entering"); }
    }
    ui_lang = 1;  /* en */
    stock(HD_PWRSAVE, fb1, home); sheet(HD_PWRSAVE, home, 1, scr); save(scr, "power_save_2_byos_en");
    stock(HD_LINEOUT, fb1, hiby); sheet(HD_LINEOUT, hiby, 1, scr); save(scr, "line_out_2_byos_en");
    /* ---- 13 languages: titles wrap, buttons must fit half the sheet */
    for (int l = 0; l < LANG_N; l++) {
        ui_lang = l;
        for (int k = 0; k < HD_N; k++) {
            hd_k = k; hd_batt = 14;
            const char *b0, *b1; int red; hd_buttons(&b0, &b1, &red);
            int lim = b1 ? HD_AW / 2 - 8 : HD_AW - 16;
            if (b0 && tw_n(b0, 17, -1) > lim) { printf("CUT [%s] button \"%s\"\n", LANG_CODES[l], b0); nfail++; }
            if (b1 && tw_n(b1, 17, -1) > lim) { printf("CUT [%s] button \"%s\"\n", LANG_CODES[l], b1); nfail++; }
            char mb[200]; const char *msg = hd_msg(mb, sizeof mb), *ti = hd_title();
            struct hd_lay L; hd_mw = 0; hd_layout(&L, ti, msg, (b0 != 0) + (b1 != 0));
            if (L.ah > H - 40) { printf("TALL [%s] %s (%d px)\n", LANG_CODES[l], kname[k], L.ah); nfail++; }
        }
        const char *s = tr("Un momento…"); if (tw_n(s, 15, -1) > 130) { printf("CUT [%s] \"%s\"\n", LANG_CODES[l], s); nfail++; }
        s = tr("Apagando"); if (tw_n(s, 17, -1) > 212) { printf("CUT [%s] \"%s\"\n", LANG_CODES[l], s); nfail++; }
    }
    printf("%s: %d failures\n", nfail ? "FAIL" : "OK", nfail);
    return nfail ? 1 : 0;
}
