/* tageditor.inc.c - editor de etiquetas (una o varias canciones a la vez).
 * Lectura/escritura en el propio shell con hibytag.c (sin base de datos); autocompletado y
 * actualizacion de la biblioteca de HiBy con el programa hibytag (SQLite) como proceso aparte.
 *
 * Formulario estilo iOS (desplazamiento con inercia, gesto de atras desde el borde):
 *   - las 8 etiquetas de siempre (titulo, artista, album...);
 *   - "Mas etiquetas": todas las demas que tenga el fichero (compositor, comentario, letra, sello,
 *     ISRC, MusicBrainz, ReplayGain (solo lectura)...), con nombre legible; "Anadir campo";
 *   - "Archivo": nombre del fichero (una cancion) o "Renombrar archivos" (album: patron con vista
 *     previa y, si se quiere, la carpeta "Album" o "Artista/Album").
 * Con varias canciones: valor comun o "Varios valores"; solo se escriben los campos cambiados.
 * Los textos largos (letra, comentario) se editan en un editor de varias lineas.
 * Seguridad: hibytag escribe en sitio si cabe en el relleno o con temporal + fsync + rename; el
 * renombrado es en dos fases (con vuelta atras) y las rutas de la base se cambian en una sola
 * transaccion (hibytag dbrename); si la base falla, se deshace el renombrado. */
#define HT_API static
#define HIBYTAG_NO_DB
#include "hibytag.c"

#define TAGBIN ASSETS "/hibytag"
#define N_(s) s                  /* texto para tr() guardado en una tabla */
static int action_sheet(const char *title, const char **opts, int n, int destructive_idx);
static int draw_wrapped(uint16_t *dst, int x, int y, int w, const char *s, int size, uint16_t col, int lh, int draw);
/* > 0: an editor is open: of tags, of a text, or the search of a cover or of lyrics. They share their pages, and those of the network their
 * files. The player's page may come down over any of them (own_top_gesture): there its own are not offered (nu_song_menu, nu_lx) */
static int ed_open;
static void cover_search(char *const *paths, int n, const char *artist, const char *album);
static void lyrics_search(const char *path, const char *artist, const char *title, const char *album);
static const char *const TE_FIELDS[HT_NFIELDS] = { N_("Título"), N_("Artista"), N_("Álbum"), N_("Artista del álbum"), N_("Género"), N_("Año"), N_("Pista"), N_("Disco") };
static const char *const TE_SUGG[HT_NFIELDS] = { 0, "artist", "album", "albumartist", "genre", 0, 0, 0 };

/* ejecuta TAGBIN con argv y devuelve su salida (stdout) en buf */
/* Ayudante que el usuario esta esperando (buscar caratulas o letras, etiquetas...): con poca
 * memoria el vigilante cortaba los "ayudantes" (hibynet) y la busqueda de caratulas salia vacia
 * ("Killed", medido). Mientras se espera, se protege como el de la radio (oom -700; guard_tick). */
static volatile pid_t fg_helper_pid;
static void fg_helper_protect(pid_t pid)
{
    fg_helper_pid = pid;
    char p[48]; snprintf(p, sizeof p, "/proc/%d/oom_score_adj", (int)pid);
    int f = open(p, O_WRONLY | O_CLOEXEC); if (f >= 0) { if (write(f, "-700", 4) != 4) {} close(f); }
}
static int run_capture(char *const argv[], char *buf, int cap)
{
    int fd[2]; if (pipe(fd)) return -1;
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fd[1], 1);
    posix_spawn_file_actions_addclose(&fa, fd[0]);
    pid_t pid; int r = posix_spawn(&pid, argv[0], &fa, 0, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(fd[1]);
    if (!r) fg_helper_protect(pid);
    int n = 0;
    if (!r) { ssize_t k; while (n < cap - 1 && (k = read(fd[0], buf + n, cap - 1 - n)) > 0) n += (int)k; }
    buf[n] = 0; close(fd[0]);
    if (!r) { int stt; waitpid(pid, &stt, 0); fg_helper_pid = 0; }
    return r ? -1 : n;
}
/* como run_capture con stdout y stderr juntos; devuelve el codigo de salida (-1 si no arranco) */
static int run_status(char *const argv[], char *buf, int cap)
{
    int fd[2]; if (pipe(fd)) return -1;
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fd[1], 1);
    posix_spawn_file_actions_adddup2(&fa, fd[1], 2);
    posix_spawn_file_actions_addclose(&fa, fd[0]);
    pid_t pid; int r = posix_spawn(&pid, argv[0], &fa, 0, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(fd[1]);
    if (!r) fg_helper_protect(pid);
    int n = 0, stt = 0;
    if (!r) {
        char tmp[256]; ssize_t k;
        while ((k = read(fd[0], tmp, sizeof tmp)) > 0) { int c = (int)k; if (c > cap - 1 - n) c = cap - 1 - n; if (c > 0) { memcpy(buf + n, tmp, c); n += c; } }
    }
    buf[n] = 0; close(fd[0]);
    if (r) return -1;
    waitpid(pid, &stt, 0); fg_helper_pid = 0;
    return WIFEXITED(stt) ? WEXITSTATUS(stt) : -1;
}

/* ------------------------------------------------------------------ edicion con sugerencias */
static char sg[5][128]; static int nsg, sg_hot = -1;
static const char *sg_field;
static void sg_fetch(const char *prefix)
{
    nsg = 0; if (!sg_field || !*prefix) return;
    char out[1024];
    char *argv[] = { TAGBIN, "suggest", (char *)sg_field, (char *)prefix, "5", 0 };
    if (run_capture(argv, out, sizeof out) <= 0) return;
    char *s = out, *nl;
    while (nsg < 5 && (nl = strchr(s, '\n'))) { *nl = 0; if (*s && strlen(s) < sizeof sg[0]) strcpy(sg[nsg++], s); s = nl + 1; }      /* (one that does not fit would be written cut) */
}
static int sg_seen(void) { int n = (KB_Y - 4 + 2 - le_fy - 52) / 40; return n < 0 ? 0 : n < nsg ? n : nsg; }      /* those that fit over the keyboard */
static void sg_redraw(uint16_t *dst, int pressed)
{
    le_page(dst);
    for (int i = 0, y = le_fy + 52; i < sg_seen(); i++, y += 40) {
        fill_rrect(dst, 12, y, W - 24, 36, 9, i == sg_hot ? rgb(64, 64, 68) : rgb(36, 36, 40), 255);
        draw_text(dst, 26, y + 24, sg[i], 15, 0xFFFF, W - 52, 0, H);
    }
    kb_draw(dst, pressed);
}
/* The pages that ask for a text come up over the form with their keyboard (kb_in). They are still on the screen when they come
 * back, whatever the answer was: the caller puts it in the form and te_uncover() makes the page go down over it */
static uint16_t *te_over;
/* up from the bar, in any of the pages of the editor: all of it goes with the finger, like any app (home_over); if there is something that is
 * not saved, it asks first, like the text editor of Files. 1: it closes, and the pages below it too, asking nothing else */
static int te_bye;                                             /* what is not saved is given up */
static const char *te_was, *te_now;                            /* the text that is being written, as it was and as it is: it is not in the form yet */
static int te_any_dirty(void);
static int te_typed(void) { return te_was && strcmp(te_was, te_now); }
static int te_lose(void) { return !te_bye && (te_typed() || te_any_dirty()); }
static int te_leave(int sx, int sy)
{
    if (te_lose()) { if (!ask_lose()) { drain_until_up(); return 0; } te_bye = 1; }
    if (home_page(sx, sy)) return 1;
    te_bye = 0; return 0;
}
static int line_edit_suggest(const char *title, const char *hint, char *buf, int cap, const char *field)
{
    struct ebuf e = { buf, (int)strlen(buf), cap, (int)strlen(buf) };
    le_title = title; le_hint = hint; le_buf = &e; tf_use(&e); sg_field = field; nsg = 0; sg_hot = -1;
    kb_layer = 0; kb_shift = 0; kb_layout(tr("Aceptar"));
    char last[128] = "\x01", *orig = strdup(buf); double typed = 0; te_was = orig; te_now = buf;
    te_over = kb_in(&e, sg_redraw, le_fy, le_fy + 44);
    struct pkt p; int res = -1;
    while (res < 0) {
        /* sugerencias tras una pausa al escribir (no en cada tecla) */
        if (field && strncmp(last, buf, sizeof last - 1) && now_ms() - typed > 140) { snprintf(last, sizeof last, "%s", buf); sg_fetch(buf); sg_redraw(fr0, -1); present(); }
        if (tf_blink()) { sg_redraw(fr0, -1); kb_present_rows(le_fy + 8, le_fy + 38); }
        if (!read_pkt(&p, 60) || !p.down) continue;
        kb_map(&p);
        if (p.y >= KB_Y) {
            const int r = kb_touch(&p, &e, fr0, sg_redraw, 0); typed = now_ms();
            if (r == K_ENTER) res = 1; else if (r == K_HOME && te_leave(kb_hx, kb_hy)) res = 0;
            continue;
        }
        if (p.y >= YB(456)) { if (bar_up(p.y) > 0 && te_leave(p.x, p.y)) res = 0; continue; }      /* the keyboard is away: the bar */
        const int y = p.y, i = y >= le_fy + 52 ? (y - le_fy - 52) / 40 : -1;
        if (y >= le_fy && y < le_fy + 44) { tf_touch(&e, 0, sg_redraw); continue; }
        if (y < 90) { if (le_press(&le_hot, y >= KB_SB && p.x < 100, 0, sg_redraw)) res = 0; }
        else if (le_press(&sg_hot, i < sg_seen() ? i : -1, -1, sg_redraw)) { snprintf(buf, cap, "%s", sg[i]); res = 1; }
    }
    te_was = 0; free(orig); return res;
}

static int te_batch_cb(void *ud, int idx, int n, uint64_t done, uint64_t total)
{
    (void)ud; st->shell_beat++;
    if (now_ms() - te_last_draw < 30 && idx < n) return 0;
    char sub[64]; snprintf(sub, sizeof sub, tr("%d de %d"), idx + 1 > n ? n : idx + 1, n);
    progress_card(tr("Guardando etiquetas"), sub, total ? (double)done / total : (double)idx / n);
    return 0;
}

