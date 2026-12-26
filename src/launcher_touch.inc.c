/* launcher_touch.inc.c - apertura de apps (zoom), avisos y gestos del launcher. */
static void files_app(int ix, int iy);
static int wg_page_on_now(void);
static void settings_app(int ix, int iy);
static void usbdac_app_at(int ix, int iy);
static void dac_app_at(int ix, int iy);      /* dac app (15-12): dacamp.inc.c */
static void podcasts_app_at(int ix, int iy); /* Podcasts (15-12): podcast.inc.c */
static void wireless_app_at(int ix, int iy);
static void personalize_app(int ix, int iy);
static void settings_deep_app(int ix, int iy, int start);
static void books_app_at(int ix, int iy);
static int bk_gut;
static void freemusic_app_at(int ix, int iy);
static void radio_app_at(int ix, int iy);
static void store_app(int ix, int iy);
static void run_ext_app(int a, int ix, int iy);
static void music_app(int ix, int iy);
static int mu_autonp;

/* ------------------------------------------------------------------ abrir apps */
static int nav_app;
/* pagina intermedia "Stream media" (TIDAL / Qobuz): fichas grises con iconos negros.
 * R1 V2.0: fichas 0x18E3 de (13,107) a (153,227) y (167,107) a (307,227), icono negro de TIDAL
 * (60,128) y de Qobuz (256,128), "Custom radio" debajo a la izquierda; negro entre fichas y a la derecha abajo. */
#ifdef HM_MODEL_R1
#define SK_STREAM_BLK { {60, 128}, {256, 128}, {160, 120}, {160, 330}, {240, 330} }
#define SK_STREAM_GY 120
#define SK_STREAM_TILE_Y 167                 /* centro de las fichas TIDAL (83) / Qobuz (233) */
#define SK_STREAM_TAP_X 240                  /* "Stream media" en el inicio de fabrica */
#define SK_STREAM_TAP_Y 127
#define SK_MUSIC_TAP_X 80                    /* "Music" en el inicio de fabrica */
#define SK_MUSIC_TAP_Y 127
#define SK_GEAR_X 291                        /* engranaje de la app Musica */
#define SK_GEAR_Y 60
#define SK_ROW(r) (133 + ((r) - 110) * 21 / 20)   /* filas de Play: 110/190/270 (R3 II) -> 133/217/301 */
#define SK_LIST_X 14
#else
#define SK_STREAM_BLK { {58, 150}, {210, 150}, {58, 100}, {210, 100}, {80, 380} }
#define SK_STREAM_GY 95
#define SK_STREAM_TILE_Y 140
#define SK_STREAM_TAP_X 319                  /* elemento de 1x1 oculto del tema de ByOS */
#define SK_STREAM_TAP_Y 479
#define SK_MUSIC_TAP_X 116
#define SK_MUSIC_TAP_Y 425
#define SK_GEAR_X 296
#define SK_GEAR_Y 48
#define SK_ROW(r) (r)
#define SK_LIST_X 10
#endif
static int is_stream_page(const uint16_t *img)
{
    static const int blk[][2] = SK_STREAM_BLK;
    for (unsigned i = 0; i < 5; i++) if (lum(img[blk[i][1] * W + blk[i][0]]) > 8) return 0;
    int g = lum(img[SK_STREAM_GY * W + 30]), g2 = lum(img[SK_STREAM_GY * W + 190]);
    return g > 14 && g < 40 && g2 > 14 && g2 < 40 && has_statusbar(img);
}
static int stream_launched;
/* espera a que el reproductor deje el inicio (la primera vez puede tardar en cargar) */
static int wait_left_home(int timeout_ms)
{
    double t0 = now_ms();
    while (now_ms() - t0 < timeout_ms) {
        if (!is_home(fr1)) { uint32_t c = st->cap_frames; settle(c, 60, 120); return 1; }
        msleep(10); st->shell_beat++;
    }
    return 0;
}
/* ---- editores de "Play" de HiBy (MSEB, ecualizador grafico, PEQ) desde Ajustes > Sonido.
 * Inicio de HiBy -> su app Musica -> engranaje -> Play -> la fila. Cada paso se comprueba en la
 * imagen del reproductor (fr1): la pagina principal de Musica tiene el engranaje grande arriba a
 * la derecha; Play es una lista de fichas (filas 110/190/270) separadas por negro (150/230). */
static int nav_stock_row = 110;           /* MSEB 110, Ecualizador 190, PEQ 270 */
static int fr1_bright(int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) if (lum(fr1[y * W + x]) > 150) n++;
    return n;
}
static int is_hiby_list_page(const uint16_t *img)
{
    static const int card[] = { SK_ROW(110), SK_ROW(190), SK_ROW(270) }, gap[] = { SK_ROW(150), SK_ROW(230) };
    for (int i = 0; i < 3; i++) { int l = lum(img[card[i] * W + SK_LIST_X]); if (l < 15 || l > 45) return 0; }
    for (int i = 0; i < 2; i++) if (lum(img[gap[i] * W + SK_LIST_X]) > 8) return 0;
    return has_statusbar(img);
}
/* espera (hilo de navegacion) a que fr1 muestre lo pedido (1 el engranaje de Musica, 2 la lista
 * Play) y lleve quiet ms sin cambiar; 1 si llego */
