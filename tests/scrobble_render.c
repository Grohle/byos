/* scrobble_render.c - Settings > Scrobbling (src/scrobble_ui.inc.c, SCR_RENDER_ONLY) on the PC as
 * 320x480 PNG, with the shell's real page renderer (sp_render) and realistic states: no key (own
 * key steps with its QR), connect, the QR sign-in waiting for the phone, connected, the account
 * with pending plays and both keys, ListenBrainz, the recent plays. Fails if a text is cut
 * (es/en/fr) or a row of lang/scrob_tr.inc.c is empty or changes its % formats.
 *   bash tests/scrobble_render.sh  ->  out/sims/scrobbling/ (or $SCR_OUT) */
#define _GNU_SOURCE
#include <ctype.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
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
    if (maxw > 0 && s && tw_n(s, size, -1) > maxw && base > 94 && base < H && strcmp(cur_screen, "recent")) { ncut++; printf("CUT [%s %s] \"%s\" (%d px in %d)\n", cur_lang, cur_screen, s, tw_n(s, size, -1), maxw); }
    return draw_text(d, x, base, s, size, col, maxw, y0, y1);
}
#define draw_text draw_text_chk
#include "scr_render_extract.inc"
enum { NP_SRC_NONE, NP_SRC_SHIM, NP_SRC_PROC, NP_SRC_LAST };
struct np_info { int source, playing, stopped; char path[400]; char title[160], artist[128], album[128]; int duration_ms, position_ms, rate, bits, channels; uint32_t track_id; int tagged; };
#define SCR_NO_THREAD 1
#define SCR_DIR "/tmp/scr_render_d"
#include "scrobble_core.inc.c"
#include "qr.inc.c"
#define ROW(t, ty, iv, op, no, f, v, g) (struct srow){ t, ty, iv, op, no, f, v, g }
#define ROWI(t, f, v, ic) (struct srow){ t, R_NAV, 0, 0, 0, f, v, 0, 0, 0, 0, ic }
#define SCR_RENDER_ONLY 1
#include "scrobble_ui.inc.c"
#undef draw_text

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
static const char *outdir(void) { return getenv("SCR_OUT") ? getenv("SCR_OUT") : "out/sims/scrobbling"; }
static void save(const char *name)
{
    static unsigned char px[W * H * 3];
    for (int i = 0; i < W * H; i++) { uint16_t p = fb[i]; px[i * 3] = (unsigned char)((p >> 11) * 255 / 31); px[i * 3 + 1] = (unsigned char)(((p >> 5) & 63) * 255 / 63); px[i * 3 + 2] = (unsigned char)((p & 31) * 255 / 31); }
    char p[300]; snprintf(p, sizeof p, "%s/%s_%s.png", outdir(), cur_lang, name);
    stbi_write_png(p, W, H, 3, px, W * 3); fake_now += 2000;      /* the next picture, 2 s later: the knobs are where they go */
}
static void fake_status(void)
{
    memset(status, 0, sizeof status);
    draw_text(status, 12, 21, "12:41", 16, 0xFFFF, 0, 0, 30);
    fill_rrect(status, 274, 9, 26, 13, 3, 0xFFFF, 255); fill_rrect(status, 276, 11, 22, 9, 2, 0, 255); fill_rrect(status, 277, 12, 16, 7, 1, 0xFFFF, 255);
    fill_rrect(status, 300, 13, 2, 5, 1, 0xFFFF, 255);
    draw_text(status, 232, 21, "76%", 15, 0xFFFF, 0, 0, 30);
}
static void shot(void (*build)(struct spage *), const char *back, float scroll, const char *scr, const char *name)
{
    struct spage pg; build(&pg); cur_screen = scr;
    sp_scroll = scroll; sp_render(fb, &pg, -1, back); sp_scroll = 0;
    save(name);
}
/* Settings: the content group with the new row (as sysset.inc.c page_root secs[3]) */
static const char *v_sync_(void) { return tr("Activado"); }
static void nop(void) {}
static void page_root_part(struct spage *p)
{
    *p = (struct spage){ "Ajustes" };
    p->secs[0] = (struct ssec){ 0, 0, { ROWI("General", nop, 0, IC_GENERAL), ROWI("Sonido", nop, 0, IC_SOUND), ROWI("Pantalla y brillo", nop, 0, IC_DISPLAY), ROWI("Batería y energía", nop, 0, IC_BATTERY) }, 4 };
    p->secs[1] = (struct ssec){ 0, 0, { ROWI("Biblioteca de música", nop, 0, IC_LIBRARY), ROWI("Scrobbling", nop, v_sc_root, IC_SCROB), ROWI("ByOS Sync", nop, v_sync_, IC_SYNC) }, 3 };
    p->secs[2] = (struct ssec){ 0, 0, { ROWI("Desarrollador", nop, 0, IC_DEV) }, 1 };
    p->nsec = 3;
}
static void set_keys(int builtin, int user)
{
    /* scr_has_builtin() reads the macros: the render build has none, so "builtin" is simulated by
     * putting a key in scr_key directly, as scr_keys_load would */
    scr_ukey[0] = scr_usecret[0] = 0; scr_key[0] = scr_secret[0] = 0; scr_key_is_user = 0;
    if (user) { snprintf(scr_ukey, sizeof scr_ukey, "8f2c1e9b07a4d35c6e81b2f09d7a3e4c"); snprintf(scr_usecret, sizeof scr_usecret, "0123456789abcdef0123456789abcdef"); }
    if (user) { snprintf(scr_key, sizeof scr_key, "%s", scr_ukey); snprintf(scr_secret, sizeof scr_secret, "%s", scr_usecret); scr_key_is_user = 1; }
    else if (builtin) { snprintf(scr_key, sizeof scr_key, "b25b959554ed76058ac220b7b2e0a026"); snprintf(scr_secret, sizeof scr_secret, "425b55975eed76058ac220b7b2e0a026"); }
}
static int check_table(void)
{
    int bad = 0;
    unsigned n = sizeof SCRTR / sizeof SCRTR[0];
    for (unsigned i = 0; i < n; i++) {
        for (unsigned j = 0; j < i; j++) if (!strcmp(SCRTR[i][0], SCRTR[j][0])) { printf("FAIL repeated key %s\n", SCRTR[i][0]); bad++; }
        char f0[16] = "", f1[16]; int k = 0;
        for (const char *p = SCRTR[i][1]; *p && k < 15; p++) if (*p == '%' && p[1]) f0[k++] = *++p;
        f0[k] = 0;
        for (int l = 0; l < LANG_N; l++) {
            const char *v = SCRTR[i][1 + l];
            if (!v || !*v) { printf("FAIL [%s] empty: %s\n", LANG_CODES[l], SCRTR[i][0]); bad++; continue; }
            k = 0; for (const char *p = v; *p && k < 15; p++) if (*p == '%' && p[1]) f1[k++] = *++p;
            f1[k] = 0;
            if (strcmp(f0, f1)) { printf("FAIL [%s] formats %s vs %s: %s\n", LANG_CODES[l], f0, f1, SCRTR[i][0]); bad++; }
            if (strcmp(tr_lang(SCRTR[i][0], l), v) && !trs_lookup(SCRTR[i][0], l)) { printf("FAIL [%s] tr_lang does not use SCRTR: %s\n", LANG_CODES[l], SCRTR[i][0]); bad++; }
        }
    }
    printf("%u keys x %d languages in SCRTR\n", n, LANG_N);
    return bad;
}
int main(void)
{
    (void)ui_lang_sys; (void)kb_cfg_height; (void)kb_cfg_numrow; (void)kb_cfg_layout; (void)kb_cfg_layouts;
    if (!text_init()) { printf("no font\n"); return 2; }
    mkdir("out/sims", 0755); mkdir(outdir(), 0755);
    int bad = check_table();
    fake_status();
    /* recent plays */
    static const char *const rp[][3] = { { "Gymnopédie No. 1", "Erik Satie", "S" }, { "So What", "Miles Davis", "S" }, { "Blue in Green", "Miles Davis", "S" },
        { "Reckoner", "Radiohead", "P" }, { "Hoppípolla", "Sigur Rós", "P" }, { "Jóga", "Björk", "S" }, { "Touch", "Daft Punk", "X" },
        { "Prelude No. 1 in C Major, BWV 846", "Kimiko Ishizaka", "S" }, { "Naima", "John Coltrane", "S" } };
    int nl = getenv("SCR_ALL") ? LANG_N : 3;
    for (int li = 0; li < nl; li++) {
        static const char *const l3[] = { "es", "en", "fr" };
        cur_lang = nl == 3 ? l3[li] : LANG_CODES[li]; ui_lang = lang_from_code(cur_lang);
        memset(&SCR, 0, sizeof SCR); SCR.lfm_on = SCR.lb_on = 1; scr_pend[0] = scr_pend[1] = 0; scr_err_code[0] = scr_err_code[1] = 0; scr_builtin_sim = 0;
        set_keys(0, 0);
        shot(page_root_part, 0, 0, "root", "01_ajustes");
        shot(page_scrob, "Ajustes", 0, "scrob", "02_scrobbling");
        /* no ByOS key in this build, no own key yet */
        shot(page_sc_lfm, "Scrobbling", 0, "nokey", "03_lastfm_sin_clave");
        shot(page_sc_ownkey, "Last.fm", 0, "own", "04_tu_clave");
        snprintf(sc_key_try, sizeof sc_key_try, "8f2c1e9b07a4d35c6e81b2f09d7a3e4c");
        shot(page_sc_ownkey, "Last.fm", 150, "own2", "05_tu_clave_escrita");
        sc_key_try[0] = 0;
        /* own key saved: connect */
        set_keys(0, 1);
        shot(page_sc_lfm, "Scrobbling", 0, "connect", "06_lastfm_conectar");
        scr_auth = SA_WAIT; snprintf(scr_auth_url, sizeof scr_auth_url, "https://www.last.fm/api/auth/?api_key=%s&token=%s", scr_key, "0123456789abcdef0123456789abcdef");
        fake_now = 5e6 + 1200;
        shot(page_sc_signin, "Last.fm", 0, "qr", "07_lastfm_qr");
        scr_auth = SA_OK; snprintf(SCR.lfm_user, sizeof SCR.lfm_user, "grohle"); snprintf(SCR.lfm_sk, sizeof SCR.lfm_sk, "sk");
        shot(page_sc_signin, "Last.fm", 0, "ok", "08_lastfm_conectado");
        /* the account, with plays waiting and both keys (a future build with the ByOS key) */
        scr_auth = SA_IDLE; scr_pend[0] = 3; scr_last_ok[0] = fake_now - 7 * 60000; scr_err_code[0] = SCE_NET;
        shot(page_sc_lfm, "Scrobbling", 0, "acct", "09_lastfm_cuenta");
        scr_builtin_sim = 1;                     /* a later build with the ByOS key too: the switch */
        shot(page_sc_lfm, "Scrobbling", 400, "acct2", "10_lastfm_cuenta_dos_claves");
        scr_err_code[0] = 0;
        /* a build with the ByOS key: the plain connect page (the default path later) */
        SCR.lfm_sk[0] = 0; set_keys(1, 0);
        shot(page_sc_lfm, "Scrobbling", 0, "bykey", "11_lastfm_clave_byos");
        scr_auth = SA_ERR; snprintf(scr_auth_msg, sizeof scr_auth_msg, "SCR_ERR_EXPIRED");
        shot(page_sc_signin, "Last.fm", 0, "err", "12_lastfm_error");
        scr_auth = SA_IDLE;
        /* ListenBrainz */
        shot(page_sc_lb, "Scrobbling", 0, "lb", "13_listenbrainz");
        snprintf(SCR.lb_token, sizeof SCR.lb_token, "t"); snprintf(SCR.lb_user, sizeof SCR.lb_user, "grohle"); scr_last_ok[1] = fake_now - 40000;
        shot(page_sc_lb, "Scrobbling", 0, "lb2", "14_listenbrainz_cuenta");
        /* both on, recent plays */
        snprintf(SCR.lfm_sk, sizeof SCR.lfm_sk, "sk"); scr_pend[0] = 2; scr_pend[1] = 2;
        shot(page_scrob, "Ajustes", 0, "scrob2", "15_scrobbling_conectado");
        scr_nrec = (int)(sizeof rp / sizeof rp[0]);
        for (int i = 0; i < scr_nrec; i++) {
            memset(&scr_rec[i], 0, sizeof scr_rec[i]);
            snprintf(scr_rec[i].title, sizeof scr_rec[i].title, "%s", rp[i][0]); snprintf(scr_rec[i].artist, sizeof scr_rec[i].artist, "%s", rp[i][1]);
            scr_rec[i].st[0] = rp[i][2][0]; scr_rec[i].st[1] = rp[i][2][0] == 'X' ? 'S' : rp[i][2][0];
        }
        shot(page_sc_recent, "Scrobbling", 0, "recent", "16_recientes");
    }
    printf("%s: %d cut texts, %d table problems\n", ncut || bad ? "FAIL" : "OK", ncut, bad);
    return ncut || bad ? 1 : 0;
}