/* ------------------------------------------------------------------ nombres legibles */
/* orden de "Mas etiquetas" = orden de esta tabla; despues las desconocidas (alfabetico),
 * MusicBrainz/AcoustID y por ultimo ReplayGain. ml = se edita con el editor de varias lineas */
static const struct { const char *key, *name; int ml; } TE_KNOWN[] = {
    { "TRACKTOTAL", N_("Total de pistas"), 0 }, { "DISCTOTAL", N_("Total de discos"), 0 },
    { "COMPOSER", N_("Compositor"), 0 }, { "CONDUCTOR", N_("Director"), 0 }, { "LYRICIST", N_("Letrista"), 0 },
    { "REMIXER", N_("Remezclador"), 0 }, { "COMMENT", N_("Comentario"), 1 }, { "DESCRIPTION", N_("Descripción"), 1 },
    { "LYRICS", N_("Letra"), 1 }, { "LABEL", N_("Sello"), 0 }, { "ORGANIZATION", N_("Organización"), 0 },
    { "ISRC", "ISRC", 0 }, { "CATALOGNUMBER", N_("Nº de catálogo"), 0 }, { "BARCODE", N_("Código de barras"), 0 },
    { "BPM", "BPM", 0 }, { "KEY", N_("Tonalidad"), 0 }, { "MOOD", N_("Estado de ánimo"), 0 },
    { "GROUPING", N_("Agrupación"), 0 }, { "WORK", N_("Obra"), 0 }, { "SUBTITLE", N_("Subtítulo"), 0 },
    { "DISCSUBTITLE", N_("Subtítulo del disco"), 0 }, { "COPYRIGHT", "Copyright", 0 }, { "LANGUAGE", N_("Idioma"), 0 },
    { "MEDIA", N_("Soporte"), 0 }, { "ORIGINALDATE", N_("Fecha original"), 0 }, { "RELEASEDATE", N_("Fecha de publicación"), 0 },
    { "ORIGINALARTIST", N_("Artista original"), 0 }, { "ORIGINALALBUM", N_("Álbum original"), 0 },
    { "COMPILATION", N_("Recopilatorio"), 0 }, { "ENCODEDBY", N_("Codificado por"), 0 }, { "ENCODER", N_("Codificador"), 0 },
    { "ARTISTSORT", N_("Artista (orden)"), 0 }, { "ALBUMARTISTSORT", N_("Artista del álbum (orden)"), 0 },
    { "ALBUMSORT", N_("Álbum (orden)"), 0 }, { "TITLESORT", N_("Título (orden)"), 0 }, { "COMPOSERSORT", N_("Compositor (orden)"), 0 } };
#define TE_NKNOWN ((int)(sizeof TE_KNOWN / sizeof *TE_KNOWN))
/* campos de "Anadir campo" */
static const char *const TE_ADDABLE[] = { "COMPOSER", "CONDUCTOR", "LYRICIST", "COMMENT", "LYRICS", "LABEL", "ISRC",
                                         "CATALOGNUMBER", "TRACKTOTAL", "DISCTOTAL", "BPM", "GROUPING", "MOOD", "COPYRIGHT", "DESCRIPTION" };
#define TE_NADD ((int)(sizeof TE_ADDABLE / sizeof *TE_ADDABLE))

static int te_known(const char *key) { for (int i = 0; i < TE_NKNOWN; i++) if (!strcmp(TE_KNOWN[i].key, key)) return i; return -1; }
static void te_name(const char *key, const char *orig, char *out, int cap)
{
    int b = ht_key_base(key), k = te_known(key);
    if (b >= 0) { snprintf(out, cap, "%s", tr(TE_FIELDS[b])); return; }
    if (k >= 0) { snprintf(out, cap, "%s", tr(TE_KNOWN[k].name)); return; }
    const char *c = strchr(orig, ':');
    if (c && (!strncmp(key, "COMMENT:", 8) || !strncmp(key, "LYRICS:", 7))) { snprintf(out, cap, "%s (%s)", tr(key[0] == 'C' ? "Comentario" : "Letra"), c + 1); return; }
    snprintf(out, cap, "%s", orig);
}
static int te_rank(const char *key)
{
    int k = te_known(key);
    if (k >= 0) return k;
    if (!strncmp(key, "REPLAYGAIN_", 11)) return 3000;
    if (!strncmp(key, "MUSICBRAINZ_", 12) || !strncmp(key, "ACOUSTID", 8) || !strncmp(key, "RELEASE", 7)) return 2000;
    return 1000;
}

/* ------------------------------------------------------------------ modelo */
#define TE_MAXF 160
#define TE_LOCKED(f, n) ((n) > 1 && ((f) == HT_TITLE || (f) == HT_TRACK))
struct te_f { char key[128], orig[128]; char *val, *nv; int cnt, multi, flags, dirty, added; };
static struct te_f *te_fs; static int te_nf, te_n, te_nm4a;
static char **te_paths;
/* renombrado pendiente: una cancion (te_fname) o el album (patron + carpeta) */
static char te_fname[256]; static int te_fname_on;
static int te_pat = -1, te_fold;                      /* te_pat -1 = sin cambiar; te_fold 0 no, 1 Album, 2 Artista/Album */
enum { TE_FOLD_NONE, TE_FOLD_ALBUM, TE_FOLD_ARTIST };

static int te_find(const char *key) { for (int i = 0; i < te_nf; i++) if (!strcmp(te_fs[i].key, key)) return i; return -1; }
static int te_add(const char *key, const char *orig)
{
    if (te_nf >= TE_MAXF) return -1;
    struct te_f *f = &te_fs[te_nf]; memset(f, 0, sizeof *f);
    snprintf(f->key, sizeof f->key, "%s", key); snprintf(f->orig, sizeof f->orig, "%s", orig);
    return te_nf++;
}
static void te_free(void)
{
    for (int i = 0; i < te_nf; i++) { free(te_fs[i].val); free(te_fs[i].nv); }
    free(te_fs); te_fs = 0; te_nf = 0;
}
static const char *te_cur(const struct te_f *f) { return f->dirty ? f->nv : f->val ? f->val : ""; }
static int te_multiline(const struct te_f *f)
{
    int k = te_known(f->key);
    if (k >= 0 && TE_KNOWN[k].ml) return 1;
    if (!strncmp(f->key, "COMMENT:", 8) || !strncmp(f->key, "LYRICS:", 7)) return 1;
    const char *v = te_cur(f);
    return strchr(v, '\n') || strlen(v) > 120;
}
static int te_any_dirty(void)
{
    for (int i = 0; i < te_nf; i++) if (te_fs[i].dirty) return 1;
    return te_fname_on || te_pat >= 0 || te_fold;
}
static int te_cmp_more(const void *a, const void *b)
{
    const struct te_f *x = a, *y = b;
    int rx = te_rank(x->key), ry = te_rank(y->key);
    return rx != ry ? rx - ry : strcmp(x->key, y->key);
}
static void te_load(char **paths, int n)
{
    te_free();
    te_fs = calloc(TE_MAXF, sizeof *te_fs); te_nf = 0; te_n = n; te_nm4a = 0; te_paths = paths;
    te_fname_on = 0; te_pat = -1; te_fold = 0;
    if (!te_fs) return;
    for (int f = 0; f < HT_NFIELDS; f++) { static const char *const k[HT_NFIELDS] = { "TITLE", "ARTIST", "ALBUM", "ALBUMARTIST", "GENRE", "DATE", "TRACKNUMBER", "DISCNUMBER" }; te_add(k[f], k[f]); }
    /* con muchos ficheros solo se leen los primeros 60 (valores comunes) */
    progress_card(0, 0, -1);
    int nr = n < 60 ? n : 60;
    for (int i = 0; i < nr; i++) {
        ht_all a; ht_read_all(paths[i], &a);
        if (a.fmt == HT_FMT_M4A) te_nm4a++;
        for (int k = 0; k < a.n; k++) {
            int j = te_find(a.it[k].key);
            if (j < 0) j = te_add(a.it[k].key, a.it[k].orig);
            if (j < 0) continue;
            struct te_f *f = &te_fs[j];
            f->flags |= a.it[k].flags;
            if (!f->cnt) { f->val = strdup(a.it[k].val); if (i) f->multi = 1; }
            else if (!f->multi && strcmp(f->val, a.it[k].val)) f->multi = 1;
            f->cnt++;
        }
        ht_all_free(&a);
        st->shell_beat++;
        if (n > 8) { char sub[48]; snprintf(sub, sizeof sub, tr("%d de %d"), i + 1, nr); progress_card(tr("Leyendo etiquetas"), sub, (double)(i + 1) / nr); }
    }
    for (int i = 0; i < te_nf; i++) {
        if (te_fs[i].cnt && te_fs[i].cnt < nr) te_fs[i].multi = 1;
        if (!te_fs[i].val) te_fs[i].val = strdup("");
    }
    if (te_nf > HT_NFIELDS + 1) qsort(te_fs + HT_NFIELDS, te_nf - HT_NFIELDS, sizeof *te_fs, te_cmp_more);
    if (n > 1) te_nm4a = te_nm4a * n / nr;                  /* estimacion si no se leyeron todos */
}
/* nuevo valor del campo i (o vuelve al original si es igual) */
static void te_set(int i, const char *v)
{
    struct te_f *f = &te_fs[i];
    if (f->added && !*v) {                                     /* campo anadido y vaciado: fuera */
        free(f->val); free(f->nv);
        memmove(f, f + 1, (te_nf - i - 1) * sizeof *f); te_nf--;
        return;
    }
    free(f->nv); f->nv = 0; f->dirty = 0;
    if (f->multi || f->added || strcmp(v, f->val ? f->val : "")) { f->nv = strdup(v); f->dirty = f->nv != 0; }
}