static int nav_still_until(int what, int max_ms, int quiet_ms)
{
    double t = now_ms(), q = t; uint32_t last = st->cap_frames;
    while (now_ms() - t < max_ms) {
        msleep(10); st->shell_beat++;
        if (st->cap_frames != last) { last = st->cap_frames; q = now_ms(); continue; }
        int ok = what == 1 ? fr1_bright(SK_GEAR_X - 12, SK_GEAR_Y - 12, SK_GEAR_X + 12, SK_GEAR_Y + 12) >= 120 : is_hiby_list_page(fr1);
        if (ok && now_ms() - q >= quiet_ms) return 1;
    }
    return 0;
}
static int open_stock_play_nav(void)
{
    double n0 = now_ms();
    inj_tap(SK_MUSIC_TAP_X, SK_MUSIC_TAP_Y);                /* la app Musica de HiBy */
    if (!wait_left_home(6000)) { lg("nav: la app Musica de HiBy no se abrio (inicio %d)", is_home(fr1)); return 0; }
    double n1 = now_ms();
    /* lista cuando su engranaje esta y la pantalla lleva 150 ms quieta (antes: 1,5 s fijos) */
    nav_still_until(1, 2500, 150);
    double n2 = now_ms();
    /* puede abrirse donde se dejo: atras hasta su pagina principal (la del engranaje) */
    for (int i = 0; i < 4 && fr1_bright(SK_GEAR_X - 12, SK_GEAR_Y - 12, SK_GEAR_X + 12, SK_GEAR_Y + 12) < 120; i++) { uint32_t c = st->cap_frames; inj_tap(SK_BACK_X, SK_BACK_Y); settle(c, 1200, 200); }
    if (fr1_bright(SK_GEAR_X - 12, SK_GEAR_Y - 12, SK_GEAR_X + 12, SK_GEAR_Y + 12) < 120) { lg("nav: la app Musica de HiBy no muestra su engranaje"); return 0; }
    inj_tap(SK_GEAR_X, SK_GEAR_Y);
    nav_still_until(2, 2500, 150);
    if (!is_hiby_list_page(fr1)) { lg("nav: el engranaje no abrio Play"); return 0; }
    double n3 = now_ms();
    /* su lista entra deslizandose: un toque a mitad de la animacion se pierde. Quieta, tocar, y
     * si en 1,5 s la pantalla sigue siendo la lista, otro toque */
    for (int k = 0; k < 2; k++) {
        inj_tap(160, SK_ROW(nav_stock_row));
        /* el editor tarda en cargar (MSEB ~1 s): esperar a que la lista se vaya antes de
         * repetir; un segundo toque a destiempo caia ya dentro del editor (en un control) */
        double tw = now_ms();
        while (is_hiby_list_page(fr1) && now_ms() - tw < 3500) { msleep(20); st->shell_beat++; }
        if (!is_hiby_list_page(fr1)) {
            /* el editor entra deslizandose y carga despues: esperar a que este entero (su cabecera
             * lleva el engranaje arriba a la derecha, que Play no tiene) y quieto; si no, el
             * fundido mostraba Play a medias y un fotograma partido (revisor, 12-11) */
            double tw2 = now_ms();
            while (fr1_bright(SK_GEAR_X - 12, SK_GEAR_Y - 12, SK_GEAR_X + 12, SK_GEAR_Y + 12) < 20 && now_ms() - tw2 < 4000) { msleep(20); st->shell_beat++; }
            double n4 = now_ms();
            uint32_t c2 = st->cap_frames; settle(c2, 150, 220);
            lg("nav musica: abrir %.0f, quieta %.0f, Play %.0f, editor %.0f, quieto %.0f ms", n1 - n0, n2 - n1, n3 - n2, n4 - n3, now_ms() - n4);
            return 1;
        }
        lg("nav: la fila %d de Play no respondio (intento %d)", nav_stock_row, k + 1);
    }
    return 0;
}
static int open_app_nav(void)   /* en el hilo de navegacion; pantalla congelada */
{
    struct lapp *ap = &apps[nav_app];
    uint32_t c = st->cap_frames;
#ifdef HM_MODEL_R1
    if (ap->act == ACT_MUSIC) { inj_tap(SK_MUSIC_TAP_X, SK_MUSIC_TAP_Y); return wait_left_home(2500); }   /* the stock home, not the theme dock */
#endif
    if (ap->act == ACT_TAP || ap->act == ACT_MUSIC) { inj_tap(ap->ax, ap->ay); return wait_left_home(2500); }
    if (ap->act == ACT_STREAM) {
        inj_tap(SK_STREAM_TAP_X, SK_STREAM_TAP_Y);           /* "Stream media" (oculto en el tema) */
        if (!wait_left_home(6000)) return 0;                 /* la primera vez tras arrancar tarda >2,5 s ("No se pudo abrir") */
        /* la pagina intermedia entra deslizando: tocar la casilla a mitad de la animacion se perdia
         * o se comprobaba la pagina antes de que estuviera ("No se pudo abrir" la primera vez tras
         * arrancar, aunque luego se abria). Esperar a que este quieta, tocar, y esperar a que se vaya
         * (la primera vez Qobuz tarda > 1 s); si a los 3 s sigue ahi, otro toque. */
        { double tw = now_ms(); while (!is_stream_page(fr1) && now_ms() - tw < 4000) { msleep(20); st->shell_beat++; } }
        c = st->cap_frames; settle(c, 300, 120);
        int tx = ap->ax ? 236 : 84;   /* R1: 233 / 83, within the same tiles */
        inj_tap(tx, SK_STREAM_TILE_Y);
        /* abierta = una pantalla que no es ni la intermedia ni el inicio y que sigue asi al asentarse
         * (tras tocar, HiBy puede tapar un momento la intermedia con un aviso de carga y volver a
         * ella antes de abrir el servicio: medido, fallaba a los 1,1 s y se abria a los 3 s) */
        double tw = now_ms(); int again = 0;
        while (now_ms() - tw < 12000) {
            if (!is_stream_page(fr1) && !is_home(fr1)) {
                uint32_t c2 = st->cap_frames; settle(c2, 600, 250);
                if (!is_stream_page(fr1) && !is_home(fr1)) { lg("stream: abierto en %.0f ms", now_ms() - tw); return 1; }
            }
            msleep(20); st->shell_beat++;
            if (!again && now_ms() - tw > 4000 && is_stream_page(fr1)) { again = 1; lg("stream: la casilla no respondio; otro toque"); inj_tap(tx, SK_STREAM_TILE_Y); }
        }
        lg("stream: sigue en %s tras 12 s", is_stream_page(fr1) ? "la pagina intermedia" : "el inicio");
        return 0;
    }
    if (ap->act == ACT_PLANE) { inj_swipe(300, 240, 30, 240, 5, 60); settle(c, 700, 150); return is_plane(fr1); }
    return 0;
}

