/* lock_ui.inc.c - the look of the lock screen, as on iOS 26. The border with lock.inc.c and its rules are at the top of
 * that file; the figures of the clock are in lockclock.inc.c.
 *
 * It is one still picture (lu_img: wallpaper, date, clock, what is playing) that moves as a whole: a swipe lifts it like a
 * sheet of glass over what is below, which comes closer and lights up. With a code the pad takes its place, and follows
 * the finger too. The editor (Settings > Personalizar, or a long press here) works on the same picture at its real size.
 * It has three pictures of its own while it is in use: the still one, the wallpaper (the pad, while that is up) and the
 * wallpaper blurred, which is what the glass shows. Without memory for them everything is painted straight into fr0:
 * nothing follows the finger, but it opens all the same. */
static uint16_t *lu_img, *lu_wall, *lu_blur;
static int lu_wall_ok, lu_padded;                         /* lu_wall is the wallpaper and lu_blur its blurred copy; lu_wall is the code pad */
static int lu_bare;                                       /* without the hint (the editor) */
#define LU_R 44                                           /* corners of the sheet that lifts */
#define LU_FTB (LU_R * W * 2)
static uint16_t *lu_ft;                                   /* the last LU_R rows of lu_img without the hint, and room to keep the ones it has; 0: no memory */
static int lu_lum, lu_dark;                               /* how bright it is behind the clock, 0-255; so bright that white is not read on it */
#define LU_C(r, g, b) ((uint16_t)(((r) >> 3) << 11 | ((g) >> 2) << 5 | (b) >> 3))
#define LU_INK LU_C(28, 28, 30)
static const uint16_t LU_COL[16] = {                      /* LK.color. 0: white, or dark on a bright wallpaper */
    0xFFFF, LU_INK, LU_C(152, 152, 158), LU_C(255, 69, 58), LU_C(255, 146, 48), LU_C(255, 214, 10), LU_C(48, 209, 88), LU_C(92, 222, 206),
    LU_C(100, 210, 255), LU_C(30, 144, 255), LU_C(110, 108, 246), LU_C(200, 104, 250), LU_C(255, 70, 120), LU_C(255, 194, 208), LU_C(255, 226, 184), LU_C(196, 220, 255) };
static int lu_buffers(void)
{
    if (!lu_img) lu_img = lazy_alloc((void **)&lu_img, HM_FRAME_BYTES, 0);
    if (lu_img && !lu_wall) { lu_wall = lazy_alloc((void **)&lu_wall, HM_FRAME_BYTES, 0); lu_wall_ok = 0; }
    if (lu_wall && !lu_blur) { lu_blur = lazy_alloc((void **)&lu_blur, HM_FRAME_BYTES, 0); lu_wall_ok = 0; }
    if (lu_blur && !lu_ft) lu_ft = lazy_alloc((void **)&lu_ft, 2 * LU_FTB, 1);
    return lu_img && lu_wall && lu_blur;
}
static void lu_free(void) { free(lu_img); free(lu_wall); free(lu_blur); free(lu_ft); lu_img = lu_wall = lu_blur = lu_ft = 0; lu_wall_ok = lu_padded = 0; }
/* the foot of lu_img (its last LU_R rows) with f of 32 of the other one, the same without the hint and the bar to swipe, until lu_foot_out */
static void lu_foot_in(int f) { uint16_t *p = lu_img + (H - LU_R) * W; memcpy(lu_ft + LU_R * W, p, LU_FTB); if (f > 0) mix_row(p, p, lu_ft, LU_R * W, f > 32 ? 32 : f); }
static void lu_foot_out(void) { memcpy(lu_img + (H - LU_R) * W, lu_ft + LU_R * W, LU_FTB); }
static int lu_lumz(const uint16_t *w, int x0, int y0, int x1, int y1)      /* how bright that part of the picture w is, 0-255 */
{
    unsigned s = 0, n = 0; if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > W) x1 = W; if (y1 > H) y1 = H;
    for (int y = y0; y < y1; y += 7) for (int x = x0; x < x1; x += 7, n++) { uint16_t q = w[y * W + x]; s += (unsigned)(77 * (q >> 11) * 8 + 151 * ((q >> 5) & 63) * 4 + 28 * (q & 31) * 8) >> 8; }
    return n ? (int)(s / n) : 0;
}
static void lu_light(const uint16_t *w, float base, float h) { lu_lum = lu_lumz(w, 24, (int)base - 12, W - 24, (int)(base + 14 + h)); lu_dark = lu_lum > 178; }      /* of w, where the clock is */
/* how much of its tint (of 32) a pane needs for white to be read on it: the light behind it, l, comes down to `to` */
static int lu_tk(int l, int to, int tint, int least) { int k = l > to ? (32 * (l - to) + (l - tint) / 2) / (l - tint) : 0; return k > least ? k : least; }
static uint16_t lu_shade(const uint16_t *w, int x, int y) { return dim565(w[(y < 0 ? 0 : y > H - 1 ? H - 1 : y) * W + x], 19); }      /* the shadow of white letters there */
/* HiBy's bar over d, without its clock (iOS): in dark ink on a bright wallpaper */
static uint32_t lu_sbl;                                   /* the bar it was made from */
static int lu_sbd;                                        /* it is in dark ink */
static int lu_sbk(int y) { return lu_sbd ? 32 : 22 + y * 10 / 30; }      /* the light, of 32, that white icons leave behind them (compose_statusbar_on) */
/* the icons t over rows [ya, yb) and columns [xa, xb) of d, k of 32 of them, in dark ink: what has a colour keeps it */
static void lu_dark_in(uint16_t *d, const uint16_t *t, int ya, int yb, int xa, int xb, int k)
{
    for (int y = ya; y < yb; y++) for (int x = xa, i = y * W + xa; x < xb; x++, i++) {
        const unsigned r = t[i] >> 11 << 1, g = (t[i] >> 5) & 63, b = (t[i] & 31) << 1; unsigned a = r > g ? r : g, lo = r < g ? r : g; if (b > a) a = b; if (b < lo) lo = b;
        if (a > 2) d[i] = mix565(a - lo > 16 ? t[i] : LU_INK, d[i], a * (unsigned)k * 255 / 63 / 32);
    }
}
static void lu_sb(uint16_t *d)
{
    uint16_t *t = 0; sbl_sample(); lu_sbl = sbl_gen;
    lu_sbd = lu_lumz(d, 0, 2, W, HM_SB_H) >= 170 && (t = malloc(HM_SB_H * W * 2)) != 0;
    if (!lu_sbd) { sb_noclock = 1; compose_statusbar_on(d, d); sb_noclock = 0; return; }
    memcpy(t, sb_source(), HM_SB_H * W * 2); sb_clock_off(t); buds_sb_draw(t); lu_dark_in(d, t, 0, HM_SB_H, 0, W, 32); free(t);
}
/* the same over a frame that moves, where the icons stay where they are (window.inc.c; pgv_load has been called): k of 32 of them, and kc of
 * the small clock, which is only in what is below */
static void lu_icons(uint16_t *d, int ya, int yb, int k, int kc, int dark)
{
    const int c = sb_clock_w(pgv.px); if (yb <= ya) return;
    if (dark) { lu_dark_in(d, pgv.px, ya, yb, 0, c, kc); lu_dark_in(d, pgv.px, ya, yb, c, W, k); } else { pgv_icons_in(d, ya, yb, 0, c, kc, 0); pgv_icons_in(d, ya, yb, c, W, k, 0); }
}

/* ------------------------------------------------------------------ date and clock */
static void lu_date(const struct tm *tm, char *o, int n)  /* "Viernes, 25 de diciembre", as each language writes it */
{
    static const char *const slav[3][12] = {              /* the month after a day is in another case there */
        { "stycznia", "lutego", "marca", "kwietnia", "maja", "czerwca", "lipca", "sierpnia", "września", "października", "listopada", "grudnia" },
        { "января", "февраля", "марта", "апреля", "мая", "июня", "июля", "августа", "сентября", "октября", "ноября", "декабря" },
        { "січня", "лютого", "березня", "квітня", "травня", "червня", "липня", "серпня", "вересня", "жовтня", "листопада", "грудня" } };
    const int m = tm->tm_mon < 0 || tm->tm_mon > 11 ? 0 : tm->tm_mon, k = tm->tm_mday; char wd[64]; const char *mo = tr(wg_mn[m]); wg_upper(tr(wg_dn[tm->tm_wday]), wd, sizeof wd, 1);
    switch (ui_lang) {
    case LANG_ES: snprintf(o, n, "%s, %d de %s", wd, k, mo); break;
    case LANG_EN: snprintf(o, n, "%s, %s %d", wd, mo, k); break;
    case LANG_DE: snprintf(o, n, "%s, %d. %s", wd, k, mo); break;
    case LANG_JA: case LANG_ZHS: case LANG_ZHT: snprintf(o, n, "%d月%d日 %s", m + 1, k, wd); break;
    case LANG_KO: snprintf(o, n, "%d월 %d일 %s", m + 1, k, wd); break;
    case LANG_PL: case LANG_RU: case LANG_UK: snprintf(o, n, "%s, %d %s", wd, k, slav[ui_lang == LANG_PL ? 0 : ui_lang == LANG_RU ? 1 : 2][m]); break;
    default: snprintf(o, n, "%s %d %s", wd, k, mo); break;
    }
}
#define LU_MX 20                                          /* the clock keeps this far from the sides */
#define LU_GAP 14                                         /* from the foot of the date to the top of the figures */
#define LU_MINH 56                                        /* what the card of the music leaves at the least */
struct lu_geo { struct ck_lay c; char hm[8], date[96]; int dx, dz, dw, base, y0, y1; float x, h, free; };      /* base: the date's; y0, y1: rows of the block; free: px it can move sideways */
/* the date on the row base, figures h high, from the left (al 0) to the right (2), and nothing of it below lim */
static void lu_geom(struct lu_geo *g, float base, float h, float al, int lim)
{
    time_t now = time(0); struct tm tm; const int room = W - 2 * LU_MX; localtime_r(&now, &tm);
    snprintf(g->hm, sizeof g->hm, "%d:%02d", ui_lang == LANG_EN ? (tm.tm_hour + 11) % 12 + 1 : tm.tm_hour, tm.tm_min); lu_date(&tm, g->date, sizeof g->date);
    if (base < HM_SB_H + 22) base = HM_SB_H + 22;
    if (base + LU_GAP + h > lim) { h = lim - LU_GAP - base; if (h < LU_MINH) { h = LU_MINH; base = lim - LU_GAP - h; } }
    g->base = (int)floorf(base + .5f); g->h = h;
    ck_layout(&g->c, g->hm, LK.font, h, LK.weight, room, 0, (float)(g->base + LU_GAP), 1);
    g->free = room - g->c.tw; if (g->free < 0) g->free = 0; g->x = LU_MX + g->free * al / 2; ck_shift(&g->c, g->x, 0);
    g->dz = text_fit(g->date, 18, room); g->dw = tw_n(g->date, g->dz, -1) + 1; if (g->dw > room) g->dw = room; g->dx = (int)floorf(LU_MX + (room - g->dw) * al / 2 + .5f);
    g->y0 = LK.date ? g->base - 20 : g->c.y0; g->y1 = g->c.y1;
}
static uint16_t lu_fg(void) { return LK.color ? LU_COL[LK.color] : lu_dark ? LU_INK : 0xFFFF; }
static void lu_ink(struct ck_ink *k, const uint16_t *src) /* src: the blurred picture; 0: one colour, whatever it says */
{
    memset(k, 0, sizeof *k); k->alpha = 255; k->col = lu_fg(); k->shadow = k->col == LU_INK ? 0 : lu_lum > 110 ? 5 + (lu_lum - 110) / 14 : 5;
    if (!LK.glass || !src || LK.font == CK_OUTLINE) return;
    k->glass = 1; k->src = src; const int m = lu_lum > 110 ? (lu_lum - 110) / 8 : 0;      /* whiter where it is bright behind */
    k->g = k->col == 0xFFFF ? (struct glass){ 20 + m / 2, 14 + m, 235, 7, 9, 0, 0 } : (struct glass){ 5, 2, 235, 7, 9, k->col == LU_INK ? 23 : 18, k->col };
}
static void lu_clock(uint16_t *d, const struct lu_geo *g, const uint16_t *src)
{
    struct ck_ink k; lu_ink(&k, src);
    if (LK.date) { if (k.shadow > 5) text_bold(d, g->dx, g->base + 1, g->date, g->dz, lu_shade(src ? src : d, W / 2, g->base - 6), W - 2 * LU_MX); text_bold(d, g->dx, g->base, g->date, g->dz, k.col, W - 2 * LU_MX); }
    if (ck_draw(d, &g->c, &k)) return;
    int z = (int)(g->h * 5 / 6); struct sprite s = { 0 }; while (z > 40 && text_width(g->hm, (float)z) > W - 2 * LU_MX) z -= 4;       /* no memory for the figures: the font's */
    if (text_sprite(&s, g->hm, (float)z, k.col, 1)) blit(d, &s, LK.align == 0 ? LU_MX : LK.align == 2 ? W - LU_MX - s.w : (W - s.w) / 2, g->base + 6, 32, 255);
    free(s.rgb); free(s.a);
}

