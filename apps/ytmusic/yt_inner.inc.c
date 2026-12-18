/* yt_inner.inc.c - pure parts of the Online Music app's on-device direct mode (a third-party
 * client for YouTube Music)
 * (no sockets, no TLS, no threads): lazy JSON navigation of InnerTube answers -> the same
 * TSV protocol the hibytube relay speaks, player-format selection, and a fragmented-M4A
 * (DASH AAC) -> ADTS .aac remuxer (+ ID3v2.4 tags) for the stock player.
 * Included by yt_cmd.inc.c (the package's backend program) and by tests/ytdirect_test.c.
 *
 * The audio path prefers itag 140 (AAC-LC 128 kbit/s, audio-only .m4a) from the ANDROID_VR
 * player response and writes standard ADTS AAC frames; the HiBy engine plays ADTS directly
 * (docs/RADIO.md) and reads the ID3 title/artist/album in Now Playing.
 * Everything here is single-threaded and bounded: no DOM is built, the JSON buffer is only
 * walked with pointers. */

/* ------------------------------------------------------------------ lazy JSON helpers */
static const char *yj_w(const char *p)
{
    while (p && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    return p;
}
static const char *yj_skip_str(const char *p)
{
    if (!p || *p != '"') return 0;
    for (p++; *p; p++) {
        if (*p == '\\') { if (!*++p) return 0; }
        else if (*p == '"') return p + 1;
    }
    return 0;
}
static const char *yj_skip(const char *p)
{
    p = yj_w(p);
    if (!p || !*p) return 0;
    if (*p == '"') return yj_skip_str(p);
    if (*p == '{' || *p == '[') {
        int d = 0;
        while (*p) {
            if (*p == '"') { p = yj_skip_str(p); if (!p) return 0; continue; }
            if (*p == '{' || *p == '[') d++;
            else if (*p == '}' || *p == ']') { if (--d == 0) return p + 1; }
            p++;
        }
        return 0;
    }
    while (*p && !strchr(",}] \t\r\n", *p)) p++;
    return p;
}
static unsigned yj_hex4(const char *p)
{
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0xFFFFFFFFu;
    }
    return v;
}
static void yj_put_utf8(char **o, char *end, unsigned cp)
{
    char b[4]; int n;
    if (cp < 0x80) { b[0] = (char)cp; n = 1; }
    else if (cp < 0x800) { b[0] = (char)(0xC0 | (cp >> 6)); b[1] = (char)(0x80 | (cp & 63)); n = 2; }
    else if (cp < 0x10000) { b[0] = (char)(0xE0 | (cp >> 12)); b[1] = (char)(0x80 | ((cp >> 6) & 63)); b[2] = (char)(0x80 | (cp & 63)); n = 3; }
    else { b[0] = (char)(0xF8 | (cp >> 18)); b[1] = (char)(0x80 | ((cp >> 12) & 63)); b[2] = (char)(0x80 | ((cp >> 6) & 63)); b[3] = (char)(0x80 | (cp & 63)); n = 4; }
    if (*o + n < end) { memcpy(*o, b, (size_t)n); *o += n; }
}
/* decode a JSON value to UTF-8 text (strings unescaped, numbers/bools as-is, null -> "") */
static int yj_str(const char *v, char *out, int cap)
{
    if (cap <= 0) return 0;
    out[0] = 0;
    v = yj_w(v);
    if (!v || !*v || !strncmp(v, "null", 4)) return 0;
    char *o = out, *end = out + cap - 1;
    if (*v != '"') {
        const char *e = yj_skip(v); if (!e) return 0;
        size_t n = (size_t)(e - v); if (n > (size_t)(cap - 1)) n = (size_t)(cap - 1);
        memcpy(out, v, n); out[n] = 0;
        return (int)n;
    }
    for (v++; *v && *v != '"'; v++) {
        if (*v != '\\') { if (o < end) *o++ = *v; continue; }
        v++; if (!*v) break;
        switch (*v) {
        case 'n': if (o < end) *o++ = '\n'; break;
        case 't': if (o < end) *o++ = '\t'; break;
        case 'r': if (o < end) *o++ = '\r'; break;
        case 'b': case 'f': break;
        case 'u': {
            unsigned cp = yj_hex4(v + 1);
            if (cp == 0xFFFFFFFFu) break;
            v += 4;
            if (cp >= 0xD800 && cp < 0xDC00 && v[1] == '\\' && v[2] == 'u') {
                unsigned lo = yj_hex4(v + 3);
                if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); v += 6; }
            }
            yj_put_utf8(&o, end, cp);
            break;
        }
        default: if (o < end) *o++ = *v; break;
        }
    }
    *o = 0;
    return (int)(o - out);
}
static const char *yj_get(const char *obj, const char *key)
{
    obj = yj_w(obj); if (!obj || *obj != '{') return 0;
    const char *p = yj_w(obj + 1);
    char k[160];
    while (p && *p == '"') {
        yj_str(p, k, (int)sizeof k);
        p = yj_skip_str(p); p = yj_w(p); if (!p || *p != ':') return 0;
        p = yj_w(p + 1);
        if (!strcmp(k, key)) return p;
        p = yj_w(yj_skip(p)); if (!p) return 0;
        if (*p == ',') p = yj_w(p + 1); else break;
    }
    return 0;
}
static const char *yj_arr_first(const char *a)
{
    a = yj_w(a);
    if (!a || *a != '[') return 0;
    a = yj_w(a + 1);
    return (*a == ']' || !*a) ? 0 : a;
}
static const char *yj_arr_next(const char *el)
{
    const char *p = yj_w(yj_skip(el));
    if (!p || *p != ',') return 0;
    p = yj_w(p + 1);
    return (*p == ']' || !*p) ? 0 : p;
}
static double yj_num(const char *v)
{
    char b[48]; yj_str(v, b, (int)sizeof b); return atof(b);
}
/* first value under `key` anywhere (bounded depth, strings skipped whole) */
static const char *yj_find_depth(const char *v, const char *key, int depth)
{
    if (!v || depth > 28) return 0;
    v = yj_w(v);
    if (*v == '{') {
        const char *p = yj_w(v + 1);
        while (p && *p == '"') {
            const char *ks = p, *ke = yj_skip_str(p); if (!ke) return 0;
            char k[80];
            size_t n = (size_t)(ke - ks - 2); if (n >= sizeof k) n = sizeof k - 1;
            memcpy(k, ks + 1, n); k[n] = 0;
            p = yj_w(ke); if (*p != ':') return 0; p = yj_w(p + 1);
            if (!strcmp(k, key)) return p;
            const char *r = yj_find_depth(p, key, depth + 1); if (r) return r;
            p = yj_w(yj_skip(p)); if (!p) return 0;
            if (*p == ',') p = yj_w(p + 1); else break;
        }
    } else if (*v == '[') {
        const char *p = yj_arr_first(v);
        while (p) {
            const char *r = yj_find_depth(p, key, depth + 1); if (r) return r;
            p = yj_arr_next(p);
        }
    }
    return 0;
}
static const char *yj_find(const char *v, const char *key) { return yj_find_depth(v, key, 0); }