static uint16_t img_app[W * H], img_base[W * H];
static int app_cache(int a, int save)
{
    char p[128]; snprintf(p, sizeof p, ASSETS "/cache/%s.raw", apps[a].id);
    if (!save) {
        int f = open(p, O_RDONLY); if (f < 0) return 0;
        ssize_t n = read(f, img_app, sizeof img_app); close(f);
        return n == (ssize_t)sizeof img_app;
    }
    /* guardar solo si cambio (evita escribir la flash en cada apertura) */
    static uint16_t old[W * H];
    int f = open(p, O_RDONLY);
    if (f >= 0) {
        ssize_t n = read(f, old, sizeof old); close(f);
        int same = n == (ssize_t)sizeof old && !memcmp(old + 30 * W, fr1 + 30 * W, (H - 30) * W * 2);
        drop_pages(old, sizeof old);           /* solo servia para comparar: fuera de la memoria */
        if (same) return 1;
    }
    mkdir(ASSETS "/cache", 0755);
    f = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f < 0) return 0;
    write(f, fr1, sizeof img_app); close(f);
    return 1;
}

/* c over d, a of 255 */
static inline uint16_t mix565(uint16_t c, uint16_t d, unsigned a)
{
    unsigned na = 255 - a;
    return (uint16_t)((((c >> 11) * a + (d >> 11) * na) / 255) << 11 | (((((c >> 5) & 63) * a + ((d >> 5) & 63) * na) / 255) << 5) | (((c & 31) * a + (d & 31) * na) / 255));
}
/* sprite escalado (vecino mas cercano) con opacidad global; para el icono que crece */
static void blit_scaled(uint16_t *dst, const struct sprite *s, int rx, int ry, int rw, int rh, int alpha)
{
    if (!s || !s->w || rw < 1 || rh < 1 || alpha <= 0) return;
    for (int y = 0; y < rh; y++) {
        int yy = ry + y; if (yy < 0 || yy >= H) continue;
        int sy = y * s->h / rh;
        for (int x = 0; x < rw; x++) {
            int xx = rx + x; if (xx < 0 || xx >= W) continue;
            int i = sy * s->w + x * s->w / rw;
            unsigned a = s->a[i] * alpha / 255; if (!a) continue;
            unsigned c = s->rgb[i], d = dst[yy * W + xx], na = 255 - a;
            dst[yy * W + xx] = (uint16_t)((((c >> 11) * a + (d >> 11) * na) / 255) << 11 | (((((c >> 5) & 63) * a + ((d >> 5) & 63) * na) / 255) << 5) | (((c & 31) * a + (d & 31) * na) / 255));
        }
    }
}

static void launch_app_body(int a, int ix, int iy);
/* abrir una app: mientras esta abierta (las propias corren aqui dentro) se ve la barra de inicio,
 * que entra al acabar el zoom de apertura */
