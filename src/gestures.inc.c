/* gestures.inc.c - gestos del sistema configurables y multitarea estilo iOS.
 *
 * Cada borde tiene una accion (Personalizar > Gestos, guardada en launcher.conf):
 *   abajo (en apps):   Inicio y multitarea (iOS) | Reproductor | Centro de control | Nada
 *   abajo (en inicio): Reproductor | Centro de control | Nada
 *   arriba:            Centro de control (HiBy) | Reproductor | Nada
 *   izquierda:         Atras (HiBy) | Reproductor | Centro de control
 *   derecha:           Reproductor | Centro de control | Nada
 * Multitarea: desde abajo, deslizar y MANTENER = dos tarjetas ("donde estabas" y
 * Reproduciendo); deslizar rapido = la app se encoge hasta su icono y vuelve al inicio. */

static const char *ga_names[] = { "none", "home", "player", "cc", "back" };
static int ga_parse(const char *s) { for (int i = 0; i < 5; i++) if (s && !strcmp(s, ga_names[i])) return i; return -1; }

/* lineas "gesture CLAVE VALOR" de launcher.conf */
static int g_conf_v2;   /* los valores guardados antes de la v2 se ignoran: nuevos por defecto */
static void gestures_conf_line(char *k, char *v)
{
    int a = ga_parse(v);
    if (!k || !v) return;
    if (!strcmp(k, "v")) { g_conf_v2 = atoi(v) >= 3; return; }
    if (!g_conf_v2) return;
    if (!strcmp(k, "chevron")) { G.chevron = atoi(v) != 0; return; }
    if (a < 0) return;
    if (!strcmp(k, "bottom_app") && a != GA_BACK) G.bottom_app = a;
    else if (!strcmp(k, "bottom_home") && a != GA_BACK) G.bottom_home = a;
    else if (!strcmp(k, "top") && a != GA_HOME && a != GA_BACK) G.top = a;
    else if (!strcmp(k, "left") && a != GA_HOME) G.left = a;
    else if (!strcmp(k, "right") && a != GA_HOME) G.right = a;
    else if (!strcmp(k, "top_r") && a != GA_HOME && a != GA_BACK) G.top_r = a;
}
static void gestures_conf_save(FILE *f)
{
    fprintf(f, "gesture v 3\ngesture top_r %s\n", ga_names[G.top_r]);
    fprintf(f, "gesture bottom_app %s\ngesture bottom_home %s\ngesture top %s\ngesture left %s\ngesture right %s\ngesture chevron %d\n",
            ga_names[G.bottom_app], ga_names[G.bottom_home], ga_names[G.top], ga_names[G.left], ga_names[G.right], G.chevron);
}

/* centro de control de HiBy: se le simula el deslizamiento desde arriba */
static void open_cc(void)
{
    if (launcher_on) { launcher_leave(); double tw = now_ms(); while (st->capture && now_ms() - tw < 300) msleep(2); }
    inj_swipe(160, 3, 160, 330, 8, 180);
}

/* ------------------------------------------------------------------ one page over another
 * The page of the player (ours and HiBy's) on its way in or out, from any side: in one piece, with round corners that
 * go as it gets to its place, over a page that goes back a little: smaller, darker, rounded. The status bar belongs to
 * neither: its icons stay at the top while the pages pass under them. Past its place (the bounce of a spring) the last
 * row of the page goes on: there is never a gap. Shown with win_present(); the last frame, the page itself, with present(). */
#define PGV_R 28.f                        /* its corners on the way */
#define PGV_BACK .06f                     /* how much smaller what is behind gets, */
#define PGV_DIM 13                        /* and how much darker, of 32 */
#define PGV_ROWS (HM_SB_H + 2)
static void mu_statusbar_body(uint16_t *d);              /* music.inc.c */
static struct { uint16_t *px; uint32_t h[2], gen; double t; uint8_t bar[2], light[2]; } pgv;      /* px: the icons of the bar on black, and the first rows of both pages without them */
static int pgv_black(const uint16_t *s) { int b = 0, n = 0; for (int y = 1; y < HM_SB_H; y += 3) for (int x = 2; x < W; x += 6) { n++; b += s[y * W + x] < 0x0841; } return b * 100 >= n * 70; }
static int pgv_load(void)
{
    if (!pgv.px) { if (!(pgv.px = lazy_alloc((void **)&pgv.px, 3 * PGV_ROWS * W * 2, 1))) return 0; pgv.h[0] = pgv.h[1] = 0; pgv.t = 0; }
    sbl_sample();
    double t = now_ms(); if (pgv.t > 0 && pgv.gen == sbl_gen && t - pgv.t < 3000) return 1;
    pgv.gen = sbl_gen; pgv.t = t;
    mu_statusbar_body(pgv.px);
    if (!pgv_black(pgv.px)) { const uint16_t *s = sb_source(); if (pgv_black(s)) memcpy(pgv.px, s, HM_SB_H * W * 2); else memset(pgv.px, 0, HM_SB_H * W * 2); }
    buds_sb_draw(pgv.px);
    return 1;
}
/* the first rows of a page without the icons that are painted in them: across each icon, from what is at its left to what
 * is at its right (i: 0 the page behind, 1 the one that moves) */
static const uint16_t *pgv_strip(int i, const uint16_t *page)
{
    uint16_t *s = pgv.px + (i + 1) * PGV_ROWS * W; uint32_t h = sbl_hash(page);
    for (int x = 0; x < W; x += 8) h = (h ^ page[(HM_SB_H + 1) * W + x]) * 16777619u;      /* (that row gives the colour of the bar) */
    if (h == pgv.h[i]) return s;
    pgv.h[i] = h; memcpy(s, page, PGV_ROWS * W * 2); statusbar_tint(s);
    int ink = 0, seen = 0, dark = 0;
    for (int y = 0; y < HM_SB_H; y++) {
        const uint16_t *ic = pgv.px + y * W; uint16_t *r = s + y * W;
        for (int x = 0; x < W; x++) {
            if (!ic[x]) continue;
            int a = x > 0 ? x - 1 : 0, b = x + 1; while (b < W && (ic[b] || (b + 1 < W && ic[b + 1]))) b++;
            if (b < W) b++;
            uint16_t l = r[a > 0 ? a - 1 : b < W ? b : W - 1], q = r[b < W ? b : a > 0 ? a - 1 : 0];
            for (int k = a; k < b; k++) {
                uint16_t m = mix565(q, l, (unsigned)((k - a + 1) * 255 / (b - a + 1)));
                if ((ic[k] >> 5 & 63) > 40) { int e = lum(r[k]) - lum(m); ink++; if (abs(e) > 30) { seen++; dark += e < 0; } }
                r[k] = m;
            }
            x = b;
        }
    }
    pgv.bar[i] = seen * 2 >= ink && ink; pgv.light[i] = dark * 2 > seen;
    if (!pgv.bar[i]) { memcpy(s, page, PGV_ROWS * W * 2); statusbar_tint(s); }      /* a page without the bar */
    return s;
}
/* the icons over columns [xa, xb) of a finished frame, k of 32 of them; dark: over a light page */
static void pgv_icons(uint16_t *d, int xa, int xb, int k, int dark)
{
    if (k <= 0) return;
    for (int y = 0; y < HM_SB_H; y++) {
        const uint16_t *ic = pgv.px + y * W; uint16_t *o = d + y * W;
        for (int x = xa; x < xb; x++) {
            uint16_t p = ic[x]; if (!p) continue; if (k < 32) p = dim565(p, k);
            unsigned r = p >> 11, g = p >> 5 & 63, b = p & 31, a = r * 2 > g ? r * 2 : g; if (b * 2 > a) a = b * 2;
            uint16_t q = o[x]; unsigned n = 63 - a, R = (q >> 11) * n / 63, G = (q >> 5 & 63) * n / 63, B = (q & 31) * n / 63;
            if (!dark) { R += r; G += g; B += b; if (R > 31) R = 31; if (G > 63) G = 63; if (B > 31) B = 31; }
            o[x] = (uint16_t)(R << 11 | G << 5 | B);
        }
    }
}
/* two pages side by side (files.inc.c fs_slide_frame): their first rows without the icons (0: both have the player's black bar, which
 * present() colours), and the icons over the finished frame, where the second page begins at column x */