/* Text object -> UTF-8: "simpleText" or "runs"[].text; plain strings accepted too */
static void yj_txt(const char *v, char *out, int cap)
{
    if (cap <= 0) return;
    out[0] = 0;
    v = yj_w(v); if (!v || !*v) return;
    if (*v == '"') { yj_str(v, out, cap); return; }
    if (*v != '{') return;
    const char *p = yj_get(v, "simpleText");
    if (p) { yj_str(p, out, cap); return; }
    const char *rs = yj_get(v, "runs");
    if (!rs) return;
    int k = 0;
    for (const char *r = yj_arr_first(rs); r; r = yj_arr_next(r)) {
        const char *t = yj_get(r, "text"); if (!t) continue;
        char tmp[256]; yj_str(t, tmp, sizeof tmp);
        int n = (int)strlen(tmp);
        if (k + n >= cap - 1) n = cap - 1 - k;
        if (n > 0) { memcpy(out + k, tmp, (size_t)n); k += n; }
        if (k >= cap - 1) break;
    }
    out[k] = 0;
}

/* pick a thumbnail URL from a container or thumbnails array, preferring ~226 px */
static void yt_pick_thumb(const char *container, char *out, int cap)
{
    if (cap <= 0) return;
    out[0] = 0;
    if (!container) return;
    const char *a = yj_w(container);
    if (*a != '[') a = yj_find(container, "thumbnails");
    if (!a || *yj_w(a) != '[') return;
    char best[420] = "", any[420] = "";
    double bestscore = 1e9;
    for (const char *t = yj_arr_first(a); t; t = yj_arr_next(t)) {
        const char *u = yj_get(t, "url"); if (!u) continue;
        char tmp[420]; yj_str(u, tmp, sizeof tmp);
        if (!tmp[0] || !strncmp(tmp, "data:", 5)) continue;
        if (tmp[0] == '/' && tmp[1] == '/') {
            char p[420]; snprintf(p, sizeof p, "https:%s", tmp); snprintf(tmp, sizeof tmp, "%s", p);
        }
        if (strncmp(tmp, "http://", 7) && strncmp(tmp, "https://", 8)) continue;
        double w = yj_get(t, "width") ? yj_num(yj_get(t, "width")) : 0;
        if (!any[0]) snprintf(any, sizeof any, "%s", tmp);
        double sc = w > 0 ? (w < 100 ? 500 : w < 160 ? 150 : w <= 400 ? (w > 260 ? 80 : 30) : 2000) + fabs(w - 226) / 4 : 900;
        if (sc < bestscore) { bestscore = sc; snprintf(best, sizeof best, "%s", tmp); }
    }
    snprintf(out, (size_t)cap, "%s", best[0] ? best : any);
}

