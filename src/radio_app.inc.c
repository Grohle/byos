/* Radio: toques, busqueda con teclado y bucle de la app (el mismo esquema que Vinyl). */
static int ra_conf_dirty;

static int ra_poll(void) { int ch = ra_net_poll(); ch |= ra_pl_sync(); return ch; }
/* pide la pagina siguiente cuando el final de la lista se acerca */
static void ra_page_more(void)
{
    int pg = ra_stack[ra_sp], slot = pg == RG_LIST ? 1 : pg == RG_ROOT && ra_edit_e > 0.5f ? 0 : -1;
    if (slot < 0) return;
    struct ra_list *l = &ra_ls[slot];
    struct fling *f = ra_lim(pg); if (l->state == 2 && l->more && f->pos > fl_hi(f) - 500) ra_list_more(slot);
}

/* ------------------------------------------------------------------ paginas: entrar y volver */
static void ra_zero(int pg) { ls_zero(&ra_f[pg]); }
/* the card of what sounds is in both pages: it stays where it is while they move */
static void ra_slide_frame(const uint16_t *under, const uint16_t *top, int off)
{
    fs_slide_frame(under, top, off);
    if (ra_np.have) memcpy(fr0 + RA_MINI_TOP * W, top + RA_MINI_TOP * W, (size_t)(H - RA_MINI_TOP) * W * 2);
}
static void ra_push(int pg)
{
    if (ra_sp >= 3) return;
    memcpy(fm_pa, fr0, HM_FRAME_BYTES);              /* lo que hay en pantalla, con la fila aun marcada */
    fm_unpress(); ls_rest(&ra_f[ra_stack[ra_sp]]);
    ra_stack[++ra_sp] = pg; ra_zero(pg);
    ra_render_page(fm_pb, pg, 0);
    page_slide(fm_pa, fm_pb, W, 0, ra_slide_frame);
    sb_flash(&ra_f[pg]);
}
static void ra_pop(void)
{
    if (ra_sp <= 0) return;
    fm_unpress();
    ra_render_page(fm_pb, ra_stack[ra_sp], 0);
    ra_render_page(fm_pa, ra_stack[ra_sp - 1], 0);
    page_slide(fm_pa, fm_pb, 0, W, ra_slide_frame);
    ra_sp--; sb_flash(&ra_f[ra_stack[ra_sp]]);
}

