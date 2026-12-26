/* Podcasts: drawing. Reuses Vinyl's pieces (touch zones fm_hit, nav bar, glyphs, colours, spinner)
 * the way Radio does; its own pieces are pd_ and the touch kinds PH_*. iOS layout: large title,
 * search bar, Library / Discover segments; show page with the cover, Follow and the episodes;
 * episode page with Play / Download / Mark as played; a now-playing card at the bottom. */
#define PD_RH 64                 /* show row */
#define PD_ERH 88                /* episode row */
#define PD_MINI_Y YB(392)
#define PD_MINI_TOP YB(386)
#define PDC_ACC rgb(191, 90, 242)          /* the app's tint (iOS purple) */
#define PDC_ACCP rgb(110, 50, 140)
#define PDC_DIM rgb(110, 110, 116)
enum { PG_ROOT, PG_SHOW, PG_EP, PG_DLS, PG_SOURCES, PG_SRCLIST, PG_DPICK, PG_N };
enum { PH_SUB = 100, PH_UP, PH_UPPLAY, PH_DIR, PH_DIRADD, PH_TAB, PH_CARD, PH_EMPTYGO, PH_FOLLOW, PH_MORE, PH_EP, PH_EPPLAY,
       PH_RETRY, PH_BIGPLAY, PH_DLBTN, PH_MARK, PH_QROW, PH_FILEROW, PH_MINI, PH_MPLAY, PH_DLS, PH_REFRESH,
       PH_FILT, PH_PICK, PH_SRCSW, PH_MYSRC, PH_SRCROW, PH_ADDSRC };
#define PD_DEPTH 6

static int pd_stack[PD_DEPTH], pd_sp, pd_ch[PG_N], pd_tab, pd_editing;
static int pd_pick_mode;                         /* PG_DPICK: 0 language, 1 category */
static char pd_list_name[80];                    /* PG_SRCLIST: the source's name */
static struct fling pd_f[PG_N]; static float pd_edit_e;     /* the scroll of each page; the search's head, 0..1 */
static double pd_ptr;                            /* pull to refresh: when it was asked for (until the thread takes it) */
static char pd_sq[96], pd_sq_sent[96]; static double pd_sq_typed, pd_tab_t0;
static int pd_clip0, pd_clip1;
/* the show page */
static struct pd_feed pd_sf; static struct pd_ep *pd_se; static int pd_sn = -1; static uint32_t pd_sid; static char pd_surl[PD_URL];
static struct pd_dir pd_spre;                    /* what the directory said, until the feed arrives */
/* the episode page */
static struct pd_ep pd_ee;
/* the Downloads page: finished files (files.tsv) */
struct pd_file { uint32_t key; long long size; char path[480], title[128], show[96]; };
static struct pd_file *pd_files; static int pd_nfiles;

/* ------------------------------------------------------------------ measures */
static int pd_bottom(void) { return pd_cur.key && !pd_cur.ended ? PD_MINI_TOP : H; }
static int pd_top0(int pg) { return pg == PG_ROOT ? 82 + (int)(88 * (1 - pd_edit_e)) : 74; }
static int pd_bar_y(void) { return 82 - (int)(46 * pd_edit_e); }                 /* the search bar: at 36 while searching */
static int pd_head(void) { return pd_bar_y() + 46 + (int)(38 * (1 - pd_edit_e)); }  /* end of the root's head */
#define PD_UPD 36                                /* "Updating 2 of 9": the gap over the Library while its shows are refreshed */
static int pd_updating(int pg) { return pg == PG_ROOT && !pd_tab && pd_edit_e < .5f && (pd_refreshing || (pd_ptr > 0 && now_ms() - pd_ptr < 1500)); }
/* Discover's filter (sources.tsv) and the names of languages and categories */
static const char *pd_fl_lang(void) { return pd_SR.filt ? pd_SR.lang : pd_ulang; }
static char pd_fl_cat(void) { return pd_SR.filt ? pd_SR.cat : 0; }
static const char *pd_lang_name(const char *l)
{
    for (int i = 0; l && *l && i < PD_NLANGS; i++) if (!strcmp(l, PD_LANGS[i])) return PD_LANG_NAMES[i];
    return tr("Todos los idiomas");
}
static const char *pd_cat_name(char c)
{
    static const char *const N[] = { "Noticias", "Sociedad y cultura", "Comedia", "Historia", "Crímenes reales", "Negocios", "Ciencia", "Tecnología",
        "Educación", "Salud y bienestar", "Arte", "Música", "Niños y familia", "Cine y televisión", "Ficción", "Religión y espiritualidad", "Ocio", "Deportes" };
    const char *p = c ? strchr(PD_CATS, c) : 0;
    return p ? tr(N[p - PD_CATS]) : tr("Todas");
}
static struct fling *pd_lim(int pg) { float dim = (float)(pd_bottom() - pd_top0(pg)); return ls_ends(&pd_f[pg], pd_updating(pg) ? -PD_UPD : 0, pd_ch[pg] - dim, dim); }
static void pd_hit(int x0, int y0, int x1, int y1, int kind, int idx)
{
    if (y0 < pd_clip0) y0 = pd_clip0;
    if (y1 > pd_clip1) y1 = pd_clip1;
    if (y1 - y0 > 6) fm_hit(x0, y0, x1, y1, kind, idx);
}
static int pd_vis(int y, int h) { return y < pd_clip1 && y + h > pd_clip0; }

/* ------------------------------------------------------------------ thumbnails (52 px, from hibynet's 96 px) */
struct pd_tc { uint32_t h; uint16_t *px; int st; unsigned use, gen; };   /* st: 1 asked, 2 ok, 3 has none */
static struct pd_tc pd_tcache[PD_NTH]; static unsigned pd_tuse;
static uint16_t *pd_big; static uint32_t pd_big_h; static int pd_big_st;   /* the show page's 112 px cover */
static void pd_thumbs_free(void) { for (int i = 0; i < PD_NTH; i++) { free(pd_tcache[i].px); pd_tcache[i] = (struct pd_tc){ 0 }; } free(pd_big); pd_big = 0; pd_big_h = 0; pd_big_st = 0; }
static uint16_t *pd_raw96(const char *url, int *none)
{
    char p[240]; pd_img_path(url, ".raw", p, sizeof p);
    long long sz = pd_fsize(p); *none = sz == 0;
    if (sz != 96 * 96 * 2) return 0;
    uint16_t *b = malloc(96 * 96 * 2); FILE *f = b ? fopen(p, "rb") : 0;
    if (!f || fread(b, 2, 96 * 96, f) != 96 * 96) { free(b); b = 0; }
    if (f) fclose(f);
    return b;
}
static const uint16_t *pd_thumb(const char *url)
{
    if (!url || !url[0]) return 0;
    uint32_t h = pd_hash(url); int k = -1, lru = 0;
    for (int i = 0; i < PD_NTH; i++) { if (pd_tcache[i].h == h) { k = i; break; } if (pd_tcache[i].use < pd_tcache[lru].use) lru = i; }
    if (k < 0) { k = lru; free(pd_tcache[k].px); pd_tcache[k] = (struct pd_tc){ h, 0, 0, 0, pd_gen - 1 }; }
    struct pd_tc *c = &pd_tcache[k]; c->use = ++pd_tuse;
    if (c->st == 2) return c->px;
    if (c->st == 3 || c->gen == pd_gen) return 0;
    c->gen = pd_gen;
    int none = 0; uint16_t *b = pd_raw96(url, &none);
    if (b) { uint16_t *t = malloc(PD_TH * PD_TH * 2); if (t) fm_scale565(b, 96, t, PD_TH); free(b); c->px = t; c->st = t ? 2 : 3; return t; }
    if (none) { c->st = 3; return 0; }
    if (!c->st) { c->st = 1; pd_job_add(PJ_IMG, 0, 0, url, 0); }
    return 0;
}
static const uint16_t *pd_cover112(const char *url)
{
    if (!url || !url[0]) return 0;
    uint32_t h = pd_hash(url);
    if (pd_big_h != h) { free(pd_big); pd_big = 0; pd_big_h = h; pd_big_st = 0; }
    if (pd_big) return pd_big;
    if (pd_big_st == 3) return 0;
    int none = 0; uint16_t *b = pd_raw96(url, &none);
    if (b) { pd_big = malloc(112 * 112 * 2); if (pd_big) fm_upscale565(b, 96, pd_big, 112); free(b); return pd_big; }
    if (none) pd_big_st = 3;
    else if (!pd_big_st) { pd_big_st = 1; pd_job_add(PJ_IMG, 0, 0, url, 0); }
    return 0;
}
/* a show without a picture: its initial on a colour of its own */
static void pd_tile(uint16_t *d, int x, int y, int s, const char *title, const char *img)
{
    int big = s > PD_TH, ps = big ? 112 : PD_TH;                     /* the source is never smaller than s */
    const uint16_t *px = big ? pd_cover112(img) : pd_thumb(img);
    int r = s >= 100 ? 12 : 8;
    if (px) {
        if (s == ps) mu_blit(d, px, s, x, y, r, 255);
        else { static uint16_t t[112 * 112]; fm_scale565(px, ps, t, s); mu_blit(d, t, s, x, y, r, 255); }
        return;
    }
    static const uint16_t pal[6][2] = { { 0x8010, 0x4808 }, { 0x2a9f, 0x1868 }, { 0xfa60, 0x9a20 }, { 0x0c8a, 0x0446 }, { 0xb81f, 0x580e }, { 0xfd20, 0xa260 } };
    int k = (int)(pd_hash(title && *title ? title : "?") % 6);
    fill_rrect(d, x, y, s, s, (float)r, pal[k][0], 255);
    fill_rrect(d, x, y + s / 2, s, s - s / 2, (float)r, pal[k][1], 110);
    char ini[8] = "?"; if (title && *title) { int n = 1; while (((unsigned char)title[n] & 0xC0) == 0x80) n++; snprintf(ini, sizeof ini, "%.*s", n, title); }
    int sz = s >= 100 ? 44 : 20, w = tw_n(ini, sz, -1);
    draw_text(d, x + (s - w) / 2, y + s / 2 + sz * 2 / 5, ini, sz, 0xFFFF, 0, 30, H);
}

