/* lock.inc.c - the lock screen, everything except its look (lock_ui.inc.c paints it and reads the finger).
 *
 * The panel goes off and on by itself: the power button and the Auto-Lock are the player's. While the lock
 * screen is in use (LK.on; off by default) ByOS locks every time the panel goes off, wherever the user was,
 * and after unlocking everything is exactly as it was.
 *
 * Nothing else is ever seen when the panel comes back (hm_shared.h v11). The player turns the panel off with
 * FBIOBLANK and hibymod_disp.so sees that call: it counts it (blank_seq) and, with lk_arm set, drops a veil in
 * the same call: from then on every picture it gives to the panel is black. The shell finds the new blank_seq at
 * its next wait (read_pkt or the main loop, at most 250 ms later), takes the screen, paints the lock screen into
 * frames[0] and only then lifts the veil (lk_unveil, from present()). So a late shell costs a moment of black at
 * worst, never a frame of what was there. An older library has no veil: the shell then polls the backlight file
 * (0 = off; ByOS never writes 0 itself) and wins the race whenever the panel stays off for some 200 ms: the
 * player unblanks the panel 100 ms before it gives it light.
 *
 * It runs inside read_pkt, at whatever depth the user was (lk_tick), or in the main loop (lk_main):
 *   home            the launcher, painted again afterwards;
 *   a ByOS app      its loop is waiting for a touch in read_pkt and stays there: its picture (fr0) comes back pixel by
 *                   pixel. A finger that was down in it is lifted without a tap (lk_syn_pkt);
 *   a HiBy screen   captured ('C') while locked and given back ('R'); the finger that was HiBy's is lifted;
 *   a Store app     (.hpk: it owns the panel) stopped with SIGSTOP, as the Control Centre does, its page put back;
 *   start-up        the logo stays until the main loop starts and the lock screen comes over it.
 * While it runs the main loop does not: no edge gestures, no home or back, no touch forwarded, no HiBy dialog, no
 * "open Settings" card, no pending app. read_pkt still serves the wheel and its pill, the volume limit and the
 * power-off windows; play/pause/next are the player's; lk_service does the rest of the main loop's upkeep.
 *
 * It can never lock the owner out: a missing or broken lock.conf means "no lock screen"; wrong codes only bring
 * waits; an empty file ByOS/quitar-pin (or ByOS/reset-pin) put on the card with a computer removes the code; three
 * restarts of the shell in a row while locked, or a shell that does not get to run (ASSETS/starts), start without it.
 *
 * ---- the border with lock_ui.inc.c
 * It provides: lk_ui_run, lk_ui_pin, lk_ui_edit, lk_ui_preview (declared below).
 * It may use: LK (settings; lk_save() after a change), lk_under (what will be on screen afterwards), lk_fresh() (bring
 *   lk_under up to date, before the closing animation), lk_home_under() (the home screen in it: before returning 2),
 *   lk_needs_pin(), lk_pin_len(), lk_pin_check(), lk_wait_s(), lk_wait_text(), lk_offs, lk_screen_on(), lk_wall_load(),
 *   lk_cc() (the Control Centre over the lock screen).
 * Rules: lk_ui_run is called from inside read_pkt at any depth, over an app that is using its own pictures: only fr0,
 *   lk_under (read only) and buffers of its own from lazy_alloc (they are freed when it is unlocked), never img_*.
 *   It paints and presents once before anything else, whatever the panel does: that lifts the veil. The frames where
 *   lk_under is seen go with win_present() (window.inc.c): its status bar is already as it will be, present() would tint
 *   the one of a HiBy screen. While lk_needs_pin(), lk_under is not shown at all: a finger that lifts the lock screen
 *   slowly would let anyone read what was there. It waits with read_pkt(&p, ms) only. When lk_offs changes the panel
 *   went off again: read_pkt returned 0 at once, go back to the first page and present. Panel off or on, the clock is
 *   painted again when its minute changes. lk_needs_pin() can become 0 while the code pad is up (the reset file).
 *   lk_ui_pin and lk_ui_edit are opened from Settings and wait in read_pkt too: the panel can go off there and lk_ui_run
 *   run on top of them. Afterwards fr0 is as they left it, but buffers shared with lk_ui_run are not: when lk_runs has
 *   changed, everything is to be painted again.
 *   lk_ui_preview(d, 0, 0, W, H) is also the picture shown when the panel comes back in the middle of something long
 *   that does not get to read_pkt (lk_mutes): it takes no memory of its own then, if it can. */
#include <stddef.h>

#ifndef LK_DIR
#define LK_DIR ASSETS
#endif
#define LK_CONF LK_DIR "/lock.conf"
#define LK_RAW LK_DIR "/lock_wall.raw"          /* its own wallpaper, W x H */
#define LK_FAILS LK_DIR "/lock.fails"           /* wrong codes in a row and the end of the wait */
#ifndef LK_MARK
#define LK_MARK "/tmp/hibymod/lock_state"       /* tmpfs: gone after a real start */
#endif
#ifndef LK_SD
#define LK_SD "/usr/data/mnt/sd_0/ByOS"
#endif
#define LK_PIN_MIN 4
#define LK_PIN_MAX 8
#ifndef LK_NOW_S                                /* seconds that only go forward, panel off and suspended included */
static double lk_clock(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec + t.tv_nsec / 1e9; }
#define LK_NOW_S() lk_clock()
#endif

/* ------------------------------------------------------------------ settings */
struct lk_conf {
    int on, grace, np, cc;                      /* grace: seconds after the panel goes off before the code is asked */
    char wall[300];                             /* "-" the one of the home screen, "aurora" the default one, else the picture LK_RAW was made from */
    int font, clock_h, clock_y, align, color, glass, weight, date, wdg;      /* the look: lock_ui.inc.c */
    int code_n, code_it; uint8_t code_salt[16], code_hash[32];               /* code_n: its length, 0 = no code */
};
static struct lk_conf LK;
static const struct lk_key { const char *k; size_t off; int def, lo, hi; } LK_KEYS[] = {
#define LKK(f, def, lo, hi) { #f, offsetof(struct lk_conf, f), def, lo, hi }
    LKK(on, 0, 0, 1), LKK(grace, 0, 0, 3600), LKK(np, 1, 0, 1), LKK(cc, 1, 0, 1),
    LKK(font, 0, 0, 7), LKK(clock_h, 120, 60, 260), LKK(clock_y, 78, 0, HM_H - 60), LKK(align, 1, 0, 2), LKK(color, 0, 0, 15),
    LKK(glass, 1, 0, 1), LKK(weight, 50, 0, 100), LKK(date, 1, 0, 1), LKK(wdg, 0, 0, 0xffffff),
};
#define LK_NKEYS (sizeof LK_KEYS / sizeof *LK_KEYS)
static int *lk_field(struct lk_conf *c, unsigned i) { return (int *)(void *)((char *)c + LK_KEYS[i].off); }
static const int LK_GRACE[5] = { 0, 60, 300, 900, 3600 };
static int lk_grace_i(int s) { int i = 0; while (i < 4 && s >= LK_GRACE[i + 1]) i++; return i; }
static void lk_defaults(struct lk_conf *c)
{
    memset(c, 0, sizeof *c); strcpy(c->wall, "-");
    for (unsigned i = 0; i < LK_NKEYS; i++) *lk_field(c, i) = LK_KEYS[i].def;
}
/* 1 = the file was read whole (its last line, "end 1", is there). Unknown keys and lines that make no sense are
 * skipped, every number is kept within its limits */
