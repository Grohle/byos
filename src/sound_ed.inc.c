/* sound_ed.inc.c - editores de sonido propios (Ajustes > Sonido): ecualizador grafico de 10
 * bandas con sus estilos, ajuste fino de MSEB y ecualizador parametrico (PEQ). Sustituyen a los
 * editores de HiBy (hiby_equalizer, hiby_tune, hiby_peq). Incluido desde sysset.inc.c.
 *
 * Valores: los mismos que usan los editores de fabrica, por la API 'S' (libreria v10, claves
 * de valores "eqbands", "msebv", "peq" con op=getv/setv, ver hibymod_disp.c st_vec):
 *   - ecualizador: tabla float[10][10] de curvas (0 = Personalizado) en /usr/data/eq.ini y en la
 *     memoria del reproductor; el estilo es la clave "eqpreset"; a cada estilo se le suma un
 *     nivel entero guardado en user.ini+0x3e8 (setting 0x3a; se respeta al dibujar y al editar);
 *   - MSEB: 10 enteros 0..margen (centro = margen/2) en user.ini+0x428; margen "msebrange";
 *   - PEQ: /usr/data/peq/none.peq (lo que su editor deja activo: 0xff + preamp + 10 bandas +
 *     nombre UTF-16) que el shell escribe y la libreria aplica; preajustes = otros *.peq (o
 *     ParametricEQ.txt de AutoEQ renombrado, que HiBy tambien lee); MSEB: preajustes propios en
 *     /usr/data/hibymod/mseb_presets.txt.
 * Cada cambio se ve al instante; un hilo (se_thread) lo manda al reproductor como mucho 4
 * veces/s fundiendo los seguidos de la misma clave (cada cambio reescribe un fichero en flash).
 * Sin libreria v10 (respuesta -ENOENT/-ENOEXEC) el editor lo dice y ofrece el de HiBy.
 *
 * Dibujo sin estado del dispositivo (SE_RENDER_ONLY: tests/sound_render.c lo pinta en el PC).
 * Prefijo se_ (comun), seq_ (ecualizador), sem_ (MSEB), sep_ (PEQ). */

#define SE_TOP (NAVH + 30)
#define SE_CARD rgb(28, 28, 30)
#define SE_SEP rgb(56, 56, 58)
#define SE_BLUE rgb(10, 132, 255)
#define SE_GREY rgb(142, 142, 147)
#define SE_TRACK rgb(72, 72, 76)

/* ------------------------------------------------------------------ estado */
static float seq_tab[10][10];            /* curvas de los 10 estilos (dB) */
static int seq_off[10];                  /* nivel de cada estilo (user.ini+0x3e8) */
static int seq_drag = -1;                /* banda que se arrastra (-1 ninguna) */
static float seq_chip_x;                 /* desplazamiento de la fila de estilos */
static int seq_lit = -1;                 /* the style with the finger on it */
static int sem_v[10], sem_range = 40;    /* MSEB: 0..margen */
static int sem_drag = -1;
struct sep_band { float f, q, g; int mode, on; };
static struct { float pre; struct sep_band b[10]; } sep;   /* PEQ activo */
static int sep_sel;                      /* banda elegida */
static int sep_drag = -1;
static int se_unsup;                     /* 1: la libreria no tiene los editores (v10) */
static char se_presets[24][40]; static int se_npre;   /* preajustes de la pagina abierta */

/* curvas de fabrica (copia de la tabla del reproductor, 0x81e400): por si no hay eq.ini */
static const signed char SEQ_DEF[10][10] = {
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, { 3, 1, 0, -2, -4, -4, -2, 0, 1, 2 }, { -2, 0, 2, 1, 0, 0, 0, 0, -2, -4 }, { 0, 8, 8, 4, 0, 0, 0, 0, 2, 2 },
    { 0, 0, 0, 4, 4, 4, 0, 2, 3, 4 }, { -2, 0, 2, 4, -2, -2, 0, 0, 4, 4 }, { -2, 3, 4, 1, -2, -2, 0, 0, 4, 4 }, { -6, 0, 0, 0, 0, 0, 2, 0, 2, 0 },
    { -4, 0, 2, 1, 0, 0, 0, 0, -4, -6 }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };
static const char *const SEQ_HZ[10] = { "31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k" };
static const float SEP_DEFHZ[10] = { 31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000 };
static void seq_defaults(void) { for (int p = 0; p < 10; p++) for (int i = 0; i < 10; i++) seq_tab[p][i] = SEQ_DEF[p][i]; memset(seq_off, 0, sizeof seq_off); }
static void sep_defaults(void)
{
    sep.pre = 0;
    for (int i = 0; i < 10; i++) sep.b[i] = (struct sep_band){ SEP_DEFHZ[i], 1.41f, 0, i == 0 ? 0 : i == 9 ? 2 : 1, 1 };
}
static float seq_val(int p, int i) { return seq_tab[p][i] + seq_off[p]; }   /* lo que suena (dB) */

/* ------------------------------------------------------------------ zonas tactiles del ultimo dibujo */
enum { SEK_TAP, SEK_HSLIDE, SEK_VSLIDE, SEK_2D, SEK_HSCROLL, SEK_SWITCH };
struct se_hit { short x0, y0, x1, y1, id; char kind; };
static struct se_hit se_h[80]; static int se_nh;
static float se_scroll;                  /* whole px; < 0 past the top */
static int se_lit = -1;                  /* id with the finger on it: its row (or ficha) is drawn lit */
/* what moves on a spring here (knobs, the pill of a segmented control, the bands) is known to sw_at() by the address
 * of its id; se_forget(): another page, with other things under the same ids */
#define SE_KEYS 64
static const int se_key[SE_KEYS];
static void se_forget(void) { for (int i = 0; i < (int)(sizeof sw_a / sizeof *sw_a); i++) if (sw_a[i].iv >= se_key && sw_a[i].iv < se_key + SE_KEYS) sw_a[i].iv = 0; }
static void se_hit(int x0, int y0, int x1, int y1, int id, int kind)
{
    if (y0 < SE_TOP) y0 = SE_TOP;
    if (y1 <= y0 || y0 >= H || se_nh >= (int)(sizeof se_h / sizeof *se_h)) return;
    se_h[se_nh++] = (struct se_hit){ (short)x0, (short)y0, (short)x1, (short)y1, (short)id, (char)kind };
}

/* ------------------------------------------------------------------ piezas de dibujo */
static int se_cy0, se_cy1;               /* the last card: where its corners are */
static void se_card(uint16_t *d, int y, int h) { se_cy0 = y; se_cy1 = y + h; if (y < H && y + h > SE_TOP) fill_rrect(d, 16, y, W - 32, h, 10, SE_CARD, 255); }
/* the row of that id lit, if the finger is on it: round only where the card is */
static void se_light(uint16_t *d, int y, int h, int id)
{
    if (id != se_lit || y >= H || y + h <= SE_TOP) return;
    const int a = y <= se_cy0, b = y + h >= se_cy1; const uint16_t c = rgb(58, 58, 60);
    fill_rrect(d, 16, y, W - 32, h, a || b ? 10 : 0, c, 255);
    if (a != b) fill_rrect(d, 16, a ? y + h - 12 : y, W - 32, 12, 0, c, 255);
}
static void se_hsep(uint16_t *d, int x0, int y) { if (y >= SE_TOP && y < H) for (int x = x0; x < W - 16; x++) d[y * W + x] = SE_SEP; }
static void se_text(uint16_t *d, int x, int base, const char *s, int size, uint16_t c, int maxw) { draw_text(d, x, base, s, size, c, maxw, SE_TOP, H); }
static void se_text_r(uint16_t *d, int xr, int base, const char *s, int size, uint16_t c) { se_text(d, xr - tw_n(s, size, -1), base, s, size, c, 0); }
static void se_text_c(uint16_t *d, int xc, int base, const char *s, int size, uint16_t c) { se_text(d, xc - tw_n(s, size, -1) / 2, base, s, size, c, 0); }
static int se_header(uint16_t *d, int y, const char *s) { se_text(d, 32, y + 20, s, 12, SE_GREY, W - 64); return y + 28; }
static int se_footer(uint16_t *d, int y, const char *s) { y += 8; return y + draw_wrapped(d, 32, y, W - 48, s, 12, SE_GREY, 16, d != 0); }
/* linea gruesa suavizada (circulos solapados: pocos px, sin coma fija) */
static void se_line(uint16_t *d, float x0, float y0, float x1, float y1, float r, uint16_t c, int a)
{
    float dx = x1 - x0, dy = y1 - y0; int n = (int)(sqrtf(dx * dx + dy * dy) / 0.8f) + 1;
    for (int i = 0; i <= n; i++) { float yy = y0 + dy * i / n; if (yy > SE_TOP + r && yy < H - r) fill_circle(d, x0 + dx * i / n, yy, r, c, a); }
}
static void se_px(uint16_t *d, int x, int y, uint16_t c, int a)
{
    if (x < 0 || x >= W || y < SE_TOP || y >= H) return;
    uint16_t *p = d + y * W + x; unsigned q = *p, na = 255 - a;
    *p = (uint16_t)(((((c >> 11) * a + (q >> 11) * na) / 255) << 11) | (((((c >> 5) & 63) * a + ((q >> 5) & 63) * na) / 255) << 5) | (((c & 31) * a + (q & 31) * na) / 255));
}
static void se_toggle_row(uint16_t *d, int y, const char *title, int on, int dis, int id, int first, int last)
{
    (void)first; (void)last;
    se_text(d, 32, y + 28, title, 15, dis ? rgb(99, 99, 102) : 0xFFFF, W - 32 - 51 - 12 - 32 - 8);
    const struct swanim *e = sw_at(&se_key[id], on ? 1.f : 0.f, 0.82f);
    if (y + 40 > SE_TOP && y < H) sp_switch_g(d, W - 16 - 12 - 51, y + 6, e->k.x, dis, sw_unit(e->g.x));
    se_hit(16, y, W - 16, y + ROWH, id, SEK_SWITCH);
}
static void se_action_row(uint16_t *d, int y, const char *title, uint16_t c, int id)
{
    se_light(d, y, ROWH, id);
    se_text(d, 32, y + 28, title, 15, c, W - 64);
    se_hit(16, y, W - 16, y + ROWH, id, SEK_TAP);
}
/* control segmentado de iOS (oscuro): the pill goes to the chosen one on a spring, and gives a little under the finger */
static void se_seg(uint16_t *d, int x, int y, int w, int h, const char *const *opt, int n, int sel, int dim, int id0)
{
    if (y + h < SE_TOP || y > H) return;
    fill_rrect(d, x, y, w, h, 8, rgb(48, 48, 51), 255);
    float cw = (float)w / n; const struct swanim *e = sw_at(&se_key[id0], (float)sel, 1);
    const float u = e->k.x; const int in = 2 + (int)(1.6f * sw_unit(e->g.x)), pw = (int)cw - 2 * in;
    for (int i = 1; i < n; i++) if (i < u - .02f || i > u + 1.02f) for (int yy = y + 8; yy < y + h - 8; yy++) se_px(d, x + (int)(cw * i), yy, rgb(99, 99, 102), 160);
    fill_rrect(d, x + (int)(cw * u + .5f) + in, y + in, pw, h - 2 * in, 7, dim ? rgb(72, 72, 76) : rgb(99, 99, 104), 255);
    for (int i = 0; i < n; i++) {
        int cx0 = x + (int)(cw * i), cx1 = x + (int)(cw * (i + 1));
        const char *t = opt[i]; int sz = 13; while (sz > 11 && tw_n(t, sz, -1) > cx1 - cx0 - 10) sz--;
        int tw = tw_n(t, sz, -1); if (tw > cx1 - cx0 - 8) tw = cx1 - cx0 - 8;
        se_text(d, (cx0 + cx1 - tw) / 2, y + h / 2 + sz / 2 - 1, t, sz, dim || (se_lit == id0 + i && i != sel) ? rgb(150, 150, 154) : 0xFFFF, cx1 - cx0 - 8);
        se_hit(cx0, y, cx1, y + h, id0 + i, SEK_TAP);
    }
}
/* deslizador horizontal; f en 0..1, fc = origen del relleno (0 izquierda, .5 centro). The knob goes to its place on a
 * spring, or stays under the finger that drags it (between two values too) */
