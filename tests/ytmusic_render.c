/* ytmusic_render.c - frames of the Online Music app (src/ytmusic_ui.inc.c) on the PC, as PNG,
 * to review the design without the device: Home (shelves), Home with the mini player, Search
 * (songs and albums), an album, an artist (songs and albums), Settings and the first-run setup
 * card, in several languages. Network, threads, touch and the keyboard are stubs; the data and
 * thumbnails are examples.
 *   bash tests/ytmusic_render.sh  ->  out/ytmusic_render/ (or $YTM_OUT) */
#define _GNU_SOURCE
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
#define HM_SB_H 30
struct sprite { int w, h; uint16_t *rgb; uint8_t *a; };
static double fake_ms = 1000;
static double now_ms(void) { return fake_ms; }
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
static void draw_toast(uint16_t *d) { (void)d; }
static void kb_draw(uint16_t *d, int pressed) { (void)d; (void)pressed; }
static void tf_draw(uint16_t *d, int x, int base, int w, const char *s, int cur, int size, uint16_t acc, int c0, int c1) { (void)d; (void)x; (void)base; (void)w; (void)s; (void)cur; (void)size; (void)acc; (void)c0; (void)c1; }
static int cur_y;
#include "motion.inc.c"
static void sb_draw(uint16_t *d, const struct fling *f, int y0, int y1, uint16_t c) { (void)d; (void)f; (void)y0; (void)y1; (void)c; }   /* still: no indicator */
#include "i18n.inc.c"
#include "text.inc.c"
#include "ytmusic_render_extract.inc"
#include "ytmusic_core.inc.c"
#include "ytmusic_ui.inc.c"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
static const char *outdir(void) { return getenv("YTM_OUT") ? getenv("YTM_OUT") : "out/ytmusic_render"; }
static int lfails, frames;
static int overlay_kind(int k)
{
    return k == YH_MINI || k == YH_MPLAY || k == FH_BAR || k == FH_CLEAR || k == FH_BACK ||
           k == YH_SEG || k == YH_MORE || k == YH_DET_PLAY || k == YH_DET_SHUFFLE || k == YH_SET_URL;
}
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
            if (ov && !overlay_kind(b->kind) && !overlay_kind(a->kind)) { lfails++; printf("LAYOUT %s: zones %d (kind %d) and %d (kind %d) overlap\n", name, i, a->kind, j, b->kind); }
        }
    }
}
static void status_bar(void) { for (int i = 0; i < 30 * W; i++) fr1[i] = 0; draw_text(fr1, 20, 21, "9:41", 15, 0xFFFF, 0, 0, H); draw_text(fr1, 270, 21, "87 %", 13, 0xFFFF, 0, 0, H); }

/* the provider package's texts, as the shell loads them when the app is opened; lang 0 = a
 * package that brings none (the interface must still be complete) */
static void load_service(const char *lang)
{
    static char buf[96 * 1024];
    const char *p = getenv("YTM_SVC") ? getenv("YTM_SVC") : "apps/ytmusic/service.ini";
    ym_svc_free(ym_prov.txt);
    ym_prov_paths(&ym_prov, "org.byos.onlinemusic.yt");
    snprintf(ym_prov.name, sizeof ym_prov.name, "%s", tr("Música online"));
    if (!lang) return;
    FILE *f = fopen(p, "rb");
    if (!f) { printf("cannot open %s\n", p); exit(2); }
    size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; fclose(f);
    ym_svc_parse(buf, lang, ym_prov.txt);
    if (!ym_prov.txt[YS_SOURCE] || !ym_prov.txt[YS_HELP] || !ym_prov.txt[YS_NOTICE] || !ym_prov.txt[YS_RELAY]) { printf("LAYOUT service.ini [%s] incomplete\n", lang); lfails++; }
}

