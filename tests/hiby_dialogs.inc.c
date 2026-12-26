/* hiby_dialogs.inc.c - HiBy's own dialogs as its player draws them on the R3 II, for the tests: geometry
 * and colours of /usr/resource/layout/theme3/dialog/<name>.dlg, its Spanish texts, the firmware font.
 * Included after the shell by tests/ui_sim.c ("set dlg N") and through it by tests/dialogs_render.c. */
static const uint16_t C_BOX = 0x18E3;     /* 0x1C1C1E */
static int stock_secs = 28;               /* power save's countdown */
static void rect(uint16_t *d, int x, int y, int w, int h, uint16_t c) { for (int j = y; j < y + h && j < H; j++) for (int i = x; i < x + w && i < W; i++) d[j * W + i] = c; }
static void stock_statusbar(uint16_t *d)
{
    rect(d, 0, 0, W, 30, 0);
    draw_text(d, 128, 22, "19:47", 17, 0xFFFF, 0, 0, H);
    draw_text(d, 4, 22, "30", 15, 0xFFFF, 0, 0, H);
    rect(d, 290, 9, 24, 13, 0xFFFF); rect(d, 314, 13, 2, 5, 0xFFFF);     /* the battery (has_statusbar) */
    draw_text(d, 248, 22, "100%", 15, 0xFFFF, 0, 0, H);
}
/* text centred in the box (x, y, w, h), as HiBy's roll|center textviews (y: the layout's + hglview_y) */
static void tc(uint16_t *d, int x, int y, int w, int h, const char *t, int size)
{
    int tw = tw_n(t, size, -1); if (tw > w) tw = w;
    draw_text(d, x + (w - tw) / 2, y + h / 2 + size * 7 / 20, t, size, 0xFFFF, w, 0, H);
}
static void page_black(uint16_t *d) { rect(d, 0, 0, W, H, 0); stock_statusbar(d); }
static void cancel_ok(uint16_t *d, const char *no, const char *yes)
{
    rect(d, 0, 416, 160, 64, C_BOX); rect(d, 160, 416, 160, 64, rgb(0, 0x9f, 0xf6));
    tc(d, 0, 416, 160, 64, no, 18); tc(d, 160, 416, 160, 64, yes, 18);
}
/* the dialog k (HD_...) in d, over the screen `under` */
static void stock(int k, uint16_t *d, const uint16_t *under)
{
    char b[16];
    switch (k) {
    case HD_CONFIRM: page_black(d); tc(d, 4, 165, 312, 30, "Temporizador de despertador", 18); tc(d, 4, 195, 312, 30, "alcanzado. ¿Apagar?", 18); cancel_ok(d, "Cancelar", "OK"); break;
    case HD_PWRSAVE: page_black(d); tc(d, 4, 166, 312, 40, "Apagado del tiempo de espera de ahorro de energía", 18); snprintf(b, sizeof b, "%ds", stock_secs); tc(d, 4, 210, 312, 40, b, 18); cancel_ok(d, "Cancelar", "OK"); break;
    case HD_LINEOUT:
        page_black(d); wrap_cw = 304;
        draw_wrapped(d, 8, 120, 304, "Está a punto de cambiar su salida a Salida de línea, esto podría implicar un cambio sustancial en el volumen de salida, asegúrese de haber desconectado sus auriculares y de haber conectado el reproductor a la zona correcta. Quieres proceder?", 18, 0xFFFF, 24, 1);
        wrap_cw = 0; cancel_ok(d, "Cancelar", "OK"); break;
    case HD_NOTICE: memcpy(d, under, HM_FRAME_BYTES); rect(d, 30, 151, 260, 178, C_BOX); tc(d, 30, 151, 260, 178, "Añadido a Mis favoritos", 18); break;
    case HD_NOSUPPORT: page_black(d); rect(d, 20, 120, 280, 220, C_BOX); tc(d, 20, 134, 280, 60, "03 - Smells Like Teen Spirit.dsf", 18);
        tc(d, 20, 184, 280, 50, "Reproducción fallida", 18); tc(d, 20, 234, 280, 84, "Formato no compatible", 16); break;
    case HD_WORKING: rect(d, 0, 0, W, H, 0); rect(d, 10, 125, 300, 200, C_BOX); tc(d, 10, 125, 300, 200, "Trabajando... Por favor espere", 18); break;
    case HD_SHUTDOWN: page_black(d); rect(d, 10, 163, 300, 200, C_BOX); tc(d, 30, 203, 250, 40, "Apagando", 18); tc(d, 30, 263, 250, 40, "3", 18); break;
    case HD_LOWBATT: memcpy(d, under, HM_FRAME_BYTES); break;            /* notice_second: invisible in the ByOS theme */
    }
}
/* the library logs the file of every dialog the player opens */
static void vlog_push(const char *name) { uint32_t s = st->vlog_seq; snprintf((char *)st->vlog[s % HM_VLOG], sizeof st->vlog[0], "%s", name); st->vlog_seq = s + 1; }
