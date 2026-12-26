/* textfield.inc.c - the line of text that is being written, as in iOS (included by keyboard.inc.c).
 *
 * One line, in a field from x to x + w. If it does not fit it moves so that the caret is always in view, and it fades at the
 * side where there is more of it. A tap puts the caret between two letters and the finger may take it along the line.
 * There is one at a time, the one of the keyboard (tf_e): tf_use() before its page is drawn for the first time. */
static int tf_off, tf_x, tf_size, tf_cur, tf_len, tf_was;      /* px the line has moved; where and how it was last drawn */
static double tf_t0;
static void tf_use(struct ebuf *e) { tf_e = e; tf_off = 0; tf_cur = -1; }
/* the caret blinks from the last change on: while it is written or moved it does not */
static int tf_lit(void) { return kb_tpmode || !((int)((now_ms() - tf_t0) / 530) & 1); }
static int tf_blink(void) { return tf_lit() != tf_was; }       /* 1: it is time to draw it again */
static int tf_wait(void) { return 531 - (int)fmod(now_ms() - tf_t0, 530); }      /* ms until then */

/* s, with the caret before its byte cur (-1: where tf_use's buffer has it) */
static void tf_draw(uint16_t *d, int x, int base, int w, const char *s, int cur, int size, uint16_t acc, int c0, int c1)
{
    const int len = (int)strlen(s), room = w - 2, full = tw_n(s, size, -1);
    if (cur < 0) cur = tf_e && tf_e->b == s ? tf_e->cur : len;
    if (cur < 0 || cur > len) cur = len;
    const int cx = tw_n(s, size, cur);
    if (cur != tf_cur || len != tf_len) { tf_cur = cur; tf_len = len; tf_t0 = now_ms(); }
    if (cx - tf_off < 12) tf_off = cx - 60;                    /* (it is not taken to the very edge: what comes next is seen too) */
    if (cx - tf_off > room - 12) tf_off = cx - room + 60;
    if (tf_off > full - room) tf_off = full - room;
    if (tf_off < 0) tf_off = 0;
    tf_x = x; tf_size = size;
    const int L = x - 4, R = x + w + 2, lm = tf_off > 0, rm = full - tf_off > w, F = 14; int c, pen = (x - tf_off) * 64;
    while ((pen >> 6) < R + size && (c = utf8_next(&s))) {
        struct glyph *g = glyph_get(c, size); if (!g) continue;
        const int gx = (pen >> 6) + g->xo, gy = base + g->yo; pen += g->adv;
        if (!g->bmp || gx >= R || gx + g->w <= L) continue;
        for (int yy = 0; yy < g->h; yy++) {
            const int dy = gy + yy; if (dy < c0 || dy >= c1 || dy < 0 || dy >= H) continue;
            uint16_t *row = d + dy * W; const uint8_t *m = g->bmp + yy * g->w;
            for (int xx = 0; xx < g->w; xx++) {
                const int dx = gx + xx; unsigned a = m[xx]; if (!a || dx < L || dx >= R || dx < 0 || dx >= W) continue;
                if (lm && dx < L + F) a = a * (unsigned)(dx - L) / F;
                if (rm && dx >= R - F) a = a * (unsigned)(R - 1 - dx) / F;
                row[dx] = mix565(0xFFFF, row[dx], a);
            }
        }
    }
    const int px = x + cx - tf_off - 1, y0 = base - size - 1, y1 = base + 5;      /* (in the middle of the gap) */
    tf_was = tf_lit();
    if (px < 0 || px + 2 > W || y0 < c0 || y1 > c1) return;
    if (tf_was) for (int y = y0; y < y1; y++) d[y * W + px] = d[y * W + px + 1] = acc;
    kb_caret(px, y0, y1);
}
/* the place between two letters of s, the line that was last drawn, that is nearest to px */
static int tf_at(const char *s, int px)
{
    int best = 0, bd = 1 << 30, w = 0; const char *p = s;
    for (;;) {
        const char *q = p; const int c = utf8_next(&q), at = abs(tf_x - tf_off + (w >> 6) - px);
        if (at < bd && !text_is_mark(c)) { bd = at; best = (int)(p - s); }
        if (!c) return best;
        struct glyph *g = glyph_get(c, tf_size); if (g) w += g->adv;
        p = q;
    }
}
/* the same place in another line with as many letters (a password and its dots) */
static int tf_same(const char *s, int at, const char *o)
{
    if (s == o) return at;
    const char *p = s, *q = o; while (p - s < at && utf8_next(&p) && utf8_next(&q)) {}
    return (int)(q - o);
}
