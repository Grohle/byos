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
 * used when fyyd fails or finds nothing. Apple's directory below (pd_itunes_*); Podcast Index needs a
 * key. The tests point these at a local server. */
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
/* ------------------------------------------------------------------ text folding (search) */
/* lower case without accents: ASCII, Latin-1, Latin Extended-A, Greek and Cyrillic capitals; other
 * characters (CJK, Thai...) are copied as they are. Returns the length. */
static int pd_fold(const char *s, char *o, int cap)
{
    static const char L1[] = "aaaaaaaceeeeiiiidnooooo ouuuuyts" "aaaaaaaceeeeiiiidnooooo ouuuuyty";   /* U+00C0..U+00FF */
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p && n < cap - 4) {
        unsigned c = *p;
        if (c < 0x80) { o[n++] = (char)tolower((int)c); p++; continue; }
        unsigned cp = 0; int k = 0;
        if ((c & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) { cp = ((c & 0x1F) << 6) | (p[1] & 0x3F); k = 2; }
        if (k == 2 && cp >= 0xC0 && cp <= 0xFF && L1[cp - 0xC0] != ' ') { o[n++] = L1[cp - 0xC0]; p += 2; continue; }
        if (k == 2 && cp >= 0x100 && cp <= 0x17F) {           /* Latin Extended-A: pairs, most map to the plain letter */
            static const char LA[] = "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkkllllllllllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
            o[n++] = cp - 0x100 < sizeof LA - 1 ? LA[cp - 0x100] : '?'; p += 2; continue;
        }
        if (k == 2 && cp >= 0x410 && cp <= 0x42F) cp += 0x20;   /* Cyrillic capitals */
        else if (k == 2 && cp >= 0x400 && cp <= 0x40F) cp += 0x50;
        else if (k == 2 && cp >= 0x391 && cp <= 0x3A9) cp += 0x20;   /* Greek */
        if (k == 2) { o[n++] = (char)(0xC0 | (cp >> 6)); o[n++] = (char)(0x80 | (cp & 0x3F)); p += 2; continue; }
        o[n++] = (char)c; p++;
    }
    o[n] = 0;
    return n;
}

/* ------------------------------------------------------------------ the catalog that ships with ByOS */
/* shell/podcasts/catalog.tsv (tools/podcast_catalog.py): "#byos-podcasts 1 date rows", then
 * "title author lang cat feed image" rows, ranked per language. Read whole (~140 KB) while the app
 * is open; search and lists are in memory, at once and without Wi-Fi. */