/* ------------------------------------------------------------------ texts */
static void pd_fmt_dur(int s, char *o, int n)
{
    if (s <= 0) { *o = 0; return; }
    int m = (s + 30) / 60; if (m < 1) m = 1;
    if (m < 60) snprintf(o, n, tr("PD_MIN"), m); else if (m % 60) snprintf(o, n, tr("PD_HMIN"), m / 60, m % 60); else snprintf(o, n, tr("PD_H"), m / 60);
}
/* minute:second (or h:mm:ss) of the saved listening position */
static void pd_fmt_time(int s, char *o, int n)
{
    if (s < 0) s = 0;
    if (s >= 3600) snprintf(o, n, "%d:%02d:%02d", s / 3600, (s % 3600) / 60, s % 60);
    else snprintf(o, n, "%d:%02d", s / 60, s % 60);
}
static void pd_fmt_date(int64_t t, char *o, int n)
{
    if (t <= 0) { *o = 0; return; }
    time_t now = time(0); struct tm a, b; time_t tt = (time_t)t; localtime_r(&tt, &a); localtime_r(&now, &b);
    long dd = (long)((now / 86400) - (tt / 86400));
    if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) snprintf(o, n, "%s", tr("Hoy"));
    else if (dd == 1 || (dd <= 1 && a.tm_yday == b.tm_yday - 1)) snprintf(o, n, "%s", tr("Ayer"));
    else lang_date(tt, o, n);
}
static void pd_fmt_size(long long b, char *o, int n) { if (b >= (1LL << 30)) snprintf(o, n, "%.1f GB", b / 1073741824.0); else snprintf(o, n, "%lld MB", (b + (1 << 19)) >> 20); }
/* "3 dic 2026 · 45 min" */
static void pd_meta(const struct pd_ep *e, char *o, int n)
{
    char a[48], b[48]; pd_fmt_date(e->date, a, sizeof a); pd_fmt_dur(e->dur, b, sizeof b);
    snprintf(o, n, "%s%s%s", a, a[0] && b[0] ? " · " : "", b);
}
static void pd_center(uint16_t *d, int y, const char *t, int size, uint16_t col)
{
    int w = tw_n(t, size, -1);
    if (w <= W - 40) draw_text(d, (W - w) / 2, y, t, size, col, 0, 30, H);
    else draw_wrapped(d, 24, y - size, W - 48, t, size, col, size + 6, 1);
}
static int pd_section(uint16_t *d, int y, const char *t)
{
    if (y < H && y + 44 > pd_clip0) draw_text(d, 16, y + 32, t, 20, 0xFFFF, W - 32, pd_clip0, H);
    return 44;
}
/* card of n rows of 44 (iOS grouped list) */
static void pd_card(uint16_t *d, int y, int n) { if (y + n * 44 > 30 && y < H) fill_rrect(d, 16, y, W - 32, n * 44, 10, FMC_CARD, 255); }
static void pd_card_row(uint16_t *d, int y, int n, int i, const char *t, const char *val, uint16_t col, int chev, int kind, int idx)
{
    int ry = y + i * 44; if (!pd_vis(ry, 44)) return;
    if (fm_pressed(kind, idx)) fill_rrect(d, 16, ry, W - 32, 44, i == 0 || i == n - 1 ? 10 : 0, rgb(50, 50, 54), 255);
    int vw = val && *val ? tw_n(val, 15, -1) + 8 : 0;
    draw_text(d, 32, ry + 28, t, 15, col, W - 90 - vw, pd_clip0, H);
    if (vw) draw_text(d, W - 16 - 16 - (chev ? 16 : 0) - vw + 8, ry + 28, val, 15, FMC_GREY, 0, pd_clip0, H);
    if (chev) { uint16_t c = rgb(99, 99, 104); fm_line(d, W - 37, ry + 16.5f, W - 31.5f, ry + 22, 1.7f, c); fm_line(d, W - 31.5f, ry + 22, W - 37, ry + 27.5f, 1.7f, c); }
    if (i < n - 1) fm_hline(d, 32, W - 16, ry + 43, FMC_SEP);
    pd_hit(16, ry, W - 16, ry + 44, kind, idx);
}
/* the round play button of a row: play glyph, ring while it loads, bars while it plays */
static int pd_is_playing_key(uint32_t key);
static void pd_play_btn(uint16_t *d, int cx, int cy, uint32_t key, int pressed)
{
    fill_circle(d, cx, cy, 16, pressed ? rgb(70, 50, 84) : rgb(48, 40, 56), 255);
    if (pd_cur.key == key && pd_cur.waiting) { double f = pd_wait_frac(); fm_ringd(d, cx, cy, 13, 2.2f, f > 0 ? (float)f : 0, PDC_ACC, rgb(70, 60, 80), f > 0.01 ? -1 : now_ms()); }
    else if (pd_is_playing_key(key)) fm_glyph_bars(d, cx, cy, now_ms(), PDC_ACC);
    else fm_glyph_play(d, cx + 1, cy, 7, PDC_ACC);
}

