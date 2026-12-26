/* podcast.inc.c - Podcasts: a native app on the home screen (id "podcasts").
 *
 * Library (the shows you follow, their new episodes, Downloads), Discover (fyyd.de's popular shows
 * in your language, add a show by its feed address, OPML import / export on the card) and search
 * (fyyd.de, gpodder.net when it finds nothing). A show page lists its episodes (the newest 200),
 * an episode page plays, resumes, downloads, deletes and marks it as played.
 *
 * Playing goes through the stock engine like Radio and Audiobooks (pc_list_send_pos, from the saved
 * position): a downloaded episode at once; otherwise an MP3/AAC one is streamed to the card and the
 * player opens the file once 30 s past the start point are written (podcast_net.inc.c). Volume, EQ,
 * Bluetooth and the buttons stay the player's. Positions are saved while it plays (also with the
 * app closed: podcast_bg_tick from the shell's idle loop), and shows are refreshed in the
 * background every 6 h when Wi-Fi is up.
 *
 * podcast_core.inc.c: feeds, directory, OPML, stores (tested on the PC: tests/podcast_test.sh);
 * podcast_net.inc.c: threads, hibynet, downloads, streaming (end to end on the PC);
 * podcast_ui.inc.c: drawing (tests/podcast_render.sh); this file: the shell glue and the app loop. */
#include "podcast_net.inc.c"

/* ------------------------------------------------------------------ the shell's player */
static void pd_np(struct pd_npi *o)
{
    struct np_info ni; npx_snapshot(&ni, 0, 0);
    o->ok = ni.source != 0; o->playing = ni.playing; o->stopped = ni.stopped; o->pos_ms = ni.position_ms; o->dur_ms = ni.duration_ms;
    snprintf(o->path, sizeof o->path, "%s", ni.path);
}
static int pd_player_send(const char *path, const char *title, int pos_ms)
{
    const char *p[1] = { path };
    unlink(PC_RES);
    int id = pc_list_send_pos(p, 1, 0, title, PC_UNSCANNED, pos_ms);
    lg("podcasts: al reproductor %s desde %d ms -> %d", path, pos_ms, id);
    npx_kick_until = now_ms() + 4000;
    return id;
}
/* optimista tras tocar play/pausa: pd_is_playing_key responde ya aunque el shim tarde en
 * ver la pausa (hasta que el shim ve el silencio) */
static int pd_opt_playing = -1; static double pd_opt_until; static uint32_t pd_opt_key;
static void pd_play_opt(uint32_t key, int playing)
{
    pd_opt_key = key; pd_opt_playing = playing; pd_opt_until = now_ms() + 9000; npx_kick(9000);
}
static int pd_is_playing_key(uint32_t key)
{
    if (!key || pd_cur.key != key || !pd_cur.sent) return 0;
    if (pd_opt_playing >= 0 && pd_opt_key == key) {
        if (now_ms() < pd_opt_until) return pd_opt_playing;
        pd_opt_playing = -1;
    }
    struct pd_npi n; pd_np(&n);
    return pd_np_is_cur(&n) && n.playing;
}
/* shell restarted (or pd_cur was cleared) while a podcast kept playing in the stock engine:
 * rebuild the mini card / saved progress from the player and the sidecars */
static void pd_adopt_locked(void)
{
    if (pd_cur.key && (pd_cur.waiting || (pd_cur.sent && !pd_cur.ended))) return;
    struct np_info ni; memset(&ni, 0, sizeof ni);
    npx_snapshot(&ni, 0, 0);
    if (!ni.source || ni.stopped || !ni.path[0] || strstr(ni.path, "/.byos/")) return;
    if (!strstr(ni.path, "/Podcasts/")) return;
    uint32_t key = 0;
    if (strstr(ni.path, "/.stream/")) {
        const char *b = strrchr(ni.path, '/'); if (b) key = (uint32_t)strtoul(b + 1, 0, 16);
    }
    if (!key) key = pd_files_key(ni.path);
    if (!key) return;
    struct pd_st st = pd_state(key);
    int pos = ni.position_ms > 0 ? ni.position_ms / 1000 : (int)st.pos;
    uint32_t sub = 0; int rp = 0, rd = 0; char img[PD_URL] = "";
    pd_rec_info(key, &sub, &rp, &rd, img, sizeof img);
    char title[PD_TITLE] = "", show[128] = "";
    char mp[560]; snprintf(mp, sizeof mp, "%s.meta", ni.path);
    FILE *f = fopen(mp, "rb");
    if (f) {
        char l[PD_TITLE + 8];
        if (fgets(l, sizeof l, f)) { l[strcspn(l, "\r\n")] = 0; fm_cpy(title, sizeof title, l); }
        if (fgets(l, sizeof l, f)) { l[strcspn(l, "\r\n")] = 0; fm_cpy(show, sizeof show, l); }
        fclose(f);
    }
    if (!title[0]) fm_cpy(title, sizeof title, ni.title);
    if (!show[0]) fm_cpy(show, sizeof show, ni.album);
    if (!sub || !img[0]) {                      /* the show's image is in its subscription */
        pthread_mutex_lock(&pd_mu); pd_rec_load();
        for (int i = 0; pd_S && i < pd_S->n; i++) if (pd_S->s[i].title[0] && !strcmp(pd_S->s[i].title, show)) {
            if (!sub) sub = pd_S->s[i].id;
            if (!img[0]) fm_cpy(img, sizeof img, pd_S->s[i].img);
            break;
        }
        pthread_mutex_unlock(&pd_mu);
    }
    int dur = ni.duration_ms > 0 ? ni.duration_ms / 1000 : (st.dur > 0 ? (int)st.dur : 0);
    if (dur > 0) pd_meta_write(ni.path, show, title, dur);
    pd_rec_touch(key, sub, pos, dur, title, show, img);
    memset(&pd_cur, 0, sizeof pd_cur);
    pd_cur.key = key; pd_cur.sub = sub; pd_cur.sent = 1; pd_cur.last_pos = pos; pd_cur.last_saved = pos; pd_cur.pos0 = pos; pd_cur.dur = dur;
    pd_cur.t_sent = now_ms(); pd_cur.t_saved = now_ms(); pd_cur.ended = 0; pd_cur.waiting = 0;
    snprintf(pd_cur.path, sizeof pd_cur.path, "%s", ni.path); snprintf(pd_cur.dl, sizeof pd_cur.dl, "%s", ni.path);
    fm_cpy(pd_cur.title, sizeof pd_cur.title, title); fm_cpy(pd_cur.show, sizeof pd_cur.show, show); fm_cpy(pd_cur.img, sizeof pd_cur.img, img);
    lg("podcasts: recuperado del reproductor %s (%s, %d s)", pd_cur.title, pd_cur.path, pos);
}
static void pd_adopt_player(void)
{
    if (pd_cur.key) return;
    pthread_mutex_lock(&pd_cur_mu); pd_adopt_locked(); pthread_mutex_unlock(&pd_cur_mu);
}
static void pd_maybe_adopt(void)
{
    static double ta;
    if (!pd_cur.key || (!pd_cur.waiting && (!pd_cur.sent || pd_cur.ended))) {
        double t = now_ms();
        if (t - ta > 2000) { ta = t; pd_adopt_player(); }
    }
}
static void podcast_bg_tick(void)
{
    pd_maybe_adopt();
    pd_bg_tick();
}
#include "podcast_ui.inc.c"

