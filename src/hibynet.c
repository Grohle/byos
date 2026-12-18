/* hibynet: letras (LRCLIB) y caratulas (iTunes Search + MusicBrainz/Cover Art Archive)
 * para ByOS. Binario estatico pequeno: HTTP/1.1 propio + mbedTLS 2.28 + libjpeg + stb.
 *
 *   hibynet lyrics ARTIST TITLE [ALBUM] [DURATION_S] [OUTDIR]
 *       -> id \t artist \t title \t album \t duration \t synced(0/1) \t primer verso
 *          (OUTDIR: guarda tambien cada resultado en OUTDIR/<id>.lrc, sin otra descarga)
 *   hibynet lyrics-get ID OUT.lrc
 *   hibynet covers ARTIST ALBUM
 *       -> source \t url \t artist \t album \t year
 *   hibynet cover-get URL OUT.jpg [SIZE]      (+ OUT.thumb.raw RGB565 LE 96x96)
 *   hibynet get URL OUT                    (HIBYNET_RESUME=1: continua OUT.part con Range)
 *   hibynet req GET|POST URL OUT [BODYFILE] [CTYPE]   (scrobbling: Last.fm, ListenBrainz)
 *   hibynet radio URL DIR NAME [LEAD_S] [CAP_MB] [STATEDIR]   (emisora o HLS -> fichero en la SD; hibynet_radio.inc.c)
 *
 * stdout: resultados (UTF-8, uno por linea, separados por TAB). stderr: progreso/errores.
 * Codigos de salida: 0 ok, 1 sin resultados / no encontrado, 2 red/HTTP/TLS,
 *                    3 uso, 4 E/S o imagen.
 * Variables: HIBYNET_CA=ruta a cacert.pem (por defecto junto al binario),
 *            HIBYNET_NOBOM=1 (LRC sin BOM UTF-8), HIBYNET_VERBOSE=1,
 *            HIBYNET_STATS=1 (imprime VmHWM = pico de RSS al terminar),
 *            HIBYNET_TIMEOUT=s (plazo por llamada de red; por defecto 15 s),
 *            HIBYNET_RESUME=1 (get: continuar OUT.part con Range),
 *            HIBYNET_PART=ruta (get: el fichero a medias va ahi y no en OUT.part; = OUT para que el
 *            reproductor lo abra mientras crece: podcasts).
 */
#define _GNU_SOURCE
#include "hibynet_core.inc.c"   /* HTTP/1.1 + TLS: sockets, mbedTLS, URLs, http_req, sink_mem, HIBYNET_* */
#include <setjmp.h>

#include <jpeglib.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_MAX_DIMENSIONS 8192
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"

#define API_CAP (512 * 1024)      /* tope de respuesta JSON */
#define IMG_CAP (16 * 1024 * 1024)/* tope de descarga de imagen */
#define THUMB 96

typedef struct { FILE *f; http_info *info; long long last, cap, off; } fsink;
static int sink_file(void *ctx, const unsigned char *d, int n) {
    fsink *s = ctx;
    if (s->info->status < 200 || s->info->status >= 300) return 0;   /* cuerpo de un error: no se guarda */
    if (s->off > 0 && s->info->status != 206) {    /* el servidor ignoro el Range: desde cero */
        if (fflush(s->f) || ftruncate(fileno(s->f), 0) || fseek(s->f, 0, SEEK_SET)) return -1;
        s->off = 0;
    }
    if (fwrite(d, 1, n, s->f) != (size_t)n) { logf_("error escribiendo: %s", strerror(errno)); return -1; }
    if (s->cap > 0 && s->info->got > s->cap) { logf_("descarga demasiado grande (>%lld)", s->cap); return -1; }
    if (s->info->got - s->last >= 65536) {
        s->last = s->info->got;
        fprintf(stderr, "progress %lld %lld\n", s->off + s->info->got, s->info->total < 0 ? -1 : s->off + s->info->total);
    }
    return 0;
}

/* GET a memoria (JSON). Devuelve status; *out = buffer terminado en NUL (liberar). */
static int get_mem(const char *url, mbuf *m) {
    memset(m, 0, sizeof *m); m->max = API_CAP;
    int st = http_req("GET", url, 1, sink_mem, m, NULL, NULL, 0);
    if (st > 0 && !m->p) { m->p = calloc(1, 1); }
    return st;
}

/* GET a fichero, via OUT.part + rename. Devuelve status (200..299 = ok) o -1.
 * HIBYNET_RESUME=1 (descargas largas): si ya hay un OUT.part se pide el resto con Range y se
 * anade (206); si el servidor manda el fichero entero (200) se empieza de cero; 416 = ya estaba
 * completo. Si la red falla, OUT.part se conserva para la proxima vez. Sin la variable, como antes. */
static int get_file(const char *url, const char *out, long long *bytes, long long cap) {
    char part[4096]; snprintf(part, sizeof part, "%s.part", out);
    /* HIBYNET_PART=path (get): write there instead of OUT.part. Podcasts sets it to OUT itself, so
     * the player can open a file that is still growing under its final name (an MP3 named
     * "x.mp3.part" would not play); the app keeps its own "complete" mark. */
    { const char *pp = getenv("HIBYNET_PART"); if (pp && *pp && strlen(pp) < sizeof part) snprintf(part, sizeof part, "%s", pp); }
    int resume = getenv("HIBYNET_RESUME") != NULL;
    struct stat ps; long long off = 0;
    if (resume && !stat(part, &ps) && S_ISREG(ps.st_mode)) off = ps.st_size;
    FILE *f = fopen(part, off > 0 ? "ab" : "wb");
    if (!f) { logf_("no se puede crear %s: %s", part, strerror(errno)); return -2; }
    http_info info; fsink s = { f, &info, 0, cap, off };
    g_range = off;
    if (off > 0) vlog("reanudando desde %lld", off);
    int st = http_req("GET", url, 1, sink_file, &s, &info, NULL, 0);
    g_range = 0;
    if (st == 416 && off > 0) st = 200;                        /* ya estaba entero */
    if (fclose(f)) st = -1;
    if (st < 200 || st >= 300) {
        if (st > 0) logf_("HTTP %d", st);
        if (!resume || st > 0) unlink(part);
        return st < 0 ? -1 : st;
    }
    if (strcmp(part, out) && rename(part, out)) { logf_("rename: %s", strerror(errno)); unlink(part); return -2; }
    if (bytes) *bytes = s.off + info.got;
    return st;
}

