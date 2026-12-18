/* fb.h - framebuffer backend of byos-compd: real fbdev (any of 16/32 bpp, single/double buffer,
 * pan/vsync/timer frame edge) or a file-backed fake for host tests, plus the pixel paths
 * (RGB565 -> XRGB8888, 1:1 / 1.5x / 2x fixed-pattern scalers). No allocation after fb_open(). */
#ifndef BYOS_FB_H
#define BYOS_FB_H
#include <stdint.h>
#include <stddef.h>

#define LW 320                  /* logical (shell) image: 320x480 RGB565 */
#define LH 480

enum { EDGE_TIMER, EDGE_PAN, EDGE_VSYNC };
enum { SC_1, SC_3_2, SC_2 };    /* scale of the logical image on the panel */

struct fbdev {
    int fd, is_file;
    uint8_t *mem; size_t len;
    int xres, yres, bpp, line, pages;   /* pages: full screens addressable by panning */
    int shown;                          /* page index on screen (what we last panned to) */
    int edge;                           /* how a frame edge is obtained (EDGE_*) */
    double hz, t_base;                  /* timer edge: period 1000/hz ms, phase t_base */
    char path[96];
    /* geometry of the logical image on this panel */
    int scale, offx, offy, outw, outh;
    void *var;                          /* struct fb_var_screeninfo copy (real fbdev) */
};

int  fb_open(struct fbdev *f, const char *path, double hz, int force_edge, int want_pages);
int  fb_open_file(struct fbdev *f, const char *path, int w, int h, int bpp, int pages, double hz);
void fb_geometry(struct fbdev *f);            /* scale/offsets for a LWxLH image */
int  fb_query_page(struct fbdev *f);          /* page the driver is showing now (-1 unknown) */
void fb_wait_edge(struct fbdev *f);           /* sleep until the next frame edge (same page) */
void fb_show(struct fbdev *f, int page);      /* make page visible at the next frame edge; returns after it */
uint8_t *fb_page(struct fbdev *f, int page);
void fb_clear_page(struct fbdev *f, int page);
const char *fb_edge_name(int e);

/* logical rows [y0,y1) of src (LW-wide RGB565) -> page memory of f (with scaling/conversion).
 * Returns the output rows touched (for logs). Pair-aligned for 1.5x. */
void fb_put_rows(struct fbdev *f, uint8_t *page, const uint16_t *src, int y0, int y1);
/* the inverse of the display mapping for touch: panel pixel -> logical pixel.
 * Returns 0 inside the image, 1 if (px,py) is on a bar (lx,ly are then clamped to the edge). */
int  fb_panel_to_logical(const struct fbdev *f, int px, int py, int *lx, int *ly);
void fb_logical_to_panel(const struct fbdev *f, int lx, int ly, int *px, int *py);

double now_ms(void);
void sleep_until_ms(double t);
void px_init(void);                           /* conversion tables */
static inline uint16_t avg565(uint16_t a, uint16_t b) { return (uint16_t)(((a ^ b) & 0xF7DEu) >> 1) + (a & b); }
extern uint32_t px_hi[256], px_lo[256];       /* XRGB8888 = px_hi[p >> 8] | px_lo[p & 255] (exact) */
static inline uint32_t px32(uint16_t p) { return px_hi[p >> 8] | px_lo[p & 255]; }
#endif