static int lk_parse(const char *path, struct lk_conf *c)
{
    FILE *f = fopen(path, "r"); if (!f) return 0;
    char l[420]; int whole = 0, cut = 0;
    for (int n = 0; n < 200 && fgets(l, sizeof l, f); n++) {
        int rest = cut; cut = !strchr(l, '\n');
        if (rest) continue;                               /* the rest of a line that did not fit */
        char *k = l + strspn(l, " \t"), *v = k + strcspn(k, " \t\r\n");
        if (*v) *v++ = 0;
        v += strspn(v, " \t"); v[strcspn(v, "\r\n")] = 0;
        if (!strcmp(k, "end")) { whole = !strcmp(v, "1"); break; }
        if (!strcmp(k, "wall")) { if (*v) snprintf(c->wall, sizeof c->wall, "%s", v); continue; }
        if (!strcmp(k, "code")) {                         /* length, rounds, salt, hash */
            int len, it; char s[40], h[80]; uint8_t bs[16], bh[32];
            if (sscanf(v, "%d %d %39s %79s", &len, &it, s, h) != 4 || len < LK_PIN_MIN || len > LK_PIN_MAX || it < 1000 || it > 400000 ||
                strlen(s) != 32 || strlen(h) != 64 || ota_unhex(s, bs, 16) || ota_unhex(h, bh, 32)) continue;
            c->code_n = len; c->code_it = it; memcpy(c->code_salt, bs, 16); memcpy(c->code_hash, bh, 32);
            continue;
        }
        for (unsigned i = 0; i < LK_NKEYS; i++) if (!strcmp(k, LK_KEYS[i].k)) {
            char *e; long x = strtol(v, &e, 10); if (e == v) break;
            *lk_field(c, i) = x < LK_KEYS[i].lo ? LK_KEYS[i].lo : x > LK_KEYS[i].hi ? LK_KEYS[i].hi : (int)x;
        }
    }
    fclose(f);
    c->grace = LK_GRACE[lk_grace_i(c->grace)];
    return whole;
}
/* a missing, cut or broken file: no lock screen and no code (never stuck); only the look comes back from the .bak */
static void lk_load(void)
{
    struct lk_conf c; lk_defaults(&c);
    if (!lk_parse(LK_CONF, &c)) {
        if (!access(LK_CONF, F_OK)) lg("lock: lock.conf is damaged: no lock screen, no code");
        lk_defaults(&c); if (!lk_parse(LK_CONF ".bak", &c)) lk_defaults(&c);
        c.on = 0; c.code_n = 0;
    }
    LK = c;
}
static void lk_sync_dir(const char *file)
{
    char d[200]; snprintf(d, sizeof d, "%s", file); char *s = strrchr(d, '/'); if (!s) return;
    *s = 0; int f = open(d, O_RDONLY | O_CLOEXEC); if (f >= 0) { fsync(f); close(f); }
}
/* the end of writing "file".tmp: 1 = it is on the disk under its name; otherwise the one before stays (power cuts, full disk) */
static int lk_commit(FILE *f, const char *file, int bak)
{
    char t[200], b[200]; snprintf(t, sizeof t, "%s.tmp", file); snprintf(b, sizeof b, "%s.bak", file);
    fchmod(fileno(f), 0600);
    int bad = ferror(f) || fflush(f) || fsync(fileno(f));
    if (fclose(f) || bad) { unlink(t); return 0; }
    if (bak && !access(file, F_OK)) { unlink(b); if (link(file, b)) {} }
    if (rename(t, file)) { unlink(t); return 0; }
    lk_sync_dir(file); return 1;
}
static void lk_apply(void);
static int lk_save(void)                                  /* 1 = saved */
{
    FILE *f = fopen(LK_CONF ".tmp", "w"); int ok = 0;
    if (f) {
        fprintf(f, "# ByOS lock screen\n");
        for (unsigned i = 0; i < LK_NKEYS; i++) fprintf(f, "%s %d\n", LK_KEYS[i].k, *lk_field(&LK, i));
        fprintf(f, "wall %s\n", LK.wall[0] ? LK.wall : "-");
        if (LK.code_n) { char s[33], h[65]; ota_hex(LK.code_salt, 16, s); ota_hex(LK.code_hash, 32, h); fprintf(f, "code %d %d %s %s\n", LK.code_n, LK.code_it, s, h); }
        fprintf(f, "end 1\n");
        ok = lk_commit(f, LK_CONF, 1);
    }
    if (!ok) lg("lock: lock.conf could not be saved (%s); the one before stays", strerror(errno));
    lk_apply();
    return ok;
}

/* ------------------------------------------------------------------ the code: PBKDF2-HMAC-SHA256
 * Only the salted hash is kept. A code of 4 digits cannot be protected from somebody who has the file and a
 * computer; the rounds (LK_COST_MS of this player's CPU per try) and the waits are against trying on the player. */
#define LK_COST_MS 150
static void lk_be32(const uint32_t *h, uint8_t *o) { for (int i = 0; i < 8; i++) { o[4 * i] = (uint8_t)(h[i] >> 24); o[4 * i + 1] = (uint8_t)(h[i] >> 16); o[4 * i + 2] = (uint8_t)(h[i] >> 8); o[4 * i + 3] = (uint8_t)h[i]; } }
static void lk_pbkdf2(const char *pw, const uint8_t *salt, size_t sn, int it, uint8_t out[32])
{
    struct ota_sha256 in, ou, s; uint8_t ki[64], ko[64], u[64]; static const uint8_t one[4] = { 0, 0, 0, 1 };
    size_t n = strlen(pw); if (n > 64) n = 64;
    memset(ki, 0x36, 64); memset(ko, 0x5c, 64);
    for (size_t i = 0; i < n; i++) { ki[i] ^= (uint8_t)pw[i]; ko[i] ^= (uint8_t)pw[i]; }
    ota_sha256_init(&in); ota_sha256_update(&in, ki, 64);
    ota_sha256_init(&ou); ota_sha256_update(&ou, ko, 64);
    s = in; ota_sha256_update(&s, salt, sn); ota_sha256_update(&s, one, 4); ota_sha256_final(&s, u);
    s = ou; ota_sha256_update(&s, u, 32); ota_sha256_final(&s, u);
    memcpy(out, u, 32);
    /* from here every HMAC is over 32 bytes: one block each half, its padding already in place (96 bytes = 0x300 bits) */
    memset(u + 32, 0, 32); u[32] = 0x80; u[62] = 0x03;
    while (--it > 0) {
        memcpy(s.h, in.h, 32); ota_sha256_blk(&s, u); lk_be32(s.h, u);
        memcpy(s.h, ou.h, 32); ota_sha256_blk(&s, u); lk_be32(s.h, u);
        for (int i = 0; i < 32; i++) out[i] ^= u[i];
    }
    memset(ki, 0, 64); memset(ko, 0, 64); memset(u, 0, 64);
}
static int lk_rounds(void)                                /* measured when the code is set, on the CPU that will check it */
{
#ifdef LK_ROUNDS
    return LK_ROUNDS;
#else
    struct timespec a, b; uint8_t o[32]; static const uint8_t z[16];
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a); lk_pbkdf2("000000", z, 16, 2000, o); clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
    double ms = (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6, it = ms > .05 ? 2000 * LK_COST_MS / ms : 200000;
    lg("lock: 2000 rounds in %.1f ms", ms);
    return it < 5000 ? 5000 : it > 200000 ? 200000 : (int)it;
#endif
}
static void lk_random(uint8_t *o, int n)
{
    int f = open("/dev/urandom", O_RDONLY | O_CLOEXEC), r = f >= 0 ? (int)read(f, o, (size_t)n) : -1; if (f >= 0) close(f);
    if (r == n) return;
    struct { struct timespec a, b; pid_t p; const void *q; uint8_t o[32]; } m; memset(&m, 0, sizeof m);      /* no urandom: clocks, still a different salt every time */
    clock_gettime(CLOCK_REALTIME, &m.a); clock_gettime(CLOCK_MONOTONIC, &m.b); m.p = getpid(); m.q = &m; memcpy(m.o, LK.code_hash, 32);
    uint8_t h[32]; struct ota_sha256 s; ota_sha256_init(&s); ota_sha256_update(&s, &m, sizeof m); ota_sha256_final(&s, h);
    memcpy(o, h, (size_t)(n < 32 ? n : 32));
}

/* ------------------------------------------------------------------ wrong codes: only waits, never anything erased */
static struct { int n; double end; } lkf;                 /* wrong in a row; end of the wait (LK_NOW_S) */
static int lk_step(int n) { static const int s[5] = { 30, 60, 300, 900, 3600 }; return n < 5 ? 0 : s[n > 9 ? 4 : n - 5]; }
static int lk_wait_s(void)
{
    double l = lkf.end - LK_NOW_S(); int m = lk_step(lkf.n);
    return l <= 0 ? 0 : l >= m ? m : (int)l + ((int)l < l);              /* rounded up: 0 only when it is over */
}
static void lk_fails_save(void)
{
    if (!lkf.n) { if (!unlink(LK_FAILS)) lk_sync_dir(LK_FAILS); return; }
    FILE *f = fopen(LK_FAILS ".tmp", "w"); if (!f) return;
    fprintf(f, "fail %d\nuntil %lld\n", lkf.n, (long long)time(0) + lk_wait_s());
    lk_commit(f, LK_FAILS, 0);
}
static void lk_fails_clear(void) { int had = lkf.n; lkf.n = 0; lkf.end = 0; if (had) lk_fails_save(); }
/* kept across restarts by the clock on the wall, which the user (or an empty battery) can move: whatever it says,
 * what is left is at most the whole wait of that failure again */
static void lk_fails_load(void)
{
    int n = 0; long long until = 0, left; char l[80];
    FILE *f = fopen(LK_FAILS, "r"); lkf.n = 0; lkf.end = 0; if (!f) return;
    while (fgets(l, sizeof l, f)) if (sscanf(l, "fail %d", &n) != 1) sscanf(l, "until %lld", &until);
    fclose(f);
    if (n < 0 || n > 100000) n = 0;
    left = until - (long long)time(0); if (left > lk_step(n)) left = lk_step(n);
    lkf.n = n; lkf.end = left > 0 ? LK_NOW_S() + (double)left : 0;
}

