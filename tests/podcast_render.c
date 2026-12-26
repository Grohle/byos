/* podcast_render.c - frames of the Podcasts app (src/podcast_ui.inc.c) on the PC, as PNG, to review the
 * design without the device: empty Library, Library (new episodes, shows, the now-playing card),
 * Discover, search results, a show page with episodes in every state, an episode page (resume, and
 * while it streams), Downloads; Discover from the shipped catalog (by language and category), the
 * language and category pickers, a search with the catalog's rows while the directories answer,
 * Sources, a source's list; es and en (+ de, ja for the long texts). The state (shows, covers,
 * episode states, queue, files on the card) is set up for real through the engine; the player and
 * the network are stubs. Also checks the touch zones and the 13 languages of PDTR.
 *   bash tests/podcast_render.sh  ->  out/podcast_render/ (or $PD_OUT) */
#define _GNU_SOURCE
#define PD_HOST 1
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
/* layouts that follow the screen height (hibyshell.c, since the R1 port); at H = 480 both are y */
#define YB(y) ((y) + (H - 480))
#define YM(y) ((y) + (H - 480) / 2)
#define HM_SB_H 30
struct sprite { int w, h; uint16_t *rgb; uint8_t *a; };
static double fake_ms = 1000;
static double now_ms(void) { return fake_ms; }
static void lg(const char *f, ...) { (void)f; }
static inline uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }
static inline uint16_t dim565(uint16_t p, int k) { unsigned r = (p >> 11) * k >> 5, g = ((p >> 5) & 63) * k >> 5, b = (p & 31) * k >> 5; return (uint16_t)(r << 11 | g << 5 | b); }
static inline uint16_t mix565(uint16_t c, uint16_t d, unsigned a)
{
    unsigned na = 255 - a;
    return (uint16_t)((((c >> 11) * a + (d >> 11) * na) / 255) << 11 | (((((c >> 5) & 63) * a + ((d >> 5) & 63) * na) / 255) << 5) | (((c & 31) * a + (d & 31) * na) / 255));
}
static double ease_out(double t) { return 1 - (1 - t) * (1 - t) * (1 - t); }
static uint16_t fb0[W * H], fb1[W * H], *fr0 = fb0, *fr1 = fb1;
static void fr1_copy(uint16_t *d, int y0, int y1) { memcpy(d + (size_t)y0 * W, fr1 + (size_t)y0 * W, (size_t)(y1 - y0) * W * 2); }
static char toast_msg[160];
static void draw_toast(uint16_t *d);
static void kb_draw(uint16_t *d, int pressed) { (void)d; (void)pressed; }
static void tf_draw(uint16_t *d, int x, int base, int w, const char *s, int cur, int size, uint16_t acc, int c0, int c1) { (void)d; (void)x; (void)base; (void)w; (void)s; (void)cur; (void)size; (void)acc; (void)c0; (void)c1; }
static int cur_y;
#include "motion.inc.c"
static void sb_draw(uint16_t *d, const struct fling *f, int y0, int y1, uint16_t c) { (void)d; (void)f; (void)y0; (void)y1; (void)c; }   /* still: no indicator */
#include "i18n.inc.c"
#include "text.inc.c"
#include "podcast_render_extract.inc"
static void draw_toast(uint16_t *d)
{
    if (!toast_msg[0]) return;
    int w = tw_n(toast_msg, 14, -1) + 32; if (w > W - 32) w = W - 32;
    fill_rrect(d, (W - w) / 2, 300, w, 40, 20, rgb(58, 58, 62), 245);
    draw_text(d, (W - w) / 2 + 16, 325, toast_msg, 14, 0xFFFF, w - 32, 30, H);
}
#include "freemusic_core.inc.c"
#include "podcast_net.inc.c"
/* the player: what plays now */
static struct pd_npi fake_np;
static void pd_np(struct pd_npi *o) { *o = fake_np; }
static int pd_player_send(const char *path, const char *title, int pos_ms) { (void)path; (void)title; (void)pos_ms; return 1; }
static int pd_is_playing_key(uint32_t key) { if (!key || pd_cur.key != key || !pd_cur.sent) return 0; return pd_np_is_cur(&fake_np) && fake_np.playing; }
#include "podcast_ui.inc.c"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
static const char *outdir(void) { return getenv("PD_OUT") ? getenv("PD_OUT") : "out/podcast_render"; }
static int lfails, frames;
static void save(const char *name)
{
    static unsigned char px[W * H * 3];
    for (int i = 0; i < W * H; i++) { uint16_t p = fr0[i]; px[i * 3] = (unsigned char)((p >> 11) * 255 / 31); px[i * 3 + 1] = (unsigned char)(((p >> 5) & 63) * 255 / 63); px[i * 3 + 2] = (unsigned char)((p & 31) * 255 / 31); }
    char p[300]; snprintf(p, sizeof p, "%s/%s.png", outdir(), name);
    stbi_write_png(p, W, H, 3, px, W * 3);
    frames++;
    for (int i = 0; i < fm_nhit; i++) {
        const struct fm_hit *a = &fm_hits[i];
        if (a->x0 < 0 || a->x1 > W || a->y0 < 30 || a->y1 > H || a->x0 >= a->x1 || a->y0 >= a->y1) { lfails++; printf("LAYOUT %s: zone %d kind %d (%d,%d)-(%d,%d) outside\n", name, i, a->kind, a->x0, a->y0, a->x1, a->y1); }
        for (int j = i + 1; j < fm_nhit; j++) {
            const struct fm_hit *b = &fm_hits[j];
            int ov = a->x0 < b->x1 && b->x0 < a->x1 && a->y0 < b->y1 && b->y0 < a->y1;
            int layered = b->kind == PH_MINI || b->kind == PH_MPLAY || a->kind == PH_MINI || b->kind == FH_BAR || b->kind == FH_CLEAR || b->kind == FH_CANCEL || b->kind == PH_TAB || b->kind == FH_BACK;
            if (ov && !layered) { lfails++; printf("LAYOUT %s: zones %d (kind %d) and %d (kind %d) overlap\n", name, i, a->kind, j, b->kind); }
        }
    }
}
static void status_bar(void) { for (int i = 0; i < 30 * W; i++) fr1[i] = 0; draw_text(fr1, 20, 21, "9:41", 15, 0xFFFF, 0, 0, H); draw_text(fr1, 270, 21, "87 %", 13, 0xFFFF, 0, 0, H); }
static void frame(int pg, const char *name) { pd_sp = pg == PG_ROOT ? 0 : 1; pd_stack[0] = PG_ROOT; pd_stack[1] = pg; pd_render(); save(name); }
static void cover(const char *url, int k);
/* Discover from the catalog that ships (what podcast.inc.c's pd_disc_load does) */
static void disc_from_catalog(const char *lang, char cat)
{
    pd_cat_open();
    int *ci = malloc(sizeof *ci * (size_t)(pd_C.n + 1));
    int n = pd_cat_list(&pd_C, lang, cat, pd_ulang, ci, pd_C.n);
    pd_list_begin(1, "", 2); pd_ls[1].ci = ci; pd_ls[1].n = n;
    for (int i = 0; i < n && i < 10; i++) { struct pd_dir x; pd_cat_dir(&pd_C.e[ci[i]], &x); if (i != 3) cover(x.img, i); }
}

