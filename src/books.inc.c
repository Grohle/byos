/* books.inc.c - "Libros": lector estilo Apple Books que sustituye al de HiBy (que solo leia TXT
 * en SD/book, ver docs). Incluido desde hibyshell.c; el nucleo sin interfaz esta en
 * books_core.inc.c (probado en PC: tests/books_test.sh).
 *  - Biblioteca: cuadricula de portadas (la del EPUB o una generada con el titulo), ordenada por
 *    lectura reciente, con progreso; pulsacion larga / "..." : terminado, no leido, eliminar.
 *    Busca en las carpetas book/Books/eBooks/Libros... de la SD y de "En el HiBy" (y .epub sueltos
 *    en la raiz de la SD). Metadatos y portadas en segundo plano (hibywall), en cache.
 *  - Lector: paginas con el deslizamiento de Apple Books (sigue al dedo, inercia), toque en los
 *    bordes para pasar, toque en el centro para los controles (cerrar, titulo, pagina, barra de
 *    progreso, menu: Contenido / Temas y ajustes: tamano A-/A+, Original/Sepia/Noche).
 *    Deslizar hacia abajo cierra el libro (vuelve a su portada). Posicion por libro en
 *    /usr/data/hibymod/appdata/books/<hash>.pos.
 *  - Rendimiento: la pagina actual, la anterior y la siguiente estan pintadas de antemano; un
 *    pase de pagina solo copia filas (memcpy). La paginacion del libro entero (numero de paginas,
 *    paginas del indice) va en un hilo de baja prioridad que se para durante las animaciones.
 *  - Memoria: un capitulo cada vez (inflate en streaming), 3 capitulos en cache, 3 paginas
 *    pintadas (~0,9 MB, solo con un libro abierto), portadas en LRU de 10. */
#include <sys/resource.h>
#include <sys/syscall.h>
#include "books_core.inc.c"
#include "books_draw.inc.c"

#define BK_DIR "/usr/data/hibymod/appdata/books"
#define BK_CW 132
#define BK_CHT 198
#define BK_ML 24                     /* margen lateral del texto */
#define BK_TOP 38                    /* comienzo del texto */
#define BK_BOT 42                    /* hueco inferior (numero de pagina) */
#define BK_LIST_Y 92
#define BK_PITCH (BK_CHT + 50)
#define BK_MAXB 600

static const int bk_sizes[] = { 14, 15, 16, 17, 19, 21, 24, 27 };
#define BK_NSIZES ((int)(sizeof bk_sizes / sizeof bk_sizes[0]))
static int bk_size_i = 3, bk_theme = 0;
/* Dos apps comparten este modulo: Libros (Biblioteca + Audiolibros) y Gutenberg (Explorar + Descargas) */
static int bk_tab;                           /* Libros: 0 biblioteca, 1 audiolibros, 2 explorar | Gutenberg: 2 explorar, 3 descargas */
static int bk_gut;                           /* 0 = Libros, 1 = Gutenberg */
static int bk_tab_last[2] = { 0, 2 };        /* pestana en la que se dejo cada app */
#define BK_APPID (bk_gut ? "gutenberg" : "books")
/* el lector se abre tambien desde Gutenberg: quien lo aloja pinta el fondo y dice donde esta la portada */
static void (*bk_host_render)(uint16_t *d);
static int bk_host_x, bk_host_y, bk_host_w, bk_host_h;
static char ab_langc[16] = "";               /* idioma de la tienda (clave de ab_langs; "" = el de la interfaz) */
struct bk_th { uint16_t bg, fg, dim, chrome, sheet, card, accent; };
static struct bk_th bk_T(void)
{
    if (bk_theme == 1) return (struct bk_th){ rgb(248, 241, 227), rgb(79, 50, 28), rgb(160, 136, 110), rgb(236, 225, 200), rgb(240, 231, 212), rgb(250, 245, 235), rgb(10, 132, 255) };
    if (bk_theme == 2) return (struct bk_th){ rgb(18, 18, 18), rgb(212, 212, 214), rgb(118, 118, 124), rgb(48, 48, 52), rgb(28, 28, 30), rgb(48, 48, 52), rgb(10, 132, 255) };
    return (struct bk_th){ rgb(255, 255, 255), rgb(22, 22, 24), rgb(142, 142, 147), rgb(232, 232, 237), rgb(242, 242, 247), rgb(255, 255, 255), rgb(10, 132, 255) };
}

/* ------------------------------------------------------------------ utilidades */
static uint64_t bk_hash(const char *path, long long size)
{
    const char *b = strrchr(path, '/'); b = b ? b + 1 : path;
    uint64_t h = 1469598103934665603ULL;
    for (; *b; b++) h = (h ^ (unsigned char)*b) * 1099511628211ULL;
    for (int i = 0; i < 8; i++) h = (h ^ (unsigned char)(size >> (i * 8))) * 1099511628211ULL;
    return h;
}
static void bk_mkdirs(void) { mkdir("/usr/data/hibymod/appdata", 0755); mkdir(BK_DIR, 0755); }
static int bk_write_atomic(const char *path, const char *data, int n)
{
    char tmp[300]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int f = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f < 0) return -1;
    int ok = write(f, data, n) == n; ok &= !close(f);
    if (!ok || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}
static void bk_fill(uint16_t *d, int x0, int y0, int w, int h, uint16_t c)
{
    for (int y = y0 < 0 ? 0 : y0; y < y0 + h && y < H; y++) for (int x = x0 < 0 ? 0 : x0; x < x0 + w && x < W; x++) d[y * W + x] = c;
}
/* "x" de cerrar en un circulo */
static void bk_xbtn(uint16_t *d, int cx, int cy, uint16_t bg, uint16_t fg)
{
    fill_circle(d, cx, cy, 15, bg, 255);
    for (int i = -5; i <= 5; i++) { fill_rrect(d, cx + i - 1, cy + i - 1, 2, 2, 1, fg, 255); fill_rrect(d, cx + i - 1, cy - i - 1, 2, 2, 1, fg, 255); }
}

/* ------------------------------------------------------------------ ajustes y posiciones */
static void bk_conf_load(void)
{
    FILE *f = fopen(BK_DIR "/settings", "r"); if (!f) return;
    int s, t; char lc[16] = "";
    if (fscanf(f, "%d %d %15s", &s, &t, lc) >= 2) { if (s >= 0 && s < BK_NSIZES) bk_size_i = s; if (t >= 0 && t < 3) bk_theme = t; }
    if (lc[0] && strcmp(lc, "-")) snprintf(ab_langc, sizeof ab_langc, "%s", lc);
    fclose(f);
}
static void bk_conf_save(void) { bk_mkdirs(); char b[48]; int n = snprintf(b, sizeof b, "%d %d %s\n", bk_size_i, bk_theme, ab_langc[0] ? ab_langc : "-"); bk_write_atomic(BK_DIR "/settings", b, n); }
struct bk_pos { int ch, off; double opened; float pct; int done; };
static int bk_pos_load(uint64_t h, struct bk_pos *p)
{
    memset(p, 0, sizeof *p);
    char path[200]; snprintf(path, sizeof path, BK_DIR "/%016llx.pos", (unsigned long long)h);
    FILE *f = fopen(path, "r"); if (!f) return 0;
    int ok = fscanf(f, "%d %d %lf %f %d", &p->ch, &p->off, &p->opened, &p->pct, &p->done) == 5;
    fclose(f); if (!ok) memset(p, 0, sizeof *p);
    return ok;
}
static void bk_pos_save(uint64_t h, const struct bk_pos *p)
{
    bk_mkdirs();
    char path[200], b[96]; snprintf(path, sizeof path, BK_DIR "/%016llx.pos", (unsigned long long)h);
    int n = snprintf(b, sizeof b, "%d %d %.0f %.4f %d\n", p->ch, p->off, p->opened, p->pct, p->done);
    bk_write_atomic(path, b, n);
}

/* ------------------------------------------------------------------ biblioteca */
struct bk_li { char path[512]; char title[160], author[120]; int fmt; long long size; time_t mtime; uint64_t h; double opened; float pct; int done, meta, cov; };
static struct bk_li *bl; static int bln;
static pthread_mutex_t bk_mu = PTHREAD_MUTEX_INITIALIZER;
static volatile int bk_lib_dirty, bk_meta_stop, bk_meta_run;
static pthread_t bk_meta_th;
static struct fling bk_lf;                   /* the grid of the library: where it is (motion.inc.c) */
static void bk_add_file(const char *path, const struct stat *s)
{
    if (bln >= BK_MAXB) return;
    const char *x = strrchr(path, '.'); if (!x) return;
    int fmt = !strcasecmp(x, ".epub") ? BK_EPUB : !strcasecmp(x, ".txt") ? BK_TXT : -1;
    if (fmt < 0 || s->st_size < 16) return;
    struct bk_li *b = &bl[bln];
    memset(b, 0, sizeof *b);
    snprintf(b->path, sizeof b->path, "%s", path); b->fmt = fmt; b->size = s->st_size; b->mtime = s->st_mtime;
    b->h = bk_hash(path, s->st_size);
    bk_title_from_path(path, b->title, sizeof b->title);
    b->meta = fmt == BK_TXT; b->cov = fmt == BK_TXT ? 2 : 0;
    struct bk_pos p; if (bk_pos_load(b->h, &p)) { b->opened = p.opened; b->pct = p.pct; b->done = p.done; }
    bln++;
}
static void bk_scan_dir(const char *dir, int depth)
{
    DIR *d = opendir(dir); if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && bln < BK_MAXB) {
        if (e->d_name[0] == '.') continue;
        char p[800]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat s; if (stat(p, &s)) continue;
        if (S_ISDIR(s.st_mode)) { if (depth < 4) bk_scan_dir(p, depth + 1); }
        else bk_add_file(p, &s);
    }
    closedir(d);
}
/* carpetas de libros en la raiz: book (la de HiBy), Books, eBooks, Libros, Livres... */
static void bk_scan_root(const char *root, int loose_epub)
{
    static const char *const names[] = { "book", "books", "ebook", "ebooks", "e-books", "libros", "livres", "bücher", "buecher", "libri", "książki", "книги", "书籍", "电子书", "본", "หนังสือ", 0 };
    DIR *d = opendir(root); if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[800]; snprintf(p, sizeof p, "%s/%s", root, e->d_name);
        struct stat s; if (stat(p, &s)) continue;
        if (S_ISDIR(s.st_mode)) { for (int i = 0; names[i]; i++) if (!strcasecmp(e->d_name, names[i])) { bk_scan_dir(p, 1); break; } }
        else if (loose_epub) { const char *x = strrchr(e->d_name, '.'); if (x && !strcasecmp(x, ".epub")) bk_add_file(p, &s); }
    }
    closedir(d);
}
/* indice en cache: hash  tamano  mtime  portada  titulo  autor */
static void bk_index_apply(void)
{
    FILE *f = fopen(BK_DIR "/index", "r"); if (!f) return;
    char l[600];
    while (fgets(l, sizeof l, f)) {
        unsigned long long h; long long sz; long mt; int cov; int n = 0;
        if (sscanf(l, "%llx\t%lld\t%ld\t%d\t%n", &h, &sz, &mt, &cov, &n) < 4 || !n) continue;
        char *t = l + n, *a = strchr(t, '\t'); if (!a) continue; *a++ = 0;
        char *nl = strchr(a, '\n'); if (nl) *nl = 0;
        for (int i = 0; i < bln; i++) if (bl[i].h == h && bl[i].size == sz && (long)bl[i].mtime == mt) {
            snprintf(bl[i].title, sizeof bl[i].title, "%s", t); snprintf(bl[i].author, sizeof bl[i].author, "%s", a);
            bl[i].cov = cov; bl[i].meta = 1;
            if (cov >= 3 && cov < 6) bl[i].meta = 0;   /* portada que fallo (3..5 = intentos): se reintenta */
        }
    }
    fclose(f);
}
static void bk_index_save(void)
{
    int cap = 256 + bln * 320, n = 0; char *b = malloc(cap); if (!b) return;
    pthread_mutex_lock(&bk_mu);
    for (int i = 0; i < bln; i++) if (bl[i].meta && bl[i].fmt == BK_EPUB)
        n += snprintf(b + n, cap - n, "%016llx\t%lld\t%ld\t%d\t%s\t%s\n", (unsigned long long)bl[i].h, bl[i].size, (long)bl[i].mtime, bl[i].cov, bl[i].title, bl[i].author);
    pthread_mutex_unlock(&bk_mu);
    bk_mkdirs(); bk_write_atomic(BK_DIR "/index", b, n); free(b);
}
static int bk_lcmp(const void *a, const void *b)
{
    const struct bk_li *x = a, *y = b;
    if (x->opened != y->opened) return x->opened < y->opened ? 1 : -1;
    if (x->mtime != y->mtime) return x->mtime < y->mtime ? 1 : -1;
    return strcasecmp(x->title, y->title);
}
struct bk_wctx { int fd, err; };
static int bk_wout(void *c, const uint8_t *p, int n) { struct bk_wctx *w = c; if (write(w->fd, p, n) != n) w->err = 1; return w->err; }
/* portada del EPUB -> BK_DIR/<hash>.cov (RGB565 132x198) con hibywall (JPEG reducido / PNG) */
static int bk_make_cover(struct bk_book *b, uint64_t h)
{
    if (b->cover_zi < 0) return 0;
    const struct bk_zent *e = &b->z.e[b->cover_zi];
    if (e->usize > (6u << 20)) return 0;
    char tmp[64]; snprintf(tmp, sizeof tmp, "/tmp/hibymod/bkcov.%d", getpid());
    mkdir("/tmp/hibymod", 0755);
    int f = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f < 0) return 0;
    struct bk_wctx wc = { f, 0 };
    int r = bk_zip_stream(&b->z, b->cover_zi, bk_wout, &wc);
    close(f);
    if (r || wc.err) { unlink(tmp); return 0; }
    char out[200], ws[8], hs[8]; snprintf(out, sizeof out, BK_DIR "/%016llx.cov", (unsigned long long)h);
    snprintf(ws, sizeof ws, "%d", BK_CW); snprintf(hs, sizeof hs, "%d", BK_CHT);
    char *argv[] = { ASSETS "/hibywall", tmp, out, ws, hs, 0 };
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid; int st2 = 0, ok = 0;
    if (!posix_spawn(&pid, argv[0], &fa, 0, argv, environ)) { waitpid(pid, &st2, 0); ok = WIFEXITED(st2) && !WEXITSTATUS(st2); }
    posix_spawn_file_actions_destroy(&fa);
    unlink(tmp);
    struct stat sb; if (ok && (stat(out, &sb) || sb.st_size != BK_CW * BK_CHT * 2)) ok = 0;
    if (!ok) unlink(out);
    return ok;
}
static void *bk_meta_thread(void *a)
{
    (void)a;
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
    int changed = 0;
    while (!bk_meta_stop) {
        /* la interfaz reordena bl (con el cerrojo): se trabaja por hash, nunca por indice */
        char path[512]; uint64_t h = 0; int found = 0;
        pthread_mutex_lock(&bk_mu);
        for (int i = 0; i < bln; i++) if (!bl[i].meta) { snprintf(path, sizeof path, "%s", bl[i].path); h = bl[i].h; found = 1; break; }
        pthread_mutex_unlock(&bk_mu);
        if (!found) break;
        struct bk_book b; char t[160] = "", au[120] = ""; int cov = 2, prev = 0;
        pthread_mutex_lock(&bk_mu);
        for (int i = 0; i < bln; i++) if (bl[i].h == h) prev = bl[i].cov;
        pthread_mutex_unlock(&bk_mu);
        if (!bk_open(&b, path, 1)) {
            snprintf(t, sizeof t, "%s", b.title); snprintf(au, sizeof au, "%s", b.author);
            if (bk_make_cover(&b, h)) cov = 1;
            /* tiene portada pero no se pudo sacar (hibywall, memoria...): no se da por perdida
             * para siempre; se reintenta en los siguientes escaneos (hasta 3 veces) */
            else if (b.cover_zi >= 0) cov = prev >= 3 && prev < 5 ? prev + 1 : prev == 5 ? 2 : 3;
            bk_close(&b);
        }
        pthread_mutex_lock(&bk_mu);
        for (int i = 0; i < bln; i++) if (bl[i].h == h && !bl[i].meta) {
            if (t[0]) snprintf(bl[i].title, sizeof bl[i].title, "%s", t);
            snprintf(bl[i].author, sizeof bl[i].author, "%s", au);
            bl[i].cov = cov; bl[i].meta = 1; bk_lib_dirty = 1;
        }
        pthread_mutex_unlock(&bk_mu);
        changed = 1;
    }
    if (changed) bk_index_save();
    bk_meta_run = 0;
    return 0;
}
static void bk_meta_join(void) { if (bk_meta_run || bk_meta_th) { bk_meta_stop = 1; pthread_join(bk_meta_th, 0); bk_meta_th = 0; bk_meta_run = 0; } }
static void bk_meta_start(void)
{
    bk_meta_join();
    int need = 0; for (int i = 0; i < bln; i++) if (!bl[i].meta) need = 1;
    if (need) { bk_meta_stop = 0; bk_meta_run = 1; if (pthread_create(&bk_meta_th, 0, bk_meta_thread, 0)) { bk_meta_run = 0; bk_meta_th = 0; } }
}
static void bk_lib_scan(void)
{
    bk_meta_join();
    if (!bl) bl = malloc(BK_MAXB * sizeof *bl);
    bln = 0; if (!bl) return;
    bk_scan_root(FS_SD, 1);
    bk_scan_root(FS_INT, 0);
    bk_index_apply();
    qsort(bl, bln, sizeof *bl, bk_lcmp);
    bk_meta_start();
}

