/* dacamp.inc.c - app DAC (15-12): el modo DAC USB del HiBy como un amplificador de valvulas.
 *
 * Pantalla (320x480): titulo y estado; cuatro valvulas sobre el chasis (dos de potencia y dos
 * previas) que se calientan al encender el modo DAC y se enfrian al apagarlo; en el frontal un
 * visor de nixies con la frecuencia que manda el ordenador y dos VU de aguja (pico real del PCM,
 * medido por la libreria: hm_state.vu_*); abajo ganancia (mando), el interruptor del modo DAC y
 * el filtro digital del ES9219 (mando).
 *
 * Datos (todos reales; si falta uno se ve como tal, nunca inventado):
 *   - encendido = usbmode 0 (API 'S', ps_v[PS_USB]); se cambia con HS_FORCE como en Ajustes > USB
 *     (el cambio reconfigura el USB del HiBy: con el cable puesto, pide confirmacion);
 *   - cable: /sys/class/power_supply/usb/online; ordenador: el estado del controlador USB
 *     (/sys/class/udc/<udc>/state = "configured", o android_usb/android0/state = CONFIGURED);
 *   - audio: el PCM que escribe el reproductor (hm_state.pcm_open/pcm_last_ms/pcm_rate/pcm_fmt);
 *   - nivel: hm_state.vu_l / vu_r (pico de cada escritura). Sin dato (DSD, libreria antigua) las
 *     agujas descansan; nunca se animan sin senal.
 *
 * Dibujo: todo lo estatico se pinta una vez al abrir en da_lit; las filas con luz quedan tambien
 * apagadas en da_cold, junto con una mascara de luz de 8 bits (da_light: bit 7 = luz de las lamparas
 * de los VU, si no = filamentos). Cuando cambia el calor de las valvulas, esas filas de da_lit =
 * da_cold + rampa(mascara). Cada fotograma solo restaura de da_lit y repinta lo que se mueve
 * (agujas, nixies, mandos) y presenta esas filas (present_rows). Todo en memoria propia (da_lit
 * 300 KB, da_cold 183, mascara 92, nixies 16), que se devuelve al salir: hasta la 1.2.8 da_cold y
 * da_lit eran img_under e img_app, y al volver de la multitarea o del centro de control, que los
 * usan, la pantalla salia con trozos del inicio y de las tarjetas (dueno, 26-12).
 *
 * DA_RENDER_ONLY: solo el dibujo (tests/dacamp_render.c). */

/* ------------------------------------------------------------------ geometria */
#define DA_TITLE_B 58           /* linea base del titulo */
#define DA_HELP_B 78            /* linea base de la ayuda */
#define DA_CH_X 12
#define DA_CH_W 296
#define DA_CH_Y YM(198)             /* chasis: tapa (198..208) y frontal hasta 366 */
#define DA_CH_FRONT YM(208)
#define DA_CH_B YM(366)
#define DA_NX_X 52              /* ventana de las nixies */
#define DA_NX_Y YM(216)
#define DA_NX_W 216
#define DA_NX_H 52
#define DA_VU_Y YM(278)             /* VU: marco */
#define DA_VU_H 80
#define DA_VU_W 134
#define DA_VU_X0 22
#define DA_VU_X1 164
#define DA_CTL_Y YM(404)            /* centro de los mandos */
#define DA_KNOB_X0 66
#define DA_KNOB_X1 254
#define DA_KNOB_R 23
#define DA_PWR_R 29
#define DA_HEAD_Y0 30               /* what is painted again by itself: the header, the nixies, the needles and the controls. Each one */
#define DA_HEAD_Y1 100              /* restores its rows from da_lit first, so nothing of it may stick out of them: it would pile up */
#define DA_CTL_Y0 (DA_CTL_Y - 2 - DA_PWR_R - 12)      /* (the glow of the switch) */
#define DA_L0 84                /* filas con luz (mascara) */
#define DA_L1 YM(370)
#define DA_NXN 4                /* tubos nixie */
#define DA_NXTW 30              /* tubo nixie: ancho y alto */
#define DA_NXTH 42
#define DA_NXS 33               /* tamano de letra de las cifras */
#define DA_NXGAP 4

struct da_in {
    int on;                     /* modo DAC (usbmode 0) */
    int usb;                    /* cable (VBUS) */
    int host;                   /* el ordenador enumero el HiBy */
    int play;                   /* llega audio (el reproductor escribe al PCM) */
    int rate, bits, dsd;        /* Hz del PCM, 16/24/32 (0 = no se sabe), DSD64/128... (0 = PCM) */
    float lv, rv;               /* pico 0..1 lineal; < 0 = sin dato */
    int gain, lineout, filt, nfilt; const char *filt_name;
    int busy;                   /* cambio de modo en curso */
    int api;                    /* -1: la libreria no responde (no se puede cambiar nada) */
};
static struct da_in DI;
/* nombre corto de cada filtro para el mando (orden de O_FILT8; con 2 filtros: 0 y 5). Literales
 * fijos: tr() guarda su cache por direccion */
static const char *const DA_FILT_KEY[7] = { "DAC_FILT_0", "DAC_FILT_1", "DAC_FILT_2", "DAC_FILT_3", "DAC_FILT_4", "DAC_FILT_5", "DAC_FILT_6" };
/* estado de la animacion */
static struct {
    float wt, wl;               /* calor de los filamentos / luz de los VU (0..1) */
    float lut_wt, lut_wl;       /* con que valores se hizo da_lit */
    float nl, nr, vl, vr;       /* agujas: posicion 0..1 (puede pasar de 1) y velocidad */
    float pk_l, pk_r;           /* led de pico (0..1, se apaga despacio) */
    float kg, kf;               /* angulo de los mandos (radianes, animado) */
    int nx_val[DA_NXN];         /* cifra que se ve en cada nixie (-1 apagada) */
    int nx_old[DA_NXN]; float nx_t[DA_NXN];  /* fundido de la cifra anterior (1 -> 0) */
    int nx_dp;                  /* punto decimal encendido */
    int press;                  /* 0 nada, 1 interruptor, 2 ganancia, 3 filtro */
    double t_last;
} DA;
static uint16_t *da_cold, *da_lit;       /* las filas con luz (desde DA_L0), apagadas; la pantalla entera sin lo que se mueve */
static uint8_t *da_light;                /* (DA_L1 - DA_L0) * W */
static uint8_t *da_nxg;                  /* 11 cifras (0-9 y punto): nucleo y halo, DA_NXTW x DA_NXTH cada una */
static uint8_t da_lr[256], da_lg[256], da_lb[256];   /* rampa de luz (sumandos RGB565 por canal) */
static int da_trunc;                     /* textos de la interfaz que no cupieron (pruebas) */
static void (*da_trunc_hook)(const char *t, int size, int maxw);

/* ------------------------------------------------------------------ pixeles */
static inline float da_cl(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static inline float da_sstep(float a, float b, float x) { float t = da_cl((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }
static inline uint16_t da_c(float r, float g, float b)
{
    int R = (int)da_cl(r, 0, 255), G = (int)da_cl(g, 0, 255), B = (int)da_cl(b, 0, 255);
    return (uint16_t)((R >> 3) << 11 | (G >> 2) << 5 | (B >> 3));
}
/* mezcla col (r,g,b 0..255) sobre *p con alfa a 0..1 */
static inline void da_mix(uint16_t *p, float r, float g, float b, float a)
{
    if (a <= 0) return;
    if (a > 1) a = 1;
    uint16_t q = *p;
    float qr = (q >> 11) * (255 / 31.f), qg = ((q >> 5) & 63) * (255 / 63.f), qb = (q & 31) * (255 / 31.f);
    *p = da_c(qr + (r - qr) * a, qg + (g - qg) * a, qb + (b - qb) * a);
}
static inline void da_add(uint16_t *p, float r, float g, float b)
{
    uint16_t q = *p;
    float qr = (q >> 11) * (255 / 31.f), qg = ((q >> 5) & 63) * (255 / 63.f), qb = (q & 31) * (255 / 31.f);
    *p = da_c(qr + r, qg + g, qb + b);
}
static inline float da_lum(uint16_t q) { return ((q >> 11) * 8.2f * .3f + ((q >> 5) & 63) * 4.05f * .59f + (q & 31) * 8.2f * .11f); }
/* distancia con signo a un rectangulo redondeado (centro, semilados, radio) */
static inline float da_sdrr(float px, float py, float cx, float cy, float hw, float hh, float r)
{
    float qx = fabsf(px - cx) - hw + r, qy = fabsf(py - cy) - hh + r;
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    float in = qx > qy ? qx : qy; if (in > 0) in = 0;
    return sqrtf(ox * ox + oy * oy) + in - r;
}
/* rectangulo redondeado con degradado vertical (ct arriba, cb abajo) */
static void da_rrect(uint16_t *d, float x, float y, float w, float h, float r, const float *ct, const float *cb, float a)
{
    int x0 = (int)floorf(x) - 1, x1 = (int)ceilf(x + w) + 1, y0 = (int)floorf(y) - 1, y1 = (int)ceilf(y + h) + 1;
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > W) x1 = W; if (y1 > H) y1 = H;
    for (int j = y0; j < y1; j++) {
        float t = da_cl((j + .5f - y) / h, 0, 1);
        float cr = ct[0] + (cb[0] - ct[0]) * t, cg = ct[1] + (cb[1] - ct[1]) * t, cbb = ct[2] + (cb[2] - ct[2]) * t;
        for (int i = x0; i < x1; i++) {
            float cov = da_cl(.5f - da_sdrr(i + .5f, j + .5f, x + w / 2, y + h / 2, w / 2, h / 2, r), 0, 1);
            if (cov > 0) da_mix(d + j * W + i, cr, cg, cbb, cov * a);
        }
    }
}
/* borde de 1 px de un rectangulo redondeado, con alfa distinto arriba y abajo (filo de luz) */
static void da_rrect_edge(uint16_t *d, float x, float y, float w, float h, float r, float lw, const float *c, float at, float ab)
{
    int x0 = (int)x - 2, x1 = (int)(x + w) + 2, y0 = (int)y - 2, y1 = (int)(y + h) + 2;
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > W) x1 = W; if (y1 > H) y1 = H;
    for (int j = y0; j < y1; j++) {
        float t = da_cl((j + .5f - y) / h, 0, 1), a = at + (ab - at) * t;
        for (int i = x0; i < x1; i++) {
            float s = da_sdrr(i + .5f, j + .5f, x + w / 2, y + h / 2, w / 2, h / 2, r);
            float cov = da_cl(lw / 2 + .5f - fabsf(s + lw / 2), 0, 1);
            if (cov > 0) da_mix(d + j * W + i, c[0], c[1], c[2], cov * a);
        }
    }
}
static void da_circle(uint16_t *d, float cx, float cy, float r, float cr, float cg, float cb, float a)
{
    int x0 = (int)(cx - r - 2), x1 = (int)(cx + r + 2), y0 = (int)(cy - r - 2), y1 = (int)(cy + r + 2);
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > W) x1 = W; if (y1 > H) y1 = H;
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) {
        float dx = i + .5f - cx, dy = j + .5f - cy, cov = da_cl(r + .5f - sqrtf(dx * dx + dy * dy), 0, 1);
        if (cov > 0) da_mix(d + j * W + i, cr, cg, cb, cov * a);
    }
}
/* segmento grueso con extremos redondos, recortado a [cx0,cx1) x [cy0,cy1) */
static void da_line_clip(uint16_t *d, float xa, float ya, float xb, float yb, float lw, float cr, float cg, float cb, float a, int cx0, int cy0, int cx1, int cy1)
{
    int x0 = (int)(fminf(xa, xb) - lw - 1), x1 = (int)(fmaxf(xa, xb) + lw + 2), y0 = (int)(fminf(ya, yb) - lw - 1), y1 = (int)(fmaxf(ya, yb) + lw + 2);
    if (x0 < cx0) x0 = cx0; if (y0 < cy0) y0 = cy0; if (x1 > cx1) x1 = cx1; if (y1 > cy1) y1 = cy1;
    float vx = xb - xa, vy = yb - ya, ll = vx * vx + vy * vy; if (ll < 1e-6f) ll = 1e-6f;
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) {
        float px = i + .5f - xa, py = j + .5f - ya, t = da_cl((px * vx + py * vy) / ll, 0, 1);
        float ex = px - vx * t, ey = py - vy * t, cov = da_cl(lw / 2 + .5f - sqrtf(ex * ex + ey * ey), 0, 1);
        if (cov > 0) da_mix(d + j * W + i, cr, cg, cb, cov * a);
    }
}
static void da_line(uint16_t *d, float xa, float ya, float xb, float yb, float lw, float cr, float cg, float cb, float a)
{
    da_line_clip(d, xa, ya, xb, yb, lw, cr, cg, cb, a, 0, 0, W, H);
}
/* arco de grosor lw (angulos desde la vertical hacia arriba, en radianes, a0 < a1; a1 puede pasar de pi: hasta a0 + 2 pi, el circulo entero) */
static void da_arc(uint16_t *d, float cx, float cy, float r, float lw, float a0, float a1, float cr, float cg, float cb, float a, int cy0, int cy1)
{
    const int all = a1 - a0 > 6.28f, low = all || a1 > 1.57f || a0 < -1.57f;                 /* low: baja del centro */
    int x0 = (int)(cx - r - lw - 2), x1 = (int)(cx + r + lw + 2), y0 = (int)(cy - r - lw - 2), y1 = (int)(cy + (low ? r : 0) + lw + 2);
    if (x0 < 0) x0 = 0; if (x1 > W) x1 = W; if (y0 < cy0) y0 = cy0; if (y1 > cy1) y1 = cy1;
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) {
        float dx = i + .5f - cx, dy = j + .5f - cy, rr = sqrtf(dx * dx + dy * dy), cov = da_cl(lw / 2 + .5f - fabsf(rr - r), 0, 1);
        if (cov <= 0) continue;
        if (!all) {
            float ang = atan2f(dx, -dy); if (ang < a0 - .02f) ang += 6.28319f;
            if (ang > a1 + .02f) continue;
            cov *= da_cl((ang - a0) * rr + .5f, 0, 1) * da_cl((a1 - ang) * rr + .5f, 0, 1);
        }
        if (cov > 0) da_mix(d + j * W + i, cr, cg, cb, cov * a);
    }
}
/* luz: suma v (0..127) a la mascara en (x, y) con el tipo dado (0 filamento, 128 lampara) */
static inline void da_lput(int x, int y, float v, int kind)
{
    if (!da_light || x < 0 || x >= W || y < DA_L0 || y >= DA_L1 || v <= 0) return;
    uint8_t *m = da_light + (size_t)(y - DA_L0) * W + x;
    int cur = *m & 127, k = *m & 128;
    if (cur && k != kind) { if ((int)v <= cur) return; }          /* gana la mas fuerte */
    int n = cur + (int)(v + .5f); if (n > 127) n = 127;
    *m = (uint8_t)(n | kind);
}

