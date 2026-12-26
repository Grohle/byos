/* glass.inc.c - "Liquid Glass": panes of clear glass for the Control Centre, the notices, the menus
 * and the lock screen. A pane shows the (already blurred) picture behind it and does what glass does:
 *   - near the edge the picture bends: it is read from further inside, as through a thick bevel;
 *   - the edge catches the light: a fine line, brightest up and to the left, answered below right;
 *   - a light veil, a little stronger at the top, and an optional tint.
 * Only the edge band costs something; the middle of the pane is a plain blend, two pixels at a time.
 * Included after launcher.inc.c. */

/* ---- two RGB565 pixels at a time (the masks leave room above every channel for a product by 0..32) */
typedef uint32_t __attribute__((may_alias)) px2;
#define PX_A 0x07E0F81Fu                 /* g of the upper pixel, r and b of the lower one */
#define PX_B 0x07C0F83Fu                 /* r and b of the upper, g of the lower, moved down 5 bits */
#ifndef PX_HA
#define PX_HA 0x02008010u                /* half a level of each channel in them (hibyshell.c, dim565) */
#define PX_HB 0x04008010u
#endif
static inline uint32_t mix2(uint32_t a, uint32_t b, uint32_t k)
{
    uint32_t n = 32 - k;
    return (((a & PX_A) * n + (b & PX_A) * k + PX_HA) >> 5 & PX_A) | (((a >> 5 & PX_B) * n + (b >> 5 & PX_B) * k + PX_HB) & 0xF81F07E0u);      /* (rounded: greys stay grey) */
}
/* d = a and b mixed, k of 32 of b (d may be a or b) */
static void mix_row(uint16_t *d, const uint16_t *a, const uint16_t *b, int n, int k)
{
    if (k <= 0) { if (d != a) memcpy(d, a, (size_t)n * 2); return; }
    if (k >= 32) { if (d != b) memcpy(d, b, (size_t)n * 2); return; }
    int i = 0;
    if (!(((uintptr_t)d | (uintptr_t)a | (uintptr_t)b) & 3))
        for (; i + 1 < n; i += 2) *(px2 *)(void *)(d + i) = mix2(*(const px2 *)(const void *)(a + i), *(const px2 *)(const void *)(b + i), (uint32_t)k);
    for (; i < n; i++) d[i] = (uint16_t)mix2(a[i], b[i], (uint32_t)k);
}
/* d = a mixed with one colour, k of 32; k2: the amount for every other pair of pixels (a step between two
 * levels that the eye does not see: glass_pane's veil) */
static void tint_row2(uint16_t *d, const uint16_t *a, uint16_t col, int n, int k, int k2)
{
    if (k <= 0 && k2 <= 0) { if (d != a) memcpy(d, a, (size_t)n * 2); return; }
    uint32_t c = (uint32_t)col << 16 | col, A = c & PX_A, B = c >> 5 & PX_B;
    uint32_t ca = A * (uint32_t)k + PX_HA, cb = B * (uint32_t)k + PX_HB, m = 32 - (uint32_t)k, da = A * (uint32_t)k2 + PX_HA, db = B * (uint32_t)k2 + PX_HB, l = 32 - (uint32_t)k2;
    #define TINT2(p, ca, cb, m) ((((p) & PX_A) * m + ca) >> 5 & PX_A) | ((((p) >> 5 & PX_B) * m + cb) & 0xF81F07E0u)
    int i = 0;
    if (((uintptr_t)d & 2) == ((uintptr_t)a & 2)) {
        if ((uintptr_t)d & 2 && n > 0) { uint32_t p = a[0]; d[0] = (uint16_t)(TINT2(p, ca, cb, m)); i = 1; }
        for (; i + 3 < n; i += 4) {
            uint32_t p = *(const px2 *)(const void *)(a + i), q = *(const px2 *)(const void *)(a + i + 2);
            *(px2 *)(void *)(d + i) = TINT2(p, ca, cb, m); *(px2 *)(void *)(d + i + 2) = TINT2(q, da, db, l);
        }
    }
    for (; i < n; i++) { uint32_t p = a[i]; d[i] = (uint16_t)(TINT2(p, ca, cb, m)); }
    #undef TINT2
}
static void tint_row(uint16_t *d, const uint16_t *a, uint16_t col, int n, int k) { tint_row2(d, a, col, n, k, k); }