/* ------------------------------------------------------------------ when the code is asked */
static int lk_given, lk_force;                            /* given since the panel went off; after a real start it is asked whatever the grace */
static double lk_off_t;                                   /* the panel went off (the first time since it was unlocked) */
static void lk_passed(void);                              /* the right code: the shell keeps that it is open */
static int lk_has_pin(void) { return LK.code_n > 0; }
static int lk_pin_len(void) { return LK.code_n; }
static int lk_needs_pin(void) { return LK.code_n && !lk_given && (lk_force || LK_NOW_S() - lk_off_t >= LK.grace); }
/* 1 right, 0 wrong. During a wait nothing is looked at, nor counted. A failure is on the disk before the answer:
 * switching the player off does not take it back */
static int lk_pin_check(const char *digits)
{
    if (!LK.code_n) return 1;
    if (lk_wait_s() > 0 || (int)strlen(digits) != LK.code_n) return 0;
    uint8_t h[32]; int d = 0; lk_pbkdf2(digits, LK.code_salt, 16, LK.code_it, h);
    for (int i = 0; i < 32; i++) d |= h[i] ^ LK.code_hash[i];
    if (!d) { lk_fails_clear(); lk_given = 1; lk_passed(); return 1; }
    lkf.n++; lkf.end = lk_step(lkf.n) ? LK_NOW_S() + lk_step(lkf.n) : 0; lk_fails_save();
    lg("lock: wrong code (%d in a row, wait %d s)", lkf.n, lk_wait_s());
    return 0;
}
static int lk_set_code(const char *digits)                /* 0 = no code any more. 1 = saved */
{
    struct lk_conf old = LK;
    if (digits) { LK.code_n = (int)strlen(digits); LK.code_it = lk_rounds(); lk_random(LK.code_salt, 16); lk_pbkdf2(digits, LK.code_salt, 16, LK.code_it, LK.code_hash); }
    else { LK.code_n = 0; memset(LK.code_salt, 0, 16); memset(LK.code_hash, 0, 32); }
    if (!lk_save()) { LK = old; lk_apply(); return 0; }
    unlink(LK_CONF ".bak");                               /* it had the code before */
    lk_fails_clear(); lk_given = 1;
    lg("lock: code %s", digits ? "set" : "removed");
    return 1;
}
/* the forgotten code: a file put on the card with a computer. Looked for also while there is no code, so that one left
 * behind never takes away a later code. A card that cannot be written counts once: 1 = the code is gone */
static int lk_reset_scan(void)
{
    static const char *const nm[2] = { "quitar-pin", "reset-pin" }, *const ext[3] = { "", ".txt", ".TXT" };     /* (Windows adds .txt without telling) */
    static struct { dev_t d; ino_t i; time_t m; } seen; int got = 0, old = 0;     /* the one that could not be deleted: it has counted already */
    for (int i = 0; i < 6; i++) {
        char p[200]; snprintf(p, sizeof p, LK_SD "/%s%s", nm[i / 3], ext[i % 3]); struct stat s;
        if (stat(p, &s) || !S_ISREG(s.st_mode)) continue;
        if (seen.i && seen.i == s.st_ino && seen.d == s.st_dev && seen.m == s.st_mtime) { old = 1; continue; }
        if (LK.code_n && !lk_set_code(0)) return got;     /* not on the disk: the file stays, to try again */
        lk_fails_clear(); got = 1;
        if (unlink(p)) { seen.d = s.st_dev; seen.i = s.st_ino; seen.m = s.st_mtime; lg("lock: %s cannot be deleted (%s): it counts once", p, strerror(errno)); }
        else lg("lock: %s found on the card: code removed, file deleted", p);
    }
    if (!got && !old) seen.i = 0;
    return got;
}

/* ------------------------------------------------------------------ the mark: what a shell that starts again finds
 * "open SEQ" (blank_seq then), "locked N T OFF FORCE PID" (N restarts in a row while locked, T the last one, the Store
 * app stopped underneath) or "off" (three in a row: no lock screen until a real start). Not there = a real start. */
enum { LM_NONE, LM_OPEN, LM_LOCKED, LM_OFF };
struct lk_mark { int st, n, force, pid; unsigned seq; double t, off; };
static struct lk_mark lkm;
static void lk_mark_put(int state)
{
    FILE *f = fopen(LK_MARK ".tmp", "w"); lkm.st = state;
    if (!f) { mkdir("/tmp/hibymod", 0755); if (!(f = fopen(LK_MARK ".tmp", "w"))) return; }
    if (state == LM_LOCKED) fprintf(f, "locked %d %.0f %.0f %d %d\n", lkm.n, lkm.t, lkm.off, lkm.force, lkm.pid);
    else if (state == LM_OPEN) fprintf(f, "open %u\n", lkm.seq);
    else fprintf(f, "off\n");
    if (fclose(f) || rename(LK_MARK ".tmp", LK_MARK)) unlink(LK_MARK ".tmp");
}
static void lk_mark_get(struct lk_mark *m)
{
    char l[120] = ""; memset(m, 0, sizeof *m);
    FILE *f = fopen(LK_MARK, "r"); if (!f) return;
    if (!fgets(l, sizeof l, f)) l[0] = 0;
    fclose(f);
    if (sscanf(l, "locked %d %lf %lf %d %d", &m->n, &m->t, &m->off, &m->force, &m->pid) == 5) m->st = LM_LOCKED;
    else if (sscanf(l, "open %u", &m->seq) == 1) m->st = LM_OPEN;
    else if (!strncmp(l, "off", 3)) m->st = LM_OFF;
    else { memset(m, 0, sizeof *m); m->st = LM_OPEN; }    /* garbage: not locked, and not a real start */
}
/* a shell starts and the one before was locked at m: 0 = the third time in a row, enough */
static int lk_mark_again(struct lk_mark *m, double now, int asked)
{
    if (!asked) m->n = !m->n || now - m->t < 120 ? m->n + 1 : 1;      /* a restart the shell asked for itself (memory) is not a crash */
    m->t = now;
    return m->n < 3;
}

#ifndef LK_CORE_ONLY                                      /* the tests of the above stop here (tests/lock_test.c) */
/* ------------------------------------------------------------------ provided by lock_ui.inc.c */
enum { LKW_OFF, LKW_START, LKW_BACK, LKW_AGAIN };         /* why: the panel went off; the player has just started; the shell started again; the panel went off while it was opening */
static int lk_ui_run(int why);                                                                      /* 1 unlocked, 2 unlocked and to the home screen */
static int lk_ui_pin(uint16_t *bg, const char *title, const char *sub, int ndig, char *out);        /* the code pad over bg: 1 = out has ndig digits, 0 cancelled */
static void lk_ui_edit(void);                                                                       /* Personalise */
static void lk_ui_preview(uint16_t *dst, int x, int y, int w, int h);                               /* the lock screen, reduced to w x h */

/* ------------------------------------------------------------------ the panel */
static int lk_ready, lk_dis, lk_pend, lk_why, lk_offs, lk_runs, lk_drop, lk_seen, lk_cover_on, lk_cc_on, lk_cc_shut, lk_go_home;     /* lk_offs: times the panel went off while locked; lk_runs: times it has been unlocked */
static double lk_off_ms = -1e9, lk_t0, lk_pend_ms, lk_mute_ms, lk_cc_ms;
static uint32_t lk_seq;                                   /* the blank_seq already seen */
static int lk_cap(void) { return st && (st->caps & HM_CAP_BLANK); }
static int lk_lit(void) { return sysfs_get(BL_PATH, 1) > 0; }
/* never "off" with the panel lit: the backlight has the last word */
static int lk_screen_on(void)
{
    static double at = -1e9; static int last = 1; double t = now_ms();
    if (lk_cap() && !st->blank_on) return 1;
    if (t - at >= 40) { at = t; last = lk_lit(); }
    return last;
}
static int lk_poll(void)                                  /* 1 = it has gone off since the last call */
{
    if (lk_cap()) { uint32_t q = st->blank_seq; if (q == lk_seq) return 0; lk_seq = q; return 1; }
    static double next; static int was = -1; double t = now_ms(); if (t < next) return 0;      /* an older library: the backlight */
    next = t + 50;
    int on = lk_lit(), off = was == 1 && !on; was = on; return off;
}
/* present(): fr0 has just gone to frames[0]. With the lock screen in it the veil goes; "P" follows */
static void lk_unveil(void)
{
    if (!lk_drop || !lk_on || lk_cc_on) return;
    lk_drop = 0; __sync_synchronize(); st->lk_veil = 0;
}
/* LK.on changed (Settings), or the start: whether the library drops the veil by itself */
static void lk_apply(void)
{
    if (!st) return;
    int use = LK.on && !lk_dis;
    if (use && !st->lk_arm) { lk_poll(); lk_seq = st->blank_seq; st->lk_arm = 1; }
    if (!use) { st->lk_arm = 0; if (!lk_on) st->lk_veil = 0; }
    if (!lk_on) { if (!LK.on) unlink(LK_MARK); else if (!lk_dis && lkm.st != LM_OPEN) { lkm.seq = st->blank_seq; lk_mark_put(LM_OPEN); } }
}
static void lk_passed(void)                               /* the right code while locked: a shell that dies during the animation starts open */
{
    if (lk_on) { lkm.seq = st->blank_seq; lk_mark_put(LM_OPEN); }
}

