/* dlgpop.inc.c - HiBy's own dialogs drawn as ByOS alerts and small notices of glass, on any screen.
 *
 * Which dialog: the library logs every .dlg the player opens (st->vlog, note_view in
 * hibymod_disp.c). A watched one is then confirmed in HiBy's frame (fr1) by its own pixels (the
 * black page with grey Cancel / blue OK, or its grey box), so a wrong guess never draws a sheet
 * over the wrong screen: without that confirmation nothing changes and HiBy's dialog is shown as
 * before (hiby_modal_tick). notice_second.dlg is invisible in the ByOS theme (pwrpop.inc.c): it is
 * only turned into "Battery low" when the power button is not held and the battery is low.
 *
 * Never a frame of the stock dialog: over ByOS screens the shell already owns the panel (capture)
 * and HiBy's dialog stays underneath. Over HiBy's own screens the library freezes the panel when
 * the player opens a watched dialog, before its first frame (dlg_watch / dlg_holds, hm_shared.h);
 * the sheet is drawn over that frozen screen and the panel is given back ('R') only once the
 * dialog is gone from HiBy's frame.
 *
 * Answers: the sheet's buttons tap HiBy's own buttons (inj_tap), only while its dialog is still
 * there. Texts HiBy builds at run time (confirm.dlg messages, notice.dlg, the song name, the
 * countdowns) are lifted from its frame: its white text becomes the sheet's text (alpha mask).
 * syspop.inc.c presents it (sp_kind 4). Off: /usr/data/hibymod/no_hibydlg. */
static int sp_kind;                    /* syspop.inc.c (presents the sheet as its kind 4) */
enum { HD_CONFIRM, HD_PWRSAVE, HD_LINEOUT, HD_NOTICE, HD_NOSUPPORT, HD_WORKING, HD_SHUTDOWN, HD_LOWBATT, HD_N };
struct hd_def {
    const char *file;                   /* the player's dialog file (as the library logs it) */
    int hold;                           /* the library freezes the panel before it shows */
    int sig;                            /* 0 none, 1 confirm family (is_hiby_modal), 2 grey box, 3 grey box on a black page,
                                         * 4 only its Cancel / OK (its text may fill the page) */
    short bx0, by0, bx1, by1;           /* grey box (0x1C1C1E), screen coordinates */
    short lx0, ly0, lx1, ly1;           /* rows lifted into the sheet (0 = none) */
    short t0x, t0y, t1x, t1y;           /* taps on HiBy's buttons for the left / right button */
};
#ifdef HM_MODEL_R1
/* HiBy R1 V2.0 (logical 320x533, dark theme, measured in the VM): the confirm family has its
 * buttons across the bottom (rows 473-533, taps at 503) and its text in rows ~173-273; power save
 * is the same page (Cancel left 0x757575, OK right 0x009FF6) with its countdown at rows 247-287
 * (theme2 layout y 370-430). The grey boxes are 0x18E3 (0x1C1C1E) on black:
 *   notice.dlg          x 33-286, y 187-346 (Qobuz login "The username cannot be empty")
 *   song_nosupport.dlg  x 13-306, y 150-349, song name in rows 152-215; a tap inside closes it
 *                       (HiBy also closes it by itself after ~3 s and plays the next song)
 *   data_dealing.dlg    x 13-306, y 177-349 (Files, multi-select Delete: "Working...Please wait")
 *   shutdown_timer.dlg  its theme2 layout's box (the same as data_dealing), the count in rows
 *                       270-292. NOT seen in the VM: the sleep timer's end is confirm.dlg on the R1
 *                       ("Sleep timer reached.  Shut down?" + a count 10..1, Cancel / OK, then the
 *                       R1 powers off), which HD_CONFIRM already turns into a ByOS alert. */