/* ------------------------------------------------------------------ what is playing: a card with its controls */
#define LU_CX 12
#define LU_CW (W - 2 * LU_CX)
#define LU_CH 122
#define LU_CY (H - 40 - LU_CH)
#define LU_BAR_Y (LU_CY + 76)
#define LU_CTL_Y (LU_CY + 101)
#define LU_BX (LU_CX + 50)
#define LU_BW (LU_CW - 100)
static int lu_np;                                         /* it is on the screen */
static struct np_info lu_ni; static double lu_keep_pos;   /* until when the place just asked for is shown, not the player's */
static struct glass lu_cg; static int lu_cl;              /* its glass; the light one, with dark ink: on a bright part of the wallpaper */
static uint16_t lu_ci(int i) { return lu_cl ? i == 0 ? LU_INK : i == 1 ? LU_C(84, 84, 90) : LU_C(112, 112, 118) : i == 0 ? 0xFFFF : i == 1 ? CARD_SUB : LU_C(170, 170, 178); }      /* its inks */
static void lu_np_read(void)
{
    const int pos = lu_ni.position_ms; npx_snapshot(&lu_ni, 0, 0); npx_changed = 0; if (now_ms() < lu_keep_pos) lu_ni.position_ms = pos;
    lu_np = LK.np && lu_ni.source && !lu_ni.stopped && lu_ni.title[0];
}
static int lu_np_px(void)                                 /* px of the bar that are filled, -1: it has none */
{
    if (lu_ni.duration_ms <= 0 || lu_ni.position_ms < 0) return -1;
    long long p = lu_ni.position_ms > lu_ni.duration_ms ? lu_ni.duration_ms : lu_ni.position_ms; return (int)(p * LU_BW / lu_ni.duration_ms);
}
static void lu_mmss(char *o, int n, int ms) { int s = ms / 1000; if (s >= 3600) snprintf(o, n, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60); else snprintf(o, n, "%d:%02d", s / 60, s % 60); }
static void lu_bar(uint16_t *d, int px, int pos, float thick)      /* the bar and its times; thick: a finger has it (0..1) */
{
    char a[16], b[20] = "-"; const int h = 4 + (int)(5 * thick + .5f), y = LU_BAR_Y + 2 - h / 2; if (px < 0) return;
    lu_mmss(a, sizeof a, pos); lu_mmss(b + 1, sizeof b - 1, lu_ni.duration_ms - pos > 0 ? lu_ni.duration_ms - pos : 0);
    draw_text(d, LU_BX - 8 - tw_n(a, 11, -1), LU_BAR_Y + 6, a, 11, lu_ci(1), 0, 0, H); draw_text(d, LU_BX + LU_BW + 7, LU_BAR_Y + 6, b, 11, lu_ci(1), 0, 0, H);
    fill_rrect(d, LU_BX, y, LU_BW, h, h / 2.f, lu_ci(0), lu_cl ? 40 : 60); if (px > 0) fill_rrect(d, LU_BX, y, px < h ? h : px, h, h / 2.f, lu_ci(0), 240);
}
static int lu_ctl_x(int i) { return i == 1 ? W / 2 : i == 2 ? W / 2 - 74 : W / 2 + 74; }
static void lu_ctl(uint16_t *d, int i)                    /* 1 play or pause, 2 previous, 3 next */
{
    const int cy = LU_CTL_Y, x = lu_ctl_x(i); const uint16_t c = lu_ci(0);
    if (i == 2) { tri_col(d, x - 1, cy, 11, 8, -1, c); tri_col(d, x + 10, cy, 11, 8, -1, c); }
    else if (i == 3) { tri_col(d, x - 10, cy, 11, 8, 1, c); tri_col(d, x + 1, cy, 11, 8, 1, c); }
    else if (cc_playing(&lu_ni)) { fill_rrect(d, x - 8, cy - 11, 6, 23, 2, c, 255); fill_rrect(d, x + 3, cy - 11, 6, 23, 2, c, 255); }
    else tri_col(d, x - 8, cy, 20, 12, 1, c);
}
static void lu_quality(char *o, int n)                    /* "FLAC · 24 bit · 96 kHz" */
{
    char ext[8] = "", khz[16]; const char *dot = strrchr(lu_ni.path, '.'); o[0] = 0; if (lu_ni.rate <= 0) return;
    if (dot && strlen(dot + 1) < sizeof ext) { int i = 0; for (const char *c = dot + 1; *c; c++) ext[i++] = (char)toupper((unsigned char)*c); ext[i] = 0; }
    if (lu_ni.rate % 1000) snprintf(khz, sizeof khz, "%.1f kHz", lu_ni.rate / 1000.0); else snprintf(khz, sizeof khz, "%d kHz", lu_ni.rate / 1000);
    int bits = cc_bits_shown(lu_ni.path, lu_ni.bits), k = snprintf(o, n, "%s%s", ext, ext[0] ? " · " : "");
    if (bits > 0) snprintf(o + k, n - k, "%d bit · %s", bits, khz); else snprintf(o + k, n - k, "%s", khz);
}
static void lu_card_back(uint16_t *d, int mem, int y0, int y1)      /* the pane alone, rows [y0, y1) */
{
    glass_shadow(d, LU_CX, LU_CY, LU_CW, LU_CH, 30, 20, 8, y0, y1);
    if (mem) glass_pane(d, lu_blur, LU_CX, LU_CY, LU_CW, LU_CH, 30, &lu_cg, 255, y0, y1); else fill_rrect(d, LU_CX, LU_CY, LU_CW, LU_CH, 30, LU_C(40, 40, 42), 200);
}
static void lu_card(uint16_t *d, int mem)
{
    const int x = LU_CX, y = LU_CY, tx = x + 78, tw = LU_CW - 78 - 16; char q[64]; lu_card_back(d, mem, 0, H);
    pthread_mutex_lock(&npx_mu); int ok = npx_cov_ok; if (ok) npx_blit_cover(d, npx_cov, x + 14, y + 13, 52, 12); pthread_mutex_unlock(&npx_mu);
    if (!ok) { static uint16_t ph[52 * 52]; static int ph_ok; if (!ph_ok) { art_placeholder(ph, 52, 52); ph_ok = 1; } npx_blit_cover_n(d, ph, 52, x + 14, y + 13, 52, 12); }
    lu_quality(q, sizeof q); const int two = !lu_ni.artist[0] || !q[0];
    text_bold(d, tx, y + (two ? 36 : 28), lu_ni.title, text_fit(lu_ni.title, 16, tw - 1), lu_ci(0), tw - 1);
    if (lu_ni.artist[0]) draw_text(d, tx, y + (two ? 55 : 46), lu_ni.artist, 13, lu_ci(1), tw, 0, H);
    if (q[0]) draw_text(d, tx, y + (two ? 55 : 62), q, 11, lu_ci(2), tw, 0, H);
    lu_bar(d, lu_np_px(), lu_ni.position_ms, 0); for (int i = 1; i <= 3; i++) lu_ctl(d, i);
}
/* its lower half again, in lu_img and on the screen: the bar (thick: a finger has it) and the controls, `hot` lit u of 1 */
static void lu_low(int px, int pos, float thick, int hot, float u)
{
    const int a = LU_BAR_Y - 11, b = LU_CY + LU_CH; if (!lu_wall_ok) return;
    memcpy(lu_img + a * W, lu_wall + a * W, (size_t)(b - a) * W * 2); lu_card_back(lu_img, 1, a, b); lu_bar(lu_img, px, pos, thick);
    if (hot && u > .01f) fill_circle(lu_img, (float)lu_ctl_x(hot), LU_CTL_Y + .5f, 20 * (.7f + .3f * u), lu_ci(0), (int)((lu_cl ? 30 : 50) * (u > 1 ? 1 : u)));
    for (int i = 1; i <= 3; i++) lu_ctl(lu_img, i);
    memcpy(fr0 + a * W, lu_img + a * W, (size_t)(b - a) * W * 2); present_rows(a, b);
}
static int lu_zone(int x, int y)                          /* 1 play, 2 previous, 3 next, 4 the bar, 5 the rest of the card, 0 outside */
{
    if (!lu_np || x < LU_CX || x >= LU_CX + LU_CW || y < LU_CY || y >= LU_CY + LU_CH + 6) return 0;
    if (y >= LU_CTL_Y - 16) return abs(x - W / 2) < 36 ? 1 : abs(x - lu_ctl_x(2)) < 36 ? 2 : abs(x - lu_ctl_x(3)) < 36 ? 3 : 5;
    return y >= LU_BAR_Y - 11 && lu_np_px() >= 0 ? 4 : 5;
}
static int lu_queued;                                     /* an order that waits for the one before */
static void lu_send(int n)
{
    if (n == 1) { cc_pp_force = !cc_playing(&lu_ni); cc_pp_t = now_ms(); cc_pp_until = cc_pp_t + 9000; }
    if (cc_pc_busy) lu_queued = lu_queued == 1 && n == 1 ? 0 : n; else cc_pc_async(n);
    npx_kick(3000);
}

/* ------------------------------------------------------------------ the still picture */
static int lu_min, lu_chg;                                /* what it was painted with: the minute, the charger */
static int lu_charging(void) { static double at = -1e9; static int v; double t = now_ms(); if (t - at > 900) { at = t; v = sysfs_get(USB_ONLINE, 0) > 0; } return v; }
static void lu_base(void)                                 /* the wallpaper, the same blurred, and the glass that goes over it */
{
    if (lu_wall_ok) return;
    lk_wall_load(lu_wall); glass_blur(lu_wall, lu_blur, 256, 300, 0, H); lu_wall_ok = 1; lu_padded = 0;
    const int l = lu_lumz(lu_blur, LU_CX, LU_CY, LU_CX + LU_CW, LU_CY + LU_CH); lu_cl = l > 146;
    lu_cg = lu_cl ? (struct glass){ 8, 6, 165, 10, 15, 12, 0xFFFF } : (struct glass){ 4, 2, 165, 10, 15, lu_tk(l, 80, 41, 13), 0x2945 };      /* (0x2945: rgb(40,40,42)) */
}
static int lu_lim(void) { return lu_np ? LU_CY - 8 : H - 48; }     /* the clock ends above this */
static void lu_foot(uint16_t *d)                          /* the hint, or the battery while it charges, and the bar to swipe */
{
    char b[96]; const int c = lu_chg ? sysfs_get(BATT_CAP, -1) : -1;
    const int l = lu_lumz(d, 40, H - 36, W - 40, H - 4), bright = l > 146;
    if (c >= 0) snprintf(b, sizeof b, "%s · %d %%", tr("Cargando"), c); else snprintf(b, sizeof b, "%s", tr("Desliza hacia arriba para abrir"));
    int w = tw_n(b, 13, -1), x = (W - w) / 2 + (c >= 0 ? 6 : 0); if (w > W - 40) x = 20;
    if (c >= 0) wg_bolt(d, (float)(x - 13), H - 32, 11, bright ? LU_C(20, 130, 50) : LU_C(80, 225, 115));
    if (l > 90 && !bright) draw_text(d, x, H - 20, b, 13, lu_shade(d, 30, H - 26), W - 40, 0, H);
    draw_text(d, x, H - 21, b, 13, bright ? LU_C(48, 48, 54) : LU_C(236, 236, 242), W - 40, 0, H);
    fill_rrect(d, W / 2 - 55, H - 10, 110, 4, 2, bright ? LU_C(40, 40, 44) : 0xFFFF, 230);
}
/* wallpaper, date, clock, what is playing and the hint, in d. mem: of glass, from lu_wall and lu_blur; otherwise plain */
static void lu_scene(uint16_t *d, int mem, float base, float h, float al)
{
    struct lu_geo g; lu_min = (int)(time(0) / 60); lu_chg = lu_charging();
    if (mem) { lu_base(); memcpy(d, lu_wall, HM_FRAME_BYTES); } else { lk_wall_load(d); lu_cl = 0; }
    lu_light(mem ? lu_blur : d, base, h); lu_geom(&g, base, h, al, lu_lim()); lu_clock(d, &g, mem ? lu_blur : 0);
    if (lu_np) lu_card(d, mem);
    if (lu_bare) return;
    if (mem && lu_ft && d == lu_img) memcpy(lu_ft, d + (H - LU_R) * W, LU_FTB);
    lu_foot(d);
}
static void lu_paint(uint16_t *d, int mem)
{
    lu_np_read(); lu_scene(d, mem, (float)LK.clock_y, (float)LK.clock_h, (float)LK.align);
    lu_sb(d);
}
static int lu_stale(void) { return lu_min != (int)(time(0) / 60) || npx_changed || lu_chg != lu_charging(); }