/* ================================================================== JSON
 * Parser minimo de recorrido sobre el buffer (sin arbol de tokens). */
static const char *jw(const char *p) { while (p && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++; return p; }
static const char *jskip_str(const char *p) {
    if (*p != '"') return NULL;
    for (p++; *p; p++) { if (*p == '\\') { if (!*++p) return NULL; } else if (*p == '"') return p + 1; }
    return NULL;
}
static const char *jskip(const char *p) {
    p = jw(p); if (!p || !*p) return NULL;
    if (*p == '"') return jskip_str(p);
    if (*p == '{' || *p == '[') {
        int d = 0;
        while (*p) {
            if (*p == '"') { p = jskip_str(p); if (!p) return NULL; continue; }
            if (*p == '{' || *p == '[') d++;
            else if (*p == '}' || *p == ']') { if (--d == 0) return p + 1; }
            p++;
        }
        return NULL;
    }
    while (*p && !strchr(",}] \t\r\n", *p)) p++;
    return p;
}
static void put_utf8(char **o, char *end, unsigned cp) {
    char b[4]; int n;
    if (cp < 0x80) { b[0] = cp; n = 1; }
    else if (cp < 0x800) { b[0] = 0xC0 | (cp >> 6); b[1] = 0x80 | (cp & 63); n = 2; }
    else if (cp < 0x10000) { b[0] = 0xE0 | (cp >> 12); b[1] = 0x80 | ((cp >> 6) & 63); b[2] = 0x80 | (cp & 63); n = 3; }
    else { b[0] = 0xF0 | (cp >> 18); b[1] = 0x80 | ((cp >> 12) & 63); b[2] = 0x80 | ((cp >> 6) & 63); b[3] = 0x80 | (cp & 63); n = 4; }
    if (*o + n < end) { memcpy(*o, b, n); *o += n; }
}
static unsigned hex4(const char *p) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i]; v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0'; else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10; else return 0xFFFFFFFF;
    }
    return v;
}
/* decodifica valor JSON a texto: strings (con escapes), numeros/bools tal cual, null -> "" */
static int jstr(const char *v, char *out, size_t cap) {
    char *o = out, *end = out + cap - 1;
    v = jw(v);
    if (!v || !*v || cap == 0) { if (cap) *out = 0; return -1; }
    if (*v != '"') {
        if (!strncmp(v, "null", 4)) { *out = 0; return 0; }
        const char *e = jskip(v); if (!e) { *out = 0; return -1; }
        size_t n = e - v; if (n > cap - 1) n = cap - 1;
        memcpy(out, v, n); out[n] = 0; return (int)n;
    }
    for (v++; *v && *v != '"'; v++) {
        if (*v != '\\') { if (o < end) *o++ = *v; continue; }
        v++;
        switch (*v) {
        case 'n': if (o < end) *o++ = '\n'; break;
        case 't': if (o < end) *o++ = '\t'; break;
        case 'r': if (o < end) *o++ = '\r'; break;
        case 'b': case 'f': break;
        case 'u': {
            unsigned cp = hex4(v + 1);
            if (cp == 0xFFFFFFFF) break;
            v += 4;
            if (cp >= 0xD800 && cp < 0xDC00 && v[1] == '\\' && v[2] == 'u') {
                unsigned lo = hex4(v + 3);
                if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); v += 6; }
            }
            put_utf8(&o, end + 1, cp);
            break;
        }
        case 0: v--; break;
        default: if (o < end) *o++ = *v;
        }
    }
    *o = 0;
    return (int)(o - out);
}
static char *jstrdup(const char *v) {
    v = jw(v); if (!v) return strdup("");
    const char *e = jskip(v); size_t n = e ? (size_t)(e - v) + 1 : 1;
    char *s = malloc(n + 1); if (!s) return NULL;
    jstr(v, s, n + 1);
    return s;
}
static const char *jget(const char *obj, const char *key) {
    obj = jw(obj); if (!obj || *obj != '{') return NULL;
    const char *p = jw(obj + 1);
    char k[128];
    while (p && *p == '"') {
        jstr(p, k, sizeof k);
        p = jskip_str(p); p = jw(p); if (!p || *p != ':') return NULL;
        p = jw(p + 1);
        if (!strcmp(k, key)) return p;
        p = jw(jskip(p)); if (!p) return NULL;
        if (*p == ',') p = jw(p + 1); else break;
    }
    return NULL;
}
static int jnull(const char *v) { v = jw(v); return !v || !strncmp(v, "null", 4); }
static const char *jarr_first(const char *a) {
    a = jw(a); if (!a || *a != '[') return NULL;
    a = jw(a + 1); return (*a == ']' || !*a) ? NULL : a;
}
static const char *jarr_next(const char *el) {
    const char *p = jw(jskip(el)); if (!p) return NULL;
    if (*p != ',') return NULL;
    p = jw(p + 1); return (*p == ']' || !*p) ? NULL : p;
}
static double jnum(const char *v) { char b[48]; jstr(v, b, sizeof b); return atof(b); }

/* imprime campo sin TAB/saltos de linea */
static void outf(const char *s, int last) {
    for (; *s; s++) putchar((*s == '\t' || *s == '\n' || *s == '\r') ? ' ' : *s);
    putchar(last ? '\n' : '\t');
}