/* covers: a few colourful 96x96 pictures, written where the engine looks for them */
static void cover(const char *url, int k)
{
    static const int pal[][6] = { { 255, 94, 58, 255, 196, 0 }, { 20, 60, 140, 90, 200, 250 }, { 30, 30, 34, 230, 60, 90 }, { 16, 110, 80, 230, 240, 120 }, { 120, 40, 180, 255, 120, 200 }, { 250, 230, 200, 40, 40, 50 }, { 0, 90, 160, 255, 255, 255 }, { 200, 30, 50, 255, 220, 150 } };
    const int *q = pal[k % 8]; uint16_t px[96 * 96];
    for (int y = 0; y < 96; y++) for (int x = 0; x < 96; x++) {
        float t = (x + y) / 190.f; int r = (int)(q[0] + (q[3] - q[0]) * t), g = (int)(q[1] + (q[4] - q[1]) * t), b = (int)(q[2] + (q[5] - q[2]) * t);
        float dx = x - 48, dy = y - 44, rr = sqrtf(dx * dx + dy * dy);
        if (k % 3 == 0 && rr < 22 && rr > 15) { r = 255; g = 255; b = 255; }
        if (k % 3 == 1 && y > 60 && y < 70 && x > 18 && x < 78) { r = q[3]; g = q[4]; b = q[5]; }
        if (k % 3 == 2 && abs(x - 48) < 14 && abs(y - 48) < 14) { r = 255 - r; g = 255 - g; b = 255 - b; }
        px[y * 96 + x] = rgb(r, g, b);
    }
    char p[300]; pd_img_path(url, ".raw", p, sizeof p);
    FILE *f = fopen(p, "wb"); if (f) { fwrite(px, 2, 96 * 96, f); fclose(f); }
}
static const char *const SHOWS[][3] = {
    { "La Ciencia de lo Cotidiano", "Radio Ejemplo", "https://pod.example/ciencia.xml" },
    { "Historia en 20 minutos", "Estudio Clío", "https://pod.example/historia.xml" },
    { "Hi-Fi Talk: audio sin humo", "Audiófilos Anónimos", "https://pod.example/hifi.xml" },
    { "Lenguas Vivas", "Instituto de Idiomas", "https://pod.example/lenguas.xml" },
    { "Noches de Jazz", "Club Azul", "https://pod.example/jazz.xml" },
    { "Tech Weekly Review", "Example Media", "https://pod.example/tech.xml" },
};
static struct pd_ep mk_ep(const char *show_url, const char *guid, const char *title, int days_ago, int dur, long long size, const char *desc)
{
    struct pd_ep e; memset(&e, 0, sizeof e);
    e.key = pd_hash2(show_url, guid); e.date = (int64_t)time(0) - days_ago * 86400 - 3600; e.dur = dur; e.size = size;
    snprintf(e.type, sizeof e.type, "audio/mpeg"); snprintf(e.title, sizeof e.title, "%s", title);
    snprintf(e.url, sizeof e.url, "https://cdn.pod.example/%s.mp3", guid); snprintf(e.desc, sizeof e.desc, "%s", desc);
    return e;
}
static void touch_file(const char *p, long long size) { char d[600]; snprintf(d, sizeof d, "%s", p); *strrchr(d, '/') = 0; pd_mkdir_p(d); FILE *f = fopen(p, "wb"); if (f) { if (size > 0) { fseek(f, size - 1, SEEK_SET); fputc(0, f); } fclose(f); } }