/* ------------------------------------------------------------------ rows */
static void pd_show_row(uint16_t *d, int y, const struct pd_sub *s, int idx)
{
    if (!pd_vis(y, PD_RH)) return;
    if (fm_pressed(PH_SUB, idx)) for (int yy = y < pd_clip0 ? pd_clip0 : y; yy < y + PD_RH && yy < pd_clip1; yy++) for (int x = 0; x < W; x++) d[yy * W + x] = rgb(38, 38, 42);
    pd_tile(d, 16, y + 6, PD_TH, s->title, s->img);
    int rw = s->nnew > 0 ? 40 : 22;
    draw_text(d, 80, y + 28, s->title, 15, 0xFFFF, W - 80 - rw - 16, pd_clip0, pd_clip1);
    char b[160];
    if (s->err && !s->neps) snprintf(b, sizeof b, "%s", tr(s->err == 2 ? "No es un podcast" : "No se pudo actualizar"));
    else snprintf(b, sizeof b, "%s", s->author[0] ? s->author : "");
    { int rp = 0, rd = 0; pd_rec_for_sub(s->id, &rp, &rd, 0, 0);
      if (rp > 0) { char tm[24], o[160]; pd_fmt_time(rp, tm, sizeof tm); snprintf(o, sizeof o, "%s", b);
          if (o[0]) snprintf(b, sizeof b, "%s · %s", tm, o);
          else snprintf(b, sizeof b, "%s", tm); } }
    draw_text(d, 80, y + 47, b, 12, s->err && !s->neps ? rgb(255, 159, 10) : FMC_GREY, W - 80 - rw - 16, pd_clip0, pd_clip1);
    if (s->nnew > 0) { char n[8]; snprintf(n, sizeof n, "%d", s->nnew > 99 ? 99 : s->nnew); int w = tw_n(n, 12, -1) + 12; if (w < 22) w = 22; fill_rrect(d, W - 30 - w, y + 22, w, 20, 10, PDC_ACC, 255); draw_text(d, W - 30 - w + (w - tw_n(n, 12, -1)) / 2, y + 37, n, 12, 0xFFFF, 0, pd_clip0, pd_clip1); }
    uint16_t c = rgb(99, 99, 104); fm_line(d, W - 21, y + 26.5f, W - 15.5f, y + 32, 1.7f, c); fm_line(d, W - 15.5f, y + 32, W - 21, y + 37.5f, 1.7f, c);
    fm_hline(d, 80, W, y + PD_RH - 1, FMC_SEP);
    pd_hit(0, y, W, y + PD_RH, PH_SUB, idx);
}
/* row i of list slot (id = slot << 16 | i): its own rows, or the catalog's */
static int pd_dir_get(int id, struct pd_dir *o)
{
    int slot = id >> 16, i = id & 0xffff, ok = 0;
    pthread_mutex_lock(&pd_mu);
    if (slot >= 0 && slot < PD_NLIST && i < pd_ls[slot].n) {
        if (pd_ls[slot].ci) { if (pd_C_st == 1 && pd_ls[slot].ci[i] < pd_C.n) { pd_cat_dir(&pd_C.e[pd_ls[slot].ci[i]], o); ok = 1; } }
        else if (pd_ls[slot].it) { *o = pd_ls[slot].it[i]; ok = 1; }
    }
    pthread_mutex_unlock(&pd_mu);
    return ok;
}
static int pd_is_sub(const char *url) { pthread_mutex_lock(&pd_mu); int r = pd_S && pd_sub_find(pd_S, pd_hash(url)) >= 0; pthread_mutex_unlock(&pd_mu); return r; }
static void pd_dir_row(uint16_t *d, int y, const struct pd_dir *x, int idx)
{
    if (!pd_vis(y, PD_RH)) return;
    if (fm_pressed(PH_DIR, idx)) for (int yy = y < pd_clip0 ? pd_clip0 : y; yy < y + PD_RH && yy < pd_clip1; yy++) for (int xx = 0; xx < W; xx++) d[yy * W + xx] = rgb(38, 38, 42);
    pd_tile(d, 16, y + 6, PD_TH, x->title, x->img);
    draw_text(d, 80, y + 28, x->title, 15, 0xFFFF, W - 80 - 52, pd_clip0, pd_clip1);
    char b[160];
    if (x->neps > 0) { char e[48]; snprintf(e, sizeof e, x->neps == 1 ? tr("1 episodio") : tr("%d episodios"), x->neps); snprintf(b, sizeof b, "%s · %s", x->author, e); }
    else snprintf(b, sizeof b, "%s", x->author);
    draw_text(d, 80, y + 47, b, 12, FMC_GREY, W - 80 - 52, pd_clip0, pd_clip1);
    int sub = pd_is_sub(x->url), cx = W - 30, cy = y + PD_RH / 2;
    fill_circle(d, cx, cy, 15, fm_pressed(PH_DIRADD, idx) ? rgb(70, 50, 84) : rgb(48, 40, 56), 255);
    if (sub) fm_glyph_check(d, cx, cy, PDC_ACC);
    else { fm_line(d, cx - 6, cy, cx + 6, cy, 2.2f, PDC_ACC); fm_line(d, cx, cy - 6, cx, cy + 6, 2.2f, PDC_ACC); }
    fm_hline(d, 80, W, y + PD_RH - 1, FMC_SEP);
    pd_hit(0, y, W - 52, y + PD_RH, PH_DIR, idx);
    pd_hit(W - 52, y, W, y + PD_RH, PH_DIRADD, idx);
}
/* an episode: date · duration, title (2 lines), state line; play button on the right */
static void pd_ep_state(const struct pd_ep *e, const char *show, char *o, int n, float *frac, int *dl)
{
    struct pd_st st = pd_state(e->key); struct pd_dl q; int inq = pd_q_get(e->key, &q);
    *frac = -1; *dl = 0; *o = 0;
    if (inq && !q.stream && (q.state == PQ_QUEUED || q.state == PQ_RUN)) {
        long long tot = q.total > 0 ? q.total : q.size; *dl = 1;
        if (q.state == PQ_QUEUED || tot <= 0) snprintf(o, n, "%s", tr("En cola"));
        else snprintf(o, n, tr("Descargando… %d%%"), (int)(q.got * 100 / tot));
        return;
    }
    if (pd_is_downloaded(show, e)) *dl = 2;
    if (st.flags & PDS_PLAYED) { snprintf(o, n, "%s", tr("Reproducido")); return; }
    if ((st.flags & PDS_STARTED) && st.pos > 0) {
        int dur = e->dur > 0 ? e->dur : (int)st.dur;
        char tm[24]; pd_fmt_time((int)st.pos, tm, sizeof tm);
        if (dur > 0) {
            int left = (dur - (int)st.pos + 30) / 60; if (left < 1) left = 1;
            char q[64]; snprintf(q, sizeof q, tr("Quedan %d min"), left);
            snprintf(o, n, "%s · %s", tm, q); *frac = (float)st.pos / dur;
        } else snprintf(o, n, "%s", tm);
    }
}
static void pd_ep_row(uint16_t *d, int y, const struct pd_ep *e, const char *show, int idx)
{
    if (!pd_vis(y, PD_ERH)) return;
    if (fm_pressed(PH_EP, idx)) for (int yy = y < pd_clip0 ? pd_clip0 : y; yy < y + PD_ERH && yy < pd_clip1; yy++) for (int x = 0; x < W; x++) d[yy * W + x] = rgb(38, 38, 42);
    char m[96]; pd_meta(e, m, sizeof m);
    struct pd_st st = pd_state(e->key); int played = st.flags & PDS_PLAYED;
    draw_text(d, 16, y + 20, m, 12, FMC_GREY, W - 76, pd_clip0, pd_clip1);
    fm_wrap(d, 16, y + 41, W - 76, e->title, 15, played ? rgb(150, 150, 156) : 0xFFFF, 19, 2);
    char s[96]; float fr; int dl; pd_ep_state(e, show, s, sizeof s, &fr, &dl);
    int x = 16, by = y + PD_ERH - 14;
    if (dl == 2 && by > pd_clip0 && by < pd_clip1) { fm_line(d, x + 4, by - 6, x + 4, by + 1, 1.6f, FMC_GREY); fm_line(d, x + 1, by - 2, x + 4, by + 1, 1.6f, FMC_GREY); fm_line(d, x + 7, by - 2, x + 4, by + 1, 1.6f, FMC_GREY); fm_hline(d, x, x + 9, by + 4, FMC_GREY); x += 16; }
    if (fr >= 0 && by > pd_clip0 && by < pd_clip1) { fill_rrect(d, x, by - 2, 44, 4, 2, rgb(60, 60, 64), 255); fill_rrect(d, x, by - 2, 4 + (int)(40 * fr), 4, 2, PDC_ACC, 255); x += 52; }
    if (s[0]) draw_text(d, x, by + 4, s, 12, dl == 1 ? PDC_ACC : FMC_GREY, W - 76 - x, pd_clip0, pd_clip1);
    if (y + PD_ERH / 2 + 17 > pd_clip0 && y + PD_ERH / 2 - 17 < pd_clip1) pd_play_btn(d, W - 34, y + PD_ERH / 2, e->key, fm_pressed(PH_EPPLAY, idx));
    fm_hline(d, 16, W, y + PD_ERH - 1, FMC_SEP);
    pd_hit(0, y, W - 60, y + PD_ERH, PH_EP, idx);
    pd_hit(W - 60, y, W, y + PD_ERH, PH_EPPLAY, idx);
}
/* "Up next": cover of the show, title, show · date, play */
static void pd_up_row(uint16_t *d, int y, const struct pd_up *u, const struct pd_sub *s, int idx)
{
    if (!pd_vis(y, PD_RH + 8)) return;
    int h = PD_RH + 8;
    if (fm_pressed(PH_UP, idx)) for (int yy = y < pd_clip0 ? pd_clip0 : y; yy < y + h && yy < pd_clip1; yy++) for (int x = 0; x < W; x++) d[yy * W + x] = rgb(38, 38, 42);
    pd_tile(d, 16, y + 10, PD_TH, s ? s->title : u->e.title, s ? s->img : "");
    char m[160], dt[48], tm[24] = ""; pd_fmt_date(u->e.date, dt, sizeof dt);
    struct pd_st ust = pd_state(u->e.key);
    if ((ust.flags & PDS_STARTED) && ust.pos > 0 && !(ust.flags & PDS_PLAYED)) pd_fmt_time((int)ust.pos, tm, sizeof tm);
    if (tm[0]) snprintf(m, sizeof m, "%s · %s · %s", tm, dt, s ? s->title : "");   /* the time first: a long show name must not hide it */
    else snprintf(m, sizeof m, "%s · %s", dt, s ? s->title : "");
    draw_text(d, 80, y + 22, m, 12, FMC_GREY, W - 80 - 56, pd_clip0, pd_clip1);
    fm_wrap(d, 80, y + 41, W - 80 - 56, u->e.title, 15, 0xFFFF, 19, 2);
    pd_play_btn(d, W - 34, y + h / 2, u->e.key, fm_pressed(PH_UPPLAY, idx));
    fm_hline(d, 80, W, y + h - 1, FMC_SEP);
    pd_hit(0, y, W - 60, y + h, PH_UP, idx);
    pd_hit(W - 60, y, W, y + h, PH_UPPLAY, idx);
}

