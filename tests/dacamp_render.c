/* dacamp_render.c - the DAC app (src/dacamp.inc.c, DA_RENDER_ONLY) on the PC, as PNG: every state
 * of the screen with the real drawing code, a strip of the tube warm-up, the 13 languages checked
 * for cut texts, and the frame cost measured.
 *   bash tests/dacamp_render.sh  ->  out/dacamp_render/ (PNG) (+ $DA_OUT)
 * Exit 1 if an interface text had to be cut in any language. */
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
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static inline uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }
static inline uint16_t mix565(uint16_t c, uint16_t d, unsigned a)
{
    unsigned na = 255 - a;
    return (uint16_t)((((c >> 11) * a + (d >> 11) * na) / 255) << 11 | (((((c >> 5) & 63) * a + ((d >> 5) & 63) * na) / 255) << 5) | (((c & 31) * a + (d & 31) * na) / 255));
}
#include "i18n.inc.c"
#include "text.inc.c"
#include "da_render_extract.inc"          /* draw_wrapped (+ wrap_*) from settings_app.inc.c, as is */
#define DA_RENDER_ONLY 1
#include "dacamp.inc.c"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
static const char *outdir(void) { return getenv("DA_OUT") ? getenv("DA_OUT") : "out/dacamp_render"; }
static void save565(const char *name, const uint16_t *s, int w, int h, int scale)
{
    unsigned char *px = malloc((size_t)w * h * 3 * scale * scale);
    for (int y = 0; y < h * scale; y++) for (int x = 0; x < w * scale; x++) {
        uint16_t p = s[(y / scale) * w + x / scale]; unsigned char *o = px + ((size_t)y * w * scale + x) * 3;
        o[0] = (unsigned char)((p >> 11) * 255 / 31); o[1] = (unsigned char)(((p >> 5) & 63) * 255 / 63); o[2] = (unsigned char)((p & 31) * 255 / 31);
    }
    char p[300]; snprintf(p, sizeof p, "%s/%s.png", outdir(), name);
    stbi_write_png(p, w * scale, h * scale, 3, px, w * scale * 3);
    free(px);
}
static uint16_t cold[W * H], lit[W * H], frame[W * H], sbar[W * 30];
static void statusbar(uint16_t *d) { memcpy(d, sbar, sizeof sbar); }
static const char *cur_lang = "";
static int nfail;
static void on_trunc(const char *t, int size, int maxw) { nfail++; printf("CUT [%s] \"%s\" (%d px in %d px)\n", cur_lang, t, size, maxw); }
static double worst_compose, worst_dyn, worst_vu;
/* the parts that the app paints by themselves (the header, the nixies, the needles, the controls): painted once more over
 * their own rows nothing may change. What sticks out of them would pile up, frame after frame */
