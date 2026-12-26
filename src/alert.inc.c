/* alert.inc.c - what the system says and asks, in Liquid Glass (glass.inc.c) and on springs (motion.inc.c):
 *   card_*          a pane of glass over the picture that was there: everything below and the notices (syspop.inc.c)
 *   struct al       an alert: title, text, one or two buttons. al_ask() shows it and waits for the answer
 *   action_sheet    the options that come up from the bottom edge
 *   progress_card   a piece of work that takes a while
 *   toast           a short message under the status bar: present() draws it over whatever is on the screen and it
 *                   moves by itself, the apps have nothing to do
 * Included after window.inc.c. */
static int draw_wrapped(uint16_t *dst, int x, int y, int w, const char *s, int size, uint16_t col, int lh, int draw);      /* settings_app.inc.c */
static int wrap_cw;                      /* idem: > 0, it centres each line in that width */

/* ------------------------------------------------------------------ cards */
struct gcard { int x, y, w, h; float r; };
#define CARD_R 34
#define CARD_LIGHT 118                   /* of 256: the picture behind, blurred and darker: white text is read over anything */
static const struct glass CARD_G = { 3, 2, 150, 10, 15, 13, 0x31A7 };                 /* the tint, rgb(52,52,58): over black it is still a pane */
#define CARD_SUB rgb(205, 205, 212)      /* the text that is not the title */

/* the pane of card c into lay, at its place. tmp: a working picture, its rows around the card are written */
static void card_glass(uint16_t *lay, uint16_t *tmp, const uint16_t *base, const struct gcard *c)
{
    int a = c->y - 12, b = c->y + c->h + 12; if (a < 0) a = 0; if (b > H) b = H;
    glass_blur(base, tmp, CARD_LIGHT, 256, a, b);
    memcpy(lay + a * W, tmp + a * W, (size_t)(b - a) * W * 2);
    glass_pane(lay, tmp, c->x, c->y, c->w, c->h, c->r, &CARD_G, 255, 0, H);
}
/* card c, painted in lay at its place, over d: k times its size, dy px lower, alpha of 255, lit (of 32) under a finger; only the rows [y0, y1) */
static void card_over(uint16_t *d, const uint16_t *lay, const struct gcard *c, float k, float dy, int alpha, int lit, int y0, int y1)
{
    float cx = c->x + c->w / 2.f, cy = c->y + c->h / 2.f + dy; int w = (int)(c->w * k + .5f), h = (int)(c->h * k + .5f);
    glass_shadow(d, (int)floorf(cx - w / 2.f + .5f), (int)floorf(cy - h / 2.f + .5f), w, h, c->r * k, 22, 11 * alpha / 255, y0, y1);
    layer_blit(d, lay, c->x, c->y, c->w, c->h, c->r, cx, cy, k, k, alpha, lit, y0, y1);
}
static void text_bold(uint16_t *d, int x, int base, const char *s, int size, uint16_t col, int maxw)
{
    draw_text(d, x, base, s, size, col, maxw, 0, H); draw_text(d, x + 1, base, s, size, col, maxw, 0, H);
}
/* a capsule lit under the finger; only the rows [y0, y1) */
static void card_lit(uint16_t *d, int x, int y, int w, int h, int y0, int y1)
{
    static const struct glass g = { 5, 5, 0, 1, 0, 0, 0 }; glass_pane(d, d, x, y, w, h, h / 2.f, &g, 255, y0, y1);
}
/* the largest size, from z down to 13, at which s fits in w */
static int text_fit(const char *s, int z, int w) { while (z > 13 && tw_n(s, z, -1) > w) z--; return z; }
/* the cross that closes a card */
static void card_cross(uint16_t *d, int cx, int cy)
{
    fill_circle(d, cx, cy, 13, 0xFFFF, 40);
    for (float k = -4.5f; k <= 4.51f; k += .5f) { fill_circle(d, cx + k, cy + k, .95f, rgb(225, 225, 230), 255); fill_circle(d, cx - k, cy + k, .95f, rgb(225, 225, 230), 255); }
}