/* =============================================================== LYRICS */
#define LRCLIB "https://lrclib.net"
typedef struct { long id; char artist[160], title[160], album[160], first[160]; double dur; int synced; int score, ord; } lyr_t;
static lyr_t g_lyr[40]; static int g_nlyr;
static const char *g_lyr_dir;                    /* lyrics ... OUTDIR: cada resultado tambien en OUTDIR/<id>.lrc */
static int lyr_save(const char *o, const char *out, int *synced);
static void norm(const char *s, char *o, size_t cap);
static int art_unknown(const char *n);
/* Artista buscado (normalizado): si se conoce, los resultados de OTRO artista se descartan. Antes
 * la consulta de respaldo "solo titulo" ganaba con titulos genericos: "01 - Intro" de Jack Johnson
 * acabo con la letra de "Intro" de TLC (medido en el aparato). */
static char g_lyr_art[256];
static int lyr_artist_ok(const char *a)
{
    if (!g_lyr_art[0]) return 1;
    char n[256]; norm(a, n, sizeof n);
    return n[0] && (strstr(n, g_lyr_art) || strstr(g_lyr_art, n));
}

/* primera linea con texto (sin [mm:ss.xx], <mm:ss.xx> ni [ar:...]); sin cortar UTF-8 */
static void lyr_first(const char *v, char *out, size_t cap) {
    *out = 0;
    char *s = jstrdup(v); if (!s) return;
    for (char *l = s, *nl; l && *l; l = nl) {
        nl = strpbrk(l, "\r\n"); if (nl) *nl++ = 0;
        size_t k = 0;
        for (const char *p = l; *p; ) {
            if (*p == '[' || *p == '<') { const char *e = strchr(p, *p == '[' ? ']' : '>'); if (e) { p = e + 1; continue; } }
            if (k + 1 < cap && !(k == 0 && (*p == ' ' || *p == '\t'))) out[k++] = *p == '\t' ? ' ' : *p;
            p++;
        }
        while (k && out[k - 1] == ' ') k--;
        out[k] = 0;
        if (k) break;
    }
    free(s);
    size_t n = strlen(out), j = n;
    while (j && ((unsigned char)out[j - 1] & 0xC0) == 0x80) j--;
    if (j) { unsigned char c = (unsigned char)out[j - 1]; size_t need = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; if (j - 1 + need > n) out[j - 1] = 0; }
}
static void lyr_add(const char *o, double want_dur, int bonus) {
    if (g_nlyr >= (int)(sizeof g_lyr / sizeof g_lyr[0])) return;
    const char *v = jget(o, "id"); if (!v) return;
    long id = (long)jnum(v);
    for (int i = 0; i < g_nlyr; i++) if (g_lyr[i].id == id) return;
    const char *sl = jget(o, "syncedLyrics"), *pl = jget(o, "plainLyrics");
    int has_s = sl && !jnull(sl), has_p = pl && !jnull(pl);
    if (!has_s && !has_p) return;                /* instrumental / vacio */
    { char an[160]; jstr(jget(o, "artistName"), an, sizeof an); if (!lyr_artist_ok(an)) return; }
    lyr_t *L = &g_lyr[g_nlyr];
    memset(L, 0, sizeof *L);
    L->id = id; L->ord = g_nlyr++;
    jstr(jget(o, "artistName"), L->artist, sizeof L->artist);
    jstr(jget(o, "trackName"), L->title, sizeof L->title);
    jstr(jget(o, "albumName"), L->album, sizeof L->album);
    v = jget(o, "duration"); L->dur = v ? jnum(v) : 0;
    L->synced = has_s;
    lyr_first(has_s ? sl : pl, L->first, sizeof L->first);
    int s = bonus + (has_s ? 0 : 40);
    if (want_dur > 0) { double d = L->dur - want_dur; if (d < 0) d = -d; s += d > 60 ? 60 : (int)d; }
    L->score = s;
    if (g_lyr_dir) { char p[1200]; snprintf(p, sizeof p, "%s/%ld.lrc", g_lyr_dir, id); lyr_save(o, p, 0); }
}
static int lyr_cmp(const void *a, const void *b) {
    const lyr_t *x = a, *y = b;
    return x->score != y->score ? x->score - y->score : x->ord - y->ord;
}
static void lyr_query(const char *url, double dur, int bonus, int one, int *neterr) {
    mbuf m;
    int st = get_mem(url, &m);
    if (st == 200) { if (one) lyr_add(m.p, dur, bonus); else for (const char *e = jarr_first(m.p); e; e = jarr_next(e)) lyr_add(e, dur, bonus); }
    else if (st < 0) (*neterr)++;
    free(m.p);
}

/* varias consultas (exacta por duracion, artista+titulo, texto libre, solo titulo) sin repetir id */
static int cmd_lyrics(int argc, char **argv) {
    if (argc < 2) return E_USAGE;
    const char *art = argv[0], *tit = argv[1];
    double dur = argc > 3 ? atof(argv[3]) : 0;
    g_lyr_dir = argc > 4 && argv[4][0] ? argv[4] : NULL;
    norm(art, g_lyr_art, sizeof g_lyr_art); if (art_unknown(g_lyr_art)) g_lyr_art[0] = 0;
    char ea[600], et[600], url[2400], q[1300], eq[3000];
    urlenc(art, ea, sizeof ea); urlenc(tit, et, sizeof et);
    int neterr = 0;
    if (art[0] && dur > 0) {                     /* /api/get acepta +-2 s de diferencia */
        snprintf(url, sizeof url, LRCLIB "/api/get?artist_name=%s&track_name=%s&duration=%d", ea, et, (int)(dur + 0.5));
        lyr_query(url, dur, -100, 1, &neterr);
    }
    if (art[0]) {
        snprintf(url, sizeof url, LRCLIB "/api/search?track_name=%s&artist_name=%s", et, ea);
        lyr_query(url, dur, 0, 0, &neterr);
    }
    if (g_nlyr < 6) {
        snprintf(q, sizeof q, "%s %s", tit, art); urlenc(q, eq, sizeof eq);
        snprintf(url, sizeof url, LRCLIB "/api/search?q=%s", eq);
        lyr_query(url, dur, 10, 0, &neterr);
    }
    if (g_nlyr < 6 && tit[0]) {
        snprintf(url, sizeof url, LRCLIB "/api/search?track_name=%s", et);
        lyr_query(url, dur, 20, 0, &neterr);
    }
    qsort(g_lyr, g_nlyr, sizeof g_lyr[0], lyr_cmp);
    int n = g_nlyr > 16 ? 16 : g_nlyr;
    for (int i = 0; i < n; i++) {
        lyr_t *L = &g_lyr[i];
        printf("%ld\t", L->id); outf(L->artist, 0); outf(L->title, 0); outf(L->album, 0);
        printf("%d\t%d\t", (int)(L->dur + 0.5), L->synced); outf(L->first, 1);
    }
    if (n) return E_OK;
    if (neterr) return E_NET;
    logf_("sin resultados");
    return E_NONE;
}