static void app_exit_release(void);    /* syspop.inc.c: lo que la app usaba vuelve al sistema */
static void launch_app(int a, int ix, int iy)
{
    const int was = hb_self; hb_apps++; hb_self = a; hb_after = now_ms() + 330; hi_reset(); V.lift_app = -1; V.hidden_app = a;
    launch_app_body(a, ix, iy);
    V.hidden_app = -1; hb_apps--; hb_self = was;
    app_exit_release();
}
static void launch_app_body(int a, int ix, int iy)
{
    struct lapp *ap = &apps[a];
    /* apps propias: solo una abierta a la vez (la ultima queda como tarjeta de la multitarea) */
    if (ap->act == ACT_MUSIC && !strcmp(ap->id, "nowplaying")) {
        V.pressed_app = V.hidden_app = -1; render_launcher(img_base, now_ms());
        /* hoja que sube, como al abrirlo desde el mini reproductor: se cierra bajandola, asi que
         * abrirlo con el zoom de un icono mezclaba dos metaforas (revisor r2) */
        (void)ix; (void)iy; np_app_run(img_base, -2, -1); launcher_present(); return;
    }
    if (ap->act == ACT_MUSIC) { V.pressed_app = -1; last_app = a; music_app(ix, iy); return; }
    if (ap->act == ACT_FILES) { V.pressed_app = -1; last_app = a; files_app(ix, iy); return; }
    if (ap->act == ACT_SETTINGS) {       /* una sola app: el Centro de control puede pedir una pagina */
        int st = settings_start; settings_start = SET_ROOT;
        V.pressed_app = -1; last_app = a;
        if (st == SET_USB) usbdac_app_at(ix, iy); else if (st == SET_WIRELESS) wireless_app_at(ix, iy);
        else if (st == SET_PERS) personalize_app(ix, iy);
        else if (st >= SET_POWER && st <= SET_OTA) settings_deep_app(ix, iy, st);
        else settings_app(ix, iy);
        return;
    }
    if (ap->act == ACT_WIRELESS) { V.pressed_app = -1; last_app = a; wireless_app_at(ix, iy); return; }
    if (ap->act == ACT_SOON) {
        toast(tr("Radio llega en la próxima versión"));
        V.pressed_app = -1;
        double t = now_ms(); while (now_ms() - t < 1700) launcher_present();
        launcher_present();
        return;
    }
    if (ap->act == ACT_BOOKS) { V.pressed_app = -1; last_app = a; bk_gut = ap->ax == 1; books_app_at(ix, iy); return; }
    if (ap->act == ACT_FREEMUSIC) { V.pressed_app = -1; last_app = a; freemusic_app_at(ix, iy); return; }
    if (ap->act == ACT_DAC) { V.pressed_app = -1; last_app = a; dac_app_at(ix, iy); return; }   /* dac app (15-12) */
    if (ap->act == ACT_PODCASTS) { V.pressed_app = -1; last_app = a; podcasts_app_at(ix, iy); return; }   /* Podcasts (15-12) */
    if (ap->act == ACT_RADIO) { V.pressed_app = -1; last_app = a; radio_app_at(ix, iy); return; }
    if (ap->act == ACT_STORE) { V.pressed_app = -1; last_app = a; store_app(ix, iy); return; }
    if (ap->act == ACT_EXT) { V.pressed_app = -1; run_ext_app(a, ix, iy); return; }
    lg("abrir %s", ap->id);
    V.pressed_app = -1; last_app = a;
    render_launcher(img_base, now_ms());
    int have = app_cache(a, 0);
    if (!have) memset(img_app, 0, sizeof img_app);   /* las pantallas de HiBy son negras */
    if (pgv_black(img_app)) memcpy(img_app, sb_source(), HM_SB_H * W * 2);      /* (its bar, the one of now: not that of the last time, nor none) */
    nav_app = a;
    nav_start(NAV_APP);
    double t0 = now_ms();
    /* con la imagen guardada de la app (o negro): cambiar a la pantalla en vivo a mitad del zoom
     * daba un tiron mientras la app aun se dibujaba */
    app_zoom_open(img_base, img_app, ix, iy);
    int ok = nav_wait(ap->act == ACT_STREAM ? 16000 : 3000);
    if (ok == 1) {
        /* de la imagen guardada a la app en vivo con un fundido corto */
        { double tf = now_ms(); for (;;) { double t = (now_ms() - tf) / 140.0; if (t > 1) t = 1; unsigned k = (unsigned)(255 * t);
              for (int i = 0; i < W * H; i++) fr0[i] = mix565(fr1[i], img_app[i], k);
              present(); if (t >= 1) break; } }
        app_cache(a, 1);
        stream_launched = ap->act == ACT_STREAM;
        stream_orig = stream_launched;
        V.hidden_app = -1; render_launcher(img_cache_home, now_ms()); have_cache_home = 1;
        home_publish();
        launcher_on = 0; V.edit = 0;
        cmd('R');
        lg("app %s abierta en %.0f ms", ap->id, now_ms() - t0);
        return;
    }
    /* no se pudo: volver al icono */
    lg("no se pudo abrir %s", ap->id);
    app_zoom_close(img_base, img_app, ix, iy);
    if (!is_home(fr1) && !usb_lent()) { uint32_t c = st->cap_frames; inj_tap(SK_BACK_X, SK_BACK_Y); settle(c, 600, 120); }
    toast(tr("No se pudo abrir"));
    launcher_present();
}