/* ------------------------------------------------------------------ root: Library / Discover / search */
static int pd_draw_library(uint16_t *d, int y)
{
    int y0 = y;
    pthread_mutex_lock(&pd_mu); int ns = pd_S ? pd_S->n : 0; pthread_mutex_unlock(&pd_mu);
    if (!ns) {
        int cy = y + 70;
        if (pd_vis(cy - 44, 88)) {
            fill_circle(d, W / 2, cy, 40, rgb(48, 34, 60), 255);
            for (int k = 0; k < 3; k++) fm_ringd(d, W / 2, cy - 2, 10.f + k * 8, 2.4f, 1, PDC_ACC, PDC_ACC, -1);
            fill_rrect(d, W / 2 - 18, cy - 4, 36, 36, 0, rgb(48, 34, 60), 255);
            fill_circle(d, W / 2, cy - 2, 6, PDC_ACC, 255); fill_rrect(d, W / 2 - 3, cy + 2, 6, 18, 3, PDC_ACC, 255);
        }
        y = cy + 66;
        if (pd_vis(y - 20, 30)) pd_center(d, y, tr("Aún no sigues ningún podcast"), 17, 0xFFFF);
        y += 12; int hh = draw_wrapped(0, 32, y, W - 64, tr("PD_EMPTY"), 13, 0, 18, 0);
        if (pd_vis(y, hh)) { wrap_cw = W - 64; draw_wrapped(d, 32, y, W - 64, tr("PD_EMPTY"), 13, FMC_GREY, 18, 1); wrap_cw = 0; }
        y += hh + 18;
        const char *t = tr("Descubrir podcasts"); int w = tw_n(t, 15, -1) + 40;
        if (pd_vis(y, 40)) { fill_rrect(d, (W - w) / 2, y, w, 40, 20, fm_pressed(PH_EMPTYGO, 0) ? PDC_ACCP : PDC_ACC, 255); draw_text(d, (W - w) / 2 + 20, y + 26, t, 15, 0xFFFF, 0, pd_clip0, pd_clip1); }
        pd_hit((W - w) / 2, y, (W + w) / 2, y + 40, PH_EMPTYGO, 0);
        return y + 60 - y0;
    }
    /* Downloads */
    { pthread_mutex_lock(&pd_mu); int act = 0; for (int i = 0; i < pd_nq; i++) act += (pd_q[i].state == PQ_QUEUED || pd_q[i].state == PQ_RUN) && !pd_q[i].stream; pthread_mutex_unlock(&pd_mu);
      char v[16] = ""; if (act) snprintf(v, sizeof v, "%d", act);
      pd_card(d, y, 1); pd_card_row(d, y, 1, 0, tr("Descargas"), v, 0xFFFF, 1, PH_DLS, 0); y += 44 + 8; }
    /* Up next */
    pthread_mutex_lock(&pd_mu); int nu = pd_nup; pthread_mutex_unlock(&pd_mu);
    if (nu > 0) {
        y += pd_section(d, y, tr("Nuevos episodios"));
        for (int i = 0; i < nu; i++, y += PD_RH + 8) {
            pthread_mutex_lock(&pd_mu); struct pd_up u = pd_upv[i]; int si = pd_sub_find(pd_S, u.sub); struct pd_sub s; if (si >= 0) s = pd_S->s[si]; pthread_mutex_unlock(&pd_mu);
            pd_up_row(d, y, &u, si >= 0 ? &s : 0, i);
        }
        y += 6;
    }
    y += pd_section(d, y, tr("Programas"));
    for (int i = 0; i < ns; i++, y += PD_RH) {
        pthread_mutex_lock(&pd_mu); struct pd_sub s = pd_S->s[i < pd_S->n ? i : 0]; pthread_mutex_unlock(&pd_mu);
        pd_show_row(d, y, &s, i);
    }
    y += 10;
    if (pd_vis(y, 40) && !pd_refreshing) {
        char b[120]; int64_t t = 0; pthread_mutex_lock(&pd_mu); for (int i = 0; i < pd_S->n; i++) if (pd_S->s[i].checked > t) t = pd_S->s[i].checked; pthread_mutex_unlock(&pd_mu);
        long ago = (long)(time(0) - t);
        if (!t) snprintf(b, sizeof b, "%s", tr("Desliza hacia abajo para actualizar"));
        else if (ago < 120) snprintf(b, sizeof b, "%s", tr("Actualizado ahora"));
        else if (ago < 7200) snprintf(b, sizeof b, tr("Actualizado hace %d min"), (int)(ago / 60));
        else if (ago < 172800) snprintf(b, sizeof b, tr("Actualizado hace %d h"), (int)(ago / 3600));
        else { char dt[48]; lang_date((time_t)t, dt, sizeof dt); snprintf(b, sizeof b, tr("Actualizado el %s"), dt); }
        pd_center(d, y + 20, b, 12, PDC_DIM);
    }
    return y + 40 - y0;
}
static int pd_dir_rows(uint16_t *d, int y, int slot)
{
    int y0 = y;
    pthread_mutex_lock(&pd_mu); struct pd_list l = pd_ls[slot]; pthread_mutex_unlock(&pd_mu);
    for (int i = 0; i < l.n; i++, y += PD_RH) {
        if (!pd_vis(y, PD_RH)) continue;
        struct pd_dir x;
        if (!pd_dir_get((slot << 16) | i, &x)) continue;
        pd_dir_row(d, y, &x, (slot << 16) | i);
    }
    if (l.state == 1) {
        if (pd_vis(y, 70)) { fm_spinner_at(d, W / 2, y + 30); if (l.n) pd_center(d, y + 62, tr("Buscando más en Internet…"), 12, PDC_DIM); }
        y += 76;
    }
    else if (l.state == 3) {
        if (pd_vis(y, 110)) {
            pd_center(d, y + 44, tr("No se pudo cargar"), 15, FMC_GREY);
            const char *t = tr("Reintentar"); int w = tw_n(t, 15, -1);
            draw_text(d, (W - w) / 2, y + 76, t, 15, fm_pressed(PH_RETRY, slot) ? PDC_ACCP : PDC_ACC, 0, pd_clip0, pd_clip1);
        }
        { const char *t = tr("Reintentar"); int w = tw_n(t, 15, -1); pd_hit(W / 2 - w / 2 - 24, y + 52, W / 2 + w / 2 + 24, y + 92, PH_RETRY, slot); }
        y += 110;
    } else if (l.state == 2 && !l.n) { if (pd_vis(y, 90)) pd_center(d, y + 50, tr("Sin resultados"), 15, FMC_GREY); y += 90; }
    else if (l.state == 4) { if (pd_vis(y, 90)) pd_center(d, y + 50, tr("No es un podcast"), 15, FMC_GREY); y += 90; }
    return y - y0;
}
static int pd_cat_on(void) { return pd_SR.on[PDS_CATALOG] && pd_C_st == 1; }
static int pd_draw_discover(uint16_t *d, int y)
{
    int y0 = y;
    /* the catalog's filter, then Sources (directories, the user's sources, adding by address, OPML) */
    int nc = pd_cat_on() ? 3 : 1, r = 0;
    pd_card(d, y, nc);
    if (pd_cat_on()) {
        pd_card_row(d, y, nc, r++, tr("Idioma"), pd_lang_name(pd_fl_lang()), 0xFFFF, 1, PH_FILT, 0);
        pd_card_row(d, y, nc, r++, tr("Categoría"), pd_cat_name(pd_fl_cat()), 0xFFFF, 1, PH_FILT, 1);
    }
    pd_card_row(d, y, nc, r, tr("Fuentes"), 0, 0xFFFF, 1, PH_CARD, 3);
    y += nc * 44 + 6;
    if (pd_SR.n) {
        y += pd_section(d, y, tr("Mis fuentes"));
        pd_card(d, y, pd_SR.n);
        for (int i = 0; i < pd_SR.n; i++) pd_card_row(d, y, pd_SR.n, i, pd_SR.s[i].name, 0, 0xFFFF, 1, PH_MYSRC, i);
        y += pd_SR.n * 44 + 6;
    }
    y += pd_section(d, y, pd_cat_on() && pd_fl_cat() ? pd_cat_name(pd_fl_cat()) : tr("Populares"));
    y += pd_dir_rows(d, y, 1);
    y += 8;
    if (pd_vis(y, 40)) {
        char b[120];
        if (pd_cat_on()) snprintf(b, sizeof b, tr("PD_CAT_FOOT"), pd_C.n);
        else snprintf(b, sizeof b, "%s", tr("Directorio: fyyd.de y gpodder.net"));
        pd_center(d, y + 16, b, 12, PDC_DIM);
    }
    return y + 36 - y0;
}
static int pd_draw_search(uint16_t *d, int y)
{
    if (!pd_sq[0] || !pd_ls[0].state) { if (pd_vis(y, 100)) pd_center(d, y + 56, tr("Busca un podcast por su nombre"), 14, PDC_DIM); return 100; }
    return pd_dir_rows(d, y, 0);
}
static void pd_seg(uint16_t *d, int y, float a)
{
    if (a < 0.02f) return;
    int pw = (W - 32 - 4) / 2, al = (int)(255 * a);
    double t = (now_ms() - pd_tab_t0) / 200.0; if (t > 1) t = 1; if (t < 0) t = 0;
    float f = (float)ease_out(t); if (!pd_tab) f = 1 - f;
    fill_rrect(d, 16, y, W - 32, 32, 9, FMC_FIELD, al);
    fill_rrect(d, 18 + (int)(pw * f), y + 2, pw, 28, 7, rgb(99, 99, 104), al);
    for (int k = 0; k < 2; k++) {
        const char *s = k ? tr("Descubrir") : tr("Mis podcasts"); int w = tw_n(s, 13, -1); if (w > pw - 8) w = pw - 8;
        draw_text(d, 18 + k * pw + (pw - w) / 2, y + 21, s, 13, mix565(0xFFFF, 0, al), pw - 8, 30, H);
    }
    if (a > 0.9f) fm_hit(16, y - 4, W / 2, y + 36, PH_TAB, 0); if (a > 0.9f) fm_hit(W / 2, y - 4, W - 16, y + 36, PH_TAB, 1);
}
static void pd_mini(uint16_t *d);
static void pd_render_root(uint16_t *d)
{
    float e = pd_edit_e; int pos = fl_px(&pd_f[PG_ROOT]);
    for (int i = 30 * W; i < W * H; i++) d[i] = 0;
    int hb = pd_head(), y0 = pd_top0(PG_ROOT) - pos, y = y0;
    pd_clip0 = hb; pd_clip1 = pd_bottom();
    if (pos < 0 && pd_updating(PG_ROOT)) {                    /* right over the list, and it goes with it */
        char b[96]; int uy = y0 - PD_UPD, tot = pd_ref_total, k = pd_ref_done + 1 > tot ? tot : pd_ref_done + 1;
        if (pd_refreshing && tot > 0) snprintf(b, sizeof b, tr("Actualizando %d de %d…"), k, tot); else b[0] = 0;
        fm_spinner_at(d, b[0] ? 30 : W / 2, uy + 18); draw_text(d, 46, uy + 23, b, 13, FMC_GREY, W - 62, pd_clip0, pd_clip1);
    } else if (pos < -8 && pd_tab == 0 && e < .5f) {          /* pull to refresh: the ring fills up to the point where it starts */
        float k = -pos / 64.f; if (k > 1) k = 1;
        fm_ringd(d, W / 2, hb + (y0 - hb) / 2, 9, 2, k, FMC_GREY, rgb(50, 50, 54), -1);
    }
    if (e > .5f && (pd_editing || pd_sq[0])) y += pd_draw_search(d, y); else if (pd_tab == 0) y += pd_draw_library(d, y); else y += pd_draw_discover(d, y);
    pd_ch[PG_ROOT] = y - y0 + 16;
    for (int yy = 30; yy < hb && yy < H; yy++) memset(d + yy * W, 0, W * 2);
    fm_chrome_status(d);
    int by = pd_bar_y(); float v = 1 - e * 2.4f;              /* the title is gone before it gets to the status bar */
    if (v > 0.02f) draw_text(d, 16, 72 - (int)(40 * e), tr("Podcasts"), 28, mix565(0xFFFF, 0, (unsigned)(255 * v)), W - 32, 30, H);
    int bx1 = W - 16 - (int)(fm_cancel_w() * e);
    fill_rrect(d, 16, by, bx1 - 16, 36, 10, FMC_FIELD, 255);
    fm_glyph_search(d, 32, by + 18, FMC_GREY);
    if (pd_sq[0]) draw_text(d, 46, by + 24, pd_sq, 16, 0xFFFF, bx1 - 46 - 34, 0, H);
    else draw_text(d, 46, by + 24, tr("Buscar podcasts"), 16, FMC_GREY, bx1 - 46 - 14, 0, H);
    if (pd_editing && ((int)(now_ms() / 530) & 1) == 0) {
        int cx = 46 + tw_n(pd_sq, 16, -1); if (cx > bx1 - 34) cx = bx1 - 34;
        for (int yy = by + 8; yy < by + 28; yy++) { d[yy * W + cx] = PDC_ACC; d[yy * W + cx + 1] = PDC_ACC; }
    }
    fm_hit(16, by - 4, bx1 - 30, by + 40, FH_BAR, 0);
    if (pd_sq[0]) { fill_circle(d, bx1 - 16, by + 18, 8, rgb(99, 99, 104), 255); fm_glyph_x(d, bx1 - 16, by + 18, 3, FMC_FIELD); fm_hit(bx1 - 34, by - 4, bx1 + 2, by + 40, FH_CLEAR, 0); }
    if (e > .01f) draw_text(d, bx1 + 10, by + 24, tr("Cancelar"), 16, mix565(fm_pressed(FH_CANCEL, 0) ? PDC_ACCP : PDC_ACC, 0, (unsigned)(255 * e)), 0, 0, H);
    if (e > .5f) fm_hit(bx1, by - 4, W, by + 40, FH_CANCEL, 0);
    pd_seg(d, by + 44, 1 - e);
    if (pos > 2) fm_hline(d, 0, W, hb - 1, FMC_SEP);
    pd_mini(d);
    draw_toast(d);
}