/* ------------------------------------------------------------------ strings and TSV rows */
enum { YTK_SONG, YTK_ALBUM, YTK_ARTIST, YTK_PLAYLIST };
enum { YT_CTX_SEARCH = 0, YT_CTX_ALBUM, YT_CTX_PLAYLIST, YT_CTX_ARTIST, YT_CTX_HOME };
struct yt_row {
    int kind, dur;
    char id[60], title[140], artist[180], extra[80], thumb[400];
};
static const char *yt_kind_name(int k)
{
    return k == YTK_SONG ? "song" : k == YTK_ALBUM ? "album" : k == YTK_ARTIST ? "artist" : "playlist";
}
static int yt_valid_id(const char *s)
{
    int n = 0;
    if (!s || !*s) return 0;
    for (; *s; s++, n++) {
        unsigned char c = (unsigned char)*s;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return 0;
        if (n >= 55) return 0;
    }
    return n > 0;
}
static int yt_id_ok_prefix(int kind, const char *id)
{
    if (!yt_valid_id(id)) return 0;
    if (kind == YTK_ALBUM) return !strncmp(id, "MPRE", 4);
    if (kind == YTK_ARTIST) return !strncmp(id, "UC", 2) || !strncmp(id, "MPLA", 4);
    if (kind == YTK_PLAYLIST) return !strncmp(id, "VL", 2) || !strncmp(id, "PL", 2) || !strncmp(id, "RD", 2) || !strncmp(id, "OLAK", 4);
    return 1;
}
static void yt_clean(char *d, int cap, const char *s)
{
    if (cap <= 0) return;
    if (!s) { d[0] = 0; return; }
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    int n = 0;
    for (; *s && n < cap - 1; s++) {
        unsigned char c = (unsigned char)*s;
        d[n++] = c < 0x20 ? ' ' : (char)c;
    }
    while (n > 0 && d[n - 1] == ' ') n--;
    if (n >= cap - 1) while (n > 0 && ((unsigned char)d[n] & 0xC0) == 0x80) n--;
    d[n] = 0;
}
static void yt_row_write(FILE *f, const struct yt_row *r)
{
    char a[140], b[180], c[80], d[400];
    yt_clean(a, sizeof a, r->title); yt_clean(b, sizeof b, r->artist);
    yt_clean(c, sizeof c, r->extra); yt_clean(d, sizeof d, r->thumb);
    if (!a[0] || !yt_valid_id(r->id)) return;
    if (r->dur < 0) { /* negative never written */ }
    if (r->dur > 86400) { /* cap below */ }
    fprintf(f, "%s\t%s\t%s\t%s\t%d\t%s\t%s\n", yt_kind_name(r->kind), r->id, a, b, r->dur < 0 ? 0 : r->dur > 86400 ? 0 : r->dur, d, c);
}
static int yt_parse_time(const char *s)
{
    if (!s || !*s) return -1;
    while (*s == ' ') s++;
    int parts[3], n = 0, v = 0, any = 0, colon = 0;
    for (; *s; s++) {
        if (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); any = 1; }
        else if (*s == ':') {
            if (n >= 2 || !any) return -1;
            parts[n++] = v; v = 0; any = 0; colon = 1;
        } else break;
    }
    while (*s == ' ') s++;
    if (*s) return -1;
    if (!colon || !any) return -1;
    if (n == 1) return parts[0] * 60 + v;
    return parts[0] * 3600 + parts[1] * 60 + v;
}
static int yt_split_segs(const char *s, char segs[][160], int max)
{
    int n = 0;
    if (!s || !*s) return 0;
    const char *p = s;
    static const char *const DL[] = { " \xE2\x80\xA2 ", " \xC2\xB7 ", 0 };   /* bullet / middle dot */
    while (*p && n < max) {
        const char *cut = 0, *delim = 0;
        for (int d = 0; DL[d]; d++) {
            const char *q = strstr(p, DL[d]);
            if (q && (!cut || q < cut)) { cut = q; delim = DL[d]; }
        }
        size_t len = cut ? (size_t)(cut - p) : strlen(p);
        if (len >= 160) len = 159;
        memcpy(segs[n], p, len); segs[n][len] = 0;
        char t[160]; yt_clean(t, sizeof t, segs[n]); snprintf(segs[n], 160, "%s", t);
        n++;
        if (!cut) break;
        p = cut + strlen(delim);
    }
    return n;
}
static void yt_join(char *o, int cap, char segs[][160], int a, int b)
{
    int k = 0; if (cap <= 0) return; o[0] = 0;
    for (int i = a; i <= b; i++) {
        if (!segs[i][0]) continue;
        int w = snprintf(o + k, (size_t)(cap - k), "%s%s", k ? " · " : "", segs[i]);
        if (w < 0 || k + w >= cap) break;
        k += w;
    }
}
static int yt_ci_eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x = (unsigned char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (unsigned char)(y + 32);
        if (x != y) return 0;
    }
    return !*a && !*b;
}
static int yt_has_ci(const char *hay, const char *needle)
{
    if (!hay || !needle || !*needle) return 0;
    for (; *hay; hay++) {
        const char *a = hay, *b = needle;
        while (*a && *b) {
            unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
            if (x >= 'A' && x <= 'Z') x = (unsigned char)(x + 32);
            if (y >= 'A' && y <= 'Z') y = (unsigned char)(y + 32);
            if (x != y) break;
            a++; b++;
        }
        if (!*b) return 1;
    }
    return 0;
}
static int yt_is_views_seg(const char *s)
{
    static const char *const W[] = {
        "reprod", "visualiz", "views", "vistas", "vues", "aufruf", "visualizz", "wy\xC5\x9Bwietl",
        "\xD0\xBF\xD1\x80\xD0\xBE\xD1\x81\xD0\xBC\xD0\xBE\xD1\x82\xD1\x80",      /* просмотр */
        "\xD0\xBF\xD0\xB5\xD1\x80\xD0\xB5\xD0\xB3\xD0\xBB\xD1\x8F\xD0\xB4",      /* перегляд */
        "\xE5\x86\x8D\xE7\x94\x9F", "\xE8\xA7\x82\xE7\x9C\x8B", "\xE8\xA7\x80\xE7\x9C\x8B", /* 再生 观看 觀看 */
        "\xE0\xB8\x8A\xE0\xB8\xA1", "\xE0\xB8\x84\xE0\xB8\xA3\xE0\xB8\xB1\xE0\xB9\x89\xE0\xB8\x87", /* ชม ครั้ง */
        0
    };
    for (int i = 0; W[i]; i++) if (yt_has_ci(s, W[i])) return 1;
    return 0;
}
static int yt_is_type_seg(const char *s)
{
    static const char *const W[] = {
        "album", "\xC3\x81lbum", "\xC3\xA1lbum", "alben", "\xE3\x82\xA2\xE3\x83\xAB\xE3\x83\x90\xE3\x83\xA0",
        "\xEC\x95\xA8\xEB\xB2\x94", "\xD0\xB0\xD0\xBB\xD1\x8C\xD0\xB1\xD0\xBE\xD0\xBC",
        "\xE4\xB8\x93\xE8\xBE\x91", "\xE5\xB0\x88\xE8\xBC\xAF", "\xE0\xB8\xAD\xE0\xB8\xB1\xE0\xB8\xA5\xE0\xB8\x9A\xE0\xB8\xB1\xE0\xB9\x89\xE0\xB8\xA1",
        "single", "sencillo", "singolo", "\xE3\x82\xB7\xE3\x83\xB3\xE3\x82\xB0\xE3\x83\xAB",
        "\xEC\x8B\xB1\xEA\xB8\x80", "singiel", "\xD1\x81\xD0\xB8\xD0\xBD\xD0\xB3\xD0\xBB",
        "\xE5\x8D\x95\xE6\x9B\xB2", "\xE5\x96\xAE\xE6\x9B\xB2", "\xE0\xB8\x8B\xE0\xB8\xB4\xE0\xB8\x87\xE0\xB9\x80\xE0\xB8\x81\xE0\xB8\xB4\xE0\xB8\xA5",
        "ep", "playlist", "lista", "liste", "playlista", "\xD0\xBF\xD0\xBB\xD0\xB5\xD0\xB9\xD0\xBB\xD0\xB8\xD1\x81\xD1\x82",
        "\xE3\x83\x97\xE3\x83\xAC\xE3\x82\xA4\xE3\x83\xAA\xE3\x82\xB9\xE3\x83\x88", "\xEC\x9E\xAC\xEC\x83\x9D\xEB\xAA\xA9\xEB\xA1\x9D",
        "\xE6\x92\xAD\xE6\x94\xBE\xE5\x88\x97\xE8\xA1\xA8", "\xE6\x92\xAD\xE6\x94\xBE\xE6\xB8\x85\xE5\x96\xAE", "\xE0\xB9\x80\xE0\xB8\x9E\xE0\xB8\xA5\xE0\xB8\xA2\xE0\xB9\x8C\xE0\xB8\xA5\xE0\xB8\xB4\xE0\xB8\xAA\xE0\xB8\x95\xE0\xB9\x8C",
        "artist", "artista", "artiste", "k\xC3\xBCnstler", "wykonawca", "\xD0\xB8\xD1\x81\xD0\xBF\xD0\xBE\xD0\xBB\xD0\xBD\xD0\xB8\xD1\x82\xD0\xB5\xD0\xBB\xD1\x8C",
        "\xE3\x82\xA2\xE3\x83\xBC\xE3\x83\x86\xE3\x82\xA3\xE3\x82\xB9\xE3\x83\x88", "\xEC\x95\x84\xED\x8B\xB0\xEC\x8A\xA4\xED\x8A\xB8",
        "\xE8\x89\xBA\xE4\xBA\xBA", "\xE8\x97\x9D\xE4\xBA\xBA", "\xE0\xB8\xA8\xE0\xB8\xB4\xE0\xB8\xA5\xE0\xB8\x9B\xE0\xB8\xB4\xE0\xB8\x99",
        "video", "v\xC3\xAD" "deo", "vid\xC3\xA9o", "wideo", "\xD0\xB2\xD0\xB8\xD0\xB4\xD0\xB5\xD0\xBE",
        "\xE3\x83\x93\xE3\x83\x87\xE3\x82\xAA", "\xEB\xB9\x84\xEB\x94\x94\xEC\x98\xA4",
        "\xE8\xA7\x86\xE9\xA2\x91", "\xE5\xBD\xB1\xE7\x89\x87", "\xE0\xB8\xA7\xE0\xB8\xB4\xE0\xB8\x94\xE0\xB8\xB5\xE0\xB9\x82\xE0\xB8\xAD",
        "mix", "mezcla", "mixes", "miks", "\xD0\xBC\xD0\xB8\xD0\xBA\xD1\x81",
        0
    };
    for (int i = 0; W[i]; i++) if (yt_ci_eq(s, W[i])) return 1;
    return 0;
}
/* split a subtitle like "Álbum • Daft Punk • 2013" into artist and extra (year / count) */
static void yt_parse_sub(const char *sub, char *artist, int acap, char *extra, int ecap)
{
    if (acap > 0) artist[0] = 0;
    if (ecap > 0) extra[0] = 0;
    char segs[8][160]; int ns = yt_split_segs(sub, segs, 8);
    char keep[8][160]; int nk = 0;
    for (int i = 0; i < ns; i++) {
        const char *s = segs[i];
        if (!*s) continue;
        int len = (int)strlen(s);
        if (len == 4 && s[0] >= '0' && s[0] <= '9' && s[1] >= '0' && s[1] <= '9' && s[2] >= '0' && s[2] <= '9' && s[3] >= '0' && s[3] <= '9') {
            int y = atoi(s);
            if (y >= 1900 && y <= 2100) { if (ecap > 0 && !extra[0]) snprintf(extra, (size_t)ecap, "%s", s); continue; }
        }
        if (yt_parse_time(s) >= 0) continue;
        if (yt_is_views_seg(s) || yt_is_type_seg(s)) continue;
        if (nk < 7) snprintf(keep[nk++], 160, "%s", s);
    }
    if (nk > 0) yt_join(artist, acap, keep, 0, nk - 1);
}
/* song columns: col1 = "Artist • Album • 5:38" (search) or "Artist • plays" (home) or "Artist" */
static void yt_parse_song_cols(char cols[][180], int ncol, char *artist, int acap, char *extra, int ecap, int ctx)
{
    if (acap > 0) artist[0] = 0;
    if (ecap > 0) extra[0] = 0;
    char segs[8][160]; int ns = yt_split_segs(cols[1], segs, 8);
    char keep[4][160]; int nk = 0;
    for (int i = 0; i < ns; i++) {
        if (!segs[i][0]) continue;
        if (yt_parse_time(segs[i]) >= 0) continue;
        if (yt_is_views_seg(segs[i])) continue;
        if (nk < 4) snprintf(keep[nk++], 160, "%s", segs[i]);
    }
    if (nk > 0) snprintf(artist, (size_t)acap, "%s", keep[0]);
    if (ctx == YT_CTX_PLAYLIST || ctx == YT_CTX_ARTIST || ctx == YT_CTX_HOME) {
        int ci = (ctx == YT_CTX_ARTIST && ncol >= 4) ? 3 : 2;
        if (ci < ncol && cols[ci][0] && !yt_is_views_seg(cols[ci]) && yt_parse_time(cols[ci]) < 0 && !yt_is_type_seg(cols[ci]))
            snprintf(extra, (size_t)ecap, "%s", cols[ci]);
        else if (nk >= 2) snprintf(extra, (size_t)ecap, "%s", keep[1]);
    } else if (nk >= 2) {
        yt_join(extra, ecap, keep, 1, nk - 1);
    }
}