/* ------------------------------------------------------------------ pictures */
/* the lock screen's wallpaper (as the home screen has it: with its own "darken") */
static void lk_wall_load(uint16_t *d)
{
    if (strcmp(LK.wall, "-")) {
        int def = !strcmp(LK.wall, "aurora"), f = open(def ? ASSETS "/wall.raw" : LK_RAW, O_RDONLY | O_CLOEXEC); ssize_t n = 0;
        if (f >= 0) { n = read(f, d, HM_FRAME_BYTES); close(f); }
        if (n == HM_FRAME_BYTES) { if (def) for (int y = 0; y < HM_SB_H; y++) memcpy(d + y * W, d + (2 * HM_SB_H - 1 - y) * W, W * 2); return; }   /* (load_wall: its rows under the bar are a copy) */
    }
    memcpy(d, wall, HM_FRAME_BYTES);
}
/* where the user was, and lk_under: what will be on screen when the lock screen goes */
enum { LC_HOME, LC_APP, LC_HIBY, LC_EXT };
#define LK_BY0 (BAR_Y - 2)                                /* rows the home bar is drawn over (homebar_layer) */
static int lk_ctx, lk_nested, lk_home; static double lk_fresh_ms; static uint32_t lk_fresh_cap; static int lk_fresh_min, lk_fresh_lent;
static uint16_t *lk_under;
static uint16_t *lk_own, *lk_raw;                         /* the picture of the app or of HiBy's page; its rows as the app has them, without the bars */
static uint16_t *lk_below;                                /* a HiBy screen with one of its dialogs open: the screen without it, as its sheet had it (lk_cards_off) */
static void lk_render_home(int icons)                     /* icons: its page of icons, as launcher_resume() leaves it; 0: as the user had it */
{
    float s = V.scroll; int e = V.edit, pa = V.pressed_app, da = V.drag_app, la = V.lift_app, hd = V.hidden_app;
    if (icons) { V.scroll = cur_page * W; V.edit = 0; V.pressed_app = V.drag_app = V.lift_app = V.hidden_app = -1; }
    render_launcher(img_cache_home, now_ms()); have_cache_home = 1; lk_under = img_cache_home;
    V.scroll = s; V.edit = e; V.pressed_app = pa; V.drag_app = da; V.lift_app = la; V.hidden_app = hd;
}
static void lk_home_under(void) { lk_home = 1; lk_render_home(1); }
static void lk_fresh(void)
{
    lk_fresh_ms = now_ms(); lk_fresh_min = (int)(time(0) / 60); lk_fresh_cap = st->cap_frames; lk_fresh_lent = usb_lent();
    if (lk_home || (lk_ctx == LC_HOME && !usb_lent())) { lk_render_home(lk_home); return; }
    if (lk_ctx == LC_APP && lk_raw) {                     /* its status bar goes on (clock, battery) as in sbl_tick */
        sbl_sample();
        memcpy(lk_own, lk_raw, HM_SB_H * W * 2);
        if (sbl_rebind(lk_own)) memcpy(lk_raw, lk_own, HM_SB_H * W * 2);
        statusbar_tint(lk_own);
    } else if (lk_ctx == LC_HIBY || lk_ctx == LC_HOME) {
        if (launcher_enabled && is_home(fr1) && !usb_lent()) { lk_render_home(1); return; }
        for (int k = 0; lk_own && k < HD_N; k++) if (hd_sig(k, fr1)) return;       /* one of its dialogs: what was below it */
        if (lk_own) { fr1_copy(lk_own, 0, H); lk_under = lk_own; } else lk_under = fr1;
    }
}
static void lk_make_under(void)
{
    lk_own = lk_raw = 0; lk_home = 0; lk_under = fr1;
    if (lk_ctx == LC_HIBY && lk_below) { lk_under = lk_own = lk_below; lk_below = 0; } else { free(lk_below); lk_below = 0; }
    if (lk_ctx != LC_HOME && !lk_own) lk_own = malloc(HM_FRAME_BYTES);
    if (lk_ctx == LC_APP && lk_own && !(lk_raw = malloc((size_t)(HM_SB_H + H - LK_BY0) * W * 2))) { free(lk_own); lk_own = 0; }
    if ((lk_ctx == LC_APP || lk_ctx == LC_EXT) && !lk_own) { lg("lock: no memory for the app's picture: home after unlocking"); lk_go_home = 1; lk_home_under(); return; }
    if (lk_ctx == LC_APP) {
        memcpy(lk_own, fr0, HM_FRAME_BYTES); memcpy(lk_raw, fr0, HM_SB_H * W * 2); memcpy(lk_raw + HM_SB_H * W, fr0 + LK_BY0 * W, (size_t)(H - LK_BY0) * W * 2);
        statusbar_tint(lk_own); int a = 0, b = 0; homebar_layer(lk_own, fr0, &a, &b);
        lk_under = lk_own;
    } else if (lk_ctx == LC_EXT) { if (present_direct) memcpy(lk_own, fr0, HM_FRAME_BYTES); else fb_get(lk_own); lk_under = lk_own; }
    lk_fresh();
}

/* ------------------------------------------------------------------ upkeep while locked
 * What the main loop does by itself and nobody does while it waits for the lock screen (read_pkt's idle turns). */
static void lk_reset_tick(void)
{
    static double next, last; static int was; double t = now_ms(); if (t < next) return;
    next = t + 2000;
    int m = sd_mounted(), look = m && (!was || lk_on || t - last > 30000); was = m;
    if (look) { last = t; lk_reset_scan(); }
}
static int lk_memory(double t) { return !lk_nested && !lk_cc_on && !cur_down && lk_drop == 0 && !lk_screen_on() && t - lk_off_ms > 20000; }
static void lk_service(void)
{
    static double n1, n2; double t = now_ms();
    sp_open_req = 0;                                      /* a card that was tapped opens nothing */
    pw_tick(); starts_tick(); boot_gate_tick(); if (!lk_nested) lconf_service();
    if (lk_drop && t - lk_off_ms > (lk_cc_on ? 1500 : 500)) {                   /* the lock screen has not painted since the panel went off: what it had */
        if (lk_cc_on) { lk_drop = 0; st->lk_veil = 0; }                         /* (the Control Centre is still up: it asks something) */
        present();
    }
    if (!lk_seen && t - lk_t0 > 5000) { lk_seen = 1; if (starts_pending) { starts_pending = 0; starts_write(0); } }     /* a lock screen that runs is a good start */
    if (present_direct && toast_state() == 2) present();                        /* over a Store app toast_tick does not move it */
    if (t < n1) return;
    n1 = t + 500;
    if (lk_screen_on()) music_on = music_session();
    if (!lk_cc_on && ((lk_fresh_ms < lk_off_ms && lk_screen_on() && t - lk_off_ms > 400) || lk_fresh_min != (int)(time(0) / 60) || lk_fresh_lent != usb_lent() || (lk_ctx == LC_HIBY && lk_fresh_cap != st->cap_frames))) lk_fresh();
    if (t < n2) return;
    n2 = t + 2000;
    lk_reset_tick(); park_tick(); wifi_tcpack_off(); zr_tick(0);
    if (!sd_mounted()) sd_return_tick();                  /* only so that it knows, when unlocked, that the card was away */
    if (usb_lent()) return;                               /* the card is on the computer: like the main loop, nothing that may want it (guard_tick updates the library) */
    guard_tick(); podcast_bg_tick();
    if (lk_memory(t)) mem_guard();                        /* long hours with the panel off: also the restart that gives memory back (it comes back locked: the mark) */
}

/* ------------------------------------------------------------------ the Control Centre over the lock screen
 * fr0 is the lock screen as it is on the panel and the finger is still down at (sx, sy), at the top. 0: closed (or it
 * cannot be opened now): paint the lock screen again. 1: something in it opens an app or a page of Settings: ask for the
 * code if lk_needs_pin(), then lk_home_under(), the closing animation, and return 2: it opens over the home screen. */
