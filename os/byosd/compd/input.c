/* input.c - input normaliser of byos-compd (see input.h).
 *
 * The unchanged shell (and apps, playctl, pwrpop) find their devices BY NAME, as on the stock
 * kernel: "goodix-ts" (touch, MT protocol A, 0..319 x 0..479, BTN_TOUCH; the shell refuses a
 * BUS_VIRTUAL one, hibyshell.c open_touch), "sa-ring-keys" (the wheel: KEY_LEFT/KEY_RIGHT read by
 * the shell's volume pill), "jz adc keyboard" (KEY_PLAYPAUSE/KEY_NEXTSONG, playctl/store),
 * "md-gpio-keys" (KEY_POWER/KEY_PREVIOUSSONG, pwrpop), "earpods_adc". Our kernel has mainline
 * drivers with other names, protocols and ranges. compd creates uinput clones with the stock
 * names (in the stock order, non-virtual bus ids), grabs the real devices and forwards their
 * events translated through a table: touch coordinates through the inverse of the display
 * scaling, key codes and rotary steps through the rules. The table is a small text file
 * (/etc/byos/input.conf) with built-in defaults per board. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <linux/uinput.h>
#include "fb.h"
#include "input.h"

#define BITS_LONG (8 * sizeof(long))
#define TBIT(a, b) (((a)[(b) / BITS_LONG] >> ((b) % BITS_LONG)) & 1)

/* ---------------------------------------------------------------- clones (stock names) */
struct clone { const char *name; int bus, touch, nkeys; int keys[12]; int fd; char sys[32]; };
static struct clone clones[] = {
    { "md-gpio-keys", BUS_HOST, 0, 2, { KEY_POWER, KEY_PREVIOUSSONG }, -1, "" },
    { "goodix-ts", BUS_I2C, 1, 0, { 0 }, -1, "" },
    { "jz adc keyboard", BUS_HOST, 0, 5, { KEY_PLAYPAUSE, KEY_NEXTSONG, KEY_PREVIOUSSONG, KEY_VOLUMEUP, KEY_VOLUMEDOWN }, -1, "" },
    { "sa-ring-keys", BUS_HOST, 0, 4, { KEY_LEFT, KEY_RIGHT, KEY_VOLUMEUP, KEY_VOLUMEDOWN }, -1, "" },
    { "earpods_adc", BUS_HOST, 0, 3, { KEY_PLAYPAUSE, KEY_VOLUMEUP, KEY_VOLUMEDOWN }, -1, "" },
};
#define NCLONE (int)(sizeof clones / sizeof clones[0])
#define TOUCH_CLONE 1

/* ---------------------------------------------------------------- rules */
enum { R_TOUCH, R_KEY, R_REL };
struct rule { int kind; char src[64]; int scode, axis, sign, clone, dcode, swap, invx, invy; };
static struct rule rules[48]; static int nrules;
static int bars_ignore;
static char board[16] = "r3ii";

static const struct { const char *n; int c; } keynames[] = {
    { "KEY_POWER", KEY_POWER }, { "KEY_VOLUMEUP", KEY_VOLUMEUP }, { "KEY_VOLUMEDOWN", KEY_VOLUMEDOWN },
    { "KEY_PLAYPAUSE", KEY_PLAYPAUSE }, { "KEY_NEXTSONG", KEY_NEXTSONG }, { "KEY_PREVIOUSSONG", KEY_PREVIOUSSONG },
    { "KEY_LEFT", KEY_LEFT }, { "KEY_RIGHT", KEY_RIGHT }, { "KEY_UP", KEY_UP }, { "KEY_DOWN", KEY_DOWN },
    { "KEY_ENTER", KEY_ENTER }, { "KEY_BACK", KEY_BACK }, { "KEY_MENU", KEY_MENU }, { "KEY_HOME", KEY_HOME },
    { "KEY_PLAY", KEY_PLAY }, { "KEY_PAUSE", KEY_PAUSE }, { "KEY_STOPCD", KEY_STOPCD }, { "KEY_MUTE", KEY_MUTE },
    { "KEY_NEXT", KEY_NEXT }, { "KEY_PREVIOUS", KEY_PREVIOUS }, { "KEY_SELECT", KEY_SELECT }, { "KEY_SLEEP", KEY_SLEEP },
    { "KEY_WAKEUP", KEY_WAKEUP }, { "KEY_HOLD", 0x1ff },
    { "REL_X", REL_X }, { "REL_Y", REL_Y }, { "REL_WHEEL", REL_WHEEL }, { "REL_HWHEEL", REL_HWHEEL }, { "REL_DIAL", REL_DIAL },
};
static int code_of(const char *s)
{
    char *e; long v = strtol(s, &e, 0);
    if (*s && !*e) return (int)v;
    for (unsigned i = 0; i < sizeof keynames / sizeof keynames[0]; i++) if (!strcasecmp(keynames[i].n, s)) return keynames[i].c;
    return -1;
}
static int clone_of(const char *s) { for (int i = 0; i < NCLONE; i++) if (!strcmp(clones[i].name, s)) return i; return -1; }

