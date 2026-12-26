/* cc.inc.c - Centro de control de ByOS (estilo iOS 26).
 *
 * Se abre deslizando desde arriba (o desde el borde configurado) siguiendo al dedo:
 * la pantalla de debajo se desenfoca y oscurece y los controles aparecen con ella.
 *   - Reproduciendo (2x2): abre el reproductor.
 *   - Brillo (1x2): deslizador vertical (sysfs del backlight).
 *   - Botones configurables (Ajustes > Centro de control): modo avion, control de ruido de
 *     los auriculares conectados, Solo USB, modo de energia, DAC USB (Ajustes > USB), Bluetooth,
 *     Wi-Fi, filtro del DAC, Archivos, Ajustes. (Modo avion y control de ruido: ccair.inc.c)
 * Se cierra deslizando hacia arriba, tocando fuera o con la barra de inicio.
 * Liquid Glass (glass.inc.c, motion.inc.c): cada modulo es una lamina de cristal con sus propios
 * muelles. El panel en reposo se pinta UNA vez, modulo a modulo, en img_base; cada fotograma mezcla
 * la pantalla de debajo con la desenfocada y coloca encima esas imagenes (a su tamano: una copia). */

/* los tipos de control (CT_*) y CC_CELLS estan en settings_app.inc.c (se incluye antes) */
static const char *const ct_id[CT_N] = { "nocharge", "power", "dac", "bt", "wireless", "filter", "files", "settings", "airplane", "noise", "gain", "mseb", "eq", "sleep" };
static const char *const ct_name[CT_N] = { "Solo USB", "Modo de energía", "DAC USB", "Bluetooth", "Wi-Fi", "Filtro digital", "Archivos", "Ajustes", "Modo avión", "Control de ruido",
                                          "Ganancia", "MSEB", "Ecualizador", "Temporizador" };
/* por defecto: modo avion y control de ruido en la columna derecha, junto a los modulos grandes */
static int cc_tiles[CT_N] = { CT_AIRPLANE, CT_NOISE, CT_BT, CT_NOCHARGE, CT_POWER, CT_DAC, CT_WIRELESS, CT_FILTER, CT_FILES, CT_SETTINGS };
static int cc_ntiles = 10;                 /* los de antes; los nuevos se anaden a mano */
/* Reproduciendo ancho (3x2, owner 15-12): ocupa los dos huecos de la columna derecha; el brillo
 * pasa alli y esos dos botones bajan a las filas (caben los mismos: CC_CELLS). Se cambia en
 * Ajustes > Centro de control o manteniendo pulsado el modulo. launcher.conf: "cc v2 npwide ..." */
static int cc_np_wide;
static int cc_line_read, cc_v3;           /* launcher.conf trae su linea "cc"; y esa linea es ya de la 1.2.8 o posterior */

/* "cc id id id..." de launcher.conf. Devuelve cuantos ids no conoce (un control que ya no existe):
 * lconf_load guarda entonces el fichero sin ellos; el resto de la linea se conserva tal cual */
static int cc_conf_line(char *rest)
{
    cc_ntiles = 0; cc_np_wide = 0; cc_line_read = 1; cc_v3 = 0; char *t; int v2 = 0, gone = 0;
    while ((t = strtok(rest, " \t\r\n"))) { rest = 0;
        if (!strcmp(t, "v2")) { v2 = 1; continue; }
        if (!strcmp(t, "v3")) { cc_v3 = 1; continue; }
        if (!strcmp(t, "npwide")) { cc_np_wide = 1; continue; }
        if (!strcmp(t, "hiby")) t = "bt";        /* el boton del panel antiguo de HiBy ya no existe */
        int hit = 0;
        for (int i = 0; i < CT_N; i++) if (!strcmp(t, ct_id[i])) { int dup = 0; hit = 1; for (int k = 0; k < cc_ntiles; k++) dup |= cc_tiles[k] == i; if (!dup) cc_tiles[cc_ntiles++] = i; }
        if (!hit) gone++; }
    /* una configuracion anterior a "v2" no conocia el modo avion ni el control de ruido: entran
     * los primeros (una sola vez; despues se pueden quitar en Ajustes > Centro de control) */
    if (!v2) for (int n = CT_NOISE; n >= CT_AIRPLANE; n--) {
        int have = 0; for (int k = 0; k < cc_ntiles; k++) have |= cc_tiles[k] == n;
        if (!have && cc_ntiles < CT_N) { memmove(cc_tiles + 1, cc_tiles, sizeof(int) * (size_t)cc_ntiles); cc_tiles[0] = n; cc_ntiles++; }
    }
    return gone;
}
static void cc_conf_save(FILE *f) { fprintf(f, cc_np_wide ? "cc v2 v3 npwide" : "cc v2 v3"); for (int i = 0; i < cc_ntiles; i++) fprintf(f, " %s", ct_id[cc_tiles[i]]); fprintf(f, "\n"); }

/* ---- geometria ---- */
#define CC_M 14
#define CC_T 64
#define CC_G 12
#define CC_Y 68
/* posicion y ancho del control i: huecos 0 y 1 en la columna derecha junto a los modulos grandes;
 * despues filas de 4. El modulo de Bluetooth ocupa 2 celdas (nunca en la columna derecha ni
 * partido entre dos filas). */
static void cc_geom_of(const int *tl, int n, int npwide, int idx, int *x, int *y, int *w)
{
    int right = 0, cell = 0;
    for (int i = 0; i <= idx && i < n; i++) {
        int wide = tl[i] == CT_BT, c;
        if (!wide && right < (npwide ? 0 : 2)) { c = -1 - right; right++; }
        else { if (wide && cell % 4 == 3) cell++; c = cell; cell += wide ? 2 : 1; }
        if (i == idx) {
            if (c < 0) { *x = CC_M + 3 * (CC_T + CC_G); *y = CC_Y + (-1 - c) * (CC_T + CC_G); *w = CC_T; }
            else { *x = CC_M + (c % 4) * (CC_T + CC_G); *y = CC_Y + 2 * (CC_T + CC_G) + (c / 4) * (CC_T + CC_G); *w = wide ? 2 * CC_T + CC_G : CC_T; }
        }
    }
}
static void cc_tile_geom(int idx, int *x, int *y, int *w) { cc_geom_of(cc_tiles, cc_ntiles, cc_np_wide, idx, x, y, w); }
/* caben? (la ultima fila termina antes de la barra de inicio). Con el reproductor ancho las filas
 * tienen 12 celdas, y el modulo de Bluetooth no se parte entre filas: puede saltar una */
static int cc_layout_fits(const int *tl, int n, int npwide)
{
    for (int i = 0; i < n; i++) { int x, y, w; cc_geom_of(tl, n, npwide, i, &x, &y, &w); if (y + CC_T > CC_Y + 5 * (CC_T + CC_G) - CC_G) return 0; }
    return 1;
}
/* La 1.2.7 quito por error el control de ruido al retirar la app Auriculares, y guardo asi la
 * configuracion de todos. Vuelve una sola vez a su sitio de serie, detras del modo avion ("v3" en la
 * linea "cc": ya se hizo; despues se puede quitar en Ajustes > Centro de control) */
static int cc_noise_back(void)
{
    if (!cc_line_read || cc_v3 || cc_ntiles >= CT_N) return 0;
    int at = 0, t[CT_N];
    for (int k = 0; k < cc_ntiles; k++) { if (cc_tiles[k] == CT_NOISE) return 0; if (cc_tiles[k] == CT_AIRPLANE) at = k + 1; }
    memcpy(t, cc_tiles, sizeof(int) * (size_t)at);
    t[at] = CT_NOISE;
    memcpy(t + at + 1, cc_tiles + at, sizeof(int) * (size_t)(cc_ntiles - at));
    if (!cc_layout_fits(t, cc_ntiles + 1, cc_np_wide)) return 0;
    memcpy(cc_tiles, t, sizeof(int) * (size_t)++cc_ntiles);
    return 1;
}
static void cc_tile_rect(int slot, int *x, int *y) { int w; cc_tile_geom(slot, x, y, &w); }
#define NP_X CC_M
#define NP_W (cc_np_wide ? 3 * CC_T + 2 * CC_G : 2 * CC_T + CC_G)
#define BR_X (CC_M + (cc_np_wide ? 3 : 2) * (CC_T + CC_G))
#define BR_H (2 * CC_T + CC_G)

static struct sprite cc_ic[16]; static int cc_ic_ok;
static const char *const cc_ic_name[16] = { "plug", "leaf", "gauge", "bolt", "usb", "sliders", "wifi", "wave", "folder", "gear", "sun", "bt", "buds", "plane", 0 };
static const struct sprite *cc_icon(const char *n) { for (int i = 0; cc_ic_name[i]; i++) if (!strcmp(n, cc_ic_name[i])) return &cc_ic[i]; return 0; }

static void cc_bt_module(uint16_t *d, int x, int y, int w, int h);   /* ccbt.inc.c */
static int cc_bt_toggle(void);
static int cc_bt_connected(void);
/* ccair.inc.c: modo avion y control de ruido de los auriculares */
static int cc_air_state(void);
static int cc_air_toggle(const char **why);       /* 1 activado, 0 desactivado, -1 no se hizo (why: motivo o 0) */
static int cc_wifi_toggle(const char **why);      /* the Wi-Fi button: same contract */
static void cc_air_radio_on(void);                /* el usuario enciende Wi-Fi o Bluetooth a mano: fuera el modo avion */
static void cc_noise_tile(uint16_t *d, int x, int y);
static const char *cc_noise_tap(void);
static int cc_noise_menu(const uint16_t *panel, int tile);
static int cc_ext_poll(void);                     /* 1: algo cambio (auriculares, error de un cambio): repintar */
static int cc_filter_short(void) { return au_filt_cur; }

static uint16_t blend565(uint16_t a, uint16_t b, int k)    /* k 0..32: 0 = a, 32 = b */
{
    int r = ((a >> 11) * (32 - k) + (b >> 11) * k) >> 5, g = (((a >> 5) & 63) * (32 - k) + ((b >> 5) & 63) * k) >> 5, bl = ((a & 31) * (32 - k) + (b & 31) * k) >> 5;
    return (uint16_t)(r << 11 | g << 5 | bl);
}
/* what is behind the panel (also Now Playing's menu and the widgets): blurred, darker, a little less colour */
static void cc_blur(const uint16_t *src, uint16_t *dst) { glass_blur(src, dst, 112, 190, 0, H); }

/* ---- glass of the panel: it shows cc_blur_buf bent at its edges. tk of 32 of the colour tint (a control
 * that is on); clear glass otherwise */