static int write_atomic(const char *out, const char *data, size_t n) {
    char tmp[4096]; snprintf(tmp, sizeof tmp, "%s.tmp", out);
    FILE *f = fopen(tmp, "wb");
    if (!f) { logf_("no se puede crear %s: %s", tmp, strerror(errno)); return -1; }
    int ok = fwrite(data, 1, n, f) == n;
    ok &= fflush(f) == 0; fsync(fileno(f));
    ok &= fclose(f) == 0;
    if (!ok || rename(tmp, out)) { logf_("error escribiendo %s", out); unlink(tmp); return -1; }
    return 0;
}

/* objeto JSON de LRCLIB -> fichero .lrc (cabecera [ar:][ti:][al:][length:][re:]). 0 ok, E_NONE sin letra */
static int lyr_save(const char *o, const char *out, int *synced) {
    const char *sl = jget(o, "syncedLyrics"), *pl = jget(o, "plainLyrics");
    const char *src = (sl && !jnull(sl)) ? sl : (pl && !jnull(pl)) ? pl : NULL;
    if (!src) { logf_("sin letra (instrumental)"); return E_NONE; }
    char ar[300], ti[300], al[300];
    jstr(jget(o, "artistName"), ar, sizeof ar);
    jstr(jget(o, "trackName"), ti, sizeof ti);
    jstr(jget(o, "albumName"), al, sizeof al);
    const char *dv = jget(o, "duration"); int dur = dv ? (int)(jnum(dv) + 0.5) : 0;
    char *body = jstrdup(src);
    if (!body) return E_IO;
    for (char *s = ar; *s; s++) if (*s == '\n' || *s == '\r') *s = ' ';
    for (char *s = ti; *s; s++) if (*s == '\n' || *s == '\r') *s = ' ';
    for (char *s = al; *s; s++) if (*s == '\n' || *s == '\r') *s = ' ';
    size_t bl = strlen(body);
    size_t cap = bl + 1200;
    char *b = malloc(cap); if (!b) { free(body); return E_IO; }
    size_t k = 0;
    if (!getenv("HIBYNET_NOBOM")) { memcpy(b, "\xEF\xBB\xBF", 3); k = 3; }
    k += snprintf(b + k, cap - k, "[ar:%s]\n[ti:%s]\n[al:%s]\n", ar, ti, al);
    if (dur > 0) k += snprintf(b + k, cap - k, "[length:%02d:%02d]\n", dur / 60, dur % 60);
    k += snprintf(b + k, cap - k, "[re:LRCLIB]\n");
    for (size_t i = 0; i < bl && k < cap - 2; i++) if (body[i] != '\r') b[k++] = body[i];
    if (k && b[k - 1] != '\n') b[k++] = '\n';
    int rc = write_atomic(out, b, k);
    if (synced) *synced = src == sl;
    free(b); free(body);
    return rc ? E_IO : E_OK;
}
static int cmd_lyrics_get(int argc, char **argv) {
    if (argc < 2) return E_USAGE;
    char url[256]; snprintf(url, sizeof url, LRCLIB "/api/get/%ld", atol(argv[0]));
    mbuf m;
    int st = get_mem(url, &m);
    if (st < 0) { free(m.p); return E_NET; }
    if (st != 200) { logf_("HTTP %d", st); free(m.p); return st == 404 ? E_NONE : E_NET; }
    int syn = 0, rc = lyr_save(m.p, argv[1], &syn);
    if (rc == E_OK) printf("%s\t%d\n", argv[1], syn);
    free(m.p);
    return rc;
}

/* =============================================================== COVERS */
typedef struct { char src[8], url[512], artist[160], album[200], year[8]; int score; } cov_t;
static cov_t g_cov[16]; static int g_ncov;

/* normaliza para comparar: minusculas ASCII, solo alfanumericos (bytes UTF-8 se conservan) */
/* minusculas sin signos; acentos latinos (UTF-8 C3 xx) a su letra base, "&" = "and" y sin
 * "the" inicial: "Beyoncé" = "Beyonce", "Simon & Garfunkel" = "Simon and Garfunkel" */
