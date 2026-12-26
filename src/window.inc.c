/* window.inc.c - the windows of the apps in motion: out of their icon and back into it, under the finger of
 * the home gesture (deck.inc.c) and as cards of the app switcher. Everything moves on springs (motion.inc.c)
 * and what the finger lets go keeps its speed. Included after launcher.inc.c. */

#ifndef BENCH_FX
/* ---- The status bar belongs to no page and to no window: its icons stay where they are over everything that moves (here and in the
 * rides of gestures.inc.c), and what goes under them is the pages without theirs. */
#define PGV_ROWS (HM_SB_H + 2)
static void mu_statusbar_body(uint16_t *d);              /* music.inc.c */
static struct { uint16_t *px; uint32_t h[2], gen; double t; uint8_t bar[2], light[2]; } pgv;      /* px: the icons of the bar on black, and the first rows of both pages without them */
static int pgv_black(const uint16_t *s) { int b = 0, n = 0; for (int y = 1; y < HM_SB_H; y += 3) for (int x = 2; x < W; x += 6) { n++; b += s[y * W + x] < 0x0841; } return b * 100 >= n * 70; }
/* Where the icons are, or have been in the last bars: a page that is on its way may have been painted with the minute of before, and
 * its figures have to go with the rest. One byte for each pixel, after the strips: how many bars more it counts */
#define PGV_AGE 4
static uint8_t *pgv_seen(void) { return (uint8_t *)(pgv.px + 3 * PGV_ROWS * W); }
static int pgv_load(void)
{
    if (!pgv.px) { if (!(pgv.px = lazy_alloc((void **)&pgv.px, 3 * PGV_ROWS * W * 2 + HM_SB_H * W, 1))) return 0; pgv.h[0] = pgv.h[1] = 0; pgv.t = 0; }
    sbl_sample();
    double t = now_ms(); if (pgv.t > 0 && pgv.gen == sbl_gen && t - pgv.t < 3000) return 1;
    const int newer = pgv.gen != sbl_gen; uint8_t *m = pgv_seen(); pgv.gen = sbl_gen; pgv.t = t;
    mu_statusbar_body(pgv.px);
    if (!pgv_black(pgv.px) || !has_statusbar(pgv.px)) { const uint16_t *s = sb_source(); if (pgv_black(s)) memcpy(pgv.px, s, HM_SB_H * W * 2); else memset(pgv.px, 0, HM_SB_H * W * 2); }
    buds_sb_draw(pgv.px);
    for (int i = 0; i < HM_SB_H * W; i++) if (pgv.px[i]) m[i] = PGV_AGE; else if (newer && m[i]) m[i]--;
    return 1;
}
/* a movement that something else interrupts, with movements of its own (the lock screen: lk_run): what it was using, and back */
struct pgv_kept { uint16_t *s; uint32_t h[2]; uint8_t bar[2], light[2]; };
static void pgv_keep(struct pgv_kept *k)
{
    k->s = pgv.px ? malloc(2 * PGV_ROWS * W * 2) : 0; if (!k->s) return;
    memcpy(k->s, pgv.px + PGV_ROWS * W, 2 * PGV_ROWS * W * 2); memcpy(k->h, pgv.h, sizeof k->h); memcpy(k->bar, pgv.bar, sizeof k->bar); memcpy(k->light, pgv.light, sizeof k->light);
}
/* the first rows of a page without the icons that are painted in them (i: 0 the page behind, 1 the one that moves). On the home it is
 * what they were painted on (sb_last); under the player's plain bar, the colour of the page up to the top (statusbar_tint); in any other,
 * across each icon, from what is at its left to what is at its right */
