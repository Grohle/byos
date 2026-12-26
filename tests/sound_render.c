/* sound_render.c - Ajustes > Sonido y los editores propios de src/sound_ed.inc.c (SE_RENDER_ONLY)
 * en el PC, como PNG de 320x480: el codigo de dibujo real del shell, con datos realistas.
 * Falla (exit 1) si algun texto de la interfaz se corta ("…") en es/en/fr.
 *   bash tests/sound_render.sh  ->  out/sound_render/<lang>_<pantalla>.png (o $SE_OUT) */
#define _GNU_SOURCE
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
struct sprite { int w, h; uint16_t *rgb; uint8_t *a; };
static inline uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }
static uint16_t fb[W * H], status[W * H], *fr1 = status;
static int load_sprite(const char *n, struct sprite *s) { (void)n; (void)s; return 0; }
static void blit(uint16_t *d, const struct sprite *s, int x, int y, int k, int a) { (void)d; (void)s; (void)x; (void)y; (void)k; (void)a; }
static void draw_toast(uint16_t *d) { (void)d; }
static void sp_icon(uint16_t *d, int x, int y, int ic) { (void)d; (void)x; (void)y; (void)ic; }
static void draw_badge(uint16_t *d, float cx, float cy, float k, int n) { (void)d; (void)cx; (void)cy; (void)k; (void)n; }
static const char *v_news(void) { return 0; }
static double fake_now = 5e6;                             /* 2 s from one picture to the next: the knobs are where they go */
static double now_ms(void) { return fake_now; }
#include "motion.inc.c"
static int ss_sel_y = -1;
#include "i18n.inc.c"
#include "text.inc.c"
/* draw_text con aviso de recorte: la interfaz no debe cortar textos en es/en/fr */
static int ncut; static const char *cur_lang = "", *cur_screen = "";
static int draw_text_chk(uint16_t *d, int x, int base, const char *s, int size, uint16_t col, int maxw, int y0, int y1)
{
    if (maxw > 0 && s && tw_n(s, size, -1) > maxw && base > 94 && base < H) { ncut++; printf("CUT [%s %s] \"%s\" (%d px in %d)\n", cur_lang, cur_screen, s, tw_n(s, size, -1), maxw); }
    return draw_text(d, x, base, s, size, col, maxw, y0, y1);
}
#define draw_text draw_text_chk
#include "se_render_extract.inc"
#define SE_RENDER_ONLY 1
#include "sound_ed.inc.c"
#undef draw_text

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
static const char *outdir(void) { return getenv("SE_OUT") ? getenv("SE_OUT") : "out/sound_render"; }
static void save(const char *name)
{
    static unsigned char px[W * H * 3];
    for (int i = 0; i < W * H; i++) { uint16_t p = fb[i]; px[i * 3] = (unsigned char)((p >> 11) * 255 / 31); px[i * 3 + 1] = (unsigned char)(((p >> 5) & 63) * 255 / 63); px[i * 3 + 2] = (unsigned char)((p & 31) * 255 / 31); }
    char p[300]; snprintf(p, sizeof p, "%s/%s_%s.png", outdir(), cur_lang, name);
    stbi_write_png(p, W, H, 3, px, W * 3); fake_now += 2000;
}
/* barra de estado de HiBy (la que hay en fr1 arriba): hora, volumen, bateria */
static void fake_status(void)
{
    memset(status, 0, sizeof status);
    draw_text(status, 12, 21, "12:41", 16, 0xFFFF, 0, 0, 30);
    draw_text(status, 130, 21, "◂) 42", 15, 0xFFFF, 0, 0, 30);
    fill_rrect(status, 274, 9, 26, 13, 3, 0xFFFF, 255); fill_rrect(status, 276, 11, 22, 9, 2, 0, 255); fill_rrect(status, 277, 12, 16, 7, 1, 0xFFFF, 255);
    fill_rrect(status, 300, 13, 2, 5, 1, 0xFFFF, 255);
    draw_text(status, 232, 21, "76%", 15, 0xFFFF, 0, 0, 30);
}
static void frame(void) { memset(fb, 0, sizeof fb); se_nh = 0; }
static void bar(const char *title, const char *back, const char *right) { se_navbar(fb, tr(title), tr(back), right ? tr(right) : 0); }

/* Ajustes > Sonido con la seccion nueva (filas reales de sysset.inc.c, valores de ejemplo) */
static int v_gain = 1, v_lo = 0, v_bal = 0, v_pm = 0, v_gapless = 1, v_fade = 0;
static const char *const O_GAIN_[] = { "Baja", "Alta" }, *const O_PM_[] = { "En orden", "Repetir canción", "Aleatorio", "Repetir lista" };
static const char *v_eq_(void) { return tr("Rock"); }   /* estilo 5 */
static const char *v_yes(void) { return tr("Activado"); }
static const char *v_no(void) { return tr("Desactivado"); }
#define ROW(t, ty, iv, op, no, f, v, g) (struct srow){ t, ty, iv, op, no, f, v, g }
static void sound_page(float scroll)
{
    struct spage pg = { "Sonido" };
    pg.secs[0] = (struct ssec){ "SALIDA", "LINEOUT_HELP", { ROW("Ganancia", R_CHOICE, &v_gain, O_GAIN_, 2, 0, 0, 0), ROW("Salida de línea", R_TOGGLE, &v_lo, 0, 0, 0, 0, 0),
                                (struct srow){ "Balance", R_SLIDER, &v_bal, 0, SL_BALANCE, 0, 0, 0, -10, 10 } }, 3 };
    pg.secs[1] = (struct ssec){ "REPRODUCCIÓN", "GAPLESS_HELP", { ROW("Modo de reproducción", R_CHOICE, &v_pm, O_PM_, 4, 0, 0, 0), ROW("Sin pausas", R_TOGGLE, &v_gapless, 0, 0, 0, 0, 0),
                                ROW("Fundido", R_TOGGLE, &v_fade, 0, 0, 0, 0, 0), ROW("Más opciones", R_NAV, 0, 0, 0, 0, 0, 0) }, 4 };
    pg.secs[2] = (struct ssec){ "ECUALIZACIÓN", "SE_SOUND_HELP", { ROW("Ecualizador", R_NAV, 0, 0, 0, 0, v_eq_, 0), ROW("MSEB", R_NAV, 0, 0, 0, 0, v_yes, 0),
                                ROW("Ecualizador paramétrico", R_NAV, 0, 0, 0, 0, v_no, 0) }, 3 };
    pg.nsec = 3;
    sp_scroll = scroll;
    sp_render(fb, &pg, -1, "Ajustes");
}

