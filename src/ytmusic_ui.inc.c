/* ytmusic_ui.inc.c - drawing of the Online Music app (iOS style, ByOS palette and primitives).
 * Generic: what names or describes the service comes from the provider package (ym_svc).
 * Included by ytmusic.inc.c and by tests/ytmusic_render.c, which stubs the network, keyboard and
 * touch layers. */

#define YMC_BLUE   rgb(10, 132, 255)
#define YMC_GREEN  rgb(48, 209, 88)
#define YMC_RED    rgb(255, 69, 58)
#define YMC_GREY   rgb(142, 142, 147)
#define YMC_SEP    rgb(44, 44, 46)
#define YMC_CARD   rgb(28, 28, 30)
#define YMC_FIELD  rgb(44, 44, 48)
#define YMC_ROW    rgb(38, 38, 42)

#define YM_MINI_Y    YB(392)
#define YM_MINI_TOP  YB(386)
#define YM_TAB_Y     82

enum {
    YH_ROW = 100, YH_CARD, YH_SEG, YH_MORE, YH_SET_URL, YH_PING, YH_CLEAR_CACHE,
    YH_DET_PLAY, YH_DET_SHUFFLE, YH_MINI, YH_MPLAY, YH_OPEN_SET, YH_OPEN_RELAY,
    YH_RTAB
};

static int ym_clip0, ym_clip1;
static int ym_search_tab;
static double ym_seg_t0 = -1e9; static int ym_seg_from;      /* the thumb of the tabs slides from the last one to the new one */
static int ym_editing;
static float ym_edit_e;
static struct fling ym_f[YM_PAGE_MAX];                       /* the scroll of each page of the stack */
static float ym_seg(int to) { double t = (now_ms() - ym_seg_t0) / 240; return t >= 1 ? to : ym_seg_from + (to - ym_seg_from) * (float)ease_out(t < 0 ? 0 : t); }

static void ym_hit(int x0, int y0, int x1, int y1, int kind, int idx)
{
    if (y0 < ym_clip0) y0 = ym_clip0;
    if (y1 > ym_clip1) y1 = ym_clip1;
    if (y1 - y0 > 5 && x1 > x0) fm_hit(x0, y0, x1, y1, kind, idx);
}

static int ym_bottom(void) { return ym_now.have ? YM_MINI_TOP : H; }
static int ym_top0(int pg) { return pg == YP_ROOT ? 160 : pg == YP_SEARCH ? 120 : 78; }      /* where the content of a page starts */
static struct fling *ym_lim(int sp) { int top = ym_top0(ym_navs[sp].page); float dim = (float)(ym_bottom() - top); return ls_ends(&ym_f[sp], 0, ym_navs[sp].ch - dim, dim); }
static void ym_hline(uint16_t *d, int x0, int x1, int y, uint16_t c) { if (y < 30 || y >= H) return; for (int x = x0 < 0 ? 0 : x0; x < x1 && x < W; x++) d[y * W + x] = c; }
static void ym_center(uint16_t *d, int cx, int base, const char *s, int size, uint16_t col, int maxw)
{
    int w = tw_n(s, size, -1); if (maxw > 0 && w > maxw) w = maxw;
    draw_text(d, cx - w / 2, base, s, size, col, maxw, 0, H);
}
static int ym_fit_size(const char *s, int size, int minsz, int maxw)
{
    while (size > minsz && tw_n(s, size, -1) > maxw) size--;
    return size;
}
static void ym_fmt_bytes(long long b, char *o, int cap)
{
    if (b >= (1LL << 30)) snprintf(o, cap, "%.1f GB", b / 1073741824.0);
    else if (b >= (1 << 20)) snprintf(o, cap, "%.1f MB", b / 1048576.0);
    else snprintf(o, cap, "%.0f KB", b / 1024.0);
}

/* ------------------------------------------------------------------ pictures */
static void ym_pic(uint16_t *d, const uint16_t *px, int ss, int x, int y, int sz, float rad, int alpha)
{
    if (!px || sz <= 0) return;
    for (int yy = 0; yy < sz; yy++) {
        int dy = y + yy; if (dy < 30 || dy >= H) continue;
        uint16_t *row = d + dy * W;
        const uint16_t *sr = px + (yy * ss / sz) * ss;
        for (int xx = 0; xx < sz; xx++) {
            int dx = x + xx; if (dx < 0 || dx >= W) continue;
            unsigned a = 255;
            if (rad > 0.5f) {
                float fx = xx + .5f, fy = yy + .5f;
                float cx = fx < rad ? rad - fx : fx > sz - rad ? fx - (sz - rad) : 0;
                float cy = fy < rad ? rad - fy : fy > sz - rad ? fy - (sz - rad) : 0;
                if (cx > 0 && cy > 0) {
                    float dist = sqrtf(cx * cx + cy * cy), cov = rad - dist + .5f;
                    if (cov <= 0) continue;
                    if (cov < 1) a = (unsigned)(255 * cov);
                }
            }
            if (alpha < 255) a = a * (unsigned)alpha / 255;
            if (!a) continue;
            uint16_t c = sr[xx * ss / sz];
            row[dx] = a >= 250 ? c : mix565(c, row[dx], a);
        }
    }
}

static uint16_t ym_tile_col(const char *name)
{
    static const uint8_t pal[8][3] = { { 191, 54, 48 }, { 201, 112, 20 }, { 160, 130, 12 }, { 36, 140, 66 }, { 20, 130, 142 }, { 28, 98, 198 }, { 92, 80, 200 }, { 168, 58, 146 } };
    unsigned h = ym_hash(name && *name ? name : "yt");
    const uint8_t *c = pal[(h >> 8) & 7];
    return rgb(c[0], c[1], c[2]);
}

