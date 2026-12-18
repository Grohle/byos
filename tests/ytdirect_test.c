/* ytdirect_test.c - PC tests of the Online Music app's direct on-device core (src/yt_inner.inc.c):
 * InnerTube search/home/album/playlist/artist JSON -> TSV, ANDROID_VR audio format choice,
 * fragmented M4A -> ADTS remux + ID3 tags. No network: fixtures in tests/fixtures/ytmusic
 * (trimmed real answers) and a synthetic fMP4 built here. ASan/UBSan.
 *   ytdirect_test FIXTURE_DIR                                         */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <unistd.h>
#include <fcntl.h>
#include <math.h>
#include <sys/stat.h>
#include "yt_inner.inc.c"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char fixdir[512];
static char *slurp(const char *name)
{
    char p[700]; snprintf(p, sizeof p, "%s/%s.json", fixdir, name);
    FILE *f = fopen(p, "rb"); if (!f) { printf("FAIL cannot open %s\n", p); fails++; return 0; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = 0; }
    if (b) b[n] = 0;
    fclose(f);
    return b;
}
static char *write_tsv(int kind, const char *name)
{
    char *json = slurp(name); if (!json) return 0;
    char *out = malloc(256 * 1024); if (!out) { free(json); return 0; }
    FILE *f = fmemopen(out, 256 * 1024 - 1, "wb"); if (!f) { free(json); free(out); return 0; }
    int r = 0;
    if (kind == 0) r = yt_write_search(f, json, YTK_SONG);
    else if (kind == 1) r = yt_write_search(f, json, YTK_ALBUM);
    else if (kind == 2) r = yt_write_search(f, json, YTK_ARTIST);
    else if (kind == 3) r = yt_write_search(f, json, YTK_PLAYLIST);
    else if (kind == 4) r = yt_write_home(f, json);
    else if (kind == 5) r = yt_write_browse_album(f, json, "MPREb_K8qWMWVqXGi");
    else if (kind == 6) r = yt_write_browse_playlist(f, json, "VLPLqmMe-kkl4c3OAYDkBdoPPctCyRAsNe1f");
    else if (kind == 7) r = yt_write_browse_artist(f, json, "UCr_iyUANcn9OX_yy9piYoLw");
    fflush(f); long n = ftell(f); fclose(f);
    out[n < 0 ? 0 : n] = 0;
    free(json);
    if (r < 0) { /* detail writers may still write #err */ }
    return out;
}
static int count_lines(const char *s)
{
    int n = 0; for (; *s; s++) if (*s == '\n') n++; return n;
}
static int find_line(const char *s, const char *needle)
{
    return strstr(s, needle) != 0;
}
static void t_search(void)
{
    char *s = write_tsv(0, "search_songs");
    CHECK(s && count_lines(s) == 3, "search songs lines (%d)", s ? count_lines(s) : -1);
    CHECK(s && find_line(s, "song\tkhnokW3Mw24\tInstant Crush (feat. Julian Casablancas)\tDaft Punk y Julian Casablancas\t338\t"), "song item: %.200s", s ? s : "");
    CHECK(s && find_line(s, "\tRandom Access Memories\n"), "song extra album");
    free(s);

    s = write_tsv(1, "search_albums");
    CHECK(s && count_lines(s) == 3, "search albums lines (%d)", s ? count_lines(s) : -1);
    CHECK(s && find_line(s, "album\tMPREb_K8qWMWVqXGi\tRandom Access Memories\tDaft Punk\t0\t"), "album item: %.200s", s ? s : "");
    CHECK(s && find_line(s, "\t2013\n"), "album year extra");
    free(s);

    s = write_tsv(2, "search_artists");
    CHECK(s && count_lines(s) == 3, "search artists lines (%d)", s ? count_lines(s) : -1);
    CHECK(s && find_line(s, "artist\tUCRr1xG_2WIDs18a6cIiCxeA\tDaft Punk\t74,8\xC2\xA0M usuarios mensuales\t0\t"), "artist item: %.200s", s ? s : "");
    free(s);

    s = write_tsv(3, "search_playlists");
    CHECK(s && count_lines(s) == 3, "search playlists lines (%d)", s ? count_lines(s) : -1);
    CHECK(s && !strncmp(s, "playlist\tVL", 11), "playlist item: %.120s", s ? s : "");
    CHECK(s && find_line(s, "Daft Punk Essentials"), "playlist fixture intact: %.200s", s ? s : "");
    free(s);
}
static void t_home(void)
{
    char *s = write_tsv(4, "home");
    CHECK(s && count_lines(s) >= 6, "home lines (%d)", s ? count_lines(s) : -1);
    CHECK(s && !strncmp(s, "#S\tMixes de canciones\n", strlen("#S\tMixes de canciones\n")), "home first section: %.80s", s ? s : "");
    CHECK(s && find_line(s, "song\tfRyhqobl0sk\tAll I Want for Christmas Is You\tMariah Carey\t0\t"), "home song row: %.300s", s ? s : "");
    CHECK(s && find_line(s, "\tMerry Christmas\n"), "home song album");
    CHECK(s && find_line(s, "#S\tEste a"), "home second section");
    CHECK(s && find_line(s, "playlist\tVLRDCLAK5uy_n4fqxTQ9pFE7-cv4fo2I8UpndDN8feM1s\tHits of 2026\tKATSEYE, Michael Jackson, Olivia Dean, Olivia Rodrigo\t0\t"), "home playlist card: %.400s", s ? s : "");
    free(s);
}
static void t_detail(void)
{
    char *s = write_tsv(5, "album");
    CHECK(s && find_line(s, "#T\talbum\tMPREb_K8qWMWVqXGi\tRandom Access Memories\tDaft Punk\t2013\thttps://"), "album header: %.260s", s ? s : "");
    CHECK(s && find_line(s, "song\tIluRBvnYMoY\tGive Life Back to Music\tDaft Punk\t276\thttps://"), "album track with fallback thumb: %.300s", s ? s : "");
    CHECK(s && find_line(s, "\tRandom Access Memories\n"), "album track album");
    CHECK(s && count_lines(s) == 4, "album lines (%d)", s ? count_lines(s) : -1);
    free(s);

    s = write_tsv(6, "playlist");
    CHECK(s && find_line(s, "#T\tplaylist\tVLPLqmMe-kkl4c3OAYDkBdoPPctCyRAsNe1f\tDaft Punk Essentials\t\t\thttps://"), "playlist header: %.260s", s ? s : "");
    CHECK(s && find_line(s, "song\tf903wQHlE3w\tInfinity Repeating (2013 Demo) [feat. Julian Casablancas+The Voidz]\tDaft Punk, Julian Casablancas y The Voidz\t240\t"), "playlist track: %.320s", s ? s : "");
    CHECK(s && find_line(s, "\tRandom Access Memories (10th Anniversary Edition)\n"), "playlist track album");
    CHECK(s && count_lines(s) == 4, "playlist lines (%d)", s ? count_lines(s) : -1);
    free(s);

    s = write_tsv(7, "artist");
    CHECK(s && find_line(s, "#T\tartist\tUCr_iyUANcn9OX_yy9piYoLw\tRadiohead\t212\xC2\xA0M usuarios mensuales\t\thttps://"), "artist header: %.300s", s ? s : "");
    CHECK(s && find_line(s, "song\tzFYEYRcjK2g\tCreep\tRadiohead\t0\t"), "artist top song: %.300s", s ? s : "");
    CHECK(s && find_line(s, "\tPablo Honey\n"), "artist top song album");
    CHECK(s && find_line(s, "album\tMPREb_"), "artist album carousel");
    CHECK(s && find_line(s, "\tRadiohead\t0\t"), "artist album has artist fallback");
    free(s);

    /* a detail answer with no header -> #err, not a crash */
    char nohdr[] = "{\"contents\":{}}";
    char buf[256]; FILE *f = fmemopen(buf, sizeof buf - 1, "wb");
    CHECK(yt_write_browse_album(f, nohdr, "MPREb_K8qWMWVqXGi") == -1, "missing header returns -1");
    fflush(f); long n = ftell(f); fclose(f); buf[n < 0 ? 0 : n] = 0;
    CHECK(!strcmp(buf, "#err\tnot_found\n"), "missing header #err: %s", buf);
}
static void t_player(void)
{
    char *j = slurp("player"); CHECK(j != 0, "player fixture");
    if (!j) return;
    char url[4096], mime[96]; long long clen = 0;
    CHECK(yt_pick_audio_url(j, url, sizeof url, mime, sizeof mime, &clen) == 0, "player picks audio");
    CHECK(!strncmp(url, "https://", 8) && strlen(url) > 100, "player url: %.60s", url);
    CHECK(strstr(mime, "mp4a.40.2") != 0, "prefers AAC-LC 140, mime=%s", mime);
    CHECK(clen == 3449447, "content length %lld", clen);
    free(j);
    const char *webm = "{\"streamingData\":{\"adaptiveFormats\":[{\"itag\":251,\"mimeType\":\"audio/webm; codecs=\\\"opus\\\"\",\"url\":\"https://x/a\"}]}}";
    CHECK(yt_pick_audio_url(webm, url, sizeof url, mime, sizeof mime, &clen) == -1, "rejects opus/webm");
    const char *none = "{\"playabilityStatus\":{\"status\":\"ERROR\"}}";
    CHECK(yt_pick_audio_url(none, url, sizeof url, mime, sizeof mime, &clen) == -1, "rejects missing streamingData");
}
static void t_time(void)
{
    CHECK(yt_parse_time("5:38") == 338, "time mm:ss");
    CHECK(yt_parse_time("1:02:05") == 3725, "time hh:mm:ss");
    CHECK(yt_parse_time("2021") == -1, "bare year is not a duration");
    CHECK(yt_parse_time("") == -1 && yt_parse_time("x:y") == -1, "bad time");
    CHECK(yt_valid_id("dQw4w9WgXcQ") && !yt_valid_id("a/b") && !yt_valid_id(""), "ids");
}

