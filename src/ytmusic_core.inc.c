/* ytmusic_core.inc.c - Online Music app: pure data, the TSV protocol, URLs, config, cache
 * paths, the service provider (package paths and texts) and the small thumbnail cache. No
 * network, no threads, no drawing: the same code is compiled into hibyshell and into the PC
 * tests (tests/ytmusic_test.c, tests/ytmusic_render.c).
 *
 * The shell has the interface and no service code. The service comes from an installed app
 * package whose manifest says provides=onlinemusic (docs/APP_FORMAT.md, "Service providers"):
 * its exec is a backend program that the shell runs once per request and that writes compact
 * UTF-8 TSV pages, the same pages the optional LAN relay serves over HTTP. Audio is cached on
 * the SD card and played by the stock HiBy player (docs/YT_MUSIC.md). */

#define YM_SDROOT   "/usr/data/mnt/sd_0"
#define YM_PROVIDES "onlinemusic"          /* manifest: provides=onlinemusic */

/* the service provider in use: the package opened from the launcher */
enum { YS_SOURCE, YS_HELP, YS_NOTICE, YS_RELAY, YS_N };
struct ym_prov {
    char id[56];                 /* package id ("" until a provider is opened) */
    char name[48];               /* its name in the launcher */
    char exe[400];               /* the backend program: <app dir>/<exec> */
    char data[160], tmp[168];    /* /usr/data/hibymod/appdata/<id>[/tmp]: config, answers in transit */
    char cache[160], audio[168], thumbs[168], big[168];   /* SD/ByOS/cache/<id>/{audio,thumbs,big} */
    char *txt[YS_N];             /* the service's own texts in the language in use (service.ini) */
};
static struct ym_prov ym_prov;
#define YM_DATA    ym_prov.data
#define YM_TMP     ym_prov.tmp
#define YM_CACHE   ym_prov.cache
#define YM_AUDIO   ym_prov.audio
#define YM_THUMBS  ym_prov.thumbs
#define YM_BIGDIR  ym_prov.big

/* where a provider keeps its things; id is a valid package id (a-z 0-9 . _ -, 48 at most) */
static void ym_prov_paths(struct ym_prov *p, const char *id)
{
    snprintf(p->id, sizeof p->id, "%s", id);
    snprintf(p->data, sizeof p->data, "/usr/data/hibymod/appdata/%s", p->id);
    snprintf(p->tmp, sizeof p->tmp, "%s/tmp", p->data);
    snprintf(p->cache, sizeof p->cache, YM_SDROOT "/ByOS/cache/%s", p->id);
    snprintf(p->audio, sizeof p->audio, "%s/audio", p->cache);
    snprintf(p->thumbs, sizeof p->thumbs, "%s/thumbs", p->cache);
    snprintf(p->big, sizeof p->big, "%s/big", p->cache);
}

#define YM_MAXSEC      8
#define YM_MAXSECIT    12
#define YM_PAGE_MAX    6
#define YM_ITEM_ID     56
#define YM_ITEM_TITLE  96
#define YM_ITEM_SUB    96
#define YM_ITEM_EXTRA  64
#define YM_ITEM_THUMB  320

enum { YMK_UNKNOWN = -1, YMK_SONG = 0, YMK_ALBUM = 1, YMK_ARTIST = 2, YMK_PLAYLIST = 3 };

enum {
    YM_ERR_NONE = 0, YM_ERR_NET, YM_ERR_BAD, YM_ERR_NOTFOUND, YM_ERR_NOAUTH,
    YM_ERR_BACKEND, YM_ERR_NORES, YM_ERR_SPACE, YM_ERR_SD, YM_ERR_PLAYER
};

struct ym_item {
    signed char kind;
    char id[YM_ITEM_ID];
    char title[YM_ITEM_TITLE];
    char artist[YM_ITEM_SUB];      /* song/album: artists; artist: subscribers; playlist: author */
    char extra[YM_ITEM_EXTRA];     /* song: album; album: year; playlist: track count */
    char thumb[YM_ITEM_THUMB];
    int dur;                       /* seconds, 0 if unknown */
};

struct ym_list { struct ym_item *it; int n, cap; };

struct ym_section { char title[72]; struct ym_list items; };

struct ym_home { int state, rc, gen; int nsec; struct ym_section sec[YM_MAXSEC]; };

