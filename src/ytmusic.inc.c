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

/* ------------------------------------------------------------------ page transitions */
static int ym_push_kb;                       /* the search page comes in together with its keyboard (ym_search_edit_ui) */
static void ym_push_frame(float k) { fs_slide_frame(fm_pa, fm_pb, (int)(W * (1 - k) + .5f)); }
static int ym_push_page(int page)
{
    if (ym_sp >= YM_PAGE_MAX - 1) return -1;
    memcpy(fm_pa, fr0, HM_FRAME_BYTES);
    fm_unpress(); ls_rest(ym_lim(ym_sp));
    ym_sp++;
    struct ym_nav *n = &ym_navs[ym_sp];
    memset(n, 0, sizeof *n); ls_zero(&ym_f[ym_sp]);
    n->page = page; n->t0 = now_ms();
    if (page == YP_SET) { ym_cache_measure(); }
    if (page == YP_DETAIL) { n->det.kind = YMK_UNKNOWN; }
    if (page == YP_SEARCH) { ym_push_kb = 1; return ym_sp; }
    ym_render_page(fm_pb, page, 0);
    page_slide(fm_pa, fm_pb, W, 0, fs_slide_frame);
    ym_lim(ym_sp); sb_flash(&ym_f[ym_sp]);
    return ym_sp;
}

static void ym_pop(void)
{
    if (ym_sp <= 0) return;
    fm_unpress();
    ym_render_page(fm_pb, ym_navs[ym_sp].page, 0);
    ym_render_page(fm_pa, ym_navs[ym_sp - 1].page, 0);
    page_slide(fm_pa, fm_pb, 0, W, fs_slide_frame);
    ym_nav_free(&ym_navs[ym_sp]);
    memset(&ym_navs[ym_sp], 0, sizeof ym_navs[ym_sp]);
    ym_sp--; sb_flash(&ym_f[ym_sp]);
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
    fm_unpress(); ls_rest(ym_lim(ym_sp));
    ym_sp++;
    struct ym_nav *n = &ym_navs[ym_sp];
    memset(n, 0, sizeof *n); ls_zero(&ym_f[ym_sp]);
    n->page = YP_DETAIL; n->t0 = now_ms();
    n->det.kind = kind; n->det.state = 1;
    n->det.hdr = *it;
    if (kind != YMK_ARTIST) n->det.hdr.extra[0] = 0;     /* year / count come with the page */
    ym_cpy(n->det.thumb0, sizeof n->det.thumb0, it->thumb);
    ym_req_detail(ym_sp, kind, it->id);
    ym_render_page(fm_pb, YP_DETAIL, 0);
    page_slide(fm_pa, fm_pb, W, 0, fs_slide_frame);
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
    if (ym_navs[ym_sp].page == YP_SEARCH && (force || strcmp(q, ym_search.qsent))) { ls_zero(&ym_f[ym_sp]); }     /* the new answers, from their first */
    if (strlen(q) < 2) {
        ym_list_free(&ym_search.items);
        ym_search.state = 0; ym_search.rc = 0; ym_search.qsent[0] = 0;
        return;
    }
    if (!force && !strcmp(q, ym_search.qsent) && ym_search.type == ym_search_tab) return;
    ym_list_free(&ym_search.items);
    ym_req_search(q, ym_search_tab);
}

/* ------------------------------------------------------------------ what moves while the finger rests */
static int ym_tick(void)
{
    static int tgen; int ch = ym_poll();
    if (tgen != ym_thumb_gen) { tgen = ym_thumb_gen; ch = 1; }
    if (now_ms() - ym_now_t > 400) { ym_now_t = now_ms(); if (ym_now_refresh()) ch = 1; }
    return ch;
}
static int ym_busy(void)
{
    const struct ym_nav *nav = &ym_navs[ym_sp]; int pg = nav->page;
    return (pg == YP_ROOT && (ym_conf.mode == 0 || ym_conf.url[0]) && (!ym_home || (ym_home->state == 1 && ym_home->nsec == 0))) ||
           (pg == YP_SEARCH && ym_search.state == 1) || (pg == YP_DETAIL && nav->det.state == 1) || (pg == YP_SET && ym_ping_state == 1) ||
           (ym_now.have && ym_now.state == YM_NOW_PREP);
}
static int ym_fades(void) { double t = now_ms(); return t < toast_until + 40 || t - ym_seg_t0 < 260; }
static int ym_held_anim(void) { return ym_tick() | ym_busy() | ym_fades(); }
static void ym_lit(void *u, int lit) { (void)u; fm_press_vis = lit; ym_render(); }