/* ------------------------------------------------------------------ pages */
static void pd_zero(int pg) { struct fling *f = pd_lim(pg); fl_stop(f); f->pos = f->lo; }
/* the card of what sounds is in both pages: it stays where it is while they move */
static void pd_slide_frame(const uint16_t *under, const uint16_t *top, int off)
{
    fs_slide_frame(under, top, off); int y = pd_bottom();
    if (y < H) memcpy(fr0 + y * W, top + y * W, (size_t)(H - y) * W * 2);
}
static void pd_push(int pg)
{
    if (pd_sp >= PD_DEPTH - 1) return;
    memcpy(fm_pa, fr0, HM_FRAME_BYTES);              /* what is on screen, with the row still lit (iOS) */
    fm_unpress(); ls_rest(&pd_f[pd_stack[pd_sp]]);
    pd_stack[++pd_sp] = pg; pd_zero(pg);
    pd_render_page(fm_pb, pg, 0);
    page_slide(fm_pa, fm_pb, W, 0, pd_slide_frame);
    sb_flash(&pd_f[pg]);
}
static void pd_pop(void)
{
    if (pd_sp <= 0) return;
    fm_unpress();
    pd_render_page(fm_pb, pd_stack[pd_sp], 0);
    pd_render_page(fm_pa, pd_stack[pd_sp - 1], 0);
    page_slide(fm_pa, fm_pb, 0, W, pd_slide_frame);
    pd_sp--; sb_flash(&pd_f[pd_stack[pd_sp]]);
}
static const char *pd_lang(void)
{
    static const char *const L2[LANG_N] = { "es", "en", "fr", "de", "it", "ja", "ko", "pl", "ru", "zh", "th", "zh", "uk" };
    const char *l = L2[lang_ok(ui_lang) ? ui_lang : LANG_EN];
    snprintf(pd_ulang, sizeof pd_ulang, "%s", l);            /* Apple's country, the catalog's order */
    return l;
}
/* search: the catalog's matches at once, then each directory's as it answers (podcast_net.inc.c) */
static void pd_search_start(const char *q)
{
    pd_srcs_get();
    int online = pd_SR.on[PDS_APPLE] || pd_SR.on[PDS_FYYD] || pd_SR.on[PDS_GPODDER];
    unsigned g = pd_list_begin(0, q, online ? 1 : 2);
    if (pd_SR.on[PDS_CATALOG]) {
        pd_cat_open();
        int idx[40], n = pd_C_st == 1 ? pd_cat_search(&pd_C, q, pd_lang(), idx, 40) : 0;
        pthread_mutex_lock(&pd_mu);
        if (pd_lgen[0] == g && pd_ls[0].it) { for (int i = 0; i < n; i++) pd_cat_dir(&pd_C.e[idx[i]], &pd_ls[0].it[i]); pd_ls[0].n = n; pd_gen++; }
        pthread_mutex_unlock(&pd_mu);
    }
    if (online) pd_job_add(PJ_DIR, 0, g, q, 0);
}
/* Discover: the catalog's shows of the chosen language and category; fyyd's without the catalog */
static void pd_disc_load(void)
{
    pd_srcs_get();
    if (pd_SR.on[PDS_CATALOG]) pd_cat_open();
    if (pd_SR.on[PDS_CATALOG] && pd_C_st == 1) {
        int *ci = malloc(sizeof *ci * (size_t)(pd_C.n + 1));
        int n = ci ? pd_cat_list(&pd_C, pd_fl_lang(), pd_fl_cat(), pd_lang(), ci, pd_C.n) : 0;
        if (!n && pd_SR.filt == 0 && ci) n = pd_cat_list(&pd_C, "", 0, pd_lang(), ci, pd_C.n);   /* nothing in the UI language: all of them */
        pd_list_begin(1, "", 2);
        pthread_mutex_lock(&pd_mu); pd_ls[1].ci = ci; pd_ls[1].n = n; pd_gen++; pthread_mutex_unlock(&pd_mu);
        return;
    }
    unsigned g = pd_list_begin(1, pd_lang(), 1);
    pd_job_add(PJ_DIR, 1, g, pd_lang(), 0);
}
/* a source the user added: its list on its own page */
static void pd_src_open(int i)
{
    if (i < 0 || i >= pd_SR.n) return;
    fm_cpy(pd_list_name, sizeof pd_list_name, pd_SR.s[i].name);
    unsigned g = pd_list_begin(2, pd_SR.s[i].url, 1);
    pd_job_add(PJ_DIR, 2, g, pd_SR.s[i].url, 0);
    pd_push(PG_SRCLIST);
}
static void pd_src_add_ui(void)
{
    char in[PD_URL] = "";
    if (!fm_edit_plain(tr("Dirección de la fuente"), "https://", in, sizeof in - 1)) return;
    pthread_mutex_lock(&pd_mu); int r = pd_src_add(&pd_SR, "", in); pthread_mutex_unlock(&pd_mu);
    if (r == -1) { toast(tr("Dirección no válida")); return; }
    if (r == -2) { toast(tr("Esa fuente ya está en la lista")); return; }
    if (r == -3) { toast(tr("No caben más fuentes")); return; }
    if (pd_srcs_put()) toast(tr("No se pudo guardar"));
    pd_src_open(r);
}
static void pd_src_menu(int i)
{
    if (i < 0 || i >= pd_SR.n) return;
    const char *o[2] = { tr("Abrir"), tr("Eliminar fuente") };
    int a = action_sheet(pd_SR.s[i].name, o, 2, 1);
    if (a == 0) pd_src_open(i);
    else if (a == 1 && confirm(tr("¿Eliminar esta fuente?"), tr("Eliminar"))) { pthread_mutex_lock(&pd_mu); pd_src_del(&pd_SR, i); pthread_mutex_unlock(&pd_mu); pd_srcs_put(); }
}
static void pd_pick(int i)
{
    pthread_mutex_lock(&pd_mu);
    if (!pd_SR.filt) { pd_SR.filt = 1; fm_cpy(pd_SR.lang, sizeof pd_SR.lang, pd_ulang); pd_SR.cat = 0; }
    if (pd_pick_mode) pd_SR.cat = i > 0 && i <= (int)strlen(PD_CATS) ? PD_CATS[i - 1] : 0;
    else fm_cpy(pd_SR.lang, sizeof pd_SR.lang, i > 0 && i <= PD_NLANGS ? PD_LANGS[i - 1] : "");
    pthread_mutex_unlock(&pd_mu);
    pd_srcs_put();
    pd_disc_load(); pd_zero(PG_ROOT);
    pd_render(); present();
    pd_pop();
}

