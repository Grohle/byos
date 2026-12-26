/* lock_test.c - PC tests of the core of the lock screen (src/lock.inc.c up to LK_CORE_ONLY): the code (PBKDF2), the
 * limits of lock.conf, cut and broken files, the waits after wrong codes, clocks that jump, the reset file, the mark a
 * restarted shell finds. Built and run by tests/lock_test.sh with ASan/UBSan. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
static char lastlog[600]; static int verbose;
static void lg(const char *fmt, ...) { va_list a; va_start(a, fmt); vsnprintf(lastlog, sizeof lastlog, fmt, a); va_end(a); if (verbose) printf("  [lg] %s\n", lastlog); }
#define OTA_CORE_ONLY 1
#include "ota_net.inc.c"                /* SHA-256, hex */
#include "hm_shared.h"                  /* HM_H */

#define ROOT "/tmp/lock_test"
#define LK_DIR ROOT "/shell"
#define LK_MARK ROOT "/lock_state"
#define LK_SD ROOT "/sd/ByOS"
static double mono = 1000; static time_t wall_clock = 1798202460;       /* the two clocks of the player */
static time_t fake_time(time_t *t) { if (t) *t = wall_clock; return wall_clock; }
#define time(p) fake_time(p)
#define LK_NOW_S() mono
static int rounds = 1000;
#define LK_ROUNDS rounds
#define LK_CORE_ONLY 1
#include "lock.inc.c"
static int applied, passed; static void lk_apply(void) { applied++; }
static void lk_passed(void) { passed++; }

static int fails, passes;
#define CHECK(c, ...) do { if (c) passes++; else { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static void put(const char *p, const void *d, size_t n) { FILE *f = fopen(p, "wb"); if (f) { fwrite(d, 1, n, f); fclose(f); } else CHECK(0, "cannot write %s", p); }
static void puts_(const char *p, const char *s) { put(p, s, strlen(s)); }
static size_t get(const char *p, char *b, size_t cap) { FILE *f = fopen(p, "rb"); if (!f) return 0; size_t n = fread(b, 1, cap - 1, f); fclose(f); b[n] = 0; return n; }
static int exists(const char *p) { return !access(p, F_OK); }
static void clean(void) { if (system("chmod -R u+w " ROOT " 2>/dev/null; rm -rf " ROOT "; mkdir -p " LK_DIR " " LK_SD)) {} lk_defaults(&LK); lkf.n = 0; lkf.end = 0; lk_given = lk_force = 0; lk_off_t = 0; memset(&lkm, 0, sizeof lkm); }
static void reload(void) { memset(&LK, 0xA5, sizeof LK); lk_load(); memset(&lkf, 0, sizeof lkf); lk_fails_load(); }      /* a new shell */

