/* volpill.inc.c - ByOS's volume indicator: a capsule of glass next to the wheel.
 * It slides in from the edge of the screen on a spring, gets thicker while the wheel turns, gives like rubber when the wheel
 * goes on past an end and leaves the way it came. It is drawn straight on the frame that is being made (hud_overlay): what
 * is below is seen through it, whatever it is. Who presents it, and when, is hibyshell.c's business (hud_*).
 * Included after alert.inc.c. */
#define HP_X (W - 44)                    /* its corner of the screen: from this column to the edge, HUD_H rows from HUD_Y */
#define HP_TOP 45                        /* just under the status bar: as high as the wheel, and far from the keyboard */
#define HP_LEN 150
#define HP_GAP 6
#define HP_OUT 38                        /* px to the right of its place: out of sight */
#define HP_SH 10                         /* how far its shadow goes */
static struct spr hp_x, hp_w, hp_g;      /* px to the right of its place; how thick; how much longer (> 0: upwards) */

static void hud_poke(int up, int first)  /* a step of the wheel; first: it was not on the screen */
{
    if (first) { hp_x = spr_make(HP_OUT, 0, .42f, .68f); hp_w = spr_make(13, 22, .32f, .58f); hp_g = spr_make(0, 0, .36f, .42f); }
    spr_kind(&hp_x, .42f, .68f); hp_x.to = 0;
    if (up ? vol_guess >= 100 : vol_guess <= 0) { float v = hp_g.v + (up ? 190 : -190); hp_g.v = v > 300 ? 300 : v < -300 ? -300 : v; }
}
/* up to now; idle: ms since the last step of the wheel. 0: it has left */
static int hud_move(float dt, double idle)
{
    hp_w.to = idle < 450 ? 22 : 17;
    if (idle > 1400 && hp_x.to == 0) { spr_kind(&hp_x, .36f, 1); hp_x.to = HP_OUT; }
    spr_tick(&hp_x, dt, .05f); spr_tick(&hp_w, dt, .02f); spr_tick(&hp_g, dt, .05f);
    return !(hp_x.to > 0 && hp_x.x > HP_OUT - 3);
}
/* the speaker: 0 its body, 1 and 2 the waves. Coverage, 14 x 14 */
static uint8_t hp_ic[3][14 * 14];
static void hp_icons(void)
{
    for (int y = 0; y < 14; y++) for (int x = 0; x < 14; x++) {
        int n[3] = { 0, 0, 0 };
        for (int k = 0; k < 64; k++) {
            float px = x + ((k & 7) + .5f) / 8 - 7.4f, py = fabsf(y + ((k >> 3) + .5f) / 8 - 7), dx = px + 1.4f, q = sqrtf(dx * dx + py * py);
            if ((px >= -6 && px <= -3.4f && py <= 1.9f) || (px > -3.4f && px <= -.3f && py <= 1.9f + (px + 3.4f) * .97f)) n[0]++;
            if (dx > 0 && py < dx * .95f) { if (fabsf(q - 3.5f) < .65f) n[1]++; if (fabsf(q - 6.1f) < .65f) n[2]++; }
        }
        for (int i = 0; i < 3; i++) hp_ic[i][y * 14 + x] = (uint8_t)(n[i] * 255 / 64);
    }
}
#define HP_CW (44 / 4 + 1)
#define HP_CH (HUD_H / 4 + 1)
static void hud_pill(uint16_t *d)
{
    const float ag = fabsf(hp_g.x) > 9 ? 9 : fabsf(hp_g.x), w = hp_w.x - ag * .4f, r = w / 2, cx = W - HP_GAP + hp_x.x - r;
    const float y0 = HP_TOP - (hp_g.x > 0 ? ag : 0), y1 = HP_TOP + HP_LEN + (hp_g.x < 0 ? ag : 0), yf = y1 - (y1 - y0) * (float)hud_level;
    int xa = (int)floorf(cx - r) - HP_SH; if (xa < HP_X) xa = HP_X; if (xa >= W) return;
    if (!hp_ic[0][7 * 14 + 3]) hp_icons();
    /* what is below, softly blurred (squares of 4 px, 1-2-1 twice each way) and with the tone of the cards (alert.inc.c) */
    static int16_t c[2][HP_CH][HP_CW][3];
    for (int j = 0; j < HP_CH; j++) for (int i = 0; i < HP_CW; i++) {
        int R = 0, G = 0, B = 0, bx = HP_X + i * 4, by = HUD_Y + j * 4; if (bx > W - 4) bx = W - 4; if (by > H - 4) by = H - 4;
        for (int y = 0; y < 4; y++) { const uint16_t *s = d + (by + y) * W + bx + (y & 1); for (int x = 0; x < 4; x += 2) { unsigned q = s[x]; R += q >> 11; G += (q >> 5) & 63; B += q & 31; } }
        c[0][j][i][0] = (int16_t)(R * 4211 >> 8); c[0][j][i][1] = (int16_t)(G * 2072 >> 8); c[0][j][i][2] = (int16_t)(B * 4211 >> 8);      /* 0..4080 */
    }
    for (int pass = 0; pass < 2; pass++) {
        for (int j = 0; j < HP_CH; j++) for (int i = 0; i < HP_CW; i++) { int a = i ? i - 1 : 0, z = i < HP_CW - 1 ? i + 1 : i; for (int k = 0; k < 3; k++) c[1][j][i][k] = (int16_t)((c[0][j][a][k] + 2 * c[0][j][i][k] + c[0][j][z][k] + 2) >> 2); }
        for (int j = 0; j < HP_CH; j++) { int a = j ? j - 1 : 0, z = j < HP_CH - 1 ? j + 1 : j; for (int i = 0; i < HP_CW; i++) for (int k = 0; k < 3; k++) c[0][j][i][k] = (int16_t)((c[1][a][i][k] + 2 * c[1][j][i][k] + c[1][z][i][k] + 2) >> 2); }
    }
    static const int tint[3] = { 52 * 16, 52 * 16, 58 * 16 };
    for (int j = 0; j < HP_CH; j++) for (int i = 0; i < HP_CW; i++) for (int k = 0; k < 3; k++) { int v = c[0][j][i][k] * 128 >> 8; v += (tint[k] - v) * 11 >> 5; v += (4080 - v) * 3 >> 5; c[0][j][i][k] = (int16_t)v; }
    static const uint8_t dith[2][4] = { { 1, 9, 3, 11 }, { 13, 5, 15, 7 } };
    const float band = 6; int ya = (int)floorf(y0) - HP_SH, yb = (int)ceilf(y1) + HP_SH; if (ya < HUD_Y) ya = HUD_Y; if (yb > HUD_Y + HUD_H) yb = HUD_Y + HUD_H;
    for (int y = ya; y < yb; y++) {
        float py = y + .5f, dy = py < y0 + r ? py - y0 - r : py > y1 - r ? py - y1 + r : 0, fl = py - yf + .5f; if (fl < 0) fl = 0; if (fl > 1) fl = 1;
        const int F = (int)(fl * 243);
        uint16_t *o = d + y * W;
        for (int x = xa; x < W; x++) {
            float dx = x + .5f - cx, q = dy != 0 ? sqrtf(dx * dx + dy * dy) : fabsf(dx), dep = r - q, cov = dep + .5f;
            if (cov < 1) { float s = 1 + dep / HP_SH; if (dep > 0) s = 1; if (s <= 0) continue; int v = (int)(9 * s * s + .5f); if (v) o[x] = dim565(o[x], 32 - v); if (cov <= 0) continue; }
            else cov = 1;
            if (dep < 0) dep = 0;
            float nx = q > .01f ? dx / q : 0, ny = q > .01f ? dy / q : 0, u = dep < band ? 1 - dep / band : 0, m = 9 * u * u;
            /* bent at the edge: read from further inside */
            int sx = (int)((x + .5f - nx * m - HP_X - 2) * 64), sy = (int)((py - ny * m - HUD_Y - 2) * 64);
            if (sx < 0) sx = 0; if (sx > (HP_CW - 1) * 256 - 1) sx = (HP_CW - 1) * 256 - 1; if (sy < 0) sy = 0; if (sy > (HP_CH - 1) * 256 - 1) sy = (HP_CH - 1) * 256 - 1;
            const int16_t (*a)[3] = (const int16_t (*)[3])&c[0][sy >> 8][sx >> 8], (*b)[3] = (const int16_t (*)[3])&c[0][(sy >> 8) + 1][sx >> 8]; const int fx = sx & 255, fy = sy & 255;
            int l = (int)(gl_light(nx, ny) * gl_line(dep, band) * 165), t = dith[y & 1][x & 3], v[3]; if (l > 255) l = 255;
            for (int k = 0; k < 3; k++) {
                int e = (a[0][k] * (256 - fx) + a[1][k] * fx) >> 8, g = (b[0][k] * (256 - fx) + b[1][k] * fx) >> 8;
                e += (g - e) * fy >> 8; e += (4080 - e) * F >> 8; v[k] = e + ((4080 - e) * l >> 8);
            }
            int R = (v[0] + t * 8) >> 7, G = (v[1] + t * 4) >> 6, B = (v[2] + t * 8) >> 7;
            uint16_t p = (uint16_t)((R > 31 ? 31 : R) << 11 | (G > 63 ? 63 : G) << 5 | (B > 31 ? 31 : B));
            o[x] = cov >= .98f ? p : mix565(p, o[x], (unsigned)(cov * 255));
        }
    }
    /* the speaker, at the bottom: dark over the light, light over the glass. Its waves come and go with the level */
    float ka = (w - 12) / 4, gx = cx, gy = y1 - 14; if (ka <= 0) return; if (ka > 1) ka = 1;
    float wv[3] = { 1, ((float)hud_level - .004f) * 60, ((float)hud_level - .42f) * 14 }; for (int i = 1; i < 3; i++) wv[i] = wv[i] < 0 ? 0 : wv[i] > 1 ? 1 : wv[i];
    for (int y = (int)floorf(gy) - 8; y <= (int)gy + 8; y++) for (int x = (int)floorf(gx) - 8; x <= (int)gx + 8 && x < W; x++) {
        float u = x - gx + 7, v = y - gy + 7; int i = (int)floorf(u), j = (int)floorf(v); if (i < -1 || j < -1 || i > 13 || j > 13 || x < HP_X) continue;
        u -= i; v -= j; float s = 0;
        for (int k = 0; k < 3; k++) {
            #define HP_AT(a, b) ((a) < 0 || (b) < 0 || (a) > 13 || (b) > 13 ? 0 : hp_ic[k][(b) * 14 + (a)])
            if (wv[k] > 0) s += wv[k] * ((HP_AT(i, j) * (1 - u) + HP_AT(i + 1, j) * u) * (1 - v) + (HP_AT(i, j + 1) * (1 - u) + HP_AT(i + 1, j + 1) * u) * v);
            #undef HP_AT
        }
        if (s < 4) continue; if (s > 255) s = 255;
        float f = y + .5f - yf + .5f; f = f < 0 ? 0 : f > 1 ? 1 : f; int g = (int)(255 - f * 190);
        d[y * W + x] = mix565(rgb(g, g, g < 249 ? g + 6 : 255), d[y * W + x], (unsigned)(s * ka * .94f));
    }
}