/* ------------------------------------------------------------------ alerts (iOS 26): the text to the left, the buttons are capsules */
#define AL_W 280
#define AL_PAD 22
#define AL_IN 12                         /* from the buttons to the edge: their corners are concentric with the card's */
#define AL_BH 44
struct al {
    const char *title, *msg, *b[2]; int nb; unsigned red;       /* nb buttons, the last one is the way forward; red: bit i, it destroys something */
    int top, mid, foot;                  /* px kept free over the title, between it and the text, and under the text: `extra` draws there */
    void (*extra)(uint16_t *d, const struct al *a);
    int (*tick)(struct al *a);           /* on every turn: 0 nothing, 1 paint it again, -1 it goes away by itself */
    const void *u;
    struct gcard c; int y_top, y_title, y_mid, y_msg, y_foot, by, sz, stack;         /* al_layout: absolute rows */
};
static void al_layout(struct al *a)
{
    const int tw = AL_W - 2 * AL_PAD; int y = 0;
    a->stack = 0; for (int i = 0; a->nb == 2 && i < 2; i++) if (tw_n(a->b[i], 16, -1) > (AL_W - 2 * AL_IN - 8) / 2 - 16) a->stack = 1;
    for (a->sz = 14; a->sz >= 12; a->sz--) {      /* a long text gets smaller before it does not fit */
        int th = a->title ? draw_wrapped(0, 0, 0, tw, a->title, 18, 0, 23, 0) : 0, mh = a->msg ? draw_wrapped(0, 0, 0, tw, a->msg, a->sz, 0, a->sz + 5, 0) : 0;
        y = AL_PAD - 2; a->y_top = y; y += a->top; a->y_title = y; y += th; a->y_mid = y; y += a->mid;
        if (mh && y > AL_PAD) y += 6;
        a->y_msg = y; y += mh; a->y_foot = y; y += a->foot; y += a->nb ? 18 : AL_PAD; a->by = y;
        if (a->nb) y += (a->stack ? 2 * AL_BH + 8 : AL_BH) + AL_IN;
        if (y <= H - 40) break;
    }
    int oy = (H - y) / 2; if (oy < 4) oy = 4;
    a->c = (struct gcard){ (W - AL_W) / 2, oy, AL_W, y, CARD_R };
    a->y_top += oy; a->y_title += oy; a->y_mid += oy; a->y_msg += oy; a->y_foot += oy; a->by += oy;
}
static struct gcard al_btn(const struct al *a, int i)
{
    int w = a->c.w - 2 * AL_IN; struct gcard b = { a->c.x + AL_IN, a->by, w, AL_BH, AL_BH / 2.f };
    if (a->nb < 2) return b;
    if (a->stack) b.y += (1 - i) * (AL_BH + 8);           /* the way forward on top */
    else { b.w = (w - 8) / 2; if (i) b.x += w - b.w; }
    return b;
}
static int al_hit(const struct al *a, int x, int y)       /* the button at (x, y), or -1 */
{
    for (int i = 0; i < a->nb; i++) { struct gcard b = al_btn(a, i); if (x >= b.x - 4 && x < b.x + b.w + 4 && y >= b.y - 4 && y < b.y + b.h + 4) return i; }
    return -1;
}
static void al_paint(uint16_t *d, const struct al *a)     /* on its glass */
{
    const int x = a->c.x + AL_PAD, tw = AL_W - 2 * AL_PAD, wc = wrap_cw; wrap_cw = 0;
    if (a->title) for (int i = 0; i < 2; i++) draw_wrapped(d, x + i, a->y_title, tw, a->title, 18, 0xFFFF, 23, 1);
    if (a->msg) draw_wrapped(d, x, a->y_msg, tw, a->msg, a->sz, CARD_SUB, a->sz + 5, 1);
    for (int i = 0; i < a->nb; i++) {
        struct gcard b = al_btn(a, i); int red = a->red >> i & 1, main = i == a->nb - 1, mw = b.w - 14, z = text_fit(a->b[i], 16, mw), w = tw_n(a->b[i], z, -1); if (w > mw) w = mw;
        fill_rrect(d, b.x, b.y, b.w, b.h, b.r, red ? rgb(255, 69, 58) : main ? rgb(10, 132, 255) : 0xFFFF, red ? 88 : main ? 255 : 38);
        uint16_t c = red ? rgb(255, 148, 140) : 0xFFFF;
        if (main || red) text_bold(d, b.x + (b.w - w) / 2, b.y + 28, a->b[i], z, c, mw); else draw_text(d, b.x + (b.w - w) / 2, b.y + 28, a->b[i], z, c, mw, 0, H);
    }
    if (a->extra) a->extra(d, a);
    wrap_cw = wc;
}
/* the buttons under the finger, swollen and lit: pr[i], 0..1 */
static void al_pressed(uint16_t *d, const uint16_t *lay, const struct al *a, const struct spr *pr)
{
    for (int i = 0; i < a->nb; i++) {
        float u = pr[i].x; if (u < .01f) continue;
        struct gcard b = al_btn(a, i); layer_blit(d, lay, b.x, b.y, b.w, b.h, b.r, b.x + b.w / 2.f, b.y + b.h / 2.f, 1 + .035f * u, 1 + .08f * u, 255, (int)(6 * u + .5f), 0, H);
    }
}
#define AL_DIM 12                        /* of 32: how much the rest of the screen darkens */
#define AL_DEPTH 2                       /* one of ByOS Sync may come up over another alert */
/* the home gesture (up from the bottom edge) on something that asks: all of it goes with the finger (home_over). Where there is no app
 * to leave, the answer is no, and what is below gets the gesture too */