static void norm(const char *s, char *o, size_t cap) {
    static const char lat[65] = "aaaaaaaceeeeiiiidnooooo-ouuuuyts" "aaaaaaaceeeeiiiidnooooo-ouuuuyty";
    size_t k = 0;
    for (; *s && k + 1 < cap; s++) {
        unsigned char c = *s;
        if (c == 0xC3 && (unsigned char)s[1] >= 0x80 && (unsigned char)s[1] <= 0xBF) {
            char m = lat[(unsigned char)s[1] - 0x80]; s++;
            if (m >= 'a' && m <= 'z') o[k++] = m;
            continue;
        }
        if (c == '&') { if (k + 4 < cap) { o[k++] = 'a'; o[k++] = 'n'; o[k++] = 'd'; } continue; }
        if (c >= 'A' && c <= 'Z') o[k++] = c + 32;
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80) o[k++] = c;
    }
    o[k] = 0;
    if (k > 3 && !strncmp(o, "the", 3)) memmove(o, o + 3, k - 2);
}
/* artista que no dice nada: no penaliza */
static int art_unknown(const char *n) {
    return !n[0] || !strcmp(n, "unknown") || !strcmp(n, "unknownartist") || !strcmp(n, "variousartists") ||
           !strcmp(n, "variosartistas") || !strcmp(n, "artistadesconocido") || !strcmp(n, "va");
}
static int g_art_miss;   /* ultimo match_score: 1 si el artista no se parece */
static int match_score(const char *want_art, const char *want_alb, const char *art, const char *alb) {
    char a[256], b[256], c[256], d[256];
    norm(want_art, a, sizeof a); norm(art, c, sizeof c);
    norm(want_alb, b, sizeof b); norm(alb, d, sizeof d);
    int s = 0;
    if (b[0] && !strcmp(b, d)) s += 0; else if (b[0] && (strstr(d, b) || strstr(b, d))) s += 10; else s += 40;
    g_art_miss = 0;
    if (art_unknown(a)) s += 15;
    else if (!strcmp(a, c)) s += 0; else if (c[0] && (strstr(c, a) || strstr(a, c))) s += 10; else { s += 30; g_art_miss = 1; }
    return s;
}
static void cov_add(const char *src, const char *url, const char *art, const char *alb, const char *year, int score) {
    if (g_ncov >= 16 || !url[0]) return;
    for (int i = 0; i < g_ncov; i++) if (!strcmp(g_cov[i].url, url)) return;
    cov_t *c = &g_cov[g_ncov++];
    snprintf(c->src, sizeof c->src, "%s", src); snprintf(c->url, sizeof c->url, "%s", url);
    snprintf(c->artist, sizeof c->artist, "%s", art); snprintf(c->album, sizeof c->album, "%s", alb);
    snprintf(c->year, sizeof c->year, "%.4s", year); c->score = score;
}
static int cov_cmp(const void *a, const void *b) { return ((const cov_t *)a)->score - ((const cov_t *)b)->score; }

/* MusicBrainz exige <= 1 peticion/s por cliente: marca de tiempo compartida entre procesos */
static void mb_throttle(void) {
    const char *st = "/tmp/.hibynet_mb";
    struct stat sb;
    if (!stat(st, &sb)) {
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
        double dt = (ts.tv_sec - sb.st_mtim.tv_sec) + (ts.tv_nsec - sb.st_mtim.tv_nsec) / 1e9;
        if (dt >= 0 && dt < 1.1) { vlog("musicbrainz: espera %.2fs", 1.1 - dt); usleep((useconds_t)((1.1 - dt) * 1e6)); }
    }
    int fd = open(st, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) { futimens(fd, NULL); close(fd); }
}

static void lucene_clean(const char *s, char *o, size_t cap) {
    size_t k = 0;
    for (; *s && k + 1 < cap; s++) o[k++] = (*s == '"' || *s == '\\') ? ' ' : *s;
    o[k] = 0;
}

static int cmd_covers(int argc, char **argv) {
    if (argc < 2) return E_USAGE;
    const char *art = argv[0], *alb = argv[1];
    char q[800], eq[2400], url[2800];
    int neterr = 0;
    mbuf m;
    /* --- iTunes Search API */
    snprintf(q, sizeof q, "%s %s", art, alb); urlenc(q, eq, sizeof eq);
    snprintf(url, sizeof url, "https://itunes.apple.com/search?media=music&entity=album&limit=10&term=%s", eq);
    int st = get_mem(url, &m);
    if (st == 200) {
        int n = 0;
        for (const char *e = jarr_first(jget(m.p, "results")); e && n < 6; e = jarr_next(e)) {
            char a[160], b[200], y[32], u[512];
            jstr(jget(e, "artistName"), a, sizeof a);
            jstr(jget(e, "collectionName"), b, sizeof b);
            jstr(jget(e, "releaseDate"), y, sizeof y);
            if (jstr(jget(e, "artworkUrl100"), u, sizeof u) <= 0) continue;
            char *p = strstr(u, "100x100");
            if (p) memcpy(p, "600x600", 7);
            int sc = match_score(art, alb, a, b);
            /* artista distinto (tributos...): antes se descartaba y con acentos, "&" o "The" se
             * perdian aciertos; ahora queda detras (puntuacion +30) */
            cov_add("itunes", u, a, b, y, sc);
            n++;
        }
    } else if (st < 0) neterr++;
    free(m.p);
    /* --- MusicBrainz release-group + Cover Art Archive */
    char ca[400], cb[400], lq[1000];
    lucene_clean(art, ca, sizeof ca); lucene_clean(alb, cb, sizeof cb);
    snprintf(lq, sizeof lq, "releasegroup:\"%s\" AND artist:\"%s\"", cb, ca);
    urlenc(lq, eq, sizeof eq);
    snprintf(url, sizeof url, "https://musicbrainz.org/ws/2/release-group/?fmt=json&limit=5&query=%s", eq);
    for (int tr = 0; tr < 2; tr++) {
        mb_throttle();
        st = get_mem(url, &m);
        if (st != 503) break;
        free(m.p); m.p = NULL;
        logf_("musicbrainz 503, reintento");
        usleep(1200000);
    }
    if (st == 200) {
        int n = 0;
        for (const char *e = jarr_first(jget(m.p, "release-groups")); e && n < 3; e = jarr_next(e)) {
            char id[64], b[200], y[32], a[160] = "", sc_s[16];
            jstr(jget(e, "id"), id, sizeof id);
            jstr(jget(e, "title"), b, sizeof b);
            jstr(jget(e, "first-release-date"), y, sizeof y);
            jstr(jget(e, "score"), sc_s, sizeof sc_s);
            if (atoi(sc_s) < 80 || !id[0]) continue;
            size_t al = 0;
            for (const char *c = jarr_first(jget(e, "artist-credit")); c; c = jarr_next(c)) {
                char nm[160], jp[32];
                jstr(jget(c, "name"), nm, sizeof nm); jstr(jget(c, "joinphrase"), jp, sizeof jp);
                al += snprintf(a + al, al < sizeof a ? sizeof a - al : 0, "%s%s", nm, jp);
                if (al >= sizeof a) { a[sizeof a - 1] = 0; break; }
            }
            char cu[256];
            snprintf(cu, sizeof cu, "https://coverartarchive.org/release-group/%s/front-500", id);
            /* comprobar que existe (307 -> imagen; 404 -> sin caratula). No es musicbrainz.org. */
            int hs = http_req("HEAD", cu, 0, NULL, NULL, NULL, NULL, 0);
            vlog("caa %s -> %d", id, hs);
            if (hs < 200 || hs >= 400) continue;
            cov_add("caa", cu, a, b, y, match_score(art, alb, a, b) + 1);
            n++;
        }
    } else if (st < 0) neterr++;
    else logf_("musicbrainz HTTP %d", st);
    free(m.p);
    qsort(g_cov, g_ncov, sizeof g_cov[0], cov_cmp);
    int n = g_ncov > 8 ? 8 : g_ncov;
    for (int i = 0; i < n; i++) {
        cov_t *c = &g_cov[i];
        outf(c->src, 0); outf(c->url, 0); outf(c->artist, 0); outf(c->album, 0); outf(c->year, 1);
    }
    if (n) return E_OK;
    if (neterr) return E_NET;
    logf_("sin resultados");
    return E_NONE;
}

