/* lockclock.inc.c - the clock of the lock screen: figures that stretch.
 * They are not a font. Each one is a line drawn with a pen (straight pieces and arcs), so when the clock is made taller
 * only the straight parts grow: the pen stays as thick and the curves as round (the clock of iOS 26). For every pixel it
 * is known how far it is from the middle of the line, and that gives clean edges at any size, the bevel of the glass, its
 * light and the shadow, with no pictures kept in memory.
 *   ck_layout()  the places of the figures of a text ("9:41") for a style, a height and a weight
 *   ck_draw()    draws it: glass (src: the blurred picture seen through it) or one colour
 * Included after glass.inc.c. */
enum { CK_CLASSIC, CK_ROUND, CK_NARROW, CK_WIDE, CK_SQUARE, CK_OUTLINE, CK_SEGMENTS, CK_DOTS, CK_N };
#define CK_MAXW 132                      /* one figure and its shadow */
#define CK_MAXH 300
#define CK_SH 6                          /* px that the shadow reaches */

/* ---- the figure being made */
struct ck_seg { float x0, y0, x1, y1; int cut; };      /* cut: 1 + the cut that ends it, 0 none */
struct ck_op { float x, y, ax, ay, bx, by; };            /* a corner (the unit vectors to both lines) or a cut (a: outwards) */
static struct ck_seg ck_s[128]; static int ck_ns;
static struct ck_op ck_c[6], ck_k[6]; static int ck_nc, ck_nk;
static float ck_px, ck_py;                            /* the pen */
static void ck_to(float x, float y)
{
    if (ck_ns < 128 && (x != ck_px || y != ck_py)) ck_s[ck_ns++] = (struct ck_seg){ ck_px, ck_py, x, y, 0 };
    ck_px = x; ck_py = y;
}
static void ck_at(float x, float y) { ck_px = x; ck_py = y; }
/* an arc of the ellipse with centre (cx, cy), from the angle a to b (degrees, 0 to the right, 90 up); the first point is reached with a line */
static void ck_arc(float cx, float cy, float rx, float ry, float a, float b, int start)
{
    int n = (int)(fabsf(b - a) / 90 * (rx + ry > 44 ? 11 : rx + ry > 24 ? 8 : rx + ry > 12 ? 6 : 3) + .99f); if (n < 1) n = 1;
    for (int i = 0; i <= n; i++) {
        float t = (a + (b - a) * i / n) * .017453293f, x = cx + rx * cosf(t), y = cy - ry * sinf(t);
        if (!i && start) ck_at(x, y); else ck_to(x, y);
    }
}
static void ck_curve(float x1, float y1, float x2, float y2, float x3, float y3)      /* a cubic from the pen */
{
    const float x0 = ck_px, y0 = ck_py; const int n = 14;
    for (int i = 1; i <= n; i++) { float t = (float)i / n, u = 1 - t, a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t; ck_to(a * x0 + b * x1 + c * x2 + d * x3, a * y0 + b * y1 + c * y2 + d * y3); }
}
static void ck_unit(float *x, float *y) { float l = sqrtf(*x * *x + *y * *y); if (l > 0) { *x /= l; *y /= l; } }
static void ck_corner(float x, float y, float tx, float ty, float ux, float uy)        /* sharp, where the lines to (tx, ty) and (ux, uy) meet */
{
    if (ck_nc >= 6) return;
    struct ck_op o = { x, y, tx - x, ty - y, ux - x, uy - y }; ck_unit(&o.ax, &o.ay); ck_unit(&o.bx, &o.by); ck_c[ck_nc++] = o;
}
/* the end of a line, cut square: at the pen (dir -1: the pieces before it) or where the piece i starts (dir 1). It only
 * takes from the pieces near that end, never from another line that passes by */
static float ck_t;
static void ck_cut(int i, int dir)
{
    if (ck_nk >= 6 || i < 0 || i >= ck_ns) return;
    const struct ck_seg *s = &ck_s[i]; struct ck_op o = { dir > 0 ? s->x0 : s->x1, dir > 0 ? s->y0 : s->y1, (s->x0 - s->x1) * dir, (s->y0 - s->y1) * dir, 0, 0 };
    ck_unit(&o.ax, &o.ay); ck_k[ck_nk++] = o;
    for (float l = 0; i >= 0 && i < ck_ns && l < ck_t / 2 + 1; i += dir) { ck_s[i].cut = ck_nk; float dx = ck_s[i].x1 - ck_s[i].x0, dy = ck_s[i].y1 - ck_s[i].y0; l += sqrtf(dx * dx + dy * dy); }
}
static void ck_cut_end(void) { ck_cut(ck_ns - 1, -1); }