static void again(const struct da_in *in)
{
    static const struct { const char *name; int y0, y1; } P[] = { { "header", DA_HEAD_Y0, DA_HEAD_Y1 }, { "nixies", DA_NX_Y, DA_NX_Y + DA_NX_H }, { "needles", DA_VU_Y, DA_VU_Y + DA_VU_H }, { "controls", DA_CTL_Y0, H } };
    static uint16_t was[W * H]; memcpy(was, frame, sizeof was);
    for (int k = 0; k < 4; k++) {
        memcpy(frame + P[k].y0 * W, lit + P[k].y0 * W, (size_t)(P[k].y1 - P[k].y0) * W * 2);
        if (k == 0) da_draw_head(frame, in); else if (k == 1) da_draw_nixies(frame, in, DA.wt); else if (k == 3) da_draw_controls(frame, in, DA.wt);
        else { da_vu_needle(frame, 0, DA.nl, DA.pk_l, DA.wl); da_vu_needle(frame, 1, DA.nr, DA.pk_r, DA.wl); }
        int n = 0, a = H, b = 0; for (int i = 0; i < W * H; i++) if (frame[i] != was[i]) { n++; if (i / W < a) a = i / W; b = i / W; }
        if (n) { nfail++; printf("FAIL [%s] the %s painted again: %d px are different (rows %d to %d)\n", cur_lang, P[k].name, n, a, b); memcpy(frame, was, sizeof frame); }
    }
}
/* one frame exactly like the app: lit = cold + light when the warmth changed, then the moving parts */
static void render(const struct da_in *in)
{
    double t0 = now_ms();
    if (fabsf(DA.lut_wt - DA.wt) > .001f || fabsf(DA.lut_wl - DA.wl) > .001f || DA.lut_wt < 0) da_compose(DA.wt, DA.wl);
    double t1 = now_ms();
    memcpy(frame, lit, sizeof frame);
    statusbar(frame);
    da_draw_dynamic(frame, in);
    double t2 = now_ms();
    if (t1 - t0 > worst_compose) worst_compose = t1 - t0;
    if (t2 - t1 > worst_dyn) worst_dyn = t2 - t1;
    again(in);
}
/* a needle-only frame (what the app repaints while music plays): restore both VU + redraw */
static void vu_frame(const struct da_in *in)
{
    double t0 = now_ms();
    for (int y = DA_VU_Y; y < DA_VU_Y + DA_VU_H; y++) memcpy(frame + y * W, lit + y * W, W * 2);
    da_vu_needle(frame, 0, DA.nl, DA.pk_l, DA.wl); da_vu_needle(frame, 1, DA.nr, DA.pk_r, DA.wl);
    double dt = now_ms() - t0; if (dt > worst_vu) worst_vu = dt; (void)in;
}
/* music-like peak levels: kick every 0.5 s, decaying, plus noise; R a little different */
static unsigned rs = 12345;
static float frand(void) { rs = rs * 1103515245u + 12345u; return (rs >> 8 & 0xFFFF) / 65535.f; }
static void level(float t, float loud, float *l, float *r)
{
    float beat = fmodf(t, .5f), env = expf(-beat * 7) * .55f + .35f + .1f * sinf(t * 1.7f);
    *l = loud * (env + .08f * frand()); *r = loud * (env * (.92f + .08f * sinf(t * 3.1f)) + .08f * frand());
    if (*l > 1) *l = 1; if (*r > 1) *r = 1;
}
static void run(struct da_in *in, float secs, float loud, float *t)
{
    for (float s = 0; s < secs; s += 1 / 44.3f) { *t += 1 / 44.3f; if (in->play) level(*t, loud, &in->lv, &in->rv); da_step(in, 1 / 44.3f); }
}
static const char *const O_FILT8_ALL[] = { "Rápido, fase lineal", "Lento, fase lineal", "Rápido, fase mínima", "Lento, fase mínima",
                                           "Apodizante", "Híbrido, fase mínima", "Brickwall" };   /* settings_app.inc.c O_FILT8 */