/* artists are round (the usual convention in music apps), everything else a rounded square */
static float ym_cover_rad(int kind, int sz) { return kind == YMK_ARTIST ? sz / 2.f : sz * 0.17f; }

/* initial-letter tile while the picture is not there (or the item has none) */
static void ym_tile(uint16_t *d, const struct ym_item *it, int x, int y, int sz)
{
    uint16_t col = ym_tile_col(it->title[0] ? it->title : it->id);
    if (it->kind == YMK_ARTIST) fill_circle(d, x + sz / 2.f, y + sz / 2.f, sz / 2.f, col, 255);
    else fill_rrect(d, x, y, sz, sz, ym_cover_rad(it->kind, sz), col, 255);
    char g[8] = ""; const char *s = it->title[0] ? it->title : it->id;
    if (s && *s) {
        unsigned char c0 = (unsigned char)s[0];
        int l = c0 < 0x80 ? 1 : c0 >= 0xF0 ? 4 : c0 >= 0xE0 ? 3 : 2;
        if (l > (int)strlen(s)) l = (int)strlen(s);
        if (l < (int)sizeof g) { memcpy(g, s, (size_t)l); g[l] = 0; }
    }
    if (g[0]) {
        int fs = sz >= 80 ? 28 : sz >= 64 ? 24 : 15;
        if (tw_n(g, fs, -1) > sz - 6) fs = 15;
        ym_center(d, x + sz / 2, y + sz / 2 + fs / 3, g, fs, mix565(col, 0xFFFF, 210), sz - 4);
    } else {
        fill_circle(d, x + sz / 2.f, y + sz / 2.f, sz / 5.f, mix565(col, 0xFFFF, 120), 255);
    }
}

static void ym_cover(uint16_t *d, const struct ym_item *it, int x, int y, int sz, int big)
{
    uint16_t *px = ym_thumb_get(it->thumb, big);
    if (px) { ym_pic(d, px, big ? 128 : 96, x, y, sz, ym_cover_rad(it->kind, sz), 255); return; }
    if (big && (px = ym_thumb_peek(it->thumb, 0))) { ym_pic(d, px, 96, x, y, sz, ym_cover_rad(it->kind, sz), 255); return; }
    ym_tile(d, it, x, y, sz);
}

/* small round "play" badge on the corner of a song card: tapping a song plays, the others open */
static void ym_play_badge(uint16_t *d, int cx, int cy)
{
    if (cy + 12 < 30 || cy - 12 > H) return;
    fill_circle(d, (float)cx, (float)cy, 12, rgb(16, 16, 18), 200);
    fm_glyph_play(d, cx + 1, cy, 5, 0xFFFF);
}

/* ------------------------------------------------------------------ glyphs and buttons */
static void ym_glyph_shuffle(uint16_t *d, int cx, int cy, uint16_t c)
{
    /* two crossing lanes with arrow heads on the right */
    fm_line(d, cx - 8, cy - 5, cx - 4, cy - 5, 1.8f, c); fm_line(d, cx - 4, cy - 5, cx + 3, cy + 5, 1.8f, c); fm_line(d, cx + 3, cy + 5, cx + 8, cy + 5, 1.8f, c);
    fm_line(d, cx - 8, cy + 5, cx - 4, cy + 5, 1.8f, c); fm_line(d, cx - 4, cy + 5, cx + 3, cy - 5, 1.8f, c); fm_line(d, cx + 3, cy - 5, cx + 8, cy - 5, 1.8f, c);
    fm_line(d, cx + 5, cy - 8, cx + 8.5f, cy - 5, 1.8f, c); fm_line(d, cx + 5, cy - 2, cx + 8.5f, cy - 5, 1.8f, c);
    fm_line(d, cx + 5, cy + 2, cx + 8.5f, cy + 5, 1.8f, c); fm_line(d, cx + 5, cy + 8, cx + 8.5f, cy + 5, 1.8f, c);
}

/* circular "try again" arrow: three quarters of a ring and a head pointing into the gap */
static void ym_glyph_retry(uint16_t *d, int cx, int cy, float r, uint16_t c, uint16_t bg)
{
    fm_ringd(d, cx, cy, r, 2, .75f, c, bg, -1);
    fm_line(d, cx - r - 3.5f, cy + .5f, cx - r, cy - 4, 2, c);
    fm_line(d, cx - r + 3.5f, cy + .5f, cx - r, cy - 4, 2, c);
}

enum { YB_PLAY, YB_SHUFFLE };
/* pill button with a glyph and a label, both centred together (iOS "Play" / "Shuffle") */
static void ym_button(uint16_t *d, int x, int y, int w, int h, const char *label, int glyph, int primary, int pressed)
{
    uint16_t bg = primary ? (pressed ? rgb(6, 90, 180) : YMC_BLUE) : (pressed ? rgb(64, 64, 70) : YMC_FIELD);
    uint16_t fg = primary ? 0xFFFF : YMC_BLUE;
    fill_rrect(d, x, y, w, h, 11, bg, 255);
    int gw = 18, gap = 8, fs = ym_fit_size(label, 15, 12, w - gw - gap - 20);
    int lw = tw_n(label, fs, -1); if (lw > w - gw - gap - 20) lw = w - gw - gap - 20;
    int x0 = x + (w - (gw + gap + lw)) / 2, cy = y + h / 2;
    if (glyph == YB_PLAY) fm_glyph_play(d, x0 + 8, cy, 6, fg);
    else ym_glyph_shuffle(d, x0 + 9, cy, fg);
    draw_text(d, x0 + gw + gap, cy + fs / 3 + 1, label, fs, fg, lw, 0, H);
}

