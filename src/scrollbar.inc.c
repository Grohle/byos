/* scrollbar.inc.c - the scroll indicator of iOS for every list that moves with struct fling (motion.inc.c):
 * a thin rounded bar at the right edge, see-through. It comes up when the list starts to move, shrinks
 * against the end while the list is past it, stays while the finger holds the list and fades away on its
 * own after 0.6 s still. A list that fits in its view has none.
 *
 *   end of the page's drawing:   sb_draw(fr0, &f, y0, y1, 0xFFFF);      rows of the view; 0 on a light page
 *   loop:   if (fl_step(&f) || need) { render (with its sb_draw); present(); }
 *           else if (sb_active(&f) && !sb_fade(fr0, &f)) { render; present(); }
 *           read_pkt(&p, moving ? 0 : sb_wait(&f, 400));
 * sb_active: the bar has to be drawn again NOW (coming up or fading); while it is just there it asks for
 * nothing. sb_wait: the wait of the loop, cut so that the fade starts on time. sb_fade: draws and presents
 * only the bar's rows over the page as sb_draw left it (0: something else was drawn there since, draw the
 * page). A loop that draws the whole page every time sb_active says so is right too, only dearer. */
#define SB_STILL 600                     /* ms still before it fades */
#define SB_N 4
struct sbar {
    const struct fling *f;               /* whose bar it is (compared, never read later) */
    float pos, a;                        /* last position seen; how visible it is, 0..1 */
    double t, moved; int held;           /* last look, last time it moved */
    int y0, y1, r0, r1; uint16_t col;    /* the view; rows painted */
};
static struct sbar sb_tab[SB_N];
static struct { const struct sbar *s; const uint16_t *dst; uint32_t sum; uint16_t px[3 * H]; } sb_un;   /* what the bar covers */
#define SB_X (W - 6)

