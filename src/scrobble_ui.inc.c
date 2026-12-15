/* scrobble_ui.inc.c - Settings > Scrobbling: Last.fm (sign in with a QR on the phone) and
 * ListenBrainz (user token), the queue and the recent plays. The work is in scrobble_core.inc.c
 * (worker thread); these pages only read its state, rebuilt every ~0.4 s by open_page, so the
 * sign-in page follows the approval on the phone by itself. Included from sysset.inc.c (after
 * support.inc.c: it uses qr.inc.c). SCR_RENDER_ONLY: just the page builders (tests/scrobble_render). */

static int set_sc_lfm_on, set_sc_lb_on;
static char scr_vbuf[4][64];
/* Last.fm red, ListenBrainz orange, as the badges of the two services */
#define SCR_LFM_RED rgb(213, 16, 7)
#define SCR_LB_ORANGE rgb(235, 116, 59)

static const char *scr_state_word(const struct scr_item *it)
{
    if (it->st[0] == 'P' || it->st[1] == 'P') return tr("Pendiente");
    if (it->st[0] == 'X' || it->st[1] == 'X') return tr("Rechazado");
    return tr("Enviado");
}
static const char *scr_err_text(int s)
{
    switch (scr_err_code[s]) {
    case SCE_NET: return tr("Sin conexión: se enviarán más tarde");
    case SCE_SERVICE: return tr("El servicio no responde: se reintentará");
    case SCE_AUTH: return tr("Sesión caducada: vuelve a conectar");
    case SCE_KEY: return tr("Clave de Last.fm no válida");
    }
    return 0;
}
static const char *v_sc_root(void)
{
    int a = SCR.lfm_sk[0] && SCR.lfm_on, b = SCR.lb_token[0] && SCR.lb_on;
    if (a && b) return "Last.fm, ListenBrainz";
    return a ? "Last.fm" : b ? "ListenBrainz" : tr("Desactivado");
}
static const char *v_sc_lfm(void) { return SCR.lfm_sk[0] ? SCR.lfm_user : tr("Sin conectar"); }
static const char *v_sc_lb(void) { return SCR.lb_token[0] ? SCR.lb_user : tr("Sin conectar"); }
static const char *v_sc_pend0(void) { snprintf(scr_vbuf[0], sizeof scr_vbuf[0], "%d", scr_pend[0]); return scr_vbuf[0]; }
static const char *v_sc_pend1(void) { snprintf(scr_vbuf[1], sizeof scr_vbuf[1], "%d", scr_pend[1]); return scr_vbuf[1]; }
static const char *v_sc_pend(void)
{
    int n = (SCR.lfm_sk[0] ? scr_pend[0] : 0), m = (SCR.lb_token[0] ? scr_pend[1] : 0);
    snprintf(scr_vbuf[2], sizeof scr_vbuf[2], "%d", n > m ? n : m); return scr_vbuf[2];
}
static const char *scr_ago(double t, char *b, int cap)       /* "hace 3 min" */
{
    if (!t) return tr("Nunca");
    int s = (int)((now_ms() - t) / 1000);
    if (s < 60) snprintf(b, cap, "%s", tr("Ahora mismo"));
    else if (s < 3600) snprintf(b, cap, tr("Hace %d min"), s / 60);
    else snprintf(b, cap, tr("Hace %d h"), s / 3600);
    return b;
}
static const char *v_sc_last0(void) { return scr_ago(scr_last_ok[0], scr_vbuf[3], sizeof scr_vbuf[3]); }
static const char *v_sc_last1(void) { return scr_ago(scr_last_ok[1], scr_vbuf[3], sizeof scr_vbuf[3]); }