/* one musicResponsiveListItemRenderer -> row */
static int yt_parse_list_item(const char *it, int kind, int ctx, struct yt_row *row)
{
    memset(row, 0, sizeof *row); row->kind = kind;
    char cols[4][180] = { { 0 } };
    int ncol = 0;
    const char *fc = yj_get(it, "flexColumns");
    for (const char *c = yj_arr_first(fc); c && ncol < 4; c = yj_arr_next(c)) {
        const char *cr = yj_get(c, "musicResponsiveListItemFlexColumnRenderer");
        const char *tx = cr ? yj_get(cr, "text") : yj_find(c, "text");
        if (tx) yj_txt(tx, cols[ncol], sizeof cols[0]);
        ncol++;
    }
    char fixed[64] = "";
    const char *fx = yj_get(it, "fixedColumns");
    for (const char *c = yj_arr_first(fx); c; c = yj_arr_next(c)) {
        const char *cr = yj_get(c, "musicResponsiveListItemFixedColumnRenderer");
        const char *tx = cr ? yj_get(cr, "text") : 0;
        if (tx) { yj_txt(tx, fixed, sizeof fixed); break; }
    }
    int dur = yt_parse_time(fixed);
    if (dur < 0) {
        for (int i = ncol - 1; i >= 0 && dur < 0; i--) {
            char segs[8][160]; int ns = yt_split_segs(cols[i], segs, 8);
            for (int j = ns - 1; j >= 0; j--) { int d = yt_parse_time(segs[j]); if (d >= 0) { dur = d; break; } }
        }
    }
    row->dur = dur > 0 ? dur : 0;
    snprintf(row->title, sizeof row->title, "%s", cols[0]);
    const char *pt = yj_get(it, "thumbnail"); yt_pick_thumb(pt, row->thumb, sizeof row->thumb);

    if (kind == YTK_SONG) {
        const char *pd = yj_get(it, "playlistItemData");
        const char *vid = pd ? yj_get(pd, "videoId") : 0;
        if (!vid) { const char *we = yj_find(it, "watchEndpoint"); vid = we ? yj_get(we, "videoId") : 0; }
        if (vid) yj_str(vid, row->id, sizeof row->id);
        yt_parse_song_cols(cols, ncol, row->artist, (int)sizeof row->artist, row->extra, (int)sizeof row->extra, ctx);
    } else {
        const char *ne = yj_get(it, "navigationEndpoint");
        const char *be = ne ? yj_get(ne, "browseEndpoint") : 0;
        const char *bid = be ? yj_get(be, "browseId") : 0;
        if (!bid) { const char *b = yj_find(it, "browseEndpoint"); bid = b ? yj_get(b, "browseId") : 0; }
        if (bid) yj_str(bid, row->id, sizeof row->id);
        yt_parse_sub(cols[1], row->artist, (int)sizeof row->artist, row->extra, (int)sizeof row->extra);
    }
    return row->title[0] && yt_id_ok_prefix(kind, row->id) ? 0 : -1;
}

/* one musicTwoRowItemRenderer -> row (home cards, artist albums) */
static int yt_parse_two_row(const char *it, int hint_kind, const char *artist_fallback, struct yt_row *row)
{
    memset(row, 0, sizeof *row);
    char sub[300] = "";
    yj_txt(yj_get(it, "title"), row->title, (int)sizeof row->title);
    yj_txt(yj_get(it, "subtitle"), sub, (int)sizeof sub);
    if (!row->title[0]) return -1;
    const char *ne = yj_get(it, "navigationEndpoint");
    const char *be = ne ? yj_get(ne, "browseEndpoint") : 0;
    const char *bidv = be ? yj_get(be, "browseId") : 0;
    const char *we = ne ? yj_get(ne, "watchEndpoint") : 0;
    const char *vidv = we ? yj_get(we, "videoId") : 0;
    char bid[60] = "", vid[60] = "";
    if (bidv) yj_str(bidv, bid, sizeof bid);
    if (vidv) yj_str(vidv, vid, sizeof vid);
    int kind = hint_kind;
    if (kind < 0) {
        if (!strncmp(bid, "MPRE", 4)) kind = YTK_ALBUM;
        else if (!strncmp(bid, "VL", 2) || !strncmp(bid, "PL", 2) || !strncmp(bid, "RD", 2) || !strncmp(bid, "OLAK", 4)) kind = YTK_PLAYLIST;
        else if (!strncmp(bid, "UC", 2) || !strncmp(bid, "MPLA", 4)) kind = YTK_ARTIST;
        else if (yt_valid_id(vid)) kind = YTK_SONG;
        else return -1;
    }
    row->kind = kind;
    if (kind == YTK_SONG) snprintf(row->id, sizeof row->id, "%s", vid);
    else snprintf(row->id, sizeof row->id, "%s", bid);
    if (!yt_id_ok_prefix(kind, row->id)) return -1;
    yt_parse_sub(sub, row->artist, (int)sizeof row->artist, row->extra, (int)sizeof row->extra);
    if (!row->artist[0] && artist_fallback && artist_fallback[0]) snprintf(row->artist, sizeof row->artist, "%s", artist_fallback);
    const char *tr = yj_get(it, "thumbnailRenderer");
    if (!tr) tr = yj_get(it, "thumbnail");
    yt_pick_thumb(tr, row->thumb, (int)sizeof row->thumb);
    if (!row->thumb[0]) yt_pick_thumb(yj_find(it, "thumbnails"), row->thumb, (int)sizeof row->thumb);
    return 0;
}

