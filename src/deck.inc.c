/* deck.inc.c - from an app to the home and between apps, as on an iPhone. The page shrinks under the finger that
 * comes up from the bar, with its foot at the finger; let go, it flies into its icon with the speed it had, or
 * goes back. If the finger stops on the way, the other card comes in at the left and it is the app switcher:
 * swipe sideways, tap a card to open it, throw the app's card up to close it, tap outside for the home. There
 * are two cards at most: the app (0) and Now Playing (1) at its left. Included by gestures.inc.c. */

#define CARD_S 0.62f
#define CARD_W ((W * 62 / 100) & ~1)
#define CARD_H (H * 62 / 100)
#define CARD_GAP (CARD_W + 20.f)
#define CARD_CY (H / 2.f + 14)
#define DK_LIGHT 150                     /* of 256: how much light the blurred home behind the cards keeps */
#define SW_HOLD_MS 260                   /* a finger that stops this long: the switcher */
#define DK_NEAR .0036f                   /* the size of a card, for the eye: its ready-made picture goes on */

static struct {
    struct wback b;
    const uint16_t *pic[2]; uint16_t *small; int n, ready[2];      /* the pages; both at the size of a card (img_app) */
    int app;                             /* whose card 0 is (its icon and its name), -1 HiBy */
    int player_first;                    /* card 0 is Now Playing: there is no recent app */
    struct spr off, x[2], y[2], s[2], lab;                 /* card in the middle; what each one is away from its place, its size; the names */
    int top;                             /* the card that goes over the other */
    struct sprite name[2]; int named[2];
    double last;
    uint32_t gen;                        /* the bar of the last frame (sbl_gen) */
} dk;
static uint16_t *dk_player;              /* the page of Now Playing for its card */