/* one line of the table: tokens, double quotes group words */
static int tokens(char *l, char **tv, int max)
{
    int n = 0;
    while (*l && n < max) {
        while (*l == ' ' || *l == '\t' || *l == '\r' || *l == '\n') l++;
        if (!*l || *l == '#') break;
        if (*l == '"') { tv[n++] = ++l; while (*l && *l != '"') l++; if (*l) *l++ = 0; continue; }
        tv[n++] = l; while (*l && *l != ' ' && *l != '\t' && *l != '\r' && *l != '\n') l++;
        if (*l) *l++ = 0;
    }
    return n;
}
static int parse_line(char *line, int lineno)
{
    char *t[10]; int n = tokens(line, t, 10);
    if (!n) return 0;
    struct rule r; memset(&r, 0, sizeof r);
    if (!strcmp(t[0], "bars") && n >= 2) { bars_ignore = !strcmp(t[1], "ignore"); return 0; }
    if (!strcmp(t[0], "board")) return 0;
    if (nrules >= (int)(sizeof rules / sizeof rules[0])) return -1;
    if (!strcmp(t[0], "touch") && n >= 2) {
        r.kind = R_TOUCH; snprintf(r.src, sizeof r.src, "%s", t[1]); r.clone = TOUCH_CLONE;
        for (int i = 2; i < n; i++) { if (!strcmp(t[i], "swap_xy")) r.swap = 1; else if (!strcmp(t[i], "invert_x")) r.invx = 1; else if (!strcmp(t[i], "invert_y")) r.invy = 1; }
    } else if (!strcmp(t[0], "key") && n >= 5) {
        r.kind = R_KEY; snprintf(r.src, sizeof r.src, "%s", t[1]);
        r.scode = code_of(t[2]); r.clone = clone_of(t[3]); r.dcode = code_of(t[4]);
        if (r.scode < 0 || r.clone < 0 || r.dcode < 0) goto bad;
    } else if (!strcmp(t[0], "rel") && n >= 6) {
        r.kind = R_REL; snprintf(r.src, sizeof r.src, "%s", t[1]);
        r.axis = code_of(t[2]); r.sign = t[3][0] == '-' ? -1 : 1; r.clone = clone_of(t[4]); r.dcode = code_of(t[5]);
        if (r.axis < 0 || r.clone < 0 || r.dcode < 0) goto bad;
    } else goto bad;
    rules[nrules++] = r;
    return 0;
bad:
    fprintf(stderr, "compd: input.conf:%d: not understood\n", lineno);
    return -1;
}

/* built-in tables. Mainline names to be confirmed on the hardware (patterns, case-insensitive):
 *   R3 II: Goodix GT9xx ("Goodix Capacitive TouchScreen", 320x480 panel coordinates),
 *          gpio-keys (power, prev), adc-keys (play/pause, next, volume), rotary-encoder (wheel)
 *   R1:    CST816S/Hynitron touch with 480x800 coordinates, gpio-keys, adc-keys */
static const char *const tab_r3ii[] = {
    "touch \"Goodix Capacitive TouchScreen\"",
    "touch \"goodix*\"",
    "key \"gpio-keys*\" KEY_POWER \"md-gpio-keys\" KEY_POWER",
    "key \"gpio-keys*\" KEY_PREVIOUSSONG \"md-gpio-keys\" KEY_PREVIOUSSONG",
    "key \"adc-keys*\" KEY_PLAYPAUSE \"jz adc keyboard\" KEY_PLAYPAUSE",
    "key \"adc-keys*\" KEY_NEXTSONG \"jz adc keyboard\" KEY_NEXTSONG",
    "key \"adc-keys*\" KEY_PREVIOUSSONG \"md-gpio-keys\" KEY_PREVIOUSSONG",
    "key \"adc-keys*\" KEY_VOLUMEUP \"jz adc keyboard\" KEY_VOLUMEUP",
    "key \"adc-keys*\" KEY_VOLUMEDOWN \"jz adc keyboard\" KEY_VOLUMEDOWN",
    "rel \"rotary*\" REL_X + \"sa-ring-keys\" KEY_RIGHT",
    "rel \"rotary*\" REL_X - \"sa-ring-keys\" KEY_LEFT",
    "bars clamp", 0 };
