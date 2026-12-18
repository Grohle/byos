/* ytmusic_i18n_test.c - PC check of lang/ytmusic_tr.inc.c (Online Music interface): every row
 * has a non-empty text in the 13 languages, tr_lang() returns it, same %s/%d sequence as
 * Spanish, and every character has a glyph in the firmware fonts. Every tr("...") key used by
 * the app (argv[1], one per line) resolves in every language (from this table or the shared
 * ones). The shell's table must not name any service; the service's own texts are in the
 * provider package (argv[2] = its service.ini): they must exist in the 13 languages and every
 * character must have a glyph too.
 * Run: bash tests/ytmusic_test.sh */
#define _GNU_SOURCE
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define W 320
#define H 480
struct sprite { int w, h; uint16_t *rgb; uint8_t *a; };
#include "i18n.inc.c"
#include "text.inc.c"
#include "ytmusic_core.inc.c"       /* ym_svc_parse: the reader of service.ini the shell uses */

static int fails;
#define FAIL(...) do { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } while (0)
static void fmt_seq(const char *s, char *o, int n)
{
    int k = 0;
    for (; *s && k < n - 1; s++) if (*s == '%' && s[1]) { if (strchr("sdifxX", s[1])) o[k++] = s[1]; if (s[1] == '%' || strchr("sdifxX", s[1])) s++; }
    o[k] = 0;
}
/* 1 if s names a service (case-insensitive): none of this may be in the firmware's texts */
static int names_service(const char *s)
{
    static const char *const BAD[] = { "youtube", "google", "innertube", "ytmusic", "hibytube", "yt-dlp", 0 };
    char low[2048]; int n = 0;
    for (; *s && n < (int)sizeof low - 1; s++) low[n++] = (char)(*s >= 'A' && *s <= 'Z' ? *s + 32 : *s);
    low[n] = 0;
    for (int i = 0; BAD[i]; i++) if (strstr(low, BAD[i])) return 1;
    return 0;
}
static int glyphs_ok(const char *v)
{
    const char *s = v; int c;
    while ((c = utf8_next(&s))) {
        if (c <= ' ' || c == 0xA0 || c == 0x202F) continue;
        int gi; font_glyph(c, &gi);
        if (!gi) return 0;
    }
    return 1;
}
int main(int argc, char **argv)
{
    (void)ui_lang_sys; (void)kb_cfg_height; (void)kb_cfg_numrow; (void)kb_cfg_layout; (void)kb_cfg_layouts;
    if (!text_init()) { printf("no default.otf (TEXT_FONT_DIRS)\n"); return 2; }
    unsigned n = sizeof YMTR / sizeof YMTR[0];
    for (unsigned i = 0; i < n; i++) {
        const char *k = YMTR[i][0]; char f0[16], f1[16];
        for (unsigned j = 0; j < i; j++) if (!strcmp(YMTR[j][0], k)) FAIL("repeated key: \"%s\"", k);
        fmt_seq(YMTR[i][1], f0, sizeof f0);
        for (int l = 0; l < LANG_N; l++) {
            const char *v = YMTR[i][1 + l];
            if (!v || !*v) { FAIL("[%s] no translation: \"%s\"", LANG_CODES[l], k); continue; }
            const char *got = tr_lang(k, l);
            if (!got || strcmp(got, v)) FAIL("[%s] tr_lang does not return the YMTR text for \"%s\"", LANG_CODES[l], k);
            fmt_seq(v, f1, sizeof f1);
            if (strcmp(f0, f1)) FAIL("[%s] format differs (%s / %s): \"%s\"", LANG_CODES[l], f0, f1, k);
            if (!glyphs_ok(v)) FAIL("[%s] missing glyph in: \"%s\"", LANG_CODES[l], v);
            if (names_service(v) || names_service(k)) FAIL("[%s] the firmware's table names a service: \"%s\"", LANG_CODES[l], v);
        }
    }
    if (argc > 1) {
        FILE *f = fopen(argv[1], "r"); char l[512]; int nk = 0;
        while (f && fgets(l, sizeof l, f)) {
            l[strcspn(l, "\r\n")] = 0; if (!*l) continue; nk++;
            for (int lang = 0; lang < LANG_N; lang++) {
                const char *v = tr_lang(l, lang);
                if (!v || !*v) { FAIL("[%s] key does not resolve: \"%s\"", LANG_CODES[lang], l); continue; }
                if (!glyphs_ok(v)) FAIL("[%s] missing glyph in \"%s\" -> \"%s\"", LANG_CODES[lang], l, v);
            }
        }
        if (f) fclose(f);
        printf("%d app keys checked in %d languages\n", nk, LANG_N);
    }
    if (argc > 2) {
        static char buf[96 * 1024];
        FILE *f = fopen(argv[2], "rb");
        if (!f) FAIL("cannot open %s", argv[2]);
        else {
            size_t nb = fread(buf, 1, sizeof buf - 1, f); buf[nb] = 0; fclose(f);
            int nt = 0;
            for (int l = 0; l < LANG_N; l++) {
                char *t[YS_N] = { 0 };
                ym_svc_parse(buf, LANG_CODES[l], t);
                for (int k = 0; k < YS_N; k++) {
                    if (!t[k] || !t[k][0]) { FAIL("[%s] service.ini: no \"%s\"", LANG_CODES[l], YM_SVC_KEYS[k]); continue; }
                    nt++;
                    if (!glyphs_ok(t[k])) FAIL("[%s] service.ini: missing glyph in %s: \"%s\"", LANG_CODES[l], YM_SVC_KEYS[k], t[k]);
                    if (strchr(t[k], '%')) FAIL("[%s] service.ini: '%%' in %s", LANG_CODES[l], YM_SVC_KEYS[k]);
                }
                ym_svc_free(t);
            }
            printf("%d service texts of the package checked (%d languages x %d keys)\n", nt, LANG_N, YS_N);
        }
    }
    printf("%u rows x %d languages in YMTR; %d failures\n", n, LANG_N, fails);
    return fails != 0;
}