/* ------------------------------------------------------------------ search answer */
static const char *const YT_SEARCH_PARAMS[] = {
    "EgWKAQIIAWoMEAkQBxAFEAEQARAJ",   /* songs */
    "EgWKAQIYAWoMEAkQBxAFEAEQARAJ",   /* albums */
    "EgWKAQIgAWoMEAkQBxAFEAEQARAJ",   /* artists */
    "EgWKAQIoAWoMEAkQBxAFEAEQARAJ",   /* playlists */
};
static int yt_write_search(FILE *out, const char *json, int kind)
{
    if (kind < 0 || kind > 3) return -1;
    const char *shelf = yj_find(json, "musicShelfRenderer");
    const char *contents = shelf ? yj_get(shelf, "contents") : 0;
    if (!contents) return 0;                 /* no results / messageRenderer */
    int n = 0, max = kind == YTK_SONG ? 30 : kind == YTK_ALBUM ? 20 : 15;
    for (const char *el = yj_arr_first(contents); el && n < max; el = yj_arr_next(el)) {
        const char *it = yj_get(el, "musicResponsiveListItemRenderer");
        if (!it) continue;
        struct yt_row row;
        if (!yt_parse_list_item(it, kind, YT_CTX_SEARCH, &row)) { yt_row_write(out, &row); n++; }
    }
    return 0;
}

/* ------------------------------------------------------------------ browse pages */
static const char *yt_find_header(const char *json)
{
    static const char *const H[] = { "musicResponsiveHeaderRenderer", "musicImmersiveHeaderRenderer",
                                     "musicVisualHeaderRenderer", "musicDetailHeaderRenderer",
                                     "musicEditablePlaylistDetailHeaderRenderer", 0 };
    for (int i = 0; H[i]; i++) { const char *h = yj_find(json, H[i]); if (h) return h; }
    return 0;
}
static void yt_header_field(const char *hdr, const char *key, char *out, int cap)
{
    if (cap > 0) out[0] = 0;
    const char *v = yj_get(hdr, key);
    if (v) yj_txt(v, out, cap);
}
static int yt_track_from_shelf(FILE *out, const char *shelf, const char *fallback_album, const char *fallback_thumb, int ctx)
{
    int n = 0;
    const char *contents = yj_get(shelf, "contents");
    for (const char *el = yj_arr_first(contents); el && n < 80; el = yj_arr_next(el)) {
        const char *it = yj_get(el, "musicResponsiveListItemRenderer");
        if (!it) continue;
        struct yt_row row;
        if (!yt_parse_list_item(it, YTK_SONG, ctx, &row)) {
            if (!row.extra[0] && fallback_album && fallback_album[0]) snprintf(row.extra, sizeof row.extra, "%.70s", fallback_album);
            if (!row.thumb[0] && fallback_thumb && fallback_thumb[0]) snprintf(row.thumb, sizeof row.thumb, "%s", fallback_thumb);
            yt_row_write(out, &row); n++;
        }
    }
    return n;
}
static int yt_write_browse_album(FILE *out, const char *json, const char *id)
{
    const char *hdr = yt_find_header(json);
    if (!hdr) { fprintf(out, "#err\tnot_found\n"); return -1; }
    char title[140], subtitle[200], strap[140], thumb[400], artist[180] = "", year[20] = "";
    yt_header_field(hdr, "title", title, sizeof title);
    yt_header_field(hdr, "subtitle", subtitle, sizeof subtitle);
    yt_header_field(hdr, "straplineTextOne", strap, sizeof strap);
    yt_pick_thumb(yj_get(hdr, "thumbnail"), thumb, sizeof thumb);
    char tmp_extra[80] = "";
    yt_parse_sub(subtitle, artist, sizeof artist, tmp_extra, sizeof tmp_extra);
    if (tmp_extra[0]) snprintf(year, sizeof year, "%s", tmp_extra);
    if (strap[0]) snprintf(artist, sizeof artist, "%s", strap);
    if (!title[0]) { fprintf(out, "#err\tnot_found\n"); return -1; }
    char h1[140], h2[180], h3[80], h4[400];
    yt_clean(h1, sizeof h1, title); yt_clean(h2, sizeof h2, artist);
    yt_clean(h3, sizeof h3, year); yt_clean(h4, sizeof h4, thumb);
    fprintf(out, "#T\talbum\t%s\t%s\t%s\t%s\t%s\n", id, h1, h2, h3, h4);
    const char *shelf = yj_find(json, "musicShelfRenderer");
    if (shelf) yt_track_from_shelf(out, shelf, h1, h4, YT_CTX_ALBUM);
    return 0;
}
static int yt_write_browse_playlist(FILE *out, const char *json, const char *id)
{
    const char *hdr = yt_find_header(json);
    if (!hdr) { fprintf(out, "#err\tnot_found\n"); return -1; }
    char title[140], subtitle[200], strap[140], thumb[400], artist[180] = "", extra[80] = "";
    yt_header_field(hdr, "title", title, sizeof title);
    yt_header_field(hdr, "subtitle", subtitle, sizeof subtitle);
    yt_header_field(hdr, "straplineTextOne", strap, sizeof strap);
    yt_pick_thumb(yj_get(hdr, "thumbnail"), thumb, sizeof thumb);
    if (strap[0]) snprintf(artist, sizeof artist, "%s", strap);
    else {
        /* only a real author name; a bare "Playlist • 2023" has no author */
        char suba[180] = ""; yt_parse_sub(subtitle, suba, sizeof suba, extra, sizeof extra);
        if (suba[0] && !yt_is_type_seg(suba) && strcmp(suba, title)) snprintf(artist, sizeof artist, "%s", suba);
    }
    if (!title[0]) { fprintf(out, "#err\tnot_found\n"); return -1; }
    char h1[140], h2[180], h4[400];
    yt_clean(h1, sizeof h1, title); yt_clean(h2, sizeof h2, artist); yt_clean(h4, sizeof h4, thumb);
    fprintf(out, "#T\tplaylist\t%s\t%s\t%s\t\t%s\n", id, h1, h2, h4);
    const char *shelf = yj_find(json, "musicPlaylistShelfRenderer");
    if (!shelf) shelf = yj_find(json, "musicShelfRenderer");
    if (shelf) yt_track_from_shelf(out, shelf, h1, h4, YT_CTX_PLAYLIST);
    return 0;
}
static int yt_write_browse_artist(FILE *out, const char *json, const char *id)
{
    const char *hdr = yt_find_header(json);
    if (!hdr) { fprintf(out, "#err\tnot_found\n"); return -1; }
    char title[140], sub[200] = "", thumb[400];
    yt_header_field(hdr, "title", title, sizeof title);
    const char *ml = yj_get(hdr, "monthlyListenerCount");
    if (ml) yj_txt(ml, sub, sizeof sub);
    if (!sub[0]) yt_header_field(hdr, "subtitle", sub, sizeof sub);
    yt_pick_thumb(yj_get(hdr, "thumbnail"), thumb, sizeof thumb);
    if (!title[0]) { fprintf(out, "#err\tnot_found\n"); return -1; }
    char h1[140], h2[180], h4[400];
    yt_clean(h1, sizeof h1, title); yt_clean(h2, sizeof h2, sub); yt_clean(h4, sizeof h4, thumb);
    fprintf(out, "#T\tartist\t%s\t%s\t%s\t\t%s\n", id, h1, h2, h4);
    /* top songs */
    const char *shelf = yj_find(json, "musicShelfRenderer");
    if (shelf) yt_track_from_shelf(out, shelf, "", h4, YT_CTX_ARTIST);
    /* albums and singles from the carousels (two-row items with an MPRE browseId) */
    char seen[24][60]; int nseen = 0, nalb = 0;
    const char *p = json;
    while (p && (p = strstr(p, "\"musicCarouselShelfRenderer\"")) != 0 && nalb < 20) {
        const char *colon = strchr(p, ':'); if (!colon) break;
        const char *v = yj_w(colon + 1);
        const char *end = yj_skip(v); if (!end) break;
        const char *contents = yj_get(v, "contents");
        for (const char *el = yj_arr_first(contents); el && nalb < 20; el = yj_arr_next(el)) {
            const char *it = yj_get(el, "musicTwoRowItemRenderer"); if (!it) continue;
            struct yt_row row;
            if (yt_parse_two_row(it, YTK_ALBUM, h1, &row)) continue;
            if (strncmp(row.id, "MPRE", 4)) continue;
            int dup = 0;
            for (int i = 0; i < nseen; i++) if (!strcmp(seen[i], row.id)) { dup = 1; break; }
            if (dup) continue;
            if (nseen < 24) snprintf(seen[nseen++], sizeof seen[0], "%s", row.id);
            yt_row_write(out, &row); nalb++;
        }
        p = end;
    }
    return 0;
}