static struct ym_item IT(int kind, const char *id, const char *title, const char *sub, const char *extra)
{
    struct ym_item it; memset(&it, 0, sizeof it);
    it.kind = (signed char)kind;
    snprintf(it.id, sizeof it.id, "%s", id);
    snprintf(it.title, sizeof it.title, "%s", title);
    snprintf(it.artist, sizeof it.artist, "%s", sub ? sub : "");
    snprintf(it.extra, sizeof it.extra, "%s", extra ? extra : "");
    snprintf(it.thumb, sizeof it.thumb, "https://img.example/%s", id);
    return it;
}
static struct ym_item SONG(const char *id, const char *title, const char *artist, int dur, const char *album)
{
    struct ym_item it = IT(YMK_SONG, id, title, artist, album);
    it.dur = dur;
    return it;
}
static uint16_t *fake_px(int s, int seed)
{
    uint16_t *p = malloc((size_t)s * s * 2);
    if (!p) return 0;
    static const int pal[8][3] = { { 220, 70, 90 }, { 250, 150, 60 }, { 245, 200, 80 }, { 80, 190, 120 }, { 60, 170, 210 }, { 70, 110, 220 }, { 150, 95, 215 }, { 230, 90, 160 } };
    const int *c = pal[seed & 7];
    for (int y = 0; y < s; y++) for (int x = 0; x < s; x++) {
        float fy = (float)y / s, fx = (float)x / s;
        int k = (int)(70 + 160 * (1 - fy * .8f) + 22 * sinf((fx + fy) * 6.0f + seed));
        if (k < 20) k = 20; if (k > 255) k = 255;
        int r = c[0] * k / 255, g = c[1] * k / 255, b = c[2] * k / 255;
        float dx = fx - .5f, dy = fy - .48f;
        if (dx * dx + dy * dy < .035f) { r = 246; g = 242; b = 236; }
        p[y * s + x] = rgb(r, g, b);
    }
    return p;
}
static void seed_item(const struct ym_item *it, int big)
{
    if (!it->thumb[0]) return;
    uint16_t *px = fake_px(big ? 128 : 96, (int)(ym_hash(it->title) >> 3));
    if (px) ym_thumb_put(it->thumb, big, px);
}
static void seed_list(const struct ym_list *l)
{
    ym_thumb_clear();
    for (int i = 0; i < l->n; i++) seed_item(&l->it[i], 0);
}
static void seed_home(void)
{
    ym_thumb_clear();
    for (int s = 0; s < ym_home->nsec; s++) for (int i = 0; i < ym_home->sec[s].items.n; i++) seed_item(&ym_home->sec[s].items.it[i], 0);
}
static struct ym_home *make_home(void)
{
    struct ym_home *h = ym_home_new(); h->state = 2; h->gen = 1;
    struct ym_section *s0 = &h->sec[h->nsec++]; snprintf(s0->title, sizeof s0->title, "Escuchado hoy");
    struct ym_item a;
    a = IT(YMK_ALBUM, "MPREb_1", "Random Access Memories", "Daft Punk", "2013"); ym_list_add(&s0->items, &a);
    a = IT(YMK_PLAYLIST, "VLPL_1", "Éxitos del momento", "Radio Aurora", "50"); ym_list_add(&s0->items, &a);
    a = IT(YMK_ALBUM, "MPREb_2", "Midnights", "Taylor Swift", "2022"); ym_list_add(&s0->items, &a);
    a = IT(YMK_ARTIST, "UC_radiohead", "Radiohead", "8,4 M suscriptores", ""); ym_list_add(&s0->items, &a);
    a = IT(YMK_PLAYLIST, "VLPL_2", "Lo-fi para estudiar", "Chill Lab", "84"); ym_list_add(&s0->items, &a);
    a = IT(YMK_ALBUM, "MPREb_3", "In Rainbows", "Radiohead", "2007"); ym_list_add(&s0->items, &a);
    struct ym_section *s1 = &h->sec[h->nsec++]; snprintf(s1->title, sizeof s1->title, "Mezclas para ti");
    a = SONG("dQw4w9WgXcQ", "Get Lucky", "Daft Punk · Pharrell Williams", 248, "Random Access Memories"); ym_list_add(&s1->items, &a);
    a = SONG("kJQP7kiw5Fk", "Anti-Hero", "Taylor Swift", 200, "Midnights"); ym_list_add(&s1->items, &a);
    a = SONG("9bZkp7q19f0", "Creep", "Radiohead", 238, "Pablo Honey"); ym_list_add(&s1->items, &a);
    a = SONG("JGwWNGJdvx8", "Blinding Lights", "The Weeknd", 200, "After Hours"); ym_list_add(&s1->items, &a);
    a = SONG("OPf0YbXqDm0", "Uptown Funk", "Mark Ronson · Bruno Mars", 270, "Uptown Special"); ym_list_add(&s1->items, &a);
    a = SONG("fJ9rUzIMcZQ", "Bohemian Rhapsody", "Queen", 355, "A Night at the Opera"); ym_list_add(&s1->items, &a);
    return h;
}
static void fill_search_songs(void)
{
    ym_list_free(&ym_search.items); memset(&ym_search, 0, sizeof ym_search);
    ym_search.state = 2; ym_search.type = YMK_SONG;
    snprintf(ym_search.q, sizeof ym_search.q, "daft punk"); snprintf(ym_search.qsent, sizeof ym_search.qsent, "daft punk");
    static const char *const T[] = { "Get Lucky", "One More Time", "Instant Crush", "Around the World", "Harder, Better, Faster, Stronger", "Digital Love", "Something About Us", "Veridis Quo" };
    static const char *const S[] = { "Daft Punk · Pharrell Williams", "Daft Punk", "Daft Punk · Julian Casablancas", "Daft Punk", "Daft Punk", "Daft Punk", "Daft Punk", "Daft Punk" };
    static const int D[] = { 248, 320, 337, 429, 224, 301, 231, 345 };
    for (int i = 0; i < 8; i++) { char id[24]; snprintf(id, sizeof id, "vid%05d", i); struct ym_item it = SONG(id, T[i], S[i], D[i], "Discovery"); ym_list_add(&ym_search.items, &it); }
}
static void fill_search_albums(void)
{
    ym_list_free(&ym_search.items); memset(&ym_search, 0, sizeof ym_search);
    ym_search.state = 2; ym_search.type = YMK_ALBUM;
    snprintf(ym_search.q, sizeof ym_search.q, "daft punk"); snprintf(ym_search.qsent, sizeof ym_search.qsent, "daft punk");
    static const char *const T[] = { "Random Access Memories", "Discovery", "Homework", "TRON: Legacy", "Alive 2007" };
    static const char *const Y[] = { "2013", "2001", "1997", "2010", "2007" };
    for (int i = 0; i < 5; i++) { char id[24]; snprintf(id, sizeof id, "alb%05d", i); struct ym_item it = IT(YMK_ALBUM, id, T[i], "Daft Punk", Y[i]); ym_list_add(&ym_search.items, &it); }
}
static void fill_album(struct ym_detail *d)
{
    memset(d, 0, sizeof *d); d->state = 2; d->kind = YMK_ALBUM;
    d->hdr = IT(YMK_ALBUM, "MPREb_1", "Random Access Memories", "Daft Punk", "2013");
    static const char *const T[] = { "Give Life Back to Music", "The Game of Love", "Giorgio by Moroder", "Within", "Instant Crush", "Lose Yourself to Dance", "Touch", "Get Lucky", "Beyond", "Motherboard", "Fragments of Time", "Doin' It Right", "Contact" };
    static const int D[] = { 275, 322, 545, 228, 337, 353, 499, 248, 290, 342, 220, 251, 382 };
    for (int i = 0; i < 13; i++) { char id[24]; snprintf(id, sizeof id, "trk%05d", i); struct ym_item it = SONG(id, T[i], "Daft Punk", D[i], "Random Access Memories"); ym_list_add(&d->items, &it); }
}
static void fill_artist(struct ym_detail *d)
{
    memset(d, 0, sizeof *d); d->state = 2; d->kind = YMK_ARTIST;
    d->hdr = IT(YMK_ARTIST, "UC_radiohead", "Radiohead", "8,4 M suscriptores", "");
    static const char *const T[] = { "Creep", "Karma Police", "No Surprises", "High and Dry", "Paranoid Android", "Street Spirit (Fade Out)" };
    static const int D[] = { 238, 261, 229, 257, 387, 253 };
    for (int i = 0; i < 6; i++) { char id[24]; snprintf(id, sizeof id, "rs%05d", i); struct ym_item it = SONG(id, T[i], "Radiohead", D[i], "The Bends"); ym_list_add(&d->items, &it); }
    static const char *const A[] = { "In Rainbows", "OK Computer", "The Bends", "Pablo Honey", "A Moon Shaped Pool" };
    static const char *const Y[] = { "2007", "1997", "1995", "1993", "2016" };
    for (int i = 0; i < 5; i++) { char id[24]; snprintf(id, sizeof id, "ral%05d", i); struct ym_item it = IT(YMK_ALBUM, id, A[i], "Radiohead", Y[i]); ym_list_add(&d->items, &it); }
}
static void fill_search_artists(void)
{
    ym_list_free(&ym_search.items); memset(&ym_search, 0, sizeof ym_search);
    ym_search.state = 2; ym_search.type = YMK_ARTIST;
    snprintf(ym_search.q, sizeof ym_search.q, "radio"); snprintf(ym_search.qsent, sizeof ym_search.qsent, "radio");
    static const char *const T[] = { "Radiohead", "Radio Futura", "Radiorama", "Radio Company" };
    static const char *const S[] = { "8,4 M suscriptores", "120 K suscriptores", "35 K suscriptores", "210 K suscriptores" };
    for (int i = 0; i < 4; i++) { char id[24]; snprintf(id, sizeof id, "UCart%05d", i); struct ym_item it = IT(YMK_ARTIST, id, T[i], S[i], ""); if (i == 3) it.thumb[0] = 0; ym_list_add(&ym_search.items, &it); }
}
static void frame(int idx, const char *name)
{
    ym_sp = idx;
    ym_render_page(fr0, ym_navs[ym_sp].page, 1);
    save(name);
}
int main(void)
{
    (void)ui_lang_sys; (void)kb_cfg_height; (void)kb_cfg_numrow; (void)kb_cfg_layout; (void)kb_cfg_layouts;
    if (!text_init()) { printf("no font (TEXT_FONT_DIRS)\n"); return 2; }
    status_bar();
    ym_thumb_want_fn = 0;
    static const int langs[] = { LANG_ES, LANG_EN, LANG_FR };
    static const char *const lc[] = { "es", "en", "fr" };
    for (int li = 0; li < 3; li++) {
        ui_lang = langs[li]; char n[64];
        load_service(LANG_CODES[ui_lang]);
        for (int s = 1; s < 5; s++) ym_detail_free(&ym_navs[s].det);
        ym_list_free(&ym_search.items);
        ym_conf_default(&ym_conf);
        snprintf(ym_conf.url, sizeof ym_conf.url, "http://192.168.1.20:8765");
        ym_conf.mode = 0;
        ym_home_free(ym_home); ym_home = make_home();
        memset(&ym_now, 0, sizeof ym_now);
        memset(ym_navs, 0, sizeof ym_navs); memset(ym_f, 0, sizeof ym_f); ym_navs[0].page = YP_ROOT; ym_sp = 0;
        ym_search_tab = 0; ym_ping_state = 2;
        seed_home();
        snprintf(n, sizeof n, "%s_01_home", lc[li]); frame(0, n);
        ym_now.have = 1; ym_now.state = YM_NOW_PLAY;
        ym_now.cur = SONG("dQw4w9WgXcQ", "Get Lucky", "Daft Punk · Pharrell Williams", 248, "Random Access Memories");
        seed_item(&ym_now.cur, 0);
        snprintf(n, sizeof n, "%s_02_home_playing", lc[li]); frame(0, n);
        ym_now.state = YM_NOW_PREP; ym_now.pct = 42;
        snprintf(n, sizeof n, "%s_03_home_preparing", lc[li]); frame(0, n);
        ym_now.state = YM_NOW_PLAY;
        fill_search_songs();
        ym_navs[1].page = YP_SEARCH; ym_f[1].pos = 0; ym_navs[1].t0 = 0; ym_search_tab = 0;
        seed_list(&ym_search.items);
        snprintf(n, sizeof n, "%s_04_search_songs", lc[li]); frame(1, n);
        fill_search_albums(); ym_search_tab = 1; seed_list(&ym_search.items);
        snprintf(n, sizeof n, "%s_05_search_albums", lc[li]); frame(1, n);
        ym_navs[2].page = YP_DETAIL; ym_f[2].pos = 0; ym_navs[2].t0 = 0;
        fill_album(&ym_navs[2].det); ym_thumb_clear(); seed_item(&ym_navs[2].det.hdr, 1);
        snprintf(n, sizeof n, "%s_06_album", lc[li]); frame(2, n);
        fill_artist(&ym_navs[3].det); ym_navs[3].page = YP_DETAIL; ym_f[3].pos = 0; ym_navs[3].t0 = 0;
        ym_thumb_clear(); seed_item(&ym_navs[3].det.hdr, 1);
        for (int i = 0; i < ym_navs[3].det.items.n; i++) seed_item(&ym_navs[3].det.items.it[i], 0);
        snprintf(n, sizeof n, "%s_07_artist", lc[li]); frame(3, n);
        ym_f[3].pos = 430; snprintf(n, sizeof n, "%s_08_artist_albums", lc[li]); frame(3, n);
        ym_conf_default(&ym_conf); snprintf(ym_conf.url, sizeof ym_conf.url, "http://192.168.1.20:8765");
        ym_cache_used = 128LL << 20; ym_ping_state = 2; ym_navs[4].page = YP_SET; ym_f[4].pos = 0; ym_navs[4].t0 = 0;
        snprintf(n, sizeof n, "%s_09_settings", lc[li]); frame(4, n);
        ym_f[4].pos = 230; snprintf(n, sizeof n, "%s_09b_settings_notes", lc[li]); frame(4, n);
        /* page opened from a card: header (title, artist, card cover) while it loads, then error */
        ym_detail_free(&ym_navs[2].det); memset(&ym_navs[2].det, 0, sizeof ym_navs[2].det);
        ym_navs[2].page = YP_DETAIL; ym_f[2].pos = 0;
        ym_navs[2].det.kind = YMK_ALBUM; ym_navs[2].det.state = 1;
        ym_navs[2].det.hdr = ym_home->sec[0].items.it[2]; ym_navs[2].det.hdr.extra[0] = 0;
        snprintf(ym_navs[2].det.thumb0, sizeof ym_navs[2].det.thumb0, "%s", ym_home->sec[0].items.it[2].thumb);
        seed_home();
        snprintf(n, sizeof n, "%s_10_album_loading", lc[li]); frame(2, n);
        ym_navs[2].det.state = 3;
        snprintf(n, sizeof n, "%s_10b_album_error", lc[li]); frame(2, n);
        fill_search_artists(); ym_search_tab = 2; seed_list(&ym_search.items);
        snprintf(n, sizeof n, "%s_05b_search_artists", lc[li]); frame(1, n);
        ym_now.state = YM_NOW_ERR; snprintf(ym_now.err, sizeof ym_now.err, "space");
        ym_home->state = 3;
        { int keep = ym_home->nsec; ym_home->nsec = 0; snprintf(n, sizeof n, "%s_13_home_error_mini_error", lc[li]); frame(0, n); ym_home->nsec = keep; }
        ym_home->state = 1;
        { int keep = ym_home->nsec; ym_home->nsec = 0; ym_now.state = YM_NOW_PREP; ym_now.pct = 0; snprintf(n, sizeof n, "%s_14_home_loading", lc[li]); frame(0, n); ym_home->nsec = keep; }
        ym_home->state = 2; ym_now.state = YM_NOW_PLAY;
        ym_conf.url[0] = 0; memset(&ym_now, 0, sizeof ym_now);
        ym_now.have = 1; ym_now.state = YM_NOW_PLAY; ym_now.cur = SONG("dQw4w9WgXcQ", "Get Lucky", "Daft Punk", 248, "Random Access Memories");
        seed_item(&ym_now.cur, 0);
        ym_navs[0].page = YP_ROOT; ym_f[0].pos = 0;
        snprintf(n, sizeof n, "%s_11_direct_home", lc[li]); frame(0, n);
        ym_now.have = 0; memset(&ym_now, 0, sizeof ym_now);
        ym_conf.mode = 1; ym_conf.url[0] = 0;
        ym_home_free(ym_home); ym_home = 0;
        ym_navs[0].page = YP_ROOT; ym_f[0].pos = 0;
        snprintf(n, sizeof n, "%s_12_relay_setup", lc[li]); frame(0, n);
        if (li == 1) {      /* a provider without service.ini: generic tab label, no help, no notice */
            load_service(0);
            snprintf(n, sizeof n, "%s_15_relay_setup_no_service_texts", lc[li]); frame(0, n);
            ym_conf.mode = 0; ym_home = make_home(); seed_home();
            snprintf(n, sizeof n, "%s_16_home_no_service_texts", lc[li]); frame(0, n);
            ym_navs[4].page = YP_SET; ym_f[4].pos = 0; ym_navs[4].t0 = 0;
            snprintf(n, sizeof n, "%s_17_settings_no_service_texts", lc[li]); frame(4, n);
        }
        ym_conf.mode = 0;
    }
    ym_svc_free(ym_prov.txt);
    ym_home_free(ym_home); ym_home = 0;
    ym_list_free(&ym_search.items);
    for (int s = 1; s < 5; s++) ym_detail_free(&ym_navs[s].det);
    ym_thumb_clear();
    printf("ytmusic render: %d frames in %s, %d layout problems\n", frames, outdir(), lfails);
    return lfails != 0;
}