/* --------------------------------------------- portadas (LRU) */
static struct { uint64_t h; int cov; uint16_t *px; unsigned use; } bk_cv[10];
static unsigned bk_cv_tick;
static uint16_t bk_cscr[W * BK_CHT];          /* lienzo (paso W) para generar portadas */
static void bk_gen_cover(uint16_t *px, const struct bk_li *b)
{
    static const uint8_t pal[8][3] = { { 32, 92, 100 }, { 120, 36, 48 }, { 30, 52, 96 }, { 36, 84, 56 }, { 84, 44, 96 }, { 160, 106, 38 }, { 64, 72, 86 }, { 146, 66, 40 } };
    const uint8_t *c = pal[b->h % 8];
    for (int y = 0; y < BK_CHT; y++) {
        int k = 40 - y * 22 / BK_CHT;   /* degradado: arriba mas claro */
        uint16_t col = rgb(c[0] * k / 32 > 255 ? 255 : c[0] * k / 32, c[1] * k / 32 > 255 ? 255 : c[1] * k / 32, c[2] * k / 32 > 255 ? 255 : c[2] * k / 32);
        for (int x = 0; x < BK_CW; x++) bk_cscr[y * W + x] = x < 7 ? dim565(col, 22 + x) : x == 7 ? bk_mix(0xFFFF, col, 6) : col;
    }
    /* titulo partido en lineas (el mismo corte que el texto del libro) */
    char t[200]; int tl = snprintf(t, sizeof t, "%s", b->title); if (tl >= (int)sizeof t) tl = sizeof t - 1;
    int off = 0, y = 46, lines = 0;
    while (off < tl && lines < 5) {
        int e, nx, w26, nsp;
        bk_break(t, off, tl, (BK_CW - 26) << 6, 16, bk_adv_ui, 0, &e, &nx, &w26, &nsp);
        if (e <= off) e = nx = off + 1;
        char ln[200]; int n = e - off; memcpy(ln, t + off, n); ln[n] = 0;
        if (lines == 4 && nx < tl) { while (n > 0 && (n > (int)sizeof ln - 4 || bk_text_w(ln, 16) > BK_CW - 40)) { do n--; while (n > 0 && ((unsigned char)ln[n] & 0xC0) == 0x80); ln[n] = 0; } strcat(ln, "…"); }
        int w = bk_text_w(ln, 16);
        bk_text_clip(bk_cscr, 4 + (BK_CW - 4 - w) / 2, y, ln, 16, 0xFFFF, 2, 0, BK_CHT);
        y += 21; lines++; off = nx;
    }
    for (int x = BK_CW / 2 - 14; x < BK_CW / 2 + 18; x++) bk_cscr[(y - 4) * W + x] = bk_mix(0xFFFF, bk_cscr[(y - 4) * W + x], 20);
    if (b->author[0]) {
        int w = tw_n(b->author, 11, -1); if (w > BK_CW - 20) w = BK_CW - 20;
        draw_text(bk_cscr, 4 + (BK_CW - 4 - w) / 2, BK_CHT - 16, b->author, 11, rgb(235, 235, 235), BK_CW - 20, 0, BK_CHT);
    }
    for (int yy = 0; yy < BK_CHT; yy++) memcpy(px + yy * BK_CW, bk_cscr + yy * W, BK_CW * 2);
}
static const uint16_t *bk_cover(const struct bk_li *b)
{
    int slot = -1; unsigned old = ~0u;
    for (int i = 0; i < 10; i++) {
        if (bk_cv[i].px && bk_cv[i].h == b->h && bk_cv[i].cov == b->cov) { bk_cv[i].use = ++bk_cv_tick; return bk_cv[i].px; }
        if (!bk_cv[i].px) { if (old) { old = 0; slot = i; } }
        else if (bk_cv[i].use < old) { old = bk_cv[i].use; slot = i; }
    }
    if (slot < 0) slot = 0;
    if (!bk_cv[slot].px) bk_cv[slot].px = malloc(BK_CW * BK_CHT * 2);
    if (!bk_cv[slot].px) return 0;
    int ok = 0;
    if (b->cov == 1) {
        char p[200]; snprintf(p, sizeof p, BK_DIR "/%016llx.cov", (unsigned long long)b->h);
        int f = open(p, O_RDONLY);
        if (f >= 0) { ok = read(f, bk_cv[slot].px, BK_CW * BK_CHT * 2) == BK_CW * BK_CHT * 2; close(f); }
    }
    if (!ok) bk_gen_cover(bk_cv[slot].px, b);
    bk_cv[slot].h = b->h; bk_cv[slot].cov = b->cov; bk_cv[slot].use = ++bk_cv_tick;
    return bk_cv[slot].px;
}
static void bk_cover_free(void) { for (int i = 0; i < 10; i++) { free(bk_cv[i].px); bk_cv[i].px = 0; } }

/* imagen (sw x sh) escalada al rectangulo, con opacidad a5 (0..32) y esquinas de radio r */
static void bk_blit_scaled(uint16_t *d, const uint16_t *s, int sw, int sh, int rx, int ry, int rw, int rh, int a5, int r, int y0, int y1)
{
    if (rw < 1 || rh < 1 || a5 <= 0) return;
    for (int y = 0; y < rh; y++) {
        int yy = ry + y; if (yy < y0 || yy >= y1 || yy < 0 || yy >= H) continue;
        const uint16_t *sr = s + (y * sh / rh) * sw;
        int cut = 0;
        if (r > 0) { int dy = y < r ? r - y : y >= rh - r ? y - (rh - r - 1) : 0; if (dy > 0) cut = r - (int)sqrtf((float)(r * r - dy * dy)); }
        for (int x = cut; x < rw - cut; x++) {
            int xx = rx + x; if (xx < 0 || xx >= W) continue;
            uint16_t c = sr[x * sw / rw];
            d[yy * W + xx] = a5 >= 32 ? c : bk_mix(c, d[yy * W + xx], a5);
        }
    }
}

#include "books_ab.inc.c"                    /* Audiolibros y la app Gutenberg (Explorar, Descargas) */