/* "could not load" + a Retry pill, centred on cy; registers FH_RETRY */
static void ym_error_block(uint16_t *d, int cy)
{
    ym_center(d, W / 2, cy, tr("No se pudo cargar"), 16, YMC_GREY, W - 40);
    const char *t = tr("Reintentar");
    int fs = ym_fit_size(t, 15, 12, W - 120), w = tw_n(t, fs, -1) + 56, bx = (W - w) / 2, by = cy + 16;
    fill_rrect(d, bx, by, w, 36, 18, fm_pressed(FH_RETRY, 0) ? rgb(64, 64, 70) : YMC_FIELD, 255);
    ym_glyph_retry(d, bx + 22, by + 18, 5.5f, YMC_BLUE, fm_pressed(FH_RETRY, 0) ? rgb(64, 64, 70) : YMC_FIELD);
    draw_text(d, bx + 36, by + 18 + fs / 3 + 1, t, fs, YMC_BLUE, w - 44, 0, H);
    ym_hit(bx - 8, by - 6, bx + w + 8, by + 42, FH_RETRY, 0);
}

/* placeholder shelf while the home loads: a title bar and two rows of cards, gently pulsing */
static void ym_skeleton_shelf(uint16_t *d, int y, int top, int bottom)
{
    float k = .5f + .5f * sinf((float)(now_ms() / 420.0));
    uint16_t c = mix565(rgb(44, 44, 48), rgb(30, 30, 33), (unsigned)(255 * k));
    if (y + 10 > top && y < bottom) fill_rrect(d, 16, y + 6, 132, 16, 6, c, 255);
    y += 30;
    for (int r = 0; r < 2; r++) for (int col = 0; col < 3; col++) {
        int cx = 8 + col * 104, cy = y + r * 142;
        if (cy + 134 <= top || cy >= bottom) continue;
        fill_rrect(d, cx, cy, 96, 96, 96 * 0.17f, c, 255);
        fill_rrect(d, cx, cy + 104, 80, 11, 4, c, 255);
        fill_rrect(d, cx, cy + 121, 54, 9, 4, c, 255);
    }
}

/* ------------------------------------------------------------------ row helpers */
static void ym_item_sub(const struct ym_item *it, char *o, int cap)
{
    o[0] = 0;
    if (it->kind == YMK_PLAYLIST) {
        char cnt[48] = "";
        if (it->extra[0]) { int n = atoi(it->extra); if (n > 0) snprintf(cnt, sizeof cnt, "%d %s", n, tr("canciones")); }
        if (it->artist[0] && cnt[0]) snprintf(o, cap, "%s · %s", it->artist, cnt);
        else snprintf(o, cap, "%s", it->artist[0] ? it->artist : cnt);
    } else if (it->kind == YMK_ALBUM && it->extra[0] && it->artist[0]) {
        snprintf(o, cap, "%s · %s", it->artist, it->extra);
    } else {
        snprintf(o, cap, "%s", it->artist);
    }
}

/* one browse row (search results, artist albums): 48 px cover, title, subtitle, optional duration */
static void ym_row(uint16_t *d, int y, const struct ym_item *it, int idx, int kind_hit, int h)
{
    if (y + h <= 30 || y >= H) return;
    if (fm_pressed(kind_hit, idx)) for (int yy = y < 30 ? 30 : y; yy < y + h && yy < H; yy++) ym_hline(d, 0, W, yy, YMC_ROW);
    ym_cover(d, it, 14, y + (h - 48) / 2, 48, 0);
    char sub[200]; ym_item_sub(it, sub, sizeof sub);
    int right = it->kind == YMK_SONG && it->dur > 0 ? 54 : 14;
    int playing = it->kind == YMK_SONG && ym_now.have && !strcmp(ym_now.cur.id, it->id);
    draw_text(d, 74, y + h / 2 - 4, it->title, 15, playing ? YMC_BLUE : 0xFFFF, W - 74 - right, 0, H);
    if (sub[0]) draw_text(d, 74, y + h / 2 + 14, sub, 12, YMC_GREY, W - 74 - right, 0, H);
    if (it->kind == YMK_SONG && it->dur > 0) {
        char ds[16]; ym_fmt_dur(ds, sizeof ds, it->dur);
        int w = tw_n(ds, 12, -1);
        draw_text(d, W - 14 - w, y + h / 2 + 1, ds, 12, YMC_GREY, 0, 0, H);
    }
    ym_hline(d, 74, W, y + h - 1, YMC_SEP);
    ym_hit(0, y, W, y + h, kind_hit, idx);
}

/* a track row on an album / playlist / artist page: number, title, artist, duration */
static void ym_track_row(uint16_t *d, int y, const struct ym_item *it, int idx, int num, int h, int playing)
{
    if (y + h <= 30 || y >= H) return;
    if (fm_pressed(YH_ROW, idx)) for (int yy = y < 30 ? 30 : y; yy < y + h && yy < H; yy++) ym_hline(d, 0, W, yy, YMC_ROW);
    char no[16]; snprintf(no, sizeof no, "%d", num + 1);
    int nw = tw_n(no, 13, -1);
    if (playing) fm_glyph_bars(d, 28, y + h / 2, now_ms(), YMC_BLUE);
    else draw_text(d, 28 - nw / 2, y + h / 2 + 2, no, 13, YMC_GREY, 0, 0, H);
    draw_text(d, 50, y + h / 2 - 3, it->title, 15, playing ? YMC_BLUE : 0xFFFF, W - 50 - 54, 0, H);
    if (it->artist[0]) draw_text(d, 50, y + h / 2 + 14, it->artist, 12, YMC_GREY, W - 50 - 54, 0, H);
    if (it->dur > 0) {
        char ds[16]; ym_fmt_dur(ds, sizeof ds, it->dur);
        int w = tw_n(ds, 12, -1);
        draw_text(d, W - 14 - w, y + h / 2 + 1, ds, 12, YMC_GREY, 0, 0, H);
    }
    ym_hline(d, 50, W, y + h - 1, YMC_SEP);
    ym_hit(0, y, W, y + h, YH_ROW, idx);
}