/* ---- hero: the service's badge, its name and one line */
static void scr_badge(uint16_t *d, int cx, int cy, int s, uint16_t col)   /* broadcast waves (radiowaves.left.and.right) */
{
    fill_rrect(d, cx - s / 2, cy - s / 2, s, s, s * .23f, col, 255);
    float k = s / 64.f;
    fill_circle(d, cx, cy, 5.5f * k, 0xFFFF, 255);
    for (int side = -1; side <= 1; side += 2) for (int ring = 1; ring <= 2; ring++) {
        float r = (8 + ring * 7.5f) * k;
        for (int a = -45; a <= 45; a += 3) { float t = a * 0.01745f; fill_circle(d, cx + side * cosf(t) * r, cy + sinf(t) * r, 1.7f * k, 0xFFFF, 255); }
    }
}
static void scr_hero_common(uint16_t *d, int y, uint16_t col, const char *name, const char *line)
{
    scr_badge(d, W / 2, y + 44, 64, col);
    int tw = tw_n(name, 22, -1); draw_text(d, (W - tw) / 2, y + 104, name, 22, 0xFFFF, W - 40, NAVH + 30, H);
    if (line) { wrap_cw = W - 64; draw_wrapped(d, 32, y + 116, W - 64, line, 13, rgb(142, 142, 147), 17, 1); wrap_cw = 0; }
}
static void scr_hero_lfm(uint16_t *d, int y, int h) { (void)h; scr_hero_common(d, y, SCR_LFM_RED, "Last.fm", SCR.lfm_sk[0] ? 0 : tr("SCR_LFM_PITCH")); }
static void scr_hero_root(uint16_t *d, int y, int h) { (void)h; scr_hero_common(d, y, SCR_LFM_RED, tr("Scrobbling"), tr("SCR_PITCH")); }

/* QR card (as in Settings > General > About > GitHub) */
static struct qr scr_qr; static char scr_qr_for[200];
static void scr_qr_card(uint16_t *d, int y, const char *url, int card)
{
    if (strcmp(scr_qr_for, url)) { if (qr_encode(url, (int)strlen(url), &scr_qr, -1)) snprintf(scr_qr_for, sizeof scr_qr_for, "%s", url); else scr_qr_for[0] = 0; }
    int cx = (W - card) / 2;
    fill_rrect(d, cx, y, card, card, 20, 0xFFFF, 255);
    if (!strcmp(scr_qr_for, url)) {
        int n = scr_qr.n, px = card / (n + 8), o = (card - n * px) / 2;
        for (int my = 0; my < n; my++) for (int mx = 0; mx < n; mx++) {
            if (!scr_qr.m[my][mx]) continue;
            int x0 = cx + o + mx * px, y0 = y + o + my * px;
            for (int yy = y0 < NAVH + 30 ? NAVH + 30 : y0; yy < y0 + px && yy < H; yy++) for (int xx = x0; xx < x0 + px; xx++) d[yy * W + xx] = 0;
        }
    }
}
/* sign-in page: preparing / QR waiting for approval / connected / error */
#define SCR_SIGN_HERO 380
static void scr_hero_signin(uint16_t *d, int y, int h)
{
    (void)h;
    int st = scr_auth; uint16_t sec = rgb(142, 142, 147);
    if (st == SA_WAIT && scr_auth_url[0]) {
        scr_qr_card(d, y + 4, scr_auth_url, 216);
        wrap_cw = W - 56; draw_wrapped(d, 28, y + 236, W - 56, tr("SCR_SCAN_HELP"), 13, sec, 17, 1); wrap_cw = 0;
        /* "waiting" with three dots that breathe */
        const char *w = tr("Esperando tu aprobación"); int tw = tw_n(w, 14, -1), dots = (int)(now_ms() / 400) % 4;
        int x = (W - tw - 18) / 2;
        draw_text(d, x, y + 330, w, 14, 0xFFFF, W - 40, NAVH + 30, H);
        for (int i = 0; i < 3; i++) fill_circle(d, x + tw + 5 + i * 6, y + 326, 1.8f, i < dots ? 0xFFFF : rgb(70, 70, 74), 255);
    } else if (st == SA_OK) {
        int cy = y + 96;
        fill_circle(d, W / 2, cy, 44, rgb(48, 209, 88), 255);
        sp_line(d, W / 2 - 19, cy + 1, W / 2 - 6, cy + 14, 3.6f, 0xFFFF); sp_line(d, W / 2 - 6, cy + 14, W / 2 + 20, cy - 13, 3.6f, 0xFFFF);
        char b[120]; snprintf(b, sizeof b, tr("Conectado como %s"), SCR.lfm_user);
        int tw = tw_n(b, 17, -1); draw_text(d, (W - tw) / 2 < 20 ? 20 : (W - tw) / 2, cy + 82, b, 17, 0xFFFF, W - 40, NAVH + 30, H);
        wrap_cw = W - 64; draw_wrapped(d, 32, cy + 96, W - 64, tr("SCR_DONE_HELP"), 13, sec, 17, 1); wrap_cw = 0;
    } else if (st == SA_ERR) {
        scr_badge(d, W / 2, y + 60, 64, rgb(99, 99, 102));
        wrap_cw = W - 64; draw_wrapped(d, 32, y + 112, W - 64, tr(scr_auth_msg[0] ? scr_auth_msg : "SCR_ERR_SERVICE"), 15, 0xFFFF, 20, 1); wrap_cw = 0;
    } else {
        scr_badge(d, W / 2, y + 60, 64, SCR_LFM_RED);
        const char *w = tr("Preparando…"); int tw = tw_n(w, 15, -1);
        draw_text(d, (W - tw) / 2, y + 130, w, 15, sec, W - 40, NAVH + 30, H);
    }
}
static void act_sc_retry(void) { scr_lfm_signin(); }
static void page_sc_signin(struct spage *p)
{
    scr_auth_seen = now_ms();                     /* the page is on screen: keep asking Last.fm */
    *p = (struct spage){ "Conectar" };
    p->hero = SCR_SIGN_HERO; p->hero_fn = scr_hero_signin;
    p->nsec = 0;
    if (scr_auth == SA_ERR) { p->secs[0] = (struct ssec){ 0, 0, { ROW("Reintentar", R_ACTION, 0, 0, 0, act_sc_retry, 0, 0) }, 1 }; p->nsec = 1; p->hero = 200; }
}

