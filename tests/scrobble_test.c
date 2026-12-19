/* scrobble_test.c - scrobbling (src/scrobble_core.inc.c) on the PC:
 *   1. MD5 and Last.fm api_sig against known vectors (hashlib);
 *   2. the play rules: half or 4 minutes of real listening, pauses and seeks, short tracks,
 *      repeats, untagged files, radio, nobody signed in;
 *   3. the queue: compaction, pending limit, recent list;
 *   4. end to end with hibynet (x86) and fake Last.fm / ListenBrainz servers (scrobble_fake.py):
 *      QR sign-in with the session arriving after two polls, ListenBrainz token check,
 *      now playing, batches with an ignored play, an invalid session, ListenBrainz down.
 *   bash tests/scrobble_test.sh */
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static int verbose;
static void lg(const char *f, ...) { if (!verbose) return; va_list a; va_start(a, f); vprintf(f, a); va_end(a); printf("\n"); }
enum { NP_SRC_NONE, NP_SRC_SHIM, NP_SRC_PROC, NP_SRC_LAST };
struct np_info { int source, playing, stopped; char path[400]; char title[160], artist[128], album[128]; int duration_ms, position_ms, rate, bits, channels; uint32_t track_id; int tagged; };
#define SCR_NO_THREAD 1
#include "scrobble_core.inc.c"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int qcount(char lf, char lb)      /* lines in the queue with those states ('*' = any) */
{
    FILE *f = fopen(SCR_QFILE, "r"); if (!f) return 0;
    char l[700]; struct scr_item it; int n = 0;
    while (fgets(l, sizeof l, f)) if (scr_parse(l, &it) && (lf == '*' || it.st[0] == lf) && (lb == '*' || it.st[1] == lb)) n++;
    fclose(f); return n;
}
static void reset_queue(void) { unlink(SCR_QFILE); scr_pend[0] = scr_pend[1] = 0; memset(&scr_play, 0, sizeof scr_play); scr_np.on = 0; }
/* play one track: secs of wall time at 1 s steps; playing[i] / pos[i] from callbacks */
static struct np_info T;
static void track(uint32_t id, const char *artist, const char *title, int dur_s)
{
    memset(&T, 0, sizeof T);
    T.source = NP_SRC_SHIM; T.playing = 1; T.track_id = id; T.tagged = 3; T.duration_ms = dur_s * 1000; T.position_ms = 0;
    snprintf(T.path, sizeof T.path, "/usr/data/mnt/sd_0/%s/%s.flac", artist, title);
    snprintf(T.artist, sizeof T.artist, "%s", artist); snprintf(T.title, sizeof T.title, "%s", title); snprintf(T.album, sizeof T.album, "Album of %s", artist);
}
static double clk = 1e6; static long wall = 1765800000;
static void tick(int n) { for (int i = 0; i < n; i++) { scr_feed(&T, clk, wall); clk += 1000; wall++; if (T.playing && T.position_ms >= 0) T.position_ms += 1000; } }