#define LK_CC_KB 5000
static struct { int kind, start; char id[24]; } lk_want;
static int lk_hb0;                                        /* a Control Centre or a gesture was in the middle underneath: there is only one of them */
static int lk_cc(int sx, int sy)
{
    (void)sx; lk_want.kind = 0;
    if (!LK.cc || lk_hb0 || lk_cc_on || !cur_down) return 0;
    uint16_t *im[4] = { img_under, img_base, img_sheet, img_app }, *sv[4] = { 0 }, *keep; int room = mem_room_kb(0);
    if ((room >= 0 && room < LK_CC_KB) || !(keep = malloc(HM_FRAME_BYTES))) { lg("lock: no memory for the Control Centre (%d KB)", room); return 0; }
    int ok = 1, hu = have_under;
    for (int i = 0; lk_nested && i < 4; i++) if (!(sv[i] = malloc(HM_FRAME_BYTES))) ok = 0; else memcpy(sv[i], im[i], HM_FRAME_BYTES);     /* the app underneath may be using them */
    if (ok) {
        int a = cc_in_app, r = cc_player_right, pk = pend_kind, ps = pend_start; uint16_t *af = cc_app_frame; char pi[24]; memcpy(pi, pend_id, sizeof pi);
        memcpy(keep, fr0, HM_FRAME_BYTES); pend_kind = 0;
        cc_in_app = 1; cc_app_frame = keep; cc_player_right = 0; lk_cc_on = 1; lk_cc_shut = 0;
        ps_start(); ps_refresh();
        if (cc_prepare()) cc_session(img_under, img_base, img_sheet, sy);
        cc_in_app = a; cc_app_frame = af; cc_player_right = r; lk_cc_on = 0;
        if (fake_home_req) { fake_home_req = 0; fk_step = 0; cur_down = 0; }
        if (pend_kind) { lk_want.kind = pend_kind; lk_want.start = pend_start; memcpy(lk_want.id, pend_id, sizeof lk_want.id); lg("lock: the Control Centre asks for %s", pend_kind == 1 ? pend_id : "Settings"); }
        pend_kind = pk; pend_start = ps; memcpy(pend_id, pi, sizeof pi);
        edit_bg_ok = 0;
    }
    for (int i = 0; i < 4; i++) if (sv[i]) { if (ok) memcpy(im[i], sv[i], HM_FRAME_BYTES); free(sv[i]); }
    if (lk_nested) have_under = hu;
    free(keep);
    return lk_want.kind != 0;
}

/* ------------------------------------------------------------------ the finger that was down when the panel went off
 * The app's loop is in the middle of a touch and its lift was lost (or taken by the lock screen). It has to end as if the
 * finger had never pressed anything. The loops look at touch_cut (motion.inc.c) before they take it for something, and what
 * they get is no tap nor long press for one that does not look, either. One by one:
 *  - a move away (sideways at the top and at the bottom: up and down are gestures there) and back to its place. A finger that
 *    was already dragging something stays where it was, but if what it had was a whole page (GRABBED), or it was on its way up
 *    from the bar, it goes back to where it came down; on a question (alert.inc.c) it goes off all the buttons;
 *  - nothing, for a moment: waits that end at once. The loops that give a lift up for lost after a few of them (ls_touch,
 *    bt_touch, the sliders) end there, with nothing pressed and nothing thrown;
 *  - the lift.
 * After each point a read that does not wait finds nothing: most loops look only at the last one of all that have come, and
 * they have to see them all. Nothing of it goes to the panel (lk_mutes); then the picture, whole (lk_syn_end).
 * lk_syn: packets left, the lift included. lk_tick closes the Control Centre with a tap made the same way. */
static struct { int x[2], y[2], gap, quiet, cut; double t; } lk_sy;      /* [0]: the last point, [1]: the one before; cut: touch_cut */
static int lk_syn_show; static double lk_syn_ms;
static void lk_syn_tap(int x, int y) { memset(&lk_sy, 0, sizeof lk_sy); lk_sy.x[0] = x; lk_sy.y[0] = y; lk_syn = 2; }
static void lk_syn_cancel(int x, int y, int dx, int dy, int moved, int grab, int ext)      /* (dx, dy): where it had come down; ext: it is for a Store app, that knows nothing of this: it does not come back */
{
    const int s = y < H / 2 ? 1 : -1;
    lk_syn_tap(x, y); lk_sy.x[1] = x; lk_sy.y[1] = y; lk_sy.quiet = 5; lk_sy.cut = 1; lk_syn_ms = now_ms();
    if (grab || (dy >= YB(456) && (moved || al_deep > 0))) { lk_sy.cut = 2; lk_sy.x[0] = al_deep > 0 ? 0 : dx; lk_sy.y[0] = dy; }      /* it was going up from the bar, with the page or the question: back to it, and nothing is left */
    else if (al_deep > 0) lk_sy.y[0] = 4;
    else if (!moved) { lk_syn = 3; if (y < G_TOP || y >= YB(440)) lk_sy.x[1] += x < W / 2 ? 30 : -30; else lk_sy.y[1] += 18 * s; if (ext) { lk_sy.x[0] = lk_sy.x[1]; lk_sy.y[0] = lk_sy.y[1]; } }
}
static int lk_syn_pkt(struct pkt *p, int timeout_ms)
{
    int n = 0; const double since = now_ms() - lk_sy.t; st->shell_beat++;
    if (lk_sy.gap) { lk_sy.gap = 0; if (!timeout_ms) return 0; }
    if (lk_syn == 1 && lk_sy.quiet > 0 && since < 150) { if (timeout_ms < 200) msleep(timeout_ms > 10 ? 10 : 2); else { lk_sy.quiet--; if (since < 70) msleep((int)(71 - since)); } return 0; }
    const int k = lk_syn--, i = k > 2; cur_down = k > 1; cur_x = lk_sy.x[i]; cur_y = lk_sy.y[i]; lk_sy.gap = cur_down;
    if (!lk_on) { touch_cut = lk_sy.cut; if (!cur_down) lk_syn_show = 1; }
    if (cur_down) msleep(i ? 1 : 20); else if (since < 100) msleep((int)(100 - since));      /* (fl_lift: a finger that has been still for 60 ms throws nothing) */
    lk_sy.t = now_ms();
    if (cur_down) { n += mkev(&p->ev[n], EV_ABS, ABS_MT_POSITION_X, TS_OUT(cur_x)); n += mkev(&p->ev[n], EV_ABS, ABS_MT_POSITION_Y, TS_OUT(cur_y)); }
    else n += mkev(&p->ev[n], EV_KEY, BTN_TOUCH, 0);
    n += mkev(&p->ev[n], EV_SYN, SYN_MT_REPORT, 0); n += mkev(&p->ev[n], EV_SYN, SYN_REPORT, 0);
    p->n = n; p->x = cur_x; p->y = cur_y; p->down = cur_down; last_pkt_ms = now_ms();
    return 1;
}
static void lk_syn_end(void)                              /* the app has seen the lift: what it believes is on the panel */
{
    lk_syn_show = 0; if (lk_on || !st->capture || st->held || present_direct || sp_on) return;
    int a = dirty_y0, b = dirty_y1; dirty_y0 = dirty_y1 = 0; present(); dirty_y0 = a; dirty_y1 = b;
}

/* ------------------------------------------------------------------ locking and unlocking */
static int lk_wait_present(void) { uint32_t p = st->presents; double t = now_ms(); cmd('P'); while (st->presents == p && now_ms() - t < 80) msleep(1); return 1; }
/* a HiBy screen: take the panel. 0 = not yet (the player has not drawn: at the very start) */
static int lk_capture(void)
{
    if (!st->capture) {
        if (!st->comp_on && !st->frames) return 0;        /* (an older library: 'C' before the player has its framebuffer) */
        if (ov_cur) cap_pend = ov_cur;
        st->ov_on = 0; ov_cur = 0; cmd('C');
        double t = now_ms(); while (!st->capture && now_ms() - t < 200) msleep(2);
        if (!st->capture) return 0;
        cap_ov = cap_pend; cap_pend = 0;
    }
    if (st->lk_veil) lk_wait_present();                   /* black: from here on what the library shows is the shell's, also when it lights the panel by itself */
    return 1;
}
static void lk_release(void)
{
    cap_ov_restore(); cmd('R');
    double t = now_ms(); while ((st->capture || st->held) && now_ms() - t < 200) msleep(2);
    update_overlay();
}
/* one of ByOS's notices or the pill is up: they go. The HiBy dialog whose sheet was (or was about to be) up, or -1 */
static int lk_lib_back;
static int lk_cards_off(void)
{
    int k = hd_cand; lk_lib_back = 0;
    if (sp_on) {
        if (sp_kind == 4) { k = hd_k; if (sp_cap) { lk_below = sp_base; sp_base = 0; } }
        else if (sp_kind == 1) lk_lib_back = st->lib_scan != 0;                    /* the library is still being updated: its card comes back afterwards */
        sp_user = 1; sp_end(); sp_cap = sp_drag = sp_held = 0; sp_press = -1;
    }
    if (tst.on) { tst.until = 0; tst.s.x = tst.s.to = tst.s.v = 0; }        /* a short message of what was there: over (the next present() ends it) */
    hd_cand = -1; hud_active = hud_cap = 0;
    return k;
}
static void lk_mark_locked(void) { lkm.off = lk_off_t; lkm.force = lk_force; lkm.pid = lk_ctx == LC_EXT ? ext_app_pid : 0; lk_mark_put(LM_LOCKED); }

/* ---- going home from inside an app: it is closed with its own home gesture, as the Control Centre does (fake_pkt), and
 * nothing of it is shown (lk_mutes): the lock screen has already opened over the home screen. If the app stays (it asks
 * something) its screen is shown after 3 s. */
static double lk_home_ms;
static void lk_home_go(void) { lk_home_ms = now_ms(); fake_home_req = 1; fk_step = 0; }
static void lk_shut(void) { lk_mute_ms = now_ms(); lk_home_go(); }      /* the same for home_over (nowui.inc.c): the home is on the screen already */
static void lk_stays(void) { if (home_left) lg("home: the app below stays: its page again"); lk_mute_ms = 0; home_left = 0; hb_after = 0; }