/* ------------------------------------------------------------------ busqueda */
static void ra_search_now(void)
{
    ra_q_typed = 0;
    if (!strcmp(ra_q, ra_q_sent)) return;
    snprintf(ra_q_sent, sizeof ra_q_sent, "%s", ra_q);
    ra_zero(RG_ROOT);
    const char *q = ra_q; while (*q == ' ') q++;
    if (strlen(q) < 2) { ra_list_reset(0); return; }
    /* primero lo que hay en la lista europea (sin red), luego el directorio si esta activado */
    struct ra_list *l = &ra_ls[0];
    ra_list_reset(0);
    l->kind = RL_SEARCH; snprintf(l->arg, sizeof l->arg, "%s", q); l->title[0] = 0;
    if (!ra_list_alloc(l)) return;
    int eu = 0; for (int i = 0; i < ra_sr.n; i++) if (ra_sr.s[i].type == RSRC_EU && ra_sr.s[i].on) eu = 1;
    for (int k = 0; eu && k < RA_NEU && l->n < RA_MAXST; k++) {
        struct ra_station st; ra_eu_station(k, &st);
        if (strcasestr(st.name, q) || strcasestr(st.tags, q)) l->it[l->n++] = st;
    }
    if (ra_rb_on()) ra_list_more(0); else l->state = 2;
}
static void ra_edit_redraw(uint16_t *d, int pressed)
{
    ra_render_page(d, RG_ROOT, 1);
    kb_draw(d, pressed);
}
/* the head of the page on its way to the search (on) or back: with the keyboard (kb_ride) or, if it is not there, on its own */
static float ra_edit_from; static int ra_edit_on;
static void ra_edit_frame(float k) { ra_edit_e = ra_edit_from + (ra_edit_on - ra_edit_from) * k; ra_render_page(fr0, RG_ROOT, 1); }
static void ra_edit_go(int on) { ra_edit_from = ra_edit_e; ra_edit_on = on; }
static void ra_search_clear(void)
{
    ra_q[0] = ra_q_sent[0] = 0; ra_q_typed = 0;
    ra_list_reset(0);
    ra_zero(RG_ROOT); ra_edit_go(0);
}
static void ra_search_close(void)
{
    ra_search_clear(); if (ra_edit_from <= 0) return;
    const double t0 = now_ms() - 16; double t; do { t = (now_ms() - t0) / 240; if (t > 1) t = 1; ra_edit_frame((float)ease_out(t)); present(); } while (t < 1);
}
/* one turn of the app, also while the finger is on the page (1: draw it again); what moves by itself in it */
static int ra_tick(void) { int ch = ra_poll(); ra_page_more(); return ch; }
static int ra_busy(void)
{
    int busy = ra_ls[0].state == 1 || ra_ls[1].state == 1 || ra_ct_state == 1 || ra_active();
    for (int k = 0; k < ra_sr.n && !busy; k++) busy = ra_sr.s[k].busy && ra_stack[ra_sp] == RG_SRCS;
    return busy;
}
static int ra_fades(void) { double t = now_ms(); return t < toast_until + 40 || t - ra_tab_t0 < 240 || sw_busy(); }
static int ra_held_anim(void) { return ra_tick() | ra_busy() | ra_fades(); }
static void ra_lit(void *u, int lit) { (void)u; fm_press_vis = lit; sw_held = lit && fm_press_kind == RH_SRCSW ? (const void *)&ra_sr.s[fm_press_idx].on : 0; ra_render(); }
/* barra de busqueda con nuestro teclado: resultados al escribir (con espera), tecla Buscar,
 * cancelar y borrar. Si se toco algo de la lista mientras tanto, lo devuelve en *rk / *ri. */
static void ra_search_edit(int *rk, int *ri)
{
    struct ebuf e = { ra_q, (int)strlen(ra_q), sizeof ra_q - 1, (int)strlen(ra_q) }; tf_use(&e);
    *rk = 0; *ri = -1;
    if (ra_edit_e < 0.5f) ra_zero(RG_ROOT); else ls_rest(&ra_f[RG_ROOT]);
    ra_editing = 1; ra_edit_go(1);
    kb_layer = 0; kb_shift = 0; kb_layout(tr("Buscar"));
    if (ra_edit_from < 1) kb_begin_with(&e, ra_edit_redraw, ra_edit_frame); else kb_begin(&e, fr0, ra_edit_redraw);
    struct pkt p; char last[96]; snprintf(last, sizeof last, "%s", ra_q);
    for (;;) {
        int dirty = ra_poll();
        ra_page_more();
        if (strcmp(last, ra_q)) { snprintf(last, sizeof last, "%s", ra_q); ra_q_typed = now_ms(); dirty = 1; }
        if (ra_q_typed > 0 && now_ms() - ra_q_typed > 450) { ra_search_now(); dirty = 1; }
        int spin = ra_ls[0].state == 1 || ra_active(); dirty |= tf_blink();
        if (dirty || spin) { ra_edit_redraw(fr0, -1); present(); }
        if (!read_pkt(&p, spin ? 40 : 120)) continue;
        if (!p.down) continue;
        if (p.y >= KB_Y) {
            int r = kb_touch(&p, &e, fr0, ra_edit_redraw, 0);
            if (r == K_ENTER) { ra_search_now(); break; }
            if (r == K_HOME && home_page(kb_hx, kb_hy)) break;
            continue;
        }
        int y = p.y, moved = 0, idx = -1, k = fm_hit_at(p.x, p.y, &idx); const int home = kb_bar(p.x, y), bk = home ? 0 : app_back_from(p.x, y, k == FH_BAR);      /* from a side: out of the search, like Cancel */
        if (home > 0) break;
        if (home < 0 || bk < 0) { ra_edit_redraw(fr0, -1); present(); continue; }
        if (bk) k = FH_CANCEL;
        const int list = y >= ra_hdr_bot() && ra_q[0];
        if (k == FH_BAR) { tf_touch(&e, 0, ra_edit_redraw); continue; }
        if (list) fl_press(ra_lim(RG_ROOT), y);
        while (cur_down && !(moved && list) && read_pkt(&p, 3000)) if (abs(cur_y - y) > (list ? 8 : 12)) moved = 1;
        if (touch_cut) { fl_stop(&ra_f[RG_ROOT]); TOUCH_GONE(); ra_edit_redraw(fr0, -1); present(); continue; }
        if (moved && list) {                         /* arrastrar los resultados: siguen al dedo mientras el teclado se va (iOS) */
            if (ra_q_typed > 0) { ra_search_now(); fl_press(ra_lim(RG_ROOT), y); }
            ra_editing = 0;
            struct ltouch lt = { .f = ra_lim(RG_ROOT), .draw = ra_lit, .anim = ra_held_anim }; ls_drag_kb(&lt, cur_y > y ? y + 8 : y - 8, 0);
            kb_end(); return;
        }
        fl_stop(&ra_f[RG_ROOT]);
        if (k == FH_CANCEL) { ra_q[0] = 0; e.len = e.cur = 0; break; }
        if (k == FH_CLEAR) { ra_q[0] = 0; e.len = e.cur = 0; kb_autoshift(&e); if (kb_off) kb_reveal(fr0, ra_edit_redraw); continue; }
        if (moved) { ra_search_now(); break; }
        if (k >= RH_ST && y < KB_Y) { *rk = k; *ri = idx; break; }
    }
    kb_dst = fr0; kb_rd = ra_edit_redraw; ra_editing = 0;
    if (*rk) { fm_press(*rk, *ri); fm_press_vis = 1; }                         /* what was tapped, lit while the keyboard leaves */
    if (!ra_q[0]) { ra_search_clear(); kb_end_with(ra_edit_frame); } else if (!kb_off) kb_hide();      /* con texto, la cabecera de busqueda se queda (Cancelar la cierra) */
    kb_end();
}