static int al_home(int y0) { return y0 >= YB(456) && y0 - cur_y > 14; }
static int home_no;                      /* > 0: nothing goes home from here: the gesture only closes what is on top (ask_lose; what the editor of the lock screen opens) */
static void al_home_go(void) { drain_until_up(); if (hb_apps > 0 && !hb_block && !home_no) { fake_home_req = 1; fk_step = 0; } }
/* the finger goes up from the bar on a page of ours that is open over an app's: 1 = it closes, at once and asking nothing (the home is on
 * the screen; or there is nobody to go home with, and what is below gets the gesture). 0 = it stays, as it was */
static int home_page(int sx, int sy) { const int r = home_over(sx, sy); if (r < 0) al_home_go(); return r != 0; }
static uint16_t al_pic[AL_DEPTH][2][W * H] __attribute__((aligned(4))); static int al_deep;    /* the picture behind and the card, only while there is one (drop_pages) */
/* shows it and waits: the button, or -1 (tick said so, or there is no room for another one). base: the picture behind, 0 =
 * fr0 as it is. At the end fr0 is that picture again, on the panel */
static int al_ask(struct al *a, const uint16_t *base)
{
    if (al_deep >= AL_DEPTH) return -1;
    uint16_t *keep = al_pic[al_deep][0], *lay = al_pic[al_deep][1]; al_deep++;
    if (!base) { memcpy(keep, fr0, HM_FRAME_BYTES); base = keep; }
    al_layout(a); card_glass(lay, fr0, base, &a->c); al_paint(lay, a);
    struct spr s = spr_make(.80f, 1, .38f, .66f), pr[2] = { spr_make(0, 0, .24f, .60f), spr_make(0, 0, .24f, .60f) };
    double last = 0; float al = 0; int res = -2, press = -1, skip = cur_down, held = 0, gx = 0, gy = 0, out = 0, run = 0; struct pkt p;
    for (int need = 1;;) {
        float dt = mo_dt(&last); if (al <= 0 && dt > .03f) dt = .03f;
        int go = spr_tick(&s, dt, .002f); for (int i = 0; i < 2; i++) { pr[i].to = press == i; go |= spr_tick(&pr[i], dt, .01f); }
        if (res != -2 ? al > 0 : al < 1) { al += res != -2 ? -dt / .15f : dt / .12f; go = 1; } if (al > 1) al = 1; if (al < 0) al = 0;
        int k = a->tick ? a->tick(a) : 0;
        if (k < 0 && res == -2) { res = -1; go = 1; spr_kind(&s, .28f, 1); s.to = .90f; }
        if (k > 0) { struct gcard c0 = a->c; al_layout(a); if (c0.h != a->c.h) go = 1; card_glass(lay, fr0, base, &a->c); al_paint(lay, a); need = 1; }
        need |= run && !go; run = go;                     /* (the turn in which it comes to rest has its exact size: without it the text stays blurred) */
        if (need || go) {
            float e = al * al * (3 - 2 * al); need = 0;
            dim_buf(fr0, base, W * H, 32 - (int)(AL_DIM * e + .5f));
            card_over(fr0, lay, &a->c, s.x, 0, (int)(255 * e), 0, 0, H);
            if (al >= 1 && !spr_tick(&s, 0, .02f)) al_pressed(fr0, lay, a, pr);
            present();
            if (res != -2 && al <= 0) break;
        }
        int got = read_pkt(&p, go ? 0 : 250), dn = got && p.down; if (!go) last = 0;
        while (go && got && p.down && !fake_home_req && read_pkt(&p, 0)) {}      /* only the last point counts */
        if (!got || res != -2) continue;
        if (!cur_down) {
            if (dn && !held && !skip) { press = al_hit(a, cur_x, cur_y); held = 1; }      /* it came and went within a frame: a tap all the same */
            if (!skip && held && press >= 0) { res = press; spr_kind(&s, .28f, 1); s.to = .90f; }
            press = -1; held = skip = 0; continue;
        }
        if (skip) continue;                               /* the finger that was already there when it came up */
        int h = al_hit(a, cur_x, cur_y); if (!held) { held = h >= 0 ? 2 : 1; gx = cur_x; gy = cur_y; }
        if (al_home(gy)) {
            press = -1; const int r = home_over(gx, gy); if (!r) { held = 0; need = 1; last = 0; continue; }
            res = -1; if (r > 0) { memcpy(fr0, base, HM_FRAME_BYTES); present(); break; }
            out = 1; spr_kind(&s, .28f, 1); s.to = .90f; continue;
        }
        press = held == 2 ? h : -1;                       /* from one button to the other, as on iOS */
    }
    al_deep--; drop_pages(keep, HM_FRAME_BYTES); drop_pages(lay, HM_FRAME_BYTES);
    if (out) al_home_go();
    return res;
}
/* title, text and two buttons: 1 = the one that goes on */
static int ss_alert(const char *title, const char *msg, const char *ok, int destructive)
{
    struct al a = { .title = title, .msg = msg, .b = { tr("Cancelar"), ok }, .nb = 2, .red = destructive ? 2 : 0 };
    return al_ask(&a, 0) == 1;
}