/* ------------------------------------------------------------------ mini player */
static const char *ym_now_err_text(void)
{
    if (!strcmp(ym_now.err, "nosd")) return tr("No hay tarjeta SD");
    if (!strcmp(ym_now.err, "space")) return tr("Sin espacio");
    return tr("No se pudo reproducir");
}

static void ym_mini(uint16_t *d)
{
    if (!ym_now.have) return;
    int y = YM_MINI_Y;
    for (int yy = YM_MINI_TOP - 14; yy < YM_MINI_TOP; yy++) { if (yy < 30) continue; int k = 32 * (YM_MINI_TOP - yy) / 15; uint16_t *r = d + yy * W; for (int x = 0; x < W; x++) r[x] = dim565(r[x], k); }
    for (int yy = YM_MINI_TOP; yy < H; yy++) memset(d + yy * W, 0, (size_t)W * 2);
    uint16_t card = fm_pressed(YH_MINI, 0) ? rgb(48, 48, 54) : rgb(36, 36, 40);
    fill_rrect(d, 8, y, W - 16, 56, 14, card, 255);
    ym_cover(d, &ym_now.cur, 18, y + 10, 36, 0);
    int tw = W - 62 - 64;
    draw_text(d, 62, y + 24, ym_now.cur.title[0] ? ym_now.cur.title : tr("Música online"), 14, 0xFFFF, tw, 30, H);
    char st[160]; uint16_t col = YMC_GREY;
    switch (ym_now.state) {
    case YM_NOW_PREP: snprintf(st, sizeof st, tr("Preparando… %d%%"), ym_now.pct); col = YMC_BLUE; break;
    case YM_NOW_ERR: snprintf(st, sizeof st, "%s", ym_now_err_text()); col = YMC_RED; break;
    case YM_NOW_PAUSE: snprintf(st, sizeof st, "%s", ym_now.cur.artist[0] ? ym_now.cur.artist : tr("En pausa")); break;
    default: snprintf(st, sizeof st, "%s", ym_now.cur.artist[0] ? ym_now.cur.artist : tr("Reproduciendo")); break;
    }
    draw_text(d, 62, y + 42, st, 12, col, tw, 30, H);
    int bx = W - 38, by = y + 28;
    uint16_t bbg = fm_pressed(YH_MPLAY, 0) ? rgb(84, 84, 90) : rgb(58, 58, 62);
    fill_circle(d, bx, by, 17, bbg, 255);
    if (ym_now.state == YM_NOW_PLAY) {
        fill_rrect(d, bx - 6, by - 6, 4, 12, 1.5f, 0xFFFF, 255);
        fill_rrect(d, bx + 2, by - 6, 4, 12, 1.5f, 0xFFFF, 255);
    } else if (ym_now.state == YM_NOW_PREP) {
        /* download ring (or a spinning arc while the stream is being resolved) + stop square:
         * the button cancels, as the App Store's download button does */
        if (ym_now.pct > 0) fm_ringd(d, bx, by, 13, 2.5f, ym_now.pct / 100.f, YMC_BLUE, rgb(84, 84, 90), -1);
        else fm_ringd(d, bx, by, 13, 2.5f, 0, YMC_BLUE, rgb(84, 84, 90), now_ms());
        fill_rrect(d, bx - 4, by - 4, 8, 8, 1.5f, 0xFFFF, 255);
    } else if (ym_now.state == YM_NOW_ERR) {
        ym_glyph_retry(d, bx + 1, by + 1, 7, 0xFFFF, bbg);
    } else fm_glyph_play(d, bx + 1, by, 7, 0xFFFF);
    fm_hit(8, y - 4, W - 64, y + 60, YH_MINI, 0);
    fm_hit(W - 64, y - 4, W, y + 60, YH_MPLAY, 0);
}

/* ------------------------------------------------------------------ root (home shelves / relay setup) */
/* the search bar: it goes up 16 px as the large title folds; pulled past the top the whole head goes down with the shelves (iOS) */
static int ym_root_by(void) { int p = fl_px(&ym_f[0]); return p < 0 ? 82 - p : 82 - (p > 46 ? 46 : p) * 16 / 46; }
static int ym_top(void) { int pg = ym_navs[ym_sp].page; return pg == YP_ROOT ? ym_root_by() + 78 : ym_top0(pg); }      /* end of the page's head */