int main(void)
{
    (void)ui_lang_sys; (void)kb_cfg_height; (void)kb_cfg_numrow; (void)kb_cfg_layout; (void)kb_cfg_layouts;
    if (!text_init()) { printf("no font\n"); return 2; }
    mkdir(outdir(), 0755);
    fake_status();
    /* es, en, fr; con SE_ALL=1 los 13 idiomas (solo para buscar textos cortados) */
    int nl = getenv("SE_ALL") ? LANG_N : 3;
    for (int li = 0; li < nl; li++) {
        static const char *const l3[] = { "es", "en", "fr" };
        cur_lang = nl == 3 ? l3[li] : LANG_CODES[li]; ui_lang = lang_from_code(cur_lang);
        cur_screen = "sound"; sound_page(270); save("00_sonido");
        /* ecualizador: estilo Rock (curva de fabrica) */
        seq_defaults(); seq_off[0] = 0; seq_chip_x = 60; seq_drag = -1;
        cur_screen = "eq"; frame(); seq_draw(fb, 1, 5); bar("Ecualizador", "Sonido", 0); save("01_ecualizador_rock");
        /* personalizado, arrastrando 125 Hz */
        static const float cu[10] = { 4, 5, 3, 1, 0, -1, 0, 2, 3, 2 };
        for (int i = 0; i < 10; i++) seq_tab[0][i] = cu[i];
        seq_chip_x = 0; seq_drag = 2;
        cur_screen = "eq2"; frame(); seq_draw(fb, 1, 0); bar("Ecualizador", "Sonido", "Restablecer"); save("02_ecualizador_personalizado");
        seq_drag = -1;
        cur_screen = "eq3"; frame(); seq_draw(fb, 0, 0); bar("Ecualizador", "Sonido", "Restablecer"); save("03_ecualizador_apagado");
        /* MSEB */
        sem_range = 40; static const int mv[10] = { 26, 24, 20, 23, 22, 17, 20, 15, 21, 24 };
        memcpy(sem_v, mv, sizeof mv); se_npre = 2; snprintf(se_presets[0], 40, "Warm vocals"); snprintf(se_presets[1], 40, "Sundara");
        se_unsup = 0; se_scroll = 0;
        cur_screen = "mseb"; frame(); sem_draw(fb, 1, 0); bar("MSEB", "Sonido", 0); save("04_mseb");
        se_scroll = 330; cur_screen = "mseb2"; frame(); sem_draw(fb, 1, 0); bar("MSEB", "Sonido", 0); save("05_mseb_controles");
        se_scroll = (float)(sem_content_h() - (H - SE_TOP)); cur_screen = "mseb3"; frame(); sem_draw(fb, 1, 0); bar("MSEB", "Sonido", 0); save("06_mseb_preajustes");
        /* PEQ: una correccion tipo AutoEQ */
        sep_defaults();
        static const struct sep_band pb[10] = { { 105, .7f, 3.5f, 0, 1 }, { 180, 1.2f, -2.4f, 1, 1 }, { 1200, 2.f, -1.6f, 1, 1 }, { 2600, 3.5f, 2.8f, 1, 1 },
            { 3900, 4.f, -3.2f, 1, 1 }, { 5600, 5.f, 2.1f, 1, 1 }, { 7200, 6.f, -4.5f, 1, 1 }, { 9000, 2.f, 1.2f, 1, 0 }, { 11000, 1.f, 0, 1, 0 }, { 10000, .7f, -2.f, 2, 1 } };
        memcpy(sep.b, pb, sizeof pb); sep.pre = -4.6f; sep_sel = 4;
        se_npre = 3; snprintf(se_presets[0], 40, "HD600 (AutoEQ)"); snprintf(se_presets[1], 40, "Moondrop Aria"); snprintf(se_presets[2], 40, "Bass+");
        se_scroll = 0; cur_screen = "peq"; frame(); sep_draw(fb, 1); bar("PEQ", "Sonido", 0); save("07_peq");
        se_scroll = 300; cur_screen = "peq2"; frame(); sep_draw(fb, 1); bar("PEQ", "Sonido", 0); save("08_peq_banda");
        se_scroll = (float)(sep_content_h() - (H - SE_TOP)); cur_screen = "peq3"; frame(); sep_draw(fb, 1); bar("PEQ", "Sonido", 0); save("09_peq_preajustes");
        /* libreria antigua: el editor lo dice y ofrece el de HiBy */
        se_unsup = 1; se_scroll = 0; cur_screen = "old"; frame(); sem_draw(fb, 0, 0); bar("MSEB", "Sonido", 0); save("10_mseb_sin_libreria");
        se_unsup = 0;
    }
    printf("%s: %d cut interface texts\n", ncut ? "FAIL" : "OK", ncut);
    return ncut ? 1 : 0;
}