/* ------------------------------------------------------------------ the picture in motion */
#define LU_ZOOM .09f                                      /* what is below comes from this much closer */
static float lu_at;                                       /* where an animation was when another finger stopped it (px up) */
/* what is below, z times its size, from row y0 down (with a code to give it is not shown). bar: its first rows without the icons of the bar (0: with them, and they stay where they are) */
static void lu_below(float z, int y0, const uint16_t *bar)
{
    const uint16_t *b = bar ? bar : lk_under;
    if (lk_needs_pin()) { memcpy(fr0 + y0 * W, lu_blur + y0 * W, (size_t)(H - y0) * W * 2); return; }
    if (z < 1.001f) memcpy(fr0 + y0 * W, lk_under + y0 * W, (size_t)(H - y0) * W * 2);
    else {
        if (bar) { layer_top = HM_SB_H; layer_bar = bar; }
        layer_blit(fr0, lk_under, 0, 0, W, H, 0, W / 2.f, H / 2.f, z, z, 255, 0, y0, H); layer_top = 0; layer_bar = 0; if (bar) return;
    }
    if (y0 < HM_SB_H) memcpy(fr0 + y0 * W, b + y0 * W, (size_t)(HM_SB_H - y0) * W * 2);
}
#define LU_FADE 16                                        /* rows under the bar where what goes up is lost: only the wallpaper gets to the icons */
static void lu_row(uint16_t *o, int y, int dy)            /* row y of the lock screen dy px higher, without the icons */
{
    int v = y + dy; if (v < 0) v = 0; if (v > H - 1) v = H - 1;
    const uint16_t *w = lu_wall + v * W; const int e = dy < 0 ? 0 : dy < 12 ? dy : 12;
    mix_row(o, v < HM_SB_H ? w : lu_img + v * W, w, W, y < HM_SB_H ? 32 : y < HM_SB_H + LU_FADE ? (HM_SB_H + LU_FADE - y) * 32 / LU_FADE * e / 12 : 0);
    if (y < HM_SB_H && !lu_sbd) dim_buf(o, o, W, lu_sbk(y));
}
static void lu_lift(float up, float z)                    /* the lock screen up px higher; z: the size of what is below */
{
    int dy = (int)floorf(up + .5f), y = 0; if (dy > H) dy = H; if (dy < -12) dy = -12;
    const int still = lu_wall_ok && pgv_load(), pin = lk_needs_pin();      /* (without memory for them the icons go with the sheet) */
    if (dy <= 0) {                                        /* (a bounce the other way: a few px) */
        if (still) for (; y < HM_SB_H + 12; y++) lu_row(fr0 + y * W, y, dy); else for (; y < -dy; y++) memcpy(fr0 + y * W, lu_img, W * 2);
        memcpy(fr0 + y * W, lu_img + (y + dy) * W, (size_t)(H - y) * W * 2); if (still) lu_icons(fr0, 0, HM_SB_H, 32, 0, lu_sbd);
        return;
    }
    const int cut = H - dy, k = 15 + 17 * dy / H; int r0 = cut - LU_R; if (r0 < 0) r0 = 0;
    const uint16_t *bar = still && !pin && lk_ctx != LC_EXT ? pgv_strip(0, lk_under) : 0;      /* (a Store app has no bar: the icons go with the sheet) */
    lu_below(z, r0, bar); if (k < 32) dim_buf(fr0 + r0 * W, fr0 + r0 * W, (H - r0) * W, k);
    if (cut > 0) {
        static const struct glass g = { 0, 0, 215, 16, 20, 0, 0 };
        glass_shadow(fr0, -8, -90, W + 16, cut + 90, LU_R, 20, 11, r0, H);
        if (still) for (; y < r0 && y < HM_SB_H + LU_FADE; y++) lu_row(fr0 + y * W, y, dy);
        if (y < r0) memcpy(fr0 + y * W, lu_img + (y + dy) * W, (size_t)(r0 - y) * W * 2);
        const int foot = still && lu_ft && dy > 24;
        if (foot) {
            lu_foot_in((dy - 24) * 32 / 130);
            for (int v = H - LU_R; v < H && v - dy < HM_SB_H + LU_FADE; v++) mix_row(lu_img + v * W, lu_img + v * W, lu_wall + v * W, W, v - dy < HM_SB_H ? 32 : (HM_SB_H + LU_FADE - v + dy) * 32 / LU_FADE);
        }
        glass_pane(fr0, lu_img + dy * W, -8, -90, W + 16, cut + 90, LU_R, &g, 255, r0, cut);      /* its edge bends the picture and catches the light */
        if (foot) lu_foot_out();
        if (still && !lu_sbd) for (y = r0; y < cut && y < HM_SB_H; y++) dim_buf(fr0 + y * W, fr0 + y * W, W, lu_sbk(y));
    }
    if (!still) return;
    const float u = (float)dy / H, c = (u - .3f) * 2; const int in = cut < HM_SB_H ? cut < 0 ? 0 : cut : HM_SB_H, has = pin || (bar && pgv.bar[0]), n = has ? 32 : (int)(32 * (1 - u)), nc = pin || !has || c <= 0 ? 0 : c < 1 ? (int)(32 * c) : 32;
    lu_icons(fr0, 0, in, n, nc, lu_sbd); lu_icons(fr0, in, HM_SB_H, n, nc, !pin && bar && pgv.light[0]);      /* (over the sheet and over what is below) */
}
/* the lock screen z times its size, with corners r and k of 32 of its light: the icons do not move */
static void lu_sized(float z, float r, int k)
{
    const int still = lu_wall_ok && pgv_load(), m = z < 1 ? (int)ceilf(H / 2.f * (1 - z)) : 0;
    if (still) { uint16_t *s = pgv.px + 2 * PGV_ROWS * W; for (int y = 0; y < PGV_ROWS; y++) lu_row(s + y * W, y, 0); pgv.h[1] = 0; layer_top = HM_SB_H; layer_bar = s; }
    layer_blit(fr0, lu_img, 0, 0, W, H, r, W / 2.f, H / 2.f, z, z, 255, 0, 0, H); layer_top = 0; layer_bar = 0;
    if (still) { lu_icons(fr0, 0, m < HM_SB_H ? m : HM_SB_H, 32, 0, 0); lu_icons(fr0, m, HM_SB_H, 32, 0, lu_sbd); }      /* (black is left above a smaller one) */
    if (k < 32) dim_buf(fr0, fr0, W * H, k);
}
/* the panel went off, or another finger, in the middle of an animation */
static int lu_break(int offs) { struct pkt p; return (read_pkt(&p, 0) && p.down) || cur_down || offs != lk_offs; }
static void lu_asleep(void) { lu_sized(1.05f, 0, 9); }    /* the panel is off: what it shows in the first moment of light */
static void lu_wake(int offs)                             /* the panel is on: the picture settles and lights up */
{
    struct spr s = spr_make(0, 1, .46f, 1); double t = 0; int go = 1;
    while (go && !lu_break(offs)) {
        go = spr_tick(&s, mo_dt(&t), .006f); const float z = 1.05f - .05f * s.x; const int k = 9 + (int)(23 * s.x + .5f); if (!go) break;
        lu_sized(z, 0, k); present();
    }
    if (offs == lk_offs) { memcpy(fr0, lu_img, HM_FRAME_BYTES); present(); }
}
static void lu_fade(int offs)                             /* from what is on the screen to the new picture */
{
    for (int k = 5; k > 1 && offs == lk_offs && !cur_down; k--) { mix_row(fr0, fr0, lu_img, W * H, 32 / k); present(); }
    memcpy(fr0, lu_img, HM_FRAME_BYTES);
}
/* what is below has landed but for a hair: it need not settle if something opens over it now, or a finger waits (whoever is next takes it) */
static int lu_enough(void) { struct pollfd f = { ts, POLLIN, 0 }; return lk_want.kind || poll(&f, 1, 0) > 0; }
static void lu_open(float dy, float v)                    /* the sheet leaves upwards at v px/s and what is below lands */
{
    struct spr s = spr_make(dy, H + 90, .40f, 1), z = spr_make(1 + LU_ZOOM * (1 - dy / H), 1, .50f, 1); double t = 0; int go; const int offs = lk_offs; s.v = v;
    do { float dt = mo_dt(&t); spr_tick(&s, dt, 1); go = spr_tick(&z, dt, .0012f); go = s.x < H || (go && !lu_enough()); lu_lift(s.x, z.x); win_present(); if (offs != lk_offs) return; } while (go);
    memcpy(fr0, lk_under, HM_FRAME_BYTES); win_present();
}
static void lu_back(float dy, float v, int offs)          /* it falls back into its place and bounces a little */
{
    struct spr s = spr_make(dy, 0, .38f, .62f); double t = 0; int go; s.v = v;
    do { go = spr_tick(&s, mo_dt(&t), .5f); lu_lift(s.x, 1 + LU_ZOOM); win_present(); if (lu_break(offs)) { lu_at = s.x > 0 ? s.x : 0; return; } } while (go);
}