struct ym_search {
    int state, rc, gen, type;      /* type: YMK_SONG / ALBUM / ARTIST / PLAYLIST */
    char q[80], qsent[80];
    struct ym_list items;
};

struct ym_detail {
    int kind, state, rc, gen;
    struct ym_item hdr;
    char thumb0[YM_ITEM_THUMB];    /* cover of the card/row that opened the page: shown at once */
    struct ym_list items;
};

struct ym_nav {
    int page;
    struct ym_detail det;
    int ch;                        /* height of what the page shows (its scroll is ym_f[], ytmusic_ui.inc.c) */
    double t0;
};

enum { YP_ROOT, YP_SEARCH, YP_DETAIL, YP_SET };

struct ym_now {
    int have, state;               /* 0 idle, 1 preparing, 2 playing, 3 paused, 4 error */
    int pct;
    char err[24];
    struct ym_item cur;
};
enum { YM_NOW_IDLE, YM_NOW_PREP, YM_NOW_PLAY, YM_NOW_PAUSE, YM_NOW_ERR };

struct ym_conf { char url[200]; int cache_mb; int mode; };   /* mode: 0 direct (the provider's backend on the device), 1 LAN relay, -1 unset */

/* shared app state (declared here so the UI render test sees exactly the same objects) */
static struct ym_conf ym_conf;
static struct ym_home *ym_home;
static struct ym_search ym_search;
static struct ym_nav ym_navs[YM_PAGE_MAX];
static int ym_sp;
static struct ym_now ym_now;
static int ym_ping_state;          /* 0 -, 1 testing, 2 ok, 3 failed */
static volatile int ym_thumb_gen;
static volatile int ym_app_open;   /* the app loop is on screen (foreground hibynet gets protected) */
static long long ym_cache_used;
static void (*ym_thumb_want_fn)(const char *url, int big);

/* ------------------------------------------------------------------ small strings */
static void ym_cpy(char *d, int cap, const char *s)
{
    if (cap <= 0) return;
    if (!s) { d[0] = 0; return; }
    int n = (int)strlen(s);
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;   /* never cut a UTF-8 sequence */
    }
    memcpy(d, s, (size_t)n);
    d[n] = 0;
}