/* ------------------------------------------------------------------ show page */
static int pd_show_subbed(void) { return pd_is_sub(pd_surl); }
static void pd_render_show(uint16_t *d)
{
    int pos = fl_px(&pd_f[PG_SHOW]);
    for (int i = 30 * W; i < W * H; i++) d[i] = 0;
    int y0 = 74 - pos, y = y0;
    pd_clip0 = 74; pd_clip1 = pd_bottom();
    const char *title = pd_sf.title[0] ? pd_sf.title : pd_spre.title, *author = pd_sf.author[0] ? pd_sf.author : pd_spre.author, *img = pd_sf.img[0] ? pd_sf.img : pd_spre.img;
    /* header: cover, title, author, Follow */
    if (pd_vis(y + 10, 112)) pd_tile(d, 16, y + 10, 112, title, img);
    int tx = 16 + 112 + 14, tw = W - tx - 16;
    int th = fm_wrap(d, tx, y + 32, tw, title, 18, 0xFFFF, 22, 3);
    draw_text(d, tx, y + 32 + th - 4, author, 13, PDC_ACC, tw, pd_clip0, pd_clip1);
    int sub = pd_show_subbed(), bw = tw_n(tr(sub ? "Siguiendo" : "Seguir"), 14, -1) + (sub ? 40 : 32), byy = y + 10 + 112 - 32;
    if (pd_vis(byy, 32)) {
        if (sub) { fill_rrect(d, tx, byy, bw, 32, 16, fm_pressed(PH_FOLLOW, 0) ? rgb(70, 70, 76) : rgb(50, 50, 56), 255); fm_glyph_check(d, tx + 18, byy + 16, PDC_ACC); draw_text(d, tx + 30, byy + 21, tr("Siguiendo"), 14, 0xFFFF, 0, pd_clip0, pd_clip1); }
        else { fill_rrect(d, tx, byy, bw, 32, 16, fm_pressed(PH_FOLLOW, 0) ? PDC_ACCP : PDC_ACC, 255); draw_text(d, tx + 16, byy + 21, tr("Seguir"), 14, 0xFFFF, 0, pd_clip0, pd_clip1); }
        fill_circle(d, tx + bw + 22, byy + 16, 16, fm_pressed(PH_MORE, 0) ? rgb(70, 70, 76) : rgb(50, 50, 56), 255);
        for (int k = -1; k <= 1; k++) fill_circle(d, tx + bw + 22 + k * 6.f, byy + 16.f, 2.f, PDC_ACC, 255);
    }
    pd_hit(tx, byy - 4, tx + bw, byy + 36, PH_FOLLOW, 0);
    pd_hit(tx + bw + 4, byy - 4, tx + bw + 42, byy + 36, PH_MORE, 0);
    y += 10 + 112 + 14;
    const char *desc = pd_sf.desc;
    if (desc[0]) { int h = fm_wrap(d, 16, y + 14, W - 32, desc, 13, rgb(170, 170, 176), 18, 3); y += h + 10; }
    /* episodes */
    if (pd_sn < 0) {
        int st = pd_shw.id == pd_sid ? pd_shw.state : 1;
        if (st == 3 || st == 4) {
            if (pd_vis(y, 110)) {
                pd_center(d, y + 44, tr(st == 4 ? "No es un podcast" : "No se pudo cargar"), 15, FMC_GREY);
                const char *t = tr("Reintentar"); int w = tw_n(t, 15, -1);
                draw_text(d, (W - w) / 2, y + 76, t, 15, fm_pressed(PH_RETRY, 9) ? PDC_ACCP : PDC_ACC, 0, pd_clip0, pd_clip1);
                pd_hit(W / 2 - w / 2 - 24, y + 52, W / 2 + w / 2 + 24, y + 92, PH_RETRY, 9);
            }
            y += 110;
        } else { if (pd_vis(y, 70)) fm_spinner_at(d, W / 2, y + 34); y += 70; }
    } else {
        fm_hline(d, 16, W, y, FMC_SEP);
        char b[64]; snprintf(b, sizeof b, pd_sn == 1 ? tr("1 episodio") : tr("%d episodios"), pd_sn);
        y += 4; y += pd_section(d, y, tr("Episodios"));
        if (pd_vis(y - 30, 20)) draw_text(d, W - 16 - tw_n(b, 13, -1), y - 12, b, 13, FMC_GREY, 0, pd_clip0, pd_clip1);
        if (pd_shw.id == pd_sid && pd_shw.state == 1 && pd_vis(y - 32, 20)) fm_spinner_at(d, W - 30 - tw_n(b, 13, -1), y - 17);
        for (int i = 0; i < pd_sn; i++, y += PD_ERH) pd_ep_row(d, y, &pd_se[i], title, i);
        if (!pd_sn && pd_vis(y, 80)) { pd_center(d, y + 40, tr("Sin episodios"), 15, FMC_GREY); y += 80; }
    }
    pd_ch[PG_SHOW] = y - y0 + 20;
    fm_chrome_status(d);
    fm_navbar(d, tr("Podcasts"), title, pos > 100 ? 1 : pos > 70 ? (pos - 70) / 30.f : 0);
    pd_mini(d);
    draw_toast(d);
}