static void t_pbkdf2(void)
{
    static const struct { int it; const char *h; } v[] = {
        { 1, "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b" }, { 2, "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43" },
        { 4096, "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a" } };
    for (int i = 0; i < 3; i++) { uint8_t o[32]; char h[65]; lk_pbkdf2("password", (const uint8_t *)"salt", 4, v[i].it, o); ota_hex(o, 32, h); CHECK(!strcmp(h, v[i].h), "PBKDF2, %d rounds: %s", v[i].it, h); }
}
static void t_defaults(void)
{
    clean(); reload();
    CHECK(!LK.on && !LK.code_n && LK.np == 1 && LK.cc == 1 && !LK.grace && !strcmp(LK.wall, "-"), "no file: off, no code, the defaults");
    CHECK(!lk_has_pin() && !lk_needs_pin() && lk_pin_check("1234") == 1, "without a code nothing is asked");
    for (unsigned i = 0; i < LK_NKEYS; i++) CHECK(LK_KEYS[i].lo <= LK_KEYS[i].def && LK_KEYS[i].def <= LK_KEYS[i].hi, "default of %s", LK_KEYS[i].k);
}
static void t_code(void)
{
    clean(); LK.on = 1; CHECK(lk_set_code("0420") && lk_pin_len() == 4 && lk_has_pin(), "a code is set");
    char b[4000]; get(LK_CONF, b, sizeof b); CHECK(strstr(b, "\ncode 4 1000 ") && !strstr(b, "0420\n") && !strstr(b, " 0420"), "only the hash is in the file");
    struct stat s; CHECK(!stat(LK_CONF, &s) && (s.st_mode & 0777) == 0600, "lock.conf is private");
    uint8_t salt[16]; memcpy(salt, LK.code_salt, 16);
    reload(); lk_given = 0;
    CHECK(LK.on && LK.code_n == 4 && !memcmp(salt, LK.code_salt, 16), "it is read back");
    CHECK(!lk_pin_check("0421") && lkf.n == 1, "a wrong one counts"); CHECK(!lk_pin_check("042") && !lk_pin_check("04200") && !lk_pin_check("") && lkf.n == 1, "another length is not a try");
    passed = 0; CHECK(lk_pin_check("0420") && !lkf.n && passed == 1 && !lk_needs_pin(), "the right one, and the count goes back to 0");
    CHECK(!exists(LK_FAILS), "and its file goes");
    CHECK(lk_set_code("987654") && LK.code_n == 6 && memcmp(salt, LK.code_salt, 16), "changed: 6 digits, another salt");
    CHECK(!exists(LK_CONF ".bak"), "no copy with the code before stays"); CHECK(!lk_pin_check("0420") && lk_pin_check("987654"), "the new one is the good one");
    uint8_t h1[32]; memcpy(h1, LK.code_hash, 32); lk_set_code("987654"); CHECK(memcmp(h1, LK.code_hash, 32), "the same digits give another hash each time");
    CHECK(lk_set_code(0) && !lk_has_pin(), "taken away"); get(LK_CONF, b, sizeof b); CHECK(!strstr(b, "code"), "also from the file"); CHECK(!exists(LK_CONF ".bak"), "and from the copy");
}
static void t_limits(void)
{
    clean();
    puts_(LK_CONF, "# x\non 7\ngrace 61\nnp -5\ncc 2\nfont 99999999999999999999\nclock_h 9\nclock_y -3\nalign 77\ncolor abc\nglass\nweight 1e9\ndate   0  \r\n"
                   "future_key 5 6 7\nwall /usr/data/mnt/sd_0/a b/c.jpg\r\n\n   on 1\ncode 4 zz\ncode 4 1000 00 11\ncode 99 1000 00112233445566778899aabbccddeeff 00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\nend 1\n");
    lk_load();
    CHECK(LK.on == 1 && LK.grace == 60 && LK.np == 0 && LK.cc == 1 && LK.font == 7 && LK.clock_h == 60 && LK.clock_y == 0 && LK.align == 2 && LK.color == 0 && LK.weight == 1 && LK.date == 0, "every number within its limits (%d %d %d %d %d %d %d %d %d %d)", LK.on, LK.grace, LK.np, LK.font, LK.clock_h, LK.clock_y, LK.align, LK.color, LK.weight, LK.date);
    CHECK(!strcmp(LK.wall, "/usr/data/mnt/sd_0/a b/c.jpg"), "a picture with spaces: %s", LK.wall); CHECK(!LK.code_n, "a code that makes no sense is no code");
    int g[] = { 0, 59, 60, 299, 300, 899, 900, 3599, 3600 }, w[] = { 0, 0, 60, 60, 300, 300, 900, 900, 3600 };
    for (int i = 0; i < 9; i++) CHECK(LK_GRACE[lk_grace_i(g[i])] == w[i], "grace %d", g[i]);
    static char big[9000]; memset(big, 'a', sizeof big - 1); memcpy(big, "wall ", 5); strcpy(big + 8000, "\non 1\nend 1\n"); puts_(LK_CONF, big); lk_load();
    CHECK(LK.on == 1 && strlen(LK.wall) < sizeof LK.wall, "a line that does not fit does not hide the next ones");
    char f[600] = "on 1\nwall "; for (int i = 0; i < 40; i++) strcat(f, "0123456789"); strcat(f, "on 0\nend 1\n"); puts_(LK_CONF, f); lk_load(); CHECK(LK.on == 1, "nor is its rest taken for a line");
}
static void t_broken(void)
{
    static char good[4000], b[4000]; clean(); LK.on = 1; LK.clock_h = 200; strcpy(LK.wall, "aurora"); lk_set_code("1234"); lk_save(); size_t n = get(LK_CONF, good, sizeof good);
    CHECK(n > 200, "a whole file");
    /* cut at any place (a power cut with a file system that does not keep the order): never a lock screen, never a code */
    int bad = 0; for (size_t k = 0; k < n - 1; k++) { put(LK_CONF, good, k); unlink(LK_CONF ".bak"); lk_load(); if (LK.on || LK.code_n) bad++; }
    CHECK(!bad, "%d of %zu cuts left it locked", bad, n - 1);
    put(LK_CONF, good, 100); put(LK_CONF ".bak", good, n); lk_load(); CHECK(!LK.on && !LK.code_n && LK.clock_h == 200 && !strcmp(LK.wall, "aurora"), "the look comes back from the .bak, the lock does not");
    unlink(LK_CONF); lk_load(); CHECK(!LK.on && !LK.code_n, "lock.conf deleted by hand: unlocked");
    /* anything in it: no crash, and what comes out is within its limits */
    srand(5); int out = 0;
    for (int r = 0; r < 4000; r++) {
        memcpy(b, good, n); int ch = 1 + rand() % 12; for (int i = 0; i < ch; i++) b[(size_t)rand() % n] = (char)(rand() % 5 ? rand() % 256 : "\n\0 1"[rand() % 4]);
        put(LK_CONF, b, n); lk_load();
        for (unsigned i = 0; i < LK_NKEYS; i++) { int v = *lk_field(&LK, i); out += v < LK_KEYS[i].lo || v > LK_KEYS[i].hi; }
        out += LK.code_n && (LK.code_n < LK_PIN_MIN || LK.code_n > LK_PIN_MAX); out += !memchr(LK.wall, 0, sizeof LK.wall); out += LK.code_it < 0;
    }
    CHECK(!out, "%d values out of their limits after random damage", out);
    put(LK_FAILS, good, n); lk_fails_load(); CHECK(lk_wait_s() == 0, "a broken lock.fails: no wait");
    mkdir(LK_DIR "/d", 0755); unlink(LK_CONF); mkdir(LK_CONF, 0755); lk_load(); CHECK(!LK.on, "a folder in its place"); rmdir(LK_CONF);
}
static void t_save(void)
{
    clean(); LK.on = 1; LK.clock_y = 111; applied = 0; CHECK(lk_save() && applied == 1, "saved"); LK.clock_y = 222; CHECK(lk_save(), "again"); CHECK(!exists(LK_CONF ".tmp"), "no rests");
    struct lk_conf c; lk_defaults(&c); CHECK(lk_parse(LK_CONF ".bak", &c) && c.clock_y == 111, "the one before is the .bak");
    for (unsigned i = 0; i < LK_NKEYS; i++) *lk_field(&LK, i) = LK_KEYS[i].hi;
    strcpy(LK.wall, "/a/b c.png"); lk_set_code("55555555"); struct lk_conf w = LK; reload(); CHECK(!memcmp(&w, &LK, sizeof w), "everything comes back the same");
    if (geteuid()) {
        chmod(LK_DIR, 0555); LK.clock_y = 5; CHECK(!lk_save(), "cannot be written: said"); CHECK(!lk_set_code("1111") && LK.code_n == 8 && lk_pin_check("55555555"), "and a new code that is not on the disk is not in use");
        chmod(LK_DIR, 0755); reload(); CHECK(LK.clock_y == HM_H - 60 && LK.code_n == 8, "the file before stays");
    }
}
static void t_waits(void)
{
    static const int w[] = { 0, 0, 0, 0, 30, 60, 300, 900, 3600, 3600, 3600 };
    clean(); LK.on = 1; lk_set_code("1234"); lk_given = 0;
    for (int i = 0; i < 11; i++) {
        CHECK(!lk_pin_check("0000"), "wrong"); CHECK(lkf.n == i + 1 && lk_wait_s() == w[i], "failure %d: wait %d (%d)", i + 1, lk_wait_s(), w[i]);
        if (w[i]) {
            int n = lkf.n; CHECK(!lk_pin_check("1234") && lkf.n == n, "during a wait nothing is looked at, nor counted");
            mono += w[i] - 1.5; wall_clock += w[i] - 1; CHECK(lk_wait_s() == 2 || lk_wait_s() == 1, "still %d", lk_wait_s());
            /* the shell starts again: the same wait */
            reload(); int l = lk_wait_s(); CHECK(lkf.n == n && l >= 1 && l <= 3, "after a restart: %d left", l);
            mono += 3; wall_clock += 3; CHECK(!lk_wait_s(), "over");
        }
    }
    CHECK(lk_pin_check("1234") && !lkf.n && !lk_wait_s(), "the right one after all of them: nothing was erased"); reload(); CHECK(!lkf.n, "and it is forgotten on the disk too");
    /* a real start: the clock that only goes forward starts again; the one on the wall jumps */
    lk_given = 0; for (int i = 0; i < 7; i++) { lk_pin_check("0000"); mono += lk_wait_s(); wall_clock += 1; if (i == 5) mono += 1; }
    lk_fails_save(); lkf.n = 7; lkf.end = mono + 300; lk_fails_save();
    mono = 12; wall_clock += 100; reload(); CHECK(lk_wait_s() == 200, "started again 100 s later: %d", lk_wait_s());
    wall_clock -= 40000000; reload(); CHECK(lk_wait_s() == 300, "the clock went back more than a year: at most the whole wait again (%d)", lk_wait_s());
    mono += 301; CHECK(!lk_wait_s(), "and it ends"); wall_clock += 80000000; reload(); CHECK(!lk_wait_s() && lkf.n == 7, "the clock far ahead: no wait, the count stays");
    puts_(LK_FAILS, "fail 2000000000\nuntil 99999999999999\n"); lk_fails_load(); CHECK(lk_wait_s() <= 3600, "absurd numbers: %d", lk_wait_s());
    puts_(LK_FAILS, "fail 6\nuntil 99999999999999\n"); lk_fails_load(); CHECK(lk_wait_s() == 60, "an end in the year 3 million: %d", lk_wait_s());
    lk_fails_clear();
}
static void t_grace(void)
{
    clean(); LK.on = 1; mono = 5000; lk_set_code("1234"); lk_given = 0; lk_off_t = mono; lk_force = 0;
    LK.grace = 0; CHECK(lk_needs_pin(), "at once"); LK.grace = 60; CHECK(!lk_needs_pin(), "within the minute"); mono += 59; CHECK(!lk_needs_pin(), "59 s"); mono += 1; CHECK(lk_needs_pin(), "60 s");
    lk_off_t = mono; lk_force = 1; CHECK(lk_needs_pin(), "after a real start whatever the grace"); lk_given = 1; CHECK(!lk_needs_pin(), "given"); lk_given = 0; lk_force = 0; lk_off_t = mono + 1e9; CHECK(!lk_needs_pin(), "never a wait to be asked");
    LK.code_n = 0; CHECK(!lk_needs_pin(), "no code");
}
static void t_reset(void)
{
    static const char *const nm[] = { "quitar-pin", "reset-pin", "quitar-pin.txt", "reset-pin.txt", "reset-pin.TXT" };
    for (int i = 0; i < 5; i++) {
        char p[200]; clean(); LK.on = 1; lk_set_code("1234"); lkf.n = 8; lkf.end = mono + 900; lk_fails_save(); snprintf(p, sizeof p, LK_SD "/%s", nm[i]); puts_(p, "");
        CHECK(lk_reset_scan() == 1 && !LK.code_n && !exists(p) && !lk_wait_s() && !exists(LK_FAILS), "%s takes the code away and goes", nm[i]);
        CHECK(LK.on == 1, "the lock screen itself stays"); reload(); CHECK(!LK.code_n && LK.on, "on the disk too"); CHECK(!lk_reset_scan(), "nothing more to do");
    }
    clean(); puts_(LK_SD "/reset-pin", ""); CHECK(lk_reset_scan() == 1 && !exists(LK_SD "/reset-pin"), "one left behind goes also without a code: it never takes a later one");
    clean(); LK.on = 1; lk_set_code("1234"); mkdir(LK_SD "/reset-pin", 0755); CHECK(!lk_reset_scan() && LK.code_n == 4, "a folder is not it"); rmdir(LK_SD "/reset-pin");
    puts_(LK_SD "/reset-pin.zip", ""); puts_(LK_SD "/resetpin", ""); CHECK(!lk_reset_scan() && LK.code_n == 4, "nor other names");
    if (system("rm -rf " ROOT "/sd")) {} CHECK(!lk_reset_scan() && LK.code_n == 4, "no card");
    if (geteuid()) {                                      /* a card that cannot be written */
        clean(); LK.on = 1; lk_set_code("1234"); puts_(LK_SD "/reset-pin", ""); chmod(LK_SD, 0555);
        CHECK(lk_reset_scan() == 1 && !LK.code_n, "read-only card: the code goes"); lk_set_code("4321"); CHECK(!lk_reset_scan() && LK.code_n == 4, "but the same file does not take the next one");
        chmod(LK_SD, 0755); struct timeval tv[2] = { { 1700000000, 0 }, { 1700000000, 0 } }; utimes(LK_SD "/reset-pin", tv); CHECK(lk_reset_scan() == 1 && !LK.code_n, "put again: it does");
        clean(); LK.on = 1; lk_set_code("1234"); CHECK(!lk_reset_scan(), "gone: forgotten"); puts_(LK_SD "/reset-pin", ""); utimes(LK_SD "/reset-pin", tv); chmod(LK_DIR, 0555);
        CHECK(!lk_reset_scan() && exists(LK_SD "/reset-pin") && LK.code_n == 4, "it could not be saved: the file waits for the next time"); chmod(LK_DIR, 0755); CHECK(lk_reset_scan() == 1 && !LK.code_n, "and then it is done");
    }
}
static void t_mark(void)
{
    struct lk_mark m; clean(); lk_mark_get(&m); CHECK(m.st == LM_NONE, "nothing: a real start");
    lkm.n = 1; lkm.t = 500; lkm.off = 420; lkm.force = 1; lkm.pid = 77; lk_mark_put(LM_LOCKED); lk_mark_get(&m); CHECK(m.st == LM_LOCKED && m.n == 1 && m.t == 500 && m.off == 420 && m.force == 1 && m.pid == 77, "locked");
    lkm.seq = 4000000000u; lk_mark_put(LM_OPEN); lk_mark_get(&m); CHECK(m.st == LM_OPEN && m.seq == 4000000000u, "open"); lk_mark_put(LM_OFF); lk_mark_get(&m); CHECK(m.st == LM_OFF, "off");
    puts_(LK_MARK, "locked 1"); lk_mark_get(&m); CHECK(m.st == LM_OPEN, "half written: not locked, and not a real start"); puts_(LK_MARK, ""); lk_mark_get(&m); CHECK(m.st == LM_OPEN, "empty");
    /* restarts while locked: three in a row are enough, whatever the supervisor waits between them */
    memset(&m, 0, sizeof m); m.st = LM_LOCKED; m.t = 1000; CHECK(lk_mark_again(&m, 1003, 0) && m.n == 1, "1st"); CHECK(lk_mark_again(&m, 1036, 0) && m.n == 2, "2nd"); CHECK(!lk_mark_again(&m, 1100, 0), "3rd: without the lock screen");
    memset(&m, 0, sizeof m); m.t = 0; for (int i = 0; i < 20; i++) CHECK(lk_mark_again(&m, 1000 + 500 * i, 0), "one every 8 minutes is not a loop (%d)", i);
    memset(&m, 0, sizeof m); m.t = 0; for (int i = 0; i < 20; i++) CHECK(lk_mark_again(&m, 1000 + 95 * i, 1) && !m.n, "the ones it asks for itself do not count");
}
int main(int argc, char **argv)
{
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    t_pbkdf2(); t_defaults(); t_code(); t_limits(); t_broken(); t_save(); t_waits(); t_grace(); t_reset(); t_mark();
    if (system("chmod -R u+w " ROOT "; rm -rf " ROOT)) {}
    printf("lock_test: %d checks passed, %d failed\n", passes, fails); return fails != 0;
}
