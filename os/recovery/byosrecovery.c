/* byosrecovery.c - the menu of the ByOS Recovery (HiBy R3 II 2025: 320x480 RGB565, one core).
 *
 * A front end and nothing else: it draws, reads the keys and writes ONE line that says what the
 * person chose. It never starts a kernel, installs, deletes or restarts: recovery.sh does that
 * with the scripts that are already tested, and treats every exit of this program that it does
 * not know (crash, signal, no decision file) as "nobody chose anything". It needs no file of
 * HiBy's player, of the ByOS shell, of /usr/resource or of /usr/data to draw (the fonts are baked
 * in recovery_font.h), so it still works when the installation or the data partition is damaged.
 *
 *   byosrecovery menu     [options]   the menu; ends with a decision
 *   byosrecovery progress [options]   the step list of a running action (fed by a file)
 *   byosrecovery probe    [options]   prints what it would use (screen, keys, battery); draws
 *                                     nothing and reads no key: safe on a running system
 *   options: --tmp DIR    folder of every file below (default $REC_TMP, else /tmp/hibymod)
 *            --root DIR   prefix for every absolute path it opens: /dev, /sys, /usr/data
 *                         (default $REC_ROOT, else none); lets a test point it at a fake tree
 *            --lang es|en fixed language (default: state file, launcher.conf, user.ini)
 *            --keys FILE  scripted input (see KEY SCRIPTS); real keys keep working on the player
 *            --shots DIR  where the "shot" lines of the script write PNG files
 *            --file FILE  progress: the step file (default TMP/recovery.prog)
 *            --host       no player: memory canvas, virtual clock, keys from the script only
 *
 * FILES, all in TMP (RAM on the player, so a restart erases them)
 *   recovery.state    read. "key=value" lines written by recovery.sh (new file, then rename).
 *                     Re-read when it changes, at most once a second. Unknown keys are ignored,
 *                     a missing value is drawn as "-". Keys:
 *       cap=NAME            one line per thing this start may do (or caps=a,b,c). A row whose
 *                           capability is missing is not drawn. With no cap line at all the two
 *                           harmless exits are offered (boot, hiby). Names:
 *                             boot hiby status log                              stage 1
 *                             kernel zram hibyalways repair forget layout clean
 *                             verify savelog                                    stage 2
 *                             kimages ktrial kalways kprev                      stage 3
 *                             rom rinstall rreinstall hibyui byosoff fullos     stage 4
 *       reason=key|once|auto|trial   why the menu opened
 *       idle=N              seconds without an effective press before the idle exit (60)
 *       max=N               seconds this run may last whatever is pressed (600)
 *       default=boot|hiby   what the idle exit means, for the countdown text
 *       screen=ID           screen to open on top of main: status log kernel rom repair trial
 *       dry=1               dry run: the wrapper only logs; the menu says so
 *       lang=es|en          language (anything else: read from the player's settings)
 *       note=TEXT  note_cls=ok|bad   one line shown on the first screen (result of the last
 *                           action); TEXT may be "español|English"
 *       rom=VERSION  rom_verified=0|1  install_failed=0|1  hook=0|1  bootfail=N  sys_rev=N
 *       byos_off=0|1
 *       kernel=LABEL  kernel_where=int|sd  chain=on|off|dormant|blocked|none  tries=N
 *       tries_max=N  kernel_hash=ok|bad|checking  zram_mb=N  prev_kernel=LABEL
 *       trial_label=LABEL  trial_result=ok|failed|unconfirmed|refused  trial_text=TEXT
 *       free_kb=N  card=0|1  battery=N  usb=0|1  rec_version=TEXT
 *       unclean=N unclean_max=N   menu runs that ended with no decision (breaker)
 *       resets=N resets_max=N     power-offs while the menu was open (breaker)
 *       key_stuck=N  auto_shown=0|1  touch=1 (open the touch panel too; off by default)
 *       stuck=N             seconds the "previous" key may stay held after a key entry (10)
 *       prog_limit=N        progress: seconds without a new line before it gives up (300)
 *   recovery.kernels  read. One image a line: LABEL|int or sd|SIZE_KB|ok, bad, unauth or
 *                     checking|FLAGS (dl = has the come-back deadline)|last trial or -
 *   recovery.roms     read. One version a line: VERSION|FOLDER|FILES|INSTALLER_REV|installed
 *                     or available
 *   recovery.log      read. Log lines, newest first, as the scripts write them
 *                     ("YYYY-MM-DD HH:MM:SS [uptime] text"); known texts are shown translated
 *   recovery.clean    read. What "free space" would delete: KB|NAME (NAME may be "español|English")
 *   recovery.prog     read (progress). Appended by recovery.sh, one line each:
 *                       plan NAME [ARG]      built-in title and steps (see PLANS); or
 *                       title TEXT / add TEXT   a title and steps of its own ("es|en" allowed)
 *                       step N               step N is running, the ones before are done
 *                       note TEXT            one status line under the bar
 *                       end ok|fail|restart [TEXT]   finished; restart = the only way on is a restart
 *   recovery.dec      WRITTEN as recovery.dec.new and renamed, then exit 0. First line:
 *                       boot                 go on with the normal start
 *                       hiby-kernel          this start stays on HiBy's kernel
 *                       idle WHY             nobody chose: timeout, max, stuck (previous never
 *                                            released after a key entry) or nokeys
 *                       action NAME [ARG]    run it and open the menu again. NAME: zram N,
 *                                            hiby-always on|off, forget, layout, clean, verify,
 *                                            savelog, ktrial LABEL, kalways LABEL, kprev LABEL,
 *                                            rinstall FOLDER, rreinstall FOLDER, hibyui, byos-off,
 *                                            byos-on
 *                       restart              restart the player
 *                       menu [WHY]           (progress only) back to the menu
 *                     recovery.sh must delete recovery.dec before every run: a run that ends
 *                     with exit 0 and no file must not repeat the previous choice.
 *   recovery.pos      written with an "action" decision and read back (then deleted) by the next
 *                     run, so the menu reopens on the screen it left
 *   recovery.trace    appended: one line per frame, "MS SCREEN ROW CRC32" (milliseconds since the
 *                     menu opened, screen id, id of the selected row or -, CRC-32 of the frame),
 *                     plus "# ..." comment lines. Tests read this instead of pixels. Emptied when
 *                     it passes 16 KB.
 *   recovery.beat     rewritten on every pass of the main loop, at least once a second: a counter
 *                     and the milliseconds since the menu opened. A wrapper that sees it stop for
 *                     10 s knows the menu hangs.
 *
 * EXIT CODES  0 a decision was written. 2 bad arguments. 3 no usable screen. 6 the decision
 *   could not be written. 7 an "expect" line of the script failed (--host only). Any other code,
 *   a signal or exit 0 without recovery.dec mean the same to the caller: no decision.
 *
 * WHAT KEEPS IT FROM HOLDING THE PLAYER  (the watchdog does not cover this phase)
 *   - it sleeps in poll() and wakes at least once a second for the heartbeat file;
 *   - the idle time is extended only by a press that changed the screen, so a key that chatters
 *     or a wheel at the end of a list cannot hold the menu open; "max" ends the run anyway;
 *   - alarm() is set past the next deadline: if the loop itself stops, the kernel ends the
 *     process, because SIGALRM keeps its default action;
 *   - it dies with the script that started it (parent-death signal);
 *   - "previous" opened the menu and is also "back": while it is still down from the start it
 *     is ignored, and after a key entry it must be released within "stuck" seconds or the menu
 *     leaves with "idle stuck".
 *
 * KEY SCRIPTS (--keys FILE), one command a line, "#" starts a comment. Names: up down play prev
 *   next power, or a key code.
 *     held NAME         the key is already down when the menu opens (first lines only)
 *     sleep MS          wait
 *     key NAME [N]      press and release (N times)   hold NAME MS    press, wait, release
 *     press NAME / release NAME                 tap X Y         a touch tap
 *     expect SCREEN [ROW]   the screen id (and selected row id, - for none) must be these
 *     shot NAME         write the current frame to SHOTS/NAME.png
 *     feed TEXT         append a line to the progress file
 *     state KEY=VALUE   append a line to recovery.state (the snapshot changes while the menu is up)
 *     drop NAME         delete TMP/NAME (a list file goes away while the menu is up)
 *     nokeys            behave as if no key device had been found
 *     crash | hang | hang-hard | exit N         for the wrapper's own tests: die by a signal,
 *                       stop answering, stop answering and ignore every catchable signal, leave
 *                       with code N and no decision
 *
 * Build: os/recovery/build.sh (player), os/recovery/test/render.sh (PC, every screen as PNG).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <linux/fb.h>
#include <linux/input.h>
#include "recovery_font.h"

#if defined(__mips__)
/* The kernel of the player (4.4, 32 bit) reads and writes 16-byte records. A compiler or libc
 * change that made this 24 would turn every key into noise without any error message. */
_Static_assert(sizeof(struct input_event) == 16, "struct input_event must be 16 bytes on the player");
#endif

#define REC_PROTO 1               /* version of the file formats described above */
#define W 320
#define H 480
#define MX 8                      /* text margin left and right */
#define COLS 38                   /* characters of 8 px between the margins */
#define TITLE_COLS 26             /* characters of 12 px between the margins */
#define LIST_Y0 78
#define LIST_Y1 414
#define VH (LIST_Y1 - LIST_Y0)    /* height of the scrolling list */
#define FOOT_Y 418
#define SCROLL_STEP 36
#define MAXROWS 112
#define MAXKV 96
#define MAXCAPS 40
#define MAXK 16
#define MAXR 12
#define MAXLOG 60
#define MAXCLEAN 12
#define NAVMAX 8
#define MINREV_ROM 7              /* first installer revision that keeps the recovery reachable (MINREV of recovery.sh) */

/* key codes of the player (linux/input.h): the wheel sends LEFT/RIGHT, one event per detent */
#define K_UP 106
#define K_DOWN 105
#define K_PLAY 164
#define K_PREV 165
#define K_NEXT 163
#define K_POWER 116

#define RGB(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
/* the palette of the prototype the owner chose: dark background, light text, one inverted row */
#define C_BG     RGB(0x0b, 0x0d, 0x10)
#define C_FG     RGB(0xe9, 0xed, 0xf2)
#define C_MUTED  RGB(0x8a, 0x94, 0xa3)
#define C_OFF    RGB(0x5b, 0x64, 0x70)
#define C_INFO   RGB(0xaa, 0xb3, 0xc0)
#define C_BAD    RGB(0xff, 0x8a, 0x80)
#define C_OK     RGB(0x8f, 0xd6, 0xa1)
#define C_RULE   RGB(0x22, 0x28, 0x31)
#define C_SELVAL RGB(0x46, 0x50, 0x5c)

enum { LANG_ES, LANG_EN };
enum { CL_PLAIN, CL_OK, CL_BAD };
enum { R_ITEM, R_INFO, R_SEC, R_KV, R_STEP, R_BAR };
enum { ST_DONE, ST_NOW, ST_TODO };
enum { S_MAIN, S_STATUS, S_LOG, S_KERNEL, S_KIMG, S_ROM, S_RIMG, S_REPAIR, S_TRIAL,
       S_CONFIRM, S_NOTICE, S_LEAVE, S_PROGRESS };
enum { A_NONE, A_BOOT, A_HIBY, A_OPEN, A_BACK, A_ASK, A_DO, A_RESTART, A_MENU };
enum { X_ZRAM, X_HIBYALWAYS, X_FORGET, X_LAYOUT, X_CLEAN, X_VERIFY, X_SAVELOG, X_KTRIAL, X_KALWAYS,
       X_KPREV, X_RINSTALL, X_RREINSTALL, X_HIBYUI, X_BYOSOFF, X_BYOSON, X_COUNT };
static const char *const ACT_NAME[X_COUNT] = {
    "zram", "hiby-always", "forget", "layout", "clean", "verify", "savelog", "ktrial", "kalways",
    "kprev", "rinstall", "rreinstall", "hibyui", "byos-off", "byos-on" };
enum { RS_ONCE, RS_KEY, RS_AUTO, RS_TRIAL };
enum { M_MENU, M_PROGRESS };
enum { UE_KEY = 1, UE_TAP, UE_FILE };
enum { SC_PRESS = 1, SC_RELEASE, SC_TAP, SC_SHOT, SC_EXPECT, SC_FEED, SC_STATE, SC_DROP, SC_CRASH, SC_HANG, SC_HANGHARD, SC_EXIT };
enum { END_NONE, END_OK, END_FAIL, END_RESTART };

struct uev { int type, code, value, x, y; };

struct row {
    unsigned char kind, cls, off, act, sub;
    unsigned char ldyn, vdyn;       /* label / value hold run-time data: they may be shortened */
    unsigned char wide;             /* written for two lines: a fixed value may go under its label */
    unsigned char two;              /* layout: the value went to a second line */
    unsigned char hang, gap;        /* info: indent of the following lines (chars); space above (px) */
    short y, h;
    char id[40];
    char label[400], value[80], arg[80];
    const char *hint;
};
struct screen {
    char id[40], title[120], sub[140], hint[240];
    int tdyn, sdyn, hdyn;
    int n;
    struct row r[MAXROWS];
};
struct nav { int kind, sub, seen, scroll; char arg[80], sel[40]; };
struct kv { char k[24], v[200]; };
struct kimg { char label[40], where[8], hash[12], flags[24], trial[16]; long kb; };
struct rimg { char ver[64], dir[72], state[16]; int files, rev; };
struct cleanit { long kb; char name[120]; };
struct scmd { int op, a, b; long t; char name[200]; };
struct stamp { long s, ns, size, ino; };

struct backend {
    int  (*open)(void);                      /* screen and keys; 0 or the exit code */
    void (*present)(void);                   /* show the canvas */
    void (*finish)(void);                    /* leave the last frame in every page */
    long (*now)(void);                       /* milliseconds, monotonic */
    int  (*wait)(long ms, struct uev *e);    /* sleep until an event (1) or ms pass (0) */
    int  (*key_down)(int code);              /* is this key down right now */
    int  (*have_keys)(void);
    void (*watch)(const char *path);         /* wake up when this file grows */
};

static uint16_t cv[W * H];                   /* the canvas every frame is drawn on */

/* Everything that changes during a run, in one place, so a test can start many runs in one
 * process by clearing it. */
static struct G {
    /* options */
    char tmp[200], root[200], keys[240], shots[240], prog[240];
    int host, mode, lang, lang_fixed;
    const struct backend *be;
    /* the snapshot recovery.sh wrote */
    struct kv st[MAXKV]; int nst;
    char caps[MAXCAPS][20]; int ncaps;
    struct kimg kimg[MAXK]; int nk;
    struct rimg rimg[MAXR]; int nr;
    char logl[MAXLOG][200]; int nlog;
    struct cleanit clean[MAXCLEAN]; int nclean;
    struct stamp stamp[5];
    long stat_at;
    char note[240]; int note_cls, note_on;
    /* where we are */
    struct nav nav[NAVMAX]; int depth;
    struct screen scr;
    int sel, scroll, content_h;
    char leave[16];                           /* which farewell frame to draw */
    /* the session */
    long t0, idle_ms, idle_at, max_at, stuck_ms, vclock;
    int reason, defboot, dry, prev_wait, shown_secs, dirty, frames;
    char dec[160];
    int fail;                                 /* leave now with this exit code, no decision */
    int trace_fd, beat_fd; unsigned long beat_n;
    /* progress */
    struct { char title[120], steps[12][200], note[200], endtext[200], arg[80]; const void *plan;
             int nsteps, cur, end; long off, last_at, limit_ms; } pr;
    /* script */
    struct scmd sc[320]; int sc_n, sc_i, sc_stop, sc_skipped, no_keys; unsigned char held[256];
    int shots_n;
    /* what the tests look at */
    int nfit, elided, missing, expect_failed;
    char fit_msg[8][200];
} g;

/* a test sets this to see (and check) every frame a script asks a picture of */
static void (*rec_hook_shot)(const char *name, const char *path);

#define L(es, en) (g.lang == LANG_ES ? (es) : (en))
#define NOW() (g.be->now())

