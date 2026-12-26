/* hibyboot - animacion de arranque de ByOS (formato HBA1, ver tools/bootanim.py).
 *
 * Lo lanza S11jpeg_display_shell en cuanto existe /dev/fb0. Reproduce la intro una vez
 * y repite el bucle hasta que el inicio esta listo (el shell crea /tmp/hibyos_boot_stop; la
 * libreria de pantalla retiene al reproductor mientras tanto); entonces funde hacia el fotograma de
 * reposo (identico al boot_animation/0.png del reproductor) y sale, sin salto visible.
 * Panel SLCD con GRAM propia: SIEMPRE escribir el bufer y despues hacer el pan.
 * A first installation (hibyos_install.sh, "boot") holds the start for up to a minute: while INSTALL_F is there the
 * loop goes on, with two lines (INSTALL_PNG, theme/installcap.py) and a bar under it; the file has the percentage.
 * Uso: hibyboot [fichero.hba]   (por defecto /usr/share/hibyos/hibyos.hba) */
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

static int player_running(void)
{
    DIR *d = opendir("/proc"); struct dirent *e; int found = 0;
    while (d && !found && (e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        char p[64], b[128]; snprintf(p, sizeof p, "/proc/%s/cmdline", e->d_name);
        int f = open(p, O_RDONLY); if (f < 0) continue;
        int n = (int)read(f, b, sizeof b - 1); close(f);
        if (n > 0) { b[n] = 0; if (strstr(b, "hiby_player") && !strstr(b, ".sh")) found = 1; }
    }
    if (d) closedir(d);
    return found;
}

#define INSTALL_F   "/tmp/hibyos_boot_install"
#define INSTALL_PNG "/usr/share/hibyos/install.png"
#define INSTALL_MAX 600e3       /* ms: an installer that died does not keep the animation for ever */
enum { CAP_GAP = 22, BAR_GAP = 16, BAR_W = 140, BAR_H = 4 };

/* percentage of the installation, -1 without one. The installer truncates and writes: nothing read = the last one. */
static int install_pct(void)
{
    static int last; char b[8]; int f = open(INSTALL_F, O_RDONLY | O_CLOEXEC), n, v;
    if (f < 0) return -1;
    n = (int)read(f, b, sizeof b - 1); close(f);
    if (n > 0) { b[n] = 0; v = atoi(b); if (v > last) last = v > 100 ? 100 : v; }
    return last;
}
static uint16_t dim(uint16_t c, int k) { return (uint16_t)((c >> 11) * k >> 5 << 11 | (c >> 5 & 63) * k >> 5 << 5 | (c & 31) * k >> 5); }
static uint16_t grey(int g) { return (uint16_t)(g >> 3 << 11 | g >> 2 << 5 | g >> 3); }

/* the lines and the bar, k/32 of their light (0 = black again) */
struct cap { uint16_t *px; int w, h, x, y; };
static void cap_load(struct cap *c, int W, int H, int y)
{
    int fd = open(INSTALL_PNG, O_RDONLY | O_CLOEXEC), n; struct stat st; uint8_t *f, *p;
    c->y = y;
    if (fd >= 0 && !fstat(fd, &st) && (f = malloc((size_t)st.st_size))) {
        if (read(fd, f, (size_t)st.st_size) == st.st_size && (p = stbi_load_from_memory(f, (int)st.st_size, &c->w, &c->h, &n, 1))) {
            if (c->w <= W && y + c->h + BAR_GAP + BAR_H <= H && (c->px = malloc((size_t)c->w * c->h * 2)))
                for (int i = 0; i < c->w * c->h; i++) c->px[i] = grey(p[i]);
            free(p);
        }
        free(f);
    }
    if (fd >= 0) close(fd);
    if (!c->px) c->w = c->h = 0;    /* the bar alone */
    c->x = (W - c->w) / 2;
}
static void cap_draw(const struct cap *c, uint16_t *fb, int stride, int W, double pct, int k)
{
    int x0 = (W - BAR_W) / 2, y0 = c->y + c->h + BAR_GAP, full = (int)(pct * BAR_W * 256 / 100);
    for (int y = 0; y < c->h; y++) {
        uint16_t *d = fb + (c->y + y) * stride + c->x; const uint16_t *s = c->px + y * c->w;
        for (int x = 0; x < c->w; x++) d[x] = dim(s[x], k);
    }
    for (int y = 0; y < BAR_H; y++) for (int x = 0; x < BAR_W; x++) {
        int in = full - x * 256, g; in = in < 0 ? 0 : in > 256 ? 256 : in;
        g = 52 + (255 - 52) * in / 256;
        if ((y == 0 || y == BAR_H - 1) && (x == 0 || x == BAR_W - 1)) g /= 3;      /* round ends */
        fb[(y0 + y) * stride + x0 + x] = grey(g * k / 32);
    }
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "/usr/share/hibyos/hibyos.hba";
    double test_s = argc > 2 ? atof(argv[2]) : 0;   /* prueba: ignora el reproductor y para a los N s */
    int fd = open(path, O_RDONLY); struct stat st;
    if (fd < 0 || fstat(fd, &st)) return 1;
    const uint8_t *m = mmap(0, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (m == MAP_FAILED || memcmp(m, "HBA1", 4)) return 1;
    const uint16_t *h = (const uint16_t *)(m + 4);
    int bw = h[0], bh = h[1], by = h[2], fps = h[3], n = h[4], loop = h[5];
    const uint8_t *offs = m + 4 + 14;       /* n + 1 of 32 bits, not aligned to 4 */

    int fb = open("/dev/fb0", O_RDWR); if (fb < 0) return 1;
    struct fb_var_screeninfo v; struct fb_fix_screeninfo fx;
    if (ioctl(fb, FBIOGET_VSCREENINFO, &v) || ioctl(fb, FBIOGET_FSCREENINFO, &fx)) return 1;
    int W = v.xres, H = v.yres, stride = fx.line_length / 2;
    int nbuf = (int)(fx.smem_len / (fx.line_length * H)); if (nbuf > 2) nbuf = 2; if (nbuf < 1) nbuf = 1;
    uint16_t *fbm = mmap(0, fx.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    if (fbm == MAP_FAILED || bw > W || by + bh > H) return 1;
    /* lo que hubiera en pantalla (logo del cargador de arranque): se funde hacia la animacion
     * en vez de saltar a negro de golpe (el corte se veia como un parpadeo) */
    uint16_t *prev = malloc((size_t)W * H * 2); int have_prev = 0;
    if (prev) {
        const uint16_t *vis = fbm + (v.yoffset / H < (unsigned)nbuf ? v.yoffset / H : 0) * stride * H;
        for (int y = 0; y < H; y++) memcpy(prev + y * W, vis + y * stride, W * 2);
        for (int i = 0; i < W * H; i += 7) if (prev[i]) { have_prev = 1; break; }
    }
    for (int b = 0; b < nbuf; b++) memset(fbm + b * stride * H, 0, fx.line_length * H);

    uint16_t *cur = malloc(bw * bh * 2), *rest = malloc(bw * bh * 2);
    int ox = (W - bw) / 2;
    /* reposo = primer fotograma del bucle */
    { int len; uint32_t o = u32(offs + 4 * loop); char *d = stbi_zlib_decode_malloc((const char *)m + o, u32(offs + 4 * loop + 4) - o, &len);
      if (d && len == bw * bh * 2) memcpy(rest, d, len); else memset(rest, 0, bw * bh * 2); free(d); }

    double frame_ms = 1000.0 / (fps ? fps : 24), t0 = now_ms(), next = t0, last_check = 0;
    { int f = open("/tmp/hibyos_boot", O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f >= 0) close(f); }   /* la libreria retiene al reproductor */
    int i = 0, back = nbuf > 1 ? 1 : 0, ending = 0, fade = 0;
    struct cap cap = { 0 }; int pct = -1, cap_k = 0, cap_on = 0; double bar = 0, inst0 = 0;
    for (;;) {
        if (!ending) {
            int len; uint32_t o = u32(offs + 4 * i); char *d = stbi_zlib_decode_malloc((const char *)m + o, u32(offs + 4 * i + 4) - o, &len);
            if (d && len == bw * bh * 2) memcpy(cur, d, len);
            free(d);
        } else {
            /* fundido hacia el fotograma de reposo en 8 pasos (~330 ms) */
            int k = ++fade * 32 / 8;
            for (int p = 0; p < bw * bh; p++) {
                uint16_t a = cur[p], b = rest[p];
                int r = ((a >> 11) * (32 - k) + (b >> 11) * k) >> 5;
                int g = (((a >> 5) & 63) * (32 - k) + ((b >> 5) & 63) * k) >> 5;
                int bl = ((a & 31) * (32 - k) + (b & 31) * k) >> 5;
                cur[p] = (uint16_t)(r << 11 | g << 5 | bl);
            }
        }
        uint16_t *dst = fbm + back * stride * H;
        static int fin = 0;                           /* fundido de entrada desde la imagen previa */
        if (have_prev && fin < 10) {
            int k = ++fin * 32 / 10;                  /* 0..32: cuanto de la animacion */
            for (int y = 0; y < H; y++) {
                uint16_t *row = dst + y * stride; const uint16_t *pv = prev + y * W;
                const uint16_t *an = y >= by && y < by + bh ? cur + (y - by) * bw - ox : 0;
                for (int x = 0; x < W; x++) {
                    uint16_t a = pv[x], b = an && x >= ox && x < ox + bw ? an[x] : 0;
                    int r = ((a >> 11) * (32 - k) + (b >> 11) * k) >> 5;
                    int g = (((a >> 5) & 63) * (32 - k) + ((b >> 5) & 63) * k) >> 5;
                    int bl = ((a & 31) * (32 - k) + (b & 31) * k) >> 5;
                    row[x] = (uint16_t)(r << 11 | g << 5 | bl);
                }
            }
            if (fin == 10) for (int bb = 0; bb < nbuf; bb++) {   /* fuera de la banda: negro en ambos */
                uint16_t *q = fbm + bb * stride * H;
                for (int y = 0; y < H; y++) if (y < by || y >= by + bh) memset(q + y * stride, 0, W * 2);
            }
            if (fin == 10) { free(prev); prev = 0; }             /* 300 KB, of a player with 64 MB */
        } else
        for (int y = 0; y < bh; y++) memcpy(dst + (by + y) * stride + ox, cur + y * bw, bw * 2);
        if (pct >= 0 && !cap_on && (!have_prev || fin >= 10)) { cap_load(&cap, W, H, by + bh + CAP_GAP); cap_on = 1; }
        if (cap_on) {
            cap_k += pct >= 0 && !ending ? 2 : -4; cap_k = cap_k < 0 ? 0 : cap_k > 32 ? 32 : cap_k;
            /* towards the percentage; once there, slowly on: copying the theme is one long step */
            if (pct >= 0) bar += pct - bar > 0.3 ? (pct - bar) * 0.07 : bar < pct + 14 && bar < 99 ? 0.02 : 0;
            cap_draw(&cap, dst, stride, W, bar, cap_k);
        }
        v.yoffset = back * H; v.xoffset = 0;
        ioctl(fb, FBIOPAN_DISPLAY, &v);                  /* escribir, despues pan */
        if (nbuf > 1) back ^= 1;
        if (ending && fade >= 8) break;
        if (!ending && ++i >= n) i = loop;
        double t = now_ms();
        if (!ending && t - last_check > 250) {
            last_check = t;
            pct = test_s ? -1 : install_pct();
            if (pct >= 0) { if (!inst0) inst0 = t; if (t - inst0 < INSTALL_MAX) t0 = t; else pct = -1; }
            /* fin: lo pide el shell (inicio listo); o el reproductor arranco SIN la libreria de
             * pantalla (nadie lo retiene: dibujaria encima); o 32 s como maximo */
            int player = !test_s && player_running();
            static double player_t; if (player && !player_t) player_t = t;
            int no_shim = player && t - player_t > 1500 && access("/tmp/hibymod_disp", F_OK);
            if ((test_s && t - t0 > test_s * 1000) || !access("/tmp/hibyos_boot_stop", F_OK) || no_shim || t - t0 > 32000) ending = 1;
        }
        next += frame_ms;
        double w = next - now_ms();
        if (w > 0) usleep((useconds_t)(w * 1000)); else next = now_ms();
    }
    unlink("/tmp/hibyos_boot");
    /* deja el reposo en los dos buferes: el reproductor parte de una imagen identica */
    for (int b = 0; b < nbuf; b++) { uint16_t *dst = fbm + b * stride * H;
        if (cap_on) cap_draw(&cap, dst, stride, W, 0, 0);
        for (int y = 0; y < bh; y++) memcpy(dst + (by + y) * stride + ox, rest + y * bw, bw * 2); }
    return 0;
}