static int pgv_pair(const uint16_t *a, const uint16_t *b, const uint16_t **sa, const uint16_t **sb)
{
    if ((pgv_black(a) && pgv_black(b)) || !pgv_load()) return 0;
    *sa = pgv_strip(0, a); *sb = pgv_strip(1, b);
    return 1;
}
static void pgv_pair_icons(uint16_t *d, int x) { pgv_icons(d, 0, x, 32 * pgv.bar[0], pgv.light[0]); pgv_icons(d, x, W, 32 * pgv.bar[1], pgv.light[1]); }
/* what is behind, s of its size and k of 32 of its light: only the part that is seen, columns [x0, x1) and rows [y0, y1) */
static void pgv_back(uint16_t *d, const uint16_t *page, const uint16_t *bar, float s, int k, int x0, int x1, int y0, int y1)
{
    if (x0 < 0) x0 = 0; if (x1 > W) x1 = W; if (y0 < 0) y0 = 0; if (y1 > H) y1 = H;
    if (x0 >= x1 || y0 >= y1) return;
    if (s > .9985f) { for (int y = y0; y < y1; y++) dim_buf(d + y * W + x0, (y < HM_SB_H && bar ? bar : page) + y * W + x0, x1 - x0, k); return; }
    for (int y = y0; y < y1; y++) memset(d + y * W + x0, 0, (size_t)(x1 - x0) * 2);
    float r = (1 - s) * 420; if (r > 24) r = 24;
    int a = x0 > 0 ? (int)((x0 - W / 2.f) / s + W / 2.f) - 30 : 0, b = x1 < W ? (int)((x1 - W / 2.f) / s + W / 2.f) + 30 : W;      /* 30: its other corners stay under the page that moves */
    if (a < 0) a = 0; if (b > W) b = W; a &= ~1; b = (b + 1) & ~1; if (b > W) b = W;
    if (bar) { layer_top = HM_SB_H; layer_bar = bar; layer_bark = 0; }
    layer_blit(d, page, a, 0, b - a, H, r / s, W / 2.f + ((a + b) / 2.f - W / 2.f) * s, H / 2.f, s, s, k * 255 / 32, 0, y0, y1);
    layer_top = 0; layer_bar = 0;
}
/* the lit edge of the page that moves, l of 255: the light comes from above and from the left (gl_light) */
static void pgv_rim(uint16_t *d, int from, int dx, int dy, float r, float l)
{
    static const signed char N[5][2] = { { 0, 0 }, { -1, 0 }, { 1, 0 }, { 0, 1 }, { 0, -1 } };
    const int rc = (int)ceilf(r), nx = N[from][0], ny = N[from][1]; int e = (int)(gl_light(nx, ny) * l);
    if (ny) { int y = ny < 0 ? dy : dy + H - 1; if (y >= 0 && y < H) for (int x = rc; x < W - rc; x++) d[y * W + x] = gl_lit(d[y * W + x], e); }
    else { int x = nx < 0 ? dx : dx + W - 1; if (x >= 0 && x < W) for (int y = rc; y < H - rc; y++) d[y * W + x] = gl_lit(d[y * W + x], e); }
    for (int j = 0; j < rc; j++) for (int i = 0; i < rc; i++) {
        float vx = r - (i + .5f), vy = r - (j + .5f), q = sqrtf(vx * vx + vy * vy), z = r - q; if (z < -.5f || z > 1.75f) continue;
        float c = (z < 0 ? .5f + z : z < .75f ? 1 : 1.75f - z) * l;
        for (int m = 0; m < 2; m++) {                    /* the two corners of that edge */
            int fx = nx ? nx : m ? 1 : -1, fy = ny ? ny : m ? 1 : -1, x = fx < 0 ? dx + i : dx + W - 1 - i, y = fy < 0 ? dy + j : dy + H - 1 - j;
            if (x < 0 || x >= W || y < 0 || y >= H) continue;
            d[y * W + x] = gl_lit(d[y * W + x], (int)(gl_light(fx * vx / q, fy * vy / q) * c));
        }
    }
}
/* a frame: `sheet` at px from its place (< 0: past it), corners r; `under` behind it, s of its size and k of 32 of its light */
static void cover_frame(uint16_t *d, const uint16_t *under, const uint16_t *sheet, int from, float at, float s, int k, float r)
{
    const int side = from == PGV_RIGHT || from == PGV_LEFT, lim = side ? W : H, ok = pgv_load(); int off = (int)floorf(at + .5f);
    if (off > lim) off = lim;
    const int dx = from == PGV_RIGHT ? off : from == PGV_LEFT ? -off : 0, dy = from == PGV_BOTTOM ? off : from == PGV_TOP ? -off : 0;
    const uint16_t *b0 = ok && off > 0 ? pgv_strip(0, under) : 0, *b1 = ok && off < lim ? pgv_strip(1, sheet) : sheet;
    if (off > 0) {
        int m = (int)ceilf(r) + 1, x0 = 0, x1 = W, y0 = 0, y1 = H;
        if (from == PGV_RIGHT) x1 = dx + m; else if (from == PGV_LEFT) x0 = W + dx - m; else if (from == PGV_TOP) y0 = H + dy - m; else y1 = dy + m;
        pgv_back(d, under, b0, s, k, x0, x1, y0, y1);
        if (off < lim) {
            const int sh = 24; float v = r / PGV_R; if (v > 1) v = 1;
            if (r >= 1) glass_shadow(d, dx, side ? -sh / 4 : dy, W, H, r, sh, 9, side ? 0 : from == PGV_TOP ? H + dy - m : 0, side || from == PGV_TOP ? H : dy + m);
            if (dy + HM_SB_H > 0) layer_blit(d, b1, 0, 0, W, H, r, dx + W / 2.f, dy + H / 2.f, 1, 1, 255, 0, dy, dy + HM_SB_H);
            layer_blit(d, sheet, 0, 0, W, H, r, dx + W / 2.f, dy + H / 2.f, 1, 1, 255, 0, dy + HM_SB_H, H);
            if (r >= 2) pgv_rim(d, from, dx, dy, r, 78 * v);
        }
    } else for (int y = 0; y < H; y++) {                 /* in its place, or past it */
        int v = y - dy; if (v < 0) v = 0; if (v > H - 1) v = H - 1;
        const uint16_t *q = (v < HM_SB_H ? b1 : sheet) + v * W; uint16_t *o = d + y * W;
        if (dx >= 0) { memcpy(o + dx, q, (size_t)(W - dx) * 2); for (int x = 0; x < dx; x++) o[x] = q[0]; }
        else { memcpy(o, q - dx, (size_t)(W + dx) * 2); for (int x = W + dx; x < W; x++) o[x] = q[W - 1]; }
    }
    if (!ok) return;
    /* the bar: of the page that is behind it; if only one of the two has it, it comes and goes with that page */
    float u = off <= 0 ? 1 : 1 - (float)off / lim; int kb = pgv.bar[0] == pgv.bar[1] || off <= 0 ? 32 * pgv.bar[1] : (int)(32 * (pgv.bar[1] ? u : 1 - u));
    if (off >= lim) kb = 32 * pgv.bar[0];
    int xm = from == PGV_RIGHT ? dx : from == PGV_LEFT ? W + dx : off > 0 && from == PGV_BOTTOM && off > HM_SB_H / 2 ? W : 0; if (xm > W) xm = W; if (xm < 0) xm = 0;
    int dk0 = pgv.light[0] && s > .975f, dk1 = pgv.light[1];      /* (a page that has gone back leaves black at the top) */
    if (from == PGV_LEFT) { pgv_icons(d, 0, xm, kb, dk1); pgv_icons(d, xm, W, kb, dk0); } else { pgv_icons(d, 0, xm, kb, dk0); pgv_icons(d, xm, W, kb, dk1); }
}

