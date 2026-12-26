/* motion.inc.c - movement shared by the whole shell: springs, the rubber band of iOS and the scroll
 * of a list. Everything is solved exactly for the time that really passed, so a frame that comes
 * late (music decoding, a cover loading) changes how often the screen is drawn, never the path of
 * the animation: the old step-by-step springs overshot or stalled when frames were 40-90 ms apart. */

/* ---- spring (SwiftUI's spring(response:dampingFraction:))
 * response: seconds it would take one swing; damping: 1 arrives without passing, 0.7 one small bounce,
 * 0.5 lively. Units of x are the caller's (px, scale, 0..1); v is per second. */
struct spr { float x, v, to, w, z; };
static void spr_kind(struct spr *s, float response, float damping) { s->w = 6.2831853f / response; s->z = damping; }
static struct spr spr_make(float x, float to, float response, float damping)
{
    struct spr s = { x, 0, to, 0, 0 }; spr_kind(&s, response, damping); return s;
}
static void spr_step(struct spr *s, float dt)
{
    if (dt <= 0) return;
    float d = s->x - s->to, w = s->w, z = s->z;
    if (z < 0.999f) {
        float wd = w * sqrtf(1 - z * z), e = expf(-z * w * dt), c = cosf(wd * dt), n = sinf(wd * dt);
        float nd = e * (d * c + (s->v + z * w * d) / wd * n);
        s->v = e * (s->v * c - (z * w * s->v + w * w * d) / wd * n);
        s->x = s->to + nd;
    } else {                              /* critical (more than that only makes it slower) */
        float e = expf(-w * dt), b = s->v + w * d;
        s->x = s->to + (d + b * dt) * e;
        s->v = (s->v - w * b * dt) * e;
    }
}
static int spr_rest(const struct spr *s, float eps) { return fabsf(s->x - s->to) < eps && fabsf(s->v) < eps * s->w; }
/* seconds since *last (0 the first time), at most a tenth: after a long stop it goes on, it does not jump */
static float mo_dt(double *last)
{
    double t = now_ms(), d = *last > 0 ? (t - *last) / 1000 : 0; *last = t;
    return d < 0 ? 0 : d > 0.1 ? 0.1f : (float)d;
}
/* one step; 0 when it has arrived (then x is exactly the target) */
static int spr_tick(struct spr *s, float dt, float eps)
{
    spr_step(s, dt);
    if (!spr_rest(s, eps)) return 1;
    s->x = s->to; s->v = 0; return 0;
}

/* ---- rubber band: how far a surface of size dim gives when it is pulled `over` px past its end */
static float rb_give(float over, float dim)
{
    float a = fabsf(over), g = (1 - 1 / (a * 0.55f / dim + 1)) * dim;
    return over < 0 ? -g : g;
}
static float rb_pull(float give, float dim)              /* the inverse: the pull that gives that much */
{
    float a = fabsf(give) / dim; if (a > 0.95f) a = 0.95f;
    float p = (1 / (1 - a) - 1) * dim / 0.55f;
    return give < 0 ? -p : p;
}

/* ---- the panel goes off with a finger down: once it is unlocked, the loop that had the finger gets the end of that touch, made up (lock.inc.c,
 * lk_syn_cancel). touch_cut says so, from the first of those points until the next real packet:
 *   1: nothing is pressed, and nothing moves any more. What the finger had already moved stays where it is;
 *   2: the finger had a page with it, GRABBED(on, read_pkt(...)), and where it leaves says what becomes of that page (going back, the switcher,
 *      a sheet that is pulled, the pages of a book): it is taken to where it came down before it leaves, and nothing has changed */
static int grab_on __attribute__((unused)), grab_r __attribute__((unused)), touch_cut __attribute__((unused));
#define GRABBED(on, read) (grab_on = (on), grab_r = (read), grab_on = 0, grab_r)
/* that finger is for nobody: until it has left */
#define TOUCH_GONE() do { struct pkt p_; while (cur_down && touch_cut) read_pkt(&p_, 200); } while (0)