#define PD_CATMAX 2000
struct pd_cate { const char *t, *a, *u, *img, *f; char lang[4]; char cat; uint16_t rk; };
struct pd_cat { char *buf, *fold; int n; struct pd_cate *e; char date[12]; };
static void pd_cat_free(struct pd_cat *c) { free(c->buf); free(c->fold); free(c->e); memset(c, 0, sizeof *c); }
static int pd_cat_parse(char *buf, long len, struct pd_cat *c)
{
    memset(c, 0, sizeof *c);
    if (strncmp(buf, "#byos-podcasts\t", 15)) return -1;
    int lines = 0; for (long i = 0; i < len; i++) lines += buf[i] == '\n';
    if (lines > PD_CATMAX + 1) lines = PD_CATMAX + 1;
    c->e = calloc((size_t)lines + 1, sizeof *c->e); c->fold = malloc((size_t)len + 16);
    if (!c->e || !c->fold) { free(c->e); free(c->fold); c->e = 0; c->fold = 0; return -1; }
    c->buf = buf;
    char *fp = c->fold, *fe = c->fold + len + 16;
    int rk[16] = { 0 }; char rl[16][4] = { { 0 } }; int nl = 0;
    char *p = buf, *end = buf + len;
    { char *nl0 = memchr(p, '\n', (size_t)(end - p)); if (!nl0) return -1; *nl0 = 0; char *t = p; for (int k = 0; k < 2 && t; k++) t = strchr(t + 1, '\t'); if (t) fm_cpy(c->date, sizeof c->date, t + 1); char *tt = strchr(c->date, '\t'); if (tt) *tt = 0; p = nl0 + 1; }
    while (p < end && c->n < lines) {
        char *nlp = memchr(p, '\n', (size_t)(end - p)); if (!nlp) nlp = end; *nlp = 0;
        char *fl[6]; int k = 0; fl[k++] = p;
        for (char *q = p; *q && k < 6; q++) if (*q == '\t') { *q = 0; fl[k++] = q + 1; }
        p = nlp + 1;
        if (k < 6 || !fl[0][0] || strncmp(fl[4], "http", 4)) continue;
        struct pd_cate *e = &c->e[c->n];
        e->t = fl[0]; e->a = fl[1]; e->u = fl[4]; e->img = fl[5]; fm_cpy(e->lang, sizeof e->lang, fl[2]); e->cat = fl[3][0];
        int li = 0; while (li < nl && strcmp(rl[li], e->lang)) li++;
        if (li == nl && nl < 16) { fm_cpy(rl[nl], sizeof rl[nl], e->lang); nl++; }
        e->rk = (uint16_t)(li < 16 ? rk[li]++ : 9999);
        if (fe - fp < 8) break;
        e->f = fp; int m = pd_fold(e->t, fp, (int)(fe - fp)); fp += m; *fp++ = '\x01';
        m = pd_fold(e->a, fp, (int)(fe - fp)); fp += m + 1;
        c->n++;
    }
    return c->n;
}
static int pd_cat_load(const char *path, struct pd_cat *c)
{
    FILE *f = fopen(path, "rb"); memset(c, 0, sizeof *c); if (!f) return -1;
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
    char *b = n > 16 && n < (4L << 20) ? malloc((size_t)n + 1) : 0;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = 0; }
    fclose(f);
    if (!b) return -1;
    b[n] = 0;
    int r = pd_cat_parse(b, n, c);
    if (r <= 0) { if (c->buf != b) free(b); pd_cat_free(c); return -1; }
    return r;
}
/* "~221/<uuid>/<file>": Apple's 100 px artwork, rebuilt (the file keeps only what changes) */
static void pd_cat_img(const char *s, char *o, int n)
{
    if (s[0] != '~') { fm_cpy(o, n, s); return; }
    char a[400]; fm_cpy(a, sizeof a, s + 1);
    char *u = strchr(a, '/'); char *f = u ? strchr(u + 1, '/') : 0;
    if (!u || !f || f - u < 8) { *o = 0; return; }
    *u++ = 0; *f++ = 0;
    snprintf(o, n, "https://is1-ssl.mzstatic.com/image/thumb/Podcasts%s/v4/%.2s/%.2s/%.2s/%s/%s/100x100bb.jpg", a, u, u + 2, u + 4, u, f);
}
static void pd_cat_dir(const struct pd_cate *e, struct pd_dir *d)
{
    memset(d, 0, sizeof *d);
    fm_cpy(d->title, sizeof d->title, e->t); fm_cpy(d->author, sizeof d->author, e->a); fm_cpy(d->url, sizeof d->url, e->u);
    pd_cat_img(e->img, d->img, sizeof d->img); fm_cpy(d->lang, sizeof d->lang, e->lang);
    if (!d->author[0]) fm_url_host(d->url, d->author, sizeof d->author);
}
/* languages the UI offers in Discover, in the catalog's codes */
static const char *const PD_LANGS[] = { "es", "en", "fr", "de", "it", "ja", "ko", "pl", "ru", "zh", "th", "uk" };
static const char *const PD_LANG_NAMES[] = { "Español", "English", "Français", "Deutsch", "Italiano", "日本語", "한국어", "Polski", "Русский", "中文", "ไทย", "Українська" };
#define PD_NLANGS 12
static int pd_lang_rank(const char *l, const char *pref) { if (pref && *pref && !strcmp(l, pref)) return 0; for (int i = 0; i < PD_NLANGS; i++) if (!strcmp(l, PD_LANGS[i])) return 1 + i; return 20; }
/* the catalog's categories (one letter each; Apple's genres) */
static const char PD_CATS[] = "nschtbxkelamfvirop";
/* indices of the rows of a language ("" all: the rankings interleaved, pref's first) and a
 * category (0 all); returns how many */
static int pd_cat_list(const struct pd_cat *c, const char *lang, char cat, const char *pref, int *o, int max)
{
    int n = 0;
    for (int i = 0; i < c->n && n < max; i++) {
        const struct pd_cate *e = &c->e[i];
        if ((lang && *lang && strcmp(e->lang, lang)) || (cat && e->cat != cat)) continue;
        o[n++] = i;
    }
    if (!lang || !*lang) {                                   /* insertion sort by (rank, language) */
        for (int i = 1; i < n; i++) {
            int v = o[i], j = i; const struct pd_cate *x = &c->e[v];
            while (j > 0) {
                const struct pd_cate *y = &c->e[o[j - 1]];
                if (y->rk < x->rk || (y->rk == x->rk && pd_lang_rank(y->lang, pref) <= pd_lang_rank(x->lang, pref))) break;
                o[j] = o[j - 1]; j--;
            }
            o[j] = v;
        }
    }
    return n;
}
/* rows matching every word of q (title or author, folded); best first: the title starts with the
 * query, a title word starts with it, every word in the title, then by author; the user's language
 * first, then the ranking */