/* the usual frame: everything comes out of how far the page is on its way of span px */
static void cover_at(uint16_t *d, const uint16_t *under, const uint16_t *sheet, int from, float at, int span)
{
    float u = 1 - at / span, r = at / 2; if (u < 0) u = 0; if (u > 1) u = 1; if (r < 0) r = 0; if (r > PGV_R) r = PGV_R;
    cover_frame(d, under, sheet, from, at, 1 - PGV_BACK * u, 32 - (int)(PGV_DIM * u + .5f), r);
}
/* a page that comes in without the one behind it moving: that one only gets darker, k of 32 (cc.inc.c own_top_gesture: from
 * the top, dy < 0; a spring of theirs may take it past its place; books.inc.c) */
static void compose_from(uint16_t *dst, const uint16_t *under, const uint16_t *sheet, int from, int at, int k)
{
    float r = at / 2.f; if (r < 0) r = 0; if (r > PGV_R) r = PGV_R;
    cover_frame(dst, under, sheet, from, at < -20 ? -20 : at, 1, k < 0 ? 0 : k > 32 ? 32 : k, r);
}
static void compose_slide(uint16_t *dst, const uint16_t *under, const uint16_t *sheet, int dx, int dy, int k)
{
    if (dx) compose_from(dst, under, sheet, dx > 0 ? PGV_RIGHT : PGV_LEFT, abs(dx), k); else compose_from(dst, under, sheet, PGV_TOP, -dy, k);
}
static void compose_sheet(uint16_t *dst, const uint16_t *under, const uint16_t *sheet, int top, int k)
{
    if (top <= 0) { memcpy(dst, sheet, HM_FRAME_BYTES); return; }
    compose_from(dst, under, sheet, PGV_BOTTOM, top, k);
}

/* ---- the ride: a page on its way, under the finger or on a spring that takes the finger's speed */
struct ride {
    int from, span, open, held;          /* the side it comes from; px of the whole way; going in (1) or away; a finger has it */
    float off, v;                        /* px left to its place (< 0: past it); px/s, > 0 away */
    float far, thr, lag;                 /* where it ends when it goes (span: with a bounce there; more: it leaves at speed); let go past thr, it goes; px behind the finger, made up in a moment */
    const uint16_t *under, *sheet;
    void (*draw)(struct ride *);         /* a frame, presented (0: under and sheet as they are) */
    int (*idle)(struct ride *);          /* between frames; 1: there is something new to draw */
    double t0;                           /* since when it moves on its own */
};
static float ride_band(const struct ride *r, float raw)
{
    return raw < 0 ? rb_give(raw, 110) : raw <= r->span ? raw : r->far > r->span ? r->span : r->span + rb_give(raw - r->span, 80);
}
static float ride_raw(const struct ride *r, float off) { return off < 0 ? rb_pull(off, 110) : off > r->span ? r->span + rb_pull(off - r->span, 80) : off; }
/* a spring that goes past its end by `most` at the most: thrown harder, it starts slower */
static void spr_soft(struct spr *s, float most)
{
    const float g = s->x != s->to ? (s->x > s->to ? 1 : -1) : s->v < 0 ? 1 : -1;
    for (int k = 0; k < 14; k++) {
        struct spr q = *s; float over = 0;
        for (int i = 0; i < 24; i++) { spr_step(&q, .014f); float o = (q.to - q.x) * g; if (o > over) over = o; }
        if (over <= most) return;
        s->v *= .82f;
    }
}
/* until it is in its place (1) or away (0); the last frame is the caller's. A finger that comes down has it where it is; if
 * the page is all but in its place, or leaving and somewhere else, it is not for the ride: cur_down stays and its next points are there
 * to be read */
static int ride_go(struct ride *r)
{
    const int side = r->from == PGV_RIGHT || r->from == PGV_LEFT, sg = r->from == PGV_RIGHT || r->from == PGV_BOTTOM ? 1 : -1;
    struct spr s = spr_make(r->off, 0, .42f, .80f), lag = spr_make(r->lag, 0, .15f, 1); struct fling tr = { .lo = -1e6f, .hi = 1e6f };
    struct pkt p; double last = now_ms() - 16; float g0 = ride_raw(r, r->off);
    int held = r->held && cur_down, c0 = side ? cur_x : cur_y, lc = c0, moved = held, first = 1, aim = !held, hurry = 0, new = 1;
    s.v = r->v; r->t0 = now_ms(); if (held) fl_press(&tr, c0);
    for (;;) {
        int got = hurry ? 0 : read_pkt(&p, held && !new ? 15 : 0); while (got && p.down && !fake_home_req && read_pkt(&p, 0)) {}
        const int c = side ? cur_x : cur_y;
        if (held) {
            if (c != lc) {
                if (first && abs(c - lc) > 6) lag.x -= sg * (c - lc);          /* it moved before we looked: no jump */
                first = 0; fl_drag(&tr, lc = c); if (abs(c - c0) > 4) moved = 1;
            }
            if (!cur_down) {             /* let go: by where it would get to with that speed. A mere tap changes nothing */
                fl_lift(&tr); held = 0; aim = 1; s.x = r->off; s.v = 0;
                if (moved) { float v = s.v = -tr.vel * 1000 * sg; r->open = !(r->off > 12 && v > -300 && (v > 550 || r->off + .13f * v > r->thr)); }
            }
        } else if (got && p.down) {
            if (r->open && fabsf(s.x) < 14) { hurry = 1; spr_kind(&s, .10f, 1); }
            else if (!r->open && (sg > 0 ? s.x - c : c - ((side ? W : H) - s.x)) > 12) { hurry = 1; spr_kind(&s, .16f, 1); }      /* beside a page that is leaving: it is for what is beneath */
            else { held = 1; moved = 0; first = 1; c0 = lc = c; g0 = ride_raw(r, s.x); lag.x = lag.v = 0; r->thr = r->span * .5f; fl_press(&tr, c); }
        }
        if (aim) {
            aim = 0; r->t0 = now_ms(); s.to = r->open ? 0 : r->far;
            if (r->open) spr_kind(&s, .42f, .80f); else if (r->far > r->span) spr_kind(&s, .36f, 1); else spr_kind(&s, .40f, .82f);
            spr_soft(&s, r->open ? 14 : 10);
        }
        float dt = mo_dt(&last); int m = 1;
        if (held) { int l = spr_tick(&lag, dt, .5f); float o = ride_band(r, g0 + sg * (c - c0)) + lag.x; new = l || o != r->off; r->off = o; }
        else { m = spr_tick(&s, dt, .5f); r->off = s.x; new = 1; if (!r->open && r->far > r->span && s.x >= r->span) m = 0; }
        r->held = held; r->v = held ? 0 : s.v;
        if (!m) break;
        if (r->idle && r->idle(r)) new = 1;
        if (!new) continue;
        if (r->draw) r->draw(r); else { cover_at(fr0, r->under, r->sheet, r->from, r->off, r->span); win_present(); }
    }
    r->off = r->open ? 0 : r->span; r->v = 0;
    return r->open;
}
/* what the player shows, without the arrow or the bar that ByOS puts over it */
static void shot(uint16_t *d)
{
    memcpy(d, visible(), HM_FRAME_BYTES);
    if (st->ov_saved) for (uint32_t r = 0; r < st->ov_uh; r++)
        memcpy(d + (st->ov_uy + r) * W + st->ov_ux, st->ov_under + r * st->ov_uw, st->ov_uw * 2);
}
static int capture(int ms) { cmd('C'); double t = now_ms(); while (!st->capture && now_ms() - t < ms) msleep(2); if (!st->capture) lg("captura no disponible"); return st->capture; }