static const char *const tab_r1[] = {
    "touch \"*cst8*\"",
    "touch \"hynitron*\"",
    "touch \"*touchscreen*\"",
    "key \"gpio-keys*\" KEY_POWER \"md-gpio-keys\" KEY_POWER",
    "key \"gpio-keys*\" KEY_PREVIOUSSONG \"md-gpio-keys\" KEY_PREVIOUSSONG",
    "key \"gpio-keys*\" KEY_VOLUMEUP \"jz adc keyboard\" KEY_VOLUMEUP",
    "key \"gpio-keys*\" KEY_VOLUMEDOWN \"jz adc keyboard\" KEY_VOLUMEDOWN",
    "key \"adc-keys*\" KEY_PLAYPAUSE \"jz adc keyboard\" KEY_PLAYPAUSE",
    "key \"adc-keys*\" KEY_NEXTSONG \"jz adc keyboard\" KEY_NEXTSONG",
    "key \"adc-keys*\" KEY_PREVIOUSSONG \"md-gpio-keys\" KEY_PREVIOUSSONG",
    "key \"adc-keys*\" KEY_VOLUMEUP \"jz adc keyboard\" KEY_VOLUMEUP",
    "key \"adc-keys*\" KEY_VOLUMEDOWN \"jz adc keyboard\" KEY_VOLUMEDOWN",
    "bars clamp", 0 };