/* --------------------------------------------- dibujo de la biblioteca */
static int bk_gbtn_w;                        /* ancho del boton "Abrir Gutenberg" de la biblioteca vacia (0 = no esta) */
static void bk_cell_xy(int i, int *x, int *y) { *x = 20 + (i & 1) * (BK_CW + 16); *y = BK_LIST_Y + 14 + (i >> 1) * BK_PITCH - fl_px(&bk_lf); }
static struct fling *bk_llim(void) { return ls_ends(&bk_lf, 0, ((bln + 1) / 2) * BK_PITCH + 14 - (AB_TABY - BK_LIST_Y), AB_TABY - BK_LIST_Y); }
static void bk_lib_render(uint16_t *d, int pressed)
{
    for (int i = 0; i < W * H; i++) d[i] = 0;
    fr1_copy(d, 0, HM_SB_H);
    pthread_mutex_lock(&bk_mu);
    for (int i = 0; i < bln; i++) {
        int x, y; bk_cell_xy(i, &x, &y);
        if (y + BK_PITCH < BK_LIST_Y || y > AB_TABY) continue;
        const uint16_t *cv = bk_cover(&bl[i]);
        if (cv) bk_blit_scaled(d, cv, BK_CW, BK_CHT, x, y, BK_CW, BK_CHT, i == pressed ? 22 : 32, 4, BK_LIST_Y, AB_TABY);
        draw_text(d, x, y + BK_CHT + 19, bl[i].title, 13, 0xFFFF, BK_CW - 4, BK_LIST_Y, AB_TABY);
        char st[32]; uint16_t sc = rgb(142, 142, 147);
        if (bl[i].done) snprintf(st, sizeof st, "%s", tr("Terminado"));
        else if (bl[i].opened <= 0) { snprintf(st, sizeof st, "%s", tr("NUEVO")); sc = rgb(10, 132, 255); }
        else snprintf(st, sizeof st, "%d %%", (int)(bl[i].pct * 100 + 0.5f) < 1 ? 1 : (int)(bl[i].pct * 100 + 0.5f));
        draw_text(d, x, y + BK_CHT + 37, st, 12, sc, BK_CW - 30, BK_LIST_Y, AB_TABY);
        for (int k = 0; k < 3; k++) { int cy = y + BK_CHT + 33; if (cy > BK_LIST_Y - 3 && cy < AB_TABY + 3) fill_circle(d, x + BK_CW - 16 + k * 6, cy, 1.6f, rgb(142, 142, 147), 255); }
    }
    int n = bln;
    pthread_mutex_unlock(&bk_mu);
    bk_gbtn_w = 0;
    if (!n) {
        int cy = 196 - fl_px(&bk_lf);
        fill_rrect(d, W / 2 - 30, cy - 22, 27, 40, 4, rgb(72, 72, 76), 255); fill_rrect(d, W / 2 + 3, cy - 22, 27, 40, 4, rgb(72, 72, 76), 255);
        fill_rrect(d, W / 2 - 2, cy - 24, 4, 44, 2, rgb(0, 0, 0), 255);
        const char *t = tr("No hay libros"); draw_text(d, (W - tw_n(t, 20, -1)) / 2, cy + 56, t, 20, 0xFFFF, 0, 0, H);
        wrap_cw = W - 56;
        draw_wrapped(d, 28, cy + 78, W - 56, sd_mounted() ? tr("BOOKS_HELP") : tr("La SD está conectada al ordenador"), 14, rgb(142, 142, 147), 19, 1);
        wrap_cw = 0;
        if (!bk_gut && sd_mounted()) {   /* los libros se descargan en la pestana Explorar */
            const char *b = tr("Explorar"); int bw = tw_n(b, 15, -1) + 36;
            fill_rrect(d, (W - bw) / 2, cy + 150, bw, 36, 18, pressed == -2 ? rgb(5, 90, 180) : rgb(10, 132, 255), 255);
            draw_text(d, (W - bw) / 2 + 18, cy + 174, b, 15, 0xFFFF, 0, 0, H);
            bk_gbtn_w = bw;
        }
    }
    /* cabecera fija */
    for (int y = HM_SB_H; y < BK_LIST_Y; y++) for (int x = 0; x < W; x++) d[y * W + x] = 0;
    draw_text(d, 16, 76, tr("Biblioteca"), 28, 0xFFFF, 0, 0, H);
    for (int x = 0; x < W; x++) d[(BK_LIST_Y - 1) * W + x] = rgb(38, 38, 40);
    ab_tabbar(d, 0, 0);
    draw_toast(d);
}

/* ------------------------------------------------------------------ lector */
static struct bk_book RB; static int rb_ok;
static struct bk_li *rb_li;                  /* entrada de la biblioteca del libro abierto */
static struct bk_lp bk_LP; static volatile int bk_gen;
struct bk_fc { int ch, gen; struct bk_buf f; int *pg, np; unsigned use; };
static struct bk_fc bk_fcs[3];
static unsigned bk_tick;
static int *bk_toc_off;                      /* desplazamiento de cada entrada del indice (UI) */
static int rd_ch, rd_pg, rd_turns;
static double rd_saved_t;
/* paginas pintadas */
struct bk_pi { uint16_t *px; int ch, pg, key; unsigned use; };
static struct bk_pi bk_pis[3];
static volatile int bk_pdone = -1;
static int bk_key(void) { return bk_gen * 8 + bk_theme * 2 + (bk_pdone == bk_gen); }   /* el pie cambia al saber el total */
/* hilo de paginacion */
static pthread_t bk_pth; static int bk_pth_on;
static volatile int bk_pstop, bk_anim;
static int *bk_np;                           /* paginas por capitulo (-1 = sin calcular) */
static int *bk_tpg;                          /* pagina (dentro de su capitulo) de cada entrada del indice */
static struct bk_toc *bk_ttoc; static int bk_nttoc, bk_ttoc_done;   /* indice de un TXT (cabeceras) */
static int *bk_ttpg;

static void bk_lp_set(void) { bk_lp_make(&bk_LP, W - 2 * BK_ML, H - BK_TOP - BK_BOT, bk_sizes[bk_size_i], 1); }
static void bk_ui_mark(void *c, int kind, const char *s, int off)
{
    int ch = *(int *)c;
    if (kind) return;
    for (int i = 0; i < RB.ntoc; i++) if (RB.toc[i].ch == ch && RB.toc[i].frag[0] && !strcmp(RB.toc[i].frag, s) && bk_toc_off[i] < 0) bk_toc_off[i] = off;
}
static struct bk_fc *bk_get(int ch)
{
    if (ch < 0 || ch >= RB.nch) return 0;
    struct bk_fc *f = 0;
    for (int i = 0; i < 3; i++) if (bk_fcs[i].ch == ch && bk_fcs[i].use) { f = &bk_fcs[i]; break; }
    if (!f) {
        f = &bk_fcs[0];
        for (int i = 1; i < 3; i++) if (bk_fcs[i].use < f->use) f = &bk_fcs[i];
        free(f->pg); f->pg = 0; f->np = 0; f->gen = -1; f->ch = ch;
        int c = ch; bk_flow(&RB, ch, &f->f, bk_ui_mark, &c);
        for (int i = 0; i < RB.ntoc; i++) if (RB.toc[i].ch == ch && !RB.toc[i].frag[0]) bk_toc_off[i] = 0;
        if (f->f.n > 4 << 20) f->f.n = 0;
    }
    if (f->gen != bk_gen) {
        free(f->pg); f->pg = 0;
        f->np = f->f.n ? bk_paginate(&bk_LP, f->f.b, f->f.n, bk_adv_ui, 0, &f->pg) : 0;
        f->gen = bk_gen;
    }
    f->use = ++bk_tick;
    return f;
}
static void bk_fc_free(void) { for (int i = 0; i < 3; i++) { bb_free(&bk_fcs[i].f); free(bk_fcs[i].pg); memset(&bk_fcs[i], 0, sizeof bk_fcs[i]); bk_fcs[i].ch = -1; } }
/* pagina vecina (dir +1/-1); 0 si no hay */
static int bk_step(int ch, int pg, int dir, int *och, int *opg)
{
    struct bk_fc *f = bk_get(ch);
    if (f && dir > 0 && pg + 1 < f->np) { *och = ch; *opg = pg + 1; return 1; }
    if (f && dir < 0 && pg > 0 && pg - 1 < f->np) { *och = ch; *opg = pg - 1; return 1; }
    for (int c = ch + dir; c >= 0 && c < RB.nch; c += dir) {
        struct bk_fc *g = bk_get(c);
        if (g && g->np) { *och = c; *opg = dir > 0 ? 0 : g->np - 1; return 1; }
    }
    return 0;
}
/* pagina global (1..) y total, si el hilo ya termino */
static int bk_global(int ch, int pg, int *total)
{
    if (bk_pdone != bk_gen || !bk_np) return 0;
    int g = 0, t = 0;
    for (int i = 0; i < RB.nch; i++) { int n = __atomic_load_n(&bk_np[i], __ATOMIC_ACQUIRE); if (n < 0) return 0; if (i < ch) g += n; t += n; }
    *total = t; return g + pg + 1;
}
static float bk_frac(int ch, int pg)
{
    struct bk_fc *f = bk_get(ch); if (!f || RB.total <= 0) return 0;
    int t; int g = bk_global(ch, pg, &t);
    if (g && t) return t > 1 ? (float)(g - 1) / (t - 1) : 1;
    double in = f->np > 1 ? (double)pg / (f->np - 1) : 0;
    return (float)((RB.ch[ch].r0 + in * (RB.ch[ch].r1 - RB.ch[ch].r0)) / RB.total);
}
static void bk_render_page(uint16_t *d, int ch, int pg)
{
    struct bk_th T = bk_T();
    for (int i = 0; i < W * H; i++) d[i] = T.bg;
    struct bk_fc *f = bk_get(ch);
    if (!f || pg < 0 || pg >= f->np) return;
    bk_draw_text_page(d, &bk_LP, f->f.b, f->f.n, f->pg[pg], BK_ML, BK_TOP, T.fg, T.dim);
    /* pie: pagina */
    char lb[48]; int tot, g = bk_global(ch, pg, &tot);
    if (g) snprintf(lb, sizeof lb, tr("%d de %d"), g, tot);
    else snprintf(lb, sizeof lb, "%d %%", (int)(bk_frac(ch, pg) * 100 + 0.5f));
    int w = tw_n(lb, 11, -1);
    draw_text(d, (W - w) / 2, H - 16, lb, 11, T.dim, 0, 0, H);
}
/* pagina pintada (cache de 3) */
static const uint16_t *bk_page(int ch, int pg)
{
    struct bk_pi *s = 0; int key = bk_key();
    for (int i = 0; i < 3; i++) if (bk_pis[i].px && bk_pis[i].ch == ch && bk_pis[i].pg == pg && bk_pis[i].key == key) { s = &bk_pis[i]; break; }
    if (!s) {
        s = &bk_pis[0];
        for (int i = 1; i < 3; i++) if (bk_pis[i].use < s->use) s = &bk_pis[i];
        if (!s->px) s->px = malloc(HM_FRAME_BYTES);
        if (!s->px) return img_sheet;
        bk_render_page(s->px, ch, pg); s->ch = ch; s->pg = pg; s->key = key;
    }
    s->use = ++bk_tick;
    return s->px;
}
static int bk_have(int ch, int pg) { int key = bk_key(); for (int i = 0; i < 3; i++) if (bk_pis[i].px && bk_pis[i].ch == ch && bk_pis[i].pg == pg && bk_pis[i].key == key) return 1; return 0; }
static void bk_pis_free(void) { for (int i = 0; i < 3; i++) { free(bk_pis[i].px); memset(&bk_pis[i], 0, sizeof bk_pis[i]); } }
static void bk_pis_touch(int ch, int pg) { for (int i = 0; i < 3; i++) if (bk_pis[i].px && bk_pis[i].ch == ch && bk_pis[i].pg == pg) bk_pis[i].use = ++bk_tick; }
/* the pages at both sides of the one that is read; looked for once (at the end of a chapter the next one has to be laid out) */
struct bk_nb { int has, c, q; };
static struct bk_nb bk_nbr(int dir)
{
    static struct { int ch, pg, gen, known[2]; struct bk_nb n[2]; } nc = { .gen = -1 };
    const int i = dir > 0; struct bk_nb *n = &nc.n[i];
    if (nc.ch != rd_ch || nc.pg != rd_pg || nc.gen != bk_gen) { memset(&nc, 0, sizeof nc); nc.ch = rd_ch; nc.pg = rd_pg; nc.gen = bk_gen; }
    if (!nc.known[i]) { n->has = bk_step(rd_ch, rd_pg, dir, &n->c, &n->q); nc.known[i] = 1; }
    return *n;
}
/* trabajo pendiente en reposo: pintar las vecinas. 1 si hizo algo */
static int bk_idle_work(void)
{
    bk_pis_touch(rd_ch, rd_pg);
    struct bk_nb a = bk_nbr(1), b = bk_nbr(-1);
    if (a.has && !bk_have(a.c, a.q)) { bk_page(a.c, a.q); bk_pis_touch(rd_ch, rd_pg); return 1; }
    if (b.has && !bk_have(b.c, b.q)) { bk_page(b.c, b.q); return 1; }
    return 0;
}

