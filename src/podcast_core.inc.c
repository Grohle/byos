/* podcast_core.inc.c - Podcasts app: pure logic with no UI, so the host tests can include it
 * (tests/podcast_test.c). Needs freemusic_core.inc.c first (netxml.inc.c: fm_cpy, fm_strip_html,
 * fx_entities, fx_attr, fm_url_join, fm_url_ok; fj_* JSON reader; fm_safe_name, fm_urlenc, fm_hash).
 *   - a STREAMING XML reader (pd_xml_*): the feed is read in 8 KB chunks and never held whole in
 *     memory (feeds of 5-10 MB with 1000+ episodes exist); text kept per element is capped
 *   - RSS 2.0 / Atom feed -> show + episodes (iTunes, Media RSS and Atom enclosure links), at most
 *     `max` episodes kept: the newest by date (the oldest one is replaced when full), sorted newest
 *     first; RFC 822 and ISO 8601 dates, "h:mm:ss" / "m:ss" / seconds durations
 *   - directory answers: fyyd.de (search, "hot" by language) and gpodder.net (search), key-free
 *   - OPML import (streaming) and export
 *   - the stores: subscriptions (subs.tsv), per-episode state (state.tsv: position, played) and
 *     the per-show episode index (<id>.eps, the parsed feed as TSV)
 *   - file names on the card: SD/Podcasts/<show>/<yyyy-mm-dd> <title>.<ext>, the listening
 *     cache SD/Podcasts/.stream/<key>.<ext> (+ <key>.ok once complete)
 * Every name starts with pd_ / PD_. */
#ifndef PODCAST_CORE_INC
#define PODCAST_CORE_INC
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <time.h>

#define PD_MAXSUB 100            /* subscriptions */
#define PD_MAXEP 200             /* episodes kept per show (the newest) */
#define PD_TITLE 160
#define PD_URL 400
#define PD_DESC 480
#define PD_NST 2048              /* episode states kept (position / played) */
#define PD_UA "ByOS-Podcasts/1.0 (https://github.com/Grohle/hibyos)"

struct pd_ep {
    uint32_t key; int64_t date; int dur, order; int64_t size;
    char type[24], title[PD_TITLE], url[PD_URL], desc[PD_DESC];
};
struct pd_feed { char title[128], author[96], img[PD_URL], link[300], lang[12], desc[PD_DESC]; int items, atom, ok; };
struct pd_sub {
    uint32_t id; int nnew, neps, err;
    int64_t last_pub, seen_pub, checked;           /* newest episode, newest the user has seen, last refresh */
    char url[PD_URL], title[128], author[96], img[PD_URL];
};
struct pd_subs { int n; struct pd_sub s[PD_MAXSUB]; };
struct pd_dir { char title[128], author[96], url[PD_URL], img[PD_URL], lang[8]; int neps; };
enum { PDS_PLAYED = 1, PDS_STARTED = 2 };
struct pd_st { uint32_t key, pos, dur, t; uint8_t flags; };

static uint32_t pd_hash(const char *s) { uint32_t h = 2166136261u; while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; } return h ? h : 1; }
static uint32_t pd_hash2(const char *a, const char *b) { uint32_t h = 2166136261u; for (const char *s = a; *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; } h ^= '\n'; h *= 16777619u; for (const char *s = b; *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; } return h ? h : 1; }

/* ------------------------------------------------------------------ streaming XML reader */
/* SAX-like: start(name, tag) with the whole tag "<name a='x'>" (for fx_attr), end(name, text) with
 * the element's own text (CDATA unwrapped, entities decoded; capped at PD_XTXT bytes). Comments,
 * <?...?>, <!DOCTYPE [...]> are skipped; a tag longer than PD_XTAG is cut (its attributes too). */