/* ------------------------------------------------------------------ reproductor desde un borde */
static int np_from_edge(const uint16_t *under, int from, int start);      /* nowui.inc.c */
/* Now Playing (ours) from a side, with the finger: dir PGV_RIGHT, PGV_LEFT, PGV_TOP (or PGV_BOTTOM). When it is closed what was
 * under it is there again */
static void player_from_edge(int dir, int start)
{
    static uint16_t *under; if (!under) under = lazy_alloc((void **)&under, HM_FRAME_BYTES, 0);
    if (!under) { drain_until_up(); return; }
    if (launcher_on) render_launcher(under, now_ms()); else shot(under);
    have_under = 0; st->ov_on = 0; ov_cur = 0;
    if (!launcher_on && !capture(200)) return;
    int home = np_from_edge(under, dir, start);
    if (home && !launcher_on) { nav_start(NAV_HOME); nav_wait(3000); if (!launcher_resume()) cmd('R'); return; }
    if (launcher_on) launcher_present(); else cmd('R');
}

/* ------------------------------------------------------------------ HiBy's own Now Playing, as a sheet */
static const uint16_t *hs_live(const uint16_t *kept) { return nav_done && nav_ok ? fr1 : kept; }      /* the real screen as soon as it is there */
static void hs_out(struct ride *r) { cover_at(fr0, r->open ? r->under : hs_live(r->under), r->sheet, r->from, r->off, r->span); win_present(); }
/* cerrar Now Playing (hacia abajo); home = ir al inicio en vez de a la pantalla anterior */
static void sheet_close(int interactive, int home)
{
    shot(img_sheet);
    memcpy(img_cache_plane, img_sheet, sizeof img_sheet); have_cache_plane = 1;
    /* debajo: la pantalla desde la que se abrio con el gesto; si no se conoce, el inicio */
    if (!have_cache_home) for (int i = 0; i < W * H; i++) img_cache_home[i] = 0;
    const uint16_t *under = (!home && have_under) ? img_under : img_cache_home;
    st->ov_on = 0; ov_cur = 0;
    if (!capture(200)) return;
    nav_start(home ? NAV_HOME : NAV_BACK);
    struct ride r = { .from = PGV_BOTTOM, .span = H, .open = interactive, .held = interactive, .far = H + 40, .thr = 130, .under = under, .sheet = img_sheet, .draw = hs_out };
    if (ride_go(&r)) {                                 /* no llega: la hoja vuelve arriba */
        /* el reproductor ya esta volviendo atras: hay que deshacerlo */
        memcpy(fr0, img_sheet, HM_FRAME_BYTES); present();
        nav_wait(2500);
        uint32_t c = st->cap_frames;
        inj_swipe(300, 240, 30, 240, 5, 60);
        settle(c, 700, 150);
        if (!is_plane(fr1)) memcpy(fr1, img_sheet, sizeof img_sheet);
        cmd('R');
        return;
    }
    memcpy(fr0, hs_live(under), HM_FRAME_BYTES); present();
    nav_wait(3000);
    if (launcher_resume()) { if (!sp_on && !hud_active) mem_trim("inicio"); }   /* de vuelta al inicio: lienzos al sistema ya */
    else cmd('R');
}

/* ------------------------------------------------------------------ multitarea */
#include "deck.inc.c"
static void player_card(uint16_t *d)
{
    if (np_card(d)) return;                 /* la pagina real de Reproduciendo (nowui) */
    static uint16_t cov[NP_COVER * NP_COVER]; struct np_info ni; int cok = 0;
    npx_snapshot(&ni, cov, &cok);
    for (int i = 0; i < W * H; i++) d[i] = rgb(22, 22, 24);
    if (cok) npx_blit_cover(d, cov, 40, 70, 240, 16);
    else { int a = app_by_id("nowplaying"); if (a >= 0) blit_scaled(d, &apps[a].icon[2], W / 2 - 64, 120, 128, 128, 255); }
    const char *ti = ni.source && ni.title[0] ? ni.title : tr("Reproduciendo");
    int sz = 22; while (sz > 14 && tw_n(ti, sz, -1) > W - 60) sz--;
    draw_text(d, 30, 352, ti, sz, 0xFFFF, W - 60, 0, H);
    if (ni.source && ni.artist[0]) draw_text(d, 30, 384, ni.artist, 18, rgb(200, 200, 206), W - 60, 0, H);
}

/* from HiBy's Now Playing, up from its bar: its window goes to the icon of Now Playing, like any other app */
static void plane_home_body(int sy)
{
    uint16_t *plane = img_sheet, *home = img_base, *soft = img_under; const int self = app_by_id("nowplaying");
    shot(plane); V.hidden_app = self;
    if (launcher_enabled) render_launcher(home, now_ms()); else if (have_cache_home) memcpy(home, img_cache_home, HM_FRAME_BYTES); else memset(home, 0, HM_FRAME_BYTES);
    glass_blur(home, soft, DK_LIGHT, 256, 0, H); have_under = 0;
    st->ov_on = 0; ov_cur = 0;
    if (!capture(200)) return;
    dk_begin(home, soft, plane, self); dk.player_first = 1;
    int r = dk_drag(cur_x, sy), q = SW_HOME;
    if (r == DK_DECK) q = dk_run(1); else if (r == DK_BACK) { dk_back(); q = SW_APP; }
    if (q == SW_APP || q == SW_PLAYER) { cmd('R'); return; }
    lg("Now Playing -> inicio");
    nav_start(NAV_HOME);
    if (q == SW_CLOSED) { V.hidden_app = -1; if (launcher_enabled) render_launcher(home, now_ms()); home_reveal(home, soft, 0); } else dk_home(0);
    nav_wait(3000);
    if (!launcher_resume()) cmd('R');
}
static void plane_home_drag(int sy) { hb_block++; plane_home_body(sy); hb_block--; V.hidden_app = -1; }

