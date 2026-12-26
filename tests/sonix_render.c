/* sonix_render.c - the Sonix-gap features (15-12) on the PC, as 320x480 PNG, with the shell's real
 * drawing code: Settings > Battery (charge limit), PEQ with "Search AutoEq…", the AutoEq results page
 * (searching the REAL AutoEq index) and the PEQ after loading a real AutoEq profile, Music's library
 * menu, History and Most played. Plus unit checks: the charge-limit hysteresis, the play-count rule
 * and the AutoEq index parser/scorer. Fails (exit 1) on a cut text or a failed check.
 *   bash tests/sonix_render.sh  ->  out/sims/sonix/<lang>_<screen>.png (or $SX_OUT) */
#define _GNU_SOURCE
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#define W 320
#define H 480
#define HM_SB_H 30
#define NP_COVER 160
struct sprite { int w, h; uint16_t *rgb; uint8_t *a; };
#include "sx_px.inc"                    /* rgb, dim565, dim_buf: the real ones */
static inline uint16_t mix565(uint16_t c, uint16_t d, unsigned a)
{
    unsigned na = 255 - a;
    return (uint16_t)((((c >> 11) * a + (d >> 11) * na) / 255) << 11 | (((((c >> 5) & 63) * a + ((d >> 5) & 63) * na) / 255) << 5) | (((c & 31) * a + (d & 31) * na) / 255));
}
static double fake_ms = 1000;
static double now_ms(void) { return fake_ms; }
static uint16_t fb[W * H], status[W * H], *fr1 = status;
static int load_sprite(const char *n, struct sprite *s) { (void)n; (void)s; return 0; }
static void blit(uint16_t *d, const struct sprite *s, int x, int y, int k, int a) { (void)d; (void)s; (void)x; (void)y; (void)k; (void)a; }
static void draw_toast(uint16_t *d) { (void)d; }
static void sp_icon(uint16_t *d, int x, int y, int ic) { (void)d; (void)x; (void)y; (void)ic; }
static void draw_badge(uint16_t *d, float cx, float cy, float k, int n) { (void)d; (void)cx; (void)cy; (void)k; (void)n; }
static const char *v_news(void) { return 0; }
#include "motion.inc.c"
static int ss_sel_y = -1;
#include "i18n.inc.c"
#include "text.inc.c"
static int ncut, nfail; static const char *cur_lang = "", *cur_screen = "";
static int draw_text_chk(uint16_t *d, int x, int base, const char *s, int size, uint16_t col, int maxw, int y0, int y1)
{
    /* names of songs/profiles may be cut on purpose; interface texts may not */
    if (maxw > 0 && s && tw_n(s, size, -1) > maxw && base > 94 && base < H && strncmp(cur_screen, "data", 4)) { ncut++; printf("CUT [%s %s] \"%s\" (%d px in %d)\n", cur_lang, cur_screen, s, tw_n(s, size, -1), maxw); }
    return draw_text(d, x, base, s, size, col, maxw, y0, y1);
}
#define draw_text draw_text_chk
#include "sx_settings.inc"
#define SE_RENDER_ONLY 1
#include "sound_ed.inc.c"
#define AEQ_RENDER_ONLY 1
#define AEQ_BUNDLE "shell/autoeq"                /* the profiles that ship inside ByOS (tools/autoeq_bundle.py) */
#include "autoeq.inc.c"
/* Battery page: the real page_power with its rows; the pw_* it calls are not run here */
enum { PW_SAVE, PW_NORMAL };
static int pw_mode = PW_NORMAL, pw_nocharge, pw_limit, lcd_hz = 45;
static void pw_apply(void) {} static void pw_set_nocharge(int v) { (void)v; } static void pw_set_limit(int v) { (void)v; } static void lcd_apply(void) {} static void pw_save(void) {}
#define ROW(t, ty, iv, op, no, f, v, g) (struct srow){ t, ty, iv, op, no, f, v, g }
#include "sx_power.inc"
/* Music: History / Most played (real page building and drawing) over a fake library */
struct np_info { int source, playing, stopped; char path[400]; char title[160], artist[128], album[128]; int duration_ms, position_ms, rate, bits, channels; uint32_t track_id; };
enum { NP_SRC_NONE, NP_SRC_SHIM, NP_SRC_PROC, NP_SRC_LAST };
#define HIST_FILE "/tmp/sx_history.tsv"
#include "history.inc.c"
static volatile int mu_lib_state;
struct mpg; struct mu_lib;
static void mu_search_items(struct mpg *p);
static const uint16_t *mu_cover(int alb, int cls, double *t, int *none);
static void mu_draw_mini(uint16_t *d);
static void mu_statusbar(uint16_t *d);
static void mu_album_art(uint16_t *d, int alb, int cls, int x, int y, int r);
static int mu_find_sys(const struct mu_lib *L, const char *sys);
static void kb_caret(int x, int y0, int y1) { (void)x; (void)y0; (void)y1; }
static void tf_draw(uint16_t *d, int x, int base, int w, const char *s, int cur, int size, uint16_t acc, int c0, int c1) { (void)d; (void)x; (void)base; (void)w; (void)s; (void)cur; (void)size; (void)acc; (void)c0; (void)c1; }
#include "sx_music.inc"
#include "sx_sepread.inc"
#undef draw_text
static void mu_search_items(struct mpg *p) { (void)p; }
static const uint16_t *mu_cover(int alb, int cls, double *t, int *none) { (void)alb; (void)cls; *t = 0; *none = 1; return 0; }
static void mu_draw_mini(uint16_t *d) { (void)d; }
static void mu_statusbar(uint16_t *d) { memcpy(d, status, 30 * W * 2); }
static void mu_album_art(uint16_t *d, int alb, int cls, int x, int y, int r)
{
    static const int pal[][6] = { { 236, 226, 205, 60, 60, 70 }, { 30, 60, 120, 240, 170, 60 }, { 150, 30, 40, 250, 220, 200 }, { 20, 90, 70, 200, 230, 120 },
                                  { 90, 40, 140, 250, 120, 180 }, { 40, 40, 44, 230, 90, 40 }, { 200, 120, 40, 60, 30, 20 }, { 70, 110, 160, 230, 230, 240 } };
    int s = cls == MC_S ? MU_SS : cls == MC_M ? MU_GS : MU_BS; const int *q = pal[alb % 8];
    static uint16_t c[MU_BS * MU_BS];
    for (int yy = 0; yy < s; yy++) for (int xx = 0; xx < s; xx++) {
        float t = (xx + yy) / (2.f * s), w = sinf(xx * 9.f / s + alb) * cosf(yy * 7.f / s);
        int rr = (int)(q[0] + (q[3] - q[0]) * t + 30 * w), g = (int)(q[1] + (q[4] - q[1]) * t + 30 * w), b = (int)(q[2] + (q[5] - q[2]) * t + 30 * w);
        rr = rr < 0 ? 0 : rr > 255 ? 255 : rr; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
        c[yy * s + xx] = rgb(rr, g, b);
    }
    mu_blit(d, c, s, x, y, r, 255);
}
static struct mu_lib FL;
static int mu_find_sys(const struct mu_lib *L, const char *sys)
{
    for (int i = 0; L && i < L->nT; i++) if (!strcmp(L->T[i].path, sys)) return i;
    return -1;
}

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
static const char *outdir(void) { return getenv("SX_OUT") ? getenv("SX_OUT") : "out/sims/sonix"; }
static void save(const char *name)
{
    static unsigned char px[W * H * 3];
    for (int i = 0; i < W * H; i++) { uint16_t p = fb[i]; px[i * 3] = (unsigned char)((p >> 11) * 255 / 31); px[i * 3 + 1] = (unsigned char)(((p >> 5) & 63) * 255 / 63); px[i * 3 + 2] = (unsigned char)((p & 31) * 255 / 31); }
    char p[300]; snprintf(p, sizeof p, "%s/%s_%s.png", outdir(), cur_lang, name);
    stbi_write_png(p, W, H, 3, px, W * 3); fake_ms += 2000;      /* the next picture, 2 s later: the knobs are where they go */
}
static void fake_status(void)
{
    memset(status, 0, sizeof status);
    draw_text(status, 12, 21, "12:41", 16, 0xFFFF, 0, 0, 30);
    fill_rrect(status, 274, 9, 26, 13, 3, 0xFFFF, 255); fill_rrect(status, 276, 11, 22, 9, 2, 0, 255); fill_rrect(status, 277, 12, 16, 7, 1, 0xFFFF, 255);
    fill_rrect(status, 300, 13, 2, 5, 1, 0xFFFF, 255);
    draw_text(status, 232, 21, "80%", 15, 0xFFFF, 0, 0, 30);
}
static void frame(void) { memset(fb, 0, sizeof fb); memcpy(fb, status, 30 * W * 2); se_nh = 0; }
static void bar(const char *title, const char *back, const char *right) { se_navbar(fb, tr(title), tr(back), right ? tr(right) : 0); }
static void check(int ok, const char *what) { if (!ok) { nfail++; printf("FAIL %s\n", what); } }

