/* backup_test.c - ByOS backups (src/backup_core.inc.c) on the PC: makes a backup of a fake
 * /usr/data, checks it with the system's tar, restores it into an empty folder, and checks that
 * damaged, cut, tampered or hostile archives are refused before anything is written. Also the
 * name rules (what may be restored), secrets on/off and the pruning of automatic copies. A backup
 * written by an older version (tests/fixtures/backup/with_headphones.tar, from ByOS 1.2.6) restores too.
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

#define LOCK_SALT "00112233445566778899aabbccddeeff"
#define LOCK_HASH "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"
#define LOCK_CONF(on, code) "# ByOS lock screen\non " on "\ngrace 60\nclock_h 200\nwall /usr/data/mnt/sd_0/A photo.jpg\n" code "end 1\n"
static void fill_root(void)
{
    if (system("rm -rf " T " && mkdir -p " T "/root " T "/sd")) {}
    put("hibymod/shell/launcher.conf", "# launcher de hibymod\nlayout 2\norder 3\ncc v2 npwide wifi bt\n");
    put("hibymod/shell/keyboard.conf", "kb 3\n");
    put("hibymod/shell/hibyshell", "BINARY");                          /* not a setting: never */
    put("hibymod/shell/lock.conf", LOCK_CONF("1", "code 4 9000 " LOCK_SALT " " LOCK_HASH "\n"));     /* the lock screen: without its code */
    put("hibymod/shell/lock.fails", "fail 7\nuntil 99\n");           /* never */
    put("hibymod/shell/lock_wall.raw", "PICTURE");
    put("hibymod/appdata/byos-lockscreen/lock.conf", "stale\n");      /* what an older ByOS leaves when it restores one: not twice in the archive */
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
    put("hibymod/buds/shell.conf", "anc 1\n");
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