/* ------------------------------------------------------------------ acciones */
static void ra_fav_tap(const struct ra_station *s0)
{
    struct ra_station s = *s0;
    if (ra_fav_toggle(ra_lb, &s) < 0) { toast(tr("No caben más favoritas")); return; }
    ra_save_lib();
}
static void ra_add_station(void)
{
    char url[RA_URLN] = "", norm[RA_URLN], name[96], host[96];
    if (!fm_edit_plain(tr("URL de la emisora"), "http://", url, sizeof url - 1)) return;
    if (ra_url_norm(url, norm, sizeof norm)) { toast(tr("URL no válida")); return; }
    ra_url_host(norm, host, sizeof host);
    snprintf(name, sizeof name, "%s", host);
    if (!line_edit(tr("Nombre"), host, name, sizeof name - 1)) return;
    int r = ra_own_add(ra_lb, name, norm);
    if (r == -2) toast(tr("Esa emisora ya está en la lista"));
    else if (r == -3) toast(tr("No caben más emisoras"));
    else if (r < 0) toast(tr("URL no válida"));
    else { ra_save_lib(); toast(tr("Emisora añadida")); }
}
static void ra_own_menu(int i)
{
    if (i < 0 || i >= ra_lb->nown) return;
    struct ra_station *s = &ra_lb->own[i];
    const char *o[3] = { tr("Renombrar"), tr("Editar URL"), tr("Eliminar") };
    int r = action_sheet(s->name, o, 3, 2);
    if (r == 0) {
        char n[96]; snprintf(n, sizeof n, "%s", s->name);
        if (line_edit(tr("Nombre"), s->name, n, sizeof n - 1)) { ra_clean(n); if (n[0]) { snprintf(s->name, sizeof s->name, "%s", n); ra_save_lib(); } }
    } else if (r == 1) {
        char u[RA_URLN], norm[RA_URLN]; snprintf(u, sizeof u, "%s", s->url);
        if (fm_edit_plain(tr("Editar URL"), "http://", u, sizeof u - 1)) {
            if (ra_url_norm(u, norm, sizeof norm)) toast(tr("URL no válida"));
            else { snprintf(s->url, sizeof s->url, "%s", norm); ra_save_lib(); }
        }
    } else if (r == 2) { ra_own_del(ra_lb, i); ra_save_lib(); }
}
/* ------------------------------------------------------------------ fuentes */
static void ra_src_toggle(int i)                         /* (the knob goes by itself: fm_switch) */
{
    if (i < 0 || i >= ra_sr.n) return;
    struct ra_src *s = &ra_sr.s[i];
    s->on = !s->on;
    ra_save_srcs();
    if (s->on && s->type > RSRC_EU && s->type != RSRC_RBX && (s->err || !s->fetched)) ra_src_fetch(i, -1, 0);
}
static void ra_src_add_ui(void)
{
    if (ra_sr.n >= RA_MAXSRC) { toast(tr("No caben más fuentes")); return; }
    char in[RA_URLN] = "", url[RA_URLN];
    if (!fm_edit_plain(tr("Añadir fuente"), tr("URL de una lista de emisoras"), in, sizeof in - 1)) return;
    int t = ra_src_detect(in, url, sizeof url);
    if (t < 0 || strlen(url) >= sizeof ra_sr.s[0].url) { toast(tr("URL no válida")); return; }
    if (ra_src_find_url(&ra_sr, url) >= 0) { toast(tr("Esa fuente ya está")); return; }
    struct ra_src *s = ra_src_add(&ra_sr, t, url, "");
    if (!s) return;
    ra_save_srcs();
    lg("radio: fuente nueva %s (tipo %d)", url, t);
    toast(tr("Fuente añadida"));
    ra_src_fetch(ra_sr.n - 1, -1, 1);
}
static void ra_src_menu(int i)
{
    if (i < 0 || i >= ra_sr.n) return;
    struct ra_src *s = &ra_sr.s[i];
    if (s->type == RSRC_RB) return;                  /* el directorio: solo el interruptor */
    enum { A_OPEN, A_REFRESH, A_RENAME, A_URL, A_DEL };
    const char *o[5]; int act[5], n = 0, del = -1, user = s->type > RSRC_EU;
    if (s->on) { o[n] = tr("Abrir"); act[n++] = A_OPEN; }
    if (user && s->type != RSRC_RBX) { o[n] = tr("Actualizar"); act[n++] = A_REFRESH; }
    if (user) { o[n] = tr("Renombrar"); act[n++] = A_RENAME; o[n] = tr("Editar URL"); act[n++] = A_URL; del = n; o[n] = tr("Eliminar fuente"); act[n++] = A_DEL; }
    if (!n) return;
    char title[300]; snprintf(title, sizeof title, "%s", user ? s->url : ra_src_name(s));
    int a = action_sheet(title, o, n, del);
    if (a < 0 || a >= n) return;
    switch (act[a]) {
    case A_OPEN: ra_src_open(i, 0); ra_push(RG_LIST); break;
    case A_REFRESH: ra_src_fetch(i, -1, 1); break;
    case A_RENAME: {
        char nm[56]; snprintf(nm, sizeof nm, "%s", s->name);
        if (line_edit(tr("Renombrar"), tr("Nombre"), nm, sizeof nm - 1)) { ra_clean(nm); if (nm[0]) { snprintf(s->name, sizeof s->name, "%s", nm); s->named = 1; ra_save_srcs(); } }
        break; }
    case A_URL: {
        char in[RA_URLN], url[RA_URLN]; snprintf(in, sizeof in, "%s", s->url);
        if (!fm_edit_plain(tr("Editar URL"), tr("URL de una lista de emisoras"), in, sizeof in - 1)) break;
        int t = ra_src_detect(in, url, sizeof url);
        if (t < 0 || strlen(url) >= sizeof s->url) { toast(tr("URL no válida")); break; }
        if (!strcmp(url, s->url)) break;
        int k = ra_src_find_url(&ra_sr, url); if (k >= 0 && k != i) { toast(tr("Esa fuente ya está")); break; }
        char c[200]; ra_list_cache(s->sid, c, sizeof c); unlink(c);
        snprintf(s->url, sizeof s->url, "%s", url); s->sid = ra_hash(url); s->type = (unsigned char)t; s->err = 0; s->fetched = 0; s->n = 0;
        if (!s->named) ra_url_host(url, s->name, sizeof s->name);
        ra_save_srcs();
        ra_src_fetch(i, -1, 1);
        break; }
    case A_DEL:
        if (confirm(tr("¿Eliminar la fuente?"), tr("Eliminar"))) {
            char c[200]; ra_list_cache(s->sid, c, sizeof c); unlink(c);
            ra_src_del(&ra_sr, i); ra_save_srcs();
        }
        break;
    }
}
static void ra_tap(int k, int i);
static void ra_search_ui(void)
{
    int k, i; ra_search_edit(&k, &i); fm_unpress();
    if (k >= RH_ST) ra_tap(k, i);
}
static void ra_tap(int k, int i)
{
    struct ra_station *s;
    switch (k) {
    case FH_BACK: ra_pop(); break;
    case FH_BAR: ra_search_ui(); break;
    case FH_CLEAR: ra_q[0] = 0; ra_search_ui(); break;
    case FH_CANCEL: ra_search_close(); break;
    case RH_ST: if ((s = ra_station_at(i)) && !(ra_is_cur(s) && ra_active())) ra_play(s); break;
    case RH_STAR: if ((s = ra_station_at(i))) ra_fav_tap(s); break;
    case RH_OWNMORE: ra_own_menu(i & 0xffff); break;
    case RH_TAB:
        if (ra_tab != i) { ra_tab = i; ra_tab_t0 = now_ms(); ra_zero(RG_ROOT); if (ra_cf.tab != i) { ra_cf.tab = i; ra_conf_dirty = 1; } }
        break;
    case RH_NAV:
        if (i == 0) { ra_list_open(1, RL_TOP, "", tr("Más escuchadas")); ra_push(RG_LIST); }
        else if (i == 1) { ra_list_open(1, RL_COUNTRY, ra_cf.cc, ra_cf.cname); ra_push(RG_LIST); }
        else { if (ra_ct_state != 1 && ra_ct_state != 2) ra_ctry_fetch(); ra_push(RG_CTRY); }
        break;
    case RH_GENRE: if (i >= 0 && i < RA_NGENRE) { ra_list_open(1, RL_TAG, RA_GENRES[i].tag, tr(RA_GENRES[i].key)); ra_push(RG_LIST); } break;
    case RH_CTRY:
        if (i >= 0 && i < ra_nct) {
            snprintf(ra_cf.cc, sizeof ra_cf.cc, "%s", ra_ct[i].cc); snprintf(ra_cf.cname, sizeof ra_cf.cname, "%s", ra_ct[i].name);
            ra_save_conf(); ra_conf_dirty = 0;
            ra_render(); present();
            ra_pop();
        }
        break;
    case RH_ADD: ra_add_station(); break;
    case RH_RETRY:
        if (i == 2) ra_ctry_fetch();
        else if (i == 1 && ra_ls[1].sid && !ra_ls[1].base[0]) ra_src_open(ra_src_ix(&ra_sr, ra_ls[1].sid), 1);
        else if (i == 0 || i == 1) ra_list_more(i);
        break;
    case RH_SRC: if (i >= 0 && i < ra_sr.n) { ra_src_open(i, 0); ra_push(RG_LIST); } break;
    case RH_SRCMGR: ra_push(RG_SRCS); break;
    case RH_SRCROW: ra_src_menu(i); break;
    case RH_SRCSW: ra_src_toggle(i); break;
    case RH_SRCADD: ra_src_add_ui(); break;
    case RH_MSTAR: ra_fav_tap(&ra_np.cur); break;
    case RH_MPLAY: if (ra_active()) ra_stop(); else { struct ra_station c = ra_np.cur; ra_play(&c); } break;
    }
}