static void detect_board(void)
{
    char b[512]; int f = open("/proc/device-tree/compatible", O_RDONLY), n = 0;
    if (f >= 0) { n = (int)read(f, b, sizeof b - 1); close(f); }
    if (n > 0) {
        b[n] = 0;
        for (int i = 0; i < n; i += (int)strlen(b + i) + 1) {
            const char *c = strchr(b + i, ','); c = c ? c + 1 : b + i;
            if (!strcasecmp(c, "r1")) { strcpy(board, "r1"); return; }
            if (!strncasecmp(c, "r3", 2)) { strcpy(board, "r3ii"); return; }
        }
    }
    f = open("/proc/device-tree/model", O_RDONLY); n = 0;
    if (f >= 0) { n = (int)read(f, b, sizeof b - 1); close(f); }
    if (n > 0) { b[n] = 0; for (char *p = b; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32; if (strstr(b, " r1")) strcpy(board, "r1"); }
}

static int load_table(const char *conf)
{
    nrules = 0; bars_ignore = 0;
    FILE *f = fopen(conf ? conf : "/etc/byos/input.conf", "r");
    if (f) {
        char line[256]; int ln = 0, err = 0;
        /* a file may hold several boards: lines after "board X" apply to X only */
        int mine = 1;
        while (fgets(line, sizeof line, f)) {
            ln++;
            char tmp[256]; snprintf(tmp, sizeof tmp, "%s", line); char *t[3];
            if (tokens(tmp, t, 3) >= 2 && !strcmp(t[0], "board")) { mine = !strcmp(t[1], board) || !strcmp(t[1], "*"); continue; }
            if (mine && parse_line(line, ln)) err++;
        }
        fclose(f);
        fprintf(stderr, "compd: input table %s (%d rules, board %s%s)\n", conf ? conf : "/etc/byos/input.conf", nrules, board, err ? ", with errors" : "");
        return 0;
    }
    if (conf) { fprintf(stderr, "compd: %s: %s\n", conf, strerror(errno)); return -1; }
    const char *const *tab = !strcmp(board, "r1") ? tab_r1 : tab_r3ii;
    for (int i = 0; tab[i]; i++) { char l[160]; snprintf(l, sizeof l, "%s", tab[i]); parse_line(l, i + 1); }
    fprintf(stderr, "compd: input table built-in %s (%d rules)\n", board, nrules);
    return 0;
}
static int name_match(const char *pat, const char *name)
{
    char p[64], n[80]; int i;
    for (i = 0; pat[i] && i < 63; i++) p[i] = (char)(pat[i] >= 'A' && pat[i] <= 'Z' ? pat[i] + 32 : pat[i]);
    p[i] = 0;
    for (i = 0; name[i] && i < 79; i++) n[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
    n[i] = 0;
    return !fnmatch(p, n, 0);
}

/* ---------------------------------------------------------------- touch translation core */
void tsrc_reset(struct tsrc *t)
{
    t->slot = 0; for (int i = 0; i < 10; i++) { t->sid[i] = -1; t->sx[i] = t->sy[i] = 0; }
    t->ax = t->ay = t->an = 0; t->a_have = 0; t->fx = t->fy = 0; t->abtn = -1; t->prim = -1; t->locked = 0; t->out_down = 0; t->skip = 0;
}
static int ev(struct input_event *o, int type, int code, int value) { memset(o, 0, sizeof *o); o->type = (uint16_t)type; o->code = (uint16_t)code; o->value = value; return 1; }

int tsrc_feed(struct tsrc *t, const struct fbdev *panel, const struct input_event *e, struct input_event *out)
{
    if (e->type == EV_ABS) {
        int v = e->value;
        if (t->proto == 2) {
            if (e->code == ABS_MT_SLOT) t->slot = v >= 0 && v < 10 ? v : 9;
            else if (e->code == ABS_MT_TRACKING_ID) t->sid[t->slot] = v;
            else if (e->code == ABS_MT_POSITION_X) t->sx[t->slot] = v;
            else if (e->code == ABS_MT_POSITION_Y) t->sy[t->slot] = v;
        } else if (t->proto == 1) {
            if (e->code == ABS_MT_POSITION_X) { t->ax = v; t->a_have = 1; }
            else if (e->code == ABS_MT_POSITION_Y) { t->ay = v; t->a_have = 1; }
        } else {
            if (e->code == ABS_X) t->ax = v; else if (e->code == ABS_Y) t->ay = v;
        }
        return 0;
    }
    if (e->type == EV_KEY && e->code == BTN_TOUCH) { t->abtn = e->value; return 0; }
    if (e->type != EV_SYN) return 0;
    if (e->code == SYN_MT_REPORT) { if (t->a_have) { if (!t->an) { t->fx = t->ax; t->fy = t->ay; } t->an++; } t->a_have = 0; return 0; }
    if (e->code != SYN_REPORT) return 0;
    int down = 0, rx = 0, ry = 0;
    if (t->proto == 2) {
        int any = -1;
        for (int i = 0; i < 10; i++) if (t->sid[i] >= 0) { any = i; break; }
        if (t->locked) { if (any < 0) t->locked = 0; }
        else {
            if (t->prim < 0 && any >= 0) t->prim = any;
            if (t->prim >= 0 && t->sid[t->prim] < 0) { t->prim = -1; if (any >= 0) t->locked = 1; }
            else if (t->prim >= 0) { down = 1; rx = t->sx[t->prim]; ry = t->sy[t->prim]; }
        }
    } else if (t->proto == 1) {
        down = t->an > 0 && t->abtn != 0; rx = t->fx; ry = t->fy; t->an = 0; t->a_have = 0;
    } else { down = t->abtn > 0; rx = t->ax; ry = t->ay; }
    int n = 0;
    if (down) {
        int minx = t->minx, maxx = t->maxx, miny = t->miny, maxy = t->maxy;
        if (t->swap) { int q = rx; rx = ry; ry = q; q = minx; minx = miny; miny = q; q = maxx; maxx = maxy; maxy = q; }
        long px = (long)(rx - minx) * panel->xres / (maxx - minx + 1), py = (long)(ry - miny) * panel->yres / (maxy - miny + 1);
        if (px < 0) px = 0;
        if (py < 0) py = 0;
        if (px >= panel->xres) px = panel->xres - 1;
        if (py >= panel->yres) py = panel->yres - 1;
        if (t->invx) px = panel->xres - 1 - px;
        if (t->invy) py = panel->yres - 1 - py;
        int lx, ly, bar = fb_panel_to_logical(panel, (int)px, (int)py, &lx, &ly);
        if (!t->out_down && !t->skip && bar && t->ignore_bars) t->skip = 1;
        if (t->skip) return 0;
        if (t->out_down && lx == t->out_x && ly == t->out_y) return 0;
        if (!t->out_down) n += ev(&out[n], EV_KEY, BTN_TOUCH, 1);
        n += ev(&out[n], EV_ABS, ABS_MT_TOUCH_MAJOR, 22);
        n += ev(&out[n], EV_ABS, ABS_MT_WIDTH_MAJOR, 22);
        n += ev(&out[n], EV_ABS, ABS_MT_POSITION_X, lx);
        n += ev(&out[n], EV_ABS, ABS_MT_POSITION_Y, ly);
        n += ev(&out[n], EV_ABS, ABS_MT_TRACKING_ID, 0);
        n += ev(&out[n], EV_SYN, SYN_MT_REPORT, 0);
        n += ev(&out[n], EV_SYN, SYN_REPORT, 0);
        t->out_down = 1; t->out_x = lx; t->out_y = ly;
        return n;
    }
    if (t->skip) { t->skip = 0; return 0; }
    if (!t->out_down) return 0;
    n += ev(&out[n], EV_KEY, BTN_TOUCH, 0);
    n += ev(&out[n], EV_SYN, SYN_MT_REPORT, 0);
    n += ev(&out[n], EV_SYN, SYN_REPORT, 0);
    t->out_down = 0;
    return n;
}

/* ---------------------------------------------------------------- devices */
struct source { int fd, touch; char name[80], node[24]; struct tsrc ts; };
static struct source srcs[12]; static int nsrc;
static int ino = -1, active, verb;
static const struct fbdev *pan;
static unsigned long dropped_keys;

int input_active(void) { return active; }
const char *input_board(void) { return board; }

static int mkclone(struct clone *c)
{
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) { fprintf(stderr, "compd: /dev/uinput: %s\n", strerror(errno)); return -1; }
    struct uinput_user_dev u; memset(&u, 0, sizeof u);
    snprintf(u.name, sizeof u.name, "%s", c->name);
    u.id.bustype = (uint16_t)c->bus; u.id.vendor = 0x4259; u.id.product = 0x0100 + (uint16_t)(c - clones); u.id.version = 1;
    ioctl(fd, UI_SET_EVBIT, EV_SYN); ioctl(fd, UI_SET_EVBIT, EV_KEY);
    if (c->touch) {
        ioctl(fd, UI_SET_KEYBIT, BTN_TOUCH); ioctl(fd, UI_SET_EVBIT, EV_ABS);
        static const int ax[] = { ABS_MT_TOUCH_MAJOR, ABS_MT_WIDTH_MAJOR, ABS_MT_POSITION_X, ABS_MT_POSITION_Y, ABS_MT_TRACKING_ID };
        static const int mx[] = { 255, 255, LW - 1, LH - 1, 255 };
        for (int i = 0; i < 5; i++) { ioctl(fd, UI_SET_ABSBIT, ax[i]); u.absmin[ax[i]] = 0; u.absmax[ax[i]] = mx[i]; }
        ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_DIRECT);
    } else for (int i = 0; i < c->nkeys; i++) ioctl(fd, UI_SET_KEYBIT, c->keys[i]);
    /* keys a rule sends to this clone must exist on it */
    for (int i = 0; i < nrules; i++) if (rules[i].kind != R_TOUCH && rules[i].clone == (int)(c - clones)) ioctl(fd, UI_SET_KEYBIT, rules[i].dcode);
    if (write(fd, &u, sizeof u) != (ssize_t)sizeof u || ioctl(fd, UI_DEV_CREATE)) { fprintf(stderr, "compd: uinput %s: %s\n", c->name, strerror(errno)); close(fd); return -1; }
    ioctl(fd, UI_GET_SYSNAME(sizeof c->sys), c->sys);
    c->fd = fd;
    return 0;
}
static int is_clone_node(const char *node)
{
    /* /sys/class/input/<inputN>/<eventM> for each clone */
    for (int i = 0; i < NCLONE; i++) {
        if (!clones[i].sys[0]) continue;
        char p[96]; snprintf(p, sizeof p, "/sys/class/input/%s/%s", clones[i].sys, node);
        if (!access(p, F_OK)) return 1;
    }
    return 0;
}
static void emit(int c, const struct input_event *e, int n)
{
    if (c < 0 || clones[c].fd < 0 || n <= 0) return;
    if (write(clones[c].fd, e, (size_t)n * sizeof *e) < 0 && verb) fprintf(stderr, "compd: clone %s: %s\n", clones[c].name, strerror(errno));
}
static void key_out(int c, int code, int value)
{
    struct input_event e[2]; ev(&e[0], EV_KEY, code, value); ev(&e[1], EV_SYN, SYN_REPORT, 0); emit(c, e, 2);
}