static struct sbar *sb_get(const struct fling *f)
{
    struct sbar *o = &sb_tab[0];
    for (int i = 0; i < SB_N; i++) { if (sb_tab[i].f == f) { o = &sb_tab[i]; break; } if (sb_tab[i].t < o->t) o = &sb_tab[i]; }
    double t = now_ms();
    if (o->f != f || (t - o->t > 1500 && !o->held && !f->held && sb_un.s != o)) {      /* new, or a page not seen for a while (nor its bar left painted): hidden */
        if (sb_un.s == o) sb_un.s = 0;
        memset(o, 0, sizeof *o); o->f = f; o->pos = f->pos; o->t = t; o->moved = -1e9;
    }
    return o;
}
static int sb_want(struct sbar *s, const struct fling *f, double t)
{
    if (fl_hi(f) <= f->lo) return 0;                                    /* it all fits: no indicator */
    if (fabsf(f->pos - s->pos) > 0.3f || f->mode || (s->held && !f->held && s->a > 0)) s->moved = t;
    s->pos = f->pos; s->held = f->held;
    return t - s->moved < SB_STILL || (f->held && s->a > 0);
}
static uint32_t sb_sum(const uint16_t *d, const struct sbar *s)
{
    uint32_t h = 1; for (int y = s->r0; y < s->r1; y++) for (int x = 0; x < 3; x++) h = h * 31 + d[y * W + SB_X + x];
    return h;
}
static void sb_paint(uint16_t *d, struct sbar *s, const struct fling *f)
{
    float lo = f->lo, hi = fl_hi(f), dim = f->dim > 1 ? f->dim : s->y1 - s->y0;
    float ta = s->y0 + 3, tb = (s->y1 > H - 11 ? H - 11 : s->y1) - 3, tr = tb - ta;    /* clear of the round corners of the screen */
    s->r0 = s->r1 = 0; sb_un.s = 0;
    if (s->a < 0.01f || hi <= lo || tr < 40) return;
    float over = f->pos < lo ? lo - f->pos : f->pos > hi ? f->pos - hi : 0, len = tr * dim / (dim + hi - lo);
    if (len < 34) len = 34;
    float u = f->pos < lo ? 0 : f->pos > hi ? 1 : (f->pos - lo) / (hi - lo), full = len;
    len -= over; if (len < 8) len = 8;
    float a = f->pos > hi ? tb - len : ta + u * (tr - full), b = a + len;
    int r0 = (int)a, r1 = (int)ceilf(b); if (r0 < 0) r0 = 0; if (r1 > H) r1 = H; if (r1 <= r0) return;
    unsigned cr = s->col >> 11, cg = (s->col >> 5) & 63, cb = s->col & 31; float al = s->a * (s->col > 0x7BEF ? 118 : 96);
    s->r0 = r0; s->r1 = r1;
    for (int y = r0; y < r1; y++) {
        uint16_t *p = d + y * W + SB_X, *u3 = sb_un.px + 3 * y;
        for (int x = 0; x < 3; x++) {
            u3[x] = p[x];
            float in = x == 1 ? 0 : 0.45f, t0 = a + in > y ? a + in : y, t1 = b - in < y + 1 ? b - in : y + 1;    /* round ends of 3 px */
            unsigned k = t1 > t0 ? (unsigned)(al * (t1 - t0)) : 0, n = 255 - k, c = p[x]; if (!k) continue;
            p[x] = (uint16_t)((cr * k + (c >> 11) * n + 127) / 255 << 11 | (cg * k + ((c >> 5) & 63) * n + 127) / 255 << 5 | (cb * k + (c & 31) * n + 127) / 255);
        }
    }
    sb_un.s = s; sb_un.dst = d; sb_un.sum = sb_sum(d, s);
}
/* the clock of the fade: about 90 ms to come up, 260 to go */
static void sb_clock(struct sbar *s, const struct fling *f)
{
    double t = now_ms(); float dt = (float)(t - s->t); if (dt > 45) dt = 45; if (dt < 0) dt = 0;
    int w = sb_want(s, f, t); s->t = t;
    s->a += w ? dt / 90 : -dt / 260; if (s->a > 1) s->a = 1; if (s->a < 0 || fl_hi(f) <= f->lo) s->a = 0;
}
/* last thing of the page: the list f is shown in the rows [y0, y1) */
static void sb_draw(uint16_t *dst, const struct fling *f, int y0, int y1, uint16_t col)
{
    struct sbar *s = sb_get(f); s->y0 = y0; s->y1 = y1; s->col = col;
    sb_clock(s, f); sb_paint(dst, s, f);
}
static int sb_active(const struct fling *f)
{
    struct sbar *s = sb_get(f); if (s->y1 <= s->y0) return 0;           /* never drawn */
    return sb_want(s, f, now_ms()) ? s->a < 1 : s->a > 0;
}
static int sb_wait(const struct fling *f, int tmo)
{
    struct sbar *s = sb_get(f); if (s->y1 <= s->y0 || s->a <= 0 || f->held) return tmo;
    if (sb_active(f)) return 0;
    int left = (int)(SB_STILL + 1 - (now_ms() - s->moved)); if (left < 0) left = 0;
    return tmo < 0 || left < tmo ? left : tmo;
}
static int sb_fade(uint16_t *dst, const struct fling *f)
{
    struct sbar *s = sb_get(f);
    if (s->y1 <= s->y0 || (s->a > 0 && (sb_un.s != s || sb_un.dst != dst || sb_un.sum != sb_sum(dst, s)))) return 0;
    int r0 = s->r0, r1 = s->r1;
    if (sb_un.s == s) for (int y = r0; y < r1; y++) memcpy(dst + y * W + SB_X, sb_un.px + 3 * y, 6);
    sb_clock(s, f); sb_paint(dst, s, f);
    if (s->r1 > s->r0) { if (r1 <= r0 || s->r0 < r0) r0 = s->r0; if (s->r1 > r1) r1 = s->r1; }
    if (r1 > r0) present_rows(r0, r1); else present();
    return 1;
}
/* the page has just come up: the bar shows for a moment that there is more below, as iOS does */
static void sb_flash(const struct fling *f)
{
    struct sbar *s = sb_get(f); s->moved = now_ms(); s->pos = f->pos;
}