static const uint16_t *cc_blur_buf;
static void cc_glass(uint16_t *d, int x, int y, int w, int h, float r, uint16_t tint, int tk)
{
    static const struct glass clear = { 5, 5, 150, 9, 13, 0, 0 };
    struct glass g = clear; if (tk) { g.tk = (uint8_t)tk; g.tint = tint; g.top = 3; g.bot = 0; g.rim = 120; }
    glass_pane(d, cc_blur_buf ? cc_blur_buf : d, x, y, w, h, r, &g, 255, 0, H);
}
/* estado real para los botones (iOS: color = encendido). Wi-Fi: lo pedido o lo guardado (ccair);
 * DAC USB: modo USB 0 (audio) en los ajustes guardados del reproductor */
static int air_wifi_now(void);
static int cc_wifi_on(void) { return air_wifi_now(); }
static int cc_usb_dac_on(void) { int v = 1; return !hs_ini_get("usbmode", &v) && v == 0; }
static void cc_tile(uint16_t *d, int x, int y, int tile)
{
    int on = 0; uint16_t acc = rgb(10, 132, 255); const char *ic = "gear";
    if (tile == CT_NOISE) { cc_noise_tile(d, x, y); return; }
    switch (tile) {
    case CT_AIRPLANE: on = cc_air_state(); acc = rgb(255, 149, 0); ic = "plane"; break;
    case CT_NOCHARGE: on = pw_nocharge; acc = rgb(48, 209, 88); ic = "plug"; break;
    case CT_POWER: on = pw_mode == PW_SAVE; acc = rgb(255, 204, 0); ic = on ? "leaf" : "gauge"; break;
    case CT_DAC: on = cc_usb_dac_on(); ic = "usb"; break;
    case CT_BT: ic = "wifi"; break;          /* (se dibuja como modulo ancho: cc_bt_module) */
    case CT_WIRELESS: on = cc_wifi_on(); ic = "wifi"; break;
    case CT_FILTER: on = cc_filter_short() > 0; acc = rgb(191, 90, 242); ic = "wave"; break;
    case CT_FILES: ic = "folder"; break;
    case CT_SETTINGS: ic = "gear"; break;
    case CT_GAIN: on = ps_v[PS_GAIN] == 1; acc = rgb(255, 149, 0); ic = 0; break;
    case CT_MSEB: on = ps_v[PS_MSEB] == 1; acc = rgb(191, 90, 242); ic = 0; break;
    case CT_EQ: on = ps_v[PS_EQ] == 1; acc = rgb(255, 55, 95); ic = "sliders"; break;
    case CT_SLEEP: on = ps_v[PS_SLEEP] == 1; acc = rgb(94, 92, 230); ic = 0; break;
    }
    cc_glass(d, x, y, CC_T, CC_T, CC_T / 2.f, acc, on ? 29 : 0);                 /* on: coloured glass */
    const struct sprite *s = ic ? cc_icon(ic) : 0;
    if (s && s->w) blit(d, s, x + (CC_T - s->w) / 2, y + (CC_T - s->h) / 2, 32, 255);
    int cx = x + CC_T / 2, cy = y + CC_T / 2;
    if (tile == CT_GAIN) {                       /* "Hi" / "Lo", como el selector de ganancia */
        const char *g = ps_v[PS_GAIN] == 1 ? "Hi" : "Lo"; int tw = tw_n(g, 20, -1);
        draw_text(d, cx - tw / 2, cy + 7, g, 20, 0xFFFF, 0, 0, H);
    } else if (tile == CT_MSEB) {                /* tres mandos de ajuste fino */
        for (int i = 0; i < 3; i++) { int bx = cx - 10 + i * 10, ky = cy - 8 + (i == 1 ? 10 : i == 0 ? 3 : 6);
            fill_rrect(d, bx - 1, cy - 11, 3, 22, 1, 0xFFFF, 200); fill_circle(d, bx + .5f, ky + 2, 4, 0xFFFF, 255); }
    } else if (tile == CT_SLEEP) {               /* luna; con el temporizador puesto, los minutos */
        float my = on ? cy - 6 : cy;
        fill_circle(d, cx, my, 10, 0xFFFF, 255); fill_circle(d, cx + 6, my - 4, 8.5f, d[(int)(my - 15) * W + cx + 6], 255);
        if (on) { char t[12]; snprintf(t, sizeof t, "%d", ps_v[PS_SLEEPMIN]); int tw = tw_n(t, 12, -1); draw_text(d, cx - tw / 2, cy + 22, t, 12, 0xFFFF, 0, 0, H); }
    }
}

/* ---- brightness (iOS 26): a capsule of glass that fills with light; the sun grows with the level */
static int cc_bl_level(void) { int b = sysfs_get(BL_PATH, 60); return b < 0 ? 60 : b; }
static void cc_sun(uint16_t *d, float cx, float cy, float lv, uint16_t col)
{
    float r = 4.2f + 1.6f * lv, r0 = r + 2.6f, r1 = r0 + 2.2f + 2.6f * lv;
    fill_circle(d, cx, cy, r, col, 255);
    for (int i = 0; i < 8; i++) {
        float a = i * 0.7854f, c = cosf(a), sn = sinf(a);
        for (float t = r0; t <= r1; t += 0.8f) fill_circle(d, cx + c * t, cy + sn * t, 1.05f, col, 255);
    }
}
static void cc_slider_paint(uint16_t *d, float lv)
{
    const float r = CC_T / 2.f; const int x0 = BR_X, cut = CC_Y + BR_H - (int)(BR_H * lv + .5f);
    cc_glass(d, x0, CC_Y, CC_T, BR_H, r, 0, 0);
    for (int y = cut; y < CC_Y + BR_H; y++) {
        /* inside the capsule, a pixel less than the glass: its lit edge stays */
        float dy = y + .5f < CC_Y + r ? CC_Y + r - (y + .5f) : y + .5f > CC_Y + BR_H - r ? y + .5f - (CC_Y + BR_H - r) : 0, q = r - .5f;
        if (dy >= q) continue;
        float e = r - sqrtf(q * q - dy * dy); int a = (int)ceilf(e), n = CC_T - 2 * a; uint16_t *o = d + y * W + x0;
        if (n > 0) tint_row(o + a, o + a, rgb(248, 248, 250), n, 30);
        int c = (int)((a - e) * 30); if (a > 0 && c > 0) { tint_row(o + a - 1, o + a - 1, rgb(248, 248, 250), 1, c); tint_row(o + CC_T - a, o + CC_T - a, rgb(248, 248, 250), 1, c); }
    }
    float sy = CC_Y + BR_H - 25.f;
    cc_sun(d, x0 + r, sy, lv, sy > cut ? rgb(82, 82, 90) : 0xFFFF);
}
/* triangulo de reproduccion: base vertical en x0 (dir 1 apunta a la derecha) o punta en x0+w (dir -1) */
static void tri_col(uint16_t *d, int x0, int cy, int w, int half, int dir, uint16_t col_)
{
    for (int i = 0; i < w; i++) {
        int col = dir > 0 ? x0 + i : x0 - i;               /* dir -1: la base esta a la derecha (en x0) */
        float hh = half * (1 - (i + .5f) / w) + .35f, a = cy + .5f - hh, b = cy + .5f + hh;
        if (col < 0 || col >= W) continue;
        for (int y = (int)a; y < b; y++) {                 /* soft ends: how much of the pixel it covers */
            float c = (b < y + 1 ? b : y + 1) - (a > y ? a : y); if (y < 0 || y >= H || c <= 0) continue;
            uint16_t *p = d + y * W + col; *p = c >= .99f ? col_ : mix565(col_, *p, (unsigned)(c * 255));
        }
    }
}
static void cc_tri(uint16_t *d, int x0, int cy, int w, int half, int dir) { tri_col(d, x0, cy, w, half, dir, 0xFFFF); }
static const uint16_t *cc_under;
/* modulo de reproduccion: centro del boton play/pausa (a la derecha de la caratula de 48 px) */
#define CC_NP_PLAY_X (NP_X + 14 + 48 + (NP_W - 14 - 48) / 2)
#define CC_NP_PLAY_Y (CC_Y + 14 + 24)
static int cc_np_pressed;                 /* 1 play, 2 anterior, 3 siguiente: resaltado al pulsar */
/* Estado optimista de play/pausa (como widgets y Reproduciendo): el estado real lo deduce la
 * libreria de las escrituras de audio y tarda de 1,5 s (pausa) a >10 s (arrancar una cola nueva,
 * medido) en cambiar. Tras pulsar se muestra lo pedido hasta que el estado real coincide o pasan
 * 8 s (si la orden fallo, vuelve el real). Un segundo toque se decide con este estado, no con el
 * real atrasado (antes: pausar justo despues de arrancar mostraba "pausa" al reves). */
static int cc_pp_force; static double cc_pp_until, cc_pp_t;
static int cc_playing(const struct np_info *ni)
{
    if (!cc_pp_until) return ni->playing;
    double t = now_ms();
    if (t >= cc_pp_until || (ni->playing == cc_pp_force && t - cc_pp_t > 400)) { cc_pp_until = 0; return ni->playing; }
    return cc_pp_force;
}
/* zona del modulo de reproduccion bajo (x, y): 1 play/pausa, 2 anterior, 3 siguiente, 0 nada */
static int cc_np_zone(int x, int y);
/* Reproduciendo ancho (3x2, como el modulo ancho de iOS): caratula grande, titulo, artista y
 * calidad a su derecha, barra de progreso y los tres controles centrados abajo */
#define CCW_BAR_Y (CC_Y + 90)
#define CCW_CTL_Y (CC_Y + BR_H - 24)
static int cc_prog_drawn = -2;                                /* lo que muestra el panel (para avanzar la barra) */
static int cc_np_prog_px(const struct np_info *ni)            /* pixeles llenos de la barra (-1 sin barra) */
{
    int bw = NP_W - 28;
    if (!ni->source || ni->duration_ms <= 0 || ni->position_ms < 0) return -1;
    long long p = ni->position_ms > ni->duration_ms ? ni->duration_ms : ni->position_ms;
    return (int)(p * bw / ni->duration_ms);
}
/* bits worth showing: none for lossy formats (MP3, AAC, Ogg, Opus...: the player reports its
 * 32-bit decoder output, not a property of the file, measured on the device 15-12), and none
 * for M4A above 24 bit (AAC; ALAC is 16/24) */