/* ------------------------------------------------------------------ the show and its episodes */
static void pd_show_reload(void)
{
    if (!pd_se) pd_se = malloc(sizeof *pd_se * PD_MAXEP);
    char p[240]; pd_index_path(pd_sid, p, sizeof p);
    struct pd_feed f; int n = pd_se ? pd_index_read(p, &f, pd_se, PD_MAXEP) : -1;
    if (n >= 0) { pd_sf = f; pd_sn = n; }
}
static unsigned pd_show_gen_seen;
/* set the current show (no page change): from a subscription, a directory row or an address */
static void pd_set_show(const char *url, const char *title, const char *author, const char *img, int fetch)
{
    fm_cpy(pd_surl, sizeof pd_surl, url); pd_sid = pd_hash(url);
    memset(&pd_spre, 0, sizeof pd_spre); fm_cpy(pd_spre.title, sizeof pd_spre.title, title ? title : ""); fm_cpy(pd_spre.author, sizeof pd_spre.author, author ? author : ""); fm_cpy(pd_spre.img, sizeof pd_spre.img, img ? img : "");
    memset(&pd_sf, 0, sizeof pd_sf); pd_sn = -1;
    pd_show_reload();
    pthread_mutex_lock(&pd_mu);
    int i = pd_S ? pd_sub_find(pd_S, pd_sid) : -1; int64_t checked = i >= 0 ? pd_S->s[i].checked : 0;
    if (i >= 0 && pd_S->s[i].nnew) { pd_S->s[i].seen_pub = pd_S->s[i].last_pub; pd_S->s[i].nnew = 0; pd_dirty_subs = 1; }   /* seen */
    int need = fetch && (pd_sn < 0 || time(0) - checked > 1800);
    if (need) { pd_shw.id = pd_sid; pd_shw.state = 1; snprintf(pd_shw.url, sizeof pd_shw.url, "%s", url); }
    pd_show_gen_seen = pd_shw.gen;
    pthread_mutex_unlock(&pd_mu);
    if (need) pd_job_add(PJ_FEED, 0, pd_sid, url, 0);
}
static void pd_open_show(const char *url, const char *title, const char *author, const char *img)
{
    pd_set_show(url, title, author, img, 1);
    pd_push(PG_SHOW);
}
static const char *pd_cur_show_title(void) { return pd_sf.title[0] ? pd_sf.title : pd_spre.title; }
static const char *pd_cur_show_img(void) { return pd_sf.img[0] ? pd_sf.img : pd_spre.img; }
static void pd_follow(int on)
{
    pthread_mutex_lock(&pd_mu);
    if (on) {
        int had = pd_S->n;
        struct pd_sub *s = pd_sub_add(pd_S, pd_surl, pd_cur_show_title(), pd_sf.author[0] ? pd_sf.author : pd_spre.author, pd_cur_show_img());
        if (!s) { pthread_mutex_unlock(&pd_mu); toast(tr("No caben más podcasts")); return; }
        if (pd_S->n > had && pd_sn >= 0) pd_sub_update(s, &pd_sf, pd_se, pd_sn, (int64_t)time(0));
        pd_dirty_subs = 1; pd_save_locked();
        pthread_mutex_unlock(&pd_mu);
        if (pd_sn < 0) pd_job_add(PJ_FEED, 1, pd_sid, pd_surl, 0); else pd_job_add(PJ_UPNEXT, 0, 0, "", 0);
        return;
    }
    int i = pd_sub_find(pd_S, pd_sid);
    pthread_mutex_unlock(&pd_mu);
    if (i < 0 || !confirm(tr("¿Dejar de seguir este podcast?"), tr("Dejar de seguir"))) return;
    pthread_mutex_lock(&pd_mu); i = pd_sub_find(pd_S, pd_sid); pd_sub_del(pd_S, i); pd_dirty_subs = 1; pd_save_locked(); pthread_mutex_unlock(&pd_mu);
    pd_job_add(PJ_UPNEXT, 0, 0, "", 0);
}
static void pd_mark_all(void)
{
    for (int i = 0; i < pd_sn; i++) pd_state_set(pd_se[i].key, 0, pd_se[i].dur, 1);
    pd_save(); pd_job_add(PJ_UPNEXT, 0, 0, "", 0);
}
static void pd_more_menu(void)
{
    int sub = pd_show_subbed();
    const char *o[3]; int n = 0, del = -1;
    o[n++] = tr("Actualizar");
    if (pd_sn > 0) o[n++] = tr("Marcar todo como reproducido");
    if (sub) { del = n; o[n++] = tr("Dejar de seguir"); }
    int a = action_sheet(pd_cur_show_title(), o, n, del);
    if (a == 0) { pthread_mutex_lock(&pd_mu); pd_shw.id = pd_sid; pd_shw.state = 1; pthread_mutex_unlock(&pd_mu); pd_job_add(PJ_FEED, 1, pd_sid, pd_surl, 0); }
    else if (a == 1 && pd_sn > 0) pd_mark_all();
    else if (a >= 0 && a == del) pd_follow(0);
}