/* a page at the size of a card, four samples for each pixel */
static void card_shrink(uint16_t *dst, const uint16_t *src)
{
    static uint32_t f[2][W + 4]; static uint16_t u0[CARD_W], u1[CARD_W];
    const float st = (float)W / CARD_W, sv = (float)H / CARD_H;
    for (int x = 0; x < CARD_W; x++) { int a = (int)((x + .25f) * st * 2 - .5f), b = (int)((x + .75f) * st * 2 - .5f); u0[x] = (uint16_t)(a > 0 ? a : 0); u1[x] = (uint16_t)(b > W * 2 - 1 ? W * 2 - 1 : b); }
    for (int y = 0; y < CARD_H; y++, dst += CARD_W) {
        for (int k = 0; k < 2; k++) {
            float v = (y + .25f + k * .5f) * sv - .5f; int v4 = (int)(v * 4 + .5f), v0 = v4 >> 2, wy = v4 & 3;
            if (v0 < HM_SB_H) { v0 = HM_SB_H; wy = 0; } if (v0 >= H - 1) { v0 = H - 1; wy = 0; }
            const uint16_t *a = src + v0 * W; fine_row(f[k], (const px2 *)(const void *)a, (const px2 *)(const void *)(wy ? a + W : a), wy, W / 2);
        }
        const uint16_t *p = (const uint16_t *)(const void *)f[0], *q = (const uint16_t *)(const void *)f[1];
        for (int x = 0; x < CARD_W; x += 2) {
            uint32_t a = p[u0[x]] | (uint32_t)p[u0[x + 1]] << 16, b = p[u1[x]] | (uint32_t)p[u1[x + 1]] << 16, c = q[u0[x]] | (uint32_t)q[u0[x + 1]] << 16, e = q[u1[x]] | (uint32_t)q[u1[x + 1]] << 16;
            a = AVG_UP(a, b); c = AVG_UP(c, e); a = AVG_DN(a, c); *(px2 *)(void *)(dst + x) = a;
        }
    }
}
static void dk_ready(int i)
{
    if (dk.ready[i] || !dk.pic[i]) return;
    card_shrink(dk.small + i * CARD_W * CARD_H, dk.pic[i]); dk.ready[i] = 1;
}
static void dk_name(int i)
{
    int pl = i == 1 || dk.player_first; if (dk.named[i]) return;
    free(dk.name[i].rgb); free(dk.name[i].a); memset(&dk.name[i], 0, sizeof dk.name[i]);       /* the one of the last time (dk_begin keeps it) */
    text_sprite(&dk.name[i], pl ? tr("Reproduciendo") : dk.app >= 0 ? app_label(dk.app) : tr("HiBy"), 13, 0xFFFF, 1); dk.named[i] = 1;
}
/* the home out of focus behind the cards, without the icons of its bar: they are not part of it (window.inc.c) */
static void dk_soft(uint16_t *home, uint16_t *soft)
{
    win_bars(home, 0); win_swap(home); glass_blur(home, soft, DK_LIGHT, 256, 0, H); win_swap(home); have_under = 0;
}
/* page: the app's last picture (0: only the player); app: which one; the pages stay where they are, the caller's */
static void dk_begin(const uint16_t *home, const uint16_t *soft, const uint16_t *page, int app)
{
    struct sprite n0 = dk.name[0], n1 = dk.name[1];
    memset(&dk, 0, sizeof dk); dk.name[0] = n0; dk.name[1] = n1;
    dk.b.home = home; dk.b.soft = soft; dk.b.k = 0; dk.small = img_app; dk.app = app;
    dk.pic[0] = page; dk.n = 1; win_bars(home, page);
    dk.off = spr_make(0, 0, .42f, .86f); dk.lab = spr_make(0, 0, .25f, 1);
    for (int i = 0; i < 2; i++) { dk.x[i] = spr_make(0, 0, .40f, .80f); dk.y[i] = spr_make(0, 0, .40f, .80f); dk.s[i] = spr_make(CARD_S, CARD_S, .38f, .74f); }
}
static void player_card(uint16_t *d);
/* the card of Now Playing: some 20 ms the first time */
static int dk_add_player(void)
{
    if (dk.n > 1 || dk.player_first) return 1;
    if (!dk_player) dk_player = lazy_alloc((void **)&dk_player, HM_FRAME_BYTES, 0);
    if (!dk_player) return 0;
    player_card(dk_player); dk.pic[1] = dk_player; dk_ready(1); dk.n = 2;
    return 1;
}
static void dk_place(int i, float *cx, float *cy) { *cx = W / 2.f + (dk.off.x - i) * CARD_GAP + dk.x[i].x; *cy = CARD_CY + dk.y[i].x; }
static void dk_card(int i)
{
    float cx, cy, s = dk.s[i].x, w = W * s, h = H * s; dk_place(i, &cx, &cy);
    if (cx + w / 2 < 0 || cx - w / 2 > W || cy + h / 2 < 0 || cy - h / 2 > H) return;
    if (dk.ready[i] && fabsf(s - CARD_S) < DK_NEAR) {
        layer_pitch = CARD_W; layer_blit(fr0, dk.small + i * CARD_W * CARD_H, 0, 0, CARD_W, CARD_H, win_r(CARD_W), cx, cy, 1, 1, 255, 0, 0, H); layer_pitch = W;
        win_at(dk.pic[i], cx - w / 2, cy - h / 2, w, h, win_r(w));
    } else win_page(fr0, dk.pic[i], cx - w / 2, cy - h / 2, w, h, win_r(w), 255);
    if (dk.lab.x > .02f) {
        dk_name(i); const struct sprite *t = &dk.name[i]; int pl = i == 1 || dk.player_first, a = pl ? app_by_id("nowplaying") : dk.app, al = dk.lab.x >= 1 ? 255 : (int)(255 * dk.lab.x);
        const struct sprite *ic = a >= 0 ? &apps[a].icon[0] : 0; int iw = ic && ic->w ? 22 : 0, tot = iw + (iw ? 6 : 0) + t->w, x0 = (int)(cx - tot / 2.f + .5f), y0 = (int)(cy - h / 2 - 30);
        if (iw) blit_xf(fr0, ic, x0 + iw / 2.f, y0 + iw / 2.f, 0, (float)iw / ic->w, al, 32);
        blit(fr0, t, x0 + iw + (iw ? 6 : 0), y0 + (iw ? iw : 22) / 2 - t->h / 2, 32, al);
    }
}
static void dk_draw(void)
{
    float cx, cy, w = W * dk.s[0].x, h = H * dk.s[0].x; dk_place(0, &cx, &cy);
    if (dk.n > 1 && dk.top != 0) back_draw(fr0, &dk.b, 0, 0, 0, 0, 0); else back_draw(fr0, &dk.b, cx - w / 2, cy - h / 2, w, h, win_r(w));
    for (int k = 0; k < dk.n; k++) dk_card(k == 0 ? (dk.n > 1 ? !dk.top : 0) : dk.top);
    win_show(); dk.gen = sbl_gen;
}
static void dk_still(void) { sbl_sample(); if (dk.gen != sbl_gen) dk_draw(); }      /* nothing moves: a new minute, the volume, the battery */
/* one step of everything that moves; 0: all at rest */
static int dk_step(float dt)
{
    int m = spr_tick(&dk.off, dt, .002f) | spr_tick(&dk.lab, dt, .01f);
    for (int i = 0; i < 2; i++) m |= spr_tick(&dk.x[i], dt, .3f) | spr_tick(&dk.y[i], dt, .3f) | spr_tick(&dk.s[i], dt, .0015f);
    return m;
}
/* every card to its own place in the row, whatever the finger left */
static void dk_rest(void) { for (int i = 0; i < 2; i++) { dk.x[i].to = dk.y[i].to = 0; dk.s[i].to = CARD_S; } }
/* a place along the row: past its ends it gives */
static float dk_along(float o) { const float hi = dk.n - 1; return o < 0 ? rb_give(o * CARD_GAP, W) / CARD_GAP : o > hi ? hi + rb_give((o - hi) * CARD_GAP, W) / CARD_GAP : o; }
/* the finger lets the row go: the nearest card, with the speed it had */
static void dk_snap(float vx) { dk.off.to = dk.off.x + vx / CARD_GAP * .16f > .5f && dk.n > 1; dk.off.v = vx / CARD_GAP; }
static void dk_play(void) { dk.last = 0; int m; do { m = dk_step(mo_dt(&dk.last)); dk_draw(); } while (m); }