/* ------------------------------------------------------------------ texto */
enum { DA_REG, DA_MED, DA_SEMI, DA_BOLD };
static int da_tw(const char *s, int size, int wt) { return tw_n(s, size, -1) + (wt ? 1 : 0); }
static int da_text(uint16_t *d, int x, int base, const char *s, int size, uint16_t col, int maxw, int wt)
{
    if (!font_ok || !s || !*s) return 0;
    static const unsigned char K[4] = { 0, 96, 160, 230 };
    unsigned k = K[wt & 3];
    int full = da_tw(s, size, wt), ell = 0, ellw = 0;
    if (maxw > 0 && full > maxw) { ell = 1; struct glyph *g = glyph_get(0x2026, size); ellw = (g ? g->adv >> 6 : 8) + (k ? 1 : 0); }
    int pen = x << 6, c;
    while ((c = utf8_next(&s))) {
        struct glyph *g = glyph_get(c, size); if (!g) continue;
        if (ell && ((pen + g->adv) >> 6) - x > maxw - ellw) { c = 0x2026; g = glyph_get(c, size); if (!g) break; s = ""; }
        int gx = (pen >> 6) + g->xo, gy = base + g->yo, gw = g->w + (k ? 1 : 0);
        for (int yy = 0; yy < g->h && g->bmp; yy++) {
            int dy = gy + yy; if (dy < 0 || dy >= H) continue;
            uint16_t *row = d + dy * W; const uint8_t *m = g->bmp + yy * g->w;
            for (int xx = 0; xx < gw; xx++) {
                int dx = gx + xx; if (dx < 0 || dx >= W) continue;
                unsigned a = xx < g->w ? m[xx] : 0;
                if (k && xx > 0) { unsigned b = m[xx - 1] * k >> 8; a = a + (b * (255 - a) >> 8); }
                if (!a) continue;
                row[dx] = a >= 255 ? col : mix565(col, row[dx], a);
            }
        }
        pen += g->adv;
        if (c == 0x2026 && !*s) break;
    }
    return (pen >> 6) - x + (k ? 1 : 0);
}
/* texto de la interfaz (traducido) en una caja de ancho maxw: se reduce hasta el 75 % antes de
 * cortarlo (un corte cuenta como fallo en las pruebas). al: 0 izquierda, 1 centro, 2 derecha */
static int da_label(uint16_t *d, int x, int base, const char *t, int size, uint16_t col, int maxw, int wt, int al)
{
    if (!t || !*t) return 0;
    int mn = size * 3 / 4; if (mn < 9) mn = 9;
    int sz = size; while (sz > mn && da_tw(t, sz, wt) > maxw) sz--;
    int w = da_tw(t, sz, wt);
    if (w > maxw) { da_trunc++; if (da_trunc_hook) da_trunc_hook(t, size, maxw); w = maxw; }
    int xx = al == 1 ? x + (maxw - w) / 2 : al == 2 ? x + maxw - w : x;
    return da_text(d, xx, base, t, sz, col, maxw, wt);
}

/* ------------------------------------------------------------------ fondo */
static void da_draw_bg(uint16_t *d)
{
    for (int y = 30; y < H; y++) {
        float t = (y - 30) / (float)(H - 30);
        float r = 20 - 11 * t, g = 18 - 10 * t, b = 22 - 12 * t;
        for (int x = 0; x < W; x++) {
            /* un poco de calor detras de las valvulas (el cuarto oscuro con el ampli) */
            float dx = (x - 160) / 170.f, dy = (y - 170) / 150.f, v = expf(-(dx * dx + dy * dy)) * 7;
            d[y * W + x] = da_c(r + v, g + v * .6f, b + v * .3f);
        }
    }
}

/* ------------------------------------------------------------------ valvulas */
/* kind 0: de potencia (cuerpo recto con cupula, zocalo de baquelita), 1: previa (noval, fina).
 * cx = centro, yb = donde apoya (tapa del chasis), w = ancho del cristal, h = alto del cristal */