/* ---- synthetic fragmented M4A ---- */
struct wb { unsigned char *p; size_t n, cap; };
static void wneed(struct wb *b, size_t k)
{
    if (b->n + k <= b->cap) return;
    size_t nc = b->cap ? b->cap * 2 : 1024;
    while (nc < b->n + k) nc *= 2;
    b->p = realloc(b->p, nc); b->cap = nc;
}
static void wb_bytes(struct wb *b, const void *d, size_t n) { wneed(b, n); memcpy(b->p + b->n, d, n); b->n += n; }
static void wb_u8(struct wb *b, unsigned v) { unsigned char c = (unsigned char)v; wb_bytes(b, &c, 1); }
static void wb_u16(struct wb *b, unsigned v) { wb_u8(b, v >> 8); wb_u8(b, v); }
static void wb_u32(struct wb *b, unsigned long v) { wb_u8(b, (unsigned)(v >> 24)); wb_u8(b, (unsigned)(v >> 16)); wb_u8(b, (unsigned)(v >> 8)); wb_u8(b, (unsigned)v); }
static void wb_zeros(struct wb *b, size_t n) { while (n--) wb_u8(b, 0); }
static size_t wb_open(struct wb *b, const char *type) { size_t pos = b->n; wb_u32(b, 0); wb_bytes(b, type, 4); return pos; }
static void wb_close(struct wb *b, size_t pos)
{
    unsigned long sz = (unsigned long)(b->n - pos);
    b->p[pos] = (unsigned char)(sz >> 24); b->p[pos + 1] = (unsigned char)(sz >> 16);
    b->p[pos + 2] = (unsigned char)(sz >> 8); b->p[pos + 3] = (unsigned char)sz;
}
static int make_fixture_m4a(const char *path)
{
    struct wb b; memset(&b, 0, sizeof b);
    size_t ftyp = wb_open(&b, "ftyp"); wb_bytes(&b, "dash", 4); wb_zeros(&b, 4); wb_close(&b, ftyp);
    size_t moov = wb_open(&b, "moov");
    size_t trak = wb_open(&b, "trak");
    size_t mdia = wb_open(&b, "mdia");
    size_t minf = wb_open(&b, "minf");
    size_t stbl = wb_open(&b, "stbl");
    size_t stsd = wb_open(&b, "stsd");
    wb_zeros(&b, 4); wb_u32(&b, 1);                      /* fullbox + entry count */
    size_t mp4a = wb_open(&b, "mp4a");
    wb_zeros(&b, 6); wb_u16(&b, 1);                      /* reserved + data_reference_index */
    wb_zeros(&b, 8);                                     /* version/revision/vendor */
    wb_u16(&b, 2); wb_u16(&b, 16); wb_u16(&b, 0); wb_u16(&b, 0);   /* channels, sample size, ... */
    wb_u32(&b, (unsigned long)44100 << 16);              /* sample rate 16.16 */
    size_t esds = wb_open(&b, "esds");
    wb_zeros(&b, 4);                                     /* fullbox */
    wb_u8(&b, 0x03); wb_u8(&b, 0x12); wb_u16(&b, 1); wb_u8(&b, 0);       /* ES_Descriptor */
    wb_u8(&b, 0x04); wb_u8(&b, 0x0d);                    /* DecoderConfigDescriptor */
    wb_u8(&b, 0x40); wb_u8(&b, 0x15); wb_zeros(&b, 3); wb_u32(&b, 128000); wb_u32(&b, 128000);
    wb_u8(&b, 0x05); wb_u8(&b, 2); wb_u8(&b, 0x12); wb_u8(&b, 0x10);     /* ASC: AAC-LC 44.1k stereo */
    wb_close(&b, esds);
    wb_close(&b, mp4a);
    wb_close(&b, stsd);
    wb_close(&b, stbl);
    wb_close(&b, minf);
    wb_close(&b, mdia);
    wb_close(&b, trak);
    wb_close(&b, moov);
    size_t moof = wb_open(&b, "moof");
    size_t mfhd = wb_open(&b, "mfhd"); wb_zeros(&b, 4); wb_u32(&b, 1); wb_close(&b, mfhd);
    size_t traf = wb_open(&b, "traf");
    size_t tfhd = wb_open(&b, "tfhd");
    wb_u8(&b, 0); wb_u8(&b, 0x02); wb_u8(&b, 0x00); wb_u8(&b, 0x08);    /* default-base-is-moof + default duration */
    wb_u32(&b, 1); wb_u32(&b, 1024);                     /* track_ID + default_sample_duration */
    wb_close(&b, tfhd);
    size_t trun = wb_open(&b, "trun");
    /* data_offset = size of moof + 8 (mdat header); moof size = header + payload written here */
    size_t moof_size = (b.n - moof) + 4 + 4 + 4 + 2 * 4;
    wb_u8(&b, 0); wb_u8(&b, 0); wb_u8(&b, 0x02); wb_u8(&b, 0x01);       /* flags 0x000201: data-offset + sample-size */
    wb_u32(&b, 2);                                       /* sample_count */
    wb_u32(&b, (unsigned long)(moof_size + 8));
    wb_u32(&b, 4); wb_u32(&b, 3);
    wb_close(&b, trun);
    wb_close(&b, traf);
    wb_close(&b, moof);
    size_t mdat = wb_open(&b, "mdat");
    static const unsigned char s1[4] = { 0xde, 0xad, 0xbe, 0xef };
    static const unsigned char s2[3] = { 0x11, 0x22, 0x33 };
    wb_bytes(&b, s1, 4); wb_bytes(&b, s2, 3);
    wb_close(&b, mdat);
    FILE *f = fopen(path, "wb");
    int ok = f && fwrite(b.p, 1, b.n, f) == b.n;
    if (f) fclose(f);
    free(b.p);
    return ok ? 0 : -1;
}
static void t_remux(void)
{
    char in[128], out[128];
    snprintf(in, sizeof in, "/tmp/ytdirect_%d.m4a", (int)getpid());
    snprintf(out, sizeof out, "/tmp/ytdirect_%d.aac", (int)getpid());
    CHECK(make_fixture_m4a(in) == 0, "write synthetic m4a");
    unlink(out);
    CHECK(yt_remux_m4a_adts(in, out, "Canci\xC3\xB3n", "Art\xC3\xADsta", "Disco") == 0, "remux ok");
    FILE *f = fopen(out, "rb");
    CHECK(f != 0, "remux output");
    if (f) {
        unsigned char d[256]; size_t n = fread(d, 1, sizeof d, f); fclose(f);
        CHECK(n > 10 && !memcmp(d, "ID3", 3) && d[3] == 4, "ID3v2.4 header");
        unsigned tagsz = ((unsigned)d[6] << 21) | ((unsigned)d[7] << 14) | ((unsigned)d[8] << 7) | d[9];
        CHECK(tagsz > 12 && 10 + tagsz < n, "ID3 size %u", tagsz);
        CHECK(memmem(d, n, "TIT2", 4) && memmem(d, n, "TPE1", 4) && memmem(d, n, "TALB", 4), "ID3 frames");
        CHECK(memmem(d, n, "Canci\xC3\xB3n", 7) && memmem(d, n, "Art\xC3\xADsta", 8), "UTF-8 tags");
        unsigned char *a = d + 10 + tagsz;
        size_t rem = n - (size_t)(10 + tagsz);
        CHECK(rem == 7 + 4 + 7 + 3, "ADTS output length %zu", rem);
        CHECK(a[0] == 0xFF && (a[1] & 0xF0) == 0xF0, "ADTS sync %02x%02x", a[0], a[1]);
        CHECK(((a[2] >> 6) & 3) == 1 && ((a[2] >> 2) & 15) == 4 && (((a[2] & 1) << 2) | (a[3] >> 6)) == 2, "ADTS AAC-LC 44.1k stereo: %02x %02x", a[2], a[3]);
        unsigned fl1 = ((a[3] & 3) << 11) | ((unsigned)a[4] << 3) | (a[5] >> 5);
        CHECK(fl1 == 11, "first ADTS frame length %u", fl1);
        CHECK(!memcmp(a + 7, "\xde\xad\xbe\xef", 4), "first sample payload");
        unsigned char *b = a + 11;
        unsigned fl2 = ((b[3] & 3) << 11) | ((unsigned)b[4] << 3) | (b[5] >> 5);
        CHECK(fl2 == 10, "second ADTS frame length %u", fl2);
        CHECK(!memcmp(b + 7, "\x11\x22\x33", 3), "second sample payload");
    }
    /* no metadata -> no ID3 tag, just ADTS */
    unlink(out);
    CHECK(yt_remux_m4a_adts(in, out, "", "", "") == 0, "remux no tags");
    f = fopen(out, "rb");
    if (f) { unsigned char h[2] = { 0 }; CHECK(fread(h, 1, 2, f) == 2 && h[0] == 0xFF && (h[1] & 0xF0) == 0xF0, "no ID3 when untagged"); fclose(f); }
    unlink(in); unlink(out);
}

int main(int argc, char **argv)
{
    if (argc > 1) snprintf(fixdir, sizeof fixdir, "%s", argv[1]);
    else snprintf(fixdir, sizeof fixdir, "tests/fixtures/ytmusic");
    t_time();
    t_search();
    t_home();
    t_detail();
    t_player();
    t_remux();
    printf("ytdirect_test: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