#define PD_XTAG 1536
#define PD_XTXT 2048
enum { PX_TEXT, PX_TAG, PX_COMMENT, PX_CDATA, PX_DECL };
struct pd_xml {
    int st, tl, tx, brk; char q;
    char tag[PD_XTAG + 2], txt[PD_XTXT + 1], h[3];
    void (*on_start)(void *u, const char *name, const char *tag);
    void (*on_end)(void *u, const char *name, char *text);
    void *u;
};
static void pd_xml_init(struct pd_xml *x, void (*s)(void *, const char *, const char *), void (*e)(void *, const char *, char *), void *u)
{
    memset(x, 0, sizeof *x); x->on_start = s; x->on_end = e; x->u = u;
}
static void pd_xml_addtxt(struct pd_xml *x, char c) { if (x->tx < PD_XTXT) x->txt[x->tx++] = c == '\r' || c == '\n' || c == '\t' ? ' ' : c; }
static void pd_xml_name(const char *t, char *o, int cap)
{
    int k = 0; while (*t == '<' || *t == '/') t++;
    while (*t && !isspace((unsigned char)*t) && *t != '/' && *t != '>' && k < cap - 1) o[k++] = *t++;
    o[k] = 0;
}
static void pd_xml_tag_done(struct pd_xml *x)
{
    x->tag[x->tl] = '>'; x->tag[x->tl + 1] = 0;
    char name[64];
    if (x->tag[1] == '/') {
        pd_xml_name(x->tag, name, sizeof name);
        x->txt[x->tx] = 0;
        if (x->on_end) x->on_end(x->u, name, x->txt);
        x->tx = 0;
        return;
    }
    pd_xml_name(x->tag, name, sizeof name);
    int self = x->tl > 1 && x->tag[x->tl - 1] == '/';
    x->tx = 0;
    if (x->on_start) x->on_start(x->u, name, x->tag);
    if (self) { x->txt[0] = 0; if (x->on_end) x->on_end(x->u, name, x->txt); }
}
static void pd_xml_feed(struct pd_xml *x, const char *b, int n)
{
    for (int i = 0; i < n; i++) {
        char c = b[i];
        switch (x->st) {
        case PX_TEXT:
            if (c == '<') { x->st = PX_TAG; x->tl = 1; x->tag[0] = '<'; x->q = 0; }
            else pd_xml_addtxt(x, c);
            break;
        case PX_TAG:
            if (x->q) { if (c == x->q) x->q = 0; }
            else if (c == '"' || c == '\'') { if (x->tl > 1 && x->tag[1] != '!') x->q = c; }
            else if (c == '>') { x->st = PX_TEXT; if (x->tag[1] != '?' && x->tag[1] != '!') pd_xml_tag_done(x); break; }
            if (x->tl < PD_XTAG) x->tag[x->tl++] = c;
            if (x->tl == 4 && !memcmp(x->tag, "<!--", 4)) { x->st = PX_COMMENT; x->h[0] = x->h[1] = 0; }
            else if (x->tl == 9 && !memcmp(x->tag, "<![CDATA[", 9)) { x->st = PX_CDATA; x->h[0] = x->h[1] = 0; }
            else if (x->tl == 9 && !strncasecmp(x->tag, "<!DOCTYPE", 9)) { x->st = PX_DECL; x->brk = 0; }
            break;
        case PX_COMMENT:
            if (c == '>' && x->h[0] == '-' && x->h[1] == '-') { x->st = PX_TEXT; break; }
            x->h[0] = x->h[1]; x->h[1] = c;
            break;
        case PX_CDATA:
            if (c == '>' && x->h[0] == ']' && x->h[1] == ']') { if (x->tx >= 2) x->tx -= 2; x->st = PX_TEXT; break; }
            x->h[0] = x->h[1]; x->h[1] = c;
            if (c == '&') { pd_xml_addtxt(x, '&'); pd_xml_addtxt(x, 'a'); pd_xml_addtxt(x, 'm'); pd_xml_addtxt(x, 'p'); pd_xml_addtxt(x, ';'); }   /* decoded once later */
            else if (c == '<') { pd_xml_addtxt(x, '&'); pd_xml_addtxt(x, 'l'); pd_xml_addtxt(x, 't'); pd_xml_addtxt(x, ';'); }
            else pd_xml_addtxt(x, c);
            break;
        case PX_DECL:
            if (c == '[') x->brk++; else if (c == ']') x->brk--; else if (c == '>' && x->brk <= 0) x->st = PX_TEXT;
            break;
        }
    }
}
/* the text of an element as shown: entities decoded, HTML removed, spaces collapsed, cut at cap */
static void pd_clean(char *s, int cap)
{
    fx_entities(s);
    if (strstr(s, "</") || strstr(s, "<br") || strstr(s, "<p") || strstr(s, "<a ") || strstr(s, "/>")) fm_strip_html(s);   /* HTML show notes (not text like "<live>") */
    else { char *w = s; int sp = 1; for (char *p = s; *p; p++) { if (*p == ' ') { if (sp) continue; sp = 1; } else sp = 0; *w++ = *p; } while (w > s && w[-1] == ' ') w--; *w = 0; }
    if ((int)strlen(s) >= cap) s[cap - 1] = 0;
    fm_utf8_fix(s);
}

/* ------------------------------------------------------------------ dates and durations */
static int64_t pd_days(int y, int m, int d)              /* days since 1970-01-01 (proleptic Gregorian) */
{
    y -= m <= 2; int era = (y >= 0 ? y : y - 399) / 400; unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + doe - 719468;
}
static int pd_mon(const char *s)
{
    static const char *const M[] = { "jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec" };
    for (int i = 0; i < 12; i++) if (!strncasecmp(s, M[i], 3)) return i + 1;
    return 0;
}
/* "Wed, 02 Oct 2002 13:00:00 GMT" / "+0200" / "EST", "2 Oct 2002 13:00 PDT", "2003-12-13T18:30:02Z",
 * "2003-12-13T18:30:02.25+01:00", "2003-12-13" -> UTC seconds; 0 = not a date */