/* ---- the finger from the bar up. Returns what to do when it leaves */
enum { DK_BACK, DK_HOME, DK_DECK };
static void dk_follow(int sx, int sy)                    /* card 0 where the finger says */
{
    float d = sy - cur_y, u, s, foot, top; if (d < 0) d = 0;
    const float d0 = H * .42f, s0 = 1 - .9f * .42f, s1 = .38f;
    s = d < d0 ? 1 - .9f * d / H : s1 + (s0 - s1) * expf(-.9f * (d - d0) / H / (s0 - s1));
    u = d < 90 ? d / 90 : 1;
    foot = sy - d + (H - sy) * (1 - u) + .12f * d; top = foot - H * s; if (top < 8 * u) foot += 8 * u - top;
    dk.s[0].to = s; dk.x[0].to = (cur_x - sx) * u; dk.y[0].to = foot - H * s / 2 - CARD_CY;
}
static int dk_drag(int sx, int sy)
{
    struct pkt p; double t0 = now_ms(), still = 0, ht[16]; int hx[16], hy[16], hn = 0, armed = 0, up = 0, ax = 0, ay = 0; float vx = 0, vy = 0;
    dk.s[0].x = 1; dk.y[0].x = H / 2.f - CARD_CY;
    spr_kind(&dk.s[0], .13f, 1); spr_kind(&dk.x[0], .13f, 1); spr_kind(&dk.y[0], .13f, 1);
    dk.last = now_ms() - 16;
    while (!up) {
        int got = read_pkt(&p, 0);
        /* a made-up swipe (fake_pkt) always has its next point: one per frame */
        while (got && p.down && !fake_home_req && read_pkt(&p, 0)) {}
        up = (got && !p.down) || !cur_down;
        double t = now_ms();
        if (!up || !hn) { ht[hn & 15] = t; hx[hn & 15] = cur_x; hy[hn & 15] = cur_y; hn++; }
        /* speed over the last ~80 ms */
        vx = vy = 0;
        for (int k = hn - 1 < 15 ? hn - 1 : 15; k > 0; k--) {
            int i = (hn - 1 - k) & 15, l = (hn - 1) & 15; double q = ht[l] - ht[i];
            if (q <= 90) { if (q >= 12) { vx = (float)((hx[l] - hx[i]) * 1000 / q); vy = (float)((hy[l] - hy[i]) * 1000 / q); } break; }
        }
        int d = sy - cur_y;
        if (!armed && !up) {
            if (d > H * .075f && t - t0 > 90 && fabsf(vx) + fabsf(vy) < 260) {
                if (!still) still = t;
                else if (t - still > SW_HOLD_MS) {       /* it stopped: the other card comes in and this one goes to its place beside it */
                    armed = 1; ax = cur_x; ay = cur_y; lg("multitarea armada"); dk_ready(0); dk_rest();
                    spr_kind(&dk.s[0], .32f, .74f); spr_kind(&dk.x[0], .32f, .80f); spr_kind(&dk.y[0], .32f, .80f);
                    if (dk_add_player()) { dk.x[1] = spr_make(-90, 0, .42f, .80f); dk.last = now_ms() - 16; }
                    dk.lab.to = 1;
                }
            } else still = 0;
        }
        if (!armed) dk_follow(sx, sy);
        else if (!up) {                                  /* they are in the row, the finger stays: it takes the whole row along, and up or down a little */
            dk.off.x = dk.off.to = dk_along((cur_x - ax) / CARD_GAP); dk.off.v = 0;
            dk.y[0].to = dk.y[1].to = rb_give(cur_y - ay, 40);
        }
        int m = dk_step(mo_dt(&dk.last));
        if (m || got) dk_draw(); else if (!up) { msleep(4); dk_still(); }
    }
    for (int i = 0; i < 2; i++) { spr_kind(&dk.s[i], .38f, .78f); spr_kind(&dk.x[i], .42f, .80f); spr_kind(&dk.y[i], .42f, .80f); }
    if (armed) { dk_snap(vx); return DK_DECK; }          /* (dk_run puts the cards at rest) */
    double all = now_ms() - t0; int d = sy - cur_y;      /* a very short swipe has few points: its mean counts too */
    int fling = vy < -450 || (d > 40 && all > 0 && d / all > .45);
    lg("gesto: suelta a %d px, %.0f px/s", d, vy);
    return (d > H * .17f || fling) && !(vy > 250 && d < H * .45f) ? DK_HOME : DK_BACK;
}
/* not far enough: the page goes back to its place */
static void dk_back(void)
{
    dk.lab.to = 0; dk.s[0].to = 1; dk.x[0].to = 0; dk.y[0].to = H / 2.f - CARD_CY;
    spr_kind(&dk.s[0], .30f, .95f); spr_kind(&dk.x[0], .30f, .95f); spr_kind(&dk.y[0], .30f, .95f);
    dk_play();
}
/* home: the app's card flies into its icon (hand: see win_home) */
static void dk_home(int hand)
{
    float cx, cy, tx, ty, s = dk.s[0].x; dk_place(0, &cx, &cy);
    struct win q = { cx, cy, W * s, H * s, dk.x[0].v + dk.off.v * CARD_GAP, dk.y[0].v, W * dk.s[0].v };
    int there = app_spot(dk.app, &tx, &ty);
    if (dk.n > 1 && dk.ready[1]) { win_side.pic = dk.small + CARD_W * CARD_H; win_side.w = CARD_W; win_side.h = CARD_H; dk_place(1, &win_side.cx, &win_side.cy); }
    win_home(dk.b.home, dk.b.soft, dk.pic[0], dk.app, q, tx, ty, there, hand, 0);
}
/* the home comes back into view, sharp and bright, with nothing over it */
static void home_reveal(const uint16_t *home, const uint16_t *soft, int k0)
{
    struct wback b = { home, soft, k0 }; struct spr s = spr_make((float)k0, 32, .34f, 1);
    double last = 0; int m; win_bars(home, 0);
    do { m = spr_tick(&s, mo_dt(&last), .5f); b.k = (int)(s.x + .5f); back_draw(fr0, &b, 0, 0, 0, 0, 0); win_show(); } while (m);
}