static float da_tube_r(int kind, float t, float w)          /* semiancho del cristal a la altura t (0 abajo, 1 arriba) */
{
    float r = w / 2, dome = kind ? .14f : .18f;
    if (t < 0 || t > 1) return 0;
    if (kind == 0 && t < .05f) r *= .93f + .07f * t / .05f;  /* la base del cristal entra en el zocalo */
    if (t > 1 - dome) { float u = (t - (1 - dome)) / dome; r *= sqrtf(da_cl(1 - u * u, 0, 1)); }
    return r;
}
static void da_tube(uint16_t *d, int kind, float cx, float yb, float w, float h)
{
    float base_h = kind ? 0 : h * .17f;                     /* zocalo de baquelita (solo la de potencia) */
    float gy1 = yb - base_h, gy0 = gy1 - h;                 /* cristal: de gy0 (arriba) a gy1 */
    /* sombra en la tapa del chasis y zocalo (aro oscuro) */
    for (int j = (int)yb - 4; j < (int)yb + 6; j++) for (int i = (int)(cx - w); i < (int)(cx + w); i++) {
        if (i < 0 || i >= W || j < 0 || j >= H) continue;
        float dx = (i + .5f - cx) / (w * .62f), dy = (j + .5f - yb) / 3.2f, e = dx * dx + dy * dy;
        if (e < 1) da_mix(d + j * W + i, 6, 6, 8, .85f * (1 - e * e));
    }
    if (kind == 0) {                                        /* zocalo: baquelita marron oscura, con brillo vertical */
        float bw = w * .84f;
        for (int j = (int)gy1; j < (int)yb; j++) for (int i = (int)(cx - bw / 2) - 1; i <= (int)(cx + bw / 2) + 1; i++) {
            float u = (i + .5f - cx) / (bw / 2); if (fabsf(u) > 1.04f) continue;
            float cov = da_cl((1 - fabsf(u)) * bw / 2 + .5f, 0, 1);
            float sh = .55f + .45f * cosf(u * 1.35f) + .35f * expf(-(u + .45f) * (u + .45f) * 30);
            float tb = (j - gy1) / (yb - gy1);
            float k = sh * (1 - .25f * tb);
            da_mix(d + j * W + i, 34 * k, 26 * k, 22 * k, cov);
        }
        for (int i = (int)(cx - bw / 2); i <= (int)(cx + bw / 2); i++) da_mix(d + (int)gy1 * W + i, 90, 80, 70, .35f);   /* filo superior */
    } else {                                                /* previa: patillas que se adivinan en el zocalo */
        for (int k = -3; k <= 3; k++) da_line(d, cx + k * w / 9.f, gy1 - 3, cx + k * w / 9.f, gy1 + 1, .8f, 120, 120, 125, .5f);
    }
    /* interior y cristal, por pixel */
    int x0 = (int)(cx - w / 2 - 1), x1 = (int)(cx + w / 2 + 2), y0 = (int)(gy0 - 6), y1 = (int)gy1 + 1;
    for (int j = y0; j < y1; j++) {
        float t = (gy1 - (j + .5f)) / h;                    /* 0 abajo, 1 arriba */
        float r = da_tube_r(kind, t, w);
        for (int i = x0; i < x1; i++) {
            if (i < 0 || i >= W || j < 0 || j >= H) continue;
            float px = i + .5f - cx;
            /* punta de vaciado arriba del todo */
            if (t > 1 && t < 1 + 5.f / h && fabsf(px) < 1.6f - (t - 1) * h * .2f) { da_mix(d + j * W + i, 150, 150, 156, .7f); continue; }
            if (r <= 0) continue;
            float cov = da_cl(r - fabsf(px) + .5f, 0, 1);
            if (cov <= 0) continue;
            float u = px / r;                                   /* -1..1 en el cristal */
            uint16_t *p = d + j * W + i;
            /* --- interior --- */
            if (kind == 0) {
                float pw = w * .30f;                            /* placas (anodo): caja gris mate */
                if (t > .17f && t < .74f && fabsf(px) < pw) {
                    float rib = .82f + .18f * cosf(px * 1.9f);
                    float edge = da_sstep(pw - 2, pw, fabsf(px));
                    float g = (44 + 10 * (1 - fabsf(px) / pw)) * rib;
                    if (fabsf(px) < 1.2f) g *= .35f;            /* rendija central: ahi se ve el filamento */
                    da_mix(p, g, g, g * 1.05f, (1 - edge * .6f) * cov);
                }
                if (fabsf(t - .755f) < .012f && fabsf(px) < w * .44f) da_mix(p, 150, 146, 132, .75f * cov);   /* mica */
                if (fabsf(t - .155f) < .012f && fabsf(px) < w * .44f) da_mix(p, 130, 126, 115, .6f * cov);
                if (t > .08f && t < .78f && fabsf(fabsf(px) - w * .38f) < .55f) da_mix(p, 120, 120, 126, .55f * cov);   /* varillas */
                if (t > .80f) {                                 /* getter: plateado en la cupula */
                    float s = da_sstep(.80f, .86f, t), sh = .55f + .45f * (1 - fabsf(u + .3f));
                    da_mix(p, 95 * sh, 92 * sh, 98 * sh, .82f * s * cov);
                }
            } else {
                float pw = w * .33f;
                if (t > .24f && t < .70f && fabsf(px) < pw && fabsf(px) > .9f) {     /* dos triodos lado a lado */
                    float g = 48 + 8 * cosf(px * 2.2f);
                    da_mix(p, g, g, g * 1.04f, .9f * cov);
                }
                if (fabsf(t - .715f) < .016f && fabsf(px) < w * .42f) da_mix(p, 150, 146, 132, .7f * cov);
                if (fabsf(t - .225f) < .016f && fabsf(px) < w * .42f) da_mix(p, 130, 126, 115, .6f * cov);
                if (t > .78f) { float s = da_sstep(.78f, .86f, t), sh = .5f + .5f * (1 - fabsf(u + .3f)); da_mix(p, 105 * sh, 102 * sh, 108 * sh, .85f * s * cov); }
            }
            /* --- cristal: tinte, filos (Fresnel) y brillos verticales --- */
            float fr = powf(fabsf(u), 7);
            da_mix(p, 190, 200, 214, (.05f + .40f * fr) * cov);
            float vfade = da_sstep(.02f, .14f, t) * (1 - da_sstep(.90f, 1.0f, t) * .6f);
            float hl = expf(-(u + .55f) * (u + .55f) * 90) * .55f + expf(-(u - .62f) * (u - .62f) * 160) * .16f;
            if (hl > .01f) da_mix(p, 255, 255, 255, hl * vfade * cov);
        }
    }
    /* --- luz del filamento (mascara) --- */
    if (!da_light) return;
    float gc = gy1 - h * (kind ? .47f : .45f);              /* centro del resplandor */
    float sx = w * (kind ? .55f : .70f), sy = h * (kind ? .30f : .26f), amp = kind ? 46 : 64;
    int lx0 = (int)(cx - sx * 3.2f), lx1 = (int)(cx + sx * 3.2f), ly0 = (int)(gc - sy * 3), ly1 = (int)(yb + 18);
    /* placas delante del filamento: tapan el resplandor (silueta oscura), salvo la rendija y los
     * filos, que lo recogen */
    float pw = w * (kind ? .33f : .30f), pt0 = kind ? .24f : .17f, pt1 = kind ? .70f : .74f;
    for (int j = ly0; j < ly1; j++) for (int i = lx0; i < lx1; i++) {
        float dx = (i + .5f - cx) / sx, dy = (j + .5f - gc) / sy;
        float v = amp * expf(-(dx * dx + dy * dy) * .5f);
        if (j >= (int)yb - 1) {                               /* reflejo en la tapa del chasis */
            float dyr = (j - yb) / 7.f; v = amp * .55f * expf(-dx * dx * .35f) * expf(-dyr * dyr);
        } else {
            float t = (gy1 - (j + .5f)) / h, px = fabsf(i + .5f - cx);
            if (t > pt0 && t < pt1 && px < pw) {
                float occ = .30f;
                if (px > pw - 1.6f) occ = .95f;                                   /* filo de la placa */
                else if (kind == 0 && px < 1.6f) occ = .8f;                       /* rendija */
                else if (kind == 1 && px < 1.0f) occ = .9f;                       /* entre los dos triodos */
                v *= occ;
            }
        }
        da_lput(i, j, v, 0);
    }
    /* filamento: brasa fina en la rendija (potencia) o entre los triodos (previa), mas viva arriba */
    float fy0 = gy1 - h * pt1, fy1 = gy1 - h * pt0;
    for (int j = (int)fy0; j < (int)fy1; j++) for (int i = (int)cx - 2; i <= (int)cx + 2; i++) {
        float dx = i + .5f - cx, t = (j - fy0) / (fy1 - fy0);
        da_lput(i, j, (kind ? 70 : 62) * expf(-dx * dx * 1.4f) * (1 - .45f * t), 0);
    }
    /* el calor asoma por encima de las placas (la mica brilla un poco) */
    float yy = gy1 - h * (pt1 + .02f);
    for (int j = (int)yy - 4; j <= (int)yy + 4; j++) for (int i = (int)(cx - w * .3f); i <= (int)(cx + w * .3f); i++) {
        float dx = (i + .5f - cx) / (w * (kind ? .12f : .14f)), dy = (j + .5f - yy) / 2.2f;
        da_lput(i, j, (kind ? 78 : 66) * expf(-(dx * dx + dy * dy)), 0);
    }
}

/* ------------------------------------------------------------------ chasis */
static void da_chassis(uint16_t *d)
{
    /* sombra suave debajo */
    for (int j = DA_CH_B - 6; j < DA_CH_B + 14 && j < H; j++) for (int i = DA_CH_X; i < DA_CH_X + DA_CH_W; i++) {
        float s = da_sdrr(i + .5f, j + .5f, 160, (DA_CH_Y + DA_CH_B) / 2.f + 5, DA_CH_W / 2.f - 4, (DA_CH_B - DA_CH_Y) / 2.f, 20);
        if (s > 0) da_mix(d + j * W + i, 0, 0, 0, .55f * expf(-s * s / 40));
    }
    static const float top_t[3] = { 62, 60, 66 }, top_b[3] = { 40, 39, 44 };
    da_rrect(d, DA_CH_X, DA_CH_Y, DA_CH_W, DA_CH_B - DA_CH_Y, 20, top_t, top_b, 1);
    /* frontal: cristal ahumado */
    static const float fr_t[3] = { 33, 32, 37 }, fr_b[3] = { 19, 18, 22 };
    for (int j = DA_CH_FRONT; j < DA_CH_B; j++) {
        float t = (j - DA_CH_FRONT) / (float)(DA_CH_B - DA_CH_FRONT);
        for (int i = DA_CH_X; i < DA_CH_X + DA_CH_W; i++) {
            float s = da_sdrr(i + .5f, j + .5f, 160, (DA_CH_Y + DA_CH_B) / 2.f, DA_CH_W / 2.f, (DA_CH_B - DA_CH_Y) / 2.f, 20);
            float cov = da_cl(.5f - s, 0, 1); if (cov <= 0) continue;
            da_mix(d + j * W + i, fr_t[0] + (fr_b[0] - fr_t[0]) * t, fr_t[1] + (fr_b[1] - fr_t[1]) * t, fr_t[2] + (fr_b[2] - fr_t[2]) * t, cov);
        }
    }
    for (int i = DA_CH_X + 14; i < DA_CH_X + DA_CH_W - 14; i++) {     /* arista entre tapa y frontal */
        da_mix(d + DA_CH_FRONT * W + i, 120, 118, 126, .55f);
        da_mix(d + (DA_CH_FRONT - 1) * W + i, 10, 10, 12, .5f);
    }
    static const float hi[3] = { 255, 255, 255 };
    da_rrect_edge(d, DA_CH_X, DA_CH_Y, DA_CH_W, DA_CH_B - DA_CH_Y, 20, 1, hi, .22f, .03f);
    (void)top_t;
}