static void test_md5(void)
{
    char h[33];
    scr_md5_hex("", 0, h); CHECK(!strcmp(h, "d41d8cd98f00b204e9800998ecf8427e"), "md5('') %s", h);
    const char *q = "The quick brown fox jumps over the lazy dog";
    scr_md5_hex(q, strlen(q), h); CHECK(!strcmp(h, "9e107d9d372bb6826bd81d3542a419d6"), "md5(fox) %s", h);
    char a[1000]; memset(a, 'a', sizeof a); scr_md5_hex(a, sizeof a, h); CHECK(!strcmp(h, "cabe45dcc9ae5b66ba86600cca6b8ba8"), "md5(a*1000) %s", h);
    for (int n = 50; n < 70; n++) { scr_md5_hex(a, (size_t)n, h); CHECK(strlen(h) == 32, "md5 length at %d", n); }   /* padding edges */
    /* api_sig: sorted names, values, then the secret (vectors from hashlib) */
    struct scr_kv kv[4] = { { "token" }, { "method" }, { "api_key" } };
    snprintf(kv[0].v, sizeof kv[0].v, "0123456789abcdef0123456789abcdef"); snprintf(kv[1].v, sizeof kv[1].v, "auth.getSession"); snprintf(kv[2].v, sizeof kv[2].v, "b25b959554ed76058ac220b7b2e0a026");
    scr_lfm_sig(kv, 3, "425b55975eed76058ac220b7b2e0a026", h); CHECK(!strcmp(h, "41bfdd26646396c0360859d7c8a006a5"), "api_sig %s", h);
    struct scr_kv k2[5] = { { "track" }, { "sk" }, { "artist" }, { "method" }, { "api_key" } };
    snprintf(k2[0].v, 200, "Jóga"); snprintf(k2[1].v, 200, "SK"); snprintf(k2[2].v, 200, "Björk"); snprintf(k2[3].v, 200, "track.updateNowPlaying"); snprintf(k2[4].v, 200, "b25b959554ed76058ac220b7b2e0a026");
    scr_lfm_sig(k2, 5, "425b55975eed76058ac220b7b2e0a026", h); CHECK(!strcmp(h, "4be97c5ea3c05d91d8636e66580ee023"), "api_sig UTF-8 %s", h);
    char e[64]; scr_urlenc("Sigur Rós & co/1", e, sizeof e); CHECK(!strcmp(e, "Sigur%20R%C3%B3s%20%26%20co%2F1"), "urlenc %s", e);
    char j[64]; scr_jesc("a\"b\\c\n", j, sizeof j); CHECK(!strcmp(j, "a\\\"b\\\\c\\u000a"), "json escape %s", j);
}
static void test_rules(void)
{
    /* signed in (fake) to both so plays are queued */
    snprintf(SCR.lfm_sk, sizeof SCR.lfm_sk, "x"); snprintf(SCR.lb_token, sizeof SCR.lb_token, "y"); SCR.lfm_on = SCR.lb_on = 1;
    reset_queue();
    /* 200 s track: queued after 100 s of listening, with its start time */
    track(1, "Miles Davis", "So What", 200); long t0 = wall;
    tick(99); CHECK(qcount('*', '*') == 0, "queued before half");
    tick(2); CHECK(qcount('P', 'P') == 1, "not queued at half (%d)", qcount('*', '*'));
    { FILE *f = fopen(SCR_QFILE, "r"); char l[700] = ""; struct scr_item it; if (f) { if (fgets(l, sizeof l, f)) {} fclose(f); }
      CHECK(scr_parse(l, &it) && it.ts == t0 && it.dur == 200 && !strcmp(it.title, "So What") && !strcmp(it.album, "Album of Miles Davis"), "line: %s", l); }
    CHECK(scr_np.on && !strcmp(scr_np.title, "So What"), "now playing not raised");
    tick(150); CHECK(qcount('*', '*') == 1, "queued twice");
    /* pauses do not count */
    reset_queue(); track(2, "Satie", "Gymnopedie No. 1", 200);
    tick(60); T.playing = 0; tick(300); T.playing = 1; tick(30); CHECK(qcount('*', '*') == 0, "pause counted");
    tick(15); CHECK(qcount('*', '*') == 1, "not queued after pause");
    /* seeking forward does not count: 10 s, jump to 90 %, still needs 100 s of real time */
    reset_queue(); track(3, "Coltrane", "Blue Train", 600);
    tick(10); T.position_ms = 540000; tick(100); CHECK(qcount('*', '*') == 0, "seek counted");
    tick(140); CHECK(qcount('*', '*') == 1, "600 s track not queued at 4 min");
    /* 25 s track: never */
    reset_queue(); track(4, "Short", "Intro", 25); tick(40); CHECK(qcount('*', '*') == 0, "short track queued");
    /* repeat as a new open (new id): twice */
    reset_queue(); track(5, "Daft Punk", "Touch", 120); tick(70); T.track_id = 6; T.position_ms = 0; tick(70);
    CHECK(qcount('*', '*') == 2, "repeat (new id) gave %d", qcount('*', '*'));
    /* repeat with the same id (/proc source): position back to the start after half */
    reset_queue(); track(7, "Radiohead", "Reckoner", 120); T.source = NP_SRC_PROC; tick(100); T.position_ms = 1000; tick(70);
    CHECK(qcount('*', '*') == 2, "repeat (same id) gave %d", qcount('*', '*'));
    /* untagged, radio, stopped, unknown source: never */
    reset_queue(); track(8, "Folder", "01 Track", 200); T.tagged = 1; tick(200); CHECK(qcount('*', '*') == 0, "untagged queued");
    track(9, "Radio", "Stream", 200); snprintf(T.path, sizeof T.path, "/usr/data/mnt/sd_0/ByOS/cache/radio/x.mp3"); tick(200); CHECK(qcount('*', '*') == 0, "radio queued");
    track(10, "A", "B", 200); T.source = NP_SRC_LAST; tick(200); CHECK(qcount('*', '*') == 0, "last-known queued");
    /* only one service on: the other gets '-' */
    reset_queue(); SCR.lfm_on = 0; track(11, "Bach", "Prelude", 100); tick(60); CHECK(qcount('-', 'P') == 1, "service off not '-'");
    /* nobody: nothing */
    reset_queue(); SCR.lb_on = 0; track(12, "Bach", "Fugue", 100); tick(60); CHECK(qcount('*', '*') == 0, "queued with no service");
    SCR.lfm_on = SCR.lb_on = 1; SCR.lfm_sk[0] = SCR.lb_token[0] = 0;
}
static void test_queue(void)
{
    reset_queue(); snprintf(SCR.lfm_sk, sizeof SCR.lfm_sk, "x"); SCR.lfm_on = 1; SCR.lb_on = 0;
    for (int i = 0; i < SCR_QMAX + 30; i++) { char t[32]; snprintf(t, sizeof t, "T%d", i); scr_enqueue(1765800000L + i, 180, "Artist", t, ""); }
    scr_rewrite(0, 0, 0, 0);
    CHECK(qcount('P', '-') == SCR_QMAX && scr_pend[0] == SCR_QMAX, "pending cap: %d (count %d)", qcount('P', '-'), scr_pend[0]);
    /* the newest are kept */
    struct scr_item r[5]; int n = scr_recent(r, 5);
    CHECK(n == 5 && !strcmp(r[0].title, "T2029") && !strcmp(r[4].title, "T2025"), "recent order: %s .. %s", n ? r[0].title : "", n ? r[n - 1].title : "");
    /* mark the first 1000 sent: only SCR_KEEP_DONE of them stay */
    static int idx[1000]; static char st[1000];
    for (int k = 0; k < 1000; k++) { idx[k] = k; st[k] = 'S'; }
    scr_rewrite(0, idx, st, 1000);
    CHECK(qcount('S', '-') == SCR_KEEP_DONE && qcount('P', '-') == SCR_QMAX - 1000 && scr_pend[0] == SCR_QMAX - 1000, "compaction: %d sent, %d pending", qcount('S', '-'), qcount('P', '-'));
    /* tabs and line breaks in tags never break a line */
    reset_queue(); scr_enqueue(1765800000L, 100, "A\tB", "C\nD", "E\rF"); CHECK(qcount('P', '-') == 1, "dirty tags");
    SCR.lfm_sk[0] = 0; SCR.lb_on = 1;
}