static int cc_bits_shown(const char *path, int bits)
{
    const char *e = strrchr(path, '.'); if (!e || bits <= 0) return 0;
    static const char *const lossy[] = { "mp3", "aac", "ogg", "oga", "opus", "wma", "mpc", "mp2", 0 };
    for (int i = 0; lossy[i]; i++) if (!strcasecmp(e + 1, lossy[i])) return 0;
    if ((!strcasecmp(e + 1, "m4a") || !strcasecmp(e + 1, "mp4")) && bits > 24) return 0;
    return bits;
}
static void cc_np_wide_draw(uint16_t *dst, const struct np_info *ni, const uint16_t *cov, int cok)
{
    const int x = NP_X, y = CC_Y, cs = 64, tx = x + 14 + cs + 12, tw = NP_W - (tx - x) - 12;
    if (cok) npx_blit_cover(dst, cov, x + 14, y + 14, cs, 14);
    else { static uint16_t ph[64 * 64]; static int ph_ok; if (!ph_ok) { art_placeholder(ph, cs, cs); ph_ok = 1; } npx_blit_cover_n(dst, ph, cs, x + 14, y + 14, cs, 14); }   /* no artwork: the same picture as Music, at its size */
    const char *ti = ni->source && ni->title[0] ? ni->title : tr("Reproduciendo");
    const char *ar = ni->source && ni->artist[0] ? ni->artist : tr(cc_playing(ni) ? "Sonando" : "En pausa");
    { int sz = 15; while (sz > 12 && tw_n(ti, sz, -1) > tw) sz--; draw_text(dst, tx, y + 34, ti, sz, 0xFFFF, tw, 0, H); }
    draw_text(dst, tx, y + 53, ar, 13, rgb(200, 200, 206), tw, 0, H);
    if (ni->source && ni->rate > 0) {                  /* calidad: "FLAC · 24 bit · 96 kHz" (o lo que quepa) */
        char ext[8] = "", q[48], khz[16]; const char *dot = strrchr(ni->path, '.');
        if (dot && strlen(dot + 1) < sizeof ext) { int i = 0; for (const char *c = dot + 1; *c; c++) ext[i++] = (char)toupper((unsigned char)*c); ext[i] = 0; }
        if (ni->rate % 1000) snprintf(khz, sizeof khz, "%.1f kHz", ni->rate / 1000.0); else snprintf(khz, sizeof khz, "%d kHz", ni->rate / 1000);
        int bits = cc_bits_shown(ni->path, ni->bits);
        if (bits > 0) snprintf(q, sizeof q, "%s%s%d bit · %s", ext, ext[0] ? " · " : "", bits, khz); else snprintf(q, sizeof q, "%s%s%s", ext, ext[0] ? " · " : "", khz);
        if (tw_n(q, 11, -1) > tw && bits > 0) snprintf(q, sizeof q, "%d bit · %s", bits, khz);
        draw_text(dst, tx, y + 72, q, 11, rgb(150, 150, 158), tw, 0, H);
    }
    /* progreso (iOS: pista tenue, relleno blanco) */
    int fp = cc_np_prog_px(ni), bx = x + 14, bw = NP_W - 28;
    cc_prog_drawn = fp;
    fill_rrect(dst, bx, CCW_BAR_Y, bw, 4, 2, 0xFFFF, 60);
    if (fp > 0) fill_rrect(dst, bx, CCW_BAR_Y, fp < 4 ? 4 : fp, 4, 2, 0xFFFF, 235);
    /* anterior, play/pausa, siguiente */
    int cx = x + NP_W / 2, cy = CCW_CTL_Y, gap = 62; uint16_t c = 0xFFFF;
    if (cc_np_pressed) { int px = cc_np_pressed == 1 ? cx : cc_np_pressed == 2 ? cx - gap : cx + gap; fill_circle(dst, px, cy, 22, 0xFFFF, 60); }
    if (cc_playing(ni)) { fill_rrect(dst, cx - 9, cy - 12, 6, 24, 2, c, 255); fill_rrect(dst, cx + 3, cy - 12, 6, 24, 2, c, 255); }
    else cc_tri(dst, cx - 8, cy, 20, 12, 1);
    int lx = cx - gap, rx = cx + gap;
    cc_tri(dst, lx - 1, cy, 10, 8, -1); cc_tri(dst, lx + 9, cy, 10, 8, -1);
    cc_tri(dst, rx - 9, cy, 10, 8, 1); cc_tri(dst, rx + 1, cy, 10, 8, 1);
}
/* barra de estado nitida encima (como iOS): la del reproductor es negra con glifos claros, asi
 * que su brillo sirve de alfa premultiplicado sobre el desenfoque (filas 0-29 de dst = blur) */
static void cc_bar_on(uint16_t *dst, const uint16_t *blur)
{
    if (!cc_under || !has_statusbar(fr1)) return;
    for (int i = 0; i < HM_SB_H * W; i++) {
        uint16_t q = fr1[i]; int r = q >> 11, g = (q >> 5) & 63, b = q & 31, a = r * 2 > g ? r * 2 : g; if (b * 2 > a) a = b * 2;
        if (!a) { dst[i] = blur[i]; continue; }
        uint16_t bg = blur[i]; int na = 63 - a;
        int br = (bg >> 11) * na / 63 + r, bgc = ((bg >> 5) & 63) * na / 63 + g, bb = (bg & 31) * na / 63 + b;
        dst[i] = (uint16_t)((br > 31 ? 31 : br) << 11 | (bgc > 63 ? 63 : bgc) << 5 | (bb > 31 ? 31 : bb));
    }
}
/* the live bar (hibyshell.c sbl_*): the Control Centre's bar redone when HiBy's changes */
static void cc_bar_live(uint16_t *dst)
{
    if (!cc_blur_buf || !cc_under || !has_statusbar(fr1)) return;
    cc_bar_on(dst, cc_blur_buf);
    sbl_note(cc_bar_live, dst);
}
/* ---- the modules: Now Playing, brightness and the controls. Each one is a pane of glass that moves on its
 * own springs over the blurred screen: opening, being pulled, under a finger, changing place. */
enum { CM_NP, CM_BR, CM_TILE };                    /* control i of cc_tiles: CM_TILE + i */
static struct cc_mod {
    int x, y, w, h, r, row;                        /* its place, its corners, its row (0 and 1: the big ones) */
    struct spr in;                                 /* 0 away .. 1 there */
    struct spr press;                              /* 0 .. 1: it swells under the finger */
    struct spr ox, oy;                             /* px it gives towards the finger (brightness: how far it is stretched) */
    struct spr mx, my, sw;                         /* on its way from another place (layout change): px left, width / its own */
    float wait, fade, fs;                          /* s until `in` starts; 0..1 from its old picture (img_app) to the new one, in fs s */
    int fx, fy, fw, fh;                            /* where the old picture is */
    int now, was, off, r0, r1, dirty;              /* moving; out of its place (even if still); rows it covered in the last frame */
} cm[CM_TILE + CT_N];
static int cm_n;
static void cc_mods(void)                          /* places, from the list of controls; the springs stay as they are */
{
    cm_n = CM_TILE + cc_ntiles;
    for (int i = 0; i < cm_n; i++) {
        struct cc_mod *m = &cm[i]; m->row = 0; m->h = CC_T; m->r = CC_T / 2;
        if (i == CM_NP) { m->x = NP_X; m->y = CC_Y; m->w = NP_W; m->h = BR_H; m->r = 30; }
        else if (i == CM_BR) { m->x = BR_X; m->y = CC_Y; m->w = CC_T; m->h = BR_H; }
        else { cc_tile_geom(i - CM_TILE, &m->x, &m->y, &m->w); m->row = (m->y - CC_Y) / (CC_T + CC_G); }
    }
}
static void cc_mods_rest(void)
{
    struct spr one = spr_make(1, 1, .4f, .7f), nil = spr_make(0, 0, .4f, .7f);
    for (int i = 0; i < CM_TILE + CT_N; i++) {
        struct cc_mod *m = &cm[i]; m->in = m->sw = one; m->press = m->ox = m->oy = m->mx = m->my = nil;
        m->wait = 0; m->fade = 1; m->fs = .2f; m->now = m->was = m->off = m->dirty = 0;
    }
}
/* Now Playing: caratula, titulo, artista y controles */
static void cc_np_paint(uint16_t *dst)
{
    static uint16_t cov[NP_COVER * NP_COVER]; struct np_info ni; int cok = 0;
    npx_snapshot(&ni, cov, &cok);
    cc_glass(dst, NP_X, CC_Y, NP_W, BR_H, 30, 0, 0);
    if (cc_np_wide) { cc_np_wide_draw(dst, &ni, cov, cok); return; }
    if (cok) npx_blit_cover(dst, cov, NP_X + 14, CC_Y + 14, 48, 11);
    else { static uint16_t ph[48 * 48]; static int ph_ok; if (!ph_ok) { art_placeholder(ph, 48, 48); ph_ok = 1; } npx_blit_cover_n(dst, ph, 48, NP_X + 14, CC_Y + 14, 48, 11); }   /* no artwork: the same picture as Music */
    const char *ti = ni.source && ni.title[0] ? ni.title : tr("Reproduciendo");
    const char *ar = ni.source && ni.artist[0] ? ni.artist : tr(cc_playing(&ni) ? "Sonando" : "En pausa");
    { int sz = 14; while (sz > 11 && tw_n(ti, sz, -1) > NP_W - 28) sz--; draw_text(dst, NP_X + 14, CC_Y + 82, ti, sz, 0xFFFF, NP_W - 28, 0, H); }
    draw_text(dst, NP_X + 14, CC_Y + 99, ar, 12, rgb(210, 210, 216), NP_W - 28, 0, H);
    /* controles (el modulo es pequeno: zonas grandes). Play/pausa a la derecha de la caratula;
     * abajo solo anterior (mitad izquierda) y siguiente (mitad derecha). Pulsado: un circulo
     * claro detras del boton (cc_np_pressed). */
    uint16_t c = 0xFFFF;
    int px = CC_NP_PLAY_X, py = CC_NP_PLAY_Y;
    if (cc_np_pressed == 1) fill_circle(dst, px, py, 21, 0xFFFF, 60);
    if (cc_playing(&ni)) { fill_rrect(dst, px - 8, py - 11, 6, 22, 2, c, 255); fill_rrect(dst, px + 2, py - 11, 6, 22, 2, c, 255); }
    else cc_tri(dst, px - 7, py, 18, 11, 1);
    int cy = CC_Y + BR_H - 22, lx = NP_X + NP_W / 4 + 3, rx = NP_X + NP_W * 3 / 4 - 3;
    if (cc_np_pressed == 2) fill_circle(dst, lx, cy, 17, 0xFFFF, 60);
    if (cc_np_pressed == 3) fill_circle(dst, rx, cy, 17, 0xFFFF, 60);
    /* anterior |<<  y siguiente >>| */
    fill_rrect(dst, lx - 12, cy - 6, 2, 12, 1, c, 255);
    cc_tri(dst, lx - 2, cy, 7, 6, -1); cc_tri(dst, lx + 5, cy, 7, 6, -1);
    cc_tri(dst, rx - 5, cy, 7, 6, 1); cc_tri(dst, rx + 2, cy, 7, 6, 1);
    fill_rrect(dst, rx + 10, cy - 6, 2, 12, 1, c, 255);
}
/* one module at rest, over the blurred screen. It only ever touches its own rectangle: what is next to it
 * stays (the slider used to clear 24 rows below itself, and with the wide player that was the top of the
 * Bluetooth module: a dark box while the brightness changed) */