static int pd_cat_search(const struct pd_cat *c, const char *q, const char *pref, int *o, int max)
{
    char fq[200]; pd_fold(q, fq, sizeof fq);
    char *w[8]; int nw = 0; char wb[200]; fm_cpy(wb, sizeof wb, fq);
    for (char *t = strtok(wb, " "); t && nw < 8; t = strtok(0, " ")) w[nw++] = t;
    if (!nw) return 0;
    int n = 0; int *sc = malloc(sizeof *sc * (size_t)(max > 0 ? max : 1)); if (!sc) return 0;
    for (int i = 0; i < c->n; i++) {
        const char *f = c->e[i].f; const char *sep = strchr(f, '\x01'); int tl = sep ? (int)(sep - f) : (int)strlen(f);
        int all = 1, intitle = 1;
        for (int k = 0; k < nw && all; k++) { const char *h = strstr(f, w[k]); if (!h) all = 0; else if (h - f >= tl) intitle = 0; }
        if (!all) continue;
        int s;
        size_t ql = strlen(fq);
        if (!strncmp(f, fq, ql)) s = 0;
        else { const char *h = strstr(f, fq); s = h && h - f < tl && (h == f || h[-1] == ' ') ? 1 : intitle ? 2 : 3; }
        s = s * 64 + (pd_lang_rank(c->e[i].lang, pref) ? 32 : 0);
        s = s * 4096 + (c->e[i].rk < 4095 ? c->e[i].rk : 4095);
        int at = n; while (at > 0 && sc[at - 1] > s) at--;
        if (at >= max) continue;
        if (n < max) n++;
        memmove(&o[at + 1], &o[at], sizeof *o * (size_t)(n - 1 - at)); memmove(&sc[at + 1], &sc[at], sizeof *sc * (size_t)(n - 1 - at));
        o[at] = i; sc[at] = s;
    }
    free(sc);
    return n;
}

/* ------------------------------------------------------------------ more directories, merging */
/* Apple's podcast directory (itunes.apple.com/search, no key; the country of the UI language):
 * used, like other podcast apps do, only to find a show's feed address. It can be turned off in
 * Discover › Sources. */
static const char *pd_itunes_base = "https://itunes.apple.com";
static const char *pd_itunes_cc(const char *lang)
{
    static const char *const L[][2] = { { "es", "es" }, { "en", "us" }, { "fr", "fr" }, { "de", "de" }, { "it", "it" }, { "ja", "jp" }, { "ko", "kr" }, { "pl", "pl" }, { "ru", "ru" }, { "zh", "tw" }, { "th", "th" }, { "uk", "ua" } };
    for (unsigned i = 0; i < sizeof L / sizeof L[0]; i++) if (lang && !strcmp(lang, L[i][0])) return L[i][1];
    return "us";
}
static void pd_itunes_search_url(const char *q, const char *lang, char *o, int n)
{
    char e[300]; fm_urlenc(q, e, sizeof e);
    snprintf(o, n, "%s/search?media=podcast&entity=podcast&limit=40&country=%s&term=%s", pd_itunes_base, pd_itunes_cc(lang), e);
}
/* {"resultCount":N,"results":[{"collectionName","artistName","feedUrl","artworkUrl100","trackCount"}]} */
static int pd_dir_parse_itunes(const char *js, struct pd_dir *o, int max)
{
    const char *r = fj_get(js, "results"); if (!r) return -1;
    int n = 0;
    for (const char *it = fj_first(r); it && n < max; it = fj_next(it)) {
        struct pd_dir *x = &o[n]; memset(x, 0, sizeof *x);
        fj_gs(it, "feedUrl", x->url, sizeof x->url);
        if (!fm_url_ok(x->url)) continue;
        fj_gs(it, "collectionName", x->title, sizeof x->title); fj_gs(it, "artistName", x->author, sizeof x->author);
        fj_gs(it, "artworkUrl100", x->img, sizeof x->img); x->neps = (int)fj_gl(it, "trackCount");
        pd_dir_fix(x);
        if (!x->title[0]) continue;
        int dup = 0; for (int k = 0; k < n; k++) dup |= !strcmp(o[k].url, x->url);
        if (!dup) n++;
    }
    return n;
}
/* the same show from two directories: the same address (scheme, "www." and the last "/" aside) or
 * the same title and author */