static void ym_render_root(uint16_t *d)
{
    struct ym_nav *nav = &ym_navs[0];
    int pos = fl_px(&ym_f[0]), over = pos < 0 ? -pos : 0;
    float c = pos < 0 ? 0 : pos > 46 ? 46 : pos;
    int by = ym_root_by();
    int ty = by + 42;
    int hb = ty + 36;
    int base_y = 160 - pos;
    int bottom = ym_bottom();
    int relay_tab = ym_conf.mode == 1;
    for (int i = 30 * W; i < W * H; i++) d[i] = 0;
    ym_clip0 = hb; ym_clip1 = bottom;

    if (relay_tab && !ym_conf.url[0]) {
        int y = base_y + 60;
        const char *m = ym_svc(YS_RELAY, tr("Configura el relay en Ajustes"));     /* the package says what the relay is for */
        int mh = draw_wrapped(0, 26, y, W - 52, m, 14, 0, 20, 0);
        draw_wrapped(d, 26, y, W - 52, m, 14, rgb(200, 200, 206), 20, 1);
        y += mh + 18;
        const char *b = tr("Abrir Ajustes"); int w = tw_n(b, 15, -1) + 48, bx = (W - w) / 2;
        fill_rrect(d, bx, y, w, 42, 12, fm_pressed(YH_OPEN_SET, 0) ? rgb(6, 90, 180) : YMC_BLUE, 255);
        ym_center(d, W / 2, y + 27, b, 15, 0xFFFF, w - 8);
        ym_hit(bx, y, bx + w, y + 42, YH_OPEN_SET, 0);
        nav->ch = y + 42 + 40 - base_y; if (nav->ch < 0) nav->ch = 0;
    } else if (!ym_home || (ym_home->state == 1 && ym_home->nsec == 0)) {
        /* the shape of the shelves instead of a lone spinner (no layout jump when they arrive) */
        ym_skeleton_shelf(d, base_y, hb, bottom);
        nav->ch = 0;
    } else if (ym_home->state == 3) {
        ym_error_block(d, base_y + 90);
        nav->ch = 0;
    } else {
        int y = base_y, drew_any = 0;
        for (int s = 0; s < ym_home->nsec; s++) {
            const struct ym_section *sec = &ym_home->sec[s];
            if (sec->items.n <= 0) continue;
            drew_any = 1;
            if (y + 30 > hb - 20 && y < bottom + 10) draw_text(d, 16, y + 20, sec->title, 18, 0xFFFF, W - 32, 0, H);
            y += 30;
            int rows = (sec->items.n + 2) / 3;
            for (int i = 0; i < sec->items.n; i++) {
                int row = i / 3, col = i % 3;
                int cx = 8 + col * 104, cy = y + row * 142;
                if (cy + 134 < hb || cy >= bottom + 10) continue;
                const struct ym_item *it = &sec->items.it[i];
                int id = (s << 8) | i;
                if (fm_pressed(YH_CARD, id)) fill_rrect(d, cx - 2, cy - 2, 100, 132, 12, YMC_ROW, 255);
                ym_cover(d, it, cx, cy, 96, 0);
                if (it->kind == YMK_SONG) ym_play_badge(d, cx + 80, cy + 80);
                int playing = it->kind == YMK_SONG && ym_now.have && !strcmp(ym_now.cur.id, it->id);
                draw_text(d, cx, cy + 114, it->title, 13, playing ? YMC_BLUE : 0xFFFF, 96, 0, H);
                char sub[160]; ym_item_sub(it, sub, sizeof sub);
                if (sub[0]) draw_text(d, cx, cy + 130, sub, 11, YMC_GREY, 96, 0, H);
                ym_hit(cx, cy, cx + 96, cy + 134, YH_CARD, id);
            }
            y += rows * 142 + 16;
        }
        if (!drew_any) {
            if (ym_home->state == 2) ym_center(d, W / 2, base_y + 86, tr("No hay nada que mostrar"), 15, YMC_GREY, W - 40);
            else { fm_spinner_at(d, W / 2, base_y + 86); }
        }
        nav->ch = y - base_y + 14; if (nav->ch < 0) nav->ch = 0;
    }

    /* header on top of the scrolled content */
    for (int yy = 30; yy < hb && yy < H; yy++) memset(d + yy * W, 0, (size_t)W * 2);
    float ta = 1 - c / 22.f; if (ta < 0) ta = 0;
    int tby = 72 - (int)(c / 2) + over;
    if (ta > 0.02f && tby - 22 >= 30) draw_text(d, 16, tby, tr("Música online"), 27, mix565(0xFFFF, 0, (unsigned)(255 * ta)), W - 72, 30, H);
    float ia = (c - 18) / 22.f; if (ia < 0) ia = 0; if (ia > 1) ia = 1;
    if (ia > 0.02f) ym_center(d, W / 2, 54, tr("Música online"), 17, mix565(0xFFFF, 0, (unsigned)(255 * ia)), W - 72);
    uint16_t mc = fm_pressed(YH_MORE, 0) ? rgb(5, 66, 128) : YMC_BLUE;
    fm_glyph_more(d, W - 24, 52, mc);
    fm_hit(W - 46, 34, W, 72, YH_MORE, 0);
    fill_rrect(d, 16, by, W - 32, 36, 10, YMC_FIELD, 255);
    fm_glyph_search(d, 32, by + 18, YMC_GREY);
    draw_text(d, 46, by + 24, tr("Buscar música"), 16, YMC_GREY, W - 46 - 24, 30, H);
    fm_hit(16, by - 4, W - 16, by + 40, FH_BAR, 0);
    /* source tabs: the provider's backend (direct on the device; the package names the service
     * in plain text) / Relay (optional LAN server) */
    int sx = 16, sw = W - 32, pw = (sw - 4) / 2;
    fill_rrect(d, sx, ty, sw, 30, 9, YMC_FIELD, 255);
    fill_rrect(d, sx + 2 + (int)(ym_seg(relay_tab) * pw), ty + 2, pw, 26, 7, rgb(99, 99, 104), 255);
    ym_center(d, sx + 2 + pw / 2, ty + 20, ym_svc(YS_SOURCE, ym_prov.name[0] ? ym_prov.name : tr("Música online")), 13, relay_tab ? YMC_GREY : 0xFFFF, pw - 4);
    ym_center(d, sx + 2 + pw + pw / 2, ty + 20, tr("Relay"), 13, relay_tab ? 0xFFFF : YMC_GREY, pw - 4);
    fm_hit(sx + 2, ty - 2, sx + 2 + pw, ty + 32, YH_RTAB, 0);
    fm_hit(sx + 2 + pw, ty - 2, sx + sw - 2, ty + 32, YH_RTAB, 1);
    fm_chrome_status(d);
    ym_mini(d);
}