/* --------------------------------------------- hilo de paginacion */
struct bk_tmc { int ch; int *off; int first; };
static void bk_th_mark(void *c, int kind, const char *s, int off)
{
    struct bk_tmc *m = c;
    if (kind == 0) { for (int i = 0; i < RB.ntoc; i++) if (RB.toc[i].ch == m->ch && RB.toc[i].frag[0] && m->off[i] < 0 && !strcmp(RB.toc[i].frag, s)) m->off[i] = off; return; }
    if (!m->first) return;
    pthread_mutex_lock(&bk_mu);
    int ok = bk_nttoc < BK_MAX_TOC;
    if (ok && !(bk_nttoc & 63)) {
        struct bk_toc *n = realloc(bk_ttoc, (bk_nttoc + 64) * sizeof *n); if (n) bk_ttoc = n; else ok = 0;
        int *np = ok ? realloc(bk_ttpg, (bk_nttoc + 64) * sizeof *np) : 0; if (np) bk_ttpg = np; else ok = 0;
    }
    if (ok) {
        struct bk_toc *t = &bk_ttoc[bk_nttoc]; memset(t, 0, sizeof *t);
        snprintf(t->title, sizeof t->title, "%s", s); t->ch = m->ch; t->off = off; bk_ttpg[bk_nttoc] = -1; bk_nttoc++;
    }
    pthread_mutex_unlock(&bk_mu);
}
static struct bk_advc bk_thac;
static int bk_adv_th(void *c, int cp, int size) { (void)c; return bk_adv_cached(&bk_thac, cp, size, bk_adv_calc); }
static void *bk_pag_thread(void *a)
{
    (void)a;
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 12);
    memset(&bk_thac, 0, sizeof bk_thac);          /* bk_latinq puede haber cambiado */
    struct bk_buf f = { 0 };
    int *toff = RB.ntoc ? malloc(RB.ntoc * sizeof *toff) : 0;
    while (!bk_pstop) {
        int g = bk_gen; struct bk_lp P = bk_LP;
        if (bk_pdone == g) { msleep(40); continue; }
        int first = !bk_ttoc_done && RB.fmt == BK_TXT;
        for (int i = 0; i < RB.nch; i++) __atomic_store_n(&bk_np[i], -1, __ATOMIC_RELEASE);
        int ok = 1;
        for (int ch = 0; ch < RB.nch && ok; ch++) {
            while (bk_anim && !bk_pstop && g == bk_gen) msleep(4);
            if (bk_pstop || g != bk_gen) { ok = 0; break; }
            struct bk_tmc m = { ch, toff, first };
            if (toff) for (int i = 0; i < RB.ntoc; i++) toff[i] = RB.toc[i].ch == ch && !RB.toc[i].frag[0] ? 0 : -1;
            int nt0 = bk_nttoc;
            bk_flow(&RB, ch, &f, bk_th_mark, &m);
            int *pg = 0, np = f.n ? bk_paginate(&P, f.b, f.n, bk_adv_th, 0, &pg) : 0;
            for (int i = 0; i < RB.ntoc && toff; i++) if (RB.toc[i].ch == ch && toff[i] >= 0) __atomic_store_n(&bk_tpg[i], bk_page_of(pg, np, toff[i]), __ATOMIC_RELEASE);
            pthread_mutex_lock(&bk_mu);
            if (first) for (int i = nt0; i < bk_nttoc; i++) bk_ttpg[i] = np ? bk_page_of(pg, np, bk_ttoc[i].off) : 0;
            else if (RB.fmt == BK_TXT) for (int i = 0; i < bk_nttoc; i++) if (bk_ttoc[i].ch == ch) bk_ttpg[i] = np ? bk_page_of(pg, np, bk_ttoc[i].off) : 0;
            pthread_mutex_unlock(&bk_mu);
            free(pg);
            __atomic_store_n(&bk_np[ch], np, __ATOMIC_RELEASE);
            if (f.cap > (256 << 10)) bb_free(&f);
        }
        if (ok) { if (first) bk_ttoc_done = 1; bk_pdone = g; }
    }
    bb_free(&f); free(toff);
    return 0;
}

/* --------------------------------------------- abrir / cerrar el libro */
static void bk_save(int final)
{
    if (!rb_ok || !rb_li) return;
    struct bk_fc *f = bk_get(rd_ch);
    struct bk_pos p; p.ch = rd_ch; p.off = f && rd_pg < f->np ? f->pg[rd_pg] : 0;
    p.opened = (double)time(0); p.pct = bk_frac(rd_ch, rd_pg);
    int c, q; p.done = !bk_step(rd_ch, rd_pg, 1, &c, &q);
    if (p.done) p.pct = 1;
    bk_pos_save(rb_li->h, &p);
    pthread_mutex_lock(&bk_mu); rb_li->opened = p.opened; rb_li->pct = p.pct; rb_li->done = p.done; pthread_mutex_unlock(&bk_mu);
    rd_saved_t = now_ms(); rd_turns = 0; (void)final;
}
static void bk_close_book(void)
{
    if (!rb_ok) return;
    bk_pstop = 1; if (bk_pth_on) pthread_join(bk_pth, 0); bk_pth_on = 0;
    bk_fc_free(); bk_pis_free();
    free(bk_np); bk_np = 0; free(bk_tpg); bk_tpg = 0; free(bk_toc_off); bk_toc_off = 0;
    free(bk_ttoc); bk_ttoc = 0; free(bk_ttpg); bk_ttpg = 0; bk_nttoc = 0; bk_ttoc_done = 0;
    bk_close(&RB); rb_ok = 0; rb_li = 0;
}
static int bk_open_book(struct bk_li *li)
{
    bk_close_book();
    bk_meta_join();                                /* el hilo de portadas no compite al abrir */
    if (bk_open(&RB, li->path, 0)) { RB.fd = -1; return 0; }
    rb_ok = 1; rb_li = li;
    bk_np = malloc(RB.nch * sizeof *bk_np);
    bk_tpg = malloc((RB.ntoc ? RB.ntoc : 1) * sizeof *bk_tpg);
    bk_toc_off = malloc((RB.ntoc ? RB.ntoc : 1) * sizeof *bk_toc_off);
    if (!bk_np || !bk_tpg || !bk_toc_off) { bk_close_book(); return 0; }
    for (int i = 0; i < RB.nch; i++) bk_np[i] = -1;
    for (int i = 0; i < RB.ntoc; i++) { bk_tpg[i] = -1; bk_toc_off[i] = -1; }
    for (int i = 0; i < 3; i++) bk_fcs[i].ch = -1;
    bk_lp_set(); bk_gen++;
    struct bk_pos p; bk_pos_load(li->h, &p);
    if (p.ch < 0 || p.ch >= RB.nch) { p.ch = 0; p.off = 0; }
    rd_ch = p.ch; rd_pg = 0;
    struct bk_fc *f = bk_get(rd_ch);
    if (f && f->np) rd_pg = bk_page_of(f->pg, f->np, p.off);
    else { int c, q; if (bk_step(rd_ch, 0, 1, &c, &q)) { rd_ch = c; rd_pg = q; } }
    { int c, q; f = bk_get(rd_ch); if ((!f || !f->np) && !bk_step(rd_ch, 0, 1, &c, &q)) { bk_close_book(); return 0; } }
    {   /* libro latino o CJK (comillas proporcionales o de ancho completo, ver books_draw.inc.c) */
        f = bk_get(rd_ch); int cj = 0, n = 0;
        for (int i = 0; f && i < f->f.n && n < 3000; ) { int l, c = bk_u8dec((unsigned char *)f->f.b + i, (unsigned char *)f->f.b + f->f.n, &l); i += l; if (c > 0x40) { n++; if (bk_is_cjk(c)) cj++; } }
        int lq = cj * 5 < n;
        if (lq != bk_latinq) {
            int off = f && rd_pg < f->np ? f->pg[rd_pg] : 0;
            bk_latinq = lq; memset(&bk_uiac, 0, sizeof bk_uiac); bk_gen++;
            f = bk_get(rd_ch); rd_pg = f && f->np ? bk_page_of(f->pg, f->np, off) : 0;
        }
    }
    { int gi; font_glyph(0x10FFFD, &gi); }        /* fuentes de reserva mapeadas antes del hilo */
    bk_pstop = 0; bk_pdone = -1; bk_anim = 0;
    bk_pth_on = !pthread_create(&bk_pth, 0, bk_pag_thread, 0);
    rd_turns = 0; rd_saved_t = now_ms();
    bk_save(0);
    return 1;
}

/* --------------------------------------------- composicion de fotogramas */
static int rd_chrome;                        /* los controles: 1, se ven (o van a verse) */
static double rd_ct; static float rd_c0; static int rd_cdrawn;       /* when that changed, how visible they were then (0..1) and in the last frame (of 32) */
static int bk_chrome_k(void) { double u = (now_ms() - rd_ct) / 180; return u >= 1 ? 32 * rd_chrome : (int)(32 * (rd_c0 + (rd_chrome - rd_c0) * (float)ease_out(u)) + .5f); }
static void bk_chrome_set(int on) { if (on != rd_chrome) { rd_c0 = bk_chrome_k() / 32.f; rd_chrome = on; rd_ct = now_ms(); } }
static void bk_chrome_draw(uint16_t *d, int scrub_ch, int scrub_pg)
{
    struct bk_th T = bk_T();
    fr1_copy(d, 0, HM_SB_H);
    /* bandas del color de la pagina arriba y abajo (como Libros de iOS): los controles no se
     * montan sobre el texto ni sobre el pie "N de M" de la propia pagina */
    for (int y = HM_SB_H; y < 82; y++) for (int x = 0; x < W; x++) d[y * W + x] = T.bg;
    for (int y = 82; y < 90; y++) { int k = 32 - (y - 81) * 4; for (int x = 0; x < W; x++) d[y * W + x] = bk_mix(T.bg, d[y * W + x], k); }
    for (int y = H - 74; y < H; y++) for (int x = 0; x < W; x++) d[y * W + x] = T.bg;
    for (int y = H - 82; y < H - 74; y++) { int k = 32 - (H - 74 - y) * 4; for (int x = 0; x < W; x++) d[y * W + x] = bk_mix(T.bg, d[y * W + x], k); }
    bk_xbtn(d, 34, 56, T.chrome, T.fg);
    int tw = tw_n(RB.title, 13, -1); if (tw > 190) tw = 190;
    draw_text(d, (W - tw) / 2, 61, RB.title, 13, T.dim, 190, 0, H);
    /* barra de progreso y pagina */
    int x0 = 24, x1 = W - 92, ty = H - 40;
    float fr = bk_frac(scrub_ch, scrub_pg); int kx = x0 + (int)((x1 - x0) * fr);
    fill_rrect(d, x0, ty - 1, x1 - x0, 3, 1.5f, T.chrome, 255);
    fill_rrect(d, x0, ty - 1, kx - x0 + 1, 3, 1.5f, T.dim, 255);
    fill_circle(d, kx, ty + 0.5f, 7, T.card, 255); fill_circle(d, kx, ty + 0.5f, 7, T.dim, 60);
    fill_circle(d, kx, ty + 0.5f, 6, T.card, 255);
    char lb[64]; int tot, g = bk_global(scrub_ch, scrub_pg, &tot);
    if (g) snprintf(lb, sizeof lb, tr("%d de %d"), g, tot); else snprintf(lb, sizeof lb, "%d %%", (int)(fr * 100 + 0.5f));
    int w = tw_n(lb, 13, -1); draw_text(d, x0 + (x1 - x0 - w) / 2, ty - 16, lb, 13, T.dim, 0, 0, H);
    /* boton de menu */
    fill_rrect(d, W - 72, H - 58, 52, 36, 18, T.chrome, 255);
    for (int i = 0; i < 3; i++) fill_rrect(d, W - 56, H - 48 + i * 7, 20, 2, 1, T.fg, 255);
}
/* the controls over what fr0 has, k of 32 visible: they come and go while the page already moves with the finger */
static void bk_chrome_over(int k)
{
    const int a = 90 * W, b = (H - 82) * W, n = 82 * W;
    rd_cdrawn = k; if (k <= 0) return;
    if (k >= 32) { bk_chrome_draw(fr0, rd_ch, rd_pg); return; }
    memcpy(img_sheet, fr0, a * 2); memcpy(img_sheet + b, fr0 + b, n * 2);
    bk_chrome_draw(img_sheet, rd_ch, rd_pg); statusbar_tint(img_sheet);      /* (the bar already in the page's colour: half of the black one was a dark flash) */
    mix_row(fr0, fr0, img_sheet, a, k); mix_row(fr0 + b, fr0 + b, img_sheet + b, n, k);
}
/* desplazamiento: "a" se va (dir>0 a la izquierda) y "b" entra; b == 0: fondo (sin pagina) */
static void bk_slide_frame(const uint16_t *a, const uint16_t *b, int off, int dir)
{
    uint16_t bg = bk_T().bg;
    if (off < 0) off = 0; if (off > W) off = W;
    for (int y = 0; y < H; y++) {
        uint16_t *d = fr0 + y * W; const uint16_t *ar = a + y * W, *br = b ? b + y * W : 0;
        if (dir > 0) {
            memcpy(d, ar + off, (W - off) * 2);
            if (br) memcpy(d + W - off, br, off * 2); else for (int x = W - off; x < W; x++) d[x] = bg;
        } else {
            if (br) memcpy(d, br + W - off, off * 2); else for (int x = 0; x < off; x++) d[x] = bg;
            memcpy(d + off, ar, (W - off) * 2);
        }
    }
    /* sombra suave en el borde de la pagina que se va (profundidad, como en Books) */
    int ex = dir > 0 ? W - off : off;
    for (int s = 1; s <= 5; s++) {
        int x = dir > 0 ? ex - 1 + s : ex - s;
        if (x < 0 || x >= W || off == 0 || off == W) continue;
        for (int y = 0; y < H; y++) fr0[y * W + x] = dim565(fr0[y * W + x], 26 + s);
    }
}
/* The pages go sideways on a struct fling: pos is how far the page that is read is from its place (> 0: it has gone left and the
 * next one shows), 1:1 with the finger and with the rubber band before the first one and after the last. Let go, the page that the
 * speed asks for is at once the one that is read, seen where the finger left it, and a spring brings it to its place: it can be
 * caught again on the way, and the next page can be asked for without waiting. */
