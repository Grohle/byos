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
    cc_glass(d, x, y, CC_T, CC_T, CC_T / 2.f, rgb(10, 132, 255), on ? 29 : 0);
    uint16_t bg = d[(y + CC_T / 2) * W + x + CC_T / 2];
    /* no disponible: la figura sola y atenuada (sin marcas de modo) */
    bu_mode_icon(d, x + CC_T / 2.f, y + CC_T / 2.f + 1, st == CN_OK ? (m < 0 ? BN_OFF : m) : BN_N, st == CN_OK ? 0xFFFF : blend565(bg, 0xFFFF, 17), bg);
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
 * de la tarjeta: cerrar. Devuelve 0 cerrado, 1 abrir Ajustes > Auriculares, -1 no hay control de
 * ruido (el llamador abre igualmente esa pagina). */
#define CNM_ROW 54
static const int cnm_order[] = { BN_ANC, BN_ADAPTIVE, BN_AMBIENT, BN_OFF };
static int cnm_modes(const struct buds_st *s, int *m)
{
    int n = 0;
    for (int i = 0; i < 4; i++) if (s->noise_mask & BUDS_MASK(cnm_order[i])) m[n++] = cnm_order[i];
    return n;
}
/* the card at rest, on the dimmed panel (cnm_back): rows of its rectangle only */
static void cnm_draw(uint16_t *d, const uint16_t *back, const struct buds_st *s, const int *m, int n, int want,
                     int press, int cx0, int cy0, int cw, int ch, const char *msg)
{
    static const struct glass g = { 6, 4, 150, 11, 15, 0, 0 };
    for (int y = cy0; y < cy0 + ch; y++) memcpy(d + y * W + cx0, back + y * W + cx0, (size_t)cw * 2);
    glass_pane(d, back, cx0, cy0, cw, ch, 32, &g, 255, 0, H);
    /* cabecera: los auriculares y su nombre */
    fill_circle(d, cx0 + 38, cy0 + 36, 21, 0xFFFF, 40);              /* los auriculares, como en el modulo */
    buds_glyph(d, cx0 + 38.f, cy0 + 36.f, 0.5f, s->family, 4, cy0, cy0 + 66);
    draw_text(d, cx0 + 70, cy0 + 32, bu_display_name(s), 16, 0xFFFF, cw - 90, 0, H);
    draw_text(d, cx0 + 70, cy0 + 51, tr("Control de ruido"), 12, rgb(196, 196, 204), cw - 90, 0, H);
    int cur = s->noise >= 0 && s->noise < BN_N ? s->noise : -1, sel = want >= 0 ? want : cur;
    for (int i = 0; i < n; i++) {
        int y = cy0 + 66 + i * CNM_ROW;
        if (press == i) fill_rrect(d, cx0 + 8, y + 3, cw - 16, CNM_ROW - 6, (CNM_ROW - 6) / 2.f, 0xFFFF, 44);
        int on = m[i] == sel;
        float ix = cx0 + 38, iy = y + CNM_ROW / 2.f;
        if (on) fill_circle(d, ix, iy, 20, rgb(10, 132, 255), 255);
        else fill_circle(d, ix, iy, 20, 0xFFFF, 40);
        uint16_t bg = d[(int)iy * W + (int)ix + 17];
        bu_mode_icon(d, ix, iy + 1, m[i], 0xFFFF, bg);
        draw_text(d, cx0 + 70, y + CNM_ROW / 2 + 6, bu_mode_name(s, m[i]), 15, 0xFFFF, cw - 112, 0, H);
        if (on && want >= 0 && want != cur) {                    /* pedido, aun sin confirmar: tres puntos */
            int k = (int)(now_ms() / 250) % 3;
            for (int j = 0; j < 3; j++) fill_circle(d, cx0 + cw - 42 + j * 8, iy, 2.2f, rgb(220, 220, 226), j == k ? 255 : 110);
        } else if (on) {                                         /* el activo: marca */
            float kx = cx0 + cw - 34, ky = iy;
            bu_line(d, kx - 6, ky, kx - 2, ky + 4, 2, 0xFFFF); bu_line(d, kx - 2, ky + 4, kx + 6, ky - 5, 2, 0xFFFF);
        }
    }
    int fy = cy0 + 66 + n * CNM_ROW;
    fill_rrect(d, cx0 + 22, fy, cw - 44, 1, 0, 0xFFFF, 46);
    if (press == 100) fill_rrect(d, cx0 + 8, fy + 4, cw - 16, 36, 18, 0xFFFF, 44);
    const char *f = msg ? msg : tr("Ajustes de los auriculares");
    int tw = tw_n(f, 14, -1); if (tw > cw - 40) tw = cw - 40;
    draw_text(d, cx0 + (cw - tw) / 2, fy + 27, f, 14, msg ? rgb(255, 179, 64) : 0xFFFF, cw - 40, 0, H);
}
/* the card grows out of its button (u 0..1, a spring) while the panel behind goes dark and out of focus */
static void cnm_frame(const uint16_t *panel, const uint16_t *back, const uint16_t *card, int tile, float u, int cx0, int cy0, int cw, int ch)
{
    const struct cc_mod *t = &cm[tile]; float k = u < 0 ? 0 : u > 1 ? 1 : u;
    for (int y = 0; y < H; y++) mix_row(fr0 + y * W, panel + y * W, back + y * W, W, (int)(k * 32 + .5f));
    float w = t->w + (cw - t->w) * u, h = t->h + (ch - t->h) * u, q = k * k * (3 - 2 * k);
    float cx = t->x + t->w / 2.f + (cx0 + cw / 2.f - t->x - t->w / 2.f) * u, cy = t->y + t->h / 2.f + (cy0 + ch / 2.f - t->y - t->h / 2.f) * u;
    float al = k * 3; int a = al > 1 ? 255 : (int)(al * 255);
    if (a < 255) layer_blit(fr0, panel, t->x, t->y, t->w, t->h, t->r, cx, cy, w / t->w, h / t->h, 255, 0, 0, H);
    layer_blit(fr0, card, cx0, cy0, cw, ch, 32 + (ch / 2.f - 32) * (1 - q), cx, cy, w / cw, h / ch, a, 0, 0, H);
}
static int cc_noise_menu(const uint16_t *panel, int tile)
{
    struct buds_st s; if (ccn_state(&s) != CN_OK) return -1;
    int m[4], n = cnm_modes(&s, m); if (n < 2) return -1;
    uint16_t *back = malloc(HM_FRAME_BYTES); if (!back) return -1;
    glass_blur(panel, back, 150, 256, 0, H);
    int cw = W - 56, ch = 66 + n * CNM_ROW + 46, cx0 = 28, cy0 = (H - ch) / 2;
    int want = -1, press = -1, ret = 0; unsigned errn = bu_err_n, gen = bu_gen; double tw0 = 0, msg_t = 0; const char *msg = 0;
    lg("cc: control de ruido ampliado (%s, %d modos)", bu_display_name(&s), n);
    struct spr u = spr_make(0, 1, .42f, .72f);
    cnm_draw(img_app, back, &s, m, n, want, -1, cx0, cy0, cw, ch, 0);
    SPR_PLAY(u, .003f, cnm_frame(panel, back, img_app, tile, u.x, cx0, cy0, cw, ch));
    memcpy(fr0, back, HM_FRAME_BYTES);
    for (;;) {
        struct buds_st s2;
        if (bu_gen != gen) { gen = bu_gen; if (ccn_state(&s2) == CN_OK) { s = s2; n = cnm_modes(&s, m); } else break; }   /* se desconectaron: cerrar */
        if (want >= 0 && (s.noise == want || now_ms() - tw0 > 6000)) want = -1;
        if (bu_err_n != errn) { errn = bu_err_n; want = -1; msg = bu_err_text(bu_err_code); msg_t = now_ms(); }
        if (msg && now_ms() - msg_t > 2500) msg = 0;
        cnm_draw(fr0, back, &s, m, n, want, press, cx0, cy0, cw, ch, msg); present_rows(cy0, cy0 + ch);
        struct pkt p;
        if (!read_pkt(&p, want >= 0 ? 80 : 250) || !p.down) continue;
        int sx = p.x, sy = p.y, hit = -2;
        if (sx >= cx0 && sx < cx0 + cw && sy >= cy0 && sy < cy0 + ch) {
            hit = -1;
            if (sy >= cy0 + 66 && sy < cy0 + 66 + n * CNM_ROW) hit = (sy - cy0 - 66) / CNM_ROW;
            else if (sy >= cy0 + 66 + n * CNM_ROW) hit = 100;
        }
        press = hit >= 0 ? hit : -1;
        if (press >= 0) { cnm_draw(fr0, back, &s, m, n, want, press, cx0, cy0, cw, ch, msg); present_rows(cy0, cy0 + ch); }
        int moved = 0; while (cur_down && read_pkt(&p, 3000)) if (abs(cur_x - sx) > 12 || abs(cur_y - sy) > 12) moved = 1;
        press = -1;
        if (moved || touch_cut) continue;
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
    if (!ret) {                                                  /* vuelve a su boton */
        cnm_draw(img_app, back, &s, m, n, want, -1, cx0, cy0, cw, ch, 0);
        u.to = 0; spr_kind(&u, .32f, .95f); SPR_PLAY(u, .006f, cnm_frame(panel, back, img_app, tile, u.x, cx0, cy0, cw, ch));
    }
    free(back);
    return ret;
}