/* the two keys: the user's wins, the ByOS key on request, a change of key drops the session */
static void test_keys(void)
{
    unlink(SCR_KEYFILE); unlink(SCR_CONF); memset(&SCR, 0, sizeof SCR); SCR.lfm_on = 1;
    scr_keys_apply(); CHECK(scr_has_key() && !scr_key_is_user && !strcmp(scr_key, LASTFM_API_KEY), "builtin key not used");
    snprintf(SCR.lfm_sk, sizeof SCR.lfm_sk, "S1"); snprintf(SCR.lfm_skkey, sizeof SCR.lfm_skkey, "%s", scr_key);
    CHECK(!scr_user_key_set("abc", "def"), "bad key accepted");
    CHECK(scr_user_key_set(" B25B959554ED76058AC220B7B2E0A026\n", "425b55975eed76058ac220b7b2e0a026"), "user key refused");
    CHECK(scr_key_is_user && !strcmp(scr_key, "b25b959554ed76058ac220b7b2e0a026"), "user key does not win: %s", scr_key);
    CHECK(!SCR.lfm_sk[0], "session kept across a key change");
    struct stat st; CHECK(!stat(SCR_KEYFILE, &st) && (st.st_mode & 0777) == 0600, "key file mode %o", st.st_mode & 0777);
    scr_use_bykey(1); CHECK(!scr_key_is_user && !strcmp(scr_key, LASTFM_API_KEY), "switch back to the ByOS key");
    scr_use_bykey(0); CHECK(scr_key_is_user, "switch to the user key");
    /* a file written by ByOS Desktop is picked up on the next refresh */
    FILE *f = fopen(SCR_KEYFILE, "w"); fprintf(f, "cccccccccccccccccccccccccccccccc\ndddddddddddddddddddddddddddddddd\n"); fclose(f);
    scr_keys_refresh(); CHECK(!strcmp(scr_key, "cccccccccccccccccccccccccccccccc") && !strcmp(scr_secret, "dddddddddddddddddddddddddddddddd"), "desktop file not read");
    scr_user_key_clear(); CHECK(!scr_key_is_user && !strcmp(scr_key, LASTFM_API_KEY) && access(SCR_KEYFILE, F_OK), "clear");
    memset(&SCR, 0, sizeof SCR);
}