/* ------------------------------------------------------------------ options from the bottom edge (iOS): a card with a row for
 * each and another one to leave. They come up on one spring and are attended from the first frame, but only by a new touch;
 * by the title or from outside the finger takes them down again. When they do not all fit they scroll. Returns the row, or
 * -1. At the end the picture that was there is on the screen again (the next sheet starts from it). */
#define AS_GAP 8
struct asheet { const char *title; const char **o; int n, red, bh, hh, vis; struct gcard c, x; struct fling f; };
static void as_rows(uint16_t *d, const struct asheet *s, int dy, int lit)
{
    const int mid = s->c.y + s->hh + dy, end = mid + s->vis, sc = fl_px(&s->f), x = s->c.x, w = s->c.w, mw = w - 32;
    for (int i = 0; i < s->n; i++) {
        const int y = mid + i * s->bh - sc; if (y + s->bh <= mid) continue; if (y >= end || y >= H) break;
        if (y >= mid && (i || s->hh)) tint_row(d + y * W + x + 20, d + y * W + x + 20, 0xFFFF, w - 40, 5);
        if (i == lit) card_lit(d, x + 6, y + 3, w - 12, s->bh - 5, mid + 1, end);
        const int z = text_fit(s->o[i], 18, mw), tw = tw_n(s->o[i], z, -1);
        draw_text(d, tw > mw ? x + 16 : x + (w - tw) / 2, y + s->bh / 2 + 6 - (18 - z) / 3, s->o[i], z, i == s->red ? rgb(255, 105, 97) : 0xFFFF, mw, mid, end);
    }
}
static void as_paint(uint16_t *d, const struct asheet *s)
{
    const int wc = wrap_cw;
    if (s->title) { wrap_cw = s->c.w - 48; draw_wrapped(d, s->c.x + 24, s->c.y + 15, s->c.w - 48, s->title, 13, CARD_SUB, 17, 1); }
    wrap_cw = wc;
    if (s->f.hi <= 0) as_rows(d, s, 0, -1);               /* all of them fit: they are on the glass; otherwise they are drawn over it */
    const char *c = tr("Cancelar"); int w = tw_n(c, 18, -1); text_bold(d, s->x.x + (s->x.w - w) / 2, s->x.y + s->x.h / 2 + 6, c, 18, 0xFFFF, s->x.w - 20);
}
static int as_row(const struct asheet *s, int x, int y)   /* a row, n = the way out, -1 = none */
{
    if (x < s->c.x || x >= s->c.x + s->c.w) return -1;
    if (y >= s->x.y - 4) return s->n;
    int r = y - s->c.y - s->hh; if (r < 0 || r >= s->vis) return -1;
    r = (r + fl_px(&s->f)) / s->bh; return r < s->n ? r : -1;
}
static int action_sheet(const char *title, const char **opts, int n, int destructive_idx)
{
    if (al_deep >= AL_DEPTH) return -1;
    uint16_t *base = al_pic[al_deep][0], *lay = al_pic[al_deep][1]; al_deep++;
    memcpy(base, fr0, HM_FRAME_BYTES);
    struct asheet s = { .title = title && *title ? title : 0, .o = opts, .n = n, .red = destructive_idx, .bh = 50 };
    s.hh = s.title ? draw_wrapped(0, 0, 0, W - 16 - 48, s.title, 13, 0, 17, 0) + 28 : 0; s.vis = n * s.bh;
    s.x = (struct gcard){ 8, (hb_apps > 0 && !hb_block ? BAR_Y - 7 : H - 8) - 50, W - 16, 50, 25 };      /* inside an app, above its home bar */
    int room = s.x.y - AS_GAP - HM_SB_H - 6 - s.hh; if (s.vis > room && n * 42 <= room) { s.bh = room / n; s.vis = n * s.bh; }
    if (s.vis > room) { s.vis = (room + s.bh / 2) / s.bh * s.bh - s.bh / 2; if (s.vis < s.bh * 3 / 2) s.vis = s.bh * 3 / 2; }      /* the last one in view is cut in half: there are more */
    s.f.dim = s.vis; s.f.hi = n * s.bh - s.vis;
    s.c = (struct gcard){ 8, s.x.y - AS_GAP - s.hh - s.vis, W - 16, s.hh + s.vis, 28 };
    { int a = s.c.y - 12; if (a < 0) a = 0; glass_blur(base, fr0, CARD_LIGHT, 256, a, H); memcpy(lay + a * W, fr0 + a * W, (size_t)(H - a) * W * 2); }
    glass_pane(lay, fr0, s.c.x, s.c.y, s.c.w, s.c.h, s.c.r, &CARD_G, 255, 0, H); glass_pane(lay, fr0, s.x.x, s.x.y, s.x.w, s.x.h, s.x.r, &CARD_G, 255, 0, H);
    as_paint(lay, &s);
    enum { UP, ROW, CARD, SLIDE, ROLL, OUTSIDE } held = UP;      /* the finger: up, on a row, on the title, taking the sheet along, scrolling the rows, outside */
    const float full = H - s.c.y + 12; struct spr o = spr_make(full, 0, .44f, .76f); double last = 0, lt = 0;
    int res = -2, press = -1, drawn = -1, skip = cur_down, gx = 0, gy = 0, ly = 0, r0 = -1, first = 1, out = 0, run = 0; float g0 = 0, v = 0; struct pkt p;
    for (int need = 1;;) {
        float dt = mo_dt(&last); if (first && dt > .03f) dt = .03f;
        int go = held == SLIDE ? 0 : spr_tick(&o, dt, .4f), roll = s.f.hi > 0 && fl_step(&s.f); need |= run && !go; run = go;
        if (need || go || roll || press != drawn) {
            float u = 1 - o.x / full; if (u < 0) u = 0; if (u > 1) u = 1;
            const int still = !need && !go, y0 = still ? s.c.y : 0, dy = (int)floorf(o.x + .5f); need = first = 0; drawn = press;      /* only the cards change */
            dim_buf(fr0 + y0 * W, base + y0 * W, W * (H - y0), 32 - (int)(AL_DIM * u + .5f));
            card_over(fr0, lay, &s.c, 1, dy, 255, 0, y0, H); card_over(fr0, lay, &s.x, 1, dy, 255, 0, y0, H);
            if (s.f.hi > 0) as_rows(fr0, &s, dy, press); else if (press >= 0 && press < n) card_lit(fr0, s.c.x + 6, s.c.y + s.hh + press * s.bh + 3 + dy, s.c.w - 12, s.bh - 5, 0, H);
            if (press == n) card_lit(fr0, s.x.x, s.x.y + dy, s.x.w, s.x.h, 0, H);
            if (still) present_rows(y0, H); else present();
            if (res != -2 && o.x > full - 3) break;
        }
        int got = read_pkt(&p, go || roll ? 0 : 250), dn = got && p.down; if (!go) last = 0;
        while (got && p.down && !fake_home_req && read_pkt(&p, 0)) {}
        if (!got || res != -2) continue;
        double t = now_ms();
        if (!cur_down) {
            int r = -3;                                   /* it stays */
            if (dn && held == UP && !skip) { press = as_row(&s, cur_x, cur_y - (int)o.x); held = press >= 0 ? ROW : cur_y >= s.c.y + o.x ? CARD : OUTSIDE; }      /* it came and went within a frame: a tap all the same */
            if (skip || held == UP) {} else if (held == ROW) r = press >= 0 ? press : -3;
            else if ((held == OUTSIDE && !touch_cut) || (held == SLIDE && (o.x > 60 || v > 450))) r = -1;
            else if (held == ROLL) fl_lift(&s.f);
            if (held == SLIDE) { o.v = v; if (r == -3) spr_kind(&o, .44f, .76f); }
            held = UP; skip = 0; press = -1;
            if (r != -3) { res = r == n ? -1 : r; if (held != SLIDE && o.v < 0) o.v = 0; spr_kind(&o, .30f, 1); o.to = full + 8; press = r >= 0 && r <= n ? r : -1; }
            need = 1; continue;
        }
        if (skip) continue;                               /* the finger that opened it */
        if (held == UP) {
            r0 = as_row(&s, cur_x, cur_y - (int)o.x); held = r0 >= 0 ? ROW : cur_y >= s.c.y + o.x ? CARD : OUTSIDE;
            gx = cur_x; gy = ly = cur_y; g0 = o.x; lt = t; v = 0; if (s.f.hi > 0) { if (fl_moving(&s.f)) held = ROLL; fl_press(&s.f, cur_y); }
        }
        if (al_home(gy) && held != ROLL) {
            press = -1; need = 1; const int r = home_over(gx, gy); if (!r) { held = UP; last = 0; continue; }
            res = -1; if (r > 0) break;
            out = 1; spr_kind(&o, .30f, 1); o.to = full + 8; continue;
        }
        if (t > lt) { v = .5f * v + .5f * (cur_y - ly) * 1000 / (float)(t - lt); ly = cur_y; lt = t; }
        if ((held == CARD || held == OUTSIDE) && cur_y - gy > 8) { held = SLIDE; gy = cur_y; }
        if (held == ROW && s.f.hi > 0 && r0 < n && abs(cur_y - gy) > 8 && abs(cur_y - gy) > abs(cur_x - gx)) { held = ROLL; fl_rebase(&s.f, cur_y); }
        if (held == ROLL) { fl_drag(&s.f, cur_y); need = 1; }
        if (held == SLIDE) { float d = g0 + cur_y - gy; o.x = d > 0 ? d : rb_give(d, 90); o.v = 0; need = 1; }
        int r = held == ROW ? as_row(&s, cur_x, cur_y - (int)o.x) : -1; press = r0 == n && r != n ? -1 : r;
    }
    al_deep--;
    memcpy(fr0, base, HM_FRAME_BYTES); present();
    drop_pages(base, HM_FRAME_BYTES); drop_pages(lay, HM_FRAME_BYTES);
    if (out) al_home_go();
    return res;
}
static int confirm(const char *title, const char *button)
{
    const char *o[1] = { button };
    return action_sheet(title, o, 1, 0) == 0;
}
/* what is not saved would be lost. The home gesture on this question only says no: it stays where it was */
static int ask_lose(void) { home_no++; const int r = confirm(tr("Hay cambios sin guardar"), tr("Descartar cambios")); home_no--; if (!r) pend_kind = 0; return r; }      /* (it stays: what the Control Centre was going to open, not any more) */

