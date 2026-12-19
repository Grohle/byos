/* ytmusic_i18n_test.c - PC check of lang/ytmusic_tr.inc.c (YouTube Music app): every row has a
 * non-empty text in the 13 languages, tr_lang() returns it, same %s/%d sequence as Spanish, and
 * every character has a glyph in the firmware fonts. Every tr("...") key used by the app
 * (argv[1], one per line) resolves in every language (from this table or the shared ones).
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

static int fails;
#define FAIL(...) do { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } while (0)
static void fmt_seq(const char *s, char *o, int n)
{
    int k = 0;
    for (; *s && k < n - 1; s++) if (*s == '%' && s[1]) { if (strchr("sdifxX", s[1])) o[k++] = s[1]; if (s[1] == '%' || strchr("sdifxX", s[1])) s++; }
    o[k] = 0;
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
    printf("%u rows x %d languages in YMTR; %d failures\n", n, LANG_N, fails);
    return fails != 0;
}