static void try_source(const char *node)
{
    if (nsrc >= (int)(sizeof srcs / sizeof srcs[0]) || strncmp(node, "event", 5) || is_clone_node(node)) return;
    for (int i = 0; i < nsrc; i++) if (!strcmp(srcs[i].node, node)) return;
    char p[40]; snprintf(p, sizeof p, "/dev/input/%s", node);
    int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return;
    char name[80] = ""; ioctl(fd, EVIOCGNAME(sizeof name), name);
    unsigned long absb[(ABS_MAX + BITS_LONG) / BITS_LONG]; memset(absb, 0, sizeof absb);
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof absb), absb);
    int touch_rule = -1, other = 0;
    for (int i = 0; i < nrules; i++) {
        if (!name_match(rules[i].src, name) && strcmp(rules[i].src, "*")) continue;
        if (rules[i].kind == R_TOUCH && touch_rule < 0 && (TBIT(absb, ABS_MT_POSITION_X) || TBIT(absb, ABS_X))) touch_rule = i;
        else if (rules[i].kind != R_TOUCH && strcmp(rules[i].src, "*")) other = 1;
    }
    if (touch_rule < 0 && !other) { close(fd); return; }
    struct source *s = &srcs[nsrc]; memset(s, 0, sizeof *s);
    s->fd = fd; snprintf(s->name, sizeof s->name, "%s", name); snprintf(s->node, sizeof s->node, "%s", node);
    if (touch_rule >= 0) {
        struct rule *r = &rules[touch_rule]; struct input_absinfo ai;
        s->touch = 1; tsrc_reset(&s->ts);
        s->ts.proto = TBIT(absb, ABS_MT_SLOT) ? 2 : TBIT(absb, ABS_MT_POSITION_X) ? 1 : 0;
        int cx = s->ts.proto ? ABS_MT_POSITION_X : ABS_X, cy = s->ts.proto ? ABS_MT_POSITION_Y : ABS_Y;
        s->ts.minx = 0; s->ts.maxx = pan->xres - 1; s->ts.miny = 0; s->ts.maxy = pan->yres - 1;
        if (!ioctl(fd, EVIOCGABS(cx), &ai) && ai.maximum > ai.minimum) { s->ts.minx = ai.minimum; s->ts.maxx = ai.maximum; }
        if (!ioctl(fd, EVIOCGABS(cy), &ai) && ai.maximum > ai.minimum) { s->ts.miny = ai.minimum; s->ts.maxy = ai.maximum; }
        s->ts.swap = r->swap; s->ts.invx = r->invx; s->ts.invy = r->invy; s->ts.ignore_bars = bars_ignore;
    }
    int g = ioctl(fd, EVIOCGRAB, 1);
    fprintf(stderr, "compd: input %s \"%s\" -> %s%s (x %d..%d y %d..%d%s)\n", node, name, s->touch ? "goodix-ts" : "keys",
            g ? " (not grabbed)" : "", s->ts.minx, s->ts.maxx, s->ts.miny, s->ts.maxy,
            s->touch ? (s->ts.proto == 2 ? ", MT-B" : s->ts.proto == 1 ? ", MT-A" : ", single") : "");
    nsrc++;
}
static void drop_source(int i)
{
    fprintf(stderr, "compd: input %s \"%s\" gone\n", srcs[i].node, srcs[i].name);
    if (srcs[i].touch && srcs[i].ts.out_down) input_touch_release();
    close(srcs[i].fd);
    srcs[i] = srcs[--nsrc];
}
static void scan_all(void)
{
    DIR *d = opendir("/dev/input"); struct dirent *e;
    while (d && (e = readdir(d))) try_source(e->d_name);
    if (d) closedir(d);
}
/* stock-named devices made by somebody else (the stock kernel, or hibyinput in the VM harness) */
static int stock_present(void)
{
    DIR *d = opendir("/dev/input"); struct dirent *e; int found = 0;
    while (d && (e = readdir(d)) && !found) {
        if (strncmp(e->d_name, "event", 5) || is_clone_node(e->d_name)) continue;
        char p[40], name[80] = ""; snprintf(p, sizeof p, "/dev/input/%s", e->d_name);
        int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC); if (fd < 0) continue;
        ioctl(fd, EVIOCGNAME(sizeof name), name); close(fd);
        if (!strcmp(name, "goodix-ts") || !strcmp(name, "sa-ring-keys")) found = 1;
    }
    if (d) closedir(d);
    return found;
}

