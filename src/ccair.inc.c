/* ccair.inc.c - Centro de control: modo avion y control de ruido de los auriculares.
 *
 * Modo avion (como iOS): apaga Wi-Fi y Bluetooth recordando cual estaba encendido; al quitarlo
 * vuelve a encender solo esos. El estado se guarda en AIR_FILE ("wifi bt" anteriores), asi
 * sobrevive a un reinicio. Si el usuario enciende Wi-Fi o Bluetooth a mano, el modo avion se
 * da por terminado (cc_air_radio_on). Con ADB por Wi-Fi pide confirmacion antes de cortar.
 * Los ajustes del reproductor se cambian en un hilo: el panel nunca se bloquea.
 *
 * Control de ruido: recorre los modos que admiten los auriculares conectados (desactivado,
 * cancelacion, ambiente/transparencia, adaptativo) con buds_set_mode(). Nunca falla en
 * silencio: sin auriculares, con el canal de control aun abriendose, o con un modelo sin
 * control de ruido, el boton se ve atenuado y al tocarlo explica el motivo; si el daemon
 * rechaza el cambio, el rotulo muestra su error y el boton vuelve al modo real. */
#define AIR_FILE "/usr/data/hibymod/shell/airplane"

static int air_on = -1, air_prev_wifi, air_prev_bt;
static volatile int air_busy;
static volatile int air_wifi_want = -1;   /* Wi-Fi button: what was asked, until its thread is done */

static void air_load(void)
{
    if (air_on >= 0) return;
    air_on = 0;
    FILE *f = fopen(AIR_FILE, "r"); if (!f) return;
    int w = 0, b = 0;
    if (fscanf(f, "%d %d", &w, &b) == 2) { air_on = 1; air_prev_wifi = w != 0; air_prev_bt = b != 0; }
    fclose(f);
}
static void air_save(void)
{
    if (!air_on) { unlink(AIR_FILE); return; }
    FILE *f = fopen(AIR_FILE, "w"); if (!f) return;
    fprintf(f, "%d %d\n", air_prev_wifi, air_prev_bt); fclose(f);
}
static int cc_air_state(void) { air_load(); return air_on > 0; }
static void cc_air_radio_on(void) { air_load(); if (air_on > 0) { air_on = 0; air_save(); lg("modo avion: fin (radio encendida a mano)"); } }

/* a: bit0 cambiar Wi-Fi, bit1 su valor, bit2 cambiar Bluetooth, bit3 su valor */
static void *air_thread(void *a)
{
    int v = (int)(intptr_t)a;
    if (v & 4) {
        int bv = v >> 3 & 1;
        if (wl_bt_apply(bv) < 0) { int r = -1; if (!hs_get("bt", &r) && r >= 0) ccbt_on = r; }
    }
    if (v & 1) wl_hs_set("wifi", v >> 1 & 1);
    if (wl_started) { wl_push(&wl_qw, J_HSREAD, 0, 0, 0); wl_push(&wl_qw, J_REFRESH, 0, 0, 0); wl_push(&wl_qb, J_REFRESH, 0, 0, 0); }
    air_wifi_want = -1;
    air_busy = 0;
    return 0;
}
static int air_wifi_now(void)
{
    if (air_busy && air_wifi_want >= 0) return air_wifi_want;   /* optimista, como iOS */
    int w = 0;
    if (hs_ini_get("wifi", &w)) w = 0;
    if (wl_started) { pthread_mutex_lock(&wl_mu); if (WS.wpend) w = WS.wpend - 1; else if (WS.wset >= 0) w = WS.wset; pthread_mutex_unlock(&wl_mu); }
    return w != 0;
}
static int cc_air_toggle(const char **why)
{
    air_load();
    if (why) *why = 0;
    if (air_busy || ccbt_busy) { if (why) *why = tr("Espera a que termine la operación"); return -1; }
    int on = !air_on, job;
    if (on) {
        int w = air_wifi_now(), b = cc_bt_state();
        /* ADB por Wi-Fi: apagar el Wi-Fi corta la sesion; hay que confirmarlo (sin rotulo si se cancela) */
        if (w && wl_adb_wifi() && !confirm(tr("WL_ADB_WARN"), tr("Desactivar Wi-Fi"))) return -1;
        air_prev_wifi = w; air_prev_bt = b;
        job = (w ? 1 : 0) | (b ? 4 : 0);                   /* apagar lo que este encendido */
        if (b) ccbt_on = 0;
    } else {
        job = (air_prev_wifi ? 1 | 2 : 0) | (air_prev_bt ? 4 | 8 : 0);   /* encender lo que lo estaba */
        if (air_prev_bt) ccbt_on = 1;
    }
    air_on = on; air_save();
    lg("modo avion: %s (wifi %d, bt %d)", on ? "activado" : "desactivado", air_prev_wifi, air_prev_bt);
    if (job) {
        air_busy = 1;
        pthread_t t;
        if (pthread_create(&t, 0, air_thread, (void *)(intptr_t)job)) {      /* sin hilo no se cambia nada: deshacer */
            air_busy = 0; air_on = !on; air_save(); ccbt_on = -1;
            if (why) *why = tr("No se pudo cambiar el ajuste");
            return -1;
        }
        pthread_detach(t);
    }
    return on;
}