/* the lock screen: its look travels, a code never comes with it, the player's own stays */
static char *lock_now(void) { return slurp(BAK_ROOT "/hibymod/shell/lock.conf", 0); }
static void test_lock(const char *path)
{
    static const char in[] = LOCK_CONF("1", "");
    char cmd[600]; snprintf(cmd, sizeof cmd, "tar xOf '%s' data/" BAK_LOCK "/lock.conf > " T "/lock.txt", path);
    CHECK(!system(cmd), "the lock screen is not in the backup"); char *t = slurp(T "/lock.txt", 0);
    CHECK(t && !strcmp(t, in), "in the archive: %s", t ? t : "nothing"); free(t);
    CHECK(tar_has(path, "data/" BAK_LOCK "/lock_wall.raw"), "its picture"); snprintf(cmd, sizeof cmd, "tar tf '%s' | grep -q 'lock.fails\\|shell/lock'", path); CHECK(system(cmd), "the wrong codes, or a path that older versions refuse");
    snprintf(cmd, sizeof cmd, "grep -qa '" LOCK_HASH "\\|" LOCK_SALT "' '%s'", path); CHECK(system(cmd), "the hash of the code is in the archive");

    if (system("rm -rf " T "/root && mkdir -p " T "/root")) {}          /* an empty player */
    CHECK(bak_restore(path), "restore: %s", bak_err); t = lock_now(); CHECK(t && !strcmp(t, in), "on an empty player: %s", t ? t : "nothing"); free(t);
    t = slurp(BAK_ROOT "/hibymod/shell/lock_wall.raw", 0); CHECK(t && !strcmp(t, "PICTURE"), "its picture back"); free(t);
    CHECK(!exists("hibymod/appdata/byos-lockscreen") && !exists("hibymod/shell/lock.fails"), "written where it does not belong");

    put("hibymod/shell/lock.conf", LOCK_CONF("0", "code 6 5000 " LOCK_HASH " x\n")); put("hibymod/shell/lock.fails", "fail 5\nuntil 99\n");     /* a player with its own code */
    CHECK(bak_restore(path), "restore: %s", bak_err); t = lock_now(); CHECK(t && strstr(t, "\ncode 6 5000 " LOCK_HASH " x\nend 1\n") && strstr(t, "\non 1\ncode") && strstr(t, "clock_h 200\n"), "the player's code: %s", t ? t : "nothing"); free(t);
    CHECK(exists("hibymod/shell/lock.fails"), "the waits go on: a restore is not a way round them");
    put("hibymod/shell/lock.conf", "on 1\ncode 6 5000 a b\n"); bak_restore(path); t = lock_now(); CHECK(t && !strcmp(t, in), "a damaged one is no lock (lk_load): %s", t ? t : "nothing"); free(t);

    static const struct { const char *what, *text; int same; } bad[] = {      /* made by hand; same: the player's stays as it was */
        { "with a code", "on 1\n \tcode 4 9000 a b\ncode\t4 9000 a b\ncodex 1\nend 1\ncode 4 9000 a b\n", 0 }, { "cut", "on 1\nclock_h 9", 1 }, { "empty", "", 1 }, { "no end of line", "on 1\nend 1", 0 } };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        put("hibymod/shell/lock.conf", LOCK_CONF("1", "")); int f = open(T "/hand.tar", O_WRONLY | O_CREAT | O_TRUNC, 0644); size_t n = strlen(bad[i].text);
        bak_tar_head(f, "data/" BAK_LOCK "/lock.conf", (long long)n, 0); bak_wall(f, bad[i].text, n); bak_tar_pad(f, (long long)n);
        bak_tar_head(f, "data/" BAK_LOCK "/other", 3, 0); bak_wall(f, "abc", 3); bak_tar_pad(f, 3); static const char z[1024]; bak_wall(f, z, sizeof z); close(f);
        CHECK(bak_restore(T "/hand.tar"), "%s: %s", bad[i].what, bak_err); t = lock_now(); CHECK(t && !strstr(t, "code ") && !strstr(t, "code\t") && strlen(t) > 6 && !strcmp(t + strlen(t) - 6, "end 1\n") && (strcmp(t, in) == 0) == bad[i].same, "%s: %s", bad[i].what, t ? t : "nothing"); free(t);
        CHECK(!exists("hibymod/appdata/byos-lockscreen"), "%s: another name was written", bad[i].what);
    }
    if (system("rm -rf " T "/root && cp -r " T "/orig " T "/root")) {}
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
        "hibymod/buds/shell.conf", "peq/Truthear Hexa.peq", "hibymod/shell/wall_custom.raw" };
    for (unsigned i = 0; i < sizeof same_files / sizeof *same_files; i++) {
        char a[400], b[400]; snprintf(a, sizeof a, T "/orig/%s", same_files[i]); snprintf(b, sizeof b, BAK_ROOT "/%s", same_files[i]);
        CHECK(same(a, b), "restored %s differs", same_files[i]);
    }
    CHECK(!exists("hibymod/scrobble.conf") && !exists("hibymod/shell/hibyshell"), "restored more than it should");
    { DIR *d = opendir(BAK_ROOT "/hibymod/shell"); struct dirent *e; while (d && (e = readdir(d))) CHECK(!strstr(e->d_name, ".bktmp") && !strstr(e->d_name, ".baktmp"), "temp left: %s", e->d_name); if (d) closedir(d); }
    if (system("rm -rf " T "/root && cp -r " T "/orig " T "/root")) {}

    test_lock(path);

    /* a backup of ByOS 1.2.6, with the headphones' devices and preferences: everything comes back */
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
            "hibymod/buds/shell.conf", "hibymod/scrobble.conf", "hibymod/spotify/token.conf" };
        for (unsigned i = 0; i < sizeof came / sizeof *came; i++) {
            char a[400], b[400]; snprintf(a, sizeof a, T "/orig/%s", came[i]); snprintf(b, sizeof b, BAK_ROOT "/%s", came[i]);
            CHECK(same(a, b), "old backup: %s differs", came[i]);
        }
        CHECK(exists("hibymod/buds/known.txt"), "old backup: the known headphones were not written");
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