/* ================================================================ IMAGEN
 * Escalado por area (caja) en streaming: se alimentan filas RGB de origen y se
 * acumulan en la fila de destino; memoria = salida + 1 fila de acumuladores. */
typedef struct {
    int sw, sh, ow, oh, y, sy;
    uint32_t *acc; int *x0;
    unsigned char *out;
} scaler;

static int sc_init(scaler *s, int sw, int sh, int ow, int oh, unsigned char *out) {
    memset(s, 0, sizeof *s);
    s->sw = sw; s->sh = sh; s->ow = ow; s->oh = oh; s->out = out;
    s->acc = calloc((size_t)ow * 3, sizeof *s->acc);
    s->x0 = malloc(sizeof(int) * (ow + 1));
    if (!s->acc || !s->x0) return -1;
    for (int x = 0; x <= ow; x++) s->x0[x] = (int)((long long)x * sw / ow);
    return 0;
}
static void sc_row(scaler *s, const unsigned char *row) {
    if (s->y >= s->oh) return;
    for (int x = 0; x < s->ow; x++) {
        uint32_t r = 0, g = 0, b = 0;
        for (int i = s->x0[x]; i < s->x0[x + 1]; i++) { r += row[i * 3]; g += row[i * 3 + 1]; b += row[i * 3 + 2]; }
        s->acc[x * 3] += r; s->acc[x * 3 + 1] += g; s->acc[x * 3 + 2] += b;
    }
    s->sy++;
    int yend = (int)((long long)(s->y + 1) * s->sh / s->oh);
    if (s->sy >= yend) {
        int ys = (int)((long long)s->y * s->sh / s->oh), rows = yend - ys;
        unsigned char *o = s->out + (size_t)s->y * s->ow * 3;
        for (int x = 0; x < s->ow; x++) {
            uint32_t cnt = (uint32_t)rows * (s->x0[x + 1] - s->x0[x]);
            for (int k = 0; k < 3; k++) o[x * 3 + k] = (s->acc[x * 3 + k] + cnt / 2) / cnt;
        }
        memset(s->acc, 0, (size_t)s->ow * 3 * sizeof *s->acc);
        s->y++;
    }
}
static void sc_free(scaler *s) { free(s->acc); free(s->x0); }

static void fit(int sw, int sh, int max, int *ow, int *oh) {
    if (sw <= max && sh <= max) { *ow = sw; *oh = sh; return; }   /* no se amplia */
    if (sw >= sh) { *ow = max; *oh = (int)(((long long)sh * max + sw / 2) / sw); }
    else { *oh = max; *ow = (int)(((long long)sw * max + sh / 2) / sh); }
    if (*ow < 1) *ow = 1;
    if (*oh < 1) *oh = 1;
}

struct jerr { struct jpeg_error_mgr pub; jmp_buf jb; };
static void jerr_exit(j_common_ptr ci) {
    char b[JMSG_LENGTH_MAX]; ci->err->format_message(ci, b);
    logf_("jpeg: %s", b);
    longjmp(((struct jerr *)ci->err)->jb, 1);
}
static void jerr_silent(j_common_ptr ci, int lvl) { (void)ci; (void)lvl; }

/* decodifica fichero JPEG directamente a salida escalada (size = lado maximo) */
static unsigned char *load_jpeg_scaled(FILE *f, int size, int *ow, int *oh) {
    struct jpeg_decompress_struct ci;
    struct jerr je;
    unsigned char *out = NULL, *row = NULL;
    scaler sc; memset(&sc, 0, sizeof sc);
    ci.err = jpeg_std_error(&je.pub);
    je.pub.error_exit = jerr_exit; je.pub.emit_message = jerr_silent;
    if (setjmp(je.jb)) { jpeg_destroy_decompress(&ci); free(out); free(row); sc_free(&sc); return NULL; }
    jpeg_create_decompress(&ci);
    jpeg_stdio_src(&ci, f);
    jpeg_read_header(&ci, TRUE);
    long long px = (long long)ci.image_width * ci.image_height;
    if (ci.progressive_mode && px > 1600LL * 1600) {
        /* progresivo = buffer de coeficientes de la imagen entera (~3 B/px): limite por RAM */
        logf_("jpeg progresivo demasiado grande (%ux%u)", ci.image_width, ci.image_height);
        jpeg_destroy_decompress(&ci); return NULL;
    }
    int cmyk = ci.jpeg_color_space == JCS_CMYK || ci.jpeg_color_space == JCS_YCCK;
    ci.out_color_space = cmyk ? JCS_CMYK : JCS_RGB;
    /* reduccion en el IDCT (M/8): el mayor factor que aun deja >= size */
    int tw, th; fit(ci.image_width, ci.image_height, size, &tw, &th);
    ci.scale_denom = 8; ci.scale_num = 8;
    for (int n = 1; n <= 8; n++) {
        if ((long long)ci.image_width * n / 8 >= tw && (long long)ci.image_height * n / 8 >= th) { ci.scale_num = n; break; }
    }
    ci.dct_method = JDCT_ISLOW;
    jpeg_start_decompress(&ci);
    int sw = ci.output_width, sh = ci.output_height, nc = ci.output_components;
    fit(sw, sh, size, ow, oh);
    if (*ow > tw) *ow = tw;
    if (*oh > th) *oh = th;
    vlog("jpeg %ux%u%s -> idct %dx%d -> %dx%d", ci.image_width, ci.image_height, ci.progressive_mode ? " prog" : "", sw, sh, *ow, *oh);
    out = malloc((size_t)*ow * *oh * 3);
    row = malloc((size_t)sw * (nc > 3 ? nc : 3));
    if (!out || !row || sc_init(&sc, sw, sh, *ow, *oh, out)) longjmp(je.jb, 1);
    while (ci.output_scanline < ci.output_height) {
        JSAMPROW rp = row;
        jpeg_read_scanlines(&ci, &rp, 1);
        if (nc == 4) {          /* CMYK de Adobe (invertido) -> RGB */
            for (int x = 0; x < sw; x++) {
                unsigned c = row[x * 4], m = row[x * 4 + 1], y = row[x * 4 + 2], k = row[x * 4 + 3];
                row[x * 3] = c * k / 255; row[x * 3 + 1] = m * k / 255; row[x * 3 + 2] = y * k / 255;
            }
        } else if (nc == 1) {
            for (int x = sw - 1; x >= 0; x--) row[x * 3] = row[x * 3 + 1] = row[x * 3 + 2] = row[x];
        }
        sc_row(&sc, row);
    }
    jpeg_finish_decompress(&ci);
    jpeg_destroy_decompress(&ci);
    free(row); sc_free(&sc);
    return out;
}