int input_init(const char *b, const char *conf, const struct fbdev *panel, int verbose)
{
    pan = panel; verb = verbose;
    if (b) snprintf(board, sizeof board, "%s", b); else detect_board();
    if (stock_present()) { fprintf(stderr, "compd: stock-named input devices already exist: no clones (input normaliser off)\n"); return 1; }
    if (load_table(conf)) return -1;
    for (int i = 0; i < NCLONE; i++) if (mkclone(&clones[i])) return -1;
    ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (ino >= 0 && inotify_add_watch(ino, "/dev/input", IN_CREATE | IN_ATTRIB) < 0) { close(ino); ino = -1; }
    scan_all();
    active = 1;
    fprintf(stderr, "compd: input clones created (%d sources)\n", nsrc);
    return 0;
}

int input_pollfds(struct pollfd *p, int max)
{
    int n = 0;
    if (!active) return 0;
    if (ino >= 0 && n < max) { p[n].fd = ino; p[n].events = POLLIN; p[n].revents = 0; n++; }
    for (int i = 0; i < nsrc && n < max; i++) { p[n].fd = srcs[i].fd; p[n].events = POLLIN; p[n].revents = 0; n++; }
    return n;
}

static void key_event(struct source *s, const struct input_event *e)
{
    if (e->type == EV_KEY) {
        for (int i = 0; i < nrules; i++) {
            struct rule *r = &rules[i];
            if (r->kind == R_KEY && r->scode == e->code && (name_match(r->src, s->name) || !strcmp(r->src, "*"))) { key_out(r->clone, r->dcode, e->value); return; }
        }
        for (int c = 0; c < NCLONE; c++) for (int k = 0; k < clones[c].nkeys; k++)
            if (clones[c].keys[k] == e->code) { key_out(c, e->code, e->value); return; }   /* same code on the first clone that has it */
        dropped_keys++;
        if (verb) fprintf(stderr, "compd: key %d from \"%s\" not mapped (dropped %lu)\n", e->code, s->name, dropped_keys);
    } else if (e->type == EV_REL && e->value) {
        for (int i = 0; i < nrules; i++) {
            struct rule *r = &rules[i];
            if (r->kind != R_REL || r->axis != e->code || (e->value > 0) != (r->sign > 0) || !(name_match(r->src, s->name) || !strcmp(r->src, "*"))) continue;
            int k = e->value < 0 ? -e->value : e->value; if (k > 8) k = 8;
            while (k--) { key_out(r->clone, r->dcode, 1); key_out(r->clone, r->dcode, 0); }
            return;
        }
    }
}