/* ------------------------------------------------------------------ home shelves */
static int yt_write_home(FILE *out, const char *json)
{
    int nsec = 0;
    const char *p = json;
    while (nsec < 8 && (p = strstr(p, "\"musicCarouselShelfRenderer\""))) {
        const char *colon = strchr(p, ':'); if (!colon) break;
        const char *v = yj_w(colon + 1);
        const char *end = yj_skip(v); if (!end) break;
        const char *hb = yj_find(v, "musicCarouselShelfBasicHeaderRenderer");
        char title[72] = "";
        if (hb) { const char *tv = yj_get(hb, "title"); if (tv) yj_txt(tv, title, sizeof title); }
        yt_clean(title, sizeof title, title);
        struct yt_row rows[12]; int nr = 0;
        const char *contents = yj_get(v, "contents");
        for (const char *el = yj_arr_first(contents); el && nr < 12; el = yj_arr_next(el)) {
            const char *it = yj_get(el, "musicResponsiveListItemRenderer");
            if (it) {
                struct yt_row row;
                if (!yt_parse_list_item(it, YTK_SONG, YT_CTX_HOME, &row)) rows[nr++] = row;
                continue;
            }
            it = yj_get(el, "musicTwoRowItemRenderer");
            if (it) {
                struct yt_row row;
                if (!yt_parse_two_row(it, -1, 0, &row)) rows[nr++] = row;
            }
        }
        if (nr > 0) {
            fprintf(out, "#S\t%s\n", title[0] ? title : "Music");
            for (int i = 0; i < nr; i++) yt_row_write(out, &rows[i]);
            nsec++;
        }
        p = end;
    }
    return 0;
}

/* ------------------------------------------------------------------ player answer */
/* choose the best direct audio URL from an ANDROID_VR player response: AAC .m4a (itag 140,
 * 139/599 fallback) and never WebM/Opus (the stock HiBy engine cannot play it). */
static int yt_pick_audio_url(const char *json, char *url, int urlcap, char *mime, int mimecap, long long *clen)
{
    if (urlcap <= 0) return -1;
    url[0] = 0; if (mimecap > 0) mime[0] = 0; if (clen) *clen = 0;
    const char *sd = yj_get(json, "streamingData");
    if (!sd) return -1;
    const char *af = yj_get(sd, "adaptiveFormats");
    if (!af) return -1;
    int best = -1; long long best_clen = 0; char best_url[4096] = "", best_mime[96] = "";
    for (const char *fmt = yj_arr_first(af); fmt; fmt = yj_arr_next(fmt)) {
        const char *mtv = yj_get(fmt, "mimeType");
        char mt[96] = "";
        if (mtv) yj_str(mtv, mt, sizeof mt);
        if (strncmp(mt, "audio/mp4", 9)) continue;
        const char *uv = yj_get(fmt, "url");
        if (!uv) continue;
        char u[4096] = "";
        if (yj_str(uv, u, sizeof u) <= 0 || strncmp(u, "http", 4)) continue;
        int itag = yj_get(fmt, "itag") ? (int)yj_num(yj_get(fmt, "itag")) : 0;
        int score;
        if (itag == 140) score = 1000;
        else if (itag == 139 || itag == 599) score = 500;
        else score = 100;
        if (yj_get(fmt, "bitrate")) score += (int)(yj_num(yj_get(fmt, "bitrate")) / 20000);
        if (score > best) {
            best = score;
            snprintf(best_url, sizeof best_url, "%s", u);
            snprintf(best_mime, sizeof best_mime, "%s", mt);
            best_clen = yj_get(fmt, "contentLength") ? (long long)yj_num(yj_get(fmt, "contentLength")) : 0;
        }
    }
    if (best < 0 || !best_url[0]) return -1;
    snprintf(url, (size_t)urlcap, "%s", best_url);
    if (mimecap > 0) snprintf(mime, (size_t)mimecap, "%s", best_mime);
    if (clen) *clen = best_clen;
    return 0;
}

/* ------------------------------------------------------------------ fragmented M4A -> ADTS AAC */
#define YT_MAX_BOX (2 * 1024 * 1024)