static void cc_mod_paint(uint16_t *d, const uint16_t *blur, int i)
{
    const struct cc_mod *m = &cm[i];
    for (int y = m->y; y < m->y + m->h; y++) memcpy(d + y * W + m->x, blur + y * W + m->x, (size_t)m->w * 2);
    if (i == CM_NP) cc_np_paint(d);
    else if (i == CM_BR) { float lv = cc_bl_level() / 101.f; cc_slider_paint(d, lv > 1 ? 1 : lv); }
    else if (cc_tiles[i - CM_TILE] == CT_BT) cc_bt_module(d, m->x, m->y, m->w, m->h);
    else cc_tile(d, m->x, m->y, cc_tiles[i - CM_TILE]);
}
#define CC_BAR_A 200                               /* the home bar at the bottom */
static void cc_homebar(uint16_t *d, float k) { fill_rrect(d, W / 2 - 56, H - 11, 112, 5, 2.5f, 0xFFFF, (int)(CC_BAR_A * k)); }
/* the whole panel at rest */
static void cc_render(uint16_t *dst, const uint16_t *blur)
{
    memcpy(dst, blur, HM_FRAME_BYTES);
    cc_bar_on(dst, blur);
    if (blur == cc_blur_buf && cc_under && has_statusbar(fr1)) sbl_note(cc_bar_live, dst);
    cc_mods();
    for (int i = 0; i < cm_n; i++) cc_mod_paint(dst, blur, i);
    cc_homebar(dst, 1);
}
/* -1 nada, 100 Reproduciendo, 101 brillo, 0.. boton */
static int cc_hit(int x, int y)
{
    if (x >= NP_X && x < NP_X + NP_W && y >= CC_Y && y < CC_Y + BR_H) return 100;
    if (x >= BR_X && x < BR_X + CC_T && y >= CC_Y - 6 && y < CC_Y + BR_H + 6) return 101;
    for (int i = 0; i < cc_ntiles; i++) {
        int tx, ty, tw; cc_tile_geom(i, &tx, &ty, &tw);
        if (x >= tx - 4 && x < tx + tw + 4 && y >= ty - 4 && y < ty + CC_T + 4)
            return cc_tiles[i] == CT_BT && x < tx + CC_T - 6 ? 200 + i : i;   /* modulo BT: el circulo enciende/apaga */
    }
    return -1;
}

static void launch_app(int a, int ix, int iy);
/* abre una app del inicio por su id (desde el launcher, con la animacion del icono) */
static void cc_open_app(const char *id)
{
    int a = app_by_id(id); if (a < 0) { settings_start = SET_ROOT; return; }
    if (!launcher_on) { nav_start(NAV_HOME); nav_wait(3000); if (!launcher_resume()) { settings_start = SET_ROOT; cmd('R'); return; } }
    int ix = W / 2 - L.icon / 2, iy = H / 2 - L.icon / 2;
    for (int i = 0; i < L.dn; i++) if (L.dock[i] == a) dock_xy(i, L.dn, &ix, &iy);
    for (int i = 0; i < L.pn[cur_page]; i++) if (L.page[cur_page][i] == a) cell_xy(i, &ix, &iy);
    launch_app(a, ix, iy);
}
/* Ajustes abierto directamente en una de sus paginas (SET_USB, SET_WIRELESS) */
static void cc_open_settings(int start)
{
    if (start == SET_WIRELESS && app_find("wireless") >= 0) { cc_open_app("wireless"); return; }   /* su propio icono */
    settings_start = start; cc_open_app("settings");
}

/* orden de reproduccion en un hilo: pc_toggle_or_replay espera la respuesta de la libreria
 * cuando hay que volver a poner la cola. Una a la vez (pc_* comparte ficheros de peticion). */
static volatile int cc_pc_busy;
static void *cc_pc_th(void *a)
{
    int n = (int)(intptr_t)a;
    if (n == 1) pc_toggle_or_replay(); else if (n == 2) pc_prev(); else pc_next();
    cc_pc_busy = 0; return 0;
}
static void cc_pc_async(int n)
{
    for (int i = 0; i < 300 && cc_pc_busy; i++) msleep(10);   /* la anterior aun en curso (max 3 s) */
    cc_pc_busy = 1; pthread_t th;
    if (pthread_create(&th, 0, cc_pc_th, (void *)(intptr_t)n)) cc_pc_th((void *)(intptr_t)n); else pthread_detach(th);
}
static int cc_np_zone(int x, int y)
{
    if (x < NP_X || x >= NP_X + NP_W || y < CC_Y || y >= CC_Y + BR_H) return 0;
    if (cc_np_wide) {                 /* ancho: la franja de abajo en tercios; el resto abre el reproductor */
        if (y < CCW_BAR_Y + 8) return 0;
        return x < NP_X + NP_W / 3 ? 2 : x >= NP_X + NP_W * 2 / 3 ? 3 : 1;
    }
    if (y > CC_Y + BR_H - 44) return x < NP_X + NP_W / 2 ? 2 : 3;
    return x > NP_X + 68 && y < CC_Y + 72 ? 1 : 0;
}

/* ---- paginas: Centro de control <-> Reproductor (horizontal) e inicio (hacia arriba) ---- */
static int cc_from_launcher, cc_player_right;   /* de donde venimos; el reproductor esta a la derecha */
/* abierto desde una app propia (gesto de arriba dentro de la app): la pantalla ya es del shell,
 * no se captura ni se suelta al reproductor; al cerrar se vuelve a dejar la imagen de la app */
static int cc_in_app;
static uint16_t *cc_app_frame;
static void cc_app_restore(void) { if (cc_app_frame) memcpy(fr0, cc_app_frame, HM_FRAME_BYTES); present(); }
/* abrir una app (o Ajustes en una pagina) desde el Centro de control. Desde el inicio, directo.
 * Dentro de una app de ByOS (solo una a la vez): se apunta, se cierra el panel sobre la app, y la
 * app se va con su gesto de inicio (sintetico, read_pkt); el bucle principal abre la pedida. Antes
 * decia "Vuelve al inicio para abrirlo". */
static void cc_leave(const uint16_t *img);
static void cc_go_app(const char *id)
{
    cc_leave(cc_under);
    if (!cc_in_app) { cc_open_app(id); return; }
    snprintf(pend_id, sizeof pend_id, "%s", id); pend_kind = 1; fake_home_req = 1; fk_step = 0;
    lg("cc: abrir %s al cerrar la app", id);
    cc_app_restore();
}
static void cc_go_settings(int start)
{
    cc_leave(cc_under);
    if (!cc_in_app) { cc_open_settings(start); return; }
    pend_start = start; pend_kind = 2; fake_home_req = 1; fk_step = 0;
    lg("cc: abrir Ajustes (%d) al cerrar la app", start);
    cc_app_restore();
}

/* dos pantallas lado a lado: a en x = o, b en x = o + W (o en [-W, 0]) */
static void cc_hpage(const uint16_t *a, const uint16_t *b, int o)
{
    if (o > 0) o = 0; if (o < -W) o = -W;
    for (int y = 0; y < H; y++) {
        uint16_t *d = fr0 + y * W; const uint16_t *ra = a + y * W, *rb = b + y * W;
        int na = W + o;                                   /* columnas visibles de a */
        if (na > 0) memcpy(d, ra - o, na * 2);
        if (na < W) memcpy(d + (na > 0 ? na : 0), rb, (W - (na > 0 ? na : 0)) * 2);
    }
}
static const uint16_t *cc_player_img(void)
{
    if (cc_player_right) return cc_under;               /* venimos del reproductor: es el fondo */
    if (have_cache_plane) return img_cache_plane;
    static uint16_t *ph; if (!ph) ph = lazy_alloc((void **)&ph, HM_FRAME_BYTES, 0);
    if (!ph) return cc_under ? cc_under : img_under;     /* sin memoria: sin marcador */
    for (int i = 0; i < W * H; i++) ph[i] = rgb(18, 18, 20);
    int a = app_by_id("nowplaying"); if (a >= 0) blit_scaled(ph, &apps[a].icon[2], W / 2 - 48, H / 2 - 70, 96, 96, 255);
    return ph;
}
/* arrastre hacia la izquierda desde el centro de control: entra el reproductor.
 * Devuelve 1 si se completo (y la pantalla ya es del reproductor). */