/* ------------------------------------------------------------------ actions on episodes */
static uint32_t pd_cur_sub(void) { return pd_show_subbed() ? pd_sid : 0; }
static void pd_play_tap(const struct pd_ep *e, uint32_t sub, const char *show, const char *img)
{
    if (pd_is_playing_key(e->key)) { pc_toggle(); pd_play_opt(e->key, 0); return; }
    if (pd_cur.key == e->key && pd_cur.waiting) { pd_cancel(e->key); pd_cur.key = 0; return; }   /* a second tap stops the loading */
    if (pd_cur.key == e->key && pd_cur.sent) {                    /* paused: go on; stream cut: wait for more */
        struct pd_npi n; pd_np(&n);
        if (pd_np_is_cur(&n) && !n.stopped) { pc_toggle(); pd_play_opt(e->key, 1); return; }
        if (pd_cur.last_pos > 0) {
            struct pd_dl q; int streaming = pd_q_get(pd_cur.key, &q) && q.state == PQ_RUN;
            if (streaming) {
                int pos = pd_cur.last_pos > 3 ? pd_cur.last_pos - 3 : pd_cur.last_pos;
                pd_cur.pos0 = pos; pd_cur.lead = pd_stream_lead(q.size, pd_cur.dur, pos) + (1 << 20);
                pd_cur.waiting = 1; pd_cur.sent = 0; pd_cur.ended = 0;
                return;
            }
        }
    }
    int r = pd_play(e, sub, show, img);
    if (r == -3) toast(tr("No hay tarjeta SD"));
    else if (r == -2) toast(tr("El reproductor no está disponible"));
    else if (r < 0) toast(tr("No se pudo reproducir"));
}
static void pd_dl_tap(const struct pd_ep *e, const char *show, const char *img)
{
    char s[64]; float fr; int dl; pd_ep_state(e, show, s, sizeof s, &fr, &dl);
    if (dl == 2) { if (confirm(tr("¿Eliminar la descarga?"), tr("Eliminar"))) pd_delete(show, e); return; }
    if (dl == 1) { pd_cancel(e->key); return; }
    int r = pd_enqueue(e, pd_cur_sub(), show, img, 0);
    if (r == -3) toast(tr("No hay tarjeta SD")); else if (r == -1) toast(tr("Demasiadas descargas en cola"));
}
static void pd_mark_tap(const struct pd_ep *e)
{
    struct pd_st st = pd_state(e->key);
    pd_state_set(e->key, 0, e->dur, (st.flags & PDS_PLAYED) ? 0 : 1);
    pd_save(); pd_job_add(PJ_UPNEXT, 0, 0, "", 0);
}
static int pd_open_player(void)
{
    if (!pd_cur.sent) return 0;
    pd_render();
    static uint16_t *under; if (!under) under = lazy_alloc((void **)&under, HM_FRAME_BYTES, 0);
    if (!under) return 0;
    memcpy(under, fr0, HM_FRAME_BYTES);
    np_app_run(under, -2, -1);
    return 1;
}
/* the Downloads page: files.tsv, the files that are still there */
static void pd_files_load(void)
{
    free(pd_files); pd_files = 0; pd_nfiles = 0;
    char p[240]; snprintf(p, sizeof p, "%s/files.tsv", pd_data);
    FILE *f = fopen(p, "rb"); if (!f) return;
    pd_files = calloc(200, sizeof *pd_files);
    char l[600];
    while (pd_files && fgets(l, sizeof l, f)) {
        char *t = strchr(l, '\t'); if (!t) continue; *t++ = 0; t[strcspn(t, "\r\n")] = 0;
        long long sz = pd_fsize(t); if (sz <= 0) continue;
        int dup = -1; for (int i = 0; i < pd_nfiles; i++) if (!strcmp(pd_files[i].path, t)) dup = i;
        struct pd_file *x = dup >= 0 ? &pd_files[dup] : pd_nfiles < 200 ? &pd_files[pd_nfiles++] : 0; if (!x) break;
        x->key = (uint32_t)strtoul(l, 0, 16); x->size = sz; fm_cpy(x->path, sizeof x->path, t);
        const char *b = strrchr(t, '/'); b = b ? b + 1 : t;
        if (strlen(b) > 11 && b[4] == '-' && b[10] == ' ') b += 11;          /* "2026-12-01 " */
        fm_cpy(x->title, sizeof x->title, b); char *dot = strrchr(x->title, '.'); if (dot) *dot = 0;
        char dir[480]; snprintf(dir, sizeof dir, "%s", t); char *s = strrchr(dir, '/'); if (s) { *s = 0; s = strrchr(dir, '/'); fm_cpy(x->show, sizeof x->show, s ? s + 1 : dir); }
    }
    fclose(f);
    /* newest first */
    for (int a = 0, b = pd_nfiles - 1; a < b; a++, b--) { struct pd_file t = pd_files[a]; pd_files[a] = pd_files[b]; pd_files[b] = t; }
}
static void pd_file_menu(int i)
{
    if (i < 0 || i >= pd_nfiles) return;
    struct pd_file *x = &pd_files[i];
    const char *o[2] = { tr("Reproducir"), tr("Eliminar") };
    int a = action_sheet(x->title, o, 2, 1);
    if (a == 0) {
        struct pd_st st = pd_state(x->key); int pos = (st.flags & PDS_PLAYED) ? 0 : (int)st.pos;
        memset(&pd_cur, 0, sizeof pd_cur);
        pd_cur.key = x->key ? x->key : pd_hash(x->path); pd_cur.last_pos = -1; pd_cur.dur = (int)st.dur;
        snprintf(pd_cur.path, sizeof pd_cur.path, "%s", x->path); snprintf(pd_cur.dl, sizeof pd_cur.dl, "%s", x->path);
        fm_cpy(pd_cur.title, sizeof pd_cur.title, x->title); fm_cpy(pd_cur.show, sizeof pd_cur.show, x->show);
        pd_meta_write(x->path, x->show, x->title, (int)st.dur);
        pd_rec_touch(pd_cur.key, 0, pos, (int)st.dur, x->title, x->show, "");
        if (pd_player_send(x->path, x->title, pos * 1000) < 0) { pd_cur.key = 0; toast(tr("No se pudo reproducir")); }
        else { pd_cur.sent = 1; pd_cur.t_sent = now_ms(); }
    } else if (a == 1 && confirm(tr("¿Eliminar la descarga?"), tr("Eliminar"))) { unlink(x->path); pd_files_load(); }
}
static void pd_queue_menu(int i)
{
    struct pd_dl q[PD_MAXQ]; int nq = 0;
    pthread_mutex_lock(&pd_mu); for (int k = 0; k < pd_nq; k++) if (!pd_q[k].stream && (pd_q[k].state == PQ_QUEUED || pd_q[k].state == PQ_RUN || pd_q[k].state == PQ_FAIL)) q[nq++] = pd_q[k]; pthread_mutex_unlock(&pd_mu);
    if (i < 0 || i >= nq) return;
    if (q[i].state == PQ_FAIL) {
        pthread_mutex_lock(&pd_mu); int k = pd_q_find_locked(q[i].key); if (k >= 0) { pd_q[k].state = PQ_QUEUED; pd_q[k].err = 0; pd_q_save_locked(); pthread_cond_broadcast(&pd_dcv); pd_gen++; } pthread_mutex_unlock(&pd_mu);
        return;
    }
    const char *o[1] = { tr("Cancelar descarga") };
    if (action_sheet(q[i].title, o, 1, 0) == 0) pd_cancel(q[i].key);
}