/* ---- Last.fm */
static void apply_sc_lfm_on(void) { scr_set_on(0, set_sc_lfm_on); }
static void apply_sc_lb_on(void) { scr_set_on(1, set_sc_lb_on); }
/* own key (owner 15-12: for now each user brings their own API account; the ByOS key + QR
 * flow switches on by itself in a build that has the ByOS key). The key and the secret are
 * typed one after the other: the first waits in memory until the second is valid. */
#define SCR_CREATE_URL "https://www.last.fm/api/account/create"
static char sc_key_try[40];
static int set_sc_bykey;
static void apply_sc_bykey(void) { scr_use_bykey(set_sc_bykey); }
static const char *sc_mask(const char *k)                  /* "…3f9a" */
{
    static char b[16]; size_t n = strlen(k); snprintf(b, sizeof b, "…%s", n > 4 ? k + n - 4 : k); return b;
}
static const char *v_sc_ukey(void) { return scr_ukey[0] ? sc_mask(scr_ukey) : sc_key_try[0] ? sc_mask(sc_key_try) : tr("Sin escribir"); }
static const char *v_sc_usecret(void) { return scr_usecret[0] ? "••••••••" : tr("Sin escribir"); }
#ifndef SCR_RENDER_ONLY
static void act_sc_lfm_connect(void)
{
    scr_lfm_signin();
    if (!scr_has_key()) return;
    open_page(page_sc_signin, "Last.fm");
    if (scr_auth != SA_OK) scr_auth = SA_IDLE;    /* left before approving: the next time starts over */
}
static void act_sc_lfm_out(void)
{
    if (!confirm(tr("¿Cerrar la sesión de Last.fm?"), tr("Cerrar sesión"))) return;
    scr_lfm_signout();
}
static void act_sc_send(void) { scr_send_now(); toast(tr("Enviando…")); }
static void act_sc_ukey(void)
{
    char b[80] = "";
    if (!line_edit(tr("Clave de API"), tr("32 caracteres: 0-9 y a-f"), b, sizeof b) || !b[0]) return;
    if (!scr_hex32(b)) { toast(tr("La clave tiene 32 caracteres (0-9 y a-f)")); return; }
    if (scr_usecret[0] && scr_user_key_set(b, scr_usecret)) { sc_key_try[0] = 0; toast(tr("Clave guardada")); return; }
    snprintf(sc_key_try, sizeof sc_key_try, "%s", b);
}
static void act_sc_usecret(void)
{
    char b[80] = "";
    if (!line_edit(tr("Secreto compartido"), tr("32 caracteres: 0-9 y a-f"), b, sizeof b) || !b[0]) return;
    if (!scr_hex32(b)) { toast(tr("La clave tiene 32 caracteres (0-9 y a-f)")); return; }
    const char *k = sc_key_try[0] ? sc_key_try : scr_ukey;
    if (!k[0]) { toast(tr("Escribe primero la clave de API")); return; }
    if (scr_user_key_set(k, b)) { sc_key_try[0] = 0; toast(tr("Clave guardada")); }
}
static void act_sc_ukey_out(void)
{
    if (!confirm(tr("¿Quitar tu clave de API?"), tr("Quitar"))) return;
    scr_user_key_clear(); sc_key_try[0] = 0;
}
#else
static void act_sc_lfm_connect(void) {}
static void act_sc_lfm_out(void) {}
static void act_sc_send(void) {}
static void act_sc_ukey(void) {}
static void act_sc_usecret(void) {}
static void act_sc_ukey_out(void) {}
#endif
/* "Tu propia clave de API": the QR to last.fm/api/account/create, the steps, the two fields */
#define SC_OWN_HERO 268
static void scr_hero_ownkey(uint16_t *d, int y, int h)
{
    (void)h;
    scr_qr_card(d, y + 4, SCR_CREATE_URL, 176);
    const char *u = "last.fm/api/account/create"; int tw = tw_n(u, 14, -1);
    draw_text(d, (W - tw) / 2, y + 204, u, 14, 0xFFFF, W - 40, NAVH + 30, H);
    wrap_cw = W - 56; draw_wrapped(d, 28, y + 216, W - 56, tr("SCR_OWN_QR"), 13, rgb(142, 142, 147), 17, 1); wrap_cw = 0;
}
static void page_sc_ownkey(struct spage *p)
{
    *p = (struct spage){ "Tu clave de API" };
    p->hero = SC_OWN_HERO; p->hero_fn = scr_hero_ownkey;
    p->secs[0] = (struct ssec){ "PASOS", "SCR_OWN_STEPS", { ROW("Clave de API", R_ACTION, 0, 0, 0, act_sc_ukey, v_sc_ukey, 0),
                                                           ROW("Secreto compartido", R_ACTION, 0, 0, 0, act_sc_usecret, v_sc_usecret, 0) }, 2 };
    p->nsec = 1;
    if (scr_ukey[0]) { p->secs[1] = (struct ssec){ 0, "SCR_OWN_FILE", { ROW("Quitar mi clave", R_ACTION, 0, 0, 0, act_sc_ukey_out, 0, 0) }, 1 }; p->nsec = 2; }
}
#ifndef SCR_RENDER_ONLY
static void nav_sc_ownkey(void) { open_page(page_sc_ownkey, "Last.fm"); }
#else
static void nav_sc_ownkey(void) {}
#endif
/* the key section, under the account: which key, and the switch when both exist */
static int sc_key_sec(struct ssec *sc)
{
    if (scr_has_builtin() && scr_ukey[0]) {
        set_sc_bykey = !scr_key_is_user;
        *sc = (struct ssec){ "CLAVE DE API", "SCR_BYKEY_HELP", { ROW("Usar la clave de ByOS", R_TOGGLE, &set_sc_bykey, 0, 0, apply_sc_bykey, 0, 0),
                                                               ROW("Tu clave de API", R_NAV, 0, 0, 0, nav_sc_ownkey, v_sc_ukey, 0) }, 2 };
        return 1;
    }
    if (scr_has_builtin()) { *sc = (struct ssec){ "CLAVE DE API", "SCR_OWN_OPTIONAL", { ROW("Usar mi propia clave de API", R_NAV, 0, 0, 0, nav_sc_ownkey, 0, 0) }, 1 }; return 1; }
    *sc = (struct ssec){ "CLAVE DE API", 0, { ROW("Tu clave de API", R_NAV, 0, 0, 0, nav_sc_ownkey, v_sc_ukey, 0) }, 1 };
    return 1;
}
static void page_sc_lfm(struct spage *p)
{
    set_sc_lfm_on = SCR.lfm_on;
    *p = (struct spage){ "Last.fm" };
    p->hero = SCR.lfm_sk[0] ? 128 : 186; p->hero_fn = scr_hero_lfm;
    if (!scr_has_key()) {                        /* no ByOS key in this build and none of the user's yet */
        p->secs[0] = (struct ssec){ 0, "SCR_LFM_NOKEY", { ROW("Usar mi propia clave de API", R_NAV, 0, 0, 0, nav_sc_ownkey, 0, 0) }, 1 };
        p->nsec = 1; return;
    }
    if (!SCR.lfm_sk[0]) {
        p->secs[0] = (struct ssec){ 0, scr_err_code[0] == SCE_AUTH ? "SCR_RECONNECT_HELP" : "SCR_LFM_HELP", { ROW("Conectar con Last.fm", R_ACTION, 0, 0, 0, act_sc_lfm_connect, 0, 0) }, 1 };
        p->nsec = 1 + sc_key_sec(&p->secs[1]); return;
    }
    p->secs[0] = (struct ssec){ "CUENTA", "SCR_ON_HELP", { ROW("Usuario", R_INFO, 0, 0, 0, 0, v_sc_lfm, 0),
                                                             ROW("Enviar lo que escuchas", R_TOGGLE, &set_sc_lfm_on, 0, 0, apply_sc_lfm_on, 0, 0) }, 2 };
    p->secs[1] = (struct ssec){ "ENVÍOS", scr_err_text(0), { ROW("Pendientes", R_INFO, 0, 0, 0, 0, v_sc_pend0, 0),
                                                           ROW("Último envío", R_INFO, 0, 0, 0, 0, v_sc_last0, 0) }, 2 };
    if (scr_pend[0]) { p->secs[1].rows[2] = ROW("Enviar ahora", R_ACTION, 0, 0, 0, act_sc_send, 0, 0); p->secs[1].n = 3; }
    int n = 2 + sc_key_sec(&p->secs[2]);
    p->secs[n] = (struct ssec){ 0, 0, { ROW("Cerrar sesión", R_ACTION, 0, 0, 0, act_sc_lfm_out, 0, 0) }, 1 };
    p->nsec = n + 1;
}