/* ------------------------------------------------------------------ the code pad */
#define LU_KR 32
#define LU_PUP 250.f                                      /* px of finger from the lock screen to the pad */
struct lu_pad { const char *title; const uint16_t *soft; char sub[96]; int mem, nd, n, wait, k; struct spr key[12], dot[LK_PIN_MAX], shake; };      /* soft: what it is painted over; k: the light of it that is left, of 32 */
static uint32_t lu_psbl;                                  /* HiBy's bar on it */
static void lu_key(int i, int *x, int *y) { *x = 70 + 90 * (i % 3); *y = H - 302 + 72 * (i / 3); }
static void lu_mid(uint16_t *d, int base, const char *s, int size, uint16_t col, int bold)
{
    size = text_fit(s, size, W - 32); int w = tw_n(s, size, -1); if (w > W - 32) w = W - 32;
    if (bold) text_bold(d, (W - w) / 2, base, s, size, col, W - 32); else draw_text(d, (W - w) / 2, base, s, size, col, W - 32, 0, H);
}
static void lu_pad_make(uint16_t *d, const struct lu_pad *p)      /* at rest */
{
    static const char *const abc[10] = { "", "", "ABC", "DEF", "GHI", "JKL", "MNO", "PQRS", "TUV", "WXYZ" };
    if (p->mem) memcpy(d, fr0, HM_FRAME_BYTES); else dim_buf(d, p->soft, W * H, p->k);      /* (lu_pad_init has left it in fr0) */
    lu_mid(d, H - 404, p->title, 19, 0xFFFF, 1);
    for (int i = 0; i < 11; i++) {
        int x, y; char t[2] = { (char)(i == 10 ? '0' : '1' + i), 0 }; if (i == 9) continue; lu_key(i, &x, &y);
        struct glass g = { 6, 3, 150, 8, 11, 9, LU_C(96, 96, 104) }; const int lum = lu_lumz(p->soft, x - LU_KR, y - LU_KR, x + LU_KR, y + LU_KR);
        int to = lum * p->k / 32 + 28; if (to < 90) to = 90; if (to > 118) to = 118;
        if (lum > to) { g.tint = LU_C(40, 40, 46); g.tk = lu_tk(lum, to, 41, 0); }      /* (white is always read on them, and they stand out) */
        glass_pane(d, p->soft, x - LU_KR, y - LU_KR, 2 * LU_KR, 2 * LU_KR, LU_KR, &g, 255, 0, H);
        const char *l = abc[t[0] - '0']; const int up = *l ? 4 : 0; draw_text(d, x - tw_n(t, 30, -1) / 2, y + 11 - up, t, 30, 0xFFFF, 0, 0, H);
        int w = -2; for (const char *c = l; *c; c++) { char b[2] = { *c, 0 }; w += tw_n(b, 9, -1) + 2; }
        for (int q = x - w / 2; *l; l++) { char b[2] = { *l, 0 }; draw_text(d, q, y + 21, b, 9, LU_C(226, 226, 232), 0, 0, H); q += tw_n(b, 9, -1) + 2; }
    }
    sbl_sample(); lu_psbl = sbl_gen; compose_statusbar_on(d, d);
}
static void lu_dot(uint16_t *d, float cx, float cy, float r, float fill)      /* a ring, filled so much */
{
    const float in = r - 1.3f, rf = fill > 0 ? r * fill : -1;
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++) for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
        if (x < 0 || x >= W || y < 0 || y >= H) continue;
        float q = sqrtf((x + .5f - cx) * (x + .5f - cx) + (y + .5f - cy) * (y + .5f - cy)), a = r + .5f - q, b = q - in + .5f, f = rf + .5f - q;
        a = a < 0 ? 0 : a > 1 ? 1 : a; b = b < 0 ? 0 : b > 1 ? 1 : b; f = f < 0 ? 0 : f > 1 ? 1 : f; a *= b; if (f > a) a = f;
        if (a > .01f) d[y * W + x] = mix565(0xFFFF, d[y * W + x], (unsigned)(a * 255));
    }
}
static void lu_pad_live(uint16_t *d, const struct lu_pad *p, int dy)      /* what changes in it; dy: px lower (it is coming in) */
{
    if (p->sub[0]) lu_mid(d, H - 382 + dy, p->sub, 14, LU_C(255, 176, 64), 0);
    for (int i = 0; i < p->nd; i++) { const float f = p->dot[i].x, o = f > 1 ? f - 1 : 0; lu_dot(d, W / 2 + (i - (p->nd - 1) / 2.f) * 26 + p->shake.x, (float)(H - 360 + dy), 6.5f * (1 + .9f * o), f > 1 ? 1 : f); }
    const char *s = tr(p->n ? "Borrar" : "Cancelar"); int x, y, z = text_fit(s, 16, 84); lu_key(11, &x, &y); draw_text(d, x - tw_n(s, z, -1) / 2, y + 5 + dy, s, z, p->key[11].x > .3f ? LU_C(150, 150, 158) : 0xFFFF, 0, 0, H);
    if (dy) return;
    for (int i = 0; i < 11; i++) {
        const float u = p->key[i].x; if (i == 9 || u < .01f) continue; lu_key(i, &x, &y);
        if (p->mem) layer_blit(d, lu_wall, x - LU_KR, y - LU_KR, 2 * LU_KR, 2 * LU_KR, LU_KR, (float)x, (float)y, 1 + .07f * u, 1 + .07f * u, 255, (int)(11 * u + .5f), 0, H); else fill_circle(d, (float)x, (float)y, LU_KR, 0xFFFF, (int)(80 * u));
    }
    if (p->wait) for (int k = H - 302 - LU_KR; k < H - 302 + 3 * 72 + LU_KR; k++) {      /* the keys sink into what is behind them */
        const int n = k < H - 302 + 2 * 72 + 38 ? W : 204; if (p->mem) mix_row(d + k * W, d + k * W, lu_blur + k * W, n, 22); else dim_buf(d + k * W, d + k * W, n, 17);
    }
}
static void lu_pad_frame(const struct lu_pad *p) { if (p->mem) memcpy(fr0, lu_wall, HM_FRAME_BYTES); else lu_pad_make(fr0, p); lu_pad_live(fr0, p, 0); }
/* between lu_img (u 0) and the pad (u 1): the page goes up and fades into the blurred wallpaper (lu_blur, already as dark
 * as the pad's), and then the keys come out of it from a little lower */
static void lu_pad_mix(const struct lu_pad *p, float u)
{
    if (!p->mem || u >= .995f) { lu_pad_frame(p); return; }
    if (u < 0) u = 0; const int up = (int)(110 * u), lo = (int)(50 * (1 - u)), out = u > .6f ? 32 : (int)(32 * u / .6f + .5f), in = u < .38f ? 0 : (int)(32 * (u - .38f) / .62f + .5f);
    for (int y = 0; y < H; y++) {
        uint16_t *o = fr0 + y * W; const uint16_t *s = lu_img + (y + up > H - 1 ? H - 1 : y + up) * W;
        if (y < HM_SB_H) { mix_row(o, lu_img + y * W, lu_wall + y * W, W, 32 - (32 - out) * (32 - in) / 32); continue; }      /* (the icons of the bar are in both: they stay) */
        const int f = (HM_SB_H + 16 - y) * 2 * (up < 12 ? up : 12) / 12, b = y - lo < HM_SB_H ? HM_SB_H : y - lo;
        if (f > 0) { mix_row(o, s, lu_img + (y < HM_SB_H + 4 ? y : HM_SB_H + 4) * W, W, f); s = o; }      /* the date fades before it gets to the bar: only the wallpaper reaches it */
        mix_row(o, s, lu_blur + y * W, W, out);
        if (in) mix_row(o, o, lu_wall + b * W, W, in);
    }
    if (u > .7f) lu_pad_live(fr0, p, lo);
}
/* soft: the picture that it covers, blurred: `from` with that light and colour (glass_blur). fr0 is used */
static void lu_pad_init(struct lu_pad *p, const char *title, const char *sub, int nd, int mem, const uint16_t *soft, const uint16_t *from, int light, int sat)
{
    memset(p, 0, sizeof *p); p->title = title; p->nd = nd; p->mem = mem; p->soft = soft; if (sub) snprintf(p->sub, sizeof p->sub, "%s", sub);
    for (int i = 0; i < 12; i++) p->key[i] = spr_make(0, 0, .22f, .8f); for (int i = 0; i < LK_PIN_MAX; i++) p->dot[i] = spr_make(0, 0, .22f, .55f); p->shake = spr_make(0, 0, .17f, .20f);
    { const int l = lu_lumz(soft, 0, 0, W, H); p->k = l > 132 ? 32 * 66 / l : 16; }
    if (mem) { glass_blur(from, fr0, light * p->k / 32, sat, 0, H); lu_pad_make(lu_wall, p); memcpy(lu_blur, fr0, HM_FRAME_BYTES); lu_wall_ok = 0; lu_padded = 1; }
}
/* The pad is on the screen. lock: the code that opens the lock screen, looked at here (wrong: again; a wait is counted
 * down); otherwise the digits are only collected. 1 = right, or all there; 0 = cancelled, or the panel went off; -1 = (not
 * lock) the lock screen has run on top of it and its pictures are gone. offs: lk_offs before */
static int lu_pad_run(struct lu_pad *p, char *out, int lock, int offs)
{
    int hot = -1, need = 1, res = 0, wait = 0, run = 0; const int runs = lk_runs; double last = 0, full = 0; struct pkt k;
    for (;;) {
        float dt = mo_dt(&last); int go = spr_tick(&p->shake, dt, .3f);
        for (int i = 0; i < 12; i++) { p->key[i].to = hot == i; spr_kind(&p->key[i], hot == i ? .12f : .34f, 1); go |= spr_tick(&p->key[i], dt, .01f); }
        for (int i = 0; i < p->nd; i++) { p->dot[i].to = i < p->n; go |= spr_tick(&p->dot[i], dt, .01f); }
        if (lock) { int w = lk_wait_s(); if (w != wait) { need = 1; if (w) snprintf(p->sub, sizeof p->sub, "%s", lk_wait_text()); else p->sub[0] = 0; wait = p->wait = w; if (w) p->n = 0; } }
        sbl_sample(); if (lu_psbl != sbl_gen) { need = 1; if (p->mem) { lu_psbl = sbl_gen; memcpy(lu_wall, lu_blur, HM_SB_H * W * 2); compose_statusbar_on(lu_wall, lu_wall); } }
        need |= run && !go; run = go; if (need || go) { need = 0; lu_pad_frame(p); present(); }
        if (p->n < p->nd) full = 0; else if (!full) full = now_ms();
        if (full && now_ms() - full > 90) {               /* (the last dot has been seen to fill) */
            full = 0; out[p->n] = 0; res = !lock || lk_pin_check(out); if (res) break;
            p->n = 0; snprintf(p->sub, sizeof p->sub, "%s", tr("Código incorrecto")); p->shake.v = 1500; need = 1; last = 0; continue;
        }
        const int was = cur_down, r = read_pkt(&k, go || full ? 0 : 250); if (!go) last = 0;
        if (lock && offs != lk_offs) break;
        if (lock && !lk_needs_pin()) { res = 1; break; }  /* removed with the file on the card */
        if (!lock && sp_gone) break;
        if (!lock && runs != lk_runs) { res = -1; break; }
        if (!r) continue;
        if (!k.down) { hot = -1; continue; }
        if (was || full) continue;                        /* only where it comes down */
        for (int i = 0; i < 12; i++) {
            int x, y; lu_key(i, &x, &y); if (i == 9 || abs(k.x - x) > 42 || abs(k.y - y) > 35) continue;
            hot = i; if (i == 11) { if (!p->n) need = 2; else p->n--; } else if (!wait && p->n < p->nd) { out[p->n++] = (char)(i == 10 ? '0' : '1' + i); p->sub[0] = 0; }
        }
        if (need == 2) break;
    }
    if (!res) memset(out, 0, (size_t)p->nd);              /* (-1: they are all still there afterwards) */
    drain_until_up(); return res;
}
static int lk_ui_pin(uint16_t *bg, const char *title, const char *sub, int ndig, char *out)
{
    struct lu_pad p; int r = 0, n = 0; const int had = lu_img != 0; hb_block++;
    do {                                                  /* (-1: the lock screen has run on top: everything again, with the digits that were there) */
        const int mem = lu_buffers(); struct spr s = spr_make(0, 1, .34f, 1); double t = 0;
        if (mem) { memcpy(lu_img, bg, HM_FRAME_BYTES); glass_blur(bg, lu_blur, 200, 256, 0, H); }
        lu_pad_init(&p, title, sub, ndig, mem, mem ? lu_blur : bg, bg, 200, 256);
        p.n = n; for (int i = 0; i < n; i++) p.dot[i].x = p.dot[i].to = 1;
        while (r >= 0 && mem && spr_tick(&s, mo_dt(&t), .006f)) { lu_pad_mix(&p, s.x); win_present(); }
        r = lu_pad_run(&p, out, 0, lk_offs); n = p.n; if (r < 0 || sp_gone || !mem) continue;
        s = spr_make(1, 0, .30f, 1); t = 0; while (spr_tick(&s, mo_dt(&t), .006f)) { lu_pad_mix(&p, s.x); win_present(); }
    } while (r < 0);
    hb_block--; memcpy(fr0, bg, HM_FRAME_BYTES); if (!sp_gone) present();
    if (!had) lu_free();
    return r;
}
/* the right code: the pad goes into the dark behind it, and what is below lands out of that */
static void lu_open_pad(const struct lu_pad *p)
{
    struct spr s = spr_make(0, 1, .46f, 1), z = spr_make(1 + LU_ZOOM, 1, .52f, 1); double t = 0; int go; const int offs = lk_offs;
    if (p->mem) { memcpy(lu_img, lu_wall, HM_FRAME_BYTES); lu_pad_live(lu_img, p, 0); }
    do {
        float dt = mo_dt(&t); go = spr_tick(&s, dt, .01f); go |= spr_tick(&z, dt, .0012f); if (go && s.x > .87f && lu_enough()) go = 0;
        const int a = (int)(32 * s.x / .42f), b = (int)(32 * (s.x - .26f) / .60f), up = (int)(70 * s.x);      /* the pad is gone by so much; what is below has come by so much */
        if (b >= 32 || !p->mem) lu_below(z.x, 0, 0);
        else {
            if (b > 0) lu_below(z.x, 0, 0);
            for (int y = 0; y < H; y++) {
                uint16_t *o = fr0 + y * W; const uint16_t *back = lu_blur + y * W; const int v = y < HM_SB_H ? y : y + up;
                if (y < HM_SB_H) { if (b > 0) mix_row(o, lu_img + y * W, o, W, b); else memcpy(o, lu_img + y * W, W * 2); continue; }      /* (the bar is in both) */
                if (b > 0) mix_row(o, back, o, W, b);
                if (a < 32) mix_row(o, lu_img + (v > H - 1 ? H - 1 : v) * W, b > 0 ? o : back, W, a);
                else if (b <= 0) memcpy(o, back, W * 2);
            }
        }
        win_present(); if (offs != lk_offs) return;
    } while (go);
    memcpy(fr0, lk_under, HM_FRAME_BYTES); win_present();
}
/* the pad for the code that opens it, from where the finger left it (u, v per second). 1: right, and it is still on the screen */
static int lu_ask(struct lu_pad *p, float u, float v, int offs)
{
    char code[LK_PIN_MAX + 1]; struct spr s = spr_make(u, 1, .36f, 1); double t = 0; s.v = v;
    if (!lu_padded || !p->mem) { const int mem = lu_buffers(); lu_pad_init(p, tr("Introduce el código"), 0, lk_pin_len(), mem, mem ? lu_blur : wall, lu_wall, 256, 300); }
    while (p->mem && spr_tick(&s, mo_dt(&t), .006f)) { lu_pad_mix(p, s.x); present(); if (offs != lk_offs) return 0; }
    int ok = lu_pad_run(p, code, 1, offs); memset(code, 0, sizeof code); if (ok) return 1;
    if (offs == lk_offs && p->mem) { s = spr_make(1, 0, .32f, 1); t = 0; while (spr_tick(&s, mo_dt(&t), .006f)) { lu_pad_mix(p, s.x); present(); if (offs != lk_offs) break; } }
    return 0;
}