/* ------------------------------------------------------------------ la app */
static void radio_app_at(int ix, int iy)
{
    if (!ra_load()) {
        toast(tr("No hay memoria suficiente"));
        double t = now_ms(); while (now_ms() - t < 1700) launcher_present();
        launcher_present();
        return;
    }
    fm_pa = img_under; fm_pb = img_sheet; have_under = 0;
    ra_sp = 0; ra_stack[0] = RG_ROOT; memset(ra_f, 0, sizeof ra_f);
    ra_editing = 0; ra_edit_e = 0; ra_q[0] = ra_q_sent[0] = 0; ra_q_typed = 0; ra_tab_t0 = 0; ra_conf_dirty = 0;
    ra_tab = (ra_lb->nfav || ra_lb->nrec || ra_lb->nown) ? ra_cf.tab : 1;      /* sin nada guardado: a explorar */
    fm_unpress();
    ra_list_reset(0); ra_list_reset(1);
    ra_pl_sync();
    int gone = 0;
    render_launcher(img_base, now_ms());
    ra_render_page(fm_pb, RG_ROOT, 1);
    app_zoom_open(img_base, fm_pb, ix, iy);
    sb_flash(&ra_f[RG_ROOT]);
    struct pkt p; int dirty = 1, old = cur_down, self = app_by_id("radio"); double spun = 0;      /* old: the finger that opened the app is still down */
    for (;;) {
        if (ra_tick()) dirty = 1;
        int pg = ra_stack[ra_sp], roll, busy = ra_busy(); struct fling *f = ra_lim(pg);
        roll = fl_step(f);
        if (busy && now_ms() - spun > 95) { spun = now_ms(); dirty = 1; }
        int anim = roll || ra_fades();
        if (dirty || anim || (sb_active(f) && !sb_fade(fr0, f))) { ra_render(); present(); dirty = 0; }
        if (!read_pkt(&p, anim ? 0 : sb_wait(f, busy ? 60 : 250))) continue;
        if (!p.down || old) { old = p.down; continue; }
        /* a finger */
        int sx = p.x, sy = p.y, idx, kind = fm_hit_at(sx, sy, &idx), top = ra_top(pg);
        fm_press(kind, idx);
        struct ltouch lt = { .f = f, .draw = ra_lit, .anim = ra_held_anim, .top = top, .bot = ra_bottom(), .self = self, .back = 1, .press = kind && kind != RH_MINI };
        int r = ls_touch(&lt, sx, sy);
        fm_press_vis = 1; dirty = 1;
        if (r == LT_TAP && kind) {
            /* what opens another page leaves its row lit under it; the rest is done over the page as it was */
            if (!(kind == RH_NAV || kind == RH_GENRE || kind == RH_SRC || kind == RH_SRCMGR)) { fm_unpress(); ra_render(); present(); }
            ra_tap(kind, idx);
        }
        fm_unpress();
        if (r == LT_TAP && !kind && sy < top && f->pos > 0) fl_to(f, 0);        /* the title, like the status bar: to the top */
        if (r == LT_HOME) { gone = 1; break; }
        if (r == LT_BACK) { if (ra_sp) ra_pop(); else if (ra_q[0]) ra_search_close(); else break; }      /* one thing at a time: the search, then the app */
    }
    drain_until_up();
    /* al salir: la radio sigue (hilo vigilante); lo de pantalla se suelta */
    if (ra_conf_dirty) { ra_save_conf(); ra_conf_dirty = 0; }
    ra_list_reset(0); ra_list_reset(1);
    free(ra_ls[0].it); ra_ls[0].it = 0; free(ra_ls[1].it); ra_ls[1].it = 0;
    free(ra_ct); ra_ct = 0; ra_nct = 0; ra_ct_state = 0;
    ra_unload();
    ra_sp = 0; ra_editing = 0; ra_edit_e = 0;
    have_under = 0;
    if (gone) { launcher_present(); return; }
    memcpy(fm_pb, fr0, HM_FRAME_BYTES);
    render_launcher(img_base, now_ms());
    app_zoom_close(img_base, fm_pb, ix, iy);
    launcher_present();
}