/* ------------------------------------------------------------------ dibujo */
#define TE_TOP 94
#define C_BLUE rgb(10, 132, 255)
#define C_GRAY rgb(142, 142, 147)
#define C_CARD rgb(28, 28, 30)
#define C_SEP rgb(56, 56, 58)
#define C_PRESS rgb(58, 58, 60)
/* caja con esquinas redondeadas solo arriba (top) y/o abajo (bot), recortada a [cy0, cy1) */
static void te_rbox(uint16_t *d, int x0, int y0, int w, int h, int r, int top, int bot, uint16_t col, int cy0, int cy1)
{
    int ya = y0 > cy0 ? y0 : cy0, yb = y0 + h < cy1 ? y0 + h : cy1;
    if (ya < 0) ya = 0; if (yb > H) yb = H;
    for (int y = ya; y < yb; y++) {
        uint16_t *row = d + y * W;
        float dy = 0;
        if (top && y < y0 + r) dy = (y0 + r) - (y + .5f);
        else if (bot && y >= y0 + h - r) dy = (y + .5f) - (y0 + h - r);
        if (dy <= 0) { for (int x = x0; x < x0 + w; x++) row[x] = col; continue; }
        for (int x = x0; x < x0 + w; x++) {
            float dx = x < x0 + r ? (x0 + r) - (x + .5f) : x >= x0 + w - r ? (x + .5f) - (x0 + w - r) : 0;
            if (dx <= 0) { row[x] = col; continue; }
            float cov = r + .5f - sqrtf(dx * dx + dy * dy);
            if (cov <= 0) continue;
            if (cov >= 1) row[x] = col; else row[x] = mix565(col, row[x], (unsigned)(cov * 255));
        }
    }
}
static void te_chev(uint16_t *d, int x, int cy, uint16_t col, int y0, int y1)
{
    for (int i = 0; i < 6; i++) for (int t = 0; t < 2; t++) {
        int ya = cy - 6 + i, yb = cy + 6 - i, xx = x + i + t;
        if (ya >= y0 && ya < y1) d[ya * W + xx] = col;
        if (yb >= y0 && yb < y1) d[yb * W + xx] = col;
    }
}
static void te_check(uint16_t *d, int x, int cy, uint16_t col, int y0, int y1)
{
    for (int i = 0; i < 5; i++) for (int t = 0; t < 2; t++) { int y = cy + i - t; if (y >= y0 && y < y1) d[y * W + x + i] = col; }
    for (int i = 0; i < 10; i++) for (int t = 0; t < 2; t++) { int y = cy + 4 - i - t; if (y >= y0 && y < y1) d[y * W + x + 4 + i] = col; }
}
static int te_hot;                       /* under the finger: 1 the button at the left, 2 the one at the right, 3 and 4 the two of a row */
static void te_nav(uint16_t *d, const char *left, const char *title, const char *right, int right_on, int sep)
{
    memcpy(d, fr1, HM_SB_H * W * 2);
    for (int yy = HM_SB_H; yy < TE_TOP; yy++) for (int x = 0; x < W; x++) d[yy * W + x] = rgb(12, 12, 13);
    if (sep) for (int x = 0; x < W; x++) d[(TE_TOP - 1) * W + x] = rgb(38, 38, 40);
    /* the title in the middle; where a button is in its way (long words in some languages), beside it */
    int lw = left ? tw_n(left, 16, -1) : 0, rw = right ? tw_n(right, 16, -1) : 0;
    if (lw > 100) lw = 100; if (rw > 100) rw = 100;
    const int a = 14 + lw + 10, b = W - 14 - rw - 10;
    if (left) draw_text(d, 14, 68, left, 16, te_hot == 1 ? dim565(C_BLUE, 13) : C_BLUE, 100, 0, H);
    int tw = tw_n(title, 17, -1), x = (W - tw) / 2; if (x + tw > b) x = b - tw; if (x < a) x = a;
    draw_text(d, x, 68, title, 17, 0xFFFF, b - x, 0, H);
    if (right) draw_text(d, W - 14 - rw, 68, right, 16, !right_on ? rgb(70, 70, 76) : te_hot == 2 ? dim565(C_BLUE, 13) : C_BLUE, 100, 0, H);
}

/* ------------------------------------------------------------------ pantalla con lista que se desplaza */
enum { R_GAP, R_CAPTION, R_FIELD, R_BTNS, R_HDR, R_ADD, R_FILE, R_RENAME, R_NOTE, R_OPT, R_PREV, R_PICK };
struct te_row { unsigned char type, grp, sel, bad; short idx; int y, h; const char *txt, *sub; };
struct te_scr {
    const char *left, *title, *right; int right_on;
    struct te_row *r; int n, cap, ch; struct fling f;     /* the rows, under the header */
    void (*draw)(uint16_t *d, const struct te_row *r, int sy, int pressed);
};
static struct te_row *te_row_add(struct te_scr *s, int type, int grp, int h)
{
    if (s->n >= s->cap) { int nc = s->cap ? s->cap * 2 : 64; struct te_row *q = realloc(s->r, nc * sizeof *q); if (!q) return 0; s->r = q; s->cap = nc; }
    struct te_row *r = &s->r[s->n++]; memset(r, 0, sizeof *r);
    r->type = (unsigned char)type; r->grp = (unsigned char)grp; r->h = h; r->y = s->ch; r->idx = -1;
    s->ch += h; s->f.dim = H - TE_TOP; s->f.hi = s->ch - s->f.dim;
    return r;
}
static int te_tappable(int t) { return t == R_FIELD || t == R_ADD || t == R_FILE || t == R_RENAME || t == R_OPT || t == R_PICK || t == R_BTNS; }
static void te_render(uint16_t *d, const struct te_scr *s, int pressed)
{
    for (int i = TE_TOP * W; i < W * H; i++) d[i] = 0;
    int off = TE_TOP - fl_px(&s->f);
    for (int i = 0; i < s->n; i++) {
        const struct te_row *r = &s->r[i];
        int sy = off + r->y;
        if (sy + r->h <= TE_TOP || sy >= H) continue;
        if (r->grp) {
            int first = !i || s->r[i - 1].grp != r->grp, last = i == s->n - 1 || s->r[i + 1].grp != r->grp;
            te_rbox(d, 16, sy, W - 32, r->h, 10, first, last, i == pressed && r->type != R_BTNS ? C_PRESS : C_CARD, TE_TOP, H);
            if (!first) for (int x = 32; x < W - 16; x++) if (sy >= TE_TOP && sy < H) d[sy * W + x] = C_SEP;
        }
        s->draw(d, r, sy, i == pressed);
    }
    te_nav(d, s->left, s->title, s->right, s->right_on, s->f.pos > 1);
}
static void te_paint(const struct te_scr *s, int pressed) { te_render(fr0, s, pressed); sb_draw(fr0, &s->f, TE_TOP, H, 0xFFFF); present(); }
static int te_row_at(const struct te_scr *s, int y)
{
    int cy = y - TE_TOP + fl_px(&s->f);
    for (int i = 0; i < s->n; i++) if (cy >= s->r[i].y && cy < s->r[i].y + s->r[i].h) return i;
    return -1;
}
/* ---- how its pages come and go. They use memory of their own, for the length of the animation: those of whoever called
 * (Files, Music, Now Playing) keep theirs in the img_* ones */
static void fs_slide_frame(const uint16_t *bot, const uint16_t *top, int off);
static void page_slide(const uint16_t *under, const uint16_t *top, int from, int to, void (*frame)(const uint16_t *, const uint16_t *, int));   /* gestures.inc.c */
/* the page s in from the right over what is on the screen (dir > 0), or under it, which goes */
static void te_push(const struct te_scr *s, int dir)
{
    uint16_t *a = malloc(HM_FRAME_BYTES), *b = a ? malloc(HM_FRAME_BYTES) : 0;
    if (b) { memcpy(a, fr0, HM_FRAME_BYTES); te_render(b, s, -1); if (dir > 0) page_slide(a, b, W, 0, fs_slide_frame); else page_slide(b, a, 0, W, fs_slide_frame); }
    free(a); free(b); sb_flash(&s->f);
}
/* the whole editor over the page it was called from (was, a copy of it): up from the bottom (1), back down (-1) or, with the
 * back gesture, off by the side (0). It leaves that page in fr0: whoever called finds the screen as it was */
static void te_show(const struct te_scr *s, const uint16_t *was, int dir)
{
    uint16_t *pg = was ? malloc(HM_FRAME_BYTES) : 0;
    if (pg) { te_render(pg, s, -1); if (dir) fs_modal(was, pg, dir); else page_slide(was, pg, 0, W, fs_slide_frame); }
    if (was && dir <= 0) memcpy(fr0, was, HM_FRAME_BYTES);
    free(pg); sb_flash(&s->f);
}
static void te_uncover(const struct te_scr *s)              /* the page that asked for a text goes; under it, s as it is now */
{
    if (te_over) te_render(te_over, s, -1);
    kb_out(te_over); te_over = 0;
}
enum { EV_LEFT = 1, EV_RIGHT, EV_ROW, EV_LONG, EV_BACK };
static struct { const struct te_scr *s; int row, hot; } te_on;      /* what the finger came down on */
static void te_touched(void *u, int lit) { (void)u; te_hot = lit ? te_on.hot : 0; te_render(fr0, te_on.s, lit ? te_on.row : -1); sb_draw(fr0, &te_on.s->f, TE_TOP, H, 0xFFFF); te_hot = 0; }      /* ls_touch */
/* a page until something is asked of it: one of its two buttons, a row, a field held down, the back gesture, or the swipe up
 * from the bottom (te_leave), which for its callers is the button at the left */