/* Wi-Fi button of the Control Centre (19-12, owner): a tap switches Wi-Fi, like iOS (it opened
 * Wireless and, inside an app, closed the app); holding it opens Wireless. The same thread and
 * the same ADB-over-Wi-Fi confirmation as Airplane Mode; switching it on ends Airplane Mode. */
static int cc_wifi_toggle(const char **why)
{
    if (why) *why = 0;
    if (air_busy || ccbt_busy) { if (why) *why = tr("Espera a que termine la operación"); return -1; }
    int on = !air_wifi_now();
    if (!on && wl_adb_wifi() && !confirm(tr("WL_ADB_WARN"), tr("Desactivar Wi-Fi"))) return -1;
    if (on) cc_air_radio_on();
    air_wifi_want = on; air_busy = 1;
    pthread_t t;
    if (pthread_create(&t, 0, air_thread, (void *)(intptr_t)(1 | (on ? 2 : 0)))) {
        air_busy = 0; air_wifi_want = -1;
        if (why) *why = tr("No se pudo cambiar el ajuste");
        return -1;
    }
    pthread_detach(t);
    lg("cc: Wi-Fi %s", on ? "on" : "off");
    return on;
}

/* ---- control de ruido ---- */
enum { CN_OK, CN_NONE, CN_WAIT, CN_UNSUP };
static unsigned ccn_gen, ccn_errn; static int ccn_wait; static double ccn_t;
/* estado del boton: CN_OK (s->noise valido), sin auriculares, canal aun no listo, o sin control de ruido */
static int ccn_state(struct buds_st *s)
{
    if (!buds_status(s) || s->conn == BS_NONE) return CN_NONE;
    if (s->conn == BS_AUDIO || s->conn == BS_LINKING) return CN_WAIT;
    if (s->conn != BS_READY || !(s->caps & BC_NOISE) || (s->caps & BC_RO)) return CN_UNSUP;
    int n = 0; for (int m = 0; m < BN_N; m++) if (s->noise_mask & BUDS_MASK(m)) n++;
    return n >= 2 ? CN_OK : CN_UNSUP;
}
static void cc_noise_tile(uint16_t *d, int x, int y)
{
    struct buds_st s; int st = ccn_state(&s);
    int m = st == CN_OK && s.noise >= 0 && s.noise < BN_N ? s.noise : -1;
    int on = m == BN_ANC || m == BN_AMBIENT || m == BN_ADAPTIVE;
    if (on) cc_rrect(d, x, y, CC_T, CC_T, CC_T / 2.f, rgb(10, 132, 255), 255);
    else cc_rrect(d, x, y, CC_T, CC_T, CC_T / 2.f, rgb(255, 255, 255), st == CN_OK ? 46 : 26);
    uint16_t bg = d[(y + CC_T / 2) * W + x + CC_T / 2];
    /* no disponible: la figura sola y atenuada (sin marcas de modo) */
    bu_mode_icon(d, x + CC_T / 2.f, y + CC_T / 2.f + 1, st == CN_OK ? (m < 0 ? BN_OFF : m) : BN_N, st == CN_OK ? 0xFFFF : rgb(150, 150, 156), bg);
}
static const char *cc_noise_tap(void)
{
    struct buds_st s; int st = ccn_state(&s);
    if (st == CN_NONE) return bu_err_text(BE_NOTCONN);
    if (st == CN_WAIT) return bu_err_text(BE_BUSY);
    if (st == CN_UNSUP) return bu_err_text(BE_NOTSUP);
    int cur = s.noise >= 0 && s.noise < BN_N ? s.noise : BN_OFF, nx = -1;
    for (int k = 1; k < BN_N && nx < 0; k++) { int c = (cur + k) % BN_N; if (s.noise_mask & BUDS_MASK(c)) nx = c; }
    if (nx < 0) return bu_err_text(BE_NOTSUP);
    ccn_errn = bu_err_n;
    if (buds_set_mode(nx) < 0) return bu_err_text(BE_IO);                /* generico: "No se pudo cambiar el ajuste" */
    ccn_wait = 1; ccn_t = now_ms();
    return bu_mode_name(&s, nx);
}
/* en reposo: los auriculares cambiaron (conexion, modo confirmado o devuelto) o el daemon
 * rechazo el ultimo cambio de modo -> repintar; el error sale como rotulo */