/* ---- ListenBrainz */
#define SCR_LB_SETTINGS "https://listenbrainz.org/settings/"
static void scr_hero_lb(uint16_t *d, int y, int h)
{
    (void)h;
    if (SCR.lb_token[0]) { scr_hero_common(d, y, SCR_LB_ORANGE, "ListenBrainz", 0); return; }
    scr_qr_card(d, y + 4, SCR_LB_SETTINGS, 168);
    const char *u = "listenbrainz.org/settings"; int tw = tw_n(u, 14, -1);
    draw_text(d, (W - tw) / 2, y + 196, u, 14, 0xFFFF, W - 40, NAVH + 30, H);
    wrap_cw = W - 56; draw_wrapped(d, 28, y + 208, W - 56, tr("SCR_LB_HELP"), 13, rgb(142, 142, 147), 17, 1); wrap_cw = 0;
}
#ifndef SCR_RENDER_ONLY
static void act_sc_lb_token(void)
{
    char b[80] = "";
    if (!line_edit(tr("Token de usuario"), tr("Pega o escribe tu token"), b, sizeof b) || !b[0]) return;
    scr_lb_signin(b);
}
static void act_sc_lb_out(void)
{
    if (!confirm(tr("¿Desconectar ListenBrainz?"), tr("Desconectar"))) return;
    scr_lb_signout();
}
#else
static void act_sc_lb_token(void) {}
static void act_sc_lb_out(void) {}
#endif
static void page_sc_lb(struct spage *p)
{
    set_sc_lb_on = SCR.lb_on;
    *p = (struct spage){ "ListenBrainz" };
    p->hero_fn = scr_hero_lb; p->hero = SCR.lb_token[0] ? 128 : 290;
    if (!SCR.lb_token[0]) {
        const char *f = scr_lb_check == SA_TOKEN ? "Comprobando…" : scr_lb_check == SA_ERR ? scr_lb_msg : scr_err_code[1] == SCE_AUTH ? "SCR_RECONNECT_HELP" : "SCR_LB_FREE";
        p->secs[0] = (struct ssec){ 0, f, { ROW("Introducir token", R_ACTION, 0, 0, 0, act_sc_lb_token, 0, 0) }, 1 };
        p->nsec = 1; return;
    }
    p->secs[0] = (struct ssec){ "CUENTA", "SCR_ON_HELP", { ROW("Usuario", R_INFO, 0, 0, 0, 0, v_sc_lb, 0),
                                                            ROW("Enviar lo que escuchas", R_TOGGLE, &set_sc_lb_on, 0, 0, apply_sc_lb_on, 0, 0) }, 2 };
    p->secs[1] = (struct ssec){ "ENVÍOS", scr_err_text(1), { ROW("Pendientes", R_INFO, 0, 0, 0, 0, v_sc_pend1, 0),
                                                           ROW("Último envío", R_INFO, 0, 0, 0, 0, v_sc_last1, 0) }, 2 };
    if (scr_pend[1]) { p->secs[1].rows[2] = ROW("Enviar ahora", R_ACTION, 0, 0, 0, act_sc_send, 0, 0); p->secs[1].n = 3; }
    p->secs[2] = (struct ssec){ 0, 0, { ROW("Desconectar", R_ACTION, 0, 0, 0, act_sc_lb_out, 0, 0) }, 1 };
    p->nsec = 3;
}