static int te_loop(struct te_scr *s, int *row, int *tx)
{
    struct pkt p; int need = 1;
    struct ltouch lt = { .f = &s->f, .draw = te_touched, .top = TE_TOP, .self = -1, .back = 1 };
    for (;;) {
        if (home_left) return EV_LEFT;
        const int mv = fl_step(&s->f);
        if (need || mv || (sb_active(&s->f) && !sb_fade(fr0, &s->f))) te_paint(s, -1);
        need = 0;
        if (!read_pkt(&p, mv ? 0 : sb_wait(&s->f, 400)) || !p.down) continue;
        const int sx = p.x, sy = p.y; need = 1;
        if (sy >= YB(456)) { if (bar_up(sy) > 0 && te_leave(sx, sy)) return EV_LEFT; continue; }
        const int r = sy >= TE_TOP ? te_row_at(s, sy) : -1, t = r >= 0 && te_tappable(s->r[r].type) ? s->r[r].type : R_GAP;
        te_on.s = s; te_on.row = t != R_GAP && t != R_BTNS ? r : -1;
        te_on.hot = t == R_BTNS ? (sx < W / 2 ? 3 : 4) : sy < 30 || sy >= TE_TOP ? 0 : sx < 100 ? 1 : sx > W - 100 && s->right && s->right_on ? 2 : 0;
        lt.press = te_on.row >= 0 || te_on.hot; lt.hold = t == R_FIELD ? 480 : 0;
        const int q = ls_touch(&lt, sx, sy);
        if (q == LT_BACK) return EV_BACK;
        *row = r; *tx = sx;
        if (q == LT_HOLD) { te_paint(s, -1); return EV_LONG; }
        if (q != LT_TAP) continue;
        if (te_on.hot == 1 || te_on.hot == 2) return te_on.hot == 1 ? EV_LEFT : EV_RIGHT;
        if (t != R_GAP) return EV_ROW;
    }
}

/* ------------------------------------------------------------------ text of several lines: that of the long tags (here) and the files of Files.
 * It moves with the finger like any list (mt.f, in px) and, while it is edited, lives with the keyboard: the caret is brought
 * into view only when it is it that moves (a key, the trackpad) or the keyboard that comes up, so that the finger may take
 * the text anywhere. One at a time. */
#define MT_LINES 8192
static struct {
    struct ebuf e; struct fling f;
    int y, x, size, lh, pad; uint16_t col;                  /* the first row it is seen in; margin, letter, height of a line, air over the first one */
    int edit;                                               /* it has the keyboard */
    int ln[MT_LINES], n;                                    /* where each line of the screen begins */
    uint32_t sum; int len, cur, foot;                       /* what was drawn last: the lines are made again only when the text changes */
} mt;
static void mt_open(char *buf, int len, int cap, int cur)
{
    mt.e = (struct ebuf){ buf, len, cap, cur }; memset(&mt.f, 0, sizeof mt.f); mt.n = mt.edit = 0; mt.len = -1; mt.foot = H;
}
static int mt_foot(void) { int y = mt.edit ? KB_Y : H; return y > H ? H : y < mt.y ? mt.y : y; }
static void mt_layout(void)
{
    const int maxw = W - 2 * mt.x; int i = 0; mt.n = 0;
    while (i <= mt.e.len && mt.n < MT_LINES) {
        mt.ln[mt.n++] = i;
        int w = 0, last_sp = -1, j = i;
        while (j < mt.e.len && mt.e.b[j] != '\n') {
            const char *s = mt.e.b + j; int c = utf8_next(&s);
            struct glyph *g = glyph_get(c, mt.size); int gw = g ? g->adv : 7 << 6;   /* 26.6, como draw_text */
            if ((w + gw) >> 6 > maxw) break;                /* (antes: >>6 por glifo, las lineas largas se salian) */
            if (c == ' ') last_sp = (int)(s - mt.e.b);
            w += gw; j = (int)(s - mt.e.b);
        }
        if (j >= mt.e.len) break;
        if (mt.e.b[j] == '\n') i = j + 1;
        else i = last_sp > i ? last_sp : j;
    }
}
static int mt_line(int pos) { int l = 0; while (l + 1 < mt.n && mt.ln[l + 1] <= pos) l++; return l; }
static void mt_prep(void)                                   /* before drawing: its lines, how far it goes, and the caret in view if it is time */
{
    const int foot = mt_foot(), n = mt.e.len, away = kb_vy != 0; uint32_t h = mt.sum; int neu = !mt.n;
    if (mt.edit || neu) {
        h = 2166136261u;
        for (int i = 0; i + 4 <= n; i += 4) { uint32_t v; memcpy(&v, mt.e.b + i, 4); h = (h ^ v) * 16777619u; }
        for (int i = n & ~3; i < n; i++) h = (h ^ (uint8_t)mt.e.b[i]) * 16777619u;
        neu |= n != mt.len || h != mt.sum;
    }
    if (neu) mt_layout();
    mt.f.dim = foot - mt.y; mt.f.hi = mt.pad + mt.n * mt.lh + 12 - mt.f.dim;
    if (mt.edit && !away && (neu || mt.e.cur != mt.cur || foot < mt.foot)) {
        const float y = mt_line(mt.e.cur) * mt.lh, b = y + mt.pad + mt.lh + 4, to = y < mt.f.pos ? y : b > mt.f.pos + mt.f.dim ? b - mt.f.dim : mt.f.pos;
        if (to != mt.f.pos) { fl_stop(&mt.f); mt.f.pos = to; }
    }
    mt.sum = h; mt.len = n; if (!away) { mt.cur = mt.e.cur; mt.foot = foot; }   /* (away: the keyboard only asks how it would be without it) */
}
static void mt_text(uint16_t *d)
{
    const int foot = mt_foot(), top = mt.y + mt.pad - fl_px(&mt.f); char line[1024];
    memset(d + mt.y * W, 0, (size_t)(foot - mt.y) * W * 2);
    for (int l = top < mt.y ? (mt.y - top) / mt.lh : 0; l < mt.n && top + l * mt.lh < foot; l++) {
        const int a = mt.ln[l], b = l + 1 < mt.n ? mt.ln[l + 1] : mt.e.len, base = top + l * mt.lh + 15;
        int n = b - a; if (n > (int)sizeof line - 1) n = sizeof line - 1;
        memcpy(line, mt.e.b + a, n); line[n] = 0;
        for (int k = 0; k < n; k++) if (line[k] == '\n' || line[k] == '\r' || line[k] == '\t') line[k] = line[k] == '\t' ? ' ' : 0;
        draw_text(d, mt.x, base, line, mt.size, mt.col, 0, mt.y, foot);
        if (mt.edit && mt.e.cur >= a && (mt.e.cur < b || l == mt.n - 1)) {
            const int cx = mt.x + tw_n(mt.e.b + a, mt.size, mt.e.cur - a), up = mt.size;
            for (int y = base - up; y < base + 4; y++) if (y >= mt.y && y < foot) for (int x = cx; x < cx + 2 && x < W; x++) d[y * W + x] = C_BLUE;
            if (base + 4 > mt.y && base - up < foot) kb_caret(cx, base - up, base + 4);
        }
    }
}
static void mt_moved(void)                                  /* only the text has: its rows, over fr0 */
{
    const int foot = mt_foot(); mt_text(fr0); sb_draw(fr0, &mt.f, mt.y, foot, 0xFFFF); dirty_y0 = mt.y; dirty_y1 = foot;
}
static int mt_at(int l, int x)                              /* the place of the text at x on line l */
{
    const int a = mt.ln[l], b = l + 1 < mt.n ? mt.ln[l + 1] : mt.e.len; int best = a, bd = 1 << 30;
    for (int i = a; i <= b; i++) {
        if (i < mt.e.len && ((unsigned char)mt.e.b[i] & 0xC0) == 0x80) continue;
        int d = abs(tw_n(mt.e.b + a, mt.size, i - a) - x); if (d < bd) { bd = d; best = i; }
    }
    return best > a && best == b && b < mt.e.len && mt.e.b[b - 1] == '\n' ? best - 1 : best;
}
static void mt_tap(int x, int y)                            /* the caret, where the finger has tapped */
{
    int l = (y - mt.y - mt.pad + fl_px(&mt.f)) / mt.lh; if (l >= mt.n) l = mt.n - 1; if (l < 0) l = 0;
    mt.e.cur = mt_at(l, x - mt.x);
}
/* trackpad del teclado: linea visual arriba/abajo con la misma x */
static int mt_vmove(int cur, int dir)
{
    const int l = mt_line(cur), nl = l + dir;
    return nl < 0 || nl >= mt.n ? cur : mt_at(nl, tw_n(mt.e.b + mt.ln[l], mt.size, cur - mt.ln[l]));
}

/* ------------------------------------------------------------------ editor de varias lineas */
static const char *tt_title;
static void tt_head(uint16_t *d) { te_nav(d, tr("Cancelar"), tt_title, tr("Aceptar"), 1, 1); }
static void tt_redraw(uint16_t *d, int pressed)
{
    mt_prep(); tt_head(d); mt_text(d);
    const int foot = mt_foot(); if (foot < H) memset(d + foot * W, 0, (size_t)(H - foot) * W * 2);
    kb_draw(d, pressed);
}
static void tt_touched(void *u, int lit)                    /* ls_touch: the keyboard stays as it is */
{
    const int hot = *(int *)u; mt_moved();
    if (hot) { te_hot = lit ? hot : 0; tt_head(fr0); te_hot = 0; dirty_y0 = 0; }
}
/* 1 si se acepto (texto en buf). Its page is still there when it comes back, like that of line_edit_suggest */
static int te_text_edit(const char *title, char *buf, int cap)
{
    /* \r\n -> \n */
    int o = 0; for (int i = 0; buf[i]; i++) if (!(buf[i] == '\r' && buf[i + 1] == '\n')) buf[o++] = buf[i] == '\r' ? '\n' : buf[i];
    buf[o] = 0;
    char *orig = strdup(buf); te_was = orig; te_now = buf;
    mt_open(buf, o, cap, o); mt.y = TE_TOP; mt.x = 14; mt.size = 15; mt.lh = 21; mt.pad = 8; mt.col = rgb(235, 235, 240); mt.edit = 1; tt_title = title;
    kb_layer = 0; kb_shift = 0; kb_layout(tr("intro"));
    kb_scroll_area(TE_TOP); kb_set_vmove(mt_vmove);   /* el texto sigue al cursor (se desplaza solo) */
    te_over = kb_in(&mt.e, tt_redraw, -1, -1); sb_flash(&mt.f);
    struct pkt p; int r = -1, need = 1, hot = 0;
    struct ltouch lt = { .f = &mt.f, .draw = tt_touched, .u = &hot, .top = TE_TOP, .self = -1, .back = 1 };
    while (r < 0) {
        const int mv = fl_step(&mt.f);
        if (need == 1) { tt_redraw(fr0, -1); sb_draw(fr0, &mt.f, TE_TOP, mt_foot(), 0xFFFF); present(); }
        else if (need || mv || (sb_active(&mt.f) && !sb_fade(fr0, &mt.f))) { if (need) tt_head(fr0); mt_moved(); if (need) dirty_y0 = 0; present(); }
        need = 0;
        if (!read_pkt(&p, mv ? 0 : sb_wait(&mt.f, 400)) || !p.down) continue;
        kb_map(&p);
        const int sx = p.x, sy = p.y, keys = sy >= KB_Y;
        if (keys || sy >= YB(456)) {                            /* the keyboard; or, with it away, the bar */
            const int up = keys ? kb_touch(&p, &mt.e, fr0, tt_redraw, 1) == K_HOME : bar_up(sy) > 0; mt_prep();
            if (up) { need = 1; if (te_leave(sx, sy)) r = 0; }
            continue;
        }
        hot = sy < 30 || sy >= TE_TOP ? 0 : sx < 100 ? 1 : sx > W - 100 ? 2 : 0;
        lt.press = hot != 0; lt.bot = mt_foot() < H ? mt_foot() : 0;
        const int q = ls_touch(&lt, sx, sy);
        if (q == LT_NONE) { need = 2; continue; }
        need = 1;
        if (q == LT_BACK || hot == 1) { if (!te_typed() || ask_lose()) r = 0; }
        else if (hot == 2) r = 1;
        else if (sy >= TE_TOP) { mt_tap(sx, sy); if (kb_off) kb_reveal(fr0, tt_redraw); }
    }
    if (!r) snprintf(buf, cap, "%s", orig ? orig : "");
    te_was = 0; free(orig);
    return r;
}