void input_handle(const struct pollfd *p, int n)
{
    if (!active) return;
    int k = 0;
    if (ino >= 0 && k < n && p[k].fd == ino) {
        if (p[k].revents & POLLIN) {
            char b[1024] __attribute__((aligned(8))); ssize_t r;
            while ((r = read(ino, b, sizeof b)) > 0) {
                for (char *q = b; q < b + r; ) { struct inotify_event *ie = (struct inotify_event *)q; if (ie->len) try_source(ie->name); q += sizeof *ie + ie->len; }
            }
        }
        k++;
    }
    for (; k < n; k++) {
        int i = -1; for (int j = 0; j < nsrc; j++) if (srcs[j].fd == p[k].fd) { i = j; break; }
        if (i < 0) continue;
        if (p[k].revents & (POLLERR | POLLHUP | POLLNVAL)) { drop_source(i); continue; }
        if (!(p[k].revents & POLLIN)) continue;
        struct source *s = &srcs[i];
        struct input_event e[64], out[16]; ssize_t r;
        while ((r = read(s->fd, e, sizeof e)) > 0) {
            for (int j = 0; j < (int)(r / (ssize_t)sizeof e[0]); j++) {
                if (s->touch) {
                    if (e[j].type == EV_SYN && e[j].code == SYN_DROPPED) continue;    /* the next report carries the state */
                    int m = tsrc_feed(&s->ts, pan, &e[j], out);
                    if (m) emit(TOUCH_CLONE, out, m);
                } else key_event(s, &e[j]);
            }
        }
        if (r < 0 && errno == ENODEV) drop_source(i);
    }
}

void input_touch_release(void)
{
    if (clones[TOUCH_CLONE].fd < 0) return;
    struct input_event e[3]; int n = 0;
    n += ev(&e[n], EV_KEY, BTN_TOUCH, 0); n += ev(&e[n], EV_SYN, SYN_MT_REPORT, 0); n += ev(&e[n], EV_SYN, SYN_REPORT, 0);
    emit(TOUCH_CLONE, e, n);
    for (int i = 0; i < nsrc; i++) if (srcs[i].touch) { srcs[i].ts.out_down = 0; }
}