/* ------------------------------------------------------------------ OPML and adding by address */
static void pd_add_url(void)
{
    char in[PD_URL] = "", url[PD_URL];
    if (!fm_edit_plain(tr("Dirección del podcast"), "https://", in, sizeof in - 1)) return;
    if (pd_url_norm(in, url, sizeof url)) { toast(tr("Dirección no válida")); return; }
    char host[96]; fm_url_host(url, host, sizeof host);
    pd_open_show(url, host, "", "");
}
static void pd_import_opml(void)
{
    if (!pd_sd_ok()) { toast(tr("No hay tarjeta SD")); return; }
    char found[8][300]; const char *o[8]; int n = 0;
    const char *dirs[3] = { "", "/Podcasts", "/ByOS/podcasts" };
    for (int k = 0; k < 3 && n < 8; k++) {
        char d[240]; snprintf(d, sizeof d, "%s%s", pd_root, dirs[k]);
        DIR *dp = opendir(d); struct dirent *e;
        while (dp && (e = readdir(dp)) && n < 8) { const char *x = strrchr(e->d_name, '.'); if (e->d_name[0] != '.' && x && !strcasecmp(x, ".opml")) { snprintf(found[n], sizeof found[n], "%s/%s", d, e->d_name); o[n] = strrchr(found[n], '/') + 1; n++; } }
        if (dp) closedir(dp);
    }
    if (!n) { toast(tr("No hay ficheros OPML en la tarjeta")); return; }
    int a = n == 1 ? 0 : action_sheet(tr("Importar OPML…"), o, n, -1);
    if (a < 0 || a >= n) return;
    pd_opml_result = -2;
    pd_job_add(PJ_OPML, 0, 0, found[a], 0);
    toast(tr("Importando…"));
}
static void pd_export_opml(void)
{
    if (!pd_sd_ok()) { toast(tr("No hay tarjeta SD")); return; }
    char p[240]; snprintf(p, sizeof p, "%s/Podcasts", pd_root); pd_mkdir_p(p);
    snprintf(p, sizeof p, "%s/Podcasts/ByOS Podcasts.opml", pd_root);
    pthread_mutex_lock(&pd_mu); int r = pd_S && pd_S->n ? pd_opml_write(p, pd_S) : -2; pthread_mutex_unlock(&pd_mu);
    if (r == -2) toast(tr("Aún no sigues ningún podcast"));
    else if (r < 0) toast(tr("No se pudo guardar"));
    else toast(tr("Guardado en Podcasts/ByOS Podcasts.opml"));
}

