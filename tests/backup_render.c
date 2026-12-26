/* backup_render.c - Ajustes > General > Copia de seguridad (src/backup.inc.c, BAK_RENDER_ONLY) on
 * the PC as 320x480 PNG with the shell's real page renderer (sp_render): General with the new row,
 * the page without a card, with no copies, with copies (yours, automatic, the one kept before a
 * restore) and accounts on. Fails if a text is cut (es/en/fr; BAK_ALL=1: the 13 languages) or a
 * row of lang/backup_tr.inc.c is empty, repeated or changes its % formats.
 *   bash tests/backup_render.sh  ->  out/sims/backup/ (or $BAK_OUT) */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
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
#define HM_SB_H 30
struct sprite { int w, h; uint16_t *rgb; uint8_t *a; };
static inline uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }
static uint16_t fb[W * H], status[W * H], *fr1 = status;
static double fake_now = 5e6;
static double now_ms(void) { return fake_now; }
static void lg(const char *f, ...) { (void)f; }
static int load_sprite(const char *n, struct sprite *s) { (void)n; (void)s; return 0; }
static void blit(uint16_t *d, const struct sprite *s, int x, int y, int k, int a) { (void)d; (void)s; (void)x; (void)y; (void)k; (void)a; }
static void draw_toast(uint16_t *d) { (void)d; }
static void draw_badge(uint16_t *d, float cx, float cy, float k, int n) { (void)d; (void)cx; (void)cy; (void)k; (void)n; }
static const char *v_news(void) { return 0; }
#include "motion.inc.c"
static int ss_sel_y = -1;
#include "i18n.inc.c"
#include "text.inc.c"
static int ncut; static const char *cur_lang = "", *cur_screen = "";
static int draw_text_chk(uint16_t *d, int x, int base, const char *s, int size, uint16_t col, int maxw, int y0, int y1)
{
    if (maxw > 0 && s && tw_n(s, size, -1) > maxw && base > 94 && base < H) { ncut++; printf("CUT [%s %s] \"%s\" (%d px in %d)\n", cur_lang, cur_screen, s, tw_n(s, size, -1), maxw); }
    return draw_text(d, x, base, s, size, col, maxw, y0, y1);
}
#define draw_text draw_text_chk
#include "bak_render_extract.inc"
#define T "/tmp/bak_render"
#define BAK_ROOT T "/root"
#define BAK_SD_ROOT T "/sd"
#define BAK_SD_ANY 1
#define BAK_RENDER_ONLY 1
static int bak_settings_text(char *buf, size_t cap) { (void)buf; (void)cap; return 0; }
static int bak_settings_apply(char *buf, size_t n) { (void)buf; (void)n; return 1; }
#define ROW(t, ty, iv, op, no, f, v, g) (struct srow){ t, ty, iv, op, no, f, v, g }
#define ROWI(t, f, v, ic) (struct srow){ t, R_NAV, 0, 0, 0, f, v, 0, 0, 0, 0, ic }
#include "backup.inc.c"
#undef draw_text

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
static const char *outdir(void) { return getenv("BAK_OUT") ? getenv("BAK_OUT") : "out/sims/backup"; }
static void save(const char *name)
{
    static unsigned char px[W * H * 3];
    for (int i = 0; i < W * H; i++) { uint16_t p = fb[i]; px[i * 3] = (unsigned char)((p >> 11) * 255 / 31); px[i * 3 + 1] = (unsigned char)(((p >> 5) & 63) * 255 / 63); px[i * 3 + 2] = (unsigned char)((p & 31) * 255 / 31); }
    char p[300]; snprintf(p, sizeof p, "%s/%s_%s.png", outdir(), cur_lang, name);
    stbi_write_png(p, W, H, 3, px, W * 3); fake_now += 2000;      /* the next picture, 2 s later: the knobs are where they go */
}
static void shot(void (*build)(struct spage *), const char *back, float scroll, const char *scr, const char *name)
{
    struct spage pg; build(&pg); cur_screen = scr;
    sp_scroll = scroll; sp_render(fb, &pg, -1, back); sp_scroll = 0;
    save(name);
}
static void nop(void) {}
static const char *v_lang_(void) { return LANG_NAMES[ui_lang]; }
/* General as sysset.inc.c page_general, with the new row */
static void page_general_part(struct spage *p)
{
    *p = (struct spage){ "General" };
    p->secs[0] = (struct ssec){ 0, 0, { ROWI("Información", nop, 0, 0), ROWI("Actualización de software", nop, 0, 0), ROWI("Memoria", nop, 0, 0) }, 3 };
    p->secs[1] = (struct ssec){ 0, 0, { ROWI("Fecha y hora", nop, 0, 0), ROW("Idioma", R_NAV, 0, 0, 0, nop, v_lang_, 0) }, 2 };
    p->secs[2] = (struct ssec){ 0, 0, { ROWI("Copia de seguridad", nop, v_backup, 0), ROWI("Restablecer", nop, 0, 0) }, 2 };
    p->nsec = 3;
}
static void touch(const char *name)
{
    char p[300]; snprintf(p, sizeof p, BAK_DIR "/%s", name);
    FILE *f = fopen(p, "w"); for (int i = 0; i < 300000 + (int)strlen(name) * 999; i++) fputc('x', f); fclose(f);
}
static int check_table(void)
{
    int bad = 0;
    unsigned n = sizeof BAKTR / sizeof BAKTR[0];
    for (unsigned i = 0; i < n; i++) {
        for (unsigned j = 0; j < i; j++) if (!strcmp(BAKTR[i][0], BAKTR[j][0])) { printf("FAIL repeated key %s\n", BAKTR[i][0]); bad++; }
        char f0[16] = "", f1[16]; int k = 0;
        for (const char *p = BAKTR[i][1]; *p && k < 15; p++) if (*p == '%' && p[1]) f0[k++] = *++p;
        f0[k] = 0;
        for (int l = 0; l < LANG_N; l++) {
            const char *v = BAKTR[i][1 + l];
            if (!v || !*v) { printf("FAIL [%s] empty: %s\n", LANG_CODES[l], BAKTR[i][0]); bad++; continue; }
            k = 0; for (const char *p = v; *p && k < 15; p++) if (*p == '%' && p[1]) f1[k++] = *++p;
            f1[k] = 0;
            if (strcmp(f0, f1)) { printf("FAIL [%s] formats %s vs %s: %s\n", LANG_CODES[l], f0, f1, BAKTR[i][0]); bad++; }
        }
    }
    /* the keys the page uses: translated in every language */
    static const char *const used[] = { "Copia de seguridad", "Aceptar", "Eliminar", "Ahora no", "General", "Restablecer" };
    for (unsigned i = 0; i < sizeof used / sizeof *used; i++) for (int l = 0; l < LANG_N; l++) if (!tr_lang(used[i], l)) { printf("FAIL [%s] no translation: %s\n", LANG_CODES[l], used[i]); bad++; }
    printf("%u keys x %d languages in BAKTR\n", n, LANG_N);
    return bad;
}
int main(void)
{
    (void)ui_lang_sys; (void)kb_cfg_height; (void)kb_cfg_numrow; (void)kb_cfg_layout; (void)kb_cfg_layouts;
    if (!text_init()) { printf("no font\n"); return 2; }
    setenv("TZ", "Europe/Madrid", 1); tzset();
    mkdir("out/sims", 0755); mkdir(outdir(), 0755);
    int bad = check_table();
    memset(status, 0, sizeof status);
    int nl = getenv("BAK_ALL") ? LANG_N : 3;
    for (int li = 0; li < nl; li++) {
        static const char *const l3[] = { "es", "en", "fr" };
        cur_lang = nl == 3 ? l3[li] : LANG_CODES[li]; ui_lang = lang_from_code(cur_lang);
        if (system("rm -rf " T " && mkdir -p " T "/root/hibymod " T "/sd/ByOS/backup")) {}
        BAK.automatic = 0; BAK.secrets = 0; BAK.last = 0;
        shot(page_general_part, "Ajustes", 0, "general", "01_general");
        bak_reload(); shot(page_backup, "General", 0, "empty", "02_sin_copias");
        touch("byos-backup-20261215-1042.tar"); touch("byos-backup-auto-20261208-2100.tar"); touch("byos-backup-auto-20261201-2100.tar");
        touch("byos-backup-before-restore-20261214-1810.tar"); touch("byos-backup-20261120-0915.tar");
        BAK.automatic = 1; BAK.last = 1765791720L;   /* 15 Dec 2025 10:42 local: the "last" line */
        bak_reload(); shot(page_backup, "General", 0, "list", "03_copias");
        shot(page_backup, "General", 260, "list2", "04_copias_abajo");
        BAK.secrets = 1; shot(page_backup, "General", 0, "secrets", "05_con_cuentas");
        shot(page_general_part, "Ajustes", 0, "general2", "06_general_semanal");
    }
    if (system("rm -rf " T)) {}
    printf("%s: %d cut texts, %d table problems\n", ncut || bad ? "FAIL" : "OK", ncut, bad);
    return ncut || bad ? 1 : 0;
}