/* ---- the pane */
struct glass {
    uint8_t top, bot;                    /* veil of white at the top and at the bottom, of 32 */
    uint8_t rim;                         /* the lit edge, of 255 */
    uint8_t band, bend;                  /* px: width of the bevel, and how far inside it reads at the very edge */
    uint8_t tk; uint16_t tint;           /* tint, tk of 32 */
};
#define GL_LX (-0.50f)                   /* where the light comes from */
#define GL_LY (-0.866f)
/* how much light an edge whose outward normal is n gets, 0..1 */
static float gl_light(float nx, float ny)
{
    float f = nx * GL_LX + ny * GL_LY;
    return f > 0 ? .22f + .78f * f : .22f + .50f * f * f;
}
static inline uint16_t gl_lit(uint16_t c, int l)      /* towards white, l of 255 */
{
    int r = c >> 11, g = (c >> 5) & 63, b = c & 31;
    return (uint16_t)((r + ((31 - r) * l >> 8)) << 11 | (g + ((63 - g) * l >> 8)) << 5 | (b + ((31 - b) * l >> 8)));
}
/* light of the edge at a depth (px from the edge): the line, and a faint glow under it */
static inline float gl_line(float depth, float band)
{
    float l = 1.75f - depth; if (l < 0) l = 0; if (l > 1) l = 1;
    float g = depth < band ? (1 - depth / band) : 0;
    return l + .16f * g * g;
}
struct gl_ctx { uint16_t *d; const uint16_t *src; const struct glass *g; int y0, h, cy0, cy1; int alpha; };
/* veil at a pixel: from top to bot; the steps between two levels are spread over 4 rows and pairs of pixels */
static inline int gl_veil(const struct gl_ctx *c, int x, int y)
{
    static const uint8_t bay[4][2] = { { 0, 4 }, { 6, 2 }, { 1, 5 }, { 7, 3 } };
    return (c->g->top * 8 + (c->g->bot - c->g->top) * 8 * (y - c->y0) / (c->h > 1 ? c->h - 1 : 1) + bay[y & 3][x >> 1 & 1]) >> 3;
}
/* one pixel of the bevel: (nx, ny) outward normal, cov 0..255 */
static void gl_px(const struct gl_ctx *c, int x, int y, float nx, float ny, float depth, int cov)
{
    if (x < 0 || x >= W || y < c->cy0 || y >= c->cy1) return;
    const struct glass *g = c->g; float band = g->band, u = depth < band ? 1 - depth / band : 0, m = g->bend * u * u;
    int sx = x - (int)(nx * m), sy = y - (int)(ny * m);
    if (sx < 0) sx = 0; if (sx >= W) sx = W - 1; if (sy < 0) sy = 0; if (sy >= H) sy = H - 1;
    uint16_t p = c->src[sy * W + sx];
    int v = gl_veil(c, x, y); if (v) p = (uint16_t)mix2(p, 0xFFFF, (uint32_t)v);
    if (g->tk) p = (uint16_t)mix2(p, g->tint, g->tk);
    int l = (int)(gl_light(nx, ny) * gl_line(depth, band) * g->rim); if (l > 0) p = gl_lit(p, l > 255 ? 255 : l);
    if (c->alpha < 255) cov = cov * c->alpha / 255;
    uint16_t *q = c->d + y * W + x; *q = cov >= 250 ? p : mix565(p, *q, (unsigned)cov);
}
/* glass over the rectangle (x0, y0, w, h) with corners of radius r; src: the picture seen through it (full
 * screen); only the rows [cy0, cy1) are drawn; alpha of the whole pane */