/* the lines of a figure in a box of w x h with a pen of t: everything is inside the box */
static void ck_figure(int c, float w, float h, float t, int style)
{
    const float o = t / 2, C = w - t, D = h - t; const int cut = style != CK_ROUND;
    float rx = C / 2, ry = rx * 1.12f; if (style == CK_SQUARE) { rx = C * .24f + 2; ry = rx; } if (ry > D / 2) ry = D / 2;
    #define X(v) (o + (v))
    #define Y(v) (o + (v))
    ck_ns = ck_nc = ck_nk = 0; ck_t = t;
    const float term = style == CK_SQUARE ? 180 : 162; int s0;
    switch (c) {
    case '0':
        ck_arc(X(C - rx), Y(ry), rx, ry, 0, 90, 1); ck_arc(X(rx), Y(ry), rx, ry, 90, 180, 0); ck_arc(X(rx), Y(D - ry), rx, ry, 180, 270, 0); ck_arc(X(C - rx), Y(D - ry), rx, ry, 270, 360, 0); ck_to(X(C), Y(ry));
        break;
    case '1': {
        float f = w * .50f + t * .10f, y1 = cut ? t * .16f : t * .10f;
        ck_at(X(C), cut ? -t : Y(0)); ck_to(X(C), cut ? h + t : Y(D));      /* (cut by the edges of the box) */
        s0 = ck_ns; ck_at(X(0), Y(f)); ck_to(X(C), Y(y1)); if (cut) ck_cut(s0, 1);
        break; }
    case '2': {
        float r = D - ry, hr = r < C * 1.75f ? r : C * 1.75f, ya = D - hr;
        s0 = ck_ns; ck_arc(X(rx), Y(ry), rx, ry, term, 90, 1); if (cut) ck_cut(s0, 1);
        ck_arc(X(C - rx), Y(ry), rx, ry, 90, 0, 0); ck_to(X(C), Y(ya));
        ck_curve(X(C), Y(ya + hr * .46f), X(C * .02f), Y(D - hr * .50f), X(0), Y(D));
        if (cut) ck_corner(X(0), Y(D), X(0), Y(0), X(C), Y(D));
        ck_to(X(C), Y(D)); if (cut) ck_cut_end();
        break; }
    case '3': {
        float ym = D * .475f, ra = ry < ym / 2 ? ry : ym / 2, rb = ry < (D - ym) / 2 ? ry : (D - ym) / 2;
        s0 = ck_ns; ck_arc(X(rx), Y(ra), rx, ra, term, 90, 1); if (cut) ck_cut(s0, 1);
        ck_arc(X(C - rx), Y(ra), rx, ra, 90, 0, 0); ck_arc(X(C - rx), Y(ym - ra), rx, ra, 360, 270, 0); ck_to(X(C * .36f), Y(ym)); if (cut) ck_cut_end();
        ck_arc(X(C - rx), Y(ym + rb), rx, rb, 90, 0, 1); ck_arc(X(C - rx), Y(D - rb), rx, rb, 360, 270, 0); ck_arc(X(rx), Y(D - rb), rx, rb, 270, 360 - term, 0); if (cut) ck_cut_end();
        break; }
    case '4': {
        float xs = C * .76f, lo = D * .27f, yb; if (lo > C * .72f) lo = C * .72f; yb = D - lo;
        ck_at(X(xs), cut ? -t : Y(0)); ck_to(X(xs), cut ? h + t : Y(D));
        ck_at(X(xs), Y(0)); ck_to(X(0), Y(yb)); if (cut) ck_corner(X(0), Y(yb), X(xs), Y(0), X(C), Y(yb));
        ck_to(cut ? w : X(C), Y(yb)); if (cut) ck_cut_end();
        break; }
    case '5': {
        float yb = D * .40f, rb = ry < (D - yb) / 2 ? ry : (D - yb) / 2, xl = C * .07f, a = style == CK_SQUARE ? 180 : 150, tr = a * .017453293f;
        float sx = rx + rx * cosf(tr), sy = yb + rb - rb * sinf(tr);
        ck_at(X(C * .92f), Y(0)); s0 = ck_ns; ck_to(X(xl), Y(0)); if (cut) { ck_cut(s0, 1); ck_corner(X(xl), Y(0), X(C), Y(0), X(sx), Y(sy)); }
        ck_to(X(sx), Y(sy)); int s1 = ck_ns - 1;
        ck_arc(X(rx), Y(yb + rb), rx, rb, a, 90, 0);
        if (cut && ck_nk < 6) { ck_k[ck_nk++] = (struct ck_op){ X(sx), Y(sy) + t * .22f, 0, 1, 0, 0 }; float l = 0; for (int i = s1; i < ck_ns && l < t * .8f; i++) { ck_s[i].cut = ck_nk; if (i > s1) l += hypotf(ck_s[i].x1 - ck_s[i].x0, ck_s[i].y1 - ck_s[i].y0); } }      /* the foot of its upright is flat */
        ck_arc(X(C - rx), Y(yb + rb), rx, rb, 90, 0, 0); ck_arc(X(C - rx), Y(D - rb), rx, rb, 360, 270, 0); ck_arc(X(rx), Y(D - rb), rx, rb, 270, 360 - term, 0); if (cut) ck_cut_end();
        break; }
    case '6': case '9': {
        float yb = D * .41f, rb = ry < (D - yb) / 2 ? ry : (D - yb) / 2;
        s0 = ck_ns; ck_arc(X(C - rx), Y(ry), rx, ry, 180 - term, 90, 1); if (cut) ck_cut(s0, 1);
        ck_arc(X(rx), Y(ry), rx, ry, 90, 180, 0); ck_arc(X(rx), Y(D - rb), rx, rb, 180, 270, 0); ck_arc(X(C - rx), Y(D - rb), rx, rb, 270, 360, 0);
        ck_arc(X(C - rx), Y(yb + rb), rx, rb, 0, 90, 0); ck_arc(X(rx), Y(yb + rb), rx, rb, 90, 180, 0);
        if (c == '9') {                                    /* a six upside down */
            for (int i = 0; i < ck_ns; i++) { struct ck_seg *s = &ck_s[i]; s->x0 = w - s->x0; s->x1 = w - s->x1; s->y0 = h - s->y0; s->y1 = h - s->y1; }
            for (int i = 0; i < ck_nk; i++) { ck_k[i].x = w - ck_k[i].x; ck_k[i].y = h - ck_k[i].y; ck_k[i].ax = -ck_k[i].ax; ck_k[i].ay = -ck_k[i].ay; }
        }
        break; }
    case '7':
        s0 = ck_ns; ck_at(X(0), Y(0)); ck_to(X(C), Y(0)); if (cut) { ck_cut(s0, 1); ck_corner(X(C), Y(0), X(0), Y(0), X(C * .27f), Y(D)); }
        ck_to(X(C * .27f), Y(D)); if (cut) ck_to(X(C * .27f - C * .73f * t / D), Y(D + t));      /* (its foot is cut by the edge of the box) */
        break;
    case '8': {
        float ym = D * .465f, in = C * .035f, ra = ry < ym / 2 ? ry : ym / 2, rb = ry < (D - ym) / 2 ? ry : (D - ym) / 2, qx = rx - in; if (qx < 2) qx = 2;
        ck_arc(X(C - in - qx), Y(ra), qx, ra, 0, 90, 1); ck_arc(X(in + qx), Y(ra), qx, ra, 90, 180, 0); ck_arc(X(in + qx), Y(ym - ra), qx, ra, 180, 270, 0); ck_arc(X(C - in - qx), Y(ym - ra), qx, ra, 270, 360, 0); ck_to(X(C - in), Y(ra));
        ck_arc(X(C - rx), Y(ym + rb), rx, rb, 0, 90, 1); ck_arc(X(rx), Y(ym + rb), rx, rb, 90, 180, 0); ck_arc(X(rx), Y(D - rb), rx, rb, 180, 270, 0); ck_arc(X(C - rx), Y(D - rb), rx, rb, 270, 360, 0); ck_to(X(C), Y(ym + rb));
        break; }
    }
    #undef X
    #undef Y
}
/* the seven bars of a display, as bits: top, top right, bottom right, bottom, bottom left, top left, middle */
static const uint8_t ck_seven[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
static void ck_bars(int bits, float w, float h, float t)
{
    const float o = t / 2, g = t * .10f + .8f, m = h / 2, e[7][4] = { { o, o, w - o, o }, { w - o, o, w - o, m }, { w - o, m, w - o, h - o }, { o, h - o, w - o, h - o }, { o, m, o, h - o }, { o, o, o, m }, { o, m, w - o, m } };
    ck_ns = ck_nc = ck_nk = 0;
    for (int i = 0; i < 7; i++) if (bits >> i & 1) { float dx = e[i][2] - e[i][0], dy = e[i][3] - e[i][1]; ck_unit(&dx, &dy); ck_s[ck_ns++] = (struct ck_seg){ e[i][0] + dx * g, e[i][1] + dy * g, e[i][2] - dx * g, e[i][3] - dy * g, 0 }; }
}
/* figures of 5 x 7 dots. With more height the rows that are only uprights are repeated: one of the upper half, one of the lower */
static const uint8_t ck_five[10][9] = {
    { 14, 17, 17, 17, 17, 17, 14, 2, 4 }, { 4, 12, 4, 4, 4, 4, 14, 2, 4 }, { 14, 17, 1, 2, 4, 8, 31, 2, 2 }, { 14, 17, 1, 6, 1, 17, 14, 2, 4 }, { 2, 6, 10, 18, 31, 2, 2, 3, 5 },
    { 31, 16, 30, 1, 1, 17, 14, 1, 4 }, { 6, 8, 16, 30, 17, 17, 14, 2, 4 }, { 31, 1, 2, 4, 8, 8, 8, 1, 5 }, { 14, 17, 17, 14, 17, 17, 14, 2, 4 }, { 14, 17, 17, 15, 1, 2, 12, 2, 4 } };
static void ck_dots(int n, float w, float h, float p)
{
    const uint8_t *f = ck_five[n]; int rows = (int)((h - p) / (w / 5) + 1.5f); if (rows < 7) rows = 7; if (rows > 30) rows = 30;
    const float py = (h - p) / (rows - 1), px = (w - p) / 4; const int more = rows - 7, up = more / 2, lo = more - up; ck_ns = ck_nc = ck_nk = 0;
    for (int s = 0, r = 0; s < 7; s++) for (int k = 0, m = 1 + (s == f[7] ? up : 0) + (s == f[8] ? lo : 0); k < m; k++, r++)
        for (int x = 0; x < 5; x++) if (f[s] >> (4 - x) & 1 && ck_ns < 128) { float cx = p / 2 + x * px, cy = p / 2 + r * py; ck_s[ck_ns++] = (struct ck_seg){ cx, cy, cx, cy, 0 }; }
}

/* ---- from the lines to the pixels. A word for each one: how far it is from the middle of the nearest line (px, 8.8, in
 * the low half) and from where (a unit vector: two signed bytes). Every piece only looks at its own strip, row by row, where
 * that distance is a number that grows by the same amount from one pixel to the next: no roots, and each pixel once */
static uint32_t *ck_buf;                                 /* CK_MAXW x CK_MAXH, only while a clock is drawn */
static int ck_bw, ck_bh; static float ck_far;            /* its size in use; the farthest that counts */
#define CK_V(x, y) ((uint32_t)(uint8_t)(int8_t)((x) * 127) << 16 | (uint32_t)(uint8_t)(int8_t)((y) * 127) << 24)
struct ck_rng { int nlo, nhi; float lo[5], dlo[5], hi[5], dhi[5], y0, y1; };      /* the pixels of a row where some lines are not crossed */
static void ck_half(struct ck_rng *r, float k, float kx, float ky)      /* only where k + kx x + ky y >= 0 (at the centre of the pixel) */
{
    k += (kx + ky) / 2;
    if (kx > 1e-4f) { r->lo[r->nlo] = -k / kx; r->dlo[r->nlo++] = -ky / kx; } else if (kx < -1e-4f) { r->hi[r->nhi] = -k / kx; r->dhi[r->nhi++] = -ky / kx; }
    else if (ky > 1e-4f) { if (-k / ky > r->y0) r->y0 = -k / ky; } else if (ky < -1e-4f) { if (-k / ky < r->y1) r->y1 = -k / ky; } else if (k < 0) r->y1 = -1;
}
static int ck_row(const struct ck_rng *r, int y, int *xa, int *xb)
{
    float a = -1, b = (float)ck_bw; if (y < r->y0 || y > r->y1) return 0;
    for (int i = 0; i < r->nlo; i++) { const float v = r->lo[i] + r->dlo[i] * y; if (v > a) a = v; }
    for (int i = 0; i < r->nhi; i++) { const float v = r->hi[i] + r->dhi[i] * y; if (v < b) b = v; }
    if (b < 0) return 0; *xa = a < 0 ? 0 : (int)a + 1; *xb = (int)b + 1; if (*xb > ck_bw) *xb = ck_bw; return *xa < *xb;
}
static inline void ck_put(uint32_t *p, int q, uint32_t n) { if (q < (int)(*p & 0xFFFF)) *p = (uint32_t)q | n; }      /* q: 8.8 */
/* a round end at (cx, cy), only towards (nx, ny) (0, 0: all of it). c: cut by this one */
static void ck_disc(float cx, float cy, float nx, float ny, const struct ck_op *c, float cw)
{
    int ya = (int)(cy - ck_far), yb = (int)(cy + ck_far) + 1; if (cy < ck_far) ya = 0; if (yb > ck_bh) yb = ck_bh; struct ck_rng r = { .y0 = -1, .y1 = 1e9f };
    if (nx != 0 || ny != 0) ck_half(&r, -(cx * nx + cy * ny), nx, ny);
    for (int y = ya; y < yb; y++) {
        const float dy = y + .5f - cy, s = ck_far * ck_far - dy * dy; int xa, xb; if (s <= 0 || !ck_row(&r, y, &xa, &xb)) continue;
        const float w = sqrtf(s); if (xa < cx - w - .5f) xa = (int)(cx - w + .5f); if (xb > cx + w + .5f) xb = (int)(cx + w + .5f);
        uint32_t *p = ck_buf + y * ck_bw + xa;
        for (int x = xa; x < xb; x++, p++) {
            const float dx = x + .5f - cx, q = sqrtf(dx * dx + dy * dy); int k = (int)(q * 256); if (k >= (int)(*p & 0xFFFF)) continue;
            if (c) { const float a = (x + .5f) * c->ax + (y + .5f) * c->ay - cw; if (a > q) { ck_put(p, (int)(a * 256), CK_V(c->ax, c->ay)); continue; } }
            const float i = q > .01f ? 1 / q : 0; *p = (uint32_t)k | CK_V(dx * i, dy * i);
        }
    }
}
enum { CKE_ROUND, CKE_FLAT, CKE_CUT, CKE_JOIN };          /* how a piece ends: round; nothing past it (a corner fills it); square, at its cut; the next one follows */
static void ck_strip(const struct ck_seg *s, float x0, float y0, float ux, float uy, float len, const int e[2], const float n[2][2], const struct ck_op *c, float cw)
{
    struct ck_rng r = { .y0 = -1, .y1 = 1e9f }; const float x1 = x0 + s->x1 - s->x0, y1 = y0 + s->y1 - s->y0, v0 = x0 * uy - y0 * ux, f = ck_far;
    ck_half(&r, f - v0, uy, -ux); ck_half(&r, f + v0, -uy, ux);                 /* v = v0 - x uy + y ux: how far to one side; no farther than f */
    const float a = e[0] == CKE_CUT ? CK_SH + 1 : .5f, b = e[1] == CKE_CUT ? CK_SH + 1 : .5f;
    ck_half(&r, a - (x0 * n[0][0] + y0 * n[0][1]), n[0][0], n[0][1]); ck_half(&r, b + x1 * n[1][0] + y1 * n[1][1], -n[1][0], -n[1][1]);
    const float g = f + (a > b ? a : b), lo = (y0 < y1 ? y0 : y1) - g, hi = (y0 < y1 ? y1 : y0) + g; int ya = lo < 0 ? 0 : (int)lo, yb = hi < 0 ? 0 : (int)hi + 1; if (yb > ck_bh) yb = ck_bh; (void)len;
    const int32_t VX = (int32_t)(-uy * 65536); const uint32_t np = CK_V(-uy, ux), nn = CK_V(uy, -ux);
    for (int y = ya; y < yb; y++) {
        int xa, xb; if (!ck_row(&r, y, &xa, &xb)) continue;
        int32_t V = (int32_t)((v0 - (xa + .5f) * uy + (y + .5f) * ux) * 65536); uint32_t *p = ck_buf + y * ck_bw + xa, *const z = ck_buf + y * ck_bw + xb;
        if (c) {                                         /* the farther of the side and the cut */
            int32_t A = (int32_t)(((xa + .5f) * c->ax + (y + .5f) * c->ay - cw) * 65536); const int32_t AX = (int32_t)(c->ax * 65536); const uint32_t nc = CK_V(c->ax, c->ay);
            for (; p < z; p++, V += VX, A += AX) { int32_t q = V; uint32_t m = np; if (q < 0) { q = -q; m = nn; } if (A > q) { q = A; m = nc; } ck_put(p, q >> 8, m); }
            continue;
        }
        while (p < z) {                                  /* one side of the line, and then the other */
            if (V >= 0) for (; p < z && V >= 0; p++, V += VX) ck_put(p, V >> 8, np);
            else for (; p < z && V < 0; p++, V += VX) ck_put(p, -V >> 8, nn);
        }
    }
}
static void ck_hex(float x0, float y0, float x1, float y1, float t)      /* a bar with pointed ends, along x or y */
{
    const int up = fabsf(y1 - y0) > fabsf(x1 - x0); const float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, len = up ? fabsf(y1 - y0) : fabsf(x1 - x0), l = len / 2 - t / 2, gx = up ? ck_far : len / 2 + CK_SH * 1.5f, gy = up ? len / 2 + CK_SH * 1.5f : ck_far;
    int xa = cx < gx ? 0 : (int)(cx - gx), xb = (int)(cx + gx) + 1, ya = cy < gy ? 0 : (int)(cy - gy), yb = (int)(cy + gy) + 1; if (xb > ck_bw) xb = ck_bw; if (yb > ck_bh) yb = ck_bh;
    const int K = (int)((t / 2 * (1 - .7071f) - l * .7071f) * 256);
    for (int y = ya; y < yb; y++) {
        uint32_t *p = ck_buf + y * ck_bw + xa; const int dy = (int)((y + .5f - cy) * 256), ay = dy < 0 ? -dy : dy; int dx = (int)((xa + .5f - cx) * 256);
        for (int x = xa; x < xb; x++, p++, dx += 256) {
            const int ax = dx < 0 ? -dx : dx, v = up ? ax : ay, a = up ? ay : ax, e = K + ((v + a) * 181 >> 8);
            if (e > v) ck_put(p, e, CK_V(dx < 0 ? -.7071f : .7071f, dy < 0 ? -.7071f : .7071f)); else ck_put(p, v, up ? (dx < 0 ? CK_V(-1, 0) : CK_V(1, 0)) : dy < 0 ? CK_V(0, -1) : CK_V(0, 1));
        }
    }
}
static void ck_measure(int bw, int bh, float ox, float oy, float t, int style, float h)
{
    static float u[128][3];                              /* the direction of each piece and its length */
    ck_bw = bw; ck_bh = bh; ck_far = t / 2 + CK_SH; memset(ck_buf, 0xFF, (size_t)bw * bh * 4);
    if (style == CK_SEGMENTS) { for (int k = 0; k < ck_ns; k++) ck_hex(ck_s[k].x0 + ox, ck_s[k].y0 + oy, ck_s[k].x1 + ox, ck_s[k].y1 + oy, t); return; }
    for (int k = 0; k < ck_ns; k++) { const struct ck_seg *s = &ck_s[k]; u[k][0] = s->x1 - s->x0; u[k][1] = s->y1 - s->y0; u[k][2] = sqrtf(u[k][0] * u[k][0] + u[k][1] * u[k][1]); if (u[k][2] > 0) { u[k][0] /= u[k][2]; u[k][1] /= u[k][2]; } }
    for (int k = 0; k < ck_ns; k++) {
        const struct ck_seg *s = &ck_s[k]; const float x0 = s->x0 + ox, y0 = s->y0 + oy; const struct ck_op *c = s->cut ? &ck_k[s->cut - 1] : 0; const float cw = c ? (c->x + ox) * c->ax + (c->y + oy) * c->ay - t / 2 : 0;
        if (u[k][2] <= 0) { ck_disc(x0, y0, 0, 0, c, cw); continue; }
        int e[2]; float n[2][2];
        for (int i = 0; i < 2; i++) {
            const float ex = i ? s->x1 : s->x0, ey = i ? s->y1 : s->y0; const int j = i ? k + 1 : k - 1; e[i] = CKE_ROUND; n[i][0] = u[k][0]; n[i][1] = u[k][1];
            if (j >= 0 && j < ck_ns && u[j][2] > 0 && (i ? ck_s[j].x0 == ex && ck_s[j].y0 == ey : ck_s[j].x1 == ex && ck_s[j].y1 == ey) && u[j][0] * u[k][0] + u[j][1] * u[k][1] > .8f) { e[i] = CKE_JOIN; n[i][0] += u[j][0]; n[i][1] += u[j][1]; ck_unit(&n[i][0], &n[i][1]); continue; }      /* up to the line that halves the angle */
            for (int q = 0; q < ck_nc; q++) if (fabsf(ck_c[q].x - ex) + fabsf(ck_c[q].y - ey) < .01f) e[i] = CKE_FLAT;
            if (c && fabsf((ex - c->x) * c->ax + (ey - c->y) * c->ay) < .01f && fabsf(c->ax * u[k][0] + c->ay * u[k][1]) > .99f) e[i] = CKE_CUT;
        }
        ck_strip(s, x0, y0, u[k][0], u[k][1], u[k][2], (const int *)e, (const float (*)[2])n, c, cw);
        if (e[0] == CKE_ROUND) ck_disc(x0, y0, -u[k][0], -u[k][1], c, cw);
        if (e[1] == CKE_ROUND) ck_disc(s->x1 + ox, s->y1 + oy, u[k][0], u[k][1], c, cw);
    }
    for (int i = 0; i < ck_nc; i++) {                    /* the sharp corners: past the end of both lines, up to the farther of their two edges */
        const struct ck_op *c = &ck_c[i]; float bx = c->ax + c->bx, by = c->ay + c->by; const float cx = c->x + ox, cy = c->y + oy, m = t * 1.15f; ck_unit(&bx, &by);
        for (int y = (int)(cy - m) < 0 ? 0 : (int)(cy - m); y <= (int)(cy + m) && y < bh; y++) for (int x = (int)(cx - m) < 0 ? 0 : (int)(cx - m); x <= (int)(cx + m) && x < bw; x++) {
            float px = x + .5f - cx, py = y + .5f - cy; if (px * c->ax + py * c->ay > .01f || px * c->bx + py * c->by > .01f) continue;
            float va = px * -c->ay + py * c->ax, vb = px * -c->by + py * c->bx, q = fabsf(va), e = -(px * bx + py * by) - t * .55f; uint32_t v = va < 0 ? CK_V(c->ay, -c->ax) : CK_V(-c->ay, c->ax);
            if (fabsf(vb) > q) { q = fabsf(vb); v = vb < 0 ? CK_V(c->by, -c->bx) : CK_V(-c->by, c->bx); }
            if (e > q) { q = e; v = CK_V(-bx, -by); }                        /* a very pointed one is cut */
            ck_put(ck_buf + y * bw + x, (int)(q * 256), v);
        }
    }
    if (style != CK_ROUND && style != CK_DOTS) for (int y = 0; y < bh; y++) {      /* nothing above nor below the box: the feet are flat */
        const float a = y + .5f - oy, e = a > h / 2 ? a - h : -a; const int q = (int)((e + t / 2) * 256); if (q <= 0) continue;
        const uint32_t v = (uint32_t)q | (a > h / 2 ? CK_V(0, 1) : CK_V(0, -1)); uint32_t *p = ck_buf + y * bw; for (int x = 0; x < bw; x++, p++) if (q > (int)(*p & 0xFFFF)) *p = v;
    }
}

/* ---- a text and how it is painted */
struct ck_ink {
    int glass; const uint16_t *src;      /* glass: the picture seen through it, full screen */
    struct glass g;
    uint16_t col; int alpha;             /* one colour otherwise */
    int shadow;                          /* of 32, at the edge */
};
struct ck_lay { int n; char s[8]; float x[8], y[8], w[8]; float h, t, tw; int style, x0, y0, x1, y1; };      /* places of its figures; its box */
/* s ("9:41") in a style, h px high, as thick as weight says (0-100), no wider than maxw; the box at (x, y) */
static void ck_layout(struct ck_lay *l, const char *s, int style, float h, int weight, float maxw, float x, float y, float k)
{
    static const float wid[CK_N] = { 58, 58, 42, 72, 56, 58, 54, 56 };
    memset(l, 0, sizeof *l); l->style = style; l->h = h;
    float w = wid[style] * k, lim = h * (style == CK_WIDE ? .82f : .66f); if (w > lim) w = lim;       /* a low clock is a small one: its figures keep their shape */
    float t = (4 + weight * .185f) * k * (style == CK_NARROW ? .84f : style == CK_WIDE ? .94f : 1), gap = (style == CK_SEGMENTS ? 9 : style == CK_DOTS ? 8 : 6.5f) * k;
    for (int pass = 0; pass < 2; pass++) {
        if (t > w * .34f) t = w * .34f; if (t > h * .20f) t = h * .20f; if (t < 2) t = 2;
        if (style == CK_DOTS) t = w / 5 * (.62f + .0034f * weight);
        float p = 0; l->n = 0;
        for (const char *c = s; *c && l->n < 8; c++) {
            float cw = *c == ':' ? t * 1.25f : *c == '1' && style != CK_SEGMENTS ? (style == CK_DOTS ? w * .6f + t * .4f : w * .52f + t * .30f) : w;
            l->s[l->n] = *c; l->x[l->n] = p; l->w[l->n] = cw; l->n++; p += cw + gap;
        }
        l->tw = p - gap; if (l->tw <= maxw || pass) break;
        float f = maxw / l->tw; w *= f; t *= f; gap *= f;
    }
    l->t = t; for (int i = 0; i < l->n; i++) { l->x[i] += x; l->y[i] = y; }
    l->x0 = (int)floorf(x) - CK_SH; l->x1 = (int)ceilf(x + l->tw) + CK_SH; l->y0 = (int)floorf(y) - CK_SH; l->y1 = (int)ceilf(y + h) + CK_SH;
}
static void ck_shift(struct ck_lay *l, float dx, float dy)
{
    for (int i = 0; i < l->n; i++) { l->x[i] += dx; l->y[i] += dy; }
    l->x0 += (int)floorf(dx); l->x1 += (int)ceilf(dx); l->y0 += (int)floorf(dy); l->y1 += (int)ceilf(dy);
}
static void ck_ink_px(uint16_t *d, const struct ck_ink *k, const struct gl_ctx *c, int bx, int by, int bw, int bh, float t, int ring, int alpha)
{
    enum { NS = CK_SH * 8 + 5, ND = 80 };                /* steps of 1/8 px: from half a pixel inside to the end of the shadow; from the edge inwards */
    const int o = (int)(t * 128), full = o - 128, out = o + CK_SH * 256, rin = (int)((t < 9 ? t * .29f : 2.6f) * 256) + 128; uint8_t sh[NS], line[ND], lit[256]; uint16_t bend[ND];
    const int xa = bx < 0 ? -bx : 0, xb = bx + bw > W ? W - bx : bw; const struct glass *g = c->g;
    for (int i = 0; i < NS; i++) { float s = 1 + (.5f - i / 8.f) / CK_SH; if (s > 1) s = 1; sh[i] = s > 0 ? (uint8_t)(k->shadow * s * s * alpha / 255 + .5f) : 0; }
    if (k->glass) {
        for (int i = 0; i < ND; i++) { const float z = i / 8.f, u = z < g->band ? 1 - z / g->band : 0; bend[i] = (uint16_t)(g->bend * u * u * 256); float l = gl_line(z, g->band) * g->rim; line[i] = l > 255 ? 255 : (uint8_t)l; }
        for (int i = 0; i < 256; i++) { const float f = (i - 128) / 127.f; lit[i] = (uint8_t)(255 * (f > 0 ? .22f + .78f * f : .22f + .50f * f * f)); }      /* gl_light */
    }
    for (int y = 0; y < bh; y++) {
        const int Y = by + y; if (Y < 0 || Y >= H) continue;
        const uint32_t *p = ck_buf + y * bw + xa; uint16_t *o_ = d + Y * W + bx + xa; int v[2] = { 0, 0 };
        if (k->glass) { v[0] = gl_veil(c, 0, Y); v[1] = gl_veil(c, 2, Y); }
        for (int x = xa; x < xb; x++, p++, o_++) {
            const int q = (int)(*p & 0xFFFF); if (q >= out) continue;
            int cov = 256;
            if (q > full) { const int i = (q - full) >> 5, s = i < NS ? sh[i] : 0; if (s) *o_ = dim565(*o_, 32 - s); cov = o + 128 - q; if (cov <= 0) continue; }
            if (ring) { const int e = q - o + rin; if (e < cov) cov = e; if (cov <= 0) continue; }      /* (only its edge) */
            if (alpha < 255) cov = cov * alpha >> 8;
            uint32_t m = k->col;
            if (k->glass) {
                const int nx = (int8_t)(*p >> 16), ny = (int8_t)(*p >> 24), z = o - q, i = z < 0 ? 0 : z >> 5 < ND ? z >> 5 : ND - 1, X = bx + x; int sx = X - ((nx * bend[i] + 16384) >> 15), sy = Y - ((ny * bend[i] + 16384) >> 15);
                if (sx < 0) sx = 0; if (sx >= W) sx = W - 1; if (sy < 0) sy = 0; if (sy >= H) sy = H - 1;
                const int l = line[i] ? line[i] * lit[128 - ((nx * 64 + ny * 110) >> 7)] >> 8 : 0, w = v[X >> 1 & 1]; m = k->src[sy * W + sx];
                if (g->tk) { m = mix2(m, 0xFFFF, (uint32_t)w); m = mix2(m & 0xFFFF, g->tint, g->tk); if (l > 7) m = mix2(m & 0xFFFF, 0xFFFF, (uint32_t)l >> 3); }
                else m = mix2(m, 0xFFFF, (uint32_t)(32 - (((32 - w) * (256 - l) + 128) >> 8)));      /* the veil and the light at once: both are white */
            }
            *o_ = cov >= 248 ? (uint16_t)m : (uint16_t)mix2(*o_, m & 0xFFFF, (uint32_t)(cov + 4) >> 3);
        }
    }
}
static int ck_draw(uint16_t *d, const struct ck_lay *l, const struct ck_ink *ink)
{
    if (!ck_buf && !(ck_buf = lazy_alloc((void **)&ck_buf, CK_MAXW * CK_MAXH * sizeof *ck_buf, 0))) return 0;
    const float t = l->t; const int m = CK_SH + 1;
    struct gl_ctx c = { d, ink->src, &ink->g, (int)l->y[0], (int)l->h, 0, H, ink->alpha };
    for (int i = 0; i < l->n; i++) {
        const int ch = l->s[i], bx = (int)floorf(l->x[i]) - m, by = (int)floorf(l->y[i]) - m; int bw = (int)ceilf(l->w[i]) + 2 * m + 1, bh = (int)ceilf(l->h) + 2 * m + 1;
        const float ox = l->x[i] - bx, oy = l->y[i] - by; int style = l->style; if (bw > CK_MAXW) bw = CK_MAXW; if (bh > CK_MAXH) bh = CK_MAXH;
        if (ch == ':') {
            float cx = l->w[i] / 2, half = l->h * .165f, r = l->h; if (half > r * .3f) half = r * .3f;
            ck_ns = ck_nc = ck_nk = 0; ck_s[ck_ns++] = (struct ck_seg){ cx, r / 2 - half, cx, r / 2 - half, 0 }; ck_s[ck_ns++] = (struct ck_seg){ cx, r / 2 + half, cx, r / 2 + half, 0 };
            ck_measure(bw, bh, ox, oy, t * 1.18f, CK_DOTS, l->h); ck_ink_px(d, ink, &c, bx, by, bw, bh, t * 1.18f, style == CK_OUTLINE, ink->alpha); continue;
        }
        if (ch < '0' || ch > '9') continue;
        if (style == CK_SEGMENTS) {
            struct ck_ink off = { .col = 0xFFFF, .alpha = 26 * ink->alpha / 255 };                       /* the bars that are off are still seen */
            ck_bars(ck_seven[ch - '0'] ^ 0x7F, l->w[i], l->h, t); if (ck_ns) { ck_measure(bw, bh, ox, oy, t, style, l->h); ck_ink_px(d, &off, &c, bx, by, bw, bh, t, 0, off.alpha); }
            ck_bars(ck_seven[ch - '0'], l->w[i], l->h, t);
        } else if (style == CK_DOTS) { ck_dots(ch - '0', ch == '1' ? (l->w[i] - t) * 2 + t : l->w[i], l->h, t); if (ch == '1') for (int k = 0; k < ck_ns; k++) { ck_s[k].x0 -= (l->w[i] - t) / 2; ck_s[k].x1 = ck_s[k].x0; } }
        else ck_figure(ch, l->w[i], l->h, t, style);
        ck_measure(bw, bh, ox, oy, t, style, l->h); ck_ink_px(d, ink, &c, bx, by, bw, bh, t, style == CK_OUTLINE, ink->alpha);
    }
    return 1;
}