/* from one of HiBy's own pages (Tidal, Qobuz, its settings) */
static void app_switch_gesture_body(int sy, int sx);
static void app_switch_gesture(int sy, int sx) { hb_block++; app_switch_gesture_body(sy, sx); hb_block--; }
static void app_switch_gesture_body(int sy, int sx)
{
    uint16_t *app = img_sheet, *home = img_base, *soft = img_under;
    memcpy(app, visible(), HM_FRAME_BYTES);
    if (st->ov_saved) for (uint32_t r = 0; r < st->ov_uh; r++)
        memcpy(app + (st->ov_uy + r) * W + st->ov_ux, st->ov_under + r * st->ov_uw, st->ov_uw * 2);
    V.hidden_app = last_app;
    if (launcher_enabled) render_launcher(home, now_ms()); else if (have_cache_home) memcpy(home, img_cache_home, HM_FRAME_BYTES); else memset(home, 0, HM_FRAME_BYTES);
    glass_blur(home, soft, DK_LIGHT, 256, 0, H); have_under = 0;
    st->ov_on = 0; ov_cur = 0;
    cmd('C');
    double tc = now_ms(); while (!st->capture && now_ms() - tc < 400) msleep(2);
    if (!st->capture) { lg("gesto: sin captura en 400 ms"); return; }
    dk_begin(home, soft, app, last_app);
    int r = dk_drag(sx, sy);
    if (r == DK_BACK) { dk_back(); cmd('R'); return; }
    if (r == DK_DECK) {
        lg("multitarea"); r = dk_run(1);
        if (r == SW_APP) { cmd('R'); lg("multitarea: donde estabas"); return; }
        nav_start(NAV_HOME);
        if (r == SW_HOME) dk_home(0);
        else if (r == SW_CLOSED) { V.hidden_app = -1; if (launcher_enabled) render_launcher(home, now_ms()); home_reveal(home, soft, 0); last_app = -1; }
        else np_app_run(home, -1, -1);                   /* Now Playing: the app of HiBy closes (one at a time) */
    } else { lg("gesto: inicio"); nav_start(NAV_HOME); dk_home(0); }
    nav_wait(3000);
    if (!launcher_resume()) cmd('R');
}

/* ------------------------------------------------------------------ atras (estilo Xiaomi / Android) */
/* Burbuja oscura que nace del borde siguiendo al dedo (perfil de campana, bordes suaves) con
 * una flecha que se marca al pasar el umbral. Al soltar armada: la pantalla anterior entra
 * con transicion completa (la actual sale hacia el lado del gesto, la nueva con paralaje).
 * Solo se redibujan las filas de la burbuja (present_rows): el coste por fotograma es minimo. */
#define BK_HH 96          /* media altura de la burbuja */
#define BK_WMAX 34.f      /* ancho maximo */
#define BK_ARM 64         /* recorrido del dedo para armar */
static void back_bubble(uint16_t *d, int right, int cy, float w, float arrow, int armed)
{
    if (w < 0.5f) return;
    for (int y = cy - BK_HH; y <= cy + BK_HH; y++) {
        if (y < 30 || y >= H) continue;
        float t = (y - cy) / (float)BK_HH, prof = 0.5f + 0.5f * cosf(3.14159f * t);
        float ww = w * prof; int full = (int)ww; float frac = ww - full;
        uint16_t *row = d + y * W;
        for (int i = 0; i <= full && i < W; i++) {
            int x = right ? W - 1 - i : i;
            /* gris translucido: oscurece lo claro y aclara lo oscuro (se ve sobre cualquier fondo) */
            int k = i < full ? 26 : (int)(26 * frac);
            uint16_t q = row[x];
            int r = ((q >> 11) * (32 - k) + 7 * k) >> 5, g = (((q >> 5) & 63) * (32 - k) + 15 * k) >> 5, bl = ((q & 31) * (32 - k) + 8 * k) >> 5;
            row[x] = (uint16_t)(r << 11 | g << 5 | bl);
        }
    }
    if (w > 10 && arrow > 0.02f) {             /* flecha "<" o ">" (apunta al borde) */
        float ax = w * 0.52f; int a = (int)(255 * arrow); if (a > 255) a = 255;
        uint16_t col = armed ? 0xFFFF : rgb(200, 200, 205);
        for (int i = 0; i <= 7; i++) {
            float fx = ax - 3.5f + i * 0.55f;
            float x = right ? W - 1 - fx : fx;
            fill_circle(d, x, cy - i, 1.15f, col, a); fill_circle(d, x, cy + i, 1.15f, col, a);
        }
    }
}
static float back_w(float dist) { return BK_WMAX * (1 - expf(-dist / 70.f)); }      /* goma */
static void back_frame(const uint16_t *old, int right, int cy, float w, float arrow, int armed, int *py0, int *py1)
{
    int y0 = cy - BK_HH - 2, y1 = cy + BK_HH + 3; if (y0 < 30) y0 = 30; if (y1 > H) y1 = H;
    int a0 = y0 < *py0 ? y0 : *py0, a1 = y1 > *py1 ? y1 : *py1;          /* union con la anterior */
    memcpy(fr0 + a0 * W, old + a0 * W, (a1 - a0) * W * 2);
    back_bubble(fr0, right, cy, w, arrow, armed);
    present_rows(a0, a1);
    *py0 = y0; *py1 = y1;
}
/* transicion de vuelta: right=0 (desde la izquierda): la actual sale hacia la derecha */
static void back_transition(const uint16_t *old, const uint16_t *neu, int right)
{
    double t0 = now_ms();
    for (;;) {
        double t = (now_ms() - t0) / 270.0; if (t > 1) t = 1;
        float e = (float)ease_out(t);
        int off = (int)(W * e);
        int tx = right ? -off : off;                       /* x de la pantalla que se va */
        int bx = right ? (W - off) / 3 : -(W - off) / 3;     /* la nueva, con paralaje */
        int k = 22 + (int)(10 * e);
        memcpy(fr0, neu, 30 * W * 2);
        for (int y = 30; y < H; y++) {
            uint16_t *dr = fr0 + y * W; const uint16_t *o = old + y * W, *n = neu + y * W;
            for (int x = 0; x < W; x++) {
                int ox = x - tx;
                if (ox >= 0 && ox < W) dr[x] = o[ox];
                else { int nx = x - bx; dr[x] = nx >= 0 && nx < W ? dim565(n[nx], k) : 0; }
            }
            int ex = right ? W + tx : tx;                  /* sombra en el borde de la que se va */
            for (int s = 1; s <= 5; s++) { int x = right ? ex + s - 1 : ex - s; if (x >= 0 && x < W) dr[x] = dim565(dr[x], 20 + s * 2); }
        }
        present();
        if (t >= 1) break;
    }
}
static void back_gesture(int right, int sx, int sy)
{
    uint16_t *old = img_sheet, *neu = img_app;
    memcpy(old, visible(), HM_FRAME_BYTES);
    if (st->ov_saved) for (uint32_t r = 0; r < st->ov_uh; r++)
        memcpy(old + (st->ov_uy + r) * W + st->ov_ux, st->ov_under + r * st->ov_uw, st->ov_uw * 2);
    have_under = 0;
    st->ov_on = 0; ov_cur = 0;
    cmd('C');
    double tc = now_ms(); while (!st->capture && now_ms() - tc < 200) msleep(2);
    if (!st->capture) return;
    memcpy(fr0, old, HM_FRAME_BYTES);
    struct pkt p; int py0 = H, py1 = 0, armed = 0, cy = sy; float w = 0, ar = 0;
    while (cur_down) {
        int got = read_pkt(&p, 0); while (got && p.down && read_pkt(&p, 0)) {}
        if (!got) { msleep(3); if (!cur_down) break; continue; }
        float dist = right ? sx - cur_x : cur_x - sx; if (dist < 0) dist = 0;
        cy = cur_y < 30 + BK_HH / 2 ? 30 + BK_HH / 2 : cur_y > H - BK_HH / 2 ? H - BK_HH / 2 : cur_y;
        armed = dist > BK_ARM; w = back_w(dist); ar = dist / BK_ARM; if (ar > 1) ar = 1;
        back_frame(old, right, cy, w, ar, armed, &py0, &py1);
        if (!p.down) break;
    }
    lg("atras: %s", armed ? "si" : "no");
    if (armed) nav_start(NAV_BACK);
    double t0 = now_ms(); float w0 = w;                   /* la burbuja se recoge */
    for (;;) {
        double t = (now_ms() - t0) / 120.0; if (t > 1) t = 1;
        back_frame(old, right, cy, w0 * (1 - (float)ease_out(t)), ar * (float)(1 - t), armed, &py0, &py1);
        if (t >= 1) break;
    }
    if (!armed) { cmd('R'); return; }
    int ok = nav_wait(1500);
    fr1_copy(neu, 0, H);
    if (launcher_enabled && !is_home(neu) && (same_page(old, neu) || is_stream_page(neu))) {
        /* no habia nada a lo que volver (raiz de la app, o la pagina intermedia de Tidal/Qobuz) */
        lg("atras: raiz de la app -> inicio");
        stream_launched = 0;
        nav_start(NAV_HOME); ok = nav_wait(5000);
        fr1_copy(neu, 0, H);
    }
    int home = is_home(neu) && launcher_enabled;
    if (home) render_launcher(neu, now_ms());
    if (ok == 1) back_transition(old, neu, right);
    if (!home || !launcher_resume()) cmd('R');
}