/* ------------------------------------------------------------------ search */
static void pd_search_now(void)
{
    pd_sq_typed = 0;
    if (!strcmp(pd_sq, pd_sq_sent)) return;
    snprintf(pd_sq_sent, sizeof pd_sq_sent, "%s", pd_sq);
    pd_zero(PG_ROOT);
    const char *q = pd_sq; while (*q == ' ') q++;
    if (strlen(q) < 2) { pthread_mutex_lock(&pd_mu); pd_ls[0].state = 0; pd_ls[0].n = 0; pd_lgen[0]++; pthread_mutex_unlock(&pd_mu); return; }
    pd_search_start(q);
}
static void pd_edit_redraw(uint16_t *d, int pressed) { pd_render_page(d, PG_ROOT, 1); kb_draw(d, pressed); }
/* the head of the page on its way to the search (on) or back: with the keyboard (kb_ride) or, if it is not there, on its own */
static float pd_edit_from; static int pd_edit_on;
static void pd_edit_frame(float k) { pd_edit_e = pd_edit_from + (pd_edit_on - pd_edit_from) * k; pd_render_page(fr0, PG_ROOT, 1); }
static void pd_edit_go(int on) { pd_edit_from = pd_edit_e; pd_edit_on = on; }
static void pd_search_clear(void)
{
    pd_sq[0] = pd_sq_sent[0] = 0; pd_sq_typed = 0;
    pthread_mutex_lock(&pd_mu); pd_ls[0].state = 0; pd_ls[0].n = 0; pd_lgen[0]++; pthread_mutex_unlock(&pd_mu);
    pd_zero(PG_ROOT); pd_edit_go(0);
}
static void pd_search_close(void)
{
    pd_search_clear(); if (pd_edit_from <= 0) return;
    const double t0 = now_ms() - 16; double t; do { t = (now_ms() - t0) / 240; if (t > 1) t = 1; pd_edit_frame((float)ease_out(t)); present(); } while (t < 1);
}
static int pd_held;                              /* a finger is on the page: nothing changes it under it */
static int pd_poll(void)
{
    static unsigned seen; int ch = 0;
    if (pd_gen != seen) { seen = pd_gen; ch = 1; }
    if (pd_shw.id == pd_sid && pd_shw.gen != pd_show_gen_seen) { pd_show_gen_seen = pd_shw.gen; pd_show_reload(); ch = 1; }
    if (pd_tick()) ch = 1;
    pd_maybe_adopt();
    if (pd_ls[2].state == 4 && pd_stack[pd_sp] == PG_SRCLIST && !pd_editing && !pd_held) {    /* the source is one podcast: open it */
        char u[PD_URL]; pthread_mutex_lock(&pd_mu); snprintf(u, sizeof u, "%s", pd_ls[2].q); pd_ls[2].state = 5; pthread_mutex_unlock(&pd_mu);
        pd_open_show(u, pd_list_name, "", ""); ch = 1;
    }
    if (pd_opml_result >= -1) { int r = pd_opml_result; pd_opml_result = -2; char b[96]; if (r < 0) snprintf(b, sizeof b, "%s", tr("No se pudo leer el OPML")); else snprintf(b, sizeof b, tr("%d podcasts añadidos"), r); toast(b); ch = 1; }
    return ch;
}
/* one turn of the app, also while the finger is on the page (1: draw it again); what moves by itself in it */
static int pd_turn(void)
{
    int ch = pd_poll(), pg = pd_stack[pd_sp], up; struct fling *f = &pd_f[pg]; static int was;
    if (pd_refreshing) pd_ptr = 0;
    /* pull to refresh: it starts once pulled far enough, without waiting for the release */
    if (pg == PG_ROOT && !pd_tab && pd_edit_e < .5f && f->held && f->pos <= -64 && !pd_updating(pg) && pd_S->n) { pd_ptr = now_ms(); pd_job_add(PJ_REFRESH, 0, 0, "", 0); ch = 1; }
    up = pd_updating(pg); pd_lim(pg);
    if (up && !was && !f->held && !f->mode && f->pos == 0) fl_to(f, f->lo);       /* one that started by itself: the line comes down */
    if (up != was) ch = 1;
    was = up; return ch;
}
static int pd_busy(void)
{
    return pd_ls[0].state == 1 || pd_ls[1].state == 1 || pd_ls[2].state == 1 || pd_updating(pd_stack[pd_sp]) || pd_refreshing || (pd_cur.key && (pd_cur.waiting || pd_is_playing_key(pd_cur.key))) || (pd_shw.id == pd_sid && pd_shw.state == 1);
}
static int pd_fades(void) { double t = now_ms(); return t < toast_until + 40 || t - pd_tab_t0 < 240 || sw_busy(); }
static int pd_held_anim(void) { return pd_turn() | pd_busy() | pd_fades(); }
static void pd_lit(void *u, int lit)         /* (a switch does not light its row: its knob stretches) */
{
    const int sw = fm_press_kind == PH_SRCSW; (void)u;
    fm_press_vis = lit && !sw; sw_held = lit && sw ? (const void *)&pd_SR.on[fm_press_idx] : 0; pd_render();
}
static void pd_search_edit(int *rk, int *ri)
{
    struct ebuf e = { pd_sq, (int)strlen(pd_sq), sizeof pd_sq - 1, (int)strlen(pd_sq) }; tf_use(&e);
    *rk = 0; *ri = -1;
    if (pd_edit_e < .5f) ls_zero(&pd_f[PG_ROOT]); else ls_rest(&pd_f[PG_ROOT]);
    pd_editing = 1; pd_edit_go(1);
    kb_layer = 0; kb_shift = 0; kb_layout(tr("Buscar"));
    if (pd_edit_from < 1) kb_begin_with(&e, pd_edit_redraw, pd_edit_frame); else kb_begin(&e, fr0, pd_edit_redraw);
    struct pkt p; char last[96]; snprintf(last, sizeof last, "%s", pd_sq);
    for (;;) {
        int dirty = pd_poll();
        if (strcmp(last, pd_sq)) { snprintf(last, sizeof last, "%s", pd_sq); pd_sq_typed = now_ms(); dirty = 1; }
        if (pd_sq_typed > 0 && now_ms() - pd_sq_typed > 450) { pd_search_now(); dirty = 1; }
        int spin = pd_ls[0].state == 1; dirty |= tf_blink();
        if (dirty || spin) { pd_edit_redraw(fr0, -1); present(); }
        if (!read_pkt(&p, spin ? 40 : 120)) continue;
        if (!p.down) continue;
        if (p.y >= KB_Y) {
            int r = kb_touch(&p, &e, fr0, pd_edit_redraw, 0);
            if (r == K_ENTER) { pd_search_now(); break; }
            if (r == K_HOME && home_page(kb_hx, kb_hy)) break;
            continue;
        }
        int y = p.y, moved = 0, idx = -1, k = fm_hit_at(p.x, p.y, &idx); const int home = kb_bar(p.x, y), bk = home ? 0 : app_back_from(p.x, y, k == FH_BAR);      /* from a side: out of the search, like Cancel */
        if (home > 0) break;
        if (home < 0 || bk < 0) { pd_edit_redraw(fr0, -1); present(); continue; }
        if (bk) k = FH_CANCEL;
        const int list = y >= pd_head() && pd_sq[0];
        if (k == FH_BAR) { tf_touch(&e, 0, pd_edit_redraw); continue; }
        if (list) fl_press(pd_lim(PG_ROOT), y);
        while (cur_down && !(moved && list) && read_pkt(&p, 3000)) if (abs(cur_y - y) > (list ? 8 : 12)) moved = 1;
        if (touch_cut) { fl_stop(&pd_f[PG_ROOT]); TOUCH_GONE(); pd_edit_redraw(fr0, -1); present(); continue; }
        if (moved && list) {                         /* the results follow the finger while the keyboard leaves (iOS) */
            if (pd_sq_typed > 0) { pd_search_now(); fl_press(pd_lim(PG_ROOT), y); }
            pd_editing = 0; pd_held = 1;
            struct ltouch lt = { .f = pd_lim(PG_ROOT), .draw = pd_lit, .anim = pd_held_anim }; ls_drag_kb(&lt, cur_y > y ? y + 8 : y - 8, 0);
            pd_held = 0; kb_end(); return;
        }
        fl_stop(&pd_f[PG_ROOT]);
        if (k == FH_CANCEL) { pd_sq[0] = 0; e.len = e.cur = 0; break; }
        if (k == FH_CLEAR) { pd_sq[0] = 0; e.len = e.cur = 0; kb_autoshift(&e); if (kb_off) kb_reveal(fr0, pd_edit_redraw); continue; }
        if (moved) { pd_search_now(); break; }
        if (k >= PH_SUB && y < KB_Y) { *rk = k; *ri = idx; break; }
    }
    kb_dst = fr0; kb_rd = pd_edit_redraw; pd_editing = 0;
    if (*rk) { fm_press(*rk, *ri); fm_press_vis = 1; }                         /* what was tapped, lit while the keyboard leaves */
    if (*rk == PH_DIR || *rk == PH_SUB) { pd_render(); kb_stay(); return; }      /* its page comes: with this one */
    if (!pd_sq[0]) { pd_search_clear(); kb_end_with(pd_edit_frame); } else if (!kb_off) kb_hide();
    kb_end();
}