/* ------------------------------------------------------------------ busqueda por posicion */
/* devuelve app bajo (x,y) en la pagina actual o dock; *ix,*iy = esquina del icono */
static int hit_app(int x, int y, int *ix, int *iy, int *in_dock, int *index)
{
    int top_shift = V.edit ? 22 : 0;
    for (int i = 0; i < L.dn; i++) {
        int dx, dy; dock_xy(i, L.dn, &dx, &dy);
        if (x >= dx - 6 && x < dx + L.icon + 6 && y >= dy - 6 && y < dy + L.icon + 6) { *ix = dx; *iy = dy; *in_dock = 1; *index = i; return L.dock[i]; }
    }
    int p = cur_page;
    for (int i = 0; i < L.pn[p]; i++) {
        int cx, cy; cell_xy(i, &cx, &cy); cy += top_shift;
        if (x >= cx - 8 && x < cx + L.icon + 8 && y >= cy - 6 && y < cy + L.icon + 18) { *ix = cx; *iy = cy; *in_dock = 0; *index = i; return L.page[p][i]; }
    }
    return -1;
}
/* hueco de destino para soltar una app en (x,y) */
static void drop_target(int x, int y, int *page, int *slot, int *dock)
{
    if (y >= DOCK_Y - 6) {
        int n = L.dn; for (int i = 0; i < L.dn; i++) if (L.dock[i] == V.drag_app) n--;
        if (n >= 4) { *dock = -1; *page = cur_page; *slot = L.pn[cur_page]; return; }
        int best = 0; float bd = 1e9;
        for (int i = 0; i <= n; i++) { int dx, dy; dock_xy(i, n + 1, &dx, &dy); float d = fabsf(x - (dx + L.icon / 2.f)); if (d < bd) { bd = d; best = i; } }
        *dock = best; *page = -1; *slot = -1; return;
    }
    *dock = -1; *page = cur_page;
    int top_shift = 22, cw = (W - 36) / L.cols, rowh = L.icon + 5 + 14 + 16;
    int col = (x - 18) / cw; if (col < 0) col = 0; if (col >= L.cols) col = L.cols - 1;
    int row = (y - GRID_TOP - top_shift + 8) / rowh; if (row < 0) row = 0;
    int n = L.pn[cur_page]; for (int i = 0; i < L.pn[cur_page]; i++) if (L.page[cur_page][i] == V.drag_app) n--;
    int s = row * L.cols + col; if (s > n) s = n; if (s >= per_page()) s = per_page() - 1;
    *slot = s;
}
static void remove_app_everywhere(int a)
{
    for (int p = 0; p < L.npages; p++) for (int i = 0; i < L.pn[p]; i++) if (L.page[p][i] == a) { memmove(&L.page[p][i], &L.page[p][i + 1], (L.pn[p] - i - 1) * sizeof(int)); L.pn[p]--; i--; }
    for (int i = 0; i < L.dn; i++) if (L.dock[i] == a) { memmove(&L.dock[i], &L.dock[i + 1], (L.dn - i - 1) * sizeof(int)); L.dn--; i--; }
}
/* the order of the home goes to the flash when nothing moves (writing it stops the shell for some frames) */
static double lconf_due;
static void lconf_later(void) { lconf_due = now_ms() + 700; edit_bg_ok = 0; }
static void lconf_service(void) { if (lconf_due && now_ms() > lconf_due + (home_anim() ? 2500 : 0)) { lconf_due = 0; lconf_save(); } }
static void commit_drop(void)
{
    int a = V.drag_app;
    if (a < 0) return;
    remove_app_everywhere(a);
    if (V.drag_dock >= 0 && L.dn < 4) {
        int s = V.drag_dock > L.dn ? L.dn : V.drag_dock;
        memmove(&L.dock[s + 1], &L.dock[s], (L.dn - s) * sizeof(int)); L.dock[s] = a; L.dn++;
    } else {
        int p = V.drag_slot_page < 0 ? cur_page : V.drag_slot_page;
        if (p >= L.npages) { p = L.npages; L.npages++; L.pn[p] = 0; }
        if (L.pn[p] >= per_page()) {   /* pagina llena: la ultima app pasa a la siguiente */
            int last = L.page[p][--L.pn[p]];
            int q = p + 1; if (q >= L.npages && L.npages < MAXPAGES) { L.npages++; L.pn[q] = 0; }
            if (q < L.npages) { memmove(&L.page[q][1], &L.page[q][0], L.pn[q] * sizeof(int)); L.page[q][0] = last; L.pn[q]++; }
        }
        int s = V.drag_slot > L.pn[p] ? L.pn[p] : V.drag_slot;
        memmove(&L.page[p][s + 1], &L.page[p][s], (L.pn[p] - s) * sizeof(int)); L.page[p][s] = a; L.pn[p]++;
    }
    lconf_drop_empty_pages();
    if (cur_page >= L.npages) cur_page = L.npages - 1;
    lconf_later();
}

/* ------------------------------------------------------------------ desplazamiento de pagina */
/* the pages go to `page` from where they are, with the speed (px/s) the finger left them; -1: the widgets */
static void home_go(int page, float v)
{
    if (page < -1) page = -1; if (page >= L.npages) page = L.npages - 1;
    if (page < 0 && !wg_page_on_now()) page = 0;    /* pagina de widgets desactivada: un lanzamiento no la abre */
    hs.s = spr_make(V.scroll, page * W, .42f, .82f); hs.s.v = v; hs.on = 1;
    widgets_on = page < 0; cur_page = page < 0 ? 0 : page;
}
static void home_settle(void) { if (hs.on) { hs.on = 0; V.scroll = hs.s.to; } }

