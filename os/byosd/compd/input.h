/* input.h - input normaliser of byos-compd: real (mainline-named) evdev devices -> uinput clones
 * with the stock HiBy names, ranges and protocol that the unchanged shell opens by name. */
#ifndef BYOS_INPUT_H
#define BYOS_INPUT_H
#include <poll.h>
#include <stdint.h>
#include <linux/input.h>

struct fbdev;

/* board: "r3ii", "r1" or 0 (device tree); conf: file or 0 (/etc/byos/input.conf if present).
 * Returns 0 = running, 1 = disabled (stock-named devices already exist), -1 = error. */
int  input_init(const char *board, const char *conf, const struct fbdev *panel, int verbose);
int  input_pollfds(struct pollfd *p, int max);          /* fds to poll, appended to p */
void input_handle(const struct pollfd *p, int n);       /* the same entries after poll() */
void input_touch_release(void);                         /* finger up on the touch clone */
int  input_active(void);
const char *input_board(void);

/* ---- pure translation core (used by the daemon and by --selftest) ---- */
struct tsrc {                     /* one real touch device */
    int proto;                    /* 0 single-touch ABS_X/Y, 1 MT protocol A, 2 MT protocol B */
    int minx, maxx, miny, maxy;   /* raw ranges (EVIOCGABS) */
    int swap, invx, invy, ignore_bars;
    /* state */
    int slot, sid[10], sx[10], sy[10];
    int ax, ay, an, abtn;         /* protocol A frame (an contacts) / single touch */
    int a_have, fx, fy;           /* protocol A: position seen in this contact; first contact */
    int prim;                     /* B: primary slot (-1 none); A/ST: 1 while down */
    int locked;                   /* primary lifted while others stay: ignore until all up */
    int out_down, out_x, out_y;   /* what the clone has */
    int skip;                     /* contact started on a bar with ignore_bars */
};
void tsrc_reset(struct tsrc *t);
/* feed one raw event; at SYN_REPORT writes up to 9 clone events (stock protocol A) to out and
 * returns their number */
int  tsrc_feed(struct tsrc *t, const struct fbdev *panel, const struct input_event *e, struct input_event *out);
int  input_selftest(const struct fbdev *panel);
#endif
