/* backup_test.c - ByOS backups (src/backup_core.inc.c) on the PC: makes a backup of a fake
 * /usr/data, checks it with the system's tar, restores it into an empty folder, and checks that
 * damaged, cut, tampered or hostile archives are refused before anything is written. Also the
 * name rules (what may be restored), secrets on/off and the pruning of automatic copies. A backup
 * made before the Headphones app was removed (tests/fixtures/backup/with_headphones.tar, written by
 * that older code) must still restore, without its data/hibymod/buds entries.
 *   bash tests/backup_test.sh */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define T "/tmp/bak_test"
#define BAK_ROOT T "/root"
#define BAK_SD_ROOT T "/sd"
#define BAK_SD_ANY 1
static int set_calls; static char set_got[4096];
#include "backup_core.inc.c"
static int bak_settings_text(char *buf, size_t cap) { return snprintf(buf, cap, "#BYOS-SETTINGS 1\n@section sound\ngain 1\n"); }
static int bak_settings_apply(char *buf, size_t n) { set_calls++; snprintf(set_got, sizeof set_got, "%.*s", (int)n, buf); return 1; }

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void put(const char *rel, const char *text)
{
    char p[400]; snprintf(p, sizeof p, BAK_ROOT "/%s", rel);
    char d[400]; snprintf(d, sizeof d, "%s", p); *strrchr(d, '/') = 0; bak_mkdirs(d);
    FILE *f = fopen(p, "w"); fputs(text, f); fclose(f);
}
static char *slurp(const char *p, long *n)
{
    FILE *f = fopen(p, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long k = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc(k + 1); if (fread(b, 1, k, f) != (size_t)k) k = 0; b[k] = 0; fclose(f); if (n) *n = k; return b;
}
static int same(const char *a, const char *b) { long na, nb; char *x = slurp(a, &na), *y = slurp(b, &nb); int r = x && y && na == nb && !memcmp(x, y, na); free(x); free(y); return r; }
static int exists(const char *rel) { char p[400]; snprintf(p, sizeof p, BAK_ROOT "/%s", rel); return !access(p, F_OK); }
static int tar_has(const char *bak, const char *name)
{
    char cmd[600]; snprintf(cmd, sizeof cmd, "tar tf '%s' 2>/dev/null | grep -qx '%s'", bak, name);
    return !system(cmd);
}

static void fill_root(void)
{
    if (system("rm -rf " T " && mkdir -p " T "/root " T "/sd")) {}
    put("hibymod/shell/launcher.conf", "# launcher de hibymod\nlayout 2\norder 3\ncc v2 npwide wifi bt\n");
    put("hibymod/shell/keyboard.conf", "kb 3\n");
    put("hibymod/shell/hibyshell", "BINARY");                          /* not a setting: never */
    put("hibymod/power.conf", "mode 1\n");
    put("hibymod/store_repos.conf", "https://example.org/repo.json\n");
    put("hibymod/mseb_presets.txt", "Warm\t80\t1,2,3,4,5,6,7,8,9,10\n");
    put("hibymod/appdata/freemusic/sources.tsv", "jamendo\t1\n");
    put("hibymod/appdata/freemusic/pw_1234abcd", "hunter2\n");          /* secret */
    put("hibymod/appdata/freemusic/jamendo_client_id", "abcd\n");      /* secret */
    put("hibymod/appdata/podcasts/subs.tsv", "https://feeds.example/1.xml\n");
    put("hibymod/appdata/radio/stations.tsv", "Radio 3\thttp://x\n");
    put("hibymod/appdata/radio/stations.tsv.tmp", "half\n");          /* junk */
    put("hibymod/appdata/podcasts/cache/big.json", "cache\n");         /* cache: never */
    put("hibymod/buds/shell.conf", "anc 1\n");                         /* the removed Headphones app: an updated player may still have its folder; never in a new backup */
    put("hibymod/buds/hibybudsd.log", "log\n");                        /* junk */
    put("peq/Truthear Hexa.peq", "Preamp: -3 dB\nFilter 1: ON PK Fc 100 Hz Gain 2 dB Q 1\n");
    put("hibymod/scrobble.conf", "lfm_sk=SECRET\nlfm_on=1\n");          /* secret */
    put("hibymod/spotify/token.conf", "refresh_token abc\n");          /* secret */
    put("hibymod/appdata/books/huge.bin", ""); { char p[400]; snprintf(p, sizeof p, BAK_ROOT "/hibymod/appdata/books/huge.bin"); FILE *f = fopen(p, "w"); for (int i = 0; i < (3 << 20) / 64; i++) fputs("0123456789012345678901234567890123456789012345678901234567890123", f); fclose(f); }
    if (symlink("/etc/passwd", BAK_ROOT "/hibymod/appdata/radio/link")) {}
    { char p[400]; snprintf(p, sizeof p, BAK_ROOT "/hibymod/shell/wall_custom.raw"); FILE *f = fopen(p, "wb"); for (int i = 0; i < 320 * 480; i++) { uint16_t v = (uint16_t)(i * 7); fwrite(&v, 2, 1, f); } fclose(f); }
}

static void test_names(void)
{
    CHECK(bak_allowed("hibymod/shell/launcher.conf"), "launcher.conf");
    CHECK(bak_allowed("peq/Hexa.peq"), "peq");
    CHECK(bak_allowed("hibymod/appdata/podcasts/subs.tsv"), "appdata");
    CHECK(!bak_allowed("hibymod/shell/hibyshell"), "binary");
    CHECK(!bak_allowed("hibymod/appdata/../shell/hibyshell"), "dotdot");
    CHECK(!bak_allowed("hibymod/appdata/./x"), "dot");
    CHECK(!bak_allowed("/etc/passwd"), "absolute");
    CHECK(!bak_allowed("hibymod/appdata"), "the folder itself");
    CHECK(!bak_allowed("hibymod/appdatax/y"), "prefix");
    CHECK(!bak_allowed("hibymod/appdata/a\\b"), "backslash");
    CHECK(!bak_allowed("hibymod/appdata/x.tmp"), "tmp");
    CHECK(!bak_allowed("hibymod/appdata/podcasts/cache/x"), "cache");
    CHECK(!bak_allowed("usr/bin/hibyos_install.sh"), "outside");
    CHECK(bak_allowed("hibymod/scrobble.conf") & BAKI_SECRET, "scrobble secret");
    CHECK(bak_allowed("hibymod/appdata/freemusic/pw_1") & BAKI_SECRET, "pw secret");
    CHECK(!(bak_allowed("hibymod/appdata/freemusic/sources.tsv") & BAKI_SECRET), "sources not secret");
    CHECK(bak_allowed("hibymod/buds/known.txt") & BAKI_GONE, "the old headphones folder: accepted, marked as gone");
    CHECK(!(bak_allowed("hibymod/appdata/podcasts/subs.tsv") & BAKI_GONE) && !(bak_allowed("hibymod/shell/launcher.conf") & BAKI_GONE), "a live path marked as gone");
}

/* a hand-made archive with a correct manifest, to see the name rules hold on restore */
static void evil(const char *path, const char *ename, int with_info)
{
    int f = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    char info[200]; bak_info_lines(info, sizeof info, "test", 0);
    const char *body = "pwned\n";
    char man[1000]; int n = 0;
    if (with_info) { bak_tar_head(f, "byos-backup.info", strlen(info), 0); bak_wall(f, info, strlen(info)); bak_tar_pad(f, strlen(info)); }
    bak_tar_head(f, ename, strlen(body), 0); bak_wall(f, body, strlen(body)); bak_tar_pad(f, strlen(body));
    n = snprintf(man, sizeof man, "%sfiles %d\nbytes 0\n", info, with_info ? 2 : 1);
    if (with_info) n += snprintf(man + n, sizeof man - n, "f %zu %08x byos-backup.info\n", strlen(info), (unsigned)bak_crc(0, info, strlen(info)));
    n += snprintf(man + n, sizeof man - n, "f %zu %08x %s\n", strlen(body), (unsigned)bak_crc(0, body, strlen(body)), ename);
    bak_tar_head(f, "MANIFEST", n, 0); bak_wall(f, man, n); bak_tar_pad(f, n);
    static const char z[1024]; bak_wall(f, z, sizeof z); close(f);
}

int main(void)
{
    test_names();
    fill_root();
    if (getenv("BAK_FIXTURE")) {          /* a small backup for the apps' tests (core/src/testFixtures/resources/backup) */
        if (system("rm -f " BAK_ROOT "/hibymod/shell/wall_custom.raw " BAK_ROOT "/hibymod/appdata/books/huge.bin")) {}
        char fx[96], fxp[400], cmd[900];
        if (!bak_create("", 1, "ByOS 1.2.0", fx, sizeof fx)) { printf("fixture: %s\n", bak_err); return 1; }
        snprintf(fxp, sizeof fxp, BAK_DIR "/%s", fx); snprintf(cmd, sizeof cmd, "cp '%s' '%s'", fxp, getenv("BAK_FIXTURE"));
        if (system(cmd)) return 1;
        printf("fixture: %s\n", getenv("BAK_FIXTURE")); return 0;
    }
    char name[96], path[400]; struct bak_info in;
    CHECK(bak_create("", 0, "ByOS 1.2.0", name, sizeof name), "create: %s", bak_err);
    snprintf(path, sizeof path, BAK_DIR "/%s", name);
    printf("backup: %s\n", name);
    CHECK(!strncmp(name, "byos-backup-20", 14) && bak_suffix(name, ".tar"), "name %s", name);
    /* any tar reads it */
    CHECK(!system("tar tf " BAK_DIR "/*.tar > /dev/null"), "system tar cannot read it");
    CHECK(tar_has(path, "byos-backup.info") && tar_has(path, "MANIFEST") && tar_has(path, "settings.byos-settings"), "base entries");
    CHECK(tar_has(path, "data/hibymod/shell/launcher.conf"), "launcher.conf");
    CHECK(tar_has(path, "data/peq/Truthear Hexa.peq"), "peq preset");
    CHECK(tar_has(path, "data/hibymod/appdata/podcasts/subs.tsv"), "podcasts");
    CHECK(tar_has(path, "data/hibymod/appdata/freemusic/sources.tsv"), "music sources");
    CHECK(tar_has(path, "data/hibymod/store_repos.conf"), "store repos");
    CHECK(tar_has(path, "data/hibymod/shell/wall_custom.raw"), "wallpaper");
    CHECK(!tar_has(path, "data/hibymod/shell/hibyshell"), "binary included");
    CHECK(!tar_has(path, "data/hibymod/scrobble.conf") && !tar_has(path, "data/hibymod/spotify/token.conf") && !tar_has(path, "data/hibymod/appdata/freemusic/pw_1234abcd") && !tar_has(path, "data/hibymod/appdata/freemusic/jamendo_client_id"), "secrets without asking");
    CHECK(!tar_has(path, "data/hibymod/appdata/radio/stations.tsv.tmp") && !tar_has(path, "data/hibymod/buds/hibybudsd.log") && !tar_has(path, "data/hibymod/appdata/podcasts/cache/big.json"), "junk included");
    CHECK(!tar_has(path, "data/hibymod/buds/shell.conf"), "the removed headphones folder included");
    CHECK(!tar_has(path, "data/hibymod/appdata/books/huge.bin"), "big file included");
    CHECK(!tar_has(path, "data/hibymod/appdata/radio/link"), "symlink included");
    CHECK(bak_read_info(name, &in) && !strcmp(in.version, "ByOS 1.2.0") && in.secrets == 0, "info");
    CHECK(bak_verify(path, &in), "verify: %s", bak_err);
    printf("files %d, %lld bytes\n", in.files, in.bytes);

    /* restore into an empty /usr/data */
    if (system("cp -r " T "/root " T "/orig && rm -rf " T "/root && mkdir -p " T "/root")) {}
    set_calls = 0;
    CHECK(bak_restore(path), "restore: %s", bak_err);
    CHECK(set_calls == 1 && strstr(set_got, "gain 1"), "settings hook");
    const char *same_files[] = { "hibymod/shell/launcher.conf", "hibymod/shell/keyboard.conf", "hibymod/power.conf", "hibymod/store_repos.conf",
        "hibymod/mseb_presets.txt", "hibymod/appdata/freemusic/sources.tsv", "hibymod/appdata/podcasts/subs.tsv", "hibymod/appdata/radio/stations.tsv",
        "peq/Truthear Hexa.peq", "hibymod/shell/wall_custom.raw" };
    for (unsigned i = 0; i < sizeof same_files / sizeof *same_files; i++) {
        char a[400], b[400]; snprintf(a, sizeof a, T "/orig/%s", same_files[i]); snprintf(b, sizeof b, BAK_ROOT "/%s", same_files[i]);
        CHECK(same(a, b), "restored %s differs", same_files[i]);
    }
    CHECK(!exists("hibymod/scrobble.conf") && !exists("hibymod/shell/hibyshell") && !exists("hibymod/buds"), "restored more than it should");
    { DIR *d = opendir(BAK_ROOT "/hibymod/shell"); struct dirent *e; while (d && (e = readdir(d))) CHECK(!strstr(e->d_name, ".bktmp") && !strstr(e->d_name, ".baktmp"), "temp left: %s", e->d_name); if (d) closedir(d); }
    if (system("rm -rf " T "/root && cp -r " T "/orig " T "/root")) {}

    /* a backup from before the Headphones app was removed: accepted whole, its headphones entries
     * skipped, everything else written */
    {
        const char *old = "tests/fixtures/backup/with_headphones.tar";
        CHECK(tar_has(old, "data/hibymod/buds/shell.conf") && tar_has(old, "data/hibymod/buds/known.txt"), "%s is not a backup with the headphones folder", old);
        if (system("rm -rf " T "/root && mkdir -p " T "/root")) {}
        set_calls = 0;
        CHECK(bak_verify(old, &in), "old backup refused: %s", bak_err);
        CHECK(bak_restore(old), "old backup not restored: %s", bak_err);
        CHECK(set_calls == 1 && strstr(set_got, "gain 1"), "old backup: settings hook");
        const char *came[] = { "hibymod/shell/launcher.conf", "hibymod/shell/keyboard.conf", "hibymod/power.conf", "hibymod/store_repos.conf", "hibymod/mseb_presets.txt",
            "hibymod/appdata/freemusic/sources.tsv", "hibymod/appdata/podcasts/subs.tsv", "hibymod/appdata/radio/stations.tsv", "peq/Truthear Hexa.peq",
            "hibymod/scrobble.conf", "hibymod/spotify/token.conf" };
        for (unsigned i = 0; i < sizeof came / sizeof *came; i++) {
            char a[400], b[400]; snprintf(a, sizeof a, T "/orig/%s", came[i]); snprintf(b, sizeof b, BAK_ROOT "/%s", came[i]);
            CHECK(same(a, b), "old backup: %s differs", came[i]);
        }
        CHECK(!exists("hibymod/buds"), "old backup: the headphones folder was written");
        if (system("rm -rf " T "/root && cp -r " T "/orig " T "/root")) {}
    }

    /* with the accounts */
    sleep(0);
    char name2[96]; CHECK(bak_create("auto", 1, "ByOS 1.2.0", name2, sizeof name2), "create secrets");
    char path2[400]; snprintf(path2, sizeof path2, BAK_DIR "/%s", name2);
    CHECK(tar_has(path2, "data/hibymod/scrobble.conf") && tar_has(path2, "data/hibymod/spotify/token.conf") && tar_has(path2, "data/hibymod/appdata/freemusic/pw_1234abcd"), "secrets asked for");
    CHECK(bak_read_info(name2, &in) && in.secrets == 1, "info secrets");
    CHECK(strcmp(name, name2), "same name twice");

    /* damaged copies: nothing written */
    long n; char *raw = slurp(path, &n);
    char bad[400]; snprintf(bad, sizeof bad, BAK_DIR "/byos-backup-bad.tar");
    struct { const char *what; long cut; long flip; } cases[] = { { "cut in half", n / 2, -1 }, { "cut at the end", n - 1100, -1 }, { "a data byte", n, 2560 + 10 }, { "a header byte", n, 1536 + 10 }, { "the manifest", n, -2 } };
    for (unsigned c = 0; c < sizeof cases / sizeof *cases; c++) {
        char *b = malloc(n); memcpy(b, raw, n);
        long len = cases[c].cut;
        if (cases[c].flip >= 0) b[cases[c].flip] ^= 0x5a;
        if (cases[c].flip == -2) { char *m = memmem(b, n, "\nf ", 3); if (m) m[3] = m[3] == '9' ? '8' : '9'; }
        FILE *f = fopen(bad, "wb"); fwrite(b, 1, len, f); fclose(f); free(b);
        CHECK(!bak_verify(bad, &in), "accepted: %s", cases[c].what);
        printf("refused (%s): %s\n", cases[c].what, bak_err);
    }
    free(raw);
    const char *evils[] = { "data/hibymod/shell/hibyshell", "data/../../etc/passwd", "data/hibymod/appdata/../../shell/hibyshell", "etc/passwd", "data//hibymod/power.conf" };
    for (unsigned i = 0; i < sizeof evils / sizeof *evils; i++) {
        evil(bad, evils[i], 1);
        CHECK(!bak_verify(bad, &in), "hostile entry accepted: %s", evils[i]);
        printf("refused (%s): %s\n", evils[i], bak_err);
    }
    evil(bad, "data/hibymod/power.conf", 0);
    CHECK(!bak_verify(bad, &in), "no info entry accepted");
    evil(bad, "data/hibymod/power.conf", 1);
    CHECK(bak_verify(bad, &in), "a good hand-made archive refused: %s", bak_err);
    unlink(bad);

    /* list and prune: only automatic copies go, newest first */
    for (int i = 0; i < 6; i++) { char p[400]; snprintf(p, sizeof p, BAK_DIR "/byos-backup-auto-2026010%d-1000.tar", i + 1); FILE *f = fopen(p, "w"); fclose(f); }
    struct bak_file l[64]; int nl = bak_list(l, 64);
    CHECK(nl == 8, "list %d", nl);
    bak_prune(BAK_KEEP_AUTO);
    nl = bak_list(l, 64); int na = 0, hit_old = 0;
    for (int i = 0; i < nl; i++) { na += l[i].automatic; if (strstr(l[i].name, "20260101")) hit_old = 1; }
    CHECK(na == BAK_KEEP_AUTO && !hit_old, "prune kept %d auto", na);
    CHECK(nl == BAK_KEEP_AUTO + 1, "the user's copy pruned? %d", nl);
    CHECK(!strcmp(bak_stamp(l[0].name), bak_stamp(name)) || !strcmp(l[0].name, name2) || !strcmp(l[0].name, name), "newest first: %s", l[0].name);

    /* the page's own settings */
    BAK.automatic = 1; BAK.secrets = 0; BAK.last = 1234; bak_conf_save(); BAK.automatic = 0; BAK.last = 0; bak_conf_load();
    CHECK(BAK.automatic == 1 && BAK.last == 1234, "backup.conf");

    if (system("rm -rf " T)) {}
    printf(fails ? "backup_test: %d FAILED\n" : "backup_test: all passed\n", fails);
    return fails != 0;
}