/* locks, stays until it is unlocked and puts everything back. nested: called from read_pkt */
static int lk_run(int nested)
{
    const int froze = !launcher_on && (hd_held || st->dlg_holds != hd_holds_seen), direct = present_direct, finger = cur_down, fx = cur_x, fy = cur_y, dx = down_x, dy = down_y, moved = abs(fx - dx) > 10 || abs(fy - dy) > 10, grab = grab_on; int r;
    double t0 = now_ms(); static double tried;
    int ctx = direct || ext_app_pid > 0 ? LC_EXT : nested && st->capture && !hud_cap && !(sp_on && sp_cap) && !froze ? LC_APP : !nested && launcher_on ? LC_HOME : LC_HIBY;
    if (ctx == LC_HIBY) {
        if (t0 - tried < 60) return 0;
        tried = t0;
        if (!lk_capture()) {
            if (t0 - lk_pend_ms > 8000) { lk_pend = 0; st->lk_veil = 0; cmd('O'); lg("lock: the screen could not be taken: not locked"); }
            return 0;
        }
    }
    lk_ctx = ctx; lk_nested = nested; lk_pend = 0; lk_cover_on = 0; lk_go_home = 0; lk_want.kind = 0; lk_t0 = t0;
    /* a finger that was HiBy's is lifted there, and that is its end: a made-up one would be another press for HiBy */
    const int syn = finger && !hiby_down && nested;
    if (finger && hiby_down) inj_up();
    cur_down = 0;
    const int dlg = lk_cards_off();
    if (froze && ctx == LC_HIBY && !lk_below && (lk_below = malloc(HM_FRAME_BYTES))) memcpy(lk_below, fr0_shm, HM_FRAME_BYTES);      /* (dlg_holds: what was on the panel when the library froze it) */
    struct fb_var_screeninfo fv; const int fok = ctx == LC_EXT && !ioctl(fb_fd, FBIOGET_VSCREENINFO, &fv); const uint32_t yo = fok ? fv.yoffset : 0;
    if (ctx == LC_EXT && !direct) { kill(ext_app_pid, SIGSTOP); msleep(30); }
    if (ctx == LC_HOME) lazy_release();                   /* what the home screen does not need goes back first */
    lk_make_under();
    struct pgv_kept strips = { 0 }; if (nested) pgv_keep(&strips);
    if (ctx == LC_EXT) present_direct = 1;
    const int s_modal = hiby_modal, s_hd = hd_off, s_sy = SY.modal, d0 = dirty_y0, d1 = dirty_y1, s_fake = fake_home_req, s_fk = fk_step; const double s_hb = hb_k;
    lk_hb0 = hb_block; hb_block++; hb_k = 0; hiby_modal = 0; hd_off = 1; SY.modal = 1; dirty_y0 = dirty_y1 = 0; fake_home_req = 0;
    lk_on = 1; lk_drop = 1; lk_given = 0;
    if (lk_why != LKW_BACK) { lkm.n = 0; lkm.t = LK_NOW_S(); }
    lk_mark_locked();
    lg("lock: locked (%s%s, %s), picture kept in %.0f ms", ctx == LC_HOME ? "home" : ctx == LC_APP ? "app" : ctx == LC_EXT ? "Store app" : "HiBy screen", nested ? ", inside" : "",
       lk_why == LKW_START ? "start" : lk_why == LKW_BACK ? "the shell started again" : "the panel went off", now_ms() - t0);
    for (int why = lk_why;; why = LKW_AGAIN) {
        r = lk_ui_run(why);
        if (lk_drop) present();                           /* (it never painted: at least the veil goes) */
        drain_until_up();
        if (lk_poll()) { lk_offs++; lk_off_ms = now_ms(); }
        int off = !lk_screen_on() || now_ms() - lk_off_ms < 400;
        if (off) { lk_drop = 1; lk_given = 0; lk_off_t = LK_NOW_S(); lk_force = 0; lk_mark_locked(); lg("lock: the panel went off while it was opening: locked again"); }
        /* the code has to be given: it is not up to the look (a grace that ends during the closing animation is not asked for) */
        else if (LK.code_n && !lk_given && (lk_force || LK_NOW_S() - lk_off_t >= LK.grace + (LK.grace ? 3 : 0))) lg("lock: opened without the code: again");
        else break;
        msleep(30); st->shell_beat++; if (st->lk_arm && lk_cap()) st->lk_veil = 1;
        lk_drop = 1; lk_home = lk_go_home; lk_want.kind = 0; lk_fresh();
    }
    /* ---- open: everything as it was */
    if (lk_go_home) r = 2;
    lkm.seq = st->blank_seq; lk_mark_put(LM_OPEN);
    lk_given = 1; lk_force = 0; lk_off_t = 0;
    lazy_unpin();
    hb_block--; hb_k = s_hb; hb_lt = now_ms(); hiby_modal = s_modal; SY.modal = s_sy; dirty_y0 = dirty_y1 = 0; fake_home_req = s_fake; fk_step = s_fk;
    st->lk_veil = 0; lk_drop = 0; lk_on = 0; sp_open_req = 0; sp_last_check = now_ms();
    hd_off = s_hd; hd_poll(); hd_held = 0;                /* the dialogs HiBy opened meanwhile */
    if (dlg >= 0 && hd_cand < 0) { hd_cand = dlg; hd_cand_t = now_ms(); }
    if (lk_lib_back && st->lib_scan) { lp_seq_dismissed = 0xffffffffu; lib_popup_again(); }
    if (r == 2 && lk_want.kind) { pend_kind = lk_want.kind; pend_start = lk_want.start; memcpy(pend_id, lk_want.id, sizeof pend_id); }
    lk_want.kind = 0;
    if (ctx == LC_HOME) {
        if (usb_lent_tick()) lg("lock: the card was lent to the computer meanwhile: HiBy's page");
        else {
            if (r == 2) { widgets_on = 0; hi_reset(); V.scroll = cur_page * W; V.edit = 0; V.pressed_app = V.drag_app = V.lift_app = V.hidden_app = -1; }
            launcher_present();
        }
    } else if (ctx == LC_APP) {
        if (lk_own) { memcpy(fr0, lk_own, HM_FRAME_BYTES); memcpy(fr0, lk_raw, HM_SB_H * W * 2); memcpy(fr0 + LK_BY0 * W, lk_raw + HM_SB_H * W, (size_t)(H - LK_BY0) * W * 2); }
        if (r == 2) { lk_mute_ms = now_ms(); lk_home_go(); } else present();
        dirty_y0 = d0; dirty_y1 = d1;
    } else if (ctx == LC_EXT) {
        if (fok && !ioctl(fb_fd, FBIOGET_VSCREENINFO, &fv) && fv.yoffset != yo) { fv.yoffset = yo; ioctl(fb_fd, FBIOPAN_DISPLAY, &fv); }
        if (lk_own) { memcpy(fr0, lk_own, HM_FRAME_BYTES); fb_put(fr0); }
        present_direct = direct;
        if (!direct) kill(ext_app_pid, SIGCONT);
        if (r == 2) { ext_app_quit = 1; if (direct) lk_home_go(); }
    } else {
        int lent = usb_lent_tick(), sheet = !lent && !hiby_modal && !hd_off && hd_cand >= 0 && lk_under == lk_own && lk_own && hd_sig(hd_cand, fr1);
        if (r == 2 && !lent && st->capture) { nav_start(NAV_HOME); nav_wait(3000); }
        if (!st->capture) update_overlay();               /* given back already (usb_lent_tick) */
        else if (!lent && launcher_resume()) {}
        else if (sheet) {                                 /* still captured, with what is below its dialog: never a frame of the dialog itself */
            memcpy(fr0_shm, lk_own, HM_FRAME_BYTES); st->dirty_y0 = st->dirty_y1 = 0; lk_wait_present();
            hd_held = 1; hd_hold_t = hd_cand_t = now_ms(); lg("lock: a HiBy dialog waits below: its sheet");
        }
        else lk_release();
    }
    free(lk_own); free(lk_raw); lk_own = lk_raw = 0; lk_under = 0;
    if (nested) pgv_return(&strips);
    if (syn) lk_syn_cancel(fx, fy, dx, dy, moved, grab, ctx == LC_EXT && !direct);
    cur_down = 0; poke_at = 0; last_touch_ms = now_ms(); lk_runs++;
    lg("lock: open after %.1f s%s", (now_ms() - t0) / 1000, r == 2 ? ", to the home screen" : "");
    return 1;
}
static void lk_ask(int why)
{
    lk_off_ms = now_ms(); if (lk_pend) return;            /* the first reason counts: a start stays a start */
    lk_pend = 1; lk_pend_ms = lk_off_ms; lk_why = why; lk_off_t = LK_NOW_S(); lk_force = 0;
}