static unsigned char *load_stb_scaled(FILE *f, int size, int *ow, int *oh) {
    int w, h, n;
    if (!stbi_info_from_file(f, &w, &h, &n)) { logf_("formato de imagen no soportado"); return NULL; }
    /* stb decodifica la imagen entera: pico ~ w*h*(2*canales+3) bytes. Tope ~6 MB (RAM del R3 II) */
    long long est = (long long)w * h * (2 * n + 3) * (stbi_is_16_bit_from_file(f) ? 2 : 1);
    if (est > 6LL * 1024 * 1024) { logf_("imagen demasiado grande (%dx%d, ~%lld MB al decodificar)", w, h, est >> 20); return NULL; }
    unsigned char *img = stbi_load_from_file(f, &w, &h, &n, 3);
    if (!img) { logf_("decodificar: %s", stbi_failure_reason()); return NULL; }
    fit(w, h, size, ow, oh);
    unsigned char *out = malloc((size_t)*ow * *oh * 3);
    scaler sc;
    if (!out || sc_init(&sc, w, h, *ow, *oh, out)) { free(out); stbi_image_free(img); return NULL; }
    for (int y = 0; y < h; y++) sc_row(&sc, img + (size_t)y * w * 3);
    sc_free(&sc); stbi_image_free(img);
    return out;
}

static void wcb(void *ctx, void *data, int size) { fwrite(data, 1, size, (FILE *)ctx); }

static int write_jpeg(const char *out, const unsigned char *img, int w, int h) {
    char tmp[4096]; snprintf(tmp, sizeof tmp, "%s.tmp", out);
    FILE *f = fopen(tmp, "wb");
    if (!f) { logf_("no se puede crear %s: %s", tmp, strerror(errno)); return -1; }
    int ok = stbi_write_jpg_to_func(wcb, f, w, h, 3, img, 88);
    ok &= !ferror(f);
    ok &= fclose(f) == 0;
    if (!ok || rename(tmp, out)) { logf_("error escribiendo %s", out); unlink(tmp); return -1; }
    return 0;
}