/* ---- the switcher at rest. Returns SW_*; the card that was chosen already fills the screen */
enum { SW_HOME, SW_APP, SW_PLAYER, SW_CLOSED };
static void dk_open(int i)
{
    dk.top = i; dk.lab.to = 0; win_bars(0, dk.pic[i]);
    dk.s[i].to = 1; dk.x[i].to = -(dk.off.x - i) * CARD_GAP; dk.y[i].to = H / 2.f - CARD_CY; dk.off.to = dk.off.x; dk.off.v = 0;
    if (dk.n > 1) dk.x[!i].to = i ? W * .7f : -W * .7f;
    spr_kind(&dk.s[i], .38f, .90f); spr_kind(&dk.x[i], .38f, .92f); spr_kind(&dk.y[i], .38f, .92f);
    dk_play();
}
static int dk_run(int has_app)
{
    struct pkt p; int res = -1, moving = 1, was = 0; dk.last = now_ms() - 16; dk.lab.to = 1; dk_ready(0); dk_rest();
    int hit = -1, mode = 0, tx = 0, ty = 0; float o0 = 0, vx = 0, vy = 0; double ht[8]; int hx[8], hy[8], hn = 0;
    while (res < 0) {
        int got = GRABBED(was && mode, read_pkt(&p, moving || was ? 0 : 300)), dn = got && p.down;
        while (got && p.down && GRABBED(was && mode, read_pkt(&p, 0))) {}
        if (dn && !was) {                     /* a finger lands (it catches the cards in motion) */
            was = 1; mode = 0; tx = cur_x; ty = cur_y; o0 = dk.off.x; hit = -1; hn = 0;
            if (ty >= YB(456)) { res = SW_HOME; break; }
            for (int i = 0; i < dk.n; i++) { float cx, cy; dk_place(i, &cx, &cy); if (fabsf(tx - cx) < CARD_W / 2.f && ty > cy - CARD_H / 2.f - 30 && ty < cy + CARD_H / 2.f) hit = i; }
        }
        if (was && cur_down) {
            if (touch_cut == 1) continue;
            double t = now_ms(); ht[hn & 7] = t; hx[hn & 7] = cur_x; hy[hn & 7] = cur_y; hn++;
            vx = vy = 0; for (int k = hn - 1 < 7 ? hn - 1 : 7; k > 0; k--) { int i = (hn - 1 - k) & 7, l = (hn - 1) & 7; double q = ht[l] - ht[i]; if (q <= 90) { if (q >= 12) { vx = (float)((hx[l] - hx[i]) * 1000 / q); vy = (float)((hy[l] - hy[i]) * 1000 / q); } break; } }
            int dx = cur_x - tx, dy = cur_y - ty;
            if (!mode && (abs(dx) > 9 || abs(dy) > 9)) { mode = abs(dx) >= abs(dy) ? 1 : hit >= 0 ? 2 : 3; tx = cur_x; ty = cur_y; dx = dy = 0; o0 = dk.off.x; if (mode == 2) { dk.top = hit; ty = (int)(cur_y - dk.y[hit].x); } }
            if (mode == 1) {
                dk.off.x = dk.off.to = dk_along(o0 + dx / CARD_GAP); dk.off.v = 0; moving = 1;
            } else if (mode == 2) {
                float l = dy; if (l < 0 && !(hit == 0 && has_app)) l = rb_give(l, H * .35f); if (l > 0) l = rb_give(l, H * .8f);
                dk.y[hit].x = dk.y[hit].to = l; dk.y[hit].v = 0; moving = 1;
            }
        } else if (was) {                                /* it leaves */
            was = 0; if (touch_cut) { vx = vy = 0; if (!mode) continue; }
            if (mode == 1) {
                dk_snap(vx); moving = 1;
            } else if (mode == 2) {
                float l = dk.y[hit].x; dk.y[hit].v = vy;
                if (hit == 0 && has_app && l < 0 && (l < -H * .23f || vy < -600)) {           /* thrown away: closed */
                    float v = vy < -900 ? vy : -900; double last = 0;
                    while (dk.y[0].x > -H * .5f - CARD_H * .5f - 40) { float dt = mo_dt(&last); dk.y[0].x += v * dt; v *= 1 + 2.2f * dt; dk.x[1].x -= 420 * dt; dk.lab.to = 0; spr_tick(&dk.lab, dt, .01f); dk_draw(); }
                    lg("multitarea: app cerrada"); res = SW_CLOSED;
                } else if (l > 34 || (vy > 500 && l > 0)) { dk_open(hit); res = hit == 0 && has_app ? SW_APP : SW_PLAYER; }
                else { dk.y[hit].to = 0; moving = 1; }
            } else if (!mode) {
                if (hit < 0) res = SW_HOME; else { dk_open(hit); res = hit == 0 && has_app ? SW_APP : SW_PLAYER; }
            }
        }
        if (res >= 0) break;
        if (moving || got) { moving = dk_step(mo_dt(&dk.last)); dk_draw(); }
        else { if (was) msleep(4); dk_still(); dk.last = now_ms() - 16; }      /* (a finger that rests on a card) */
    }
    return res;
}