static void ym_trim(char *s)
{
    int n = (int)strlen(s), a = 0;
    while (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n') a++;
    if (a) memmove(s, s + a, (size_t)(n - a + 1));
    n = (int)strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = 0;
}

/* fields coming from the relay: one line each, tabs are separators; remove control characters */
static void ym_clean(char *s)
{
    for (char *p = s; *p; p++) if ((unsigned char)*p < 0x20) *p = ' ';
    ym_trim(s);
}

static int ym_valid_id(const char *s)
{
    int n = 0;
    if (!s || !*s) return 0;
    for (; *s; s++, n++) {
        unsigned char c = (unsigned char)*s;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return 0;
        if (n >= YM_ITEM_ID - 1) return 0;
    }
    return n > 0;
}

/* the answer of a relay to GET /ping: one line "<relay name> <protocol version>", the name of
 * [a-z0-9_-] (1 to 32) and the version a number. Anything else (a web page, a router's login)
 * is not a relay of this protocol. The interface does not care which relay program it is. */
static int ym_ping_ok(const char *b)
{
    int n = 0, d = 0;
    if (!b) return 0;
    for (; (*b >= 'a' && *b <= 'z') || (*b >= '0' && *b <= '9') || *b == '_' || *b == '-'; b++) n++;
    if (n < 1 || n > 32 || *b++ != ' ') return 0;
    for (; *b >= '0' && *b <= '9'; b++) d++;
    if (d < 1 || d > 4) return 0;
    while (*b == '\r' || *b == '\n' || *b == ' ') b++;
    return !*b;
}

static int ym_kind_code(const char *s)
{
    if (!strcmp(s, "song")) return YMK_SONG;
    if (!strcmp(s, "album")) return YMK_ALBUM;
    if (!strcmp(s, "artist")) return YMK_ARTIST;
    if (!strcmp(s, "playlist")) return YMK_PLAYLIST;
    return YMK_UNKNOWN;
}

static const char *ym_kind_name(int k)
{
    return k == YMK_SONG ? "song" : k == YMK_ALBUM ? "album" : k == YMK_ARTIST ? "artist" : k == YMK_PLAYLIST ? "playlist" : "";
}

/* ------------------------------------------------------------------ lists and pages */
static void ym_list_free(struct ym_list *l)
{
    if (!l) return;
    free(l->it); l->it = 0; l->n = l->cap = 0;
}

static int ym_list_add(struct ym_list *l, const struct ym_item *it)
{
    if (l->n >= l->cap) {
        int nc = l->cap ? l->cap * 2 : 8;
        if (nc > 240) nc = 240;
        if (l->n >= nc) return -1;
        struct ym_item *ni = realloc(l->it, (size_t)nc * sizeof *ni);
        if (!ni) return -1;
        l->it = ni; l->cap = nc;
    }
    l->it[l->n++] = *it;
    return 0;
}

static void ym_home_free(struct ym_home *h)
{
    if (!h) return;
    for (int i = 0; i < h->nsec; i++) ym_list_free(&h->sec[i].items);
    free(h);
}

static struct ym_home *ym_home_new(void)
{
    struct ym_home *h = calloc(1, sizeof *h);
    return h;
}

static void ym_search_free(struct ym_search *s) { ym_list_free(&s->items); }

static void ym_detail_free(struct ym_detail *d)
{
    ym_list_free(&d->items);
    d->state = 0; d->rc = 0; d->kind = YMK_UNKNOWN; d->hdr.id[0] = 0;
}

static void ym_nav_free(struct ym_nav *n)
{
    if (n->page == YP_DETAIL) ym_detail_free(&n->det);
}

/* ------------------------------------------------------------------ TSV lines */
/* one item line: kind \t id \t title \t subtitle \t duration_s \t thumb \t extra
 * Returns 1 when accepted, 0 when the line must be skipped. The line is modified in place. */
static int ym_parse_item_line(char *line, struct ym_item *o)
{
    char *f[8]; int nf = 0; char *p = line;
    for (int i = 0; i < 7; i++) {
        f[nf++] = p;
        char *t = strchr(p, '\t');
        if (!t) break;
        *t = 0; p = t + 1;
    }
    if (nf < 3) return 0;
    for (int i = nf; i < 7; i++) f[i] = (char *)"";
    int kind = ym_kind_code(f[0]);
    if (kind == YMK_UNKNOWN || !ym_valid_id(f[1])) return 0;
    ym_clean(f[2]); ym_clean(f[3]); ym_clean(f[4]); ym_clean(f[5]); ym_clean(f[6]);
    if (!f[2][0]) return 0;
    memset(o, 0, sizeof *o);
    o->kind = (signed char)kind;
    ym_cpy(o->id, sizeof o->id, f[1]);
    ym_cpy(o->title, sizeof o->title, f[2]);
    ym_cpy(o->artist, sizeof o->artist, f[3]);
    ym_cpy(o->thumb, sizeof o->thumb, f[5]);
    ym_cpy(o->extra, sizeof o->extra, f[6]);
    long d = strtol(f[4], 0, 10);
    if (d < 0 || d > 86400) d = 0;
    o->dur = (int)d;
    return 1;
}

static int ym_err_code(const char *s)
{
    if (!strcmp(s, "bad_request")) return YM_ERR_BAD;
    if (!strcmp(s, "not_found")) return YM_ERR_NOTFOUND;
    if (!strcmp(s, "no_auth")) return YM_ERR_NOAUTH;
    if (!strcmp(s, "no_results")) return YM_ERR_NORES;
    if (!strcmp(s, "backend")) return YM_ERR_BACKEND;
    return YM_ERR_BACKEND;
}

/* next line helper: returns pointer to line and writes the next one in *rest */
static char *ym_next_line(char **rest)
{
    char *s = *rest;
    if (!s || !*s) return 0;
    char *nl = strchr(s, '\n');
    if (nl) { *nl = 0; *rest = nl + 1; } else *rest = s + strlen(s);
    int n = (int)strlen(s);
    if (n > 0 && s[n - 1] == '\r') s[n - 1] = 0;
    return s;
}

/* body of /search (or any list): item lines only. Returns 0 ok, or a YM_ERR_* code. */
static int ym_parse_items_tsv(char *text, struct ym_list *l)
{
    char *rest = text, *line;
    int err = YM_ERR_NONE;
    while ((line = ym_next_line(&rest))) {
        if (!*line) continue;
        if (line[0] == '#') {
            if (!strncmp(line, "#err\t", 5)) { err = ym_err_code(line + 5); break; }
            continue;
        }
        struct ym_item it;
        if (ym_parse_item_line(line, &it) && l->n < 200) ym_list_add(l, &it);
    }
    if (err != YM_ERR_NONE) ym_list_free(l);
    return err;
}

/* body of /home: #S \t title starts a section, then item lines. */
static int ym_parse_home_tsv(char *text, struct ym_home *h)
{
    char *rest = text, *line;
    int err = YM_ERR_NONE;
    while ((line = ym_next_line(&rest))) {
        if (!*line) continue;
        if (line[0] == '#') {
            if (!strncmp(line, "#err\t", 5)) { err = ym_err_code(line + 5); break; }
            if (!strncmp(line, "#S\t", 3)) {
                if (h->nsec >= YM_MAXSEC) continue;
                struct ym_section *s = &h->sec[h->nsec++];
                memset(s, 0, sizeof *s);
                char t[72]; ym_cpy(t, sizeof t, line + 3); ym_clean(t);
                ym_cpy(s->title, sizeof s->title, t);
            }
            continue;
        }
        if (h->nsec <= 0) continue;
        struct ym_section *s = &h->sec[h->nsec - 1];
        if (s->items.n >= YM_MAXSECIT) continue;
        struct ym_item it;
        if (ym_parse_item_line(line, &it)) ym_list_add(&s->items, &it);
    }
    if (err != YM_ERR_NONE) { for (int i = 0; i < h->nsec; i++) ym_list_free(&h->sec[i].items); h->nsec = 0; }
    else { int w = 0; for (int i = 0; i < h->nsec; i++) { if (h->sec[i].items.n > 0) { if (w != i) h->sec[w] = h->sec[i]; w++; } else ym_list_free(&h->sec[i].items); } h->nsec = w; }
    return err;
}

/* body of /album, /playlist or /artist: #T \t kind \t id \t title \t subtitle \t extra \t thumb,
 * then item lines (songs, then albums on an artist page). */
static int ym_parse_detail_tsv(char *text, struct ym_detail *d)
{
    char *rest = text, *line;
    int err = YM_ERR_NONE, have_hdr = 0;
    while ((line = ym_next_line(&rest))) {
        if (!*line) continue;
        if (line[0] == '#') {
            if (!strncmp(line, "#err\t", 5)) { err = ym_err_code(line + 5); break; }
            if (!strncmp(line, "#T\t", 3)) {
                char *f[8]; int nf = 0; char *p = line + 3;
                for (int i = 0; i < 7; i++) { f[nf++] = p; char *t = strchr(p, '\t'); if (!t) break; *t = 0; p = t + 1; }
                for (int i = nf; i < 7; i++) f[i] = (char *)"";
                int k = ym_kind_code(f[0]);
                if ((k != YMK_ALBUM && k != YMK_PLAYLIST && k != YMK_ARTIST) || !ym_valid_id(f[1])) { err = YM_ERR_BACKEND; break; }
                memset(&d->hdr, 0, sizeof d->hdr);
                d->hdr.kind = (signed char)k;
                ym_cpy(d->hdr.id, sizeof d->hdr.id, f[1]);
                ym_clean(f[2]); ym_clean(f[3]); ym_clean(f[4]); ym_clean(f[5]);
                ym_cpy(d->hdr.title, sizeof d->hdr.title, f[2]);
                ym_cpy(d->hdr.artist, sizeof d->hdr.artist, f[3]);
                ym_cpy(d->hdr.extra, sizeof d->hdr.extra, f[4]);
                ym_cpy(d->hdr.thumb, sizeof d->hdr.thumb, f[5]);
                have_hdr = 1;
            }
            continue;
        }
        if (!have_hdr) continue;
        struct ym_item it;
        if (ym_parse_item_line(line, &it) && d->items.n < 120) ym_list_add(&d->items, &it);
    }
    if (err != YM_ERR_NONE || !have_hdr) { ym_list_free(&d->items); return err != YM_ERR_NONE ? err : YM_ERR_BACKEND; }
    return 0;
}

/* ------------------------------------------------------------------ URLs and paths */
static int ym_urlenc(const char *s, char *o, int cap)
{
    static const char hx[] = "0123456789ABCDEF";
    int k = 0;
    if (!s) { if (cap > 0) o[0] = 0; return 0; }
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        int safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
        if (k + (safe ? 1 : 3) >= cap) { if (cap > 0) o[0] = 0; return -1; }
        if (safe) o[k++] = (char)c;
        else { o[k++] = '%'; o[k++] = hx[c >> 4]; o[k++] = hx[c & 15]; }
    }
    if (k < cap) o[k] = 0; else if (cap > 0) o[cap - 1] = 0;
    return 0;
}