static int np_from_screen(const uint16_t *under);
static int np_from_edge(const uint16_t *under, int from, int start);
static int cc_to_player(const uint16_t *panel, int sx)
{
    /* el reproductor propio (nowui): su pagina entra por la derecha siguiendo al dedo */
    static uint16_t *npimg; if (!npimg) npimg = lazy_alloc((void **)&npimg, HM_FRAME_BYTES, 0);
    if (npimg && np_card(npimg)) {
        struct pkt p; double vel = 0, lt = now_ms() - 16; int lx = cur_x, o = 0;
        while (cur_down) {
            int got = GRABBED(1, read_pkt(&p, 0)); while (got && p.down && GRABBED(1, read_pkt(&p, 0))) {}
            double t = now_ms(); if (t > lt) { vel = 0.6 * vel + 0.4 * (cur_x - lx) / (t - lt); lx = cur_x; lt = t; }
            o = cur_x - sx; if (o > 0) o = 0; cc_hpage(panel, npimg, o); present();
            if (got && !p.down) break;
            if (!got) msleep(2);
        }
        int done = -o > W * 0.35 || vel < -0.35;
        struct spr s = spr_make((float)o, done ? -W : 0, .34f, 1); s.v = (float)vel * 1000;
        SPR_PLAY(s, .5f, cc_hpage(panel, npimg, (int)floorf(s.x + .5f)));
        if (!done) { memcpy(fr0, panel, HM_FRAME_BYTES); present(); return 0; }
        static uint16_t *under; if (!under) under = lazy_alloc((void **)&under, HM_FRAME_BYTES, 0);
        if (under) { if (cc_under) memcpy(under, cc_under, HM_FRAME_BYTES); else memcpy(under, panel, HM_FRAME_BYTES); }
        int home = under ? np_from_screen(under) : 0;
        if (cc_in_app) { cc_app_restore(); return 1; }
        if (cc_from_launcher || home) { if (!cc_from_launcher) { nav_start(NAV_HOME); nav_wait(3000); } if (!launcher_resume()) cmd('R'); }
        else cmd('R');
        return 1;
    }
    if (cc_in_app) return 0;                              /* dentro de una app: solo el reproductor propio */
    const uint16_t *pl = cc_player_img();
    if (!cc_player_right) nav_start(NAV_TO_PLANE);       /* se adelanta mientras se arrastra */
    struct pkt p; double vel = 0, lt = now_ms() - 16; int lx = cur_x, o = 0;
    while (cur_down) {
        int got = GRABBED(1, read_pkt(&p, 0)); while (got && p.down && GRABBED(1, read_pkt(&p, 0))) {}
        double t = now_ms(); if (t > lt) { vel = 0.6 * vel + 0.4 * (cur_x - lx) / (t - lt); lx = cur_x; lt = t; }
        o = cur_x - sx; cc_hpage(panel, nav_done && nav_ok && !cc_player_right ? fr1 : pl, o); present();
        if (got && !p.down) break;
        if (!got) msleep(2);
    }
    int done = -o > W * 0.35 || vel < -0.35;
    struct spr s = spr_make((float)o, done ? -W : 0, .34f, 1); s.v = (float)vel * 1000;
    SPR_PLAY(s, .5f, cc_hpage(panel, nav_done && nav_ok && !cc_player_right ? fr1 : pl, (int)floorf(s.x + .5f)));
    if (!done) {
        if (!cc_player_right && nav_wait(3000) == 1) { nav_start(NAV_BACK); nav_wait(2000); }   /* deshacer */
        memcpy(fr0, panel, HM_FRAME_BYTES); present();
        return 0;
    }
    if (!cc_player_right) {
        int ok = nav_wait(3000);
        if (ok == 1) { fr1_copy(fr0, 0, H); present(); fr1_copy(img_cache_plane, 0, H); have_cache_plane = 1; }
        if (cc_from_launcher) { launcher_on = 0; launcher_park_publish(); }
    }
    cmd('R');
    return 1;
}
/* panel (centro de control o reproductor) hacia arriba siguiendo al dedo: aparece el inicio */
static void hpanel_frame(const uint16_t *home, const uint16_t *top, int off)
{
    if (off < 0) off = 0; if (off > H) off = H;
    int k = 18 + 14 * off / H;
    for (int y = 0; y < H; y++) {
        uint16_t *d = fr0 + y * W; int sy = y + off;
        if (sy < H) memcpy(d, top + sy * W, W * 2);
        else { const uint16_t *h = home + y * W; for (int x = 0; x < W; x++) d[x] = dim565(h[x], k); }
    }
    for (int s = 1; s <= 8; s++) { int y = H - off + s - 1; if (y >= 0 && y < H) for (int x = 0; x < W; x++) fr0[y * W + x] = dim565(fr0[y * W + x], 18 + s * 2); }
}
/* devuelve 1 si se fue al inicio */
static int panel_up_home(const uint16_t *top, int sy, int from_launcher)
{
    uint16_t *home = img_app;
    if (launcher_enabled) render_launcher(home, now_ms()); else if (have_cache_home) memcpy(home, img_cache_home, HM_FRAME_BYTES); else memset(home, 0, HM_FRAME_BYTES);
    if (!from_launcher) nav_start(NAV_HOME);
    struct pkt p; double vel = 0, lt = now_ms(); int ly = sy, off = 0;
    while (cur_down) {
        int got = GRABBED(1, read_pkt(&p, 0)); while (got && p.down && GRABBED(1, read_pkt(&p, 0))) {}
        double t = now_ms(); if (t > lt) { vel = 0.6 * vel + 0.4 * (cur_y - ly) / (t - lt); ly = cur_y; lt = t; }
        off = sy - cur_y; hpanel_frame(home, top, off); present();
        if (got && !p.down) break;
        if (!got) msleep(2);
    }
    int done = off > 110 || vel < -0.4;
    struct spr s = spr_make((float)off, done ? H : 0, .36f, 1); s.v = -(float)vel * 1000;
    SPR_PLAY(s, .5f, hpanel_frame(home, top, (int)(s.x + .5f)));
    if (!done) {
        if (!from_launcher && nav_wait(3000) == 1) { /* ya navego al inicio: no se puede deshacer, se acepta */ if (launcher_resume()) return 1; }
        memcpy(fr0, top, HM_FRAME_BYTES); present();
        return 0;
    }
    if (from_launcher) { launcher_present(); return 1; }
    nav_wait(3000);
    if (!launcher_resume()) cmd('R');
    return 1;
}

/* ---- the panel in motion. The screen below blurs where it is and the modules come down over it, each on
 * its own springs, a little later the lower it is; pulled further than its place the rows move apart. Any
 * touch is attended at once: the springs simply get a new target (cc_tick, one step and one frame). */
#define CC_PULL 190.f                              /* px of finger that bring the whole panel */
static struct {
    const uint16_t *under, *blur; uint16_t *panel; /* the screen below, blurred, and the panel at rest */
    struct spr bg, pull;                           /* 0 sharp .. 1 blurred; px pulled past the end */
    struct spr cap; int capw; double cap_until;    /* caption: how much of it there is, width, when it goes */
    double t; int full, was, was_full, c0, c1;     /* c0, c1: rows the caption covered */
} cs;
#define CAP_Y 36
#define CAP_H 24
/* what the last control did, on a pill under the status bar (its picture: rows CAP_Y.. of img_app) */
static void cc_set_caption(const char *s)
{
    if (!s || !cc_blur_buf) return;
    int sz = 13; while (sz > 11 && tw_n(s, sz, -1) + 28 > W - 16) sz--;      /* long ones: Japanese, Russian */
    int w = tw_n(s, sz, -1) + 28; if (w > W - 16) w = W - 16;
    int x = (W - w) / 2;
    memcpy(img_app + (CAP_Y - 1) * W, cc_blur_buf + (CAP_Y - 1) * W, (CAP_H + 2) * W * 2);
    cc_glass(img_app, x, CAP_Y, w, CAP_H, CAP_H / 2.f, 0, 0);
    draw_text(img_app, x + 14, CAP_Y + 17, s, sz, 0xFFFF, w - 28, 0, H);
    if (cs.cap.to < .5f) spr_kind(&cs.cap, .42f, .62f); else { spr_kind(&cs.cap, .36f, .5f); cs.cap.v += 2.2f; }   /* already there: a small jump */
    cs.cap.to = 1; cs.capw = w; cs.cap_until = now_ms() + 1800; cs.c0 = CAP_Y - 1; cs.c1 = CAP_Y + CAP_H + 1; cs.was = 1;
}
static void cc_cap_draw(int y0, int y1)
{
    float u = cs.cap.x, s = .6f + .4f * u; if (u < .02f) { cs.c0 = cs.c1 = 0; return; }
    float cy = CAP_Y + CAP_H / 2.f - (1 - u) * 12, h = CAP_H * s / 2 + 1; int a = (int)(u * 1.5f * 255);
    cs.c0 = (int)(cy - h); cs.c1 = (int)(cy + h) + 1;
    layer_blit(fr0, img_app, (W - cs.capw) / 2, CAP_Y, cs.capw, CAP_H, CAP_H / 2.f, W / 2.f, cy, s, s, a > 255 ? 255 : a, 0, y0, y1);
}
/* where module i is in this frame, from its springs */
struct cc_xf { float cx, cy, kx, ky; int al, lit; };
static struct cc_xf cc_mod_xf(int i)
{
    const struct cc_mod *m = &cm[i]; struct cc_xf o; float u = m->in.x, p = m->press.x, ax = fabsf(m->ox.x), ay = fabsf(m->oy.x);
    int big = m->w > m->h ? m->w : m->h;
    float s = .74f + .26f * u + p * (big > 100 ? 3.6f : 5.f) / big;
    o.kx = o.ky = s;
    if (i == CM_BR) { o.ky *= 1 + ay / BR_H; o.kx *= 1 - .55f * ay / BR_H; }                  /* longer and thinner, held by the other end */
    else { o.kx *= 1 + (ax - .5f * ay) / m->w; o.ky *= 1 + (ay - .5f * ax) / m->h; }          /* it stretches towards the finger */
    o.kx *= m->sw.x;
    o.cx = m->x + m->w / 2.f + m->mx.x + m->ox.x;
    o.cy = m->y + m->h / 2.f + m->my.x + (i == CM_BR ? .62f : 1.f) * m->oy.x + (u - 1) * (44 + 11 * m->row) + cs.pull.x * (.10f + .11f * m->row + (m->h > CC_T ? .05f : 0));
    float a = u * 1.7f; o.al = a >= 1 ? 255 : a <= 0 ? 0 : (int)(a * 255);
    o.lit = (int)(p * 3.4f + .5f);
    return o;
}
static void cc_mod_rows(int i, int *y0, int *y1)
{
    struct cc_xf o = cc_mod_xf(i); float h = cm[i].h * o.ky / 2; *y0 = (int)floorf(o.cy - h) - 1; *y1 = (int)ceilf(o.cy + h) + 1;
}
static void cc_mod_draw(int i, int y0, int y1)
{
    const struct cc_mod *m = &cm[i]; struct cc_xf o = cc_mod_xf(i); int al = o.al;
    if (m->fade < 1) {                             /* its picture is changing: the old one under the new one */
        layer_blit(fr0, img_app, m->fx, m->fy, m->fw, m->fh, m->r, o.cx, o.cy, o.kx * m->w / m->fw, o.ky * m->h / m->fh, al, o.lit, y0, y1);
        al = (int)(al * m->fade);
    }
    layer_blit(fr0, cs.panel, m->x, m->y, m->w, m->h, m->r, o.cx, o.cy, o.kx, o.ky, al, o.lit, y0, y1);
}
/* one step of every spring and the frame that comes out of it; 0: everything is still (nothing drawn) */
static int cc_tick(void)
{
    float dt = mo_dt(&cs.t); int full = cs.full, any = 0, part, y0 = H, y1 = 0;
    if (cs.cap.to > .5f && now_ms() >= cs.cap_until) { cs.cap.to = 0; spr_kind(&cs.cap, .30f, 1); }
    full |= spr_tick(&cs.bg, dt, .004f); full |= spr_tick(&cs.pull, dt, .25f);
    int c = spr_tick(&cs.cap, dt, .01f); part = cs.bg.x != 1 || cs.pull.x != 0;
    for (int i = 0; i < cm_n; i++) {
        struct cc_mod *m = &cm[i]; int a = m->dirty; m->dirty = 0;
        if (m->wait > 0) { m->wait -= dt; full = 1; } else full |= spr_tick(&m->in, dt, .004f);
        a |= spr_tick(&m->press, dt, .01f); a |= spr_tick(&m->ox, dt, .15f); a |= spr_tick(&m->oy, dt, .15f);
        a |= spr_tick(&m->mx, dt, .25f); a |= spr_tick(&m->my, dt, .25f); a |= spr_tick(&m->sw, dt, .002f);
        if (m->fade < 1) { m->fade += dt / m->fs; if (m->fade >= 1) m->fade = 1; a = 1; }
        m->off = a || m->press.x != 0 || m->ox.x != 0 || m->oy.x != 0 || m->mx.x != 0 || m->my.x != 0 || m->sw.x != 1;
        m->now = a; any |= a; part |= m->in.x != 1;
    }
    any |= full | c;
    if (!any && !cs.was) { cs.t = 0; return 0; }
    full |= part;                                  /* held half way, or past its end: not the panel at rest */
    if (full) {                                    /* the whole screen */
        float b = cs.bg.x < 0 ? 0 : cs.bg.x > 1 ? 1 : cs.bg.x; int k = (int)(b * 32 + .5f);
        for (int y = 0; y < H; y++) mix_row(fr0 + y * W, cs.under + y * W, (y < HM_SB_H ? cs.panel : cs.blur) + y * W, W, k);
        for (int p = 0; p < 2; p++) for (int i = 0; i < cm_n; i++) if ((cm[i].off != 0) == p) { cc_mod_draw(i, 0, H); cc_mod_rows(i, &cm[i].r0, &cm[i].r1); }
        cc_cap_draw(0, H); cc_homebar(fr0, b);
        y0 = 0; y1 = H;
    } else {                                       /* at rest: only the rows of what moves */
        for (int i = 0; i < cm_n; i++) {
            struct cc_mod *m = &cm[i]; if (!m->now && !m->was) continue;
            int a, b; cc_mod_rows(i, &a, &b);
            if (a < y0) y0 = a; if (b > y1) y1 = b; if (m->was && m->r0 < y0) y0 = m->r0; if (m->was && m->r1 > y1) y1 = m->r1;
            m->r0 = a; m->r1 = b;
        }
        if (c || cs.was) { if (cs.c1 > cs.c0) { if (cs.c0 < y0) y0 = cs.c0; if (cs.c1 > y1) y1 = cs.c1; } if (cs.cap.x > .02f) { if (CAP_Y - 14 < y0) y0 = CAP_Y - 14; if (CAP_Y + CAP_H + 3 > y1) y1 = CAP_Y + CAP_H + 3; } }
        if (cs.was_full) { y0 = 0; y1 = H; }
        if (y0 < 0) y0 = 0; if (y1 > H) y1 = H; if (y1 <= y0) { y0 = 0; y1 = H; }
        memcpy(fr0 + y0 * W, cs.panel + y0 * W, (size_t)(y1 - y0) * W * 2);
        for (int i = 0; i < cm_n; i++) if (cm[i].off) {              /* out of its place... */
            const struct cc_mod *m = &cm[i];
            for (int y = m->y > y0 ? m->y : y0; y < m->y + m->h && y < y1; y++) memcpy(fr0 + y * W + m->x, cs.blur + y * W + m->x, (size_t)m->w * 2);
        }
        for (int i = 0; i < cm_n; i++) if (cm[i].off) cc_mod_draw(i, y0, y1);      /* ...and where it is now */
        cc_cap_draw(y0, y1);
    }
    for (int i = 0; i < cm_n; i++) cm[i].was = cm[i].now;
    cs.was = any; cs.was_full = full; cs.full = 0;
    if (y0 <= 0 && y1 >= H) { dirty_y0 = dirty_y1 = 0; present(); } else present_rows(y0, y1);
    return 1;
}
static void cc_settle(void)                        /* everything in its place, now */
{
    for (int i = 0; i < cm_n; i++) { struct cc_mod *m = &cm[i]; struct spr *v[] = { &m->in, &m->press, &m->ox, &m->oy, &m->mx, &m->my, &m->sw }; m->wait = 0; m->fade = 1; m->was = m->now = m->off = 0;
        for (unsigned k = 0; k < sizeof v / sizeof *v; k++) { v[k]->x = v[k]->to; v[k]->v = 0; } }
    cs.bg.x = cs.bg.to; cs.pull.x = cs.pull.to = 0; cs.bg.v = cs.pull.v = 0; cs.cap.x = cs.cap.to = 0; cs.cap.v = 0;
    cs.was = cs.was_full = 0; cs.t = 0;
}
static void cc_still(void) { cc_settle(); memcpy(fr0, cs.panel, HM_FRAME_BYTES); dirty_y0 = dirty_y1 = 0; present(); }
/* the next touch (0 after tmo ms without any), with the panel alive meanwhile. While a finger is down only its
 * last point counts: a frame takes longer than the touch screen takes to give the next one */
