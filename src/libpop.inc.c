/* libpop.inc.c - aviso del sistema "Actualizando la biblioteca" (iOS), en lugar del dialogo negro
 * a pantalla completa de HiBy. Lo presenta syspop.inc.c como la tarjeta de los auriculares: sube
 * desde abajo sobre cualquier pantalla y se queda mientras dure el escaneo (st->lib_scan, lo vigila
 * la libreria); al acabar dice "Biblioteca actualizada" 2,5 s y se va (tocarla entonces abre Musica).
 * La X o empujarla hacia abajo la cierran (el escaneo sigue) y ese escaneo ya no la vuelve a mostrar;
 * si la quita un aviso mas urgente, vuelve despues. No estorba: el inicio y las apps siguen usandose. */
#define LP_H 92
static uint32_t lp_seq_dismissed = 0xffffffffu, lp_seq_shown = 0xffffffffu;
static double lp_t0, lp_done_t, lp_force_t;
static int lp_saw_scan;

/* el shell acaba de pedir un escaneo (ajustes o descargas): mostrarlo ya, aunque el reproductor
 * tarde en empezar o acabe antes de que la libreria lo vea (cada 0,7 s) */
static void lib_popup_force(void) { lp_force_t = now_ms(); }
static int lib_popup_needed(void)
{
    if (lp_force_t && now_ms() - lp_force_t < 3000) return 1;
    return st->lib_scan && st->lib_scan_seq != lp_seq_dismissed && st->lib_scan_seq != lp_seq_shown;
}
static void lib_popup_ack(void)
{
    lp_force_t = 0; lp_seq_shown = st->lib_scan_seq; lp_saw_scan = st->lib_scan;
    static uint32_t of; if (!lp_t0 || of != lp_seq_shown || !lp_saw_scan) { of = lp_seq_shown; lp_t0 = now_ms(); }      /* back after another notice: it goes on counting */
    lp_done_t = 0;
}
static void lib_popup_dismiss(void)
{
    lp_seq_dismissed = lp_saw_scan ? lp_seq_shown : lp_seq_shown + 1;   /* sin empezar aun: el que viene */
}
/* 1 cuando ya toca cerrarlo (escaneo acabado y "actualizada" visto 2,5 s) */
static int lib_popup_expired(void)
{
    if (st->lib_scan) { lp_saw_scan = 1; lp_seq_shown = st->lib_scan_seq; return 0; }
    if (!lp_saw_scan && now_ms() - lp_t0 < 3000) return 0;        /* pedido, aun sin empezar */
    if (!lp_done_t) lp_done_t = now_ms();
    return now_ms() - lp_done_t > 2500;
}
static void lib_popup_again(void) { lp_seq_shown = 0xffffffffu; }
static int lib_over(void)
{
    static int was; if (lib_popup_expired()) return -1;
    int done = lp_done_t > 0; if (done == was) return 0;
    was = done; return 1;
}
static void lib_size(struct gcard *c) { c->w = W - 16; c->h = LP_H; c->r = 30; }
static void lib_paint(uint16_t *d, const struct gcard *c)
{
    const int x = c->x + 80, y = c->y, w = c->w - 80 - 46, done = lp_done_t > 0;
    int a = app_by_id("music"); if (a >= 0) blit_scaled(d, &apps[a].icon[2], c->x + 18, y + 22, 48, 48, 255);
    const char *t = done ? tr("Biblioteca actualizada") : tr("Actualizando la biblioteca");
    text_bold(d, x, y + 37, t, text_fit(t, 16, w), 0xFFFF, w);
    if (done) draw_text(d, x, y + 57, tr("Ya puedes verla en Música"), 13, CARD_SUB, w + 30, 0, H);
    fill_rrect(d, x, y + 70, c->w - 80 - 24, 5, 2.5f, done ? rgb(48, 209, 88) : 0xFFFF, done ? 255 : 46);
    card_cross(d, c->x + c->w - 27, y + 27);
}
static int lib_live(uint16_t *d, const struct gcard *c)      /* the seconds, and a stretch that runs along the bar */
{
    if (lp_done_t > 0) return 0;
    double t = now_ms(); const int x = c->x + 80, bw = c->w - 80 - 24; char sub[80];
    int s = (int)((t - lp_t0) / 1000); snprintf(sub, sizeof sub, s < 60 ? "%s · %d s" : "%s · %d:%02d", tr("Buscando música nueva"), s < 60 ? s : s / 60, s % 60);
    draw_text(d, x, c->y + 57, sub, text_fit(sub, 13, bw), CARD_SUB, bw, 0, H);
    double p = fmod((t - lp_t0) / 1500.0, 1.0); p = p * p * (3 - 2 * p);
    int sw = bw / 3, sx = x - sw + (int)((bw + sw) * p), a = sx < x ? x : sx, b = sx + sw > x + bw ? x + bw : sx + sw;
    if (b - a >= 5) fill_rrect(d, a, c->y + 70, b - a, 5, 2.5f, rgb(10, 132, 255), 255);
    return 45;
}
static int lib_tap(int x, int y)
{
    if (x > W - 16 - 54 && y < 54) return 1;
    if (lp_done_t > 0) { sp_go(-1); return 1; }
    return sp_cap;                                       /* over a HiBy screen, any touch gives it back */
}