/* ------------------------------------------------------------------ a piece of work that takes a while. progress_card(0, 0, -1) takes the
 * picture that is on the screen; then a call for every step (frac 0..1, with an optional second line). The app paints its
 * page again afterwards. */
#define PC_W 260
#define PC_H 128
static double te_last_draw;
static uint16_t pc_base[W * H] __attribute__((aligned(4))); static int pc_have;       /* the picture behind; from the first step on, its rows of the card are the card's glass */
static void pc_face(uint16_t *d, const struct gcard *c, const char *title, const char *sub, double frac)      /* what is written on the card */
{
    int tw = tw_n(title, 17, -1); if (tw > c->w - 28) tw = c->w - 28; text_bold(d, c->x + (c->w - tw) / 2, c->y + 42, title, 17, 0xFFFF, c->w - 28);
    if (sub) { int sw = tw_n(sub, 13, -1); if (sw > c->w - 28) sw = c->w - 28; draw_text(d, c->x + (c->w - sw) / 2, c->y + 100, sub, 13, CARD_SUB, c->w - 28, 0, H); }
    int bx = c->x + 26, by = c->y + 66, bw = c->w - 52;
    fill_rrect(d, bx, by, bw, 8, 4, 0xFFFF, 46);
    if (frac > 1) frac = 1;
    int fw = (int)(bw * frac); if (fw < 8) fw = 8;
    fill_rrect(d, bx, by, fw, 8, 4, rgb(10, 132, 255), 255);
    int gx = bx + (int)fmod(now_ms() / 4.0, bw + 60) - 30;            /* a light that runs along it */
    for (int x = gx; x < gx + 30; x++) if (x >= bx + 3 && x < bx + fw - 3) for (int y = by + 1; y < by + 7; y++) d[y * W + x] = mix565(rgb(170, 212, 255), d[y * W + x], (unsigned)(130 * (1 - fabs((x - gx - 15) / 15.0))));
}
static void progress_card(const char *title, const char *sub, double frac)
{
    const struct gcard c = { (W - PC_W) / 2, (H - PC_H) / 2, PC_W, PC_H, 30 };
    if (frac < 0) { memcpy(pc_base, fr0, sizeof pc_base); pc_have = 1; return; }
    if (!pc_have) return;
    static uint16_t *lay; int first = pc_have == 1;
    if (first) {                                          /* it comes in like an alert */
        uint16_t *l = lazy_alloc((void **)&lay, HM_FRAME_BYTES, 0);
        if (l) {
            lay = l; card_glass(l, fr0, pc_base, &c); struct spr s = spr_make(.80f, 1, .34f, .70f); double t0 = 0; float al = 0;
            const size_t rows = (size_t)c.h * W * 2; uint16_t *glass = malloc(rows);      /* the card in its place with nothing written: what the next steps are drawn on */
            if (glass) { dim_buf(fr0 + c.y * W, pc_base + c.y * W, W * c.h, 32 - AL_DIM); card_over(fr0, l, &c, 1, 0, 255, 0, 0, H); memcpy(glass, fr0 + c.y * W, rows); pc_face(l, &c, title, sub, frac); }
            for (;;) {
                float dt = mo_dt(&t0); if (dt > .03f) dt = .03f; int go = spr_tick(&s, dt, .003f); al += dt / .12f; if (al > 1) al = 1; float e = al * al * (3 - 2 * al);
                dim_buf(fr0, pc_base, W * H, 32 - (int)(AL_DIM * e + .5f)); card_over(fr0, l, &c, s.x, 0, (int)(255 * e), 0, 0, H);
                if (!go && al >= 1) break;
                present();
            }
            if (glass) { memcpy(fr0 + c.y * W, glass, rows); free(glass); }
            free(l); lay = 0;
        } else { dim_buf(fr0, pc_base, W * H, 32 - AL_DIM); fill_rrect(fr0, c.x, c.y, c.w, c.h, c.r, rgb(38, 38, 42), 255); }
        memcpy(pc_base + c.y * W, fr0 + c.y * W, (size_t)c.h * W * 2);
        pc_have = 2;
    } else memcpy(fr0 + c.y * W, pc_base + c.y * W, (size_t)c.h * W * 2);
    pc_face(fr0, &c, title, sub, frac);
    if (first) present(); else present_rows(c.y, c.y + c.h);
    te_last_draw = now_ms();
}