static int cc_pkt(struct pkt *p, int tmo)
{
    double t0 = now_ms();
    for (;;) {
        int mv = cc_tick(), was = cur_down; double left = tmo - (now_ms() - t0);
        if (read_pkt(p, mv || left <= 0 ? 0 : (int)left)) { struct pkt q; while (was && p->down && read_pkt(&q, 0)) *p = q; return 1; }
        if (left <= 0 || (was && !cur_down)) return 0;      /* (over the lock screen, the panel goes off: the finger is not there any more) */
    }
}
/* every module towards its place (1) or away (0) */
static void cc_all(float to, float response, float damping, float wait, float per_row)
{
    int last = 0; for (int i = 0; i < cm_n; i++) if (cm[i].row > last) last = cm[i].row;
    for (int i = 0; i < cm_n; i++) { struct cc_mod *m = &cm[i]; m->in.to = to; spr_kind(&m->in, response, damping); m->wait = wait + per_row * (to > .5f ? m->row : last - m->row); }
}
static void cc_come(int own)                       /* let go (or opened by itself: own): it falls into its place and bounces */
{
    cc_all(1, .44f, .64f, 0, own ? .030f : .016f);
    cs.bg.to = 1; spr_kind(&cs.bg, .36f, 1); cs.pull.to = 0; spr_kind(&cs.pull, .42f, .5f);
}
static void cc_follow(float px)                    /* px of finger from closed (0) to open (CC_PULL) and further */
{
    float u = px / CC_PULL; if (u < 0) u = 0;
    for (int i = 0; i < cm_n; i++) { struct cc_mod *m = &cm[i]; float v = (u - .06f * m->row) / (1 - .06f * 4); m->wait = 0; m->in.to = v < 0 ? 0 : v > 1 ? 1 : v; spr_kind(&m->in, .17f, 1); }
    cs.bg.to = u > 1 ? 1 : u; spr_kind(&cs.bg, .15f, 1);
    cs.pull.to = px > CC_PULL ? rb_give(px - CC_PULL, H * .55f) : 0; spr_kind(&cs.pull, .15f, 1);
}
static void cc_run_out(void) { while (cc_tick()) if (cs.bg.to < .5f && cs.bg.x < .012f) { int v = 0; for (int i = 0; i < cm_n; i++) if (cm[i].in.x > .02f) v = 1; if (!v) break; } }
/* the panel goes away and leaves img (at the end fr0 is img) */
static void cc_leave(const uint16_t *img)
{
    cs.under = img; cs.cap.to = 0; spr_kind(&cs.cap, .2f, 1); cs.full = 1;
    cc_all(0, .27f, 1, 0, .008f); cs.bg.to = 0; spr_kind(&cs.bg, .30f, 1); cs.pull.to = 0; spr_kind(&cs.pull, .3f, 1);
    cc_run_out();
    memcpy(fr0, img, HM_FRAME_BYTES); dirty_y0 = dirty_y1 = 0; present();
    cc_settle(); cs.bg.x = cs.bg.to = 0;
}
/* module i has something new to show: painted in the panel, and a short fade from what it showed */
static void cc_mod_change(int i)
{
    struct cc_mod *m = &cm[i]; int diff = 0;
    for (int y = m->y; y < m->y + m->h; y++) memcpy(img_app + y * W + m->x, cs.panel + y * W + m->x, (size_t)m->w * 2);
    cc_mod_paint(cs.panel, cs.blur, i);
    for (int y = m->y; y < m->y + m->h && !diff; y++) diff = memcmp(img_app + y * W + m->x, cs.panel + y * W + m->x, (size_t)m->w * 2) != 0;
    if (!diff) return;
    m->fx = m->x; m->fy = m->y; m->fw = m->w; m->fh = m->h; m->fade = 0; m->fs = .2f;
}
static void cc_tiles_change(int a, int b, int c)   /* the controls of these kinds */
{
    for (int i = 0; i < cc_ntiles; i++) if (cc_tiles[i] == a || cc_tiles[i] == b || cc_tiles[i] == c) cc_mod_change(CM_TILE + i);
}
static void cc_press(struct cc_mod *m) { spr_kind(&m->press, .20f, .72f); m->press.to = 1; }
static void cc_unpress(struct cc_mod *m)
{
    if (m->press.x < .7f && m->press.to > .5f) m->press.v = 14 * (1 - m->press.x);     /* a quick tap is seen too */
    spr_kind(&m->press, .40f, .48f); m->press.to = 0;
    spr_kind(&m->ox, .42f, .5f); spr_kind(&m->oy, .42f, .5f); m->ox.to = m->oy.to = 0;
}

static void cc_session(uint16_t *under, uint16_t *panel, uint16_t *blur, int start_y);
static int cc_prepare(void)
{
    if (!cc_ic_ok) { for (int i = 0; cc_ic_name[i]; i++) { char n[32]; snprintf(n, sizeof n, "cc_%s", cc_ic_name[i]); load_sprite(n, &cc_ic[i]); } cc_ic_ok = 1; }
    cc_from_launcher = launcher_on && !cc_in_app;
    uint16_t *under = img_under;
    if (cc_in_app) memcpy(under, cc_app_frame, HM_FRAME_BYTES);
    else if (cc_from_launcher) render_launcher(under, now_ms());
    else {
        memcpy(under, visible(), HM_FRAME_BYTES);
        if (st->ov_saved) for (uint32_t r = 0; r < st->ov_uh; r++)
            memcpy(under + (st->ov_uy + r) * W + st->ov_ux, st->ov_under + r * st->ov_uw, st->ov_uw * 2);
        st->ov_on = 0; ov_cur = 0;
        cmd('C');
        double tc = now_ms(); while (!st->capture && now_ms() - tc < 200) msleep(2);
        if (!st->capture) return 0;
    }
    have_under = 0;
    double tb = now_ms();
    /* La franja de la barra de estado recibe el MISMO desenfoque y oscurecido que el resto:
     * la fuente del desenfoque no lleva ni el oscurecido propio de la franja del launcher ni
     * los glifos (dejaban una banda mas oscura y un halo: un corte a la altura de la barra).
     * Launcher: el fondo tal cual. Otras pantallas con barra: el contenido de debajo reflejado. */
    {
        static uint16_t sb_keep[HM_SB_H * W];
        int fix = cc_from_launcher ? 1 : has_statusbar(under) ? 2 : 0;
        if (fix) memcpy(sb_keep, under, sizeof sb_keep);
        if (fix == 1) memcpy(under, wall, sizeof sb_keep);
        else if (fix == 2) for (int y = 0; y < HM_SB_H; y++) memcpy(under + y * W, under + (2 * HM_SB_H - 1 - y) * W, W * 2);
        cc_blur(under, img_sheet);
        if (fix) memcpy(under, sb_keep, sizeof sb_keep);
    }
    cc_under = under;
    double tb2 = now_ms();
    cc_blur_buf = img_sheet;
    cc_render(img_base, img_sheet);
    lg("centro de control: desenfoque %.0f ms, panel %.0f ms", tb2 - tb, now_ms() - tb2);
    return 1;
}
/* start_y >= 0: se abre siguiendo al dedo desde ahi; < 0: se abre solo */
static void cc_open(int start_y)
{
    cc_player_right = 0;
    ps_start(); ps_refresh();                    /* ganancia, MSEB, ecualizador, temporizador */
    if (!cc_prepare()) return;
    cc_session(img_under, img_base, img_sheet, start_y);
}
/* desde Now Playing deslizando hacia la derecha: el centro de control entra por la izquierda */
static void cc_from_player(int sx)
{
    cc_player_right = 1;
    if (!cc_prepare()) return;
    uint16_t *under = img_under, *panel = img_base;
    struct pkt p; double vel = 0, lt = now_ms() - 16; int lx = cur_x, o = 0;
    while (cur_down) {
        int got = GRABBED(1, read_pkt(&p, 0)); while (got && p.down && GRABBED(1, read_pkt(&p, 0))) {}
        double t = now_ms(); if (t > lt) { vel = 0.6 * vel + 0.4 * (cur_x - lx) / (t - lt); lx = cur_x; lt = t; }
        o = cur_x - sx; if (o < 0) o = 0;
        cc_hpage(panel, under, o - W); present();
        if (got && !p.down) break;
        if (!got) msleep(2);
    }
    int done = o > W * 0.35 || vel > 0.35;
    struct spr s = spr_make((float)o, done ? W : 0, .34f, 1); s.v = (float)vel * 1000;
    SPR_PLAY(s, .5f, cc_hpage(panel, under, (int)floorf(s.x + .5f) - W));
    if (!done) { cmd('R'); return; }
    cc_session(under, panel, img_sheet, -2);
}