static void launcher_settings(void);
static void home_switcher(int sy);
/* ---- the menu of an app (held down and let go), as in iOS: the home goes out of focus, the icon stays up and a
 * pane of glass comes out of it. Returns the row, or -1. rows: their texts; red: the one in red (-1: none) */
#define HM_ROW 44
static int home_menu(int a, int ix, int iy, const char **rows, int n, int red)
{
    uint16_t *home = img_base, *blur = img_app, *lay = img_sheet; have_under = 0; edit_bg_ok = 0;
    int hidden = V.hidden_app; V.hidden_app = a; render_launcher(home, now_ms()); V.hidden_app = hidden;
    memcpy(lay, wall, HM_SB_H * W * 2); memcpy(lay + HM_SB_H * W, home + HM_SB_H * W, (H - HM_SB_H) * W * 2);   /* what blurs is without the figures of the bar */
    glass_blur(lay, blur, 200, 256, 0, H); compose_statusbar_on(blur, blur);
    int w = 0; for (int i = 0; i < n; i++) { int tw = tw_n(rows[i], 17, -1); if (tw > w) w = tw; }
    w += 44; if (w < 176) w = 176; if (w > W - 24) w = W - 24;
    int h = n * HM_ROW + 8, below = iy + L.icon + 16 + h < H - 14, y = below ? iy + L.icon + 14 : iy - 14 - h, x = ix - 6; if (x + w > W - 12) x = W - 12 - w; if (x < 12) x = 12;
    static const struct glass g = { 7, 5, 150, 9, 13, 0, 0 };
    memcpy(lay, blur, HM_FRAME_BYTES); glass_pane(lay, blur, x, y, w, h, 20, &g, 255, 0, H);
    for (int i = 0; i < n; i++) {
        int ry = y + 4 + i * HM_ROW;
        if (i) tint_row(lay + ry * W + x + 18, lay + ry * W + x + 18, 0xFFFF, w - 36, 5);
        draw_text(lay, x + 22, ry + 28, rows[i], 17, i == red ? rgb(255, 92, 84) : 0xFFFF, w - 40, 0, H);
    }
    struct spr s = spr_make(0, 1, .42f, .66f), up = hi[a].k; double last = 0; int r = -2, press = -1; struct pkt p;
    up.to = 1.13f;
    float ax = ix + L.icon / 2.f, ay = below ? (float)(y - 8) : (float)(y + h + 8);
    for (;;) {
        float dt = mo_dt(&last); int go = spr_tick(&s, dt, .003f) | spr_tick(&up, dt, .003f);
        float u = s.x < 0 ? 0 : s.x, f = u > 1 ? 1 : u, k = .18f + .82f * u;
        mix_row(fr0, home, blur, W * H, (int)(32 * f + .5f));
        float c = L.icon / 2.f; int iw = (int)(L.icon * up.x), sh = (int)(12 * f);
        if (up.x > 1.004f) glass_shadow(fr0, (int)(ix + c - iw / 2), (int)(iy + c - iw / 2), iw, iw, iw * .2237f, 16, sh, 0, H);
        { const struct sprite *ic = apps[a].icon[2].w ? &apps[a].icon[2] : &apps[a].icon[sz_idx()]; blit_xf(fr0, ic, ix + c, iy + c, 0, up.x * L.icon / ic->w, 255, 32); }
        if (f > .02f) {
            float cx = ax + (x + w / 2.f - ax) * k, cy = ay + (y + h / 2.f - ay) * k; int al = (int)(f * 2.4f * 255);
            glass_shadow(fr0, (int)(cx - w * k / 2), (int)(cy - h * k / 2), (int)(w * k), (int)(h * k), 20 * k, 18, (int)(9 * f), 0, H);
            layer_blit(fr0, lay, x, y, w, h, 20, cx, cy, k, k, al > 255 ? 255 : al, 0, 0, H);
            if (press >= 0 && !go) for (int yy = y + 4 + press * HM_ROW; yy < y + 4 + (press + 1) * HM_ROW; yy++) tint_row(fr0 + yy * W + x + 2, fr0 + yy * W + x + 2, 0xFFFF, w - 4, 4);
        }
        present();
        if (r != -2 && !go) break;
        if (r != -2) continue;
        int got = read_pkt(&p, go ? 0 : 250);
        if (!got && !go) { last = 0; continue; }
        if (!got) continue;
        int row = cur_x >= x && cur_x < x + w && cur_y >= y + 4 && cur_y < y + 4 + n * HM_ROW ? (cur_y - y - 4) / HM_ROW : -1;
        if (p.down) { press = row; continue; }
        if (touch_cut) { press = -1; continue; }
        r = row; press = -1; up.to = 1;                            /* it goes back into the icon */
        spr_kind(&s, .30f, 1); s.to = 0; spr_kind(&up, .30f, .70f);
    }
    hi[a].k = up;
    return r;
}
static int app_uninstall_home(int a);       /* store.inc.c */
static void app_menu(int a, int ix, int iy)
{
    const char *o[3]; int n = 0, rem = app_removable(a);
    o[n++] = tr("Abrir"); o[n++] = tr("Editar pantalla de inicio");
    if (rem) o[n++] = tr("Desinstalar");
    lg("menu de app: %s", apps[a].id);
    int k = home_menu(a, ix, iy, o, n, rem ? 2 : -1);
    V.lift_app = -1;
    if (k == 0) { launch_app(a, ix, iy); return; }
    if (k == 1) V.edit = 1;
    launcher_present();
    if (k == 2 && rem) { app_uninstall_home(a); launcher_present(); }
}
static void widgets_touch(struct pkt *p);
static int wg_page_on;
static int wg_page_on_now(void) { return wg_page_on; }