/* ------------------------------------------------------------------ nixies */
static void da_nx_xy(int k, int *x, int *y)
{
    int gw = DA_NXN * DA_NXTW + (DA_NXN - 1) * DA_NXGAP;
    *x = DA_NX_X + 12 + k * (DA_NXTW + DA_NXGAP); *y = DA_NX_Y + (DA_NX_H - DA_NXTH) / 2; (void)gw;
}
/* mascaras de las cifras: nucleo (la letra) y halo (difuminado), DA_NXTW x DA_NXTH */
static void da_nx_glyphs(void)
{
    if (da_nxg) return;
    da_nxg = calloc(11 * 2, DA_NXTW * DA_NXTH);
    if (!da_nxg) return;
    int asc = font_ascent(DA_NXS);
    for (int k = 0; k < 11; k++) {
        uint8_t *core = da_nxg + (size_t)k * 2 * DA_NXTW * DA_NXTH, *halo = core + DA_NXTW * DA_NXTH;
        if (k == 10) {                                       /* punto decimal: abajo a la derecha */
            for (int y = 0; y < DA_NXTH; y++) for (int x = 0; x < DA_NXTW; x++) {
                float dx = x + .5f - (DA_NXTW - 3.5f), dy = y + .5f - (DA_NXTH - 7.5f);
                core[y * DA_NXTW + x] = (uint8_t)(255 * da_cl(2.1f - sqrtf(dx * dx + dy * dy), 0, 1));
            }
        } else {
            struct glyph *g = glyph_get('0' + k, DA_NXS);
            if (g && g->bmp) {
                int ox = (DA_NXTW - g->w) / 2, base = (DA_NXTH + asc * 72 / 100) / 2 + 1;
                for (int y = 0; y < g->h; y++) for (int x = 0; x < g->w; x++) {
                    int X = ox + x, Y = base + g->yo + y;
                    if (X >= 0 && X < DA_NXTW && Y >= 0 && Y < DA_NXTH) core[Y * DA_NXTW + X] = g->bmp[y * g->w + x];
                }
            }
        }
        /* halo: dos pasadas de caja de radio 3 */
        static uint16_t tmp[DA_NXTW * DA_NXTH];
        for (int y = 0; y < DA_NXTH; y++) for (int x = 0; x < DA_NXTW; x++) {
            int s = 0; for (int q = -3; q <= 3; q++) { int X = x + q; if (X >= 0 && X < DA_NXTW) s += core[y * DA_NXTW + X]; }
            tmp[y * DA_NXTW + x] = (uint16_t)(s / 7);
        }
        for (int y = 0; y < DA_NXTH; y++) for (int x = 0; x < DA_NXTW; x++) {
            int s = 0; for (int q = -3; q <= 3; q++) { int Y = y + q; if (Y >= 0 && Y < DA_NXTH) s += tmp[Y * DA_NXTW + x]; }
            int v = s * 2 / 7; halo[y * DA_NXTW + x] = (uint8_t)(v > 255 ? 255 : v);
        }
    }
}
static void da_nixie_static(uint16_t *d)
{
    static const float wt[3] = { 4, 4, 6 }, wb[3] = { 10, 10, 13 };
    da_rrect(d, DA_NX_X, DA_NX_Y, DA_NX_W, DA_NX_H, 11, wt, wb, 1);
    static const float rim[3] = { 255, 255, 255 }, dk[3] = { 0, 0, 0 };
    da_rrect_edge(d, DA_NX_X, DA_NX_Y + 1, DA_NX_W, DA_NX_H, 11, 1, rim, .0f, .14f);   /* luz por debajo del hueco */
    da_rrect_edge(d, DA_NX_X, DA_NX_Y, DA_NX_W, DA_NX_H, 11, 1.2f, dk, .9f, .3f);
    for (int k = 0; k < DA_NXN; k++) {
        int x, y; da_nx_xy(k, &x, &y);
        static const float gt[3] = { 30, 24, 22 }, gb[3] = { 16, 13, 13 };
        da_rrect(d, x, y, DA_NXTW, DA_NXTH, 9, gt, gb, 1);
        /* malla de anodo: rombos muy tenues */
        for (int j = y + 3; j < y + DA_NXTH - 3; j++) for (int i = x + 3; i < x + DA_NXTW - 3; i++)
            if (((i + (j / 3) % 2 * 2) % 4) == 0 && j % 3 == 0) da_mix(d + j * W + i, 90, 80, 72, .22f);
        /* catodos apagados apilados (todas las cifras, metal oscuro) */
        if (da_nxg) for (int j = 0; j < DA_NXTH; j++) for (int i = 0; i < DA_NXTW; i++) {
            int a = 0;
            for (int g = 0; g < 10; g++) { int v = da_nxg[(size_t)g * 2 * DA_NXTW * DA_NXTH + j * DA_NXTW + i]; if (v > a) a = v; }
            if (a > 20) da_mix(d + (y + j) * W + x + i, 96, 84, 76, .13f * a / 255.f);
        }
        static const float hl[3] = { 255, 255, 255 };
        da_rrect_edge(d, x, y, DA_NXTW, DA_NXTH, 9, 1, hl, .26f, .05f);
        for (int j = y + 4; j < y + DA_NXTH - 6; j++) da_mix(d + j * W + x + 5, 255, 255, 255, .10f);   /* brillo del cristal */
    }
}
/* una cifra encendida (k 0-9, 10 = punto) con brillo b (0..1) en el tubo de (x, y) */
static void da_nixie_digit(uint16_t *d, int x, int y, int k, float b)
{
    if (!da_nxg || k < 0 || k > 10 || b <= .01f) return;
    const uint8_t *core = da_nxg + (size_t)k * 2 * DA_NXTW * DA_NXTH, *halo = core + DA_NXTW * DA_NXTH;
    for (int j = 0; j < DA_NXTH; j++) for (int i = 0; i < DA_NXTW; i++) {
        float c = core[j * DA_NXTW + i] / 255.f * b, h = halo[j * DA_NXTW + i] / 255.f * b;
        if (c < .01f && h < .01f) continue;
        da_add(d + (y + j) * W + x + i, 255 * (.42f * h + .95f * c), 255 * (.12f * h + .52f * c * c + .08f * c), 255 * (.02f * h + .22f * c * c * c));
    }
}

/* ------------------------------------------------------------------ VU */
#define DA_VU_A 0.74f           /* media apertura de la escala (rad) */
static float da_vu_pos_db(float db) { return powf(10.f, db / 20.f) / powf(10.f, 3.f / 20.f); }
static void da_vu_geom(int k, float *fx, float *fy, float *fw, float *fh, float *pcx, float *pcy, float *rr)
{
    float x = k ? DA_VU_X1 : DA_VU_X0;
    *fx = x + 6; *fy = DA_VU_Y + 6; *fw = DA_VU_W - 12; *fh = DA_VU_H - 12;
    *pcx = x + DA_VU_W / 2.f; *pcy = *fy + *fh + 26; *rr = 66;
}
static void da_vu_static(uint16_t *d, int k)
{
    float x = k ? DA_VU_X1 : DA_VU_X0, fx, fy, fw, fh, pcx, pcy, rr;
    da_vu_geom(k, &fx, &fy, &fw, &fh, &pcx, &pcy, &rr);
    static const float bt[3] = { 54, 52, 58 }, bb[3] = { 22, 21, 24 };
    da_rrect(d, x, DA_VU_Y, DA_VU_W, DA_VU_H, 11, bt, bb, 1);                 /* bisel */
    static const float hl[3] = { 255, 255, 255 }, dk[3] = { 0, 0, 0 };
    da_rrect_edge(d, x, DA_VU_Y, DA_VU_W, DA_VU_H, 11, 1, hl, .20f, .02f);
    static const float ft[3] = { 70, 64, 52 }, fb[3] = { 58, 52, 42 };     /* esfera crema (apagada) */
    da_rrect(d, fx, fy, fw, fh, 6, ft, fb, 1);
    da_rrect_edge(d, fx, fy, fw, fh, 6, 1.4f, dk, .55f, .15f);
    /* la esfera sin tinta: lo que cambie al dibujar la escala es tinta y no se ilumina */
    static uint16_t face0[DA_VU_H * DA_VU_W];
    for (int j = 0; j < DA_VU_H; j++) memcpy(face0 + j * DA_VU_W, d + (DA_VU_Y + j) * W + (int)x, DA_VU_W * 2);
    /* escala */
    static const float dbs[] = { -20, -10, -7, -5, -3, -2, -1, 0, 1, 2, 3 };
    static const char *const lbl[] = { "20", "10", "7", "5", "3", "2", "1", "0", "1", "2", "3" };
    int cy0 = (int)fy + 1, cy1 = (int)(fy + fh) - 1;
    float a0 = -DA_VU_A + 2 * DA_VU_A * da_vu_pos_db(-20), a0db = -DA_VU_A + 2 * DA_VU_A * da_vu_pos_db(0);
    da_arc(d, pcx, pcy, rr, 1.1f, a0, a0db, 30, 26, 22, .95f, cy0, cy1);
    da_arc(d, pcx, pcy, rr + 1.6f, 4.0f, a0db, DA_VU_A, 150, 32, 26, .95f, cy0, cy1);   /* zona roja */
    for (unsigned i = 0; i < sizeof dbs / sizeof *dbs; i++) {
        float a = -DA_VU_A + 2 * DA_VU_A * da_vu_pos_db(dbs[i]), sa = sinf(a), ca = cosf(a);
        int red = dbs[i] > 0;
        float l0 = rr - 1, l1 = rr + (i == 7 ? 8 : 6);
        da_line_clip(d, pcx + sa * l0, pcy - ca * l0, pcx + sa * l1, pcy - ca * l1, i == 7 ? 1.5f : 1.1f, red ? 150 : 30, red ? 32 : 26, red ? 26 : 22, .95f, (int)fx, cy0, (int)(fx + fw), cy1);
        float lr = rr + 11; int tw = tw_n(lbl[i], 9, -1);
        int tx = (int)roundf(pcx + sa * lr - tw / 2.f), ty = (int)roundf(pcy - ca * lr + 3);
        if (dbs[i] == -7 || dbs[i] == -2 || dbs[i] == -1 || dbs[i] == 2) continue;                 /* sin sitio: solo la marca */
        da_text(d, tx, ty, lbl[i], 9, red ? da_c(150, 32, 26) : da_c(30, 26, 22), 0, DA_MED);
    }
    for (int q = 0; q < 20; q++) {                                                  /* marcas pequenas de -20 a 0 */
        float p = da_vu_pos_db(-20) + (da_vu_pos_db(0) - da_vu_pos_db(-20)) * q / 20.f, a = -DA_VU_A + 2 * DA_VU_A * p;
        da_line_clip(d, pcx + sinf(a) * (rr - 1), pcy - cosf(a) * (rr - 1), pcx + sinf(a) * (rr + 2.5f), pcy - cosf(a) * (rr + 2.5f), .8f, 30, 26, 22, .6f, (int)fx, cy0, (int)(fx + fw), cy1);
    }
    int vw = da_tw("VU", 13, DA_BOLD);
    da_text(d, (int)pcx - vw / 2, (int)(fy + fh - 15), "VU", 13, da_c(30, 26, 22), 0, DA_BOLD);
    da_text(d, (int)fx + 5, (int)fy + 11, k ? "R" : "L", 9, da_c(30, 26, 22), 0, DA_SEMI);
    /* luz de las lamparas detras de la esfera: mas en el centro-abajo; la tinta no se ilumina */
    if (!da_light) return;
    for (int j = (int)fy; j < (int)(fy + fh); j++) for (int i = (int)fx; i < (int)(fx + fw); i++) {
        float s = da_sdrr(i + .5f, j + .5f, fx + fw / 2, fy + fh / 2, fw / 2, fh / 2, 6); if (s > 0) continue;
        float dx = (i + .5f - pcx) / (fw * .55f), dy = (j + .5f - (fy + fh * .85f)) / (fh * .95f);
        float v = 118 * (.62f + .38f * expf(-(dx * dx + dy * dy)));
        uint16_t q = d[j * W + i], o = face0[(j - DA_VU_Y) * DA_VU_W + i - (int)x];
        float df = fabsf((float)(q >> 11) - (o >> 11)) * 8 + fabsf((float)((q >> 5) & 63) - ((o >> 5) & 63)) * 4 + fabsf((float)(q & 31) - (o & 31)) * 8;
        float alb = 1 - da_cl(df / 40.f, 0, 1);
        da_lput(i, j, v * alb * da_cl(-s * .7f, 0, 1), 128);
    }
}
/* aguja (pos 0..1+), su sombra, la tapa del pivote y el led de pico */
static void da_vu_needle(uint16_t *d, int k, float pos, float pk, float lamp)
{
    float fx, fy, fw, fh, pcx, pcy, rr;
    da_vu_geom(k, &fx, &fy, &fw, &fh, &pcx, &pcy, &rr);
    float p = da_cl(pos, -.02f, 1.06f), a = -DA_VU_A + 2 * DA_VU_A * p, sa = sinf(a), ca = cosf(a);
    int cx0 = (int)fx + 1, cy0 = (int)fy + 1, cx1 = (int)(fx + fw) - 1, cy1 = (int)(fy + fh) - 1;
    float l0 = 30, l1 = rr + 9;
    da_line_clip(d, pcx + sa * l0 + 2, pcy - ca * l0 + 2.5f, pcx + sa * l1 + 2, pcy - ca * l1 + 2.5f, 1.6f, 0, 0, 0, .22f, cx0, cy0, cx1, cy1);   /* sombra */
    da_line_clip(d, pcx + sa * l0, pcy - ca * l0, pcx + sa * l1, pcy - ca * l1, 1.25f, 22, 20, 18, 1, cx0, cy0, cx1, cy1);
    /* tapa del pivote: semicirculo negro abajo en el centro */
    for (int j = (int)(fy + fh - 12); j < (int)(fy + fh); j++) for (int i = (int)pcx - 26; i <= (int)pcx + 26; i++) {
        float dx = (i + .5f - pcx) / 25.f, dy = (j + .5f - (fy + fh + 4)) / 15.f, e = sqrtf(dx * dx + dy * dy);
        float cov = da_cl((1 - e) * 14 + .5f, 0, 1); if (cov <= 0) continue;
        float g = 22 + 18 * da_cl(1 - (j - (fy + fh - 12)) / 12.f, 0, 1) * (1 - fabsf(dx));
        da_mix(d + j * W + i, g, g, g + 2, cov);
    }
    /* led de pico arriba a la derecha (rojo si la senal toca 0 dBFS) */
    float lx = fx + fw - 10, ly = fy + 9;
    da_circle(d, lx, ly, 3.2f, 40, 14, 12, 1);
    if (pk > .02f) {
        da_circle(d, lx, ly, 3.0f, 255, 60, 40, pk);
        for (int j = (int)ly - 7; j <= (int)ly + 7; j++) for (int i = (int)lx - 7; i <= (int)lx + 7; i++) {
            float dx = i + .5f - lx, dy = j + .5f - ly, v = expf(-(dx * dx + dy * dy) / 12) * pk;
            if (j >= cy0 && j < cy1 && i >= cx0 && i < cx1) da_add(d + j * W + i, 120 * v, 20 * v, 10 * v);
        }
    }
    (void)lamp;
}

