/* ytmusic.inc.c - the Online Music interface of ByOS: search, home shelves, albums, playlists
 * and artists, playback through the stock HiBy player (audio files cached on the SD card).
 *
 * It is an interface without a service. An app package whose manifest says
 * provides=onlinemusic brings the service (a backend program and the service's own texts); it
 * appears in the launcher with its own name and icon, and tapping it opens this interface on
 * that backend (omusic_open). Without such a package there is no icon and nothing to open. The
 * optional relay tab speaks the same pages over HTTP to a server on the local network.
 * See docs/YT_MUSIC.md and docs/APP_FORMAT.md ("Service providers"). */
#include "ytmusic_core.inc.c"
#include "ytmusic_net.inc.c"
#include "ytmusic_ui.inc.c"

static int ym_app_idx = -1;          /* the provider's entry in apps[] while the interface is open */
static int ym_edit_tap_k, ym_edit_tap_i;
static int ym_gone_req;
static double ym_search_typed;
static double ym_now_t;

static float ym_maxpos(int idx)
{
    struct ym_nav *n = &ym_navs[idx];
    int top = n->page == YP_ROOT ? 160 : n->page == YP_SEARCH ? 120 : 78;
    int bottom = ym_bottom();
    float m = (float)(n->ch - (bottom - top));
    return m > 0 ? m : 0;
}

/* ------------------------------------------------------------------ page transitions */
static int ym_push_page(int page)
{
    if (ym_sp >= YM_PAGE_MAX - 1) return -1;
    memcpy(fm_pa, fr0, HM_FRAME_BYTES);
    fm_press_kind = 0; fm_press_idx = -1;
    ym_sp++;
    struct ym_nav *n = &ym_navs[ym_sp];
    memset(n, 0, sizeof *n);
    n->page = page; n->t0 = now_ms();
    if (page == YP_SET) { ym_cache_measure(); }
    if (page == YP_DETAIL) { n->det.kind = YMK_UNKNOWN; }
    ym_render_page(fm_pb, page, 0);
    double t0 = now_ms();
    for (;;) {
        double t = (now_ms() - t0) / 300.0; if (t > 1) t = 1;
        fm_compose(fm_pa, fm_pb, (int)(W * (1 - ease_out(t))));
        present();
        if (t >= 1) break;
    }
    return ym_sp;
}

static void ym_pop_from(int x0)
{
    if (ym_sp <= 0) return;
    fm_press_kind = 0; fm_press_idx = -1;
    ym_render_page(fm_pb, ym_navs[ym_sp].page, 0);
    ym_render_page(fm_pa, ym_navs[ym_sp - 1].page, 0);
    double t0 = now_ms(), ms = 260.0 * (W - x0) / W + 60;
    for (;;) {
        double t = (now_ms() - t0) / ms; if (t > 1) t = 1;
        fm_compose(fm_pa, fm_pb, x0 + (int)((W - x0) * ease_out(t)));
        present();
        if (t >= 1) break;
    }
    ym_nav_free(&ym_navs[ym_sp]);
    memset(&ym_navs[ym_sp], 0, sizeof ym_navs[ym_sp]);
    ym_sp--;
    ym_navs[ym_sp].vel = 0;
}

/* opens an album / playlist / artist page; the tapped item fills the header until the page loads */
static int ym_open_detail(const struct ym_item *it)
{
    if (ym_conf.mode == 1 && !ym_conf.url[0]) { toast(tr("Configura el relay en Ajustes")); return -1; }
    if (!it || !ym_valid_id(it->id)) return -1;
    int kind = it->kind;
    if (kind != YMK_ALBUM && kind != YMK_PLAYLIST && kind != YMK_ARTIST) return -1;
    if (ym_sp >= YM_PAGE_MAX - 1) return -1;
    memcpy(fm_pa, fr0, HM_FRAME_BYTES);
    fm_press_kind = 0; fm_press_idx = -1;
    ym_sp++;
    struct ym_nav *n = &ym_navs[ym_sp];
    memset(n, 0, sizeof *n);
    n->page = YP_DETAIL; n->t0 = now_ms();
    n->det.kind = kind; n->det.state = 1;
    n->det.hdr = *it;
    if (kind != YMK_ARTIST) n->det.hdr.extra[0] = 0;     /* year / count come with the page */
    ym_cpy(n->det.thumb0, sizeof n->det.thumb0, it->thumb);
    ym_req_detail(ym_sp, kind, it->id);
    ym_render_page(fm_pb, YP_DETAIL, 0);
    double t0 = now_ms();
    for (;;) {
        double t = (now_ms() - t0) / 300.0; if (t > 1) t = 1;
        fm_compose(fm_pa, fm_pb, (int)(W * (1 - ease_out(t))));
        present();
        if (t >= 1) break;
    }
    return ym_sp;
}