/* ---- brightness: 1:1 with the finger, the panel's light in the same frame; pulled past an end the capsule
 * stretches and springs back. 1 = held without moving (open Display settings) */
static int cc_brightness_drag(int sy)
{
    struct cc_mod *m = &cm[CM_BR]; struct pkt p; float lv0 = cc_bl_level() / 101.f; int last = -1, moved = 0, held = 0; double t0 = now_ms();
    if (lv0 > 1) lv0 = 1;
    cc_press(m);
    while (cur_down) {
        cc_pkt(&p, 40);
        if (touch_cut) continue;
        if (!moved && abs(cur_y - sy) > 6) moved = 1;
        if (!moved && now_ms() - t0 > 550) { held = 1; break; }
        float raw = lv0 + (sy - cur_y) / (float)BR_H, top = pw_mode == PW_SAVE ? 40 / 101.f : 1, lv = raw < 0 ? 0 : raw > top ? top : raw;
        if (lv0 > top && raw > top) { lv0 = lv = top; sy = cur_y; raw = top; }        /* power saving: it cannot go above 40 */
        spr_kind(&m->oy, .14f, .9f); m->oy.to = -rb_give((raw - lv) * BR_H, 38);
        int nb = (int)(lv * 101 + .5f); if (nb < 2) nb = 2;
        if (nb != last) {
            if (last >= 0 || moved) { sysfs_put(BL_PATH, nb); for (int y = m->y; y < m->y + m->h; y++) memcpy(cs.panel + y * W + m->x, cs.blur + y * W + m->x, (size_t)m->w * 2); cc_slider_paint(cs.panel, lv); m->dirty = 1; }
            last = nb;
        }
    }
    cc_unpress(m);
    return held;
}
/* swipe up in the Control Centre: the modules go up with the finger and home comes into focus below them */
static int cc_close_drag(int sy, int from_launcher)
{
    static struct pkt p; const uint16_t *under = cs.under; uint16_t *home = img_app; int fades = 0;
    if (cc_in_app) memcpy(home, cc_app_frame, HM_FRAME_BYTES);
    else if (launcher_enabled) render_launcher(home, now_ms()); else if (have_cache_home) memcpy(home, img_cache_home, HM_FRAME_BYTES); else memset(home, 0, HM_FRAME_BYTES);
    for (int i = 0; i < cm_n; i++) { fades |= cm[i].fade < 1; cm[i].fade = 1; }      /* img_app is the home now: no old pictures, no caption */
    cs.cap.x = cs.cap.to = cs.cap.v = 0; cs.under = home; cs.full = 1; (void)fades;
    double vel = 0, lt = now_ms(); int ly = sy; float px = CC_PULL;
    while (cur_down) {
        grab_on = 1; cc_pkt(&p, 40); grab_on = 0;
        double t = now_ms(); if (t > lt) { vel = 0.6 * vel + 0.4 * (cur_y - ly) / (t - lt); ly = cur_y; lt = t; }
        px = CC_PULL - (sy - cur_y); cc_follow(px);
    }
    if (px > CC_PULL * .7f && vel > -0.4) { cs.under = under; cc_come(0); return 0; }    /* not far enough: it comes back */
    if (!from_launcher && !cc_in_app) nav_start(NAV_HOME);  /* el reproductor va al inicio durante el fundido */
    cc_leave(home);
    if (cc_in_app) { cc_app_restore(); return 1; }
    if (from_launcher) { launcher_present(); return 1; }
    nav_wait(3000); if (!launcher_resume()) cmd('R');
    return 1;
}
/* Now Playing held down: normal <-> wide. Every module goes to its new place on its own */
static int cc_save;
static void cc_np_resize(void)
{
    struct { int x, y, w; } old[CM_TILE + CT_N]; int nw = !cc_np_wide;
    if (!cc_layout_fits(cc_tiles, cc_ntiles, nw)) { cc_set_caption(tr("No caben más controles: quita alguno")); return; }
    for (int i = 0; i < cm_n; i++) { old[i].x = cm[i].x; old[i].y = cm[i].y; old[i].w = cm[i].w; }
    memcpy(img_app + CC_Y * W, cs.panel + CC_Y * W, (size_t)(H - CC_Y) * W * 2);
    cc_np_wide = nw; cc_save = 1;
    cc_render(cs.panel, cs.blur);
    for (int i = 0; i < cm_n; i++) {
        struct cc_mod *m = &cm[i];
        m->mx.x = old[i].x + old[i].w / 2.f - m->x - m->w / 2.f; m->my.x = (float)(old[i].y - m->y); m->sw.x = (float)old[i].w / m->w;
        m->mx.to = m->my.to = 0; m->sw.to = 1; spr_kind(&m->mx, .44f, .74f); spr_kind(&m->my, .44f, .74f); spr_kind(&m->sw, .44f, .74f);
        if (i == CM_NP) { m->fx = old[i].x; m->fy = old[i].y; m->fw = old[i].w; m->fh = m->h; m->fade = 0; m->fs = .13f; }
    }
    cc_set_caption(tr(nw ? "Reproductor ancho" : "Reproductor compacto"));
    lg("cc: reproductor %s", nw ? "ancho" : "compacto");
}
static void cc_session_body(uint16_t *under, uint16_t *panel, uint16_t *blur, int start_y);
static void cc_session(uint16_t *under, uint16_t *panel, uint16_t *blur, int start_y)
{
    hb_block++; cc_session_body(under, panel, blur, start_y); hb_block--;
    if (cc_save) { cc_save = 0; lconf_save(); }
}
static void cc_lift(struct pkt *p) { while (cur_down) cc_pkt(p, 200); }     /* until the finger leaves */
/* start_y: >= 0 pulled down by a finger from there, -1 opens by itself, -2 already on screen */
static void cc_session_body(uint16_t *under, uint16_t *panel, uint16_t *blur, int start_y)
{
    const int from_launcher = cc_from_launcher; struct pkt p; double idle = now_ms();
    cs.under = under; cs.blur = blur; cs.panel = panel;
    cc_mods_rest(); cs.bg = cs.pull = cs.cap = spr_make(0, 0, .4f, 1); cs.full = cs.was = cs.was_full = 0; cs.t = 0; cs.c0 = cs.c1 = 0;
    if (start_y == -2) cs.bg.x = cs.bg.to = 1;
    else { for (int i = 0; i < cm_n; i++) cm[i].in.x = 0; cc_all(0, .4f, 1, 0, 0); cs.full = 1; }
    if (start_y >= 0) {                                      /* tirar hacia abajo */
        double vel = 0, lt = now_ms(); int ly = start_y;
        while (cur_down) {
            grab_on = 1; cc_pkt(&p, 40); grab_on = 0;
            double t = now_ms(); if (t > lt) { vel = 0.6 * vel + 0.4 * (cur_y - ly) / (t - lt); ly = cur_y; lt = t; }
            cc_follow((float)(cur_y - start_y));
        }
        float px = (float)(cur_y - start_y);
        lg("cc: suelta a %.0f px, vel=%.2f", px, vel);
        if ((px < CC_PULL * .35f && vel < 0.3) || vel < -0.5) { cc_leave(under); goto out; }
    }
    if (start_y != -2) cc_come(start_y < 0);
    for (;;) {
        if (!cc_pkt(&p, 200)) {
            if (cc_save && now_ms() - idle > 600) { cc_save = 0; lconf_save(); }
            if (cc_ext_poll()) cc_tiles_change(CT_NOISE, CT_BT, -1);      /* puede dejar un rotulo (error de los auriculares) */
            if (cc_pp_until && now_ms() >= cc_pp_until) npx_changed = 1;   /* fin del estado optimista: repintar con el real */
            if (npx_changed) { npx_changed = 0; cc_mod_change(CM_NP); }
            else if (cc_np_wide) {                          /* la barra de progreso avanza: solo las filas del modulo */
                struct np_info ni; npx_snapshot(&ni, 0, 0);
                if (cc_np_prog_px(&ni) != cc_prog_drawn) { cc_mod_paint(panel, blur, CM_NP); cm[CM_NP].dirty = 1; }
            }
            continue;
        }
        idle = now_ms();
        if (!p.down) continue;
        const int sx = p.x, sy = p.y, hit = cc_hit(sx, sy);
        if (hit == 101) {                                    /* brillo (iOS); mantener: sus ajustes */
            if (cc_brightness_drag(sy) && !cc_in_app) { cc_lift(&p); if (touch_cut) continue; cc_go_settings(SET_DISPLAY); return; }
            continue;
        }
        /* un boton del modulo de reproduccion: solo se marca su circulo (no toda la tarjeta) */
        const int npd = hit == 100 ? cc_np_zone(sx, sy) : 0, mi = hit < 0 ? -1 : hit == 100 ? CM_NP : CM_TILE + (hit >= 200 ? hit - 200 : hit);
        const double t_down = now_ms();
        struct cc_mod *pm = mi >= 0 ? &cm[mi] : 0;
        if (npd) { cc_np_pressed = npd; cc_mod_change(CM_NP); cm[CM_NP].fade = .5f; } else if (pm) cc_press(pm);
        /* decidir pronto: toque, pagina horizontal o subir al inicio */
        int dir = 0;
        while (cur_down) {
            if (!dir && hit >= 0 && now_ms() - t_down > 550) { dir = hit == 100 ? 5 : 4; break; }   /* mantener pulsado (el reproductor: cambia de tamano) */
            if (!cc_pkt(&p, 30)) continue;
            if (touch_cut) { dir = 3; continue; }
            int dx = cur_x - sx, dy = cur_y - sy;
            if (dir != 3 && dx < -14 && -dx > abs(dy)) { dir = 1; break; }        /* izquierda: reproductor */
            if (dir != 3 && dy < -14 && -dy > abs(dx)) { dir = 2; break; }        /* arriba: inicio */
            if (abs(dx) > 14 || dy > 14) dir = 3;
            if (pm && !npd) { pm->ox.to = rb_give((float)dx, 34); pm->oy.to = rb_give((float)dy, 34); spr_kind(&pm->ox, .16f, .85f); spr_kind(&pm->oy, .16f, .85f); }   /* el cristal cede hacia el dedo */
        }
        if (touch_cut) dir = 3;
        if (npd) { cc_np_pressed = 0; cc_mod_change(CM_NP); }
        if (pm && !npd) cc_unpress(pm);
        if (dir == 5) { cc_np_resize(); cc_lift(&p); idle = now_ms(); continue; }
        if (dir == 4) {
            /* mantener pulsado: la pagina de Ajustes de ese control (como en iOS) */
            const int tl = cc_tiles[mi - CM_TILE];
            lg("cc: mantener pulsado %d", tl);
            cc_lift(&p); if (touch_cut) continue;
            switch (tl) {
            /* Bluetooth: its settings page only (19-12, owner: like every other control; the noise
             * modes of the headphones have their own control, CT_NOISE) */
            case CT_BT: case CT_AIRPLANE: case CT_WIRELESS: cc_go_settings(SET_WIRELESS); return;
            case CT_NOISE: {
                cc_still();
                if (!cc_noise_menu(panel, mi)) { cc_tiles_change(CT_NOISE, CT_BT, -1); cs.full = 1; continue; }
                cc_go_settings(SET_BUDS); return; }
            case CT_NOCHARGE: case CT_POWER: cc_go_settings(SET_POWER); return;
            case CT_DAC: cc_go_settings(SET_USB); return;
            case CT_FILTER: case CT_GAIN: case CT_MSEB: case CT_EQ: cc_go_settings(SET_SOUND); return;
            case CT_FILES: cc_go_app("files"); return;
            case CT_SLEEP: cc_go_settings(SET_ROOT); return;
            default: cc_go_settings(SET_CCPAGE); return;
            }
        }
        if (dir == 1) { cc_still(); if (cc_to_player(panel, sx)) return; continue; }
        if (dir == 2) { if (cc_close_drag(sy, from_launcher)) return; continue; }
        if (dir == 3) continue;
        if (hit < 0) break;                                   /* toque fuera: cerrar */
        /* controles: play/pausa = todo lo que hay a la derecha de la caratula (arriba); abajo,
         * mitad izquierda anterior, mitad derecha siguiente */
        if (npd) {
            if (npd == 1) {                     /* optimista: se muestra ya lo pedido */
                struct np_info cur; npx_snapshot(&cur, 0, 0);
                cc_pp_force = !cc_playing(&cur); cc_pp_t = now_ms(); cc_pp_until = cc_pp_t + 9000;
                cc_mod_paint(panel, blur, CM_NP);           /* (the fade towards it is already under way) */
            }
            lg("cc: control %d, %.0f ms", npd, now_ms() - t_down);
            cc_pc_async(npd);                   /* la orden (volver a poner la cola tarda ~1 s) fuera del hilo de la interfaz */
            npx_kick_until = now_ms() + 4000;
            continue;
        }
        if (hit == 100) {
            if (cc_player_right) {              /* volver al reproductor */
                cc_still(); struct spr s = spr_make(0, W, .36f, 1); SPR_PLAY(s, .5f, cc_hpage(panel, under, -(int)(s.x + .5f)));
                cmd('R'); return; }
            cc_leave(under);
            if (cc_in_app) { np_from_screen(cc_app_frame); cc_app_restore(); return; }
            cc_open_app("nowplaying"); return;
        }
        const int tile = cc_tiles[mi - CM_TILE]; int t2 = -1, t3 = -1;
        switch (tile) {
        case CT_AIRPLANE: {
            const char *why = 0; int r = cc_air_toggle(&why); t2 = CT_WIRELESS; t3 = CT_BT;
            if (r >= 0) cc_set_caption(tr(r ? "Modo avión activado" : "Modo avión desactivado"));
            else if (why) cc_set_caption(why);
            cs.full = 1; break; }
        case CT_NOISE: cc_set_caption(cc_noise_tap()); break;
        case CT_NOCHARGE:
            pw_set_nocharge(!pw_nocharge);
            cc_set_caption(tr(pw_nocharge ? "Solo USB: la batería no se carga" : "Carga de la batería activada")); break;
        case CT_POWER:
            pw_mode = pw_mode == PW_SAVE ? PW_NORMAL : PW_SAVE; pw_apply(); cc_mod_paint(panel, blur, CM_BR); cm[CM_BR].dirty = 1;      /* (it may lower the brightness) */
            cc_set_caption(tr(pw_mode == PW_SAVE ? "Modo Ahorro" : "Modo Normal")); break;
        case CT_FILTER: {
            int n; const int *vv = filt_vals(&n), cur = au_filt_cur; int i = 0;
            for (int k = 0; k < n; k++) if (vv[k] == cur) i = k;
            au_filt_i = (i + 1) % n; apply_filter();
#ifdef HM_MODEL_R1
            cc_set_caption(tr(O_FILT_CS[au_filt_i])); break; }
#else
            cc_set_caption(tr(n == 7 ? O_FILT8[au_filt_i] : O_FILT2[au_filt_i])); break; }
#endif
        /* 19-12 (owner): every control follows one rule: a tap does its action, holding it opens
         * its settings page (dir == 4 above). A tap anywhere on the Bluetooth module (circle or
         * name) and on the Wi-Fi button only switches it, like iOS; the name used to open
         * Wireless (or the headphones) and, inside an app, close that app, and with noise-control
         * headphones the circle cycled their noise modes (that is the CT_NOISE control's job). */
        case CT_BT: {
            int on = cc_bt_toggle(); t2 = CT_AIRPLANE;
            if (on) cc_air_radio_on();
            cc_set_caption(tr(on ? "Bluetooth activado" : "Bluetooth desactivado"));
            break; }
        case CT_WIRELESS: {
            const char *why = 0; int r = cc_wifi_toggle(&why); t2 = CT_AIRPLANE;
            if (r >= 0) cc_set_caption(tr(r ? "Wi-Fi activado" : "Wi-Fi desactivado"));
            else if (why) cc_set_caption(why);
            cs.full = 1; break; }                   /* (it may have asked something over the panel) */
        case CT_DAC: cc_go_app("dac"); return;          /* dac app (15-12); mantener pulsado: Ajustes > USB */
        case CT_FILES: cc_go_app("files"); return;
        case CT_SETTINGS: cc_go_settings(SET_ROOT); return;
        case CT_GAIN:
            if (ps_v[PS_LINEOUT]) { cc_set_caption(tr("No disponible con la salida de línea")); break; }
            ps_set_now(PS_GAIN, !ps_v[PS_GAIN]); cc_set_caption(tr(ps_v[PS_GAIN] ? "Ganancia alta" : "Ganancia baja")); break;
        case CT_MSEB:
            ps_set_now(PS_MSEB, !ps_v[PS_MSEB]); cc_set_caption(tr(ps_v[PS_MSEB] ? "MSEB activado" : "MSEB desactivado")); break;
        case CT_EQ:
            ps_set_now(PS_EQ, !ps_v[PS_EQ]); cc_set_caption(tr(ps_v[PS_EQ] ? "Ecualizador activado" : "Ecualizador desactivado")); break;
        case CT_SLEEP: {                                       /* no -> 15 -> 30 -> 45 -> 60 -> 90 -> 120 -> no */
            ss_derive(); ui_sleep_i = (ui_sleep_i + 1) % 7; ssa_sleep();
            if (ui_sleep_i) { char t[64]; snprintf(t, sizeof t, tr("Apagado en %d min"), V_SLEEP[ui_sleep_i]); cc_set_caption(t); }
            else cc_set_caption(tr("Temporizador desactivado"));
            break; }
        }
        cc_tiles_change(tile, t2, t3);
    }
    cc_leave(under);