/* ------------------------------------------------------------------ episode page */
static void pd_render_ep(uint16_t *d)
{
    int pos = fl_px(&pd_f[PG_EP]); const struct pd_ep *e = &pd_ee;
    const char *show = pd_sf.title[0] ? pd_sf.title : pd_spre.title, *img = pd_sf.img[0] ? pd_sf.img : pd_spre.img;
    for (int i = 30 * W; i < W * H; i++) d[i] = 0;
    int y0 = 74 - pos, y = y0;
    pd_clip0 = 74; pd_clip1 = pd_bottom();
    if (pd_vis(y + 8, 64)) pd_tile(d, 16, y + 8, 64, show, img);
    draw_text(d, 92, y + 32, show, 13, PDC_ACC, W - 108, pd_clip0, pd_clip1);
    char m[96]; pd_meta(e, m, sizeof m); draw_text(d, 92, y + 52, m, 12, FMC_GREY, W - 108, pd_clip0, pd_clip1);
    y += 84;
    y += fm_wrap(d, 16, y + 22, W - 32, e->title, 20, 0xFFFF, 25, 4) + 6;
    char sz[32] = ""; if (e->size > 0) pd_fmt_size(e->size, sz, sizeof sz);
    if (sz[0]) { draw_text(d, 16, y + 14, sz, 12, FMC_GREY, 0, pd_clip0, pd_clip1); y += 20; }
    /* Play / Resume / Loading */
    struct pd_st st = pd_state(e->key); char pl[96];
    int waiting = pd_cur.key == e->key && pd_cur.waiting, playing = pd_is_playing_key(e->key);
    if (waiting) snprintf(pl, sizeof pl, tr("Cargando… %d%%"), (int)(pd_wait_frac() * 100));
    else if (playing) snprintf(pl, sizeof pl, "%s", tr("Pausa"));
    else if ((st.flags & PDS_STARTED) && st.pos > 0 && !(st.flags & PDS_PLAYED) && (e->dur > 0 || st.dur)) {
        char tm[24]; pd_fmt_time((int)st.pos, tm, sizeof tm);
        snprintf(pl, sizeof pl, "%s · %s", tr("Reanudar"), tm);
    } else snprintf(pl, sizeof pl, "%s", tr("Reproducir"));
    if (pd_vis(y + 6, 46)) {
        fill_rrect(d, 16, y + 6, W - 32, 46, 12, fm_pressed(PH_BIGPLAY, 0) ? PDC_ACCP : PDC_ACC, 255);
        int w = tw_n(pl, 16, -1), gx = (W - w) / 2 - 10;
        if (waiting) fm_spinner_at(d, gx - 6, y + 29); else if (playing) { fill_rrect(d, gx - 12, y + 21, 4, 16, 1, 0xFFFF, 255); fill_rrect(d, gx - 5, y + 21, 4, 16, 1, 0xFFFF, 255); } else fm_glyph_play(d, gx - 6, y + 29, 7, 0xFFFF);
        draw_text(d, gx + 10, y + 35, pl, 16, 0xFFFF, W - 32 - 40, pd_clip0, pd_clip1);
    }
    pd_hit(16, y + 2, W - 16, y + 56, PH_BIGPLAY, 0);
    y += 62;
    /* Download / Mark */
    char s1[64]; float fr; int dl; pd_ep_state(e, show, s1, sizeof s1, &fr, &dl);
    const char *b1 = dl == 2 ? tr("Eliminar descarga") : dl == 1 ? s1 : tr("Descargar");
    const char *b2 = (st.flags & PDS_PLAYED) ? tr("Marcar como no reproducido") : tr("Marcar como reproducido");
    pd_card(d, y, 2);
    pd_card_row(d, y, 2, 0, b1, 0, dl == 2 ? rgb(255, 69, 58) : PDC_ACC, 0, PH_DLBTN, 0);
    pd_card_row(d, y, 2, 1, b2, 0, PDC_ACC, 0, PH_MARK, 0);
    y += 2 * 44 + 14;
    if (e->desc[0]) { int hh = draw_wrapped(0, 16, y, W - 32, e->desc, 14, 0, 20, 0); if (pd_vis(y, hh)) draw_wrapped(d, 16, y, W - 32, e->desc, 14, rgb(200, 200, 206), 20, 1); y += hh + 10; }
    pd_ch[PG_EP] = y - y0 + 20;
    fm_chrome_status(d);
    fm_navbar(d, show, e->title, pos > 60 ? 1 : pos > 30 ? (pos - 30) / 30.f : 0);
    pd_mini(d);
    draw_toast(d);
}