/* ------------------------------------------------------------------ the editor
 * The lock screen at its real size with the clock in a box. The finger moves it (sideways it goes to the left, to the
 * middle or to the right) and the corner of the box stretches it. The rest is in a panel of glass at the bottom that goes
 * down to its tabs while the clock is moved, or with a tap outside. Nothing is kept until "Listo". */
#define LE_X 8
#define LE_W (W - 2 * LE_X)
#define LE_H 178
#define LE_Y (H - LE_H - 8)
#define LE_LOW (LE_H - 50)                                /* px it goes down: its tabs stay */
#define LE_OUT (LE_H + 30)
#define LE_IN 22                                          /* what it has inside, from both sides of the screen */
#define LE_CW (W - 2 * LE_IN)
#define LE_TOP 12                                         /* the two buttons */
#define LE_BH 36
#define LE_MINB 76                                        /* the date stays under them */
#define LE_MAXH 260
#define LE_TILE 58
#define LE_STEP (LE_TILE + 8)
#define LE_TW 56
#define LE_TH (LE_TW * H / W)
#define LE_DEFY 78
enum { LEZ_NO, LEZ_CANCEL, LEZ_OK, LEZ_GRIP, LEZ_CLOCK, LEZ_TABS, LEZ_STYLE, LEZ_WEIGHT, LEZ_COLOR, LEZ_GLASS, LEZ_WALL, LEZ_DATE, LEZ_NP, LEZ_SIDE, LEZ_PANEL, LEZ_OUT };
enum { LED_CLOCK = 1, LED_PANE = 2, LED_ALL = 4, LED_FRAME = 8 };
static const char *const LE_TAB[4] = { "Reloj", "Color", "Fondo", "Más" };
static struct {
    int on, locked, tab, hot, hoti, guide, dirty, kept, foot, nobar;      /* hot: what the finger is on. kept: 1 the picture of before is aside, 2 there was none. foot: lu_ft has the hint, which goes. nobar: the bar's icons are gone already (after the code pad) */
    struct spr pan, box, y, h, al, seg, mat, side, sw[2], sink;      /* pan: px the panel is down; box: the outline and the buttons; y, h, al: the clock as it is on the screen; sink: how much smaller the picture is */
    struct fling st;                                      /* the row of styles */
    uint16_t *pane, *th[3]; char cust[sizeof LK.wall];    /* the panel, painted (rows LE_Y to H); small wallpapers; the picture LK_RAW was made from */
    struct lu_geo g; int y0, y1, wc, wo, tx[5];           /* rows the clock takes in lu_img; widths of the buttons; edges of the tabs */
} le;
static void lu_small(uint16_t *d, int pitch, const uint16_t *s, int w, int h)      /* the full-screen picture s as w x h: the mean of the pixels that fall in each one */
{
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        int x0 = i * W / w, x1 = (i + 1) * W / w, y0 = j * H / h, y1 = (j + 1) * H / h; unsigned r = 0, g = 0, b = 0, n = 0;
        for (int v = y0; v < y1; v++) for (int u = x0; u < x1; u++, n++) { uint16_t q = s[v * W + u]; r += q >> 11; g += (q >> 5) & 63; b += q & 31; }
        if (n) d[j * pitch + i] = (uint16_t)((r + n / 2) / n << 11 | (g + n / 2) / n << 5 | (b + n / 2) / n);
    }
}
static void lu_ring(uint16_t *d, int cx, int cy, float r, float t, int qx, int qy, uint16_t col, int a)      /* a quarter of a ring, towards (qx, qy) */
{
    const int n = (int)(r + t + 2);
    for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) {
        float q = t / 2 + .5f - fabsf(sqrtf((i + .5f) * (i + .5f) + (j + .5f) * (j + .5f)) - r); if (q <= 0) continue; if (q > 1) q = 1;
        const int x = qx > 0 ? cx + i : cx - 1 - i, y = qy > 0 ? cy + j : cy - 1 - j; if (x < 0 || x >= W || y < 0 || y >= H) continue;
        d[y * W + x] = mix565(col, d[y * W + x], (unsigned)(q * a));
    }
}
static void lu_frame(uint16_t *d, int x0, int y0, int x1, int y1, int r, int t, uint16_t col, int a)       /* the outline of a rounded box, t px thick, inside it */
{
    const float m = r - t / 2.f; if (a <= 0) return;
    lu_ring(d, x0 + r, y0 + r, m, (float)t, -1, -1, col, a); lu_ring(d, x1 - r, y0 + r, m, (float)t, 1, -1, col, a); lu_ring(d, x0 + r, y1 - r, m, (float)t, -1, 1, col, a); lu_ring(d, x1 - r, y1 - r, m, (float)t, 1, 1, col, a);
    if (x1 - x0 > 2 * r) { fill_rrect(d, x0 + r, y0, x1 - x0 - 2 * r, t, 0, col, a); fill_rrect(d, x0 + r, y1 - t, x1 - x0 - 2 * r, t, 0, col, a); }
    if (y1 - y0 > 2 * r) { fill_rrect(d, x0, y0 + r, t, y1 - y0 - 2 * r, 0, col, a); fill_rrect(d, x1 - t, y0 + r, t, y1 - y0 - 2 * r, 0, col, a); }
}
/* a segmented control: n labels (0: the three alignments), px: their edges, at: where the light is */
static void le_seg(uint16_t *d, int y, int h, const char *const *t, int n, const int *px, float at)
{
    int i = at < 0 ? 0 : (int)at; if (i > n - 2) i = n - 2; const float f = at - i, a = px[i] + (px[i + 1] - px[i]) * f, b = px[i + 1] + (px[i + 2] - px[i + 1]) * f;
    fill_rrect(d, px[0], y, px[n] - px[0], h, h / 2.f, 0, 84); fill_rrect(d, (int)a + 2, y + 2, (int)(b - a) - 4, h - 4, (h - 4) / 2.f, 0xFFFF, 74);
    for (int k = 0; k < n; k++) {
        const int m = (px[k] + px[k + 1]) / 2; static const uint8_t ln[3] = { 18, 11, 15 };
        if (t) { const char *s = wgt(t[k]); const int z = text_fit(s, 14, px[k + 1] - px[k] - 10), w = tw_n(s, z, -1); draw_text(d, m - w / 2, y + h / 2 + 5, s, z, 0xFFFF, px[k + 1] - px[k] - 6, 0, H); }
        else for (int j = 0; j < 3; j++) fill_rrect(d, k == 0 ? m - 9 : k == 2 ? m + 9 - ln[j] : m - ln[j] / 2, y + h / 2 - 7 + j * 6, ln[j], 2, 1, 0xFFFF, 240);
    }
}
static void le_edges(int *px, int n, int w) { for (int i = 0; i <= n; i++) px[i] = (W - w) / 2 + w * i / n; }
#define LE_C (LE_Y + 54)                                  /* the content of the panel starts here */
static void le_pane(void)
{
    const struct glass g = { 3, 2, 170, 12, 16, lu_tk(lu_lumz(lu_blur, LE_X, LE_Y, LE_X + LE_W, H - 8), 72, 41, 14), 0x2945 }; uint16_t *d = le.pane - LE_Y * W; int px[4];      /* (painted with the rows of the screen) */
    memcpy(le.pane, lu_blur + LE_Y * W, (size_t)(H - LE_Y) * W * 2); glass_pane(d, lu_blur, LE_X, LE_Y, LE_W, LE_H, 34, &g, 255, LE_Y, H);
    le_seg(d, LE_Y + 10, 32, LE_TAB, 4, le.tx, le.seg.x);
    if (le.tab == 0) {
        const int pos = fl_px(&le.st), sx = LE_IN, sw = LE_CW;
        for (int i = 0; i < CK_N; i++) {
            const int x = LE_IN + i * LE_STEP - pos, on = LK.font == i; struct ck_lay l; struct ck_ink k = { .col = 0xFFFF, .alpha = 255 }; if (x >= W - LE_X || x + LE_TILE <= LE_X) continue;
            fill_rrect(d, x, LE_C - 2, LE_TILE, LE_TILE, 16, 0xFFFF, on ? 52 : 26); if (on) lu_frame(d, x, LE_C - 2, x + LE_TILE, LE_C - 2 + LE_TILE, 16, 2, 0xFFFF, 255);
            ck_layout(&l, "29", i, 33, LK.weight, 46, 0, LE_C - 2 + 12.5f, .40f); ck_shift(&l, x + (LE_TILE - l.tw) / 2, 0); ck_draw(d, &l, &k);
        }
        for (int i = 0; i < sw; i++) {                    /* how thick: a track that gets thicker */
            const float hh = 1.4f + 5.2f * i / sw, cy = LE_C + 89.f, a = cy - hh, b = cy + hh; const int on = i * 100 < LK.weight * sw;
            for (int y = (int)a; y < b; y++) { float c = (b < y + 1 ? b : y + 1) - (a > y ? a : y); if (c > 0) d[y * W + sx + i] = mix565(0xFFFF, d[y * W + sx + i], (unsigned)(c * (on ? 235 : 78))); }
        }
        const float kx = sx + 11 + (sw - 22) * LK.weight / 100.f; fill_circle(d, kx, LE_C + 90.5f, 13.5f, 0, 60); fill_circle(d, kx, LE_C + 89, 13, 0xFFFF, 255);
    } else if (le.tab == 1) {
        static const char *const mt[2] = { "Cristal", "Sólido" };
        for (int i = 0; i < 16; i++) {
            const int x = W / 2 + (2 * (i % 8) - 7) * 35 / 2, y = LE_C + 13 + 37 * (i / 8); fill_circle(d, (float)x, (float)y, 13, LU_COL[i], 255);
            if (i == 1) lu_frame(d, x - 13, y - 13, x + 13, y + 13, 13, 1, 0xFFFF, 90);
            if (!i) for (int v = -13; v < 13; v++) { float q = sqrtf(169.f - (v + .5f) * (v + .5f)); for (int u = 0; u < q; u++) d[(y + v) * W + x + u] = LU_INK; }
            if (LK.color == i) lu_frame(d, x - 17, y - 17, x + 17, y + 17, 17, 2, 0xFFFF, 255);
        }
        le_edges(px, 2, 200); le_seg(d, LE_C + 80, 32, mt, 2, px, le.mat.x);
    } else if (le.tab == 2) {
        static const char *const nm[3] = { "Inicio", "Aurora", "Foto" }; const int sel = !strcmp(LK.wall, "-") ? 0 : !strcmp(LK.wall, "aurora") ? 1 : 2, n = le.locked && !le.cust[0] ? 2 : 3;
        for (int i = 0; i < n; i++) {
            const int cx = W / 2 + (2 * i - n + 1) * 47, x = cx - LE_TW / 2, y = LE_C - 3; const char *s = tr(nm[i]); int z = 13, w; while ((w = tw_n(s, z, -1)) > 94 && z > 10) z--;
            if (le.th[i] && (i < 2 || le.cust[0])) { layer_pitch = LE_TW; layer_blit(d, le.th[i], 0, 0, LE_TW, LE_TH, 12, (float)cx, y + LE_TH / 2.f, 1, 1, 255, 0, LE_Y, H); layer_pitch = W; }
            else fill_rrect(d, x, y, LE_TW, LE_TH, 12, 0xFFFF, 30);
            if (i == 2 && !le.locked) { fill_circle(d, (float)cx, y + LE_TH / 2.f, 13, 0, 110); fill_rrect(d, cx - 7, y + LE_TH / 2 - 1, 14, 2, 1, 0xFFFF, 255); fill_rrect(d, cx - 1, y + LE_TH / 2 - 7, 2, 14, 1, 0xFFFF, 255); }
            if (sel == i) lu_frame(d, x - 4, y - 4, x + LE_TW + 4, y + LE_TH + 4, 16, 2, 0xFFFF, 255);
            draw_text(d, cx - (w > 94 ? 94 : w) / 2, LE_C + LE_TH + 17, s, z, sel == i ? 0xFFFF : CARD_SUB, 94, 0, H);
        }
    } else {
        draw_text(d, LE_IN + 4, LE_C + 17, tr("Fecha"), 16, 0xFFFF, LE_CW - 70, 0, H); sp_switch(d, W - LE_IN - 53, LE_C - 4, le.sw[0].x, 0);
        draw_text(d, LE_IN + 4, LE_C + 56, tr("Mostrar lo que suena"), 16, 0xFFFF, LE_CW - 70, 0, H); sp_switch(d, W - LE_IN - 53, LE_C + 35, le.sw[1].x, 0);
        le_edges(px, 3, 200); le_seg(d, LE_C + 78, 32, 0, 3, px, le.side.x);
    }
}
static void le_clock(void)                                /* the clock in lu_img again, where it is now */
{
    struct lu_geo g; lu_geom(&g, le.y.x, le.h.x, le.al.x, H - 4); int a = g.y0 < le.y0 ? g.y0 : le.y0, b = g.y1 > le.y1 ? g.y1 : le.y1;
    const int card = lu_np && b > LU_CY - 26; if (card) { if (a > LU_CY - 26) a = LU_CY - 26; b = H; }
    if (a < 0) a = 0; if (b > H) b = H; lu_min = (int)(time(0) / 60);
    memcpy(lu_img + a * W, lu_wall + a * W, (size_t)(b - a) * W * 2); lu_light(lu_blur, le.y.x, le.h.x); lu_clock(lu_img, &g, lu_blur); if (card) lu_card(lu_img, 1);
    le.g = g; le.y0 = g.y0; le.y1 = g.y1;
}
static void le_rect(int *x0, int *y0, int *x1, int *y1)   /* the box around the date and the clock */
{
    const struct lu_geo *g = &le.g; float a = g->x, b = g->x + g->c.tw; if (LK.date) { if (g->dx < a) a = (float)g->dx; if (g->dx + g->dw > b) b = (float)(g->dx + g->dw); }
    *x0 = (int)a - 13; *x1 = (int)b + 13; if (*x0 < 4) *x0 = 4; if (*x1 > W - 4) *x1 = W - 4;
    *y0 = LK.date ? g->base - 26 : (int)g->c.y[0] - 12; *y1 = (int)(g->c.y[0] + g->h) + 13;
}
static void le_btn(uint16_t *d, int x, int y, int w, const char *s, int blue, int lit)
{
    const struct glass g[2] = { { 8, 5, 215, 8, 10, lu_tk(lu_lumz(lu_blur, x, y, x + w, y + LE_BH), 84, 41, 8), 0x2945 }, { 2, 0, 200, 8, 10, 25, LU_C(10, 132, 255) } };
    glass_shadow(d, x, y, w, LE_BH, LE_BH / 2.f, 14, 6, 0, H); glass_pane(d, lu_blur, x, y, w, LE_BH, LE_BH / 2.f, &g[blue], 255, 0, H); if (lit) card_lit(d, x, y, w, LE_BH, 0, H);
    draw_text(d, x + (w - tw_n(s, 16, -1)) / 2, y + 24, s, 16, 0xFFFF, 0, 0, H);
}
static void le_frame(void)
{
    const float u = le.box.x, z = 1 - le.sink.x; const int by = LE_TOP - (int)((LE_BH + 24) * (1 - u)), py = (int)floorf(le.pan.x + .5f); int x0, y0, x1, y1;
    if (u > .98f) le.nobar = 0;
    const int bar = !le.locked || le.nobar || u > .98f || !pgv_load() ? 0 : u > 0 ? (int)(32 * (1 - u) + .5f) : 32, foot = le.foot && bar && lu_ft, m = z < 1 ? (int)ceilf(H / 2.f * (1 - z)) : 0;
    if (foot) lu_foot_in(bar);
    if (z < .9994f) { memset(fr0, 0, HM_FRAME_BYTES); layer_blit(fr0, lu_img, 0, 0, W, H, LU_R, W / 2.f, H / 2.f, z, z, 255, 0, 0, H); } else memcpy(fr0, lu_img, HM_FRAME_BYTES);
    if (foot) lu_foot_out(); if (!bar) le.foot = 0;
    if (bar) {                                            /* the lock screen's bar goes while the buttons come, and back */
        if (!lu_sbd) for (int y = 0; y < HM_SB_H; y++) dim_buf(fr0 + y * W, fr0 + y * W, W, 32 - (32 - lu_sbk(y)) * bar / 32);
        lu_icons(fr0, 0, m < HM_SB_H ? m : HM_SB_H, bar, 0, 0); lu_icons(fr0, m, HM_SB_H, bar, 0, lu_sbd);
    }
    if (le.guide) fill_rrect(fr0, W / 2, 50, 1, H - 100, 0, LU_C(255, 204, 0), 210);
    if (u > .02f) {
        const int a = (int)(255 * (u > 1 ? 1 : u)); const uint16_t c = lu_dark ? LU_INK : 0xFFFF; le_rect(&x0, &y0, &x1, &y1); lu_frame(fr0, x0, y0, x1, y1, 22, 2, c, a * 190 / 255);
        lu_ring(fr0, x1 - 22, y1 - 22, 21, le.hot == LEZ_GRIP ? 8 : 6, 1, 1, c, a);      /* the corner that stretches it */
        fill_circle(fr0, x1 - 22, y1 - 1, le.hot == LEZ_GRIP ? 4 : 3, c, a); fill_circle(fr0, x1 - 1, y1 - 22, le.hot == LEZ_GRIP ? 4 : 3, c, a);
        le_btn(fr0, 12, by, le.wc, tr("Cancelar"), 0, le.hot == LEZ_CANCEL); le_btn(fr0, W - 12 - le.wo, by, le.wo, tr("Listo"), 1, le.hot == LEZ_OK);
    }
    if (py < LE_H + 8) { glass_shadow(fr0, LE_X, LE_Y + py, LE_W, LE_H, 34, 24, 10, 0, H); layer_blit(fr0, le.pane, LE_X, 0, LE_W, LE_H, 34, W / 2.f, LE_Y + LE_H / 2.f + py, 1, 1, 255, 0, 0, H); }
}
static float le_maxb(void) { return (float)(lu_lim() - LU_GAP) - le.h.to; }       /* the lowest the date can be, */
static float le_maxh(void) { float m = lu_lim() - LU_GAP - le.y.to; return m > LE_MAXH ? LE_MAXH : m; }      /* and the tallest the clock */
static int le_zone(int x, int y, int *i)
{
    int x0, y0, x1, y1; *i = 0;
    if (y < LE_TOP + LE_BH + 8) { if (x < 12 + le.wc + 8) return LEZ_CANCEL; if (x >= W - 12 - le.wo - 8) return LEZ_OK; }
    const int py = (int)le.pan.x;
    if (y >= LE_Y + py - 2) {
        const int c = y - py - LE_C;
        if (c < -8) { while (*i < 3 && x >= le.tx[*i + 1]) ++*i; return LEZ_TABS; }
        if (py > 20) return LEZ_PANEL;
        switch (le.tab) {
        case 0: if (c < LE_TILE + 6) return LEZ_STYLE; return LEZ_WEIGHT;
        case 1: if (c >= 74) { *i = x >= W / 2; return abs(x - W / 2) < 108 ? LEZ_GLASS : LEZ_PANEL; }
                *i = (x - (W / 2 - 140)) / 35; if (*i < 0 || *i > 7 || x < W / 2 - 140) return LEZ_PANEL; *i += 8 * (c >= 32); return LEZ_COLOR;
        case 2: { const int n = le.locked && !le.cust[0] ? 2 : 3; *i = (x - (W / 2 - 47 * n)) / 94; return x < W / 2 - 47 * n || *i >= n ? LEZ_PANEL : LEZ_WALL; }
        default: if (c < 30) return LEZ_DATE; if (c < 71) return LEZ_NP; *i = (x - (W / 2 - 100)) * 3 / 200; return x < W / 2 - 100 || *i > 2 ? LEZ_PANEL : LEZ_SIDE;
        }
    }
    le_rect(&x0, &y0, &x1, &y1);
    if (x > x1 - 40 && x < x1 + 24 && y > y1 - 40 && y < y1 + 26) return LEZ_GRIP;
    return x >= x0 && x < x1 && y >= y0 && y < y1 ? LEZ_CLOCK : LEZ_OUT;
}
static void le_thumb(int i, const char *w)                /* (lu_img is used for it) */
{
    char s[sizeof LK.wall]; if (!le.th[i] && !(le.th[i] = malloc(LE_TW * LE_TH * 2))) return;
    memcpy(s, LK.wall, sizeof s); snprintf(LK.wall, sizeof LK.wall, "%s", w); lk_wall_load(lu_img); memcpy(LK.wall, s, sizeof s); lu_small(le.th[i], LE_TW, lu_img, LE_TW, LE_TH);
}
static void le_thumbs(void)
{
    if (strcmp(LK.wall, "-") && strcmp(LK.wall, "aurora")) memcpy(le.cust, LK.wall, sizeof le.cust);
    le_thumb(0, "-"); le_thumb(1, "aurora"); if (le.cust[0]) le_thumb(2, le.cust);
}
static void le_all(void)                                  /* everything again */
{
    lu_scene(lu_img, 1, le.y.x, le.h.x, le.al.x); lu_geom(&le.g, le.y.x, le.h.x, le.al.x, H - 4); le.y0 = le.g.y0; le.y1 = le.g.y1; le_pane();
}
static float le_band(float v, float lo, float hi, float dim) { if (hi < lo) hi = lo; return v < lo ? lo + rb_give(v - lo, dim) : v > hi ? hi + rb_give(v - hi, dim) : v; }
static void le_go(struct spr *s, float to, float resp, float damp) { s->to = to; spr_kind(s, resp, damp); }
/* the finger has moved to (x, y) from (sx, sy), where the clock was at y0, h0, a0 */
static void le_drag(int x, int y, int sx, int sy, float y0, float h0, float a0)
{
    const float f = le.g.free < 40 ? 40 : le.g.free;
    switch (le.hot) {
    case LEZ_GRIP: le.h.x = le.h.to = le_band(h0 + y - sy, 60, le_maxh(), 110); le.h.v = 0; le.dirty |= LED_CLOCK; break;
    case LEZ_CLOCK: {
        float b = y0 + y - sy, a = (a0 - 1) * f / 2 + x - sx; if (fabsf(b - LE_DEFY) < 5) b = LE_DEFY; if (fabsf(a) < 6) a = 0; le.guide = a == 0;
        le.y.x = le_band(b, LE_MINB, le_maxb(), 110); le.y.to = le.y.x; le.y.v = 0; le.al.x = le.al.to = 1 + le_band(a, -f / 2, f / 2, 34) * 2 / f; le.al.v = 0; le.dirty |= LED_CLOCK; break; }
    case LEZ_WEIGHT: { int w = (x - LE_IN - 11) * 100 / (LE_CW - 22); w = w < 0 ? 0 : w > 100 ? 100 : w; if (w != LK.weight) { LK.weight = w; le.dirty |= LED_CLOCK | LED_PANE; } break; }
    case LEZ_STYLE: fl_drag(&le.st, x); le.dirty |= LED_PANE; break;
    case LEZ_TABS: if (y - sy > 22) le_go(&le.pan, LE_LOW, .36f, .86f); else if (sy - y > 22) le_go(&le.pan, 0, .40f, .78f); break;
    }
}
static void le_pop(void) { le.h.x = le.h.to * .93f; le.h.v = 0; spr_kind(&le.h, .34f, .52f); le.dirty |= LED_CLOCK | LED_PANE; }      /* the clock in another shape: it lands */
static void le_pick(void)                                 /* the chooser of pictures (Settings): what it takes is saved at once, so the one of before goes aside */
{
    if (!le.kept) { unlink(LK_RAW ".old"); le.kept = link(LK_RAW, LK_RAW ".old") ? 2 : 1; }
    hb_block--; home_no++; lk_row_pick(); home_no--; hb_block++; have_under = 0; if (sp_gone || !lu_buffers()) return;
    lu_wall_ok = 0; le_thumbs(); le.dirty |= LED_ALL;
}
/* the finger has left; tap: it did not move */
static void le_lift(int x, int y, int tap, int low)
{
    const int i = le.hoti, z = le.hot; int k; le.guide = 0; if (!z) return;
    switch (z) {
    case LEZ_GRIP: { float m = le_maxh(), t = le.h.x < 60 ? 60 : le.h.x > m ? m : le.h.x; le_go(&le.h, t, .32f, .55f); if (!tap) LK.clock_h = (int)(t + .5f); break; }
    case LEZ_CLOCK: {
        if (tap) { le.tab = 0; le.seg.to = 0; le_go(&le.pan, 0, .40f, .78f); le.dirty |= LED_PANE; return; }
        float m = le_maxb(), t = le.y.x > m ? m : le.y.x; if (t < LE_MINB) t = LE_MINB; k = (int)floorf(le.al.x + .5f); k = k < 0 ? 0 : k > 2 ? 2 : k;
        le_go(&le.y, t, .32f, .62f); le_go(&le.al, (float)k, .36f, .70f); le.side.to = (float)k; LK.clock_y = (int)(t + .5f); LK.align = k; le.dirty |= LED_PANE; break; }
    case LEZ_TABS: if (tap) { if (i != le.tab) le.dirty |= LED_PANE; le.tab = i; le.seg.to = (float)i; le_go(&le.pan, 0, .40f, .78f); } return;
    case LEZ_STYLE: fl_lift(&le.st); k = x - LE_IN + fl_px(&le.st); if (tap && k >= 0 && k / LE_STEP < CK_N && k % LE_STEP < LE_TILE) { LK.font = k / LE_STEP; le_pop(); float p = (float)(LK.font * LE_STEP - (LE_CW - LE_TILE) / 2); fl_to(&le.st, p); } return;
    case LEZ_COLOR: if (tap) { LK.color = i; le_pop(); } return;
    case LEZ_GLASS: if (tap) { LK.glass = !i; le.mat.to = (float)i; le_pop(); } return;
    case LEZ_WALL:
        if (!tap) return;
        k = strcmp(LK.wall, "-") ? strcmp(LK.wall, "aurora") ? 2 : 1 : 0;
        if (i == 2 && (k == 2 || !le.cust[0])) { if (!le.locked) le_pick(); return; }
        if (i != k) { snprintf(LK.wall, sizeof LK.wall, "%s", i == 0 ? "-" : i == 1 ? "aurora" : le.cust); lu_wall_ok = 0; le.dirty |= LED_ALL; }
        return;
    case LEZ_DATE: if (tap) { LK.date = !LK.date; le.sw[0].to = (float)LK.date; le.dirty |= LED_CLOCK | LED_PANE; } return;
    case LEZ_NP: if (tap) { LK.np = !LK.np; le.sw[1].to = (float)LK.np; lu_np_read(); le.dirty |= LED_ALL; } return;
    case LEZ_SIDE: if (tap) { LK.align = i; le.side.to = (float)i; le_go(&le.al, (float)i, .40f, .72f); le.dirty |= LED_PANE; } return;
    case LEZ_OUT: if (tap) { if (le.pan.to > 1) le_go(&le.pan, 0, .40f, .78f); else le_go(&le.pan, LE_LOW, .36f, .86f); } return;
    default: return;
    }
    (void)y;
    /* the clock has been moved: the panel comes back if it does not cover it */
    if (!low && le.y.to + LU_GAP + le.h.to + 14 < LE_Y) le_go(&le.pan, 0, .42f, .80f);
}
static int le_tick(float dt)                              /* everything that moves; 1 = there is a frame to draw */
{
    int go = spr_tick(&le.pan, dt, .4f) | spr_tick(&le.box, dt, .006f) | spr_tick(&le.sink, dt, .0004f), c = spr_tick(&le.y, dt, .2f) | spr_tick(&le.h, dt, .2f) | spr_tick(&le.al, dt, .004f);
    int p = spr_tick(&le.seg, dt, .008f) | spr_tick(&le.mat, dt, .008f) | spr_tick(&le.side, dt, .008f) | spr_tick(&le.sw[0], dt, .008f) | spr_tick(&le.sw[1], dt, .008f); if (le.tab == 0 && fl_step(&le.st)) p = 1;
    if (le.dirty & LED_ALL) le_all(); else { if (c || le.dirty & LED_CLOCK) le_clock(); if (p || le.dirty & LED_PANE) le_pane(); }
    go |= c | p | le.dirty; le.dirty = 0; return go != 0;
}
static void le_zoom(const uint16_t *page, int in)         /* between the preview of the page (lk_hero) and the full size */
{
    struct spr s = in ? spr_make(0, 1, .38f, .90f) : spr_make(1, 0, .36f, .92f); double t = 0; int go; const float hy = lk_hero_y + LK_PH / 2.f, hk = (float)LK_PW / W;
    do {
        go = spr_tick(&s, mo_dt(&t), .006f); const float u = s.x, k = hk + (1 - hk) * u, q = u < 0 ? 0 : u > 1 ? 1 : u;
        dim_buf(fr0, page, W * H, 32 - (int)(20 * q)); layer_blit(fr0, lu_img, 0, 0, W, H, q > .98f ? 0 : 40, W / 2.f, hy + (H / 2.f - hy) * u, k, k, 255, 0, 0, H); win_present();
    } while (go);
}
/* sq: how much the lock screen has sunk under the finger. 1 = something has been kept */
static int lu_edit(int locked, float sq)
{
    const struct lk_conf old = LK; struct pkt p; const int offs = lk_offs, had = lu_img != 0; int runs = lk_runs, res = -1, sx = 0, sy = 0, moved = 0, low = 0, gone = 0; double last = 0; float y0 = 0, h0 = 0, a0 = 0; uint16_t *page = 0;
    if (le.on) return 0;
    if (!lu_buffers() || (!le.pane && !(le.pane = lazy_alloc((void **)&le.pane, (size_t)(H - LE_Y) * W * 2, 0)))) { toast(tr("No disponible ahora")); return 0; }
    { uint16_t *pn = le.pane; memset(&le, 0, sizeof le); le.pane = pn; } le.on = lu_bare = 1; le.locked = locked; le.nobar = locked && sq <= 0;
    le.sink = spr_make(sq, 0, .34f, .72f); if ((le.foot = sq > 0 && lu_ft)) memcpy(lu_ft, lu_img + (H - LU_R) * W, LU_FTB);
    if (!locked && (page = malloc(HM_FRAME_BYTES))) memcpy(page, fr0, HM_FRAME_BYTES);
    if (!locked) lu_wall_ok = 0; le_thumbs(); lu_np_read(); lu_light(lu_blur, 0, 0);
    lu_geom(&le.g, (float)LK.clock_y, (float)LK.clock_h, (float)LK.align, lu_lim()); float b0 = le.g.base < LE_MINB ? LE_MINB : (float)le.g.base;
    le.y = spr_make(b0, b0, .32f, .62f); le.h = spr_make(le.g.h, le.g.h, .32f, .55f); le.al = spr_make((float)LK.align, (float)LK.align, .36f, .7f);
    le.pan = spr_make(LE_OUT, 0, .46f, .80f); le.box = spr_make(0, 1, .40f, .82f); le.seg = spr_make(0, 0, .30f, .78f); le.mat = spr_make((float)!LK.glass, (float)!LK.glass, .30f, .78f); le.side = spr_make((float)LK.align, (float)LK.align, .30f, .78f);
    le.sw[0] = spr_make((float)LK.date, (float)LK.date, .28f, .80f); le.sw[1] = spr_make((float)LK.np, (float)LK.np, .28f, .80f);
    le.st.lo = 0; le.st.hi = CK_N * LE_STEP - 8 - LE_CW; le.st.dim = LE_CW; le.st.pos = (float)(LK.font * LE_STEP - (LE_CW - LE_TILE) / 2); if (le.st.pos > le.st.hi) le.st.pos = le.st.hi; if (le.st.pos < 0) le.st.pos = 0;
    { const char *a = tr("Cancelar"), *b = tr("Listo"); le.wc = tw_n(a, 16, -1) + 30; le.wo = tw_n(b, 16, -1) + 34; if (le.wo < 62) le.wo = 62; }
    { int w[4], s = 0; for (int i = 0; i < 4; i++) { const char *t = wgt(LE_TAB[i]); w[i] = tw_n(t, 14, -1); s += w[i]; } const int pad = LE_CW + 8 - s; le.tx[0] = LE_IN - 4; for (int i = 0, q = 0; i < 4; i++) { q += w[i]; le.tx[i + 1] = le.tx[0] + q + pad * (i + 1) / 4; } }
    le_all(); hb_block++; if (page) le_zoom(page, 1); else if (locked && sq <= 0) lu_fade(offs);
    int held = cur_down; if (!locked) { drain_until_up(); held = 0; }      /* (the finger that has opened it touches nothing here) */
    while (res < 0) {
        const int go = le_tick(mo_dt(&last)); if (go) { le_frame(); present(); } else last = 0;
        const int was = cur_down, r = read_pkt(&p, go ? 0 : 250);
        if (locked ? offs != lk_offs : sp_gone) { gone = 1; res = 0; break; }
        if (runs != lk_runs) { runs = lk_runs; if (!lu_buffers()) { gone = 1; res = 0; break; } lu_wall_ok = 0; lu_np_read(); if (moved || le.hot == LEZ_STYLE) le_lift(cur_x, cur_y, 0, low); le.hot = 0; le.dirty |= LED_ALL; continue; }      /* the lock screen has run on top: what the finger had moved stays there */
        if (!cur_down && !r && lu_min != (int)(time(0) / 60)) le.dirty |= LED_CLOCK;
        if (!r) continue;
        if (held) { held = cur_down; continue; }
        while (cur_down && was && read_pkt(&p, 0)) {}     /* the last place of the finger, not every one */
        const int x = cur_x, y = cur_y;
        if (cur_down && !was) {
            le.hot = le_zone(x, y, &le.hoti); sx = x; sy = y; moved = 0; low = le.pan.to > 1; le.dirty |= LED_FRAME;
            if (le.hot == LEZ_STYLE) fl_press(&le.st, x); else if (le.hot == LEZ_WEIGHT) le_drag(x, y, sx, sy, 0, 0, 0);
        } else if (cur_down) {
            if (!moved && (abs(x - sx) > 6 || abs(y - sy) > 6)) {
                moved = 1; y0 = le.y.x; h0 = le.h.x; a0 = le.al.x;
                if (le.hot == LEZ_CLOCK || le.hot == LEZ_GRIP) { sx = x; sy = y; le.y.to = le.y.x; le.h.to = le.h.x; le_go(&le.pan, LE_LOW, .34f, .9f); } else if (le.hot == LEZ_STYLE) fl_rebase(&le.st, x);
            }
            if (moved || le.hot == LEZ_WEIGHT) le_drag(x, y, sx, sy, y0, h0, a0);
        } else {
            int k; if ((le.hot == LEZ_CANCEL || le.hot == LEZ_OK) && le_zone(x, y, &k) == le.hot) res = le.hot == LEZ_OK;
            le_lift(x, y, !moved, low); le.hot = 0; le.dirty |= LED_FRAME;
        }
    }
    drain_until_up();
    if (!gone) { le_go(&le.pan, LE_OUT, .34f, 1); le_go(&le.box, 0, .30f, 1); last = 0; le.foot = le.nobar = 0; lu_sbd = lu_wall_ok && lu_lumz(lu_wall, 0, 2, W, HM_SB_H) >= 170; while (le_tick(mo_dt(&last))) { le_frame(); present(); } }
    if (res && memcmp(&old, &LK, sizeof LK) && !lk_save()) { toast(tr("No se pudo guardar")); res = 0; }      /* (as if it had been cancelled) */
    if (res) { if (le.kept == 1) unlink(LK_RAW ".old"); }      /* it stays */
    else {
        const int wall = strcmp(old.wall, LK.wall) || le.kept; if (le.kept == 1) rename(LK_RAW ".old", LK_RAW);
        LK = old; if (le.kept) lk_save();
        if (wall) lu_wall_ok = 0;                         /* (also when the panel went off: the lock screen that comes does not load it again otherwise) */
        if (!gone && (wall || !locked)) { lu_np_read(); lu_scene(lu_img, 1, (float)LK.clock_y, (float)LK.clock_h, (float)LK.align); }
    }
    if (page && !gone) le_zoom(page, 0);
    hb_block--;
    free(page); for (int i = 0; i < 3; i++) free(le.th[i]);
    memset(le.th, 0, sizeof le.th); free(le.pane); le.pane = 0; le.on = lu_bare = 0; if (!locked && !had) lu_free();
    return res;
}
static void lk_ui_edit(void) { lu_edit(0, 0); }