out:
    if (cc_in_app) cc_app_restore();
    else if (from_launcher) launcher_present(); else cmd('R');
}
/* gesto de arriba dentro de una app propia (fr0 = la pantalla de la app): centro de control o
 * reproductor siguiendo al dedo; al cerrar, la app vuelve a estar como estaba */
static void own_top_gesture(int sx, int sy)
{
    static uint16_t *keep; if (!keep) keep = lazy_alloc((void **)&keep, HM_FRAME_BYTES, 0);
    if (!keep) { drain_until_up(); return; }
    struct kb_kept kb; kb_keep(&kb);                      /* the app may be asking for a text */
    memcpy(keep, fr0, HM_FRAME_BYTES);
    int act = sx < W / 2 ? G.top : G.top_r;
    lg("gesto de arriba en app: %s", act == GA_CC ? "centro de control" : act == GA_PLAYER ? "reproductor" : "nada");
    if (act == GA_CC) {
        cc_in_app = 1; cc_app_frame = keep; cc_player_right = 0; ps_start(); ps_refresh();
        if (cc_prepare()) cc_session(img_under, img_base, img_sheet, sy);
        cc_in_app = 0; cc_app_frame = 0;
    } else if (act == GA_PLAYER) {
        /* la hoja del reproductor baja siguiendo al dedo (nowui.inc.c) */
        np_from_edge(keep, PGV_TOP, sy);
    } else drain_until_up();
    drain_until_up(); kb_back(&kb);
    memcpy(fr0, keep, HM_FRAME_BYTES); present();
}

/* Now Playing hacia arriba (desde el centro de la pantalla): el panel sube y aparece el inicio */
static void plane_up(int sy)
{
    memcpy(img_sheet, visible(), HM_FRAME_BYTES);
    if (st->ov_saved) for (uint32_t r = 0; r < st->ov_uh; r++)
        memcpy(img_sheet + (st->ov_uy + r) * W + st->ov_ux, st->ov_under + r * st->ov_uw, st->ov_uw * 2);
    have_under = 0; st->ov_on = 0; ov_cur = 0;
    cmd('C');
    double tc = now_ms(); while (!st->capture && now_ms() - tc < 200) msleep(2);
    if (!st->capture) return;
    if (!panel_up_home(img_sheet, sy, 0)) cmd('R');
}