/* ---- a finger on a page with a list. ls_touch() is called when it comes down (at sx, sy; fr0 is what is on
 * screen) and comes back when it is up, or when it has turned into something that is not of the list:
 *   LT_TAP   a tap, for the caller to do. What was under it has been lit: after 70 ms with the finger still, as
 *            in iOS (a scroll that starts does not flash the rows), or for an instant if the tap was quicker
 *   LT_NONE  it moved the list, or only stopped it in flight, or it was a gesture that was not finished
 *   LT_BACK  back, from either side     LT_HOME  gone to the home screen: the app ends without its animation
 *   LT_SIDE  it goes sideways over something of the caller's (t.side)     LT_HOLD  still for t.hold ms
 *            (these two: the finger is still down, the caller follows it)
 * The list goes 1:1 with the finger from where it began to move; one frame for all that arrived since the last.
 * A tap on the status bar takes the list to its top (LT_NONE), unless something lights up there (t.press).
 * After it the caller draws its page (an unlit row, a card that came back). */
enum { LT_NONE, LT_TAP, LT_BACK, LT_HOME, LT_SIDE, LT_HOLD, LT_OVER = -2 };
struct ltouch {
    struct fling *f;
    void (*draw)(void *u, int lit); void *u;     /* the page into fr0, not presented; lit: with what is under the finger pressed */
    int (*anim)(void);                           /* something of the page moves while the finger rests (0: nothing ever does) */
    int top, bot;                                /* rows of the list [top, bot) (bot 0: down to the end); outside, the bars: a tap there does not stop it */
    int self;                                    /* our app, for the swipe up from the bottom (LT_OVER: the page is open over an app's, home_over; -1: that swipe is not for us) */
    int back, press, side, hold;                 /* the sides go back; something here lights up; sideways is the caller's; ms of a long press (0: none) */
    double t0;                                   /* out: when the finger came down */
};
static void ls_frame(const struct ltouch *t, int lit) { t->draw(t->u, lit); present(); }
/* the finger has begun one of the gestures of app_back_gesture (its rules, asked without waiting: a row near the side
 * lights up like any other while the finger rests on it) */
static int ls_edge(int sx, int sy)
{
    int z = back_zone(sx, sy), dx = cur_x - sx, dy = cur_y - sy; if (!z) return 0;
    if (z == 5) return dy > 12 && dy > abs(dx);
    int wide = z >= 3, along = z == 2 || z == 4 ? -dx : dx;
    return along > (wide ? 16 : 10) && along > abs(dy) * (wide ? 2 : 1.2f);
}
/* the finger drags the list, from y0 on, until it is up */
static void ls_drag(const struct ltouch *t, int y0)
{
    struct fling *f = t->f; struct pkt p; int idle = 0;
    fl_rebase(f, y0); fl_drag(f, cur_y); ls_frame(t, 0);
    while (cur_down) {
        int mv = sb_active(f) || (t->anim && t->anim());
        if (read_pkt(&p, mv ? 0 : 1000)) { while (cur_down && read_pkt(&p, 0)) {} fl_drag(f, cur_y); idle = 0; }
        else if (!mv) { if (++idle >= 4) break; continue; }          /* 4 s without a word: its lift was lost */
        ls_frame(t, 0);
    }
    fl_lift(f);
}
static int home_page(int sx, int sy);                                /* alert.inc.c */
/* the finger that has landed on the bar, at row sy: 1 = it goes up (and it is still down); 0 = a tap, for what is there; -1 = it rested,
 * or went another way, and has left: it is for nobody */