static void se_hslider(uint16_t *d, int x0, int x1, int cy, float f, float fc, int dim, int id)
{
    float g; f = sl_knob(&se_key[id], sw_unit(f), &g);
    if (cy < SE_TOP - 16 || cy > H + 16) return;
    float kx = x0 + f * (x1 - x0), ox = x0 + fc * (x1 - x0);
    fill_rrect(d, x0, cy - 2, x1 - x0, 4, 2, SE_TRACK, 255);
    if (fc > 0) fill_rrect(d, (int)ox - 1, cy - 6, 2, 12, 1, rgb(110, 110, 115), 255);
    int a = (int)(kx < ox ? kx : ox), b = (int)(kx < ox ? ox : kx);
    if (b - a > 0) fill_rrect(d, a, cy - 2, b - a + (fc > 0 ? 0 : 2), 4, 2, dim ? rgb(60, 80, 110) : SE_BLUE, 255);
    fill_circle(d, kx, cy + 1.5f, 14 + 1.5f * g, 0, 70);
    fill_circle(d, kx, cy, 13.5f + 1.5f * g, dim ? rgb(150, 150, 154) : 0xFFFF, 255);
}
/* fila de deslizador con titulo y valor arriba (y opcionalmente los extremos abajo): alto 64/74 */
static int se_slider_row(uint16_t *d, int y, const char *title, const char *val, float f, float fc, const char *lo, const char *hi, int dim, int id)
{
    int h = lo ? 76 : 64;
    int vw = val ? tw_n(val, 15, -1) : 0;
    se_text(d, 32, y + 24, title, 15, dim ? rgb(150, 150, 154) : 0xFFFF, W - 64 - vw - 10);
    if (val) se_text_r(d, W - 32, y + 24, val, 15, SE_GREY);
    se_hslider(d, 34, W - 34, y + 44, f, fc, dim, id);
    if (lo) {
        int lw = (W - 64) / 2 - 4;
        se_text(d, 32, y + 68, lo, 11, SE_GREY, lw);
        int hw = tw_n(hi, 11, -1); if (hw > lw) hw = lw;
        se_text(d, W - 32 - hw, y + 68, hi, 11, SE_GREY, lw);
    }
    se_hit(16, y + 26, W - 16, y + 62, id, SEK_HSLIDE);
    return y + h;
}

/* barra de navegacion de Ajustes (fija), con boton a la derecha opcional */
static void se_navbar(uint16_t *d, const char *title, const char *back, const char *right)
{
    memcpy(d, fr1, HM_SB_H * W * 2);
    for (int yy = HM_SB_H; yy < SE_TOP; yy++) for (int x = 0; x < W; x++) d[yy * W + x] = rgb(12, 12, 13);
    for (int x = 0; x < W; x++) d[(SE_TOP - 1) * W + x] = rgb(38, 38, 40);
    for (int i = 0; i < 9; i++) { fill_rrect(d, 12 + i, 62 - i, 3, 3, 1.2f, SE_BLUE, 255); fill_rrect(d, 12 + i, 62 + i, 3, 3, 1.2f, SE_BLUE, 255); }
    int tw = tw_n(title, 17, -1); if (tw > 160) tw = 160;
    int rw = right ? tw_n(right, 16, -1) : 0;
    int side = (W - tw) / 2 - 8;
    int bmax = side - 28; if (bmax < 0) bmax = 0;
    const char *bl = back;
    if (bl && tw_n(bl, 16, -1) > bmax) { bl = tr("Atrás"); if (tw_n(bl, 16, -1) > bmax) bl = 0; }
    if (bl) draw_text(d, 28, 68, bl, 16, SE_BLUE, bmax, 0, H);
    draw_text(d, (W - tw) / 2, 68, title, 17, 0xFFFF, 160, 0, H);
    if (right) { if (rw > side - 8) rw = side - 8; draw_text(d, W - 14 - rw, 68, right, 16, SE_BLUE, side - 8, 0, H); }
}

/* ------------------------------------------------------------------ ecualizador */
#define SEQ_PX0 58
#define SEQ_PX1 290
#define SEQ_DB 12
static float seq_cx(int i) { return SEQ_PX0 + (SEQ_PX1 - SEQ_PX0) * i / 9.f; }
static int seq_py0, seq_py1;             /* zona de las bandas en el ultimo dibujo */
static float seq_y(float db) { float m = (seq_py0 + seq_py1) / 2.f; return m - db * (seq_py1 - seq_py0) / (2.f * SEQ_DB); }
static float seq_spline(const float *v, float t)   /* Catmull-Rom sobre los 10 puntos, t en 0..9 */
{
    int i = (int)t; if (i > 8) i = 8; if (i < 0) i = 0;
    float u = t - i, p0 = v[i > 0 ? i - 1 : 0], p1 = v[i], p2 = v[i + 1], p3 = v[i + 2 < 10 ? i + 2 : 9];
    return .5f * ((2 * p1) + (-p0 + p2) * u + (2 * p0 - 5 * p1 + 4 * p2 - p3) * u * u + (-p0 + 3 * p1 - 3 * p2 + p3) * u * u * u);
}
static const char *const O_SEQ[10] = { "Personalizado", "Pop", "Blues", "Clásica", "Jazz", "Rock", "Dance", "Metal", "Voz", "Plano" };   /* por indice (= O_EQPRESET) */
static const unsigned char SEQ_ORDER[10] = { 0, 9, 1, 5, 4, 3, 2, 6, 7, 8 };   /* orden de las fichas */
enum { SEQ_ID_ON = 1, SEQ_ID_BAND = 10, SEQ_ID_CHIPS = 30 };
static int seq_chips_w(void) { int x = 0; for (int i = 0; i < 10; i++) x += tw_n(tr(O_SEQ[i]), 14, -1) + 30 + 8; return x - 8; }
static void seq_draw(uint16_t *d, int on, int preset)
{
    if (preset < 0 || preset > 9) preset = 0;
    int y = SE_TOP + 10 - (int)se_scroll;
    se_card(d, y, ROWH);
    se_toggle_row(d, y, tr("Ecualizador"), on, 0, SEQ_ID_ON, 1, 1);
    y += ROWH + 12;
    /* tarjeta de la curva: nombre del estilo, rejilla de dB, curva y 10 deslizadores */
    int ch = 204; se_card(d, y, ch);
    se_text(d, 32, y + 22, tr(O_SEQ[preset]), 13, on ? SE_GREY : rgb(99, 99, 102), 200);
    seq_py0 = y + 40; seq_py1 = y + ch - 34;
    static const int grid[] = { 12, 6, 0, -6, -12 };
    for (int k = 0; k < 5; k++) {
        int gy = (int)(seq_y((float)grid[k]) + .5f);
        char b[8]; snprintf(b, sizeof b, grid[k] > 0 ? "+%d" : grid[k] < 0 ? "−%d" : "%d", grid[k] < 0 ? -grid[k] : grid[k]);
        se_text_r(d, 46, gy + 4, b, 10, rgb(99, 99, 102));
        for (int x = SEQ_PX0 - 6; x <= SEQ_PX1 + 6; x += grid[k] ? 4 : 1) se_px(d, x, gy, grid[k] ? rgb(80, 80, 84) : rgb(110, 110, 115), grid[k] ? 200 : 160);
    }
    /* each band goes to its value on a spring (another style: the whole curve changes shape), or stays under the finger */
    float v[10], big[10]; for (int i = 0; i < 10; i++) v[i] = 2 * SEQ_DB * sl_knob(&se_key[SEQ_ID_BAND + i], sw_unit((seq_val(preset, i) + SEQ_DB) / (2.f * SEQ_DB)), &big[i]) - SEQ_DB;
    uint16_t cc = on ? SE_BLUE : rgb(110, 110, 115);
    /* relleno suave entre la curva y 0 dB, y el trazo */
    float zy = seq_y(0), px = -1, py = 0;
    for (int x = SEQ_PX0; x <= SEQ_PX1; x++) {
        float t = (x - SEQ_PX0) * 9.f / (SEQ_PX1 - SEQ_PX0), cy = seq_y(seq_spline(v, t));
        int a = (int)(cy < zy ? cy : zy), b = (int)(cy < zy ? zy : cy);
        for (int yy = a; yy <= b; yy++) { float k = fabsf(yy - zy) / (fabsf(cy - zy) + 1); se_px(d, x, yy, cc, (int)(18 + 50 * k)); }
        if (px >= 0) se_line(d, px, py, (float)x, cy, 1.3f, cc, 255);
        px = (float)x; py = cy;
    }
    /* deslizadores: pista fina y mando; el que se arrastra, con su valor encima */
    for (int i = 0; i < 10; i++) {
        float cx = seq_cx(i), ky = seq_y(v[i]);
        fill_rrect(d, (int)cx - 1, seq_py0 - 2, 3, seq_py1 - seq_py0 + 4, 1.5f, rgb(58, 58, 62), 255);
        fill_circle(d, cx, ky + 1.5f, 9.5f + 2 * big[i], 0, 80);
        fill_circle(d, cx, ky, 9 + 2 * big[i], on ? 0xFFFF : rgb(170, 170, 175), 255);
        se_text_c(d, (int)cx, y + ch - 12, SEQ_HZ[i], 11, SE_GREY);
        se_hit((int)cx - 13, seq_py0 - 14, (int)cx + 13, seq_py1 + 14, SEQ_ID_BAND + i, SEK_VSLIDE);
        if (i == seq_drag) {
            char b[16]; float q = floorf(v[i] + .5f); snprintf(b, sizeof b, q > 0.05f ? "+%.0f dB" : q < -0.05f ? "−%.0f dB" : "0 dB", fabsf(q));
            int bw = tw_n(b, 13, -1) + 16, bx = (int)cx - bw / 2, by = (int)ky - 40;
            if (bx < 20) bx = 20; if (bx + bw > W - 20) bx = W - 20 - bw;
            fill_rrect(d, bx, by, bw, 24, 12, rgb(58, 58, 62), 255);
            se_text(d, bx + 8, by + 17, b, 13, 0xFFFF, 0);
        }
    }
    y += ch + 12;
    /* estilos: fila de fichas que se desplaza en horizontal */
    int x = 16 - (int)seq_chip_x;
    for (int k = 0; k < 10; k++) {
        int i = SEQ_ORDER[k];
        const char *t = tr(O_SEQ[i]); int w = tw_n(t, 14, -1) + 30;
        if (x + w > 0 && x < W) {
            int sel = i == preset;
            fill_rrect(d, x, y, w, 32, 16, sel ? (on ? SE_BLUE : rgb(72, 72, 76)) : se_lit == SEQ_ID_CHIPS && i == seq_lit ? rgb(72, 72, 76) : rgb(44, 44, 46), 255);
            se_text(d, x + 15, y + 21, t, 14, 0xFFFF, 0);
        }
        x += w + 8;
    }
    se_hit(0, y - 4, W, y + 36, SEQ_ID_CHIPS, SEK_HSCROLL);
    y += 32;
    se_footer(d, y + 4, tr(se_unsup ? "SE_OLD_HELP" : "SEQ_HELP"));
}
/* indice de la ficha en la x de pantalla (o -1) */
static int seq_chip_at(int sx)
{
    int x = 16 - (int)seq_chip_x;
    for (int k = 0; k < 10; k++) { int w = tw_n(tr(O_SEQ[SEQ_ORDER[k]]), 14, -1) + 30; if (sx >= x - 4 && sx < x + w + 4) return SEQ_ORDER[k]; x += w + 8; }
    return -1;
}