static void glass_pane(uint16_t *d, const uint16_t *src, int x0, int y0, int w, int h, float r, const struct glass *g, int alpha, int cy0, int cy1)
{
    if (w < 4 || h < 4 || alpha <= 0) return;
    if (r > w / 2.f) r = w / 2.f; if (r > h / 2.f) r = h / 2.f; if (r < 1) r = 1;
    if (cy0 < 0) cy0 = 0; if (cy1 > H) cy1 = H;
    struct gl_ctx c = { d, src, g, y0, h, cy0, cy1, alpha };
    int rc = (int)ceilf(r), band = g->band, bh = h / 2 < band ? h / 2 : band, bw = w / 2 < band ? w / 2 : band;
    if (rc > (w + 1) / 2) rc = (w + 1) / 2; if (rc > (h + 1) / 2) rc = (h + 1) / 2;
    /* the four corners at once: the same geometry, mirrored */
    for (int cy = 0; cy < rc; cy++) for (int cx = 0; cx < rc; cx++) {
        float vx = r - (cx + .5f), vy = r - (cy + .5f), q = sqrtf(vx * vx + vy * vy), depth = r - q, cov = depth + .5f;
        if (cov <= 0) continue;
        int k = cov >= 1 ? 255 : (int)(cov * 255); if (depth < 0) depth = 0;
        float nx = q > .01f ? vx / q : 0, ny = q > .01f ? vy / q : 0;
        int xr = x0 + w - 1 - cx, yb = y0 + h - 1 - cy, xl = x0 + cx, yt = y0 + cy, two = xr != xl;
        gl_px(&c, xl, yt, -nx, -ny, depth, k); if (two) gl_px(&c, xr, yt, nx, -ny, depth, k);
        if (yb != yt) { gl_px(&c, xl, yb, -nx, ny, depth, k); if (two) gl_px(&c, xr, yb, nx, ny, depth, k); }
    }
    /* what is left: the edges between the corners and the middle, by rows */
    static uint16_t line[W + 2];
    for (int y = y0 < cy0 ? cy0 : y0; y < y0 + h && y < cy1; y++) {
        int i = y - y0, e = i < h - 1 - i ? i : h - 1 - i, up = i < h - 1 - i;
        int xa = x0, xb = x0 + w;
        if (e < rc) { xa += rc; xb -= rc; }
        if (e >= bh || e >= rc) {        /* the sides, column by column */
            if (e >= rc) for (int k = 0; k < bw; k++) { gl_px(&c, x0 + k, y, -1, 0, k + .5f, 255); gl_px(&c, x0 + w - 1 - k, y, 1, 0, k + .5f, 255); }
            if (e >= rc) { xa += bw; xb -= bw; }
        }
        if (xa < 0) xa = 0; if (xb > W) xb = W; if (xa >= xb) continue;
        int sy = y, l = 0;
        if (e < bh) {                    /* top and bottom bands: the same shift and light for the whole row */
            float dep = e + .5f, u = 1 - dep / band, m = g->bend * u * u; sy = up ? y + (int)m : y - (int)m;
            if (sy < 0) sy = 0; if (sy >= H) sy = H - 1;
            l = (int)(gl_light(0, up ? -1 : 1) * gl_line(dep, band) * g->rim);
        }
        uint16_t *q = alpha >= 255 ? d + y * W + xa : line + (xa & 1); int n = xb - xa;
        { int x1 = (xa + 1) & ~1; tint_row2(q, src + sy * W + xa, 0xFFFF, n, gl_veil(&c, x1, y), gl_veil(&c, x1 + 2, y)); }
        if (g->tk) tint_row(q, q, g->tint, n, g->tk);
        if (l > 0) for (int k = 0; k < n; k++) q[k] = gl_lit(q[k], l > 255 ? 255 : l);
        if (alpha < 255) { uint16_t *o = d + y * W + xa; mix_row(o, o, q, n, alpha * 32 / 255); }
    }
}
/* soft shadow around a pane (before drawing it): dark of 32 at the edge, gone `reach` px away, a little lower than
 * the pane. By table: with the pixel centres at half a pixel, i*i + i + j*j + j is the square of the distance to
 * the corner's centre (less one half), so a root is worked out once per value and not per pixel. */