/* ------------------------------------------------------------------ the first page and the finger on it */
#define LU_HOLD 520                                       /* ms: the editor */
struct lu_vel { double t; int y; float v; };              /* how fast the finger goes up, px/s */
static void lu_vel_add(struct lu_vel *q, int y)
{
    const double t = now_ms(), d = t - q->t; if (d < 4) return;
    const float v = (float)((q->y - y) * 1000 / d); q->v = d > 120 ? v : q->v * .45f + v * .55f; q->t = t; q->y = y;
}
/* out of here, from where the finger left it: the code first if it has to be given. 1 or 2: unlocked, 0: not, -1: not, and paint again */
static int lu_leave(struct lu_pad *pad, float dy, float v, int offs, int mem, int home)
{
    if (lk_needs_pin()) {
        if (!lu_ask(pad, dy / LU_PUP, v / LU_PUP, offs)) return -1;
        if (home) lk_home_under(); else lk_fresh();
        lu_open_pad(pad);
    } else {
        if (home) lk_home_under();
        if (mem) lu_open(dy, v); else { memcpy(fr0, lk_under, HM_FRAME_BYTES); win_present(); }
    }
    return home ? 2 : 1;
}
static void lu_seek(struct pkt *p, int sx, int offs)      /* the finger has the bar */
{
    const int p0 = lu_np_px(); int px = p0, pos = lu_ni.position_ms, go = 1; struct spr k = spr_make(0, 1, .20f, 1); double last = 0;
    while (cur_down && offs == lk_offs) {
        go = spr_tick(&k, mo_dt(&last), .02f); px = p0 + cur_x - sx; px = px < 0 ? 0 : px > LU_BW ? LU_BW : px; pos = (int)((long long)px * lu_ni.duration_ms / LU_BW); lu_low(px, pos, k.x, 0, 0);
        if (read_pkt(p, go ? 0 : 250)) while (cur_down && read_pkt(p, 0)) {}
    }
    if (offs != lk_offs) return;
    if (!pc_seek_send(pos)) { lu_ni.position_ms = pos; lu_keep_pos = now_ms() + 1300; npx_kick(3000); }
    k.to = 0; last = 0; while (spr_tick(&k, mo_dt(&last), .02f)) lu_low(px, pos, k.x, 0, 0); lu_low(px, pos, 0, 0, 0);
}
static void lu_nudge(int offs) { lu_lift(0, 1); struct spr s = spr_make(0, 0, .40f, .50f); double t = 0; int go; s.v = 330; do { go = spr_tick(&s, mo_dt(&t), .5f); lu_lift(s.x, 1 + LU_ZOOM); win_present(); if (lu_break(offs)) { lu_at = s.x > 0 ? s.x : 0; return; } } while (go); }
/* the finger has come down at (p->x, p->y). 1: unlocked, 2: and to the home screen, 0: nothing has changed, -1: paint it again */
static int lu_touch(struct pkt *p, int offs, int mem)
{
    static struct lu_pad pad; const int sx = p->x, sy = p->y, zone = lu_zone(sx, sy); const double t0 = now_ms(); const float at = lu_at; int moved = at > 0; float sq = 0; double last = 0;
    lu_at = 0;
    if (sy < G_TOP && !moved) {                           /* down from the top: the Control Centre */
        while (cur_down && offs == lk_offs) {
            if (!read_pkt(p, 1000)) continue;
            while (cur_down && read_pkt(p, 0)) {}
            if (cur_down && cur_y - sy > 14) return lk_cc(sx, sy) ? lu_leave(&pad, 0, 0, offs, mem, 1) : -1;
        }
        return 0;
    }
    if (now_ms() - lk_fresh_ms > 3000) lk_fresh();        /* (what is below, while the finger has not moved yet) */
    struct lu_vel q = { now_ms(), sy, 0 }; struct spr k = spr_make(0, 1, .14f, 1); const int hot = zone >= 1 && zone <= 3 && mem ? zone : 0;
    while (cur_down && offs == lk_offs && !moved) {
        int go = 0; const double held = now_ms() - t0;
        if (hot && (go = spr_tick(&k, mo_dt(&last), .02f))) lu_low(lu_np_px(), lu_ni.position_ms, 0, hot, k.x);
        if (!zone && mem && held > 200) {                 /* a long press: it sinks, and the editor opens */
            float u = (float)((held - 200) / (LU_HOLD - 200)); if (u > 1) u = 1; sq = .045f * u * u * (3 - 2 * u); go = 1;
            memset(fr0, 0, HM_FRAME_BYTES); lu_sized(1 - sq, LU_R, 32); win_present();
            if (held > LU_HOLD) {
                if (lk_needs_pin()) { if (!lu_ask(&pad, 0, 0, offs)) return -1; lu_wall_ok = 0; sq = 0; }
                lu_edit(1, sq); return -1;
            }
        }
        if (!read_pkt(p, go ? 0 : 20)) continue;
        while (cur_down && read_pkt(p, 0)) {}
        lu_vel_add(&q, cur_y); moved = abs(cur_x - sx) > 9 || abs(cur_y - sy) > 9;
    }
    if (offs != lk_offs) return -1;
    if (hot && (!cur_down || moved)) {                    /* the control goes out, and it is sent */
        if (!moved && lu_zone(cur_x, cur_y) == hot) { lu_send(hot); if (k.x < .6f) k.x = .6f; }
        k = spr_make(k.x, 0, .26f, 1); last = 0; while (!cur_down && spr_tick(&k, mo_dt(&last), .02f)) lu_low(lu_np_px(), lu_ni.position_ms, 0, hot, k.x);
        lu_low(lu_np_px(), lu_ni.position_ms, 0, 0, 0); if (!moved) return 0;
    }
    if (!cur_down && !moved) {
        if (sq > 0) { struct spr s = spr_make(sq, 0, .30f, .6f); double t = 0; while (spr_tick(&s, mo_dt(&t), .001f)) { memset(fr0, 0, HM_FRAME_BYTES); lu_sized(1 - s.x, LU_R, 32); win_present(); } memcpy(fr0, lu_img, HM_FRAME_BYTES); win_present(); return 0; }
        if (zone >= 1 && zone <= 3) { lu_send(zone); return -1; }
        if (zone == 5) { lk_want.kind = 1; lk_want.start = 0; strcpy(lk_want.id, "nowplaying"); int r = lu_leave(&pad, 0, 0, offs, mem, 1); if (r < 1) lk_want.kind = 0; return r; }
        if (!zone && mem) lu_nudge(offs);
        return 0;
    }
    if (zone == 4 && mem && at <= 0 && abs(cur_x - sx) > abs(cur_y - sy)) { lu_seek(p, sx, offs); return 0; }
    /* the swipe */
    const int pin = lk_needs_pin(); float dy = at;
    if (pin && mem && !(at > 0 && lu_padded)) lu_pad_init(&pad, tr("Introduce el código"), 0, lk_pin_len(), 1, lu_blur, lu_wall, 256, 300);
    while (cur_down && offs == lk_offs) {
        dy = at + sy - cur_y; if (dy < 0) dy = 0;
        if (mem) { if (pin) lu_pad_mix(&pad, dy / LU_PUP); else lu_lift(dy, 1 + LU_ZOOM * (1 - dy / H)); win_present(); }
        if (!read_pkt(p, 250)) continue;
        while (cur_down && read_pkt(p, 0)) {}
        lu_vel_add(&q, cur_y);
    }
    if (offs != lk_offs) return -1;
    dy = at + sy - cur_y; if (dy < 0) dy = 0; const float v = now_ms() - q.t < 70 ? q.v : 0;
    if (v > -250 && (dy > 90 || (dy > 26 && v > 330))) return lu_leave(&pad, dy, v, offs, mem, 0);
    if (!mem) return 0;
    if (!pin) { lu_back(dy, v, offs); return 0; }
    struct spr s = spr_make(dy / LU_PUP, 0, .34f, 1); double t = 0; int go; s.v = v / LU_PUP;
    do { go = spr_tick(&s, mo_dt(&t), .006f); lu_pad_mix(&pad, s.x); present(); if (go && lu_break(offs)) { lu_at = s.x > 0 ? s.x * LU_PUP : 0; break; } } while (go);
    return 0;
}
/* until a finger comes down (1) or something in the picture has changed, the panel included (0). dark: the picture is the one lu_asleep left */
static int lu_wait(struct pkt *p, int offs, int mem, int dark)
{
    double at = now_ms(); int shown = lu_np_px(), sec = lu_ni.position_ms / 1000;
    for (;;) {
        if (dark && lk_screen_on()) {
            dark = 0; at = now_ms();
            if (mem) {
                if (lu_stale()) { lu_paint(lu_img, 1); lu_asleep(); present(); }
                for (double t = now_ms(); now_ms() - t < 250 && !lk_lit() && offs == lk_offs;) read_pkt(p, 10);       /* (there is light some 100 ms later) */
                if (offs == lk_offs) lu_wake(offs);
            }
        }
        if (offs != lk_offs) return 0;
        if (cur_down && !dark) { p->x = cur_x; p->y = cur_y; p->down = 1; return 1; }
        if (read_pkt(p, dark ? 100 : 250) && p->down && offs == lk_offs) return 1;      /* (dark: the panel is seen to come on before its light does) */
        if (cc_pp_until && now_ms() >= cc_pp_until) npx_changed = 1;       /* what was asked for has not come: the real state */
        if (offs != lk_offs || lu_stale()) return 0;
        if (lu_queued && !cc_pc_busy) { int n = lu_queued; lu_queued = 0; cc_pc_async(n); }
        if (dark || !lk_screen_on()) continue;
        sbl_sample();
        if (lu_sbl != sbl_gen) {                          /* HiBy's bar: its rows only */
            if (!mem || !lu_wall_ok) return 0;
            memcpy(lu_img, lu_wall, HM_SB_H * W * 2); lu_sb(lu_img); memcpy(fr0, lu_img, HM_SB_H * W * 2); present_rows(0, HM_SB_H);
        }
        if (mem && lu_np && now_ms() - at > 950) {
            at = now_ms(); lu_np_read(); const int px = lu_np_px(), s = lu_ni.position_ms / 1000; if (px != shown || s != sec) { shown = px; sec = s; lu_low(px, lu_ni.position_ms, 0, 0, 0); }
        }
    }
}
static int lk_ui_run_body(int why);
static int lk_ui_run(int why) { const int bare = lu_bare; lu_bare = 0; const int r = lk_ui_run_body(why); lu_bare = bare; return r; }      /* (over the editor, that draws it without the hint) */
static int lk_ui_run_body(int why)
{
    struct pkt p; const int mem = lu_buffers(); int need = 1, first = 1, r;
    lu_wall_ok = lu_padded = 0; lu_at = 0; lu_queued = 0; lu_keep_pos = 0;
    for (;;) {
        const int offs = lk_offs, dark = !lk_screen_on() || (first && mem && (why == LKW_OFF || why == LKW_AGAIN));
        if (need) {
            lu_paint(mem ? lu_img : fr0, mem);
            if (mem) { if (dark) lu_asleep(); else if (first) memcpy(fr0, lu_img, HM_FRAME_BYTES); else lu_fade(offs); }
            present();
        }
        first = 0; need = 1; if (!lu_wait(&p, offs, mem, dark)) continue;
        r = lu_touch(&p, offs, mem); if (r > 0) return r;
        if (offs != lk_offs) lu_at = 0;                   /* the panel went off: the page that comes starts in its place */
        need = lu_at <= 0 && (r < 0 || offs != lk_offs || (mem && !lu_wall_ok) || lu_stale());
    }
}
/* w x h of it at (x, y) of dst. The full size takes no memory */
static void lk_ui_preview(uint16_t *dst, int x, int y, int w, int h)
{
    if (w == W && h == H) { lu_paint(dst, 0); return; }
    const int had = lu_img != 0, mem = lu_buffers(); if (!lu_img || x < 0 || y < 0 || x + w > W || y + h > H) return;
    lu_wall_ok = 0; lu_paint(lu_img, mem); lu_small(dst + y * W + x, W, lu_img, w, h);
    if (!had) lu_free();
}