/* ---------------------------------------------------------------- selftest of the core */
static int feed_seq(struct tsrc *t, const struct fbdev *f, const int (*seq)[3], int n, struct input_event *out, int max)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        struct input_event e; ev(&e, seq[i][0], seq[i][1], seq[i][2]);
        struct input_event o[16]; int k = tsrc_feed(t, f, &e, o);
        for (int j = 0; j < k && m < max; j++) out[m++] = o[j];
    }
    return m;
}
static int last_pos(const struct input_event *o, int n, int *x, int *y, int *down)
{
    int got = 0;
    for (int i = 0; i < n; i++) {
        if (o[i].type == EV_ABS && o[i].code == ABS_MT_POSITION_X) { *x = o[i].value; got = 1; }
        if (o[i].type == EV_ABS && o[i].code == ABS_MT_POSITION_Y) *y = o[i].value;
        if (o[i].type == EV_KEY && o[i].code == BTN_TOUCH) *down = o[i].value;
    }
    return got;
}
int input_selftest(const struct fbdev *f)
{
    int fails = 0; struct input_event o[64]; int x = -1, y = -1, d = -1, n;
    struct tsrc t; memset(&t, 0, sizeof t);
    /* 1. protocol B, coordinates = panel pixels: a centre touch, a move, a second finger, lift */
    tsrc_reset(&t); t.proto = 2; t.minx = 0; t.maxx = f->xres - 1; t.miny = 0; t.maxy = f->yres - 1;
    int cx, cy; fb_logical_to_panel(f, 160, 240, &cx, &cy);
    const int b1[][3] = { { EV_ABS, ABS_MT_SLOT, 0 }, { EV_ABS, ABS_MT_TRACKING_ID, 7 }, { EV_ABS, ABS_MT_POSITION_X, cx }, { EV_ABS, ABS_MT_POSITION_Y, cy },
                          { EV_KEY, BTN_TOUCH, 1 }, { EV_SYN, SYN_REPORT, 0 } };
    n = feed_seq(&t, f, b1, 6, o, 64); last_pos(o, n, &x, &y, &d);
    if (!(d == 1 && x == 160 && y == 240)) { fprintf(stderr, "selftest: B down got %d %d,%d\n", d, x, y); fails++; }
    const int b2[][3] = { { EV_ABS, ABS_MT_SLOT, 1 }, { EV_ABS, ABS_MT_TRACKING_ID, 8 }, { EV_ABS, ABS_MT_POSITION_X, 5 }, { EV_ABS, ABS_MT_POSITION_Y, 5 },
                          { EV_ABS, ABS_MT_SLOT, 0 }, { EV_ABS, ABS_MT_POSITION_X, cx + 30 }, { EV_SYN, SYN_REPORT, 0 } };
    n = feed_seq(&t, f, b2, 7, o, 64); last_pos(o, n, &x, &y, &d);
    int ex, ey; fb_panel_to_logical(f, cx + 30, cy, &ex, &ey);
    if (!(d == 1 && x == ex && y == 240)) { fprintf(stderr, "selftest: B move with 2nd finger got %d,%d want %d,240\n", x, y, ex); fails++; }
    const int b3[][3] = { { EV_ABS, ABS_MT_SLOT, 0 }, { EV_ABS, ABS_MT_TRACKING_ID, -1 }, { EV_SYN, SYN_REPORT, 0 },
                          { EV_ABS, ABS_MT_SLOT, 1 }, { EV_ABS, ABS_MT_POSITION_X, 50 }, { EV_SYN, SYN_REPORT, 0 } };
    n = feed_seq(&t, f, b3, 6, o, 64); d = -1; x = -1; last_pos(o, n, &x, &y, &d);
    if (!(d == 0 && x == -1)) { fprintf(stderr, "selftest: B primary lift: down %d x %d (want up, no jump)\n", d, x); fails++; }
    const int b4[][3] = { { EV_ABS, ABS_MT_TRACKING_ID, -1 }, { EV_SYN, SYN_REPORT, 0 } };
    n = feed_seq(&t, f, b4, 2, o, 64); if (n) { fprintf(stderr, "selftest: B second lift emitted %d events\n", n); fails++; }
    /* 2. single touch with a 0..4095 range and swapped/inverted axes (rotated controller) */
    tsrc_reset(&t); t.proto = 0; t.minx = 0; t.maxx = 4095; t.miny = 0; t.maxy = 4095; t.swap = 1; t.invy = 1;
    const int s1[][3] = { { EV_ABS, ABS_X, 0 }, { EV_ABS, ABS_Y, 0 }, { EV_KEY, BTN_TOUCH, 1 }, { EV_SYN, SYN_REPORT, 0 } };
    n = feed_seq(&t, f, s1, 4, o, 64); last_pos(o, n, &x, &y, &d);
    int wx, wy; fb_panel_to_logical(f, 0, f->yres - 1, &wx, &wy);
    if (!(d == 1 && x == wx && y == wy)) { fprintf(stderr, "selftest: ST swap/invert got %d,%d want %d,%d\n", x, y, wx, wy); fails++; }
    const int s2[][3] = { { EV_KEY, BTN_TOUCH, 0 }, { EV_SYN, SYN_REPORT, 0 } };
    n = feed_seq(&t, f, s2, 2, o, 64); d = -1; last_pos(o, n, &x, &y, &d);
    if (d != 0) { fprintf(stderr, "selftest: ST up missing\n"); fails++; }
    /* 3. protocol A source (stock-like goodix) with 2 contacts: the first wins */
    tsrc_reset(&t); t.proto = 1; t.minx = 0; t.maxx = f->xres - 1; t.miny = 0; t.maxy = f->yres - 1;
    const int a1[][3] = { { EV_KEY, BTN_TOUCH, 1 }, { EV_ABS, ABS_MT_POSITION_X, cx }, { EV_ABS, ABS_MT_POSITION_Y, cy }, { EV_SYN, SYN_MT_REPORT, 0 },
                          { EV_ABS, ABS_MT_POSITION_X, 3 }, { EV_ABS, ABS_MT_POSITION_Y, 3 }, { EV_SYN, SYN_MT_REPORT, 0 }, { EV_SYN, SYN_REPORT, 0 } };
    n = feed_seq(&t, f, a1, 8, o, 64); last_pos(o, n, &x, &y, &d);
    if (!(d == 1 && x == 160 && y == 240)) { fprintf(stderr, "selftest: A first contact got %d,%d\n", x, y); fails++; }
    /* 4. bars: start on the bottom bar -> clamped to the last row (edge gestures still work) or ignored */
    if (f->offy > 0) {
        for (int ig = 0; ig < 2; ig++) {
            tsrc_reset(&t); t.proto = 2; t.minx = 0; t.maxx = f->xres - 1; t.miny = 0; t.maxy = f->yres - 1; t.ignore_bars = ig;
            const int g1[][3] = { { EV_ABS, ABS_MT_TRACKING_ID, 1 }, { EV_ABS, ABS_MT_POSITION_X, f->xres / 2 }, { EV_ABS, ABS_MT_POSITION_Y, f->yres - 2 }, { EV_SYN, SYN_REPORT, 0 } };
            n = feed_seq(&t, f, g1, 4, o, 64); x = y = d = -1; last_pos(o, n, &x, &y, &d);
            if (ig ? n != 0 : !(d == 1 && y == LH - 1)) { fprintf(stderr, "selftest: bar (%s) got n %d y %d\n", ig ? "ignore" : "clamp", n, y); fails++; }
        }
    }
    fprintf(stderr, "selftest: touch translation %s (%dx%d panel, scale %s)\n", fails ? "FAIL" : "ok", f->xres, f->yres,
            f->scale == SC_3_2 ? "1.5" : f->scale == SC_2 ? "2" : "1");
    return fails;
}