static int64_t pd_parse_date(const char *s)
{
    if (!s) return 0;
    while (*s == ' ') s++;
    int y = 0, mo = 0, d = 0, hh = 0, mi = 0, ss = 0, off = 0;
    if (isdigit((unsigned char)s[0]) && isdigit((unsigned char)s[1]) && isdigit((unsigned char)s[2]) && isdigit((unsigned char)s[3]) && s[4] == '-') {
        if (sscanf(s, "%4d-%2d-%2d", &y, &mo, &d) != 3) return 0;
        const char *t = s + 10;
        if (*t == 'T' || *t == ' ') {
            sscanf(t + 1, "%2d:%2d:%2d", &hh, &mi, &ss);
            t++; while (*t && (isdigit((unsigned char)*t) || *t == ':' || *t == '.')) t++;
            if (*t == '+' || *t == '-') { int oh = 0, om = 0; if (sscanf(t + 1, "%2d:%2d", &oh, &om) >= 1 || sscanf(t + 1, "%2d%2d", &oh, &om) >= 1) off = (oh * 60 + om) * (*t == '-' ? -1 : 1); }
        }
    } else {
        const char *p = s;
        if (isalpha((unsigned char)*p)) { while (*p && *p != ',' && *p != ' ') p++; while (*p == ',' || *p == ' ') p++; }   /* day of the week */
        char mon[16] = "", zone[16] = "";
        int n = sscanf(p, "%d %15s %d %d:%d:%d %15s", &d, mon, &y, &hh, &mi, &ss, zone);
        if (n < 3) return 0;
        if (n == 5 || (n >= 5 && !strchr(p, ':'))) ss = 0;
        if (n < 7) { const char *z = strrchr(p, ' '); if (z && n >= 5 && !isdigit((unsigned char)z[1]) && z[1] != '+' && z[1] != '-') snprintf(zone, sizeof zone, "%s", z + 1); else if (z && (z[1] == '+' || z[1] == '-')) snprintf(zone, sizeof zone, "%s", z + 1); }
        mo = pd_mon(mon); if (!mo) return 0;
        if (y < 100) y += y < 70 ? 2000 : 1900;
        if (zone[0] == '+' || zone[0] == '-') { int v = atoi(zone + 1); off = (v / 100 * 60 + v % 100) * (zone[0] == '-' ? -1 : 1); }
        else {
            static const struct { const char *z; int h; } Z[] = { { "EST", -5 }, { "EDT", -4 }, { "CST", -6 }, { "CDT", -5 }, { "MST", -7 }, { "MDT", -6 }, { "PST", -8 }, { "PDT", -7 }, { "CET", 1 }, { "CEST", 2 }, { "BST", 1 } };
            for (unsigned i = 0; i < sizeof Z / sizeof Z[0]; i++) if (!strcasecmp(zone, Z[i].z)) off = Z[i].h * 60;
        }
    }
    if (y < 1970 || y > 2200 || mo < 1 || mo > 12 || d < 1 || d > 31 || hh > 23 || mi > 59 || ss > 60) return 0;
    return pd_days(y, mo, d) * 86400 + hh * 3600 + mi * 60 + ss - off * 60;
}
/* "1:02:03", "62:03", "3723", "3723.5" -> seconds (0 unknown) */
static int pd_parse_dur(const char *s)
{
    if (!s) return 0;
    while (*s == ' ') s++;
    if (!isdigit((unsigned char)*s)) return 0;
    long t = 0; const char *p = s;
    for (;;) { t = t * 60 + atol(p); p = strchr(p, ':'); if (!p) break; p++; }
    return t > 0 && t < 100 * 3600 ? (int)t : 0;
}
static void pd_ymd(int64_t t, char *o, int cap)
{
    if (t <= 0) { snprintf(o, cap, "0000-00-00"); return; }
    time_t tt = (time_t)t; struct tm tm; gmtime_r(&tt, &tm);
    snprintf(o, cap, "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

/* ------------------------------------------------------------------ feed */
static int pd_audio_type(const char *type, const char *url)
{
    if (type && *type) {
        if (!strncasecmp(type, "audio/", 6)) return 1;
        if (!strncasecmp(type, "video/", 6) || !strncasecmp(type, "image/", 6) || !strncasecmp(type, "text/", 5) || strstr(type, "html")) return 0;
    }
    char p[PD_URL]; snprintf(p, sizeof p, "%s", url ? url : ""); p[strcspn(p, "?#")] = 0;
    const char *d = strrchr(p, '.'), *sl = strrchr(p, '/');
    if (!d || (sl && d < sl)) return type && *type ? 0 : 1;          /* no extension and no type: give it a try */
    static const char *const E[] = { ".mp3", ".m4a", ".aac", ".ogg", ".oga", ".opus", ".flac", ".wav", ".mp2", ".m4b" };
    for (unsigned i = 0; i < sizeof E / sizeof E[0]; i++) if (!strcasecmp(d, E[i])) return 1;
    return 0;
}
/* extension of the episode's file (from the URL, else from the type) */
static const char *pd_ext(const char *type, const char *url)
{
    char p[PD_URL]; snprintf(p, sizeof p, "%s", url ? url : ""); p[strcspn(p, "?#")] = 0;
    const char *d = strrchr(p, '.'), *sl = strrchr(p, '/');
    static const char *const E[] = { "mp3", "m4a", "aac", "ogg", "oga", "opus", "flac", "wav", "mp2", "m4b" };
    if (d && (!sl || d > sl)) for (unsigned i = 0; i < sizeof E / sizeof E[0]; i++) if (!strcasecmp(d + 1, E[i])) return E[i];
    if (type) {
        if (strcasestr(type, "mp4") || strcasestr(type, "m4a") || strcasestr(type, "x-m4b")) return "m4a";
        if (strcasestr(type, "aac")) return "aac";
        if (strcasestr(type, "ogg") || strcasestr(type, "vorbis")) return "ogg";
        if (strcasestr(type, "opus")) return "opus";
        if (strcasestr(type, "flac")) return "flac";
        if (strcasestr(type, "wav")) return "wav";
    }
    return "mp3";
}
/* can the player follow the file while it is still being written? (MP3 / ADTS: yes; MP4 keeps
 * its index at the end, Ogg/FLAC unknown: those are downloaded whole before playing) */
static int pd_streamable(const struct pd_ep *e) { const char *x = pd_ext(e->type, e->url); return !strcmp(x, "mp3") || !strcmp(x, "aac") || !strcmp(x, "mp2"); }

struct pd_fp {
    struct pd_feed *f; struct pd_ep *eps; int max, n, seq; const char *url;
    int root, item, image, author, owner, got_title, got_link, desc_rank, date_rank;
    struct pd_ep cur; char guid[300], murl[PD_URL], mtype[24]; int64_t msize; int mdur;
};
static void pd_fp_start(void *u, const char *name, const char *tag)
{
    struct pd_fp *p = u; const char *e = tag + strlen(tag);
    if (!strcasecmp(name, "item") || !strcasecmp(name, "entry")) {
        p->item = 1; memset(&p->cur, 0, sizeof p->cur); p->guid[0] = p->murl[0] = p->mtype[0] = 0; p->msize = 0; p->mdur = 0; p->desc_rank = 99; p->date_rank = 99;
        if (!strcasecmp(name, "entry")) p->f->atom = 1;
        return;
    }
    if (!strcasecmp(name, "feed")) p->f->atom = 1;
    if (!strcasecmp(name, "rss") || !strcasecmp(name, "feed") || !strcasecmp(name, "channel") || !strcasecmp(name, "rdf:RDF")) p->root = 1;
    if (!p->item) {
        if (!strcasecmp(name, "image") && !strchr(tag, '=')) p->image = 1;
        else if (!strcasecmp(name, "author")) p->author = 1;
        else if (!strcasecmp(name, "itunes:owner")) p->owner = 1;
        else if (!strcasecmp(name, "itunes:image") && !p->f->img[0]) { char h[PD_URL]; if (fx_attr(tag, e, "href", h, sizeof h)) fm_url_join(p->url, h, p->f->img, sizeof p->f->img); }
        else if (!strcasecmp(name, "link") && p->f->atom && !p->got_link) {
            char rel[24], h[300]; fx_attr(tag, e, "rel", rel, sizeof rel);
            if ((!rel[0] || !strcasecmp(rel, "alternate")) && fx_attr(tag, e, "href", h, sizeof h)) { fm_url_join(p->url, h, p->f->link, sizeof p->f->link); p->got_link = 1; }
        }
        return;
    }
    /* in an episode: its audio */
    int enc = !strcasecmp(name, "enclosure"), alink = !strcasecmp(name, "link"), media = !strcasecmp(name, "media:content");
    if (!enc && !alink && !media) return;
    char uu[PD_URL], ty[24] = "", ln[24] = "", du[16] = "";
    if (alink) { char rel[24]; fx_attr(tag, e, "rel", rel, sizeof rel); if (strcasecmp(rel, "enclosure") || !fx_attr(tag, e, "href", uu, sizeof uu)) return; }
    else if (!fx_attr(tag, e, "url", uu, sizeof uu)) return;
    fx_attr(tag, e, "type", ty, sizeof ty);
    if (!fx_attr(tag, e, "length", ln, sizeof ln)) fx_attr(tag, e, "fileSize", ln, sizeof ln);
    if (media) fx_attr(tag, e, "duration", du, sizeof du);
    char ab[PD_URL]; fm_url_join(p->url, uu, ab, sizeof ab);
    if (!fm_url_ok(ab) || !pd_audio_type(ty, ab)) return;
    if (media) { if (!p->murl[0]) { fm_cpy(p->murl, sizeof p->murl, ab); fm_cpy(p->mtype, sizeof p->mtype, ty); p->msize = atoll(ln); p->mdur = pd_parse_dur(du); } return; }
    if (p->cur.url[0]) return;                                    /* the first audio enclosure */
    fm_cpy(p->cur.url, sizeof p->cur.url, ab); fm_cpy(p->cur.type, sizeof p->cur.type, ty); p->cur.size = atoll(ln);
}
static void pd_fp_add(struct pd_fp *p)
{
    struct pd_ep *c = &p->cur;
    if (!c->url[0] && p->murl[0]) { fm_cpy(c->url, sizeof c->url, p->murl); fm_cpy(c->type, sizeof c->type, p->mtype); c->size = p->msize; }
    if (!c->dur && p->mdur) c->dur = p->mdur;
    p->f->items++;
    if (!c->url[0]) return;                                       /* text post or video: not an episode we can play */
    if (!c->title[0]) { const char *b = strrchr(c->url, '/'); fm_cpy(c->title, sizeof c->title, b ? b + 1 : c->url); }
    c->key = pd_hash2(p->url ? p->url : "", p->guid[0] ? p->guid : c->url);
    c->order = p->seq++;
    for (int i = 0; i < p->n; i++) if (p->eps[i].key == c->key) return;   /* the same episode twice */
    if (p->n < p->max) { p->eps[p->n++] = *c; return; }
    int old = 0;                                                  /* full: the newest win */
    for (int i = 1; i < p->n; i++) if (p->eps[i].date < p->eps[old].date || (p->eps[i].date == p->eps[old].date && p->eps[i].order > p->eps[old].order)) old = i;
    if (c->date > p->eps[old].date) p->eps[old] = *c;
}
static void pd_fp_end(void *u, const char *name, char *t)
{
    struct pd_fp *p = u;
    if (p->item) {
        if (!strcasecmp(name, "item") || !strcasecmp(name, "entry")) { pd_fp_add(p); p->item = 0; return; }
        struct pd_ep *c = &p->cur;
        if (!strcasecmp(name, "title")) { if (!c->title[0]) { pd_clean(t, PD_TITLE); fm_cpy(c->title, sizeof c->title, t); } }
        else if (!strcasecmp(name, "guid") || (p->f->atom && !strcasecmp(name, "id"))) { pd_clean(t, sizeof p->guid); fm_cpy(p->guid, sizeof p->guid, t); }
        else if (!strcasecmp(name, "itunes:duration")) { c->dur = pd_parse_dur(t); }
        else {
            static const char *const DN[] = { "pubDate", "published", "dc:date", "updated" };
            for (int r = 0; r < 4; r++) if (!strcasecmp(name, DN[r]) && r < p->date_rank) { int64_t d = pd_parse_date(t); if (d) { c->date = d; p->date_rank = r; } }
            static const char *const SN[] = { "itunes:summary", "description", "summary", "content:encoded", "content", "itunes:subtitle" };
            for (int r = 0; r < 6; r++) if (!strcasecmp(name, SN[r]) && r < p->desc_rank) { pd_clean(t, PD_DESC); if (t[0]) { fm_cpy(c->desc, sizeof c->desc, t); p->desc_rank = r; } }
        }
        return;
    }
    struct pd_feed *f = p->f;
    if (!strcasecmp(name, "image")) { p->image = 0; return; }
    if (!strcasecmp(name, "author")) { if (p->author && !f->author[0] && !strchr(t, '@')) { pd_clean(t, sizeof f->author); fm_cpy(f->author, sizeof f->author, t); } p->author = 0; return; }
    if (!strcasecmp(name, "itunes:owner")) { p->owner = 0; return; }
    if (p->image) { if (!strcasecmp(name, "url") && !f->img[0]) { pd_clean(t, PD_URL); fm_url_join(p->url, t, f->img, sizeof f->img); } return; }
    if (p->owner) return;
    if (!strcasecmp(name, "title")) { if (!p->got_title) { pd_clean(t, sizeof f->title); fm_cpy(f->title, sizeof f->title, t); p->got_title = 1; } }
    else if (!strcasecmp(name, "itunes:author") || (p->author && !strcasecmp(name, "name"))) { pd_clean(t, sizeof f->author); if (t[0]) fm_cpy(f->author, sizeof f->author, t); }
    else if ((!strcasecmp(name, "managingEditor") || !strcasecmp(name, "dc:creator")) && !f->author[0]) { pd_clean(t, sizeof f->author); char *par = strchr(t, '('); if (par && strchr(par, ')')) { *strchr(par, ')') = 0; memmove(t, par + 1, strlen(par)); } fm_cpy(f->author, sizeof f->author, t); }
    else if (!strcasecmp(name, "itunes:summary") || ((!strcasecmp(name, "description") || !strcasecmp(name, "subtitle")) && !f->desc[0])) { pd_clean(t, PD_DESC); if (t[0]) fm_cpy(f->desc, sizeof f->desc, t); }
    else if ((!strcasecmp(name, "logo") || !strcasecmp(name, "icon")) && !f->img[0]) { pd_clean(t, PD_URL); fm_url_join(p->url, t, f->img, sizeof f->img); }
    else if (!strcasecmp(name, "link") && !f->atom && !p->got_link) { pd_clean(t, 300); fm_url_join(p->url, t, f->link, sizeof f->link); p->got_link = 1; }
    else if (!strcasecmp(name, "language") && !f->lang[0]) { pd_clean(t, sizeof f->lang); fm_cpy(f->lang, sizeof f->lang, t); }
    else if (!strcasecmp(name, "channel") || !strcasecmp(name, "feed")) f->ok = 1;
}
static int pd_ep_cmp(const void *a, const void *b)
{
    const struct pd_ep *x = a, *y = b;
    if (x->date != y->date) return x->date < y->date ? 1 : -1;
    return x->order - y->order;
}
/* parse a feed read in chunks by `rd` (returns bytes, 0 at the end); feed_url keys the episodes
 * and resolves relative links. Returns the number of episodes kept (newest first), -1 if it is
 * not an RSS/Atom feed. Memory: the reader (~4 KB) + eps[max]; never the whole file. */
static int pd_feed_parse(int (*rd)(void *h, char *b, int n), void *h, const char *feed_url, struct pd_feed *f, struct pd_ep *eps, int max)
{
    struct pd_xml *x = malloc(sizeof *x); struct pd_fp *p = malloc(sizeof *p);
    if (!x || !p) { free(x); free(p); return -1; }
    memset(f, 0, sizeof *f); memset(p, 0, sizeof *p);
    p->f = f; p->eps = eps; p->max = max; p->url = feed_url;
    pd_xml_init(x, pd_fp_start, pd_fp_end, p);
    char b[8192]; int n;
    while ((n = rd(h, b, sizeof b)) > 0) pd_xml_feed(x, b, n);
    if (p->item) pd_fp_add(p);                                    /* truncated file: keep what came */
    int ok = p->root && (f->ok || f->title[0] || p->n || f->items), ne = p->n;
    if (ok && !f->title[0] && feed_url) fm_url_host(feed_url, f->title, sizeof f->title);
    free(x); free(p);
    if (!ok) return -1;
    qsort(eps, (size_t)ne, sizeof *eps, pd_ep_cmp);
    f->ok = 1;
    return ne;
}
static int pd_rd_file(void *h, char *b, int n) { return (int)fread(b, 1, (size_t)n, (FILE *)h); }
struct pd_mem { const char *p; int n, off; };
static int pd_rd_mem(void *h, char *b, int n) { struct pd_mem *m = h; int k = m->n - m->off < n ? m->n - m->off : n; memcpy(b, m->p + m->off, (size_t)k); m->off += k; return k; }
static int pd_feed_parse_path(const char *path, const char *url, struct pd_feed *f, struct pd_ep *eps, int max)
{
    FILE *fp = fopen(path, "rb"); if (!fp) return -1;
    int n = pd_feed_parse(pd_rd_file, fp, url, f, eps, max);
    fclose(fp);
    return n;
}

/* ------------------------------------------------------------------ OPML */
struct pd_op { void (*cb)(void *u, const char *url, const char *title); void *u; int n; const char *base; };
static void pd_op_start(void *u, const char *name, const char *tag)
{
    struct pd_op *o = u; if (strcasecmp(name, "outline")) return;
    const char *e = tag + strlen(tag); char x[PD_URL], ab[PD_URL], t[128];
    if (!fx_attr(tag, e, "xmlUrl", x, sizeof x) || !x[0]) return;
    fm_url_join(o->base ? o->base : "", x, ab, sizeof ab);
    if (!fm_url_ok(ab)) { if (!fm_url_ok(x)) return; fm_cpy(ab, sizeof ab, x); }
    if (!fx_attr(tag, e, "title", t, sizeof t) || !t[0]) fx_attr(tag, e, "text", t, sizeof t);
    o->n++; if (o->cb) o->cb(o->u, ab, t);
}
/* every <outline xmlUrl> (nested folders too); returns how many, -1 if the file cannot be read */
static int pd_opml_read(const char *path, void (*cb)(void *u, const char *url, const char *title), void *u)
{
    FILE *fp = fopen(path, "rb"); if (!fp) return -1;
    struct pd_xml *x = malloc(sizeof *x); if (!x) { fclose(fp); return -1; }
    struct pd_op o = { cb, u, 0, 0 };
    pd_xml_init(x, pd_op_start, 0, &o);
    char b[4096]; int n; while ((n = (int)fread(b, 1, sizeof b, fp)) > 0) pd_xml_feed(x, b, n);
    fclose(fp); free(x);
    return o.n;
}
static void pd_xml_esc(FILE *f, const char *s)
{
    for (; *s; s++) { if (*s == '&') fputs("&amp;", f); else if (*s == '<') fputs("&lt;", f); else if (*s == '>') fputs("&gt;", f); else if (*s == '"') fputs("&quot;", f); else fputc(*s, f); }
}
static int pd_opml_write(const char *path, const struct pd_subs *S)
{
    char tmp[600]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb"); if (!f) return -1;
    fputs("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<opml version=\"2.0\">\n  <head><title>ByOS Podcasts</title></head>\n  <body>\n", f);
    for (int i = 0; i < S->n; i++) {
        fputs("    <outline type=\"rss\" text=\"", f); pd_xml_esc(f, S->s[i].title); fputs("\" title=\"", f); pd_xml_esc(f, S->s[i].title);
        fputs("\" xmlUrl=\"", f); pd_xml_esc(f, S->s[i].url); fputs("\"/>\n", f);
    }
    fputs("  </body>\n</opml>\n", f);
    int bad = ferror(f); if (fclose(f) || bad) { remove(tmp); return -1; }
    return rename(tmp, path) ? -1 : S->n;
}

/* ------------------------------------------------------------------ directory (fyyd.de, gpodder.net) */
/* fyyd.de: public read API, no key (search, "hot" lists by language); gpodder.net: search, no key,
 * used when fyyd fails or finds nothing. (iTunes Search: its terms limit it to promoting Apple's
 * store; Podcast Index: needs a key.) The tests point these at a local server. */
static const char *pd_fyyd_base = "https://api.fyyd.de/0.2", *pd_gpodder_base = "https://gpodder.net";
static void pd_fyyd_search_url(const char *q, char *o, int n) { char e[300]; fm_urlenc(q, e, sizeof e); snprintf(o, n, "%s/search/podcast?term=%s&count=40", pd_fyyd_base, e); }
static void pd_fyyd_hot_url(const char *lang, char *o, int n)
{
    if (lang && *lang) snprintf(o, n, "%s/feature/podcast/hot?language=%s&count=40", pd_fyyd_base, lang);
    else snprintf(o, n, "%s/feature/podcast/hot?count=40", pd_fyyd_base);
}
static void pd_gpodder_search_url(const char *q, char *o, int n) { char e[300]; fm_urlenc(q, e, sizeof e); snprintf(o, n, "%s/search.json?q=%s", pd_gpodder_base, e); }
static void pd_dir_fix(struct pd_dir *d)
{
    pd_clean(d->title, sizeof d->title); pd_clean(d->author, sizeof d->author);
    char *par = strchr(d->author, '('); if (par && par > d->author && strchr(d->author, '@')) { while (par > d->author && par[-1] == ' ') par--; *par = 0; }
    if (!d->author[0]) fm_url_host(d->url, d->author, sizeof d->author);
}
/* fyyd: {"status":1,"data":[{"title","author","xmlURL","smallImageURL","imgURL","language","episode_count"}]} */
static int pd_dir_parse_fyyd(const char *js, struct pd_dir *o, int max)
{
    const char *d = fj_get(js, "data"); if (!d) return -1;
    int n = 0;
    for (const char *it = fj_first(d); it && n < max; it = fj_next(it)) {
        struct pd_dir *x = &o[n]; memset(x, 0, sizeof *x);
        fj_gs(it, "xmlURL", x->url, sizeof x->url);
        if (!fm_url_ok(x->url)) continue;
        fj_gs(it, "title", x->title, sizeof x->title); fj_gs(it, "author", x->author, sizeof x->author);
        fj_gs(it, "smallImageURL", x->img, sizeof x->img); if (!x->img[0]) fj_gs(it, "imgURL", x->img, sizeof x->img);
        fj_gs(it, "language", x->lang, sizeof x->lang); x->neps = (int)fj_gl(it, "episode_count");
        pd_dir_fix(x);
        if (!x->title[0]) continue;
        int dup = 0; for (int k = 0; k < n; k++) dup |= !strcmp(o[k].url, x->url);
        if (!dup) n++;
    }
    return n;
}
/* gpodder.net: [{"url","title","author","logo_url","scaled_logo_url","subscribers"}] */
static int pd_dir_parse_gpodder(const char *js, struct pd_dir *o, int max)
{
    const char *a = fj_w(js); if (!a || *a != '[') return -1;
    int n = 0;
    for (const char *it = fj_first(a); it && n < max; it = fj_next(it)) {
        struct pd_dir *x = &o[n]; memset(x, 0, sizeof *x);
        fj_gs(it, "url", x->url, sizeof x->url);
        if (!fm_url_ok(x->url)) continue;
        fj_gs(it, "title", x->title, sizeof x->title); fj_gs(it, "author", x->author, sizeof x->author);
        fj_gs(it, "scaled_logo_url", x->img, sizeof x->img); if (!x->img[0]) fj_gs(it, "logo_url", x->img, sizeof x->img);
        pd_dir_fix(x);
        if (!x->title[0]) continue;
        int dup = 0; for (int k = 0; k < n; k++) dup |= !strcmp(o[k].url, x->url);
        if (!dup) n++;
    }
    return n;
}
/* what the user typed as a feed address: "feed://", "itpc://", "pcast://", missing scheme */
static int pd_url_norm(const char *in, char *o, int cap)
{
    char t[PD_URL]; fm_cpy(t, sizeof t, in); fm_trim(t);
    const char *p = t;
    static const char *const P[] = { "feed://", "itpc://", "pcast://", "podcast://" };
    for (unsigned i = 0; i < sizeof P / sizeof P[0]; i++) if (!strncasecmp(p, P[i], strlen(P[i]))) { snprintf(o, cap, "https://%s", p + strlen(P[i])); return fm_url_ok(o) ? 0 : -1; }
    if (!strncasecmp(p, "feed:", 5)) p += 5;
    if (!strstr(p, "://")) snprintf(o, cap, "https://%s", p); else fm_cpy(o, cap, p);
    return fm_url_ok(o) && strchr(o + 8, '.') ? 0 : -1;
}

/* ------------------------------------------------------------------ TSV helpers */
static void pd_tsv(FILE *f, const char *s, int last) { for (; *s; s++) fputc(*s == '\t' || *s == '\n' || *s == '\r' ? ' ' : *s, f); fputc(last ? '\n' : '\t', f); }
static int pd_split(char *l, char **fl, int max)
{
    int n = 0; fl[n++] = l;
    for (char *p = l; *p && n < max; p++) if (*p == '\t') { *p = 0; fl[n++] = p + 1; }
    l[strcspn(l, "\r\n")] = 0;
    for (int i = 0; i < n; i++) fl[i][strcspn(fl[i], "\r\n")] = 0;
    return n;
}
static int pd_save_atomic(const char *path, void (*w)(FILE *f, const void *u), const void *u)
{
    char tmp[600]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb"); if (!f) return -1;
    w(f, u);
    int bad = ferror(f); if (fclose(f) || bad) { remove(tmp); return -1; }
    return rename(tmp, path);
}

/* ------------------------------------------------------------------ subscriptions */
/* subs.tsv: id url title author img last_pub seen_pub checked nnew neps err */
static void pd_subs_w(FILE *f, const void *u)
{
    const struct pd_subs *S = u;
    fprintf(f, "#byos-podcasts 1\n");
    for (int i = 0; i < S->n; i++) {
        const struct pd_sub *s = &S->s[i];
        fprintf(f, "%08x\t", (unsigned)s->id); pd_tsv(f, s->url, 0); pd_tsv(f, s->title, 0); pd_tsv(f, s->author, 0); pd_tsv(f, s->img, 0);
        fprintf(f, "%lld\t%lld\t%lld\t%d\t%d\t%d\n", (long long)s->last_pub, (long long)s->seen_pub, (long long)s->checked, s->nnew, s->neps, s->err);
    }
}
static int pd_subs_save(const char *path, const struct pd_subs *S) { return pd_save_atomic(path, pd_subs_w, S); }
static int pd_subs_load(const char *path, struct pd_subs *S)
{
    S->n = 0;
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    char l[2048];
    while (fgets(l, sizeof l, f) && S->n < PD_MAXSUB) {
        if (l[0] == '#') continue;
        char *fl[12]; int k = pd_split(l, fl, 12);
        if (k < 11 || !fm_url_ok(fl[1])) continue;
        struct pd_sub *s = &S->s[S->n]; memset(s, 0, sizeof *s);
        fm_cpy(s->url, sizeof s->url, fl[1]); s->id = pd_hash(s->url);
        fm_cpy(s->title, sizeof s->title, fl[2]); fm_cpy(s->author, sizeof s->author, fl[3]); fm_cpy(s->img, sizeof s->img, fl[4]);
        s->last_pub = atoll(fl[5]); s->seen_pub = atoll(fl[6]); s->checked = atoll(fl[7]); s->nnew = atoi(fl[8]); s->neps = atoi(fl[9]); s->err = atoi(fl[10]);
        int dup = 0; for (int i = 0; i < S->n; i++) dup |= S->s[i].id == s->id;
        if (!dup) S->n++;
    }
    fclose(f);
    return S->n;
}
static int pd_sub_find(const struct pd_subs *S, uint32_t id) { for (int i = 0; i < S->n; i++) if (S->s[i].id == id) return i; return -1; }
/* add (or return the existing one); 0 when full */
static struct pd_sub *pd_sub_add(struct pd_subs *S, const char *url, const char *title, const char *author, const char *img)
{
    uint32_t id = pd_hash(url); int i = pd_sub_find(S, id);
    if (i >= 0) return &S->s[i];
    if (S->n >= PD_MAXSUB) return 0;
    struct pd_sub *s = &S->s[S->n++]; memset(s, 0, sizeof *s);
    s->id = id; fm_cpy(s->url, sizeof s->url, url);
    fm_cpy(s->title, sizeof s->title, title && *title ? title : url); fm_cpy(s->author, sizeof s->author, author ? author : ""); fm_cpy(s->img, sizeof s->img, img ? img : "");
    return s;
}
static void pd_sub_del(struct pd_subs *S, int i) { if (i < 0 || i >= S->n) return; memmove(&S->s[i], &S->s[i + 1], sizeof S->s[0] * (size_t)(S->n - i - 1)); S->n--; }
/* after a refresh: the show's details, its newest date and the count of new episodes (newer than
 * what the user had seen; a first refresh marks nothing new) */
static void pd_sub_update(struct pd_sub *s, const struct pd_feed *f, const struct pd_ep *eps, int n, int64_t now)
{
    if (f->title[0]) fm_cpy(s->title, sizeof s->title, f->title);
    if (f->author[0]) fm_cpy(s->author, sizeof s->author, f->author);
    if (f->img[0]) fm_cpy(s->img, sizeof s->img, f->img);
    int64_t newest = n > 0 ? eps[0].date : 0;
    if (!s->checked && !s->seen_pub) s->seen_pub = newest;
    s->nnew = 0; for (int i = 0; i < n; i++) if (eps[i].date > s->seen_pub) s->nnew++;
    s->last_pub = newest; s->neps = n; s->checked = now; s->err = 0;
}

/* ------------------------------------------------------------------ episode index (<id>.eps) */
/* line 1: "#feed" title author img link lang desc; then key date dur size type title url desc */
static int pd_index_write(const char *path, const struct pd_feed *f, const struct pd_ep *eps, int n)
{
    char tmp[600]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *o = fopen(tmp, "wb"); if (!o) return -1;
    fputs("#feed\t", o); pd_tsv(o, f->title, 0); pd_tsv(o, f->author, 0); pd_tsv(o, f->img, 0); pd_tsv(o, f->link, 0); pd_tsv(o, f->lang, 0); pd_tsv(o, f->desc, 1);
    for (int i = 0; i < n; i++) {
        const struct pd_ep *e = &eps[i];
        fprintf(o, "%08x\t%lld\t%d\t%lld\t", (unsigned)e->key, (long long)e->date, e->dur, (long long)e->size);
        pd_tsv(o, e->type, 0); pd_tsv(o, e->title, 0); pd_tsv(o, e->url, 0); pd_tsv(o, e->desc, 1);
    }
    int bad = ferror(o); if (fclose(o) || bad) { remove(tmp); return -1; }
    return rename(tmp, path);
}
/* the first `max` episodes (newest first); f may be 0. Returns the count, -1 if there is no index */
static int pd_index_read(const char *path, struct pd_feed *f, struct pd_ep *eps, int max)
{
    FILE *fp = fopen(path, "rb"); if (!fp) return -1;
    char *l = malloc(4096); if (!l) { fclose(fp); return -1; }
    int n = 0;
    if (f) memset(f, 0, sizeof *f);
    while (fgets(l, 4096, fp)) {
        char *fl[8]; int k = pd_split(l, fl, 8);
        if (!strcmp(fl[0], "#feed")) {
            if (f && k >= 7) { fm_cpy(f->title, sizeof f->title, fl[1]); fm_cpy(f->author, sizeof f->author, fl[2]); fm_cpy(f->img, sizeof f->img, fl[3]); fm_cpy(f->link, sizeof f->link, fl[4]); fm_cpy(f->lang, sizeof f->lang, fl[5]); fm_cpy(f->desc, sizeof f->desc, fl[6]); f->ok = 1; }
            continue;
        }
        if (n >= max) break;
        if (k < 8) continue;
        struct pd_ep *e = &eps[n]; memset(e, 0, sizeof *e);
        e->key = (uint32_t)strtoul(fl[0], 0, 16); e->date = atoll(fl[1]); e->dur = atoi(fl[2]); e->size = atoll(fl[3]); e->order = n;
        fm_cpy(e->type, sizeof e->type, fl[4]); fm_cpy(e->title, sizeof e->title, fl[5]); fm_cpy(e->url, sizeof e->url, fl[6]); fm_cpy(e->desc, sizeof e->desc, fl[7]);
        if (e->key && e->url[0]) n++;
    }
    free(l); fclose(fp);
    return n;
}

/* ------------------------------------------------------------------ episode state (state.tsv) */
/* open addressing on the key; the oldest finished entries make room when it fills up */
struct pd_states { int n; struct pd_st t[PD_NST]; };
static struct pd_st *pd_st_get(struct pd_states *S, uint32_t key, int create)
{
    if (!key) return 0;
    unsigned i = key & (PD_NST - 1);
    for (int k = 0; k < PD_NST; k++, i = (i + 1) & (PD_NST - 1)) {
        if (S->t[i].key == key) return &S->t[i];
        if (!S->t[i].key) {
            if (!create) return 0;
            if (S->n >= PD_NST * 3 / 4) return 0;                  /* the caller prunes and retries */
            S->t[i] = (struct pd_st){ key, 0, 0, 0, 0 }; S->n++;
            return &S->t[i];
        }
    }
    return 0;
}
static void pd_st_rebuild(struct pd_states *S, int keep_newest)
{
    struct pd_st *old = malloc(sizeof S->t); if (!old) return;
    memcpy(old, S->t, sizeof S->t);
    /* keep the newest `keep_newest` (by time touched) */
    uint32_t cut = 0;
    if (S->n > keep_newest) {
        uint32_t *ts = malloc(sizeof(uint32_t) * PD_NST); int m = 0;
        if (ts) { for (int i = 0; i < PD_NST; i++) if (old[i].key) ts[m++] = old[i].t;
                  for (int a = 0; a < m; a++) for (int b = a + 1; b < m; b++) if (ts[b] > ts[a]) { uint32_t x = ts[a]; ts[a] = ts[b]; ts[b] = x; }
                  cut = ts[keep_newest - 1]; free(ts); }
    }
    memset(S->t, 0, sizeof S->t); S->n = 0;
    for (int i = 0; i < PD_NST; i++) if (old[i].key && old[i].t >= cut && S->n < keep_newest) { struct pd_st *d = pd_st_get(S, old[i].key, 1); if (d) *d = old[i]; }
    free(old);
}
static struct pd_st *pd_st_put(struct pd_states *S, uint32_t key, uint32_t now)
{
    struct pd_st *s = pd_st_get(S, key, 1);
    if (!s) { pd_st_rebuild(S, PD_NST / 2); s = pd_st_get(S, key, 1); }
    if (s) s->t = now;
    return s;
}
static void pd_st_w(FILE *f, const void *u)
{
    const struct pd_states *S = u;
    for (int i = 0; i < PD_NST; i++) if (S->t[i].key) fprintf(f, "%08x\t%u\t%u\t%u\t%u\n", (unsigned)S->t[i].key, S->t[i].flags, S->t[i].pos, S->t[i].dur, S->t[i].t);
}
static int pd_st_save(const char *path, const struct pd_states *S) { return pd_save_atomic(path, pd_st_w, S); }
static int pd_st_load(const char *path, struct pd_states *S)
{
    memset(S, 0, sizeof *S);
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    char l[128];
    while (fgets(l, sizeof l, f)) {
        unsigned k, fl, pos, dur, t;
        if (sscanf(l, "%x %u %u %u %u", &k, &fl, &pos, &dur, &t) != 5 || !k) continue;
        struct pd_st *s = pd_st_get(S, k, 1); if (!s) break;
        s->flags = (uint8_t)fl; s->pos = pos; s->dur = dur; s->t = t;
    }
    fclose(f);
    return S->n;
}
/* a position near the end counts as played (iOS: the last ~30 s / 95 %) */
static int pd_is_done(int pos_s, int dur_s) { return dur_s > 0 && (pos_s >= dur_s - 30 || pos_s >= dur_s * 95 / 100); }

/* ------------------------------------------------------------------ files on the card */
static void pd_show_dir(const char *root, const char *show, char *o, int n)
{
    char s[72]; fm_safe_name(show && *show ? show : "Podcast", s, sizeof s);
    snprintf(o, n, "%s/Podcasts/%s", root, s);
}
static void pd_ep_path(const char *root, const char *show, const struct pd_ep *e, char *o, int n)
{
    char d[400], day[16], t[90]; pd_show_dir(root, show, d, sizeof d); pd_ymd(e->date, day, sizeof day);
    fm_safe_name(e->title, t, sizeof t);
    snprintf(o, n, "%s/%s %s.%s", d, day, t, pd_ext(e->type, e->url));
}
static void pd_stream_path(const char *root, const struct pd_ep *e, char *o, int n) { snprintf(o, n, "%s/Podcasts/.stream/%08x.%s", root, (unsigned)e->key, pd_ext(e->type, e->url)); }
static void pd_stream_mark(const char *root, uint32_t key, char *o, int n) { snprintf(o, n, "%s/Podcasts/.stream/%08x.ok", root, (unsigned)key); }
/* bytes that must be on the card before the player opens a file that is still growing: 30 s of
 * audio past where it starts (the engine stops if it reaches the end; the radio needed 15 s) */
static long long pd_stream_lead(long long size, int dur, int pos_s)
{
    long long bps = size > 0 && dur > 0 ? size / dur : 24000;    /* unknown: 192 kbit/s, to be safe */
    if (bps < 4000) bps = 4000;
    if (bps > 200000) bps = 200000;
    long long need = bps * (pos_s + 30) + 65536;
    return need < (1 << 20) ? 1 << 20 : need;
}
#endif