static const uint16_t *pgv_strip(int i, const uint16_t *page)
{
    uint16_t *s = pgv.px + (i + 1) * PGV_ROWS * W; const uint32_t h0 = sbl_hash(page); uint32_t h = h0;
    for (int x = 0; x < W; x += 8) h = (h ^ page[(HM_SB_H + 1) * W + x]) * 16777619u;      /* (that row gives the colour of the bar) */
    if (h == pgv.h[i]) return s;
    pgv.h[i] = h; memcpy(s, page, PGV_ROWS * W * 2);
    if (h0 == sb_last.h) { memcpy(s, sb_last.bg, sizeof sb_last.bg); pgv.bar[i] = sb_last.ink > 24; pgv.light[i] = 0; return s; }
    const int tint = statusbar_tint(s);
    if (tint) {
        int some = 0; for (int k = 0; k < HM_SB_H * W && some < 24; k++) some += page[k] > 0x0841;
        for (int y = 0; y < HM_SB_H; y++) if (tint > 1) memcpy(s + y * W, page + (HM_SB_H + 1) * W, W * 2); else memset(s + y * W, 0, W * 2);
        pgv.bar[i] = some >= 24; pgv.light[i] = tint == 3;
        return s;
    }
    int ink = 0, seen = 0, dark = 0;
    for (int y = 0; y < HM_SB_H; y++) {
        const uint16_t *ic = pgv.px + y * W; const uint8_t *m = pgv_seen() + y * W; uint16_t *r = s + y * W;
        for (int x = 0; x < W; x++) {
            if (!m[x]) continue;
            int a = x > 0 ? x - 1 : 0, b = x + 1; while (b < W && (m[b] || (b + 1 < W && m[b + 1]))) b++;
            if (b < W) b++;
            uint16_t l = r[a > 0 ? a - 1 : b < W ? b : W - 1], q = r[b < W ? b : a > 0 ? a - 1 : 0];
            for (int k = a; k < b; k++) {
                uint16_t v = mix565(q, l, (unsigned)((k - a + 1) * 255 / (b - a + 1)));
                if ((ic[k] >> 5 & 63) > 40) { int e = lum(r[k]) - lum(v); ink++; if (abs(e) > 30) { seen++; dark += e < 0; } }
                r[k] = v;
            }
            x = b;
        }
    }
    pgv.bar[i] = seen * 2 >= ink && ink; pgv.light[i] = dark * 2 > seen;
    if (!pgv.bar[i]) {                                   /* a page without the bar */
        memcpy(s, page, PGV_ROWS * W * 2);
        int n = 0, l = 0; for (int k = 7; k < HM_SB_H * W; k += 13) { n++; l += lum(s[k]); }
        pgv.light[i] = l > n * 146;
    }
    return s;
}
/* the icons over columns [xa, xb) of the rows [ya, yb) of a finished frame, k of 32 of them; dark: over a light page */
static void pgv_icons_in(uint16_t *d, int ya, int yb, int xa, int xb, int k, int dark)
{
    if (k <= 0) return;
    for (int y = ya; y < yb; y++) {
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
static void pgv_icons(uint16_t *d, int xa, int xb, int k, int dark) { pgv_icons_in(d, 0, HM_SB_H, xa, xb, k, dark); }

/* what is behind the windows of a movement and the page of the one that moves: their first rows without the icons (0: as they are),
 * if they have the bar and if it is a light page; and where that window is in this frame (w 0: nowhere) */
static struct { const uint16_t *home, *page, *back, *top; uint8_t bar[2], light[2]; float x, y, w, h, r; } wb;
/* (after pgv_keep.) The strips may be somewhere else now, or not be there any more: then the pages go with their own icons */
static void pgv_return(struct pgv_kept *k)
{
    if (k->s && pgv_load()) {
        memcpy(pgv.px + PGV_ROWS * W, k->s, 2 * PGV_ROWS * W * 2); memcpy(pgv.h, k->h, sizeof k->h); memcpy(pgv.bar, k->bar, sizeof k->bar); memcpy(pgv.light, k->light, sizeof k->light);
        if (wb.back) wb.back = pgv.px + PGV_ROWS * W; if (wb.top) wb.top = pgv.px + 2 * PGV_ROWS * W;
    } else wb.back = wb.top = 0;
    free(k->s); k->s = 0;
}
/* before the first frame. home 0: the same as it was; page 0: there is none */
static void win_bars(const uint16_t *home, const uint16_t *page)
{
    pgv.t = 0; const int ok = pgv_load();                /* (the icons of this moment: the pictures have just been made) */
    if (home || !ok) { wb.home = home; wb.back = ok ? pgv_strip(0, home) : 0; wb.bar[0] = pgv.bar[0]; wb.light[0] = pgv.light[0]; }
    wb.page = page; wb.top = ok && page ? pgv_strip(1, page) : 0; wb.bar[1] = wb.top ? pgv.bar[1] : wb.bar[0]; wb.light[1] = wb.top ? pgv.light[1] : wb.light[0]; wb.w = 0;
}
/* the first rows of what is behind change places with those without icons, and back */
static void win_swap(uint16_t *home)
{
    if (!wb.back || home != wb.home) return;
    uint16_t *s = pgv.px + PGV_ROWS * W; for (int i = 0; i < HM_SB_H * W; i++) { uint16_t t = home[i]; home[i] = s[i]; s[i] = t; }
}
static void win_at(const uint16_t *page, float x, float y, float w, float h, float r) { if (page == wb.page) { wb.x = x; wb.y = y; wb.w = w; wb.h = h; wb.r = r; } }
#else
static struct { const uint16_t *page, *top; } wb;
#define win_at(...) ((void)0)
#endif
/* a page (full-screen picture) as a window at (x, y), w x h with corners of radius r: as wide as the window and
 * cut below, never squeezed; smooth at any size and place */
static void win_page(uint16_t *d, const uint16_t *page, float x, float y, float w, float h, float r, int alpha)
{
    float sc = w / W; if (h / H > sc) sc = h / H; if (sc < .02f) return;
    int sw = (int)(w / sc + .5f), sh = (int)(h / sc + .5f); if (sw > W) sw = W; if (sh > H) sh = H; if (sw < 2 || sh < 2) return;
    int full = w > W - .6f && h > H - .6f;
    layer_bar = wb.page == page ? wb.top : 0; layer_top = full && !layer_bar ? 0 : HM_SB_H;
    layer_blit(d, page, (W - sw) / 2, 0, sw, sh, r / sc, x + w / 2, y + h / 2, w / sw, h / sh, alpha, 0, 0, H);
    layer_top = 0; layer_bar = 0; win_at(page, x, y, w, h, r);
}

#ifndef BENCH_FX
struct win { float cx, cy, w, h, vx, vy, vw; };          /* centre and size of a window; speeds in px/s */
#define WIN_R 30                         /* its corners in flight; the panel's own are square, so at full size they go */
static float win_r(float w)
{
    float iw = L.icon, u = (w - iw) / (W - iw); if (u < 0) u = 0; if (u > 1) u = 1;
    float q = (1 - u) * (1 - u), c = (1 - u) * 9; if (c > 1) c = 1;
    return .2237f * w * q + WIN_R * (1 - q) * c;         /* in the icon: the icon's own corners */
}

/* its height for its width: a page from u1 up, square like the icon from a tenth down */
static float win_h(float w, float u1)
{
    float u = ((w - L.icon) / (W - L.icon) - .1f) / (u1 - .1f); if (u < 0) u = 0; if (u > 1) u = 1;
    return w * (1 + ((float)H / W - 1) * u * u * (3 - 2 * u));
}

/* ---- what is behind the windows: the home, k of 32 clear: towards black, or towards `soft` (the home blurred) */
struct wback { const uint16_t *home, *soft; int k; };
static void back_row(uint16_t *d, const struct wback *b, int y, int xa, int xb)
{
    if (xb <= xa) return;
    int o = y * W + xa; const uint16_t *h = (y < HM_SB_H && wb.back && b->home == wb.home ? wb.back : b->home) + o;
    if (b->soft) mix_row(d + o, b->soft + o, h, xb - xa, b->k); else dim_buf(d + o, h, xb - xa, b->k);
}
/* the whole screen but what the window (x, y, w, h, corners r) will cover; w = 0: all of it */
static void back_draw(uint16_t *d, const struct wback *b, float x, float y, float w, float h, float r)
{
    int ya = (int)ceilf(y) + 1, yb = (int)floorf(y + h) - 1, ra = (int)ceilf(y + r) + 1, rb = (int)floorf(y + h - r) - 1;
    int xa = ((int)ceilf(x) + 2) & ~1, xb = (int)floorf(x + w - 1) & ~1, ca = ((int)ceilf(x + r) + 2) & ~1, cb = (int)floorf(x + w - r - 1) & ~1;
    if (xa < 0) xa = 0; if (ca < 0) ca = 0; if (xb > W) xb = W; if (cb > W) cb = W;
    for (int yy = 0; yy < H; yy++) {
        int in = w > 0 && yy >= ya && yy < yb, mid = yy >= ra && yy < rb, l = mid ? xa : ca, m = mid ? xb : cb;
        if (!in || l >= m) { back_row(d, b, yy, 0, W); continue; }
        back_row(d, b, yy, 0, l); back_row(d, b, yy, m, W);
    }
}

/* where the icon of an app is on the home as it is now (its centre); 0: not on the page in view nor in the dock */
static int app_spot(int a, float *cx, float *cy)
{
    int x = 0, y = 0, in = 0;
    if (a >= 0) {
        for (int i = 0; i < L.dn; i++) if (L.dock[i] == a) { dock_xy(i, L.dn, &x, &y); in = 1; }
        for (int i = 0; i < L.pn[cur_page]; i++) if (L.page[cur_page][i] == a) { cell_xy(i, &x, &y); in = 1; }
    }
    *cx = in ? x + L.icon / 2.f : W / 2.f; *cy = in ? y + L.icon / 2.f : H / 2.f;
    return in;
}

/* one frame of a window on its way to or from the icon of app a: the closer to it, the more of the icon is seen
 * and the less of the page */
static void win_frame(uint16_t *d, const struct wback *b, const uint16_t *page, int a, const struct win *q, int alpha)
{
    float iw = L.icon, w = q->w, h = q->h < w ? w : q->h, x = q->cx - w / 2, y = q->cy - h / 2, r = win_r(w);
    float ia = a >= 0 && a < NAPPS ? (W * .47f - w) / (W * .47f - iw * 1.4f) : 0; if (ia > 1) ia = 1;
    int only = ia >= 1;                                  /* nothing of the page is left */
    if (alpha < 255 || only) back_draw(d, b, 0, 0, 0, 0, 0); else back_draw(d, b, x, y, w, h, r);
    if (!only) win_page(d, page, x, y, w, h, r, alpha);
    if (ia > 0) {
        const struct sprite *ic = &apps[a].icon[2]; if (!ic->w) ic = &apps[a].icon[sz_idx()];
        if (ic->w) blit_xy(d, ic, q->cx, q->cy, 0, w / ic->w, h / ic->h, ia >= 1 ? alpha : (int)(alpha * ia), 32);
    }
}

/* a frame of windows: its first rows are not a status bar to be coloured (statusbar_tint) */
static void win_present(void) { sb_raw = 1; dirty_y0 = dirty_y1 = 0; present(); sb_raw = 0; }
/* the same with the icons of the bar over it. If only one of the two pages has them they come and go with the size of the window; over a
 * light page they are black, inside the window */
static void win_show(void)
{
    if (wb.back && pgv_load()) {
        float u = (wb.w / W - .62f) / .38f; if (u < 0) u = 0; if (u > 1) u = 1;
        const int k = wb.bar[0] == wb.bar[1] ? 32 * wb.bar[0] : (int)(32 * (wb.bar[1] ? u : 1 - u) + .5f);
        if (wb.light[0] == wb.light[1] || wb.w <= 0) pgv_icons(fr0, 0, W, k, wb.light[0]);
        else for (int y = 0; y < HM_SB_H; y++) {
            const float t = y + .5f - wb.y, v = wb.r - t; int a = W, b = W;
            if (t > 0 && t < wb.h) { const float in = v > 0 ? wb.r - sqrtf(wb.r * wb.r - v * v) : 0; a = (int)ceilf(wb.x + in); b = (int)floorf(wb.x + wb.w - in); if (a < 0) a = 0; if (b > W) b = W; if (b < a) a = b = W; }
            pgv_icons_in(fr0, y, y + 1, 0, a, k, wb.light[0]); pgv_icons_in(fr0, y, y + 1, a, b, k, wb.light[1]); pgv_icons_in(fr0, y, y + 1, b, W, k, wb.light[0]);
        }
    }
    wb.w = 0; win_present();
}

/* ---- a window flies home and lands in the icon of app a (its centre (tx, ty); there = 0: the app has no icon in
 * view, it goes away in the middle), with the place, the size and the speed that q says. soft: the blurred home
 * behind it at the start (0: the home dimmed). hand: the home comes right after this: the last of the bounce is
 * left to the icon's own springs there (hi_land), and the home already answers the finger meanwhile.
 * side: another card that goes away at the left (the switcher's), sx its centre. */
static struct { const uint16_t *pic; int w, h; float cx, cy; } win_side;
static void win_home(const uint16_t *home, const uint16_t *soft, const uint16_t *page, int a, struct win q, float tx, float ty, int there, int hand, void (*idle)(void))
{
    #define VLIM(v) ((v) > 2800 ? 2800 : (v) < -2800 ? -2800 : (v))
    float iw = there ? L.icon : W * .3f;
    struct spr x = spr_make(q.cx, tx, .40f, .76f), y = spr_make(q.cy, ty, .40f, .74f), w = spr_make(q.w, iw, .39f, there ? .72f : .9f);
    x.v = VLIM(q.vx); y.v = VLIM(q.vy); w.v = VLIM(q.vw);
    #undef VLIM
    struct wback b = { home, soft, 0 }; const int k0 = soft ? 0 : 22;
    double last = 0; float t = 0; int side = win_side.pic != 0;
    win_bars(home, page);
    for (;;) {
        float dt = mo_dt(&last); if (dt > .034f && t < .06f) dt = .034f; t += dt;                /* the first frames count: they never jump */
        int m = spr_tick(&x, dt, .4f) | spr_tick(&y, dt, .4f) | spr_tick(&w, dt, .4f);
        float e = t / .30f; if (e > 1) e = 1; e = e * e * (3 - 2 * e);
        b.k = k0 + (int)((32 - k0) * e + .5f);
        struct win f = { x.x, y.x, w.x < 8 ? 8 : w.x, 0, 0, 0, 0 }; f.h = there ? win_h(f.w, .5f) : f.w * H / W;
        if (hand && there && e >= 1 && f.w < iw * 1.2f && fabsf(x.x - tx) < 12 && fabsf(y.x - ty) < 14) {
            hi_land.a = a; hi_land.dx = x.x - tx; hi_land.dy = y.x - ty; hi_land.k = f.w / iw; hi_land.t = now_ms();
            hi_land.vx = x.v; hi_land.vy = y.v; hi_land.vk = w.v / iw;
            break;
        }
        float al = there ? 1 : (f.w - iw) / (W * .22f); if (al > 1) al = 1; if (al < 0) al = 0;
        win_frame(fr0, &b, page, there ? a : -1, &f, (int)(255 * al));
        if (side) {
            float s = 1 - t / .16f; if (s <= 0) side = 0;
            else { layer_pitch = win_side.w; layer_blit(fr0, win_side.pic, 0, 0, win_side.w, win_side.h, win_r((float)win_side.w), win_side.cx - 60 * (1 - s), win_side.cy, 1, 1, (int)(255 * s), 0, 0, H); layer_pitch = W; }
        }
        win_show();
        if (!m && e >= 1) break;
        if (idle) idle();
    }
    win_side.pic = 0;
}

/* ---- what the next app opens out of when it is not its icon: a picture already on the screen (a widget), w x h at
 * (x, y) with corners of radius r. Whoever sets it clears it after launch_app. */
static struct { const uint16_t *pic; int w, h; float x, y, r; } win_src;
#define WIN_SP ((win_src.w + 1) & ~1)    /* its rows in the copy: layer_blit wants them even */
static uint16_t *win_src_copy(void)
{
    uint16_t *c = win_src.pic ? malloc((size_t)WIN_SP * win_src.h * 2) : 0;
    if (c) for (int y = 0; y < win_src.h; y++) { uint16_t *o = c + y * WIN_SP; memcpy(o, win_src.pic + y * win_src.w, win_src.w * 2); o[WIN_SP - 1] = o[win_src.w - 1]; }
    return c;
}
/* a window that grows out of it (u: 0 there, 1 the whole screen), the picture stretched over the page until it is gone */
static void win_grow(uint16_t *d, const struct wback *b, const uint16_t *page, const uint16_t *pic, float u)
{
    float x = win_src.x * (1 - u), y = win_src.y * (1 - u), w = win_src.w + (W - win_src.w) * u, h = win_src.h + (H - win_src.h) * u;
    float c = (1 - u) * 9, r = (win_src.r + (WIN_R - win_src.r) * u) * (c > 1 ? 1 : c), kx = w / win_src.w, ky = h / win_src.h, al = 1 - u * 2.4f;
    back_draw(d, b, x, y, w, h, r); win_page(d, page, x, y, w, h, r, 255);
    if (al <= 0) return;
    layer_pitch = WIN_SP;
    layer_blit(d, pic, 0, 0, win_src.w, win_src.h, r / (kx < ky ? kx : ky), x + w / 2, y + h / 2, kx, ky, (int)(255 * al), 0, 0, H);
    layer_pitch = W;
}

/* ---- every ByOS app opens and closes with these two. home: the home screen without the app's icon
 * (render_launcher with V.hidden_app); page: the app's first (or last) picture; (ix, iy): the corner of its icon when
 * it opens (when it closes its place is looked up again: the app may have changed the size of the icons).
 * The window is square like the icon at first and stretches down as it opens. */
static int win_full;                     /* the app's card already fills the screen (app switcher): the page takes its place */
/* the app covers the home, that goes back to its icons beneath: there is where the app will close */
static void win_opened(void) { widgets_on = 0; V.scroll = cur_page * W; }
/* open: 1 out of its icon, 0 back into it. idle: work to do between frames (0: none) */
static void app_zoom(const uint16_t *home, const uint16_t *page, int ix, int iy, int open, void (*idle)(void))
{
    if (!open) {
        struct win q = { W / 2.f, H / 2.f, W, H, 0, 0, 0 }; float tx, ty; int there = app_spot(last_app, &tx, &ty);
        hb_after = now_ms() + 1e9;                                   /* the home bar goes with the app */
        win_home(home, 0, page, last_app, q, tx, ty, there, 1, idle);
        return;
    }
    if (win_full) {
        win_full = 0;                    /* a short dissolve, in place (page may be any of the shared buffers) */
        win_bars(fr0, page); uint16_t *s = wb.back && wb.top ? pgv.px + PGV_ROWS * W : 0;      /* (the bar's rows of what is on the screen, without the icons) */
        for (int k = 0; k < 5; k++) {
            for (int y = 0; y < H; y++) if (s && y < HM_SB_H) { mix_row(s + y * W, s + y * W, wb.top + y * W, W, 13); memcpy(fr0 + y * W, s + y * W, W * 2); } else mix_row(fr0 + y * W, fr0 + y * W, page + y * W, W, 13);
            if (k > 1) { wb.bar[0] = wb.bar[1]; wb.light[0] = wb.light[1]; }
            win_show();
        }
        pgv.h[0] = 0; memcpy(fr0, page, HM_FRAME_BYTES); present();
        win_opened();
        return;
    }
    float iw = L.icon, icx = ix + iw / 2, icy = iy + iw / 2; double last = 0;
    struct spr e = spr_make(0, 1, .39f, .92f); struct wback b = { home, 0, 32 };
    uint16_t *pic = win_src_copy();
    win_bars(home, page);
    for (;;) {
        float dt = mo_dt(&last); if (dt > .034f && e.x < .05f) dt = .034f;
        int m = spr_tick(&e, dt, .003f);
        float u = e.x > 1 ? 1 : e.x, w = iw + (W - iw) * u, v = 1 - (1 - u) * (1 - u);          /* the middle gets there a little before the size */
        struct win q = { icx + (W / 2.f - icx) * u, icy + (H / 2.f - icy) * (u + (v - u) * .35f), w, win_h(w, .86f), 0, 0, 0 };
        b.k = 32 - (int)(10 * u);
        if (pic) win_grow(fr0, &b, page, pic, u); else win_frame(fr0, &b, page, last_app, &q, 255);
        win_show();
        if (!m) break;
        if (idle) idle();
    }
    free(pic); win_opened();
}
static void app_zoom_open(const uint16_t *home, const uint16_t *page, int ix, int iy) { app_zoom(home, page, ix, iy, 1, 0); }
static void app_zoom_close(const uint16_t *home, const uint16_t *page, int ix, int iy) { app_zoom(home, page, ix, iy, 0, 0); }
#endif