/* ---- scroll of a list, as in iOS: 1:1 with the finger, rubber band past both ends, inertia that dies
 * away on its own, and a spring at the ends that takes the speed the list arrives with.
 *   finger down:  fl_press(&f, y)      moves:  fl_drag(&f, y)      up:  fl_lift(&f)
 *   every frame:  if (fl_step(&f)) redraw at f.pos
 * lo and hi are the first and last positions (hi < lo counts as lo: a list shorter than the screen
 * still gives when it is pulled). fl_moving(): a finger that lands on a list in motion stops it, it
 * does not press the row under it. */
#define FL_FRICTION 0.0020020f           /* -ln(0.998): UIScrollView's normal deceleration, per ms */
#define FL_OUT_W 10.5f                   /* spring at the ends, rad/s, critically damped */
/* 1: the finger's points are resampled. They come every ~10 ms and the frames every 22.6: some frames have two new points and
 * some three, and a list that goes to the last one moves 8, 8, 8, 12 px under a finger at a constant speed. With this it goes to
 * where the finger was FL_LAG ms before the frame, from its last two points and the time the kernel gave to each (what iOS and
 * Android do). A point older than FL_FRESH, or whose time is not known: exactly under it. 0: always exactly under the last point */
#ifndef FL_RESAMPLE
#define FL_RESAMPLE 1
#endif
#define FL_LAG 5
#define FL_FRESH 20
static double fl_at, fl_rep, fl_late;    /* when the finger's last point was taken (now_ms; 0: not known); when read_pkt gave it again (0: it did not); ms the lift waited for that frame */
static double fl_gap = 10;               /* ms between two points */
static int fl_up, fl_owed;               /* the finger has left; a list was drawn a few px from it */
struct fling {
    float pos, lo, hi, dim;              /* dim: height of the view (how much the band gives) */
    float vel;                           /* px/ms, > 0 towards hi */
    struct spr end; int mode;            /* 0 still, 1 inertia, 2 spring to base */
    float base;                          /* the spring counts from here: past 2,000,000 px (35,000 songs) a float has no quarters of a px and it never came to rest */
    float raw0, y0, yr; int held;        /* raw0: where it was with the finger at y0; yr: where it has the finger now; held 2: the finger has moved it */
    double t; double ht[8]; int hy[8], hn;   /* last points of the finger: the speed when it leaves */
    double ta, tb, tp; int ya, yb;       /* its last two, and when they were taken (0: not known); tp: when it was put where it is */
};
static float fl_hi(const struct fling *f) { return f->hi > f->lo ? f->hi : f->lo; }
static float fl_band(const struct fling *f, float raw)
{
    float hi = fl_hi(f), dim = f->dim > 1 ? f->dim : H;
    return raw < f->lo ? f->lo + rb_give(raw - f->lo, dim) : raw > hi ? hi + rb_give(raw - hi, dim) : raw;
}
static float fl_unband(const struct fling *f, float pos)
{
    float hi = fl_hi(f), dim = f->dim > 1 ? f->dim : H;
    return pos < f->lo ? f->lo + rb_pull(pos - f->lo, dim) : pos > hi ? hi + rb_pull(pos - hi, dim) : pos;
}
/* the position in whole pixels, to draw. Rounded: (int) cuts towards 0, and a list pulled past its top stood still for a px */
static int fl_px(const struct fling *f) { return (int)floorf(f->pos + 0.5f); }
static int fl_moving(const struct fling *f) { return f->mode == 1 ? fabsf(f->vel) > 0.05f : f->mode == 2 ? fabsf(f->end.x - f->end.to) > 3 : 0; }
/* read_pkt tells: a point of the finger, `age` ms old by the kernel's clock, or that it has left */
static void fl_point(double age, int down)
{
    static double queued; const int ok = age >= 0 && age <= FL_FRESH;
    fl_late = !down && fl_rep > 0 && age > 0 && age < 60 ? age : 0; fl_owed = 0; fl_rep = 0; fl_up = !down;
    if (down) {
        const double at = ok ? now_ms() - age : 0, g = at - fl_at; if (at > 0 && fl_at > 0 && g > 3 && g < 25) fl_gap += (g - fl_gap) / 4;
        fl_at = at; queued = age > FL_FRESH && age < 60 ? now_ms() - age : 0;
    }
    else if (fl_at <= 0 && ok) fl_at = queued;      /* it had waited too long to be believed; the lift that came with it says that the clock is right */
}
/* read_pkt asks: ms until the last point has to be given again (a finger that stopped sends nothing, and a list is a few px from it); < 0: no need */
static int fl_again(void) { if (!fl_owed) return -1; double w = fl_at + FL_FRESH - now_ms(); return w > 0 ? (int)w + 1 : 0; }
static int fl_repeat(void) { if (fl_again()) return 0; fl_owed = 0; fl_rep = now_ms(); return 1; }
static void fl_seen(struct fling *f, int y)
{
    if (fl_at <= 0) f->ta = f->tb = 0;
    else { if (fl_at != f->tb) { f->ta = f->tb; f->ya = f->yb; f->tb = fl_at; } f->yb = y; }
}
static void fl_note(struct fling *f, int y)
{
    int i = f->hn++ & 7; f->ht[i] = now_ms() - fl_late; f->hy[i] = y;
    if (f->hn == 1) f->tb = 0;
    fl_seen(f, y);
}
static void fl_press(struct fling *f, int y)
{
    f->raw0 = fl_unband(f, f->pos); f->y0 = f->yr = y; f->held = 1; f->mode = 0; f->vel = 0; f->hn = 0; fl_note(f, y);
}
/* start again from here without moving the list (the finger had to travel a few px to be a drag; or the ends changed under it) */
static void fl_rebase(struct fling *f, int y)
{
    f->raw0 = fl_unband(f, f->pos); f->y0 = FL_RESAMPLE && f->held == 2 ? f->yr : y; f->yr = f->y0;
}
/* the speed of the finger over the last ~80 ms, px/ms, > 0 towards hi; one that stopped before leaving throws nothing */
static float fl_speed(const struct fling *f, double t)
{
    int n = f->hn < 8 ? f->hn : 8, l = (f->hn - 1) & 7; float v = 0;
    if (n > 1 && t - fl_late - f->ht[l] < 60) for (int k = n - 1; k > 0; k--) {
        int i = (f->hn - 1 - k) & 7; double dt = f->ht[l] - f->ht[i];
        if (dt > 0 && dt <= 90) { if (dt >= 8) v = (float)((f->hy[i] - f->hy[l]) / dt); break; }
    }
    return v > 4.5f ? 4.5f : v < -4.5f ? -4.5f : v;
}
/* where the finger was FL_LAG ms ago: between its last two points, or a little past the last (if the next one is overdue it has
 * stopped: exactly there). When it leaves, its last point is a frame old and the throw has begun there: the list goes on from it
 * with the speed it is thrown with */