static int ym_opens(int k, int i);
static void ym_kb_frame(float k) { (void)k; ym_render(); }
/* (it may leave its keyboard on the screen for the page that comes next: kb_gone() after it) */
static void ym_search_edit_ui(void)
{
    if (ym_sp <= 0 || ym_navs[ym_sp].page != YP_SEARCH) return;
    struct ebuf e = { ym_search.q, (int)strlen(ym_search.q), sizeof ym_search.q - 1, (int)strlen(ym_search.q) }; tf_use(&e);
    ls_rest(ym_lim(ym_sp)); ym_editing = 1; ym_edit_e = 1.f;
    kb_layer = 0; kb_shift = 0; kb_layout(tr("Buscar"));
    if (ym_push_kb) { ym_push_kb = 0; ym_render_page(fm_pb, YP_SEARCH, 1); kb_begin_with(&e, ym_search_redraw, ym_push_frame); }
    else kb_begin(&e, fr0, ym_search_redraw);
    char last[80]; ym_cpy(last, sizeof last, ym_search.q);
    double qtyped = 0;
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
        int spin = ym_search.state == 1; dirty |= tf_blink();
        if (dirty || spin) { ym_search_redraw(fr0, -1); present(); dirty = 0; }
        struct pkt p;
        if (!read_pkt(&p, spin ? 40 : 120)) continue;
        if (!p.down) continue;
        if (!kb_off && p.y >= KB_Y) {
            int r = kb_touch(&p, &e, fr0, ym_search_redraw, 0);
            if (r == K_ENTER) { qtyped = 0; ym_search_commit(1); break; }
            if (r == K_HOME && home_page(kb_hx, kb_hy)) break;
            dirty = 1;
            continue;
        }
        int y = p.y, moved = 0, idx = -1, k = fm_hit_at(p.x, p.y, &idx); const int home = kb_bar(p.x, y), bk = home ? 0 : app_back_from(p.x, y, k == FH_BAR);
        if (home > 0) break;
        if (home < 0 || bk < 0) { dirty = 1; continue; }
        if (bk) k = FH_BACK;
        const int list = y >= ym_top0(YP_SEARCH) && ym_search.items.n;
        if (k == FH_BAR) { tf_touch(&e, 0, ym_search_redraw); continue; }
        if (list) fl_press(ym_lim(ym_sp), y);
        while (cur_down && !(moved && list) && read_pkt(&p, 3000)) if (abs(cur_y - y) > (list ? 8 : 12)) moved = 1;
        if (touch_cut) { fl_stop(&ym_f[ym_sp]); TOUCH_GONE(); dirty = 1; continue; }
        if (moved && list) {                                 /* the results follow the finger while the keyboard leaves (iOS) */
            if (qtyped > 0) { ym_search_commit(0); fl_press(ym_lim(ym_sp), y); }
            ym_editing = 0; ym_edit_e = 0.f;
            struct ltouch lt = { .f = ym_lim(ym_sp), .draw = ym_lit, .anim = ym_held_anim }; ls_drag_kb(&lt, cur_y > y ? y + 8 : y - 8, 0);
            kb_end(); return;
        }
        fl_stop(&ym_f[ym_sp]);
        if (k == FH_CLEAR) {
            ym_search.q[0] = 0; e.len = e.cur = 0; kb_autoshift(&e);
            ym_list_free(&ym_search.items); ym_search.state = 0; ym_search.rc = 0; ym_search.qsent[0] = 0;
            if (kb_off) kb_reveal(fr0, ym_search_redraw);
            dirty = 1; continue;
        }
        if (moved) { if (!kb_off) kb_hide(); break; }       /* a drag puts the keyboard away (iOS) */
        if (k) { ym_edit_tap_k = k; ym_edit_tap_i = idx; break; }
        if (!kb_off) kb_hide();
        break;
    }
    kb_dst = fr0; kb_rd = ym_search_redraw; ym_editing = 0; ym_edit_e = 0.f;
    if (ym_edit_tap_k && ym_edit_tap_k != FH_BACK) { fm_press(ym_edit_tap_k, ym_edit_tap_i); fm_press_vis = 1; }       /* what was tapped, lit while the keyboard leaves */
    if (ym_edit_tap_k == FH_BACK || ym_opens(ym_edit_tap_k, ym_edit_tap_i)) { kb_stay(); return; }       /* another page comes: with this one */
    if (!kb_off) kb_hide();
    kb_end();
}

static void ym_tap(int k, int i);

static void ym_do_search_edit(void)
{
    ym_edit_tap_k = 0; ym_edit_tap_i = -1;
    ym_search_edit_ui();
    int k = ym_edit_tap_k, i = ym_edit_tap_i;
    ym_edit_tap_k = 0;
    if (!kb_stays) fm_unpress();
    ym_render(); if (!kb_stays) present();
    if (k) ym_tap(k, i);
    fm_unpress(); kb_gone(ym_kb_frame);
}