/* ------------------------------------------------------------------ search */
static void ym_render_search(uint16_t *d)
{
    struct ym_nav *nav = &ym_navs[ym_sp];
    int bottom = ym_bottom();
    int top = 120;
    int y = top - fl_px(&ym_f[ym_sp]), y0 = y;
    for (int i = 30 * W; i < W * H; i++) d[i] = 0;
    ym_clip0 = top; ym_clip1 = bottom;

    if (ym_search.state == 1) { fm_spinner_at(d, W / 2, y + 40); ym_center(d, W / 2, y + 76, tr("Buscando…"), 14, YMC_GREY, W - 40); y += 120; }
    else if (ym_search.state == 3) {
        ym_error_block(d, y + 50);
        y += 120;
    } else if (ym_search.state == 2 && ym_search.items.n == 0) {
        ym_center(d, W / 2, y + 40, tr("Sin resultados"), 15, YMC_GREY, W - 40); y += 100;
    } else if (ym_search.state == 0) {
        const char *m = ym_search.q[0] ? tr("Escribe al menos dos letras") : tr("Busca canciones, álbumes, artistas y listas");
        int h = draw_wrapped(0, 32, y + 30, W - 64, m, 14, 0, 20, 0);
        draw_wrapped(d, 32, y + 30, W - 64, m, 14, YMC_GREY, 20, 1);
        y += 30 + h + 20;
    } else {
        for (int i = 0; i < ym_search.items.n; i++) {
            ym_row(d, y, &ym_search.items.it[i], i, YH_ROW, 64);
            y += 64;
        }
    }
    nav->ch = y - y0 + 16;
    if (nav->ch < 0) nav->ch = 0;

    /* header */
    for (int yy = 30; yy < top && yy < H; yy++) memset(d + yy * W, 0, (size_t)W * 2);
    uint16_t bc = fm_pressed(FH_BACK, 0) ? rgb(5, 66, 128) : YMC_BLUE;
    fm_glyph_back(d, 12, 52, bc);
    draw_text(d, 26, 58, tr("Atrás"), 15, bc, 58, 0, H);
    fm_hit(0, 30, 86, 74, FH_BACK, 0);
    int bx = 88;
    fill_rrect(d, bx, 37, W - bx - 12, 32, 10, YMC_FIELD, 255);
    if (ym_search.q[0]) draw_text(d, bx + 10, 58, ym_search.q, 15, 0xFFFF, W - bx - 12 - 34, 0, H);
    else draw_text(d, bx + 10, 58, tr("Buscar música"), 15, YMC_GREY, W - bx - 12 - 18, 0, H);
    if (ym_editing && ((int)(now_ms() / 530) & 1) == 0) {
        int cx = bx + 10 + tw_n(ym_search.q, 15, -1); if (cx > W - 42) cx = W - 42;
        for (int yy = 42; yy < 64; yy++) { d[yy * W + cx] = YMC_BLUE; d[yy * W + cx + 1] = YMC_BLUE; }
    }
    fm_hit(bx, 33, W - 12, 73, FH_BAR, 0);
    if (ym_search.q[0]) {
        fill_circle(d, W - 28, 53, 8, rgb(99, 99, 104), 255);
        fm_glyph_x(d, W - 28, 53, 3, YMC_FIELD);
        fm_hit(W - 46, 33, W - 10, 73, FH_CLEAR, 0);
    }
    {
        /* four-way segmented control (Songs / Albums / Artists / Playlists) */
        int sx = 12, sw = W - 24, pw = (sw - 4) / 4;
        fill_rrect(d, sx, YM_TAB_Y, sw, 30, 9, YMC_FIELD, 255);
        fill_rrect(d, sx + 2 + (int)(ym_seg(ym_search_tab) * pw), YM_TAB_Y + 2, pw, 26, 7, rgb(99, 99, 104), 255);
        static const char *const TK[4] = { "Canciones", "Álbumes", "Artistas", "Listas" };
        for (int k = 0; k < 4; k++) {
            const char *t = tr(TK[k]);
            int fs = ym_fit_size(t, 13, 10, pw - 8);
            ym_center(d, sx + 2 + k * pw + pw / 2, YM_TAB_Y + 15 + fs / 3, t, fs, k == ym_search_tab ? 0xFFFF : YMC_GREY, pw - 6);
            fm_hit(sx + 2 + k * pw, YM_TAB_Y - 2, sx + 2 + (k + 1) * pw, YM_TAB_Y + 32, YH_SEG, k);
        }
    }
    fm_chrome_status(d);
    ym_mini(d);
}

/* ------------------------------------------------------------------ detail (album, playlist, artist) */
/* header cover: the big picture, else the small one of the same URL, else the picture of the card
 * that opened the page (shown at once, no flash of an empty tile while the page loads) */
static void ym_detail_cover(uint16_t *d, const struct ym_detail *det, int x, int y, int sz)
{
    const struct ym_item *h = &det->hdr;
    float rad = ym_cover_rad(h->kind == YMK_ARTIST || det->kind == YMK_ARTIST ? YMK_ARTIST : h->kind, sz);
    uint16_t *px = ym_thumb_get(h->thumb, 1);
    int ss = 128;
    if (!px) { px = ym_thumb_peek(h->thumb, 0); ss = 96; }
    if (!px && det->thumb0[0]) { px = ym_thumb_get(det->thumb0, 0); ss = 96; }
    if (px) { ym_pic(d, px, ss, x, y, sz, rad, 255); return; }
    struct ym_item t = *h; if (det->kind == YMK_ARTIST) t.kind = YMK_ARTIST;
    ym_tile(d, &t, x, y, sz);
}