static int cc_ext_poll(void)
{
    int ch = 0;
    if (ccn_wait) {
        if (bu_err_n != ccn_errn) { ccn_wait = 0; cc_set_caption(bu_err_text(bu_err_code)); ch = 1; }
        else if (now_ms() - ccn_t > 6000) ccn_wait = 0;
    }
    unsigned g = bu_gen;
    if (g != ccn_gen) { ccn_gen = g; ch = 1; }
    return ch;
}

/* ---- control de ruido ampliado (mantener pulsado el boton, como en iOS) ----
 * una tarjeta con los auriculares conectados y SOLO sus modos, con los nombres de su marca
 * (Bose: Silencio / Consciente / Inmersion; Apple: Transparencia / Adaptativo...). Tocar un
 * modo lo cambia y la tarjeta sigue abierta mostrando el que confirman los auriculares; fuera
 * de la tarjeta: cerrar. Devuelve 0 cerrado, 1 abrir la app Auriculares, -1 no hay control de
 * ruido (el llamador abre la app como antes). */
#define CNM_ROW 54
static const int cnm_order[] = { BN_ANC, BN_ADAPTIVE, BN_AMBIENT, BN_OFF };
static int cnm_modes(const struct buds_st *s, int *m)
{
    int n = 0;
    for (int i = 0; i < 4; i++) if (s->noise_mask & BUDS_MASK(cnm_order[i])) m[n++] = cnm_order[i];
    return n;
}
static void cnm_draw(uint16_t *d, const uint16_t *base, const struct buds_st *s, const int *m, int n, int want,
                     int press, int cx0, int cy0, int cw, int ch, const char *msg)
{
    memcpy(d, base, HM_FRAME_BYTES);
    cc_rrect(d, cx0, cy0, cw, ch, 22, rgb(44, 44, 48), 245);
    /* cabecera: los auriculares y su nombre */
    fill_circle(d, cx0 + 38, cy0 + 34, 21, rgb(72, 72, 78), 255);   /* los auriculares, como en el modulo */
    buds_glyph(d, cx0 + 38.f, cy0 + 34.f, 0.5f, s->family, 4, cy0, cy0 + 66);
    draw_text(d, cx0 + 70, cy0 + 30, bu_display_name(s), 16, 0xFFFF, cw - 86, 0, H);
    draw_text(d, cx0 + 70, cy0 + 49, tr("Control de ruido"), 12, rgb(160, 160, 166), cw - 86, 0, H);
    int cur = s->noise >= 0 && s->noise < BN_N ? s->noise : -1, sel = want >= 0 ? want : cur;
    for (int i = 0; i < n; i++) {
        int y = cy0 + 66 + i * CNM_ROW;
        for (int x = cx0 + 16; x < cx0 + cw - 16; x++) d[y * W + x] = rgb(64, 64, 70);
        if (press == i) cc_rrect(d, cx0 + 6, y + 3, cw - 12, CNM_ROW - 6, 12, rgb(70, 70, 76), 255);
        int on = m[i] == sel;
        float ix = cx0 + 38, iy = y + CNM_ROW / 2.f;
        if (on) fill_circle(d, ix, iy, 20, rgb(10, 132, 255), 255);
        else fill_circle(d, ix, iy, 20, rgb(255, 255, 255), 40);
        uint16_t bg = d[(int)iy * W + (int)ix + 17];
        bu_mode_icon(d, ix, iy + 1, m[i], 0xFFFF, bg);
        draw_text(d, cx0 + 70, y + CNM_ROW / 2 + 6, bu_mode_name(s, m[i]), 15, 0xFFFF, cw - 110, 0, H);
        if (on && want >= 0 && want != cur) {                    /* pedido, aun sin confirmar: tres puntos */
            int k = (int)(now_ms() / 250) % 3;
            for (int j = 0; j < 3; j++) fill_circle(d, cx0 + cw - 40 + j * 8, iy, 2.2f, rgb(160, 160, 166), j == k ? 255 : 110);
        } else if (on) {                                         /* el activo: marca */
            float kx = cx0 + cw - 32, ky = iy;
            bu_line(d, kx - 6, ky, kx - 2, ky + 4, 2, rgb(10, 132, 255)); bu_line(d, kx - 2, ky + 4, kx + 6, ky - 5, 2, rgb(10, 132, 255));
        }
    }
    int fy = cy0 + 66 + n * CNM_ROW;
    for (int x = cx0 + 16; x < cx0 + cw - 16; x++) d[fy * W + x] = rgb(64, 64, 70);
    if (press == 100) cc_rrect(d, cx0 + 6, fy + 3, cw - 12, 38, 12, rgb(70, 70, 76), 255);
    const char *f = msg ? msg : tr("Ajustes de los auriculares");
    int tw = tw_n(f, 14, -1); if (tw > cw - 24) tw = cw - 24;
    draw_text(d, cx0 + (cw - tw) / 2, fy + 27, f, 14, msg ? rgb(255, 159, 10) : rgb(10, 132, 255), cw - 24, 0, H);
}
static int cc_noise_menu(const uint16_t *panel)
{
    struct buds_st s; if (ccn_state(&s) != CN_OK) return -1;
    int m[4], n = cnm_modes(&s, m); if (n < 2) return -1;
    uint16_t *base = malloc(HM_FRAME_BYTES); if (!base) return -1;
    for (int i = 0; i < W * H; i++) base[i] = dim565(panel[i], 12);
    int cw = W - 56, ch = 66 + n * CNM_ROW + 44, cx0 = 28, cy0 = (H - ch) / 2;
    int want = -1, press = -1, ret = 0; unsigned errn = bu_err_n, gen = bu_gen; double tw0 = 0, msg_t = 0; const char *msg = 0;
    lg("cc: control de ruido ampliado (%s, %d modos)", bu_display_name(&s), n);
    for (double t0 = now_ms();;) {                               /* aparece */
        double t = (now_ms() - t0) / 160.0; if (t > 1) t = 1;
        cnm_draw(img_app, base, &s, m, n, want, -1, cx0, cy0, cw, ch, 0);
        cc_mix(panel, img_app, ease_out(t)); dirty_y0 = dirty_y1 = 0; present(); if (t >= 1) break;
    }
    for (;;) {
        struct buds_st s2;
        if (bu_gen != gen) { gen = bu_gen; if (ccn_state(&s2) == CN_OK) { s = s2; n = cnm_modes(&s, m); } else break; }   /* se desconectaron: cerrar */
        if (want >= 0 && (s.noise == want || now_ms() - tw0 > 6000)) want = -1;
        if (bu_err_n != errn) { errn = bu_err_n; want = -1; msg = bu_err_text(bu_err_code); msg_t = now_ms(); }
        if (msg && now_ms() - msg_t > 2500) msg = 0;
        cnm_draw(fr0, base, &s, m, n, want, press, cx0, cy0, cw, ch, msg); present();
        struct pkt p;
        if (!read_pkt(&p, want >= 0 ? 80 : 250) || !p.down) continue;
        int sx = p.x, sy = p.y, hit = -2;
        if (sx >= cx0 && sx < cx0 + cw && sy >= cy0 && sy < cy0 + ch) {
            hit = -1;
            if (sy >= cy0 + 66 && sy < cy0 + 66 + n * CNM_ROW) hit = (sy - cy0 - 66) / CNM_ROW;
            else if (sy >= cy0 + 66 + n * CNM_ROW) hit = 100;
        }
        press = hit >= 0 ? hit : -1;
        if (press >= 0) { cnm_draw(fr0, base, &s, m, n, want, press, cx0, cy0, cw, ch, msg); present(); }
        int moved = 0; while (cur_down && read_pkt(&p, 3000)) if (abs(cur_x - sx) > 12 || abs(cur_y - sy) > 12) moved = 1;
        press = -1;
        if (moved) continue;
        if (hit == -2) break;                                     /* fuera: cerrar */
        if (hit == 100) { ret = 1; break; }
        if (hit >= 0 && hit < n) {
            int cur = s.noise >= 0 && s.noise < BN_N ? s.noise : -1;
            if (m[hit] == cur && want < 0) continue;
            errn = bu_err_n;
            if (buds_set_mode(m[hit]) < 0) { msg = bu_err_text(BE_IO); msg_t = now_ms(); continue; }
            want = m[hit]; tw0 = now_ms(); msg = 0;
            lg("cc: ruido -> %s", bu_mode_name(&s, want));
        }
    }
    if (!ret) {                                                  /* desaparece */
        memcpy(img_app, fr0, HM_FRAME_BYTES);
        for (double t0 = now_ms();;) { double t = (now_ms() - t0) / 140.0; if (t > 1) t = 1; cc_mix(img_app, panel, ease_out(t)); dirty_y0 = dirty_y1 = 0; present(); if (t >= 1) break; }
    }
    free(base);
    return ret;
}