static float fl_even(const struct fling *f, int y)
{
#if FL_RESAMPLE
    const double t = now_ms(), old = t - f->tb, dt = f->tb - f->ta;
    if (f->tb <= 0 || old < 0) return y;
    if (fl_up) return old < 60 ? y - fl_speed(f, t) * (float)(old - FL_LAG) : y;
    if (old <= FL_FRESH && old < fl_gap + 3 && f->ta > 0 && dt > 2) { const double d = old - FL_LAG; return y + (f->yb - f->ya) * (float)((d < -dt ? -dt : d) / dt); }
#endif
    return y;
}
/* the list where the finger has it (fl_drag, without counting the point for the speed) */
static void fl_put(struct fling *f, int y)
{
    if (touch_cut == 1) return;
    fl_seen(f, y); f->yr = fl_even(f, y); f->tp = now_ms();
    if (f->held < 2) { if ((y >= f->y0 && f->yr < f->y0) || (y <= f->y0 && f->yr > f->y0)) f->yr = f->y0; f->held = 2; }      /* it begins: never the wrong way */
    const float x = f->raw0 + (f->y0 - y), r = f->raw0 + (f->y0 - f->yr), hi = fl_hi(f), end = r < f->lo ? f->lo : hi; f->pos = fl_band(f, r);
    if (f->yr == y) return;
    if (!fl_up) { if (fabsf(f->pos - fl_band(f, x)) > 0.01f) fl_owed = 1; }
    else if (x >= f->lo && x <= hi && r != fl_band(f, r)) { f->pos = end; f->tp -= (f->tp - f->tb - FL_LAG) * (r - end) / (r - x); }      /* thrown past the end: from there on it is fl_step's (the bounce) */
}
static void fl_drag(struct fling *f, int y)
{
    if (touch_cut == 1) return;
    if (!f->held) fl_press(f, y);
    if (now_ms() - fl_rep > 5) fl_note(f, y);      /* (a point given again is not one more of the finger's) */
    fl_put(f, y);
}
static void fl_spring_to(struct fling *f, float to, float w, float vel)
{
    f->base = to; f->end.x = f->pos - to; f->end.v = vel * 1000; f->end.to = 0; f->end.w = w; f->end.z = 1; f->mode = 2; f->t = now_ms();
}
static void fl_lift(struct fling *f)
{
    if (!f->held) return;
    f->held = 0;
    double t = now_ms(); const float v = f->vel = fl_speed(f, t), hi = fl_hi(f);
    if (f->pos < f->lo || f->pos > hi) fl_spring_to(f, f->pos < f->lo ? f->lo : hi, FL_OUT_W, v * 0.35f);   /* already past the end */
    else if (fabsf(v) > 0.06f) f->mode = 1;
    else { f->mode = 0; f->vel = 0; }
    /* it goes on from the finger's last point: counted from now, the first frame repeated the last one (a hitch at every release) */
    f->t = v != 0 ? f->tp : t - 10;
}
/* 1: pos changed (draw). Call it on every turn of the loop; it does nothing while a finger holds the list */
static int fl_step(struct fling *f)
{
    double t = now_ms(); float dt = (float)(t - f->t), hi = fl_hi(f); f->t = t;
    if (f->held) return 0;
    if (!f->mode) {                      /* the content got shorter, or was left out of range */
        if (f->pos >= f->lo - 0.01f && f->pos <= hi + 0.01f) return 0;
        fl_spring_to(f, f->pos < f->lo ? f->lo : hi, FL_OUT_W, 0); return 1;
    }
    if (dt <= 0) return 1;
    if (dt > 100) dt = 100;
    if (f->mode == 1) {
        float k = expf(-FL_FRICTION * dt), np = f->pos + f->vel * (1 - k) / FL_FRICTION, end = f->vel < 0 ? f->lo : hi;
        if (f->vel < 0 ? np < end : np > end) {          /* reaches the end inside this frame */
            float u = 1 - (end - f->pos) * FL_FRICTION / f->vel, te = u > 0 ? -logf(u) / FL_FRICTION : dt;
            if (te > dt) te = dt; if (te < 0) te = 0;
            float ve = f->vel * expf(-FL_FRICTION * te), most = 0.22f * (f->dim > 1 ? f->dim : H) * FL_OUT_W * 2.7183f / 1000;
            if (ve > most) ve = most; if (ve < -most) ve = -most;   /* never more than about a fifth of the view past the end */
            f->pos = end; fl_spring_to(f, end, FL_OUT_W, ve); spr_step(&f->end, (dt - te) / 1000); f->pos = end + f->end.x; f->vel = 0;
            return 1;
        }
        f->pos = np; f->vel *= k;
        if (fabsf(f->vel) < 0.02f) { f->mode = 0; f->vel = 0; }
        return 1;
    }
    if (f->base < f->lo || f->base > hi) { float to = f->base < f->lo ? f->lo : hi; f->end.x += f->base - to; f->base = to; }   /* the end moved on the way (a refresh that finished, a list that got shorter) */
    if (!spr_tick(&f->end, dt / 1000, 0.3f)) f->mode = 0;
    f->pos = f->base + f->end.x;
    return 1;
}
/* go to a position on its own (the status bar or the active tab tapped: the top; a row out of sight) */
static void fl_to(struct fling *f, float to)
{
    float hi = fl_hi(f); if (to > hi) to = hi; if (to < f->lo) to = f->lo;
    float far = 14 * (f->dim > 1 ? f->dim : H), d = f->pos - to;      /* thousands of rows away: it starts near (all of them would be a blur of over a second) */
    if (fabsf(d) > far) f->pos = to + (d > 0 ? far : -far);
    f->held = 0; fl_spring_to(f, to, 13, 0); f->t -= 10;
}
static void fl_stop(struct fling *f) { f->held = 0; f->mode = 0; f->vel = 0; }

/* ---- a spring played to its end, one screen per step: DRAW draws the frame for s.x (and more, if it wants) */
#define SPR_PLAY(s, eps, DRAW) do { double t_ = 0; int m_; do { m_ = spr_tick(&(s), mo_dt(&t_), eps); DRAW; dirty_y0 = dirty_y1 = 0; present(); } while (m_); } while (0)