static void pd_url_key(const char *u, char *o, int n)
{
    const char *p = strstr(u, "://"); p = p ? p + 3 : u;
    if (!strncasecmp(p, "www.", 4)) p += 4;
    int k = 0; for (; *p && k < n - 1; p++) o[k++] = (char)tolower((unsigned char)*p);
    while (k > 0 && o[k - 1] == '/') k--;
    o[k] = 0;
}
static int pd_dir_same(const struct pd_dir *a, const struct pd_dir *b)
{
    char x[PD_URL], y[PD_URL]; pd_url_key(a->url, x, sizeof x); pd_url_key(b->url, y, sizeof y);
    if (!strcmp(x, y)) return 1;
    char t1[300], t2[300]; pd_fold(a->title, t1, sizeof t1); pd_fold(b->title, t2, sizeof t2);
    if (strcmp(t1, t2)) return 0;
    pd_fold(a->author, t1, sizeof t1); pd_fold(b->author, t2, sizeof t2);
    return !strcmp(t1, t2);
}
/* appends what is new of add[0..m) to it[0..n) (capacity max); returns the new count */
static int pd_dir_merge(struct pd_dir *it, int n, int max, const struct pd_dir *add, int m)
{
    for (int i = 0; i < m && n < max; i++) {
        int dup = 0; for (int k = 0; k < n && !dup; k++) dup = pd_dir_same(&it[k], &add[i]);
        if (!dup) it[n++] = add[i];
    }
    return n;
}

/* ------------------------------------------------------------------ sources (Discover › Sources) */
/* sources.tsv in the app's data (it goes into backups with subs.tsv):
 *   #byos-podcast-sources 1
 *   dir <name> 0|1          the directories: catalog, apple, fyyd, gpodder
 *   list <name> <url>       a source the user added: the address of an OPML, a list of feed
 *                           addresses (one per line) or a directory's JSON (gpodder, iTunes, fyyd)
 *   filter <lang> <cat>     Discover's language ("-" all) and category ("-" all) */
enum { PDS_CATALOG, PDS_APPLE, PDS_FYYD, PDS_GPODDER, PDS_NDIR };
static const char *const PD_DIRNAMES[PDS_NDIR] = { "catalog", "apple", "fyyd", "gpodder" };
#define PD_MAXSRC 16
struct pd_src { char name[80], url[PD_URL]; };
struct pd_srcs { uint8_t on[PDS_NDIR]; int n, filt; char lang[8], cat; struct pd_src s[PD_MAXSRC]; };
static void pd_srcs_default(struct pd_srcs *S) { memset(S, 0, sizeof *S); for (int i = 0; i < PDS_NDIR; i++) S->on[i] = 1; }
static void pd_srcs_w(FILE *f, const void *u)
{
    const struct pd_srcs *S = u;
    fprintf(f, "#byos-podcast-sources 1\n");
    for (int i = 0; i < PDS_NDIR; i++) fprintf(f, "dir\t%s\t%d\n", PD_DIRNAMES[i], S->on[i] ? 1 : 0);
    for (int i = 0; i < S->n; i++) { fputs("list\t", f); pd_tsv(f, S->s[i].name, 0); pd_tsv(f, S->s[i].url, 1); }
    if (S->filt) fprintf(f, "filter\t%s\t%c\n", S->lang[0] ? S->lang : "-", S->cat ? S->cat : '-');
}
static int pd_srcs_save(const char *path, const struct pd_srcs *S) { return pd_save_atomic(path, pd_srcs_w, S); }
static int pd_srcs_load(const char *path, struct pd_srcs *S)
{
    pd_srcs_default(S);
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    char l[1024];
    while (fgets(l, sizeof l, f)) {
        if (l[0] == '#') continue;
        char *fl[4]; int k = pd_split(l, fl, 4);
        if (k >= 3 && !strcmp(fl[0], "dir")) { for (int i = 0; i < PDS_NDIR; i++) if (!strcmp(fl[1], PD_DIRNAMES[i])) S->on[i] = atoi(fl[2]) != 0; }
        else if (k >= 3 && !strcmp(fl[0], "list") && S->n < PD_MAXSRC && fm_url_ok(fl[2])) { fm_cpy(S->s[S->n].name, sizeof S->s[0].name, fl[1]); fm_cpy(S->s[S->n].url, sizeof S->s[0].url, fl[2]); S->n++; }
        else if (k >= 3 && !strcmp(fl[0], "filter")) { S->filt = 1; fm_cpy(S->lang, sizeof S->lang, strcmp(fl[1], "-") ? fl[1] : ""); S->cat = fl[2][0] && fl[2][0] != '-' ? fl[2][0] : 0; }
    }
    fclose(f);
    return 1;
}
/* adds a source; -1 bad address, -2 already there, -3 full */
static int pd_src_add(struct pd_srcs *S, const char *name, const char *url)
{
    char u[PD_URL]; if (pd_url_norm(url, u, sizeof u)) return -1;
    char a[PD_URL], b[PD_URL]; pd_url_key(u, a, sizeof a);
    for (int i = 0; i < S->n; i++) { pd_url_key(S->s[i].url, b, sizeof b); if (!strcmp(a, b)) return -2; }
    if (S->n >= PD_MAXSRC) return -3;
    struct pd_src *s = &S->s[S->n++];
    fm_cpy(s->url, sizeof s->url, u);
    if (name && *name) fm_cpy(s->name, sizeof s->name, name); else fm_url_host(u, s->name, sizeof s->name);
    return S->n - 1;
}
static void pd_src_del(struct pd_srcs *S, int i) { if (i < 0 || i >= S->n) return; memmove(&S->s[i], &S->s[i + 1], sizeof S->s[0] * (size_t)(S->n - i - 1)); S->n--; }