/* ------------------------------------------------------------------ downloads page */
static void pd_render_dls(uint16_t *d)
{
    int pos = fl_px(&pd_f[PG_DLS]);
    for (int i = 30 * W; i < W * H; i++) d[i] = 0;
    int y0 = 74 - pos, y = y0;
    pd_clip0 = 74; pd_clip1 = pd_bottom();
    if (pd_vis(y, 52)) draw_text(d, 16, y + 34, tr("Descargas"), 28, 0xFFFF, W - 32, pd_clip0, pd_clip1);
    y += 52;
    struct pd_dl q[PD_MAXQ]; int nq = 0;
    pthread_mutex_lock(&pd_mu); for (int i = 0; i < pd_nq; i++) if (!pd_q[i].stream && (pd_q[i].state == PQ_QUEUED || pd_q[i].state == PQ_RUN || pd_q[i].state == PQ_FAIL)) q[nq++] = pd_q[i]; pthread_mutex_unlock(&pd_mu);
    if (nq) {
        y += pd_section(d, y, tr("En curso"));
        for (int i = 0; i < nq; i++, y += 64) {
            if (!pd_vis(y, 64)) continue;
            if (fm_pressed(PH_QROW, i)) for (int yy = y < pd_clip0 ? pd_clip0 : y; yy < y + 64 && yy < pd_clip1; yy++) for (int x = 0; x < W; x++) d[yy * W + x] = rgb(38, 38, 42);
            draw_text(d, 16, y + 24, q[i].title, 15, 0xFFFF, W - 32, pd_clip0, pd_clip1);
            long long tot = q[i].total > 0 ? q[i].total : q[i].size; char b[128];
            if (q[i].state == PQ_FAIL) snprintf(b, sizeof b, "%s", tr(q[i].err == 2 ? "La tarjeta SD está llena" : q[i].err == 3 ? "No hay tarjeta SD" : "Error · toca para reintentar"));
            else if (q[i].state == PQ_QUEUED || tot <= 0) snprintf(b, sizeof b, "%s · %s", q[i].show, tr("En cola"));
            else { char a1[24], a2[24]; pd_fmt_size(q[i].got, a1, sizeof a1); pd_fmt_size(tot, a2, sizeof a2); snprintf(b, sizeof b, tr("%s de %s"), a1, a2);
                   int bw = W - 32; fill_rrect(d, 16, y + 50, bw, 4, 2, rgb(60, 60, 64), 255); fill_rrect(d, 16, y + 50, 4 + (int)((bw - 4) * (double)q[i].got / tot), 4, 2, PDC_ACC, 255); }
            draw_text(d, 16, y + 43, b, 12, q[i].state == PQ_FAIL ? rgb(255, 69, 58) : FMC_GREY, W - 32, pd_clip0, pd_clip1);
            pd_hit(0, y, W, y + 64, PH_QROW, i);
        }
        y += 8;
    }
    y += pd_section(d, y, tr("Descargados"));
    if (!pd_nfiles && pd_vis(y, 60)) pd_center(d, y + 34, tr("Sin episodios descargados"), 14, PDC_DIM);
    if (!pd_nfiles) y += 60;
    for (int i = 0; i < pd_nfiles; i++, y += 60) {
        if (!pd_vis(y, 60)) continue;
        if (fm_pressed(PH_FILEROW, i)) for (int yy = y < pd_clip0 ? pd_clip0 : y; yy < y + 60 && yy < pd_clip1; yy++) for (int x = 0; x < W; x++) d[yy * W + x] = rgb(38, 38, 42);
        draw_text(d, 16, y + 24, pd_files[i].title, 15, 0xFFFF, W - 32, pd_clip0, pd_clip1);
        char sz[24], b[160]; pd_fmt_size(pd_files[i].size, sz, sizeof sz); snprintf(b, sizeof b, "%s · %s", pd_files[i].show, sz);
        draw_text(d, 16, y + 43, b, 12, FMC_GREY, W - 32, pd_clip0, pd_clip1);
        fm_hline(d, 16, W, y + 59, FMC_SEP);
        pd_hit(0, y, W, y + 60, PH_FILEROW, i);
    }
    pd_ch[PG_DLS] = y - y0 + 20;
    fm_chrome_status(d);
    fm_navbar(d, tr("Podcasts"), tr("Descargas"), pos > 44 ? 1 : pos > 24 ? (pos - 24) / 20.f : 0);
    pd_mini(d);
    draw_toast(d);
}