static void ym_search_set_tab(int tab)
{
    if (tab < 0 || tab > 3) return;
    if (tab == ym_search_tab) return;
    ym_seg_from = ym_search_tab; ym_search_tab = tab; ym_seg_t0 = now_ms();
    ls_zero(&ym_f[ym_sp]);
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
    case FH_BACK: ym_pop(); break;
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
            ym_seg_from = ym_conf.mode == 1; ym_seg_t0 = now_ms();
            ym_conf.mode = mode; ym_conf_save();
            ls_zero(&ym_f[ym_sp]);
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

/* the list on screen (another one: other rows) and whether a tap on it opens a page */
static const void *ym_shown(void)
{
    int pg = ym_navs[ym_sp].page;
    return pg == YP_ROOT ? (const void *)ym_home : pg == YP_SEARCH ? ym_search.items.it : pg == YP_DETAIL ? ym_navs[ym_sp].det.items.it : 0;
}
static int ym_opens(int k, int i)
{
    const struct ym_list *l = 0;
    if (k == YH_CARD && ym_home && i >> 8 < ym_home->nsec) { l = &ym_home->sec[i >> 8].items; i &= 0xff; }
    if (k == YH_ROW) l = ym_navs[ym_sp].page == YP_SEARCH ? &ym_search.items : &ym_navs[ym_sp].det.items;
    return l ? i >= 0 && i < l->n && l->it[i].kind != YMK_SONG : k == YH_MORE || k == YH_OPEN_SET || k == YH_OPEN_RELAY;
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

    fm_pa = img_under; fm_pb = img_sheet; have_under = 0; fm_hit_top = 30;
    /* clean UI state from a previous visit (the download queue stays alive if it was playing) */
    for (int s = 1; s <= YM_PAGE_MAX - 1; s++) { ym_nav_free(&ym_navs[s]); memset(&ym_navs[s], 0, sizeof ym_navs[s]); }
    ym_sp = 0;
    memset(&ym_navs[0], 0, sizeof ym_navs[0]); ym_navs[0].page = YP_ROOT; memset(ym_f, 0, sizeof ym_f);
    ym_search_free(&ym_search); memset(&ym_search, 0, sizeof ym_search);
    ym_search_tab = 0; ym_seg_t0 = -1e9;
    if (ym_home) { ym_home_free(ym_home); ym_home = 0; }
    ym_editing = 0; ym_edit_e = 0;
    ym_ping_state = 0;
    fm_unpress();
    ym_gone_req = 0;
    ym_now_refresh();
    ym_cache_measure();
    if (ym_conf.mode == 0 || ym_conf.url[0]) ym_req_home();
    lg("musica online: abrir %s (%s%s)", ym_prov.id, ym_conf.mode == 1 ? "relay" : "direct", ym_conf.mode == 1 ? (ym_conf.url[0] ? " configurado" : " sin configurar") : "");

    render_launcher(img_base, now_ms());
    ym_render_page(fm_pb, YP_ROOT, 1);
    app_zoom_open(img_base, fm_pb, ix, iy);
    sb_flash(&ym_f[0]);

    struct pkt p; int gone = 0, dirty = 1, old = cur_down; double spun = 0;      /* old: the finger that opened the app is still down */
    for (;;) {
        if (ym_tick()) dirty = 1;
        int roll, busy = ym_busy(); struct fling *f = ym_lim(ym_sp);
        roll = fl_step(f);
        if (busy && now_ms() - spun > 95) { spun = now_ms(); dirty = 1; }
        int anim = roll || ym_fades();
        if (dirty || anim || (sb_active(f) && !sb_fade(fr0, f))) { ym_render(); present(); dirty = 0; }
        if (!read_pkt(&p, anim ? 0 : sb_wait(f, busy ? 60 : 250))) continue;
        if (!p.down || old) { old = p.down; continue; }
        /* a finger */
        int sx = p.x, sy = p.y, idx, kind = fm_hit_at(sx, sy, &idx), top = ym_top(); const void *seen = ym_shown();
        fm_press(kind, idx);
        struct ltouch lt = { .f = f, .draw = ym_lit, .anim = ym_held_anim, .top = top, .bot = ym_bottom(), .self = ym_app_idx, .back = 1, .press = kind != 0 };
        int r = ls_touch(&lt, sx, sy);
        fm_press_vis = 1; dirty = 1;
        if ((kind == YH_ROW || kind == YH_CARD) && seen != ym_shown()) kind = -1;       /* the answer came while the finger was down: that row is another one now */
        if (r == LT_TAP && kind > 0) {
            if (!ym_opens(kind, idx)) { fm_unpress(); ym_render(); present(); }        /* (what opens another page stays lit under it) */
            ym_tap(kind, idx);
        }
        fm_unpress();
        if (ym_gone_req) { ym_gone_req = 0; gone = 1; break; }
        if (r == LT_TAP && !kind && sy < top && f->pos > 0) fl_to(f, 0);               /* the head, like the status bar: to the top */
        if (r == LT_HOME) { gone = 1; break; }
        if (r == LT_BACK) { if (!ym_sp) break; ym_pop(); }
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
    app_zoom_close(img_base, fm_pb, ix, iy);
    launcher_present();
}