/* ------------------------------------------------------------------ MSEB */
static const char *const SEM_T[10][3] = {
    { "Temperatura general", "Fría y brillante", "Cálida y oscura" }, { "Extensión de graves", "Ligera", "Profunda" },
    { "Textura de graves", "Rápida", "Contundente" }, { "Cuerpo de las notas", "Nítido", "Grueso" },
    { "Voces", "Al fondo", "Al frente" }, { "Armónicos femeninos", "Limpios", "Vivos" },
    { "Sibilancia grave", "Suave", "Nítida" }, { "Sibilancia aguda", "Suave", "Nítida" },
    { "Respuesta al impulso", "Lenta y musical", "Rápida y dura" }, { "Aire", "Suave", "Nítido" } };
static const char *const O_SEMR[3] = { "±20", "±40", "±100" };
enum { SEM_ID_ON = 1, SEM_ID_RANGE = 2, SEM_ID_SL = 10, SEM_ID_RESET = 30, SEM_ID_SAVE = 31, SEM_ID_PRE = 40, SEM_ID_HIBY = 70 };
static int sem_ri(int r) { return r >= 200 ? 2 : r >= 80 ? 1 : 0; }
static int sem_end, sep_end;             /* heights of the last drawing: the texts take one line more or less in every language */
static int sem_content_h(void) { return sem_end ? sem_end : 12 + 44 + 60 + 28 + 44 + 28 + 10 * 76 + 14 + 14 + 44 + 28 + (se_npre + 2) * ROWH + 30 + (se_unsup ? 60 : 0); }
static void sem_draw(uint16_t *d, int on, int dis)
{
    int y = SE_TOP + 10 - (int)se_scroll;
    se_card(d, y, ROWH);
    se_toggle_row(d, y, "MSEB", on, dis, SEM_ID_ON, 1, 1);
    y += ROWH;
    y = se_footer(d, y, tr(dis ? "SEM_HELP_OFF" : "SEM_HELP")) + 14;
    if (se_unsup) {
        se_card(d, y, ROWH); se_action_row(d, y, tr("Abrir el editor de HiBy"), SE_BLUE, SEM_ID_HIBY); y += ROWH;
        y = se_footer(d, y, tr("SE_OLD_HELP")) + 14;
    }
    y = se_header(d, y, tr("MARGEN DE AJUSTE"));
    se_card(d, y, ROWH);
    se_seg(d, 28, y + 7, W - 56, 30, O_SEMR, 3, sem_ri(sem_range), 0, SEM_ID_RANGE * 10);
    y += ROWH + 14;
    y = se_header(d, y, tr("AJUSTE FINO"));
    se_card(d, y, 10 * 76);
    int half = sem_range / 2;
    for (int i = 0; i < 10; i++) {
        if (i) se_hsep(d, 32, y);
        int v = sem_v[i] - half; char b[12];
        snprintf(b, sizeof b, v > 0 ? "+%d" : v < 0 ? "−%d" : "0", v < 0 ? -v : v);
        if (y + 76 > SE_TOP && y < H) se_slider_row(d, y, tr(SEM_T[i][0]), b, sem_range ? (float)sem_v[i] / sem_range : .5f, .5f, tr(SEM_T[i][1]), tr(SEM_T[i][2]), !on, SEM_ID_SL + i);
        y += 76;
    }
    y += 14;
    y = se_header(d, y, tr("PREAJUSTES"));
    se_card(d, y, (se_npre + 2) * ROWH);
    for (int i = 0; i < se_npre; i++) { if (i) se_hsep(d, 32, y); se_action_row(d, y, se_presets[i], 0xFFFF, SEM_ID_PRE + i); y += ROWH; }
    if (se_npre) se_hsep(d, 32, y);
    se_action_row(d, y, tr("Guardar como preajuste…"), SE_BLUE, SEM_ID_SAVE); y += ROWH;
    se_hsep(d, 32, y);
    se_action_row(d, y, tr("Restablecer"), rgb(255, 69, 58), SEM_ID_RESET); y += ROWH;
    sem_end = y + (int)se_scroll - SE_TOP + 30;
}

/* ------------------------------------------------------------------ PEQ */
static const char *const O_SEPT[3] = { "Graves", "Pico", "Agudos" };
enum { SEP_ID_ON = 1, SEP_ID_GRAPH = 2, SEP_ID_BSEL = 10, SEP_ID_BON = 25, SEP_ID_TYPE = 30, SEP_ID_F = 40, SEP_ID_G = 41, SEP_ID_Q = 42, SEP_ID_PRE = 43,
       SEP_ID_SAVE = 50, SEP_ID_RESET = 51, SEP_ID_HIBY = 52, SEP_ID_AUTOEQ = 53, SEP_ID_PRESET = 60 };