/* ------------------------------------------------------------------ atras en las apps propias */
/* Zona comun de "atras" (apps de HiBy y apps propias, los dos bordes): el dedo tiene que poder
 * empezar algo dentro de la pantalla (la tactil apenas da x < 6 o x > 313), y un deslizamiento
 * claramente horizontal hacia dentro tambien vale desde mas lejos. */
#define BK_EDGE 34
#define BK_WIDE 72
/* what a back gesture let go leaves for the page that goes (page_slide): speed of the finger inwards (px/s) and its bubble */
static struct { double t; float v, w, ar; int right, cy; } bk_end;
/* 0 nada; 1/2 borde izquierdo/derecho; 3/4 zona ancha izquierda/derecha; 5 arriba (centro de
 * control / reproductor, como en las apps de HiBy) */
static void own_top_gesture(int sx, int sy);               /* cc.inc.c */
static int top_gesture_off;                                /* dentro de Reproduciendo (nowui) */
static int back_zone(int sx, int sy)
{
    if (sy < G_TOP) return top_gesture_off ? 0 : (sx < W / 2 ? G.top : G.top_r) != GA_NONE ? 5 : 0;
    if (sy >= YB(456)) return 0;
    if (sx < BK_WIDE) return sx < BK_EDGE ? 1 : 3;
    if (sx >= W - BK_WIDE) return sx >= W - BK_EDGE ? 2 : 4;
    return 0;
}
/* Llamar al bajar el dedo en una app propia, con fr0 = lo que hay en pantalla. Decide si es el
 * gesto de atras (deslizar hacia dentro desde un borde), dibuja la burbuja siguiendo al dedo y
 * devuelve 1 si se solto armada (la app hace su "volver" con su transicion), -1 si era el gesto
 * pero se cancelo (toque consumido) y 0 si no era el gesto: la app sigue con el toque (cur_x,
 * cur_y, cur_down siguen al dia; si ya se solto, era un toque). */
static int app_back_gesture(int sx, int sy)
{
    int z = back_zone(sx, sy); if (!z) return 0;
    if (z == 5) {                                          /* arriba: solo si el dedo baja */
        struct pkt p; double t0 = now_ms();
        for (;;) {
            if (!cur_down) return 0;                           /* toque: para la app (su barra) */
            int dy = cur_y - sy, dx = abs(cur_x - sx);
            if (dy > 12 && dy > dx) break;
            if (dx > 24 || dy < -10 || now_ms() - t0 > 600) return 0;
            read_pkt(&p, 30);
        }
        own_top_gesture(sx, sy);
        return -1;
    }
    int right = z == 2 || z == 4, wide = z >= 3;
    struct pkt p; double t0 = now_ms(); int decided = 0;
    while (!decided) {
        if (!cur_down) return 0;
        int dx = cur_x - sx, dy = cur_y - sy, along = right ? -dx : dx;
        if (along > (wide ? 16 : 10) && along > abs(dy) * (wide ? 2 : 1.2f)) { decided = 1; break; }
        if (abs(dy) > 14 || along < -8) return 0;
        if (now_ms() - t0 > 600) return 0;                   /* quieto: pulsacion normal */
        read_pkt(&p, 30);
    }
    static uint16_t *old; if (!old) old = lazy_alloc((void **)&old, HM_FRAME_BYTES, 0);
    if (!old) { drain_until_up(); return 1; }
    memcpy(old, fr0, HM_FRAME_BYTES);
    int py0 = H, py1 = 0, armed = 0, cy = sy, lx = cur_x; float w = 0, ar = 0;
    struct fling sp = { .lo = -1e6f, .hi = 1e6f }; fl_press(&sp, lx);      /* only to know how fast the finger goes */
    while (cur_down) {
        int got = read_pkt(&p, 0); while (got && p.down && read_pkt(&p, 0)) {}
        if (cur_x != lx) fl_drag(&sp, lx = cur_x);
        float dist = right ? sx - cur_x : cur_x - sx; if (dist < 0) dist = 0;
        if (wide) dist -= 8;                                   /* el arranque ya conto */
        if (dist < 0) dist = 0;
        cy = cur_y < 30 + BK_HH / 2 ? 30 + BK_HH / 2 : cur_y > H - BK_HH / 2 ? H - BK_HH / 2 : cur_y;
        armed = dist > BK_ARM; w = back_w(dist); ar = dist / BK_ARM; if (ar > 1) ar = 1;
        if (got && !p.down) break;
        back_frame(old, right, cy, w, ar, armed, &py0, &py1);
        if (!got) msleep(3);
    }
    if (armed) {                                              /* the page goes at once; the bubble shrinks over it */
        fl_lift(&sp); memcpy(fr0, old, HM_FRAME_BYTES);
        bk_end.t = now_ms(); bk_end.v = (right ? sp.vel : -sp.vel) * 1000; bk_end.w = w; bk_end.ar = ar; bk_end.right = right; bk_end.cy = cy;
        lg("atras (app): si, %.0f px/s", bk_end.v);
        return 1;
    }
    double tc = now_ms(); float w0 = w;                       /* la burbuja se recoge */
    for (;;) {
        double t = (now_ms() - tc) / 120.0; if (t > 1) t = 1;
        back_frame(old, right, cy, w0 * (1 - (float)ease_out(t)), ar * (float)(1 - t), armed, &py0, &py1);
        if (t >= 1) break;
    }
    memcpy(fr0, old, HM_FRAME_BYTES);
    lg("atras (app): no");
    return -1;
}

/* what was being composed stays, as in kb_hide, and nothing floats over the keys: our keyboard is about to move */
static void kb_settle(void)
{
    if (kb_e) kbi_commit(kb_e, kb_cur_lay());
    kb_menu = kb_sheet = kb_sheet_h = kb_trackpad = kb_tpmode = kb_ov_on = 0; kb_tp_t = 0; kb_pressed = kb_cmp_top = -1;
}
/* A search whose next step is another page (a result, or back) leaves its keyboard on the screen: kb_stay() instead of
 * kb_hide() and kb_end(). page_slide takes it down while the pages move, as in iOS. After that step, kb_gone(). */
static int kb_stays;
static void kb_stay(void)
{
    if (kb_off >= KB_H) return;
    if (kb_pg) { kb_hide(); return; }                         /* (the page was pushed up by it: all in one go) */
    kb_settle(); kb_stays = 1;
}
/* A page that comes in from the right (from W to 0) or leaves (0 to W): the push and pop of every app, on a
 * spring. frame(under, top, off) draws both with the left edge of `top` at off. After the back gesture the
 * page leaves with the speed of the finger. A finger that comes down meanwhile does not wait for the tail of
 * the spring: it hurries, and with little left the page is put in its place. */