static int bar_up(int sy)
{
    struct pkt p; int up = 0, off = 0, idle = 0; const int sx = cur_x; const double t0 = now_ms();
    while (cur_down && !up && idle < 4) {
        const int soon = now_ms() - t0 < 400;
        if (!read_pkt(&p, soon ? 20 : 1000) && !soon) idle++;
        off |= idle || touch_cut || abs(cur_x - sx) > 12 || abs(cur_y - sy) > 12; up = soon && sy - cur_y > 12;
    }
    return up ? 1 : -off;
}
static int ls_touch(struct ltouch *t, int sx, int sy)
{
    struct fling *f = t->f; struct pkt p; int on = sy >= t->top && (!t->bot || sy < t->bot), lit = 0, still = 1, zone = back_zone(sx, sy);
    int caught = on && fl_moving(f), press = t->press && !caught; double t0 = t->t0 = now_ms();
    if (on) fl_press(f, sy);
    if (sy >= YB(456) && t->self != -1) {                            /* the bar at the bottom */
        const int bar = t->bot && sy >= t->bot; int up = 0, off = 0;  /* bar: over one of the page's; a tap there is for its buttons */
        while (cur_down && !up && now_ms() - t0 < 400) { read_pkt(&p, 20); up = sy - cur_y > 12; if (bar && press && !lit && !up && now_ms() - t0 >= 70) ls_frame(t, lit = 1); }
        if (up) {
            ls_frame(t, 0);
            if (t->self == LT_OVER ? home_page(sx, sy) : own_home_gesture(sx, sy, t->self)) { fl_lift(f); return LT_HOME; }
        }
        else do off |= touch_cut || abs(cur_x - sx) > 16 || abs(cur_y - sy) > 16; while (cur_down && read_pkt(&p, 1000));
        fl_lift(f); if (off && lit) ls_frame(t, 0);                   /* (it went another way: no tap) */
        if (up || off || !bar) return LT_NONE;
        if (press && !lit) { ls_frame(t, 1); msleep(40); }
        return LT_TAP;
    }
    while (cur_down) {
        if (touch_cut) { if (lit) ls_frame(t, 0); TOUCH_GONE(); break; }
        int dx = cur_x - sx, dy = cur_y - sy;
        if (still && (t->back || zone == 5) && ls_edge(sx, sy)) {
            if (lit) ls_frame(t, lit = 0);
            int bk = app_back_gesture(sx, sy); if (bk) { fl_lift(f); return bk > 0 ? LT_BACK : LT_NONE; }
        }
        if (still && t->side && abs(dx) > 6 && abs(dx) > abs(dy)) { fl_lift(f); return LT_SIDE; }
        int gate = zone == 5 && dy > 0 ? 14 : caught ? 2 : 8;        /* down from the top it may be the Control Centre */
        if (abs(dy) > gate) { if (!on) fl_press(f, sy); ls_drag(t, dy > 0 ? sy + gate : sy - gate); return LT_NONE; }
        if (still && abs(dx) > (zone ? 18 : 10)) { still = 0; if (lit) ls_frame(t, lit = 0); }   /* sideways: no tap any more */
        double el = now_ms() - t0;
        if (press && still && !lit && el >= 70) { ls_frame(t, lit = 1); continue; }
        if (t->hold && still && !caught && el >= t->hold) { fl_lift(f); return LT_HOLD; }
        int mv = fl_step(f) || (t->anim && t->anim()), w = press && still && !lit ? 20 : t->hold && still && !caught ? 40 : 3000;
        if (mv) ls_frame(t, lit);
        if (!read_pkt(&p, mv ? 0 : w) && !mv && w == 3000) break;
    }
    fl_lift(f);
    if (caught || !still || cur_down || touch_cut) return LT_NONE;
    if (sy < HM_SB_H && !press && f->pos > f->lo + 1) { fl_to(f, f->lo); return LT_NONE; }      /* the status bar: to the top */
    if (press && !lit) { ls_frame(t, 1); msleep(40); }
    return LT_TAP;
}