static struct fling bk_pf;
#define BK_PW 16.5f                          /* that spring, rad/s (0.38 s) */
static void bk_draw(void)                    /* the reader as it is now, in fr0 */
{
    int off = fl_px(&bk_pf), dir = off < 0 ? -1 : 1, c = rd_ch, q = rd_pg; struct bk_nb n = { 0, 0, 0 }; if (off) n = bk_nbr(dir);
    while (abs(off) >= W && n.has) { c = n.c; q = n.q; off -= dir * W; n.has = off && bk_step(c, q, dir, &n.c, &n.q); }     /* more than a page behind (asked for again before it arrived): the ones it goes by */
    const uint16_t *a = bk_page(c, q), *b = 0;
    if (off) {
        if (n.has) { b = bk_page(n.c, n.q); a = bk_page(c, q); }             /* (still in the cache: the last two asked for) */
        bk_slide_frame(a, b, abs(off), dir);
    } else memcpy(fr0, a, HM_FRAME_BYTES);
    bk_chrome_over(bk_chrome_k()); draw_toast(fr0);
}
static void bk_show(void) { bk_draw(); present(); }
static void bk_pends(void) { bk_pf.lo = bk_nbr(-1).has ? -W : 0; bk_pf.hi = bk_nbr(1).has ? W : 0; bk_pf.dim = W; }
/* the page at that side (0: this one) is the one that is read; v: px/ms, from the moment t on */
static void bk_pages_go(int dir, float v, double t)
{
    struct fling *f = &bk_pf; struct bk_nb n = { 0, 0, 0 }; if (dir) n = bk_nbr(dir);
    if (n.has) { rd_ch = n.c; rd_pg = n.q; rd_turns++; f->pos -= dir * W; }
    if (f->pos > 3 * W) f->pos = 3 * W; if (f->pos < -3 * W) f->pos = -3 * W;
    bk_pends(); f->held = 0; fl_spring_to(f, 0, BK_PW, v); f->t = t;
}
static int bk_pages_step(void)               /* 1: they move */
{
    struct fling *f = &bk_pf; float was = f->pos; int r = fl_step(f);
    if (r && f->mode == 2 && was * f->pos < 0) ls_zero(f);                   /* not past its place: a px of the page beyond would have to be laid out */
    return r;
}
/* the finger goes sideways, from gx on: the pages with it until it is up */
static void bk_pages_drag(int gx)
{
    struct fling *f = &bk_pf; struct pkt p; int idle = 0, got = 1; const float x0 = f->pos;       /* x0: caught on its way there */
    bk_pends(); if (x0 < f->lo && f->lo < 0) f->lo = x0; if (x0 > f->hi && f->hi > 0) f->hi = x0;
    f->held = 1; f->mode = 0; f->vel = 0; fl_rebase(f, gx);      /* (fl_press, but keeping the points since it came down: a flick is short) */
    while (cur_down) {
        if (got) { fl_drag(f, cur_x); idle = 0; }
        bk_show();
        int fade = rd_cdrawn != 32 * rd_chrome;
        if ((got = GRABBED(1, read_pkt(&p, fade ? 0 : 1000)))) while (cur_down && GRABBED(1, read_pkt(&p, 0))) {}
        else if (!fade && ++idle >= 4) break;                               /* 4 s without a word: its lift was lost */
    }
    fl_lift(f);
    float v = f->vel, x = f->pos;                                           /* every flick is a page, also over one that has not arrived yet */
    int dir = v > .25f ? x > 0 || (x0 < 0 && x > x0) : v < -.25f ? -(x < 0 || (x0 > 0 && x < x0)) : x > W * .4f ? 1 : x < -W * .4f ? -1 : 0;
    if (dir && !bk_nbr(dir).has) { dir = 0; v *= .35f; }                    /* past the end of the book: the band is slower than the finger */
    bk_pages_go(dir, v, f->t);
}
/* a tap at a side: the page there; at the ends of the book this one only gives */
static void bk_turn(int dir)
{
    struct fling *f = &bk_pf; float v = f->mode == 2 && f->end.v * dir > 0 ? f->end.v / 1000 : 0;    /* tapped again on its way: it does not brake */
    const double t = f->mode ? f->t : now_ms() - 10;                         /* (from the last frame, if they were moving: no hitch) */
    if (bk_nbr(dir).has) bk_pages_go(dir, v, t); else bk_pages_go(0, dir * 1.1f, t);
}
/* one step of an animation of the reader; 0 when it has arrived. A finger that comes down hurries it (*held: one was already there) */
static int bk_go(struct spr *s, double *last, float eps, int *held)
{
    int go = spr_tick(s, mo_dt(last), eps); struct pollfd pf = { ts, POLLIN, 0 };
    if (go && !*held && poll(&pf, 1, 0) > 0) { *held = 1; spr_kind(s, .16f, 1); }
    return go;
}

/* --------------------------------------------- menu y hoja de temas */
/* it grows out of its button and goes back into it; -1: nothing chosen */
#define BK_MW 214
#define BK_MR 46
static void bk_menu_card(int sel)            /* the card in its place, in img_sheet */
{
    struct bk_th T = bk_T(); const char *it[2] = { tr("Contenido"), tr("Temas y ajustes") };
    const int mx = W - 16 - BK_MW, my = H - 84 - 2 * BK_MR;                   /* por encima de la barra y de "N de M" */
    for (int i = 0; i < 2; i++) {
        int ry = my + i * BK_MR; uint16_t bg = i == sel ? bk_mix(T.dim, T.card, 8) : T.card;
        bk_fill(img_sheet, mx, ry, BK_MW, BK_MR, bg);
        if (i) for (int xx = mx + 14; xx < mx + BK_MW; xx++) img_sheet[ry * W + xx] = bk_mix(T.dim, T.card, 10);
        draw_text(img_sheet, mx + 16, ry + 29, it[i], 16, T.fg, BK_MW - 60, 0, H);
        int ix = mx + BK_MW - 34, iy = ry + 15;
        if (!i) for (int k = 0; k < 3; k++) { fill_circle(img_sheet, ix + 2, iy + 3 + k * 7, 1.6f, T.fg, 255); fill_rrect(img_sheet, ix + 7, iy + 2 + k * 7, 14, 2, 1, T.fg, 255); }
        else { bk_text(img_sheet, ix - 2, iy + 16, "A", 13, T.fg, 0, 0); bk_text(img_sheet, ix + 8, iy + 16, "A", 19, T.fg, 0, 0); }
    }
}
static void bk_menu_frame(const uint16_t *base, float k)
{
    const int mh = 2 * BK_MR; float s = .24f + .76f * k, ax = W - 46, ay = H - 62, w = BK_MW * s, h = mh * s;       /* (ax, ay): over the button */
    float cx = ax + (W - 16 - BK_MW / 2.f - ax) * s, cy = ay + (H - 84 - mh / 2.f - ay) * s, a = k * 2.2f; if (a > 1) a = 1; if (a < 0) a = 0;
    int x = (int)(cx - w / 2 + .5f), y = (int)(cy - h / 2 + .5f), iw = (int)(w + .5f), ih = (int)(h + .5f);
    memcpy(fr0, base, HM_FRAME_BYTES);
    /* soft shadow and a thin outline (in the Original theme the card is white over white), once the card is there: many faint layers
     * one over another round down to a green tint */
    glass_shadow(fr0, x, y, iw, ih, 13 * s, 14, (int)(6 * a), 0, H);
    if (a > .4f) fill_rrect(fr0, x - 1, y - 1, iw + 2, ih + 2, 13 * s + 1, bk_T().dim, (int)(84 * (a - .4f)));
    layer_blit(fr0, img_sheet, W - 16 - BK_MW, H - 84 - mh, BK_MW, mh, 13, cx, cy, s, s, (int)(255 * a), 0, 0, H);
}
static int bk_menu(void)
{
    uint16_t *base = img_base; const int mx = W - 16 - BK_MW, my = H - 84 - 2 * BK_MR;
    memcpy(base, fr0, HM_FRAME_BYTES); bk_menu_card(-1);
    struct spr s = spr_make(0, 1, .34f, .78f); double last = now_ms() - 16; struct pkt p; int go = 1, sel = -1, was = -1, held = cur_down, down = cur_down, own = 0;
    bk_anim = 1;
    for (;;) {                               /* it opens at the touch: that finger can go on to a row and choose it, or leave the menu open. own: a later one */
        if (go || sel != was) {
            if (go) go = bk_go(&s, &last, .004f, &held);
            if (sel != was) bk_menu_card(was = sel);
            bk_menu_frame(base, s.x); present();
        }
        if (!read_pkt(&p, go ? 0 : 400)) continue;
        while (cur_down == down && read_pkt(&p, 0)) {}
        if (cur_down && !down && cur_y >= YB(456)) {                         /* up from the bar: home, with the menu and all */
            const int hx = cur_x, hy = cur_y;
            if (bar_up(hy) <= 0) { sel = -1; break; }
            if (home_page(hx, hy)) { bk_anim = 0; return -1; }
            down = cur_down; own = 0; continue;
        }
        const int on = cur_x >= mx && cur_x < mx + BK_MW && cur_y >= my && cur_y < my + 2 * BK_MR ? (cur_y - my) / BK_MR : -1;
        if (cur_down && !down) own = 1;
        if (!cur_down && down && !touch_cut && (on >= 0 || own)) { sel = on; break; }
        sel = cur_down ? on : -1; down = cur_down;
    }
    s = spr_make(1, 0, .2f, 1); last = now_ms() - 16; held = 1;
    do { go = bk_go(&s, &last, .02f, &held); bk_menu_frame(base, s.x); present(); } while (go);
    memcpy(fr0, base, HM_FRAME_BYTES); bk_anim = 0;
    return sel;
}
static void bk_relayout(void)
{
    /* conservar la posicion (desplazamiento del inicio de la pagina) con el nuevo tamano */
    struct bk_fc *f = bk_get(rd_ch); int off = f && rd_pg < f->np ? f->pg[rd_pg] : 0;
    bk_lp_set(); bk_gen++;
    f = bk_get(rd_ch);
    rd_pg = f && f->np ? bk_page_of(f->pg, f->np, off) : 0;
    bk_conf_save();
}
static void bk_sheet_draw(uint16_t *d, int top)
{
    struct bk_th T = bk_T();
    memcpy(d, bk_page(rd_ch, rd_pg), HM_FRAME_BYTES);
    if (d == fr0) bk_chrome_over(bk_chrome_k());
    if (top >= H) return;
    for (int s = 1; s <= 8 && top - s >= 0; s++) for (int x = 0; x < W; x++) d[(top - s) * W + x] = dim565(d[(top - s) * W + x], 24 + s);
    fill_rrect(d, 0, top, W, H - top + 20, 14, T.sheet, 255);
    draw_text(d, 20, top + 36, tr("Temas y ajustes"), 18, T.fg, W - 80, 0, H);
    bk_xbtn(d, W - 34, top + 30, T.chrome, T.fg);
    /* tamano: A pequena | A grande */
    int y = top + 58;
    fill_rrect(d, 20, y, W - 40, 46, 11, T.card, 255);
    for (int yy = y + 10; yy < y + 36 && yy < H; yy++) d[yy * W + W / 2] = bk_mix(T.dim, T.card, 12);      /* (the sheet comes from below the screen) */
    uint16_t c0 = bk_size_i > 0 ? T.fg : bk_mix(T.dim, T.card, 16), c1 = bk_size_i < BK_NSIZES - 1 ? T.fg : bk_mix(T.dim, T.card, 16);
    bk_text(d, W / 4 - 5, y + 30, "A", 15, c0, 0, 0);
    bk_text(d, 3 * W / 4 - 9, y + 33, "A", 24, c1, 0, 0);
    /* temas */
    static const char *const names[3] = { "Original", "Sepia", "Noche" };
    int tw = 86, gap = (W - 40 - 3 * tw) / 2, ty = top + 120;
    int save = bk_theme;
    for (int i = 0; i < 3; i++) {
        bk_theme = i; struct bk_th U = bk_T(); bk_theme = save;
        int x = 20 + i * (tw + gap);
        if (i == bk_theme) fill_rrect(d, x - 3, ty - 3, tw + 6, 64 + 6, 14, T.accent, 255);
        fill_rrect(d, x, ty, tw, 64, 12, U.bg, 255);
        if (i == 0 && bk_theme != 0) { fill_rrect(d, x, ty, tw, 64, 12, rgb(200, 200, 206), 255); fill_rrect(d, x + 1, ty + 1, tw - 2, 62, 11, U.bg, 255); }
        int w = bk_text_w("Aa", 22);
        bk_text(d, x + (tw - w) / 2, ty + 41, "Aa", 22, U.fg, 0, 0);
        const char *nm = tr(names[i]); int nw = tw_n(nm, 12, -1);
        draw_text(d, x + (tw - nw) / 2, ty + 84, nm, 12, i == bk_theme ? T.accent : T.dim, 0, 0, H);
    }
}
/* the sheet is on a struct fling: pos 0 in its place, -sh out of sight. It goes down with the finger and gives a little upwards */
static void bk_sheet(void)
{
    const int sh = 236; struct pkt p; struct fling g = { .pos = -sh, .lo = -sh - 30, .dim = sh }; int dirty = 0, old = cur_down, out = 0;
    fl_spring_to(&g, 0, 16, 0); g.t -= 16; bk_chrome_set(0);                  /* the controls go while it comes, and the other way round */
    for (;;) {
        int mv = fl_step(&g); if (out && g.pos <= -sh) { fl_stop(&g); mv = 0; }                  /* gone: it is not waited for out of sight */
        mv |= rd_cdrawn != 32 * rd_chrome; bk_anim = mv;
        if (mv || dirty) { bk_sheet_draw(fr0, H - sh - fl_px(&g)); present(); dirty = 0; }
        if (out && !mv) break;
        if (!read_pkt(&p, mv ? 0 : 400)) continue;
        if (!p.down || old) { old = p.down; continue; }
        const int x = p.x, y = p.y, top = H - sh - fl_px(&g), caught = fl_moving(&g); int drag = 0, idle = 0; float v = 0;
        if (y >= YB(456)) { if (bar_up(y) > 0 && home_page(x, y)) break; dirty = 1; old = cur_down; continue; }      /* up from the bar: home, with the sheet and all */
        fl_press(&g, y); bk_anim = 1;
        while (cur_down && idle < 4) {
            if (!drag && y >= top && abs(cur_y - y) > (caught ? 2 : 8)) { drag = 1; fl_rebase(&g, cur_y > y ? y + 8 : y - 8); }
            if (drag && !idle) { fl_drag(&g, cur_y); bk_sheet_draw(fr0, H - sh - fl_px(&g)); present(); }
            if (GRABBED(drag, read_pkt(&p, 1000))) { while (cur_down && GRABBED(drag, read_pkt(&p, 0))) {} idle = 0; } else idle++;
        }
        fl_lift(&g);
        if (drag) { v = g.vel; out = v < -.4f || (v < .3f && g.pos < -sh * .4f); if (g.pos > 0) v *= .35f; }
        else if (touch_cut) {}
        else if (y < top || (y < top + 52 && x > W - 64)) out = 1;
        else if (y >= top + 58 && y < top + 104) {
            int ni = bk_size_i + (x < W / 2 ? -1 : 1);
            if (ni >= 0 && ni < BK_NSIZES) { bk_size_i = ni; bk_relayout(); }
        } else if (y >= top + 112 && y < top + 200) {
            int tw = 86, gap = (W - 40 - 3 * tw) / 2, i = (x - 20) / (tw + gap);
            if (i >= 0 && i < 3 && i != bk_theme) { bk_theme = i; bk_conf_save(); }
        }
        double t = g.t; fl_spring_to(&g, out ? -sh - 30 : 0, out ? 19 : 16, v); g.t = drag ? t : now_ms() - 10;
        if (out) bk_chrome_set(1);
        dirty = 1; old = cur_down;
    }
    bk_anim = 0;
}