static const uint16_t SEP_COL[10] = { 0xF9A6 /* rojo */, 0xFD20, 0xFEA0, 0x9E66, 0x3666, 0x2DDF, 0x041F, 0x5A1F, 0xB01F, 0xF8B2 };
#define SEP_FS 48000.f
static void sep_coef(const struct sep_band *b, double *c)   /* RBJ: b0 b1 b2 a1 a2 (a0 = 1) */
{
    double A = pow(10, b->g / 40.0), w0 = 2 * M_PI * b->f / SEP_FS, cw = cos(w0), sw = sin(w0), q = b->q < .1f ? .1f : b->q, al = sw / (2 * q), sA = 2 * sqrt(A) * al;
    double b0, b1, b2, a0, a1, a2;
    if (b->mode == 1) { b0 = 1 + al * A; b1 = -2 * cw; b2 = 1 - al * A; a0 = 1 + al / A; a1 = -2 * cw; a2 = 1 - al / A; }
    else if (b->mode == 0) { b0 = A * ((A + 1) - (A - 1) * cw + sA); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - sA);
                             a0 = (A + 1) + (A - 1) * cw + sA; a1 = -2 * ((A - 1) + (A + 1) * cw); a2 = (A + 1) + (A - 1) * cw - sA; }
    else { b0 = A * ((A + 1) + (A - 1) * cw + sA); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - sA);
           a0 = (A + 1) - (A - 1) * cw + sA; a1 = 2 * ((A - 1) - (A + 1) * cw); a2 = (A + 1) - (A - 1) * cw - sA; }
    c[0] = b0 / a0; c[1] = b1 / a0; c[2] = b2 / a0; c[3] = a1 / a0; c[4] = a2 / a0;
}
static float sep_db(const double *c, double w)                /* respuesta de un biquad en w */
{
    double c1 = cos(w), c2 = cos(2 * w);
    double num = c[0] * c[0] + c[1] * c[1] + c[2] * c[2] + 2 * (c[0] * c[1] + c[1] * c[2]) * c1 + 2 * c[0] * c[2] * c2;
    double den = 1 + c[3] * c[3] + c[4] * c[4] + 2 * (c[3] + c[3] * c[4]) * c1 + 2 * c[4] * c2;
    return den > 1e-12 && num > 1e-12 ? (float)(10 * log10(num / den)) : 0;
}
#define SEP_GX0 46
#define SEP_GX1 302
#define SEP_GDB 12
static int sep_gy0, sep_gy1;
static float sep_fx(float f) { return SEP_GX0 + (SEP_GX1 - SEP_GX0) * (float)(log10(f / 20.0) / 3.0); }
static float sep_xf(float x) { float t = (x - SEP_GX0) / (SEP_GX1 - SEP_GX0); return 20.f * powf(10.f, 3.f * t); }
static float sep_gy(float db) { float m = (sep_gy0 + sep_gy1) / 2.f; return m - db * (sep_gy1 - sep_gy0) / (2.f * SEP_GDB); }
static void sep_fmt_f(char *b, int n, float f) { if (f < 1000) snprintf(b, n, "%.0f Hz", f); else if (f < 10000) snprintf(b, n, "%.2g kHz", f / 1000); else snprintf(b, n, "%.1f kHz", f / 1000); }
static void sep_fmt_db(char *b, int n, float g) { if (fabsf(g) < .05f) snprintf(b, n, "0 dB"); else snprintf(b, n, g > 0 ? "+%.1f dB" : "−%.1f dB", fabsf(g)); }
/* frecuencia en escala logaritmica 30 Hz..20 kHz <-> 0..1 */
static float sep_f2t(float f) { return (float)(log(f / 30.0) / log(20000.0 / 30.0)); }
static float sep_t2f(float t) { return 30.f * powf(20000.f / 30.f, t); }
static float sep_q2t(float q) { return (float)(log(q / 0.2) / log(100.0)); }
static float sep_t2q(float t) { return 0.2f * powf(100.f, t); }
static int sep_content_h(void) { return sep_end ? sep_end : 12 + 44 + 60 + 214 + 50 + 28 + 2 * 44 + 3 * 64 + 14 + 28 + 64 + 14 + 28 + (se_npre + 3) * ROWH + 30 + (se_unsup ? 60 : 0); }
static void sep_draw(uint16_t *d, int on)
{
    int y = SE_TOP + 10 - (int)se_scroll;
    se_card(d, y, ROWH);
    se_toggle_row(d, y, tr("Ecualizador paramétrico"), on, 0, SEP_ID_ON, 1, 1);
    y += ROWH;
    y = se_footer(d, y, tr("SEP_HELP")) + 14;
    if (se_unsup) {
        se_card(d, y, ROWH); se_action_row(d, y, tr("Abrir el editor de HiBy"), SE_BLUE, SEP_ID_HIBY); y += ROWH;
        y = se_footer(d, y, tr("SE_OLD_HELP")) + 14;
    }
    /* grafica: respuesta de las 10 bandas (48 kHz), rejilla de frecuencias y dB, puntos de las bandas */
    int gh = 200; se_card(d, y, gh);
    sep_gy0 = y + 16; sep_gy1 = y + gh - 34;
    if (y + gh > SE_TOP && y < H) {
        static const int fl[] = { 50, 100, 200, 500, 1000, 2000, 5000, 10000 };
        for (int k = 0; k < 8; k++) { int gx = (int)sep_fx((float)fl[k]); for (int yy = sep_gy0; yy <= sep_gy1; yy += 3) se_px(d, gx, yy, rgb(80, 80, 84), 170); }
        static const char *const fll[] = { "100", "1k", "10k" }; static const int flv[] = { 100, 1000, 10000 };
        for (int k = 0; k < 3; k++) se_text_c(d, (int)sep_fx((float)flv[k]), y + gh - 12, fll[k], 11, SE_GREY);
        static const int grid[] = { 12, 6, 0, -6, -12 };
        for (int k = 0; k < 5; k++) {
            int gy = (int)(sep_gy(grid[k]) + .5f); char b[8];
            snprintf(b, sizeof b, grid[k] > 0 ? "+%d" : grid[k] < 0 ? "−%d" : "%d", grid[k] < 0 ? -grid[k] : grid[k]);
            se_text_r(d, SEP_GX0 - 6, gy + 4, b, 10, rgb(99, 99, 102));
            for (int x = SEP_GX0; x <= SEP_GX1; x += grid[k] ? 4 : 1) se_px(d, x, gy, grid[k] ? rgb(80, 80, 84) : rgb(110, 110, 115), grid[k] ? 200 : 160);
        }
        double cf[10][5]; int nb = 0; int idx[10];
        for (int i = 0; i < 10; i++) if (sep.b[i].on) { sep_coef(&sep.b[i], cf[nb]); idx[nb++] = i; }
        (void)idx;
        /* the curve is only worked out when a band changes (thousands of logarithms: not for every frame of a scroll) */
        static float crv[SEP_GX1 - SEP_GX0 + 1]; static unsigned char crv_of[sizeof sep]; static int crv_ok;
        if (!crv_ok || memcmp(crv_of, &sep, sizeof sep)) {
            memcpy(crv_of, &sep, sizeof sep); crv_ok = 1;
            for (int x = SEP_GX0; x <= SEP_GX1; x++) {
                double w = 2 * M_PI * sep_xf((float)x) / SEP_FS; float db = 0;
                for (int k = 0; k < nb; k++) db += sep_db(cf[k], w);
                crv[x - SEP_GX0] = db > SEP_GDB + 2 ? SEP_GDB + 2 : db < -SEP_GDB - 2 ? -SEP_GDB - 2 : db;
            }
        }
        uint16_t cc = on ? SE_BLUE : rgb(110, 110, 115);
        float zy = sep_gy(0), px = -1, py = 0;
        for (int x = SEP_GX0; x <= SEP_GX1; x++) {
            float cy = sep_gy(crv[x - SEP_GX0]);
            int a = (int)(cy < zy ? cy : zy), b = (int)(cy < zy ? zy : cy);
            for (int yy = a; yy <= b; yy++) { float k = fabsf(yy - zy) / (fabsf(cy - zy) + 1); se_px(d, x, yy, cc, (int)(18 + 50 * k)); }
            if (px >= 0) se_line(d, px, py, (float)x, cy, 1.3f, cc, 255);
            px = (float)x; py = cy;
        }
        for (int j = 0; j < 10; j++) {                  /* la elegida, encima de las demas */
            int i = j == 9 ? sep_sel : j >= sep_sel ? j + 1 : j;
            const struct sep_band *b = &sep.b[i];
            float bx = sep_fx(b->f), by = sep_gy(b->g > SEP_GDB ? SEP_GDB : b->g < -SEP_GDB ? -SEP_GDB : b->g);
            int sel = i == sep_sel; float r = sel ? 10.5f : 8.5f;
            if (sel) fill_circle(d, bx, by, r + 2.5f, 0xFFFF, 255);
            fill_circle(d, bx, by, r, b->on ? SEP_COL[i] : rgb(72, 72, 76), 255);
            char n[4]; snprintf(n, sizeof n, "%d", i + 1);
            se_text_c(d, (int)bx, (int)by + 4, n, 11, b->on ? 0xFFFF : rgb(160, 160, 165));
        }
        se_hit(SEP_GX0 - 10, sep_gy0 - 10, SEP_GX1 + 10, sep_gy1 + 10, SEP_ID_GRAPH, SEK_2D);
    }
    y += gh + 12;
    /* elegir banda: 10 circulos numerados */
    for (int i = 0; i < 10; i++) {
        float cx = 30 + i * 29.f, cy = y + 16;
        int sel = i == sep_sel;
        fill_circle(d, cx, cy, 13, sel ? (sep.b[i].on ? SEP_COL[i] : rgb(99, 99, 104)) : rgb(44, 44, 46), 255);
        if (!sel && sep.b[i].on) fill_circle(d, cx + 9, cy - 9, 3, SEP_COL[i], 255);
        char n[4]; snprintf(n, sizeof n, "%d", i + 1);
        se_text_c(d, (int)cx, (int)cy + 5, n, 13, sel ? 0xFFFF : sep.b[i].on ? 0xFFFF : rgb(130, 130, 135));
        se_hit((int)cx - 14, (int)cy - 16, (int)cx + 15, (int)cy + 16, SEP_ID_BSEL + i, SEK_TAP);
    }
    y += 38;
    /* la banda elegida */
    char hb[48]; snprintf(hb, sizeof hb, tr("BANDA %d"), sep_sel + 1);
    y = se_header(d, y, hb);
    struct sep_band *b = &sep.b[sep_sel];
    se_card(d, y, 2 * ROWH + 3 * 64);
    se_toggle_row(d, y, tr("Activa"), b->on, 0, SEP_ID_BON, 1, 0); y += ROWH;
    se_hsep(d, 32, y);
    {
        const char *o[3] = { tr(O_SEPT[0]), tr(O_SEPT[1]), tr(O_SEPT[2]) };
        se_seg(d, 28, y + 7, W - 56, 30, o, 3, b->mode, !b->on, SEP_ID_TYPE);
    }
    y += ROWH;
    char v[24];
    se_hsep(d, 32, y); sep_fmt_f(v, sizeof v, b->f);
    y = se_slider_row(d, y, tr("Frecuencia"), v, sep_f2t(b->f), 0, 0, 0, !b->on, SEP_ID_F);
    se_hsep(d, 32, y); sep_fmt_db(v, sizeof v, b->g);
    y = se_slider_row(d, y, tr("Ganancia"), v, (b->g + 9) / 18.f, .5f, 0, 0, !b->on, SEP_ID_G);
    se_hsep(d, 32, y); snprintf(v, sizeof v, "%.2f", b->q);
    y = se_slider_row(d, y, "Q", v, sep_q2t(b->q), 0, 0, 0, !b->on, SEP_ID_Q);
    y += 14;
    y = se_header(d, y, tr("PREAMPLIFICADOR"));
    se_card(d, y, 64); sep_fmt_db(v, sizeof v, sep.pre);
    y = se_slider_row(d, y, tr("Nivel"), v, (sep.pre + 9) / 11.f, 9 / 11.f, 0, 0, 0, SEP_ID_PRE);
    y += 14;
    y = se_header(d, y, tr("PREAJUSTES"));
    se_card(d, y, (se_npre + 3) * ROWH);
    /* AutoEq (sonix gap, 15-12): el perfil de unos auriculares concretos, buscado por su nombre */
    se_action_row(d, y, tr("Buscar en AutoEq…"), SE_BLUE, SEP_ID_AUTOEQ); y += ROWH;
    se_hsep(d, 32, y);
    for (int i = 0; i < se_npre; i++) { if (i) se_hsep(d, 32, y); se_action_row(d, y, se_presets[i], 0xFFFF, SEP_ID_PRESET + i); y += ROWH; }
    if (se_npre) se_hsep(d, 32, y);
    se_action_row(d, y, tr("Guardar como preajuste…"), SE_BLUE, SEP_ID_SAVE); y += ROWH;
    se_hsep(d, 32, y);
    se_action_row(d, y, tr("Restablecer"), rgb(255, 69, 58), SEP_ID_RESET); y += ROWH;
    sep_end = y + (int)se_scroll - SE_TOP + 30;
}

