/* settings.inc.c - ajustes del inicio ("Pantalla de inicio", vista previa) y selector de fondos
 * con miniaturas de las imagenes de la SD. */
#include <spawn.h>
#include <sys/wait.h>
extern char **environ;

static int run_wall(const char *in, const char *out, int w, int h)
{
    char ws[8], hs[8]; snprintf(ws, sizeof ws, "%d", w); snprintf(hs, sizeof hs, "%d", h);
    char *argv[] = { ASSETS "/hibywall", (char *)in, (char *)out, ws, hs, 0 };
    pid_t pid;
    if (posix_spawn(&pid, argv[0], 0, 0, argv, environ)) return -1;
    int stt; waitpid(pid, &stt, 0);
    return WIFEXITED(stt) ? WEXITSTATUS(stt) : -1;
}

/* ------------------------------------------------------------------ ajustes del inicio */
/* "Pantalla de inicio": pagina de Ajustes (settings_app) que se abre desde la pildora
 * "Ajustes" del modo edicion y desde Personalizar > Inicio. Cabecera con la vista previa del
 * inicio y de la pagina de widgets (miniaturas 96x144 rehechas al cambiar algo). */
static struct sprite s_title;          /* (hoja antigua; relabel_apps la libera) */
static int home_prev_ok;
static uint16_t hp_home[98 * (HP_PH + 2)], hp_wg[98 * (HP_PH + 2)];   /* miniatura con filo, ya sobre el fondo negro de Ajustes */
static void wg_compose(void);
static uint8_t *wg_rrmask(int w, int h, float r, float inset);
static int wg_page_on, wg_cache_ok;
static float wg_scroll;
static uint16_t *wg_cache;
static volatile int wg_loaded; static int hp_wait;      /* the widgets' preview was made before they had data: again when they do */
static void hp_shrink(const uint16_t *src, uint16_t *dst)
{
    static uint8_t *mo, *mi;
    if (!mo) { mo = wg_rrmask(98, HP_PH + 2, 13, 0); mi = wg_rrmask(96, HP_PH, 12, 0); }
    for (int y = 0; y < HP_PH + 2; y++) for (int x = 0; x < 98; x++) dst[y * 98 + x] = mo ? mix565(rgb(72, 72, 76), 0, mo[y * 98 + x]) : 0;
    for (int y = 0; y < HP_PH; y++) for (int x = 0; x < 96; x++) {
        int xa = x * W / 96, xb = (x + 1) * W / 96, ya = y * H / HP_PH, yb = (y + 1) * H / HP_PH, r = 0, g = 0, b = 0, n = 0;
        for (int yy = ya; yy < yb; yy++) for (int xx = xa; xx < xb; xx++) { uint16_t q = src[yy * W + xx]; r += q >> 11; g += (q >> 5) & 63; b += q & 31; n++; }
        uint16_t c = (uint16_t)((r / n) << 11 | (g / n) << 5 | (b / n)), *o = &dst[(y + 1) * 98 + x + 1];
        *o = mi ? mix565(c, *o, mi[y * 96 + x]) : c;
    }
}
static void home_prev_build(void)
{
    float s = V.scroll; int e = V.edit, pa = V.pressed_app, da = V.drag_app, hd = V.hidden_app, ha = hud_active;
    V.scroll = 0; V.edit = 0; V.pressed_app = -1; V.drag_app = V.hidden_app = -1; hud_active = 0;
    render_launcher(img_sheet, now_ms());
    V.scroll = s; V.edit = e; V.pressed_app = pa; V.drag_app = da; V.hidden_app = hd; hud_active = ha;
    hp_shrink(img_sheet, hp_home);
    /* desactivada: solo el fondo (atenuado al dibujar). Componerla volvia a cargar los widgets
     * (~600 KB y sus datos) que wg_free_all acababa de soltar */
    hp_wait = 0;
    if (!wg_page_on) hp_shrink(wall, hp_wg);
    else {
        float ws = wg_scroll; wg_scroll = 0; wg_cache_ok = 0; wg_compose(); wg_scroll = ws; hp_wait = !wg_cache_ok;
        if (!hp_wait) { memcpy(wg_cache, img_sheet, 30 * W * 2); hp_shrink(wg_cache, hp_wg); } else hp_shrink(wall, hp_wg);
    }
    wg_cache_ok = 0; have_under = 0;                   /* img_sheet reutilizado */
    home_prev_ok = 1;
}
static void hp_blit(uint16_t *d, const uint16_t *src, int x0, int y0, int dim)
{
    for (int y = 0; y < HP_PH + 2; y++) {
        int Y = y0 + y; if (Y < 0 || Y >= H) continue;
        if (!dim) { memcpy(d + Y * W + x0, src + y * 98, 98 * 2); continue; }
        for (int x = 0; x < 98; x++) d[Y * W + x0 + x] = dim565(src[y * 98 + x], 12);
    }
}
static void home_hero(uint16_t *d, int y, int h)
{
    (void)h;
    if (!home_prev_ok || (hp_wait && wg_loaded)) home_prev_build();
    int x1 = W / 2 - 98 - 15, x2 = W / 2 + 15, ty = y + 10;
    hp_blit(d, hp_home, x1, ty, 0);
    hp_blit(d, hp_wg, x2, ty, !wg_page_on);
    const char *a = tr("Inicio"), *b = wg_page_on ? tr("Widgets") : tr("Desactivado");
    int aw = tw_n(a, 13, -1), bw = tw_n(b, 13, -1); if (aw > 110) aw = 110; if (bw > 110) bw = 110;
    draw_text(d, x1 + 49 - aw / 2, ty + HP_PH + 2 + 21, a, 13, rgb(142, 142, 147), 110, 0, H);
    draw_text(d, x2 + 49 - bw / 2, ty + HP_PH + 2 + 21, b, 13, rgb(142, 142, 147), 110, 0, H);
}