static int write_thumb(const char *out, const unsigned char *img, int w, int h) {
    /* una tira muy ancha o muy alta (p. ej. el 180x45 de Internet Archive para los audios sin
     * caratula) no es una caratula: sin miniatura, la app deja su hueco */
    if (w > 2 * h || h > 2 * w) return 1;
    /* rellenar el cuadrado recortando el centro (como iOS), no encajar con bandas negras */
    int c = w < h ? w : h, cx = (w - c) / 2, cy = (h - c) / 2;
    unsigned char *sq = malloc((size_t)c * c * 3);
    if (!sq) return -1;
    for (int y = 0; y < c; y++) memcpy(sq + (size_t)y * c * 3, img + ((size_t)(cy + y) * w + cx) * 3, (size_t)c * 3);
    int tw = THUMB, th = THUMB;
    unsigned char *t = malloc((size_t)tw * th * 3);
    if (!t) { free(sq); return -1; }
    if (c >= THUMB) {
        scaler sc; if (sc_init(&sc, c, c, tw, th, t)) { free(t); free(sq); return -1; }
        for (int y = 0; y < c; y++) sc_row(&sc, sq + (size_t)y * c * 3);
        sc_free(&sc);
    } else {                      /* origen mas pequeno que 96: vecino mas cercano */
        for (int y = 0; y < th; y++) for (int x = 0; x < tw; x++)
            memcpy(t + ((size_t)y * tw + x) * 3, sq + ((size_t)(y * c / th) * c + x * c / tw) * 3, 3);
    }
    free(sq);
    static uint16_t px[THUMB * THUMB];
    for (int y = 0; y < th; y++) for (int x = 0; x < tw; x++) {
        const unsigned char *p = t + ((size_t)y * tw + x) * 3;
        uint16_t v = (uint16_t)(((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3));
        unsigned char *d = (unsigned char *)&px[y * THUMB + x];
        d[0] = v & 0xFF; d[1] = v >> 8;                 /* little-endian explicito */
    }
    free(t);
    return write_atomic(out, (const char *)px, sizeof px);
}

static int cmd_cover_get(int argc, char **argv) {
    if (argc < 2) return E_USAGE;
    const char *url = argv[0], *out = argv[1];
    int size = argc > 2 ? atoi(argv[2]) : 500;
    if (size < 16 || size > 1600) size = 500;
    char raw[4096]; snprintf(raw, sizeof raw, "%s.dl", out);
    g_idle = 1;
    int st = get_file(url, raw, NULL, IMG_CAP);
    g_idle = 0;
    if (st == -2) return E_IO;
    if (st < 200 || st >= 300) return st == 404 ? E_NONE : E_NET;
    FILE *f = fopen(raw, "rb");
    if (!f) { unlink(raw); return E_IO; }
    unsigned char mg[4] = { 0 };
    if (fread(mg, 1, 4, f) != 4) { fclose(f); unlink(raw); logf_("fichero vacio"); return E_IO; }
    rewind(f);
    int w = 0, h = 0;
    unsigned char *img = (mg[0] == 0xFF && mg[1] == 0xD8) ? load_jpeg_scaled(f, size, &w, &h)
                                                          : load_stb_scaled(f, size, &w, &h);
    fclose(f); unlink(raw);
    if (!img) return E_IO;
    int rc = write_jpeg(out, img, w, h);
    if (!rc) {
        char th[4096]; snprintf(th, sizeof th, "%s", out);
        char *dot = strrchr(th, '.'), *sl = strrchr(th, '/');
        if (dot && (!sl || dot > sl) && (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg"))) *dot = 0;
        strncat(th, ".thumb.raw", sizeof th - strlen(th) - 1);
        rc = write_thumb(th, img, w, h);
        if (!rc) printf("%s\t%d\t%d\t%s\n", out, w, h, th);
        if (rc == 1) { unlink(out); free(img); logf_("no es una caratula (%dx%d)", w, h); return E_NOTCOVER; }
    }
    free(img);
    return rc ? E_IO : E_OK;
}

static int cmd_get(int argc, char **argv) {
    if (argc < 2) return E_USAGE;
    long long n = 0;
    g_idle = 1;
    int st = get_file(argv[0], argv[1], &n, 0);
    if (st == -2) return E_IO;
    if (st < 200 || st >= 300) return st == 404 ? E_NONE : E_NET;
    printf("%s\t%lld\n", argv[1], n);
    return E_OK;
}

/* ================================================================= req (scrobbling)
 * hibynet req METHOD URL OUT [BODYFILE] [CONTENT_TYPE]
 *   Una peticion HTTP(S) cualquiera (GET/POST), sin seguir redirecciones. La cabecera
 *   Authorization sale de la variable HIBYNET_AUTH (en la linea de ordenes se veria con ps).
 *   Guarda el cuerpo de la respuesta (hasta 256 KB) en OUT e imprime "STATUS\tBYTES".
 *   Sale con 0 si el servidor respondio (cualquier estado HTTP: quien llama lo mira), 2 si no. */
static int cmd_req(int argc, char **argv) {
    if (argc < 3) return E_USAGE;
    const char *method = argv[0], *url = argv[1], *out = argv[2];
    if (strcmp(method, "GET") && strcmp(method, "POST")) return E_USAGE;
    char *body = 0; size_t bl = 0;
    if (argc > 3 && argv[3][0]) {
        FILE *f = fopen(argv[3], "rb");
        if (!f) return E_IO;
        body = malloc(256 * 1024 + 1);
        if (!body) { fclose(f); return E_IO; }
        bl = fread(body, 1, 256 * 1024, f); fclose(f);
        g_body = body; g_body_len = bl;
        g_ctype = argc > 4 && argv[4][0] ? argv[4] : "application/x-www-form-urlencoded";
    }
    const char *au = getenv("HIBYNET_AUTH");
    if (au && au[0] && strlen(au) < 300 && !strpbrk(au, "\r\n")) g_auth = au;
    mbuf m; memset(&m, 0, sizeof m); m.max = 256 * 1024;
    http_info info;
    int st = http_req(method, url, 0, sink_mem, &m, &info, NULL, 0);
    free(body);
    if (st < 0) { free(m.p); return E_NET; }
    if (write_atomic(out, m.p ? m.p : "", m.n)) { free(m.p); return E_IO; }
    printf("%d\t%zu\n", st, m.n);
    free(m.p);
    return E_OK;
}

/* ================================================================= radio */
#include "hibynet_radio.inc.c"

/* ================================================================== main */
static void usage(void) {
    fputs("uso:\n"
          "  hibynet lyrics ARTIST TITLE [ALBUM] [DURATION_S] [OUTDIR]\n"
          "  hibynet lyrics-get ID OUT.lrc\n"
          "  hibynet covers ARTIST ALBUM\n"
          "  hibynet cover-get URL OUT.jpg [SIZE]\n"
          "  hibynet get URL OUT\n"
          "  hibynet req GET|POST URL OUT [BODYFILE] [CONTENT_TYPE]   (HIBYNET_AUTH = cabecera Authorization)\n"
          "  hibynet radio URL DIR NAME [LEAD_S] [CAP_MB] [STATEDIR]\n", stderr);
}

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    net_env_init();
    if (argc < 2) { usage(); return E_USAGE; }
    const char *c = argv[1];
    int rc;
    if (strcmp(c, "get") && strcmp(c, "radio")) alarm(90);   /* red de seguridad global (DNS colgado, etc.) */
    if (!strcmp(c, "lyrics")) rc = cmd_lyrics(argc - 2, argv + 2);
    else if (!strcmp(c, "lyrics-get")) rc = cmd_lyrics_get(argc - 2, argv + 2);
    else if (!strcmp(c, "covers")) rc = cmd_covers(argc - 2, argv + 2);
    else if (!strcmp(c, "cover-get")) rc = cmd_cover_get(argc - 2, argv + 2);
    else if (!strcmp(c, "get")) rc = cmd_get(argc - 2, argv + 2);
    else if (!strcmp(c, "req")) rc = cmd_req(argc - 2, argv + 2);
    else if (!strcmp(c, "radio")) rc = cmd_radio(argc - 2, argv + 2);
    else rc = E_USAGE;
    if (rc == E_USAGE) usage();
    fflush(stdout);
    if (getenv("HIBYNET_STATS")) {          /* pico de RSS real (VmHWM) */
        FILE *f = fopen("/proc/self/status", "r"); char l[128];
        while (f && fgets(l, sizeof l, f)) if (!strncmp(l, "VmHWM", 5)) fprintf(stderr, "stats: %s", l);
        if (f) fclose(f);
    }
    return rc;
}