#ifndef SE_RENDER_ONLY
/* ================================================================== datos y aplicacion */
#define SE_EQINI "/usr/data/eq.ini"
#define SE_PEQDIR "/usr/data/peq"
#define SE_PEQCUR SE_PEQDIR "/none.peq"
#define SE_MSEBPRE "/usr/data/hibymod/mseb_presets.txt"
static int se_ini(int off, void *out, int n)              /* bytes de user.ini (imagen de los ajustes) */
{
    int f = open("/usr/data/user.ini", O_RDONLY | O_CLOEXEC); if (f < 0) return 0;
    int k = (int)pread(f, out, n, off); close(f); return k == n;
}
static void seq_load(void)
{
    seq_defaults();
    int f = open(SE_EQINI, O_RDONLY | O_CLOEXEC);
    if (f >= 0) {
        int32_t flag = 0; float t[100];
        if (read(f, &flag, 4) == 4 && flag == 0xff && read(f, t, sizeof t) == (int)sizeof t) {
            int ok = 1; for (int i = 0; i < 100; i++) if (!(t[i] > -30 && t[i] < 30)) ok = 0;
            if (ok) memcpy(seq_tab, t, sizeof t);
        }
        close(f);
    }
    int32_t o[10]; if (se_ini(0x3e8, o, sizeof o)) for (int i = 0; i < 10; i++) seq_off[i] = o[i] > -30 && o[i] < 30 ? o[i] : 0;
}
static void sem_load(void)
{
    int32_t r = 0, v[10];
    if (se_ini(0x424, &r, 4) && (r == 40 || r == 80 || r == 200)) sem_range = r;
    if (se_ini(0x428, v, sizeof v)) for (int i = 0; i < 10; i++) sem_v[i] = v[i] >= 0 && v[i] <= sem_range ? v[i] : sem_range / 2;
    else for (int i = 0; i < 10; i++) sem_v[i] = sem_range / 2;
}
/* PEQ: binario de HiBy (0xff + 0x2d4) o texto de AutoEQ ("Preamp: -6.2 dB" / "Filter 1: ON PK Fc 105 Hz Gain 2.1 dB Q 0.70") */
static int sep_read(const char *path)
{
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    unsigned char b[0x2d4 + 4]; size_t n = fread(b, 1, sizeof b, f);
    int ok = 0;
    if (n == sizeof b && b[0] == 0xff && !b[1] && !b[2] && !b[3]) {
        float pre; memcpy(&pre, b + 4, 4);
        if (pre > -20 && pre < 20) {
            sep.pre = pre; ok = 1;
            for (int i = 0; i < 10; i++) {
                const unsigned char *q = b + 8 + i * 20; struct sep_band *o = &sep.b[i]; int32_t m, on;
                memcpy(&o->f, q, 4); memcpy(&o->q, q + 4, 4); memcpy(&o->g, q + 8, 4); memcpy(&m, q + 12, 4); memcpy(&on, q + 16, 4);
                if (!(o->f >= 20 && o->f <= 22000)) o->f = SEP_DEFHZ[i];
                if (!(o->q >= .1f && o->q <= 30)) o->q = 1.41f;
                if (!(o->g >= -20 && o->g <= 20)) o->g = 0;
                o->mode = m >= 0 && m <= 2 ? m : 1; o->on = on == 1;
            }
        }
    } else {
        rewind(f); char l[200]; int nb = 0;
        struct sep_band nbx[10]; float pre = 0; int any = 0;
        while (fgets(l, sizeof l, f)) {
            float x, fc, g, q; char on[8], ty[8];
            if (sscanf(l, "Preamp: %f dB", &x) == 1) { pre = x; any = 1; }
            else if (nb < 10 && sscanf(l, "Filter %*d: %7s %7s Fc %f Hz Gain %f dB Q %f", on, ty, &fc, &g, &q) == 5) {
                nbx[nb++] = (struct sep_band){ fc, q, g, !strcmp(ty, "LSC") || !strcmp(ty, "LS") ? 0 : !strcmp(ty, "HSC") || !strcmp(ty, "HS") ? 2 : 1, !strcmp(on, "ON") };
                any = 1;
            }
        }
        if (any && nb) {
            sep_defaults(); for (int i = 0; i < 10; i++) sep.b[i].on = 0;
            for (int i = 0; i < nb; i++) sep.b[i] = nbx[i];
            sep.pre = pre < -9 ? -9 : pre > 2 ? 2 : pre; ok = 1;
        }
    }
    fclose(f);
    for (int i = 0; ok && i < 10; i++) {                    /* a los rangos del editor de fabrica */
        struct sep_band *o = &sep.b[i];
        if (o->f < 30) o->f = 30; if (o->f > 20000) o->f = 20000; if (o->q < .2f) o->q = .2f; if (o->q > 20) o->q = 20;
        if (o->g < -9) o->g = -9; if (o->g > 9) o->g = 9;
    }
    return ok;
}
static int sep_write(const char *path, const char *name)
{
    mkdir(SE_PEQDIR, 0755);
    unsigned char b[0x2d4 + 4]; memset(b, 0, sizeof b);
    int32_t flag = 0xff; memcpy(b, &flag, 4); memcpy(b + 4, &sep.pre, 4);
    for (int i = 0; i < 10; i++) {
        unsigned char *q = b + 8 + i * 20; const struct sep_band *o = &sep.b[i]; int32_t m = o->mode, on = o->on;
        memcpy(q, &o->f, 4); memcpy(q + 4, &o->q, 4); memcpy(q + 8, &o->g, 4); memcpy(q + 12, &m, 4); memcpy(q + 16, &on, 4);
    }
    uint16_t *nm = (uint16_t *)(b + 4 + 4 + 200);
    for (int i = 0; name[i] && i < 0x103; i++) nm[i] = (unsigned char)name[i];   /* nombre (ASCII: ver se_safe_name) */
    char tmp[200]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb"); if (!f) return 0;
    int ok = fwrite(b, 1, sizeof b, f) == sizeof b; if (fclose(f)) ok = 0;
    if (ok && rename(tmp, path)) ok = 0;
    if (!ok) unlink(tmp);
    return ok;
}
/* nombre de preajuste valido como fichero: ASCII imprimible sin / ni \ (el nombre va a la ruta de HiBy) */
static int se_safe_name(const char *s)
{
    if (!*s || strlen(s) > 32 || s[0] == '.') return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) if (*p < 32 || *p > 126 || *p == '/' || *p == '\\') return 0;
    return strcmp(s, "none") != 0;
}
static int se_cmp(const void *a, const void *b) { return strcasecmp((const char *)a, (const char *)b); }
static void sep_list(void)
{
    se_npre = 0; DIR *dd = opendir(SE_PEQDIR); struct dirent *e;
    while (dd && (e = readdir(dd)) && se_npre < 24) {
        size_t n = strlen(e->d_name);
        if (n < 5 || strcmp(e->d_name + n - 4, ".peq") || !strcmp(e->d_name, "none.peq") || n - 4 >= sizeof se_presets[0]) continue;
        memcpy(se_presets[se_npre], e->d_name, n - 4); se_presets[se_npre][n - 4] = 0; se_npre++;
    }
    if (dd) closedir(dd);
    qsort(se_presets, se_npre, sizeof se_presets[0], se_cmp);
}
static void sem_list(void)
{
    se_npre = 0; FILE *f = fopen(SE_MSEBPRE, "r"); char l[256];
    while (f && fgets(l, sizeof l, f) && se_npre < 24) { char *t = strchr(l, '\t'); if (!t || t == l || t - l >= (int)sizeof se_presets[0]) continue; memcpy(se_presets[se_npre], l, t - l); se_presets[se_npre][t - l] = 0; se_npre++; }
    if (f) fclose(f);
}
static int st_ints_sh(const char *t, int *v, int max)
{
    int n = 0;
    while (t && *t && *t != '\n' && n < max) { char *e; long x = strtol(t, &e, 10); if (e == t) break; v[n++] = (int)x; t = e; while (*t == ',' || *t == ' ') t++; }
    return n;
}
/* MSEB: preajuste "nombre\tmargen\tv0,...,v9"; get=1 lee, si no guarda (sustituye el del mismo nombre) o borra (del=1) */
static int sem_preset_io(const char *name, int get, int del)
{
    static char lines[24][256]; int n = 0, found = 0; FILE *f = fopen(SE_MSEBPRE, "r");
    while (f && n < 24 && fgets(lines[n], sizeof lines[n], f)) {
        char *t = strchr(lines[n], '\t'); if (!t) continue;
        if ((size_t)(t - lines[n]) == strlen(name) && !strncmp(lines[n], name, t - lines[n])) {
            found = 1;
            if (get) {
                int r = atoi(t + 1); char *v = strchr(t + 1, '\t');
                if (!v || (r != 40 && r != 80 && r != 200)) { fclose(f); return 0; }
                int vv[10], k = st_ints_sh(v + 1, vv, 10); if (k != 10) { fclose(f); return 0; }
                sem_range = r; for (int i = 0; i < 10; i++) sem_v[i] = vv[i] < 0 ? 0 : vv[i] > r ? r : vv[i];
                fclose(f); return 1;
            }
            continue;                                        /* guardar/borrar: se quita y (guardar) se reescribe abajo */
        }
        n++;
    }
    if (f) fclose(f);
    if (get) return 0;
    if (del && !found) return 0;
    char tmp[] = SE_MSEBPRE ".tmp"; FILE *o = fopen(tmp, "w"); if (!o) return 0;
    for (int i = 0; i < n; i++) fputs(lines[i], o);
    if (!del) { fprintf(o, "%s\t%d\t", name, sem_range); for (int i = 0; i < 10; i++) fprintf(o, "%s%d", i ? "," : "", sem_v[i]); fputc('\n', o); }
    int ok = !fclose(o) && !rename(tmp, SE_MSEBPRE);
    return ok;
}