/* ------------------------------------------------------------------ formulario principal */
static char te_cap[64];
static void te_draw_main(uint16_t *d, const struct te_row *r, int sy, int pressed)
{
    (void)pressed;
    int cy = sy + r->h / 2 + 5;
    switch (r->type) {
    case R_CAPTION: draw_text(d, 32, sy + 20, r->txt, 12, C_GRAY, W - 64, TE_TOP, H); break;
    case R_HDR: draw_text(d, 32, sy + r->h - 9, r->txt, 12, C_GRAY, W - 64, TE_TOP, H); break;
    case R_NOTE: draw_wrapped(d, 32, sy + 4, W - 64, r->txt, 12, C_GRAY, 16, 1); break;
    case R_FIELD: {
        const struct te_f *f = &te_fs[r->idx];
        int b = ht_key_base(f->key), locked = b >= 0 && TE_LOCKED(b, te_n), ro = f->flags & (HT_ITEM_RO | HT_ITEM_TRUNC);
        char nm[160]; te_name(f->key, f->orig, nm, sizeof nm);
        int lw = tw_n(nm, 13, -1); if (lw > 136) lw = 136;
        int vx = 32 + lw + 10 > 150 ? 32 + lw + 10 : 150;         /* etiquetas largas empujan el valor */
        draw_text(d, 32, cy, nm, 13, locked || ro ? rgb(90, 90, 96) : rgb(152, 152, 159), 136, TE_TOP, H);
        const char *v = f->dirty ? f->nv : f->multi ? tr("Varios valores") : f->val;
        uint16_t vc = f->dirty ? C_BLUE : f->multi ? rgb(110, 110, 116) : ro ? rgb(150, 150, 156) : 0xFFFF;
        if (locked) { v = tr("Distinto en cada una"); vc = rgb(90, 90, 96); }
        if (f->dirty && !*v) { v = tr("(se borrará)"); vc = rgb(255, 69, 58); }
        char one[200]; int k = 0;
        while (v[k] && v[k] != '\n' && v[k] != '\r' && k < (int)sizeof one - 4) { one[k] = v[k]; k++; }
        one[k] = 0;
        if (v[k] && k < (int)sizeof one - 4) strcat(one, "…");
        int ml = te_multiline(f) && !locked;
        draw_text(d, vx, cy, one, 14, vc, W - 16 - 12 - vx - (ml ? 12 : 0), TE_TOP, H);
        if (ml) te_chev(d, W - 30, sy + r->h / 2, rgb(90, 90, 96), TE_TOP, H);
        break;
    }
    case R_BTNS: {
        int by = sy + 6, bw = (W - 32 - 10) / 2;
        te_rbox(d, 16, by, bw, 36, 12, 1, 1, te_hot == 3 ? rgb(72, 72, 76) : rgb(44, 44, 48), TE_TOP, H);
        int w1 = tw_n(tr("Buscar carátula"), 14, -1); draw_text(d, 16 + (bw - w1) / 2, by + 24, tr("Buscar carátula"), 14, C_BLUE, bw - 8, TE_TOP, H);
        te_rbox(d, 26 + bw, by, bw, 36, 12, 1, 1, te_hot == 4 && te_n == 1 ? rgb(72, 72, 76) : rgb(44, 44, 48), TE_TOP, H);
        int w2 = tw_n(tr("Buscar letra"), 14, -1); draw_text(d, 26 + bw + (bw - w2) / 2, by + 24, tr("Buscar letra"), 14, te_n == 1 ? C_BLUE : rgb(70, 70, 76), bw - 8, TE_TOP, H);
        break;
    }
    case R_ADD: {
        int cx = 40, ccy = sy + r->h / 2;
        te_rbox(d, cx - 10, ccy - 10, 20, 20, 10, 1, 1, rgb(48, 209, 88), TE_TOP, H);
        for (int t = -5; t <= 5; t++) for (int w = 0; w < 2; w++) {
            int y1 = ccy + t, y2 = ccy - 1 + w;
            if (y1 >= TE_TOP && y1 < H) d[y1 * W + cx - 1 + w] = 0xFFFF;
            if (y2 >= TE_TOP && y2 < H) d[y2 * W + cx + t] = 0xFFFF;
        }
        draw_text(d, 60, cy, tr("Añadir campo"), 15, C_BLUE, W - 100, TE_TOP, H);
        break;
    }
    case R_FILE: {
        draw_text(d, 32, sy + 19, tr("Nombre del archivo"), 12, rgb(152, 152, 159), W - 64, TE_TOP, H);   /* dos lineas: los nombres son largos */
        const char *b = strrchr(te_paths[0], '/'); b = b ? b + 1 : te_paths[0];
        draw_text(d, 32, sy + 40, te_fname_on ? te_fname : b, 15, te_fname_on ? C_BLUE : 0xFFFF, W - 64, TE_TOP, H);
        break;
    }
    case R_RENAME: {
        draw_text(d, 32, cy, tr("Renombrar archivos"), 15, 0xFFFF, W - 120, TE_TOP, H);
        if (r->sub) { int w = tw_n(r->sub, 13, -1); if (w > 100) w = 100; draw_text(d, W - 40 - w, cy, r->sub, 13, C_BLUE, 100, TE_TOP, H); }
        te_chev(d, W - 30, sy + r->h / 2, rgb(90, 90, 96), TE_TOP, H);
        break;
    }
    }
}
static void te_build_main(struct te_scr *s)
{
    s->n = 0; s->ch = 0;
    s->left = tr("Cancelar"); s->title = te_n > 1 ? tr("Editar canciones") : tr("Editar canción");
    int tags = 0; for (int i = 0; i < te_nf; i++) tags |= te_fs[i].dirty;
    s->right = tr("Guardar"); s->draw = te_draw_main;
    s->right_on = (tags && te_nm4a < te_n) || te_fname_on || te_pat >= 0 || te_fold;   /* M4A: renombrar si, etiquetas no */
    struct te_row *r;
    if (te_n > 1) { snprintf(te_cap, sizeof te_cap, tr("%d canciones"), te_n); r = te_row_add(s, R_CAPTION, 0, 28); if (r) r->txt = te_cap; }
    else te_row_add(s, R_GAP, 0, 22);
    for (int i = 0; i < HT_NFIELDS && i < te_nf; i++) { r = te_row_add(s, R_FIELD, 1, 40); if (r) r->idx = (short)i; }
    te_row_add(s, R_BTNS, 0, 52);
    r = te_row_add(s, R_HDR, 0, 34); if (r) r->txt = tr("Más etiquetas");
    for (int i = HT_NFIELDS; i < te_nf; i++) { r = te_row_add(s, R_FIELD, 2, 40); if (r) r->idx = (short)i; }
    if (te_nm4a < te_n) te_row_add(s, R_ADD, 2, 40);
    r = te_row_add(s, R_HDR, 0, 34); if (r) r->txt = tr("Archivo");
    if (te_n == 1) te_row_add(s, R_FILE, 3, 54);
    else {
        r = te_row_add(s, R_RENAME, 3, 40);
        static char sum[64];
        if (r && (te_pat >= 0 || te_fold)) { snprintf(sum, sizeof sum, "%s", te_pat >= 0 && te_fold ? tr("Nombres y carpeta") : te_pat >= 0 ? tr("Nombres") : tr("Carpeta")); r->sub = sum; }
    }
    const char *note = te_nm4a >= te_n ? tr("TAGS_M4A_RO") : te_nm4a ? tr("TAGS_M4A_SOME") : 0;
    if (note) { int h = draw_wrapped(fr0, 32, 0, W - 64, note, 12, C_GRAY, 16, 0); r = te_row_add(s, R_NOTE, 0, h + 14); if (r) r->txt = note; }
    te_row_add(s, R_GAP, 0, 24);
}

/* edita el campo i, de la pantalla s */
static void te_edit_field(struct te_scr *s, int i)
{
    struct te_f *f = &te_fs[i];
    int b = ht_key_base(f->key);
    if (b >= 0 && TE_LOCKED(b, te_n)) { toast(tr("Se cambia canción por canción")); return; }
    if (f->flags & HT_ITEM_TRUNC) { toast(tr("Demasiado largo para editarlo aquí")); return; }
    if ((f->flags & HT_ITEM_RO) || te_nm4a >= te_n) { toast(tr("Este campo es de solo lectura")); return; }
    char nm[160]; te_name(f->key, f->orig, nm, sizeof nm);
    if (te_multiline(f)) {
        static char big[HT_LONGMAX + 8];
        snprintf(big, sizeof big, "%s", f->dirty ? f->nv : f->multi ? "" : f->val);
        if (te_text_edit(nm, big, sizeof big)) te_set(i, big); else if (f->added && !f->dirty) te_set(i, "");      /* one just added and not filled in: out */
    } else {
        char buf[512]; snprintf(buf, sizeof buf, "%s", f->dirty ? f->nv : f->multi ? "" : f->val);
        if (line_edit_suggest(nm, f->multi ? tr("Varios valores") : "", buf, sizeof buf, b >= 0 ? TE_SUGG[b] : 0)) te_set(i, buf);
        else if (f->added && !f->dirty) te_set(i, "");
    }
    te_build_main(s); te_uncover(s);
}