/* "192.168.1.20:8765" -> "http://192.168.1.20:8765"; trims, adds the scheme, drops trailing '/' */
static int ym_url_norm(const char *in, char *out, int cap)
{
    char t[240];
    if (cap <= 0) return -1;
    out[0] = 0;
    if (!in) return -1;
    ym_cpy(t, sizeof t, in);
    ym_trim(t);
    if (!t[0]) return 0;
    for (char *p = t; *p; p++) if ((unsigned char)*p <= ' ' || *p == '"' || *p == '\'') return -1;
    char u[240] = "http://";
    size_t ul = 0;
    if (!strncmp(t, "http://", 7) || !strncmp(t, "https://", 8)) { ym_cpy(u, sizeof u, t); ul = strlen(u); }
    else {
        size_t tl = strlen(t);
        if (tl + 8 >= sizeof u) return -1;
        memcpy(u, "http://", 7);
        memcpy(u + 7, t, tl + 1);
        ul = tl + 7;
    }
    while (ul > 8 && u[ul - 1] == '/') u[--ul] = 0;
    const char *sep = strstr(u, "://");
    if (!sep || !sep[3]) return -1;
    if (strlen(u) >= (size_t)cap) return -1;
    ym_cpy(out, cap, u);
    return 0;
}

static void ym_fmt_dur(char *o, int cap, int sec)
{
    if (cap <= 0) return;
    o[0] = 0;
    if (sec <= 0) return;
    if (sec >= 3600) snprintf(o, cap, "%d:%02d:%02d", sec / 3600, (sec / 60) % 60, sec % 60);
    else snprintf(o, cap, "%d:%02d", sec / 60, sec % 60);
}