static void wallpaper_picker(void);
static void sync_from_state(void);
struct spage;
static void page_home(struct spage *p);
static void open_page(void (*build)(struct spage *), const char *back);
static void fs_transition(const uint16_t *from, const uint16_t *to, int dir, float start);
/* desde la pildora "Ajustes" del modo edicion del inicio */
static void launcher_settings(void)
{
    hi_reset(); V.edit = 0; V.drag_app = -1; V.pressed_app = -1; lconf_save();
    sync_from_state(); home_prev_ok = 0;
    open_page(page_home, "Atrás");               /* entra desde la derecha sobre el inicio */
    memcpy(img_app, img_under, HM_FRAME_BYTES);  /* open_page deja su ultima imagen en img_under */
    render_launcher(img_base, now_ms());
    fs_transition(img_app, img_base, -1, 0);
    drain_until_up();
    launcher_present();
}

/* ------------------------------------------------------------------ selector de fondos */
#define MAXIMG 30
#define TW 96
#define TH HP_PH
static char img_path[MAXIMG][200];
static int nimg;
static uint16_t *thumbs[MAXIMG + 1];   /* [0] = Aurora (por defecto) */
static volatile int thumb_ready[MAXIMG + 1];

/* por defecto la carpeta Pictures de la SD (se crea si no existe); "Toda la SD" busca
 * tambien en la raiz y en las carpetas habituales de imagenes */
static int pick_all;
static void find_images(void)
{
    nimg = 0;
    mkdir("/usr/data/mnt/sd_0/Pictures", 0755);
    const char *mine[] = { "/usr/data/mnt/sd_0/Pictures", "/usr/data/hibymod/fondos", 0 };
    const char *all[] = { "/usr/data/mnt/sd_0/Pictures", "/usr/data/mnt/sd_0", "/usr/data/mnt/sd_0/Fondos", "/usr/data/mnt/sd_0/Wallpapers",
                          "/usr/data/mnt/sd_0/DCIM", "/usr/data/mnt/sd_0/DCIM/Camera", "/usr/data/mnt/sd_0/Download", "/usr/data/hibymod/fondos", 0 };
    const char **dirs = pick_all ? all : mine;
    for (int d = 0; dirs[d] && nimg < MAXIMG; d++) {
        DIR *dd = opendir(dirs[d]); if (!dd) continue;
        struct dirent *e;
        while ((e = readdir(dd)) && nimg < MAXIMG) {
            const char *n = e->d_name, *ext = strrchr(n, '.');
            if (!ext || n[0] == '.') continue;
            if (strcasecmp(ext, ".jpg") && strcasecmp(ext, ".jpeg") && strcasecmp(ext, ".png")) continue;
            snprintf(img_path[nimg++], 200, "%s/%s", dirs[d], n);
        }
        closedir(dd);
    }
}
static volatile int thumbs_busy, thumbs_stop;
static void *thumb_thread(void *arg)
{
    (void)arg; thread_nice(10);
    mkdir("/tmp/hibymod/thumbs", 0755);
    for (int i = 0; i < nimg && !thumbs_stop; i++) {
        char out[64]; snprintf(out, sizeof out, "/tmp/hibymod/thumbs/%d.raw", i);
        if (run_wall(img_path[i], out, TW, TH) == 0) {
            int f = open(out, O_RDONLY);
            if (f >= 0) { if (!thumbs[i + 1]) thumbs[i + 1] = malloc(TW * TH * 2); read(f, thumbs[i + 1], TW * TH * 2); close(f); thumb_ready[i + 1] = 1; }
            unlink(out);
        } else thumb_ready[i + 1] = -1;
    }
    thumbs_busy = 0;
    return 0;
}