/* ------------------------------------------------------------------ anadir campo */
static const char *te_pick_key[TE_NADD + 1];
static void te_draw_pick(uint16_t *d, const struct te_row *r, int sy, int pressed)
{
    (void)pressed;
    int cy = sy + r->h / 2 + 5;
    if (r->type == R_HDR) { draw_text(d, 32, sy + r->h - 9, r->txt, 12, C_GRAY, W - 64, TE_TOP, H); return; }
    if (r->type != R_PICK) return;
    draw_text(d, 32, cy, r->txt, 15, r->idx < 0 ? C_BLUE : 0xFFFF, W - 80, TE_TOP, H);
    te_chev(d, W - 30, sy + r->h / 2, rgb(90, 90, 96), TE_TOP, H);
}
static void te_add_field(struct te_scr *main)
{
    struct te_scr s; memset(&s, 0, sizeof s);
    static char names[TE_NADD][96];
    s.left = tr("Cancelar"); s.title = tr("Añadir campo"); s.draw = te_draw_pick;
    struct te_row *r = te_row_add(&s, R_GAP, 0, 22);
    int np = 0;
    for (int k = 0; k < TE_NADD; k++) {
        if (te_find(TE_ADDABLE[k]) >= 0) continue;
        te_name(TE_ADDABLE[k], TE_ADDABLE[k], names[np], sizeof names[np]);
        te_pick_key[np] = TE_ADDABLE[k];
        r = te_row_add(&s, R_PICK, 1, 44); if (r) { r->txt = names[np]; r->idx = (short)np; }
        np++;
    }
    r = te_row_add(&s, R_PICK, 1, 44); if (r) { r->txt = tr("Campo personalizado…"); r->idx = -1; }
    te_row_add(&s, R_GAP, 0, 24);
    te_push(&s, 1);
    char key[128] = ""; int named = 0;
    for (;;) {
        int row, x, ev = te_loop(&s, &row, &x);
        if (ev == EV_LEFT || ev == EV_BACK) break;
        if (ev != EV_ROW || s.r[row].type != R_PICK) continue;
        if (s.r[row].idx >= 0) { snprintf(key, sizeof key, "%s", te_pick_key[s.r[row].idx]); break; }
        char kb[100] = "";
        if (!line_edit_suggest(tr("Nombre del campo"), tr("p. ej. MOOD"), kb, sizeof kb, 0) || !kb[0]) { te_uncover(&s); continue; }
        char c[128]; ht_key_canon(kb, c, sizeof c);
        const char *no = !ht_key_valid(kb) || ht_key_base(c) >= 0 || !strcmp(c, "METADATA_BLOCK_PICTURE") ? tr("Nombre de campo no válido") : te_find(c) >= 0 ? tr("Ese campo ya existe") : 0;
        if (no) { toast(no); te_uncover(&s); continue; }
        snprintf(key, sizeof key, "%s", c); named = 1;
        break;
    }
    free(s.r);
    int i = key[0] ? te_add(key, key) : -1;
    if (i >= 0) { te_fs[i].added = 1; te_fs[i].val = strdup(""); }
    te_build_main(main);                                       /* vuelta al formulario (con la fila nueva) */
    if (named) te_uncover(main); else te_push(main, -1);       /* named: the page that asked for the name goes, and this one with it */
    if (i >= 0) te_edit_field(main, i);
}

/* ------------------------------------------------------------------ nombre del archivo (una cancion) */
static void te_split(const char *path, char *dir, int dcap, char *stem, int scap, char *ext, int ecap)
{
    const char *sl = strrchr(path, '/'), *b = sl ? sl + 1 : path, *dot = strrchr(b, '.');
    snprintf(dir, dcap, "%.*s", sl ? (int)(sl - path) : 0, path);
    if (dot && dot > b) { snprintf(stem, scap, "%.*s", (int)(dot - b), b); snprintf(ext, ecap, "%s", dot); }
    else { snprintf(stem, scap, "%s", b); ext[0] = 0; }
}
/* 1 si a y b son el mismo fichero (FAT: solo cambian mayusculas) */
static int te_same(const char *a, const char *b)
{
    struct stat x, y;
    return !stat(a, &x) && !stat(b, &y) && x.st_dev == y.st_dev && x.st_ino == y.st_ino;
}
static void te_new_fname(const char *dir, const char *stem, const char *ext)
{
    char nn[300]; snprintf(nn, sizeof nn, "%s%s", stem, ext);
    if (!stem[0] || !ht_name_valid(nn)) { toast(tr("TAGS_BADNAME")); return; }
    const char *b = strrchr(te_paths[0], '/'); b = b ? b + 1 : te_paths[0];
    if (!strcmp(nn, b)) { te_fname_on = 0; return; }
    char full[900]; snprintf(full, sizeof full, "%s/%s", dir, nn);
    if (!access(full, F_OK) && !te_same(full, te_paths[0])) { toast(tr("Ya existe un archivo con ese nombre")); return; }
    snprintf(te_fname, sizeof te_fname, "%s", nn); te_fname_on = 1;
}
static void te_edit_fname(struct te_scr *s)
{
    char dir[600], stem[300], ext[32];
    te_split(te_paths[0], dir, sizeof dir, stem, sizeof stem, ext, sizeof ext);
    char buf[256];
    if (te_fname_on) { char d2[8], e2[32]; te_split(te_fname, d2, sizeof d2, buf, sizeof buf, e2, sizeof e2); }
    else snprintf(buf, sizeof buf, "%s", stem);
    if (line_edit_suggest(tr("Nombre del archivo"), stem, buf, sizeof buf - (int)strlen(ext) - 1, 0)) te_new_fname(dir, buf, ext);
    te_build_main(s); te_uncover(s);
}