static void ym_render_detail(uint16_t *d)
{
    struct ym_nav *nav = &ym_navs[ym_sp];
    struct ym_detail *det = &nav->det;
    int bottom = ym_bottom();
    float pos = ym_f[ym_sp].pos;
    int y0 = 78 - fl_px(&ym_f[ym_sp]), y = y0;
    for (int i = 30 * W; i < W * H; i++) d[i] = 0;
    ym_clip0 = 78; ym_clip1 = bottom;

    const struct ym_item *h = &det->hdr;
    int nsong = 0, nalbum = 0;
    if (det->state == 2)
        for (int i = 0; i < det->items.n; i++) { if (det->items.it[i].kind == YMK_SONG) nsong++; else if (det->items.it[i].kind == YMK_ALBUM) nalbum++; }

    /* header: shown while loading too (title/cover of the card that was tapped) */
    if (det->state >= 1 && det->state <= 3) {
        ym_detail_cover(d, det, (W - 128) / 2, y + 10, 128);
        int mw = W - 32;
        if (h->title[0]) { int ts = ym_fit_size(h->title, 20, 14, mw); ym_center(d, W / 2, y + 164, h->title, ts, 0xFFFF, mw); }
        if (h->artist[0]) ym_center(d, W / 2, y + 187, h->artist, 14, det->kind == YMK_ARTIST ? YMC_GREY : YMC_BLUE, mw);
    }

    if (det->state == 1) {
        fm_spinner_at(d, W / 2, y + 250);
        nav->ch = 0;
    } else if (det->state == 3) {
        ym_error_block(d, y + 236);
        nav->ch = 0;
    } else if (det->state == 2) {
        int mw = W - 32;
        char meta[120] = "";
        if (det->kind == YMK_ALBUM) {
            if (h->extra[0] && nsong > 0) snprintf(meta, sizeof meta, "%s · %d %s", h->extra, nsong, tr("canciones"));
            else if (h->extra[0]) snprintf(meta, sizeof meta, "%s", h->extra);
            else if (nsong > 0) snprintf(meta, sizeof meta, "%d %s", nsong, tr("canciones"));
        } else if (det->kind == YMK_PLAYLIST) {
            int cnt = h->extra[0] ? atoi(h->extra) : 0; if (cnt <= 0) cnt = nsong;
            if (cnt > 0) snprintf(meta, sizeof meta, "%d %s", cnt, tr("canciones"));
        } else if (det->kind == YMK_ARTIST) {
            if (nsong > 0) snprintf(meta, sizeof meta, "%d %s", nsong, tr("canciones"));
        }
        if (meta[0]) ym_center(d, W / 2, y + 207, meta, 12, YMC_GREY, mw);
        if (nsong > 0) {
            int by = y + 222, bw = (W - 32 - 10) / 2;
            ym_button(d, 16, by, bw, 40, tr("Reproducir"), YB_PLAY, 1, fm_pressed(YH_DET_PLAY, 0));
            ym_hit(16, by - 2, 16 + bw, by + 42, YH_DET_PLAY, 0);
            ym_button(d, 26 + bw, by, bw, 40, tr("Aleatorio"), YB_SHUFFLE, 0, fm_pressed(YH_DET_SHUFFLE, 0));
            ym_hit(26 + bw, by - 2, 26 + 2 * bw, by + 42, YH_DET_SHUFFLE, 0);
            y += 278;
        } else y += 226;
        int no = 0;
        for (int i = 0; i < det->items.n; i++) {
            const struct ym_item *it = &det->items.it[i];
            if (it->kind != YMK_SONG) continue;
            int playing = ym_now.have && ym_now.cur.kind == YMK_SONG && !strcmp(ym_now.cur.id, it->id);
            ym_track_row(d, y, it, i, no++, 54, playing);
            y += 54;
        }
        if (nsong == 0 && nalbum == 0) { ym_center(d, W / 2, y + 36, tr("Sin resultados"), 15, YMC_GREY, W - 40); y += 84; }
        if (nalbum > 0) {
            y += 14;
            if (y + 24 > 78 && y < bottom + 10) draw_text(d, 16, y + 18, tr("Álbumes"), 18, 0xFFFF, W - 32, 0, H);
            y += 28;
            for (int i = 0; i < det->items.n; i++) {
                const struct ym_item *it = &det->items.it[i];
                if (it->kind != YMK_ALBUM) continue;
                if (y + 58 < 78 || y >= bottom + 10) { y += 58; continue; }
                if (fm_pressed(YH_ROW, i)) for (int yy = y < 78 ? 78 : y; yy < y + 58 && yy < H; yy++) ym_hline(d, 0, W, yy, YMC_ROW);
                ym_cover(d, it, 16, y + 5, 48, 0);
                draw_text(d, 74, y + 25, it->title, 15, 0xFFFF, W - 74 - 14, 0, H);
                char sub[160]; ym_item_sub(it, sub, sizeof sub);
                if (!sub[0] && it->extra[0]) ym_cpy(sub, sizeof sub, it->extra);
                if (sub[0]) draw_text(d, 74, y + 44, sub, 12, YMC_GREY, W - 74 - 14, 0, H);
                ym_hline(d, 74, W, y + 57, YMC_SEP);
                ym_hit(0, y, W, y + 58, YH_ROW, i);
                y += 58;
            }
        }
        /* whole last row visible above the mini player / home indicator */
        nav->ch = y - y0 + 16; if (nav->ch < 40) nav->ch = 40;
    } else {
        nav->ch = 0;
    }
    ym_mini(d);
    fm_navbar(d, tr("Atrás"), h->title, pos > 44 ? 1 : pos > 24 ? (pos - 24) / 20 : 0);
    fm_chrome_status(d);
}