/* ------------------------------------------------------------------ search (keyboard) */
static void ym_search_redraw(uint16_t *d, int pressed)
{
    ym_render_page(d, YP_SEARCH, 1);
    kb_draw(d, pressed);
    draw_toast(d);
}

static void ym_search_commit(int force)
{
    char q[sizeof ym_search.q]; ym_cpy(q, sizeof q, ym_search.q); ym_trim(q);   /* "daft " = "daft" */
    if (strlen(q) < 2) {
        ym_list_free(&ym_search.items);
        ym_search.state = 0; ym_search.rc = 0; ym_search.qsent[0] = 0;
        return;
    }
    if (!force && !strcmp(q, ym_search.qsent) && ym_search.type == ym_search_tab) return;
    ym_list_free(&ym_search.items);
    ym_req_search(q, ym_search_tab);
}

static void ym_search_edit_ui(void)
{
    if (ym_sp <= 0 || ym_navs[ym_sp].page != YP_SEARCH) return;
    struct ebuf e = { ym_search.q, (int)strlen(ym_search.q), sizeof ym_search.q - 1, (int)strlen(ym_search.q) };
    ym_editing = 1; ym_edit_e = 1.f;
    kb_layer = 0; kb_shift = 0; kb_layout(tr("Buscar"));
    kb_begin(&e, fr0, ym_search_redraw);
    char last[80]; ym_cpy(last, sizeof last, ym_search.q);
    double qtyped = 0, blink = now_ms();
    int dirty = 1;
    for (;;) {
        if (ym_poll()) dirty = 1;
        if (strcmp(last, ym_search.q)) {
            ym_cpy(last, sizeof last, ym_search.q);
            qtyped = now_ms();
            if (strlen(ym_search.q) < 2) { ym_list_free(&ym_search.items); ym_search.state = 0; ym_search.rc = 0; ym_search.qsent[0] = 0; }
            dirty = 1;
        }
        if (qtyped > 0 && now_ms() - qtyped > 450) { ym_search_commit(0); qtyped = 0; dirty = 1; }
        if (now_ms() - blink > 530) { blink = now_ms(); dirty = 1; }
        int spin = ym_search.state == 1;
        if (dirty || spin) { ym_search_redraw(fr0, -1); present(); dirty = 0; }
        struct pkt p;
        if (!read_pkt(&p, spin ? 40 : 120)) continue;
        if (!p.down) continue;
        if (!kb_off && p.y >= KB_Y) {
            int r = kb_touch(&p, &e, fr0, ym_search_redraw, 0);
            if (r == K_ENTER) { qtyped = 0; ym_search_commit(1); break; }
            dirty = 1;
            continue;
        }
        int y = p.y, moved = 0, idx, k = fm_hit_at(p.x, p.y, &idx);
        while (cur_down && read_pkt(&p, 3000)) if (abs(cur_y - y) > 12) moved = 1;
        if (k == FH_CLEAR) {
            ym_search.q[0] = 0; e.len = e.cur = 0; kb_autoshift(&e);
            ym_list_free(&ym_search.items); ym_search.state = 0; ym_search.rc = 0; ym_search.qsent[0] = 0;
            if (kb_off) kb_reveal(fr0, ym_search_redraw);
            dirty = 1; continue;
        }
        if (k == FH_BAR) { if (kb_off) kb_reveal(fr0, ym_search_redraw); continue; }
        if (moved) { if (!kb_off) kb_hide(); break; }       /* dragging the list puts the keyboard away (iOS) */
        if (k) { ym_edit_tap_k = k; ym_edit_tap_i = idx; break; }
        if (!kb_off) kb_hide();
        break;
    }
    kb_dst = fr0; kb_rd = ym_search_redraw;
    if (!kb_off) kb_hide();
    kb_end();
    ym_editing = 0; ym_edit_e = 0.f;
}