/* ------------------------------------------------------------------ renombrar el album */
struct te_rn { char *title, *track, *disc, *artist, *album, *aartist; char nn[256]; int change, bad; };
static struct te_rn *rn; static int rn_n, rn_samedir, rn_multidisc;
static char rn_dir[600], rn_target[700], rn_tshow[300]; static int rn_tbad;
static char *rn_dup(const ht_all *a, const char *k) { const ht_item *it = ht_all_find(a, k); return strdup(it ? it->val : ""); }
static void rn_free(void)
{
    for (int i = 0; i < rn_n; i++) { free(rn[i].title); free(rn[i].track); free(rn[i].disc); free(rn[i].artist); free(rn[i].album); free(rn[i].aartist); }
    free(rn); rn = 0; rn_n = 0;
}
/* valor de una cancion con los cambios pendientes del formulario */
static const char *rn_eff(int i, const char *key)
{
    int j = te_find(key);
    if (j >= 0 && te_fs[j].dirty) return te_fs[j].nv;
    if (!strcmp(key, "TITLE")) return rn[i].title;
    if (!strcmp(key, "TRACKNUMBER")) return rn[i].track;
    if (!strcmp(key, "DISCNUMBER")) return rn[i].disc;
    if (!strcmp(key, "ARTIST")) return rn[i].artist;
    if (!strcmp(key, "ALBUM")) return rn[i].album;
    return rn[i].aartist;
}
static int rn_load(void)
{
    rn_free();
    rn = calloc(te_n, sizeof *rn); if (!rn) return 0;
    rn_n = te_n; rn_samedir = 1; rn_multidisc = 0;
    char d0[600], s[300], e[32];
    te_split(te_paths[0], rn_dir, sizeof rn_dir, s, sizeof s, e, sizeof e);
    if (te_n > 12) progress_card(0, 0, -1);
    for (int i = 0; i < te_n; i++) {
        ht_all a; ht_read_all(te_paths[i], &a);
        rn[i].title = rn_dup(&a, "TITLE"); rn[i].track = rn_dup(&a, "TRACKNUMBER"); rn[i].disc = rn_dup(&a, "DISCNUMBER");
        rn[i].artist = rn_dup(&a, "ARTIST"); rn[i].album = rn_dup(&a, "ALBUM"); rn[i].aartist = rn_dup(&a, "ALBUMARTIST");
        const ht_item *dt = ht_all_find(&a, "DISCTOTAL");
        if (dt && atoi(dt->val) > 1) rn_multidisc = 1;
        ht_all_free(&a);
        te_split(te_paths[i], d0, sizeof d0, s, sizeof s, e, sizeof e);
        if (strcmp(d0, rn_dir)) rn_samedir = 0;
        st->shell_beat++;
        if (te_n > 12) { char sub[48]; snprintf(sub, sizeof sub, tr("%d de %d"), i + 1, te_n); progress_card(tr("Leyendo etiquetas"), sub, (double)(i + 1) / te_n); }
    }
    for (int i = 1; i < te_n; i++) if (atoi(rn[i].disc) != atoi(rn[0].disc)) rn_multidisc = 1;
    return 1;
}
static int rn_is_root(const char *dir)           /* la raiz de la tarjeta (/.../mnt/sd_0) */
{
    char p[600]; snprintf(p, sizeof p, "%s", dir);
    char *sl = strrchr(p, '/'); if (!sl || sl == p) return 1;
    *sl = 0; sl = strrchr(p, '/');
    return !strcmp(sl ? sl + 1 : p, "mnt");
}
/* calcula nombres nuevos, conflictos y la carpeta destino con el patron y la opcion dados */
static void rn_plan(int pat, int fold)
{
    for (int i = 0; i < rn_n; i++) {
        char dir[600], stem[300], ext[32];
        te_split(te_paths[i], dir, sizeof dir, stem, sizeof stem, ext, sizeof ext);
        const char *base = strrchr(te_paths[i], '/'); base = base ? base + 1 : te_paths[i];
        rn[i].bad = 0; rn[i].change = 0;
        if (pat < 0 || !ht_pattern_name(pat, rn_eff(i, "TRACKNUMBER"), rn_eff(i, "DISCNUMBER"), rn_multidisc, rn_eff(i, "ARTIST"),
                                         rn_eff(i, "TITLE"), ext, rn[i].nn, sizeof rn[i].nn)) { snprintf(rn[i].nn, sizeof rn[i].nn, "%s", base); continue; }
        rn[i].change = strcmp(rn[i].nn, base) != 0;
    }
    for (int i = 0; i < rn_n; i++) {
        if (!rn[i].change) continue;
        char dir[600], s[300], e[32]; te_split(te_paths[i], dir, sizeof dir, s, sizeof s, e, sizeof e);
        for (int j = 0; j < rn_n; j++) {
            if (j == i) continue;
            char dj[600]; te_split(te_paths[j], dj, sizeof dj, s, sizeof s, e, sizeof e);
            if (!strcmp(dir, dj) && !strcasecmp(rn[i].nn, rn[j].nn)) rn[i].bad = 1;
        }
        char full[900]; snprintf(full, sizeof full, "%s/%s", dir, rn[i].nn);
        if (!access(full, F_OK)) {                             /* existe: vale solo si es una de estas canciones */
            int ours = 0;
            for (int j = 0; j < rn_n; j++) if (te_same(full, te_paths[j])) ours = 1;
            if (!ours) rn[i].bad = 1;
        }
    }
    /* carpeta */
    rn_target[0] = rn_tshow[0] = 0; rn_tbad = 0;
    if (!fold || !rn_samedir) return;
    const char *al = rn_eff(0, "ALBUM"), *aa = rn_eff(0, "ALBUMARTIST");
    if (!*aa) aa = rn_eff(0, "ARTIST");
    char cal[256], car[256], par[600], gp[600];
    if (!*al) { rn_tbad = 1; snprintf(rn_tshow, sizeof rn_tshow, "%s", tr("Falta el álbum")); return; }
    ht_name_clean(al, cal, sizeof cal); ht_name_clean(*aa ? aa : "", car, sizeof car);
    snprintf(par, sizeof par, "%s", rn_dir); char *sl = strrchr(par, '/'); if (sl) *sl = 0;
    if (fold == TE_FOLD_ALBUM) snprintf(rn_target, sizeof rn_target, "%s/%s", par, cal);
    else {
        if (!*aa) { rn_tbad = 1; snprintf(rn_tshow, sizeof rn_tshow, "%s", tr("Falta el artista")); return; }
        /* la madre es ya una carpeta de artista (se llama como el artista viejo o el nuevo)? */
        const char *pb = strrchr(par, '/'); pb = pb ? pb + 1 : par;
        char o1[256], o2[256]; ht_name_clean(rn[0].artist, o1, sizeof o1); ht_name_clean(rn[0].aartist, o2, sizeof o2);
        int artdir = !rn_is_root(par) && (!strcasecmp(pb, o1) || !strcasecmp(pb, o2) || !strcasecmp(pb, car));
        snprintf(gp, sizeof gp, "%s", par);
        if (artdir) { sl = strrchr(gp, '/'); if (sl) *sl = 0; }
        snprintf(rn_target, sizeof rn_target, "%s/%s/%s", gp, car, cal);
    }
    const char *mn = strstr(rn_target, "/mnt/");
    if (mn) { mn = strchr(mn + 5, '/'); }
    snprintf(rn_tshow, sizeof rn_tshow, "%s", mn ? mn + 1 : rn_target);
    if (!strcmp(rn_target, rn_dir)) { rn_target[0] = 0; return; }
    if (!access(rn_target, F_OK) && !te_same(rn_target, rn_dir)) { rn_tbad = 2; }
}
static int rn_pat, rn_fold;
static char rn_ex[HT_PAT_N][256];
static void te_draw_ren(uint16_t *d, const struct te_row *r, int sy, int pressed)
{
    (void)pressed;
    switch (r->type) {
    case R_HDR: draw_text(d, 32, sy + r->h - 9, r->txt, 12, C_GRAY, W - 64, TE_TOP, H); break;
    case R_NOTE: draw_wrapped(d, 32, sy + 4, W - 64, r->txt, 12, r->bad ? rgb(255, 69, 58) : C_GRAY, 16, 1); break;
    case R_OPT:
        if (r->sub) {
            draw_text(d, 32, sy + 20, r->txt, 15, 0xFFFF, W - 90, TE_TOP, H);
            draw_text(d, 32, sy + 38, r->sub, 12, r->bad ? rgb(255, 69, 58) : C_GRAY, W - 90, TE_TOP, H);
        } else draw_text(d, 32, sy + r->h / 2 + 5, r->txt, 15, 0xFFFF, W - 90, TE_TOP, H);
        if (r->sel) te_check(d, W - 46, sy + r->h / 2, C_BLUE, TE_TOP, H);
        break;
    case R_PREV: {
        const struct te_rn *q = &rn[r->idx];
        const char *ob = strrchr(te_paths[r->idx], '/'); ob = ob ? ob + 1 : te_paths[r->idx];
        draw_text(d, 32, sy + 20, q->nn, 14, q->bad ? rgb(255, 69, 58) : q->change ? 0xFFFF : rgb(150, 150, 156), W - 64, TE_TOP, H);
        draw_text(d, 32, sy + 37, q->bad ? tr("Ya existe un archivo con ese nombre") : q->change ? ob : tr("Sin cambios"), 11, q->bad ? rgb(255, 69, 58) : C_GRAY, W - 64, TE_TOP, H);
        break;
    }
    }
}
static int rn_conflict(void)
{
    for (int i = 0; i < rn_n; i++) if (rn[i].bad) return 1;
    return rn_tbad != 0;
}
static void te_build_ren(struct te_scr *s)
{
    s->n = 0; s->ch = 0;
    s->left = tr("Cancelar"); s->title = tr("Renombrar"); s->right = tr("Aceptar"); s->draw = te_draw_ren;
    rn_plan(rn_pat, rn_fold);
    int any = 0; for (int i = 0; i < rn_n; i++) any |= rn[i].change;
    s->right_on = !rn_conflict() && (any || rn_target[0] || (rn_pat < 0 && !rn_fold));
    struct te_row *r = te_row_add(s, R_HDR, 0, 40); if (r) r->txt = tr("Nombre de los archivos");
    r = te_row_add(s, R_OPT, 1, 44); if (r) { r->txt = tr("Sin cambiar"); r->idx = -1; r->sel = rn_pat < 0; }
    static const char *const pn[HT_PAT_N] = { N_("Pista - Título"), N_("Artista - Título"), N_("Pista Título") };
    for (int p = 0; p < HT_PAT_N; p++) {
        char dir[600], stem[300], ext[32]; te_split(te_paths[0], dir, sizeof dir, stem, sizeof stem, ext, sizeof ext);
        if (!ht_pattern_name(p, rn_eff(0, "TRACKNUMBER"), rn_eff(0, "DISCNUMBER"), rn_multidisc, rn_eff(0, "ARTIST"), rn_eff(0, "TITLE"), ext, rn_ex[p], sizeof rn_ex[p]))
            snprintf(rn_ex[p], sizeof rn_ex[p], "%s", tr("Falta el título"));
        r = te_row_add(s, R_OPT, 1, 52); if (r) { r->txt = tr(pn[p]); r->sub = rn_ex[p]; r->idx = (short)p; r->sel = rn_pat == p; }
    }
    r = te_row_add(s, R_HDR, 0, 40); if (r) r->txt = tr("Carpeta del álbum");
    if (!rn_samedir) {
        const char *t = tr("TAGS_DIFFDIRS");
        int h = draw_wrapped(fr0, 32, 0, W - 64, t, 12, C_GRAY, 16, 0); r = te_row_add(s, R_NOTE, 0, h + 10); if (r) r->txt = t;
    } else {
        static const char *const fo[3] = { N_("Sin cambiar"), N_("Álbum"), N_("Artista/Álbum") };
        for (int k = 0; k < 3; k++) {
            r = te_row_add(s, R_OPT, 2, k && rn_fold == k ? 52 : 44);
            if (!r) continue;
            r->txt = tr(fo[k]); r->idx = (short)(100 + k); r->sel = rn_fold == k;
            if (k && rn_fold == k) { r->sub = rn_tbad == 2 ? tr("Ya existe una carpeta con ese nombre") : rn_target[0] || rn_tbad ? rn_tshow : tr("Sin cambios"); r->bad = rn_tbad != 0; }
        }
        const char *t = tr("TAGS_FOLDER_NOTE");
        int h = draw_wrapped(fr0, 32, 0, W - 64, t, 12, C_GRAY, 16, 0); r = te_row_add(s, R_NOTE, 0, h + 12); if (r) r->txt = t;
    }
    if (rn_pat >= 0) {
        r = te_row_add(s, R_HDR, 0, 40); if (r) r->txt = tr("Vista previa");
        for (int i = 0; i < rn_n; i++) { r = te_row_add(s, R_PREV, 3, 48); if (r) r->idx = (short)i; }
    }
    te_row_add(s, R_GAP, 0, 24);
}
static void te_rename_screen(void)
{
    if (!rn_load()) return;
    rn_pat = te_pat; rn_fold = rn_samedir ? te_fold : 0;
    struct te_scr s; memset(&s, 0, sizeof s);
    te_build_ren(&s);
    te_push(&s, 1);
    for (;;) {
        int row, x, ev = te_loop(&s, &row, &x);
        if (ev == EV_LEFT || ev == EV_BACK) break;
        if (ev == EV_RIGHT) { te_pat = rn_pat; te_fold = rn_fold; break; }
        if (ev != EV_ROW || s.r[row].type != R_OPT) continue;
        int id = s.r[row].idx;
        if (id >= 100) rn_fold = id - 100; else rn_pat = id;
        te_build_ren(&s);
    }
    free(s.r);
}