#define SH_R 72                          /* the largest radius + reach */
static void glass_shadow(uint16_t *d, int x0, int y0, int w, int h, float rf, int reach, int dark, int cy0, int cy1)
{
    static struct { int r, reach, dark; uint8_t k[SH_R * SH_R + SH_R]; } tb[3]; static int nx;
    if (rf > w / 2.f) rf = w / 2.f; if (rf > h / 2.f) rf = h / 2.f;
    int r = (int)(rf + .5f), m = r + reach; if (m > SH_R) { reach -= m - SH_R; m = SH_R; } if (reach < 1 || dark < 1) return;
    int t = -1; for (int i = 0; i < 3; i++) if (tb[i].r == r && tb[i].reach == reach && tb[i].dark == dark) t = i;
    if (t < 0) {
        t = nx; nx = (nx + 1) % 3; tb[t].r = r; tb[t].reach = reach; tb[t].dark = dark;
        for (int q = 0; q < SH_R * SH_R + SH_R; q++) {
            float dd = sqrtf(q + .5f) - r, u = 1 - (dd < 0 ? 0 : dd) / reach;
            tb[t].k[q] = (uint8_t)(dd < -2 || u <= 0 ? 0 : (int)(dark * u * u + .5f));
        }
    }
    const uint8_t *k = tb[t].k; int lim = SH_R * SH_R + SH_R;
    y0 += reach / 4;
    int ax = x0 + r, bx = x0 + w - r - 1, ay = y0 + r, by = y0 + h - r - 1;      /* the corners' centres: between ax-1 and ax, bx and bx+1 */
    if (cy0 < 0) cy0 = 0; if (cy1 > H) cy1 = H;
    for (int y = y0 - reach < cy0 ? cy0 : y0 - reach; y < y0 + h + reach && y < cy1; y++) {
        uint16_t *row = d + y * W; int j = y < ay ? ay - 1 - y : y > by ? y - by - 1 : -1, jj = j < 0 ? 0 : j * j + j;
        int xa = ax - m, xb = bx + m;
        for (int x = xa < 0 ? 0 : xa; x < ax && x < W; x++) { int i = ax - 1 - x, q = i * i + i + jj, v = q < lim ? k[q] : 0; if (v) row[x] = dim565(row[x], 32 - v); }
        if (j >= r - 2) {                /* above and below, between the corners: one value */
            int v = jj < lim ? k[jj] : 0, a = ax < 0 ? 0 : ax, b = bx + 1 > W ? W : bx + 1;
            if (v && b > a) tint_row(row + a, row + a, 0, b - a, v);
        }
        for (int x = bx + 1 < 0 ? 0 : bx + 1; x <= xb && x < W; x++) { int i = x - bx - 1, q = i * i + i + jj, v = q < lim ? k[q] : 0; if (v) row[x] = dim565(row[x], 32 - v); }
    }
}

/* ---- the picture behind: src shrunk to 8x8 blocks, smoothed and enlarged again (what the glass blurs).
 * light: 0..256 how much of the picture's light is kept; sat: how much of its colour (256 all of it, 300 more vivid).
 * Rows [y0, y1).
 * vt, vb (glass_blur_v): a veil of white already mixed in, of 256, from the first row to the last: the colour is
 * rounded to RGB565 once instead of twice, so a pane that stays on the screen (the dock) shows no grain. */