static void ym_tap(int k, int i);

static void ym_do_search_edit(void)
{
    ym_edit_tap_k = 0; ym_edit_tap_i = -1;
    ym_search_edit_ui();
    int k = ym_edit_tap_k, i = ym_edit_tap_i;
    ym_edit_tap_k = 0;
    ym_render(); present();
    if (k) ym_tap(k, i);
}

static void ym_search_set_tab(int tab)
{
    if (tab < 0 || tab > 3) return;
    if (tab == ym_search_tab) return;
    ym_search_tab = tab; ym_seg_t0 = now_ms();
    ym_navs[ym_sp].pos = 0; ym_navs[ym_sp].vel = 0;
    if (strlen(ym_search.q) >= 2) ym_search_commit(1);
}

/* ------------------------------------------------------------------ actions */
static int ym_play_items(const struct ym_item *items, int n, int start, const char *title, int shuffle)
{
    int r = ym_play_list(items, n, start, title, shuffle);
    if (r == YM_ERR_SD) toast(tr("No hay tarjeta SD"));
    else if (r < 0) toast(tr("No se pudo reproducir"));
    else ym_now_t = 0;
    return r;
}

static void ym_edit_relay(void)
{
    char url[200]; ym_cpy(url, sizeof url, ym_conf.url);
    if (!fm_edit_plain(tr("Dirección del relay"), "http://192.168.1.20:8765", url, sizeof url - 1)) return;
    char norm[200];
    if (ym_url_norm(url, norm, sizeof norm)) { toast(tr("URL no válida")); return; }
    if (strcmp(norm, ym_conf.url)) {
        ym_cpy(ym_conf.url, sizeof ym_conf.url, norm);
        ym_conf_save();
        ym_ping_state = 0;
        if (ym_home) { ym_home_free(ym_home); ym_home = 0; }
        if (ym_conf.url[0]) ym_req_home();
    }
}

static void ym_clear_cache_ui(void)
{
    if (!confirm(tr("¿Borrar la caché de audio y carátulas?"), tr("Borrar caché"))) return;
    ym_clear_cache();
    ym_cache_measure();
    toast(tr("Caché borrada"));
}