static void page_slide(const uint16_t *under, const uint16_t *top, int from, int to, void (*frame)(const uint16_t *, const uint16_t *, int))
{
    double t0 = now_ms(), last = t0 - 16;                     /* the first frame already moves */
    int fly = to > from && bk_end.t > 0 && t0 - bk_end.t < 400, held = cur_down, hurry = 0, go = 1;
    bk_end.t = 0;
    const int kb0 = kb_stays && kb_off < KB_H ? kb_off : KB_H, kbd = kb0 < KB_H; kb_stays = 0;
    struct spr s = spr_make(from, to, 0.40f, 1); if (fly && bk_end.v > 0) s.v = bk_end.v;
    while (go) {
        go = spr_tick(&s, mo_dt(&last), 0.7f);
        struct pollfd pf = { ts, POLLIN, 0 };
        if (go && !held && poll(&pf, 1, 0) > 0) {
            if (fabsf(s.x - to) < W / 5.f) { s.x = to; go = 0; } else if (!hurry) { hurry = 1; spr_kind(&s, 0.18f, 1); }
        }
        int off = (int)(s.x + 0.5f);
        frame(under, top, off < 0 ? 0 : off > W ? W : off);
        if (kbd) {                                            /* on its own time, or with the page if that hurries */
            double e = (now_ms() - t0 + 16) / KB_T_OPEN, pr = 1 - fabsf(s.x - to) / W; e = kb_curve(e > 1 ? 1 : e);
            kb_off = kb0 + (int)lround((KB_H - kb0) * (e > pr ? e : pr)); if (kb_off < KB_H) kb_draw_keys(fr0, -1);
        }
        double u = (now_ms() - t0) / 120;
        if (fly && u < 1) back_bubble(fr0, bk_end.right, bk_end.cy, bk_end.w * (1 - (float)ease_out(u)), bk_end.ar * (float)(1 - u), 1);
        if (fs_bar_done) win_present(); else present();
    }
    fs_bar_done = 0; if (kbd) { kb_off = KB_H; kb_spr_free(); }
}
/* A list under our keyboard that begins to scroll (from y0 on; fl_press was called when the finger came down): the
 * keyboard goes away on its own while the list follows the finger, as in iOS, and the list stays with the finger until
 * it is up. t: its f, draw and anim (scrollbar.inc.c). head(k), or 0: the head of the page on its way from the search
 * (k = 1) back to the page (0); if it moves the top of the list it is ls_shift() that keeps the rows under the finger.
 * It ends with the keyboard hidden; kb_end() is the caller's. */
static void ls_drag_kb(const struct ltouch *t, int y0, void (*head)(float k))
{
    if (kb_pg) kb_hide();                                     /* (the page was pushed up by it: all in one go) */
    struct fling *f = t->f; struct pkt p; int kh = KB_H, o0 = kb_off < kh ? kb_off : kh; double t0 = now_ms() - 11;
    kb_settle();
    kh = KB_H; if (o0 > kh) o0 = kh;
    fl_rebase(f, y0);
    for (;;) {
        double u = (now_ms() - t0) / KB_T_CLOSE; float e = u >= 1 ? 1 : (float)kb_curve(u);
        while (cur_down && read_pkt(&p, 0)) {}
        if (!f->held) fl_step(f); else if (cur_down) fl_drag(f, cur_y); else fl_lift(f);
        kb_off = o0 + (int)lround((kh - o0) * e);             /* (first: a list may end at its top, KB_Y) */
        if (head) head(1 - e);
        if (t->anim) t->anim();
        t->draw(t->u, 0); if (kb_off < kh) kb_draw_keys(fr0, -1);
        present();
        if (u >= 1) break;
    }
    kb_off = kh; kb_pg = 0; kb_spr_free();
    if (cur_down) ls_drag(t, cur_y); else fl_lift(f);
}
/* The keyboard comes up, or goes, while the page changes under it (a search field on its way to the top or back), as in
 * iOS: one movement, not one after the other. frame(k) draws the page in fr0, without the keyboard, with k (0..1) of
 * its change done. kb_begin_with() instead of kb_begin(); kb_end_with() instead of kb_hide(), before kb_end(). */
static void kb_ride(void (*frame)(float k), int to)
{
    const int from = kb_off; const double t0 = now_ms() - 16; double t;
    const int fly = bk_end.t > 0 && t0 - bk_end.t < 400; bk_end.t = 0;      /* after the back gesture: its bubble shrinks over it, as in page_slide */
    kb_ov_on = 0; kb_cmp_top = -1; kb_pg = 0;
    do {
        t = (now_ms() - t0) / KB_T_OPEN; if (t > 1) t = 1;
        const double k = kb_curve(t), u = (now_ms() - t0) / 120; kb_off = from + (int)lround((to - from) * k);
        frame((float)k); if (kb_off < KB_H) kb_draw_keys(fr0, -1);
        if (fly && u < 1) back_bubble(fr0, bk_end.right, bk_end.cy, bk_end.w * (1 - (float)ease_out(u)), bk_end.ar * (float)(1 - u), 1);
        present();
    } while (t < 1);
}
static void kb_begin_with(struct ebuf *e, void (*redraw)(uint16_t *, int), void (*frame)(float k))
{
    kb_fresh(e, fr0, redraw); kb_off = KB_H; kb_ride(frame, 0); kb_full();
}
static void kb_end_with(void (*frame)(float k))
{
    kb_settle();
    if (kb_off > KB_H) kb_off = KB_H;
    kb_ride(frame, KB_H); kb_spr_free();
}
/* the step after kb_stay() is done: if no page took the keyboard it goes now, with frame (as in kb_end_with). In any case, kb_end() */
static void kb_gone(void (*frame)(float k))
{
    kb_e = 0;                                                 /* (its text was the caller's) */
    if (kb_stays) { kb_stays = 0; kb_end_with(frame); }
    kb_end();
}
/* the top of the list went dy px down (up: < 0) with the finger or the inertia on it: the rows stay where they are on screen */
static void ls_shift(struct fling *f, int dy) { if (f->held || f->mode == 1) { f->pos += dy; f->raw0 += dy; } }
/* the ends of a list, before every use: they may change while it moves or is held (the content came, a card at the bottom
 * went, a refresh opened its gap) and what the finger holds does not jump. ls_rest: still, where it is, inside them */
static struct fling *ls_ends(struct fling *f, float lo, float hi, float dim)
{
    if (hi < 0) hi = 0;
    int ch = lo != f->lo || hi != f->hi || dim != f->dim; f->lo = lo; f->hi = hi; f->dim = dim;
    if (ch && f->held) fl_rebase(f, cur_y);
    return f;
}
static void ls_rest(struct fling *f) { fl_stop(f); float hi = fl_hi(f); if (f->pos > hi) f->pos = hi; if (f->pos < f->lo) f->pos = f->lo; }
static void ls_zero(struct fling *f) { fl_stop(f); f->pos = 0; }

/* ------------------------------------------------------------------ multitarea desde el inicio */
/* From the bar of the home, upwards: the cards of the last app and of Now Playing come up from below with the
 * finger while the home goes out of focus. Let go half way up they stay (deck.inc.c); a tap outside sends them down. */