/* ---- hilo: envia los cambios (fundidos, <= 4/s) y lee los valores vivos */
enum { SEJ_SETV, SEJ_GETV, SEJ_SET };
struct sejob { int kind, val, idx; char key[16]; char vals[640]; };
static struct sejob se_q[8]; static int se_qn, se_thr_on, se_inflight;
static pthread_mutex_t se_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t se_cv = PTHREAD_COND_INITIALIZER;
static volatile int se_gen, se_err, se_touched;          /* se_touched: el usuario cambio algo desde la ultima lectura */
static char se_got[2048]; static char se_gotkey[16]; static volatile int se_got_gen;
static void *se_thread(void *a)
{
    (void)a; double last = 0;
    pthread_mutex_lock(&se_mu);
    for (;;) {
        while (!se_qn) pthread_cond_wait(&se_cv, &se_mu);
        struct sejob j = se_q[0]; memmove(se_q, se_q + 1, (size_t)--se_qn * sizeof se_q[0]); se_inflight = 1;
        pthread_mutex_unlock(&se_mu);
        if (j.kind != SEJ_GETV) { double w = 250 - (now_ms() - last); if (w > 0) msleep((int)w); }
        static char extra[2048]; extra[0] = 0; struct hs_res r; memset(&r, 0, sizeof r);
        pthread_mutex_lock(&hs_mu);
        int rc = hs_wait_ex(hs_write_v(j.kind == SEJ_SETV ? "setv" : j.kind == SEJ_GETV ? "getv" : "set", j.key, j.val, 0, j.kind == SEJ_SET ? 0 : j.vals), &r, extra, sizeof extra, 4000);
        pthread_mutex_unlock(&hs_mu);
        if (j.kind != SEJ_GETV) last = now_ms();
        pthread_mutex_lock(&se_mu);
        if (rc == -ENOENT || rc == -ENOEXEC || rc == -ENXIO) { if (j.kind != SEJ_SET || rc != -ENXIO) se_unsup = 1; }
        if (j.kind == SEJ_SET && j.idx >= 0) {              /* clave entera: reflejarla en Ajustes */
            pthread_mutex_lock(&ps_mu);
            if (rc == 0) { ps_v[j.idx] = ps_sh[j.idx] = r.val; ps_ok[j.idx] = 1; ps_unsup[j.idx] = 0; }
            else ps_v[j.idx] = ps_sh[j.idx];
            pthread_mutex_unlock(&ps_mu);
        }
        if (rc == 0 && j.kind == SEJ_GETV) { snprintf(se_got, sizeof se_got, "%s", extra); snprintf(se_gotkey, sizeof se_gotkey, "%s", j.key); se_got_gen++; }
        if (rc && rc != -ENOENT && rc != -ENOEXEC && j.kind != SEJ_GETV) se_err = rc;
        if (rc) lg("sonido: %s %s -> %d", j.kind == SEJ_GETV ? "getv" : "set", j.key, rc);
        se_inflight = 0; se_gen++;
    }
    return 0;
}
static void se_push(int kind, const char *key, int val, const char *vals, int idx)
{
    pthread_mutex_lock(&se_mu);
    if (!se_thr_on) {
        pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 128 * 1024); pthread_t th;
        if (!pthread_create(&th, &at, se_thread, 0)) { pthread_detach(th); se_thr_on = 1; }
        pthread_attr_destroy(&at);
    }
    int i = 0; while (i < se_qn && !(se_q[i].kind == kind && !strcmp(se_q[i].key, key))) i++;
    if (i == se_qn && se_qn < (int)(sizeof se_q / sizeof *se_q)) se_qn++;
    if (i < se_qn) {
        struct sejob *j = &se_q[i]; j->kind = kind; j->val = val; j->idx = idx;
        snprintf(j->key, sizeof j->key, "%s", key); snprintf(j->vals, sizeof j->vals, "%s", vals ? vals : "");
    }
    if (kind != SEJ_GETV) se_touched = 1;
    pthread_cond_signal(&se_cv); pthread_mutex_unlock(&se_mu);
}
static int se_busy(void) { return se_qn || se_inflight; }
static void se_set_int(int idx, int v) { pthread_mutex_lock(&ps_mu); ps_v[idx] = v; pthread_mutex_unlock(&ps_mu); se_push(SEJ_SET, ps_def[idx].key, v, 0, idx); }
static void seq_send(void)
{
    char b[96]; int k = 0;
    for (int i = 0; i < 10; i++) { int t = (int)floorf(seq_tab[0][i] * 10 + .5f); if (t < -120) t = -120; if (t > 120) t = 120; k += snprintf(b + k, sizeof b - k, "%s%d", i ? "," : "", t); }
    se_push(SEJ_SETV, "eqbands", 0, b, -1);
}
static void sem_send(void)
{
    char b[96]; int k = 0;
    for (int i = 0; i < 10; i++) k += snprintf(b + k, sizeof b - k, "%s%d", i ? "," : "", sem_v[i]);
    se_push(SEJ_SETV, "msebv", 0, b, -1);
}
static void sep_send(void)
{
    sep_write(SE_PEQCUR, "none");                          /* lo que se carga al activar el PEQ y al arrancar */
    char b[640]; int k = snprintf(b, sizeof b, "%d", (int)floorf(sep.pre * 10 + .5f));
    for (int i = 0; i < 10; i++) {
        const struct sep_band *o = &sep.b[i];
        k += snprintf(b + k, sizeof b - k, ",%d,%d,%d,%d,%d", (int)floorf(o->f * 10 + .5f), (int)floorf(o->q * 100 + .5f), (int)floorf(o->g * 10 + .5f), o->mode, o->on);
    }
    se_push(SEJ_SETV, "peq", 0, b, -1);
}
/* valores vivos leidos del reproductor (solo si el usuario no ha tocado nada desde la peticion) */
static void se_take_got(void)
{
    static int seen; if (se_got_gen == seen) return; seen = se_got_gen;
    pthread_mutex_lock(&se_mu);
    char *v = strstr(se_got, "vals=");
    if (v && !se_touched) {
        int a[100]; int n = st_ints_sh(v + 5, a, 100);
        if (!strcmp(se_gotkey, "eqbands") && n == 100) for (int i = 0; i < 100; i++) seq_tab[i / 10][i % 10] = a[i] / 10.f;
        if (!strcmp(se_gotkey, "msebv") && n == 10) {
            char *r = strstr(se_got, "range="); int rr = r ? atoi(r + 6) : sem_range;
            if (rr == 40 || rr == 80 || rr == 200) sem_range = rr;
            for (int i = 0; i < 10; i++) sem_v[i] = a[i] < 0 ? 0 : a[i] > sem_range ? sem_range : a[i];
        }
    }
    pthread_mutex_unlock(&se_mu);
}
static void se_tick_common(void)
{
    se_take_got();
    if (se_err) { int e = se_err; se_err = 0; toast(tr(ps_errmsg(e, -1))); }
}

/* ================================================================== bucle de pagina comun */
struct se_ui {
    const char *title, *back;
    void (*draw)(uint16_t *d);
    int (*content_h)(void);                                  /* 0: no se desplaza */
    void (*drag)(const struct se_hit *h, int sx, int sy, int phase);   /* 0 empieza, 1 mueve, 2 suelta */
    void (*tap)(const struct se_hit *h, int x, int y);
    const char *(*right)(void); void (*on_right)(void);
};
static int se_done;                                          /* una accion pide cerrar la pagina */
static void se_frame(const struct se_ui *u, uint16_t *d)
{
    for (int i = 0; i < W * H; i++) d[i] = 0;
    se_nh = 0; u->draw(d);
    se_navbar(d, tr(u->title), tr(u->back), u->right ? u->right() : 0);
}
static const struct se_hit *se_find(int x, int y)
{
    for (int i = se_nh - 1; i >= 0; i--) if (x >= se_h[i].x0 && x < se_h[i].x1 && y >= se_h[i].y0 && y < se_h[i].y1) return &se_h[i];
    return 0;
}
static int aeq_busy(void);                                   /* autoeq.inc.c: buscando o descargando (su indicador gira) */
static int sep_near(int x, int y);                           /* a point of the parametric graph within reach of the finger */
/* la pagina abierta: lo que muestra, donde esta su lista y lo que hay bajo el dedo. se_strip: its row that goes sideways
 * (the styles of the equalizer), a list like any other */
struct seview { const struct se_ui *u; struct fling f; struct se_hit at; };
static struct fling se_strip;
static void se_view(uint16_t *d, struct seview *v) { se_scroll = fl_px(&v->f); se_frame(v->u, d); sb_draw(d, &v->f, SE_TOP, H, 0xFFFF); }
static int se_moves(void) { return sw_busy() || se_strip.mode; }
static void se_pressed(void *p, int lit)                      /* ls_touch: with what is under the finger lit, or not */
{
    struct seview *v = p; const struct se_hit *h = &v->at; const int id = h->id;
    sw_held = lit && id < SE_KEYS && (h->kind == SEK_SWITCH || h->kind == SEK_HSLIDE) ? &se_key[id] : 0;     /* a knob stretches; the rest lights up */
    fl_step(&se_strip); se_lit = lit && (h->kind == SEK_TAP || h->kind == SEK_HSCROLL) ? id : -1; se_view(fr0, v); se_lit = -1;
}
static void se_show(struct seview *v) { fl_step(&se_strip); se_view(fr0, v); present(); }
/* waits for the finger (or for the next frame while something moves); 0: it has gone, or it is lost */
static int se_finger(void)
{
    struct pkt p; if (!read_pkt(&p, se_moves() ? 0 : 3000)) return se_moves() && cur_down;
    while (cur_down && read_pkt(&p, 0)) {}
    return cur_down;
}
/* the finger drags a slider: relative, from wherever it came down; its knob stays with the finger (sl_raw) */
static void se_slide(struct seview *v, int sx, int sy)
{
    const struct se_hit *h = &v->at; float f0 = 0;
    for (int i = 0; i < (int)(sizeof sw_a / sizeof *sw_a); i++) if (sw_a[i].iv == &se_key[h->id]) f0 = sw_unit(sw_a[i].k.to);
    sl_iv = sw_held = &se_key[h->id]; v->u->drag(h, sx, sy, 0);
    do { sl_raw = sw_unit(f0 + (cur_x - sx) / (float)(W - 68)); v->u->drag(h, sx, sy, 1); se_show(v); } while (se_finger());
    sl_iv = sw_held = 0; v->u->drag(h, sx, sy, 2);
}
/* a band of the equalizer, a point of the parametric one: the finger has it from the moment it comes down, unless what
 * it does is the gesture of an edge */