static const struct hd_def hd_defs[HD_N] = {
    [HD_CONFIRM]   = { "confirm.dlg", 1, 1, 0, 0, 0, 0, 4, 160, 316, 290, 80, 503, 240, 503 },
    [HD_PWRSAVE]   = { "power_save_shutdown_timer.dlg", 1, 1, 0, 0, 0, 0, 4, 246, 316, 288, 240, 503, 80, 503 },
    [HD_LINEOUT]   = { "output_select.dlg", 1, 4, 0, 0, 0, 0, 0, 0, 0, 0, 80, 503, 240, 503 },
    [HD_NOTICE]    = { "notice.dlg", 1, 2, 33, 187, 287, 347, 35, 189, 285, 345, 0, 0, 0, 0 },
    [HD_NOSUPPORT] = { "song_nosupport.dlg", 1, 3, 13, 150, 307, 350, 15, 152, 305, 216, 160, 250, 0, 0 },
    [HD_WORKING]   = { "data_dealing.dlg", 1, 3, 13, 177, 307, 350, 0, 0, 0, 0, 0, 0, 0, 0 },
    [HD_SHUTDOWN]  = { "shutdown_timer.dlg", 1, 3, 13, 177, 307, 350, 16, 268, 304, 294, 0, 0, 0, 0 },
    [HD_LOWBATT]   = { "notice_second.dlg", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
};
#else
static const struct hd_def hd_defs[HD_N] = {
    [HD_CONFIRM]   = { "confirm.dlg", 1, 1, 0, 0, 0, 0, 4, 160, 316, 262, 80, 448, 240, 448 },
    [HD_PWRSAVE]   = { "power_save_shutdown_timer.dlg", 1, 1, 0, 0, 0, 0, 4, 206, 316, 252, 240, 448, 80, 448 },
    [HD_LINEOUT]   = { "output_select.dlg", 1, 4, 0, 0, 0, 0, 0, 0, 0, 0, 80, 448, 240, 448 },
    [HD_NOTICE]    = { "notice.dlg", 1, 2, 30, 151, 290, 329, 34, 155, 286, 325, 0, 0, 0, 0 },
    [HD_NOSUPPORT] = { "song_nosupport.dlg", 1, 3, 20, 120, 300, 340, 22, 134, 298, 194, 160, 230, 0, 0 },
    [HD_WORKING]   = { "data_dealing.dlg", 1, 3, 10, 125, 310, 325, 0, 0, 0, 0, 0, 0, 0, 0 },
    [HD_SHUTDOWN]  = { "shutdown_timer.dlg", 1, 3, 10, 163, 310, 363, 14, 259, 306, 307, 0, 0, 0, 0 },
    [HD_LOWBATT]   = { "notice_second.dlg", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
};
#endif
static int hd_off = -1, hd_k = -1, hd_cand = -1, hd_held, hd_batt, hd_miss, hd_suppress;
static uint32_t hd_vseq, hd_holds_seen, hd_lift_frames = ~0u, hd_miss_frames;
static double hd_cand_t, hd_hold_t, hd_t0;
#define HD_MKW 312
#define HD_MKH 180
static uint8_t hd_mk[HD_MKW * HD_MKH];  /* lifted text: alpha, hd_mw x hd_mh (given back when closed) */
static int hd_mw, hd_mh;

static void hd_init(void)
{
    hd_off = !access("/usr/data/hibymod/no_hibydlg", F_OK);
    hd_vseq = st->vlog_seq; hd_holds_seen = st->dlg_holds;
    char w[sizeof st->dlg_watch] = "|"; size_t n = 1;
    for (int k = 0; k < HD_N && !hd_off; k++) {
        if (!hd_defs[k].hold) continue;
        size_t l = strlen(hd_defs[k].file);
        if (n + l + 2 > sizeof w) break;
        memcpy(w + n, hd_defs[k].file, l); n += l; w[n++] = '|'; w[n] = 0;
    }
    if (hd_off) w[0] = 0;
    memcpy((char *)st->dlg_watch, w, sizeof w);
    lg("dialogos de HiBy: %s", hd_off ? "los de HiBy (no_hibydlg)" : "hojas de ByOS");
}
static int hd_find(const char *name)
{
    for (int k = 0; k < HD_N; k++) if (!strcmp(name, hd_defs[k].file)) return k;
    return -1;
}
/* the dialog k in HiBy's frame (its own pixels) */
static int hd_sig(int k, const uint16_t *img)
{
    const struct hd_def *d = &hd_defs[k];
    if (d->sig == 1) return is_hiby_modal(img);
    if (d->sig == 4) return px_near(img[SK_MODAL_Y0 * W + 308], 0x04FE) && px_near(img[SK_MODAL_Y0 * W + 12], SK_MODAL_GREY) && px_near(img[SK_MODAL_Y1 * W + 300], 0x04FE) && px_near(img[SK_MODAL_Y1 * W + 20], SK_MODAL_GREY);
    if (d->sig < 2) return 0;
    const int pt[4][2] = { { d->bx0 + 4, d->by0 + 4 }, { d->bx1 - 5, d->by0 + 4 }, { d->bx0 + 4, d->by1 - 5 }, { d->bx1 - 5, d->by1 - 5 } };
    for (int i = 0; i < 4; i++) if (!px_near(img[pt[i][1] * W + pt[i][0]], 0x18E3)) return 0;
    int my = (d->by0 + d->by1) / 2;
    if (d->sig == 2 && (px_near(img[my * W + d->bx0 - 6], 0x18E3) || px_near(img[my * W + d->bx1 + 5], 0x18E3))) return 0;   /* a bigger grey box (song_nosupport, data_dealing) */
    if (d->sig == 3) {                  /* the rest of the page is black */
        if (lum(img[my * W + d->bx0 - 6]) > 24 || lum(img[my * W + d->bx1 + 5]) > 24) return 0;
        if (lum(img[(d->by1 + 30) * W + 160]) > 24 || lum(img[(d->by0 - 30) * W + 160]) > 24) return 0;
#ifdef HM_MODEL_R1
        /* R1: its boxes span x 13-306 like the pull-down's cards, the Music tiles and Now Playing's
         * panels (all near 0x18E3): the box is also solid in the middle of its sides, at the top and
         * bottom centre and across y 233 (the pull-down's gap). Checked on the stock screenshots. */
        const int in[6][2] = { { d->bx0 + 4, my }, { d->bx1 - 5, my }, { 160, d->by0 + 4 }, { 160, d->by1 - 5 }, { 40, 233 }, { 280, 233 } };
        for (int i = 0; i < 6; i++) if (!px_near(img[in[i][1] * W + in[i][0]], 0x18E3)) return 0;
        if (!has_statusbar(img)) return 0;   /* the boot logo's grey page */
#endif
    }
    return 1;
}
/* HiBy's white text in [lx0,lx1)x[ly0,ly1) of its frame as alpha, cropped to the text. Read
 * under fr1_seq (never half a frame); a mask with nothing in it leaves hd_mw = 0. */
static void hd_lift(int k)
{
    const struct hd_def *d = &hd_defs[k];
    hd_mw = hd_mh = 0;
    if (!d->lx1) return;
    int w = d->lx1 - d->lx0, h = d->ly1 - d->ly0;
    if (w > HD_MKW) w = HD_MKW;
    if (h > HD_MKH) h = HD_MKH;
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int tries = 0; tries < 20; tries++) {
        uint32_t q = st->fr1_seq;
        if (q & 1) { usleep(250); continue; }
        __sync_synchronize();
        x0 = w; y0 = h; x1 = -1; y1 = -1;
        for (int y = 0; y < h; y++) {
            const uint16_t *s = fr1 + (size_t)(d->ly0 + y) * W + d->lx0; uint8_t *m = hd_mk + y * w;
            for (int x = 0; x < w; x++) {
                int l = lum(s[x]), a = l <= 40 ? 0 : l >= 230 ? 255 : (l - 40) * 255 / 190;
                m[x] = (uint8_t)a;
                if (a > 60) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
            }
        }
        __sync_synchronize();
        if (st->fr1_seq == q) break;
    }
    if (x1 < 0) return;
    /* crop in place (rows move up and left: never over a row still to be read) */
    x0 = x0 > 1 ? x0 - 2 : 0; y0 = y0 > 1 ? y0 - 2 : 0; x1 = x1 + 2 < w ? x1 + 2 : w - 1; y1 = y1 + 2 < h ? y1 + 2 : h - 1;
    int cw = x1 - x0 + 1, ch = y1 - y0 + 1;
    for (int y = 0; y < ch; y++) memmove(hd_mk + y * cw, hd_mk + (y0 + y) * w + x0, (size_t)cw);
    hd_mw = cw; hd_mh = ch;
    hd_lift_frames = st->frames;
}
/* the mask scaled by f (box filter) at (x, y), colour col, alpha also * a/255 */
static void hd_mask_draw(uint16_t *dst, int x, int y, float f, uint16_t col, int a)
{
    if (!hd_mw) return;
    int dw = (int)(hd_mw * f + .5f), dh = (int)(hd_mh * f + .5f);
    for (int yy = 0; yy < dh; yy++) {
        int py = y + yy; if (py < 0 || py >= H) continue;
        int sy0 = (int)(yy / f), sy1 = (int)((yy + 1) / f); if (sy1 <= sy0) sy1 = sy0 + 1; if (sy1 > hd_mh) sy1 = hd_mh;
        for (int xx = 0; xx < dw; xx++) {
            int px = x + xx; if (px < 0 || px >= W) continue;
            int sx0 = (int)(xx / f), sx1 = (int)((xx + 1) / f); if (sx1 <= sx0) sx1 = sx0 + 1; if (sx1 > hd_mw) sx1 = hd_mw;
            int s = 0, n = 0;
            for (int sy = sy0; sy < sy1; sy++) for (int sx = sx0; sx < sx1; sx++) { s += hd_mk[sy * hd_mw + sx]; n++; }
            int al = n ? s / n * a / 255 : 0;
            if (al > 4) dst[py * W + px] = blend565(dst[py * W + px], col, (al * 32 + 127) / 255);
        }
    }
}
static int hd_batt_now(int *chg)
{
    int b = sysfs_get("/sys/class/power_supply/battery/capacity", -1);
    char s[24] = ""; int f = open("/sys/class/power_supply/battery/status", O_RDONLY | O_CLOEXEC);
    if (f >= 0) { int n = (int)read(f, s, sizeof s - 1); if (n > 0) s[n] = 0; close(f); }
    *chg = !strncmp(s, "Charging", 8) || !strncmp(s, "Full", 4);
    return b;
}
/* new entries in the library's view log, and holds it made */
static void hd_poll(void)
{
    if (hd_off < 0) hd_init();
    if (hd_off) return;
    uint32_t s = st->vlog_seq;
    if (s - hd_vseq > HM_VLOG) hd_vseq = s - HM_VLOG;
    for (; hd_vseq != s; hd_vseq++) {
        char n[40]; memcpy(n, (const char *)st->vlog[hd_vseq % HM_VLOG], sizeof n); n[39] = 0;
        int k = hd_find(n);
        if (k >= 0) { hd_cand = k; hd_cand_t = now_ms(); }
    }
    if (st->dlg_holds != hd_holds_seen) { hd_holds_seen = st->dlg_holds; hd_held = 1; hd_hold_t = now_ms(); lg("dialogo de HiBy: la libreria congelo el panel"); }
}
/* a watched dialog was just opened or its sheet is up: HiBy's own screen handling stays out */
static int hd_busy(void)
{
    hd_poll();
    if (hd_suppress && !hd_sig(HD_NOSUPPORT, fr1)) hd_suppress = 0;
    return hd_suppress || hd_held || (hd_cand >= 0 && now_ms() - hd_cand_t < 1500) || (sp_on && sp_kind == 4);
}
static int hd_popup_needed(void)
{
    hd_poll();
    if (hd_off) { hd_suppress = 0; return 0; }
    double t = now_ms();
    if (hd_suppress && !hd_sig(HD_NOSUPPORT, fr1)) hd_suppress = 0;
    if (hd_cand >= 0 && t - hd_cand_t > 1500) { lg("dialogo de HiBy %s: no se vio (se deja el suyo)", hd_defs[hd_cand].file); hd_cand = -1; }
    if (hd_cand < 0) {
        if (hd_suppress) return 0;
        /* the library froze the panel but no dialog of ours showed up: give it back */
        if (hd_held && !sp_on && t - hd_hold_t > 500) {
            hd_held = 0;
            if (st->capture && !launcher_on) { cmd('R'); lg("dialogo de HiBy: panel devuelto (no era uno de los nuestros)"); }
        }
        return 0;
    }
    if (hd_cand == HD_LOWBATT) {
        pwr_poll();
        int chg, b = hd_batt_now(&chg);
        if (pwr_down || (pwr_t0 > 0 && t - pwr_t0 < 6000) || b < 0 || b > 20 || chg) { hd_cand = -1; return 0; }
        hd_batt = b; return 1;
    }
    if (hd_cand == HD_NOSUPPORT && ra_end_kind && hd_sig(hd_cand, fr1)) {
        /* la radio ha llegado a su tope o al final de la emision: el reproductor ve un EOF
         * antes del tamano virtual y abre su "no se puede reproducir"; se responde OK y se
         * deja que la app muestre su final limpio en vez de una hoja de error */
        const struct hd_def *d = &hd_defs[HD_NOSUPPORT];
        inj_tap(d->t0x, d->t0y);
        hd_cand = -1; hd_suppress = 1;
        lg("dialogo de HiBy %s: OK automatico (final de la radio)", d->file);
        return 0;
    }
    return hd_sig(hd_cand, fr1);
}
static void hd_popup_ack(void)
{
    hd_k = hd_cand; hd_cand = -1; hd_t0 = now_ms(); hd_miss = 0;
    if (hd_k >= 0) hd_lift(hd_k);
    lg("dialogo de HiBy %s: hoja de ByOS", hd_k >= 0 ? hd_defs[hd_k].file : "?");
}
/* HiBy's dialog went away by itself (timer, the player answered it): two looks on new frames */
static int hd_popup_expired(void)
{
    if (hd_k < 0) return 1;
    double t = now_ms();
    if (hd_k == HD_LOWBATT) return t - hd_t0 > (hd_batt <= 3 ? 8000 : 6000);
    if (hd_sig(hd_k, fr1)) { hd_miss = 0; return 0; }
    if (!hd_miss || st->frames != hd_miss_frames) { hd_miss++; hd_miss_frames = st->frames; }
    return hd_miss >= 2;
}
/* before giving the panel back: wait (max 700 ms) for HiBy to take its dialog away */
static void hd_finish_wait(void)
{
    if (hd_k < 0 || !hd_defs[hd_k].sig) return;
    double t = now_ms();
    while (hd_sig(hd_k, fr1) && now_ms() - t < 700) { msleep(10); st->shell_beat++; }
}
static void hd_release(void) { hd_k = -1; hd_mw = hd_mh = 0; drop_pages(hd_mk, sizeof hd_mk); }

/* ---- the sheet */
#define HD_AW 270
#define HD_BH 44
static int hd_style(void) { return hd_k == HD_NOTICE || hd_k == HD_WORKING || hd_k == HD_SHUTDOWN; }   /* 1 = HUD (no buttons) */
static const char *hd_title(void)
{
    switch (hd_k) {
    case HD_PWRSAVE: return tr("Apagado por inactividad");
    case HD_LINEOUT: return tr("¿Usar la salida de línea?");
    case HD_NOSUPPORT: return tr("No se puede reproducir");
    case HD_LOWBATT: return tr(hd_batt <= 3 ? "Batería agotada" : "Batería baja");
    }
    return 0;
}
static const char *hd_msg(char *b, int n)
{
    switch (hd_k) {
    case HD_PWRSAVE: return tr("El HiBy lleva un rato sin usarse y se apagará para ahorrar batería.");
    case HD_LINEOUT: return tr("La salida de línea da el volumen al máximo. Quita los auriculares y conecta un amplificador antes de seguir.");
    case HD_NOSUPPORT: return tr("El formato no es compatible o el archivo está dañado.");
    case HD_LOWBATT:
        if (hd_batt <= 3) return tr("El HiBy se va a apagar. Conéctalo para cargarlo.");
        snprintf(b, n, tr("Queda un %d %% de batería. Conecta el cargador."), hd_batt); return b;
    }
    return 0;
}
static void hd_buttons(const char **b0, const char **b1, int *red)
{
    *b0 = *b1 = 0; *red = 0;
    switch (hd_k) {
    case HD_CONFIRM: *b0 = tr("Cancelar"); *b1 = tr("Aceptar"); break;
    case HD_PWRSAVE: *b0 = tr("Apagar"); *b1 = tr("No apagar"); *red = 1; break;
    case HD_LINEOUT: *b0 = tr("Cancelar"); *b1 = tr("Continuar"); *red = 2; break;
    case HD_NOSUPPORT: *b0 = "OK"; break;
    case HD_LOWBATT: if (hd_batt > 3) *b0 = "OK"; break;
    }
}
/* the lifted text: HiBy writes it at 18 px, the body of an alert is 14 */
static float hd_lift_f(int maxw)
{
    float f = hd_k == HD_PWRSAVE || hd_k == HD_SHUTDOWN ? 1.f : .82f;
    if (hd_mw * f > maxw) f = (float)maxw / hd_mw;
    return f;
}
static void hd_batt_glyph(uint16_t *d, int x, int cy)      /* a battery, 48 px from x, nearly empty */
{
    fill_rrect(d, x, cy - 12, 43, 24, 7, 0xFFFF, 110);
    fill_rrect(d, x + 2, cy - 10, 39, 20, 5, rgb(30, 30, 34), 255);
    fill_rrect(d, x + 45, cy - 4, 3, 8, 1.5f, 0xFFFF, 110);
    int fw = 35 * (hd_batt < 4 ? 4 : hd_batt) / 100; if (fw < 5) fw = 5;
    fill_rrect(d, x + 4, cy - 8, fw, 16, 3, rgb(255, 69, 58), 255);
}
/* an alert: what HiBy only knows when it opens it (its message, a song's name, a countdown) is its own text, lifted */
static void hd_extra(uint16_t *d, const struct al *a)
{
    const int x = a->c.x + AL_PAD, w = AL_W - 2 * AL_PAD;
    if (hd_k == HD_LOWBATT) hd_batt_glyph(d, x, a->y_top + 14);
    if (!hd_mw) return;
    const float f = hd_lift_f(w); const int lines = hd_mh > 34;       /* several lines: HiBy centres them, one over another */
    hd_mask_draw(d, lines ? a->c.x + (a->c.w - (int)(hd_mw * f)) / 2 : x, hd_k == HD_PWRSAVE ? a->y_foot + 10 : a->y_mid + (a->title ? 7 : 2), f,
                 hd_k == HD_PWRSAVE ? rgb(255, 159, 10) : hd_k == HD_CONFIRM ? 0xFFFF : CARD_SUB, 255);
}
static struct al *hd_alert(void)
{
    static struct al a; static char mb[200]; int red; const char *b0, *b1;
    if (hd_k < 0 || hd_style()) return 0;
    hd_buttons(&b0, &b1, &red); const int lh = hd_mw ? (int)(hd_mh * hd_lift_f(AL_W - 2 * AL_PAD) + .5f) : 0;
    a = (struct al){ .title = hd_title(), .msg = hd_msg(mb, sizeof mb), .b = { b0, b1 }, .nb = (b0 != 0) + (b1 != 0), .red = (unsigned)red,
                     .top = hd_k == HD_LOWBATT ? 38 : 0, .extra = hd_extra };
    if (lh && hd_k == HD_PWRSAVE) a.foot = lh + 12; else if (lh) a.mid = lh + (a.title ? 10 : 6);
    return &a;
}
/* a small notice without buttons: what HiBy says for a moment, work in progress, the end of the sleep timer */
static void hd_size(struct gcard *c)
{
    if (hd_k == HD_WORKING) { c->w = 160; c->h = 136; c->r = 36; }
    else if (hd_k == HD_SHUTDOWN) { c->w = 220; c->h = 180; c->r = 40; }
    else { const float f = hd_lift_f(W - 72); c->w = hd_mw ? (int)(hd_mw * f) + 48 : 160; if (c->w < 120) c->w = 120; c->h = hd_mw ? (int)(hd_mh * f) + 38 : 80; c->r = c->h < 64 ? c->h / 2.f : 30; }
}
static void hd_paint(uint16_t *d, const struct gcard *c)
{
    if (hd_k == HD_WORKING) { const char *s = tr("Un momento…"); int z = text_fit(s, 15, c->w - 24), w = tw_n(s, z, -1); draw_text(d, c->x + (c->w - w) / 2, c->y + 110, s, z, 0xFFFF, c->w - 20, 0, H); return; }
    if (hd_k == HD_SHUTDOWN) {
        pwr_glyph(d, c->x + c->w / 2.f, c->y + 54, 20, 0xFFFF);
        const char *s = tr("Apagando"); int z = text_fit(s, 18, c->w - 28), w = tw_n(s, z, -1); text_bold(d, c->x + (c->w - w) / 2, c->y + 112, s, z, 0xFFFF, c->w - 24);
        if (hd_mw) { float f = hd_lift_f(c->w - 28); hd_mask_draw(d, c->x + (c->w - (int)(hd_mw * f)) / 2, c->y + 128, f, 0xFFFF, 255); }
        return;
    }
    if (hd_mw) { const float f = hd_lift_f(W - 72); hd_mask_draw(d, c->x + (c->w - (int)(hd_mw * f)) / 2, c->y + (c->h - (int)(hd_mh * f)) / 2, f, 0xFFFF, 255); }
}
#define HD_BOX { 56, 28, 48, 48 }
static int hd_live(uint16_t *d, const struct gcard *c)     /* iOS's activity indicator: 12 spokes, one turn a second */
{
    if (hd_k != HD_WORKING) return 0;
    const float cx = c->x + c->w / 2.f, cy = c->y + 52, r = 19; const int ph = (int)(now_ms() / 83) % 12;
    for (int i = 0; i < 12; i++) {
        float an = i * 0.5235988f - 1.5707963f, cs = cosf(an), sn = sinf(an); int age = (ph - i + 12) % 12, k = 255 - age * 18; if (k < 60) k = 60;
        for (float q = r * .52f; q <= r; q += .8f) fill_circle(d, cx + cs * q, cy + sn * q, 1.7f, 0xFFFF, k);
    }
    return 83;
}
static int hd_over(void)
{
    if (hd_popup_expired()) return -1;
    static double t; static uint32_t was;                 /* countdowns, names that scroll: ten times a second at most */
    if (hd_k < 0 || !hd_defs[hd_k].lx1 || st->frames == hd_lift_frames || now_ms() - t < 100 || !hd_sig(hd_k, fr1)) return 0;
    t = now_ms(); hd_lift(hd_k);
    uint32_t h = 2166136261u; for (int i = 0; i < hd_mw * hd_mh; i++) h = (h ^ hd_mk[i]) * 16777619u; h ^= (uint32_t)(hd_mw << 12 ^ hd_mh);
    if (h == was) return 0;
    was = h; return 1;
}
/* a button: HiBy's own is tapped (if its dialog is still there). Returns 1 to close the sheet */
static int hd_popup_tap(int hit)
{
    if (hd_k < 0) return 1;
    if (hit != 1 && hit != 2) return 0;
    const struct hd_def *d = &hd_defs[hd_k];
    int x = hit == 1 ? d->t0x : d->t1x, y = hit == 1 ? d->t0y : d->t1y;
    if (x && hd_sig(hd_k, fr1)) { inj_tap(x, y); lg("dialogo de HiBy %s: boton %d -> (%d,%d)", d->file, hit, x, y); }
    return 1;
}
static int hd_tap(int b, int y) { (void)y; return hd_popup_tap(b + 1); }