/* what a source's address returned: a list of shows. OPML (<outline xmlUrl>), a directory's JSON
 * (gpodder, iTunes, fyyd), or text with one feed address per line ("address title" allowed).
 * Returns the count, -2 if it is a single podcast's feed (open it as a show), -1 if unreadable. */
struct pd_lp { struct pd_dir *o; int n, max; };
static void pd_lp_cb(void *u, const char *url, const char *title)
{
    struct pd_lp *l = u; if (l->n >= l->max) return;
    struct pd_dir *x = &l->o[l->n]; memset(x, 0, sizeof *x);
    fm_cpy(x->url, sizeof x->url, url); fm_cpy(x->title, sizeof x->title, title && *title ? title : "");
    if (!x->title[0]) fm_url_host(url, x->title, sizeof x->title);
    pd_dir_fix(x);
    for (int k = 0; k < l->n; k++) if (!strcmp(l->o[k].url, x->url)) return;
    l->n++;
}
static int pd_list_parse(const char *path, struct pd_dir *o, int max)
{
    FILE *f = fopen(path, "rb"); if (!f) return -1;
    char head[4096]; int hn = (int)fread(head, 1, sizeof head - 1, f); fclose(f);
    if (hn <= 0) return -1;
    head[hn] = 0;
    const char *h = head; while (*h == ' ' || *h == '\n' || *h == '\r' || *h == '\t' || (unsigned char)*h == 0xEF || (unsigned char)*h == 0xBB || (unsigned char)*h == 0xBF) h++;
    if (strstr(head, "<opml") || strstr(head, "<outline")) { struct pd_lp l = { o, 0, max }; int r = pd_opml_read(path, pd_lp_cb, &l); return r < 0 ? -1 : l.n; }
    if (strstr(head, "<rss") || strstr(head, "<feed") || strstr(head, "<channel")) return -2;
    if (*h == '{' || *h == '[') {
        f = fopen(path, "rb"); if (!f) return -1;
        fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
        char *js = n > 0 && n < (4L << 20) ? malloc((size_t)n + 1) : 0;
        if (js && fread(js, 1, (size_t)n, f) != (size_t)n) { free(js); js = 0; }
        fclose(f);
        if (!js) return -1;
        js[n] = 0;
        int r = *fj_w(js) == '[' ? pd_dir_parse_gpodder(js, o, max) : fj_get(js, "results") ? pd_dir_parse_itunes(js, o, max) : pd_dir_parse_fyyd(js, o, max);
        free(js);
        return r;
    }
    if (*h == '<') return -1;                                /* some other page (HTML) */
    f = fopen(path, "rb"); if (!f) return -1;
    struct pd_lp l = { o, 0, max }; char line[1024];
    while (fgets(line, sizeof line, f) && l.n < max) {
        char *p = line; while (*p == ' ' || *p == '\t') p++;
        p[strcspn(p, "\r\n")] = 0;
        if (!*p || *p == '#') continue;
        char *sp = p + strcspn(p, " \t"); char *title = ""; if (*sp) { *sp = 0; title = sp + 1; while (*title == ' ' || *title == '\t') title++; }
        char u[PD_URL]; if (pd_url_norm(p, u, sizeof u)) continue;
        pd_lp_cb(&l, u, title);
    }
    fclose(f);
    return l.n;
}
#endif