#define PICK_Y 94      /* status bar and navigation bar, as every page */
static int pick_off;   /* 1: modo "elegir imagen" (sin la casilla Aurora) */
static void render_picker(uint16_t *dst, int scroll, int sel)
{
    for (int i = 0; i < W * H; i++) dst[i] = rgb(0, 0, 0);
    int n = nimg + 1 - pick_off;
    for (int k = 0; k < n; k++) {
        int i = k + pick_off, col = k % 3, row = k / 3;
        int x = 8 + col * (TW + 4), y = PICK_Y + 8 + row * (TH + 4) - scroll;
        if (y + TH < PICK_Y || y > H) continue;
        if (thumb_ready[i] == 1 && thumbs[i]) {
            for (int yy = 0; yy < TH; yy++) { int dy = y + yy; if (dy >= PICK_Y && dy < H) memcpy(dst + dy * W + x, thumbs[i] + yy * TW, TW * 2); }
        } else fill_rrect(dst, x, y, TW, TH, 6, rgb(44, 44, 48), 255);
        if (i == sel) { fill_rrect(dst, x, y, TW, TH, 6, rgb(255, 255, 255), 70); }
    }
    memcpy(dst, fr1, HM_SB_H * W * 2);
    for (int y = HM_SB_H; y < PICK_Y; y++) for (int x = 0; x < W; x++) dst[y * W + x] = y == PICK_Y - 1 ? rgb(38, 38, 40) : rgb(12, 12, 13);
    const char *ti = pick_off ? tr("Elegir imagen") : tr("Fondo de pantalla"), *cl = tr("Cerrar"), *no = tr("Sin imágenes en /Pictures");
    int tw = tw_n(ti, 17, -1); if (tw > 140) tw = 140;
    draw_text(dst, (W - tw) / 2, 68, ti, 17, 0xFFFF, 140, 0, H);
    draw_text(dst, 14, 68, pick_all ? tr("Pictures") : tr("Toda la SD"), 15, rgb(10, 132, 255), (W - tw) / 2 - 20, 0, H);
    draw_text(dst, W - 14 - tw_n(cl, 15, -1), 68, cl, 15, rgb(10, 132, 255), 0, 0, H);
    if (!nimg) draw_text(dst, (W - tw_n(no, 13, -1)) / 2, 270 - scroll, no, 13, rgb(152, 152, 159), 0, PICK_Y, H);
}