/* ------------------------------------------------------------------ mandos */
/* mando giratorio: falda metalica, tapa oscura, indicador ambar (gris apagado). ang: radianes
 * desde arriba; marcas en los n puntos de a0..a1 */
static void da_knob(uint16_t *d, float cx, float cy, float ang, int n, float a0, float a1, int sel, float lit, int pressed)
{
    float r = DA_KNOB_R * (pressed ? .95f : 1);
    for (int q = 0; q < n; q++) {                                                  /* marcas alrededor */
        float a = n > 1 ? a0 + (a1 - a0) * q / (n - 1) : 0, rr = DA_KNOB_R + 6;
        int on = q == sel;
        da_circle(d, cx + sinf(a) * rr, cy - cosf(a) * rr, on ? 1.7f : 1.2f, on ? 255 : 120, on ? 170 - (1 - lit) * 50 : 120, on ? 80 - (1 - lit) * 0 : 126, on ? .55f + .45f * lit : .7f);
    }
    /* sombra */
    for (int j = (int)(cy - r); j < (int)(cy + r + 8); j++) for (int i = (int)(cx - r - 4); i <= (int)(cx + r + 4); i++) {
        float dx = i + .5f - cx, dy = j + .5f - cy - 3, e = sqrtf(dx * dx + dy * dy) - r;
        if (e > -2 && e < 8) da_mix(d + j * W + i, 0, 0, 0, .45f * expf(-e * e / 10));
    }
    /* falda: metal cepillado (degradado conico simulado) */
    for (int j = (int)(cy - r - 1); j <= (int)(cy + r + 1); j++) for (int i = (int)(cx - r - 1); i <= (int)(cx + r + 1); i++) {
        float dx = i + .5f - cx, dy = j + .5f - cy, e = sqrtf(dx * dx + dy * dy);
        float cov = da_cl(r - e + .5f, 0, 1); if (cov <= 0) continue;
        float th = atan2f(dy, dx);
        float g = 120 + 70 * cosf(2 * (th + 2.2f)) * .5f + 40 * cosf(th + 2.3f);
        if (e < r * .76f) {                                                         /* tapa */
            float t = (dy + r) / (2 * r);
            g = 46 - 18 * t + 20 * expf(-((dx + 6) * (dx + 6) + (dy + 7) * (dy + 7)) / 60);
            g += 4 * sinf(e * 2.4f) * .5f;                                          /* mecanizado concentrico */
        }
        da_mix(d + j * W + i, g, g, g * 1.03f, cov);
    }
    da_arc(d, cx, cy, r * .76f, 1.2f, -3.1416f, 3.1416f, 10, 10, 12, .55f, 0, H);
    /* indicador */
    float sa = sinf(ang), ca = cosf(ang);
    float ir = .45f + .55f * lit;
    da_line(d, cx + sa * r * .32f, cy - ca * r * .32f, cx + sa * r * .64f, cy - ca * r * .64f, 2.6f, 140 + 115 * ir * lit, 140 + 30 * lit, 140 - 70 * lit, 1);
    if (lit > .05f) for (int j = (int)(cy - r); j <= (int)(cy + r); j++) for (int i = (int)(cx - r); i <= (int)(cx + r); i++) {
        float mx = cx + sa * r * .48f, my = cy - ca * r * .48f, dx = i + .5f - mx, dy = j + .5f - my, v = expf(-(dx * dx + dy * dy) / 18) * lit;
        if (v > .02f) da_add(d + j * W + i, 60 * v, 26 * v, 6 * v);
    }
}
/* interruptor del modo DAC: aro de metal, cara de cristal oscuro y el simbolo de encendido, que
 * brilla en ambar con las valvulas calientes */
static void da_power(uint16_t *d, float cx, float cy, float lit, int on, int pressed)
{
    float r = DA_PWR_R * (pressed ? .95f : 1);
    for (int j = (int)(cy - r - 12); j < (int)(cy + r + 14); j++) for (int i = (int)(cx - r - 12); i <= (int)(cx + r + 12); i++) {
        float dx = i + .5f - cx, dy = j + .5f - cy, e = sqrtf(dx * dx + dy * dy);
        float sh = e - r; if (sh > -2 && sh < 9) da_mix(d + j * W + i, 0, 0, 0, .5f * expf(-((dy - 3) * (dy - 3) * .02f + sh * sh / 14)));
        if (lit > .02f && sh > 0 && sh < 12) da_add(d + j * W + i, 70 * lit * expf(-sh * sh / 18), 30 * lit * expf(-sh * sh / 18), 6 * lit * expf(-sh * sh / 18));
    }
    for (int j = (int)(cy - r - 1); j <= (int)(cy + r + 1); j++) for (int i = (int)(cx - r - 1); i <= (int)(cx + r + 1); i++) {
        float dx = i + .5f - cx, dy = j + .5f - cy, e = sqrtf(dx * dx + dy * dy);
        float cov = da_cl(r - e + .5f, 0, 1); if (cov <= 0) continue;
        float t = (dy + r) / (2 * r), g;
        if (e > r - 4) g = 160 - 90 * t + 30 * expf(-(dx + 8) * (dx + 8) / 50);       /* aro */
        else {
            g = (pressed ? 22 : 34) - 14 * t;
            float hl = expf(-((dx) * (dx) / 300 + (dy + r * .55f) * (dy + r * .55f) / 40)); g += 26 * hl;
        }
        da_mix(d + j * W + i, g, g, g * 1.04f, cov);
    }
    /* anillo de luz dentro del aro */
    float ringc = on ? lit : 0;
    da_arc(d, cx, cy, r - 5.5f, 1.4f, -3.1416f, 3.1416f, 255, 150, 60, .15f + .75f * ringc, 0, H);
    /* simbolo: arco abierto arriba y palo */
    float gr = 200 - 30 * (1 - lit), gl = lit;
    float cr = gr + (255 - gr) * gl, cg = gr + (165 - gr) * gl, cb = gr + (80 - gr) * gl;
    da_arc(d, cx, cy + 1.5f, r * .36f, 2.6f, .69f, 6.28319f - .69f, cr, cg, cb, 1, 0, H);
    da_line(d, cx, cy - r * .48f, cx, cy - r * .06f, 2.6f, cr, cg, cb, 1);
    if (gl > .05f) for (int j = (int)(cy - r * .7f); j <= (int)(cy + r * .7f); j++) for (int i = (int)(cx - r * .7f); i <= (int)(cx + r * .7f); i++) {
        float dx = i + .5f - cx, dy = j + .5f - cy, e = fabsf(sqrtf(dx * dx + dy * dy) - r * .36f), v = expf(-e * e / 10) * gl * .5f;
        if (v > .02f) da_add(d + j * W + i, 90 * v, 40 * v, 8 * v);
    }
}