#define O_FILT8_0 "Rápido, fase lineal"
#define CW (W * 4)
static uint16_t sheet[CW * H];
static void to_sheet(int slot) { for (int y = 0; y < H; y++) memcpy(sheet + y * CW + slot * W, frame + y * W, W * 2); }
int main(int argc, char **argv)
{
    (void)argc; (void)argv; (void)ui_lang_sys; (void)kb_cfg_height; (void)kb_cfg_numrow; (void)kb_cfg_layout; (void)kb_cfg_layouts;
    if (!text_init()) { printf("no font\n"); return 2; }
    mkdir(outdir(), 0755);
    {   /* the status bar of a real ByOS app screenshot (black, light icons) */
        int w, h, n; unsigned char *im = stbi_load("docs/media/apps/settings/10_usb.png", &w, &h, &n, 3);
        if (im && w == W) for (int y = 0; y < 30; y++) for (int x = 0; x < W; x++) { unsigned char *q = im + (y * W + x) * 3; sbar[y * W + x] = rgb(q[0], q[1], q[2]); }
        free(im);
    }
    da_trunc_hook = on_trunc;
    {   /* lang/dac_tr.inc.c: unique keys, every language filled in, every glyph in the fonts, tr() uses it */
        unsigned n = sizeof DACTR / sizeof DACTR[0];
        for (unsigned i = 0; i < n; i++) {
            for (unsigned j = 0; j < i; j++) if (!strcmp(DACTR[i][0], DACTR[j][0])) { printf("FAIL repeated key %s\n", DACTR[i][0]); nfail++; }
            for (int l = 0; l < LANG_N; l++) {
                const char *v = DACTR[i][1 + l];
                if (!v || !*v) { printf("FAIL [%s] no translation: %s\n", LANG_CODES[l], DACTR[i][0]); nfail++; continue; }
                if (strcmp(tr_lang(DACTR[i][0], l), v)) printf("note [%s] %s: another table wins (\"%s\")\n", LANG_CODES[l], DACTR[i][0], tr_lang(DACTR[i][0], l));
                const char *s = v; int c;
                while ((c = utf8_next(&s))) { int gi; const stbtt_fontinfo *f = font_glyph(c, &gi); if (!f || !gi) if (c != ' ') { printf("FAIL [%s] no glyph U+%04X in %s\n", LANG_CODES[l], c, DACTR[i][0]); nfail++; } }
            }
        }
        printf("%u keys x %d languages in DACTR\n", n, LANG_N);
    }
    da_cold = cold; da_lit = lit;
    da_light = calloc((size_t)(DA_L1 - DA_L0), W);
    double tb = now_ms(); da_build_cold(); double t_cold = now_ms() - tb;
    struct da_in in = { 0 };
    in.gain = 1; in.nfilt = 7; in.filt = 0; in.filt_name = tr("DAC_FILT_0"); in.api = 1;
    float t = 0;
    /* 1. off */
    ui_lang = LANG_ES; cur_lang = "es";
    in.on = 0; da_settle(&in); DA.lut_wt = -1; render(&in); save565("01_off", frame, W, H, 1);
    /* 2. warm-up strip: switched on, no cable yet */
    in.on = 1; in.usb = 0;
    static const float at[] = { 0.15f, .6f, 1.1f, 1.7f, 2.4f, 3.6f, 5.0f, 7.0f };
    float done = 0;
    memset(sheet, 0, sizeof sheet);
    for (int i = 0; i < 8; i++) {
        run(&in, at[i] - done, 0, &t); done = at[i]; render(&in);
        char n[40]; snprintf(n, sizeof n, "02_warmup_%d_%04dms", i, (int)(at[i] * 1000)); save565(n, frame, W, H, 1);
        if (i < 4) for (int y = 0; y < H; y++) memcpy(sheet + y * CW + i * W, frame + y * W, W * 2);
    }
    {   /* contact strip: 8 crops of the tube + VU area */
        static uint16_t strip[(W * 4) * (300 * 2)];
        float t2 = 0; struct da_in w = in; w.on = 0; da_settle(&w); w.on = 1; DA.lut_wt = -1; float dn = 0;
        for (int i = 0; i < 8; i++) {
            run(&w, at[i] - dn, 0, &t2); dn = at[i]; render(&w);
            int sx = (i % 4) * W, sy = (i / 4) * 300;
            for (int y = 0; y < 300; y++) memcpy(strip + (sy + y) * (W * 4) + sx, frame + (80 + y) * W, W * 2);
        }
        save565("02_warmup_strip", strip, W * 4, 600, 1);
    }
    /* 3. on, waiting for the cable */
    run(&in, 1, 0, &t); render(&in); save565("03_on_waiting", frame, W, H, 1);
    /* 4. cable + host enumerated, nothing playing */
    in.usb = 1; in.host = 1; run(&in, .5f, 0, &t); render(&in); save565("04_on_connected", frame, W, H, 1);
    /* 5. streaming 44.1 kHz / 16 bit, moderate level */
    in.play = 1; in.rate = 44100; in.bits = 16; in.gain = 0; in.filt = 0; in.filt_name = tr("DAC_FILT_0");
    run(&in, 2.3f, .62f, &t); render(&in); save565("05_play_44k1_16", frame, W, H, 1);
    for (int i = 0; i < 40; i++) { run(&in, 1 / 44.3f, .62f, &t); vu_frame(&in); }
    /* 6. streaming 192 kHz / 24 bit, loud (peak LED), other filter */
    in.rate = 192000; in.bits = 24; in.gain = 1; in.filt = 5; in.filt_name = tr("DAC_FILT_5");
    run(&in, 2.2f, 1.35f, &t); while (fmodf(t, .5f) > .07f) run(&in, 1 / 44.3f, 1.35f, &t); render(&in); save565("06_play_192k_24_loud", frame, W, H, 1);
    /* 7. DSD128 (no level: needles rest) */
    in.rate = 352800; in.dsd = 128; in.bits = 0; in.lv = in.rv = -1; run(&in, 1.5f, 0, &t); render(&in); save565("07_play_dsd128", frame, W, H, 1);
    in.dsd = 0;
    /* 8. cable with power but no data (charger), line out on (gain disabled) */
    in.play = 0; in.host = 0; in.usb = 1; in.lineout = 1; run(&in, 1, 0, &t); render(&in); save565("08_charger_lineout", frame, W, H, 1);
    in.lineout = 0;
    /* 9. switching (busy) + 2x zoom of the 192k screen for detail */
    in.busy = 1; render(&in); save565("09_switching", frame, W, H, 1); in.busy = 0;
    in.usb = 1; in.host = 1; in.play = 1; in.rate = 96000; in.bits = 24; in.filt = 2; in.filt_name = tr("DAC_FILT_2");
    run(&in, 2.0f, .8f, &t); render(&in); save565("10_play_96k_24_2x", frame, W, H, 2);
    /* 11. cool-down after switching off */
    in.on = 0; in.play = 0; run(&in, .8f, 0, &t); render(&in); save565("11_cooling_800ms", frame, W, H, 1);
    /* languages: every state's texts, cut check */
    for (int l = 0; l < LANG_N; l++) {
        ui_lang = l; cur_lang = LANG_CODES[l];
        struct da_in s = in; s.filt_name = tr("DAC_FILT_3"); s.nfilt = 7;
        int states[][6] = { { 0, 0, 0, 0, 0, 0 }, { 1, 0, 0, 0, 0, 0 }, { 1, 1, 0, 0, 0, 0 }, { 1, 1, 1, 0, 0, 0 }, { 1, 1, 1, 1, 0, 1 }, { 1, 1, 1, 1, 1, 0 } };
        for (unsigned k = 0; k < sizeof states / sizeof *states; k++) {
            s.on = states[k][0]; s.usb = states[k][1]; s.host = states[k][2]; s.play = states[k][3]; s.busy = states[k][4]; s.lineout = states[k][5];
            s.rate = 48000; s.bits = 24; s.api = 1;
            da_settle(&s); render(&s);
            if (k == 4) { char n[40]; snprintf(n, sizeof n, "lang_%s", LANG_CODES[l]); save565(n, frame, W, H, 1); }
        }
        s.api = -1; render(&s);
        /* the filter names too */
        for (int f = 0; f < 7; f++) { s.filt_name = tr(DA_FILT_KEY[f]); s.api = 1; render(&s); }
    }
    printf("static scene: %.1f ms on the PC (once per open)\n", t_cold);
    printf("worst: compose (warm-up frame) %.2f ms, full dynamic draw %.2f ms, needle-only frame %.2f ms (PC)\n", worst_compose, worst_dyn, worst_vu);
    printf("%s: %d problems\n", nfail ? "FAIL" : "OK", nfail);
    return nfail ? 1 : 0;
}