/* present(), called by somebody else than the lock screen: 1 = nothing goes to the panel */
static int lk_mutes(void)
{
    if (lk_on) return 0;
    if (lk_syn && now_ms() - lk_syn_ms < 400) { msleep(1); return 1; }
    if (lk_mute_ms > 0) { if (now_ms() - lk_mute_ms < 3000) { msleep(home_left ? 1 : 4); return 1; } lk_stays(); }
    /* the panel went off in the middle of something long that paints but does not get to read_pkt (covers, tags, a
     * copy...). It goes on, and the panel cannot stay black for minutes nor show it: the lock screen's picture, until
     * the real one can run */
    static double t0; static uint32_t seq;
    if (!lk_ready || !LK.on || lk_dis || !lk_cap() || (!st->lk_veil && !lk_cover_on)) { t0 = 0; return 0; }
    if (lk_cover_on) { msleep(12); return 1; }
    if (!t0 || seq != st->blank_seq) { t0 = now_ms(); seq = st->blank_seq; }
    if (now_ms() - t0 < 1500 || st->held || !st->capture) return 0;
    lk_cover_on = 1;
    st->fr0_seq++; __sync_synchronize();
    lk_ui_preview(fr0_shm, 0, 0, W, H);
    { const char *s = tr("Terminando una tarea…"); int z = text_fit(s, 14, W - 64), w = tw_n(s, z, -1); fill_rrect(fr0_shm, (W - w) / 2 - 16, H - 58, w + 32, 32, 16, rgb(28, 28, 32), 245); draw_text(fr0_shm, (W - w) / 2, H - 37, s, z, 0xFFFF, W, 0, H); }
    __sync_synchronize(); st->fr0_seq++;
    st->dirty_y0 = st->dirty_y1 = 0; st->lk_veil = 0; lk_wait_present();
    lg("lock: the panel went off and ByOS is busy: the picture of the lock screen meanwhile");
    return 1;
}
/* cmd('P') from a card, over a Store app: there is no capture to present, its page is written directly */
static void lk_direct_p(void) { if (lk_on && present_direct) fb_put(fr0_shm); }

/* ------------------------------------------------------------------ read_pkt and the main loop */
/* read_pkt, before it waits. 1 = its caller has to turn now, with an empty packet (or lk_syn's) */
static int lk_tick(void)
{
    static int lit = 1;
    if (lk_syn_show) lk_syn_end();
    if (lk_mute_ms > 0 && !lk_on && !fake_home_req && (home_left || now_ms() - lk_home_ms > 900)) {      /* something over the app took the swipe: another one */
        if (home_left && ++home_left > 60) { lk_stays(); present(); } else { lk_home_go(); return 1; }
    }
    if (!lk_ready || (!lk_on && (!LK.on || lk_dis))) return 0;
    if (!lk_on) { if (lk_poll()) lk_ask(LKW_OFF); return lk_pend ? lk_run(1) : 0; }
    int off = lk_poll(), on = lk_screen_on(), ch = on != lit; lit = on;
    if (off || (st->lk_veil && !lk_drop)) {               /* off again: the first page, and the Control Centre closes */
        lk_offs++; lk_off_ms = now_ms(); lk_drop = 1; if (cur_down) touch_cut = 1; cur_down = 0; if (lk_cc_on) { lk_cc_shut = 2; lk_cc_ms = -1e9; }
        if (lk_given) { lk_given = 0; lk_off_t = LK_NOW_S(); lk_force = 0; lk_mark_locked(); }
        return 1;
    }
    if (lk_cc_on && lk_cc_shut > 0 && !fake_home_req && now_ms() - lk_cc_ms > 700) {        /* a tap outside its controls; twice: a menu may be open in it */
        lk_cc_shut--; lk_cc_ms = now_ms(); lk_syn_tap(W / 2, H - 3); return 1;
    }
    return ch;                                            /* on: the clock is looked at before there is light */
}
/* the main loop, every turn: 1 = it was locked, everything has to be looked at again */
static int lk_main(void)
{
    static double veil_t;
    if (!lk_ready) { lk_ready = 1; if (!lk_pend) lk_poll(); }
    const int show = lk_syn || lk_syn_show; if (lk_syn) cur_down = 0;      /* (a loop that did not wait for its lift) */
    lk_go_home = lk_syn = lk_syn_show = 0;
    if (lk_mute_ms > 0 || home_left) { lk_mute_ms = 0; home_left = 0; hb_k = 0; fake_home_req = 0; fk_step = 0; if (launcher_on) launcher_present(); }      /* home at last (and without the bar of the app that nobody saw) */
    else if (show && launcher_on) launcher_present();
    if (!LK.on) return 0;
    if (lk_dis == 1 && !starts_pending) { lk_dis = 0; lk_apply(); lg("lock: this start is good: the lock screen is back in use"); }
    lk_reset_tick();
    if (lk_dis) return 0;
    if (lk_poll()) lk_ask(LKW_OFF);
    if (lk_pend) { veil_t = 0; return lk_run(0); }
    /* a veil and nobody to lift it: cannot be, but the panel never stays black for it */
    if (!st->lk_veil) veil_t = 0;
    else if (!veil_t) veil_t = now_ms();
    else if (now_ms() - veil_t > 400) { veil_t = 0; st->lk_veil = 0; cmd(st->capture ? 'P' : 'O'); lg("lock: veil lifted (nothing to lock)"); }
    return 0;
}

/* ------------------------------------------------------------------ the start of the shell
 * 1 = locked: what the panel shows stays there (no 'R') until the main loop paints the lock screen. */
static int lk_boot(void)
{
    struct lk_mark m; int sh = 0; double now = LK_NOW_S();
    { FILE *f = fopen(ASSETS "/starts", "r"); if (f) { if (fscanf(f, "%d", &sh) != 1) sh = 0; fclose(f); } }     /* starts in a row that did not get to 25 s, this one included (self_heal) */
    if (sh >= 5 && !access(LK_CONF, F_OK)) { rename(LK_CONF, LK_CONF ".bad"); unlink(LK_CONF ".bak"); lg("lock: start %d in a row: lock.conf set aside", sh); }
    lk_load(); lk_fails_load(); lk_mark_get(&m); lk_dis = 0; lk_seq = st->blank_seq;
    if (m.st == LM_LOCKED && m.pid > 1) { kill(m.pid, SIGCONT); kill(m.pid, SIGTERM); }       /* the Store app the shell before had stopped */
    if (LK.on && sh >= 3) { lk_dis = 1; lg("lock: start %d in a row: without the lock screen until this one is good", sh); }
    if (LK.on && m.st == LM_OFF) lk_dis = 2;
    if (LK.on && !lk_dis && m.st == LM_LOCKED && !lk_mark_again(&m, now, !rejuv_cool(now_ms(), 15000))) {
        lk_dis = 2; lk_mark_put(LM_OFF); lg("lock: the shell has started %d times in a row while locked: without the lock screen until the player starts again", m.n);
    }
    if (!LK.on || lk_dis) { st->lk_arm = st->lk_veil = 0; return 0; }
    int lock = m.st == LM_LOCKED || (m.st == LM_NONE ? LK.code_n > 0 : st->lk_veil || m.seq != st->blank_seq || !lk_lit());
    st->lk_arm = 1; lkm = m;
    if (!lock) { lkm.seq = st->blank_seq; lk_mark_put(LM_OPEN); st->lk_veil = 0; return 0; }
    lk_pend = 0; lk_ask(m.st == LM_NONE ? LKW_START : m.st == LM_LOCKED ? LKW_BACK : LKW_OFF);
    if (m.st == LM_NONE) lk_force = 1;                    /* a real start: the code, whatever the grace */
    if (m.st == LM_LOCKED) { lk_force = m.force; lk_off_t = m.off < now ? m.off : now; lk_mark_put(LM_LOCKED); }
    lg("lock: it starts locked (%s)", m.st == LM_NONE ? "the player has just started" : m.st == LM_LOCKED ? "it was locked" : "the panel went off meanwhile");
    if (m.st == LM_LOCKED && st->capture && !st->held) return 1;      /* the lock screen the shell before left */
    if (st->held) { cmd('R'); double t = now_ms(); while (st->held && now_ms() - t < 200) msleep(2); }        /* the player goes on starting, */
    if (m.st != LM_NONE && lk_cap()) st->lk_veil = 1;     /* (what is on the panel is not to be seen: black) */
    if (!lk_capture()) st->lk_veil = 1;                   /* captured from now on; if it cannot be yet, black until the main loop can */
    else lk_wait_present();                               /* and the logo is the shell's: what the player draws next stays below */
    return 1;
}

