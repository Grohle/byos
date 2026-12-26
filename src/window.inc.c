/* window.inc.c - the windows of the apps in motion: out of their icon and back into it, under the finger of
 * the home gesture (deck.inc.c) and as cards of the app switcher. Everything moves on springs (motion.inc.c)
 * and what the finger lets go keeps its speed. Included after launcher.inc.c. */

/* a page (full-screen picture) as a window at (x, y), w x h with corners of radius r: as wide as the window and
 * cut below, never squeezed; smooth at any size and place. A window has no status bar: the page's own (win_bar_of,
 * at the start of the movement) goes as it leaves the full size and comes back with it. */
#ifndef BENCH_FX
static uint16_t win_bar[(HM_SB_H + 2) * W] __attribute__((aligned(4))); static const uint16_t *win_bar_page;
static void win_bar_of(const uint16_t *page) { memcpy(win_bar, page, sizeof win_bar); statusbar_tint(win_bar); win_bar_page = page; }
#else
static const uint16_t *win_bar_page, *win_bar;
#endif
static void win_page(uint16_t *d, const uint16_t *page, float x, float y, float w, float h, float r, int alpha)
{
    float sc = w / W; if (h / H > sc) sc = h / H; if (sc < .02f) return;
    int sw = (int)(w / sc + .5f), sh = (int)(h / sc + .5f); if (sw > W) sw = W; if (sh > H) sh = H; if (sw < 2 || sh < 2) return;
    int full = w > W - .6f && h > H - .6f;
    layer_top = full && win_bar_page != page ? 0 : HM_SB_H;
    layer_bar = win_bar_page == page ? win_bar : 0; layer_bark = (int)((1 - sc) * (32 / .07f));
    layer_blit(d, page, (W - sw) / 2, 0, sw, sh, r / sc, x + w / 2, y + h / 2, w / sw, h / sh, alpha, 0, 0, H);
    layer_top = 0; layer_bar = 0;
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
    int o = y * W + xa;
    if (b->soft) mix_row(d + o, b->soft + o, b->home + o, xb - xa, b->k); else dim_buf(d + o, b->home + o, xb - xa, b->k);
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
    if (win_bar_page != page) win_bar_of(page);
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
        win_present();
        if (!m && e >= 1) break;
        if (idle) idle();
    }
    win_side.pic = 0; win_bar_page = 0;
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
        for (int k = 0; k < 5; k++) { for (int y = 0; y < H; y++) mix_row(fr0 + y * W, fr0 + y * W, page + y * W, W, 13); win_present(); }
        memcpy(fr0, page, HM_FRAME_BYTES); present();
        win_opened();
        return;
    }
    float iw = L.icon, icx = ix + iw / 2, icy = iy + iw / 2; double last = 0;
    struct spr e = spr_make(0, 1, .39f, .92f); struct wback b = { home, 0, 32 };
    uint16_t *pic = win_src_copy();
    win_bar_of(page);
    for (;;) {
        float dt = mo_dt(&last); if (dt > .034f && e.x < .05f) dt = .034f;
        int m = spr_tick(&e, dt, .003f);
        float u = e.x > 1 ? 1 : e.x, w = iw + (W - iw) * u, v = 1 - (1 - u) * (1 - u);          /* the middle gets there a little before the size */
        struct win q = { icx + (W / 2.f - icx) * u, icy + (H / 2.f - icy) * (u + (v - u) * .35f), w, win_h(w, .86f), 0, 0, 0 };
        b.k = 32 - (int)(10 * u);
        if (pic) win_grow(fr0, &b, page, pic, u); else win_frame(fr0, &b, page, last_app, &q, 255);
        win_present();
        if (!m) break;
        if (idle) idle();
    }
    free(pic); win_opened();
}
static void app_zoom_open(const uint16_t *home, const uint16_t *page, int ix, int iy) { app_zoom(home, page, ix, iy, 1, 0); }
static void app_zoom_close(const uint16_t *home, const uint16_t *page, int ix, int iy) { app_zoom(home, page, ix, iy, 0, 0); }
#endif