/* the 13 languages of PDTR: no repeated keys, every cell, the same %d/%s, glyphs in the font */
static int i18n_check(void)
{
    int nf = 0; unsigned n = sizeof PDTR / sizeof PDTR[0];
    for (unsigned i = 0; i < n; i++) {
        for (unsigned j = 0; j < i; j++) if (!strcmp(PDTR[i][0], PDTR[j][0])) { printf("FAIL repeated key %s\n", PDTR[i][0]); nf++; }
        char f0[16] = ""; int k0 = 0; const char *ref = PDTR[i][1];
        for (const char *p = ref; *p; p++) if (*p == '%' && p[1] != '%' && k0 < 15) f0[k0++] = p[1]; else if (*p == '%') p++;
        for (int l = 0; l < LANG_N; l++) {
            const char *v = PDTR[i][1 + l];
            if (!v || !*v) { printf("FAIL [%s] no translation: %s\n", LANG_CODES[l], PDTR[i][0]); nf++; continue; }
            char f1[16] = ""; int k1 = 0; for (const char *p = v; *p; p++) if (*p == '%' && p[1] != '%' && k1 < 15) f1[k1++] = p[1]; else if (*p == '%') p++;
            if (strcmp(f0, f1)) { printf("FAIL [%s] formats %s vs %s: %s\n", LANG_CODES[l], f0, f1, PDTR[i][0]); nf++; }
            const char *s = v; unsigned c;
            while ((c = utf8_next(&s))) { int gi; const stbtt_fontinfo *f = font_glyph(c, &gi); if ((!f || !gi) && c != ' ') { printf("FAIL [%s] no glyph U+%04X in %s\n", LANG_CODES[l], c, PDTR[i][0]); nf++; } }
        }
    }
    printf("%u keys x %d languages in PDTR, %d failures\n", n, LANG_N, nf);
    return nf;
}