/* fake library: 8 albums, 3 songs each */
static void fake_lib(void)
{
    static const char *const al[8][2] = { { "Kind of Blue", "Miles Davis" }, { "Blue Train", "John Coltrane" }, { "In Rainbows", "Radiohead" }, { "Random Access Memories", "Daft Punk" },
        { "The Open Goldberg Variations", "Kimiko Ishizaka" }, { "Gymnopédies", "Erik Satie" }, { "Rumours", "Fleetwood Mac" }, { "Blue", "Joni Mitchell" } };
    static const char *const so[8][3] = { { "So What", "Freddie Freeloader", "Blue in Green" }, { "Blue Train", "Moment's Notice", "Locomotion" },
        { "15 Step", "Weird Fishes/Arpeggi", "Reckoner" }, { "Give Life Back to Music", "Instant Crush", "Get Lucky" },
        { "Aria", "Variatio 1", "Variatio 2" }, { "Gymnopédie No. 1", "Gymnopédie No. 2", "Gnossienne No. 1" },
        { "Dreams", "Go Your Own Way", "The Chain" }, { "All I Want", "River", "A Case of You" } };
    static struct mu_alb A[8]; static struct mu_trk T[24]; static int albs[8], songs[24], recent[8]; static char paths[24][120];
    for (int a = 0; a < 8; a++) {
        A[a] = (struct mu_alb){ (char *)al[a][0], (char *)al[a][1], "", "", "", 2000 + a, 3, a * 3, 0, 40, 0 };
        albs[a] = recent[a] = a;
        for (int k = 0; k < 3; k++) {
            int t = a * 3 + k; snprintf(paths[t], sizeof paths[t], "/usr/data/mnt/sd_0/%s/%02d.flac", al[a][0], k + 1);
            T[t] = (struct mu_trk){ (char *)so[a][k], (char *)al[a][1], paths[t], "", a, 300, 1, (short)(k + 1) }; songs[t] = t;
        }
    }
    FL = (struct mu_lib){ 0 }; FL.A = A; FL.T = T; FL.nA = 8; FL.nT = 24; FL.albs = albs; FL.songs = songs; FL.recent = recent;
    ML = &FL;
}
static void fake_history(void)
{
    FILE *f = fopen(HIST_FILE, "w"); if (!f) return;
    time_t now = time(0); struct tm tm; localtime_r(&now, &tm);
    time_t mid = now - tm.tm_hour * 3600 - tm.tm_min * 60 - tm.tm_sec;          /* today 00:00 */
    /* oldest first, like the shell writes it: 4 days of listening, some songs many times */
    static const int seq[] = { 9, 10, 11, 0, 1, 15, 16, 21, 9, 22, 23, 9, 0, 2, 18, 19, 20, 9, 10, 12, 0, 15, 9, 3, 4, 9, 18, 21, 0, 9, 10, 15 };
    int n = sizeof seq / sizeof *seq;
    for (int i = 0; i < n; i++) {
        int day = 3 - i * 4 / n; time_t t = mid - day * 86400 + (9 + (i % 8) * 2) * 3600 + (i * 7 % 60) * 60;
        if (t > now - 300) t = now - 300 - (n - i) * 240;
        fprintf(f, "%ld\t%s\n", (long)t, FL.T[seq[i]].path);
    }
    fclose(f);
}
static void music_shot(int kind, const char *title, float scroll, const char *name)
{
    static struct mpg lib; memset(&lib, 0, sizeof lib); lib.kind = PG_LIB; snprintf(lib.title, sizeof lib.title, "%s", tr("Biblioteca")); mu_build(&lib);
    struct mpg *p = &lib;
    static struct mpg pg;
    if (kind != PG_LIB) {
        free(pg.it); free(pg.tl); free(pg.cnt); free(pg.hbuf); memset(&pg, 0, sizeof pg);
        pg.kind = kind; snprintf(pg.title, sizeof pg.title, "%s", title); mu_build(&pg); p = &pg;
        mu_st[0] = &lib; mu_st[1] = &pg; mu_sp = 1;
    } else { mu_st[0] = &lib; mu_sp = 0; }
    p->f.pos = scroll;
    memset(fb, 0, sizeof fb);
    mu_render(fb, p, 0);
    save(name);
    free(lib.it);
}