/* ------------------------------------------------------------------ Settings > Pantalla de bloqueo */
static int lk_gi, lk_wi; static uint16_t *lk_pv; static int lk_pv_min = -1;
#define LK_PW 112
#define LK_PH (LK_PW * H / W)
/* the preview: painted once a minute or when something changes, with its rounded frame */
static void lk_pv_build(void)
{
    const int n = (LK_PW + 2) * (LK_PH + 2); static uint8_t *mo, *mi;
    if (!lk_pv && !(lk_pv = malloc((size_t)n * 2))) return;
    if (!mo) mo = wg_rrmask(LK_PW + 2, LK_PH + 2, 15, 0);
    if (!mi) mi = wg_rrmask(LK_PW, LK_PH, 14, 0);
    have_under = 0; lk_ui_preview(img_sheet, 0, 0, LK_PW, LK_PH);
    for (int i = 0; i < n; i++) lk_pv[i] = mo ? mix565(rgb(72, 72, 76), 0, mo[i]) : 0;
    for (int y = 0; y < LK_PH; y++) for (int x = 0; x < LK_PW; x++) { uint16_t *o = &lk_pv[(y + 1) * (LK_PW + 2) + x + 1], c = img_sheet[y * W + x]; *o = mi ? mix565(c, *o, mi[y * LK_PW + x]) : c; }
    lk_pv_min = (int)(time(0) / 60);
}
static int lk_hero_y;                                      /* its top on the screen: the editor comes out of it (lock_ui.inc.c) */
static void lk_hero(uint16_t *d, int y, int h)
{
    (void)h; lk_hero_y = y + 11;
    if (!lk_pv || lk_pv_min != (int)(time(0) / 60)) lk_pv_build();
    for (int r = 0; lk_pv && r < LK_PH + 2; r++) { int yy = y + 10 + r; if (yy >= 0 && yy < H) memcpy(d + yy * W + (W - LK_PW - 2) / 2, lk_pv + r * (LK_PW + 2), (LK_PW + 2) * 2); }
}
/* "2 min", "45 s": what is left of the wait after several wrong codes */
static const char *lk_wait_text(void)
{
    static char b[96], t[24]; int s = lk_wait_s();
    if (s > 90) snprintf(t, sizeof t, tr("%d min"), (s + 59) / 60); else snprintf(t, sizeof t, tr("%d s"), s);
    snprintf(b, sizeof b, tr("Prueba otra vez en %s"), t); return b;
}
/* the code in use, before changing it or taking it away. bg: the page */
static int lk_ask_code(const char *title, uint16_t *bg)
{
    char d[LK_PIN_MAX + 1] = ""; const char *sub = 0; int ok = 0;
    while (!ok && !sp_gone) {
        if (lk_wait_s() > 0) { toast(lk_wait_text()); break; }
        if (!lk_ui_pin(bg, title, sub, LK.code_n, d)) break;
        ok = lk_pin_check(d); sub = tr("Código incorrecto");
    }
    memset(d, 0, sizeof d); return ok;
}
static void lk_page_bg(uint16_t *bg) { memcpy(bg, fr0, HM_FRAME_BYTES); have_under = 0; }
static void lk_new_code(uint16_t *bg, int n)
{
    char a[LK_PIN_MAX + 1] = "", b[LK_PIN_MAX + 1] = ""; const char *sub = 0; int ok = 0;
    while (!ok) {
        if (!lk_ui_pin(bg, tr("Código nuevo"), sub, n, a) || !lk_ui_pin(bg, tr("Repite el código"), 0, n, b)) break;
        ok = !strcmp(a, b); sub = tr("Los códigos no coinciden");
    }
    if (ok) {
        int on = LK.on; LK.on = 1;                        /* a code is for the lock screen: it comes with it */
        if (lk_set_code(a)) toast(tr("Código activado")); else { LK.on = on; lk_apply(); toast(tr("No se pudo guardar")); }
    }
    memset(a, 0, sizeof a); memset(b, 0, sizeof b);
}
static void lk_row_code(void)
{
    uint16_t *bg = img_sheet; lk_page_bg(bg);
    const char *n[2] = { tr("Código de 4 cifras"), tr("Código de 6 cifras") }, *c[2] = { tr("Cambiar código"), tr("Desactivar código") };
    if (LK.code_n) {
        int k = action_sheet(tr("Código de desbloqueo"), c, 2, 1);
        if (k < 0 || !lk_ask_code(tr("Código actual"), bg)) return;
        memcpy(fr0, bg, HM_FRAME_BYTES);
        if (k == 1) { toast(lk_set_code(0) ? tr("Código desactivado") : tr("No se pudo guardar")); return; }
    }
    int k = action_sheet(tr("Código de desbloqueo"), n, 2, -1);
    if (k >= 0) lk_new_code(bg, k ? 6 : 4);
}
static void lk_row_on(void)                               /* the row has already turned LK.on over */
{
    if (!LK.on && LK.code_n) {                            /* off with a code: it is asked, and goes with it */
        uint16_t *bg = img_sheet; LK.on = 1; lk_page_bg(bg);
        if (!lk_ask_code(tr("Código actual"), bg)) return;
        LK.on = 0; if (!lk_set_code(0)) { LK.on = 1; lk_apply(); toast(tr("No se pudo guardar")); }
    } else if (!lk_save()) { LK.on = !LK.on; lk_apply(); toast(tr("No se pudo guardar")); }
}
static void lk_row_save(void) { lk_pv_min = -1; if (!lk_save()) toast(tr("No se pudo guardar")); }
static void lk_row_grace(void) { LK.grace = LK_GRACE[lk_gi]; lk_row_save(); }
static void lk_row_edit(void) { lk_ui_edit(); lk_pv_min = -1; }
static const char *v_lk_code(void) { return tr(LK.code_n ? "Activado" : "Desactivado"); }
static const char *v_lk_wall(void)
{
    if (!strcmp(LK.wall, "-")) return tr("Igual que el inicio");
    if (!strcmp(LK.wall, "aurora")) return tr("Aurora");
    char w[sizeof L.wall]; memcpy(w, L.wall, sizeof w); snprintf(L.wall, sizeof L.wall, "%s", LK.wall);      /* the names of the pictures are v_wall's business */
    const char *s = v_wall(); memcpy(L.wall, w, sizeof w); return s;
}
static void lk_row_wall(void) { strcpy(LK.wall, lk_wi == 1 ? "aurora" : "-"); lk_row_save(); }
static void lk_row_pick(void)
{
    char p[sizeof LK.wall] = "";
    if (!image_picker(p, sizeof p) || sp_gone || !p[0]) return;
    toast(tr("Aplicando fondo…")); toast_now();           /* it takes a second or two */
    int rc = run_wall(p, LK_RAW ".tmp", W, H);
    if (rc || rename(LK_RAW ".tmp", LK_RAW)) { unlink(LK_RAW ".tmp"); toast(rc == 3 ? tr("Imagen demasiado grande") : tr("No se pudo leer la imagen")); return; }
    toast_done(); snprintf(LK.wall, sizeof LK.wall, "%s", p); lk_wi = 2; lk_row_save();
}
static void page_lock_wall(struct spage *p)
{
    lk_wi = !strcmp(LK.wall, "-") ? 0 : !strcmp(LK.wall, "aurora") ? 1 : 2;
    *p = (struct spage){ "Fondo de pantalla" }; p->hero = LK_PH + 24; p->hero_fn = lk_hero;
    p->secs[0] = (struct ssec){ 0, 0, { ROW("Igual que el inicio", R_CHECK, &lk_wi, 0, 0, lk_row_wall, 0, 0), ROW("Aurora", R_CHECK, &lk_wi, 0, 1, lk_row_wall, 0, 0) }, 2 };
    p->secs[1] = (struct ssec){ 0, 0, { ROW("Elegir imagen", R_NAV, 0, 0, 0, lk_row_pick, lk_wi == 2 ? v_lk_wall : 0, 0) }, 1 };
    p->nsec = 2;
}
static void nav_lock_wall(void) { open_page(page_lock_wall, "Atrás"); }
static void page_lock(struct spage *p)
{
    static char b[4][24]; static const char *O[5];
    O[0] = "Inmediatamente"; for (int i = 0; i < 4; i++) { ss_mins(b[i], LK_GRACE[i + 1] / 60); O[i + 1] = b[i]; }
    lk_gi = lk_grace_i(LK.grace);
    *p = (struct spage){ "Pantalla de bloqueo" }; p->hero = LK_PH + 24; p->hero_fn = lk_hero;
    p->secs[0] = (struct ssec){ 0, "LOCK_HELP", { ROWT("Pantalla de bloqueo", &LK.on, lk_row_on, 0), ROW("Personalizar", R_ACTION, 0, 0, 0, lk_row_edit, 0, 0),
                                                 ROW("Fondo de pantalla", R_NAV, 0, 0, 0, nav_lock_wall, v_lk_wall, 0) }, 3 };
    p->secs[1] = (struct ssec){ 0, "LOCK_PIN_HELP", { ROW("Código de desbloqueo", R_ACTION, 0, 0, 0, lk_row_code, v_lk_code, 0),
                                                     ROWC("Pedir el código", &lk_gi, O, 5, lk_row_grace, !LK.code_n) }, 2 };
    p->secs[2] = (struct ssec){ "CON LA PANTALLA BLOQUEADA", 0, { ROWT("Mostrar lo que suena", &LK.np, lk_row_save, 0), ROWT("Centro de control", &LK.cc, lk_row_save, 0) }, 2 };
    p->nsec = 3;
}
static void nav_lock(void) { lk_pv_min = -1; open_page(page_lock, sp_root_name); free(lk_pv); lk_pv = 0; }
#endif
