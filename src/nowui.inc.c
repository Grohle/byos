/* nowui.inc.c - Now Playing of Music, as in iOS 26, and the context menu of songs and albums. Included right after
 * music.inc.c.
 *
 * The page is a sheet. It comes up from the mini player with the finger, or on a spring if it is tapped (nu_open; the cover
 * flies from the miniature to its place), or from anywhere else on its own (np_app_run, np_from_edge), and it goes down by
 * pulling it, sideways with the back gesture, and up from the bar to the home. All of that is one thing, the ride of a page
 * (struct ride, gestures.inc.c): 1:1 with the finger, with its speed when it is let go, and a finger that lands half way has it
 * where it is.
 *
 * Inside, everything that moves has a spring of its own in `nu`, and there is one step for all of them, nu_step: it says which
 * bands of rows have to be painted again (NB_*, they do not overlap) and nu_paint paints them, in fr0 while the page is in its
 * place and in the picture of the page (img_sheet) while it is on its way. So nothing waits for anything: the lyrics go on while
 * the page is being pulled, the cover turns back half way to the lyrics, a finger is attended in the middle of all of it.
 *   nu.bg     320x480, the cover out of focus and darker                       once per song
 *   nu.page   the same with the status bar and the handle                      when one of them changes
 *   nu.art    the cover, 232x232 (the album's in the library, or the player's enlarged), and the same at 116 and 52
 *   img_under what is beneath the page (Music without its mini player, the home, another screen)
 *   img_sheet the page on its way; img_base, img_app: scratch
 * At rest only the bar of the song is painted, once a second, or the lyrics when the verse changes.
 *
 * The bar of the song is dragged to go to another point of it: the order 'Q' of the library (playctl.inc.c). NU_SEEK 0 takes it out. */

#define NU_SEEK 1
#define NU_HM (H - MU_MINI_H)           /* top edge of the mini player */
#define NU_S MU_BS                      /* the big cover (232, the one of the album's page) */
#define NU_S2 (NU_S / 2)
#define NU_AY YM(50)                    /* y of the big cover */
#define NU_PAUSE 0.80f                  /* its size when it does not play */
#define NU_TY YB(324)                   /* base line of the title */
#define NU_RY YB(346)                   /* and of the artist */
#define NU_BY YB(366)                   /* the bar of the song */
#define NU_TMY YB(386)                  /* its times */
#define NU_CY YB(422)                   /* the controls */
#define NU_LBX 52                       /* the button of the lyrics (at the left, at the bottom) */
#define NU_LBY YB(466)
#define NU_SA 52                        /* the small cover, with the lyrics */
#define NU_SAX 20
#define NU_SAY 46
/* the bands: HM_SB_H .. NU_LY0 .. NU_LY1 is the cover with its texts, or the head and the lyrics */
#define NU_LY0 108
#define NU_LY1 YB(354)
#define NU_PB1 YB(392)                  /* the bar and its times */
#define NU_CB1 YB(449)                  /* the controls; from there down, the button of the lyrics, also when it swells under the finger */
enum { NB_STAT = 1, NB_ART = 2, NB_LYR = 4, NB_PROG = 8, NB_CTL = 16, NB_FOOT = 32, NB_MID = NB_ART | NB_LYR, NB_ALL = 63 };
enum { NH_PREV, NH_PLAY, NH_NEXT, NH_DOTS, NH_LYR, NH_HEAD, NH_TEXT, NH_FIND, NH_SHUF, NH_REP, NH_BAR, NH_N };      /* what can be under a finger */

struct nu_line { int t, off, y, h; };
static struct {
    uint16_t *bg, *page, *art;
    int art_src;                          /* 0 none, 1 the player's enlarged, 2 the sharp one */
    struct np_info ni; uint16_t cov[NP_COVER * NP_COVER]; int cov_ok; uint32_t cov_sum;
    int trk, alb;                         /* in the library (-1: it is not there) */
    uint16_t avg, c_sub, c_trk, c_fill;   /* colours that come from the background */
    int playing, hold; double hold_t;     /* what was touched counts until the player says the same */
    int raw_pos, anc; double anc_t; int shown_sec;
    double pend_t; uint32_t pend_id;      /* a new song that waits for its cover */
    /* what moves */
    double last, poll_t, full_t, stat_t; uint32_t sb_gen; int mv, need, riding;      /* last step and last looks at the player; something is on its way; bands to paint anyway; the whole page is */
    struct spr sc, lt, pp, sh, rp, li, hl;      /* size of the cover; 0 cover .. 1 lyrics; play .. pause; the marks of shuffle and repeat; the button of the lyrics has any; the verse lights up */
    struct spr pr[NH_N], go[2];           /* each button under the finger; the arrows of previous and next going on one place */
    struct spr sk, so, sd;                /* the bar under the finger; px it gives past its ends; how far from the song it is shown (it goes back) */
    int lyr, press, scrub, nofoot; float sf;      /* lyrics (or on the way to them); the button that is held, -1; a finger has the bar, and where; nofoot: a card covers the foot */
    double seek_t, seek_g; int seek_from; /* an order to jump on its way; until when positions of the old place do not count; where the song was */
    /* lyrics */
    char *lbuf; struct nu_line *ll; int nl, synced, lcur, lold, ltot, lneed;      /* lneed: not read yet */
    struct spr ls, lg;                    /* the scroll, and the one of the lines below, that follow it a little later */
    struct fling lf; double lfree;        /* the finger has moved the lyrics: since when they are still (0: they follow the song) */
    int loff;                             /* [offset:] of the lyrics, ms (positive: earlier) */
} nu;
#define NU_LBACK 3000                   /* ms after which lyrics moved by hand go back to the verse that sounds */
#define NU_LEAD_MS 11                   /* half a frame of the panel: the verse changes centred on its mark */

/* ------------------------------------------------------------------ tools */
static float nu_clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static uint16_t nu_ink(uint16_t c, uint16_t under, float a) { return a >= 1 ? c : mix565(c, under, a <= 0 ? 0 : (unsigned)(a * 255)); }      /* a colour that fades into what is under it */
/* a smooth disc; only the rows [y0, y1) */
static void nu_disc(uint16_t *d, float cx, float cy, float r, uint16_t col, int alpha, int y0, int y1)
{
    int ya = (int)(cy - r - 1), yb = (int)(cy + r + 2); if (ya < y0) ya = y0; if (yb > y1) yb = y1;
    if (alpha <= 0) return;
    for (int y = ya; y < yb; y++) {
        if (y < 0 || y >= H) continue;
        for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
            if (x < 0 || x >= W) continue;
            float dx = x + .5f - cx, dy = y + .5f - cy, q = dx * dx + dy * dy, c = 1;
            if (q > (r - .5f) * (r - .5f)) { c = r + .5f - sqrtf(q); if (c <= 0) continue; }
            d[y * W + x] = mix565(col, d[y * W + x], (unsigned)(alpha * (c > 1 ? 1 : c)));
        }
    }
}
/* a ring th px thick; sides: only its arcs at the left and at the right (radio waves) */
static void nu_ring(uint16_t *d, float cx, float cy, float r, float th, uint16_t col, int sides)
{
    for (int y = (int)(cy - r - th); y <= (int)(cy + r + th); y++) {
        if (y < 0 || y >= H) continue;
        for (int x = (int)(cx - r - th); x <= (int)(cx + r + th); x++) {
            if (x < 0 || x >= W) continue;
            float dx = x + .5f - cx, dy = y + .5f - cy;
            if (sides && fabsf(dx) < fabsf(dy) * 1.1f) continue;
            float c = th / 2 + .5f - fabsf(sqrtf(dx * dx + dy * dy) - r);
            if (c <= 0) continue; if (c > 1) c = 1;
            d[y * W + x] = mix565(col, d[y * W + x], (unsigned)(255 * c));
        }
    }
}
/* a convex polygon of 3 or 4 points, rad px fatter all around: soft corners, smooth at any place and size. By distance to its sides */
static void nu_poly(uint16_t *d, const float (*v)[2], int n, float rad, uint16_t col, int alpha)
{
    float xa = v[0][0], xb = xa, ya = v[0][1], yb = ya, ex[4], ey[4], qi[4];
    for (int i = 0; i < n; i++) {
        const int j = (i + 1) % n; ex[i] = v[j][0] - v[i][0]; ey[i] = v[j][1] - v[i][1]; const float q = ex[i] * ex[i] + ey[i] * ey[i]; qi[i] = q > 1e-4f ? 1 / q : 0;
        if (v[i][0] < xa) xa = v[i][0]; if (v[i][0] > xb) xb = v[i][0]; if (v[i][1] < ya) ya = v[i][1]; if (v[i][1] > yb) yb = v[i][1];
    }
    int x0 = (int)floorf(xa - rad - .5f), x1 = (int)ceilf(xb + rad + .5f), y0 = (int)floorf(ya - rad - .5f), y1 = (int)ceilf(yb + rad + .5f);
    if (x0 < 0) x0 = 0; if (x1 > W) x1 = W; if (y0 < 0) y0 = 0; if (y1 > H) y1 = H;
    if (alpha <= 2) return;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
        const float px = x + .5f, py = y + .5f; float m = 1e9f; int pos = 0, neg = 0;
        for (int i = 0; i < n; i++) {
            const float wx = px - v[i][0], wy = py - v[i][1], s = ex[i] * wy - ey[i] * wx; float t = (wx * ex[i] + wy * ey[i]) * qi[i];
            t = t < 0 ? 0 : t > 1 ? 1 : t; const float bx = wx - ex[i] * t, by = wy - ey[i] * t, q = bx * bx + by * by;
            if (q < m) m = q; pos |= s > 0; neg |= s < 0;
        }
        float c = 1; if (pos && neg) { if (m >= (rad + .5f) * (rad + .5f)) continue; c = rad + .5f - sqrtf(m); if (c > 1) c = 1; }
        else if (rad < .5f) { c = rad + .5f + sqrtf(m); if (c > 1) c = 1; }
        uint16_t *o = d + y * W + x; const int k = (int)(alpha * c); *o = k >= 250 ? col : mix565(col, *o, (unsigned)k);
    }
}
/* an arrow head: its base at xb, its tip w px away (dir 1 right, -1 left), h px tall, with soft corners */
static void nu_arrow(uint16_t *d, float xb, float cy, float w, float h, int dir, uint16_t col, int alpha)
{
    if (w < 1 || h < 1) return;
    const float in = w * h / (h + 2 * sqrtf(w * w + h * h / 4)), rad = in * .30f, q = .70f, xi = xb + dir * in;      /* the circle inside it: what the corners lose */
    const float v[3][2] = { { xi - dir * in * q, cy - h / 2 * q }, { xi - dir * in * q, cy + h / 2 * q }, { xi + dir * (w - in) * q, cy } };
    nu_poly(d, v, 3, rad, col, alpha);
}
/* a capsule from (x0, y0) to (x1, y1), only what is at the left of xc; smooth at any place; rows [cy0, cy1) */
static void nu_bar(uint16_t *d, float x0, float y0, float x1, float y1, float xc, uint16_t col, int cy0, int cy1)
{
    const float hh = (y1 - y0) / 2, cy = (y0 + y1) / 2; int ya = (int)floorf(y0), yb = (int)ceilf(y1);
    if (ya < cy0) ya = cy0; if (yb > cy1) yb = cy1; if (xc <= x0 || hh <= 0) return;
    for (int y = ya; y < yb; y++) {
        float l[4], r[4], la = 1e9f, lb = -1e9f, ra = -1e9f, rb = 1e9f; int n = 0; uint16_t *o = d + y * W;
        for (int k = 0; k < 4; k++) {                    /* its two ends at four heights inside the row */
            const float t = y + (k * 2 + 1) / 8.f - cy; if (fabsf(t) >= hh) continue;
            const float e = hh - sqrtf(hh * hh - t * t), a = x0 + e; float b = x1 - e; if (b > xc) b = xc; if (b <= a) continue;
            l[n] = a; r[n++] = b; if (a < la) la = a; if (a > lb) lb = a; if (b > ra) ra = b; if (b < rb) rb = b;
        }
        if (!n) continue;
        int xa = (int)floorf(la), xb = (int)ceilf(ra), fa = (int)ceilf(lb), fb = (int)floorf(rb); if (fb <= fa) fa = fb = xb;
        if (xa < 0) xa = 0; if (xb > W) xb = W;
        for (int x = xa; x < xb; x++) {
            if (x == fa && fb > fa) { if (fb > xb) fb = xb; aa_span(o, fa, fb, col, 255 * n / 4); x = fb - 1; continue; }
            float c = 0; for (int k = 0; k < n; k++) { const float a = l[k] > x ? l[k] : x, b = r[k] < x + 1 ? r[k] : x + 1; if (b > a) c += b - a; }
            if (c > 0) o[x] = mix565(col, o[x], (unsigned)(255 * c / 4));
        }
    }
}
static void nu_fmt(char *b, int n, int ms, int neg)
{
    int s = ms < 0 ? 0 : ms / 1000;
    snprintf(b, n, "%s%d:%02d", neg ? "-" : "", s / 60, s % 60);
}
/* what the thread of nowplay publishes; *cov_for = the cover is this song's */
static void nu_snap(struct np_info *o, uint16_t *cov, int *cov_ok, int *cov_for)
{
    pthread_mutex_lock(&npx_mu);
    *o = npx; *cov_for = npx_cov_track == npx.track_id;
    if (cov && *cov_for) memcpy(cov, npx_cov, sizeof npx_cov);
    if (cov_ok) *cov_ok = npx_cov_ok;
    pthread_mutex_unlock(&npx_mu);
}
/* the thread reads tags and cover again (they were edited, or another one was found) */
static void nu_npx_refresh(void)
{
    pthread_mutex_lock(&npx_mu); npx_cov_track = 0xffffffffu; np_mc.key[0] = 0; pthread_mutex_unlock(&npx_mu);
}
/* the player's keys from another thread: pc_key waits 80 ms and nothing here may stop */
static void *nu_key_thread(void *a) { int k = (int)(intptr_t)a; if (k == 0) pc_prev(); else if (k == 1) pc_toggle_or_replay(); else pc_next(); return 0; }
static void nu_key(int k)
{
    pthread_t th;
    if (!pthread_create(&th, 0, nu_key_thread, (void *)(intptr_t)k)) pthread_detach(th); else nu_key_thread((void *)(intptr_t)k);
}