static void ym_audio_dir(const char *id, char *o, int n)
{
    if (n <= 0) return;
    if (!ym_valid_id(id)) { o[0] = 0; return; }
    snprintf(o, n, "%s/%s", YM_AUDIO, id);
}

static void ym_track_path(const char *id, char *o, int n)
{
    if (n <= 0) return;
    if (!ym_valid_id(id)) { o[0] = 0; return; }
    snprintf(o, n, "%s/%s/track.m4a", YM_AUDIO, id);
}

/* track file in the cache: direct mode writes ADTS .aac, relay mode M4A */
static void ym_track_path_for(const char *id, int mode, char *o, int n)
{
    if (n <= 0) return;
    if (!ym_valid_id(id)) { o[0] = 0; return; }
    snprintf(o, n, "%s/%s/%s", YM_AUDIO, id, mode == 1 ? "track.m4a" : "track.aac");
}

static void ym_cover_path(const char *id, char *o, int n)
{
    if (n <= 0) return;
    if (!ym_valid_id(id)) { o[0] = 0; return; }
    snprintf(o, n, "%s/%s/cover.jpg", YM_AUDIO, id);
}

static uint32_t ym_hash(const char *s)
{
    uint32_t h = 2166136261u;
    if (s) for (const unsigned char *p = (const unsigned char *)s; *p; p++) h = (h ^ *p) * 16777619u;
    return h;
}

static void ym_thumb_path(const char *url, int big, char *o, int n)
{
    if (n <= 0) return;
    snprintf(o, n, "%s/%08x.raw", big ? YM_BIGDIR : YM_THUMBS, ym_hash(url));
}

static void ym_thumb_none_path(const char *url, int big, char *o, int n)
{
    if (n <= 0) return;
    snprintf(o, n, "%s/%08x.none", big ? YM_BIGDIR : YM_THUMBS, ym_hash(url));
}