/* --------------------------------------------- contenido (indice) */
struct bk_te { const char *title; int ch, off, depth, lpg; char buf[24]; };
static struct bk_te *bk_tl; static int bk_ntl;
static struct fling bk_tf;                   /* the list (motion.inc.c) */
static int bk_tcur, bk_tdown = -1;           /* the entry that is being read; the one under the finger */
#define BK_TROW 46
#define BK_THEAD 100
static char *bk_tpool;                       /* the titles of a TXT, copied: while it is being read its list grows and moves in memory */
static void bk_toc_free(void) { free(bk_tl); bk_tl = 0; bk_ntl = 0; free(bk_tpool); bk_tpool = 0; }
static void bk_toc_build(void)
{
    bk_toc_free();
    pthread_mutex_lock(&bk_mu);
    const int tz = sizeof bk_ttoc[0].title; int n = RB.fmt == BK_EPUB ? (RB.ntoc ? RB.ntoc : RB.nch) : bk_nttoc;
    if (RB.fmt == BK_TXT && n) { bk_tpool = malloc((size_t)n * tz); if (!bk_tpool) n = 0; for (int i = 0; i < n; i++) memcpy(bk_tpool + i * tz, bk_ttoc[i].title, tz); }
    bk_tl = calloc(n ? n : 1, sizeof *bk_tl);
    for (int i = 0; bk_tl && i < n; i++) {
        struct bk_te *e = &bk_tl[bk_ntl];
        if (RB.fmt == BK_EPUB && RB.ntoc) { e->title = RB.toc[i].title; e->ch = RB.toc[i].ch; e->off = RB.toc[i].frag[0] ? -1 : 0; e->depth = RB.toc[i].depth; e->lpg = __atomic_load_n(&bk_tpg[i], __ATOMIC_ACQUIRE); if (bk_toc_off[i] >= 0) e->off = bk_toc_off[i]; }
        else if (RB.fmt == BK_EPUB) { if (__atomic_load_n(&bk_np[i], __ATOMIC_ACQUIRE) == 0) continue; snprintf(e->buf, sizeof e->buf, tr("Sección %d"), bk_ntl + 1); e->title = e->buf; e->ch = i; e->off = 0; e->lpg = 0; }
        else { e->title = bk_tpool + i * tz; e->ch = bk_ttoc[i].ch; e->off = bk_ttoc[i].off; e->lpg = bk_ttpg ? bk_ttpg[i] : -1; }
        bk_ntl++;
    }
    pthread_mutex_unlock(&bk_mu);
}
/* entrada del indice en la que esta la pagina actual */
static int bk_toc_cur(void)
{
    struct bk_fc *f = bk_get(rd_ch); int off = f && rd_pg < f->np ? f->pg[rd_pg] : 0, best = -1;
    for (int i = 0; i < bk_ntl; i++) {
        int o = bk_tl[i].off < 0 ? 0 : bk_tl[i].off;
        if (bk_tl[i].ch < rd_ch || (bk_tl[i].ch == rd_ch && o <= off + 1)) best = i;
    }
    return best;
}
static void bk_toc_render(uint16_t *d, int pressed)
{
    struct bk_th T = bk_T(); const int pos = fl_px(&bk_tf);
    for (int i = 0; i < W * H; i++) d[i] = T.sheet;
    int tot = 0, g = bk_global(0, 0, &tot); (void)g;
    for (int i = 0; i < bk_ntl; i++) {
        int y = BK_THEAD + i * BK_TROW - pos;
        if (y + BK_TROW < BK_THEAD || y > H) continue;
        if (i == pressed) for (int yy = y; yy < y + BK_TROW; yy++) if (yy >= BK_THEAD && yy < H) for (int x = 0; x < W; x++) d[yy * W + x] = bk_mix(T.dim, T.sheet, 7);
        int x = 20 + bk_tl[i].depth * 16;
        char pn[16] = ""; int ptot;
        if (bk_tl[i].lpg >= 0 && bk_global(bk_tl[i].ch, bk_tl[i].lpg, &ptot)) snprintf(pn, sizeof pn, "%d", bk_global(bk_tl[i].ch, bk_tl[i].lpg, &ptot));
        int pw = pn[0] ? tw_n(pn, 13, -1) : 0;
        draw_text(d, x, y + 29, bk_tl[i].title, 15, i == bk_tcur ? T.accent : T.fg, W - x - 30 - pw, BK_THEAD, H);
        if (pn[0]) draw_text(d, W - 20 - pw, y + 29, pn, 13, T.dim, 0, BK_THEAD, H);
        int sy = y + BK_TROW - 1;
        if (sy >= BK_THEAD && sy < H) for (int xx = x; xx < W; xx++) d[sy * W + xx] = bk_mix(T.dim, T.sheet, 7);
    }
    if (!bk_ntl) {
        const char *m = RB.fmt == BK_TXT && !bk_ttoc_done ? tr("Calculando…") : tr("Sin capítulos");
        draw_text(d, (W - tw_n(m, 15, -1)) / 2, 240 - pos, m, 15, T.dim, 0, BK_THEAD, H);
    }
    for (int y = 0; y < BK_THEAD; y++) for (int x = 0; x < W; x++) d[y * W + x] = T.sheet;
    fr1_copy(d, 0, HM_SB_H);
    draw_text(d, 20, 62, RB.title, 18, T.fg, W - 80, 0, H);
    if (RB.author[0]) draw_text(d, 20, 84, RB.author, 13, T.dim, W - 80, 0, H);
    bk_xbtn(d, W - 34, 58, T.chrome, T.fg);
    for (int x = 0; x < W; x++) d[(BK_THEAD - 1) * W + x] = bk_mix(T.dim, T.sheet, 9);
}
/* The contents are a sheet over the page: it comes up, goes down, and its head can be pulled down with the finger. The page (with its
 * controls) is in img_base and the sheet in img_under; top: the sheet's first row, 0 open, H gone */
static void bk_toc_scene(void) { bk_draw(); memcpy(img_base, fr0, HM_FRAME_BYTES); statusbar_tint(img_base); bk_toc_render(img_under, -1); statusbar_tint(img_under); }
static void bk_toc_frame(int top)            /* (with its present) */
{
    if (top < 0) top = 0; if (top > H) top = H;
    compose_sheet(fr0, img_base, img_under, top, 22 + 10 * top / H);
    if (top > 0) for (int y = top; y < HM_SB_H; y++) {       /* the sheet goes under the status bar, whose icons stay where they are, each half in its own colour */
        const int c = 14 - (y - top), cut = c > 0 ? 14 - (int)(sqrtf((float)(196 - c * c)) + .5f) : 0;
        memcpy(fr0 + y * W + cut, img_under + y * W + cut, (W - 2 * cut) * 2);
    }
    win_present();
}
static void bk_toc_move(int from, int to, float v)       /* v: px/s */
{
    struct spr s = spr_make(from, to ? to + 40 : 0, to ? .36f : .42f, 1); double last = now_ms() - 16; int go, held = cur_down;     /* (going, it leaves the screen with speed: its edge does not creep along the bottom) */
    s.v = v; bk_anim = 1;
    do { go = bk_go(&s, &last, .7f, &held) && (!to || s.x < to); bk_toc_frame((int)(s.x + .5f)); } while (go);
    bk_anim = 0;
}
/* a finger on the head. 0: a tap; 1: the sheet went with it and came back; 2: it has gone */
static int bk_toc_pull(int sy)
{
    struct fling g = { .lo = -H, .dim = H }; struct pkt p; int drag = 0, idle = 0;
    fl_press(&g, sy);
    while (cur_down && idle < 4) {
        if (!drag && !touch_cut && cur_y - sy > 8) { drag = 1; bk_toc_scene(); fl_rebase(&g, sy + 8); }
        if (drag && !idle) { fl_drag(&g, cur_y); bk_toc_frame(-fl_px(&g)); }
        if (GRABBED(drag, read_pkt(&p, 1000))) { while (cur_down && GRABBED(drag, read_pkt(&p, 0))) {} idle = 0; } else idle++;
    }
    fl_lift(&g); if (!drag) return touch_cut != 0;
    float v = -g.vel; int top = g.pos < 0 ? -fl_px(&g) : 0, out = v > .5f || (v > -.2f && top > H * .3f);
    bk_toc_move(top, out ? H : 0, v * 1000);
    return out ? 2 : 1;
}
static struct fling *bk_tends(void) { return ls_ends(&bk_tf, 0, bk_ntl * BK_TROW + 16 - (H - BK_THEAD), H - BK_THEAD); }     /* (16: the home bar) */
static void bk_toc_lit(void *u, int lit) { (void)u; bk_toc_render(fr0, lit ? bk_tdown : -1); sb_draw(fr0, bk_tends(), BK_THEAD, H, bk_theme == 2 ? 0xFFFF : 0); }
/* 1 si salto a otro sitio; -1: salir de la app (gesto de inicio) */
static int bk_toc(void)
{
    const int self = app_by_id(BK_APPID); struct pkt p; int jumped = 0, gone = 0, dirty = 0;
    bk_toc_build(); bk_tcur = bk_toc_cur(); int seen = bk_ttoc_done * 2 + (bk_pdone == bk_gen);
    ls_zero(&bk_tf); bk_tends()->pos = bk_tcur > 3 ? (bk_tcur - 3) * BK_TROW : 0; ls_rest(&bk_tf);
    bk_toc_scene(); bk_toc_move(H, 0, 0); sb_flash(&bk_tf);
    for (int old = cur_down;;) {
        int now = bk_ttoc_done * 2 + (bk_pdone == bk_gen);
        if (now != seen) { seen = now; bk_toc_build(); bk_tcur = bk_toc_cur(); dirty = 1; }       /* the thread has found the chapters, or counted the pages */
        struct fling *f = bk_tends(); int roll = fl_step(f);
        if (roll || dirty || (sb_active(f) && !sb_fade(fr0, f))) { bk_toc_lit(0, 0); present(); dirty = 0; }
        if (!read_pkt(&p, roll ? 0 : sb_wait(f, 400))) continue;
        if (!p.down || old) { old = p.down; continue; }
        const int sx = p.x, sy = p.y, at = sy - BK_THEAD + fl_px(f), row = sy >= BK_THEAD && at >= 0 && at / BK_TROW < bk_ntl ? at / BK_TROW : -1;
        dirty = 1;
        if (sy >= 48 && sy < BK_THEAD && !back_zone(sx, sy) && sx <= W - 70) {      /* its head: the sheet goes with the finger; a tap, to the top */
            int r = bk_toc_pull(sy); if (r == 2) { gone = 1; break; }
            if (!r && f->pos > f->lo) fl_to(f, f->lo);
            old = cur_down; continue;
        }
        bk_tdown = row;
        struct ltouch lt = { .f = f, .draw = bk_toc_lit, .top = BK_THEAD, .self = self, .back = 1, .press = row >= 0 };
        int r = ls_touch(&lt, sx, sy); old = cur_down;
        if (r == LT_HOME) return -1;
        if (r == LT_BACK || (r == LT_TAP && sy < BK_THEAD && sx > W - 70)) break;
        if (r == LT_TAP && sy < BK_THEAD && f->pos > f->lo) fl_to(f, f->lo);
        if (r != LT_TAP || row < 0) continue;
        /* saltar */
        struct bk_te *e = &bk_tl[row];
        struct bk_fc *c = bk_get(e->ch);
        int off = e->off;
        if (off < 0) { for (int i = 0; i < RB.ntoc; i++) if (RB.toc[i].title == e->title) off = bk_toc_off[i]; }
        if (off < 0) off = 0;
        if (c && c->np) { rd_ch = e->ch; rd_pg = bk_page_of(c->pg, c->np, off); }
        else { int k, q; if (bk_step(e->ch, 0, 1, &k, &q)) { rd_ch = k; rd_pg = q; } }
        bk_tcur = bk_toc_cur(); jumped = 1; rd_chrome = 0;
        break;
    }
    fl_stop(&bk_tf);
    if (!gone) { bk_toc_scene(); bk_toc_move(0, H, bk_end.t > 0 && now_ms() - bk_end.t < 400 ? 600 : 0); }
    bk_end.t = 0;
    if (jumped) bk_save(0);
    return jumped;
}