static void glass_blur_v(const uint16_t *src, uint16_t *dst, int light, int sat, int y0, int y1, int vt, int vb)
{
    static int16_t acc[2][CB_ROWS][41][3];
    int ba = y0 / 8 - 4, bb = (y1 + 7) / 8 + 4; if (ba < 0) ba = 0; if (bb > CB_N) bb = CB_N;
    for (int by = ba; by < bb; by++) for (int bx = 0; bx < 40; bx++) {
        int r = 0, g = 0, b = 0;
        for (int y = 0; y < 8; y += 2) { const uint16_t *s = src + (by * 8 + y) * W + bx * 8; for (int x = 0; x < 8; x += 2) { uint16_t q = s[x]; r += q >> 11; g += (q >> 5) & 63; b += q & 31; } }
        r = r * 2105 >> 8; g = g * 1036 >> 8; b = b * 2105 >> 8;         /* 0..4080 (12 bits: no steps in the dark) */
        const int l = (77 * r + 151 * g + 28 * b) >> 8, o = 256 - sat, c[3] = { r, g, b };
        for (int k = 0; k < 3; k++) { int v = (c[k] * sat + l * o) >> 8; acc[0][by][bx][k] = (int16_t)((v < 0 ? 0 : v > 4080 ? 4080 : v) * light >> 8); }
    }
    /* 1-2-1 across and down, four times: round and soft, nothing left of the 8x8 squares */
    for (int pass = 0; pass < 4; pass++) {
        for (int by = ba; by < bb; by++) for (int bx = 0; bx < 40; bx++) { const int16_t (*r)[3] = (const int16_t (*)[3])acc[0][by]; int a = bx ? bx - 1 : 0, z = bx < 39 ? bx + 1 : 39;
            for (int k = 0; k < 3; k++) acc[1][by][bx][k] = (int16_t)((r[a][k] + 2 * r[bx][k] + r[z][k] + 2) >> 2); }
        for (int by = ba; by < bb; by++) { int a = by > ba ? by - 1 : ba, z = by < bb - 1 ? by + 1 : bb - 1;
            for (int bx = 0; bx < 40; bx++) for (int k = 0; k < 3; k++) acc[0][by][bx][k] = (int16_t)((acc[1][a][bx][k] + 2 * acc[1][by][bx][k] + acc[1][z][bx][k] + 2) >> 2); }
    }
    for (int by = ba; by < bb; by++) for (int k = 0; k < 3; k++) acc[0][by][40][k] = acc[0][by][39][k];
    for (int by = bb; by < CB_ROWS; by++) memcpy(acc[0][by], acc[0][bb - 1], sizeof acc[0][0]);
    /* enlarge: each column of the row's two blocks first (41 points), then along the row with steps */
    static const uint8_t dith[2][4] = { { 1, 9, 3, 11 }, { 13, 5, 15, 7 } };      /* breaks up the bands of RGB565 */
    for (int y = y0; y < y1; y++) {
        int f = (y * 2 + 1) * 16 - 128; if (f < 0) f = 0; int b0 = f >> 8, wy = f & 255; int col[41][3];
        for (int i = 0; i < 41; i++) for (int k = 0; k < 3; k++) col[i][k] = acc[0][b0][i][k] * (256 - wy) + acc[0][b0 + 1][i][k] * wy;   /* 12.8 */
        if (vt | vb) { int v = vt + (vb - vt) * (y - y0) / (y1 - y0 > 1 ? y1 - y0 - 1 : 1); for (int i = 0; i < 41; i++) for (int k = 0; k < 3; k++) col[i][k] += ((4080 * 256 - col[i][k]) >> 8) * v; }
        uint16_t *o = dst + y * W; int x = 0;
        for (; x < 4; x++) o[x] = (uint16_t)((col[0][0] >> 15) << 11 | (col[0][1] >> 14) << 5 | (col[0][2] >> 15));
        for (int i = 0; i < 40 && x < W; i++) {
            int r = col[i][0], g = col[i][1], b = col[i][2], dr = (col[i + 1][0] - r) >> 3, dg = (col[i + 1][1] - g) >> 3, db = (col[i + 1][2] - b) >> 3;
            r += dr >> 1; g += dg >> 1; b += db >> 1;
            for (int j = 0; j < 8 && x < W; j++, x++, r += dr, g += dg, b += db) {
                int t = dith[y & 1][x & 3] << 11, R = (r + t) >> 15, G = (g + (t >> 1)) >> 14, B = (b + t) >> 15;
                o[x] = (uint16_t)((R > 31 ? 31 : R) << 11 | (G > 63 ? 63 : G) << 5 | (B > 31 ? 31 : B));
            }
        }
    }
}

static void glass_blur(const uint16_t *src, uint16_t *dst, int light, int sat, int y0, int y1) { glass_blur_v(src, dst, light, sat, y0, y1, 0, 0); }

