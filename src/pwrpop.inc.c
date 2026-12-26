/* pwrpop.inc.c - the power button held down: an iOS-style "Powering Off" window with HiBy's
 * countdown, instead of HiBy's own grey "Shutting down / 3" box (notice_second.dlg, made
 * invisible by hiby_dlgs_quiet). That box was redrawn by the player once a second straight into
 * the buffer on screen, so over any ByOS screen it flashed through on every tick.
 *
 * The button is read from its own input device (md-gpio-keys, KEY_POWER), never grabbed: the
 * player still gets it and still powers off at the end of its count; releasing the button
 * cancels both. syspop.inc.c presents the window (sp_kind 3) over any screen.
 * A ring empties while the player counts, with the seconds inside. */
#define PWR_COUNT 3                 /* the player counts 3, 2, 1 from the moment it shows its box */
static int pwr_fd = -2, pwr_down;
static double pwr_t0;

static void pwr_poll(void)
{
    if (pwr_fd == -2) {             /* find "md-gpio-keys" once (event0 on the R3 II) */
        pwr_fd = -1;
        for (int i = 0; i < 8 && pwr_fd < 0; i++) {
            char p[32], name[64] = ""; snprintf(p, sizeof p, "/dev/input/event%d", i);
            int f = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC); if (f < 0) continue;
            if (ioctl(f, EVIOCGNAME(sizeof name), name) >= 0 && strstr(name, "gpio-keys")) pwr_fd = f; else close(f);
        }
    }
    if (pwr_fd < 0) return;
    struct input_event ev[16]; ssize_t n;
    while ((n = read(pwr_fd, ev, sizeof ev)) > 0)
        for (int i = 0; i < n / (ssize_t)sizeof ev[0]; i++)
            if (ev[i].type == EV_KEY && ev[i].code == KEY_POWER) {
                if (ev[i].value == 1 && !pwr_down) { pwr_down = 1; pwr_t0 = now_ms(); }
                else if (ev[i].value == 0) pwr_down = 0;
            }
}
/* a short press (screen off/on) never shows the window */
static int pwr_popup_needed(void) { pwr_poll(); return pwr_down && now_ms() - pwr_t0 > 350; }
static void pwr_popup_ack(void) {}
static int pwr_over(void) { pwr_poll(); return pwr_down ? 0 : -1; }

#define PW_W 220
#define PW_H 200
#define PW_BOX { (PW_W - 104) / 2, 14, 104, 104 }                /* the ring */
static void pwr_size(struct gcard *c) { c->w = PW_W; c->h = PW_H; c->r = 40; }
/* a glyph of power: a ring open at the top and a bar */
static void pwr_glyph(uint16_t *d, float cx, float cy, float r, uint16_t col)
{
    for (float k = 0; k < 6.2832f; k += 0.035f) if (k < 4.15f || k > 5.27f) fill_circle(d, cx + cosf(k) * r, cy + sinf(k) * r, r * .107f, col, 255);
    fill_rrect(d, (int)cx - 2, (int)(cy - r * 1.4f), 4, (int)(r * 1.2f), 2, col, 255);
}
static void pwr_paint(uint16_t *d, const struct gcard *c)
{
    const char *t = tr("Apagando"); int z = text_fit(t, 18, c->w - 28), w = tw_n(t, z, -1); text_bold(d, c->x + (c->w - w) / 2, c->y + 146, t, z, 0xFFFF, c->w - 24);
    const int wc = wrap_cw; wrap_cw = c->w - 36; draw_wrapped(d, c->x + 18, c->y + 154, c->w - 36, tr("Suelta el botón para cancelar"), 13, CARD_SUB, 17, 1); wrap_cw = wc;
}
static int pwr_live(uint16_t *d, const struct gcard *c)
{
    float u = (float)((now_ms() - pwr_t0 - 350) / (PWR_COUNT * 1000.)); if (u < 0) u = 0; if (u > 1) u = 1;
    const float cx = c->x + c->w / 2.f, cy = c->y + 66; const int y0 = bu_y0, y1 = bu_y1; bu_y0 = 0; bu_y1 = H;
    bu_arc_a(d, cx, cy, 44, 8, 0, 6.2832f, 0xFFFF, .17f);
    if (u < .995f) bu_arc(d, cx, cy, 44, 8, 0, 6.2832f * (1 - u), rgb(255, 69, 58));
    bu_y0 = y0; bu_y1 = y1;
    int left = PWR_COUNT - (int)(u * PWR_COUNT); if (left < 1) left = 1;
    char s[8]; snprintf(s, sizeof s, "%d", left); int w = tw_n(s, 38, -1); draw_text(d, (int)(cx - w / 2.f + .5f), (int)cy + 14, s, 38, 0xFFFF, 0, 0, H);
    return 1;
}