/* --------------------------------------------- lector: bucle */
/* rectangulo de la portada de la entrada i en la biblioteca */
static void bk_cover_rect(struct bk_li *li, int *x, int *y)
{
    int i = (int)(li - bl); bk_cell_xy(i, x, y);
}
/* the open book as a window (window.inc.c) over the library lib, k of 32 clear; its cover is on it, a5 of 32, near its place there.
 * bars, of 32: how much of the title and the tab bar is still over it */
static void bk_window(const uint16_t *lib, int k, const uint16_t *page, const uint16_t *cover, float x, float y, float w, float h, float r, int a5, int bars)
{
    struct wback b = { lib, 0, k }; const int a = BK_LIST_Y * W, z = AB_TABY * W;
    back_draw(fr0, &b, x, y, w, h, r);
    if (bars > 0) { memcpy(img_sheet, fr0, a * 2); memcpy(img_sheet + z, fr0 + z, (size_t)(W * H - z) * 2); }
    win_page(fr0, page, x, y, w, h, r, 255);
    if (cover && a5 > 0) { layer_pitch = BK_CW; layer_blit(fr0, cover, 0, 0, BK_CW, BK_CHT, r * BK_CW / w, x + w / 2, y + h / 2, w / BK_CW, h / BK_CHT, a5 > 31 ? 255 : a5 * 8, 0, 0, H); layer_pitch = W; }
    if (bars > 0) { mix_row(fr0, fr0, img_sheet, a, bars); mix_row(fr0 + z, fr0 + z, img_sheet + z, W * H - z, bars); }
    win_show();
}
/* zoom portada <-> pagina; open=1 abre. lib = biblioteca de fondo (pantalla completa) */
static void bk_zoom(const uint16_t *lib, const uint16_t *page, const uint16_t *cover, int cx, int cy, int cw, int ch, int open)
{
    struct spr s = spr_make(!open, open, open ? .42f : .36f, 1); double last = now_ms() - 16; int go, held = cur_down;
    const int under = !bk_host_render && (cy < BK_LIST_Y || cy + ch > AB_TABY);                  /* the cover is half under a bar: it comes out from there */
    bk_anim = 1; win_bars(lib, page);
    do {
        go = bk_go(&s, &last, .002f, &held);
        float e = s.x < 0 ? 0 : s.x > 1 ? 1 : s.x, c = (1 - e) * 12; if (c > 1) c = 1;             /* round while it flies, square when it fills the screen */
        bk_window(lib, 32 - (int)(10 * e + .5f), page, cover, cx * (1 - e), cy * (1 - e), cw + (W - cw) * e, ch + (H - ch) * e, (4 + 48 * e * (1 - e)) * c, (int)(32 * (1 - e * 1.8f)), under ? (int)(32 * (1 - e * 4)) : 0);
    } while (go);
    bk_anim = 0;
}
/* escena a la que vuelve el lector al cerrarse: la pinta en d y da el rectangulo de la portada */
static void bk_back_scene(uint16_t *d, int *cx, int *cy, int *cw, int *ch)
{
    if (bk_host_render) { bk_host_render(d); *cx = bk_host_x; *cy = bk_host_y; *cw = bk_host_w; *ch = bk_host_h; return; }
    ls_zero(&bk_lf);
    bk_lib_render(d, -1); bk_cover_rect(rb_li, cx, cy); *cw = BK_CW; *ch = BK_CHT;
}
/* Pulled down, the page gets smaller under the finger with the library behind it. Let go far or fast enough the book closes onto its
 * cover (1, and the scene to go back to is on screen); else it comes back (0). */
static int bk_pull(int sx, int sy)
{
    struct pkt p; struct fling g = { .lo = -H, .dim = H }; float pr = 0, dx = 0; int cx, cy, cw, ch, idle = 0;
    memcpy(img_app, fr0, HM_FRAME_BYTES); const uint16_t *pg = img_app;     /* (as it is on screen, with the controls if they were there) */
    bk_anim = 1; bk_save(0);
    const uint64_t h = rb_li->h;            /* (sorting moves the entries) */
    pthread_mutex_lock(&bk_mu); qsort(bl, bln, sizeof *bl, bk_lcmp); pthread_mutex_unlock(&bk_mu);
    for (int i = 0; i < bln; i++) if (bl[i].h == h) { rb_li = &bl[i]; break; }
    bk_back_scene(img_base, &cx, &cy, &cw, &ch); win_bars(img_base, pg);
    fl_press(&g, sy);
    #define PULL_FRAME() do { float z_ = 1 - .35f * pr; bk_window(img_base, 22 + (int)(10 * pr), pg, 0, (W - W * z_) / 2 + dx, pr * 160, W * z_, H * z_, pr > .004f ? 6 + 14 * pr : 0, 0, 0); } while (0)
    while (cur_down && idle < 4) {
        if (!idle) { fl_drag(&g, cur_y); pr = g.pos < 0 ? -g.pos / 420 : 0; if (pr > 1) pr = 1; dx = (cur_x - sx) / 3.f; PULL_FRAME(); }
        if (GRABBED(1, read_pkt(&p, 1000))) { while (cur_down && GRABBED(1, read_pkt(&p, 0))) {} idle = 0; } else idle++;
    }
    fl_lift(&g);
    float v = -g.vel, z = 1 - .35f * pr; double last = now_ms() - 16; int m, held = 0, close = pr > .22f || v > .5f;
    if (!close) {
        float p0 = pr > .001f ? pr : 1, dx0 = dx; struct spr s = spr_make(pr, 0, .36f, 1); s.v = v * 1000 / 420;
        do { m = bk_go(&s, &last, .0015f, &held); pr = s.x < 0 ? 0 : s.x > 1 ? 1 : s.x; dx = dx0 * pr / p0; PULL_FRAME(); } while (m);
    } else {                                 /* from where it was let go, with that speed, to the cover */
        const uint16_t *cv = bk_cover(rb_li); const float w0 = W * z; int hx = 0, hw = 0;
        struct spr x = spr_make(W / 2.f + dx, cx + cw / 2.f, .38f, .88f), y = spr_make(pr * 160 + H * z / 2, cy + ch / 2.f, .38f, .88f), w = spr_make(w0, cw, .38f, 1);
        y.v = v * 1000 * (160 - .175f * H) / 420; w.v = -v * 1000 * .35f * W / 420;
        do {
            double l2 = last, l3 = last; m = bk_go(&y, &last, .5f, &held); m |= bk_go(&x, &l2, .5f, &hx); m |= bk_go(&w, &l3, .5f, &hw);
            float e = w0 > cw ? (w0 - w.x) / (w0 - cw) : 1; if (e < 0) e = 0; if (e > 1) e = 1;
            float hh = w.x * ((1 - e) * H / W + e * ch / cw);
            bk_window(img_base, 22 + (int)(10 * (pr + (1 - pr) * e) + .5f), pg, cv, x.x - w.x / 2, y.x - hh / 2, w.x, hh, (6 + 14 * pr) * (1 - e) + 4 * e, (int)(32 * e + .5f), 0);
        } while (m);
    }
    #undef PULL_FRAME
    bk_anim = 0;
    return close;
}
/* bucle del lector; 0 = volver a la biblioteca, 1 = salir de la app (el inicio ya se mostro), 2 = ya se cerro sobre su portada */
static int bk_reader(void)
{
    struct pkt p; struct fling *f = &bk_pf; const int self = app_by_id(BK_APPID); int dirty = 1, old = cur_down, key = bk_key();
    rd_chrome = 0; rd_ct = 0; ls_zero(f);
    for (;;) {
        int mv = bk_pages_step() | (rd_cdrawn != 32 * rd_chrome);
        bk_anim = mv;                        /* (the thread that counts the pages rests meanwhile) */
        if (mv || dirty) { bk_show(); dirty = 0; key = bk_key(); }
        if (!read_pkt(&p, 0)) {
            if (mv || bk_idle_work()) continue;
            if (bk_key() != key) { dirty = 1; continue; }                    /* all the pages are counted: "N de M" */
            if (rd_turns >= 10 || (rd_turns && now_ms() - rd_saved_t > 60000)) bk_save(0);
            if (!read_pkt(&p, 400)) continue;
        }
        if (!p.down || old) { old = p.down; continue; }
        const int sx = p.x, sy = p.y; dirty = 1;
        /* desde abajo: inicio */
        if (sy >= YB(456)) {
            int up = 0; double tw = now_ms();
            while (cur_down && !up && now_ms() - tw < 400) { read_pkt(&p, 20); up = sy - cur_y > 12; }
            if (up) { bk_save(1); ls_zero(f); bk_draw(); if (own_home_gesture(sx, sy, self)) return 1; }
            old = cur_down; continue;
        }
        if (rd_chrome) {
            if (sy >= 30 && sy < 86 && sx < 72) { drain_until_up(); if (touch_cut) { old = 0; continue; } return 0; }
            if (sy >= H - 64 && sx >= W - 80) {
                ls_zero(f); bk_draw();
                int m = bk_menu(); bk_save(0);
                if (m == 0) { if (bk_toc() < 0) return 1; } else if (m == 1) bk_sheet();
                old = cur_down; continue;
            }
            if (sy >= H - 66 && sx < W - 80) {    /* barra de progreso */
                int x0 = 24, x1 = W - 92, tch = rd_ch, tpg = rd_pg, idle = 0;
                bk_anim = 1; ls_zero(f);
                for (;;) {
                    float fr = (float)(cur_x - x0) / (x1 - x0); if (fr < 0) fr = 0; if (fr > 1) fr = 1;
                    int tot, g = bk_global(0, 0, &tot);
                    if (g && tot) {   /* pagina global -> capitulo y pagina */
                        int target = (int)(fr * (tot - 1) + 0.5f), acc = 0;
                        for (int c = 0; c < RB.nch; c++) { int n = bk_np[c]; if (target < acc + n) { tch = c; tpg = target - acc; break; } acc += n; }
                    } else {
                        long long pos = (long long)(fr * RB.total); tch = 0;
                        for (int c = 0; c < RB.nch; c++) if (RB.ch[c].r0 <= pos) tch = c;
                        struct bk_fc *c = bk_get(tch); tpg = 0;
                        if (c && c->np) { double in = (double)(pos - RB.ch[tch].r0) / (RB.ch[tch].r1 - RB.ch[tch].r0); tpg = (int)(in * (c->np - 1) + 0.5); if (tpg >= c->np) tpg = c->np - 1; }
                    }
                    if (!cur_down || idle > 3) break;                        /* (after the sum: the finger's last points can come with its lift) */
                    memcpy(fr0, bk_page(rd_ch, rd_pg), HM_FRAME_BYTES); bk_chrome_draw(fr0, tch, tpg); present();
                    if (read_pkt(&p, 1000)) { while (cur_down && read_pkt(&p, 0)) {} idle = 0; } else idle++;
                }
                if (touch_cut) { TOUCH_GONE(); old = cur_down; continue; }
                struct bk_fc *c = bk_get(tch);
                if (c && c->np && (tch != rd_ch || tpg != rd_pg)) { rd_ch = tch; rd_pg = tpg < c->np ? tpg : c->np - 1; bk_save(0); }
                else { int k, q; if ((!c || !c->np) && bk_step(tch, 0, 1, &k, &q)) { rd_ch = k; rd_pg = q; } }
                old = cur_down; continue;
            }
        }
        /* pagina: arrastrar, tirar hacia abajo o tocar */
        const int caught = fl_moving(f), gate = caught ? 2 : 8; int go = 0;
        f->hn = 0; fl_note(f, sx);
        while (cur_down && !go) {
            const int dx = cur_x - sx, dy = cur_y - sy;
            if (abs(dx) > gate && abs(dx) >= abs(dy)) { go = 1; break; }
            if (abs(dy) > 10) { go = dy > 0 && !caught ? 2 : 3; break; }
            mv = bk_pages_step() | (rd_cdrawn != 32 * rd_chrome); if (mv) bk_show();      /* what was moving goes on under a finger that rests */
            if (read_pkt(&p, mv ? 0 : 3000)) fl_note(f, cur_x); else if (!mv) break;
        }
        if (touch_cut) { TOUCH_GONE(); old = cur_down; continue; }
        if (go == 1) { bk_chrome_set(0); bk_pages_drag(cur_x > sx ? sx + gate : sx - gate); }
        else if (go == 2) { ls_zero(f); bk_draw(); if (bk_pull(sx, sy + 10)) return 2; }
        else if (go || cur_down) {}                                         /* (up: nothing) */
        else if (sx < W / 4 || sx > W * 3 / 4) { bk_chrome_set(0); bk_turn(sx < W / 4 ? -1 : 1); }
        else if (!caught) { if (!rd_chrome) bk_save(0); bk_chrome_set(!rd_chrome); }
        old = cur_down;
    }
}