/* URL of the M4A stream for one song; metadata travels to the relay so the tags are embedded
 * in the M4A (Now Playing reads them with hibytag). Returns 0, or -1 when it does not fit. */
static int ym_stream_url(const char *base, const struct ym_item *it, char *o, int n)
{
    char et[300], ea[300], eb[200];
    if (!base || !*base || !it || !ym_valid_id(it->id)) return -1;
    if (ym_urlenc(it->title, et, sizeof et) || ym_urlenc(it->artist, ea, sizeof ea) || ym_urlenc(it->extra, eb, sizeof eb)) return -1;
    int w = snprintf(o, n, "%s/stream/%s.m4a?title=%s&artist=%s&album=%s", base, it->id, et, ea, eb);
    return w > 0 && w < n ? 0 : -1;
}

/* ------------------------------------------------------------------ the service's own texts
 * The shell's string tables have only the interface. What names or describes the service comes
 * from the package, in its file service.ini (UTF-8, one line per value):
 *
 *   [en]                      one section per language: es en fr de it ja ko pl ru zh-Hans th
 *   source=...                zh-Hant uk (the codes of the shell)
 *   help=...                  source: label of the tab that uses the backend
 *   notice=...                help:   paragraph at the end of the app's settings
 *   relay=...                 notice: legal notice under it
 *                             relay:  card of the relay tab while no relay is set
 * A key missing in the language in use is taken from [en], then from the first section that
 * has it; one missing everywhere leaves the interface's own generic text (or nothing). */
#define YM_SVC_MAX 4000                 /* bytes of one value */
static const char *const YM_SVC_KEYS[YS_N] = { "source", "help", "notice", "relay" };

static void ym_svc_free(char *out[YS_N]) { for (int k = 0; k < YS_N; k++) { free(out[k]); out[k] = 0; } }

