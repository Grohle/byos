/* cc_render.c - the Control Centre at rest (src/cc.inc.c), on the PC, as PNG: compact and wide player, playing,
 * paused with a long title, a button pressed, nothing playing, every control on. The whole shell is compiled as in the
 * simulator (tests/ui_sim.c), so what is drawn is what the player draws; how it moves is in tests/ui/cc*.cmds. Checks:
 *   - every set of controls that the panel accepts is inside the screen, nothing over anything else;
 *   - a module only touches its own rectangle (the dark box under the brightness of 1.2.7);
 *   - 13 languages: the captions of the controls fit their pill, the words of the modules their width.
 *   bash tests/cc_render.sh  ->  out/sims/cc/ (or $CC_OUT) */
#define SIM_NO_MAIN
#include "ui_sim.c"
static int nfail; static uint16_t scr[W * H], blur[W * H];
static void save(const uint16_t *src, const char *name)
{
    static unsigned char px[W * H * 3];
    for (int i = 0; i < W * H; i++) { uint16_t p = src[i]; px[i * 3] = (unsigned char)((p >> 11) * 255 / 31); px[i * 3 + 1] = (unsigned char)(((p >> 5) & 63) * 255 / 63); px[i * 3 + 2] = (unsigned char)((p & 31) * 255 / 31); }
    char p[300]; snprintf(p, sizeof p, "/out/%s.png", name);
    stbi_write_png(p, W, H, 3, px, W * 3);
}
static void picture(const char *lang, const char *name, int wide)
{
    char n[96]; snprintf(n, sizeof n, "%s_%s", lang, name); cc_np_wide = wide; cc_render(scr, blur); save(scr, n);
}
static void song(const char *title, const char *artist, const char *path, int playing, int rate, int bits)
{
    pthread_mutex_lock(&npx_mu); npx.source = 1; npx.playing = playing; npx.duration_ms = 412000; npx.position_ms = 151000; npx.rate = rate; npx.bits = bits; npx.channels = 2; npx.track_id = 3;
    snprintf(npx.title, sizeof npx.title, "%s", title); snprintf(npx.artist, sizeof npx.artist, "%s", artist); snprintf(npx.album, sizeof npx.album, "Album"); snprintf(npx.path, sizeof npx.path, "%s", path);
    pthread_mutex_unlock(&npx_mu); cc_pp_until = 0;
}
/* where the modules are: inside the screen and apart */
static void places(const char *what)
{
    cc_mods();
    for (int i = 0; i < cm_n; i++) {
        const struct cc_mod *a = &cm[i];
        if (a->x < 0 || a->y < HM_SB_H || a->x + a->w > W || a->y + a->h > H - 12) { printf("FAIL: %s: module %d outside (%d,%d %dx%d)\n", what, i, a->x, a->y, a->w, a->h); nfail++; }
        for (int j = 0; j < i; j++) { const struct cc_mod *b = &cm[j]; if (a->x < b->x + b->w && b->x < a->x + a->w && a->y < b->y + b->h && b->y < a->y + a->h) { printf("FAIL: %s: modules %d and %d one over the other\n", what, i, j); nfail++; } }
    }
}
/* painting a module again changes nothing outside it */
static void borders(const char *what)
{
    static uint16_t d[W * H]; cc_render(scr, blur);
    for (int i = 0; i < cm_n; i++) {
        const struct cc_mod *m = &cm[i]; int out = 0; memset(d, 0x55, sizeof d); cc_mod_paint(d, blur, i);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if ((x < m->x || x >= m->x + m->w || y < m->y || y >= m->y + m->h) && d[y * W + x] != 0x5555) out++;
        if (out) { printf("FAIL: %s: module %d paints %d pixels outside its place\n", what, i, out); nfail++; }
    }
}
int main(void)
{
    sim_main = pthread_self(); sim_now = 100000; sim_ms = 1000 / 44.3; logfp = fopen("/out/shell.log", "w");
    st = calloc(1, HM_STATE_SIZE); st->magic = HM_MAGIC; st->caps = HM_CAP_ACTIVITY; ts = 1000; keys = -1; fifo = -1;
    uint16_t *fr = calloc(3, HM_FRAME_BYTES); fr0_shm = fr; fr1 = fr + W * H; fr0 = fr + 2 * W * H; fb = fr0_shm;
    if (!text_init()) { printf("no font\n"); return 2; }
    register_installed_apps(); lconf_load(); pw_load(); load_wall(); load_icons(); relabel_apps(); sim_statusbar(); sim_cover(); put_str(BL_PATH, "62\n");
    launcher_on = 1; cc_from_launcher = 1; cc_mods_rest(); cc_blur(wall, blur); cc_blur_buf = blur; cc_under = wall;
    for (int i = 0; cc_ic_name[i]; i++) { char n[32]; snprintf(n, sizeof n, "cc_%s", cc_ic_name[i]); if (!load_sprite(n, &cc_ic[i])) { printf("FAIL: no icon %s\n", n); nfail++; } }
    const int def = cc_ntiles; int sv[CT_N]; memcpy(sv, cc_tiles, sizeof sv);
    static const char *const cap[] = { "No caben más controles: quita alguno", "No disponible con la salida de línea", "Temporizador desactivado", "Reproductor ancho", "Reproductor compacto", "Bluetooth activado",
        "Bluetooth desactivado", "Ecualizador activado", "Ecualizador desactivado", "Ganancia alta", "Ganancia baja", "MSEB activado", "MSEB desactivado", "Modo Ahorro", "Modo Normal", "Solo USB: la batería no se carga",
        "Carga de la batería activada", "Modo avión activado", "Modo avión desactivado", "Wi-Fi activado", "Wi-Fi desactivado" };
    for (int l = 0; l < LANG_N; l++) {
        ui_lang = l; const char *lc = lang_code();
        song("So What", "Miles Davis", "/usr/data/mnt/sd_0/Miles Davis/Kind of Blue/01 So What.flac", 1, 96000, 24);
        picture(lc, "01_compact", 0); picture(lc, "02_wide", 1);
        if (l < 2) {
            song("Prelude No. 1 in C Major, BWV 846 (Well-Tempered Clavier)", "Kimiko Ishizaka", "/usr/data/mnt/sd_0/Bach/WTC/01.mp3", 0, 44100, 16);
            picture(lc, "03_wide_paused", 1); cc_np_pressed = 1; picture(lc, "04_wide_pressed", 1); cc_np_pressed = 0;
            npx.source = 0; npx_cov_ok = 0; picture(lc, "05_wide_nothing", 1); picture(lc, "06_compact_nothing", 0); sim_cover();
        }
        for (unsigned i = 0; i < sizeof cap / sizeof *cap; i++) { const char *s = tr(cap[i]); int w = tw_n(s, 11, -1) + 28; if (w > W - 16) { printf("FAIL: %s: caption cut: %s (%d px)\n", lc, s, w); nfail++; } }
    }
    ui_lang = 0;
    /* one control after another until there are all the ones the panel takes, both widths */
    for (int wide = 0; wide < 2; wide++) {
        int n = 0; char w[64]; cc_np_wide = wide;
        for (int k = 0; k < CT_N; k++) {
            int in = 0; for (int i = 0; i < n; i++) in |= cc_tiles[i] == k; if (in) continue;
            cc_tiles[n] = k; if (!cc_layout_fits(cc_tiles, n + 1, wide)) continue;
            cc_ntiles = ++n; snprintf(w, sizeof w, "%s, %d controls", wide ? "wide" : "compact", n); places(w);
        }
        borders(w); picture("es", wide ? "08_wide_full" : "07_compact_full", wide); printf("%s: %d controls fit\n", wide ? "wide" : "compact", n);
    }
    cc_ntiles = def; memcpy(cc_tiles, sv, sizeof sv);
    for (int wide = 0; wide < 2; wide++) { cc_np_wide = wide; places("default"); borders("default"); }
    printf("%s\n", nfail ? "FAILURES" : "OK, 0 failures"); fflush(0); _exit(nfail != 0);
}