static int se_grab(struct seview *v, int sx, int sy)
{
    const struct se_hit *h = &v->at; int own = !back_zone(sx, sy);
    sw_held = &se_key[h->id]; v->u->drag(h, sx, sy, 0);
    do {
        if (touch_cut) continue;
        if (!own && ls_edge(sx, sy)) {
            v->u->drag(h, cur_x, cur_y, 1); v->u->drag(h, cur_x, cur_y, 2); sl_iv = sw_held = 0; se_show(v);     /* as it was */
            int bk = app_back_gesture(sx, sy); return bk > 0 ? LT_BACK : LT_NONE;
        }
        if (abs(cur_y - sy) > 8 || abs(cur_x - sx) > 20) own = 1;
        if (own) v->u->drag(h, sx, sy, 1);
        se_show(v);
    } while (se_finger());
    sl_iv = sw_held = 0; v->u->drag(h, sx, sy, 2);
    return LT_NONE;
}
static void se_run(const struct se_ui *u)
{
    if (sp_gone) return;
    struct seview v = { .u = u, .f = { .dim = H - SE_TOP } }; struct fling *f = &v.f;
    struct ltouch lt = { .f = f, .draw = se_pressed, .u = &v, .anim = se_moves, .top = SE_TOP, .self = sp_self };
    se_done = 0; se_scroll = 0; se_forget();
    memcpy(img_under, fr0, HM_FRAME_BYTES); have_under = 0;
    se_frame(u, img_base); fs_transition(img_under, img_base, 1, 0); sb_flash(f);
    int need = 1, seen = se_gen, seen_ps = ps_gen, at = 0; double drawn = 0;
    for (;;) {
        ps_tick(); se_tick_common();
        f->hi = u->content_h ? u->content_h() - f->dim : 0;
        double tn = now_ms(); int mv = fl_step(f) && fl_px(f) != at, still = !f->mode;
        if (need || mv || se_moves() || se_gen != seen || ps_gen != seen_ps || (still && tn - drawn >= 390) || (aeq_busy() && tn - drawn >= 70)) {
            seen = se_gen; seen_ps = ps_gen; need = 0; mv = 1;
            se_show(&v); drawn = now_ms(); at = fl_px(f);
        }
        else if (sb_active(f) && !sb_fade(fr0, f)) se_show(&v);
        if (se_done) break;
        struct pkt p;
        if (!read_pkt(&p, se_moves() || (mv && f->mode) ? 0 : f->mode ? 8 : sb_wait(f, ps_busy() || se_busy() || aeq_busy() ? 30 : 400))) continue;
        need = 1;
        if (!p.down) continue;
        const int sx = p.x, sy = p.y; const struct se_hit *hp = sy >= SE_TOP ? se_find(sx, sy) : 0;
        v.at = hp ? *hp : (struct se_hit){ .id = -1, .kind = SEK_TAP };      /* a copy: every frame makes the table again */
        const int kind = v.at.kind, strip = kind == SEK_HSCROLL, side = strip || kind == SEK_HSLIDE, caught = strip && fl_moving(&se_strip);
        int r;
        lt.side = side; lt.back = !(side && sx > 20 && sx < W - 20); lt.press = hp && !caught;
        if (strip) { fl_press(&se_strip, sx); seq_lit = seq_chip_at(sx); }
        if ((kind == SEK_VSLIDE || (kind == SEK_2D && sep_near(sx, sy))) && !fl_moving(f) && sy < YB(456)) r = se_grab(&v, sx, sy);
        else r = ls_touch(&lt, sx, sy);
        sw_held = 0;
        if (r == LT_SIDE && strip) { fl_press(&se_strip, cur_x); do { fl_drag(&se_strip, cur_x); se_show(&v); } while (se_finger()); }
        if (strip) fl_lift(&se_strip);
        if (r == LT_SIDE && !strip) se_slide(&v, sx, sy);
        if (r == LT_HOME) { sp_gone = 1; break; }
        if (r == LT_BACK) break;
        if (r != LT_TAP || caught) continue;
        sp_pop = 0;
        if (sy < SE_TOP) {                                       /* barra: atras / boton derecho */
            if (sx < 110) break;
            if (u->right && u->right() && sx > W - 130 && u->on_right) u->on_right();
        }
        else if (hp && now_ms() - lt.t0 <= 700) { if (kind == SEK_TAP) se_show(&v); u->tap(&v.at, sx, sy); }      /* what it opens on top does not find the row lit */
        if (sp_gone || se_done) break;
        if (sp_pop) { sp_pop = 0; se_forget(); f->hi = u->content_h ? u->content_h() - f->dim : 0; se_view(img_base, &v); fs_transition(img_under, img_base, -1, 0); sb_flash(f); }
        else sw_awake();
    }
    if (sp_gone) return;
    se_view(img_under, &v); have_under = 0; sp_pop = 1;          /* the page below shows this one going */
}

/* ---- ecualizador: acciones */
static int seq_dv0; static float seq_dv0f;
static void seq_to_custom(void)                             /* tocar una banda de un estilo: se copia al Personalizado */
{
    int p = ps_v[PS_EQPRESET];
    if (p <= 0 || p > 9) return;
    for (int i = 0; i < 10; i++) seq_tab[0][i] = seq_val(p, i) - seq_off[0];
    se_set_int(PS_EQPRESET, 0);
    seq_send();
}
static void seq_drag_fn(const struct se_hit *h, int sx, int sy, int phase)
{
    (void)sx;
    int i = h->id - SEQ_ID_BAND; if (i < 0 || i > 9) return;
    int p = ps_v[PS_EQPRESET] < 0 || ps_v[PS_EQPRESET] > 9 ? 0 : ps_v[PS_EQPRESET];
    if (phase == 0) { seq_drag = i; seq_dv0f = seq_val(p, i); seq_dv0 = 0; return; }
    if (phase == 2) { seq_drag = -1; if (seq_dv0) seq_send(); return; }
    float pxdb = (seq_py1 - seq_py0) / (2.f * SEQ_DB);
    float v = seq_dv0f - (cur_y - sy) / pxdb;
    sl_iv = &se_key[h->id]; sl_raw = sw_unit((v + SEQ_DB) / (2.f * SEQ_DB));      /* its knob stays under the finger, between two dB too */
    v = floorf(v + .5f); if (v > SEQ_DB) v = SEQ_DB; if (v < -SEQ_DB) v = -SEQ_DB;
    if (v == floorf(seq_val(p, i) + .5f) && !seq_dv0) return;            /* aun sin cambio: un toque no cambia de estilo */
    if (p) seq_to_custom();                                             /* la primera vez que se mueve: al Personalizado */
    seq_dv0 = 1;
    float nv = v - seq_off[0];
    if (nv != seq_tab[0][i]) { seq_tab[0][i] = nv; seq_send(); }
}
static void seq_tap(const struct se_hit *h, int x, int y)
{
    (void)y;
    if (h->id == SEQ_ID_ON) { ps_set_now(PS_EQ, !ps_v[PS_EQ]); return; }
    if (h->id == SEQ_ID_CHIPS) {
        int c = seq_chip_at(x); if (c < 0) return;
        { int x0 = 0, k = 0; for (; SEQ_ORDER[k] != c; k++) x0 += tw_n(tr(O_SEQ[SEQ_ORDER[k]]), 14, -1) + 38;     /* to the middle, with its neighbours in sight */
          fl_to(&se_strip, x0 + (tw_n(tr(O_SEQ[c]), 14, -1) + 30) / 2.f - (W - 32) / 2.f); }
        if (c == ps_v[PS_EQPRESET]) return;
        se_set_int(PS_EQPRESET, c);
        if (!ps_v[PS_EQ]) ps_set_now(PS_EQ, 1);             /* elegir un estilo con el ecualizador apagado lo enciende (iOS) */
        return;
    }
}
static int seq_flat(void) { for (int i = 0; i < 10; i++) if (fabsf(seq_val(0, i)) > .05f) return 0; return 1; }
static const char *seq_right(void) { return ps_v[PS_EQPRESET] == 0 && !seq_flat() ? tr("Restablecer") : 0; }
static void seq_reset(void)
{
    if (!confirm(tr("¿Poner a 0 todas las bandas del ecualizador personalizado?"), tr("Restablecer"))) return;
    for (int i = 0; i < 10; i++) seq_tab[0][i] = (float)-seq_off[0];
    seq_send();
}
static void seq_draw_fn(uint16_t *d) { seq_chip_x = fl_px(&se_strip); seq_draw(d, ps_v[PS_EQ], ps_v[PS_EQPRESET]); }
static void nav_eq(void)
{
    ps_refresh(); seq_load(); se_unsup = 0; se_touched = 0; seq_drag = -1;
    se_push(SEJ_GETV, "eqbands", 0, 0, -1);
    /* que la ficha del estilo elegido quede a la vista */
    { int x = 0; for (int k = 0; k < 10 && SEQ_ORDER[k] != ps_v[PS_EQPRESET]; k++) x += tw_n(tr(O_SEQ[SEQ_ORDER[k]]), 14, -1) + 38;
      struct fling s = { .dim = W, .hi = seq_chips_w() - (W - 32) }; s.pos = x - 60 > fl_hi(&s) ? fl_hi(&s) : x > 60 ? x - 60 : 0; se_strip = s; }
    static const struct se_ui u = { "Ecualizador", "Sonido", seq_draw_fn, 0, seq_drag_fn, seq_tap, seq_right, seq_reset };
    se_run(&u); fl_stop(&se_strip);
}

/* ---- MSEB: acciones */
static int sem_v0;
static int sem_dis(void) { return ps_ok[PS_SPEED] && ps_v[PS_SPEED] != 100 && !ps_v[PS_MSEB]; }
static void sem_draw_fn(uint16_t *d) { sem_draw(d, ps_v[PS_MSEB], sem_dis()); }
static void sem_drag_fn(const struct se_hit *h, int sx, int sy, int phase)
{
    (void)sy;
    int i = h->id - SEM_ID_SL; if (i < 0 || i > 9) return;
    if (phase == 0) { sem_v0 = sem_v[i]; sem_drag = i; return; }
    if (phase == 2) { sem_drag = -1; sem_send(); return; }
    float v = sem_v0 + (cur_x - sx) * (float)sem_range / (W - 68);
    int iv = (int)floorf(v + .5f); if (iv < 0) iv = 0; if (iv > sem_range) iv = sem_range;
    if (iv != sem_v[i]) { sem_v[i] = iv; sem_send(); }
}
static void sem_set_range(int r)
{
    if (r == sem_range) return;
    int o = sem_range;
    for (int i = 0; i < 10; i++) { int d = sem_v[i] - o / 2; if (d > r / 2) d = r / 2; if (d < -r / 2) d = -r / 2; sem_v[i] = r / 2 + d; }   /* mismo ajuste, recortado */
    sem_range = r;
    se_set_int(PS_MSEBRANGE, r);                             /* antes que los valores (la libreria los comprueba contra el margen) */
    sem_send();
}
static void sem_tap(const struct se_hit *h, int x, int y)
{
    (void)y;
    if (h->id == SEM_ID_ON) {
        if (sem_dis()) { toast(tr("MSEB necesita velocidad 1x y sin MQA")); return; }
        ps_set_now(PS_MSEB, !ps_v[PS_MSEB]); return;
    }
    if (h->id >= SEM_ID_RANGE * 10 && h->id < SEM_ID_RANGE * 10 + 3) { static const int R[3] = { 40, 80, 200 }; sem_set_range(R[h->id - SEM_ID_RANGE * 10]); return; }
    if (h->kind == SEK_HSLIDE) {                             /* toque en un extremo: un paso */
        int i = h->id - SEM_ID_SL, st = sem_range / 20 > 0 ? sem_range / 20 : 1;
        if (x < 60) sem_v[i] -= st; else if (x > W - 60) sem_v[i] += st; else return;
        if (sem_v[i] < 0) sem_v[i] = 0; if (sem_v[i] > sem_range) sem_v[i] = sem_range;
        sem_send(); return;
    }
    if (h->id == SEM_ID_RESET) {
        if (!confirm(tr("¿Poner a 0 todos los controles de MSEB?"), tr("Restablecer"))) return;
        for (int i = 0; i < 10; i++) sem_v[i] = sem_range / 2;
        sem_send(); return;
    }
    if (h->id == SEM_ID_SAVE) {
        char nm[40] = "";
        if (!line_edit(tr("Guardar como preajuste…"), tr("Nombre del preajuste"), nm, sizeof nm)) return;
        if (!se_safe_name(nm)) { toast(tr("Usa letras y números sin acentos")); return; }
        if (sem_preset_io(nm, 0, 0)) { toast(tr("Guardado")); sem_list(); } else toast(tr("No se pudo guardar"));
        return;
    }
    if (h->id >= SEM_ID_PRE && h->id < SEM_ID_PRE + se_npre) {
        const char *nm = se_presets[h->id - SEM_ID_PRE];
        const char *o[2] = { tr("Cargar"), tr("Eliminar") };
        int r = action_sheet(nm, o, 2, 1);
        if (r == 0) { int ro = sem_range; if (sem_preset_io(nm, 1, 0)) { if (sem_range != ro) { int nr = sem_range; sem_range = ro; sem_set_range(nr); } sem_send(); } }
        else if (r == 1 && confirm(tr("¿Eliminar este preajuste?"), tr("Eliminar"))) { sem_preset_io(nm, 0, 1); sem_list(); }
        return;
    }
    if (h->id == SEM_ID_HIBY) { se_done = 1; nav_hiby_mseb(); return; }
}
static void nav_mseb(void)
{
    ps_refresh(); sem_load(); sem_list(); se_unsup = 0; se_touched = 0; sem_drag = -1;
    se_push(SEJ_GETV, "msebv", 0, 0, -1);
    static const struct se_ui u = { "MSEB", "Sonido", sem_draw_fn, sem_content_h, sem_drag_fn, sem_tap, 0, 0 };
    se_run(&u);
}