static void ym_tap(int k, int i)
{
    struct ym_nav *nav = &ym_navs[ym_sp];
    int pg = nav->page;
    switch (k) {
    case FH_BACK: if (ym_sp > 0) ym_pop_from(0); break;
    case FH_BAR:
        if (pg == YP_ROOT) {
            ym_search.q[0] = 0; ym_search.qsent[0] = 0;
            ym_list_free(&ym_search.items); ym_search.state = 0; ym_search.rc = 0;
            int ni = ym_push_page(YP_SEARCH);
            if (ni >= 0) ym_do_search_edit();
        } else if (pg == YP_SEARCH) ym_do_search_edit();
        break;
    case FH_CLEAR:
        ym_search.q[0] = 0;
        ym_list_free(&ym_search.items); ym_search.state = 0; ym_search.rc = 0; ym_search.qsent[0] = 0;
        if (pg == YP_SEARCH) ym_do_search_edit();
        break;
    case FH_RETRY:
        if (pg == YP_ROOT) ym_req_home();
        else if (pg == YP_SEARCH) ym_search_commit(1);
        else if (pg == YP_DETAIL) {
            if (nav->det.hdr.id[0] && !(ym_conf.mode == 1 && !ym_conf.url[0])) { ym_req_detail(ym_sp, nav->det.kind, nav->det.hdr.id); nav->det.state = 1; }
        }
        break;
    case YH_RTAB: {
        int mode = i == 1 ? 1 : 0;            /* tab 0: the provider's backend on the device; tab 1: relay */
        if (mode != ym_conf.mode) {
            ym_conf.mode = mode; ym_conf_save();
            nav->pos = 0; nav->vel = 0;
            if (ym_home) { ym_home_free(ym_home); ym_home = 0; }
            if (mode == 0 || ym_conf.url[0]) ym_req_home();
        }
        break; }
    case YH_MORE: if (pg == YP_ROOT) ym_push_page(YP_SET); break;
    case YH_OPEN_SET: if (pg == YP_ROOT) ym_push_page(YP_SET); break;
    case YH_SEG: ym_search_set_tab(i); break;
    case YH_OPEN_RELAY: ym_push_page(YP_SET); break;
    case YH_SET_URL: ym_edit_relay(); break;
    case YH_PING:
        if (ym_conf.url[0] && ym_ping_state != 1) ym_req_ping();
        break;
    case YH_CLEAR_CACHE: ym_clear_cache_ui(); break;
    case YH_CARD:
        if (ym_home && pg == YP_ROOT) {
            int s = i >> 8, j = i & 0xff;
            if (s >= 0 && s < ym_home->nsec && j >= 0 && j < ym_home->sec[s].items.n) {
                struct ym_item *it = &ym_home->sec[s].items.it[j];
                if (it->kind == YMK_SONG) ym_play_items(ym_home->sec[s].items.it, ym_home->sec[s].items.n, j, ym_home->sec[s].title, 0);
                else ym_open_detail(it);
            }
        }
        break;
    case YH_ROW:
        if (pg == YP_SEARCH) {
            if (i >= 0 && i < ym_search.items.n) {
                struct ym_item *it = &ym_search.items.it[i];
                if (it->kind == YMK_SONG) ym_play_items(ym_search.items.it, ym_search.items.n, i, ym_search.q, 0);
                else ym_open_detail(it);
            }
        } else if (pg == YP_DETAIL) {
            struct ym_detail *d = &nav->det;
            if (i >= 0 && i < d->items.n) {
                struct ym_item *it = &d->items.it[i];
                if (it->kind == YMK_SONG) ym_play_items(d->items.it, d->items.n, i, d->hdr.title, 0);
                else if (it->kind == YMK_ALBUM) ym_open_detail(it);
            }
        }
        break;
    case YH_DET_PLAY:
        if (pg == YP_DETAIL) {
            int first = -1;
            for (int j = 0; j < nav->det.items.n && first < 0; j++) if (nav->det.items.it[j].kind == YMK_SONG) first = j;
            if (first >= 0) ym_play_items(nav->det.items.it, nav->det.items.n, first, nav->det.hdr.title, 0);
        }
        break;
    case YH_DET_SHUFFLE:
        if (pg == YP_DETAIL) {
            int n = nav->det.items.n, ns = 0, pick = -1;
            for (int j = 0; j < n; j++) if (nav->det.items.it[j].kind == YMK_SONG) ns++;
            if (ns > 0) {
                int r = (int)(now_ms() / 7) % ns;
                for (int j = 0; j < n; j++) if (nav->det.items.it[j].kind == YMK_SONG && r-- == 0) { pick = j; break; }
                ym_play_items(nav->det.items.it, n, pick, nav->det.hdr.title, 1);
            }
        }
        break;
    case YH_MPLAY: ym_queue_toggle(); break;
    case YH_MINI:
        if (ym_now.have) {
            ym_render(); present();
            memcpy(img_under, fr0, HM_FRAME_BYTES);
            int r = np_app_run(img_under, -2, -1);
            if (r == NU_HOME) ym_gone_req = 1;
        }
        break;
    }
}

/* ------------------------------------------------------------------ the service provider */
static int omusic_is_provider(const struct hpk_info *in) { return in && !strcmp(in->provides, YM_PROVIDES); }