/* ------------------------------------------------------------------ toast: a capsule of glass that drops from under the status bar, stays long
 * enough to be read and goes up again. It is on nobody's picture: present() draws it over the copy that goes to the
 * panel (toast_over) and read_pkt moves it while the app waits (toast_moving). */
#define TOAST_Y 36
static struct sprite toast_lbl[2];
static struct { struct spr s; double last, until; int on, w, h, n; } tst;      /* s: 0 away, 1 in its place */
static double toast_until;               /* (the apps used to paint it until then: always 0 now) */
static void toast(const char *msg)
{
    char a[200], *b = 0; snprintf(a, sizeof a, "%s", msg ? msg : "");
    if (text_width(a, 14.f) > W - 64) {                   /* two lines: broken at the space nearest to the middle */
        int n = (int)strlen(a), best = -1; for (int i = 1; i < n - 1; i++) if (a[i] == ' ' && (best < 0 || abs(i - n / 2) < abs(best - n / 2))) best = i;
        if (best > 0) { a[best] = 0; b = a + best + 1; }
        else if (n > 2) { static char c[200]; int k = n / 2; while (k > 0 && ((unsigned char)a[k] & 0xC0) == 0x80) k--; snprintf(c, sizeof c, "%s", a + k); a[k] = 0; b = c; }      /* no spaces (Chinese, Japanese, Thai) */
    }
    for (int i = 0; i < 2; i++) { free(toast_lbl[i].rgb); free(toast_lbl[i].a); memset(&toast_lbl[i], 0, sizeof toast_lbl[i]); }
    if (!text_sprite(&toast_lbl[0], a, 14.f, 0xFFFF, 0)) return;
    if (b) text_sprite(&toast_lbl[1], b, 14.f, 0xFFFF, 0);
    int w = toast_lbl[0].w > toast_lbl[1].w ? toast_lbl[0].w : toast_lbl[1].w, len = (int)strlen(msg); if (w > W - 40) w = W - 40;
    tst.n = toast_lbl[1].w ? 2 : 1; tst.w = w + (tst.n > 1 ? 40 : 38); if (tst.w > W - 12) tst.w = W - 12; tst.h = tst.n > 1 ? 56 : 38;
    double t = now_ms();
    if (!tst.on) { tst.s = spr_make(0, 1, .46f, .64f); tst.last = 0; }
    else { spr_kind(&tst.s, .40f, .55f); tst.s.to = 1; tst.s.v += 2; }                /* another one while it is there: it gives a jump */
    tst.on = 1; tst.until = t + 1900 + (len > 24 ? (len - 24) * 45 : 0); if (tst.until > t + 4200) tst.until = t + 4200;
}
static void draw_toast(uint16_t *dst) { (void)dst; }
static int toast_state(void);
static int toast_moving(void) { return tst.on && (tst.s.x != tst.s.to || tst.s.v != 0 || now_ms() >= tst.until); }
static int toast_state(void) { return !tst.on ? 0 : toast_moving() ? 2 : 1; }      /* present(): 0 none, 1 still, 2 moving */
static void toast_step(void)
{
    double t = now_ms(); float dt = mo_dt(&tst.last); if (dt > .034f) dt = .034f;
    if (t >= tst.until && tst.s.to > 0) { spr_kind(&tst.s, .30f, 1); tst.s.to = 0; tst.s.v = 0; }
    if (!spr_tick(&tst.s, dt, .004f) && tst.s.to <= 0) tst.on = 0;
}
/* over d (the copy for the panel); src: the picture without it. Rows [0, TOAST_ROWS) */
static void toast_over(uint16_t *d, const uint16_t *src)
{
    static uint16_t *bl; if (!tst.on) return;
    toast_step(); if (!tst.on) { if (bl) { free(bl); bl = 0; } return; }
    float s = tst.s.x, f = s < 0 ? 0 : s > 1 ? 1 : s; int y = TOAST_Y - (int)((1 - s) * (TOAST_Y + tst.h) + .5f), w = (int)(tst.w * (.62f + .38f * s) + .5f) & ~1, x = (W - w) / 2;
    if (w > W - 6) { w = W - 6; x = 3; }
    int a = y - 8 < 0 ? 0 : y - 8, b = y + tst.h + 8; if (b <= 0) return;
    if (!bl && !(bl = lazy_alloc((void **)&bl, (size_t)(TOAST_ROWS + 8) * W * 2, 0))) return;
    glass_blur(src, bl, CARD_LIGHT, 256, a, b < TOAST_ROWS ? b : TOAST_ROWS);
    glass_shadow(d, x, y, w, tst.h, tst.h > 40 ? 24 : 19, 14, (int)(9 * f), 0, TOAST_ROWS);
    glass_pane(d, bl, x, y, w, tst.h, tst.h > 40 ? 24 : 19, &CARD_G, 255, 0, TOAST_ROWS);
    int al = (int)((f - .35f) * 390); if (al > 255) al = 255; if (al <= 4) return;
    if (tst.n == 1) blit(d, &toast_lbl[0], (W - toast_lbl[0].w) / 2, y + (tst.h - toast_lbl[0].h) / 2, 32, al);
    else for (int i = 0; i < 2; i++) blit(d, &toast_lbl[i], (W - toast_lbl[i].w) / 2, y + tst.h / 2 + (i ? 1 : -1) * 10 - toast_lbl[i].h / 2, 32, al);
}
static void toast_tick(void) { if (toast_moving() && st->capture && !st->held && !present_direct) present_rows(0, TOAST_ROWS); }
/* all of it on the screen now: before something that keeps the shell busy */
static void toast_now(void)
{
    double t0 = now_ms(); while (tst.on && tst.s.to > 0 && tst.s.x != tst.s.to && now_ms() - t0 < 700) present_rows(0, TOAST_ROWS);
    if (tst.on) tst.until = now_ms() + 1900;
}
static void toast_done(void) { if (tst.on) tst.until = now_ms(); }      /* that something has finished: it goes away */