/* ---- recent plays */
#define SCR_NREC 24
static struct scr_item scr_rec[SCR_NREC]; static int scr_nrec; static char scr_rec_t[SCR_NREC][200];
#define SCR_RV(i) static const char *scr_rv##i(void) { return i < scr_nrec ? scr_state_word(&scr_rec[i]) : ""; }
SCR_RV(0) SCR_RV(1) SCR_RV(2) SCR_RV(3) SCR_RV(4) SCR_RV(5) SCR_RV(6) SCR_RV(7) SCR_RV(8) SCR_RV(9) SCR_RV(10) SCR_RV(11)
SCR_RV(12) SCR_RV(13) SCR_RV(14) SCR_RV(15) SCR_RV(16) SCR_RV(17) SCR_RV(18) SCR_RV(19) SCR_RV(20) SCR_RV(21) SCR_RV(22) SCR_RV(23)
#undef SCR_RV
static const char *(*const scr_rec_v[SCR_NREC])(void) = { scr_rv0, scr_rv1, scr_rv2, scr_rv3, scr_rv4, scr_rv5, scr_rv6, scr_rv7, scr_rv8, scr_rv9, scr_rv10, scr_rv11,
    scr_rv12, scr_rv13, scr_rv14, scr_rv15, scr_rv16, scr_rv17, scr_rv18, scr_rv19, scr_rv20, scr_rv21, scr_rv22, scr_rv23 };