static void launch_app(int a, int ix, int iy);
static void home_switcher(int sy)
{
    uint16_t *home = img_base, *soft = img_under; const uint16_t *page = 0;
    render_launcher(home, now_ms()); glass_blur(home, soft, DK_LIGHT, 256, 0, H); have_under = 0;
    if (last_app >= 0 && last_app == own_card_app && own_card) page = own_card;                    /* one of ByOS's apps */
    else if (last_app >= 0 && app_cache(last_app, 0)) { memcpy(img_sheet, img_app, HM_FRAME_BYTES); page = img_sheet; }
    dk_begin(home, soft, page, last_app);
    int have_app = page != 0;
    if (!page) {                                         /* no last app: Now Playing is the only card */
        if (!dk_player) dk_player = lazy_alloc((void **)&dk_player, HM_FRAME_BYTES, 0);
        if (!dk_player) return;
        player_card(dk_player); dk.pic[0] = dk_player; dk.player_first = 1;
    }
    dk_ready(0); if (have_app) dk_add_player();
    const float far = H * .78f; struct spr up = spr_make(0, 0, .13f, 1); struct pkt p; double last = now_ms() - 16; int gone = 0;
    #define HSW_FRAME() do { float u = up.x < 0 ? 0 : up.x > 1 ? 1 : up.x; dk.b.k = 32 - (int)(32 * u + .5f); \
        for (int i_ = 0; i_ < 2; i_++) dk.y[i_].x = dk.y[i_].to = (1 - up.x) * far; dk_draw(); } while (0)
    while (!gone) {
        int got = read_pkt(&p, 0); while (got && p.down && read_pkt(&p, 0)) {}
        gone = (got && !p.down) || !cur_down;
        up.to = (sy - cur_y) / 260.f; if (up.to < 0) up.to = 0; if (up.to > 1) up.to = 1 + rb_give((up.to - 1) * 260, W) / 260;
        spr_step(&up, mo_dt(&last)); HSW_FRAME();
    }
    int open = up.to > .3f || up.v > 1.7f;
    spr_kind(&up, open ? .42f : .32f, open ? .78f : 1); up.to = open;
    if (open) dk.lab.to = 1;
    for (int m = 1; m; ) { float dt = mo_dt(&last); m = spr_tick(&up, dt, .003f) | spr_tick(&dk.lab, dt, .01f); HSW_FRAME(); }
    if (!open) { launcher_present(); return; }
    lg("multitarea (inicio)");
    int r = dk_run(have_app);
    if (r == SW_APP) {                                   /* its card fills the screen: the app takes its place */
        win_full = 1; launch_app(last_app, W / 2 - L.icon / 2, H / 2 - L.icon / 2); win_full = 0; return;
    }
    if (r == SW_PLAYER) { np_app_run(home, -1, -1); launcher_present(); return; }
    if (r == SW_CLOSED) { last_app = -1; own_card_app = -1; home_reveal(home, soft, 0); launcher_present(); return; }
    dk.lab.to = 0; spr_kind(&up, .34f, 1); up.to = 0; last = now_ms() - 16;       /* back to the home: the cards go down */
    for (int m = 1; m; ) { float dt = mo_dt(&last); m = spr_tick(&up, dt, .003f) | spr_tick(&dk.lab, dt, .01f); HSW_FRAME(); }
    #undef HSW_FRAME
    launcher_present();
}

/* ------------------------------------------------------------------ despacho */
/* Llamado al empezar un toque fuera del launcher. Devuelve 1 si era un gesto del sistema. */
static int edge_dispatch(struct pkt *p, const uint16_t *v, int plane)
{
    int sx = p->x, sy = p->y, zone = 0;
    /* bordes de 24 px; atras tambien desde cerca del borde izquierdo (60 px) si el gesto es
     * claramente hacia la derecha: asi el "atras" antiguo de HiBy nunca llega a dispararse */
    int wide = 0;
    int guard = !plane && sy >= G_TOP && sy < 100 && sx >= BK_WIDE && sx < W - BK_WIDE;          /* franja de guarda del panel antiguo */
    if (sy >= YB(456)) zone = 1; else if (sy < G_TOP || guard) zone = 3; else if (sx < BK_EDGE) zone = 4; else if (sx >= W - BK_EDGE) zone = 5;
    else if (sx < BK_WIDE && G.left == GA_BACK) { zone = 4; wide = 1; }
    else if (sx >= W - BK_WIDE && G.right == GA_BACK) { zone = 5; wide = 1; }
    if (!zone) {
        if (sy >= YB(420) || sy < 44 || sx < 48 || sx >= W - 48) lg("toque cerca del borde %d,%d: sin zona", sx, sy);
        return 0;
    }
    int act = zone == 1 ? (plane ? GA_HOME : G.bottom_app) : zone == 3 ? (sx < W / 2 ? G.top : G.top_r) : zone == 4 ? G.left : G.right;
    if (zone == 1 && is_cc(v)) return 0;                     /* cerrar el centro de control: es de HiBy */
    if (act == GA_NONE && zone != 3) return 0;
    /* retener el toque hasta saber si es el gesto (alejarse del borde) o un toque normal */
    /* el dedo real suele quedarse un instante en el borde antes de deslizar: se decide por
     * tiempo (450 ms), no por numero de paquetes (con 16 paquetes, ~130 ms, se perdia) */
    static struct pkt held[64]; int nh = 0; held[nh++] = *p; int decided = 0, along = 0, across = 0;
    double t0 = now_ms();
    while (!decided && read_pkt(p, 600)) {
        if (!p->down) { decided = 1; break; }
        int dx = p->x - sx, dy = p->y - sy;
        along = zone == 1 ? -dy : zone == 3 ? dy : zone == 4 ? dx : -dx;
        across = zone == 1 || zone == 3 ? abs(dx) : abs(dy);
        if ((zone == 4 || zone == 5) && !plane && sy < 100 && dy > 16 && dy > abs(dx) * 3 / 2) {
            /* empezo junto al borde pero va hacia abajo: es el gesto de arriba (nunca el panel antiguo) */
            zone = 3; act = sx < W / 2 ? G.top : G.top_r; decided = 2; break;
        }
        if (along > (wide ? 18 : guard ? 16 : 12) && along * (wide ? 1 : 2) > across * (wide ? 2 : 1)) { decided = 2; break; }
        if ((across > 32 && across > along * 2) || along < -14) { decided = 1; break; }
        if (now_ms() - t0 > 450) { decided = 1; break; }
        if (nh < 64) held[nh++] = *p; else { decided = 1; break; }
    }
    lg("gesto borde z%d %d,%d: %s (%d/%d, %d paq, %.0f ms)", zone, sx, sy, decided == 2 ? "si" : "no", along, across, nh, now_ms() - t0);
    if (decided != 2) { for (int i = 0; i < nh; i++) fwd(&held[i]); if (p->n) fwd(p); return 1; }
    /* the boot / loading screen (boot_gate, hibyshell.c) is not an app: nothing to leave, nothing
     * to go back to, nothing to slide a panel over. The swipe is dropped whole (the part held
     * back is not sent to the player either: it is still loading) */
    if (boot_gate_up()) { lg("gesto borde z%d: pantalla de carga, se ignora", zone); drain_until_up(); return 1; }
    if (plane && zone == 1) { plane_home_drag(sy); drain_until_up(); update_overlay(); return 1; }
    if (act == GA_NONE) { drain_until_up(); return 1; }     /* arriba sin accion: nunca el panel antiguo */
    if (act == GA_BACK) back_gesture(zone == 5, sx, sy);
    else if (act == GA_HOME) app_switch_gesture(sy, sx);
    else if (act == GA_PLAYER) player_from_edge(zone == 5 ? PGV_RIGHT : zone == 4 ? PGV_LEFT : zone == 3 ? PGV_TOP : PGV_BOTTOM, zone == 5 || zone == 4 ? sx : sy);
    else if (act == GA_CC) { if (zone == 3) cc_open(sy); else { drain_until_up(); cc_open(-1); } }
    drain_until_up();
    update_overlay();
    return 1;
}