/* ------------------------------------------------------------------ toque en el launcher */
/* p: primer paquete (dedo abajo). Gestiona el gesto completo.
 * An icon: a tap opens it; held, it comes up from the screen (0.42 s): letting go opens its menu, moving it or holding
 * on (1 s) starts the edit mode with the icon in the hand. In the edit mode an icon is picked up by resting on it a
 * moment; a quick swipe turns the page. Nothing here waits for an animation: the main loop goes on with it. */
#define HT_LIFT 420
#define HT_EDIT 1000
static void widgets_top(void);                             /* widgets.inc.c */
static void home_edit_end(void) { V.edit = 0; V.pressed_app = V.lift_app = -1; lconf_later(); }
static void launcher_touch(struct pkt *p)
{
    int sx = p->x, sy = p->y; double t0 = now_ms();
    /* pages on their way: the finger stops them and takes them along; nearly there, they are put in their place */
    int caught = 0;
    if (hs.on) { if (fabsf(hs.s.x - hs.s.to) > 12 && sy >= G_TOP && sy < YB(456)) { caught = 1; hs.on = 0; } else home_settle(); }
    if (caught && widgets_on) { widgets_on = 0; cur_page = 0; }
    if (widgets_on && sy >= G_TOP) { widgets_touch(p); return; }
    /* arriba del todo: centro de control del reproductor (se le devuelve la pantalla) */
    int top_act = sx < W / 2 ? G.top : G.top_r;           /* mitad izquierda / derecha */
    if (sy < G_TOP && !V.edit) {                          /* the panel or the player come down under the finger; a tap: to the top (widgets) */
        edit_bg_ok = 0;                                   /* (they use the canvas where the background waits while the icons move) */
        int moved = 0; while (read_pkt(p, 1000)) { if (!p->down) break; if (p->y - sy > 10) { moved = 1; break; } }
        if (moved && top_act == GA_PLAYER) player_from_edge(PGV_TOP, sy);
        else if (moved && top_act != GA_NONE) cc_open(sy);
        else if (!moved && !cur_down && !touch_cut && widgets_on) widgets_top();
        drain_until_up();
        return;
    }
    /* desde abajo: Now Playing (en el modo edicion: terminar de editar) */
    if (sy >= YB(456)) {
        int decided = 0; double tp = now_ms();
        while (!decided && now_ms() - tp < 1000) {
            int got = read_pkt(p, home_anim() ? 0 : 100);
            if (!cur_down) { decided = 1; break; }
            if (sy - cur_y > 12) { decided = 2; break; }
            if (abs(cur_x - sx) > 24) { decided = 1; break; }
            if (!got && home_anim()) launcher_present();
        }
        if (decided == 2) {
            lg("gesto desde abajo (launcher)");
            if (V.edit) { home_edit_end(); while (cur_down) { launcher_present(); read_pkt(p, 0); } return; }
            hi_reset();
            if (G.bottom_home == GA_HOME) home_switcher(sy);
            else if (G.bottom_home == GA_PLAYER) player_from_edge(PGV_BOTTOM, sy);
            else if (G.bottom_home == GA_CC) { drain_until_up(); cc_open(-1); }
            drain_until_up();
        }
        return;
    }
    /* botones del modo edicion */
    if (V.edit && sy >= 30 && sy < 70 && !caught) {
        while (cur_down) { read_pkt(p, 0); launcher_present(); }
        if (touch_cut) return;
        if (sx > W - 100) home_edit_end();
        else if (sx < 120) { V.edit = 0; launcher_settings(); }
        return;
    }
    int ix = 0, iy = 0, dock = 0, idx, a = caught ? -1 : hit_app(sx, sy, &ix, &iy, &dock, &idx);
    int minus = V.edit && a >= 0 && app_removable(a) && sx < ix + 20 && sy < iy + 20;
    if (a >= 0 && !V.edit) { V.pressed_app = a; launcher_present(); }
    enum { HT_PRESS, HT_PAGES, HT_DRAG, HT_NONE };
    int mode = HT_PRESS, entered = 0, from = widgets_on ? -1 : cur_page, want[3] = { 0, 0, 0 }, wrong = 0; double want_t = 0, edge_t = 0;
    float vx = 0, vy = 0; int lx = sx, ly = sy; double lt = t0;
    struct fling f = { .pos = V.scroll, .lo = !V.edit && wg_page_on ? -W : 0, .hi = (L.npages - 1) * W, .dim = W };
    fl_press(&f, sx);
    while (cur_down) {
        int got = GRABBED(mode == HT_PAGES || mode == HT_DRAG, read_pkt(p, home_anim() ? 0 : 30));
        while (got && p->down && !fake_home_req && GRABBED(mode == HT_PAGES || mode == HT_DRAG, read_pkt(p, 0))) {}          /* only the last point counts for the picture */
        if (!cur_down) break;
        double t = now_ms(); int dx = cur_x - sx, dy = cur_y - sy;
        if (got && t > lt) { float k = (float)(t - lt); vx = .5f * vx + .5f * (cur_x - lx) / k; vy = .5f * vy + .5f * (cur_y - ly) / k; lx = cur_x; ly = cur_y; lt = t; }
        if (mode == HT_PRESS && (caught || abs(dx) > 9 || abs(dy) > 9)) {
            if (a >= 0 && !touch_cut && (V.lift_app == a || (V.edit && t - t0 > 110))) mode = HT_DRAG;      /* (the panel went off with the icon held: it is not taken) */
            else if (caught || abs(dx) > abs(dy)) { mode = HT_PAGES; fl_rebase(&f, caught ? sx : cur_x); caught = 0; }
            else mode = HT_NONE;
            V.pressed_app = -1; if (mode != HT_DRAG) V.lift_app = -1;      /* (it had come up when the panel went off: down again) */
        }
        if (mode == HT_PRESS && a >= 0 && !minus) {
            if (!V.edit && V.lift_app < 0 && t - t0 > HT_LIFT) { V.lift_app = a; V.pressed_app = -1; hi_busy = 1; }
            if (V.edit ? t - t0 > 170 : t - t0 > HT_EDIT) mode = HT_DRAG;
        }
        if (mode == HT_PRESS && a < 0 && !V.edit && t - t0 > 500) { V.edit = 1; entered = 1; lg("editar inicio"); }
        if (mode == HT_DRAG) {
            int first = V.drag_app < 0, pg, sl, dk;
            if (first) { V.edit = 1; V.lift_app = -1; V.drag_app = a; V.drag_dock = -1; lg("editar: arrastrando %s", apps[a].id); }
            V.drag_x = cur_x; V.drag_y = cur_y - 12;                          /* seen above the finger */
            if (V.drag_x < 14) V.drag_x = 14; if (V.drag_x > W - 14) V.drag_x = W - 14; if (V.drag_y < 40) V.drag_y = 40; if (V.drag_y > H - 24) V.drag_y = H - 24;
            /* the others make room when the icon rests a moment over a place, not all along its way */
            drop_target(V.drag_x, V.drag_y + 4, &pg, &sl, &dk);
            if (first) { V.drag_slot_page = dock ? -1 : from; V.drag_slot = dock ? -1 : idx; V.drag_dock = dock ? idx : -1; }
            wrong = pg != V.drag_slot_page || sl != V.drag_slot || dk != V.drag_dock;
            if (first || pg != want[0] || sl != want[1] || dk != want[2]) { want[0] = pg; want[1] = sl; want[2] = dk; want_t = t; }
            else if (wrong && t - want_t > 90 && !hs.on) { V.drag_slot_page = pg; V.drag_slot = sl; V.drag_dock = dk; }
            /* flotando en el borde: pasar de pagina (se repite) */
            int edge = cur_x < 24 ? -1 : cur_x > W - 24 ? 1 : 0;
            if (!edge || hs.on) edge_t = 0; else if (!edge_t) edge_t = t;
            else if (t - edge_t > 480) {
                int np = cur_page + edge; edge_t = 0;
                if (np >= 0 && np < MAXPAGES && (np < L.npages || L.pn[cur_page] > 1)) { if (np >= L.npages) { L.npages++; L.pn[np] = 0; } home_go(np, 0); }
            }
        } else if (mode == HT_PAGES && got) { fl_drag(&f, cur_x); V.scroll = f.pos; }
        if (got || home_anim()) launcher_present();
    }
    V.pressed_app = -1; if (touch_cut && mode == HT_PRESS) mode = HT_NONE;
    if (mode == HT_DRAG) {           /* let go: it flies to its place with the speed of the finger, and lands with a bounce */
        if (wrong && !hs.on) { V.drag_slot_page = want[0]; V.drag_slot = want[1]; V.drag_dock = want[2]; }
        int d = V.drag_app; commit_drop();
        if (now_ms() - lt > 70) vx = vy = 0;
        hi[d].x.v = vx * 600; hi[d].y.v = vy * 600;
        V.drag_app = -1; V.drag_dock = -1;
        if (!hs.on && V.scroll != cur_page * W) home_go(cur_page, 0);
        launcher_present();
        return;
    }
    if (mode == HT_PAGES) {
        fl_lift(&f);
        int np = (int)floorf((V.scroll + f.vel * 190) / W + .5f);
        if (np > from + 1) np = from + 1; if (np < from - 1) np = from - 1; if (np < 0 && V.edit) np = 0;
        home_go(np, f.vel * 1000);
        launcher_present();
        return;
    }
    if (mode == HT_NONE) { V.lift_app = -1; launcher_present(); return; }
    if (caught) { home_go((int)floorf(V.scroll / W + .5f), 0); return; }
    if (a >= 0 && V.lift_app >= 0) { app_menu(a, ix, iy); return; }
    if (minus) { app_uninstall_home(a); launcher_present(); return; }
    if (a >= 0 && !V.edit) { launch_app(a, ix, iy); return; }
    if (V.edit && a < 0 && !entered) home_edit_end();   /* tocar en vacio sale de edicion */
    launcher_present();
}