/* ------------------------------------------------------------------ guardar */
/* la cancion esta abierta por el reproductor? */
static int te_playing(const char *path)
{
    if (st->np_magic != HM_NP_MAGIC) return 0;
    const char *a = strstr(path, "/mnt/");
    if (!a) return 0;
    for (int k = 0; k < HM_NP_SLOTS; k++) {
        if (st->np_open[k].fd < 0 || !st->np_open[k].gen) continue;
        const char *b = strstr((const char *)st->np_open[k].path, "/mnt/");
        if (b && !strcmp(a, b)) return 1;
    }
    return 0;
}
/* rutas viejas -> nuevas para la base; deshace el renombrado (orden inverso) si hace falta */
struct te_mv { char from[700], to[700]; int dir; };
static void te_undo(struct te_mv *mv, int n)
{
    for (int i = n - 1; i >= 0; i--) {
        if (mv[i].dir) ht_rename_dir(mv[i].to, mv[i].from, 1);
        else ht_rename_song(mv[i].to, mv[i].from);
    }
}
/* ejecuta el renombrado pendiente y actualiza la base. 1 = hecho (o nada que hacer), 0 = fallo (deshecho) */
static int te_do_rename(char *msg, int mcap)
{
    struct te_mv *mv = calloc(te_n * 2 + 2, sizeof *mv);      /* fase 1 + fase 2 + carpeta */
    struct te_mv *db = calloc(te_n + 2, sizeof *db);
    int nm = 0, nd = 0, ok = 1;
    msg[0] = 0;
    if (!mv || !db) { free(mv); free(db); return 0; }
    if (te_n == 1 && te_fname_on) {
        char dir[600], s[300], e[32]; te_split(te_paths[0], dir, sizeof dir, s, sizeof s, e, sizeof e);
        snprintf(mv[0].from, 700, "%s", te_paths[0]); snprintf(mv[0].to, 700, "%s/%s", dir, te_fname);
        int r = ht_rename_song(mv[0].from, mv[0].to);
        if (r) { snprintf(msg, mcap, "%s", r == HT_EEXIST ? tr("Ya existe un archivo con ese nombre") : tr("No se pudo renombrar")); ok = 0; }
        else { nm = 1; db[nd++] = mv[0]; }
    } else if (te_n > 1 && (te_pat >= 0 || te_fold) && rn_load()) {
        rn_plan(te_pat, te_fold);
        if (rn_conflict()) { snprintf(msg, mcap, "%s", tr("Ya existe un archivo con ese nombre")); ok = 0; }
        /* fase 1: a nombres temporales (asi se pueden intercambiar nombres dentro del album) */
        for (int i = 0; ok && i < te_n; i++) {
            if (!rn[i].change) continue;
            char dir[600], s[300], e[32]; te_split(te_paths[i], dir, sizeof dir, s, sizeof s, e, sizeof e);
            struct te_mv *m = &mv[nm];
            snprintf(m->from, 700, "%s", te_paths[i]); snprintf(m->to, 700, "%s/.hibytag-ren-%d%s", dir, i, e);
            if (ht_rename_song(m->from, m->to)) ok = 0; else nm++;
        }
        /* fase 2: a los nombres definitivos */
        for (int i = 0, k = 0; ok && i < te_n; i++) {
            if (!rn[i].change) continue;
            char dir[600], s[300], e[32]; te_split(te_paths[i], dir, sizeof dir, s, sizeof s, e, sizeof e);
            struct te_mv *m = &mv[nm];
            snprintf(m->from, 700, "%s", mv[k++].to); snprintf(m->to, 700, "%s/%s", dir, rn[i].nn);
            if (ht_rename_song(m->from, m->to)) ok = 0;
            else { nm++; snprintf(db[nd].from, 700, "%s", te_paths[i]); snprintf(db[nd].to, 700, "%s", m->to); nd++; }
        }
        if (!ok && !msg[0]) snprintf(msg, mcap, "%s", tr("No se pudo renombrar"));
        if (ok && rn_target[0]) {
            struct te_mv *m = &mv[nm];
            snprintf(m->from, 700, "%s", rn_dir); snprintf(m->to, 700, "%s", rn_target); m->dir = 1;
            int r = ht_rename_dir(m->from, m->to, te_fold == TE_FOLD_ARTIST);
            if (r) { ok = 0; snprintf(msg, mcap, "%s", r == HT_EEXIST ? tr("Ya existe una carpeta con ese nombre") : tr("No se pudo renombrar la carpeta")); }
            else { nm++; db[nd++] = *m; }
        }
        if (!ok) { te_undo(mv, nm); nm = 0; nd = 0; }
    }
    /* biblioteca de HiBy: rutas nuevas en una transaccion; si falla, se deshace todo */
    if (ok && nd) {
        progress_card(tr("Actualizando la biblioteca"), 0, 0.99);
        char **argv = calloc(2 * nd + 3, sizeof *argv); int na = 0;
        argv[na++] = TAGBIN; argv[na++] = "dbrename";
        for (int i = 0; i < nd; i++) { argv[na++] = db[i].from; argv[na++] = db[i].to; }
        char out[512]; int rc = run_status(argv, out, sizeof out);
        free(argv);
        lg("tags: dbrename %d rutas -> %d (%s)", nd, rc, out);
        if (rc != 0 && strstr(out, "no se pudo abrir")) snprintf(msg, mcap, "%s", tr("TAGS_DB_RESCAN"));    /* sin base: la reconstruira HiBy */
        else if (rc != 0) { te_undo(mv, nm); ok = 0; snprintf(msg, mcap, "%s", tr("No se pudo actualizar la biblioteca: no se ha renombrado nada")); }
    }
    if (ok) sync();
    free(mv); free(db); rn_free();
    return ok;
}
/* 1 = cerrar el editor */
static int te_save(void)
{
    if (!te_any_dirty()) return 0;
    if (te_fname_on || te_pat >= 0 || te_fold) {
        int busy = 0; for (int i = 0; i < te_n && !busy; i++) busy = te_playing(te_paths[i]);
        if (busy && !confirm(tr("TAGS_PLAYING"), tr("Renombrar igualmente"))) return 0;
    }
    ht_kv *kv = calloc(te_nf + 1, sizeof *kv); int nkv = 0;
    for (int i = 0; kv && i < te_nf; i++) if (te_fs[i].dirty) { kv[nkv].key = te_fs[i].key; kv[nkv].val = te_fs[i].nv; nkv++; }
    int bad = 0;
    if (nkv) {
        progress_card(0, 0, -1);
        progress_card(tr("Guardando etiquetas"), 0, 0);
        int *res = calloc(te_n, sizeof(int));
        bad = ht_batch_kv((const char *const *)te_paths, te_n, kv, nkv, te_batch_cb, 0, res);
        /* biblioteca de HiBy: sin reescanear, solo las filas de estas canciones */
        progress_card(tr("Actualizando la biblioteca"), 0, 0.99);
        int na = 2; char **argv = calloc(te_n + 3, sizeof(char *)); argv[0] = TAGBIN; argv[1] = "dbupdate";
        for (int i = 0; i < te_n; i++) if (res && !res[i]) argv[na++] = te_paths[i];
        if (na > 2) { char o[256]; run_capture(argv, o, sizeof o); }
        free(argv); free(res);
    } else { progress_card(0, 0, -1); progress_card(tr("Renombrando"), 0, 0.5); }
    free(kv);
    char msg[200] = "";
    int rok = (te_fname_on || te_pat >= 0 || te_fold) ? te_do_rename(msg, sizeof msg) : 1;
    if (msg[0]) toast(msg);
    else toast(bad ? tr("Algunas no se pudieron guardar") : tr("Cambios guardados"));
    (void)rok;
    return 1;
}

/* ------------------------------------------------------------------ entrada */
static void tag_editor(char **paths, int n)
{
    if (!n) return;
    uint16_t *was = malloc(HM_FRAME_BYTES); if (was) memcpy(was, fr0, HM_FRAME_BYTES);      /* the page it is called from: it goes back down over it */
    te_load(paths, n);
    if (!te_fs) { free(was); return; }
    int (*lose)(void) = home_lose; home_lose = te_lose; te_bye = 0; ed_open++;
    struct te_scr s; memset(&s, 0, sizeof s);
    te_build_main(&s); te_show(&s, was, 1);
    int side = 0;
    for (;;) {
        int row, x, ev = te_loop(&s, &row, &x);
        if (ev == EV_LEFT || ev == EV_BACK) {
            side = ev == EV_BACK;
            if (home_left || !te_lose()) break;
            if (ask_lose()) { side = 0; break; }
        } else if (ev == EV_RIGHT) {
            side = 0; if (te_save()) break;
        } else if (ev == EV_LONG) {
            int i = s.r[row].idx; struct te_f *f = &te_fs[i]; int b = ht_key_base(f->key);
            if (!(f->flags & (HT_ITEM_RO | HT_ITEM_TRUNC)) && te_nm4a < te_n && !(b >= 0 && TE_LOCKED(b, te_n)) && (*te_cur(f) || f->multi)) {
                char nm[160]; te_name(f->key, f->orig, nm, sizeof nm);
                const char *o[1] = { tr("Eliminar campo") };
                if (action_sheet(nm, o, 1, 0) == 0) te_set(i, "");
            }
        } else if (ev == EV_ROW) {
            const struct te_row *r = &s.r[row];
            if (r->type == R_FIELD) te_edit_field(&s, r->idx);
            else if (r->type == R_BTNS) {
                const char *ar = te_cur(&te_fs[HT_ARTIST]), *al = te_cur(&te_fs[HT_ALBUM]), *ti = te_cur(&te_fs[HT_TITLE]);
                if (x < W / 2) cover_search(paths, n, ar, al);
                else if (n == 1) lyrics_search(paths[0], ar, ti, al);
            } else if (r->type == R_ADD) te_add_field(&s);
            else if (r->type == R_FILE) te_edit_fname(&s);
            else if (r->type == R_RENAME) { te_rename_screen(); te_build_main(&s); te_push(&s, -1); }
        }
        te_build_main(&s);
    }
    home_lose = lose;
    te_show(&s, was, side ? 0 : -1); free(was);
    free(s.r);
    te_free(); ed_open--;
}