/* ------------------------------------------------------------------ settings */
static void ym_render_setting_row(uint16_t *d, int y, const char *label, const char *value, uint16_t vcol, int kind, int pr, int chev)
{
    if (fm_pressed(kind, 0) && kind) for (int yy = y < 78 ? 78 : y; yy < y + 52 && yy < H; yy++) ym_hline(d, 0, W, yy, YMC_ROW);
    draw_text(d, 16, y + 32, label, 15, 0xFFFF, W - 32 - (value ? 150 : 20), 0, H);
    if (value) {
        int vw = tw_n(value, 13, -1); if (vw > 150) vw = 150;
        draw_text(d, W - 16 - vw, y + 32, value, 13, vcol, 150, 0, H);
    }
    if (chev) { fm_line(d, W - 22, y + 21, W - 16, y + 26, 1.8f, YMC_GREY); fm_line(d, W - 16, y + 26, W - 22, y + 31, 1.8f, YMC_GREY); }
    ym_hline(d, 16, W, y + 51, YMC_SEP);
    if (kind && pr) ym_hit(0, y, W, y + 52, kind, 0);
}

static void ym_render_set(uint16_t *d)
{
    struct ym_nav *nav = &ym_navs[ym_sp];
    float pos = ym_f[ym_sp].pos;
    int y0 = 78 - fl_px(&ym_f[ym_sp]), y = y0;
    for (int i = 30 * W; i < W * H; i++) d[i] = 0;
    ym_clip0 = 78; ym_clip1 = ym_bottom();     /* rows never take taps meant for the mini player */

    char buf[80];
    if (ym_conf.url[0]) ym_cpy(buf, sizeof buf, ym_conf.url); else ym_cpy(buf, sizeof buf, tr("Sin configurar"));
    ym_render_setting_row(d, y, tr("Relay"), buf, ym_conf.url[0] ? YMC_BLUE : YMC_GREY, YH_SET_URL, 1, 0); y += 52;
    const char *pv = NULL; uint16_t pc = YMC_GREY;
    if (ym_ping_state == 1) { pv = tr("Probando…"); pc = YMC_BLUE; }
    else if (ym_ping_state == 2) { pv = tr("Conectado"); pc = YMC_GREEN; }
    else if (ym_ping_state == 3) { pv = tr("Sin conexión"); pc = YMC_RED; }
    else if (ym_conf.url[0]) pv = tr("Tocar para probar");
    ym_render_setting_row(d, y, tr("Probar conexión"), pv, pc, YH_PING, ym_conf.url[0] != 0, 0); y += 52;
    char used[24], sz[48]; ym_fmt_bytes(ym_cache_used, used, sizeof used);
    snprintf(sz, sizeof sz, "%s / %d MB", used, ym_conf.cache_mb > 0 ? ym_conf.cache_mb : 300);
    ym_render_setting_row(d, y, tr("Caché"), sz, YMC_GREY, 0, 0, 0); y += 52;
    if (ym_cache_used > 0) {
        if (fm_pressed(YH_CLEAR_CACHE, 0)) for (int yy = y < 78 ? 78 : y; yy < y + 52 && yy < H; yy++) ym_hline(d, 0, W, yy, YMC_ROW);
        draw_text(d, 16, y + 32, tr("Borrar caché"), 15, YMC_RED, W - 32, 0, H);
        ym_hline(d, 16, W, y + 51, YMC_SEP);
        ym_hit(0, y, W, y + 52, YH_CLEAR_CACHE, 0);
        y += 52;
    }
    y += 18;
    /* the service's own words (what the tabs connect to, its legal notice): from the package */
    const char *help = ym_svc(YS_HELP, "");
    if (help[0]) {
        int hh = draw_wrapped(0, 16, y, W - 32, help, 12, 0, 17, 0);
        draw_wrapped(d, 16, y, W - 32, help, 12, YMC_GREY, 17, 1);
        y += hh + 14;
    }
    const char *note = ym_svc(YS_NOTICE, "");
    if (note[0]) {
        int hh2 = draw_wrapped(0, 16, y, W - 32, note, 11, 0, 15, 0);
        draw_wrapped(d, 16, y, W - 32, note, 11, rgb(110, 110, 116), 15, 1);
        y += hh2 + 20;
    }
    nav->ch = y - y0 + 20; if (nav->ch < 0) nav->ch = 0;
    fm_navbar(d, tr("Atrás"), tr("Ajustes"), pos > 44 ? 1 : pos > 24 ? (pos - 24) / 20 : 0);
    fm_chrome_status(d);
    ym_mini(d);
}

/* ------------------------------------------------------------------ pages */
static void ym_render_page(uint16_t *d, int pg, int rec)
{
    int keep = fm_rec; fm_rec = rec; if (rec) fm_nhit = 0;
    switch (pg) {
    case YP_ROOT: ym_render_root(d); break;
    case YP_SEARCH: ym_render_search(d); break;
    case YP_DETAIL: ym_render_detail(d); break;
    case YP_SET: ym_render_set(d); break;
    }
    fm_rec = keep;
}

static void ym_render(void)
{
    int pg = ym_navs[ym_sp].page;
    ym_render_page(fr0, pg, 1);
    if (pg == YP_SEARCH && ym_editing) kb_draw(fr0, -1); else sb_draw(fr0, ym_lim(ym_sp), ym_top(), ym_bottom(), 0xFFFF);
    draw_toast(fr0);              /* on every page, over the navigation bar and the keyboard */
}