/* the grid as a list that moves (motion.inc.c); lit: the picture under the finger */
struct pickv { struct fling f; int sel, seen; };
static int pick_ready(void) { int n = 0; for (int i = 0; i <= nimg; i++) n += thumb_ready[i] != 0; return n; }
static void pick_draw(void *u, int lit)
{
    struct pickv *v = u; v->seen = pick_ready();
    render_picker(fr0, fl_px(&v->f), lit ? v->sel : -1); sb_draw(fr0, &v->f, PICK_Y, H, 0xFFFF);
}
static int picker_run(char *out, int cap);
static void wallpaper_picker(void) { picker_run(0, 0); }
/* elegir una imagen de la SD (devuelve 1 y la ruta en out) */
static int image_picker(char *out, int cap) { return picker_run(out, cap); }
static int sp_pop, sp_gone, sp_self;                           /* settings_app.inc.c: the page below shows this one going; gone home; our app */
static void fs_modal(const uint16_t *under, const uint16_t *top, int dir);      /* files.inc.c */
static int picker_run(char *out, int cap)
{
    struct pickv v = { .sel = -1 }; struct fling *f = &v.f; int shown = 0, need = 1, got = 0;
    struct ltouch lt = { .f = f, .draw = pick_draw, .u = &v, .top = PICK_Y, .self = out ? LT_OVER : sp_self, .back = 1 };
    uint16_t *keep = out ? malloc(HM_FRAME_BYTES) : 0;             /* over what it came up: it goes back down over the same */
    if (keep) memcpy(keep, fr0, HM_FRAME_BYTES);
    pick_off = out ? 1 : 0;
    pick_all = 0;
reload:
    thumbs_stop = 1; while (thumbs_busy) { struct pkt q; read_pkt(&q, 20); }     /* (the picture it is at, no more) */
    find_images();
    lg("fondos: %d imagenes", nimg);
    if (!thumbs[0]) thumbs[0] = malloc(TW * TH * 2);
    for (int y = 0; y < TH; y++) for (int x = 0; x < TW; x++) thumbs[0][y * TW + x] = 0;
    {   /* Aurora: reducir wall.raw */
        static uint16_t def[W * H]; int f = open(ASSETS "/wall.raw", O_RDONLY);
        if (f >= 0) { read(f, def, sizeof def); close(f); for (int y = 0; y < TH; y++) for (int x = 0; x < TW; x++) thumbs[0][y * TW + x] = def[(y * H / TH) * W + x * W / TW]; }
        drop_pages(def, sizeof def);
        thumb_ready[0] = 1;
    }
    for (int i = 1; i <= MAXIMG; i++) thumb_ready[i] = 0;
    thumbs_stop = 0; { pthread_t th; thumbs_busy = 1; if (pthread_create(&th, 0, thumb_thread, 0)) thumbs_busy = 0; else pthread_detach(th); }
    fl_stop(f); f->pos = 0; f->dim = H - PICK_Y; f->hi = (nimg + 1 - pick_off + 2) / 3 * (TH + 4) + PICK_Y + 8 - H; need = 1;
    if (!shown) {
        shown = 1; memcpy(img_under, fr0, HM_FRAME_BYTES); have_under = 0; render_picker(img_base, 0, -1);
        if (out) fs_modal(img_under, img_base, 1); else fs_transition(img_under, img_base, 1, 0);
        sb_flash(f);
    }
    struct pkt p;
    for (;;) {
        int mv = fl_step(f);
        if (mv || need || v.seen != pick_ready()) { need = 0; pick_draw(&v, 0); present(); }
        else if (sb_active(f) && !sb_fade(fr0, f)) { pick_draw(&v, 0); present(); }
        if (!read_pkt(&p, mv ? 0 : sb_wait(f, thumbs_busy ? 120 : 1000)) || !p.down) continue;
        const int sx = p.x, sy = p.y, col = (sx - 8) / (TW + 4), y = sy - PICK_Y - 8 + fl_px(f), i = y < 0 ? -1 : y / (TH + 4) * 3 + col + pick_off;
        int b = sy >= PICK_Y || sy < 30 ? -1 : sx > W - 90 ? 1 : sx < 110 ? 0 : -1, ok = sy >= PICK_Y && sx >= 8 && col <= 2 && i >= pick_off && i <= nimg;
        v.sel = ok ? i : -1; lt.press = ok || b >= 0;
        int r = ls_touch(&lt, sx, sy); need = 1;
        if (r == LT_HOME && !out) { sp_gone = thumbs_stop = 1; return 0; }
        if (r == LT_HOME || r == LT_BACK || (r == LT_TAP && b == 1)) break;
        if (r != LT_TAP) continue;
        if (b == 0) { pick_all = !pick_all; goto reload; }
        if (!ok) continue;
        pick_draw(&v, 1); present();
        if (out) { snprintf(out, cap, "%s", img_path[i - 1]); got = 1; break; }
        if (i == 0) { L.wall[0] = 0; unlink(ASSETS "/wall_custom.raw"); }
        else {
            toast(tr("Aplicando fondo…")); toast_now();                     /* it takes a second or two */
            int rc = run_wall(img_path[i - 1], ASSETS "/wall_custom.raw.tmp", W, H);
            if (rc != 0) { toast(rc == 3 ? tr("Imagen demasiado grande") : tr("No se pudo leer la imagen")); continue; }
            rename(ASSETS "/wall_custom.raw.tmp", ASSETS "/wall_custom.raw");
            snprintf(L.wall, sizeof L.wall, "%s", img_path[i - 1]); toast_done();
        }
        load_wall(); lconf_save();
        break;
    }
    /* esperar a que termine el hilo de miniaturas antes de liberar nada (no se libera: se reutiliza) */
    thumbs_stop = 1; memcpy(img_under, fr0, HM_FRAME_BYTES); have_under = 0;
    if (!out) sp_pop = 1; else if (keep) fs_modal(keep, img_under, -1);
    free(keep);
    return got;
}