int main(void)
{
    (void)ui_lang_sys; (void)kb_cfg_height; (void)kb_cfg_numrow; (void)kb_cfg_layout; (void)kb_cfg_layouts;
    if (!text_init()) { printf("no font (TEXT_FONT_DIRS)\n"); return 2; }
    spn_init();
    int nfail = i18n_check();
    char tmp[] = "/dev/shm/podcast_render.XXXXXX"; if (!mkdtemp(tmp)) return 2;
    snprintf(pd_root, sizeof pd_root, "%s/sd", tmp); snprintf(pd_data, sizeof pd_data, "%s/data", tmp); snprintf(pd_cint, sizeof pd_cint, "%s/cache", tmp);
    pd_mkdir_p(pd_root); pd_netbin = "/nonexistent";
    snprintf(pd_catpath, sizeof pd_catpath, "shell/podcasts/catalog.tsv");
    pd_load(); pd_dirs(); pd_threads = 1;                      /* no worker threads: nothing is fetched */
    status_bar();
    /* the directory */
    pd_ls[1].it = calloc(PD_MAXDIR, sizeof *pd_ls[1].it); pd_ls[0].it = calloc(PD_MAXDIR, sizeof *pd_ls[0].it);
    static const char *const POP[][4] = { { "Ciencia para Todos", "Divulga FM", "https://d.example/1", "312" }, { "El Podcast de Historia", "Clío Media", "https://d.example/2", "205" },
        { "Cuentos para Dormir", "Luna Producciones", "https://d.example/3", "88" }, { "Economía en Pocas Palabras", "Mercado Abierto", "https://d.example/4", "540" },
        { "Música y Memoria", "Radio Clásica", "https://d.example/5", "61" }, { "Hablemos de Cine", "Butaca 7", "https://d.example/6", "143" },
        { "Viajes Lentos", "Mochila FM", "https://d.example/7", "37" }, { "Deporte Total", "Estadio Radio", "https://d.example/8", "999" } };
    for (int i = 0; i < 8; i++) { struct pd_dir *x = &pd_ls[1].it[i]; snprintf(x->title, sizeof x->title, "%s", POP[i][0]); snprintf(x->author, sizeof x->author, "%s", POP[i][1]); snprintf(x->url, sizeof x->url, "%s", POP[i][2]); snprintf(x->img, sizeof x->img, "%s/img.png", POP[i][2]); x->neps = atoi(POP[i][3]); if (i != 5) cover(x->img, i + 2); }
    pd_ls[1].n = 8; pd_ls[1].state = 2;
    static const char *const SR[][3] = { { "Historia en 20 minutos", "Estudio Clío", "https://pod.example/historia.xml" }, { "Historias de la Historia", "Onda Pasado", "https://d.example/h2" }, { "La Historia Secreta", "Podium", "https://d.example/h3" }, { "History Extra", "Example Studios", "https://d.example/h4" } };
    for (int i = 0; i < 4; i++) { struct pd_dir *x = &pd_ls[0].it[i]; snprintf(x->title, sizeof x->title, "%s", SR[i][0]); snprintf(x->author, sizeof x->author, "%s", SR[i][1]); snprintf(x->url, sizeof x->url, "%s", SR[i][2]); snprintf(x->img, sizeof x->img, "%s/img.png", SR[i][2]); x->neps = 40 + i * 37; cover(x->img, i + 5); }
    pd_ls[0].n = 4; pd_ls[0].state = 2;

    static const int langs[] = { LANG_ES, LANG_EN, LANG_DE, LANG_JA };
    static const char *const lc[] = { "es", "en", "de", "ja" };
    for (int li = 0; li < 4; li++) {
        ui_lang = langs[li]; char n[64];
        memset(pd_f, 0, sizeof pd_f); pd_edit_e = 0; pd_editing = 0; pd_sq[0] = 0; pd_tab_t0 = -1e9;
        memset(&pd_cur, 0, sizeof pd_cur); pd_S->n = 0; pd_nup = 0; pd_nq = 0;
        /* empty Library */
        pd_tab = 0; snprintf(n, sizeof n, "%s_01_empty", lc[li]); if (li < 2) frame(PG_ROOT, n);
        /* the shows you follow */
        for (int i = 0; i < 6; i++) {
            struct pd_sub *s = pd_sub_add(pd_S, SHOWS[i][2], SHOWS[i][0], SHOWS[i][1], "");
            snprintf(s->img, sizeof s->img, "%s/cover.jpg", SHOWS[i][2]); if (i != 3) cover(s->img, i);
            s->checked = time(0) - 25 * 60; s->neps = 30 + i * 11; s->nnew = i == 0 ? 2 : i == 2 ? 1 : 0;
        }
        /* new episodes */
        free(pd_upv); pd_upv = calloc(PD_NUP, sizeof *pd_upv); pd_nup = 3;
        pd_upv[0].e = mk_ep(SHOWS[0][2], "c41", "¿Por qué el pan se pone duro? La química del almidón", 0, 1860, 29760000, ""); pd_upv[0].sub = pd_S->s[0].id;
        pd_upv[1].e = mk_ep(SHOWS[2][2], "h12", "Cables caros: lo que dicen las medidas", 1, 2700, 43200000, ""); pd_upv[1].sub = pd_S->s[2].id;
        pd_upv[2].e = mk_ep(SHOWS[1][2], "r88", "La caída de Constantinopla", 4, 1250, 20000000, ""); pd_upv[2].sub = pd_S->s[1].id;
        /* now playing: the first new episode */
        pd_cur.key = pd_upv[0].e.key; pd_cur.sent = 1; snprintf(pd_cur.title, sizeof pd_cur.title, "%s", pd_upv[0].e.title); snprintf(pd_cur.show, sizeof pd_cur.show, "%s", SHOWS[0][0]);
        snprintf(pd_cur.img, sizeof pd_cur.img, "%s", pd_S->s[0].img); snprintf(pd_cur.path, sizeof pd_cur.path, "/sd/x.mp3");
        fake_np = (struct pd_npi){ 1, 1, 0, 600000, 1860000, "/sd/x.mp3" };
        pd_q[0] = (struct pd_dl){ .key = 1, .state = PQ_RUN, .got = 12 << 20, .total = 40 << 20 }; snprintf(pd_q[0].title, sizeof pd_q[0].title, "Cables caros"); pd_nq = 1;
        snprintf(n, sizeof n, "%s_02_library", lc[li]); frame(PG_ROOT, n);
        pd_f[PG_ROOT].pos = 260; snprintf(n, sizeof n, "%s_03_library_scrolled", lc[li]); if (li == 0) frame(PG_ROOT, n);
        pd_f[PG_ROOT].pos = 0;
        /* Discover */
        pd_tab = 1; snprintf(n, sizeof n, "%s_04_discover", lc[li]); frame(PG_ROOT, n);
        /* search */
        pd_tab = 0; pd_edit_e = 1; snprintf(pd_sq, sizeof pd_sq, "historia"); snprintf(n, sizeof n, "%s_05_search", lc[li]); if (li < 2) frame(PG_ROOT, n);
        pd_edit_e = 0; pd_sq[0] = 0;
        /* a show page: episodes in every state */
        pd_sid = pd_S->s[0].id; snprintf(pd_surl, sizeof pd_surl, "%s", SHOWS[0][2]);
        memset(&pd_spre, 0, sizeof pd_spre); memset(&pd_sf, 0, sizeof pd_sf);
        snprintf(pd_sf.title, sizeof pd_sf.title, "%s", SHOWS[0][0]); snprintf(pd_sf.author, sizeof pd_sf.author, "%s", SHOWS[0][1]); snprintf(pd_sf.img, sizeof pd_sf.img, "%s", pd_S->s[0].img);
        snprintf(pd_sf.desc, sizeof pd_sf.desc, "%s", li == 1 ? "Everyday science explained in half an hour: why bread goes stale, how a fridge works and why the sky is blue. New episode every Monday." : "La ciencia de cada día explicada en media hora: por qué el pan se pone duro, cómo funciona una nevera o por qué el cielo es azul. Nuevo episodio cada lunes.");
        if (!pd_se) pd_se = calloc(PD_MAXEP, sizeof *pd_se);
        pd_se[0] = mk_ep(SHOWS[0][2], "c41", "¿Por qué el pan se pone duro? La química del almidón", 0, 1860, 29760000, "Un viaje al interior de una barra de pan.");
        pd_se[1] = mk_ep(SHOWS[0][2], "c40", "Neveras, compresores y el ciclo del frío", 7, 2290, 36640000, "Cómo sacar el calor de una caja cerrada.");
        pd_se[2] = mk_ep(SHOWS[0][2], "c39", "El azul del cielo y la dispersión de Rayleigh", 14, 1710, 27360000, "");
        pd_se[3] = mk_ep(SHOWS[0][2], "c38", "Imanes de nevera: ¿cómo funcionan de verdad?", 21, 1540, 24640000, "");
        pd_se[4] = mk_ep(SHOWS[0][2], "c37", "Café: extracción, temperatura y molienda", 28, 2010, 32160000, "");
        pd_se[5] = mk_ep(SHOWS[0][2], "c36", "Especial: preguntas de los oyentes", 35, 3600, 57600000, "");
        pd_sn = 6;
        pd_state_set(pd_se[1].key, 1100, 2290, -1);                       /* half listened */
        pd_state_set(pd_se[2].key, 0, 1710, 1);                           /* played */
        char dl[600]; pd_paths(pd_sf.title, &pd_se[3], dl, 0, sizeof dl); touch_file(dl, 24640000);   /* downloaded */
        pd_q[1] = (struct pd_dl){ .key = pd_se[4].key, .state = PQ_RUN, .got = 14 << 20, .total = 32160000 }; snprintf(pd_q[1].title, sizeof pd_q[1].title, "%s", pd_se[4].title); snprintf(pd_q[1].show, sizeof pd_q[1].show, "%s", SHOWS[0][0]); pd_nq = 2;
        pd_shw.id = pd_sid; pd_shw.state = 2;
        snprintf(n, sizeof n, "%s_06_show", lc[li]); frame(PG_SHOW, n);
        pd_f[PG_SHOW].pos = 230; snprintf(n, sizeof n, "%s_07_show_scrolled", lc[li]); if (li == 0) frame(PG_SHOW, n);
        pd_f[PG_SHOW].pos = 0;
        /* the episode page: resume */
        pd_ee = pd_se[1]; snprintf(n, sizeof n, "%s_08_episode", lc[li]); frame(PG_EP, n);
        /* streaming: waiting for the lead */
        pd_ee = pd_se[5];
        memset(&pd_cur, 0, sizeof pd_cur); pd_cur.key = pd_se[5].key; pd_cur.waiting = 1; pd_cur.lead = 2 << 20;
        snprintf(pd_cur.title, sizeof pd_cur.title, "%s", pd_se[5].title); snprintf(pd_cur.show, sizeof pd_cur.show, "%s", SHOWS[0][0]); snprintf(pd_cur.img, sizeof pd_cur.img, "%s", pd_sf.img);
        pd_q[2] = (struct pd_dl){ .key = pd_se[5].key, .state = PQ_RUN, .stream = 1, .got = 720 << 10, .total = 57600000 }; pd_nq = 3;
        snprintf(n, sizeof n, "%s_09_episode_streaming", lc[li]); if (li < 2) frame(PG_EP, n);
        /* Downloads */
        {
            free(pd_files); pd_files = calloc(4, sizeof *pd_files); pd_nfiles = 3;
            static const char *const F3[][3] = { { "Imanes de nevera: ¿cómo funcionan de verdad?", "La Ciencia de lo Cotidiano", "24640000" }, { "Cables caros: lo que dicen las medidas", "Hi-Fi Talk audio sin humo", "43200000" }, { "La caída de Constantinopla", "Historia en 20 minutos", "20000000" } };
            for (int i = 0; i < 3; i++) { snprintf(pd_files[i].title, sizeof pd_files[i].title, "%s", F3[i][0]); snprintf(pd_files[i].show, sizeof pd_files[i].show, "%s", F3[i][1]); pd_files[i].size = atoll(F3[i][2]); }
            pd_q[0].state = PQ_FAIL; pd_q[0].err = 1; snprintf(pd_q[0].show, sizeof pd_q[0].show, "%s", SHOWS[2][0]);
        }
        memset(&pd_cur, 0, sizeof pd_cur);
        snprintf(n, sizeof n, "%s_10_downloads", lc[li]); if (li < 2) frame(PG_DLS, n);
        pd_nq = 0;
        /* the catalog, sources, pickers (es, en; de for the long help texts) */
        if (li < 3) {
            static struct pd_dir keep0[4], keep1[8]; memcpy(keep0, pd_ls[0].it, sizeof keep0); memcpy(keep1, pd_ls[1].it, sizeof keep1);
            memset(&pd_cur, 0, sizeof pd_cur); pd_sp = 0; memset(pd_f, 0, sizeof pd_f);
            snprintf(pd_ulang, sizeof pd_ulang, "%s", lc[li]);
            pd_SR_ok = 1; pd_srcs_default(&pd_SR);
            pd_src_add(&pd_SR, "Radio France", "https://www.radiofrance.fr/podcasts.opml");
            pd_src_add(&pd_SR, "", "https://lists.example.org/mis-podcasts.txt");
            if (li < 2) {
                disc_from_catalog(lc[li], 0);
                pd_tab = 1; snprintf(n, sizeof n, "%s_11_discover_catalog", lc[li]); frame(PG_ROOT, n);
                pd_f[PG_ROOT].pos = 330; snprintf(n, sizeof n, "%s_12_discover_catalog_rows", lc[li]); frame(PG_ROOT, n);
                pd_f[PG_ROOT].pos = 0;
                pd_SR.filt = 1; snprintf(pd_SR.lang, sizeof pd_SR.lang, "fr"); pd_SR.cat = 'h'; disc_from_catalog("fr", 'h');
                snprintf(n, sizeof n, "%s_13_discover_french_history", lc[li]); frame(PG_ROOT, n);
                pd_pick_mode = 0; snprintf(n, sizeof n, "%s_14_pick_language", lc[li]); frame(PG_DPICK, n);
                pd_pick_mode = 1; snprintf(n, sizeof n, "%s_15_pick_category", lc[li]); frame(PG_DPICK, n);
                pd_f[PG_DPICK].pos = 400; snprintf(n, sizeof n, "%s_16_pick_category_end", lc[li]); if (li == 0) frame(PG_DPICK, n);
                pd_f[PG_DPICK].pos = 0; pd_SR.filt = 0;
                /* search: the catalog's rows at once, the directories still answering */
                pd_tab = 0; pd_edit_e = 1; snprintf(pd_sq, sizeof pd_sq, "%s", li ? "history" : "historia");
                { unsigned g = pd_list_begin(0, pd_sq, 1); (void)g; int idx[40]; int m = pd_cat_search(&pd_C, pd_sq, pd_ulang, idx, 40); for (int i = 0; i < m; i++) { pd_cat_dir(&pd_C.e[idx[i]], &pd_ls[0].it[i]); if (i % 3) cover(pd_ls[0].it[i].img, i); } pd_ls[0].n = m; }
                snprintf(n, sizeof n, "%s_17_search_catalog", lc[li]); frame(PG_ROOT, n);
                pd_f[PG_ROOT].pos = 64 * pd_ls[0].n - 200; if (pd_f[PG_ROOT].pos < 0) pd_f[PG_ROOT].pos = 0;
                snprintf(n, sizeof n, "%s_18_search_catalog_more", lc[li]); frame(PG_ROOT, n);
                pd_f[PG_ROOT].pos = 0; pd_edit_e = 0; pd_sq[0] = 0;
            }
            /* Sources */
            pd_SR.on[PDS_APPLE] = 0;
            snprintf(n, sizeof n, "%s_19_sources", lc[li]); frame(PG_SOURCES, n);
            pd_f[PG_SOURCES].pos = 220; snprintf(n, sizeof n, "%s_20_sources_scrolled", lc[li]); frame(PG_SOURCES, n);
            pd_f[PG_SOURCES].pos = 0;
            /* a source's list: loading, then its shows */
            snprintf(pd_list_name, sizeof pd_list_name, "Radio France");
            pd_list_begin(2, pd_SR.s[0].url, 1);
            snprintf(n, sizeof n, "%s_21_source_loading", lc[li]); if (li == 0) frame(PG_SRCLIST, n);
            { static const char *const RF[][2] = { { "Les Pieds sur terre", "France Culture" }, { "Affaires sensibles", "France Inter" }, { "Le Masque et la Plume", "France Inter" }, { "La Méthode scientifique", "France Culture" }, { "Les Odyssées", "France Inter" }, { "Superfail", "France Culture" } };
              for (int i = 0; i < 6; i++) { struct pd_dir *x = &pd_ls[2].it[i]; memset(x, 0, sizeof *x); snprintf(x->title, sizeof x->title, "%s", RF[i][0]); snprintf(x->author, sizeof x->author, "%s", RF[i][1]); snprintf(x->url, sizeof x->url, "https://radiofrance.example/%d.xml", i); snprintf(x->img, sizeof x->img, "https://radiofrance.example/%d.jpg", i); if (i != 2) cover(x->img, i + 3); }
              pd_ls[2].n = 6; pd_ls[2].state = 2; }
            snprintf(n, sizeof n, "%s_22_source_list", lc[li]); frame(PG_SRCLIST, n);
            pd_SR.n = 0; pd_cat_close();
            /* the fixtures of the frames above, for the next language */
            free(pd_ls[1].ci); pd_ls[1].ci = 0; memcpy(pd_ls[1].it, keep1, sizeof keep1); pd_ls[1].n = 8; pd_ls[1].state = 2;
            memcpy(pd_ls[0].it, keep0, sizeof keep0); pd_ls[0].n = 4; pd_ls[0].state = 2; pd_tab = 0;
        }
    }
    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf %s", tmp); if (system(cmd)) {}
    printf("%d frames in %s; %d layout problems; %d i18n problems\n", frames, outdir(), lfails, nfail);
    return lfails || nfail ? 1 : 0;
}