/* ---- PEQ: acciones */
static void aeq_open(void);                                  /* autoeq.inc.c (buscar el perfil de AutoEq) */
static float sep_f0, sep_g0, sep_q0, sep_p0;
/* the graph is half a screen high: a finger far from every point scrolls the page, it does not pull the nearest one to it */
static int sep_near(int x, int y)
{
    for (int i = 0; i < 10; i++) { float dx = sep_fx(sep.b[i].f) - x, dy = sep_gy(sep.b[i].g) - y; if (dx * dx + dy * dy < 40 * 40) return 1; }
    return 0;
}
static void sep_draw_fn(uint16_t *d) { sep_draw(d, ps_v[PS_PEQON]); }
static void sep_drag_fn(const struct se_hit *h, int sx, int sy, int phase)
{
    struct sep_band *b = &sep.b[sep_sel];
    if (h->id == SEP_ID_GRAPH) {
        if (phase == 0) {                                    /* el punto mas cercano al dedo */
            float bd = 1e9f; int bi = sep_sel;
            for (int i = 0; i < 10; i++) { float dx = sep_fx(sep.b[i].f) - sx, dy = sep_gy(sep.b[i].g) - sy, dd = dx * dx + dy * dy; if (dd < bd) { bd = dd; bi = i; } }
            sep_sel = bi; b = &sep.b[bi]; sep_drag = bi; sep_f0 = b->f; sep_g0 = b->g;
            return;
        }
        if (phase == 2) { sep_drag = -1; if (b->f != sep_f0 || b->g != sep_g0) sep_send(); return; }
        if (!b->on && abs(cur_x - sx) + abs(cur_y - sy) > 6) b->on = 1;   /* arrastrar una banda apagada la enciende */
        float f = sep_xf(sep_fx(sep_f0) + (cur_x - sx)); if (f < 30) f = 30; if (f > 20000) f = 20000;
        float g = sep_g0 - (cur_y - sy) * (2.f * SEP_GDB) / (sep_gy1 - sep_gy0); g = floorf(g * 10 + .5f) / 10; if (g < -9) g = -9; if (g > 9) g = 9;
        f = f < 100 ? floorf(f + .5f) : f < 1000 ? floorf(f / 5 + .5f) * 5 : floorf(f / 50 + .5f) * 50;
        if (f != b->f || g != b->g) { b->f = f; b->g = g; sep_send(); }
        return;
    }
    int id = h->id;
    if (phase == 0) { sep_f0 = b->f; sep_g0 = b->g; sep_q0 = b->q; sep_p0 = sep.pre; return; }
    if (phase == 2) { sep_send(); return; }
    float dt = (cur_x - sx) / (float)(W - 68);
    if (id == SEP_ID_F) { float f = sep_t2f(sep_f2t(sep_f0) + dt); if (f < 30) f = 30; if (f > 20000) f = 20000; f = f < 100 ? floorf(f + .5f) : f < 1000 ? floorf(f / 5 + .5f) * 5 : floorf(f / 50 + .5f) * 50; if (f != b->f) { b->f = f; sep_send(); } }
    else if (id == SEP_ID_G) { float g = floorf((sep_g0 + dt * 18) * 10 + .5f) / 10; if (g < -9) g = -9; if (g > 9) g = 9; if (g != b->g) { b->g = g; sep_send(); } }
    else if (id == SEP_ID_Q) { float q = sep_t2q(sep_q2t(sep_q0) + dt); if (q < .2f) q = .2f; if (q > 20) q = 20; q = floorf(q * 100 + .5f) / 100; if (q != b->q) { b->q = q; sep_send(); } }
    else if (id == SEP_ID_PRE) { float p = floorf((sep_p0 + dt * 11) * 10 + .5f) / 10; if (p < -9) p = -9; if (p > 2) p = 2; if (p != sep.pre) { sep.pre = p; sep_send(); } }
}
static void sep_tap(const struct se_hit *h, int x, int y)
{
    struct sep_band *b = &sep.b[sep_sel];
    if (h->id == SEP_ID_GRAPH) { sep_drag_fn(h, x, y, 0); sep_drag = -1; return; }     /* the nearest point is the chosen one */
    if (h->id == SEP_ID_ON) { if (ps_v[PS_PEQON] == 0) sep_write(SE_PEQCUR, "none"); ps_set_now(PS_PEQON, !ps_v[PS_PEQON]); return; }
    if (h->id >= SEP_ID_BSEL && h->id < SEP_ID_BSEL + 10) { sep_sel = h->id - SEP_ID_BSEL; return; }
    if (h->id == SEP_ID_BON) { b->on = !b->on; sep_send(); return; }
    if (h->id >= SEP_ID_TYPE && h->id < SEP_ID_TYPE + 3) { if (b->mode != h->id - SEP_ID_TYPE) { b->mode = h->id - SEP_ID_TYPE; if (!b->on) b->on = 1; sep_send(); } return; }
    if (h->kind == SEK_HSLIDE) {                             /* toque en un extremo: un paso */
        int s = x < 60 ? -1 : x > W - 60 ? 1 : 0; if (!s) return;
        if (h->id == SEP_ID_G) { b->g += s * .5f; if (b->g < -9) b->g = -9; if (b->g > 9) b->g = 9; }
        else if (h->id == SEP_ID_PRE) { sep.pre += s * .5f; if (sep.pre < -9) sep.pre = -9; if (sep.pre > 2) sep.pre = 2; }
        else if (h->id == SEP_ID_F) { b->f = sep_t2f(sep_f2t(b->f) + s / 60.f); if (b->f < 30) b->f = 30; if (b->f > 20000) b->f = 20000; b->f = floorf(b->f + .5f); }
        else if (h->id == SEP_ID_Q) { b->q = sep_t2q(sep_q2t(b->q) + s / 40.f); if (b->q < .2f) b->q = .2f; if (b->q > 20) b->q = 20; b->q = floorf(b->q * 100 + .5f) / 100; }
        sep_send(); return;
    }
    if (h->id == SEP_ID_RESET) {
        if (!confirm(tr("¿Volver a las 10 bandas planas?"), tr("Restablecer"))) return;
        sep_defaults(); sep_send(); return;
    }
    if (h->id == SEP_ID_SAVE) {
        char nm[40] = "";
        if (!line_edit(tr("Guardar como preajuste…"), tr("Nombre del preajuste"), nm, sizeof nm)) return;
        if (!se_safe_name(nm)) { toast(tr("Usa letras y números sin acentos")); return; }
        char p[160]; snprintf(p, sizeof p, SE_PEQDIR "/%s.peq", nm);
        if (!access(p, F_OK) && !confirm(tr("Ya hay un preajuste con ese nombre. ¿Sustituirlo?"), tr("Sustituir"))) return;
        if (sep_write(p, nm)) { toast(tr("Guardado")); sep_list(); } else toast(tr("No se pudo guardar"));
        return;
    }
    if (h->id >= SEP_ID_PRESET && h->id < SEP_ID_PRESET + se_npre) {
        const char *nm = se_presets[h->id - SEP_ID_PRESET];
        const char *o[2] = { tr("Cargar"), tr("Eliminar") };
        int r = action_sheet(nm, o, 2, 1);
        char p[160]; snprintf(p, sizeof p, SE_PEQDIR "/%s.peq", nm);
        if (r == 0) { if (sep_read(p)) { sep_send(); toast(tr("Cargado")); } else toast(tr("No se pudo abrir")); }
        else if (r == 1 && confirm(tr("¿Eliminar este preajuste?"), tr("Eliminar"))) { unlink(p); sep_list(); }
        return;
    }
    if (h->id == SEP_ID_HIBY) { se_done = 1; nav_hiby_peq(); return; }
    if (h->id == SEP_ID_AUTOEQ) {                            /* autoeq.inc.c: vuelve con el perfil puesto (o sin tocar nada) */
        aeq_open(); se_done = 0; sep_list(); return;         /* (it closes itself with se_done: this page stays, to see the curve) */
    }
}
static void nav_peq(void)
{
    ps_refresh(); sep_defaults(); sep_read(SE_PEQCUR); sep_list(); se_unsup = 0; se_touched = 0; sep_drag = -1;
    se_push(SEJ_GETV, "msebv", 0, 0, -1);                    /* solo para saber si la libreria tiene los editores */
    static const struct se_ui u = { "PEQ", "Sonido", sep_draw_fn, sep_content_h, sep_drag_fn, sep_tap, 0, 0 };
    se_run(&u);
}
#endif /* SE_RENDER_ONLY */