/* ---- end to end */
static int logcount(const char *needle)
{
    FILE *f = fopen(getenv("SCR_FAKE_LOG"), "r"); if (!f) return 0;
    char l[8192]; int n = 0; while (fgets(l, sizeof l, f)) if (strstr(l, needle)) n++;
    fclose(f); return n;
}
static void ctrl(const char *s) { FILE *f = fopen(getenv("SCR_FAKE_CTRL"), "w"); if (f) { fputs(s, f); fclose(f); } }
static void work_until(int (*done)(void), int max)
{
    for (int i = 0; i < max && !done(); i++) { scr_auth_next = 0; scr_work_once(); }
}
static int lfm_ok(void) { return scr_auth == SA_OK || scr_auth == SA_ERR; }
static int lb_ok(void) { return scr_lb_check == SA_OK || scr_lb_check == SA_ERR; }
static void test_e2e(void)
{
    /* the ByOS key, as a device override file */
    FILE *k = fopen(SCR_KEYFILE, "w"); fprintf(k, "b25b959554ed76058ac220b7b2e0a026\n425b55975eed76058ac220b7b2e0a026\n"); fclose(k);
    unlink(SCR_CONF); memset(&SCR, 0, sizeof SCR); SCR.lfm_on = SCR.lb_on = 1;
    scr_init(); CHECK(scr_has_key(), "key file not read");
    reset_queue();
    /* Last.fm: token -> QR url -> two "not yet" -> session */
    ctrl("lfm_pending 2\n");
    scr_lfm_signin(); scr_work_once();
    CHECK(scr_auth == SA_WAIT && strstr(scr_auth_url, "api_key=b25b959554ed76058ac220b7b2e0a026&token=0123456789abcdef0123456789abcdef"), "auth url: state %d %s", scr_auth, scr_auth_url);
    scr_auth_seen = now_ms() + 1e9;
    work_until(lfm_ok, 6);
    CHECK(scr_auth == SA_OK && !strcmp(SCR.lfm_user, "byos_tester") && !strcmp(SCR.lfm_sk, "d580d57f32848f5dcf574d1ce18d78b2"), "lfm sign-in: %d %s", scr_auth, scr_auth_msg);
    CHECK(logcount("\"auth.getSession\"") == 3, "getSession polls: %d", logcount("\"auth.getSession\""));
    struct stat s; CHECK(!stat(SCR_CONF, &s) && (s.st_mode & 0777) == 0600, "conf mode %o", s.st_mode & 0777);
    /* the session survives a restart */
    memset(&SCR, 0, sizeof SCR); scr_conf_load(); CHECK(!strcmp(SCR.lfm_sk, "d580d57f32848f5dcf574d1ce18d78b2") && SCR.lfm_on, "conf reload");
    /* ListenBrainz: a wrong token, then the right one (pasted with spaces) */
    scr_lb_signin("not-a-token"); work_until(lb_ok, 3); CHECK(scr_lb_check == SA_ERR && !strcmp(scr_lb_msg, "SCR_ERR_TOKEN"), "lb bad token: %d %s", scr_lb_check, scr_lb_msg);
    scr_lb_signin(" 6d5f1d2e-1b6c-4c29-9f3a-0123456789ab \n"); work_until(lb_ok, 3);
    CHECK(scr_lb_check == SA_OK && !strcmp(SCR.lb_user, "byos_lb"), "lb sign-in: %d %s", scr_lb_check, scr_lb_msg);
    /* three plays (one Last.fm will ignore) + now playing */
    ctrl("lfm_ignore Ignored\n");
    track(21, "Björk", "Jóga", 300); tick(160);
    track(22, "Someone", "Ignored", 300); tick(160);
    track(23, "Sigur Rós", "Hoppípolla & \"Glósóli\"", 300); tick(160);
    CHECK(qcount('P', 'P') == 3 && scr_pend[0] == 3 && scr_pend[1] == 3, "3 pending (%d %d)", scr_pend[0], scr_pend[1]);
    scr_work_once();
    CHECK(qcount('S', 'S') == 2 && qcount('X', 'S') == 1, "after send: %d S/S, %d X/S", qcount('S', 'S'), qcount('X', 'S'));
    CHECK(scr_pend[0] == 0 && scr_pend[1] == 0, "pending after send %d %d", scr_pend[0], scr_pend[1]);
    CHECK(logcount("\"track.updateNowPlaying\"") >= 1 && logcount("playing_now") >= 1, "now playing not sent");
    CHECK(logcount("\"track.scrobble\"") == 1 && logcount("\"listen_type\": \"import\"") == 1, "one batch per service (lfm %d, lb import %d)", logcount("\"track.scrobble\""), logcount("\"listen_type\": \"import\""));
    CHECK(logcount("\"artist[2]\": \"Sigur Rós\"") == 1, "UTF-8 artist in the batch");
    CHECK(logcount("\"Hoppípolla & \\\"Glósóli\\\"\"") >= 2, "quotes/ampersand round trip");
    /* ListenBrainz down: kept, backoff; Last.fm still goes */
    ctrl("lb_down\n");
    track(24, "Bach", "Aria", 200); tick(120);
    scr_work_once(); CHECK(qcount('S', 'P') == 1 && scr_err_code[1] == SCE_SERVICE && scr_backoff_until[1] > now_ms(), "lb down: %d S/P, err %d", qcount('S', 'P'), scr_err_code[1]);
    ctrl(""); scr_work_once(); CHECK(qcount('S', 'P') == 1, "sent during backoff");
    scr_send_now(); scr_work_once(); CHECK(qcount('S', 'P') == 0 && scr_err_code[1] == SCE_NONE, "send now after lb back: %d", qcount('S', 'P'));
    /* invalid session: signed out, plays wait for a new sign-in */
    ctrl("lfm_badsession\n");
    track(25, "Bach", "Gigue", 200); tick(120);
    scr_work_once(); CHECK(!SCR.lfm_sk[0] && scr_err_code[0] == SCE_AUTH && qcount('P', 'S') == 1, "bad session: sk '%s' err %d P/S %d", SCR.lfm_sk, scr_err_code[0], qcount('P', 'S'));
    /* the recent list: newest first */
    struct scr_item r[8]; int n = scr_recent(r, 8);
    CHECK(n >= 5 && !strcmp(r[0].title, "Gigue") && r[0].st[0] == 'P', "recent[0] %s %c", n ? r[0].title : "", n ? r[0].st[0] : '?');
    ctrl("");
}
int main(int argc, char **argv)
{
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    mkdir(SCR_DIR, 0755);
    scr_keys_apply();                    /* the built-in test key: plays are queued for Last.fm too */
    test_md5(); printf("md5 / api_sig: %s\n", fails ? "FAIL" : "ok");
    int f0 = fails; test_rules(); printf("play rules: %s\n", fails > f0 ? "FAIL" : "ok");
    f0 = fails; test_queue(); printf("queue: %s\n", fails > f0 ? "FAIL" : "ok");
    f0 = fails; test_keys(); printf("keys (own / ByOS): %s\n", fails > f0 ? "FAIL" : "ok");
    if (getenv("SCR_FAKE_LOG")) { f0 = fails; test_e2e(); printf("end to end (hibynet + fake services): %s\n", fails > f0 ? "FAIL" : "ok"); }
    printf("%s: %d failures\n", fails ? "FAIL" : "OK", fails);
    return fails ? 1 : 0;
}