/* ------------------------------------------------------------------ taps */
static void pd_tap(int k, int i);
static void pd_kb_frame(float k) { (void)k; pd_render(); }
static void pd_search_ui(void) { int k, i; pd_search_edit(&k, &i); if (!kb_stays) fm_unpress(); if (k >= PH_SUB) pd_tap(k, i); fm_unpress(); kb_gone(pd_kb_frame); }
static void pd_tap(int k, int i)
{
    struct pd_dir x;
    switch (k) {
    case FH_BACK: pd_pop(); break;
    case FH_BAR: pd_search_ui(); break;
    case FH_CLEAR: pd_sq[0] = 0; pd_search_ui(); break;
    case FH_CANCEL: pd_search_close(); break;
    case PH_TAB: if (pd_tab != i) { pd_tab = i; pd_tab_t0 = now_ms(); pd_zero(PG_ROOT); if (i == 1 && !pd_ls[1].state) pd_disc_load(); } break;
    case PH_EMPTYGO: pd_tab = 1; pd_tab_t0 = now_ms(); pd_zero(PG_ROOT); if (!pd_ls[1].state) pd_disc_load(); break;
    case PH_CARD: if (i == 0) pd_add_url(); else if (i == 1) pd_import_opml(); else if (i == 2) pd_export_opml(); else pd_push(PG_SOURCES); break;
    case PH_FILT: pd_pick_mode = i; pd_push(PG_DPICK); break;
    case PH_PICK: pd_pick(i); break;
    case PH_SRCSW:
        if (i < 0 || i >= PDS_NDIR) break;
        pthread_mutex_lock(&pd_mu); pd_SR.on[i] = !pd_SR.on[i]; pthread_mutex_unlock(&pd_mu);
        pd_srcs_put();
        if (i == PDS_CATALOG || pd_ls[1].state) pd_disc_load();
        break;
    case PH_MYSRC: pd_src_open(i); break;
    case PH_SRCROW: pd_src_menu(i); break;
    case PH_ADDSRC: pd_src_add_ui(); break;
    case PH_DIR: if (pd_dir_get(i, &x)) pd_open_show(x.url, x.title, x.author, x.img); break;
    case PH_DIRADD:
        if (!pd_dir_get(i, &x)) break;
        if (pd_is_sub(x.url)) { pd_set_show(x.url, x.title, x.author, x.img, 0); pd_follow(0); break; }
        pthread_mutex_lock(&pd_mu); { int had = pd_S->n; struct pd_sub *s = pd_sub_add(pd_S, x.url, x.title, x.author, x.img); if (s && pd_S->n > had) { pd_dirty_subs = 1; pd_save_locked(); } else if (!s) i = -1; } pthread_mutex_unlock(&pd_mu);
        if (i < 0) toast(tr("No caben más podcasts")); else pd_job_add(PJ_FEED, 1, pd_hash(x.url), x.url, 0);
        break;
    case PH_RETRY:
        if (i == 9) { pthread_mutex_lock(&pd_mu); pd_shw.id = pd_sid; pd_shw.state = 1; pthread_mutex_unlock(&pd_mu); pd_job_add(PJ_FEED, 0, pd_sid, pd_surl, 0); }
        else if (i == 0) { char q[PD_URL]; fm_cpy(q, sizeof q, pd_ls[0].q); pd_search_start(q); }
        else if (i == 1) pd_disc_load();
        else { char u[PD_URL]; fm_cpy(u, sizeof u, pd_ls[2].q); unsigned g = pd_list_begin(2, u, 1); pd_job_add(PJ_DIR, 2, g, u, 0); }
        break;
    case PH_SUB: { pthread_mutex_lock(&pd_mu); struct pd_sub s = i < pd_S->n ? pd_S->s[i] : (struct pd_sub){ 0 }; pthread_mutex_unlock(&pd_mu); if (s.url[0]) pd_open_show(s.url, s.title, s.author, s.img); break; }
    case PH_UP: case PH_UPPLAY: {
        pthread_mutex_lock(&pd_mu); struct pd_up u = i < pd_nup ? pd_upv[i] : (struct pd_up){ 0 }; int si = pd_sub_find(pd_S, u.sub); struct pd_sub s = si >= 0 ? pd_S->s[si] : (struct pd_sub){ 0 }; pthread_mutex_unlock(&pd_mu);
        if (!u.e.key || !s.url[0]) break;
        if (k == PH_UPPLAY) { pd_play_tap(&u.e, s.id, s.title, s.img); break; }
        pd_set_show(s.url, s.title, s.author, s.img, 0); pd_ee = u.e; pd_push(PG_EP);
        break; }
    case PH_FOLLOW: pd_follow(!pd_show_subbed()); break;
    case PH_MORE: pd_more_menu(); break;
    case PH_EP: if (i >= 0 && i < pd_sn) { pd_ee = pd_se[i]; pd_push(PG_EP); } break;
    case PH_EPPLAY: if (i >= 0 && i < pd_sn) pd_play_tap(&pd_se[i], pd_cur_sub(), pd_cur_show_title(), pd_cur_show_img()); break;
    case PH_BIGPLAY: pd_play_tap(&pd_ee, pd_cur_sub(), pd_cur_show_title(), pd_cur_show_img()); break;
    case PH_DLBTN: pd_dl_tap(&pd_ee, pd_cur_show_title(), pd_cur_show_img()); break;
    case PH_MARK: pd_mark_tap(&pd_ee); break;
    case PH_DLS: pd_files_load(); pd_push(PG_DLS); break;
    case PH_QROW: pd_queue_menu(i); break;
    case PH_FILEROW: pd_file_menu(i); break;
    case PH_MINI: pd_open_player(); break;
    case PH_MPLAY:
        if (pd_cur.waiting) { pd_cancel(pd_cur.key); pd_cur.key = 0; }
        else if (pd_cur.sent) {
            struct pd_npi n; pd_np(&n);
            if (pd_np_is_cur(&n) && !n.stopped) { int was = pd_is_playing_key(pd_cur.key); pc_toggle(); pd_play_opt(pd_cur.key, !was); }
            else if (pd_player_send(pd_cur.path, pd_cur.title, (pd_cur.last_pos > 3 ? pd_cur.last_pos - 3 : 0) * 1000) >= 0) pd_cur.t_sent = now_ms();
        }
        break;
    case PH_REFRESH: pd_job_add(PJ_REFRESH, 0, 0, "", 0); break;
    }
}