static void page_sc_recent(struct spage *p)
{
    *p = (struct spage){ "Escuchas recientes" };
    if (!scr_nrec) { p->secs[0] = (struct ssec){ 0, "SCR_REC_EMPTY", { ROW("Ninguna todavía", R_INFO, 0, 0, 0, 0, 0, 0) }, 1 }; p->nsec = 1; return; }
    int ns = (scr_nrec + 11) / 12;
    for (int s = 0; s < ns; s++) {
        int n = scr_nrec - s * 12; if (n > 12) n = 12;
        p->secs[s] = (struct ssec){ 0, s == ns - 1 ? "SCR_REC_HELP" : 0, { { 0 } }, n };
        for (int r = 0; r < n; r++) {
            int i = s * 12 + r;
            snprintf(scr_rec_t[i], sizeof scr_rec_t[i], "%s · %s", scr_rec[i].title, scr_rec[i].artist);
            p->secs[s].rows[r] = ROW(scr_rec_t[i], R_INFO, 0, 0, 0, 0, scr_rec_v[i], 0);
        }
    }
    p->nsec = ns;
}

/* ---- Settings > Scrobbling */
#ifndef SCR_RENDER_ONLY
static void nav_sc_lfm(void) { scr_keys_refresh(); open_page(page_sc_lfm, "Scrobbling"); }
static void nav_sc_lb(void) { open_page(page_sc_lb, "Scrobbling"); }
static void nav_sc_recent(void) { scr_nrec = scr_recent(scr_rec, SCR_NREC); open_page(page_sc_recent, "Scrobbling"); }
#else
static void nav_sc_lfm(void) {}
static void nav_sc_lb(void) {}
static void nav_sc_recent(void) {}
#endif
static void page_scrob(struct spage *p)
{
    *p = (struct spage){ "Scrobbling" };
    p->hero = 186; p->hero_fn = scr_hero_root;
    p->secs[0] = (struct ssec){ "SERVICIOS", 0, { ROW("Last.fm", R_NAV, 0, 0, 0, nav_sc_lfm, v_sc_lfm, 0), ROW("ListenBrainz", R_NAV, 0, 0, 0, nav_sc_lb, v_sc_lb, 0) }, 2 };
    p->secs[1] = (struct ssec){ 0, "SCR_RULE_HELP", { ROW("Pendientes de enviar", R_INFO, 0, 0, 0, 0, v_sc_pend, 0),
                                                    ROW("Escuchas recientes", R_NAV, 0, 0, 0, nav_sc_recent, 0, 0) }, 2 };
    p->nsec = 2;
}
#ifndef SCR_RENDER_ONLY
static void nav_scrob(void) { open_page(page_scrob, "Ajustes"); }
#endif