struct yt_bx { const unsigned char *p; size_t len, at; };
static int yt_bx_next(struct yt_bx *b, char typ[5], const unsigned char **data, size_t *len)
{
    if (b->at + 8 > b->len) return 0;
    const unsigned char *p = b->p + b->at;
    unsigned long long sz = ((unsigned long long)p[0] << 24) | ((unsigned long long)p[1] << 16) | ((unsigned long long)p[2] << 8) | p[3];
    size_t hdr = 8;
    if (sz == 1) {
        if (b->at + 16 > b->len) return 0;
        sz = 0; for (int i = 0; i < 8; i++) sz = (sz << 8) | p[8 + i];
        hdr = 16;
    } else if (sz == 0) sz = b->len - b->at;
    if (sz < hdr || b->at + (size_t)sz > b->len) return 0;
    typ[0] = (char)p[4]; typ[1] = (char)p[5]; typ[2] = (char)p[6]; typ[3] = (char)p[7]; typ[4] = 0;
    *data = p + hdr; *len = (size_t)sz - hdr;
    b->at += (size_t)sz;
    return 1;
}
static const unsigned char *yt_find_box(const unsigned char *data, size_t len, const char *want, size_t *outlen)
{
    struct yt_bx b = { data, len, 0 }; char t[5]; const unsigned char *d; size_t l;
    while (yt_bx_next(&b, t, &d, &l)) if (!strcmp(t, want)) { if (outlen) *outlen = l; return d; }
    return 0;
}
static int yt_parse_esds(const unsigned char *d, size_t len, unsigned char *asc, int *asc_n)
{
    if (len < 5) return -1;
    size_t at = 4;                              /* FullBox version+flags */
    for (int guard = 0; guard < 8 && at + 2 <= len; guard++) {
        unsigned tag = d[at++];
        size_t l = 0; int n = 0;
        while (at < len && n < 4) {
            unsigned char c = d[at++];
            l = (l << 7) | (c & 0x7f); n++;
            if (!(c & 0x80)) break;
        }
        if (at + l > len) l = len - at;
        if (tag == 0x03) {                     /* ES_Descriptor */
            if (at + 3 > len) return -1;
            unsigned flags = d[at + 2]; size_t skip = 3;
            if (flags & 0x80) skip += 2;
            if (flags & 0x40) { if (at + skip >= len) return -1; skip += 1u + d[at + skip]; }
            if (flags & 0x20) skip += 2;
            if (at + skip > len) return -1;
            at += skip; continue;
        }
        if (tag == 0x04) {                     /* DecoderConfigDescriptor: 13 bytes before nested */
            if (l < 13) return -1;
            at += 13; continue;
        }
        if (tag == 0x05) {                     /* DecoderSpecificInfo: AudioSpecificConfig */
            if (at + l > len || l < 2) return -1;
            size_t k = l > 8 ? 8 : l;
            memcpy(asc, d + at, k); *asc_n = (int)k; return 0;
        }
        at += l;
    }
    return -1;
}
static int yt_get_asc(const unsigned char *moov, size_t len, unsigned char *asc, int *asc_n)
{
    struct yt_bx b = { moov, len, 0 }; char t[5]; const unsigned char *d; size_t l;
    while (yt_bx_next(&b, t, &d, &l)) {
        if (strcmp(t, "trak")) continue;
        const unsigned char *mdia = yt_find_box(d, l, "mdia", &l); if (!mdia) continue;
        const unsigned char *minf = yt_find_box(mdia, l, "minf", &l); if (!minf) continue;
        const unsigned char *stbl = yt_find_box(minf, l, "stbl", &l); if (!stbl) continue;
        const unsigned char *stsd = yt_find_box(stbl, l, "stsd", &l); if (!stsd || l < 16) continue;
        struct yt_bx sb = { stsd + 8, l - 8, 0 };   /* entries after fullbox+count */
        char st[5]; const unsigned char *sd; size_t sl;
        while (yt_bx_next(&sb, st, &sd, &sl)) {
            if (strcmp(st, "mp4a") || sl <= 28) continue;
            size_t el = 0;
            const unsigned char *esds = yt_find_box(sd + 28, sl - 28, "esds", &el);
            if (esds && yt_parse_esds(esds, el, asc, asc_n) == 0) return 0;
        }
    }
    return -1;
}
static int yt_adts_hdr(unsigned char h[7], const unsigned char *asc, int asc_n, unsigned len)
{
    if (asc_n < 2 || len + 7 > 8191) return -1;
    int aot = (asc[0] >> 3) & 0x1f;
    int sfi = ((asc[0] & 7) << 1) | (asc[1] >> 7);
    int chan = (asc[1] >> 3) & 0x0f;
    if (aot != 2 && aot != 1 && aot != 3 && aot != 4) aot = 2;
    int profile = aot - 1;
    if (sfi > 12) sfi = 4;
    if (chan < 1 || chan > 7) chan = 2;
    unsigned fl = len + 7;
    h[0] = 0xFF; h[1] = 0xF1;
    h[2] = (unsigned char)(((profile & 3) << 6) | ((sfi & 15) << 2) | ((chan >> 2) & 1));
    h[3] = (unsigned char)(((chan & 3) << 6) | ((fl >> 11) & 3));
    h[4] = (unsigned char)((fl >> 3) & 0xFF);
    h[5] = (unsigned char)(((fl & 7) << 5) | 0x1F);
    h[6] = 0xFC;
    return 0;
}
/* ID3v2.4 tag (UTF-8 text frames) in front of the ADTS stream so Now Playing shows title/artist */
static int yt_id3_write(FILE *f, const char *title, const char *artist, const char *album)
{
    static const char *const FID[3] = { "TIT2", "TPE1", "TALB" };
    const char *val[3] = { title, artist, album };
    unsigned char frames[3 * (10 + 1 + 200)];
    size_t n = 0;
    for (int i = 0; i < 3; i++) {
        if (!val[i] || !val[i][0]) continue;
        size_t tl = strlen(val[i]);
        if (tl > 190) tl = 190;
        while (tl > 0 && ((unsigned char)val[i][tl] & 0xC0) == 0x80) tl--;
        if (tl == 0) continue;
        unsigned char *h = frames + n;
        memcpy(h, FID[i], 4);
        size_t sz = tl + 1;
        h[4] = (unsigned char)((sz >> 21) & 0x7f); h[5] = (unsigned char)((sz >> 14) & 0x7f);
        h[6] = (unsigned char)((sz >> 7) & 0x7f);  h[7] = (unsigned char)(sz & 0x7f);
        h[8] = 0; h[9] = 0;
        h[10] = 0x03;                              /* UTF-8 */
        for (size_t k = 0; k < tl; k++) h[11 + k] = (val[i][k] == '\r' || val[i][k] == '\n' || val[i][k] == '\t') ? ' ' : (unsigned char)val[i][k];
        n += 10 + sz;
    }
    if (n == 0) return 0;
    unsigned char hd[10] = { 'I', 'D', '3', 4, 0, 0, 0, 0, 0, 0 };
    hd[6] = (unsigned char)((n >> 21) & 0x7f); hd[7] = (unsigned char)((n >> 14) & 0x7f);
    hd[8] = (unsigned char)((n >> 7) & 0x7f);  hd[9] = (unsigned char)(n & 0x7f);
    if (fwrite(hd, 1, 10, f) != 10) return -1;
    if (fwrite(frames, 1, n, f) != n) return -1;
    return 0;
}
static unsigned long long yt_be64(const unsigned char *p)
{
    unsigned long long v = 0;
    for (int i = 0; i < 8; i++) v = (v << 8) | p[i];
    return v;
}
static unsigned yt_be32(const unsigned char *p)
{
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3];
}
/* remux a fragmented M4A (first audio track) to ADTS AAC with an optional ID3 tag. 0 ok. */
static int yt_remux_m4a_adts(const char *in_path, const char *out_path, const char *title, const char *artist, const char *album)
{
    FILE *fi = fopen(in_path, "rb"); if (!fi) return -1;
    fseeko(fi, 0, SEEK_END); long long fsz = ftello(fi);
    FILE *fo = fopen(out_path, "wb"); if (!fo) { fclose(fi); return -1; }
    if (yt_id3_write(fo, title, artist, album)) { fclose(fi); fclose(fo); unlink(out_path); return -1; }
    unsigned char asc[8]; int asc_n = 0, have_asc = 0, frames = 0, bad = 0;
    long long pos = 0;
    unsigned char sbuf[8192];
    while (pos + 8 <= fsz) {
        unsigned char h[16];
        if (fseeko(fi, (off_t)pos, SEEK_SET) || fread(h, 1, 8, fi) != 8) { bad = 1; break; }
        unsigned long long sz = yt_be32(h);
        int hdr = 8;
        if (sz == 1) {
            if (fread(h + 8, 1, 8, fi) != 8) { bad = 1; break; }
            sz = yt_be64(h + 8); hdr = 16;
        } else if (sz == 0) sz = (unsigned long long)(fsz - pos);
        if (sz < (unsigned long long)hdr || sz > (unsigned long long)(fsz - pos)) { bad = 1; break; }
        char typ[5]; memcpy(typ, h + 4, 4); typ[4] = 0;
        if (!strcmp(typ, "moov")) {
            if (sz > YT_MAX_BOX) { bad = 1; break; }
            unsigned char *m = malloc((size_t)sz);
            if (!m || fseeko(fi, (off_t)pos, SEEK_SET) || fread(m, 1, (size_t)sz, fi) != (size_t)sz) { free(m); bad = 1; break; }
            if (yt_get_asc(m + hdr, (size_t)sz - (size_t)hdr, asc, &asc_n) == 0) have_asc = 1;
            free(m);
        } else if (!strcmp(typ, "moof")) {
            if (!have_asc || sz > YT_MAX_BOX) { bad = 1; break; }
            unsigned char *m = malloc((size_t)sz);
            if (!m || fseeko(fi, (off_t)pos, SEEK_SET) || fread(m, 1, (size_t)sz, fi) != (size_t)sz) { free(m); bad = 1; break; }
            struct yt_bx mb = { m + hdr, (size_t)sz - (size_t)hdr, 0 };
            char bt[5]; const unsigned char *bd; size_t bl;
            while (yt_bx_next(&mb, bt, &bd, &bl)) {
                if (strcmp(bt, "traf")) continue;
                long long base = pos, dnext = pos + (long long)sz + 8;
                int def_size = 0, have_size = 0;
                struct yt_bx tb = { bd, bl, 0 };
                char tt[5]; const unsigned char *td; size_t tl;
                while (yt_bx_next(&tb, tt, &td, &tl)) {
                    if (!strcmp(tt, "tfhd")) {
                        if (tl < 8) { bad = 1; continue; }
                        unsigned fl = ((unsigned)td[1] << 16) | ((unsigned)td[2] << 8) | td[3];
                        size_t a = 8;
                        if (fl & 0x1) { if (a + 8 <= tl) { base = (long long)yt_be64(td + a); a += 8; } }
                        if (fl & 0x2) a += 4;
                        if (fl & 0x8) a += 4;
                        if (fl & 0x10) { if (a + 4 <= tl) { def_size = (int)yt_be32(td + a); have_size = def_size > 0; a += 4; } }
                        if (fl & 0x20) a += 4;
                    } else if (!strcmp(tt, "trun")) {
                        if (tl < 8) { bad = 1; continue; }
                        unsigned fl = ((unsigned)td[1] << 16) | ((unsigned)td[2] << 8) | td[3];
                        unsigned cnt = yt_be32(td + 4);
                        size_t a = 8;
                        long long data_off = 0; int has_off = 0;
                        if (fl & 0x1) {
                            if (a + 4 > tl) { bad = 1; break; }
                            data_off = (int)yt_be32(td + a);
                            has_off = 1; a += 4;
                        }
                        if (fl & 0x4) { if (a + 4 > tl) { bad = 1; break; } a += 4; }
                        long long dpos = has_off ? base + data_off : dnext;
                        if (dpos < 0 || dpos > fsz) { bad = 1; break; }
                        if (fseeko(fi, (off_t)dpos, SEEK_SET)) { bad = 1; break; }
                        int ok = 1;
                        for (unsigned i = 0; i < cnt; i++) {
                            if (fl & 0x100) { if (a + 4 > tl) { ok = 0; break; } a += 4; }
                            long long ssize = def_size;
                            if (fl & 0x200) {
                                if (a + 4 > tl) { ok = 0; break; }
                                ssize = (long long)yt_be32(td + a); a += 4;
                            }
                            if (fl & 0x400) { if (a + 4 > tl) { ok = 0; break; } a += 4; }
                            if (fl & 0x800) { if (a + 4 > tl) { ok = 0; break; } a += 4; }
                            if (ssize <= 0 || ssize > 8191 - 7) { ok = 0; break; }
                            if (i == 0 && (fl & 0x200) == 0 && !have_size) { ok = 0; break; }
                            unsigned char hdr7[7];
                            if (yt_adts_hdr(hdr7, asc, asc_n, (unsigned)ssize)) { ok = 0; break; }
                            if (fread(sbuf, 1, (size_t)ssize, fi) != (size_t)ssize) { ok = 0; break; }
                            if (fwrite(hdr7, 1, 7, fo) != 7 || fwrite(sbuf, 1, (size_t)ssize, fo) != (size_t)ssize) { ok = 0; break; }
                            dpos += ssize;
                            frames++;
                        }
                        if (!ok) { bad = 1; break; }
                        dnext = dpos;
                    }
                }
                if (bad) break;
            }
            free(m);
            if (bad) break;
        }
        pos += (long long)sz;
    }
    fclose(fi);
    int cerr = fclose(fo);
    if (!have_asc || bad || cerr || frames == 0) { unlink(out_path); return -1; }
    return 0;
}