/* fills out[] (malloc'ed strings or 0) from the text of a service.ini */
static void ym_svc_parse(const char *text, const char *lang, char *out[YS_N])
{
    int rank[YS_N] = { 0 }, cur = 0, nsec = 0;
    ym_svc_free(out);
    if (!text) return;
    if (!strncmp(text, "\xEF\xBB\xBF", 3)) text += 3;
    for (const char *p = text; *p; ) {
        const char *e = p; while (*e && *e != '\n') e++;
        const char *a = p, *z = e;
        p = *e ? e + 1 : e;
        while (a < z && (*a == ' ' || *a == '\t')) a++;
        while (z > a && (z[-1] == ' ' || z[-1] == '\t' || z[-1] == '\r')) z--;
        if (a == z || *a == '#' || *a == ';') continue;
        if (*a == '[') {
            int n = (int)(z - a) - 2;
            nsec++;
            cur = 1 + (nsec == 1);                               /* any section 1, the first one 2 */
            if (z[-1] == ']' && n > 0) {
                if (n == 2 && !memcmp(a + 1, "en", 2)) cur = 3;
                if (lang && (int)strlen(lang) == n && !memcmp(a + 1, lang, (size_t)n)) cur = 4;
            }
            continue;
        }
        const char *eq = memchr(a, '=', (size_t)(z - a));
        if (!eq || !cur) continue;
        const char *ke = eq; while (ke > a && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
        const char *v = eq + 1; while (v < z && (*v == ' ' || *v == '\t')) v++;
        for (int k = 0; k < YS_N; k++) {
            if ((int)strlen(YM_SVC_KEYS[k]) != (int)(ke - a) || memcmp(a, YM_SVC_KEYS[k], (size_t)(ke - a))) continue;
            int n = (int)(z - v);
            if (n <= 0 || cur <= rank[k]) break;
            if (n > YM_SVC_MAX) { n = YM_SVC_MAX; while (n > 0 && ((unsigned char)v[n] & 0xC0) == 0x80) n--; }
            char *c = malloc((size_t)n + 1);
            if (!c) break;
            memcpy(c, v, (size_t)n); c[n] = 0;
            for (char *q = c; *q; q++) if ((unsigned char)*q < 0x20) *q = ' ';
            free(out[k]); out[k] = c; rank[k] = cur;
            break;
        }
    }
}

/* a text of the service, or the interface's own fallback */
static const char *ym_svc(int k, const char *fallback)
{
    return k >= 0 && k < YS_N && ym_prov.txt[k] && ym_prov.txt[k][0] ? ym_prov.txt[k] : fallback;
}

/* ------------------------------------------------------------------ config */
static void ym_conf_default(struct ym_conf *c)
{
    memset(c, 0, sizeof *c);
    c->cache_mb = 300;
    c->mode = -1;
}

static void ym_conf_parse(struct ym_conf *c, const char *text)
{
    ym_conf_default(c);
    if (!text) return;
    const char *p = text;
    while (*p) {
        char line[260]; int k = 0;
        while (*p && *p != '\n' && k < (int)sizeof line - 1) line[k++] = *p++;
        if (*p == '\n') p++;
        line[k] = 0;
        if (!strncmp(line, "url=", 4)) {
            char u[200];
            if (!ym_url_norm(line + 4, u, sizeof u)) ym_cpy(c->url, sizeof c->url, u);
        } else if (!strncmp(line, "cache_mb=", 9)) {
            int v = atoi(line + 9);
            if (v < 64) v = 64;
            if (v > 2048) v = 2048;
            c->cache_mb = v;
        } else if (!strncmp(line, "mode=", 5)) {
            const char *v = line + 5;
            if (!strncmp(v, "direct", 6)) c->mode = 0;
            else if (!strncmp(v, "relay", 5)) c->mode = 1;
            else if (v[0] == '0' || v[0] == '1') c->mode = 0;   /* old configs: direct is the new default (relay URL kept) */
        }
    }
}

static void ym_conf_write(const struct ym_conf *c, FILE *f)
{
    if (!f) return;
    fprintf(f, "url=%s\ncache_mb=%d\nmode=%s\n", c->url, c->cache_mb, c->mode == 1 ? "relay" : "direct");
}

/* ------------------------------------------------------------------ thumbnail cache in RAM
 * img_under / img_sheet already exist in the shell; this one is small: 14 slots of 96x96 RGB565
 * (or a 128x128 cover when big), LRU. The worker only writes files on the card; the UI thread
 * installs them here, so no lock is needed and no pointer is freed while it is being drawn. */
#define YM_TCACHE_N 14
static struct { uint32_t hash; int big; uint16_t *px; unsigned used; } ym_tc[YM_TCACHE_N];
static unsigned ym_tc_tick;

/* cached picture or 0, without asking the worker for it */
static uint16_t *ym_thumb_peek(const char *url, int big)
{
    if (!url || !*url) return 0;
    uint32_t h = ym_hash(url);
    for (int i = 0; i < YM_TCACHE_N; i++) if (ym_tc[i].px && ym_tc[i].hash == h && ym_tc[i].big == big) {
        ym_tc[i].used = ++ym_tc_tick; return ym_tc[i].px;
    }
    return 0;
}

static uint16_t *ym_thumb_get(const char *url, int big)
{
    uint16_t *px = ym_thumb_peek(url, big);
    if (!px && url && *url && ym_thumb_want_fn) ym_thumb_want_fn(url, big);
    return px;
}

static void ym_thumb_put(const char *url, int big, uint16_t *px)
{
    if (!url || !*url || !px) { free(px); return; }
    uint32_t h = ym_hash(url);
    int slot = -1, empty = -1; unsigned oldest = 0xffffffffu;
    for (int i = 0; i < YM_TCACHE_N; i++) {
        if (ym_tc[i].px && ym_tc[i].hash == h && ym_tc[i].big == big) { free(ym_tc[i].px); ym_tc[i].px = px; ym_tc[i].used = ++ym_tc_tick; return; }
        if (!ym_tc[i].px) { if (empty < 0) empty = i; }
        else if (ym_tc[i].used < oldest) { oldest = ym_tc[i].used; slot = i; }
    }
    int k = empty >= 0 ? empty : slot;
    if (k < 0) { free(px); return; }
    free(ym_tc[k].px);
    ym_tc[k].hash = h; ym_tc[k].big = big; ym_tc[k].px = px; ym_tc[k].used = ++ym_tc_tick;
}

static void ym_thumb_clear(void)
{
    for (int i = 0; i < YM_TCACHE_N; i++) { free(ym_tc[i].px); ym_tc[i].px = 0; }
    for (int i = 0; i < YM_TCACHE_N; i++) { ym_tc[i].hash = 0; ym_tc[i].big = 0; ym_tc[i].used = 0; }
}