/* ================================================================ small helpers */
static char *fmt(const char *f, ...) __attribute__((format(printf, 1, 2)));
static char *fmt(const char *f, ...)          /* short text in one of 16 buffers used in turn */
{
    static char b[16][420]; static int i;
    char *p = b[i = (i + 1) & 15];
    va_list a; va_start(a, f); vsnprintf(p, sizeof b[0], f, a); va_end(a);
    return p;
}
/* copy that never cuts a UTF-8 character in two */
static void scpy(char *d, size_t n, const char *s)
{
    size_t l = strlen(s);
    if (l >= n) { l = n - 1; while (l > 0 && ((unsigned char)s[l] & 0xC0) == 0x80) l--; }
    memcpy(d, s, l); d[l] = 0;
}
static const char *rpath(const char *abs) { return g.root[0] ? fmt("%s%s", g.root, abs) : abs; }
static const char *tpath(const char *name) { return fmt("%s/%s", g.tmp, name); }
static int read_file(const char *path, char *buf, int n)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC), l = -1;
    if (fd < 0) return -1;
    l = (int)read(fd, buf, (size_t)n - 1);
    close(fd);
    if (l < 0) return -1;
    buf[l] = 0;
    return l;
}
/* New file, then rename: a reader sees the old content or the new one, never half a line. */
static int write_atomic(const char *path, const char *text)
{
    const char *tmp = fmt("%s.new", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    size_t n = strlen(text);
    int ok = write(fd, text, n) == (ssize_t)n;
    fsync(fd);
    close(fd);
    if (!ok || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

static uint32_t crc_tab[256];
static uint32_t crc32_of(uint32_t c, const void *data, size_t n)
{
    const unsigned char *p = data;
    if (!crc_tab[1]) for (uint32_t i = 0; i < 256; i++) {
        uint32_t x = i; for (int k = 0; k < 8; k++) x = x & 1 ? 0xEDB88320u ^ (x >> 1) : x >> 1;
        crc_tab[i] = x;
    }
    c = ~c;
    while (n--) c = crc_tab[(c ^ *p++) & 255] ^ (c >> 8);
    return ~c;
}

/* ================================================================ text */
struct font { int w, h, bpr, n; const unsigned short *cp; const unsigned char *bits; };
static const struct font F16  = { 8, 16, 1, RF_N16, rf_cp16, &rf_r16[0][0] };
static const struct font F16B = { 8, 16, 1, RF_N16, rf_cp16, &rf_b16[0][0] };
static const struct font F24B = { 12, 24, 2, RF_N24, rf_cp24, &rf_b24[0][0] };

static unsigned u8next(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s; unsigned c = *p++;
    if (c >= 0xF0) { while ((*p & 0xC0) == 0x80) p++; c = '?'; }       /* beyond our fonts */
    else if (c >= 0xE0) {
        if ((p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) { c = (c & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63); p += 2; }
        else c = '?';
    } else if (c >= 0xC0) {
        if ((p[0] & 0xC0) == 0x80) { c = (c & 31) << 6 | (p[0] & 63); p++; } else c = '?';
    } else if (c >= 0x80) c = '?';
    *s = (const char *)p;
    return c;
}
static int u8len(const char *s) { int n = 0; while (*s) { u8next(&s); n++; } return n; }
static const char *u8skip(const char *s, int n) { while (n-- > 0 && *s) u8next(&s); return s; }

static const unsigned char *glyph(const struct font *f, unsigned cp)
{
    for (int pass = 0; pass < 2; pass++) {
        int lo = 0, hi = f->n - 1;
        while (lo <= hi) {
            int m = (lo + hi) / 2;
            if (f->cp[m] == cp) return f->bits + (size_t)m * f->h * f->bpr;
            if (f->cp[m] < cp) lo = m + 1; else hi = m - 1;
        }
        g.missing++;                       /* the tests fail on this: a text the font cannot draw */
        cp = '?';
    }
    return f->bits;
}

static int clip_y0, clip_y1 = H;
static void fill(int x, int y, int w, int h, uint16_t c)
{
    if (x < 0) { w += x; x = 0; }
    if (x + w > W) w = W - x;
    for (int j = y < clip_y0 ? clip_y0 : y; j < y + h && j < clip_y1; j++)
        for (int i = x; i < x + w; i++) cv[j * W + i] = c;
}
static void plot_mix(int x, int y, uint16_t c, int a)        /* a: 0..16 sixteenths of c */
{
    if (x < 0 || x >= W || y < clip_y0 || y >= clip_y1) return;
    uint16_t d = cv[y * W + x];
    int r = (d >> 11) + ((((c >> 11) - (d >> 11)) * a) >> 4);
    int gg = ((d >> 5) & 63) + (((((c >> 5) & 63) - ((d >> 5) & 63)) * a) >> 4);
    int b = (d & 31) + ((((c & 31) - (d & 31)) * a) >> 4);
    cv[y * W + x] = (uint16_t)(r << 11 | gg << 5 | b);
}
/* filled box with round corners; the corners are sampled 4x4 so they do not look like stairs */
static void rrect(int x, int y, int w, int h, int r, uint16_t c)
{
    fill(x + r, y, w - 2 * r, h, c);
    fill(x, y + r, r, h - 2 * r, c);
    fill(x + w - r, y + r, r, h - 2 * r, c);
    for (int j = 0; j < r; j++) for (int i = 0; i < r; i++) {
        int in = 0;
        for (int v = 0; v < 4; v++) for (int u = 0; u < 4; u++) {
            int dx = 8 * r - (8 * i + 2 * u + 1), dy = 8 * r - (8 * j + 2 * v + 1);
            if (dx * dx + dy * dy <= 64 * r * r) in++;
        }
        if (!in) continue;
        plot_mix(x + i, y + j, c, in); plot_mix(x + w - 1 - i, y + j, c, in);
        plot_mix(x + i, y + h - 1 - j, c, in); plot_mix(x + w - 1 - i, y + h - 1 - j, c, in);
    }
}
static int text(int x, int y, const char *s, const struct font *f, uint16_t c)
{
    while (*s) {
        const unsigned char *gl = glyph(f, u8next(&s));
        for (int j = 0; j < f->h; j++) {
            int py = y + j;
            if (py < clip_y0 || py >= clip_y1) continue;
            unsigned bits = f->bpr == 1 ? (unsigned)gl[j] << 8 : (unsigned)gl[j * 2] << 8 | gl[j * 2 + 1];
            for (int i = 0; i < f->w; i++)
                if ((bits & (0x8000u >> i)) && x + i >= 0 && x + i < W) cv[py * W + x + i] = c;
        }
        x += f->w;
    }
    return x;
}
static void text_r(int xr, int y, const char *s, const struct font *f, uint16_t c) { text(xr - u8len(s) * f->w, y, s, f, c); }

/* s shortened to cols characters with an ellipsis; 1 if it had to cut */
static int elide(char *d, size_t dn, const char *s, int cols)
{
    if (u8len(s) <= cols) { scpy(d, dn, s); return 0; }
    const char *e = u8skip(s, cols - 1);
    char t[420];
    size_t l = (size_t)(e - s);
    if (l > sizeof t - 4) l = sizeof t - 4;
    memcpy(t, s, l); memcpy(t + l, "\xE2\x80\xA6", 4);
    scpy(d, dn, t);
    return 1;
}

#define WL_MAX 12
static char wl[WL_MAX][COLS * 3 + 12];
/* Word wrap into wl[]: the first line is cols wide, the following ones cols - hang. "\n" forces
 * a new line. Returns the number of lines; *cut says the text did not fit in maxl lines. */
static int wrap(const char *s, int cols, int hang, int maxl, int *cut)
{
    int n = 0;
    if (cut) *cut = 0;
    if (maxl > WL_MAX) maxl = WL_MAX;
    while (*s && n < maxl) {
        int lim = n ? cols - hang : cols, k = 0;
        const char *p = s, *brk = 0, *end;
        while (*p && *p != '\n' && k < lim) { if (*p == ' ') brk = p; u8next(&p); k++; }
        if (!*p || *p == '\n' || *p == ' ') end = p;      /* the rest, or a whole number of words */
        else if (brk) end = brk;
        else end = p;                                      /* one word longer than a line */
        size_t l = (size_t)(end - s);
        if (l > sizeof wl[0] - 1) l = sizeof wl[0] - 1;
        memcpy(wl[n], s, l); wl[n][l] = 0;
        s = end;
        if (*s == '\n') s++;
        while (*s == ' ') s++;
        n++;
    }
    if (*s) {
        if (cut) *cut = 1;
        if (n > 0) {                                       /* the last line says there was more */
            int lim = n > 1 ? cols - hang : cols;
            char t[sizeof wl[0] + 8];
            scpy(t, sizeof t - 4, wl[n - 1]);
            strcat(t, u8len(t) < lim ? "\xE2\x80\xA6" : "x");
            elide(wl[n - 1], sizeof wl[0], t, lim);
        }
    }
    return n;
}

/* ================================================================ the state snapshot */
static const char *sv(const char *k)
{
    for (int i = g.nst - 1; i >= 0; i--) if (!strcmp(g.st[i].k, k)) return g.st[i].v;
    return "";
}
static int has(const char *k) { return sv(k)[0] != 0; }
static int si(const char *k, int def)
{
    const char *v = sv(k);
    if (!*v || strlen(v) > 9) return def;                                    /* garbage counts as unknown */
    for (const char *p = v; *p; p++) if (*p < '0' || *p > '9') return def;
    return atoi(v);
}
static int cap(const char *name)
{
    if (!g.ncaps) return !strcmp(name, "boot") || !strcmp(name, "hiby");
    for (int i = 0; i < g.ncaps; i++) if (!strcmp(g.caps[i], name)) return 1;
    return 0;
}
static void add_cap(const char *s, size_t n)
{
    if (!n || n >= sizeof g.caps[0] || g.ncaps >= MAXCAPS) return;
    memcpy(g.caps[g.ncaps], s, n); g.caps[g.ncaps++][n] = 0;
}
static char *chomp(char *s)
{
    size_t l = strlen(s);
    while (l && (s[l - 1] == '\r' || s[l - 1] == '\n' || s[l - 1] == ' ' || s[l - 1] == '\t')) s[--l] = 0;
    return s;
}
/* cuts line at the next '|' and returns the field */
static char *field(char **line)
{
    char *s = *line, *p;
    if (!s) return "";
    p = strchr(s, '|');
    if (p) { *p = 0; *line = p + 1; } else *line = 0;
    return s;
}
static char filebuf[24576];
static int stamp_of(const char *name, struct stamp *s)
{
    struct stat st;
    memset(s, 0, sizeof *s);
    if (stat(tpath(name), &st)) return -1;
    s->s = (long)st.st_mtim.tv_sec; s->ns = (long)st.st_mtim.tv_nsec; s->size = (long)st.st_size; s->ino = (long)st.st_ino;
    return 0;
}
static const char *const LISTS[5] = { "recovery.state", "recovery.kernels", "recovery.roms", "recovery.log", "recovery.clean" };
static int state_changed(void)
{
    struct stamp s;
    for (int i = 0; i < 5; i++) { stamp_of(LISTS[i], &s); if (memcmp(&s, &g.stamp[i], sizeof s)) return 1; }
    return 0;
}
static void load_state(void)
{
    char *line, *save;
    g.nst = g.ncaps = g.nk = g.nr = g.nlog = g.nclean = 0;
    for (int i = 0; i < 5; i++) stamp_of(LISTS[i], &g.stamp[i]);
    if (read_file(tpath("recovery.state"), filebuf, sizeof filebuf) > 0)
        for (line = strtok_r(filebuf, "\n", &save); line; line = strtok_r(0, "\n", &save)) {
            char *eq = strchr(chomp(line), '=');
            if (line[0] == '#' || !eq) continue;
            *eq++ = 0;
            if (!strcmp(line, "cap")) add_cap(eq, strlen(eq));
            else if (!strcmp(line, "caps")) {
                for (char *p = eq; *p; ) { size_t n = strcspn(p, ", "); add_cap(p, n); p += n; while (*p == ',' || *p == ' ') p++; }
            } else if (g.nst < MAXKV && strlen(line) < sizeof g.st[0].k) {
                scpy(g.st[g.nst].k, sizeof g.st[0].k, line); scpy(g.st[g.nst].v, sizeof g.st[0].v, eq); g.nst++;
            }
        }
    if (read_file(tpath("recovery.kernels"), filebuf, sizeof filebuf) > 0)
        for (line = strtok_r(filebuf, "\n", &save); line && g.nk < MAXK; line = strtok_r(0, "\n", &save)) {
            struct kimg *k = &g.kimg[g.nk];
            char *p = chomp(line);
            if (!*p || *p == '#') continue;
            scpy(k->label, sizeof k->label, field(&p)); scpy(k->where, sizeof k->where, field(&p));
            k->kb = atol(field(&p)); scpy(k->hash, sizeof k->hash, field(&p));
            scpy(k->flags, sizeof k->flags, field(&p)); scpy(k->trial, sizeof k->trial, field(&p));
            if (k->label[0]) g.nk++;
        }
    if (read_file(tpath("recovery.roms"), filebuf, sizeof filebuf) > 0)
        for (line = strtok_r(filebuf, "\n", &save); line && g.nr < MAXR; line = strtok_r(0, "\n", &save)) {
            struct rimg *r = &g.rimg[g.nr];
            char *p = chomp(line);
            if (!*p || *p == '#') continue;
            scpy(r->ver, sizeof r->ver, field(&p)); scpy(r->dir, sizeof r->dir, field(&p));
            r->files = atoi(field(&p)); r->rev = atoi(field(&p)); scpy(r->state, sizeof r->state, field(&p));
            if (r->ver[0]) g.nr++;
        }
    if (read_file(tpath("recovery.log"), filebuf, sizeof filebuf) > 0)
        for (line = strtok_r(filebuf, "\n", &save); line && g.nlog < MAXLOG; line = strtok_r(0, "\n", &save))
            if (*chomp(line)) scpy(g.logl[g.nlog++], sizeof g.logl[0], line);
    if (read_file(tpath("recovery.clean"), filebuf, sizeof filebuf) > 0)
        for (line = strtok_r(filebuf, "\n", &save); line && g.nclean < MAXCLEAN; line = strtok_r(0, "\n", &save)) {
            char *p = chomp(line);
            if (!*p || *p == '#') continue;
            g.clean[g.nclean].kb = atol(field(&p)); scpy(g.clean[g.nclean].name, sizeof g.clean[0].name, p ? p : "");   /* the name may be "es|en" */
            if (g.clean[g.nclean].name[0]) g.nclean++;
        }
}
/* "español|English" from the wrapper -> the half for this language */
static const char *pick(const char *s)
{
    const char *bar = strchr(s, '|');
    if (!bar) return s;
    if (g.lang == LANG_EN) return bar + 1;
    char *p = fmt("%s", s); p[bar - s] = 0;
    return p;
}

/* Language: the one the ByOS shell uses ("lang xx" in its settings; "sys" or nothing means
 * HiBy's own, an int32 at offset 8 of user.ini where 8 is Spanish). Spanish for es, English for
 * every other one: the fonts here cannot draw CJK or Thai. */
static void find_lang(void)
{
    char b[8192];
    const char *v = sv("lang");
    if (g.lang_fixed) return;
    if (!strcmp(v, "es")) { g.lang = LANG_ES; return; }
    if (!strcmp(v, "en")) { g.lang = LANG_EN; return; }
    if (read_file(rpath("/usr/data/hibymod/shell/launcher.conf"), b, sizeof b) > 0) {
        char *save, *line;
        for (line = strtok_r(b, "\n", &save); line; line = strtok_r(0, "\n", &save))
            if (!strncmp(line, "lang ", 5) && strncmp(chomp(line) + 5, "sys", 3)) { g.lang = strncmp(line + 5, "es", 2) ? LANG_EN : LANG_ES; return; }
    }
    int fd = open(rpath("/usr/data/user.ini"), O_RDONLY | O_CLOEXEC);
    int32_t n = -1;
    if (fd >= 0) { if (pread(fd, &n, 4, 8) != 4) n = -1; close(fd); }
    g.lang = n < 0 || n == 8 ? LANG_ES : LANG_EN;      /* unreadable: Spanish, as the shell does */
}

/* ================================================================ rows */
static void fit_err(const char *what, const char *txt)
{
    if (g.nfit < 8) scpy(g.fit_msg[g.nfit], sizeof g.fit_msg[0], fmt("%s (%s): %s", g.scr.id, what, txt));
    g.nfit++;
}
static struct row *add_row(int kind)
{
    static struct row spare;
    struct row *r = g.scr.n < MAXROWS ? &g.scr.r[g.scr.n++] : &spare;   /* a list longer than this: the end is dropped */
    memset(r, 0, sizeof *r);
    r->kind = (unsigned char)kind;
    return r;
}
static struct row *add_item(const char *id, const char *label, const char *value, int act, int sub, const char *arg)
{
    struct row *r = add_row(R_ITEM);
    scpy(r->id, sizeof r->id, id); scpy(r->label, sizeof r->label, label); scpy(r->value, sizeof r->value, value ? value : "");
    r->act = (unsigned char)act; r->sub = (unsigned char)sub;
    if (arg) scpy(r->arg, sizeof r->arg, arg);
    return r;
}
static struct row *add_info(int cls, int dyn, const char *txt)
{
    struct row *r = add_row(R_INFO);
    r->cls = (unsigned char)cls; r->ldyn = (unsigned char)dyn; scpy(r->label, sizeof r->label, txt);
    return r;
}
static void add_sec(const char *txt) { scpy(add_row(R_SEC)->label, sizeof g.scr.r[0].label, txt); }
static struct row *add_kv(const char *label, const char *value, int cls)
{
    struct row *r = add_row(R_KV);
    scpy(r->label, sizeof r->label, label); scpy(r->value, sizeof r->value, value && *value ? value : "-");
    r->cls = (unsigned char)cls;
    return r;
}
/* the same with a value that comes from the player (a version, a number): it may be shortened */
static void add_kvd(const char *label, const char *value, int cls) { add_kv(label, value, cls)->vdyn = 1; }
static void head(const char *id, const char *title, int tdyn, const char *sub, int sdyn)
{
    scpy(g.scr.id, sizeof g.scr.id, id); scpy(g.scr.title, sizeof g.scr.title, title); scpy(g.scr.sub, sizeof g.scr.sub, sub);
    g.scr.tdyn = tdyn; g.scr.sdyn = sdyn;
}
static void hint(const char *h, int dyn) { scpy(g.scr.hint, sizeof g.scr.hint, h); g.scr.hdyn = dyn; }
#define HINT_BACK L("◀◀: atrás · ▶▶: menú principal", "◀◀: back · ▶▶: main menu")
#define HINT_READ L("Solo lectura: la rueda desplaza.\n◀◀: atrás · ▶▶: menú principal", "Read only: the wheel scrolls.\n◀◀: back · ▶▶: main menu")

/* ================================================================ what the screens say */
static const char *mb(long kb)                        /* "6,6 MB": comma in Spanish, point in English */
{
    if (kb < 0) return "-";
    if (kb < 1024) return fmt("%ld KB", kb);
    long t = (kb * 10 + 512) / 1024;
    return fmt("%ld%c%ld MB", t / 10, g.lang == LANG_ES ? ',' : '.', t % 10);
}
static const char *dash(const char *s) { return s && *s ? s : "-"; }
static int chain_is(const char *s) { return !strcmp(sv("chain"), s); }
static const char *kern_label(void) { return has("kernel") ? sv("kernel") : "-"; }
static const char *where_txt(const char *w)
{
    return !strcmp(w, "sd") ? L("tarjeta", "card") : !strcmp(w, "int") ? L("memoria interna", "internal storage") : "-";
}
static struct kimg *kimg_of(const char *label)
{
    for (int i = 0; i < g.nk; i++) if (!strcmp(g.kimg[i].label, label)) return &g.kimg[i];
    return 0;
}
static struct rimg *rimg_of(const char *dir)
{
    for (int i = 0; i < g.nr; i++) if (!strcmp(g.rimg[i].dir, dir)) return &g.rimg[i];
    return 0;
}
static const char *of_n(const char *k, const char *kmax, int defmax)
{
    if (!has(k)) return "-";
    return fmt(L("%d de %d", "%d of %d"), si(k, 0), si(kmax, defmax));
}

/* lines that the entry reason or the breakers put above the rows of the first screen */
static void notices(void)
{
    if (g.reason == RS_AUTO)
        add_info(CL_BAD, 1, fmt(L("El kernel de ByOS no se confirmó en %d arranques seguidos. Sin pulsar nada, este arranque se queda en el kernel de HiBy.",
                                  "The ByOS kernel was not confirmed in %d starts in a row. With no key pressed, this start stays on HiBy's kernel."), si("tries", 2)));
    if (si("resets", 0) > 0)
        add_info(CL_BAD, 1, fmt(L("Apagados con el menú abierto: %d de %d. Al llegar al límite, el menú deja de abrirse.",
                                  "Power-offs with the menu open: %d of %d. At the limit the menu stops opening."), si("resets", 0), si("resets_max", 4)));
    if (si("unclean", 0) > 0)
        add_info(CL_BAD, 1, fmt(L("El menú se cerró sin decisión %d de %d veces. Al llegar al límite, deja de abrirse.",
                                  "The menu ended with no decision %d of %d times. At the limit it stops opening."), si("unclean", 0), si("unclean_max", 2)));
    if (g.dry) add_info(CL_PLAIN, 0, L("Simulacro: las acciones solo se apuntan en el registro.", "Dry run: actions are only written to the log."));
}

static void build_main(void)
{
    const char *rom = dash(sv("rom"));
    head("main", "ByOS Recovery", 0, L("La flash no se toca", "The flash is never written"), 0);
    notices();
    if (cap("boot")) {
        struct row *r = add_item("boot", L("Arrancar ByOS", "Start ByOS"),
            chain_is("on") ? fmt("%s · %s", kern_label(), rom) : fmt("%s · %s", L("kernel HiBy", "HiBy kernel"), rom), A_BOOT, 0, 0);
        r->vdyn = 1;
    }
    if (cap("hiby")) add_item("hiby", L("Arrancar con el kernel de HiBy", "Start with HiBy's kernel"), L("esta vez", "this time"), A_HIBY, 0, 0)->wide = 1;
    if (cap("kernel")) add_item("kernel", "Kernel", fmt("%s ›", chain_is("on") ? kern_label() : "HiBy"), A_OPEN, S_KERNEL, 0)->vdyn = 1;
    if (cap("rom")) add_item("rom", L("ROM de ByOS", "ByOS ROM"), fmt("%s ›", rom), A_OPEN, S_ROM, 0)->vdyn = 1;
    if (cap("repair")) add_item("repair", L("Reparar", "Repair"), "›", A_OPEN, S_REPAIR, 0);
    if (cap("status")) add_item("status", L("Estado", "Status"), "›", A_OPEN, S_STATUS, 0);
    if (cap("log")) add_item("log", L("Registro de arranques", "Start log"), "›", A_OPEN, S_LOG, 0);
    hint(L("Rueda: mover · ▶‖: elegir\n◀◀: atrás · ▶▶: menú principal", "Wheel: move · ▶‖: choose\n◀◀: back · ▶▶: main menu"), 0);
}

static void build_status(void)
{
    const char *c = sv("chain"), *v;
    head("status", L("Estado", "Status"), 0, L("Lo que el recovery ve ahora", "What the recovery sees now"), 0);
    add_sec(L("SISTEMA", "SYSTEM"));
    add_kvd(L("ROM instalada", "Installed ROM"), has("rom") ? fmt("ByOS %s", sv("rom")) : "-", CL_PLAIN);
    v = sv("rom_verified");
    add_kv(L("Comprobación", "Check"), !*v ? "-" : *v == '1' ? L("comprobada", "verified") : L("sin comprobar", "not verified"), *v == '1' ? CL_OK : CL_PLAIN);
    v = sv("install_failed");
    add_kv(L("Última instalación", "Last install"), !*v ? "-" : *v == '1' ? L("fallida", "failed") : L("correcta", "good"), *v == '1' ? CL_BAD : CL_PLAIN);
    v = sv("hook");
    add_kv(L("Enganche de arranque", "Boot hook"), !*v ? "-" : *v == '1' ? L("presente", "present") : L("falta", "missing"), *v == '0' ? CL_BAD : CL_PLAIN);
    add_kvd(L("Fallos de arranque", "Failed starts"), sv("bootfail"), si("bootfail", 0) > 0 ? CL_BAD : CL_PLAIN);
    if (si("byos_off", 0)) add_kv("ByOS", L("desactivado", "turned off"), CL_BAD);

    add_sec("KERNEL");
    add_kv(L("En marcha", "Running"), "HiBy", CL_PLAIN);      /* the menu never runs on the ByOS kernel */
    add_kvd(L("Habitual", "Usual"), !strcmp(c, "on") ? fmt("%s (%s)", kern_label(), where_txt(sv("kernel_where"))) : *c ? "HiBy" : "-", CL_PLAIN);
    add_kv(L("Kernel de ByOS", "ByOS kernel"),
           !strcmp(c, "on") ? L("activado", "on") : !strcmp(c, "off") ? L("desactivado", "off") :
           !strcmp(c, "dormant") ? L("en pausa", "paused") : !strcmp(c, "blocked") ? L("bloqueado por adb", "locked by adb") :
           !strcmp(c, "none") ? L("sin instalar", "not installed") : "-", !strcmp(c, "dormant") ? CL_BAD : CL_PLAIN);
    add_kvd(L("Arranques sin confirmar", "Unconfirmed starts"), of_n("tries", "tries_max", 2), si("tries", 0) > 0 ? CL_BAD : CL_PLAIN);
    v = sv("kernel_hash");
    add_kv(L("Huella de la imagen", "Image hash"), !strcmp(v, "ok") ? L("correcta", "matches") : !strcmp(v, "bad") ? L("incorrecta", "does not match") :
           !strcmp(v, "checking") ? L("comprobando…", "checking…") : "-", !strcmp(v, "ok") ? CL_OK : !strcmp(v, "bad") ? CL_BAD : CL_PLAIN);
    add_kvd(L("Memoria comprimida", "Compressed memory"), !has("zram_mb") ? "-" : si("zram_mb", 0) ? fmt("%d MB", si("zram_mb", 0)) : L("desactivada", "off"), CL_PLAIN);

    add_sec(L("APARATO", "PLAYER"));
    add_kvd(L("Memoria interna libre", "Free internal storage"), has("free_kb") ? mb(si("free_kb", 0)) : "-", CL_PLAIN);
    v = sv("card");
    add_kv(L("Tarjeta", "Card"), !*v ? "-" : *v == '1' ? L("montada", "mounted") : L("sin tarjeta", "no card"), CL_PLAIN);
    add_kvd(L("Batería", "Battery"), si("battery", 999) <= 100 ? fmt("%d %%", si("battery", 0)) : "-", CL_PLAIN);
    v = sv("usb");
    add_kv(L("Alimentación USB", "USB power"), !*v ? "-" : *v == '1' ? L("conectada", "connected") : L("no", "no"), CL_PLAIN);

    add_sec("RECOVERY");
    add_kvd(L("Versión", "Version"), sv("rec_version"), CL_PLAIN);
    add_kv(L("Entrada", "Entry"), g.reason == RS_KEY ? L("tecla ◀◀ al encender", "◀◀ key at power-on") : g.reason == RS_AUTO ? L("automática", "automatic") :
           g.reason == RS_TRIAL ? L("tras una prueba", "after a trial") : L("marca de un solo uso", "one-shot marker"), CL_PLAIN);
    add_kvd(L("Cierres sin decisión", "Runs with no decision"), of_n("unclean", "unclean_max", 2), si("unclean", 0) > 0 ? CL_BAD : CL_PLAIN);
    add_kvd(L("Apagados con el menú", "Power-offs in the menu"), of_n("resets", "resets_max", 4), si("resets", 0) > 0 ? CL_BAD : CL_PLAIN);
    if (si("key_stuck", 0) > 0) add_kvd(L("Tecla ◀◀ atascada", "◀◀ key stuck"), fmt(L("%d veces", "%d times"), si("key_stuck", 0)), CL_BAD);
    if (g.dry) add_kv(L("Simulacro", "Dry run"), L("sí", "yes"), CL_PLAIN);
    hint(HINT_READ, 0);
}

/* The scripts write their logs in English. The lines a person meets most are shown short and
 * in the menu's language; any other line is shown as it is. */
static const char *log_text(const char *t, int *cls)
{
    static const struct { const char *pre; int cls; const char *es, *en; } M[] = {
        /* at most 25 characters: one line beside the date */
        { "ByOS kernel confirmed", CL_OK, "kernel de ByOS confirmado", "ByOS kernel confirmed" },
        { "ByOS kernel NOT confirmed", CL_BAD, "kernel ByOS sin confirmar", "ByOS kernel not confirmed" },
        { "previous-song key held", CL_PLAIN, "tecla ◀◀: kernel de HiBy", "◀◀ key: HiBy's kernel" },
        { "the module refused", CL_BAD, "módulo: imagen rechazada", "module: image refused" },
        { "no image", CL_BAD, "sin imagen del kernel", "no kernel image" },
        { "not installed", CL_PLAIN, "kernel ByOS sin instalar", "ByOS kernel not installed" },
        { "zram: off", CL_PLAIN, "memoria comprimida: no", "compressed memory: off" },
        { "recovery: this start stays on HiBy", CL_PLAIN, "recovery: kernel de HiBy", "recovery: HiBy's kernel" },
        { "recovery: HiBy's kernel for this", CL_PLAIN, "recovery: kernel de HiBy", "recovery: HiBy's kernel" },
        { "recovery: opened (key)", CL_PLAIN, "recovery: con la tecla", "recovery: with the key" },
        { "recovery: opened (auto)", CL_BAD, "recovery: se abrió solo", "recovery: by itself" },
        { "recovery: opened (trial)", CL_PLAIN, "recovery: tras la prueba", "recovery: after the trial" },
        { "recovery: opened (once)", CL_PLAIN, "recovery: con la marca", "recovery: one-shot marker" },
        { "recovery: normal start", CL_PLAIN, "recovery: arranque normal", "recovery: normal start" },
        { "recovery: nobody chose", CL_PLAIN, "recovery: nadie eligió", "recovery: nobody chose" },
        { "recovery: restarting", CL_PLAIN, "recovery: reinicio", "recovery: restart" },
        { "recovery: no 8 MiB block", CL_PLAIN, "reinicio: memoria partida", "restart: memory in pieces" },
        { "recovery: the restart did not", CL_BAD, "el reinicio no llegó", "the restart did not come" },
        { "recovery: the player was switched", CL_BAD, "apagado con el menú", "power-off in the menu" },
        { "recovery: the menu ended with no", CL_BAD, "recovery: fallo del menú", "recovery: menu failure" },
        { "recovery: the previous-song key", CL_BAD, "tecla ◀◀ atascada", "◀◀ key stuck" },
        { "recovery: home layout reset", CL_OK, "diseño restablecido", "home layout reset" },
        { "recovery: failure counters", CL_OK, "fallos olvidados", "failures forgotten" },
        { "recovery: log saved", CL_OK, "registro en la tarjeta", "log saved to the card" },
        { "recovery: the ByOS kernel is off", CL_PLAIN, "siempre kernel de HiBy", "always HiBy's kernel" },
        { "recovery: the ByOS kernel is on", CL_PLAIN, "kernel de ByOS activado", "ByOS kernel turned on" },
    };
    const char *p;
    int a = 0, b = 0;
    *cls = CL_PLAIN;
    for (size_t i = 0; i < sizeof M / sizeof M[0]; i++)
        if (!strncmp(t, M[i].pre, strlen(M[i].pre))) { *cls = M[i].cls; return L(M[i].es, M[i].en); }
    if (!strncmp(t, "starting ", 9) && (p = strstr(t, "(attempt ")) && sscanf(p, "(attempt %d of %d", &a, &b) == 2)
        return fmt(L("kernel: intento %d de %d", "kernel: attempt %d of %d"), a, b);
    if (!strncmp(t, "zram: ", 6) && (p = strstr(t, " kB of swap (")) && sscanf(p, " kB of swap (%d MB", &a) == 1)
        return fmt(L("memoria comprimida: %d MB", "compressed memory: %d MB"), a);
    if (strstr(t, "does not match SHA256SUMS")) { *cls = CL_BAD; return L("huella incorrecta", "hash mismatch"); }
    if (strstr(t, "were not confirmed: staying")) { *cls = CL_BAD; return L("kernel ByOS en pausa", "ByOS kernel paused"); }
    /* the ones that name a version or an image */
    {
        static char n[80], n2[80];
        const char *u = !strncmp(t, "recovery: ", 10) ? t + 10 : t;
        int k = 0;
        if (sscanf(u, "trial of %79[^:]: %n", n, &k) == 1 && k) {
            const char *x = u + k;
            if (!strncmp(x, "ok", 2)) { *cls = CL_OK; return fmt(L("%s: prueba correcta", "%s: the trial went well"), n); }
            if (!strncmp(x, "starting", 8)) return fmt(L("%s: empieza la prueba", "%s: the trial starts"), n);
            if (!strncmp(x, "ready", 5)) return fmt(L("%s: lista para probar", "%s: ready for the trial"), n);
            if (!strncmp(x, "over", 4)) return fmt(L("%s: fin de la prueba", "%s: end of the trial"), n);
            *cls = CL_BAD;
            return fmt(L("%s: la prueba no fue bien", "%s: the trial went wrong"), n);
        }
        if (sscanf(u, "usual kernel: %79s -> %79s", n, n2) == 2) { *cls = CL_OK; return fmt(L("kernel habitual: %s", "usual kernel: %s"), n2); }
        if (sscanf(u, "installing ByOS %79s", n) == 1) return fmt(L("instalando ByOS %s", "installing ByOS %s"), n);
        if (sscanf(u, "ByOS %79s %79s", n, n2) == 2 && !strcmp(n2, "installed")) { *cls = CL_OK; return fmt(L("ByOS %s instalado", "ByOS %s installed"), n); }
        if (sscanf(u, "ByOS %79s %79s", n, n2) == 2 && !strcmp(n2, "not")) { *cls = CL_BAD; return fmt(L("ByOS %s sin instalar", "ByOS %s not installed"), n); }
        if (sscanf(u, "verify: ByOS %79s is", n) == 1) { *cls = CL_OK; return fmt(L("ByOS %s comprobado", "ByOS %s verified"), n); }
        if (sscanf(u, "compressed memory: %d MB", &a) == 1) return a ? fmt(L("memoria comprimida: %d MB", "compressed memory: %d MB"), a) : L("memoria comprimida: no", "compressed memory: off");
    }
    return t;
}
static void build_log(void)
{
    head("log", L("Registro de arranques", "Start log"), 0, L("Del más reciente al más antiguo", "Newest first"), 0);
    if (cap("savelog")) {
        struct row *r = add_item("savelog", L("Guardar el registro en la tarjeta", "Save the log to the card"), "", A_DO, X_SAVELOG, 0);
        r->wide = 1;
        if (!si("card", 0)) { r->off = 1; scpy(r->value, sizeof r->value, L("sin tarjeta", "no card")); }
    }
    for (int i = 0; i < g.nlog; i++) {
        const char *s = g.logl[i], *t = s;
        int cls = CL_PLAIN, mo, d, h, mi;
        struct row *r;
        /* "2026-12-24 18:05:30 [34.90] text" -> "24-12 18:05  text" */
        if (strlen(s) > 20 && s[4] == '-' && s[7] == '-' && s[10] == ' ' && sscanf(s + 5, "%2d-%2d %2d:%2d", &mo, &d, &h, &mi) == 4) {
            t = s + 19;
            while (*t == ' ') t++;
            if (*t == '[') { const char *e = strchr(t, ']'); if (e) { t = e + 1; while (*t == ' ') t++; } }
            r = add_info(CL_PLAIN, 1, fmt("%02d-%02d %02d:%02d  %s", d, mo, h, mi, log_text(t, &cls)));
            r->hang = 13;
        } else r = add_info(CL_PLAIN, 1, log_text(s, &cls));
        r->cls = (unsigned char)cls;
    }
    if (!g.nlog) add_info(CL_PLAIN, 0, L("El registro está vacío.", "The log is empty."));
    hint(HINT_READ, 0);
}

static void build_kernel(void)
{
    const char *c = sv("chain"), *h = sv("kernel_hash");
    int any = 0;
    head("kernel", "Kernel", 0, L("Se carga en RAM en cada arranque", "Loaded into RAM at every start"), 0);
    if (!strcmp(c, "none")) add_info(CL_PLAIN, 0, L("El kernel de ByOS no está instalado.", "The ByOS kernel is not installed."));
    else if (!strcmp(c, "on"))
        add_info(!strcmp(h, "ok") ? CL_OK : !strcmp(h, "bad") ? CL_BAD : CL_PLAIN, 1,
                 fmt(L("Habitual: %s, %s. %s", "Usual: %s, %s. %s"), kern_label(), where_txt(sv("kernel_where")),
                     !strcmp(h, "ok") ? L("Huella correcta.", "Hash matches.") : !strcmp(h, "bad") ? L("Huella incorrecta: no arrancará.", "Hash mismatch: it will not start.") :
                     !strcmp(h, "checking") ? L("Comprobando la huella…", "Checking the hash…") : ""));
    else if (!strcmp(c, "dormant"))
        add_info(CL_BAD, 1, fmt(L("En pausa: %s no se confirmó en %d arranques. Sigue el kernel de HiBy.", "Paused: %s was not confirmed in %d starts. HiBy's kernel stays."), kern_label(), si("tries", 2)));
    else if (!strcmp(c, "blocked"))
        add_info(CL_PLAIN, 0, L("Habitual: kernel de HiBy, sin memoria comprimida. Bloqueado por adb.", "Usual: HiBy's kernel, no compressed memory. Locked by adb."));
    else add_info(CL_PLAIN, 0, L("Habitual: kernel de HiBy, sin memoria comprimida.", "Usual: HiBy's kernel, no compressed memory."));

    if (cap("kimages")) {
        add_sec(L("IMÁGENES ENCONTRADAS", "IMAGES FOUND"));
        for (int i = 0; i < g.nk; i++) {
            struct kimg *k = &g.kimg[i];
            struct row *r = add_item(fmt("img:%s", k->label), k->label, "", A_OPEN, S_KIMG, k->label);
            r->ldyn = 1;
            if (!strcmp(k->hash, "unauth")) { r->off = 1; scpy(r->value, sizeof r->value, L("no autorizada", "not authorised")); }
            else if (!strcmp(k->hash, "bad")) scpy(r->value, sizeof r->value, L("huella incorrecta ›", "hash mismatch ›"));
            else scpy(r->value, sizeof r->value, fmt("%s ›", where_txt(k->where)));
        }
        if (!g.nk) add_info(CL_PLAIN, 0, L("No hay ninguna imagen.", "There is no image."));
        if (has("card") && !si("card", 0)) add_info(CL_PLAIN, 0, L("Sin tarjeta: solo se ven las imágenes de la memoria interna.", "No card: only the images in internal storage are shown."));
    }
    any = cap("zram") || cap("hibyalways") || (cap("kprev") && has("prev_kernel"));
    if (any) add_sec(L("OPCIONES", "OPTIONS"));
    if (cap("zram")) {
        static const int SZ[5] = { 0, 16, 24, 32, 48 };      /* the sizes Settings offers */
        int cur = si("zram_mb", 24), nx = SZ[0];
        for (int i = 0; i < 5; i++) if (SZ[i] == cur) nx = SZ[(i + 1) % 5];
        struct row *r = add_item("zram", L("Memoria comprimida (zram)", "Compressed memory (zram)"), cur ? fmt("%d MB", cur) : L("Desactivada", "Off"), A_DO, X_ZRAM, fmt("%d", nx));
        r->off = strcmp(c, "on") != 0;
        r->hint = L("Se guarda ahora y se aplica en el siguiente arranque del kernel de ByOS.", "Saved now; it applies at the next start of the ByOS kernel.");
    }
    if (cap("hibyalways")) {
        int on = !strcmp(c, "on") || !strcmp(c, "dormant");
        struct row *r = add_item("hibyalways", L("Usar siempre el kernel de HiBy", "Always use HiBy's kernel"), on ? "No" : L("Sí", "Yes"), A_DO, X_HIBYALWAYS, on ? "on" : "off");
        r->wide = 1;
        if (!strcmp(c, "blocked") || !strcmp(c, "none")) { r->off = 1; scpy(r->value, sizeof r->value, !strcmp(c, "none") ? "-" : L("Bloqueado por adb", "Locked by adb")); }
        r->hint = L("Sí: el kernel de ByOS no se carga y no hay memoria comprimida.", "Yes: the ByOS kernel is not loaded and there is no compressed memory.");
    }
    if (cap("kprev") && has("prev_kernel")) add_item("kprev", L("Volver al kernel anterior", "Back to the previous kernel"), sv("prev_kernel"), A_ASK, X_KPREV, sv("prev_kernel"))->vdyn = 1;
    hint(cap("ktrial") ? L("Un kernel nuevo se prueba 3 minutos antes de quedarse.", "A new kernel is tried for 3 minutes before it stays.") : HINT_BACK, 0);
}

static int nav_pop(void);
static void build(void);
static void build_kimg(const char *label)
{
    struct kimg *k = kimg_of(label);
    int usual, ok;
    if (!k) { nav_pop(); return; }             /* the image left the list (card pulled out) */
    usual = chain_is("on") && !strcmp(sv("kernel"), k->label);
    ok = !strcmp(k->hash, "ok");
    head("kimg", k->label, 1, L("Imagen de kernel", "Kernel image"), 0);
    add_info(CL_PLAIN, 1, fmt(L("Tamaño %s · en la %s", "Size %s · on %s"), mb(k->kb), !strcmp(k->where, "sd") ? L("tarjeta", "the card") : L("memoria interna", "internal storage")));
    if (ok) add_info(CL_OK, 0, L("Huella correcta", "Hash matches"));
    else if (!strcmp(k->hash, "bad")) add_info(CL_BAD, 0, L("La huella no coincide con la lista: no se puede arrancar.", "The hash does not match the list: it cannot be started."));
    else if (!strcmp(k->hash, "unauth")) add_info(CL_BAD, 0, L("No autorizada: su huella no está en la lista interna.", "Not authorised: its hash is not in the internal list."));
    else add_info(CL_PLAIN, 0, L("Comprobando la huella…", "Checking the hash…"));
    if (!strcmp(k->trial, "ok")) add_info(CL_OK, 0, L("Última prueba: arrancó bien.", "Last trial: it started well."));
    else if (!strcmp(k->trial, "failed")) add_info(CL_BAD, 0, L("Última prueba: el reproductor no llegó a quedarse arriba.", "Last trial: the player did not stay up."));
    else if (!strcmp(k->trial, "unconfirmed")) add_info(CL_BAD, 0, L("Última prueba: no llegó a confirmarse.", "Last trial: it was never confirmed."));
    else if (!strcmp(k->trial, "refused")) add_info(CL_BAD, 0, L("Última prueba: el módulo rechazó la imagen.", "Last trial: the module refused the image."));
    if (usual) add_info(CL_PLAIN, 0, L("Es el kernel habitual.", "It is the usual kernel."));
    if (ok && !usual) {
        int dl = strstr(k->flags, "dl") != 0, tried = !strcmp(k->trial, "ok");
        /* without the deadline patch nothing would bring the player back from a kernel that
         * sleeps or switches off, so such an image is never offered for a trial */
        if (!dl) add_info(CL_PLAIN, 0, L("Sin plazo de vuelta: no se puede probar desde aquí.", "No come-back deadline: it cannot be tried from here."));
        if (dl && cap("ktrial")) add_item("ktrial", L("Probar 3 minutos", "Try for 3 minutes"), L("vuelve solo siempre", "always comes back"), A_ASK, X_KTRIAL, k->label)->gap = 6;
        if ((dl || tried) && cap("kalways")) add_item("kalways", L("Usar siempre", "Always use"), tried ? L("ya probado", "already tried") : L("tras probarlo", "after a trial"), A_ASK, X_KALWAYS, k->label);
    }
    hint(HINT_BACK, 0);
}

static void build_trial(void)
{
    const char *lab = dash(sv("trial_label")), *res = sv("trial_result");
    int ok = !strcmp(res, "ok");
    head("trial", fmt(L("Prueba de %s", "Trial of %s"), lab), 1, L("Resultado de la prueba", "Result of the trial"), 0);
    if (ok) add_info(CL_OK, 0, L("Arrancó bien: el reproductor estuvo arriba 30 s seguidos.", "It started well: the player stayed up for 30 s in a row."));
    else if (!strcmp(res, "failed")) add_info(CL_BAD, 0, L("No se confirmó: el reproductor no llegó a quedarse arriba.", "Not confirmed: the player did not stay up."));
    else if (!strcmp(res, "refused")) add_info(CL_BAD, 0, L("El módulo rechazó la imagen: no llegó a arrancar.", "The module refused the image: it never started."));
    else add_info(CL_BAD, 0, L("No se confirmó: el kernel no llegó a arrancar o se reinició antes.", "Not confirmed: the kernel never came up, or it restarted first."));
    if (has("trial_text")) add_info(CL_PLAIN, 1, pick(sv("trial_text")));
    add_info(CL_PLAIN, 1, chain_is("on") ? fmt(L("El kernel habitual sigue siendo %s.", "The usual kernel is still %s."), kern_label())
                                         : L("El kernel habitual sigue siendo el de HiBy.", "The usual kernel is still HiBy's."));
    if (ok && cap("kalways")) add_item("kalways", L("Usar siempre", "Always use"), lab, A_ASK, X_KALWAYS, lab)->vdyn = 1;
    if (cap("boot")) add_item("continue", chain_is("on") ? fmt(L("Seguir con %s", "Go on with %s"), kern_label()) : L("Seguir con el kernel de HiBy", "Go on with HiBy's kernel"), "", A_BOOT, 0, 0)->ldyn = 1;
    hint(L("Rueda: mover · ▶‖: elegir\n◀◀ o ▶▶: menú principal", "Wheel: move · ▶‖: choose\n◀◀ or ▶▶: main menu"), 0);
}

static void build_rom(void)
{
    int card = si("card", 0);
    head("rom", L("ROM de ByOS", "ByOS ROM"), 0, L("Versiones para instalar o volver atrás", "Versions to install or go back to"), 0);
    if (si("byos_off", 0)) add_info(CL_BAD, 0, L("ByOS está desactivado: arranca la interfaz de HiBy.", "ByOS is turned off: HiBy's interface starts."));
    if (has("rom")) add_info(si("rom_verified", 0) ? CL_OK : CL_PLAIN, 1, fmt(L("Instalada: ByOS %s (%s)", "Installed: ByOS %s (%s)"), sv("rom"),
                             si("rom_verified", 0) ? L("comprobada", "verified") : L("sin comprobar", "not verified")));
    else add_info(CL_BAD, 0, L("No hay ninguna versión de ByOS instalada.", "No version of ByOS is installed."));
    add_sec(L("VERSIONES EN LA TARJETA", "VERSIONS ON THE CARD"));
    if (!has("card")) add_info(CL_PLAIN, 0, L("Leyendo la tarjeta…", "Reading the card…"));
    else if (!card) add_info(CL_PLAIN, 0, L("Sin tarjeta", "No card"));
    else if (!g.nr) add_info(CL_PLAIN, 0, L("No hay ninguna versión en la tarjeta.", "There is no version on the card."));
    else for (int i = 0; i < g.nr; i++)
        add_item(fmt("rom:%s", g.rimg[i].dir), fmt("ByOS %s", g.rimg[i].ver),
                 !strcmp(g.rimg[i].state, "installed") ? L("instalada ›", "installed ›") : L("disponible ›", "available ›"), A_OPEN, S_RIMG, g.rimg[i].dir)->ldyn = 1;
    if (cap("fullos")) add_item("fullos", L("Sistema ByOS completo", "Full ByOS system"), L("en desarrollo", "in development"), A_NONE, 0, 0)->off = 1;
    if (cap("verify") || cap("byosoff")) add_sec(L("OPCIONES", "OPTIONS"));
    if (cap("verify")) {
        struct row *r = add_item("verify", L("Comprobar la instalación", "Check the installation"), "", A_DO, X_VERIFY, 0);
        if (!card) { r->off = 1; scpy(r->value, sizeof r->value, L("sin tarjeta", "no card")); }
    }
    if (cap("byosoff")) {
        if (si("byos_off", 0)) add_item("byoson", L("Activar ByOS", "Turn ByOS on"), "", A_ASK, X_BYOSON, 0);
        else add_item("byosoff", L("Desactivar ByOS (interfaz de HiBy)", "Turn ByOS off (HiBy's interface)"), "", A_ASK, X_BYOSOFF, 0);
    }
    hint(has("free_kb") ? fmt(L("Libre en memoria interna: %s", "Free internal storage: %s"), mb(si("free_kb", 0))) : HINT_BACK, 1);
}

static void build_rimg(const char *dir)
{
    struct rimg *r = rimg_of(dir);
    int cur;
    if (!r) { nav_pop(); return; }
    cur = !strcmp(r->state, "installed");
    head("rimg", fmt("ByOS %s", r->ver), 1, cur ? L("Versión instalada", "Installed version") : L("Versión en la tarjeta", "Version on the card"), 0);
    add_info(CL_PLAIN, 1, fmt(L("%d ficheros · %s", "%d files · %s"), r->files, r->dir));
    /* the installer of a version older than MINREV_ROM does not start the kernel's script, and the recovery with it:
     * going back to such a version would close the door that leads here */
    if (!cur && r->rev < MINREV_ROM) {
        add_info(CL_BAD, 0, L("Es anterior al recovery: con ella instalada, este menú no se podría abrir.", "It is older than the recovery: with it installed this menu could not be opened."));
        hint(HINT_BACK, 0);
        return;
    }
    add_info(CL_PLAIN, 0, L("El paquete se comprueba entero antes de instalar.", "The whole package is checked before it is installed."));
    if (cur && cap("rreinstall")) add_item("rreinstall", L("Reinstalar esta versión", "Reinstall this version"), "", A_ASK, X_RREINSTALL, r->dir)->gap = 6;
    if (!cur && cap("rinstall")) add_item("rinstall", L("Instalar esta versión", "Install this version"), "", A_ASK, X_RINSTALL, r->dir)->gap = 6;
    hint(HINT_BACK, 0);
}

static void build_repair(void)
{
    struct row *r;
    head("repair", L("Reparar", "Repair"), 0, L("Nada de aquí borra tu música", "Nothing here deletes your music"), 0);
    if (cap("verify")) {
        r = add_item("verify", L("Comprobar los ficheros de ByOS", "Check the ByOS files"), "", A_DO, X_VERIFY, 0);
        r->wide = 1;
        if (!si("card", 0)) { r->off = 1; scpy(r->value, sizeof r->value, L("sin tarjeta", "no card")); }
    }
    if (cap("hibyui")) add_item("hibyui", L("Arrancar con la interfaz de HiBy", "Start with HiBy's interface"), L("una vez", "once"), A_ASK, X_HIBYUI, 0)->wide = 1;
    if (cap("clean")) add_item("clean", L("Liberar espacio interno", "Free internal storage"), has("free_kb") ? fmt(L("%s libres", "%s free"), mb(si("free_kb", 0))) : "", A_ASK, X_CLEAN, 0)->vdyn = 1;
    if (cap("layout")) add_item("layout", L("Restablecer el diseño del inicio", "Reset the home layout"), "", A_ASK, X_LAYOUT, 0);
    if (cap("forget")) add_item("forget", L("Olvidar los fallos de arranque", "Forget the failed starts"), of_n("tries", "tries_max", 2), A_ASK, X_FORGET, 0)->vdyn = 1;
    hint(HINT_BACK, 0);
}

/* Cancel is always the first row and the selected one: a stray press of "play" starts nothing. */
static void build_confirm(int x, const char *arg)
{
    const char *title = "", *yes = "";
    struct kimg *k = kimg_of(arg);
    struct rimg *ri = rimg_of(arg);
    const char *ver = ri ? ri->ver : arg;
    int tdyn = 0, can = 1;
    struct row *r;
#define P(cls, dyn, s) (add_info(cls, dyn, s)->gap = 4)
    const char *id = fmt("confirm-%s", ACT_NAME[x]);
    scpy(g.scr.id, sizeof g.scr.id, id);                  /* fit messages name the screen */
    switch (x) {
    case X_KTRIAL:
        title = fmt(L("Probar %s", "Try %s"), arg); tdyn = 1; yes = L("Probar", "Try it");
        P(CL_PLAIN, 0, L("El aparato arranca con este kernel unos tres minutos y después se reinicia solo con el habitual, haya ido bien o no.",
                         "The player starts with this kernel for about three minutes and then restarts by itself with the usual one, whether it went well or not."));
        P(CL_PLAIN, 0, L("El resultado se enseña en el siguiente arranque. La flash no se toca.", "The result is shown at the next start. The flash is never written."));
        break;
    case X_KALWAYS:
        title = fmt(L("Usar siempre %s", "Always use %s"), arg); tdyn = 1; yes = L("Aceptar", "Accept");
        if (k && !strcmp(k->trial, "ok")) P(CL_PLAIN, 0, L("Ya se probó y arrancó bien: queda como kernel habitual desde el siguiente arranque.", "It was tried and it started well: it becomes the usual kernel from the next start."));
        else P(CL_PLAIN, 0, L("Primero se prueba tres minutos. Si arranca bien queda como kernel habitual; si no, sigue el de ahora.",
                              "It is tried for three minutes first. If it starts well it becomes the usual kernel; if not, the current one stays."));
        if (k && !strcmp(k->where, "sd")) P(CL_PLAIN, 0, L("Se copia a la memoria interna. El kernel de ahora se guarda en la tarjeta, para poder volver.", "It is copied to internal storage. The current kernel is kept on the card, to be able to go back."));
        break;
    case X_KPREV:
        title = L("Volver al kernel anterior", "Back to the previous one"); yes = L("Volver", "Go back");
        P(CL_PLAIN, 1, fmt(L("El kernel habitual vuelve a ser %s y se olvidan los arranques sin confirmar.", "The usual kernel is %s again and the unconfirmed starts are forgotten."), arg));
        break;
    case X_RINSTALL: case X_RREINSTALL:
        title = fmt(x == X_RINSTALL ? L("Instalar %s", "Install %s") : L("Reinstalar %s", "Reinstall %s"), ver); tdyn = 1;
        yes = x == X_RINSTALL ? L("Instalar", "Install") : L("Reinstalar", "Reinstall");
        P(CL_PLAIN, 0, L("Se copian los ficheros de ByOS a la memoria interna y se comprueban uno a uno.", "The ByOS files are copied to internal storage and checked one by one."));
        if (x == X_RINSTALL) P(CL_PLAIN, 0, L("Si se corta la corriente, la instalación se repite sola en el siguiente arranque. Si hay un error, el recovery vuelve solo a la versión anterior, que sigue en la tarjeta.",
                                              "If power is lost, the install repeats by itself at the next start. On an error the recovery goes back by itself to the previous version, which stays on the card."));
        else P(CL_PLAIN, 0, L("Si se corta la corriente, se repite sola en el siguiente arranque.", "If power is lost, it repeats by itself at the next start."));
        P(CL_PLAIN, 0, L("Al terminar, el reproductor se reinicia.", "When it ends, the player restarts."));
        break;
    case X_HIBYUI:
        title = L("Interfaz de HiBy, una vez", "HiBy's interface, once"); yes = L("Arrancar", "Start");
        P(CL_PLAIN, 0, L("Este arranque usa la interfaz y el kernel de HiBy. No se instala ni se borra nada.", "This start uses HiBy's interface and kernel. Nothing is installed or deleted."));
        P(CL_PLAIN, 0, L("El siguiente arranque vuelve a ByOS.", "The next start goes back to ByOS."));
        break;
    case X_BYOSOFF:
        title = L("Desactivar ByOS", "Turn ByOS off"); yes = L("Desactivar", "Turn off");
        P(CL_PLAIN, 0, L("El aparato arrancará con la interfaz de HiBy hasta que lo vuelvas a activar aquí.", "The player will start with HiBy's interface until you turn ByOS on again here."));
        P(CL_PLAIN, 0, L("No se desinstala nada y la flash no se toca.", "Nothing is uninstalled and the flash is never written."));
        P(CL_PLAIN, 0, L("Para volver a este menú: mantén pulsada ◀◀ al encender.", "To come back to this menu: hold ◀◀ while switching on."));
        break;
    case X_BYOSON:
        title = L("Activar ByOS", "Turn ByOS on"); yes = L("Activar", "Turn on");
        P(CL_PLAIN, 0, L("El aparato vuelve a arrancar con ByOS. El kernel de ByOS se activa aparte, en Kernel.", "The player starts with ByOS again. The ByOS kernel is turned on separately, in Kernel."));
        break;
    case X_FORGET:
        title = L("Olvidar los fallos", "Forget the failures"); yes = L("Olvidar", "Forget");
        add_kvd(L("Kernel sin confirmar", "Unconfirmed kernel starts"), has("tries") ? sv("tries") : "-", CL_PLAIN);
        add_kvd(L("Fallos de arranque", "Failed starts"), sv("bootfail"), CL_PLAIN);
        add_kv(L("Instalación fallida", "Failed install"), !has("install_failed") ? "-" : si("install_failed", 0) ? L("sí", "yes") : L("no", "no"), CL_PLAIN);
        add_kv(L("Aviso automático", "Automatic notice"), !has("auto_shown") ? "-" : si("auto_shown", 0) ? L("ya enseñado", "already shown") : L("no", "no"), CL_PLAIN);
        add_kvd(L("Cierres sin decisión", "Runs with no decision"), has("unclean") ? sv("unclean") : "-", CL_PLAIN);
        P(CL_PLAIN, 0, L("Todo esto se pone a cero. El kernel de ByOS se vuelve a intentar en el siguiente arranque.", "All of these are set to zero. The ByOS kernel is tried again at the next start."));
        break;
    case X_LAYOUT:
        title = L("Restablecer el inicio", "Reset the home"); yes = L("Restablecer", "Reset");
        P(CL_PLAIN, 0, L("Vuelven el orden de los iconos, su tamaño, las columnas, el aspecto y el fondo de fábrica de ByOS.", "The icon order, icon size, columns, look and wallpaper go back to the ByOS defaults."));
        P(CL_PLAIN, 0, L("Los gestos, el idioma y lo demás no se tocan. Se guarda una copia del diseño actual.", "Gestures, language and the rest are not touched. A copy of the current layout is kept."));
        break;
    case X_CLEAN: {
        long total = 0;
        title = L("Liberar espacio interno", "Free internal storage"); yes = L("Borrar", "Delete");
        for (int i = 0; i < g.nclean; i++) { add_kvd(pick(g.clean[i].name), mb(g.clean[i].kb), CL_PLAIN); g.scr.r[g.scr.n - 1].ldyn = 1; total += g.clean[i].kb; }
        if (g.nclean) { add_kvd(L("Total", "Total"), mb(total), CL_OK); P(CL_PLAIN, 0, L("Solo se borra esto. Todo se vuelve a crear solo cuando hace falta.", "Only these are deleted. All of it is created again when it is needed.")); }
        else { P(CL_PLAIN, 0, L("No hay nada que borrar.", "There is nothing to delete.")); can = 0; }
        break; }
    default: break;
    }
#undef P
    if (g.dry && can) add_info(CL_OK, 0, L("Simulacro: solo se apunta lo que se haría.", "Dry run: it only logs what it would do."))->gap = 4;
    head(id, title, tdyn, L("Confirmar", "Confirm"), 0);
    r = add_item("cancel", can ? L("Cancelar", "Cancel") : L("Volver", "Back"), "", A_BACK, 0, 0);
    r->gap = 10;
    if (can) add_item("yes", yes, "", A_DO, x, arg);
    hint(L("◀◀: cancelar · ▶▶: menú principal", "◀◀: cancel · ▶▶: main menu"), 0);
}

static void build_notice(const char *what)
{
    (void)what;                                   /* one notice so far: no key device answered */
    head("notice-nokeys", L("Sin teclas", "No keys"), 0, "", 0);
    add_info(CL_BAD, 0, L("No se ha encontrado ninguna tecla: el menú no se puede usar.", "No key device was found: the menu cannot be used."));
    add_info(CL_PLAIN, 0, L("Sin teclas: arrancando…", "No keys: starting…"))->gap = 4;
}

/* The farewell frame. It stays in both pages of the screen until the boot animation or the
 * player draws again, so it says what happens next and that the recovery has ended. */
static void build_leave(const char *what)
{
    const char *rom = dash(sv("rom")), *id = fmt("leave-%s", what);
    if (!strcmp(what, "restart")) {
        head(id, L("Reiniciando", "Restarting"), 0, "", 0);
        add_info(CL_PLAIN, 0, L("El aparato se reinicia solo. No lo apagues.", "The player restarts by itself. Do not switch it off."));
        return;
    }
    if (!strcmp(what, "boot")) {
        head(id, L("Arrancando ByOS", "Starting ByOS"), 0, "", 0);
        add_info(CL_PLAIN, 1, chain_is("on") ? fmt("Kernel %s · ByOS %s", kern_label(), rom) : fmt(L("Kernel de HiBy · ByOS %s", "HiBy's kernel · ByOS %s"), rom));
    } else {
        head(id, L("Arrancando", "Starting"), 0, "", 0);
        if (!strcmp(what, "stuck")) add_info(CL_BAD, 0, L("La tecla ◀◀ sigue pulsada: el menú no se puede usar.", "The ◀◀ key is still held: the menu cannot be used."));
        if (!strcmp(what, "idle")) add_info(CL_PLAIN, 0, L("Nadie ha pulsado nada.", "No key was pressed."));
        if (!strcmp(what, "idle") && g.defboot) add_info(CL_PLAIN, 0, L("Sigue el arranque normal.", "The normal start goes on."));
        else add_info(CL_PLAIN, 0, L("Este arranque usa el kernel de HiBy. El siguiente vuelve a lo habitual.", "This start uses HiBy's kernel. The next one goes back to the usual."));
    }
    add_info(CL_PLAIN, 0, L("Aquí termina el recovery.", "The recovery ends here."))->gap = 4;
}

/* ---------------------------------------------------------------- progress
 * PLANS: the title and the steps of each action live here, in both languages, so that the PC
 * render checks that they fit and recovery.sh only has to say "plan NAME", "step N", "end". */
struct plan { const char *name; const char *title[2]; const char *steps[2][7]; const char *ok[2]; const char *bad[2]; };
static const struct plan PLANS[] = {
    { "verify", { "Comprobando ByOS", "Checking ByOS" },
      { { "Leyendo el paquete de la tarjeta", "Comparando los ficheros", "Comprobando los guiones del sistema" },
        { "Reading the package on the card", "Comparing the files", "Checking the system scripts" } },
      { "Los %s ficheros coinciden con la tarjeta.", "All %s files match the card." }, { "%s", "%s" } },
    { "clean", { "Liberando espacio", "Freeing space" },
      { { "Cachés de ByOS", "Volcados y copias de pruebas del kernel" }, { "ByOS caches", "Kernel test dumps and copies" } },
      { "Liberados %s.", "Freed %s." }, { "%s", "%s" } },
    { "layout", { "Restableciendo el inicio", "Resetting the home" },
      { { "Copia del diseño actual guardada", "Diseño de fábrica de ByOS puesto" }, { "Copy of the current layout saved", "ByOS default layout written" } },
      { "Hecho. Se verá en el siguiente arranque.", "Done. It shows at the next start." }, { "%s", "%s" } },
    { "savelog", { "Guardando el registro", "Saving the log" },
      { { "Escribiendo ByOS/logs/recovery.txt" }, { "Writing ByOS/logs/recovery.txt" } },
      { "Guardado en la tarjeta.", "Saved to the card." }, { "%s", "%s" } },
    { "forget", { "Olvidando los fallos", "Forgetting the failures" },
      { { "Contadores a cero" }, { "Counters set to zero" } },
      { "Hecho. El kernel de ByOS se vuelve a intentar en el siguiente arranque.", "Done. The ByOS kernel is tried again at the next start." }, { "%s", "%s" } },
    { "install", { "Instalando %s", "Installing %s" },
      { { "Comprobando el paquete de la tarjeta", "Comprobando el espacio libre", "Preparando las carpetas de la tarjeta", "Copiando los ficheros", "Comprobando lo instalado", "Guardando la versión" },
        { "Checking the package on the card", "Checking the free space", "Preparing the folders on the card", "Copying the files", "Checking what was installed", "Saving the version" } },
      { "ByOS %s instalado.", "ByOS %s installed." },
      { "No se ha instalado: %s", "Not installed: %s" } },
    { "reinstall", { "Reinstalando %s", "Reinstalling %s" },
      { { "Comprobando el paquete de la tarjeta", "Comprobando el espacio libre", "Copiando los ficheros", "Comprobando lo instalado", "Guardando la versión" },
        { "Checking the package on the card", "Checking the free space", "Copying the files", "Checking what was installed", "Saving the version" } },
      { "ByOS %s instalado.", "ByOS %s installed." },
      { "No se ha instalado: %s", "Not installed: %s" } },
    { "rollback", { "Volviendo a %s", "Going back to %s" },
      { { "Devolviendo las carpetas de la tarjeta", "Copiando los ficheros", "Comprobando lo instalado" },
        { "Putting the card folders back", "Copying the files", "Checking what was installed" } },
      { "Vuelve a estar instalado ByOS %s.", "ByOS %s is installed again." }, { "No se ha podido volver: %s", "Could not go back: %s" } },
    { "trialcheck", { "Preparando la prueba", "Preparing the trial" },
      { { "Comprobando la huella", "Copiando la imagen a la RAM" }, { "Checking the hash", "Copying the image to RAM" } },
      { "Todo listo. Arrancando la prueba.", "Ready. Starting the trial." }, { "No se puede probar: %s", "It cannot be tried: %s" } },
    { "kalways", { "Kernel habitual", "Usual kernel" },
      { { "Comprobando la prueba y la huella", "Guardando el kernel habitual" }, { "Checking the trial and the hash", "Saving the usual kernel" } },
      { "%s queda como kernel habitual.", "%s is now the usual kernel." }, { "No se ha cambiado: %s", "Not changed: %s" } },
    { "hibyui", { "Interfaz de HiBy", "HiBy's interface" },
      { { "Preparando el arranque sin ByOS" }, { "Preparing the start without ByOS" } },
      { "Listo. Arrancando con la interfaz de HiBy.", "Ready. Starting with HiBy's interface." }, { "No se ha podido preparar: %s", "Could not prepare it: %s" } },
    { "byos-off", { "Desactivando ByOS", "Turning ByOS off" },
      { { "Guardando la marca", "Desactivando el kernel de ByOS" }, { "Saving the marker", "Turning the ByOS kernel off" } },
      { "El siguiente arranque usa la interfaz de HiBy.", "The next start uses HiBy's interface." }, { "%s", "%s" } },
    { "byos-on", { "Activando ByOS", "Turning ByOS on" },
      { { "Quitando la marca" }, { "Removing the marker" } },
      { "El siguiente arranque vuelve a ByOS.", "The next start goes back to ByOS." }, { "%s", "%s" } },
};

/* a template with at most one %s, filled without trusting it as a printf format */
static const char *subst(const char *tpl, const char *arg)
{
    const char *p = strstr(tpl, "%s");
    if (!p) return tpl;
    return fmt("%.*s%s%s", (int)(p - tpl), tpl, arg, p + 2);
}
static void prog_line(char *s)
{
    char *a = strchr(s, ' ');
    if (a) { *a++ = 0; while (*a == ' ') a++; } else a = "";
    if (!strcmp(s, "plan")) {
        char *b = strchr(a, ' ');
        if (b) { *b++ = 0; scpy(g.pr.arg, sizeof g.pr.arg, b); }
        for (size_t i = 0; i < sizeof PLANS / sizeof PLANS[0]; i++) if (!strcmp(PLANS[i].name, a)) {
            const struct plan *p = &PLANS[i];
            g.pr.plan = p; g.pr.nsteps = 0;
            scpy(g.pr.title, sizeof g.pr.title, subst(p->title[g.lang], g.pr.arg));
            for (int k = 0; k < 7 && p->steps[g.lang][k]; k++) scpy(g.pr.steps[g.pr.nsteps++], sizeof g.pr.steps[0], p->steps[g.lang][k]);
        }
    } else if (!strcmp(s, "title")) scpy(g.pr.title, sizeof g.pr.title, pick(a));
    else if (!strcmp(s, "add")) { if (g.pr.nsteps < 12) scpy(g.pr.steps[g.pr.nsteps++], sizeof g.pr.steps[0], pick(a)); }
    else if (!strcmp(s, "step")) g.pr.cur = atoi(a);
    else if (!strcmp(s, "note")) scpy(g.pr.note, sizeof g.pr.note, pick(a));
    else if (!strcmp(s, "end")) {
        char *b = strchr(a, ' ');
        if (b) { *b++ = 0; scpy(g.pr.endtext, sizeof g.pr.endtext, pick(b)); }
        g.pr.end = !strcmp(a, "ok") ? END_OK : !strcmp(a, "restart") ? END_RESTART : END_FAIL;
    }
}
/* reads what was appended since the last time; only whole lines. Returns the lines taken. */
static int prog_read(void)
{
    static char b[4096];
    int fd = open(g.prog, O_RDONLY | O_CLOEXEC), n, lines = 0;
    if (fd < 0) return 0;
    while ((n = (int)pread(fd, b, sizeof b - 1, g.pr.off)) > 0) {
        char *s = b, *nl;
        b[n] = 0;
        while ((nl = strchr(s, '\n'))) { *nl = 0; if (*chomp(s)) { prog_line(s); lines++; } s = nl + 1; }
        if (s == b && n < (int)sizeof b - 1) break;       /* a line still being written */
        if (s == b) s = b + n;                             /* a line longer than the buffer: skip it */
        g.pr.off += s - b;
    }
    close(fd);
    return lines;
}
static void build_progress(void)
{
    const struct plan *p = g.pr.plan;
    int done = g.pr.end == END_OK || g.pr.end == END_RESTART ? g.pr.nsteps : g.pr.cur > 0 ? g.pr.cur - 1 : 0;
    struct row *r;
    head("progress", g.pr.title[0] ? g.pr.title : L("Trabajando", "Working"), 1,
         g.pr.end == END_NONE ? L("No apagues el aparato", "Do not switch the player off") : g.pr.end == END_OK ? L("Terminado", "Finished") :
         g.pr.end == END_RESTART ? L("Hace falta reiniciar", "A restart is needed") : L("No se ha completado", "Not completed"), 0);
    for (int i = 0; i < g.pr.nsteps; i++) {
        r = add_row(R_STEP);
        r->cls = (unsigned char)(i < done ? ST_DONE : i == done && g.pr.end == END_NONE ? ST_NOW : ST_TODO);
        r->ldyn = (unsigned char)(p == 0);
        scpy(r->label, sizeof r->label, g.pr.steps[i]);
    }
    r = add_row(R_BAR);
    r->sub = (unsigned char)(g.pr.nsteps ? done * 100 / g.pr.nsteps : g.pr.end ? 100 : 0);
    if (g.pr.note[0] && g.pr.end == END_NONE) add_info(CL_PLAIN, 1, g.pr.note);
    if (g.pr.end) {
        const char *tpl = !p ? "%s" : g.pr.end == END_FAIL ? p->bad[g.lang] : p->ok[g.lang];
        int cls = g.pr.end == END_FAIL ? CL_BAD : CL_OK;
        if (g.pr.end == END_RESTART) {
            add_info(CL_OK, 1, g.pr.endtext[0] ? g.pr.endtext : L("Hecho.", "Done."));
            add_info(CL_PLAIN, 0, L("El reproductor se reinicia para empezar con la memoria limpia.", "The player restarts, to begin with clean memory."))->gap = 4;
        } else if (strstr(tpl, "%s")) add_info(cls, 1, subst(tpl, g.pr.endtext[0] ? g.pr.endtext : g.pr.arg[0] ? g.pr.arg : "-"));
        else { add_info(cls, 0, tpl); if (g.pr.endtext[0]) add_info(CL_PLAIN, 1, g.pr.endtext)->gap = 4; }
        if (g.pr.end == END_RESTART) add_item("restart", L("Reiniciar", "Restart"), "", A_RESTART, 0, 0)->gap = 10;
        else add_item("back", L("Volver al menú", "Back to the menu"), "", A_MENU, 0, 0)->gap = 10;
        hint(g.pr.end == END_RESTART ? L("▶‖: reiniciar", "▶‖: restart") : L("▶‖: volver al menú", "▶‖: back to the menu"), 0);
    }
}

/* ================================================================ layout */
#define ITEM_H 30
#define ITEM_H2 46
#define LINE_H 18
static void layout(void)
{
    struct screen *s = &g.scr;
    int y = 0, cut;
    char t[420];
    if (u8len(s->title) > TITLE_COLS) {
        /* a title that does not fit in the big font: a name (version, label) falls back to the
         * small bold one; a fixed text that long is a mistake of ours */
        if (!s->tdyn) fit_err("title", s->title);
        if (elide(t, sizeof t, s->title, COLS)) { if (s->tdyn) g.elided++; scpy(s->title, sizeof s->title, t); }
    }
    if (elide(t, sizeof t, s->sub, COLS)) { if (s->sdyn) g.elided++; else fit_err("subtitle", s->sub); scpy(s->sub, sizeof s->sub, t); }
    if (wrap(s->hint, COLS, 0, 2, &cut), cut) { if (s->hdyn) g.elided++; else fit_err("hint", s->hint); }
    for (int i = 0; i < s->n; i++) {
        struct row *r = &s->r[i];
        int ll = u8len(r->label), vl = u8len(r->value);
        y += r->gap;
        r->y = (short)y;
        switch (r->kind) {
        case R_ITEM: case R_KV:
            r->two = 0;
            if (ll + (vl ? 2 + vl : 0) > COLS) {
                /* label and value do not share a line: the value goes below. For two fixed
                 * texts that is a mistake of ours unless the row was written for two lines, and
                 * only run-time text (a version name, a label) may be shortened */
                r->two = vl > 0;
                if (vl > 0 && !r->ldyn && !r->vdyn && !r->wide) fit_err("label+value", fmt("%s  %s", r->label, r->value));
                if (elide(t, sizeof t, r->label, COLS)) { if (r->ldyn) g.elided++; else fit_err("label", r->label); scpy(r->label, sizeof r->label, t); }
                if (elide(t, sizeof t, r->value, COLS)) { if (r->vdyn) g.elided++; else fit_err("value", r->value); scpy(r->value, sizeof r->value, t); }
            }
            if (r->hint && (wrap(r->hint, COLS, 0, 2, &cut), cut)) fit_err("row hint", r->hint);
            r->h = (short)(r->kind == R_ITEM ? (r->two ? ITEM_H2 : ITEM_H) : (r->two ? 2 * LINE_H + 4 : LINE_H + 4));
            break;
        case R_INFO:
            r->h = (short)(wrap(r->label, COLS, r->hang, 8, &cut) * LINE_H + 4);
            if (cut) { if (r->ldyn) g.elided++; else fit_err("text", r->label); }
            break;
        case R_STEP:
            r->h = (short)(wrap(r->label, COLS - 2, 0, 2, &cut) * LINE_H + 2);
            if (cut) { if (r->ldyn) g.elided++; else fit_err("step", r->label); }
            break;
        case R_SEC:
            if (ll > COLS) fit_err("section", r->label);
            r->h = 28;
            break;
        default: r->h = 20; break;
        }
        y += r->h;
    }
    g.content_h = y;
}
static int selectable(int i) { return i >= 0 && i < g.scr.n && g.scr.r[i].kind == R_ITEM && !g.scr.r[i].off; }
static int row_visible(int i) { return g.scr.r[i].y >= g.scroll && g.scr.r[i].y + g.scr.r[i].h <= g.scroll + VH; }
static int max_scroll(void) { return g.content_h > VH ? g.content_h - VH : 0; }

/* ================================================================ navigation */
static struct nav *top(void) { return &g.nav[g.depth - 1]; }
static void remember(void)
{
    struct nav *nv = top();
    nv->scroll = g.scroll; nv->seen = 1;
    scpy(nv->sel, sizeof nv->sel, g.sel >= 0 ? g.scr.r[g.sel].id : "");
}
static void build(void)
{
    struct nav *nv = top();
    int kind = nv->kind;
    memset(&g.scr, 0, sizeof g.scr);
    /* what the last action left to say, on whichever screen this run opens first */
    if (g.note_on && g.note[0] && kind <= S_TRIAL) add_info(g.note_cls, 1, g.note);
    switch (kind) {
    case S_STATUS: build_status(); break;
    case S_LOG: build_log(); break;
    case S_KERNEL: build_kernel(); break;
    case S_KIMG: build_kimg(nv->arg); break;
    case S_ROM: build_rom(); break;
    case S_RIMG: build_rimg(nv->arg); break;
    case S_REPAIR: build_repair(); break;
    case S_TRIAL: build_trial(); break;
    case S_CONFIRM: build_confirm(nv->sub, nv->arg); break;
    case S_NOTICE: build_notice(nv->arg); break;
    case S_LEAVE: build_leave(nv->arg); break;
    case S_PROGRESS: build_progress(); break;
    default: build_main(); break;
    }
    if (top() != nv) return;                 /* the builder went back a screen and built that one */
    layout();
    g.scroll = nv->scroll > max_scroll() ? max_scroll() : nv->scroll;
    g.sel = -1;
    if (nv->seen) { for (int i = 0; i < g.scr.n; i++) if (nv->sel[0] && selectable(i) && !strcmp(g.scr.r[i].id, nv->sel)) g.sel = i; }
    if (g.sel < 0 && (!nv->seen || nv->sel[0])) for (int i = 0; i < g.scr.n; i++) if (selectable(i)) { g.sel = i; break; }
    if (g.sel >= 0 && !row_visible(g.sel)) {
        /* a refreshed list moved the selected row: follow it if it is near, else let it go */
        struct row *r = &g.scr.r[g.sel];
        int need = r->y < g.scroll ? r->y : r->y + r->h - VH;
        if (nv->seen && need >= 0 && need <= max_scroll()) g.scroll = need; else g.sel = -1;
    }
    /* nothing was selected (a page of text, a running action) and the refresh brought a row
     * that can be chosen into view: it is the selected one, so that "play" has a meaning */
    if (g.sel < 0 && nv->seen && !nv->sel[0])
        for (int i = 0; i < g.scr.n; i++) if (selectable(i) && row_visible(i)) { g.sel = i; break; }
    remember();
    g.dirty = 1;
}
static void nav_push(int kind, int sub, const char *arg)
{
    if (g.depth >= NAVMAX) return;
    struct nav *nv = &g.nav[g.depth++];
    memset(nv, 0, sizeof *nv);
    nv->kind = kind; nv->sub = sub;
    if (arg) scpy(nv->arg, sizeof nv->arg, arg);
    g.note_on = 0;
    build();
}
static int nav_pop(void)
{
    if (g.depth <= 1) return 0;
    g.depth--; g.note_on = 0;
    build();
    return 1;
}
static int nav_home(void)
{
    if (g.depth <= 1) return 0;
    g.depth = 1; g.note_on = 0;
    build();
    return 1;
}

/* One detent of the wheel. Moves the selection to the next row that can be chosen; when that
 * row is out of sight the list scrolls to it, and where there is nothing to choose (a page of
 * text) the list just scrolls. Returns 0 when nothing changed: the end of the list. */
static int move(int dir)
{
    int cand = -1, i, osel = g.sel, oscroll = g.scroll;
    if (g.sel >= 0) { for (i = g.sel + dir; i >= 0 && i < g.scr.n; i += dir) if (selectable(i)) { cand = i; break; } }
    else if (dir > 0) { for (i = 0; i < g.scr.n; i++) if (selectable(i) && g.scr.r[i].y >= g.scroll) { cand = i; break; } }
    else { for (i = g.scr.n - 1; i >= 0; i--) if (selectable(i) && g.scr.r[i].y + g.scr.r[i].h <= g.scroll + VH) { cand = i; break; } }
    if (cand >= 0 && row_visible(cand)) g.sel = cand;
    else {
        int want = g.scroll + dir * SCROLL_STEP;
        if (cand >= 0) {
            struct row *r = &g.scr.r[cand];
            int need = dir > 0 ? r->y + r->h - VH : r->y, more = 0;
            for (i = cand + dir; i >= 0 && i < g.scr.n; i += dir) if (selectable(i)) more = 1;
            /* the last row to choose in this direction: show the lines beyond it too */
            if (!more && dir > 0 && r->y >= max_scroll()) need = max_scroll();
            if (!more && dir < 0 && r->y + r->h <= VH) need = 0;
            if ((dir > 0 ? need - g.scroll : g.scroll - need) <= VH / 2) want = need;
        }
        g.scroll = want < 0 ? 0 : want > max_scroll() ? max_scroll() : want;
        if (cand >= 0 && row_visible(cand)) g.sel = cand;
        else if (g.sel >= 0 && !row_visible(g.sel)) g.sel = -1;
    }
    if (g.sel == osel && g.scroll == oscroll) return 0;
    remember();
    return 1;
}

static void decide(const char *dec, const char *farewell)
{
    scpy(g.dec, sizeof g.dec, dec);
    scpy(g.leave, sizeof g.leave, farewell);
}
static int activate(void)
{
    struct row *r;
    if (!selectable(g.sel) || !row_visible(g.sel)) return 0;
    r = &g.scr.r[g.sel];
    switch (r->act) {
    case A_BOOT: decide("boot", "boot"); return 1;
    case A_HIBY: decide("hiby-kernel", "hiby"); return 1;
    case A_RESTART: decide("restart", "restart"); return 1;
    case A_MENU: decide("menu", ""); return 1;
    case A_OPEN: nav_push(r->sub, 0, r->arg); return 1;
    case A_ASK: nav_push(S_CONFIRM, r->sub, r->arg); return 1;
    case A_BACK: return nav_pop();
    case A_DO: {
        const char *d = fmt("action %s%s%s", ACT_NAME[r->sub], r->arg[0] ? " " : "", r->arg);
        if (top()->kind == S_CONFIRM) g.depth--;      /* come back to the screen that asked */
        decide(d, "");
        return 1; }
    default: return 0;
    }
}
static int on_key(int code)
{
    if (g.mode == M_PROGRESS) return code == K_PLAY ? activate() : 0;     /* a running action cannot be left */
    switch (code) {
    case K_UP: return move(-1);
    case K_DOWN: return move(1);
    case K_PLAY: return activate();
    case K_PREV: return nav_pop();
    case K_NEXT: return nav_home();
    default: return 0;                       /* the power key does nothing here */
    }
}
static int on_tap(int x, int y)
{
    (void)x;
    if (y < LIST_Y0 || y >= LIST_Y1) return 0;
    for (int i = 0; i < g.scr.n; i++) {
        int sy = LIST_Y0 + g.scr.r[i].y - g.scroll;
        if (y >= sy && y < sy + g.scr.r[i].h && selectable(i) && row_visible(i)) { g.sel = i; remember(); activate(); return 1; }
    }
    return 0;
}

/* ================================================================ drawing */
static const char *countdown(long now)
{
    if (g.leave[0] || top()->kind == S_NOTICE) return "";
    if (g.mode == M_PROGRESS) {
        if (g.pr.end == END_NONE) return L("Trabajando…", "Working…");
        g.shown_secs = (int)((g.idle_at - now + 999) / 1000);
        return g.pr.end == END_RESTART ? fmt(L("Sin pulsar nada, se reinicia en %d s", "No key pressed: restarts in %d s"), g.shown_secs)
                                       : fmt(L("Sin pulsar nada, al menú en %d s", "No key pressed: to the menu in %d s"), g.shown_secs);
    }
    if (g.prev_wait && g.reason == RS_KEY) {
        g.shown_secs = (int)((g.t0 + g.stuck_ms - now + 999) / 1000);
        return fmt(L("Suelta ◀◀ (si no, arranca en %d s)", "Release ◀◀ (or it starts in %d s)"), g.shown_secs);
    }
    long left = (g.idle_at < g.max_at ? g.idle_at : g.max_at) - now;
    g.shown_secs = (int)((left + 999) / 1000);
    return g.defboot ? fmt(L("Sin pulsar nada, arranca ByOS en %d s", "No key pressed: starts ByOS in %d s"), g.shown_secs)
                     : fmt(L("Sin pulsar nada, kernel HiBy en %d s", "No key pressed: HiBy kernel in %d s"), g.shown_secs);
}
static void draw_row(struct row *r, int sy, int sel)
{
    uint16_t fg, vc;
    int n;
    switch (r->kind) {
    case R_ITEM:
        fg = r->off ? C_OFF : C_FG; vc = r->off ? C_OFF : C_MUTED;
        if (sel) { rrect(2, sy + 1, W - 4, r->h - 2, 5, C_FG); fg = C_BG; vc = C_SELVAL; }
        text(MX, sy + 7, r->label, &F16, fg);
        /* a value that does not fit beside its label reads as a second line under it */
        if (r->two) text(MX, sy + 24, r->value, &F16, vc);
        else if (r->value[0]) text_r(W - MX, sy + 7, r->value, &F16, vc);
        break;
    case R_KV:
        vc = r->cls == CL_OK ? C_OK : r->cls == CL_BAD ? C_BAD : C_FG;
        text(MX, sy + 2, r->label, &F16, C_MUTED);
        text_r(W - MX, r->two ? sy + 2 + LINE_H : sy + 2, r->value, &F16, vc);
        break;
    case R_INFO:
        fg = r->cls == CL_OK ? C_OK : r->cls == CL_BAD ? C_BAD : C_INFO;
        n = wrap(r->label, COLS, r->hang, 8, 0);
        for (int i = 0; i < n; i++) text(MX + (i ? r->hang * 8 : 0), sy + 2 + i * LINE_H, wl[i], &F16, fg);
        break;
    case R_SEC:
        text(MX, sy + 10, r->label, &F16B, C_MUTED);
        break;
    case R_STEP:
        fg = r->cls == ST_DONE ? C_OK : r->cls == ST_NOW ? C_FG : C_OFF;
        text(MX, sy + 1, r->cls == ST_DONE ? "✓" : r->cls == ST_NOW ? "›" : "·", &F16B, fg);
        n = wrap(r->label, COLS - 2, 0, 2, 0);
        for (int i = 0; i < n; i++) text(MX + 16, sy + 1 + i * LINE_H, wl[i], &F16, fg);
        break;
    case R_BAR:
        fill(MX, sy + 8, W - 2 * MX, 4, C_RULE);
        fill(MX, sy + 8, (W - 2 * MX) * r->sub / 100, 4, C_FG);
        break;
    }
}
static void draw(long now)
{
    struct screen *s = &g.scr;
    const char *cd, *right, *bat;
    int n;
    clip_y0 = 0; clip_y1 = H;
    fill(0, 0, W, H, C_BG);
    /* status line: what this is, and what is running under it */
    bat = si("battery", 999) <= 100 ? fmt(" · %d %%", si("battery", 0)) : "";       /* a missing or absurd reading is not shown */
    right = fmt("%s%s", L("kernel HiBy", "HiBy kernel"), bat);
    text(MX, 4, g.dry ? L("Simulacro", "Dry run") : "ByOS Recovery", &F16, g.dry ? C_FG : C_MUTED);
    text_r(W - MX, 4, right, &F16, C_MUTED);
    if (u8len(s->title) <= TITLE_COLS) text(MX, 26, s->title, &F24B, C_FG);
    else text(MX, 31, s->title, &F16B, C_FG);
    text(MX, 54, s->sub, &F16, C_MUTED);

    clip_y0 = LIST_Y0; clip_y1 = LIST_Y1;
    for (int i = 0; i < s->n; i++) {
        int sy = LIST_Y0 + s->r[i].y - g.scroll;
        if (sy + s->r[i].h > LIST_Y0 && sy < LIST_Y1) draw_row(&s->r[i], sy, i == g.sel);
    }
    if (g.content_h > VH) {                   /* there is more above or below: a thin scroll bar */
        int th = VH * VH / g.content_h, ty = (VH - th) * g.scroll / max_scroll();
        fill(W - 2, LIST_Y0, 2, VH, C_RULE);
        fill(W - 2, LIST_Y0 + ty, 2, th, C_MUTED);
    }
    clip_y0 = 0; clip_y1 = H;

    fill(MX, FOOT_Y, W - 2 * MX, 1, C_RULE);
    n = wrap(g.sel >= 0 && s->r[g.sel].hint ? s->r[g.sel].hint : s->hint, COLS, 0, 2, 0);
    for (int i = 0; i < n; i++) text(MX, FOOT_Y + 6 + i * LINE_H, wl[i], &F16, C_MUTED);
    cd = countdown(now);
    if (u8len(cd) > COLS) fit_err("countdown", cd);
    text(MX, FOOT_Y + 6 + 2 * LINE_H, cd, &F16, C_INFO);
}

/* ================================================================ trace and heartbeat */
static void trace_note(const char *s)
{
    if (g.trace_fd < 0) return;
    const char *l = fmt("# %s\n", s);
    if (write(g.trace_fd, l, strlen(l)) < 0) return;
}
static void trace_open(void)
{
    g.trace_fd = open(tpath("recovery.trace"), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    g.beat_fd = open(tpath("recovery.beat"), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    trace_note(fmt("byosrecovery %d %s pid=%d", REC_PROTO, g.mode == M_PROGRESS ? "progress" : "menu", (int)getpid()));
}
static void trace_frame(long now)
{
    struct stat st;
    if (g.trace_fd < 0) return;
    /* the file is in RAM on a 64 MB player: it may not grow without limit */
    if (!fstat(g.trace_fd, &st) && st.st_size > 16384 && !ftruncate(g.trace_fd, 0)) trace_note("emptied at 16 KB");
    const char *l = fmt("%ld %s %s %08x\n", now - g.t0, g.scr.id, g.sel >= 0 && g.scr.r[g.sel].id[0] ? g.scr.r[g.sel].id : "-",
                        (unsigned)crc32_of(0, cv, sizeof cv));
    if (write(g.trace_fd, l, strlen(l)) < 0) return;
}
static void beat(long now)
{
    if (g.beat_fd < 0) return;
    const char *l = fmt("%010lu %010ld\n", ++g.beat_n, now - g.t0);
    if (pwrite(g.beat_fd, l, strlen(l), 0) < 0) return;
}
static void frame(long now)
{
    draw(now);
    g.be->present();
    trace_frame(now);
    g.frames++; g.dirty = 0;
}

/* ================================================================ PNG (for "shot" lines)
 * A small encoder of its own, so that a picture can be taken on the player too and the PC test
 * needs no library: rows filtered with "Up", then deflate with the fixed codes and matches at
 * distance 1 and 3 only, which is where a flat interface repeats itself. */
static struct { int fd; uint8_t buf[8192]; int n; uint32_t acc; int nb; } pz;
static void png_chunk(int fd, const char *type, const uint8_t *d, uint32_t n)
{
    uint8_t h[8] = { (uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n, (uint8_t)type[0], (uint8_t)type[1], (uint8_t)type[2], (uint8_t)type[3] };
    uint32_t c = crc32_of(crc32_of(0, h + 4, 4), d, n);        /* the CRC covers type and data */
    uint8_t t[4];
    t[0] = (uint8_t)(c >> 24); t[1] = (uint8_t)(c >> 16); t[2] = (uint8_t)(c >> 8); t[3] = (uint8_t)c;
    if (write(fd, h, 8) < 0 || (n && write(fd, d, n) < 0) || write(fd, t, 4) < 0) return;
}
static void pz_byte(int b) { pz.buf[pz.n++] = (uint8_t)b; if (pz.n == (int)sizeof pz.buf) { png_chunk(pz.fd, "IDAT", pz.buf, (uint32_t)pz.n); pz.n = 0; } }
static void pz_bits(unsigned v, int n) { pz.acc |= v << pz.nb; pz.nb += n; while (pz.nb >= 8) { pz_byte((int)(pz.acc & 255)); pz.acc >>= 8; pz.nb -= 8; } }
static void pz_code(unsigned code, int n) { for (int b = n - 1; b >= 0; b--) pz_bits((code >> b) & 1, 1); }   /* Huffman codes go in high bit first */
static void pz_sym(int s)
{
    if (s < 144) pz_code(0x30 + (unsigned)s, 8);
    else if (s < 256) pz_code(0x190 + (unsigned)(s - 144), 9);
    else if (s < 280) pz_code((unsigned)(s - 256), 7);
    else pz_code(0xC0 + (unsigned)(s - 280), 8);
}
static int png_write(const char *path)
{
    static const unsigned short LB[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const unsigned char LE[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const uint8_t SIG[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    static uint8_t raw[H * (W * 3 + 1)];
    uint8_t ihdr[13] = { 0, 0, W >> 8, W & 255, 0, 0, H >> 8, H & 255, 8, 2, 0, 0, 0 }, ad[4];
    uint32_t a = 1, b = 0;
    size_t n = 0, i = 0;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    for (int y = 0; y < H; y++) {
        raw[n++] = 2;                                     /* filter "Up": a row minus the one above */
        for (int x = 0; x < W; x++) {
            uint16_t p = cv[y * W + x], q = y ? cv[(y - 1) * W + x] : 0;
            raw[n++] = (uint8_t)((p >> 11) * 255 / 31 - (y ? (q >> 11) * 255 / 31 : 0));
            raw[n++] = (uint8_t)(((p >> 5) & 63) * 255 / 63 - (y ? ((q >> 5) & 63) * 255 / 63 : 0));
            raw[n++] = (uint8_t)((p & 31) * 255 / 31 - (y ? (q & 31) * 255 / 31 : 0));
        }
    }
    for (size_t k = 0; k < n; k++) { a = (a + raw[k]) % 65521; b = (b + a) % 65521; }
    crc32_of(0, "", 0);                                   /* makes sure the table exists */
    if (write(fd, SIG, 8) < 0) { close(fd); return -1; }
    png_chunk(fd, "IHDR", ihdr, 13);
    memset(&pz, 0, sizeof pz); pz.fd = fd;
    pz_byte(0x78); pz_byte(0x01);
    pz_bits(1, 1); pz_bits(1, 2);                         /* one final block, fixed codes */
    while (i < n) {
        size_t best = 0; int bd = 0;
        for (int d = 1; d <= 3; d += 2) {
            size_t l = 0;
            if (i < (size_t)d) continue;
            while (l < 258 && i + l < n && raw[i + l] == raw[i + l - (size_t)d]) l++;
            if (l > best) { best = l; bd = d; }
        }
        if (best >= 3) {
            int c = 28;
            while (LB[c] > best) c--;
            pz_sym(257 + c); pz_bits((unsigned)(best - LB[c]), LE[c]);
            pz_code((unsigned)(bd - 1), 5);
            i += best;
        } else pz_sym(raw[i++]);
    }
    pz_sym(256);
    if (pz.nb) pz_bits(0, 8 - pz.nb);
    b = b << 16 | a;
    ad[0] = (uint8_t)(b >> 24); ad[1] = (uint8_t)(b >> 16); ad[2] = (uint8_t)(b >> 8); ad[3] = (uint8_t)b;
    for (int k = 0; k < 4; k++) pz_byte(ad[k]);
    if (pz.n) png_chunk(fd, "IDAT", pz.buf, (uint32_t)pz.n);
    png_chunk(fd, "IEND", 0, 0);
    return close(fd);
}

/* ================================================================ the key script */
static int key_code(const char *s)
{
    static const struct { const char *n; int c; } K[] = { { "up", K_UP }, { "down", K_DOWN }, { "play", K_PLAY }, { "prev", K_PREV }, { "next", K_NEXT }, { "power", K_POWER } };
    for (size_t i = 0; i < sizeof K / sizeof K[0]; i++) if (!strcmp(s, K[i].n)) return K[i].c;
    return atoi(s) & 255;
}
static void sc_add(int op, int a, int b, long t, const char *name)
{
    if (g.sc_n >= (int)(sizeof g.sc / sizeof g.sc[0])) return;
    struct scmd *c = &g.sc[g.sc_n++];
    c->op = op; c->a = a; c->b = b; c->t = t;
    scpy(c->name, sizeof c->name, name ? name : "");
}
static int script_load(void)
{
    char *line, *save;
    long t = 0;
    if (!g.keys[0]) return 0;
    if (read_file(g.keys, filebuf, sizeof filebuf) < 0) { fprintf(stderr, "byosrecovery: cannot read %s\n", g.keys); return -1; }
    for (line = strtok_r(filebuf, "\n", &save); line; line = strtok_r(0, "\n", &save)) {
        char cmd[16] = "", a[72] = "", b[72] = "";
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        if (sscanf(chomp(line), "%15s %71s %71s", cmd, a, b) < 1) continue;
        if (!strcmp(cmd, "sleep")) t += atol(a);
        else if (!strcmp(cmd, "held")) g.held[key_code(a)] = 1;
        else if (!strcmp(cmd, "key")) { for (int n = b[0] ? atoi(b) : 1; n > 0; n--) { sc_add(SC_PRESS, key_code(a), 0, t, 0); sc_add(SC_RELEASE, key_code(a), 0, t, 0); } }
        else if (!strcmp(cmd, "hold")) { sc_add(SC_PRESS, key_code(a), 0, t, 0); t += atol(b); sc_add(SC_RELEASE, key_code(a), 0, t, 0); }
        else if (!strcmp(cmd, "press")) sc_add(SC_PRESS, key_code(a), 0, t, 0);
        else if (!strcmp(cmd, "release")) sc_add(SC_RELEASE, key_code(a), 0, t, 0);
        else if (!strcmp(cmd, "tap")) sc_add(SC_TAP, atoi(a), atoi(b), t, 0);
        else if (!strcmp(cmd, "shot")) sc_add(SC_SHOT, 0, 0, t, a);
        else if (!strcmp(cmd, "expect")) sc_add(SC_EXPECT, b[0] != 0, 0, t, fmt("%s %s", a, b));
        else if (!strcmp(cmd, "feed") || !strcmp(cmd, "state")) {
            const char *r = strstr(line, cmd) + strlen(cmd);
            while (*r == ' ') r++;
            sc_add(cmd[0] == 'f' ? SC_FEED : SC_STATE, 0, 0, t, r);
        } else if (!strcmp(cmd, "drop")) sc_add(SC_DROP, 0, 0, t, a);
        else if (!strcmp(cmd, "nokeys")) g.no_keys = 1;
        else if (!strcmp(cmd, "crash")) sc_add(SC_CRASH, 0, 0, t, 0);
        else if (!strcmp(cmd, "hang")) sc_add(SC_HANG, 0, 0, t, 0);
        else if (!strcmp(cmd, "hang-hard")) sc_add(SC_HANGHARD, 0, 0, t, 0);
        else if (!strcmp(cmd, "exit")) sc_add(SC_EXIT, atoi(a), 0, t, 0);
        else { fprintf(stderr, "byosrecovery: %s: unknown command '%s'\n", g.keys, cmd); return -1; }
    }
    if (g.sc_n >= (int)(sizeof g.sc / sizeof g.sc[0])) { fprintf(stderr, "byosrecovery: %s: too many commands\n", g.keys); return -1; }
    return 0;
}
static void do_shot(const char *name)
{
    if (!g.shots[0]) return;
    if (!g.host && ++g.shots_n > 8) return;       /* on the player the pictures go to RAM: a few only */
    const char *path = fmt("%s/%s.png", g.shots, name);
    if (rec_hook_shot) rec_hook_shot(name, path); else png_write(path);
}
static void do_expect(struct scmd *c)
{
    char scr[72] = "", row[72] = "";
    const char *sel = g.sel >= 0 && g.scr.r[g.sel].id[0] ? g.scr.r[g.sel].id : "-";
    sscanf(c->name, "%71s %71s", scr, row);
    if (!strcmp(scr, g.scr.id) && (!c->a || !strcmp(row, sel))) return;
    trace_note(fmt("expect failed: wanted %s %s, got %s %s", scr, c->a ? row : "*", g.scr.id, sel));
    fprintf(stderr, "byosrecovery: expect failed: wanted %s %s, got %s %s\n", scr, c->a ? row : "*", g.scr.id, sel);
    g.expect_failed++;
    g.sc_stop = 1;                               /* the rest of the script was written for another screen */
    if (g.host) g.fail = 7;
}
/* runs the script lines that are due and are not keys; returns 1 with a key or a tap in *e */
static int script_step(long now, struct uev *e, int flush)
{
    while (g.sc_i < g.sc_n && !g.sc_stop && !g.fail) {
        struct scmd *c = &g.sc[g.sc_i];
        if (!flush && now - g.t0 < c->t) break;
        g.sc_i++;
        switch (c->op) {
        case SC_PRESS: case SC_RELEASE:
            g.held[c->a & 255] = c->op == SC_PRESS;
            /* the menu ended before this key was due; the release of the key that ended it is
             * always left over and is no mistake of the script */
            if (flush) { if (c->op == SC_PRESS) g.sc_skipped++; break; }
            e->type = UE_KEY; e->code = c->a; e->value = c->op == SC_PRESS;
            return 1;
        case SC_TAP: if (flush) { g.sc_skipped++; break; } e->type = UE_TAP; e->x = c->a; e->y = c->b; return 1;
        case SC_SHOT: do_shot(c->name); break;
        case SC_EXPECT: do_expect(c); break;
        case SC_FEED: case SC_STATE: {
            int fd = open(c->op == SC_FEED ? g.prog : tpath("recovery.state"), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
            if (fd >= 0) { const char *l = fmt("%s\n", c->name); if (write(fd, l, strlen(l)) < 0) g.fail = 8; close(fd); }
            break; }
        case SC_DROP: if (c->name[0] && !strchr(c->name, '/')) unlink(tpath(c->name)); break;
        case SC_CRASH: raise(SIGSEGV); break;
        case SC_HANGHARD: alarm(0); signal(SIGALRM, SIG_IGN); signal(SIGTERM, SIG_IGN); signal(SIGINT, SIG_IGN); signal(SIGHUP, SIG_IGN); /* fall through */
        case SC_HANG: for (;;) pause();
        case SC_EXIT: g.fail = c->a ? c->a : 256; break;      /* 256: leave with code 0 and no decision */
        }
    }
    return 0;
}
static int next_event(long ms, struct uev *e)
{
    long now = NOW();
    memset(e, 0, sizeof *e);
    if (script_step(now, e, 0)) return 1;
    if (g.fail) return 0;
    if (g.sc_i < g.sc_n && !g.sc_stop) { long d = g.sc[g.sc_i].t - (now - g.t0); if (d < ms) ms = d; }
    return g.be->wait(ms < 0 ? 0 : ms, e);
}

/* ================================================================ the player: screen and keys */
static struct {
    int fb, nbuf, back, fd[4], ino, tfd;      /* fd: gpio keys, adc keys, wheel, touch */
    uint8_t *mem; size_t len, line;
    struct fb_var_screeninfo v;
    struct uev q[48]; int qh, qt;
    int tx, ty, tnx, tny, tdown, tndown, tgot; long tt;
} dv = { .fb = -1, .fd = { -1, -1, -1, -1 }, .ino = -1 };

static long real_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}
/* By name, never by number: the order of the event nodes is an accident of the module load
 * order, and a second "goodix-ts" (the virtual one of the ByOS shell) exists on a running system. */
static void open_inputs(int want_touch)
{
    static const char *const NAME[4] = { "gpio-keys", "adc keyboard", "ring-keys", "goodix-ts" };
    for (int i = 0; i < 32; i++) {
        char name[80] = "";
        struct input_id id;
        int fd = open(rpath(fmt("/dev/input/event%d", i)), O_RDONLY | O_NONBLOCK | O_CLOEXEC), used = 0;
        if (fd < 0) continue;
        if (ioctl(fd, EVIOCGNAME(sizeof name - 1), name) >= 0)
            for (int k = 0; k < 4 && !used; k++) {
                if (!strstr(name, NAME[k]) || dv.fd[k] >= 0) continue;
                if (k == 3 && (!want_touch || (ioctl(fd, EVIOCGID, &id) >= 0 && id.bustype == BUS_VIRTUAL))) continue;
                dv.fd[k] = fd; used = 1;
            }
        if (!used) close(fd);
    }
}
static int dev_open(void)
{
    struct fb_fix_screeninfo fx;
    char b[16];
    dv.fb = open(rpath("/dev/fb0"), O_RDWR | O_CLOEXEC);
    if (dv.fb < 0) return 3;
    if (ioctl(dv.fb, FBIOGET_VSCREENINFO, &dv.v) || ioctl(dv.fb, FBIOGET_FSCREENINFO, &fx) ||
        dv.v.bits_per_pixel != 16 || dv.v.xres != W || dv.v.yres != H) return 3;     /* not the panel this was drawn for */
    dv.len = fx.smem_len; dv.line = fx.line_length;
    dv.mem = mmap(0, dv.len, PROT_READ | PROT_WRITE, MAP_SHARED, dv.fb, 0);
    if (dv.mem == MAP_FAILED || dv.line < W * 2 || dv.len < dv.line * H) return 3;
    dv.nbuf = dv.v.yres_virtual >= 2 * H && dv.len >= 2 * dv.line * H ? 2 : 1;
    dv.back = dv.nbuf == 2 && dv.v.yoffset == 0 ? 1 : 0;       /* the page that is NOT on screen */
    /* the boot script has set the backlight by now; a menu nobody can see would only hold the
     * start, so it is switched on if, and only if, it reads zero */
    if (read_file(rpath("/sys/class/backlight/backlight_pwm0/brightness"), b, sizeof b) > 0 && atoi(b) == 0) {
        int fd = open(rpath("/sys/class/backlight/backlight_pwm0/brightness"), O_WRONLY | O_CLOEXEC);
        if (fd >= 0) { if (write(fd, "60\n", 3) < 0) trace_note("backlight: cannot write"); close(fd); }
    }
    open_inputs(si("touch", 0));
    return 0;
}
/* The panel shows one of two pages. The hidden one is written whole and then shown, so the
 * person never sees a half-drawn frame; the visible page is never written. */
static void dev_present(void)
{
    uint8_t *dst = dv.mem + dv.line * H * (size_t)dv.back;
    if (dv.line == W * 2) memcpy(dst, cv, sizeof cv);
    else for (int y = 0; y < H; y++) memcpy(dst + dv.line * (size_t)y, cv + y * W, W * 2);
    dv.v.yoffset = (unsigned)(H * dv.back); dv.v.xoffset = 0;
    ioctl(dv.fb, FBIOPAN_DISPLAY, &dv.v);
    if (dv.nbuf == 2) dv.back ^= 1;
}
/* The next program (boot animation, player) may show either page: both get the last frame. */
static void dev_finish(void)
{
    if (dv.nbuf != 2 || !dv.mem || dv.mem == MAP_FAILED) return;
    uint8_t *dst = dv.mem + dv.line * H * (size_t)dv.back;
    for (int y = 0; y < H; y++) memcpy(dst + dv.line * (size_t)y, cv + y * W, W * 2);
}
static void dev_push(int type, int code, int value, int x, int y)
{
    if (dv.qt >= (int)(sizeof dv.q / sizeof dv.q[0])) return;      /* a burst longer than the queue is dropped */
    struct uev *e = &dv.q[dv.qt++];
    e->type = type; e->code = code; e->value = value; e->x = x; e->y = y;
}
static void dev_touch(const struct input_event *e)       /* multitouch protocol A, first finger */
{
    if (e->type == EV_KEY && e->code == BTN_TOUCH) dv.tndown = e->value != 0;
    else if (e->type == EV_ABS && e->code == ABS_MT_POSITION_X && !dv.tgot) dv.tnx = e->value;
    else if (e->type == EV_ABS && e->code == ABS_MT_POSITION_Y && !dv.tgot) dv.tny = e->value;
    else if (e->type == EV_SYN && e->code == SYN_MT_REPORT) { if (dv.tnx >= 0) dv.tgot = 1; }
    else if (e->type == EV_SYN && e->code == SYN_REPORT) {
        int dn = dv.tndown && dv.tgot;
        if (dn && !dv.tdown) { dv.tx = dv.tnx; dv.ty = dv.tny; dv.tt = real_now(); }
        /* a tap: finger up near where it went down, soon after. A slide chooses nothing. */
        else if (!dn && dv.tdown && real_now() - dv.tt < 800) dev_push(UE_TAP, 0, 0, dv.tx, dv.ty);
        else if (dn && (abs(dv.tnx - dv.tx) > 16 || abs(dv.tny - dv.ty) > 16)) dv.tt = -100000;
        dv.tdown = dn; dv.tgot = 0; dv.tnx = dv.tny = -1;
    }
}
static int dev_wait(long ms, struct uev *e)
{
    struct pollfd p[5];
    int idx[5], n = 0;
    if (dv.qh < dv.qt) { *e = dv.q[dv.qh++]; return 1; }
    dv.qh = dv.qt = 0;
    for (int k = 0; k < 4; k++) if (dv.fd[k] >= 0) { p[n].fd = dv.fd[k]; p[n].events = POLLIN; idx[n++] = k; }
    if (dv.ino >= 0) { p[n].fd = dv.ino; p[n].events = POLLIN; idx[n++] = 4; }
    if (poll(p, (nfds_t)n, (int)ms) <= 0) return 0;
    for (int i = 0; i < n; i++) {
        if (p[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            /* a device that went away would make poll() return at once for ever: drop it, on a
             * one-core player a spinning menu starves everything else */
            if (idx[i] == 4) { close(dv.ino); dv.ino = -1; } else { close(dv.fd[idx[i]]); dv.fd[idx[i]] = -1; }
            continue;
        }
        if (!(p[i].revents & POLLIN)) continue;
        if (idx[i] == 4) {
            char b[512];
            if (read(dv.ino, b, sizeof b) > 0) dev_push(UE_FILE, 0, 0, 0, 0);
            continue;
        }
        struct input_event ev[32];
        ssize_t r;
        while ((r = read(p[i].fd, ev, sizeof ev)) > 0)
            for (int k = 0; k < (int)(r / (ssize_t)sizeof ev[0]); k++) {
                if (idx[i] == 3) dev_touch(&ev[k]);
                else if (ev[k].type == EV_KEY) dev_push(UE_KEY, ev[k].code, ev[k].value, 0, 0);
            }
        if (r < 0 && errno != EAGAIN && errno != EINTR) { close(dv.fd[idx[i]]); dv.fd[idx[i]] = -1; }
    }
    if (dv.qh < dv.qt) { *e = dv.q[dv.qh++]; return 1; }
    return 0;
}
static int dev_key_down(int code)
{
    unsigned char bits[KEY_MAX / 8 + 1];
    if (g.held[code & 255]) return 1;
    for (int k = 0; k < 3; k++) {
        memset(bits, 0, sizeof bits);
        if (dv.fd[k] >= 0 && ioctl(dv.fd[k], EVIOCGKEY(sizeof bits), bits) >= 0 && (bits[code / 8] >> (code % 8) & 1)) return 1;
    }
    return 0;
}
static int dev_have_keys(void) { return !g.no_keys && (dv.fd[0] >= 0 || dv.fd[1] >= 0 || dv.fd[2] >= 0); }
static void dev_watch(const char *path)
{
    /* not every kernel has inotify: without it the file is looked at once a second */
    dv.ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (dv.ino >= 0 && inotify_add_watch(dv.ino, path, IN_MODIFY) < 0) { close(dv.ino); dv.ino = -1; }
}
static const struct backend DEVICE = { dev_open, dev_present, dev_finish, real_now, dev_wait, dev_key_down, dev_have_keys, dev_watch };

/* ---------------------------------------------------------------- the PC: no screen, no keys
 * The canvas stays in memory (the script's "shot" lines save it) and the clock is virtual: a
 * wait returns at once and moves the clock on, so a 60 s idle test takes milliseconds. */
static int host_open(void) { return 0; }
static void host_present(void) { }
static long host_now(void) { return g.vclock; }
static int host_wait(long ms, struct uev *e) { (void)e; g.vclock += ms > 0 ? ms : 0; return 0; }
static int host_key_down(int code) { return g.held[code & 255]; }
static int host_have_keys(void) { return !g.no_keys && g.keys[0] != 0; }
static void host_watch(const char *path) { (void)path; }
static const struct backend HOST = { host_open, host_present, host_present, host_now, host_wait, host_key_down, host_have_keys, host_watch };

/* ================================================================ the two loops */
/* The kernel ends the process if the loop below ever stops turning: the alarm is always set a
 * little past the next moment the loop must act by itself. */
static void arm(long now, long until)
{
    if (g.host) return;
    long s = (until - now) / 1000 + 15;
    alarm((unsigned)(s < 15 ? 15 : s));
}
static void rearm_idle(long now)
{
    g.idle_at = now + g.idle_ms;
    arm(now, g.idle_at < g.max_at || g.mode == M_PROGRESS ? g.idle_at : g.max_at);
}
static int finish(void)
{
    long now = NOW();
    struct uev e;
    if (g.leave[0]) {
        g.depth = 1; g.nav[0].kind = S_LEAVE; g.nav[0].seen = 0; scpy(g.nav[0].arg, sizeof g.nav[0].arg, g.leave);
        build();
        frame(now);
    }
    script_step(now, &e, 1);                    /* pictures and checks of the farewell frame */
    g.be->finish();
    if (g.fail) return g.fail == 256 ? 0 : g.fail;
    if (!strncmp(g.dec, "action ", 7)) {
        /* the menu is started again after the action: it reopens where the person was */
        char b[NAVMAX * 220] = "";
        for (int i = 0; i < g.depth; i++) {
            struct nav *nv = &g.nav[i];
            if (nv->kind > S_TRIAL) break;
            snprintf(b + strlen(b), sizeof b - strlen(b), "%d|%s|%s|%d\n", nv->kind, nv->arg, nv->sel, nv->scroll);
        }
        write_atomic(tpath("recovery.pos"), b);
    }
    if (write_atomic(tpath("recovery.dec"), fmt("%s\n", g.dec))) return 6;
    trace_note(fmt("decision %s", g.dec));
    return 0;
}
static void session_begin(void)
{
    const char *r = sv("reason"), *d = sv("default");
    g.reason = !strcmp(r, "key") ? RS_KEY : !strcmp(r, "auto") ? RS_AUTO : !strcmp(r, "trial") ? RS_TRIAL : RS_ONCE;
    /* nobody chose: a key or automatic entry never starts by itself the kernel in question */
    g.defboot = *d ? !strcmp(d, "boot") : g.reason == RS_ONCE || g.reason == RS_TRIAL;
    g.dry = si("dry", 0);
    int idle = si("idle", 60), max = si("max", 600), stuck = si("stuck", 10);
    g.idle_ms = (idle < 2 ? 2 : idle > 600 ? 600 : idle) * 1000L;
    g.max_at = g.t0 + (max < 3 ? 3 : max > 1200 ? 1200 : max) * 1000L;
    g.stuck_ms = (stuck < 2 ? 2 : stuck > 30 ? 30 : stuck) * 1000L;
    if (has("note")) { scpy(g.note, sizeof g.note, pick(sv("note"))); g.note_cls = !strcmp(sv("note_cls"), "ok") ? CL_OK : !strcmp(sv("note_cls"), "bad") ? CL_BAD : CL_PLAIN; g.note_on = 1; }
}
static void nav_begin(void)
{
    static const struct { const char *id; int kind; } IDS[] = { { "status", S_STATUS }, { "log", S_LOG }, { "kernel", S_KERNEL }, { "rom", S_ROM },
                                                                 { "repair", S_REPAIR }, { "trial", S_TRIAL }, { "trial-result", S_TRIAL } };
    const char *want = sv("screen");
    char *line, *save, b[NAVMAX * 220];
    g.depth = 1; memset(&g.nav[0], 0, sizeof g.nav[0]);
    for (size_t i = 0; i < sizeof IDS / sizeof IDS[0]; i++) if (!strcmp(want, IDS[i].id)) { g.depth = 2; memset(&g.nav[1], 0, sizeof g.nav[1]); g.nav[1].kind = IDS[i].kind; }
    if (g.depth == 1 && read_file(tpath("recovery.pos"), b, sizeof b) > 0) {
        g.depth = 0;
        for (line = strtok_r(b, "\n", &save); line && g.depth < NAVMAX; line = strtok_r(0, "\n", &save)) {
            struct nav *nv = &g.nav[g.depth];
            char *p = line;
            memset(nv, 0, sizeof *nv);
            nv->kind = atoi(field(&p));
            if (nv->kind < 0 || nv->kind > S_TRIAL || (g.depth == 0) != (nv->kind == S_MAIN)) break;
            scpy(nv->arg, sizeof nv->arg, field(&p)); scpy(nv->sel, sizeof nv->sel, field(&p)); nv->scroll = atoi(field(&p));
            nv->seen = 1; g.depth++;
        }
        if (!g.depth) { g.depth = 1; memset(&g.nav[0], 0, sizeof g.nav[0]); }
    }
    unlink(tpath("recovery.pos"));               /* read once: a stale position must not come back */
    build();
}
static void handle(struct uev *e, long now)
{
    int changed = 0;
    if (e->type == UE_KEY) {
        if (e->code == K_PREV && e->value == 0 && g.prev_wait) { g.prev_wait = 0; g.dirty = 1; return; }
        if (e->value != 1) return;                /* presses only: a release or a repeat chooses nothing */
        if (e->code == K_PREV && g.prev_wait) return;
        changed = on_key(e->code);
    } else if (e->type == UE_TAP) changed = on_tap(e->x, e->y);
    /* only a press that changed something buys more time: a chattering key cannot hold the menu */
    if (changed) { rearm_idle(now); g.dirty = 1; }
}
static int run_menu(void)
{
    struct uev e;
    int rc;
    trace_open();
    load_state();
    find_lang();
    if ((rc = g.be->open())) { trace_note(fmt("no usable screen (exit %d)", rc)); return rc; }
    if (script_load()) return 2;
    g.t0 = NOW();
    session_begin();
    if (!g.be->have_keys()) {
        /* nothing to choose with: say so for 5 s, then let the start go on */
        long end = g.t0 + 5000, now;
        g.depth = 1; g.nav[0].kind = S_NOTICE;
        build();
        frame(g.t0);
        arm(g.t0, end);
        while ((now = NOW()) < end && !g.fail) { beat(now); next_event(end - now < 1000 ? end - now : 1000, &e); }
        decide("idle nokeys", "idle");
        return finish();
    }
    g.prev_wait = g.be->key_down(K_PREV);
    nav_begin();
    rearm_idle(g.t0);
    for (;;) {
        long now = NOW(), wait = 1000, left;
        beat(now);
        if (now - g.stat_at >= 1000) { g.stat_at = now; if (state_changed()) { load_state(); build(); } }
        if (g.prev_wait && g.reason == RS_KEY && now - g.t0 >= g.stuck_ms) decide("idle stuck", "stuck");
        else if (now >= g.max_at) decide("idle max", "idle");
        else if (now >= g.idle_at) decide("idle timeout", "idle");
        if (g.dec[0] || g.fail) break;
        left = g.prev_wait && g.reason == RS_KEY ? g.t0 + g.stuck_ms - now : (g.idle_at < g.max_at ? g.idle_at : g.max_at) - now;
        if ((int)((left + 999) / 1000) != g.shown_secs) g.dirty = 1;
        if (g.dirty) frame(now);
        /* sleep until the countdown changes, never more than a second (the heartbeat) */
        if (left > 0) wait = left - (left - 1) / 1000 * 1000;
        if (next_event(wait, &e)) handle(&e, NOW());
    }
    return finish();
}
static int run_progress(void)
{
    struct uev e;
    int rc;
    trace_open();
    load_state();
    find_lang();
    if ((rc = g.be->open())) { trace_note(fmt("no usable screen (exit %d)", rc)); return rc; }
    if (script_load()) return 2;
    g.t0 = NOW();
    session_begin();
    g.pr.limit_ms = si("prog_limit", 300) * 1000L;
    g.pr.last_at = g.t0;
    g.depth = 1; g.nav[0].kind = S_PROGRESS;
    g.be->watch(g.prog);
    prog_read();
    if (g.pr.end) g.idle_at = g.t0 + g.idle_ms;
    build();
    arm(g.t0, g.t0 + g.pr.limit_ms);
    for (;;) {
        long now = NOW(), wait = 1000;
        int was = g.pr.end;
        beat(now);
        if (prog_read()) {
            g.pr.last_at = now;
            if (g.pr.end && !was) g.idle_at = now + g.idle_ms;       /* the result waits for a press this long */
            arm(now, g.pr.end ? g.idle_at : now + g.pr.limit_ms);
            build();
        }
        if (!g.pr.end && now - g.pr.last_at >= g.pr.limit_ms) decide("menu stalled", "");
        else if (g.pr.end && now >= g.idle_at) decide(g.pr.end == END_RESTART ? "restart" : "menu idle", g.pr.end == END_RESTART ? "restart" : "");
        if (g.dec[0] || g.fail) break;
        if (g.pr.end) {
            long left = g.idle_at - now;
            if ((int)((left + 999) / 1000) != g.shown_secs) g.dirty = 1;
            if (left > 0) wait = left - (left - 1) / 1000 * 1000;
        }
        if (g.dirty) frame(now);
        if (next_event(wait, &e) && e.type == UE_KEY && e.value == 1 && g.pr.end && on_key(e.code)) g.dirty = 1;
    }
    return finish();
}

/* ================================================================ probe */
static int run_probe(void)
{
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo fx;
    char b[64];
    int fd = open(rpath("/dev/fb0"), O_RDONLY | O_CLOEXEC), keys = 0, ino;
    printf("byosrecovery=%d\ninput_event_bytes=%d\n", REC_PROTO, (int)sizeof(struct input_event));
    if (fd >= 0 && !ioctl(fd, FBIOGET_VSCREENINFO, &v) && !ioctl(fd, FBIOGET_FSCREENINFO, &fx)) {
        int pages = fx.line_length ? (int)(fx.smem_len / (fx.line_length * (v.yres ? v.yres : 1))) : 0;
        printf("fb xres=%u yres=%u xres_virtual=%u yres_virtual=%u bpp=%u line=%u smem=%u yoffset=%u pages=%d\n",
               v.xres, v.yres, v.xres_virtual, v.yres_virtual, v.bits_per_pixel, fx.line_length, fx.smem_len, v.yoffset, pages);
        printf("fb_ok=%d\n", v.xres == W && v.yres == H && v.bits_per_pixel == 16);
    } else printf("fb_ok=0\n");
    if (fd >= 0) close(fd);
    printf("backlight=%s\n", read_file(rpath("/sys/class/backlight/backlight_pwm0/brightness"), b, sizeof b) > 0 ? chomp(b) : "-");
    for (int i = 0; i < 32; i++) {
        char name[80] = "";
        unsigned char bits[KEY_MAX / 8 + 1];
        struct input_id id;
        const char *role = "-";
        fd = open(rpath(fmt("/dev/input/event%d", i)), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        memset(&id, 0, sizeof id); memset(bits, 0, sizeof bits);
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name); ioctl(fd, EVIOCGID, &id);
        if (strstr(name, "gpio-keys")) { role = "keys"; keys |= 1; }
        else if (strstr(name, "adc keyboard")) { role = "play-next"; keys |= 2; }
        else if (strstr(name, "ring-keys")) { role = "wheel"; keys |= 4; }
        else if (strstr(name, "goodix-ts")) role = id.bustype == BUS_VIRTUAL ? "touch-virtual" : "touch";
        printf("input event%d name=\"%s\" bus=0x%02x role=%s", i, name, id.bustype, role);
        if (!strcmp(role, "keys") && ioctl(fd, EVIOCGKEY(sizeof bits), bits) >= 0) printf(" prev_down=%d", bits[K_PREV / 8] >> (K_PREV % 8) & 1);
        printf("\n");
        close(fd);
    }
    printf("keys_ok=%d\n", keys == 7);
    printf("battery=%s", read_file(rpath("/sys/class/power_supply/battery/capacity"), b, sizeof b) > 0 ? chomp(b) : "-");
    printf(" status=%s", read_file(rpath("/sys/class/power_supply/battery/status"), b, sizeof b) > 0 ? chomp(b) : "-");
    printf(" usb=%s\n", read_file(rpath("/sys/class/power_supply/usb/online"), b, sizeof b) > 0 ? chomp(b) : "-");
    ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    printf("inotify=%d\n", ino >= 0);
    if (ino >= 0) close(ino);
    load_state();
    find_lang();
    printf("lang=%s\ntmp=%s\n", g.lang == LANG_ES ? "es" : "en", g.tmp);
    return 0;
}

/* ================================================================ entry */
static int rec_main(int argc, char **argv)
{
    const char *e;
    pid_t parent = getppid();
    memset(&g, 0, sizeof g);
    g.trace_fd = g.beat_fd = -1; g.sel = -1; g.shown_secs = -1;
    scpy(g.tmp, sizeof g.tmp, (e = getenv("REC_TMP")) && *e ? e : "/tmp/hibymod");
    scpy(g.root, sizeof g.root, (e = getenv("REC_ROOT")) ? e : "");
    if (argc < 2) goto usage;
    for (int i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : 0;
        if (!strcmp(a, "--host")) g.host = 1;
        else if (!v) goto usage;
        else if (!strcmp(a, "--tmp")) { scpy(g.tmp, sizeof g.tmp, v); i++; }
        else if (!strcmp(a, "--root")) { scpy(g.root, sizeof g.root, v); i++; }
        else if (!strcmp(a, "--keys")) { scpy(g.keys, sizeof g.keys, v); i++; }
        else if (!strcmp(a, "--shots")) { scpy(g.shots, sizeof g.shots, v); i++; }
        else if (!strcmp(a, "--file")) { scpy(g.prog, sizeof g.prog, v); i++; }
        else if (!strcmp(a, "--lang")) { g.lang = strcmp(v, "es") ? LANG_EN : LANG_ES; g.lang_fixed = 1; i++; }
        else goto usage;
    }
    if (!g.prog[0]) scpy(g.prog, sizeof g.prog, tpath("recovery.prog"));
    g.be = g.host ? &HOST : &DEVICE;
    if (!strcmp(argv[1], "probe")) return run_probe();
    if (strcmp(argv[1], "menu") && strcmp(argv[1], "progress")) goto usage;
    g.mode = strcmp(argv[1], "menu") ? M_PROGRESS : M_MENU;
    signal(SIGPIPE, SIG_IGN);
    if (!g.host) {
        /* the menu must not outlive the script that started it: nobody would read its decision
         * and it would keep the screen. SIGKILL when the parent dies; and if the parent died
         * before this line, leave now. */
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        if (getppid() != parent) return 9;
    }
    return g.mode == M_MENU ? run_menu() : run_progress();
usage:
    fprintf(stderr, "usage: byosrecovery menu|progress|probe [--tmp DIR] [--root DIR] [--lang es|en]\n"
                    "                    [--keys FILE] [--shots DIR] [--file FILE] [--host]\n");
    return 2;
}
#ifndef REC_NO_MAIN
int main(int argc, char **argv) { return rec_main(argc, argv); }
#endif