int main(int argc, char **argv)
{
    (void)ui_lang_sys; (void)kb_cfg_height; (void)kb_cfg_numrow; (void)kb_cfg_layout; (void)kb_cfg_layouts;
    if (!text_init()) { printf("no font\n"); return 2; }
    const char *idx = argc > 1 ? argv[1] : "/tmp/autoeq_index.md", *hd600 = argc > 2 ? argv[2] : "/tmp/autoeq_hd600.txt";
    mkdir(outdir(), 0755);
    fake_status();

    /* ---- unit checks */
    check(pw_limit_decide(0, 99, 0) == 0, "no limit never cuts");
    check(pw_limit_decide(80, 80, 0) == 1, "80 % cuts at 80");
    check(pw_limit_decide(80, 78, 1) == 1, "80 % keeps cut at 78 (hysteresis)");
    check(pw_limit_decide(80, 75, 1) == 0, "80 % resumes at 75");
    check(pw_limit_decide(80, 78, 0) == 0, "80 % charging at 78 keeps charging");
    check(pw_limit_decide(85, -1, 1) == 0, "no capacity reading: never cut");
    check(hist_need_ms(180000) == 90000, "3 min song counts at half");
    check(hist_need_ms(900000) == 240000, "15 min song counts at 4 min");
    check(hist_need_ms(8000) == 10000, "short song: 10 s minimum");
    {   /* play counting: a song played to 95 s of 180 s counts once; repeat-one counts again */
        struct np_info i = { .source = NP_SRC_SHIM, .playing = 1, .duration_ms = 180000, .track_id = 5 };
        snprintf(i.path, sizeof i.path, "/x/a.flac");
        unlink(HIST_FILE); hist_lines = -1;
        for (int ms = 0; ms <= 95000; ms += 1000) { i.position_ms = ms; hist_tick(&i); }
        for (int ms = 96000; ms <= 179000; ms += 1000) { i.position_ms = ms; hist_tick(&i); }
        for (int ms = 0; ms <= 100000; ms += 1000) { i.position_ms = ms; hist_tick(&i); }   /* repeat one */
        i.track_id = 6; snprintf(i.path, sizeof i.path, "/x/b.flac");
        for (int ms = 0; ms <= 40000; ms += 1000) { i.position_ms = ms; hist_tick(&i); }    /* skipped early */
        char *b; struct hist_e *e; int n = hist_load(&b, &e);
        check(n == 2 && !strcmp(e[0].path, "/x/a.flac") && !strcmp(e[1].path, "/x/a.flac"), "play counting (2 plays of a, none of b)");
        free(b); free(e);
    }
    {   /* AutoEq index: parser, search and ranking on the real file */
        char l[] = "- [1MORE Aero (ANC Off)](./HypetheSonics/GRAS%20RA0045%20in-ear/1MORE%20Aero%20(ANC%20Off)) by HypetheSonics on GRAS RA0045\n";
        char *nm, *pa, *sr;
        check(aeq_parse(l, &nm, &pa, &sr) && !strcmp(nm, "1MORE Aero (ANC Off)") && !strcmp(pa, "HypetheSonics/GRAS%20RA0045%20in-ear/1MORE%20Aero%20(ANC%20Off)") && !strcmp(sr, "HypetheSonics"), "index line with parentheses");
        snprintf(aeq_q, sizeof aeq_q, "hd600");
        int n = aeq_search_file(idx);
        check(n > 0 && !strcmp(aeq_r[0].name, "Sennheiser HD 600") && strstr(aeq_r[0].sub, "oratory1990"), "hd600 -> Sennheiser HD 600 by oratory1990 first");
        printf("autoeq \"hd600\": %d of %d, first %s (%s)\n", aeq_n, aeq_total, n > 0 ? aeq_r[0].name : "-", n > 0 ? aeq_r[0].sub : "");
        snprintf(aeq_q, sizeof aeq_q, "zzqqxx"); check(aeq_search_file(idx) == 0, "nonsense finds nothing");
    }

    int nl = getenv("SX_ALL") ? LANG_N : 3;
    for (int li = 0; li < nl; li++) {
        static const char *const l3[] = { "es", "en", "fr" };
        cur_lang = nl == 3 ? l3[li] : LANG_CODES[li]; ui_lang = lang_from_code(cur_lang);
        /* Settings > Battery: charge limit 80 % */
        { struct spage pg; set_nocharge = 0; set_chglim = 1; page_power(&pg); sp_scroll = 170; cur_screen = "power"; sp_render(fb, &pg, -1, "Ajustes"); save("01_bateria_limite_carga"); }
        /* PEQ: the presets card with "Search AutoEq…" */
        sep_defaults(); se_unsup = 0; se_npre = 2; snprintf(se_presets[0], 40, "Moondrop Aria"); snprintf(se_presets[1], 40, "Bass+");
        se_scroll = (float)(sep_content_h() - (H - SE_TOP)); cur_screen = "peq"; frame(); sep_draw(fb, 1); bar("PEQ", "Sonido", 0); save("02_peq_buscar_autoeq");
        /* AutoEq: searching, results for "hd600" and for "aria" */
        snprintf(aeq_q, sizeof aeq_q, "HD 600"); aeq_n = 0; aeq_state = AQ_INDEX; se_scroll = 0;
        cur_screen = "aeq0"; frame(); aeq_draw(fb); bar("AutoEq", "PEQ", 0); save("03_autoeq_descargando");
        aeq_search_file(idx); aeq_state = AQ_DONE;
        cur_screen = "data_aeq1"; frame(); aeq_draw(fb); bar("AutoEq", "PEQ", 0); save("04_autoeq_hd600");
        aeq_state = AQ_GET; aeq_sel = 0; frame(); aeq_draw(fb); bar("AutoEq", "PEQ", 0); save("05_autoeq_descargando_perfil"); aeq_sel = -1;
        snprintf(aeq_q, sizeof aeq_q, "Moondrop Aria"); aeq_search_file(idx); aeq_state = AQ_DONE;
        frame(); aeq_draw(fb); bar("AutoEq", "PEQ", 0); save("06_autoeq_aria");
        /* bundled profiles (shell/autoeq): first, offline; the owner's Truthear Hexa and Bose QC */
        snprintf(aeq_q, sizeof aeq_q, "hexa"); { int nb = aeq_search_bundle(); check(nb == 1 && !strcmp(aeq_r[0].name, "Truthear Hexa") && aeq_r[0].path[0] == '@', "hexa -> bundled Truthear Hexa"); }
        aeq_search_file(idx); check(aeq_n > 1 && !strcmp(aeq_r[0].name, "Truthear Hexa") && aeq_r[0].path[0] == '@' && aeq_r[1].path[0] != '@', "bundled first, then the catalogue");
        { int dup = 0; for (int i = 1; i < aeq_n; i++) dup |= !strcmp(aeq_r[i].name, "Truthear Hexa") && strstr(aeq_r[i].sub, "oratory1990") != 0; check(!dup, "no oratory1990 Hexa twice"); }
        aeq_state = AQ_DONE; cur_screen = "data_aeq_hexa"; frame(); aeq_draw(fb); bar("AutoEq", "PEQ", 0); save("13_autoeq_hexa_incluido");
        { char q[64]; snprintf(q, sizeof q, "Bose QC45"); snprintf(aeq_q, sizeof aeq_q, "%s", q); aeq_expand(aeq_q, sizeof aeq_q);
          check(!strcmp(aeq_q, "Bose QuietComfort 45"), "Bose QC45 -> Bose QuietComfort 45");
          snprintf(aeq_q, sizeof aeq_q, "Bose QC Ultra Headphones 2"); aeq_expand(aeq_q, sizeof aeq_q); check(!strcmp(aeq_q, "Bose QuietComfort Ultra Headphones"), "QC Ultra Headphones 2 -> QuietComfort Ultra Headphones");
          snprintf(aeq_q, sizeof aeq_q, "Bose NC Headphones 700"); aeq_expand(aeq_q, sizeof aeq_q); check(aeq_search_bundle() >= 1 && !strcmp(aeq_r[0].name, "Bose Noise Cancelling Headphones 700"), "NC 700 -> bundled Bose 700");
          snprintf(aeq_q, sizeof aeq_q, "Bose QuietComfort"); aeq_search_bundle(); aeq_state = AQ_DONE; frame(); aeq_draw(fb); bar("AutoEq", "PEQ", 0); save("14_autoeq_bose_incluidos"); }
        aeq_q[0] = 0; { int nb = aeq_search_bundle(); check(nb == 60, "empty query lists the 60 bundled"); printf("autoeq bundle: %d profiles\n", nb); }
        aeq_state = AQ_DONE; frame(); aeq_draw(fb); bar("AutoEq", "PEQ", 0); save("15_autoeq_incluidos_lista");
        aeq_nb = 0;
        snprintf(aeq_q, sizeof aeq_q, "Sennhiser HD6OO"); aeq_search_file(idx); aeq_state = AQ_DONE;
        cur_screen = "aeq_none"; frame(); aeq_draw(fb); bar("AutoEq", "PEQ", 0); save("07_autoeq_sin_resultados");
        /* the real HD 600 profile loaded into the PEQ */
        sep_defaults(); check(sep_read(hd600), "real AutoEq HD 600 profile reads");
        se_npre = 3; snprintf(se_presets[0], 40, "Bass+"); snprintf(se_presets[1], 40, "Moondrop Aria"); snprintf(se_presets[2], 40, "Sennheiser HD 600");
        sep_sel = 0; se_scroll = 0; cur_screen = "peq2"; frame(); sep_draw(fb, 1); bar("PEQ", "Sonido", 0); save("08_peq_con_hd600");
        /* Music: library menu, History, Most played */
        fake_lib(); fake_history(); mu_np.source = 0; mu_np_trk = -1;
        cur_screen = "music"; music_shot(PG_LIB, "", 0, "09_musica_biblioteca");
        cur_screen = "data_hist"; music_shot(PG_HISTORY, tr("Historial"), 0, "10_historial");
        music_shot(PG_HISTORY, tr("Historial"), 420, "11_historial_dias_anteriores");
        music_shot(PG_TOP, tr("Más escuchadas"), 0, "12_mas_escuchadas");
        ML = 0;
    }
    printf("%s: %d cut interface texts, %d failed checks\n", ncut || nfail ? "FAIL" : "OK", ncut, nfail);
    return ncut || nfail ? 1 : 0;
}