/* ------------------------------------------------------------------ the app */
static void podcasts_app_at(int ix, int iy)
{
    if (!pd_load()) { toast(tr("No hay memoria suficiente")); double t = now_ms(); while (now_ms() - t < 1700) launcher_present(); launcher_present(); return; }
    pd_dirs(); pd_q_load(); pd_threads_start(); pd_srcs_get(); pd_lang();
    pd_adopt_player();
    { pthread_mutex_lock(&pd_mu); int ns = pd_S->n; int64_t newest = 0; for (int i = 0; i < ns; i++) if (pd_S->s[i].checked > newest) newest = pd_S->s[i].checked; pthread_mutex_unlock(&pd_mu);
      if (ns && time(0) - newest > 1800) pd_job_add(PJ_REFRESH, 0, 0, "", 0); else if (ns) pd_job_add(PJ_UPNEXT, 0, 0, "", 0);
      pd_tab = ns ? 0 : 1; if (!ns) pd_disc_load(); }
    fm_pa = img_under; fm_pb = img_sheet; have_under = 0;
    pd_sp = 0; pd_stack[0] = PG_ROOT; memset(pd_f, 0, sizeof pd_f); pd_ptr = 0; pd_held = 0;
    pd_editing = 0; pd_edit_e = 0; pd_sq[0] = pd_sq_sent[0] = 0; pd_sq_typed = 0; pd_tab_t0 = 0;
    fm_unpress();
    int gone = 0;
    render_launcher(img_base, now_ms());
    pd_render_page(fm_pb, PG_ROOT, 1);
    app_zoom_open(img_base, fm_pb, ix, iy);
    sb_flash(&pd_f[PG_ROOT]);
    struct pkt p; int dirty = 1, old = cur_down, self = app_by_id("podcasts"); double spun = 0;      /* old: the finger that opened the app is still down */
    for (;;) {
        if (pd_turn()) dirty = 1;
        int pg = pd_stack[pd_sp], roll, busy = pd_busy(); struct fling *f = pd_lim(pg);
        roll = fl_step(f);
        if (busy && now_ms() - spun > 95) { spun = now_ms(); dirty = 1; }
        int anim = roll || pd_fades();
        if (dirty || anim || (sb_active(f) && !sb_fade(fr0, f))) { pd_render(); present(); dirty = 0; }
        if (!read_pkt(&p, anim ? 0 : sb_wait(f, busy ? 60 : 250))) continue;
        if (!p.down || old) { old = p.down; continue; }
        /* a finger */
        int sx = p.x, sy = p.y, idx, kind = fm_hit_at(sx, sy, &idx), top = pd_top(pg);
        fm_press(kind, idx);
        struct ltouch lt = { .f = f, .draw = pd_lit, .anim = pd_held_anim, .top = top, .bot = pd_bottom(), .self = self, .back = 1, .press = kind != 0 };
        pd_held = 1; int r = ls_touch(&lt, sx, sy); pd_held = 0;
        fm_press_vis = 1; dirty = 1;
        if (r == LT_TAP && kind) {
            /* what opens another page leaves its row lit under it; the rest is done over the page as it was */
            if (!(kind == PH_SUB || kind == PH_UP || kind == PH_DIR || kind == PH_EP || kind == PH_FILT || kind == PH_DLS || kind == PH_MYSRC || (kind == PH_CARD && idx == 3))) { fm_unpress(); pd_render(); present(); }
            pd_tap(kind, idx);
        }
        fm_unpress();
        if (r == LT_TAP && !kind && sy < top && f->pos > 0) fl_to(f, f->lo);     /* the title, like the status bar: to the top */
        if (r == LT_HOME) { gone = 1; break; }
        if (r == LT_BACK) { if (pd_sp) pd_pop(); else if (pd_sq[0]) pd_search_close(); else break; }      /* one thing at a time: the search, then the app */
    }
    drain_until_up();
    pd_save();
    pd_thumbs_free();
    free(pd_se); pd_se = 0; pd_sn = -1; free(pd_files); pd_files = 0; pd_nfiles = 0;
    pthread_mutex_lock(&pd_mu); for (int s = 0; s < PD_NLIST; s++) { free(pd_ls[s].it); pd_ls[s].it = 0; free(pd_ls[s].ci); pd_ls[s].ci = 0; pd_ls[s].n = 0; pd_ls[s].state = 0; pd_lgen[s]++; } pd_cat_close(); pthread_mutex_unlock(&pd_mu);
    pd_sp = 0; pd_editing = 0; pd_edit_e = 0;
    have_under = 0;
    if (gone) { launcher_present(); return; }
    memcpy(fm_pb, fr0, HM_FRAME_BYTES);
    render_launcher(img_base, now_ms());
    app_zoom_close(img_base, fm_pb, ix, iy);
    launcher_present();
}