/* ------------------------------------------------------------------ escena */
static void da_tubes_all(uint16_t *d)
{
    da_tube(d, 1, 46, DA_CH_Y + 4, 22, 70);
    da_tube(d, 0, 118, DA_CH_Y + 4, 42, 84);
    da_tube(d, 0, 202, DA_CH_Y + 4, 42, 84);
    da_tube(d, 1, 274, DA_CH_Y + 4, 22, 70);
}
/* todo lo que no se mueve: fondo, valvulas, chasis, visor y VU; y la mascara de luz */
static void da_build_cold(void)
{
    uint16_t *d = da_lit;
    if (da_light) memset(da_light, 0, (size_t)(DA_L1 - DA_L0) * W);
    da_draw_bg(d);
    da_chassis(d);
    da_tubes_all(d);
    da_nx_glyphs();
    da_nixie_static(d);
    da_vu_static(d, 0); da_vu_static(d, 1);
    memcpy(da_cold, d + DA_L0 * W, (size_t)(DA_L1 - DA_L0) * W * 2);
}
/* rampas de luz: filamentos (de rojo oscuro a naranja segun el calor) y lamparas (crema) */
static void da_build_lut(float wt, float wl)
{
    for (int i = 0; i < 256; i++) {
        float r, g, b;
        if (i < 128) {
            float k = i / 127.f * wt * (0.55f + .45f * wt) * 1.5f;
            r = 255 * da_cl(k * 1.15f, 0, 1); g = 255 * da_cl(k * k * .55f + k * .10f * wt, 0, 1); b = 255 * da_cl(k * k * k * .18f, 0, 1);
        } else {
            float k = (i - 128) / 127.f * wl;
            r = 236 * k; g = 196 * k; b = 128 * k;
        }
        da_lr[i] = (uint8_t)(r / 8.2f + .5f); da_lg[i] = (uint8_t)(g / 4.05f + .5f); da_lb[i] = (uint8_t)(b / 8.2f + .5f);
    }
}
/* filas con luz: da_lit = da_cold + luz (el resto de da_lit no cambia nunca) */
static void da_compose(float wt, float wl)
{
    da_build_lut(wt, wl);
    memcpy(da_lit + DA_L0 * W, da_cold, (size_t)(DA_L1 - DA_L0) * W * 2);
    if (!da_light || (wt < .004f && wl < .004f)) { DA.lut_wt = wt; DA.lut_wl = wl; return; }
    for (int y = DA_L0; y < DA_L1; y++) {
        const uint8_t *m = da_light + (size_t)(y - DA_L0) * W; uint16_t *o = da_lit + y * W;
        for (int x = 0; x < W; x++) {
            unsigned v = m[x]; if (!v) continue;
            unsigned q = o[x], r = (q >> 11) + da_lr[v], g = ((q >> 5) & 63) + da_lg[v], b = (q & 31) + da_lb[v];
            o[x] = (uint16_t)((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (b > 31 ? 31 : b));
        }
    }
    DA.lut_wt = wt; DA.lut_wl = wl;
}

/* textos del estado: pastilla y ayuda */
static void da_status(const struct da_in *in, const char **pill, int *dot, const char **help)
{
    if (in->api < 0) { *pill = tr("No disponible"); *dot = 0; *help = tr("DAC_HELP_NOAPI"); return; }
    if (in->busy) { *pill = tr("Cambiando…"); *dot = 2; *help = tr("DAC_HELP_BUSY"); return; }
    if (!in->on) { *pill = tr("Apagado"); *dot = 0; *help = tr("DAC_HELP_OFF"); return; }
    if (in->play) { *pill = tr("Sonando"); *dot = 3; *help = tr("DAC_HELP_PLAY"); return; }
    if (in->host) { *pill = tr("Conectado"); *dot = 3; *help = tr("DAC_HELP_HOST"); return; }
    if (in->usb) { *pill = tr("Sin datos USB"); *dot = 2; *help = tr("DAC_HELP_NODATA"); return; }
    *pill = tr("Esperando USB"); *dot = 1; *help = tr("DAC_HELP_WAIT");
}
static void da_draw_head(uint16_t *d, const struct da_in *in)
{
    const char *pill, *help; int dot;
    da_status(in, &pill, &dot, &help);
    da_label(d, 20, DA_TITLE_B, tr("DAC"), 28, 0xFFFF, 120, DA_BOLD, 0);
    int ps = 12, pw = da_tw(pill, ps, DA_SEMI); if (pw > 150) { pw = 150; }
    int bw = pw + 30, bx = W - 18 - bw, by = DA_TITLE_B - 21;
    static const float pt[3] = { 52, 50, 56 }, pb[3] = { 40, 38, 44 };
    da_rrect(d, bx, by, bw, 24, 12, pt, pb, 1);
    static const float hl[3] = { 255, 255, 255 };
    da_rrect_edge(d, bx, by, bw, 24, 12, 1, hl, .14f, .02f);
    static const float dc[4][3] = { { 120, 120, 128 }, { 255, 159, 10 }, { 255, 204, 0 }, { 48, 209, 88 } };
    da_circle(d, bx + 12, by + 12, 3.6f, dc[dot][0], dc[dot][1], dc[dot][2], 1);
    if (dot == 3) for (int j = by + 4; j < by + 20; j++) for (int i = bx + 4; i < bx + 20; i++) {
        float dx = i + .5f - bx - 12, dy = j + .5f - by - 12, v = expf(-(dx * dx + dy * dy) / 14) * .5f;
        da_add(d + j * W + i, 10 * v, 70 * v, 25 * v);
    }
    da_label(d, bx + 21, by + 16, pill, ps, da_c(235, 235, 245), 150, DA_SEMI, 0);
    /* ayuda: hasta dos lineas (se reduce a 12 / 11 px antes de pasar de dos) */
    int sz = 13; while (sz > 11 && draw_wrapped(0, 0, 0, W - 40, help, sz, 0, sz + 3, 0) > 2 * (sz + 3)) sz--;
    if (draw_wrapped(0, 0, 0, W - 40, help, sz, 0, sz + 3, 0) > 2 * (sz + 3)) { da_trunc++; if (da_trunc_hook) da_trunc_hook(help, 13, W - 40); }
    draw_wrapped(d, 20, DA_HELP_B - sz, W - 40, help, sz, da_c(152, 152, 160), sz + 3, 1);
}
/* el visor: frecuencia en nixies y, a la derecha, kHz y bits */
static void da_nixie_values(const struct da_in *in, int *v, int *dp)
{
    for (int k = 0; k < DA_NXN; k++) v[k] = -1;
    *dp = 0;
    if (!in->on || !in->play || in->rate <= 0) return;
    if (in->dsd) {                                            /* DSD64 / DSD128...: el multiplo */
        int m = in->dsd, k = DA_NXN - 1;
        while (m > 0 && k >= 0) { v[k--] = m % 10; m /= 10; }
        return;
    }
    int t = (in->rate + 50) / 100;                            /* decimas de kHz: 441, 960, 1764, 3528 */
    int k = DA_NXN - 1;
    v[k--] = t % 10; t /= 10; *dp = 1;
    do { v[k--] = t % 10; t /= 10; } while (t > 0 && k >= 0);
}
static void da_draw_nixies(uint16_t *d, const struct da_in *in, float lit)
{
    for (int k = 0; k < DA_NXN; k++) {
        int x, y; da_nx_xy(k, &x, &y);
        float b = lit * (.92f + .08f * DA.nx_t[k]);
        if (DA.nx_t[k] > 0 && DA.nx_old[k] >= 0) da_nixie_digit(d, x, y, DA.nx_old[k], b * DA.nx_t[k]);
        if (DA.nx_val[k] >= 0) da_nixie_digit(d, x, y, DA.nx_val[k], b * (1 - DA.nx_t[k] * .85f));
        if (k == DA_NXN - 2 && DA.nx_dp) da_nixie_digit(d, x, y, 10, b);
    }
    /* unidades a la derecha, en ambar si suena */
    int lx = DA_NX_X + 12 + DA_NXN * (DA_NXTW + DA_NXGAP) + 2, lw = DA_NX_X + DA_NX_W - 8 - lx;
    int playing = in->on && in->play && in->rate > 0;
    uint16_t c1 = playing ? da_c(255, 170, 90) : da_c(92, 86, 84), c2 = playing ? da_c(230, 140, 70) : da_c(78, 74, 72);
    const char *u = in->dsd ? "DSD" : "kHz";
    da_label(d, lx, DA_NX_Y + 23, u, 13, c1, lw, DA_SEMI, 1);
    char b[16];
    if (in->dsd || !playing || in->bits <= 0) snprintf(b, sizeof b, "%s", in->dsd ? "1 bit" : "— bit");
    else snprintf(b, sizeof b, "%d bit", in->bits);
    da_label(d, lx, DA_NX_Y + 40, b, 11, c2, lw, DA_MED, 1);
}
static void da_draw_controls(uint16_t *d, const struct da_in *in, float lit)
{
    /* ganancia (2 posiciones) */
    int gsel = in->gain ? 1 : 0;
    da_knob(d, DA_KNOB_X0, DA_CTL_Y, DA.kg, 2, -.75f, .75f, gsel, in->lineout ? 0 : lit, DA.press == 2);
    /* filtro (n posiciones) */
    int n = in->nfilt > 1 ? in->nfilt : 2;
    da_knob(d, DA_KNOB_X1, DA_CTL_Y, DA.kf, n, -2.1f, 2.1f, in->filt, lit, DA.press == 3);
    da_power(d, 160, DA_CTL_Y - 2, lit, in->on, DA.press == 1);
    uint16_t cap = da_c(142, 142, 150), val = 0xFFFF;
    int cy = DA_CTL_Y + DA_KNOB_R + 21;
    da_label(d, DA_KNOB_X0 - 52, cy, tr("GANANCIA"), 10, cap, 104, DA_SEMI, 1);
    da_label(d, DA_KNOB_X0 - 52, cy + 15, in->lineout ? tr("Salida de línea") : tr(in->gain ? "DAC_GAIN_HI" : "DAC_GAIN_LO"), 13, in->lineout ? cap : val, 104, DA_MED, 1);
    da_label(d, DA_KNOB_X1 - 58, cy, tr("FILTRO"), 10, cap, 116, DA_SEMI, 1);
    da_label(d, DA_KNOB_X1 - 56, cy + 15, in->filt_name ? in->filt_name : "—", 13, val, 112, DA_MED, 1);
    da_label(d, 160 - 36, cy, tr("MODO DAC"), 10, cap, 72, DA_SEMI, 1);
    da_label(d, 160 - 36, cy + 15, tr(in->on ? "Encendido" : "Apagado"), 13, in->on ? da_c(255, 176, 96) : val, 72, DA_MED, 1);
}
/* fotograma completo sobre da_lit (ya compuesto): todo lo que se mueve */
static void da_draw_dynamic(uint16_t *d, const struct da_in *in)
{
    da_draw_head(d, in);
    da_draw_nixies(d, in, DA.wt);
    da_vu_needle(d, 0, DA.nl, DA.pk_l, DA.wl);
    da_vu_needle(d, 1, DA.nr, DA.pk_r, DA.wl);
    da_draw_controls(d, in, DA.wt);
}

/* ------------------------------------------------------------------ simulacion (fisica) */
static float da_knob_ang(int n, float a0, float a1, int sel) { return n > 1 ? a0 + (a1 - a0) * sel / (n - 1) : 0; }
/* avanza dt segundos: calor, agujas, led de pico, mandos y fundido de las nixies. Devuelve que se
 * movio (hay que pintar): DA_M_WARM calor (recomponer da_lit), DA_M_VU agujas, DA_M_KNOB mandos,
 * DA_M_NX nixies */
enum { DA_M_WARM = 1, DA_M_VU = 2, DA_M_KNOB = 4, DA_M_NX = 8 };
static int da_step(const struct da_in *in, float dt)
{
    int moved = 0;
    /* calor: los filamentos tardan (~3 s, empiezan rojos); las lamparas de los VU, enseguida */
    float tt = in->on ? 1 : 0;
    float wt0 = DA.wt, wl0 = DA.wl;
    if (DA.wt < tt) DA.wt = fminf(tt, DA.wt + dt * (.12f + .5f * DA.wt));
    else if (DA.wt > tt) DA.wt = fmaxf(tt, DA.wt - dt * (.25f + .45f * DA.wt));
    if (DA.wl < tt) DA.wl = fminf(tt, DA.wl + dt * 2.2f); else if (DA.wl > tt) DA.wl = fmaxf(tt, DA.wl - dt * 3.5f);
    if (DA.wt != wt0 || DA.wl != wl0) moved |= DA_M_WARM;
    /* agujas: sistema de segundo orden (VU: ~300 ms a 99 %, sobreoscilacion leve) */
    float lv = in->on && in->play && in->lv > 0 ? in->lv : 0, rv = in->on && in->play && in->rv > 0 ? in->rv : 0;
    float tl = lv * .9f, trr = rv * .9f;                     /* 0 VU con picos de -2 dBFS */
    const float w0 = 15.f, z = .74f;
    for (float s = 0; s < dt; s += .004f) {
        float h = fminf(.004f, dt - s);
        float al = w0 * w0 * (tl - DA.nl) - 2 * z * w0 * DA.vl, ar = w0 * w0 * (trr - DA.nr) - 2 * z * w0 * DA.vr;
        DA.vl += al * h; DA.nl += DA.vl * h; DA.vr += ar * h; DA.nr += DA.vr * h;
        if (DA.nl > 1.06f) { DA.nl = 1.06f; DA.vl = 0; } if (DA.nl < -.02f) { DA.nl = -.02f; DA.vl = 0; }
        if (DA.nr > 1.06f) { DA.nr = 1.06f; DA.vr = 0; } if (DA.nr < -.02f) { DA.nr = -.02f; DA.vr = 0; }
    }
    if (fabsf(DA.vl) > .002f || fabsf(DA.vr) > .002f || fabsf(DA.nl - tl) > .002f || fabsf(DA.nr - trr) > .002f) moved |= DA_M_VU;
    /* led de pico: la senal digital toca el techo (>= -0,2 dBFS); se apaga en ~0,6 s */
    float p0 = DA.pk_l + DA.pk_r;
    if (lv >= .977f) DA.pk_l = 1; else DA.pk_l = fmaxf(0, DA.pk_l - dt * 1.6f);
    if (rv >= .977f) DA.pk_r = 1; else DA.pk_r = fmaxf(0, DA.pk_r - dt * 1.6f);
    if (DA.pk_l + DA.pk_r != p0) moved |= DA_M_VU;
    /* mandos: muelle critico hacia la posicion elegida */
    float ga = da_knob_ang(2, -.75f, .75f, in->gain ? 1 : 0), fa = da_knob_ang(in->nfilt > 1 ? in->nfilt : 2, -2.1f, 2.1f, in->filt);
    float k = 1 - expf(-dt * 16);
    if (fabsf(DA.kg - ga) > .003f) { DA.kg += (ga - DA.kg) * k; moved |= DA_M_KNOB; } else if (DA.kg != ga) { DA.kg = ga; moved |= DA_M_KNOB; }
    if (fabsf(DA.kf - fa) > .003f) { DA.kf += (fa - DA.kf) * k; moved |= DA_M_KNOB; } else if (DA.kf != fa) { DA.kf = fa; moved |= DA_M_KNOB; }
    /* nixies: la cifra anterior se apaga en 150 ms (resplandor residual) */
    int nv[DA_NXN], dp; da_nixie_values(in, nv, &dp);
    for (int i = 0; i < DA_NXN; i++) {
        if (nv[i] != DA.nx_val[i]) { DA.nx_old[i] = DA.nx_val[i]; DA.nx_val[i] = nv[i]; DA.nx_t[i] = 1; moved |= DA_M_NX; }
        if (DA.nx_t[i] > 0) { DA.nx_t[i] = fmaxf(0, DA.nx_t[i] - dt / .15f); moved |= DA_M_NX; }
    }
    if (dp != DA.nx_dp) { DA.nx_dp = dp; moved |= DA_M_NX; }
    return moved;
}
/* sin animacion: todo en su sitio (al abrir con el DAC ya encendido no hay que calentar) */
static void da_settle(const struct da_in *in)
{
    DA.wt = DA.wl = in->on ? 1 : 0;
    DA.nl = DA.nr = DA.vl = DA.vr = 0; DA.pk_l = DA.pk_r = 0;
    DA.kg = da_knob_ang(2, -.75f, .75f, in->gain ? 1 : 0); DA.kf = da_knob_ang(in->nfilt > 1 ? in->nfilt : 2, -2.1f, 2.1f, in->filt);
    da_nixie_values(in, DA.nx_val, &DA.nx_dp);
    for (int i = 0; i < DA_NXN; i++) { DA.nx_old[i] = -1; DA.nx_t[i] = 0; }
    DA.press = 0;
}

#ifndef DA_RENDER_ONLY
/* ------------------------------------------------------------------ la app */
#include <dirent.h>
/* el ordenador enumero el HiBy: estado del controlador USB (udc) o del gadget android.
 * 1 si, 0 no, -1 no se sabe (sin esos ficheros: se toma el cable) */
static int da_host_state(void)
{
    static char udc[96]; static int tried;
    if (!tried) {
        tried = 1; DIR *dd = opendir("/sys/class/udc");
        if (dd) { struct dirent *e; while ((e = readdir(dd))) if (e->d_name[0] != '.') { snprintf(udc, sizeof udc, "/sys/class/udc/%s/state", e->d_name); break; } closedir(dd); }
    }
    const char *paths[2] = { udc[0] ? udc : 0, "/sys/class/android_usb/android0/state" };
    for (int i = 0; i < 2; i++) {
        if (!paths[i]) continue;
        char b[40]; int f = open(paths[i], O_RDONLY); if (f < 0) continue;
        int n = (int)read(f, b, sizeof b - 1); close(f);
        if (n <= 0) continue;
        b[n] = 0; for (int k = 0; k < n; k++) b[k] = (char)tolower((unsigned char)b[k]);
        return strstr(b, "configured") || strstr(b, "suspended") ? 1 : 0;   /* suspended: el ordenador duerme, sigue ahi */
    }
    return -1;
}
static double da_busy_until;
static volatile int da_filt_busy, da_filt_res;
static int da_bl = 1;                    /* pantalla encendida */
/* lo que se ve, de los datos reales (sysfs como mucho cada 0,5 s) */
/* The library sees what the player writes to the DAC, AFTER its digital volume. The VU meters show
 * what the computer sends, so the volume is undone with the player's curve, measured on the device
 * (15-12, a -6 dBFS 1 kHz tone from Windows, volume 0..100): 100 = 0 dB, 90 = -3.0, 60 = -12.0,
 * 31 = -20.7, 15 = -30.0 dB: 0.3 dB a step down to 31, ~0.58 dB a step below. */
static float da_vol_comp(void)
{
    if (!st->vol_now) return 1;                                        /* volumen desconocido */
    int mx = st->vol_max > 1 ? (int)st->vol_max - 1 : 100, v = (int)st->vol_now - 1;
    if (mx <= 0 || v <= 0) return 1;                                   /* silencio: nada que deshacer */
    float v100 = v * 100.f / mx, att = v100 >= 31 ? .3f * (100 - v100) : 20.7f + (31 - v100) * .58f;
    return powf(10.f, att / 20.f);
}
static void da_poll(struct da_in *in, int now)
{
    static double t; static int usb, host;
    if (now || now_ms() - t > 500) {
        t = now_ms(); usb = sysfs_get(USB_ONLINE, 0);
        int h = da_host_state(); host = h < 0 ? usb : h && usb;
        da_bl = sysfs_get(BL_PATH, 1) > 0;
    }
    in->api = ps_api;
    in->on = ps_ok[PS_USB] && ps_v[PS_USB] == 0;
    in->busy = ps_inflight == PS_USB || ps_queued(PS_USB) || now_ms() < da_busy_until;
    in->usb = usb; in->host = host;
    uint32_t nw = np_ms();
    in->play = in->on && host && st->pcm_open && nw - st->pcm_last_ms < 500 && !st->pcm_paused;
    in->rate = (int)st->pcm_rate; in->bits = 0; in->dsd = 0;
    int fmt = (int)st->pcm_fmt - 1;
    if (fmt == 2) in->bits = 16;                                       /* S16_LE */
    else if (fmt == 6 || fmt == 32) in->bits = 24;                     /* S24_LE, S24_3LE */
    else if (fmt == 10) in->bits = 32;                                 /* S32_LE */
    else if (fmt == 48) in->dsd = in->rate * 8 / 44100;                /* DSD_U8 */
    else if (fmt == 49 || fmt == 51) in->dsd = in->rate * 16 / 44100;  /* DSD_U16 */
    else if (fmt == 50 || fmt == 52) in->dsd = in->rate * 32 / 44100;  /* DSD_U32 */
    else if (fmt < 0 && (st->pcm_bits == 16 || st->pcm_bits == 24)) in->bits = (int)st->pcm_bits;   /* libreria anterior */
    if (!in->dsd && st->vu_dsd == 2 && nw - st->vu_ms < 1000) { in->dsd = in->rate * 16 / 44100; in->bits = 0; }   /* DoP */
    st->vu_req_ms = nw;                                                /* que la libreria mida el pico */
    if (in->play && nw - st->vu_ms < 250 && !st->vu_dsd) {
        float g = da_vol_comp(); in->lv = st->vu_l / 32767.f * g; in->rv = st->vu_r / 32767.f * g;
        if (in->lv > 1) in->lv = 1; if (in->rv > 1) in->rv = 1;
    }
    else in->lv = in->rv = in->play && !in->dsd ? 0 : -1;
    in->gain = ps_v[PS_GAIN] != 0; in->lineout = ps_v[PS_LINEOUT] != 0;
    int n; const int *vv = filt_vals(&n);
    if (!da_filt_busy) { au_filt_i = 0; for (int i = 0; i < n; i++) if (vv[i] == au_filt_cur) au_filt_i = i; }
    in->nfilt = n; in->filt = au_filt_i < n ? au_filt_i : 0;
#ifdef HM_MODEL_R1
    in->filt_name = tr(O_FILT_CS[in->filt]);
#else
    in->filt_name = tr(DA_FILT_KEY[n == 7 ? in->filt : in->filt ? 5 : 0]);
#endif
}
/* filtro en un hilo: amixer tarda y el mando tiene que girar ya */
static void *da_filt_th(void *a)
{
    int n; const int *vv = filt_vals(&n), i = (int)(intptr_t)a, v = vv[i < n ? i : 0];
    int got = amixer_filter(v); au_filt_cur = got;
    FILE *f = fopen(AUDIO_CONF, "w"); if (f) { fprintf(f, "filter=%d\n", v); fclose(f); }
    da_filt_res = got == v ? 1 : -1; da_filt_busy = 0;
    return 0;
}
static void da_filter_next(void)
{
    if (da_filt_busy) return;
    int n; filt_vals(&n);
    au_filt_i = (au_filt_i + 1) % n; da_filt_busy = 1;
    pthread_t th;
    if (pthread_create(&th, 0, da_filt_th, (void *)(intptr_t)au_filt_i)) da_filt_th((void *)(intptr_t)au_filt_i); else pthread_detach(th);
#ifdef HM_MODEL_R1
    toast(tr(O_FILT_CS[au_filt_i]));
#else
    toast(tr(n == 7 ? O_FILT8[au_filt_i] : O_FILT2[au_filt_i]));
#endif
}
static void da_gain_toggle(void)
{
    if (ps_v[PS_LINEOUT]) { toast(tr("No disponible con la salida de línea")); return; }
    ps_set_now(PS_GAIN, !ps_v[PS_GAIN]);
}
/* Cambio de modo USB con el cable puesto (medido en el aparato 15-12): si usbmode cambia a DAC
 * mientras el USB esta conectado, el reproductor monta la tarjeta de sonido ~2 s y despues la
 * desmonta, vuelve a su inicio y pone usbmode otra vez en almacenamiento. Si cambia con el
 * controlador USB desvinculado ("desenchufado" para el reproductor) y se vincula 3 s despues, la
 * tarjeta de sonido se queda (el PC la ve como "R3II_2025"). Ademas, con ADB por USB el gadget
 * mezclaba ADB y audio y el PC no lo configuraba: el ADB sale del gadget mientras dura el modo
 * DAC y vuelve al apagarlo. Todo en un hilo (esperas de segundos). */
#define DA_GADGET "/sys/kernel/config/usb_gadget/android0"
static int da_adb_usb(void)
{
    char b[16] = ""; FILE *f = fopen("/data/.hibymod_adbmode", "r");
    if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
    return !strncmp(b, "usb", 3);
}
static void da_sh(const char *cmd)
{
    char *argv[] = { "/bin/sh", "-c", (char *)cmd, 0 }; pid_t pid;
    if (!posix_spawn(&pid, argv[0], 0, 0, argv, environ)) waitpid(pid, 0, 0);
}
static void da_udc_bind(int on)
{
    if (!on) { int f = open(DA_GADGET "/UDC", O_WRONLY); if (f >= 0) { if (write(f, "\n", 1) != 1) {} close(f); } return; }
    char cur[64] = ""; int f = open(DA_GADGET "/UDC", O_RDONLY);
    if (f >= 0) { int n = (int)read(f, cur, sizeof cur - 1); if (n > 0) cur[n] = 0; close(f); }
    if ((unsigned char)cur[0] > ' ') return;                     /* ya vinculado */
    char u[64] = ""; DIR *d = opendir("/sys/class/udc"); struct dirent *e;
    while (d && (e = readdir(d))) if (e->d_name[0] != '.') { snprintf(u, sizeof u, "%s", e->d_name); break; }
    if (d) closedir(d);
    if (u[0] && (f = open(DA_GADGET "/UDC", O_WRONLY)) >= 0) { if (write(f, u, strlen(u)) < 0) {} close(f); }
}
static void *da_usb_th(void *a)
{
    int to = (int)(intptr_t)a;
    if (to == 0) {                                               /* a DAC */
        if (da_adb_usb()) da_sh("killall adbd; sleep 1; killall -9 adbd 2>/dev/null");   /* sin adbd, hibyguard no revincula */
        da_udc_bind(0);
        if (da_adb_usb()) da_sh("rm -f " DA_GADGET "/configs/c.1/ffs.adb; umount /dev/usb-ffs/adb 2>/dev/null; rmdir " DA_GADGET "/functions/ffs.adb 2>/dev/null");
        msleep(4000);                                            /* el reproductor ve el USB desconectado */
        ps_v[PS_USB] = 0; ps_apply_f(PS_USB, HS_FORCE);
        msleep(3000);
        da_udc_bind(1);
    } else {                                                     /* a almacenamiento (se mantiene sin mas) */
        ps_v[PS_USB] = 1; ps_apply_f(PS_USB, HS_FORCE);
        if (da_adb_usb()) { msleep(6000); da_sh("/usr/bin/hibymod_adb.sh usb >/dev/null 2>&1"); }
    }
    lg("dac: modo USB %s aplicado", to ? "almacenamiento" : "DAC");
    return 0;
}
static void da_power_toggle(void)
{
    if (ps_api < 0) { toast(tr("No disponible")); return; }
    if (DI.busy) return;
    int to = DI.on ? 1 : 0;                                      /* encendido: pasa a almacenamiento */
    /* con el cable puesto el cambio corta la conexion USB (el ordenador pierde el disco o la tarjeta
     * de sonido): como en Ajustes > USB, se pregunta */
    if (DI.usb && !ss_alert(tr("¿Cambiar el modo USB?"), tr("USB_CONFIRM"), tr("Cambiar"), 0)) return;
    if (DI.usb) {                                                /* con el cable: la secuencia de arriba */
        pthread_t th;
        if (pthread_create(&th, 0, da_usb_th, (void *)(intptr_t)to)) da_usb_th((void *)(intptr_t)to); else pthread_detach(th);
        da_busy_until = now_ms() + (to ? 3000 : 8500);
    } else {
        ps_v[PS_USB] = to; ps_apply_f(PS_USB, HS_FORCE);
        da_busy_until = now_ms() + 2500;                         /* el USB se reconfigura */
    }
    lg("dac: modo USB -> %s", to ? "almacenamiento" : "DAC");
}
/* que parte se toco: 1 interruptor, 2 ganancia, 3 filtro, 0 nada */
static int da_hit(int x, int y)
{
    float dx = x - 160.f, dy = y - (DA_CTL_Y - 2.f);
    if (dx * dx + dy * dy < (DA_PWR_R + 10) * (DA_PWR_R + 10)) return 1;
    for (int k = 0; k < 2; k++) {
        dx = x - (k ? DA_KNOB_X1 : DA_KNOB_X0); dy = y - DA_CTL_Y;
        if (dx * dx + dy * dy < (DA_KNOB_R + 14) * (DA_KNOB_R + 14) || (fabsf(dx) < 52 && y > DA_CTL_Y && y < DA_CTL_Y + 62)) return 2 + k;
    }
    return 0;
}
static void da_restore(int y0, int y1) { if (y1 > y0) memcpy(fr0 + y0 * W, da_lit + y0 * W, (size_t)(y1 - y0) * W * 2); }
static void da_full_frame(uint16_t *d)
{
    memcpy(d, da_lit, HM_FRAME_BYTES);
    fr1_copy(d, 0, HM_SB_H);
    da_draw_dynamic(d, &DI);
    draw_toast(d);
}
static void dac_app_at(int ix, int iy)
{
    double t_open = now_ms();
    int self = app_by_id("dac");
    ps_start(); ps_load_ini(); ps_list_t = 0; ps_refresh(); audio_sync();
    da_lit = malloc(HM_FRAME_BYTES); da_cold = malloc((size_t)(DA_L1 - DA_L0) * W * 2);
    if (!da_lit || !da_cold) { free(da_lit); free(da_cold); da_lit = da_cold = 0; toast(tr("No se pudo abrir")); drain_until_up(); launcher_present(); return; }
    if (!da_light) da_light = calloc((size_t)(DA_L1 - DA_L0), W);
    memset(&DI, 0, sizeof DI); da_poll(&DI, 1); da_settle(&DI);
    da_build_cold(); da_compose(DA.wt, DA.wl);
    da_full_frame(img_app); have_under = 0;                      /* el primer fotograma, para el zoom */
    render_launcher(img_base, now_ms());
    app_zoom_open(img_base, img_app, ix, iy);                    /* zoom desde el icono */
    da_full_frame(fr0); present();
    lg("dac: abierta en %.0f ms (%s, usb %d, ordenador %d)", now_ms() - t_open, DI.on ? "DAC" : "apagado", DI.usb, DI.host);
    int gone = 0, tdown = 0, ttgt = 0, tsx = 0, tsy = 0;
    const char *lpill = 0, *lhelp = 0; int ldot = -1, lsig = -1; double ltu = -1;
    double tl = now_ms(), tbar = now_ms(), rmax = 0, rsum = 0; int rn = 0, lbl = 1;
    for (;;) {
        double tn = now_ms(); float dt = (float)((tn - tl) / 1000.0); tl = tn; if (dt > .1f) dt = .1f;
        ps_tick();
        if (da_filt_res) { if (da_filt_res < 0) toast(tr("No se pudo aplicar el filtro")); da_filt_res = 0; }
        da_poll(&DI, 0);
        int mv = da_step(&DI, dt);
        int y0 = H, y1 = 0;
#define DA_DIRTY(a, b) do { if ((a) < y0) y0 = (a); if ((b) > y1) y1 = (b); } while (0)
        double tr0 = now_ms();
        const char *pill, *help; int dot; da_status(&DI, &pill, &dot, &help);
        int tv = now_ms() < toast_until; double tu = tv ? toast_until : 0;
        if (mv & DA_M_WARM) {                                    /* calor: todo de nuevo */
            da_compose(DA.wt, DA.wl); da_full_frame(fr0); DA_DIRTY(HM_SB_H, H);
        } else {
            if (pill != lpill || help != lhelp || dot != ldot || tu != ltu) {
                da_restore(DA_HEAD_Y0, DA_HEAD_Y1); da_draw_head(fr0, &DI); draw_toast(fr0); DA_DIRTY(DA_HEAD_Y0, DA_HEAD_Y1);
            }
            if (mv & DA_M_NX) { da_restore(DA_NX_Y, DA_NX_Y + DA_NX_H); da_draw_nixies(fr0, &DI, DA.wt); DA_DIRTY(DA_NX_Y, DA_NX_Y + DA_NX_H); }
            if (mv & DA_M_VU) {
                da_restore(DA_VU_Y, DA_VU_Y + DA_VU_H);
                da_vu_needle(fr0, 0, DA.nl, DA.pk_l, DA.wl); da_vu_needle(fr0, 1, DA.nr, DA.pk_r, DA.wl);
                DA_DIRTY(DA_VU_Y, DA_VU_Y + DA_VU_H);
            }
            int sig = DI.gain | DI.lineout << 1 | DI.on << 2 | DA.press << 3 | DI.filt << 6 | DI.nfilt << 10;
            if ((mv & DA_M_KNOB) || sig != lsig) { da_restore(DA_CTL_Y0, H); da_draw_controls(fr0, &DI, DA.wt); DA_DIRTY(DA_CTL_Y0, H); }
        }
        lsig = DI.gain | DI.lineout << 1 | DI.on << 2 | DA.press << 3 | DI.filt << 6 | DI.nfilt << 10;
        lpill = pill; lhelp = help; ldot = dot; ltu = tu;
        if (now_ms() - tbar > 1000) { tbar = now_ms(); fr1_copy(fr0, 0, HM_SB_H); DA_DIRTY(0, HM_SB_H); }   /* hora, bateria */
        if (da_bl && !lbl) DA_DIRTY(0, H);                       /* pantalla de nuevo encendida: todo (con ella apagada no se presenta) */
        lbl = da_bl;
        if (y1 > y0) {
            double rd = now_ms() - tr0; rsum += rd; rn++; if (rd > rmax) rmax = rd;
            if (da_bl) present_rows(y0, y1);
        }
        /* tactil */
        struct pkt p;
        int anim = mv != 0 || tdown;
        int got = read_pkt(&p, anim && da_bl ? 1 : da_bl ? 120 : 600);
        if (got && p.down && p.n && !tdown) {
            int sx = p.x, sy = p.y;
            if (sy >= YB(456)) {                                     /* desde abajo: inicio */
                int up = 0; double tw = now_ms();
                while (cur_down && !up && now_ms() - tw < 400) { read_pkt(&p, 20); if (sy - cur_y > 12) up = 1; }
                if (up) { da_full_frame(fr0); if (own_home_gesture(sx, sy, self)) { gone = 1; break; } da_full_frame(fr0); present(); continue; }
                while (cur_down && read_pkt(&p, 1000)) {}
                continue;
            }
            if (back_zone(sx, sy)) {                             /* desde un borde: atras = salir */
                da_full_frame(fr0);
                int bk = app_back_gesture(sx, sy);
                if (bk > 0) break;
                if (bk < 0) { da_full_frame(fr0); present(); continue; }
                if (!cur_down) { sx = cur_x; sy = cur_y; }
            }
            tdown = 1; tsx = sx; tsy = sy; ttgt = da_hit(sx, sy);
            DA.press = ttgt;
        }
        if (tdown) {
            if (abs(cur_x - tsx) > 14 || abs(cur_y - tsy) > 14) DA.press = da_hit(cur_x, cur_y) == ttgt ? ttgt : 0;
            if (!cur_down) {
                int act = DA.press && ttgt && !touch_cut; tdown = 0; DA.press = 0;
                if (act) {
                    if (ttgt == 1) { da_power_toggle(); da_full_frame(fr0); present(); }
                    else if (ttgt == 2) da_gain_toggle();
                    else if (ttgt == 3) da_filter_next();
                }
            }
        }
    }
    lg("dac: pintado medio %.1f ms, maximo %.1f ms (%d fotogramas)", rn ? rsum / rn : 0, rmax, rn);
    st->vu_req_ms = np_ms() - 10000;                             /* la libreria deja de medir */
    if (!gone) {                                                 /* salir: encoger hacia el icono */
        da_full_frame(img_app);
        render_launcher(img_base, now_ms());
        app_zoom_close(img_base, img_app, ix, iy);
    }
    free(da_light); da_light = 0; free(da_nxg); da_nxg = 0; free(da_lit); free(da_cold); da_lit = da_cold = 0;
    have_under = 0;
    drain_until_up();
    launcher_present();
}
static void dac_app(void) { dac_app_at((W - L.icon) / 2, (H - L.icon) / 2); }
#endif