/* --------------------------------------------- app */
static uint64_t bk_resume_hh[2];             /* libro abierto al salir con el gesto de inicio (Libros, Gutenberg) */
#define bk_resume_h bk_resume_hh[bk_gut]
/* abre el libro i de la biblioteca (con zoom desde su portada); 1 = salir de la app */
static int bk_read(int i, int from_icon, int ix, int iy)
{
    struct bk_li *li = &bl[i];
    int cx = 0, cy = 0, cw = BK_CW, ch = BK_CHT;
    if (!from_icon) {
        if (bk_host_render) { bk_host_render(img_base); cx = bk_host_x; cy = bk_host_y; cw = bk_host_w; ch = bk_host_h; }
        else { bk_lib_render(img_base, -1); bk_cell_xy(i, &cx, &cy); }
    }
    uint64_t h = li->h;
    if (!bk_open_book(li)) { toast(tr("No se pudo abrir el libro")); bk_meta_start(); return 0; }
    pthread_mutex_lock(&bk_mu); qsort(bl, bln, sizeof *bl, bk_lcmp); pthread_mutex_unlock(&bk_mu);
    for (int k = 0; k < bln; k++) if (bl[k].h == h) rb_li = &bl[k];
    const uint16_t *pg = bk_page(rd_ch, rd_pg);
    if (from_icon) {
        render_launcher(img_base, now_ms());
        app_zoom_open(img_base, pg, ix, iy);
    } else bk_zoom(img_base, pg, bk_cover(rb_li), cx, cy, cw, ch, 1);
    bk_resume_h = rb_li->h;
    int r = bk_reader();
    bk_save(1);
    if (r == 1) { bk_close_book(); return 1; }       /* el libro sigue "abierto" al volver a la app */
    bk_resume_h = 0;
    if (r == 0) {   /* cerrar con la X: zoom a la portada */
        pthread_mutex_lock(&bk_mu); qsort(bl, bln, sizeof *bl, bk_lcmp); pthread_mutex_unlock(&bk_mu);
        for (int j = 0; j < bln; j++) if (bl[j].h == h) rb_li = &bl[j];
        bk_back_scene(img_base, &cx, &cy, &cw, &ch);
        bk_zoom(img_base, bk_page(rd_ch, rd_pg), bk_cover(rb_li), cx, cy, cw, ch, 0);
    }
    bk_close_book();
    bk_meta_start();                               /* portadas pendientes */
    return 0;
}
static int bk_down = -1;                     /* what is under the finger in the library: a book, -2 the button, -1 nothing that lights up */
static void bk_lib_draw(int pressed) { bk_lib_render(fr0, pressed); sb_draw(fr0, bk_llim(), BK_LIST_Y, AB_TABY, 0xFFFF); }
static void bk_lib_lit(void *u, int lit) { (void)u; bk_lib_draw(lit ? bk_down : -1); }
static void bk_lib_present(int pressed) { bk_lib_draw(pressed); present(); }
static void bk_lib_render0(uint16_t *d) { bk_lib_render(d, -1); }
/* menu de un libro (pulsacion larga o los tres puntos); rend pinta el fondo. Lo usa tambien Gutenberg */
static void bk_li_menu(int hit, void (*rend)(uint16_t *d))
{
    rend(fr0);
    struct bk_li *li = &bl[hit];
    const char *o[3] = { li->done ? tr("Marcar como no leído") : tr("Marcar como terminado"), tr("Empezar desde el principio"), tr("Eliminar") };
    int a = action_sheet(li->title, o, 3, 2);
    struct bk_pos ps; bk_pos_load(li->h, &ps);
    if (a == 0) { ps.done = !li->done; ps.pct = ps.done ? 1 : 0; if (!ps.done) { ps.ch = 0; ps.off = 0; ps.opened = 0; } else if (ps.opened <= 0) ps.opened = (double)time(0); bk_pos_save(li->h, &ps); li->done = ps.done; li->pct = ps.pct; li->opened = ps.opened; }
    else if (a == 1) { ps.ch = 0; ps.off = 0; ps.pct = 0; ps.done = 0; bk_pos_save(li->h, &ps); li->done = 0; li->pct = 0; }
    else if (a == 2) {
        char q[300]; snprintf(q, sizeof q, tr("¿Eliminar «%s»? No se puede deshacer."), li->title);
        rend(fr0);
        if (confirm(q, tr("Eliminar"))) {
            bk_meta_join();
            char pp[200];
            if (unlink(li->path)) toast(tr("No se pudo eliminar del todo"));
            else {
                snprintf(pp, sizeof pp, BK_DIR "/%016llx.pos", (unsigned long long)li->h); unlink(pp);
                snprintf(pp, sizeof pp, BK_DIR "/%016llx.cov", (unsigned long long)li->h); unlink(pp);
                pthread_mutex_lock(&bk_mu); memmove(&bl[hit], &bl[hit + 1], (bln - hit - 1) * sizeof *bl); bln--; pthread_mutex_unlock(&bk_mu);
                toast(tr("Eliminado"));
            }
        }
    }
    pthread_mutex_lock(&bk_mu); qsort(bl, bln, sizeof *bl, bk_lcmp); pthread_mutex_unlock(&bk_mu);
}
static void books_app_at(int ix, int iy)
{
    have_under = 0;                               /* se reutilizan img_under / img_sheet / img_base */
    bk_conf_load();
    bk_lib_scan();
    ls_zero(&bk_lf);
    /* cada app recuerda su pestana; al volver a un libro abierto desde Gutenberg, debajo queda Descargas */
    bk_tab = bk_tab_last[bk_gut];
    if (bk_gut ? bk_tab < 2 : bk_tab > 2) bk_tab = bk_gut ? 2 : 0;
    if (bk_gut && bk_resume_h) bk_tab = 3;
    ab_open();
    int gone = 0;
    /* volver al libro que estaba abierto (como iOS) */
    if (bk_resume_h) {
        int i = -1; for (int k = 0; k < bln; k++) if (bl[k].h == bk_resume_h) i = k;
        if (i >= 0) {
            if (bk_gut) { gut_focus_h = bk_resume_h; bk_host_render = gut_host_render; }
            int r = bk_read(i, 1, ix, iy);
            bk_host_render = 0; gut_focus_h = 0;
            if (r) { gone = 1; goto out; }
        }
        bk_resume_h = 0;
        if (i < 0) {   /* el libro ya no esta: la app aparece sin zoom */
            if (bk_tab) ab_render_tab(fr0); else bk_lib_render(fr0, -1);
            present();
        }
    } else {
        if (bk_tab) ab_render_tab(img_app); else bk_lib_render(img_app, -1);
        render_launcher(img_base, now_ms());
        app_zoom_open(img_base, img_app, ix, iy);
    }
    struct pkt p; int dirty = 1, old = cur_down; const int self = app_by_id(BK_APPID);
    sb_flash(&bk_lf);
    for (;;) {
        if (bk_tab) {   /* Audiolibros | Gutenberg: Explorar y Descargas */
            int ar = ab_run();
            if (ar == 1) { gone = 1; break; }
            if (ar == 2) break;                   /* atras en la raiz de la pestana: salir */
            bk_lib_scan();                        /* (puede haber EPUB nuevos de Gutenberg) */
            dirty = 1; old = cur_down; sb_flash(&bk_lf); continue;
        }
        struct fling *f = bk_llim(); int roll = fl_step(f);
        if (bk_lib_dirty) { bk_lib_dirty = 0; dirty = 1; }
        if (roll || dirty || (sb_active(f) && !sb_fade(fr0, f))) { bk_lib_present(-1); dirty = 0; }
        if (!read_pkt(&p, roll ? 0 : sb_wait(f, bk_meta_run ? 60 : 400))) {
            if (roll) continue;
            ab_np_tick(0);                        /* progreso del audiolibro que suena */
            if (ab_lib_epub_done()) { bk_lib_scan(); dirty = 1; }   /* EPUB de Gutenberg */
            continue;
        }
        if (!p.down || old) { old = p.down; continue; }
        const int sx = p.x, sy = p.y; int hit = -1, dots = 0;
        dirty = 1;
        if (sy >= AB_TABY) {   /* barra de pestanas; en su franja de abajo el dedo puede ir a inicio (la ventana le sigue; mantener 1 s: multitarea) */
            if (sy >= YB(456)) {
                const int up = bar_up(sy);
                if (up > 0) { bk_lib_render(fr0, -1); if (own_home_gesture(sx, sy, self)) { gone = 1; break; } }
                if (up) { old = cur_down; continue; }
            }
            if (sx * 3 / W) { ls_rest(f); bk_tab = sx * 3 / W; } else if (f->pos > f->lo) fl_to(f, f->lo);
            old = cur_down; continue;
        }
        if (sy >= BK_LIST_Y) {
            const int by = 346 - fl_px(f);        /* biblioteca vacia: abrir Gutenberg */
            if (bk_gbtn_w) { if (sy >= by - 8 && sy < by + 44 && abs(sx - W / 2) <= bk_gbtn_w / 2 + 6) hit = -2; }
            else for (int i = 0; i < bln; i++) {  /* celda tocada */
                int x, y; bk_cell_xy(i, &x, &y);
                if (sx >= x - 6 && sx < x + BK_CW + 6 && sy >= y && sy < y + BK_CHT + 44) { hit = i; dots = sy > y + BK_CHT + 14 && sx > x + BK_CW - 34; break; }
            }
        }
        bk_down = hit;
        struct ltouch lt = { .f = f, .draw = bk_lib_lit, .top = BK_LIST_Y, .bot = AB_TABY, .self = self, .back = 1, .press = hit != -1, .hold = hit >= 0 ? 450 : 0 };
        int r = ls_touch(&lt, sx, sy); old = cur_down;
        if (r == LT_HOME) { gone = 1; break; }
        if (r == LT_BACK) break;                  /* bordes: en la Biblioteca (raiz), salir */
        if (r == LT_TAP && sy < BK_LIST_Y && f->pos > f->lo) fl_to(f, f->lo);                 /* the title, like the status bar: to the top */
        if (r == LT_TAP && hit == -2) { ab_src = 1; bk_tab = 2; continue; }                   /* libros en Explorar */
        if (hit < 0 || (r != LT_TAP && r != LT_HOLD)) continue;
        if (r == LT_HOLD || dots) { bk_li_menu(hit, bk_lib_render0); old = cur_down; continue; }
        if (bk_read(hit, 0, 0, 0)) { gone = 1; break; }
        old = cur_down;
    }
out:
    bk_meta_stop = 1;                             /* (it is waited for below, when the window is already in its icon) */
    if (!gone) { memcpy(img_app, fr0, HM_FRAME_BYTES); render_launcher(img_base, now_ms()); app_zoom_close(img_base, img_app, ix, iy); }
    do launcher_present(); while (bk_meta_run && home_anim());               /* the icon the window has landed in settles while the thread ends */
    bk_meta_join();                               /* (el hilo guarda el indice si cambio algo) */
    bk_tab_last[bk_gut] = bk_tab;
    ab_close();
    bk_cover_free();
    free(bl); bl = 0; bln = 0;
    bk_toc_free();
    drain_until_up();
    launcher_present();
}
/* punto de entrada: zoom desde el centro (sin coordenadas del icono) */
static void books_app(void) { books_app_at((W - L.icon) / 2, (H - L.icon) / 2); }