/* ------------------------------------------------------------------ Sources, a source's list, pickers */
static const char *pd_page_title(int pg)
{
    switch (pg) {
    case PG_SHOW: return pd_sf.title[0] ? pd_sf.title : pd_spre.title;
    case PG_DLS: return tr("Descargas");
    case PG_SOURCES: return tr("Fuentes");
    case PG_SRCLIST: return pd_list_name;
    default: return tr("Podcasts");
    }
}
static const char *pd_back_title(void) { return pd_sp > 0 ? pd_page_title(pd_stack[pd_sp - 1]) : tr("Podcasts"); }
/* a large title page: returns the y under the title */
static int pd_big_title(uint16_t *d, int y, const char *t)
{
    if (pd_vis(y, 52)) draw_text(d, 16, y + 34, t, 28, 0xFFFF, W - 32, pd_clip0, pd_clip1);
    return y + 52;
}
static int pd_help(uint16_t *d, int y, const char *key)
{
    int hh = draw_wrapped(0, 32, y, W - 64, tr(key), 12, 0, 16, 0);
    if (pd_vis(y, hh + 4)) draw_wrapped(d, 32, y + 4, W - 64, tr(key), 12, PDC_DIM, 16, 1);
    return hh + 12;
}
static void pd_render_src(uint16_t *d)
{
    int pos = fl_px(&pd_f[PG_SOURCES]);
    for (int i = 30 * W; i < W * H; i++) d[i] = 0;
    int y0 = 74 - pos, y = y0;
    pd_clip0 = 74; pd_clip1 = pd_bottom();
    y = pd_big_title(d, y, tr("Fuentes"));
    pd_card(d, y, 3);
    pd_card_row(d, y, 3, 0, tr("Añadir por dirección…"), 0, PDC_ACC, 0, PH_CARD, 0);
    pd_card_row(d, y, 3, 1, tr("Importar OPML…"), 0, PDC_ACC, 0, PH_CARD, 1);
    pd_card_row(d, y, 3, 2, tr("Exportar OPML"), 0, PDC_ACC, 0, PH_CARD, 2);
    y += 3 * 44 + 8;
    y += pd_section(d, y, tr("Directorios"));
    static const char *const DN[PDS_NDIR] = { "Catálogo de ByOS", "Apple Podcasts", "fyyd.de", "gpodder.net" };
    pd_card(d, y, PDS_NDIR);
    for (int i = 0; i < PDS_NDIR; i++) {
        const char *t = i == PDS_CATALOG ? tr(DN[i]) : DN[i];
        int ry = y + i * 44;
        pd_card_row(d, y, PDS_NDIR, i, t, 0, 0xFFFF, 0, PH_SRCSW, i);
        if (pd_vis(ry, 44)) fm_switch(d, W - 16 - 12 - 51, ry + 6, &pd_SR.on[i]);
    }
    y += PDS_NDIR * 44;
    y += pd_help(d, y, "PD_DIR_HELP");
    y += pd_section(d, y, tr("Mis fuentes"));
    int n = pd_SR.n;
    pd_card(d, y, n + 1);
    for (int i = 0; i < n; i++) {
        char host[96]; fm_url_host(pd_SR.s[i].url, host, sizeof host);
        pd_card_row(d, y, n + 1, i, pd_SR.s[i].name, strcmp(host, pd_SR.s[i].name) ? host : 0, 0xFFFF, 1, PH_SRCROW, i);
    }
    pd_card_row(d, y, n + 1, n, tr("Añadir fuente…"), 0, PDC_ACC, 0, PH_ADDSRC, 0);
    y += (n + 1) * 44;
    y += pd_help(d, y, "PD_SRC_HELP");
    pd_ch[PG_SOURCES] = y - y0 + 20;
    fm_chrome_status(d);
    fm_navbar(d, pd_back_title(), tr("Fuentes"), pos > 44 ? 1 : pos > 24 ? (pos - 24) / 20.f : 0);
    pd_mini(d);
    draw_toast(d);
}
static void pd_render_list(uint16_t *d)
{
    int pos = fl_px(&pd_f[PG_SRCLIST]);
    for (int i = 30 * W; i < W * H; i++) d[i] = 0;
    int y0 = 74 - pos, y = y0;
    pd_clip0 = 74; pd_clip1 = pd_bottom();
    y = pd_big_title(d, y, pd_list_name);
    y += pd_dir_rows(d, y, 2);
    pd_ch[PG_SRCLIST] = y - y0 + 20;
    fm_chrome_status(d);
    fm_navbar(d, pd_back_title(), pd_list_name, pos > 44 ? 1 : pos > 24 ? (pos - 24) / 20.f : 0);
    pd_mini(d);
    draw_toast(d);
}
static int pd_pick_n(void) { return pd_pick_mode ? 1 + (int)strlen(PD_CATS) : 1 + PD_NLANGS; }
static void pd_render_pick(uint16_t *d)
{
    int pos = fl_px(&pd_f[PG_DPICK]);
    for (int i = 30 * W; i < W * H; i++) d[i] = 0;
    int y0 = 74 - pos, y = y0;
    pd_clip0 = 74; pd_clip1 = pd_bottom();
    const char *t = pd_pick_mode ? tr("Categoría") : tr("Idioma");
    y = pd_big_title(d, y, t);
    int n = pd_pick_n();
    pd_card(d, y, n);
    for (int i = 0; i < n; i++) {
        const char *o; int sel;
        if (pd_pick_mode) { char c = i ? PD_CATS[i - 1] : 0; o = pd_cat_name(c); sel = pd_fl_cat() == c; }
        else { const char *l = i ? PD_LANGS[i - 1] : ""; o = i ? PD_LANG_NAMES[i - 1] : tr("Todos los idiomas"); sel = !strcmp(pd_fl_lang(), l); }
        pd_card_row(d, y, n, i, o, 0, 0xFFFF, 0, PH_PICK, i);
        if (sel && pd_vis(y + i * 44, 44)) fm_glyph_check(d, W - 40, y + i * 44 + 22, PDC_ACC);
    }
    y += n * 44 + 10;
    pd_ch[PG_DPICK] = y - y0 + 20;
    fm_chrome_status(d);
    fm_navbar(d, pd_back_title(), t, pos > 44 ? 1 : pos > 24 ? (pos - 24) / 20.f : 0);
    pd_mini(d);
    draw_toast(d);
}

/* ------------------------------------------------------------------ now-playing card */
static void pd_mini(uint16_t *d)
{
    if (!pd_cur.key || pd_cur.ended) return;
    int y = PD_MINI_Y;
    for (int yy = PD_MINI_TOP - 14; yy < PD_MINI_TOP; yy++) { int k = 32 * (PD_MINI_TOP - yy) / 15; uint16_t *r = d + yy * W; for (int x = 0; x < W; x++) r[x] = dim565(r[x], k); }
    for (int yy = PD_MINI_TOP; yy < H; yy++) memset(d + yy * W, 0, W * 2);
    fill_rrect(d, 8, y, W - 16, 56, 14, fm_pressed(PH_MINI, 0) ? rgb(48, 48, 52) : rgb(36, 36, 40), 255);
    static uint16_t t[40 * 40]; const uint16_t *px = pd_thumb(pd_cur.img);
    if (px) { fm_scale565(px, PD_TH, t, 40); mu_blit(d, t, 40, 16, y + 8, 7, 255); } else pd_tile(d, 16, y + 8, 40, pd_cur.show, "");
    int tw = W - 64 - 60;
    draw_text(d, 64, y + 24, pd_cur.title, 14, 0xFFFF, tw, 30, H);
    char b[120]; uint16_t col = FMC_GREY;
    if (pd_cur.waiting) { double f = pd_wait_frac(); if (f < 0) { snprintf(b, sizeof b, "%s", tr("No se pudo descargar")); col = rgb(255, 69, 58); } else snprintf(b, sizeof b, tr("Cargando… %d%%"), (int)(f * 100)); }
    else snprintf(b, sizeof b, "%s", pd_cur.show);
    draw_text(d, 64, y + 42, b, 12, col, tw, 30, H);
    int cx = W - 38, cy = y + 28;
    fill_circle(d, cx, cy, 17, fm_pressed(PH_MPLAY, 0) ? rgb(84, 84, 90) : rgb(58, 58, 62), 255);
    if (pd_cur.waiting) { double f = pd_wait_frac(); fm_ringd(d, cx, cy, 13, 2.2f, f > 0 ? (float)f : 0, PDC_ACC, rgb(80, 80, 86), f > 0.01 ? -1 : now_ms()); fill_rrect(d, cx - 4, cy - 4, 8, 8, 1.5f, 0xFFFF, 255); }
    else if (pd_is_playing_key(pd_cur.key)) { fill_rrect(d, cx - 6, cy - 7, 4, 14, 1, 0xFFFF, 255); fill_rrect(d, cx + 2, cy - 7, 4, 14, 1, 0xFFFF, 255); }
    else fm_glyph_play(d, cx + 1, cy, 7, 0xFFFF);
    fm_hit(8, y - 4, W - 62, y + 60, PH_MINI, 0);
    fm_hit(W - 62, y - 4, W, y + 60, PH_MPLAY, 0);
}
static void pd_render_page(uint16_t *d, int pg, int rec)
{
    int keep = fm_rec; fm_rec = rec; if (rec) fm_nhit = 0;
    switch (pg) {
    case PG_ROOT: pd_render_root(d); break;
    case PG_SHOW: pd_render_show(d); break;
    case PG_EP: pd_render_ep(d); break;
    case PG_DLS: pd_render_dls(d); break;
    case PG_SOURCES: pd_render_src(d); break;
    case PG_SRCLIST: pd_render_list(d); break;
    case PG_DPICK: pd_render_pick(d); break;
    }
    fm_rec = keep;
}
static int pd_top(int pg) { return pg == PG_ROOT ? pd_head() : 74; }           /* first row of the list that is seen now */
static void pd_render(void)
{
    int pg = pd_stack[pd_sp]; pd_render_page(fr0, pg, 1);
    if (pd_editing) kb_draw(fr0, -1); else if (fl_hi(pd_lim(pg)) > 0) sb_draw(fr0, &pd_f[pg], pd_top(pg), pd_bottom(), 0xFFFF);   /* (not for the gap of a refresh) */
}