/* ---- a layer: the rounded rectangle (sx, sy, w, h, corner r) of the full-screen picture src, drawn with its
 * centre at (cx, cy) and kx, ky times its size. alpha 0..255; lit: towards white, of 32. Rows [cy0, cy1) only.
 * Smooth in place and size (bilinear), with clean edges; at its own size it is a plain copy. */
#define PX_X(p) ((((uint32_t)(p) << 16) | (p)) & PX_A)
static int layer_top;                    /* the picture's first rows (above this one) are a status bar: this row is seen there instead (window.inc.c)... */
static const uint16_t *layer_bar;        /* ...and over it these ones, layer_bark of 32 gone (0: not at all) */
static int layer_bark;
static int layer_pitch = W;              /* pixels from one of its rows to the next (even) */
/* A row between the rows a and b of a picture (wy: quarters of the way to b), twice as fine: out[2i] is pixel i and
 * out[2i + 1] is half way to the next one. Only averages of two pairs of pixels at a time, no products: on the
 * player it costs a third of the true bilinear blend and at these sizes looks the same. */
#define AVG_DN(a, b) ((((a) ^ (b)) >> 1 & 0x7BEF7BEFu) + ((a) & (b)))
#define AVG_UP(a, b) (((a) | (b)) - (((a) ^ (b)) >> 1 & 0x7BEF7BEFu))
static void fine_row(uint32_t *out, const px2 *a, const px2 *b, int wy, int n)
{
    #define FINE(V) do { uint32_t m; { int j = 0; m = V; } \
        for (int j = 1; j < n; j++, out += 2) { uint32_t x = V, h = m >> 16 | x << 16; h = AVG_UP(m, h); out[0] = (m & 0xFFFF) | h << 16; out[1] = m >> 16 | (h & 0xFFFF0000u); m = x; } \
        { uint32_t x = (m >> 16) * 0x10001u, h = AVG_UP(m, x); out[0] = (m & 0xFFFF) | h << 16; out[1] = x; } } while (0)
    if (wy == 0) FINE(a[j]);
    else if (wy == 2) FINE(AVG_DN(a[j], b[j]));
    else { if (wy == 3) { const px2 *t = a; a = b; b = t; } FINE((AVG_DN(a[j], AVG_DN(a[j], b[j])))); }
    #undef FINE
}
static void layer_blit(uint16_t *d, const uint16_t *src, int sx, int sy, int w, int h, float r, float cx, float cy, float kx, float ky,
                       int alpha, int lit, int cy0, int cy1)
{
    float hw = w * kx / 2, hh = h * ky / 2, rx = r * kx, ry = r * ky;
    if (alpha <= 2 || hw < 1 || hh < 1) return;
    if (rx > hw) rx = hw; if (ry > hh) ry = hh;
    if (cy0 < 0) cy0 = 0; if (cy1 > H) cy1 = H;
    int one = kx > .9985f && kx < 1.0015f && ky > .9985f && ky < 1.0015f;
    int left = 0, top = 0;
    if (one) { left = (int)floorf(cx - w / 2.f + .5f); top = (int)floorf(cy - h / 2.f + .5f); hw = w / 2.f; hh = h / 2.f; cx = left + hw; cy = top + hh; }
    int ya = (int)floorf(cy - hh), yb = (int)ceilf(cy + hh); if (ya < cy0) ya = cy0; if (yb > cy1) yb = cy1;
    static uint16_t ln[W + 2] __attribute__((aligned(4))); static uint32_t fine[W + 4]; int du = (int)(65536 / kx), odd = sx & 1, fine_y = -1, fine_wy = -1;
    if (lit > 32) lit = 32;
    for (int y = ya; y < yb; y++) {
        /* how far in the edge is, at four heights inside the row */
        float in[4], lo = 1e9f, hi = -1e9f; int nk = 0;
        for (int k = 0; k < 4; k++) {
            float dy = fabsf(y + (k * 2 + 1) / 8.f - cy); if (dy >= hh) continue;
            float e = 0, t = dy - (hh - ry); if (t > 0) { t /= ry; e = rx * (1 - sqrtf(1 - t * t)); }
            in[nk++] = e; if (e < lo) lo = e; if (e > hi) hi = e;
        }
        if (!nk) continue;
        int xa = (int)floorf(cx - hw + lo), xb = (int)ceilf(cx + hw - lo);          /* touched */
        int fa = (int)ceilf(cx - hw + hi - .001f), fb = (int)floorf(cx + hw - hi + .001f);   /* full */
        if (nk < 4 || fb < fa) fa = fb = xb;
        int ca = xa < 0 ? 0 : xa, cb = xb > W ? W : xb; if (ca >= cb) continue;
        /* the row of the picture */
        const uint16_t *p;
        if (one) { int v = sy + y - top; p = src + (v < layer_top ? layer_top : v) * layer_pitch + sx - left; }
        else {
            float v = (y + .5f - cy) / ky + h / 2.f - .5f; if (v < 0) v = 0; if (v > h - 1) v = (float)(h - 1);
            int v4 = (int)(v * 4 + .5f), v0 = v4 >> 2, wy = v4 & 3, bar = -1; if (sy + v0 < layer_top) { if (layer_bar && layer_bark < 32) bar = v0 * 4 + wy; v0 = layer_top - sy; wy = 0; }
            if (v0 > h - 1) v0 = h - 1; if (v0 == h - 1) wy = 0;
            /* the pairs of pixels of this row that are needed, from an even column */
            const uint16_t *a = src + (sy + v0) * layer_pitch + sx - odd;
            if (sy + v0 != fine_y || wy != fine_wy) { fine_row(fine, (const px2 *)(const void *)a, (const px2 *)(const void *)(a + layer_pitch), wy, (w + odd + 1) / 2); fine_y = sy + v0; fine_wy = wy; }
            if (bar >= 0) {
                static uint32_t fb[W + 4]; int n = (w + odd + 1) / 2; const uint16_t *q = layer_bar + (sy + (bar >> 2)) * W + sx - odd;
                fine_row(fb, (const px2 *)(const void *)q, (const px2 *)(const void *)(q + W), bar & 3, n);
                mix_row((uint16_t *)(void *)fine, (uint16_t *)(void *)fb, (uint16_t *)(void *)fine, n * 4, layer_bark); fine_y = -1;
            }
            const uint16_t *f = (const uint16_t *)(const void *)fine;
            int u = (int)(((ca + .5f - cx) / kx + w / 2.f - .5f + odd) * 65536) + 0x4000, u0 = odd << 16, u1 = ((w + odd - 1) << 16) + 0x7FFF, x = ca;
            for (; x < cb && u < u0; x++, u += du) ln[x] = f[odd * 2];
            int e = u > u1 ? x : x + (u1 - u) / du + 1; if (e > cb) e = cb;
            if (x & 1 && x < e) { ln[x++] = f[u >> 15]; u += du; }
            for (; x + 1 < e; x += 2) { uint32_t p0 = f[u >> 15]; u += du; uint32_t p1 = f[u >> 15]; u += du; *(px2 *)(void *)(ln + x) = p0 | p1 << 16; }
            for (; x < e; x++, u += du) ln[x] = f[u >> 15];
            for (; x < cb; x++) ln[x] = f[(w + odd - 1) * 2];
            p = ln;
        }
        if (lit > 0) { tint_row(ln + ca, p + ca, 0xFFFF, cb - ca, lit); p = ln; }
        uint16_t *o = d + y * W;
        int ma = fa < ca ? ca : fa > cb ? cb : fa, mb = fb > cb ? cb : fb < ma ? ma : fb;
        for (int x = ca; x < cb; x++) {
            if (x == ma && mb > ma) { mix_row(o + ma, o + ma, p + ma, mb - ma, (alpha * 32 + 127) / 255); x = mb - 1; continue; }
            float c = 0;
            for (int k = 0; k < nk; k++) { float l = cx - hw + in[k], q = 2 * cx - l; if (l < x) l = x; if (q > x + 1) q = x + 1; if (q > l) c += q - l; }
            int k = (int)(c * alpha / 4); if (k > 2) o[x] = k >= 250 ? p[x] : mix565(p[x], o[x], (unsigned)k);
        }
    }
}