static void ym_queue_stop(void)
{
    pthread_mutex_lock(&ym_qmu);
    ym_qs.on = 0; ym_qs.started = 0; ym_qs.gen++;      /* a download in flight sees it and stops */
    pthread_cond_broadcast(&ym_qcv);
    pthread_mutex_unlock(&ym_qmu);
}

/* makes the package pk the provider in use: backend path (the real directory when the app
 * lives on the SD card), data and cache folders, config and the service's texts in the
 * language in use. Another provider's queue is stopped first. */
static void ym_prov_use(const struct hpk_info *pk)
{
    if (strcmp(ym_prov.id, pk->id)) {
        ym_queue_stop();
        ym_thumb_clear();
        ym_prov_paths(&ym_prov, pk->id);
        ym_conf_load();
        if (ym_conf.mode < 0) { ym_conf.mode = 0; ym_conf_save(); }   /* default: the backend, on the device */
    }
    char adir[256]; app_real_dir(pk, adir, sizeof adir);
    snprintf(ym_prov.exe, sizeof ym_prov.exe, "%s/%s", adir, pk->exec);
    ym_cpy(ym_prov.name, sizeof ym_prov.name, pkg_name(pk));
    char ini[300]; snprintf(ini, sizeof ini, "%s/service.ini", adir);
    char *t = fm_slurp(ini, 96 * 1024, 0);
    ym_svc_parse(t, lang_code(), ym_prov.txt);
    free(t);
}

/* the package is going away (uninstall): its queue stops; with "delete its data" the cache on
 * the card goes too (appdata/<id> is removed by the installer) */
static void omusic_pkg_removed(const struct hpk_info *in, int purge)
{
    if (!omusic_is_provider(in)) return;
    struct ym_prov gone; memset(&gone, 0, sizeof gone);
    ym_prov_paths(&gone, in->id);
    if (!strcmp(ym_prov.id, in->id)) {
        ym_queue_stop();
        ym_now_refresh();
        ym_thumb_clear();
        ym_svc_free(ym_prov.txt);
        ym_prov.id[0] = 0; ym_prov.exe[0] = 0;
    }
    if (purge && sd_present()) ym_rm_tree(gone.cache, 0);
    lg("musica online: proveedor %s desinstalado%s", in->id, purge ? " (con sus datos)" : "");
}

/* ------------------------------------------------------------------ the app
 * a = the provider's entry in apps[] (an installed package with provides=onlinemusic) */