/* ------------------------------------------------------------------ the pictures that stay */
/* the background: 6x8 means of the cover, with more colour and darker, enlarged smoothly and dithered (no steps in RGB565) */
static void nu_make_bg(void)
{
    double t0 = now_ms();
    static int g[8][6][3]; float sr = 0, sg = 0, sb = 0;                 /* levels of RGB565, 11 bits of fraction */
    for (int gy = 0; gy < 8; gy++) for (int gx = 0; gx < 6; gx++) {
        float r = 58, gg = 58, b = 64;
        if (nu.cov_ok) {
            unsigned ar = 0, ag = 0, ab = 0, cnt = 0;
            int st = NP_COVER / 8, x0 = gx * st, y0 = gy * st;
            for (int y = y0; y < y0 + st; y += 2) for (int x = x0; x < x0 + st; x += 2) {
                uint16_t p = nu.cov[y * NP_COVER + x]; ar += p >> 11; ag += (p >> 5) & 63; ab += p & 31; cnt++;
            }
            if (!cnt) cnt = 1;
            r = ar * 255.f / (cnt * 31); gg = ag * 255.f / (cnt * 63); b = ab * 255.f / (cnt * 31);
        }
        float l = .299f * r + .587f * gg + .114f * b;
        r = l + (r - l) * 1.3f; gg = l + (gg - l) * 1.3f; b = l + (b - l) * 1.3f;   /* more colour (iOS) */
        float l2 = .299f * r + .587f * gg + .114f * b, k = l2 > 118 ? 118 / l2 : 1;  /* light covers: white text has to be read */
        k *= 0.66f; r = nu_clampf(r * k, 0, 255); gg = nu_clampf(gg * k, 0, 255); b = nu_clampf(b * k, 0, 255);
        g[gy][gx][0] = (int)(r * (2048 / 8.225f)); g[gy][gx][1] = (int)(gg * (2048 / 4.048f)); g[gy][gx][2] = (int)(b * (2048 / 8.225f));
        sr += r; sg += gg; sb += b;
    }
    nu.avg = rgb((int)(sr / 48), (int)(sg / 48), (int)(sb / 48));
    nu.c_sub = blend565(nu.avg, 0xFFFF, 19); nu.c_trk = blend565(nu.avg, 0xFFFF, 8); nu.c_fill = blend565(nu.avg, 0xFFFF, 27);
    static const int bay[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    static uint8_t x0[W]; static short xt[W];
    for (int x = 0; x < W; x++) {
        float f = (x + .5f) * 6 / W - .5f; if (f < 0) f = 0; if (f > 5) f = 5;
        int i = (int)f; if (i > 4) i = 4; float t = f - i; x0[x] = (uint8_t)i; xt[x] = (short)(t * t * (3 - 2 * t) * 256 + .5f);
    }
    for (int y = 0; y < H; y++) {
        float f = (y + .5f) * 8 / H - .5f; if (f < 0) f = 0; if (f > 7) f = 7;
        int i = (int)f; if (i > 6) i = 6; float t = f - i; const int ty = (int)(t * t * (3 - 2 * t) * 256 + .5f), v = 256 - 72 * y / H;      /* a little darker at the bottom */
        int row[6][3]; for (int gx = 0; gx < 6; gx++) for (int c = 0; c < 3; c++) row[gx][c] = (g[i][gx][c] + ((g[i + 1][gx][c] - g[i][gx][c]) * ty >> 8)) * v >> 8;
        uint16_t *d = nu.bg + y * W; const int *by = bay[y & 3];
        for (int x = 0; x < W; x++) {
            const int *p = row[x0[x]], *q = p + 3, u = xt[x], dt = by[x & 3] * 128;
            const int r = (p[0] + ((q[0] - p[0]) * u >> 8) + dt) >> 11, gg = (p[1] + ((q[1] - p[1]) * u >> 8) + dt) >> 11, b = (p[2] + ((q[2] - p[2]) * u >> 8) + dt) >> 11;
            d[x] = (uint16_t)((r > 31 ? 31 : r) << 11 | (gg > 63 ? 63 : gg) << 5 | (b > 31 ? 31 : b));
        }
    }
    lg("np: fondo en %.1f ms", now_ms() - t0);
}
/* The sharp cover without the library (Now Playing opened by the gesture, the Control Centre or its icon, with Music closed): a
 * thread (nice 10) takes it from the song with Music's own cache (mu_cover_make, by the file's folder) and the page changes it when
 * it is there. */
static pthread_mutex_t nu_bc_mu = PTHREAD_MUTEX_INITIALIZER;
static uint16_t nu_bc_px[NU_S * NU_S];
static char nu_bc_path[600]; static uint32_t nu_bc_trk, nu_bc_want; static volatile int nu_bc_ready, nu_bc_busy;
static void *nu_bc_thread(void *a)
{
    (void)a; thread_nice(10);
    for (;;) {
        pthread_mutex_lock(&nu_bc_mu); char path[600]; snprintf(path, sizeof path, "%s", nu_bc_path); uint32_t id = nu_bc_want; pthread_mutex_unlock(&nu_bc_mu);
        uint16_t *px = malloc(NU_S * NU_S * 2), *tmp = malloc(MU_GS * MU_GS * 2);
        int r = px && tmp ? mu_cover_make(path, MC_B, px, tmp) : -1;
        pthread_mutex_lock(&nu_bc_mu);
        if (!r && id == nu_bc_want) { memcpy(nu_bc_px, px, sizeof nu_bc_px); nu_bc_trk = id; nu_bc_ready = 1; }
        int again = id != nu_bc_want;                 /* another song meanwhile */
        if (!again) nu_bc_busy = 0;
        pthread_mutex_unlock(&nu_bc_mu);
        free(px); free(tmp);
        if (!again) break;
    }
    return 0;
}
static void nu_bc_request(const char *path, uint32_t id)
{
    if (!path[0]) return;
    pthread_mutex_lock(&nu_bc_mu);
    if (nu_bc_ready && nu_bc_trk == id) { pthread_mutex_unlock(&nu_bc_mu); return; }
    nu_bc_ready = 0; nu_bc_want = id; snprintf(nu_bc_path, sizeof nu_bc_path, "%s", path);
    int start = !nu_bc_busy; if (start) nu_bc_busy = 1;
    pthread_mutex_unlock(&nu_bc_mu);
    if (start) { pthread_t th; if (!pthread_create(&th, 0, nu_bc_thread, 0)) pthread_detach(th); else nu_bc_busy = 0; }
}
/* 1 if the sharp one of this song is there already (it is copied into nu.art) */
static int nu_bc_take(void)
{
    int ok = 0;
    pthread_mutex_lock(&nu_bc_mu);
    if (nu_bc_ready && nu_bc_trk == nu.ni.track_id && nu.art) { memcpy(nu.art, nu_bc_px, sizeof nu_bc_px); ok = 1; }
    pthread_mutex_unlock(&nu_bc_mu);
    return ok;
}
/* a picture n px wide in m: the mean of what each pixel covers */
static void nu_shrink(uint16_t *d, int m, const uint16_t *s, int n)
{
    for (int y = 0; y < m; y++) for (int x = 0; x < m; x++) {
        const int y0 = y * n / m, y1 = (y + 1) * n / m, x0 = x * n / m, x1 = (x + 1) * n / m, c = (y1 - y0) * (x1 - x0); int r = c / 2, g = r, b = r;
        for (int v = y0; v < y1; v++) for (int u = x0; u < x1; u++) { const uint16_t p = s[v * n + u]; r += p >> 11; g += p >> 5 & 63; b += p & 31; }
        *d++ = (uint16_t)((r / c) << 11 | (g / c) << 5 | b / c);
    }
}
/* the smaller ones: from 232 to 40 px in one step it would be all points */
static void nu_art_sizes(void)
{
    uint16_t *a = nu.art + NU_S * NU_S;
    nu_shrink(a, NU_S2, nu.art, NU_S); nu_shrink(a + NU_S2 * NU_S2, NU_SA, a, NU_S2);
}
/* the sharp one of the library, if it is there; otherwise the player's, enlarged (bilinear) */
static void nu_make_art(void)
{
    int lib_none = 0;
    if (nu.alb >= 0) {
        double t; int none; const uint16_t *b = mu_cover(nu.alb, MC_B, &t, &none);
        if (b) { memcpy(nu.art, b, NU_S * NU_S * 2); nu.art_src = 2; nu_art_sizes(); return; }
        lib_none = none;                              /* the library threw it away (a thumbnail, a strip) or there is none */
    }
    if (nu.alb < 0 && nu.cov_ok) {                    /* without the library: the sharp one, in the background */
        if (nu_bc_take()) { nu.art_src = 2; nu_art_sizes(); return; }
        nu_bc_request(nu.ni.path, nu.ni.track_id);
    }
    if (nu.cov_ok && !lib_none) {                     /* (then HiBy's one, NP_COVER, of the same picture will not do either) */
        for (int y = 0; y < NU_S; y++) {
            float sy = (y + .5f) * NP_COVER / NU_S - .5f; if (sy < 0) sy = 0;
            int y0 = (int)sy, y1 = y0 + 1 < NP_COVER ? y0 + 1 : y0; unsigned fy = (unsigned)((sy - y0) * 255);
            for (int x = 0; x < NU_S; x++) {
                float sx = (x + .5f) * NP_COVER / NU_S - .5f; if (sx < 0) sx = 0;
                int xa = (int)sx, xb = xa + 1 < NP_COVER ? xa + 1 : xa; unsigned fx = (unsigned)((sx - xa) * 255);
                uint16_t a = mix565(nu.cov[y0 * NP_COVER + xb], nu.cov[y0 * NP_COVER + xa], fx), b = mix565(nu.cov[y1 * NP_COVER + xb], nu.cov[y1 * NP_COVER + xa], fx);
                nu.art[y * NU_S + x] = mix565(b, a, fy);
            }
        }
        nu.art_src = 1;
    } else { art_placeholder(nu.art, NU_S, NU_S); nu.art_src = 0; }      /* text.inc.c: the same picture everywhere */
    nu_art_sizes();
}
/* the player's status bar over the background, the same way as while the page is on its way (cover_frame): nothing changes when it arrives */
static void nu_page_status(void)
{
    memcpy(nu.page, nu.bg, HM_SB_H * W * 2);
    if (pgv_load()) pgv_icons(nu.page, 0, W, 32, 0);
}
static void nu_make_page(void)
{
    memcpy(nu.page, nu.bg, HM_FRAME_BYTES); nu_page_status();
    fill_rrect(nu.page, W / 2 - 18, 36, 36, 5, 2.5f, nu.c_trk, 255);
}
/* where the cover is: m 0 in the mini player whose top edge is at `top`, 1 in the page whose top edge is there */
static void nu_place(float m, float top, float *cx, float *cy, float *s, float *r)
{
    const float t = nu.lt.x, big = NU_S * nu.sc.x, fs = big + (NU_SA - big) * t, fr = 10 - 4 * t;
    const float fx = W / 2.f + (NU_SAX + NU_SA / 2.f - W / 2.f) * t, fy = top + NU_AY + NU_S / 2.f + (NU_SAY + NU_SA / 2.f - NU_AY - NU_S / 2.f) * t;
    *s = 40 + (fs - 40) * m; *cx = 36 + (fx - 36) * m; *cy = top + 26 + (fy - top - 26) * m; *r = 5 + (fr - 5) * m;
}
/* the cover, s px, with its middle at (cx, cy) and sh (0..1) of its shadow; only the rows [y0, y1) */
static void nu_cover(uint16_t *d, float cx, float cy, float s, float r, float sh, int y0, int y1)
{
    if (s < 4) return;
    const int m = s > 150 ? NU_S : s > 60 ? NU_S2 : NU_SA, w = (int)(s + .5f), re = s > 200 ? 28 : s > 150 ? 24 : s > 100 ? 18 : s > 60 ? 14 : 10;
    const uint16_t *a = nu.art + (m == NU_S ? 0 : m == NU_S2 ? NU_S * NU_S : NU_S * NU_S + NU_S2 * NU_S2); const float k = s / m;
    if (sh > .04f) glass_shadow(d, (int)floorf(cx - s / 2 + .5f), (int)floorf(cy - s / 2 + .5f), w, w, floorf(r + .5f), re, (int)(12 * (sh > 1 ? 1 : sh) + .5f), y0, y1);
    layer_pitch = m; layer_blit(d, a, 0, 0, m, m, r / k, cx, cy, k, k, 255, 0, y0, y1); layer_pitch = W;
}
/* quotation marks in a balloon: the lyrics */
static void nu_quote_icon(uint16_t *d, int cx, int cy, uint16_t col, uint16_t hole)
{
    fill_rrect(d, cx - 10, cy - 8, 21, 15, 4.5f, col, 255);
    for (int i = 0; i < 4; i++) fill_rrect(d, cx - 6, cy + 6 + i, 4 - i, 1, 0, col, 255);
    nu_disc(d, cx - 3.5f, cy - 1.5f, 2, hole, 255, 0, H); nu_disc(d, cx + 3, cy - 1.5f, 2, hole, 255, 0, H);
    mu_line(d, cx - 2.2f, cy - 1, cx - 3.8f, cy + 2.5f, 1.4f, hole); mu_line(d, cx + 4.3f, cy - 1, cx + 2.7f, cy + 2.5f, 1.4f, hole);
}
/* how much a button is pressed (its spring goes a little past both ends) */
static float nu_press(int h) { return nu_clampf(nu.pr[h].x, 0, 1); }
static void nu_dots_btn(uint16_t *d, int cx, int cy, float a)
{
    const float p = nu_press(NH_DOTS); const uint16_t on = d[cy * W + cx];
    nu_disc(d, cx, cy, 14 + 1.5f * nu.pr[NH_DOTS].x, blend565(nu.c_trk, 0xFFFF, (int)(12 * p)), (int)(255 * a), 0, H);
    for (int i = -1; i <= 1; i++) nu_disc(d, cx + i * 6, cy, 1.8f, nu_ink(0xFFFF, on, a), 255, 0, H);
}
static void nu_lyr_btn(uint16_t *d)
{
    const float t = nu_clampf(nu.lt.x, 0, 1), p = nu_press(NH_LYR); const uint16_t on = nu.bg[NU_LBY * W + NU_LBX];
    if (nu.nofoot) return;
    if (p > .02f) nu_disc(d, NU_LBX, NU_LBY, 14 + 2.5f * nu.pr[NH_LYR].x, 0xFFFF, (int)(38 * p * (1 - t)), NU_CB1, H);
    nu_disc(d, NU_LBX, NU_LBY, 9 + 5 * nu.lt.x + 1.5f * nu.pr[NH_LYR].x, blend565(0xFFFF, on, (int)(8 * p)), (int)(235 * t), NU_CB1, H);
    const uint16_t c0 = blend565(nu.c_trk, 0xFFFF, (int)(32 * nu_clampf(nu.li.x, 0, 1)));
    nu_quote_icon(d, NU_LBX, NU_LBY, mix565(nu.avg, c0, (unsigned)(255 * t)), d[NU_LBY * W + NU_LBX]);
}

/* ------------------------------------------------------------------ the song's bar
 * The position goes on by itself from what the thread of nowplay reads (once a second or so). While it is paused the library says
 * -1, "I don't know": the last one stays, also the next time the page comes up. */
static uint32_t nu_last_trk; static int nu_last_ms = -1;
static int nu_plays(void) { return nu.hold ? nu.playing : nu.ni.playing; }      /* what was touched counts at once: the lyrics stop now, not a second later */
static int nu_pos(void)
{
    if (nu.anc < 0) return nu_last_trk == nu.ni.track_id ? nu_last_ms : -1;
    int p = nu.anc;
    if (nu_plays()) { double e = now_ms() - nu.anc_t; p += (int)(e > 4000 ? 4000 : e); }      /* (4 s: in case the thread stops publishing) */
    if (nu.ni.duration_ms > 0 && p > nu.ni.duration_ms) p = nu.ni.duration_ms;
    nu_last_trk = nu.ni.track_id; nu_last_ms = p;
    return p;
}
static void nu_anchor(int ms) { nu.anc = ms; nu.anc_t = now_ms(); }
static void nu_anchor_init(void)
{
    nu.raw_pos = nu.ni.position_ms; nu_anchor(nu.ni.position_ms); nu.seek_t = nu.seek_g = 0;
    if (nu.anc < 0 && nu_last_trk == nu.ni.track_id) nu.anc = nu_last_ms;
}
/* a position that was published */
static void nu_pos_new(int p)
{
    if (p == nu.raw_pos || p < 0) return;
    nu.raw_pos = p; if (now_ms() < nu.seek_g && abs(p - nu_pos()) > 2500) return;
    nu_anchor(p);
}
/* cheap, on every turn: the anchor is at most 25 ms from when the thread published it, not 100 */
static void nu_pos_sync(void)
{
    pthread_mutex_lock(&npx_mu); int p = npx.position_ms; uint32_t id = npx.track_id; int src = npx.source; pthread_mutex_unlock(&npx_mu);
    if (src != NP_SRC_NONE && id == nu.ni.track_id) nu_pos_new(p);
}
/* go to another point of the song: it is shown there at once, and if the player does not do it the bar goes back */
static void nu_seek(int ms)
{
    if (nu.ni.duration_ms > 0 && ms > nu.ni.duration_ms - 500) ms = nu.ni.duration_ms - 500; if (ms < 0) ms = 0;
    nu.seek_from = nu_pos(); nu.seek_t = now_ms(); nu.seek_g = nu.seek_t + 6500; nu_anchor(ms); nu.lfree = 0; pc_seek_async(ms); npx_kick(4000);
    lg("np: ir a %d ms (iba por %d)", ms, nu.seek_from);
}
static void nu_seek_poll(void)
{
    if (nu.seek_t <= 0) return;
    struct pc_q_res r; const int got = pc_q_pump(&r); const double e = now_ms() - nu.seek_t;
    if (got && r.rc >= 0) { lg("np: ir a otro punto: hecho en %.0f ms", e); nu.seek_t = 0; nu.seek_g = now_ms() + 1500; return; }
    if (!got && e < 6000 && (pc_q.id || pc_q.want_seek)) return;
    /* it could not be: back to where the song really is, which has gone on meanwhile */
    const int at = nu_pos(), old = nu.seek_from < 0 ? 0 : nu.seek_from + (nu_plays() ? (int)e : 0), dur = nu.ni.duration_ms;
    lg("np: ir a otro punto: no (%d %s)", got ? r.rc : 0, got ? r.msg : "sin la orden"); nu.seek_t = nu.seek_g = 0; nu_anchor(old);
    if (dur > 0) { nu.sd.x = (float)(at - old) / dur; nu.sd.v = 0; }
    toast(tr("No disponible ahora"));
}
/* what the bar shows, 0..1 (-1: it is not known) */
static float nu_frac(void)
{
    if (nu.scrub) return nu.sf;
    const int p = nu_pos(), dur = nu.ni.duration_ms; if (dur <= 0 || p < 0) return -1;
    return nu_clampf((float)p / dur + nu.sd.x, 0, 1);
}
static void nu_draw_prog(uint16_t *d)
{
    /* under the finger it is thicker and longer; past one of its ends it stretches towards it, thinner */
    const float k = nu.sk.x, l = nu_clampf(k, 0, 1), o = nu.so.x, f = nu_frac(), cy = NU_BY + 2 + .5f * l, hh = (2 + 3 * k) * (1 - .3f * nu_clampf(fabsf(o) / 40, 0, 1));
    const float x0 = 24 - 5 * k + o * (o < 0 ? .5f : .1f), x1 = W - 24 + 5 * k + o * (o > 0 ? .5f : .1f), xf = x0 + (x1 - x0) * f;
    nu_bar(d, x0, cy - hh, x1, cy + hh, W, blend565(nu.c_trk, 0xFFFF, (int)(4 * l)), NU_LY1, NU_PB1);
    if (f > 0) nu_bar(d, x0, cy - hh, x1, cy + hh, xf < x0 + hh ? x0 + hh : xf, blend565(nu.c_fill, 0xFFFF, (int)(32 * l)), NU_LY1, NU_PB1);
    const int dur = nu.ni.duration_ms, pos = nu.scrub ? (int)(nu.sf * dur) : nu_pos(), base = NU_TMY + (int)(2.5f * l); const uint16_t c = blend565(nu.c_sub, 0xFFFF, (int)(26 * l)); char a[16], b[16];
    if (pos >= 0) nu_fmt(a, sizeof a, pos, 0); else snprintf(a, sizeof a, "--:--");
    draw_text(d, 24, base, a, 11, c, 0, 0, H);
    if (dur > 0) {
        const int rem = dur / 1000 - (pos > 0 ? pos / 1000 : 0); nu_fmt(b, sizeof b, rem * 1000, 1);
        draw_text(d, W - 24 - tw_n(b, 11, -1), base, b, 11, c, 0, 0, H);
    }
    nu.shown_sec = pos < 0 ? -1 : pos / 1000;
}

/* ------------------------------------------------------------------ the controls
 * Shuffle (left) and repeat (right) as in iOS: grey; when they are on, white on a light tile. They are HiBy's modes (setting 0x1a, one
 * or the other): 0 in order, 1 repeat the song, 2 shuffle, 3 repeat the list */
static void nu_repeat_icon(uint16_t *d, int cx, int cy, uint16_t col, int one)
{
    fill_rrect(d, cx - 9, cy - 6, 18, 2, 1, col, 255); fill_rrect(d, cx - 9, cy + 4, 18, 2, 1, col, 255);   /* its two branches */
    fill_rrect(d, cx - 9, cy - 6, 2, 7, 1, col, 255); fill_rrect(d, cx + 7, cy - 1, 2, 7, 1, col, 255);
    for (int i = 0; i < 4; i++) { fill_rrect(d, cx + 6 - i, cy - 6 - i, 2, 2 + i * 2, 1, col, 255); fill_rrect(d, cx - 8 + i, cy + 4 - i, 2, 2 + i * 2, 1, col, 255); }   /* tips */
    if (one) { fill_circle(d, cx + 9, cy - 8, 5.5f, col, 255); draw_text(d, cx + 6, cy - 4, "1", 9, rgb(20, 20, 22), 8, 0, H); }
}
static int nu_mode(void) { return ps_ok[PS_PLAYMODE] ? ps_v[PS_PLAYMODE] : 0; }
static void nu_mode_tap(int which)
{
    int pm = nu_mode(), nm;
    if (which == NH_SHUF) nm = pm == 2 ? 0 : 2;                                   /* without shuffle: in order */
    else nm = pm == 0 || pm == 2 ? 3 : pm == 3 ? 1 : 0;                           /* no -> the list -> the song -> no */
    ps_set_now(PS_PLAYMODE, nm); ps_ok[PS_PLAYMODE] = 1; nu.need |= NB_CTL;
    toast(tr(nm == 2 ? "Aleatorio activado" : nm == 3 ? "Repetir todo" : nm == 1 ? "Repetir esta canción" : which == NH_SHUF ? "Aleatorio desactivado" : "Repetir desactivado"));
    lg("reproduciendo: modo %d -> %d", pm, nm);
}
/* the tile under one of them: s 0..1, it is on; it grows into its place, and swells under the finger */
static void nu_tile(uint16_t *d, int cx, const struct spr *s, int h)
{
    const float a = nu_clampf(s->x, 0, 1), p = nu_press(h); const int g = (int)(4 * (1 - s->x) - 2 * nu.pr[h].x + .5f), al = (int)(46 * a + 36 * p);
    if (al > 1) fill_rrect(d, cx - 15 + g, NU_CY - 13 + g, 30 - 2 * g, 26 - 2 * g, 7, 0xFFFF, al);
}
/* play (p 0) turning into pause (1): two pieces that together are the triangle, and apart the two bars */
static void nu_play_shape(uint16_t *d, float cx, float cy, float k, float p, uint16_t col)
{
    static const float A[2][4][2] = { { { -7.35f, -10.5f }, { 3, -4.75f }, { 3, 4.75f }, { -7.35f, 10.5f } }, { { 0, -6.42f }, { 11.55f, 0 }, { 11.55f, 0 }, { 0, 6.42f } } };      /* (2.65 px short of its edges: nu_poly's rad) */
    static const float B[2][4][2] = { { { -10, -12 }, { -6, -12 }, { -6, 12 }, { -10, 12 } }, { { 6, -12 }, { 10, -12 }, { 10, 12 }, { 6, 12 } } };
    for (int i = 0; i < 2; i++) {
        float v[4][2]; for (int j = 0; j < 4; j++) { v[j][0] = cx + k * (A[i][j][0] + (B[i][j][0] - A[i][j][0]) * p); v[j][1] = cy + k * (A[i][j][1] + (B[i][j][1] - A[i][j][1]) * p); }
        nu_poly(d, (const float (*)[2])v, 4, k * (2.65f - .65f * p), col, 255);
    }
}
static void nu_draw_ctl(uint16_t *d)
{
    const int pm = nu_mode();
    nu_tile(d, 24, &nu.sh, NH_SHUF); mu_shuffle_icon(d, 24 - 8, NU_CY, blend565(nu.c_sub, 0xFFFF, (int)(32 * nu_clampf(nu.sh.x, 0, 1))));
    nu_tile(d, W - 24, &nu.rp, NH_REP); nu_repeat_icon(d, W - 24, NU_CY, blend565(nu.c_sub, 0xFFFF, (int)(32 * nu_clampf(nu.rp.x, 0, 1))), pm == 1);
    for (int i = 0; i < 3; i++) {
        const float cx = 80 + i * 80.f, cy = NU_CY, q = nu.pr[i].x, k = 1 - .14f * q;
        if (q > .02f) nu_disc(d, cx, cy, 20 + 7 * q, 0xFFFF, (int)(40 * nu_press(i)), NU_PB1, NU_CB1);
        if (i == NH_PLAY) { nu_play_shape(d, cx, cy, k, nu_clampf(nu.pp.x, -.04f, 1.12f), 0xFFFF); continue; }
        /* the arrows: at each touch they go one place on; the first goes away as it gets there and another one is born behind */
        const int dir = i ? 1 : -1; const float w = 15 * k, h = 19 * k, g = nu.go[i > 0].x, t = g - floorf(g), x = cx - dir * w;
        if (t > .01f) { nu_arrow(d, x, cy, w * t, h * t, dir, 0xFFFF, 255); nu_arrow(d, cx + dir * w * t, cy, w * (1 - t), h * (1 - t), dir, 0xFFFF, 255); }
        else nu_arrow(d, cx, cy, w, h, dir, 0xFFFF, 255);
        nu_arrow(d, x + dir * w * t, cy, w, h, dir, 0xFFFF, 255);
    }
}

/* ------------------------------------------------------------------ lyrics (.lrc)
 * Read with lrc_parse (lrc_core.inc.c): every kind of mark, [offset:], enhanced LRC, CRLF, BOM, UTF-16. Verse i is the one that sounds
 * from t_i - loff (a positive offset: earlier) to the next mark; the loop wakes up just then (nu_lyrics_next_ms). */
static void nu_lyrics_free(void) { free(nu.lbuf); free(nu.ll); nu.lbuf = 0; nu.ll = 0; nu.nl = 0; nu.synced = 0; nu.lcur = nu.lold = -1; nu.ltot = 0; nu.loff = 0; }
/* takes lyrics that are read already (and keeps their text) */
static void nu_lyrics_from(struct lrc *L)
{
    nu_lyrics_free(); nu.lneed = 0; nu.need |= NB_LYR;
    if (!L->n) { lrc_free(L); return; }
    nu.ll = malloc(L->n * sizeof *nu.ll);
    if (!nu.ll) { lrc_free(L); return; }
    nu.lbuf = L->buf; L->buf = 0;
    nu.nl = L->n; nu.synced = L->synced; nu.loff = L->offset;
    int y = 0;
    for (int i = 0; i < nu.nl; i++) {
        nu.ll[i].t = L->ln[i].t; nu.ll[i].off = L->ln[i].off;
        nu.ll[i].y = y; nu.ll[i].h = draw_wrapped(0, 0, 0, W - 48, nu.lbuf + nu.ll[i].off, 20, 0, 26, 0) + 14; y += nu.ll[i].h;
    }
    lrc_free(L);
    nu.ltot = y; nu.lfree = 0; nu.ls = spr_make(0, 0, .50f, .92f); nu.lg = spr_make(0, 0, .66f, .86f); nu.hl = spr_make(1, 1, .30f, 1);
}
static void nu_lyrics_load(void)
{
    nu_lyrics_free(); nu.lneed = 0; nu.need |= NB_LYR;
    if (!nu.ni.path[0]) return;
    char p[600]; lx_lrc_of(nu.ni.path, p, sizeof p);
    struct lrc L; if (lx_load(p, &L)) return;
    nu_lyrics_from(&L);
    lg("np: letra %s: %d versos%s offset %d", p, nu.nl, nu.synced ? " (sincronizada)" : "", nu.loff);
}
/* the verse at pos (the last one with t - loff <= pos; -1 before the first) */
static int nu_lyrics_at(int pos)
{
    int a = 0, b = nu.nl - 1, r = -1;
    while (a <= b) { int m = (a + b) / 2; if (nu.ll[m].t - nu.loff <= pos) { r = m; a = m + 1; } else b = m - 1; }
    return r;
}
/* ms to the next change of verse (-1: there is none, or it does not play) */
static int nu_lyrics_next_ms(void)
{
    if (!nu.lyr || !nu.nl || !nu.synced || !nu_plays()) return -1;
    int pos = nu_pos(); if (pos < 0) return -1;
    pos += NU_LEAD_MS;
    int i = nu_lyrics_at(pos) + 1; if (i >= nu.nl) return -1;
    int d = nu.ll[i].t - nu.loff - pos;
    return d > 0 ? d : 0;
}
/* the verse of now and where the lyrics have to be; 1 = something of it is new */
static int nu_lyrics_tick(void)
{
    if (!nu.nl) return 0;
    int pos = nu_pos(), cur = -1; float target;
    if (nu.synced) {
        if (pos >= 0) cur = nu_lyrics_at(pos + NU_LEAD_MS);
        /* a new position a little behind (< 150 ms) does not go back to the verse before */
        if (cur < nu.lcur && nu.lcur >= 0 && nu.lcur < nu.nl && pos >= 0 && nu.ll[nu.lcur].t - nu.loff - (pos + NU_LEAD_MS) < 150) cur = nu.lcur;
        target = cur < 0 ? 0 : nu.ll[cur].y - 34;
    } else {
        float k = nu.ni.duration_ms > 0 && pos > 0 ? (float)pos / nu.ni.duration_ms : 0;
        target = (nu.ltot - (NU_LY1 - NU_LY0) + 60) * k; cur = -2;
    }
    float mx = nu.ltot - (NU_LY1 - NU_LY0) / 2.f; if (target > mx) target = mx; if (target < 0) target = 0;
    if (cur == nu.lcur && fabsf(target - nu.ls.to) < (nu.synced ? 1 : 6)) return 0;
    if (cur != nu.lcur) { nu.lold = nu.lcur; nu.lcur = cur; nu.hl = spr_make(0, 1, .30f, 1); }
    nu.ls.to = nu.lg.to = target;
    return 1;
}
/* at once in the place of the song */
static void nu_lyrics_snap(void)
{
    if (nu.lneed) nu_lyrics_load();
    nu.lcur = -1; nu.lfree = 0; nu_lyrics_tick(); nu.lold = -1; nu.ls.x = nu.lg.x = nu.ls.to; nu.ls.v = nu.lg.v = 0; nu.hl.x = 1; nu.hl.v = 0; nu.need |= NB_LYR;
}
/* they have moved to x by hand */
static void nu_lyrics_put(float x) { if (x != nu.ls.x) nu.need |= NB_LYR; nu.ls.x = nu.lg.x = x; nu.ls.v = nu.lg.v = 0; nu.lfree = now_ms(); }
static int nu_nl_btn[4];                /* where "Buscar letra" is, when there are none */
static void nu_draw_nolyrics(uint16_t *d, int dy)
{
    const int y0 = YM(178); const float p = nu_press(NH_FIND);
    nu_quote_icon(d, W / 2, y0 + dy, nu.c_sub, d[(y0 + dy) * W + W / 2]);
    const char *t1 = tr("Sin letra"), *t2 = tr("Busca la letra de esta canción"), *b = tr("Buscar letra");
    int w = tw_n(t1, 20, -1); mu_text_bold(d, (W - w) / 2, y0 + 42 + dy, t1, 20, 0xFFFF, W - 40);
    w = tw_n(t2, 13, -1); draw_text(d, (W - w > 40 ? (W - w) / 2 : 20), y0 + 64 + dy, t2, 13, nu.c_sub, W - 40, 0, H);
    int bw = tw_n(b, 15, -1) + 44, bx = (W - bw) / 2, by = y0 + 82, g = (int)(2 * nu.pr[NH_FIND].x + .5f);
    fill_rrect(d, bx - g, by - g + dy, bw + 2 * g, 38 + 2 * g, 19 + g, blend565(nu.avg, 0xFFFF, 7 + (int)(5 * p)), 255);
    mu_text_bold(d, bx + 22, by + 25 + dy, b, 15, 0xFFFF, bw - 30);
    nu_nl_btn[0] = bx; nu_nl_btn[1] = by; nu_nl_btn[2] = bw; nu_nl_btn[3] = 38;
}
/* the lyrics in their band, a of them (0..1: they come from a little lower), with both edges faded; composed in img_app */
static void nu_draw_lyrics(uint16_t *d, float a)
{
    uint16_t *s = img_app; const float up = (1 - a) * 24;
    memcpy(s + NU_LY0 * W, nu.page + NU_LY0 * W, (NU_LY1 - NU_LY0) * W * 2);
    if (!nu.nl) nu_draw_nolyrics(s, (int)up);
    else {
        const uint16_t dim = blend565(nu.avg, 0xFFFF, 13); const float hl = nu_clampf(nu.hl.x, 0, 1);
        const int ct = nu.synced && nu.lcur >= 0 && nu.lcur < nu.nl ? nu.ll[nu.lcur].t : -2, co = nu.synced && nu.lold >= 0 && nu.lold < nu.nl ? nu.ll[nu.lold].t : -2;      /* all the verses with the same mark */
        for (int i = 0; i < nu.nl; i++) {
            /* those that come later follow a little behind, each one more than the one before */
            float g = (i - nu.lcur) * .22f; if (g < 0 || !nu.synced) g = 0; if (g > 1) g = 1;
            const int y = NU_LY0 + 18 + nu.ll[i].y - (int)floorf(nu.ls.x + (nu.lg.x - nu.ls.x) * g - up + .5f);
            /* draw_wrapped has no clip: what is outside goes to rows of img_app that are not copied */
            if (y + nu.ll[i].h < NU_LY0 - 30 || y > NU_LY1 || y < 30 || y + nu.ll[i].h > H - 20) continue;
            const char *t = nu.lbuf + nu.ll[i].off; const float l = !nu.synced ? 0 : nu.ll[i].t == ct ? hl : nu.ll[i].t == co ? 1 - hl : 0;
            const uint16_t c = !nu.synced ? nu.c_sub : blend565(dim, 0xFFFF, (int)(32 * l + .5f));
            if (l > .05f) draw_wrapped(s, 25, y - 6, W - 48, t, 20, blend565(nu.avg, c, (int)(32 * l + .5f)), 26, 1);      /* the one that sounds is bold: the weight comes and goes too */
            draw_wrapped(s, 24, y - 6, W - 48, t, 20, c, 26, 1);
        }
    }
    for (int y = NU_LY0; y < NU_LY1; y++) {
        const int k = y - NU_LY0 < 22 ? (y - NU_LY0) * 32 / 22 : NU_LY1 - 1 - y < 26 ? (NU_LY1 - 1 - y) * 32 / 26 : 32;
        mix_row(d + y * W, nu.page + y * W, s + y * W, W, (int)(k * a + .5f));
    }
}

/* ------------------------------------------------------------------ painting: any of the bands into any picture */
static void nu_copy(uint16_t *d, int y0, int y1) { memcpy(d + y0 * W, nu.page + y0 * W, (size_t)(y1 - y0) * W * 2); }
/* art: with the cover (0: it is on its way and somebody else draws it) */
static void nu_paint(uint16_t *d, int b, int art)
{
    if (b & NB_STAT) nu_copy(d, 0, HM_SB_H);
    if (b & NB_MID) {
        const float t = nu.lt.x, big = 1 - t / .42f, small = (t - .50f) / .42f, ly = (t - .36f) / .5f;
        const int head = t >= 1 ? 1 : t <= 0 ? -1 : 0, y0 = head > 0 && !(b & NB_ART) ? NU_LY0 : HM_SB_H, y1 = head > 0 && !(b & NB_LYR) ? NU_LY0 : NU_LY1;
        const char *ti = nu.ni.title[0] ? nu.ni.title : tr("Reproduciendo"), *ar = nu.ni.artist;
        nu_copy(d, y0, y1);
        if (ly > .02f && y1 > NU_LY0) nu_draw_lyrics(d, nu_clampf(ly, 0, 1));
        if (y0 < NU_LY0) {
            if (small > .02f) {
                const int x = NU_SAX + NU_SA + 14; const float a = nu_clampf(small, 0, 1) * (1 - .35f * nu_press(NH_HEAD));
                mu_text_bold(d, x, 68, ti, 16, nu_ink(0xFFFF, nu.bg[62 * W + x + 40], a), W - x - 56);
                draw_text(d, x, 89, ar, 14, nu_ink(nu.c_sub, nu.bg[84 * W + x + 40], a), W - x - 56, 0, H);
                nu_dots_btn(d, W - 40, 72, nu_clampf(small, 0, 1));
            }
            if (art) {
                float cx, cy, s, r; nu_place(1, 0, &cx, &cy, &s, &r); if (t > 0) s *= 1 - .05f * nu_press(NH_HEAD) * t;
                nu_cover(d, cx, cy, s, r, (1 - .5f * t) * nu_clampf((nu.sc.x - .55f) / .45f, .3f, 1), HM_SB_H, head > 0 ? NU_LY0 : NU_LY1);
            }
            if (big > .02f) {
                const float a = nu_clampf(big, 0, 1);
                mu_text_bold(d, 24, NU_TY, ti, 19, nu_ink(0xFFFF, nu.bg[(NU_TY - 7) * W + 70], a), W - 24 - 64);
                draw_text(d, 24, NU_RY, ar, 17, nu_ink(nu.c_sub, nu.bg[(NU_RY - 6) * W + 70], a), W - 24 - 64, 0, H);
                nu_dots_btn(d, W - 40, NU_TY - 7, a);
            }
        }
    }
    if (b & NB_PROG) { nu_copy(d, NU_LY1, NU_PB1); nu_draw_prog(d); }
    if (b & NB_CTL) { nu_copy(d, NU_PB1, NU_CB1); nu_draw_ctl(d); }
    if (b & NB_FOOT) { nu_copy(d, NU_CB1, H); nu_lyr_btn(d); }
}
/* the rows they take */
static void nu_rows(int b, int *y0, int *y1)
{
    static const int at[6][2] = { { 0, HM_SB_H }, { HM_SB_H, NU_LY0 }, { NU_LY0, NU_LY1 }, { NU_LY1, NU_PB1 }, { NU_PB1, NU_CB1 }, { NU_CB1, H } };
    if (b & NB_MID && nu.lt.x < 1) b |= NB_MID;
    *y0 = H; *y1 = 0; for (int i = 0; i < 6; i++) if (b >> i & 1) { if (at[i][0] < *y0) *y0 = at[i][0]; if (at[i][1] > *y1) *y1 = at[i][1]; }
}

/* ------------------------------------------------------------------ what plays */
/* how an animation went: the drawing (without the wait for the panel) and its frames */
struct nu_prof { double t0, acc, mx; int n; };
static void nu_prof_add(struct nu_prof *p, double t) { if (!p->n) p->t0 = now_ms() - t; p->acc += t; if (t > p->mx) p->mx = t; p->n++; }
static void nu_prof_log(struct nu_prof *p, const char *what)
{
    if (p->n > 2) lg("np: %s %d fot en %.0f ms (%.1f fps), dibujo media %.1f max %.1f ms", what, p->n, now_ms() - p->t0, p->n * 1000.0 / (now_ms() - p->t0 + 1), p->acc / p->n, p->mx);
    memset(p, 0, sizeof *p);
}
static uint32_t nu_sum(const uint16_t *c) { uint32_t h = 2166136261u; for (int i = 0; i < NP_COVER * NP_COVER; i += 7) h = (h ^ c[i]) * 16777619u; return h; }
static void nu_lookup(void)
{
    nu.trk = nu.ni.path[0] && ML ? mu_find_sys(ML, nu.ni.path) : -1;
    nu.alb = nu.trk >= 0 ? ML->T[nu.trk].alb : -1;
}
/* everything of the song of now (its lyrics are read at the first quiet moment: nu.lneed) */
static void nu_build_all(void)
{
    double t0 = now_ms();
    nu_lookup();
    nu_make_bg(); nu_make_art(); nu_make_page(); nu_lyrics_free(); nu.lneed = 1; nu.need = NB_ALL;
    nu.cov_sum = nu.cov_ok ? nu_sum(nu.cov) : 0;
    lg("np: capas en %.1f ms (caratula %s, pista %d)", now_ms() - t0, nu.art_src == 2 ? "nitida" : nu.art_src ? "ampliada" : "ninguna", nu.trk);
}
/* "it has just begun to play" (Books, when play is touched): the page comes up playing already (pause button, big cover) even if the
 * player takes a while to say so; before, the cover grew as soon as it was open: it looked as if it closed and opened again */
static double nu_start_playing_t;
static int nu_init(void)
{
    memset(&nu, 0, sizeof nu); nu.trk = nu.alb = nu.press = -1;
    ps_start(); ps_refresh();                    /* shuffle, repeat */
    nu.bg = malloc(HM_FRAME_BYTES); nu.page = malloc(HM_FRAME_BYTES); nu.art = malloc((NU_S * NU_S + NU_S2 * NU_S2 + NU_SA * NU_SA) * 2);
    if (!nu.bg || !nu.page || !nu.art) return 0;
    int cf; nu_snap(&nu.ni, nu.cov, &nu.cov_ok, &cf);
    if (!cf) nu.cov_ok = 0;
    if (!cf && mu_npcov_ok) { memcpy(nu.cov, mu_npcov, sizeof nu.cov); nu.cov_ok = 1; }   /* the mini player's */
    nu.playing = nu.ni.playing;
    if (now_ms() - nu_start_playing_t < 4000) { nu.playing = nu.hold = 1; nu.hold_t = now_ms(); }   /* until it really sounds (8 s at most) */
    nu_start_playing_t = 0;
    nu.sc = spr_make(nu.playing ? 1 : NU_PAUSE, 1, .50f, .66f); nu.lt = spr_make(0, 0, .46f, .84f); nu.pp = spr_make(nu.playing, nu.playing, .32f, .74f);
    nu.sh = spr_make(nu_mode() == 2, 0, .34f, .66f); nu.rp = spr_make(nu_mode() & 1, 0, .34f, .66f); nu.li = spr_make(0, 0, .30f, 1); nu.hl = spr_make(1, 1, .30f, 1);
    nu.ls = spr_make(0, 0, .50f, .92f); nu.lg = spr_make(0, 0, .66f, .86f);
    for (int i = 0; i < NH_N; i++) nu.pr[i] = spr_make(0, 0, .16f, 1);
    for (int i = 0; i < 2; i++) nu.go[i] = spr_make(0, 0, .42f, .74f);
    nu.sk = spr_make(0, 0, .26f, .72f); nu.so = spr_make(0, 0, .40f, .50f); nu.sd = spr_make(0, 0, .50f, .90f);
    nu_anchor_init(); nu.poll_t = nu.full_t = nu.stat_t = now_ms(); nu.last = now_ms() - 16; sbl_sample(); nu.sb_gen = sbl_gen;
    nu_build_all();
    return 1;
}
static void nu_free(void)
{
    free(nu.bg); free(nu.page); free(nu.art); nu_lyrics_free();
    memset(&nu, 0, sizeof nu); nu.trk = nu.alb = -1;
    drop_pages(&nu, sizeof nu);                /* the page is closed: its memory goes */
    pthread_mutex_lock(&nu_bc_mu);
    nu_bc_ready = 0; nu_bc_want++; nu_bc_path[0] = 0;   /* a cover on its way is of no use */
    drop_pages(nu_bc_px, sizeof nu_bc_px);
    pthread_mutex_unlock(&nu_bc_mu);
}
/* a look at the player: the bands that change, or -1: another song (or another cover), everything is new */
static int nu_poll(void)
{
    double now = now_ms(); int r = 0, cf;
    /* the bar follows HiBy's (volume number, clock, battery, icons) within ~0.3 s: its blend over the page is Now Playing's own */
    sbl_sample();
    if (sbl_gen != nu.sb_gen || now - nu.stat_t > 5000) { nu.sb_gen = sbl_gen; nu.stat_t = now; nu_page_status(); r |= NB_STAT; }
    nu.sh.to = nu_mode() == 2; nu.rp.to = nu_mode() & 1; nu.li.to = nu.nl > 0;
    struct np_info n; nu_snap(&n, 0, 0, &cf);
    if (n.source == NP_SRC_NONE) return r;
    if (n.track_id != nu.ni.track_id) {
        if (nu.pend_id != n.track_id) { nu.pend_id = n.track_id; nu.pend_t = now; }
        if (!nu.riding && (cf || now - nu.pend_t > 1500)) {    /* with its cover (or without it after 1.5 s), and not while the page is on its way */
            int ok; nu_snap(&nu.ni, nu.cov, &ok, &cf); nu.cov_ok = cf && ok;
            nu_anchor_init(); nu.pend_id = 0; nu.sd.x = nu.sd.v = 0;
            if (!nu.hold) nu.playing = nu.ni.playing;
            nu_build_all();
            if (nu.lyr) nu_lyrics_snap();             /* (without lyrics it stays there: it offers to look for them) */
            nu.full_t = now;
            return -1;
        }
        return r;
    }
    /* playing or not. What was touched here counts until the player says the same (or 9 s, if the order failed: with 2.5 s it went back to an old state) */
    const int held = nu.hold;
    if (nu.hold && ((n.playing == nu.playing && now - nu.hold_t > 300) || now - nu.hold_t > 9000)) nu.hold = 0;
    if (!nu.hold) nu.playing = n.playing;
    /* the position: from the value that the thread publishes, on by itself while it plays */
    if (!nu.ni.playing && n.playing && !held) nu_anchor(nu_pos());       /* it plays again: from now */
    nu_pos_new(n.position_ms);
    if (nu.ni.playing && !n.playing && !held) nu_anchor(nu_pos());       /* it stopped: where it was */
    nu.ni.playing = n.playing; nu.ni.duration_ms = n.duration_ms;
    if (strcmp(n.title, nu.ni.title) || strcmp(n.artist, nu.ni.artist)) {   /* its tags were edited */
        snprintf(nu.ni.title, sizeof nu.ni.title, "%s", n.title); snprintf(nu.ni.artist, sizeof nu.ni.artist, "%s", n.artist); snprintf(nu.ni.album, sizeof nu.ni.album, "%s", n.album);
        r |= NB_ART;
    }
    /* the cover: the sharp one of the library when it is there, or a new one (it was looked for) */
    if (nu.art_src != 2 && nu.alb >= 0 && mu_cov_new) {
        mu_cov_new = 0; double t; int none; const uint16_t *b = mu_cover(nu.alb, MC_B, &t, &none);
        if (b) { memcpy(nu.art, b, NU_S * NU_S * 2); nu.art_src = 2; nu_art_sizes(); r |= NB_ART; lg("np: caratula nitida"); }
    }
    if (nu.art_src == 1 && nu.alb < 0 && nu_bc_ready && nu_bc_take()) { nu.art_src = 2; nu_art_sizes(); r |= NB_ART; lg("np: caratula nitida (sin biblioteca)"); }
    if (now - nu.full_t > 1000 && !nu.riding) {
        nu.full_t = now;
        if (cf) {
            static uint16_t c2[NP_COVER * NP_COVER]; int ok; struct np_info n2; nu_snap(&n2, c2, &ok, &cf);
            if (cf && n2.track_id == nu.ni.track_id && (ok != nu.cov_ok || (ok && nu_sum(c2) != nu.cov_sum))) {
                memcpy(nu.cov, c2, sizeof c2); nu.cov_ok = ok;
                if (nu.alb >= 0) mu_cover_forget(nu.alb);
                nu_build_all(); if (nu.lyr) nu_lyrics_snap();
                return -1;
            }
        }
    }
    return r;
}
/* a spring of the page a step on: 1 while it moves; its band has to be painted if it has moved */
static int nu_go(struct spr *s, float dt, float eps, int band, int *b)
{
    if (s->x == s->to && s->v == 0) return 0;
    const int m = spr_tick(s, dt, eps); *b |= band; nu.mv |= m;
    return m;
}
/* one step of everything that moves, and every now and then a look at the player. The bands to paint, -1: another song */
static int nu_step(void)
{
    const float dt = mo_dt(&nu.last); const double now = now_ms(); int b = 0; nu.mv = 0;
    if (nu.lneed && !nu.riding) { nu_lyrics_load(); if (nu.lyr) nu_lyrics_snap(); nu.li.to = nu.nl > 0; }
    if (now - nu.poll_t >= 100) { nu.poll_t = now; if ((b = nu_poll()) < 0) return -1; }
    nu_pos_sync(); nu_seek_poll(); b |= nu.need; nu.need = 0;
    nu.sc.to = nu.playing ? 1 : NU_PAUSE; nu.pp.to = nu.playing;
    static const uint8_t in[NH_N] = { NB_CTL, NB_CTL, NB_CTL, NB_ART, NB_FOOT, NB_ART, 0, NB_LYR, NB_CTL, NB_CTL, 0 };
    for (int i = 0; i < NH_N; i++) {                         /* down at once; up, with a small bounce */
        struct spr *s = &nu.pr[i]; const float to = nu.press == i; if (s->to != to) { s->to = to; if (to) spr_kind(s, .14f, 1); else spr_kind(s, .34f, .50f); }
        nu_go(s, dt, .01f, in[i], &b);
    }
    nu_go(&nu.sc, dt, .0015f, NB_ART, &b); nu_go(&nu.lt, dt, .002f, NB_MID | NB_FOOT, &b);
    nu_go(&nu.pp, dt, .01f, NB_CTL, &b); nu_go(&nu.sh, dt, .01f, NB_CTL, &b); nu_go(&nu.rp, dt, .01f, NB_CTL, &b); nu_go(&nu.li, dt, .02f, NB_FOOT, &b);
    for (int i = 0; i < 2; i++) if (!nu_go(&nu.go[i], dt, .01f, NB_CTL, &b)) nu.go[i].x = nu.go[i].to = 0;
    nu_go(&nu.sk, dt, .01f, NB_PROG, &b); nu_go(&nu.so, dt, .2f, NB_PROG, &b); nu_go(&nu.sd, dt, .0015f, NB_PROG, &b);
    if (!nu.scrub) { const int p = nu_pos(); if (p >= 0 && p / 1000 != nu.shown_sec) b |= NB_PROG; }
    if (nu.lyr || nu.lt.x > 0) {
        if (nu_lyrics_tick()) b |= NB_LYR;
        if (nu.lfree <= 0) { nu_go(&nu.ls, dt, .4f, NB_LYR, &b); nu_go(&nu.lg, dt, .4f, NB_LYR, &b); }
        else if (fl_step(&nu.lf)) { nu_lyrics_put(nu.lf.pos); b |= NB_LYR; nu.mv = 1; }
        else if (nu.synced && !nu.lf.held && now - nu.lfree > NU_LBACK) { nu.lfree = 0; nu.mv = 1; }      /* moved by hand: a while later, back to the song (a text without times stays) */
        nu_go(&nu.hl, dt, .01f, NB_LYR, &b);
    }
    return nu.lt.x > 0 ? b : b & ~NB_LYR;
}
/* the whole page turns into the new one: another song. A finger that comes down does not wait for it */
static void nu_crossfade(void)
{
    memcpy(img_base, fr0, HM_FRAME_BYTES); nu_paint(img_sheet, NB_ALL, 1); nu.need = 0;
    struct nu_prof pr = { 0, 0, 0, 0 }; double last = now_ms() - 16; float t = 0; mu_busy = 1;
    do {
        struct pollfd pf = { ts, POLLIN, 0 }; const int hurry = cur_down || fake_home_req || poll(&pf, 1, 0) > 0;
        t += mo_dt(&last) / (hurry ? .09f : .28f); if (t > 1) t = 1;
        double t1 = now_ms(); mix_row(fr0, img_base, img_sheet, W * H, (int)(ease_out(t) * 32 + .5)); nu_prof_add(&pr, now_ms() - t1);
        present();
    } while (t < 1);
    nu_prof_log(&pr, "fundido de pista");
    mu_busy = 0; nu.last = now_ms() - 16;
}
/* one turn of the page in its place: what has changed goes to the screen. How long the caller may wait for a finger */
static int nu_turn(void)
{
    static struct nu_prof pr; double t0 = now_ms(); const int b = nu_step();
    if (b < 0) { nu_crossfade(); return 0; }
    if (b) { int y0, y1; nu_paint(fr0, b, 1); nu_prof_add(&pr, now_ms() - t0); nu_rows(b, &y0, &y1); present_rows(y0, y1); }
    mu_busy = nu.mv || cur_down;
    if (nu.mv) return b ? 0 : 10;
    nu_prof_log(&pr, "se mueve");
    if (!nu.lyr || !nu.synced || !nu_plays()) return 100;
    const int nx = nu_lyrics_next_ms(); return nx >= 0 && nx < 25 ? nx : 25;      /* awake at the very moment of the next verse */
}

/* ------------------------------------------------------------------ the page on its way: in, out, and under the finger
 * It is a sheet over what was there, which goes back a little (cover_frame). With a mini player beneath, the sheet grows out of it:
 * its rows turn into the page's first ones, and its cover flies to its place. */
static struct {
    int mini, music, home, hb;           /* there is a mini player beneath; Music opened the page; what is beneath is the home; hb_block when it opened */
    uint16_t *strip; uint32_t key, gen;  /* the mini player without its cover; what it was showing (nu_beneath), and with which bar */
    double bub;                          /* since when the bubble of the back gesture goes away (0: there is none) */
    struct nu_prof pr;
} nuw;
/* what is beneath, as it is now: Music (its mini player apart, in nuw.strip) or the home. Any other screen stays as the caller gave it */
static uint32_t nuw_key(void) { return nu.ni.track_id * 2 + nu.playing + 1; }
static void nu_beneath(int force)
{
    const uint32_t key = nuw_key(); sbl_sample(); const int old = nuw.gen != sbl_gen;
    if (!force && key == nuw.key && !(old && nuw.home)) {
        if (!old) return;
        nuw.gen = sbl_gen; have_under = 0;                /* the same picture, and its bar as it is now */
        if (nuw.music) mu_statusbar(img_under); else sbl_rebind(img_under);
        return;
    }
    nuw.key = key; nuw.gen = sbl_gen; have_under = 0;
    if (nuw.home) { render_launcher(img_under, now_ms()); return; }
    if (!nuw.music) return;
    const void *lib = ML; npx_changed = 1; mu_poll(); mu_cov_new = 1; if (ML != lib) nu_lookup();      /* (its poll takes the news of the covers that the page waits for) */
    mu_render(img_under, mu_st[mu_sp], 0);
    if (!nuw.mini || !nuw.strip) return;
    memcpy(nuw.strip, img_under + NU_HM * W, MU_MINI_H * W * 2); mu_draw_mini(nuw.strip - NU_HM * W);
    for (int y = 6; y < 46; y++) for (int x = 16; x < 56; x++) nuw.strip[y * W + x] = dim565(img_under[(NU_HM + y) * W + x], 6) + rgb(16, 16, 18);      /* (its cover is the one that flies) */
}
static void nu_frame_draw(const struct ride *r)
{
    const float off = r->off, sp = r->span, u = nu_clampf(1 - off / sp, 0, 1); float q = nu_clampf(off / 2, 0, PGV_R);
    if (nuw.mini && q > PGV_R * (sp - off) / 40) q = nu_clampf(PGV_R * (sp - off) / 40, 0, PGV_R);      /* the mini player has no round corners */
    cover_frame(fr0, img_under, img_sheet, r->from, off, 1 - PGV_BACK * u, 32 - (int)(PGV_DIM * u + .5f), q);
    if (nuw.mini) {
        const int top = (int)floorf(off + .5f), k = (int)(32 * nu_clampf(1 - (sp - off) / 110, 0, 1) + .5f);
        for (int y = top < 0 ? -top : 0; k > 0 && y < MU_MINI_H && top + y < H; y++) {
            int e = 0; if (y + .5f < q) { const float v = q - y - .5f; e = (int)ceilf(q - sqrtf(q * q - v * v)); e = (e + 1) & ~1; }
            uint16_t *o = fr0 + (top + y) * W + e; mix_row(o, o, nuw.strip + y * W + e, W - 2 * e, k);
        }
        float cx, cy, s, rr; const float m = off <= 0 ? 1 : nu_clampf(1 - off * off / sp / sp, 0, 1); nu_place(m, off, &cx, &cy, &s, &rr);
        nu_cover(fr0, cx, cy, s, rr, m * (1 - .5f * nu.lt.x) * nu_clampf((nu.sc.x - .55f) / .45f, .3f, 1), 0, H);
    }
    if (nuw.bub > 0) { const double z = (now_ms() - nuw.bub) / 120; if (z < 1) back_bubble(fr0, bk_end.right, bk_end.cy, bk_end.w * (1 - (float)ease_out(z)), bk_end.ar * (float)(1 - z), 1); else nuw.bub = 0; }
}
static void nu_frame(struct ride *r) { const double t0 = now_ms(); nu_frame_draw(r); nu_prof_add(&nuw.pr, now_ms() - t0); win_present(); }
static int nu_idle(struct ride *r)      /* the page goes on living while it moves */
{
    (void)r; nu.riding = 1; const int b = nu_step(); nu.riding = 0;
    if (b > 0) nu_paint(img_sheet, b, !nuw.mini);
    return b > 0;
}
/* r: which side, in or out, whether a finger has it, where it is and how fast (the rest is put here). 1: it is in its place and on the
 * screen; 0: it has gone, and what was beneath is there */
static int nu_ride(struct ride r)
{
    r.span = r.from == PGV_RIGHT || r.from == PGV_LEFT ? W : nuw.mini ? NU_HM : H; if (r.far <= 0) r.far = r.span + (nuw.mini ? 0 : 40); if (r.thr <= 0) r.thr = 110;
    r.under = img_under; r.sheet = img_sheet; r.draw = nu_frame; r.idle = nu_idle; have_under = 0;
    nu.need = 0; nu.press = -1; nu.last = now_ms() - 16; nu_paint(img_sheet, NB_ALL, !nuw.mini);
    mu_busy = 1; const int in = ride_go(&r); mu_busy = 0; nuw.bub = 0; nu_prof_log(&nuw.pr, in ? "la hoja, a su sitio" : "la hoja, fuera");
    if (in) { memcpy(fr0, img_sheet, HM_FRAME_BYTES); if (nuw.mini) nu_paint(fr0, NB_MID, 1); }
    else if (nuw.mini) nu_frame_draw(&r); else memcpy(fr0, img_under, HM_FRAME_BYTES);
    present(); nu.last = now_ms() - 16;
    return in;
}
/* the finger that landed at row sy pulls the page down (up, it only gives a little). 1: it has gone */
static int nu_pull(int sy)
{
    const int dy = cur_y - sy; const float off = dy < 0 ? rb_give(dy, 110) : dy;
    nu_beneath(0);
    return !nu_ride((struct ride){ .from = PGV_BOTTOM, .open = 1, .held = 1, .off = off, .lag = -off });
}
/* the back gesture is done (app_back_gesture): to its mini player, or out the way the finger went. 1: it has gone (0: another finger caught it) */
static int nu_back_out(void)
{
    nu_beneath(0); nuw.bub = bk_end.t > 0 && now_ms() - bk_end.t < 400 ? now_ms() : 0; bk_end.t = 0;
    if (nuw.mini) return !nu_ride((struct ride){ .from = PGV_BOTTOM });
    return !nu_ride((struct ride){ .from = bk_end.right ? PGV_LEFT : PGV_RIGHT, .v = bk_end.v > 0 ? bk_end.v : 0 });
}
static void nu_unpress(void) { nu.press = -1; for (int i = 0; i < NH_N; i++) nu.pr[i].x = nu.pr[i].to = nu.pr[i].v = 0; }      /* the finger was for something else: the button goes off at once */
/* up from the bar when what is beneath is the home, or Music: like any app, in the hands of deck.inc.c. over: with what there is on
 * the screen, something of ours open over the page (home_over). 1: the home is on the screen */
static int nu_home(int sx, int sy, int over)
{
    if (home_left) { fake_home_req = fk_step = cur_down = 0; return 1; }
    uint16_t *home = img_base, *soft = img_under, *page = img_sheet; const int me = app_by_id(nuw.music ? "music" : "nowplaying"), hand = nuw.music || launcher_on, hid = V.hidden_app; int out = 1, closed = 0;
    hb_block++; nu_unpress();
    if (over) memcpy(page, fr0, HM_FRAME_BYTES); else nu_paint(page, NB_ALL, 1);
    V.hidden_app = me; render_launcher(home, now_ms()); dk_soft(home, soft);
    dk_begin(home, soft, page, me); dk.player_first = 1;            /* (it is the player's own card: there is no other one beside it) */
    int r = dk_drag(sx, sy);
    if (r == DK_DECK) { r = dk_run(1); if (r == SW_HOME) dk_home(hand); else if (r == SW_CLOSED) closed = 1; else out = 0; }
    else if (r == DK_HOME) dk_home(hand); else { dk_back(); out = 0; }
    if (closed) { V.hidden_app = -1; render_launcher(home, now_ms()); home_reveal(home, soft, 0); }
    V.hidden_app = hid; hb_block--; mu_busy = 0;
    if (!out && over) { memcpy(fr0, page, HM_FRAME_BYTES); return 0; }
    if (!out) { nu_beneath(1); nu_paint(fr0, NB_ALL, 1); present(); nu.last = now_ms() - 16; return 0; }
    if (nuw.music) {                                                 /* Music ends here: its card is its own page */
        mu_gone = 1; last_app = own_card_app = closed ? -1 : me;
        if (!closed && (own_card || (own_card = malloc(HM_FRAME_BYTES)))) mu_render(own_card, mu_st[mu_sp], 1);
    }
    hb_after = now_ms() + 1e9;                                       /* the bar does not come back while the app finishes closing */
    return 1;
}
/* up from the bar: the home; over any other screen the page only goes up, and that screen is there again */
static int nu_up(int sx, int sy)
{
    if (nuw.home || nuw.music) return nu_home(sx, sy, 0) ? NU_HOME : NU_NONE;
    const int made = fake_home_req; const float d = sy - cur_y > 0 ? sy - cur_y : 0;
    if (nu_ride((struct ride){ .from = PGV_TOP, .open = 1, .held = 1, .off = d, .lag = -d, .thr = H * .25f })) return NU_NONE;
    lg("reproduciendo (suelto): cerrado hacia arriba");
    if (made) { fake_home_req = 1; fk_step = 0; }                    /* it was the home key: the app beneath has to go too */
    return NU_CLOSED;
}

/* ------------------------------------------------------------------ a finger on the page */
static int nu_in(int h, int x, int y, int m)            /* on button h, or no more than m px from it */
{
    const int row = y >= NU_PB1 - m && y < NU_CB1 + 4 + m, lyr = nu.lyr;
    #define NEAR(cx, cy, hw, hh) (abs(x - (cx)) < (hw) + m && abs(y - (cy)) < (hh) + m)
    switch (h) {
    case NH_PREV: case NH_PLAY: case NH_NEXT: return row && x >= 40 + h * 80 - m && x < 120 + h * 80 + m;
    case NH_SHUF: return row && x < 40 + m;
    case NH_REP: return row && x >= W - 40 - m;
    case NH_DOTS: return lyr ? NEAR(W - 40, 72, 24, 24) : NEAR(W - 40, NU_TY - 7, 24, 22);
    case NH_LYR: return NEAR(NU_LBX, NU_LBY, 30, 22);
    case NH_HEAD: return lyr && y >= 36 - m && y < NU_LY0 + m && x < W - 64 + m;
    case NH_BAR: return NU_SEEK && nu.ni.duration_ms > 0 && y >= NU_BY - 16 && y < NU_PB1;
    case NH_FIND: return lyr && !nu.nl && x >= nu_nl_btn[0] - 8 - m && x < nu_nl_btn[0] + nu_nl_btn[2] + 8 + m && y >= nu_nl_btn[1] - 8 - m && y < nu_nl_btn[1] + nu_nl_btn[3] + 8 + m;
    case NH_TEXT: return lyr && nu.nl && y >= NU_LY0 && y < NU_LY1;
    }
    #undef NEAR
    return 0;
}
static int nu_hit(int x, int y) { static const uint8_t o[NH_N] = { NH_BAR, NH_PREV, NH_PLAY, NH_NEXT, NH_SHUF, NH_REP, NH_DOTS, NH_LYR, NH_HEAD, NH_FIND, NH_TEXT }; for (int i = 0; i < NH_N; i++) if (nu_in(o[i], x, y, 0)) return o[i]; return -1; }
/* one turn of the page and then the finger, at most max ms; 1: it has something new */
static int nu_wait(struct pkt *p, int max)
{
    const int w = nu_turn(); int got = read_pkt(p, w < max ? w : max);
    while (got && p->down && !fake_home_req && read_pkt(p, 0)) {}      /* (a made-up swipe always has its next point: one per frame) */
    return got;
}
static void nu_wait_up(void) { struct pkt p; while (cur_down) nu_wait(&p, 100); }      /* that finger has nothing else to do; the page goes on */
/* the finger moves the lyrics, from row y0 on; fl_step takes them from there (nu_step) */
static void nu_lyrics_finger(int y0)
{
    struct fling *f = &nu.lf; struct pkt p; const uint32_t id = nu.ni.track_id;
    f->dim = NU_LY1 - NU_LY0; f->lo = 0; f->hi = nu.ltot - f->dim / 2; f->pos = nu.ls.x; f->mode = 0;
    fl_press(f, y0); fl_drag(f, cur_y); nu_lyrics_put(f->pos);
    while (cur_down && nu.ni.track_id == id) { const int got = nu_wait(&p, 100); if (got && cur_down) fl_drag(f, cur_y); if (f->held) nu_lyrics_put(f->pos); }
    if (nu.ni.track_id != id) { f->held = 0; nu_wait_up(); return; }      /* another song: these are not the ones it had */
    fl_lift(f);
}
/* the finger on the song's bar: it gets thicker, and goes with it wherever it was touched (iOS); past its ends it gives a little */
static void nu_scrub(int x0)
{
    struct pkt p; const uint32_t id = nu.ni.track_id; const int w = W - 48; int on = 0; const float f0 = nu_frac() < 0 ? 0 : nu_frac();
    nu.scrub = 1; nu.sf = f0; nu.sk.to = 1; spr_kind(&nu.sk, .24f, .62f);
    while (cur_down && nu.ni.track_id == id) {
        if (!on && abs(cur_x - x0) > 3) { on = 1; x0 += cur_x > x0 ? 3 : -3; }
        if (on) {
            const float raw = f0 + (float)(cur_x - x0) / w; nu.sf = nu_clampf(raw, 0, 1);
            nu.so.x = nu.so.to = rb_give((raw - nu.sf) * w, 60); nu.so.v = 0; nu.need |= NB_PROG;
        }
        nu_wait(&p, 100);
    }
    nu.scrub = 0; nu.sk.to = 0; spr_kind(&nu.sk, .34f, .60f); nu.so.to = 0; nu.need |= NB_PROG;
    if (nu.ni.track_id != id) { nu_wait_up(); return; }
    if (on && !touch_cut) nu_seek((int)(nu.sf * nu.ni.duration_ms));
}
static void nu_toggle(void)                             /* the cover to its corner and the lyrics in, or back; it can turn round half way */
{
    nu.lyr = !nu.lyr; nu.lt.to = nu.lyr; if (nu.lyr && nu.lt.x < .36f) nu_lyrics_snap();      /* (without lyrics it offers to look for them) */
}
static int nu_song_menu(int *arg);
static void nu_lx(int adjust);
static int nu_act(int h, int *arg)
{
    switch (h) {
    case NH_PREV: case NH_NEXT: nu_key(h); nu.go[h == NH_NEXT].to += 1; break;
    case NH_PLAY: nu_key(h); nu_anchor(nu_pos()); nu.playing = !nu.playing; nu.hold = 1; nu.hold_t = now_ms(); break;      /* the lyrics stop, or go on, now */
    case NH_SHUF: case NH_REP: nu_mode_tap(h); break;
    case NH_LYR: case NH_HEAD: nu_toggle(); break;
    case NH_FIND: nu_lx(0); break;
    case NH_DOTS: return nu_song_menu(arg);
    }
    return NU_NONE;
}
/* one finger, from when it lands until it leaves, or until it has become something else. NU_NONE: the page is still here */
static int nu_touch(int *arg)
{
    struct pkt p; const int sx = cur_x, sy = cur_y, h = nu_hit(sx, sy), low = sy >= YB(456), button = h >= 0 && h != NH_TEXT && h != NH_BAR; const double t0 = now_ms(); int still = 1;
    mu_last_input = t0;
    if (h == NH_TEXT && nu.lfree > 0 && fl_moving(&nu.lf)) { nu_lyrics_finger(sy); return NU_NONE; }      /* it stops them where they are */
    if (h == NH_BAR) { nu_scrub(sx); return NU_NONE; }
    while (cur_down) {
        if (touch_cut) { nu.press = -1; nu_wait_up(); return NU_NONE; }
        const int dx = cur_x - sx, dy = cur_y - sy;
        if (abs(dx) > 10 || abs(dy) > 10) still = 0;
        nu.press = button && nu_in(h, cur_x, cur_y, 26) ? h : -1;
        if (low) { if (dy < -14) { nu.press = -1; return nu_up(sx, sy); } }
        else if (ls_edge(sx, sy)) {
            nu_unpress(); nu_paint(fr0, NB_ALL, 1); const int k = app_back_gesture(sx, sy);      /* (it draws its bubble over fr0) */
            nu.last = now_ms() - 16; nu.need = NB_ALL;
            if (k > 0) return nu_back_out() ? NU_CLOSED : NU_NONE;
            if (k < 0) return NU_NONE;
        } else if (abs(dy) > 10 && abs(dy) > abs(dx)) {
            nu.press = -1;
            if (h == NH_TEXT && (dy < 0 || nu.ls.x > 1)) { nu_lyrics_finger(sy + (dy > 0 ? 10 : -10)); return NU_NONE; }      /* the lyrics; when they are at their top, down is the sheet's (iOS) */
            return nu_pull(sy) ? NU_CLOSED : NU_NONE;
        }
        if (h == NH_TEXT && still && nu.synced && now_ms() - t0 > 500) { nu_lx(1); return NU_NONE; }      /* held: their timing */
        if (h == NH_DOTS && still && now_ms() - t0 > 260) { nu.press = -1; return nu_act(h, arg); }       /* held: the menu, under the finger, that can go on to an option (iOS) */
        nu_wait(&p, (h == NH_TEXT || h == NH_DOTS) && still ? 40 : 100);
    }
    const int b = touch_cut ? -1 : nu.press; nu.press = -1;
    return b >= 0 ? nu_act(b, arg) : NU_NONE;
}
static int nu_loop(int *arg)
{
    struct pkt p; int r = NU_NONE; nu.last = now_ms() - 16; top_gesture_off++;
    while (r == NU_NONE) if (cur_down || (nu_wait(&p, 100) && cur_down)) r = nu_touch(arg);
    top_gesture_off--; mu_busy = 0;
    return r;
}
/* from the mini player, by a tap or with the finger that goes up (it may still be there). NU_*; arg: the album, the artist or the song */
static int nu_open(int sx, int sy, int *arg)
{
    const double t0 = now_ms(); struct pkt p; int drag = 0, r = NU_NONE;
    if (!nu_init()) { nu_free(); toast(tr("No se pudo abrir")); return NU_NONE; }
    nuw.music = 1; nuw.home = 0; nuw.hb = hb_block; nuw.strip = malloc(MU_MINI_H * W * 2); nuw.mini = mu_mini_on() && nuw.strip; nu_beneath(1);
    lg("np: preparar %.1f ms", now_ms() - t0);
    while (cur_down) {
        if ((read_pkt(&p, 20) && !p.down) || touch_cut) break;
        if (sy - cur_y > 6) { drag = 1; break; }
        if (abs(cur_x - sx) > 30) { drain_until_up(); goto out; }
    }
    if (touch_cut) { drain_until_up(); goto out; }
    const int sp = nuw.mini ? NU_HM : H; const float up = sy - cur_y;
    if (nu_ride(drag ? (struct ride){ .from = PGV_BOTTOM, .open = 1, .held = 1, .off = sp - up, .lag = up, .thr = sp * .7f } : (struct ride){ .from = PGV_BOTTOM, .open = 1, .off = sp })) {
        lg("musica -> Reproduciendo propio (%.0f ms)", now_ms() - t0);
        r = nu_loop(arg);
    }
out:
    free(nuw.strip); memset(&nuw, 0, sizeof nuw); nu_free(); mu_busy = 0;
    return r;
}

/* ------------------------------------------------------------------ the context menu (iOS 26)
 * What was touched comes off the page as a card of glass, the page behind gets out of focus and darker, and the options grow out of the
 * card. All of it on one spring, back and forth, and attended from its first frame: the finger of the long press can go on to an option
 * and let go there. Returns the option, or -1. */
#define NI_LYRSYNC 40                   /* the timing of the lyrics (a clock) */
static void nu_icon(uint16_t *d, int ic, int cx, int cy, uint16_t col, uint16_t bgc)
{
    switch (ic) {
    case NI_PLAY: nu_arrow(d, cx - 5, cy, 14, 16, 1, col, 255); break;
    case NI_SHUF: mu_shuffle_icon(d, cx - 9, cy, col); break;
    case NI_RADIO: nu_disc(d, cx, cy, 2.6f, col, 255, 0, H); nu_ring(d, cx, cy, 6.5f, 1.7f, col, 1); nu_ring(d, cx, cy, 10.5f, 1.7f, col, 1); break;
    case NI_ALB:
        fill_rrect(d, cx - 9, cy - 9, 18, 2, 1, col, 255); fill_rrect(d, cx - 9, cy + 7, 18, 2, 1, col, 255);
        fill_rrect(d, cx - 9, cy - 9, 2, 18, 1, col, 255); fill_rrect(d, cx + 7, cy - 9, 2, 18, 1, col, 255);
        nu_ring(d, cx, cy, 4, 1.6f, col, 0); nu_disc(d, cx, cy, 1.2f, col, 255, 0, H); break;
    case NI_ART: nu_disc(d, cx, cy - 4.5f, 4.2f, col, 255, 0, H); nu_disc(d, cx, cy + 10, 8.5f, col, 255, 0, cy + 9); break;
    case NI_TAGS: case NI_ALBTAGS:
        mu_line(d, cx - 5, cy + 5, cx + 5, cy - 5, 3.4f, col);
        nu_disc(d, cx - 7.2f, cy + 7.2f, 1.6f, col, 255, 0, H);
        mu_line(d, cx + 2.6f, cy - 6.4f, cx + 6.4f, cy - 2.6f, 1.2f, bgc); break;
    case NI_LYR: nu_quote_icon(d, cx, cy, col, bgc); break;
    case NI_LYRSYNC: nu_ring(d, cx, cy, 9, 1.7f, col, 0); mu_line(d, cx, cy, cx, cy - 5.5f, 1.7f, col); mu_line(d, cx, cy, cx + 4, cy + 2, 1.7f, col); break;
    case NI_COV:
        fill_rrect(d, cx - 10, cy - 8, 20, 2, 1, col, 255); fill_rrect(d, cx - 10, cy + 6, 20, 2, 1, col, 255);
        fill_rrect(d, cx - 10, cy - 8, 2, 16, 1, col, 255); fill_rrect(d, cx + 8, cy - 8, 2, 16, 1, col, 255);
        nu_disc(d, cx + 3.5f, cy - 2.5f, 1.8f, col, 255, 0, H);
        for (int i = 0; i < 6; i++) fill_rrect(d, cx - 6 + i, cy + 5 - i, 12 - 2 * i, 1, 0, col, 255);
        break;
    }
}
#define NM_LIGHT 132                    /* of 256: the page behind, blurred */
#define NM_GAP 9                        /* between two groups */
#define NM_PAD 6                        /* over the first option and under the last one */
struct nu_mn { int n, ih, y[12]; struct gcard c, l; int from; };      /* the card and the list, in their places; the row the card comes from */
static int nm_at(const struct nu_mn *m, int x, int y)
{
    if (x >= m->l.x - 4 && x < m->l.x + m->l.w + 4) for (int i = 0; i < m->n; i++) if (y >= m->y[i] && y < m->y[i] + m->ih) return i;
    return -1;
}
static int nu_menu(const struct nu_mi *it, int n, const char *t1, const char *t2, int alb, const uint16_t *cov128, int ry, int rh)
{
    (void)rh; const double tp = now_ms(); struct nu_mn m = { .n = n > 12 ? 12 : n }; int gaps = 0;
    for (int i = 1; i < m.n; i++) gaps += it[i].grp != 0;
    const int chh = 64, mw = 250, lo = HM_SB_H + 6, hi = H - 12, rest = 2 * NM_PAD + gaps * NM_GAP; m.ih = (hi - lo - chh - 10 - rest) / m.n; if (m.ih > 44) m.ih = 44;
    const int mh = m.n * m.ih + rest, total = chh + 10 + mh; int cy = ry < 0 ? (H - total) / 2 : ry; if (cy > hi - total) cy = hi - total; if (cy < lo) cy = lo;
    m.c = (struct gcard){ 16, cy, W - 32, chh, 22 }; m.l = (struct gcard){ 16, cy + chh + 10, mw, mh, 26 }; m.from = ry < 0 ? cy : ry;
    for (int i = 0, y = m.l.y + NM_PAD; i < m.n; i++, y += m.ih) { if (i && it[i].grp) y += NM_GAP; m.y[i] = y; }
    /* the page as it is, the same out of focus, and the two panes with what is written on them */
    uint16_t *under = img_base, *soft = img_sheet, *lay = img_app; have_under = 0;
    memcpy(under, fr0, HM_FRAME_BYTES); glass_blur(under, soft, NM_LIGHT, 256, 0, H);
    memcpy(lay + cy * W, soft + cy * W, (size_t)total * W * 2);      /* (what the soft edge of the panes lets through at their corners: not what was left there) */
    glass_pane(lay, soft, m.c.x, m.c.y, m.c.w, m.c.h, m.c.r, &CARD_G, 255, 0, H); glass_pane(lay, soft, m.l.x, m.l.y, m.l.w, m.l.h, m.l.r, &CARD_G, 255, 0, H);
    double tc; int none = 1; const uint16_t *cs = alb >= 0 ? mu_cover(alb, MC_S, &tc, &none) : 0; int late = !cs && !none;      /* late: it is being read; it comes in when it is there */
    if (cs) mu_blit(lay, cs, MU_SS, m.c.x + 8, cy + 8, 13, 255); else if (cov128) npx_blit_cover(lay, cov128, m.c.x + 8, cy + 8, 48, 13); else mu_placeholder(lay, m.c.x + 8, cy + 8, MU_SS, 13);
    text_bold(lay, m.c.x + 68, cy + 29, t1 ? t1 : "", 16, 0xFFFF, m.c.w - 84); draw_text(lay, m.c.x + 68, cy + 49, t2 ? t2 : "", 13, CARD_SUB, m.c.w - 84, 0, H);
    for (int i = 0; i < m.n; i++) {
        const int y = m.y[i] + m.ih / 2, z = text_fit(it[i].t, 17, mw - 68);
        if (i && it[i].grp) tint_row(lay + (m.y[i] - NM_GAP / 2 - 1) * W + m.l.x + 18, lay + (m.y[i] - NM_GAP / 2 - 1) * W + m.l.x + 18, 0xFFFF, mw - 36, 5);
        nu_icon(lay, it[i].ic, m.l.x + 27, y, 0xFFFF, lay[(y + 14 < m.l.y + mh - 8 ? y + 14 : y - 14) * W + m.l.x + 27]);
        draw_text(lay, m.l.x + 50, y + 6 - (17 - z) / 3, it[i].t, z, 0xFFFF, mw - 66, 0, H);
    }
    const int icons = pgv_load();
    lg("np: menu preparado en %.1f ms", now_ms() - tp);
    struct nu_prof pr = { 0, 0, 0, 0 }; struct spr s = spr_make(0, 1, .38f, .74f), lit[12]; for (int i = 0; i < 12; i++) lit[i] = spr_make(0, 0, .10f, 1);
    double last = now_ms() - 16; struct pkt p; int res = -2, at = -1, held = cur_down, drag = held, in = 0, out = 0, fresh = 0, run = 0, gx = cur_x, gy = cur_y; mu_busy = 1;      /* held: a finger is on it; drag: the one of the long press, which still has to move */
    const float ox = nu_clampf(cur_x - m.l.x, 22, mw - 22);         /* where the list grows from: the button, or where the row was held */
    for (int need = 1;;) {
        float dt = mo_dt(&last); int go = spr_tick(&s, dt, .002f);
        for (int i = 0; i < m.n; i++) { const float to = i == at; if (lit[i].to != to) { lit[i].to = to; spr_kind(&lit[i], to ? .10f : .26f, 1); } if (lit[i].x != lit[i].to) go |= spr_tick(&lit[i], dt, .02f) | 1; }
        if (late) { cs = mu_cover(alb, MC_S, &tc, &none); late = !cs && !none; if (cs) { mu_blit(lay, cs, MU_SS, m.c.x + 8, cy + 8, 13, 255); need = 1; } }
        need |= run && !go; run = go;                     /* (the last one: at rest, and sharp) */
        if (need || go) {
            const double t0 = now_ms(); const float u = s.x, a = nu_clampf(u, 0, 1), k = .30f + .70f * u; const int kb = (int)(32 * a + .5f); need = 0;
            mix_row(fr0, under, soft, W * H, kb); if (icons) pgv_icons(fr0, 0, W, kb, 0);
            const float w = m.l.w * k, h = m.l.h * k, x = m.l.x + ox * (1 - k), dy = (m.from - m.c.y) * (1 - u), y = m.l.y + dy - 14 * (1 - a); const int al = (int)(255 * nu_clampf(u * 2.4f, 0, 1));
            glass_shadow(fr0, (int)floorf(x + .5f), (int)floorf(y + .5f), (int)(w + .5f), (int)(h + .5f), floorf(m.l.r * k + .5f), 24, 11 * al / 255, 0, H);
            layer_blit(fr0, lay, m.l.x, m.l.y, m.l.w, m.l.h, m.l.r, x + w / 2, y + h / 2, k, k, al, 0, 0, H);
            for (int i = 0; i < m.n; i++) if (lit[i].x > .03f && u > .9f) {
                const struct glass g = { (uint8_t)(6 * lit[i].x + .5f), (uint8_t)(6 * lit[i].x + .5f), 0, 1, 0, 0, 0 };
                glass_pane(fr0, fr0, m.l.x + 6, m.y[i] + 1, mw - 12, m.ih - 2, 20, &g, 255, 0, H);
            }
            card_over(fr0, lay, &m.c, .94f + .06f * u, dy, (int)(255 * nu_clampf(u * 3, 0, 1)), 0, 0, H);
            nu_prof_add(&pr, now_ms() - t0); win_present();
            if (res != -2 && u < (fresh ? .06f : .02f)) break;
        }
        const int got = read_pkt(&p, go ? 0 : late ? 40 : 250), dn = got && p.down; if (!go) last = 0;
        while (got && p.down && !fake_home_req && read_pkt(&p, 0)) {}
        if (!got) continue;
        if (res != -2) { if (cur_down && res == -1 && !out && nu.page && !fresh) { fresh = 1; spr_kind(&s, .10f, 1); } continue; }      /* it is on its way out, and a finger comes: it is for the page */
        if (!cur_down) {
            if (dn && !held) { held = 1; at = nm_at(&m, cur_x, cur_y); in = at >= 0 || (cur_x >= m.l.x && cur_x < m.l.x + mw && cur_y >= m.l.y && cur_y < m.l.y + mh); }      /* it came and went within a frame */
            if (held && !touch_cut) { if (at >= 0) res = at; else if (!drag && !in) res = -1; }      /* let go on one of them, or a touch outside (the long press alone leaves it open) */
            held = drag = 0; if (res != -2) { spr_kind(&s, res < 0 ? .26f : .20f, 1); s.to = 0; if (s.v > 0) s.v = 0; } else at = -1;
            continue;
        }
        if (!held) { held = 1; drag = 0; gx = cur_x; gy = cur_y; in = cur_x >= m.l.x && cur_x < m.l.x + mw && cur_y >= m.l.y && cur_y < m.l.y + mh; }
        if (al_home(gy) && !drag) {
            at = -1; const int r = home_over(gx, gy); if (!r) { held = 0; need = 1; last = 0; mu_busy = 1; continue; }
            res = -1; if (r > 0) break;
            out = 1; spr_kind(&s, .28f, 1); s.to = 0; continue;
        }
        if (drag && abs(cur_x - gx) < 12 && abs(cur_y - gy) < 12) continue;      /* the menu came up under it: it has not chosen anything yet */
        drag = 0; if (nm_at(&m, cur_x, cur_y) >= 0) in = 1;
        at = nm_at(&m, cur_x, cur_y);
    }
    nu_prof_log(&pr, "menu"); mu_busy = 0;
    memcpy(fr0, under, HM_FRAME_BYTES); present();
    if (out) al_home_go(); else if (!fresh) drain_until_up();
    return res;
}

/* ------------------------------------------------------------------ looking for the lyrics, and their timing
 * Over the lyrics of the page, without leaving it: a sheet of glass comes up with what LRCLIB has for the song that plays (artist,
 * title, album and length of the player; the head with the cover stays in sight). A touch on one of them and the sheet goes down until
 * it is a card at the bottom: THOSE lyrics are there, going with the song, with their timing (-/+ 0.5 s and a ruler) and "Usar esta
 * letra", which keeps the .lrc beside the song with [offset:]. "‹ Resultados" brings the list up again. adjust = 1: only the timing of
 * the lyrics it has (a long press on them, or the menu).
 * The page goes on living beneath, in img_base; img_sheet is the glass (that page out of focus, once); img_app, scratch. */
#define NLX_LT 104                      /* top edge of the sheet with the list */
#define NLX_PT (H - 176)                /* and of the card */
#define NLX_HDR 70                      /* head of the list */
enum { NLX_LIST, NLX_PREV, NLX_ADJ };
static struct {
    int mode, was, ci, loading, press, drawn, row, need, hold; double spin;       /* what it shows and what it showed; the one of the preview; the one on its way; the button that is held; hold: a finger has the sheet */
    struct spr top, in;                 /* its top edge; its content comes in */
    struct fling lf; double last; struct gcard c;      /* c: the glass in this frame */
    uint16_t sb, sub, dimq, btn, sel;   /* what is on the glass, by its mean colour */
} nlx;
static const struct glass NLX_G = { 0, 0, 150, 10, 15, 0, 0 };      /* its veil and its tint are in img_sheet already */
/* the page and its glass, again (the first time, or after another screen) */
static void nlx_build(void)
{
    nu.need = 0; nu_paint(img_base, NB_ALL, 1); have_under = 0;
    glass_blur(img_base, img_sheet, CARD_LIGHT, 256, 60, H); tint_row(img_sheet + 60 * W, img_sheet + 60 * W, CARD_G.tint, (H - 60) * W, CARD_G.tk + 2); tint_row(img_sheet + 60 * W, img_sheet + 60 * W, 0xFFFF, (H - 60) * W, 2);
    unsigned r = 0, g = 0, b = 0, n = 0; for (int y = 120; y < H; y += 8) for (int x = 4; x < W; x += 8, n++) { const uint16_t p = img_sheet[y * W + x]; r += p >> 11; g += p >> 5 & 63; b += p & 31; }
    nlx.sb = (uint16_t)((r / n) << 11 | (g / n) << 5 | b / n); nlx.sub = blend565(nlx.sb, 0xFFFF, 20); nlx.dimq = blend565(nlx.sb, 0xFFFF, 14); nlx.btn = blend565(nlx.sb, 0xFFFF, 5);
}
static void nlx_list(uint16_t *d, int top)
{
    const int ly = top + NLX_HDR;
    if (lc_rc == -1) lx_spinner_msg(d, ly + 96, tr("Buscando letras"));
    else if (!nlc) {
        const char *m = lc_rc == 2 ? tr("No se pudo conectar. Comprueba la Wi-Fi.") : lc_rc == 99 ? tr("Falta el componente de red (hibynet)") : lc_rc == 98 ? tr("No hay memoria suficiente") : tr("No se encontraron letras. Prueba a cambiar la búsqueda.");
        lx_empty(d, ly + 50, m, lc_rc == 2 ? tr("Reintentar") : tr("Editar búsqueda"), nlx.sub, blend565(nlx.sb, 0, 16));      /* (its words are blue: over a dark button) */
    } else {
        int y = ly - fl_px(&nlx.lf);
        for (int i = 0; i < nlc; i++, y += LX_ROW) {
            if (y + LX_ROW < ly || y >= H) continue;
            if (i == nlx.row) { static const struct glass g = { 4, 4, 0, 1, 0, 0, 0 }; glass_pane(d, d, 6, y + 2, W - 12, LX_ROW - 3, 20, &g, 255, ly, H); }
            else if (i && i != nlx.row + 1 && y >= ly) tint_row(d + y * W + 16, d + y * W + 16, 0xFFFF, W - 32, 3);
            lx_row(d, 0, y, W, &lc[i], lc_want, nlx.sb, 0xFFFF, nlx.sub, nlx.dimq, nlx.loading == i);
        }
        const struct gcard *c = &nlx.c; glass_pane(d, img_sheet, c->x, c->y, c->w, c->h, c->r, &NLX_G, 255, top, ly);      /* the rows go under its head */
        fill_rrect(d, W / 2 - 18, top + 7, 36, 5, 2.5f, 0xFFFF, 74);
        for (int k = 0; k < 12 && ly + k < H; k++) { uint16_t *q = d + (ly + k) * W + c->x + 4; mix_row(q, img_sheet + (q - d), q, c->w - 8, k * 32 / 12); }      /* (its rim stays) */
        if (top <= NLX_LT + 1) sb_draw(d, &nlx.lf, ly, H, 0xFFFF);
    }
    const char *tt = tr("Letras"); int w = tw_n(tt, 17, -1);
    mu_text_bold(d, (W - w) / 2, top + 37, tt, 17, 0xFFFF, W - 130);
    /* by hand (a glass) and close (a cross) */
    const uint16_t c = nlx.press == -11 ? blend565(LX_BLUE, 0xFFFF, 14) : LX_BLUE;
    nu_ring(d, 30, top + 29, 6.5f, 2.2f, c, 0); mu_line(d, 35, top + 34, 40, top + 39, 2.4f, c);
    card_cross(d, W - 32, top + 32); if (nlx.press == -10) card_lit(d, W - 46, top + 18, 28, 28, 0, H);
    if (nlc) {
        char s2[96]; int k = snprintf(s2, sizeof s2, tr("%d resultados"), nlc);
        if (lc_want > 0) snprintf(s2 + k, sizeof s2 - k, " \xC2\xB7 %d:%02d", lc_want / 60, lc_want % 60);
        w = tw_n(s2, 12, -1); draw_text(d, (W - w) / 2, top + 57, s2, 12, nlx.sub, W - 40, 0, H);
    }
}
static void nlx_card(uint16_t *d, int top, int mode)
{
    const uint16_t bl = nlx.press == 5 ? blend565(LX_BLUE, 0xFFFF, 14) : LX_BLUE;
    if (mode == NLX_PREV) {
        mu_line(d, 32, top + 21, 26, top + 27, 2.2f, bl); mu_line(d, 26, top + 27, 32, top + 33, 2.2f, bl);
        draw_text(d, 38, top + 33, tr("Resultados"), 16, bl, 120, 0, H);
        if (nlx.ci >= 0 && nlx.ci < nlc) {
            char dt[24]; int k = lrc_dur_badge(lc[nlx.ci].dur, lc_want, dt, sizeof dt), xr = W - 28;
            if (dt[0]) xr = lx_pill(d, xr, top + 18, dt, k, k == 1 ? blend565(nlx.sb, LX_GREEN, 9) : k == 2 ? blend565(nlx.sb, LX_ORANGE, 9) : nlx.btn, k == 1 ? LX_GREEN : k == 2 ? LX_ORANGE : nlx.sub) - 6;
            if (lc[nlx.ci].synced) lx_pill(d, xr, top + 18, "LRC", 0, blend565(nlx.sb, LX_GREEN, 9), LX_GREEN);
            else lx_pill(d, xr, top + 18, tr("Texto"), 0, nlx.btn, nlx.sub);
        }
    } else {
        draw_text(d, 28, top + 33, tr("Cancelar"), 16, bl, 88, 0, H);
        const char *tt = tr("Sincronización"); int w = tw_n(tt, 16, -1); if (w > 140) w = 140;
        mu_text_bold(d, W - 28 - w, top + 33, tt, 16, 0xFFFF, 140);
    }
    if (nu.synced) lx_adjust(d, top + 46, nu.loff, nlx.press, nlx.btn, 0xFFFF, nlx.sub);
    else { const char *m = tr("Letra sin sincronizar"); int w = tw_n(m, 14, -1); draw_text(d, (W - w) / 2, top + 82, m, 14, nlx.sub, W - 40, 0, H); }
    const char *t = mode == NLX_PREV ? tr("Usar esta letra") : tr("Guardar"); const int g = nlx.press == 4, bw = W - 40, z = text_fit(t, 17, bw - 30), w = tw_n(t, z, -1);
    fill_rrect(d, 20 - g, top + 116 - g, bw + 2 * g, 44 + 2 * g, 22 + g, g ? blend565(LX_BLUE, 0xFFFF, 5) : LX_BLUE, 255);
    text_bold(d, w > bw - 30 ? 35 : (W - w) / 2, top + 144, t, z, 0xFFFF, bw - 30);
}
/* the page with the sheet over it, into fr0 */
static void nlx_draw(void)
{
    const float t = nlx.top.x, g = nu_clampf((NLX_PT - t) / (NLX_PT - NLX_LT), 0, 1); const int top = (int)floorf(t + .5f), mg = (int)(8 * (1 - g) + .5f);      /* up, it takes the whole width and hides the bottom edge; down, it floats */
    const int end = t > NLX_PT ? top + H - 8 - NLX_PT : H - mg + (int)(40 * g), see = mg ? H : top + 40, k = 32 - (int)(10 * g + .5f);
    if (see > 0) dim_buf(fr0, img_base, W * (see > H ? H : see), k);
    nlx.need = 0; nlx.drawn = nlx.press; if (top >= H) return;
    nlx.c = (struct gcard){ mg, top, W - 2 * mg, end - top, 34 };
    glass_shadow(fr0, mg, top, W - 2 * mg, end - top, 34, 24, 11, 0, mg ? H : top + 34);
    glass_pane(fr0, img_sheet, mg, top, W - 2 * mg, end - top, 34, &NLX_G, 255, 0, H);
    fill_rrect(fr0, W / 2 - 18, top + 7, 36, 5, 2.5f, 0xFFFF, 74);
    const float in = nu_clampf(nlx.in.x, 0, 1), al = in < .35f ? 1 - in / .35f : (in - .35f) / .65f; const int a = top < 0 ? 0 : top, fade = in < .98f;      /* what it showed goes out, and then the other one comes in */
    if (fade) memcpy(img_app + a * W, fr0 + a * W, (size_t)(H - a) * W * 2);
    const int mode = in < .35f ? nlx.was : nlx.mode; if (mode == NLX_LIST) nlx_list(fr0, top); else nlx_card(fr0, top, mode);
    if (fade) mix_row(fr0 + a * W, img_app + a * W, fr0 + a * W, (H - a) * W, (int)(32 * al));
}
static void nlx_lit(void *u, int lit) { (void)u; const int row = nlx.row; if (!lit) nlx.row = -9; nlx_draw(); nlx.row = row; }      /* (ls_touch: the results under the finger) */
/* a turn of all of it: the page, the lyrics on their way, the sheet. How long it can wait; -1: another song */
static int nlx_turn(void)
{
    const double now = now_ms(); const float dt = mo_dt(&nlx.last); int m = 0, spin = lc_rc == -1 || nlx.loading >= 0;
    if (nu.nofoot != (nlx.top.x < YB(448))) { nu.nofoot = !nu.nofoot; nu.need |= NB_FOOT; }      /* (it would show in the gap under the card) */
    int b = nu_step(); if (b < 0) return -1;
    if (b) { nu_paint(img_base, b, 1); nlx.need = 1; }
    if (lc_poll()) nlx.need = 1;
    if (!nlx.hold && nlx.top.x != nlx.top.to) { m |= spr_tick(&nlx.top, dt, .4f); nlx.need = 1; }
    if (nlx.in.x != 1) { m |= spr_tick(&nlx.in, dt, .01f); nlx.need = 1; }
    if (nlx.mode == NLX_LIST) {
        nlx.lf.hi = nlc * LX_ROW - nlx.lf.dim + 8;
        if (fl_step(&nlx.lf)) m = nlx.need = 1; else if (nlc && sb_active(&nlx.lf) && !nlx.need && !m && !sb_fade(fr0, &nlx.lf)) nlx.need = 1;
        if (spin && now - nlx.spin > 30) { nlx.spin = now; nlx.need = 1; }
    }
    if (nlx.need || nlx.press != nlx.drawn) { nlx_draw(); present(); }
    mu_busy = m || nu.mv;
    if (mu_busy) return 0;
    int w = nlx.mode == NLX_LIST ? spin ? 20 : nlc ? sb_wait(&nlx.lf, 100) : 100 : 100;
    if (nlx.mode != NLX_LIST && nu.synced && nu_plays()) { const int nx = nu_lyrics_next_ms(); if (w > 25) w = 25; if (nx >= 0 && nx < w) w = nx; }
    return w;
}
static void nlx_go(int mode) { nlx.was = nlx.mode; nlx.mode = mode; nlx.top.to = mode == NLX_LIST ? NLX_LT : NLX_PT; spr_kind(&nlx.top, .42f, .82f); nlx.in = spr_make(0, 1, .30f, 1); nlx.need = 1; nlx.press = -1; }
/* what is under (x, y): -10 close, -11 look for it by hand, 0-2 the timing, 4 use it, 5 back, 6 its button when there is nothing, 7 the results, -2 the sheet, -3 outside */
static int nlx_at(int x, int y)
{
    const int top = (int)nlx.top.x;
    if (y < top - 4) return -3;
    if (nlx.mode == NLX_LIST) {
        if (y < top + 56) return x < 68 ? -11 : x > W - 68 ? -10 : -2;
        if (lc_rc == -1 || nlx.loading >= 0) return -2;
        return nlc ? 7 : y >= top + NLX_HDR + 30 && y <= top + NLX_HDR + 220 ? 6 : -2;
    }
    if (y < top + 44) return x < 156 ? 5 : -2;
    if (y >= top + 110) return 4;
    return nu.synced ? lx_adjust_hit(x, y, top + 46) : -2;
}
static void nu_lx(int adjust)
{
    if (adjust && (!nu.nl || !nu.synced)) return;
    if (ed_open) { toast(tr("No disponible ahora")); return; }      /* an editor is open below (files.inc.c, tageditor.inc.c): they share the search */
    int want = nu.ni.duration_ms > 0 ? (nu.ni.duration_ms + 500) / 1000 : lx_dur_s(nu.ni.path);
    char a[128], t[160], b[128], path[460];
    snprintf(path, sizeof path, "%s", nu.ni.path);
    snprintf(a, sizeof a, "%s", nu.trk >= 0 && ML ? ML->T[nu.trk].artist : nu.ni.artist);
    snprintf(t, sizeof t, "%s", nu.ni.title);
    snprintf(b, sizeof b, "%s", nu.trk >= 0 && nu.alb >= 0 && ML ? ML->A[nu.alb].title : nu.ni.album);
    if (!adjust) { if (access(NETBIN, X_OK)) { toast(tr("Falta el componente de red (hibynet)")); return; } lc_start(a, t, b, want); }
    const int off0 = nu.loff; int restore = 0, saved = 0, closing = 0, out = 0, fresh = 0;      /* restore: the lyrics on the page are not the song's; fresh: a finger that came when it was leaving */
    memset(&nlx, 0, sizeof nlx); nlx.ci = nlx.loading = -1; nlx.row = -9; nlx.lf.dim = H - NLX_LT - NLX_HDR; nlx.last = now_ms() - 16;
    nlx.top = spr_make(H + 2, 0, .42f, .82f); nlx_build(); nlx_go(adjust ? NLX_ADJ : NLX_LIST); nlx.in.x = 1;
    struct pkt p; struct fling tr_ = { .lo = -1e6f, .hi = 1e6f }; int held = cur_down ? -9 : -99, sx = 0, sy = 0, offd = 0, moved = 0; float base = 0;      /* held: what the finger landed on (nlx_at); -9 nothing of its business, -99 there is none */
    lg("np: letra %s (%d s)", adjust ? "ajuste" : "buscar", want);
    #define NLX_CLOSE(v0) do { closing = 1; nlx.loading = -1; nlx.top.to = H + 80; nlx.top.v = (v0); spr_kind(&nlx.top, .38f, 1); } while (0)      /* (its end is past where it is out of sight: it does not crawl the last pixels) */
    for (;;) {
        int w = nlx_turn();
        if (w < 0) { nu.nofoot = 0; lc_cancel(); nu_crossfade(); if (cur_down) nu_wait_up(); return; }       /* another song */
        if (closing && !nlx.hold && nlx.top.x >= H + 14) break;
        if (restore && nlx.top.x <= NU_LY0 + 2) { restore = 0; nu_lyrics_load(); nu_lyrics_snap(); }      /* they are covered: the song's own again */
        if (nlx.loading >= 0) {
            const int i = nlx.loading, r = lc_ready(i);
            if (r) {
                struct lrc L; char src[160]; nlx.loading = -1; nlx.need = 1; lc_path(i, src, sizeof src);
                int ok = r > 0 && !lx_load(src, &L);
                if (ok && !L.n) { lrc_free(&L); ok = 0; }
                if (!ok) toast(tr("No se pudo descargar"));
                else { nu_lyrics_from(&L); nu_lyrics_snap(); nlx.ci = i; restore = 0; nlx_go(NLX_PREV); }
            }
        }
        int got = GRABBED(nlx.hold, read_pkt(&p, w)); const int dn = got && p.down; while (got && p.down && !fake_home_req && GRABBED(nlx.hold, read_pkt(&p, 0))) {}
        if (!got) continue;
        if (dn && held == -99) {                       /* it lands */
            mu_last_input = now_ms(); sx = cur_x; sy = cur_y; held = nlx_at(sx, sy); moved = 0; base = nlx.top.x; offd = nu.loff;
            if (closing && held == 7) held = -2;             /* the list is leaving: it can only be caught */
            if (closing && (held == -3 || saved)) { if (held == -3) { fresh = 1; spr_kind(&nlx.top, .16f, 1); } held = -9; }
            if (held == 7) {                                 /* the list and its rows */
                const int ly = (int)nlx.top.x + NLX_HDR, q = sy - ly + fl_px(&nlx.lf); nlx.row = sy >= ly && q >= 0 && q / LX_ROW < nlc ? q / LX_ROW : -9;
                struct ltouch lt = { .f = &nlx.lf, .draw = nlx_lit, .top = (int)nlx.top.x + 56, .self = LT_OVER, .back = 1, .press = nlx.row >= 0 };
                const int row = nlx.row, r = ls_touch(&lt, sx, sy); held = -99; nlx.row = -9; nlx.need = 1; nlx.last = nu.last = now_ms() - 16;
                if (r == LT_HOME) { NLX_CLOSE(0); if (home_left) nlx.top.x = nlx.top.to; else { out = 1; fake_home_req = 0; } }      /* (the page below gets it when the sheet has gone) */
                else if (r == LT_BACK) NLX_CLOSE(0); else if (r == LT_TAP && row >= 0) nlx.loading = row;
                continue;
            }
            if (held != -9) fl_press(&tr_, sy);
            if (!cur_down) nlx.press = held;                 /* (it came and went within a frame) */
        }
        if (cur_down) {
            const int dx = cur_x - sx, dy = cur_y - sy;
            if (held == -9) continue;
            if (touch_cut == 1) { nlx.press = -1; nlx.need = 1; continue; }
            if (nlx.hold) { fl_drag(&tr_, cur_y); const float d = cur_y - sy; nlx.top.x = base + (d > 0 ? d : rb_give(d, 90)); nlx.top.v = 0; nlx.need = 1; continue; }
            if (al_home(sy)) {
                nlx.press = -1; const int r = home_over(sx, sy); nlx.need = 1; nlx.last = nu.last = now_ms() - 16; held = cur_down ? -9 : -99;
                if (r) { NLX_CLOSE(0); if (r > 0) nlx.top.x = nlx.top.to; else out = 1; }
                continue;
            }
            if (!moved && ls_edge(sx, sy)) {
                nlx.press = -1; const int k = app_back_gesture(sx, sy); nlx.last = nu.last = now_ms() - 16; nlx.need = 1; held = cur_down ? -9 : -99;
                if (k > 0) { if (nlx.mode == NLX_PREV) { nlx_go(NLX_LIST); restore = 1; } else { nu.loff = off0; NLX_CLOSE(0); } }
                continue;
            }
            if (held == 2) {                                 /* the ruler: the lyrics move with it */
                if (abs(dx) > 3) moved = 1;
                if (moved) { const int o = lx_adjust_drag(offd, dx); if (o != nu.loff) { nu.loff = o; nlx.need = 1; } }
                nlx.press = 2; continue;
            }
            if (held != -3 && dy > 10 && dy > abs(dx)) { nlx.hold = 1; nlx.press = -1; sy += 10; base = nlx.top.x; fl_drag(&tr_, cur_y); closing = 0; continue; }      /* by any other part of it, down */
            if (abs(dx) > 10 || abs(dy) > 10) moved = 1;
            nlx.press = held != -2 && held != -3 && nlx_at(cur_x, cur_y) == held ? held : -1;
            continue;
        }
        /* it leaves */
        const int h = held, on = nlx.press; held = -99; nlx.press = -1; nlx.need = 1;
        if (nlx.hold) {
            nlx.hold = 0; fl_lift(&tr_); const float v = -tr_.vel * 1000, d = nlx.top.x - base;
            if (d > 8 && d + v * .18f > (nlx.mode == NLX_LIST ? 130 : 84)) { if (nlx.mode == NLX_ADJ) nu.loff = off0; NLX_CLOSE(v); }      /* where it would stop by itself */
            else { nlx.top.to = nlx.mode == NLX_LIST ? NLX_LT : NLX_PT; spr_kind(&nlx.top, .42f, .82f); nlx.top.v = v; spr_soft(&nlx.top, 12); }
            continue;
        }
        if (touch_cut) continue;
        if (h == -3 && !moved && nlx.mode == NLX_LIST) { NLX_CLOSE(0); continue; }
        if (on != h || closing) continue;
        switch (h) {
        case -10: NLX_CLOSE(0); break;
        case 0: case 1: nu.loff = lx_adjust_step(nu.loff, h ? 1 : -1); break;
        case 5: if (nlx.mode == NLX_PREV) { nlx_go(NLX_LIST); restore = 1; } else { nu.loff = off0; NLX_CLOSE(0); } break;
        case 4: {
            char src[600]; if (nlx.mode == NLX_PREV) lc_path(nlx.ci, src, sizeof src); else lx_lrc_of(path, src, sizeof src);
            if (!lx_save(src, path, nu.synced ? nu.loff : 0)) { saved = 1; NLX_CLOSE(0); toast(nlx.mode == NLX_PREV ? tr("Letra guardada") : tr("Sincronización guardada")); }
            else toast(tr("No se pudo guardar"));
            break; }
        case 6: if (lc_rc == 2) { lc_start(a, t, b, want); break; } if (lc_rc == 99) break;      /* fall through: other words */
        case -11:
            if (line_edit(tr("Título"), tr("Título"), t, sizeof t) && line_edit(tr("Artista"), tr("Artista"), a, sizeof a)) { lc_start(a, t, "", want); fl_stop(&nlx.lf); nlx.lf.pos = 0; }
            nlx_build(); nlx.need = 1; nlx.last = nu.last = now_ms() - 16; held = cur_down ? -9 : -99;
            break;
        }
    }
    #undef NLX_CLOSE
    lc_cancel();
    const int back = restore || (nlx.mode == NLX_PREV && !saved); if (back) { nu_lyrics_load(); nu_lyrics_snap(); }
    if (nlx.mode == NLX_ADJ && !saved) nu.loff = off0;
    nu.nofoot = nu.need = 0; if (back && !home_left) nu_crossfade(); else { nu_paint(fr0, NB_ALL, 1); present(); }
    mu_busy = 0; nu.last = now_ms() - 16;
    if (out) al_home_go(); else if (cur_down && !fresh) nu_wait_up();
}

/* the "..." menu of the song that plays; NU_* when the page has to go to show something else */
static int nu_song_menu(int *arg)
{
    struct nu_mi it[8]; int n = 0; const int trk = nu.trk;
    if (!nu.ni.path[0] || ed_open) { toast(tr("No disponible ahora")); return NU_NONE; }      /* nothing plays: all of it is about a file. Or this page is over an editor: one at a time */
    if (trk >= 0 && nuw.music) {                             /* (they are pages of Music: only if it is there beneath) */
        it[n++] = (struct nu_mi){ tr("Crear radio"), NI_RADIO, 0 };
        it[n++] = (struct nu_mi){ tr("Ir al álbum"), NI_ALB, 1 };
        it[n++] = (struct nu_mi){ tr("Ir al artista"), NI_ART, 0 };
    }
    { int g = n > 0; it[n++] = (struct nu_mi){ tr("Editar canción"), NI_TAGS, g }; }
    it[n++] = (struct nu_mi){ tr("Editar álbum"), NI_ALBTAGS, 0 };
    it[n++] = (struct nu_mi){ nu.nl ? tr("Cambiar letra") : tr("Buscar letra"), NI_LYR, 0 };
    if (nu.nl && nu.synced) it[n++] = (struct nu_mi){ tr("Ajustar sincronización"), NI_LYRSYNC, 0 };
    it[n++] = (struct nu_mi){ tr("Buscar carátula"), NI_COV, 0 };
    char sub[300]; snprintf(sub, sizeof sub, "%s%s%s", nu.ni.artist, nu.ni.artist[0] && nu.ni.album[0] ? " · " : "", nu.ni.album);
    const int a = nu_menu(it, n, nu.ni.title, sub, nu.alb, nu.cov_ok ? nu.cov : 0, nu.lyr ? 40 : NU_TY - 30, 64), act = a >= 0 ? it[a].ic : -1;
    char path[460]; snprintf(path, sizeof path, "%s", nu.ni.path);
    const char *artist = trk >= 0 ? ML->A[nu.alb].artist : nu.ni.artist, *album = trk >= 0 ? ML->A[nu.alb].title : nu.ni.album;
    nu.last = now_ms() - 16; nu.need = NB_ALL;
    if (act == NI_RADIO || act == NI_ALB || act == NI_ART) {
        *arg = act == NI_RADIO ? trk : act == NI_ALB ? nu.alb : ML->A[nu.alb].art; nu_beneath(0);
        if (nu_ride((struct ride){ .from = PGV_BOTTOM, .far = (nuw.mini ? NU_HM : H) + 12 })) return NU_NONE;      /* (a finger caught it and left it there). No bounce: Music moves on at once */
        return act == NI_RADIO ? NU_RADIO : act == NI_ALB ? NU_ALBUM : NU_ARTIST;
    }
    if (act == NI_LYR || act == NI_LYRSYNC) { if (!nu.lyr) nu_toggle(); nu_lx(act == NI_LYRSYNC); return NU_NONE; }      /* over the lyrics themselves */
    if (act != NI_TAGS && act != NI_ALBTAGS && act != NI_COV) return NU_NONE;
    /* those screens use the same pictures: what is beneath has to be there when the page goes */
    uint16_t *keep = nuw.music || nuw.home ? 0 : malloc(HM_FRAME_BYTES); if (keep) memcpy(keep, img_under, HM_FRAME_BYTES);
    if (act == NI_TAGS) { char *v[1] = { path }; tag_editor(v, 1); }
    else if (act == NI_ALBTAGS) {                            /* every song of the album: the library's or, if it is not there, those of its folder */
        char **v = 0; int nv = 0;
        if (trk >= 0 && nu.alb >= 0 && ML) v = mu_album_paths(nu.alb, &nv);
        if (!v || !nv) { if (v) free_list(v, nv); v = album_files(path, &nv); }
        if (v && nv) tag_editor(v, nv);
        if (v) free_list(v, nv);
    } else { char *v[1] = { path }; cover_search(v, 1, artist, album); if (nu.alb >= 0) mu_cover_forget(nu.alb); nu.art_src = 0; }
    nu_npx_refresh();
    if (keep) { memcpy(img_under, keep, HM_FRAME_BYTES); free(keep); } else nu_beneath(1);
    if (nu.lyr) nu_lyrics_snap();
    nu.need = 0; nu_paint(fr0, NB_ALL, 1); present(); nu.last = now_ms() - 16;
    return NU_NONE;
}

/* ------------------------------------------------------------------ Now Playing on its own
 * without Music beneath: from its icon, the app switcher, the Control Centre, an edge, another app */
static int np_card(uint16_t *d)          /* the page as a picture (its card in the app switcher). 0: it could not be */
{
    if (nu.page) { nu_paint(d, NB_ALL, 1); return 1; }                /* it is open: as it is */
    int ok = nu_init(); if (ok) { nu_lyrics_load(); nu.li.x = nu.nl > 0; nu_paint(d, NB_ALL, 1); }
    nu_free();
    return ok;
}
/* the page is in its place, until it goes. NU_HOME: the home is on the screen; NU_CLOSED: what was beneath is */
static int np_run(void)
{
    int arg = -1, r = nu_loop(&arg); const int home = nuw.home;
    memset(&nuw, 0, sizeof nuw); nu_free(); mu_busy = 0;
    if (!home || r != NU_CLOSED) drain_until_up();                   /* (over the home, a finger that is there now came for it: a page of icons, an app) */
    return r;
}
/* what is beneath (home: the caller's picture of it) goes to img_under, where it stays while the page is open */
static void np_under(const uint16_t *home)
{
    memset(&nuw, 0, sizeof nuw); nuw.home = launcher_enabled && (home == img_base || (launcher_on && !hb_apps)); nuw.hb = hb_block; have_under = 0;
    if (nuw.home && V.hidden_app >= 0) { V.hidden_app = -1; render_launcher(img_under, now_ms()); }      /* (an app that closes for the page to come up: its icon is there again) */
    else if (home != img_under) memcpy(img_under, home, HM_FRAME_BYTES);
    nuw.key = nuw_key(); nuw.gen = sbl_gen;
}
/* home: what is beneath. ix -2: the page comes up from the bottom, -1: the screen shows it already (its card has just filled it, or it
 * came in with the finger), >= 0: it grows out of the icon there. NU_* */
static int np_app_run(const uint16_t *home, int ix, int iy)
{
    double t0 = now_ms();
    if (!nu_init()) { nu_free(); toast(tr("No se pudo abrir")); if (home != fr0) memcpy(fr0, home, HM_FRAME_BYTES); present(); return NU_CLOSED; }
    np_under(home);
    if (ix == -2) { if (!nu_ride((struct ride){ .from = PGV_BOTTOM, .open = 1, .off = H })) { nu_free(); memset(&nuw, 0, sizeof nuw); drain_until_up(); return NU_CLOSED; } }
    else { nu_paint(img_sheet, NB_ALL, 1); if (ix >= 0) app_zoom_open(home, img_sheet, ix, iy); memcpy(fr0, img_sheet, HM_FRAME_BYTES); present(); }
    lg("reproduciendo (suelto) en %.0f ms", now_ms() - t0);
    return np_run();
}

/* ------------------------------------------------------------------ inicio desde apps propias */
/* Subir desde la barra en una app propia (Musica, Archivos, Ajustes, Apps...), con fr0 = la
 * pantalla de la app: la ventana se encoge siguiendo al dedo; al soltar va al inicio; si se
 * mantiene quieta 1 s, multitarea (la app y el reproductor a su izquierda). Devuelve 0 si hay
 * que seguir en la app (la app repinta) o 1 si la app debe salir SIN su animacion de salida
 * (el inicio ya esta en pantalla). self: indice de la app en apps[]. */
static uint16_t *own_card; static int own_card_app = -1;
static uint16_t *home_sv[4];            /* home_over: the pictures of whoever is below, while the gesture uses them */
static void home_drop(void) { for (int i = 0; i < 4; i++) { free(home_sv[i]); home_sv[i] = 0; } }
static int own_home_gesture_body(int sx, int sy, int self);
/* durante el gesto la barra de inicio se va (la pinta present encima de todo) */
static int own_home_gesture(int sx, int sy, int self)
{
    if (home_left) { fake_home_req = fk_step = cur_down = 0; hb_after = now_ms() + 1e9; return 1; }      /* it is on the screen already (home_over) */
    hb_block++; int r = own_home_gesture_body(sx, sy, self); hb_block--;
    if (r) hb_after = now_ms() + 1e9;   /* se va al inicio: la barra no vuelve mientras la app termina de cerrarse */
    return r;
}
static int own_home_gesture_body(int sx, int sy, int self)
{
    double t0 = now_ms();
    if (!own_card) own_card = malloc(HM_FRAME_BYTES);
    if (!own_card) { drain_until_up(); return 1; }
    memcpy(own_card, fr0, HM_FRAME_BYTES); own_card_app = self; last_app = self;
    uint16_t *home = img_base, *soft = img_under;
    V.hidden_app = self; render_launcher(home, now_ms()); double t1 = now_ms();
    dk_soft(home, soft);
    lg("gesto inicio (app propia): preparar %.0f ms (inicio %.0f)", now_ms() - t0, t1 - t0);
    dk_begin(home, soft, own_card, self);
    int r = dk_drag(sx, sy);
    if (r == DK_BACK) { dk_back(); memcpy(fr0, own_card, HM_FRAME_BYTES); return 0; }
    if (r == DK_HOME) { dk_home(1); return 1; }
    r = dk_run(1);
    if (r == SW_APP) { memcpy(fr0, own_card, HM_FRAME_BYTES); return 0; }
    if (r == SW_HOME) { dk_home(1); return 1; }
    if (r == SW_CLOSED) { V.hidden_app = -1; render_launcher(home, now_ms()); home_reveal(home, soft, 0); last_app = -1; own_card_app = -1; return 1; }
    home_drop(); np_app_run(home, -1, -1);           /* Now Playing: the app closes (one at a time) */
    return 1;
}
/* ---- The same gesture with something open over the app's page: a question, a menu, a page that asks for a text. All of it goes with
 * the finger as one page, and it comes back as it was. sx, sy: where the finger landed.
 *  0  it stays: fr0 is on the panel again, and so are the pictures (img_*) of whoever is below
 *  1  the home is on the screen. The caller closes at once and asks nothing, and so does everything below it: the loop of each one
 *     gets a swipe from the bar, that own_home_gesture and nu_home answer with a 1, and nothing of theirs is shown (lk_mutes) until
 *     the main loop (lk_main)
 * -1  there is no app to leave, or something would be lost, or no memory: the finger may still be down */
static int home_over(int sx, int sy)
{
    if (home_left) { fake_home_req = fk_step = cur_down = 0; return 1; }
    if (nu.page ? (!nuw.home && !nuw.music) || hb_block != nuw.hb : hb_apps <= 0 || hb_block) return -1;      /* (a panel of the system over it, or a page that belongs to another screen) */
    if (home_no || (home_lose && home_lose())) return -1;
    { const int room = mem_room_kb(0); if (room >= 0 && room < 5000) { lg("home: %d KB free: not with what is open", room); return -1; } }
    uint16_t *im[4] = { img_base, img_under, img_app, img_sheet }; int ok = 1; const int hu = have_under;
    for (int i = 0; i < 4 && ok; i++) if (!(home_sv[i] = malloc(HM_FRAME_BYTES))) ok = 0; else memcpy(home_sv[i], im[i], HM_FRAME_BYTES);
    if (!ok) { home_drop(); lg("home: no memory to go with what is open"); return -1; }
    const int gone = nu.page ? nu_home(sx, sy, 1) : own_home_gesture(sx, sy, hb_self);
    if (!gone) { for (int i = 0; i < 4; i++) memcpy(im[i], home_sv[i], HM_FRAME_BYTES); have_under = hu; }
    home_drop();
    if (!gone) { present(); return 0; }
    lg("home: with what was open over the app"); home_left = 1; lk_shut();
    return 1;
}

/* Now Playing opened by a gesture over another screen (which shows the page already: it has just come in). 1: the home is on the screen */
static int np_from_screen(const uint16_t *under)
{
#ifdef HM_LOCK
    if (lk_on) return 0;                              /* the Control Centre over the lock screen: the player's page is behind the code */
#endif
    return np_app_run(under, -1, -1) == NU_HOME;
}
/* from a side (PGV_*), with the finger that is already on its way; `under` is the caller's picture of what is there now. 1: the
 * home is on the screen; 0: what was there is there again */
static int np_from_edge(const uint16_t *under, int from, int start)
{
    const int span = from == PGV_RIGHT || from == PGV_LEFT ? W : H; (void)start;
#ifdef HM_LOCK
    if (lk_on) { drain_until_up(); return 0; }
#endif
    if (!nu_init()) { nu_free(); drain_until_up(); return 0; }
    np_under(under);
    const float off = from == PGV_RIGHT ? cur_x : from == PGV_LEFT ? W - cur_x : from == PGV_TOP ? H - cur_y : cur_y;
    if (nu_ride((struct ride){ .from = from, .open = 1, .held = 1, .off = off, .lag = span - off, .thr = span * .6f })) return np_run() == NU_HOME;
    nu_free(); memset(&nuw, 0, sizeof nuw);
    return 0;
}