static void omusic_open(int a, int ix, int iy)
{
    struct hpk_info *pk = a >= 0 && a < NAPPS ? apps[a].ext : 0;
    if (!omusic_is_provider(pk)) { launcher_present(); return; }
    ym_prov_use(pk);
    ym_app_idx = a; last_app = a;
    ym_dirs();
    ym_thumb_want_fn = ym_thumb_want;
    ym_app_open = 1;
    ym_jobs_start();
    ym_dl_start();

    fm_pa = img_under; fm_pb = img_sheet; have_under = 0;
    /* clean UI state from a previous visit (the download queue stays alive if it was playing) */
    for (int s = 1; s <= YM_PAGE_MAX - 1; s++) { ym_nav_free(&ym_navs[s]); memset(&ym_navs[s], 0, sizeof ym_navs[s]); }
    ym_sp = 0;
    memset(&ym_navs[0], 0, sizeof ym_navs[0]); ym_navs[0].page = YP_ROOT;
    ym_search_free(&ym_search); memset(&ym_search, 0, sizeof ym_search);
    ym_search_tab = 0; ym_seg_t0 = now_ms();
    if (ym_home) { ym_home_free(ym_home); ym_home = 0; }
    ym_editing = 0; ym_edit_e = 0;
    ym_ping_state = 0;
    fm_press_kind = 0; fm_press_idx = -1;
    ym_gone_req = 0;
    ym_now_refresh();
    ym_cache_measure();
    if (ym_conf.mode == 0 || ym_conf.url[0]) ym_req_home();
    lg("musica online: abrir %s (%s%s)", ym_prov.id, ym_conf.mode == 1 ? "relay" : "direct", ym_conf.mode == 1 ? (ym_conf.url[0] ? " configurado" : " sin configurar") : "");

    render_launcher(img_base, now_ms());
    ym_render_page(fm_pb, YP_ROOT, 1);
    double t0 = now_ms();
    for (;;) {
        double t = (now_ms() - t0) / 300.0; if (t > 1) t = 1; double e = ease_out(t);
        int w = (int)(L.icon + (W - L.icon) * e), h = (int)(L.icon + (H - L.icon) * e);
        zoom_frame_app(fr0, img_base, 32 - (int)(8 * e), fm_pb, (int)(ix * (1 - e)), (int)(iy * (1 - e)), w, h, win_radius(w, h, e));
        present(); if (t >= 1) break;
    }

    enum { YS_IDLE, YS_PRESS, YS_DRAG, YS_BOTTOM };
    struct pkt p; int quit = 0, gone = 0, dirty = 1, ts = YS_IDLE, was_down = cur_down, moving = 0;
    int sx = 0, sy = 0, kind = 0, idx = -1; float raw0 = 0, vy = 0;
    double tmove = 0, tlast = now_ms(), tdown = 0, tbusy = 0; int ly = 0, last_tgen = ym_thumb_gen;
    if (cur_down) ts = YS_BOTTOM;
    while (!quit) {
        if (ym_poll()) dirty = 1;
        if (last_tgen != ym_thumb_gen) { last_tgen = ym_thumb_gen; dirty = 1; }
        double now = now_ms();
        if (now - ym_now_t > 400) { ym_now_t = now; if (ym_now_refresh()) dirty = 1; }
        int pg = ym_navs[ym_sp].page;
        struct ym_nav *nav = &ym_navs[ym_sp];
        float *pos = &nav->pos, lo = 0, hi = ym_maxpos(ym_sp);
        double dt = now - tlast; if (dt > 50) dt = 50; tlast = now;
        if (ts != YS_DRAG && ts != YS_PRESS && !moving && (*pos < lo - .5f || *pos > hi + .5f)) moving = 1;
        if (moving && ts != YS_DRAG) {
            if (*pos < lo || *pos > hi) {
                float tgt = *pos < lo ? lo : hi;
                *pos += (tgt - *pos) * (float)(1 - exp(-dt / 70.0)); nav->vel *= 0.5f;
                if (fabsf(tgt - *pos) < 0.5f) { *pos = tgt; nav->vel = 0; moving = 0; }
            } else {
                *pos += nav->vel * (float)dt; nav->vel *= (float)pow(0.998, dt);
                if (fabsf(nav->vel) < 0.02f) { nav->vel = 0; moving = 0; }
            }
            dirty = 1;
        }
        int busy = 0;
        if (pg == YP_ROOT && (ym_conf.mode == 0 || ym_conf.url[0]) && (!ym_home || (ym_home->state == 1 && ym_home->nsec == 0))) busy = 1;
        if (pg == YP_SEARCH && ym_search.state == 1) busy = 1;
        if (pg == YP_DETAIL && nav->det.state == 1) busy = 1;
        if (pg == YP_SET && ym_ping_state == 1) busy = 1;
        if (ym_now.have && ym_now.state == YM_NOW_PREP) busy = 1;
        int anim = moving || now < toast_until + 40;
        if (busy && now - tbusy > 95) { dirty = 1; tbusy = now; }
        if (dirty || anim) { ym_render(); present(); dirty = 0; tbusy = now; }
        int wait = anim ? 0 : busy ? 60 : 250;
        while (!quit && read_pkt(&p, wait)) {
            wait = 0;
            int down_edge = p.down && !was_down, up_edge = !p.down && was_down; was_down = p.down;
            if (down_edge) {
                sx = p.x; sy = p.y; tdown = tmove = now_ms(); ly = sy; vy = 0; moving = 0; nav->vel = 0;
                kind = fm_hit_at(sx, sy, &idx);
                if (sy >= YB(456)) { ts = YS_BOTTOM; break; }
                if (back_zone(sx, sy)) {
                    fm_press_kind = kind; fm_press_idx = idx;
                    if (kind) { ym_render(); present(); }
                    fm_press_kind = 0; fm_press_idx = -1; ym_render(); present();
                    int bk = app_back_gesture(sx, sy);
                    was_down = cur_down;
                    if (bk > 0 && ym_sp == 0) { quit = 1; break; }
                    if (bk > 0) { ym_pop_from(0); ts = YS_IDLE; dirty = 1; break; }
                    if (bk < 0) { ts = YS_IDLE; dirty = 1; break; }
                }
                fm_press_kind = kind; fm_press_idx = idx; ts = YS_PRESS;
                if (kind) dirty = 1;
                if (!cur_down) up_edge = 1; else break;
            }
            if (p.down && !up_edge) {
                if (ts == YS_BOTTOM) {
                    if (sy >= YB(456) && sy - cur_y > 12 && now_ms() - tdown < 500) {
                        ym_render(); present();
                        if (own_home_gesture(sx, sy, ym_app_idx)) { gone = 1; quit = 1; break; }
                        was_down = cur_down; ts = YS_IDLE; dirty = 1; break;
                    }
                    continue;
                }
                if (ts == YS_PRESS && (abs(cur_y - sy) > 8 || abs(cur_x - sx) > 12)) {
                    ts = YS_DRAG; raw0 = fm_unrb(*pos, lo, hi) + (float)(cur_y - sy);
                    fm_press_kind = 0; fm_press_idx = -1;
                }
                if (ts == YS_DRAG) {
                    *pos = fm_rb(raw0 - (float)(cur_y - sy), lo, hi);
                    double t = now_ms();
                    if (t - tmove >= 8) { vy = 0.6f * vy + 0.4f * (float)((ly - cur_y) / (t - tmove)); tmove = t; ly = cur_y; }
                    if (vy > 4) vy = 4; if (vy < -4) vy = -4;
                    dirty = 1;
                }
                continue;
            }
            if (up_edge) {
                int t0s = ts; ts = YS_IDLE;
                if (t0s == YS_DRAG) { if (now_ms() - tmove > 80) vy = 0; nav->vel = vy; moving = 1; tlast = now_ms(); dirty = 1; continue; }
                if (t0s == YS_BOTTOM) { dirty = 1; continue; }
                int k = fm_press_kind, ih = fm_press_idx;
                fm_press_kind = 0; fm_press_idx = -1; dirty = 1;
                if (t0s == YS_PRESS && k) {
                    ym_render(); present();
                    ym_tap(k, ih);
                    if (ym_gone_req) { ym_gone_req = 0; gone = 1; quit = 1; break; }
                    tlast = now_ms(); dirty = 1;
                }
                was_down = cur_down;
                break;
            }
        }
    }
    drain_until_up();
    /* leaving: full-screen pages and thumbnails are freed; audio queue keeps downloading if playing */
    ym_app_open = 0;
    for (int s = 1; s <= YM_PAGE_MAX - 1; s++) { ym_nav_free(&ym_navs[s]); memset(&ym_navs[s], 0, sizeof ym_navs[s]); }
    ym_sp = 0;
    ym_search_free(&ym_search); memset(&ym_search, 0, sizeof ym_search);
    if (ym_home) { ym_home_free(ym_home); ym_home = 0; }
    ym_thumb_clear();
    ym_thumb_want_fn = 0;
    ym_jobs_clear();
    ym_editing = 0; ym_edit_e = 0;
    have_under = 0;
    if (gone) { launcher_present(); return; }
    memcpy(fm_pb, fr0, HM_FRAME_BYTES);
    render_launcher(img_base, now_ms());
    double t0b = now_ms();
    for (;;) {
        double t = (now_ms() - t0b) / 280.0; if (t > 1) t = 1; double e = 1 - ease_out(t);
        int w = (int)(L.icon + (W - L.icon) * e), h = (int)(L.icon + (H - L.icon) * e);
        zoom_frame_app(fr0, img_base, 32 - (int)(8 * e), fm_pb, (int)(ix * (1 - e)), (int)(iy * (1 - e)), w, h, win_radius(w, h, e));
        present(); if (t >= 1) break;
    }
    launcher_present();
}
