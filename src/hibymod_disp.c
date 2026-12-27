/* hibymod_disp.so v6 - puente de pantalla y entrada entre hiby_player y hibyshell
 * (LD_PRELOAD en hiby_player; ver hm_shared.h).
 *
 * PANTALLA: hiby_player compone con su DMA directamente en /dev/fb0 (2 bufers, sin
 * hueco para un tercero), asi que solo se intercepta la PRESENTACION (FBIOPAN_DISPLAY):
 *   - normal: paso directo; si hay capa superpuesta se mezcla en el bufer antes de presentarlo
 *     (guardando lo que tapa para poder quitarla);
 *   - 'H' retener: el hilo que presenta espera (el audio sigue en otros hilos);
 *   - 'C' captura: el panel muestra la imagen del shell (frames[0]); cada fotograma del
 *     reproductor se copia a frames[1] y en su bufer se pone frames[0] antes de presentarlo,
 *     asi el reproductor sigue alternando bufers con normalidad sin que se vea;
 *   - 'P' el shell presenta frames[0] (animaciones), serializado con el reproductor;
 *   - 'R' devolver; 'O' redibujar la capa superpuesta.
 *
 * ENTRADA: el reproductor lee la tactil desde un uinput identico ("goodix-ts"). Sin shell,
 * un hilo reenvia la tactil real (paso directo). Si hibyshell se conecta al socket, el shell
 * captura la real (EVIOCGRAB) y manda por el socket lo que debe recibir el reproductor; si
 * el shell muere se vuelve solo al paso directo. Si algo falla al prepararse, no se
 * redirige nada (comportamiento de fabrica).
 *
 * VISTAS: se anota cada .view que abre el reproductor (registro circular) para que el shell
 * sepa en que pantalla esta.
 *
 * LO QUE SUENA (v5): se anotan los ficheros de audio que abre el reproductor (open/fopen/
 * close/lseek) y lo que escribe al PCM (ioctl WRITEI de tinyalsa o snd_pcm_writei de
 * libasound): tramas, frecuencia, vaciados. El shell lo interpreta (src/nowplaying.inc.c).
 * Coste: unas comparaciones de fd por llamada; nada de esto toca el mutex de la pantalla.
 *
 * REPRODUCIR UNA LISTA (v6, orden 'L'): ver la seccion final y docs/research_play_list.md.
 * Inerte mientras nadie mande 'L'.
 *
 * AJUSTES DEL REPRODUCTOR (v7, orden 'S'): leer/cambiar BT, Wi-Fi, DLNA, AirPlay, ganancia,
 * MSEB, volumen... con la misma secuencia que su centro de control. Ver la ultima seccion y
 * docs/research_settings_api.md. Inerte mientras nadie mande 'S'.
 *
 * POSICION, COLA Y VOLUMEN (v8, orden 'Q'): saltar a un punto de la pista, leer posicion y
 * duracion, "reproducir despues"/"anadir a la cola" sin cortar lo que suena y volumen absoluto.
 * Ver la ultima seccion y docs/research_seek_queue_volume.md. Inerte mientras nadie mande 'Q'.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/wait.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/un.h>
#include <sys/syscall.h>
#include <sched.h>
#include <strings.h>
#include <sound/asound.h>
#include <time.h>
#include <unistd.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <linux/futex.h>
#include <sys/resource.h>
#include "hm_shared.h"
#include "topbar_layout.h"
#include "topbar_batt.h"
/* Panel size (PW x PH) vs the shell's screen (HM_W x HM_H, frames[] and HM_HOME). On the R3 II they
 * are the same and every PW/PH below compiles to what it was. HiBy R1 (-DHM_MODEL_R1): 480x800
 * panel, the shell's 320x533 is scaled by 1.5 (hm_scale.h); only the compositor path is supported. */
#define PW HM_PW
#define PH HM_PH
#ifdef HM_MODEL_R1
#include "hm_scale.h"
#define LSZ ((size_t)HM_FRAME_BYTES)       /* one frames[] image (fsize is the panel's) */
#define REAL_TS(n) (!strcmp(n, "hyn_ts"))  /* CST816S (cst8xx_touch.ko), type A multitouch like goodix */
#else
#define LSZ fsize
#define REAL_TS(n) (!strcmp(n, "goodix-ts") || !strcmp(n, "ft6x06_ts"))
#endif

#ifndef HOLD_MAX_S
#define HOLD_MAX_S 120
#endif
#define BOOT_HOLD_S 30         /* retencion maxima durante la animacion de arranque */
static int boot_hold;
static int hold_free;          /* a program has had the panel for HOLD_MAX_S (hold_wait) */
_Static_assert(sizeof(struct hm_state) <= HM_STATE_SIZE, "hm_state no cabe en HM_STATE_SIZE");

static int active, fb_fd = -1;
static struct hm_state *st;
static struct fb_var_screeninfo last_var;
static int have_var;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int (*r_open)(const char *, int, ...);
static int (*r_open64)(const char *, int, ...);
static int (*r_openat)(int, const char *, int, ...);
static int (*r_openat64)(int, const char *, int, ...);
static FILE *(*r_fopen)(const char *, const char *);
static FILE *(*r_fopen64)(const char *, const char *);
static int (*r_ioctl)(int, unsigned long, ...);
static int (*r_close)(int);
static off_t (*r_lseek)(int, off_t, int);
static off64_t (*r_lseek64)(int, off64_t, int);

static char real_ts[32], virt_ts[32];
static int uin = -1;

static unsigned char *fbmem, *frames;
static size_t fsize, fline;

static void resolve(void)
{
    if (r_ioctl) return;
    r_open = dlsym(RTLD_NEXT, "open");
    r_open64 = dlsym(RTLD_NEXT, "open64");
    r_openat = dlsym(RTLD_NEXT, "openat");
    r_openat64 = dlsym(RTLD_NEXT, "openat64");
    r_fopen = dlsym(RTLD_NEXT, "fopen");
    r_fopen64 = dlsym(RTLD_NEXT, "fopen64");
    r_close = dlsym(RTLD_NEXT, "close");
    r_lseek = dlsym(RTLD_NEXT, "lseek");
    r_lseek64 = dlsym(RTLD_NEXT, "lseek64");
    __sync_synchronize();
    r_ioctl = dlsym(RTLD_NEXT, "ioctl");      /* el ultimo: resolve() sale pronto si ya esta */
}

/* ---------------------------------------------------------------- memoria de pantalla */
static int map_fb(void)
{
    if (fbmem) return 1;
    if (fb_fd < 0 || !have_var) return 0;
    struct fb_fix_screeninfo x;
    if (r_ioctl(fb_fd, FBIOGET_FSCREENINFO, &x)) return 0;
    fline = x.line_length; fsize = fline * last_var.yres;
    if (fsize != HM_PFRAME_BYTES) return 0;
    void *m = mmap(0, x.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
    if (m == MAP_FAILED) return 0;
    fbmem = m;
    return 1;
}

static int map_frames(void)
{
    if (frames) return 1;
    if (!map_fb()) return 0;
    int f = r_open(HM_FRAMES, O_RDWR);
    if (f < 0) return 0;
    struct stat s;
    if (fstat(f, &s) || (size_t)s.st_size < 2 * LSZ) { close(f); return 0; }
    void *m = mmap(0, 2 * LSZ, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0);
    close(f);
    if (m == MAP_FAILED) return 0;
    frames = m;
    return 1;
}

static unsigned char *buf_at(uint32_t yoffset) { return fbmem + (size_t)yoffset * fline; }

/* ---------------------------------------------------------------- sustitucion del inicio */
static unsigned char *homeimg;
#ifdef HM_MODEL_R1
#define HF_LINE ((size_t)HM_W * 2)           /* R1: checked on the logical copy (frames[1]) */
#else
#define HF_LINE fline
#endif
static int is_home_frame(const unsigned char *b)
{
    uint32_t n = st->nsig; if (!n || n > 8) return 0;
    for (uint32_t i = 0; i < n; i++) {
        int x = st->sig[i][0], y = st->sig[i][1];
        if (x < 0 || x >= HM_W || y < 0 || y >= HM_H) return 0;
        uint16_t p = ((const uint16_t *)(b + y * HF_LINE))[x];
        int r = (p >> 11) * 255 / 31, g = ((p >> 5) & 63) * 255 / 63, bl = (p & 31) * 255 / 31, t = st->sig[i][5];
        if (abs(r - st->sig[i][2]) > t || abs(g - st->sig[i][3]) > t || abs(bl - st->sig[i][4]) > t) return 0;
    }
    return 1;
}
/* una fila 0-29 del inicio sustituido: la barra de estado del reproductor (d) sobre el fondo del
 * launcher (w), oscurecido como lo hace el shell */
static void home_row(uint16_t *d, const uint16_t *w, int y)
{
    int k = 22 + y * 10 / HM_SB_H;
    for (int x = 0; x < HM_W; x++) {
        uint16_t p = d[x], q = w[x];
        unsigned r = p >> 11, g = (p >> 5) & 63, bl = p & 31;
        unsigned a = r * 2 > g ? r * 2 : g; if (bl * 2 > a) a = bl * 2;
        unsigned br = (q >> 11) * k >> 5, bg = ((q >> 5) & 63) * k >> 5, bb = (q & 31) * k >> 5, na = 63 - a;
        br = br * na / 63 + r; bg = bg * na / 63 + g; bb = bb * na / 63 + bl;
        if (br > 31) br = 31; if (bg > 63) bg = 63; if (bb > 31) bb = 31;
        d[x] = (uint16_t)(br << 11 | bg << 5 | bb);
    }
}
static int home_map(void)
{
    if (homeimg) return 1;
    int f = r_open(HM_HOME, O_RDONLY); if (f < 0) return 0;
    void *m = mmap(0, HM_FRAME_BYTES, PROT_READ, MAP_SHARED, f, 0); close(f);
    if (m == MAP_FAILED) return 0;
    homeimg = m;
    return 1;
}
static void home_substitute(unsigned char *b)
{
    if (!st->home_sub_on || !map_fb()) return;
    if (!home_map()) return;
    if (!is_home_frame(b)) return;
    /* el resto, el launcher; la barra de estado del reproductor (negra con iconos) se vuelve
     * transparente sobre el fondo, igual que la dibuja el shell (filas 0-29 de homeimg = fondo).
     * dc3a888 (11-11) dejo de componerla aqui y la dejo al shell: desde entonces, cada vez que el
     * reproductor repintaba su barra negra (reloj, bateria, volumen) asomaba sobre ByOS y la
     * interfaz parpadeaba (biseccion con el dueno, 12-11: 9cfbe9d bien, dc3a888 mal). */
    memcpy(b + HM_SB_H * fline, homeimg + HM_SB_H * fline, fsize - HM_SB_H * fline);
    for (int y = 0; y < HM_SB_H; y++) home_row((uint16_t *)(b + y * fline), (const uint16_t *)(homeimg + y * fline), y);
    st->home_hits++;
}

/* ---------------------------------------------------------------- capa superpuesta */
static void ov_restore(unsigned char *b)
{
    if (!st->ov_saved) return;
    uint32_t x = st->ov_ux, y = st->ov_uy, w = st->ov_uw, h = st->ov_uh;
    for (uint32_t r = 0; r < h; r++)
        memcpy(b + (y + r) * fline + x * 2, st->ov_under + r * w, w * 2);
    st->ov_saved = 0;
}

/* frames[1] (ultimo fotograma del reproductor) se escribe entre fr1_begin/fr1_end: el shell copia
 * trozos (el dialogo de volumen de HiBy, la imagen fija de la pildora) y antes podia llevarse uno
 * a medio escribir (la franja del volumen salia partida un fotograma, fbrec 11-12) */
static void fr1_begin(void) { st->fr1_seq++; __sync_synchronize(); }
static void fr1_end(void) { __sync_synchronize(); st->fr1_seq++; }
/* espera a que un cerrojo de secuencia del shell este par (sin escritura en curso), max ~3 ms */
static void wait_even(volatile uint32_t *seq)
{
    for (int i = 0; i < 300 && (*seq & 1); i++) usleep(10);
}

/* El panel (ST77903) NO tiene memoria: el DPU barre sin parar el bufer de la DDR a 44,3 Hz
 * (docs/research_60fps.md). FBIOPAN_DISPLAY solo cambia la direccion y duerme hasta el
 * fin del fotograma en curso. Para el bufer de otro (el que ya se ve), escribir "y luego
 * presentar" deja un corte donde estuviera el barrido. Por eso, cuando hay que escribir en
 * el bufer VISIBLE: primero frame_edge() (pan del mismo bufer = esperar al fin de fotograma)
 * y justo despues copiar de arriba abajo. La copia (300 KB, ~1 ms) va mas rapida que el
 * barrido (22,6 ms por pantalla) y empieza en el vblank, asi que siempre le va por delante.
 * Los bufers que el reproductor esta a punto de presentar (gancho de ioctl) no se ven aun:
 * ahi se sigue escribiendo antes de su pan. */
static void present_now(void) { r_ioctl(fb_fd, FBIOPAN_DISPLAY, &last_var); }
static void frame_edge(void) { present_now(); }

/* fila r de la capa (rectangulo x, w) sobre la fila de pantalla 'line'; guarda lo que tapa */
static void ov_row(uint16_t *line, uint32_t r, uint32_t x, uint32_t w)
{
    uint16_t *row = line + x;
    const uint16_t *src = st->ov_rgb + r * w;
    const uint8_t *al = st->ov_a + r * w;
    memcpy(st->ov_under + r * w, row, w * 2);
    for (uint32_t i = 0; i < w; i++) {
        unsigned a = al[i];
        if (!a) continue;
        if (a >= 250) { row[i] = src[i]; continue; }
        unsigned d = row[i], s = src[i], na = 255 - a;
        unsigned rr = (((s >> 11) * a + (d >> 11) * na) / 255);
        unsigned gg = ((((s >> 5) & 63) * a + ((d >> 5) & 63) * na) / 255);
        unsigned bb = (((s & 31) * a + (d & 31) * na) / 255);
        row[i] = (uint16_t)(rr << 11 | gg << 5 | bb);
    }
}
static void ov_apply(unsigned char *b)
{
    st->ov_saved = 0;
    if (!st->ov_on) return;
    wait_even(&st->ov_seq);
    uint32_t x = st->ov_x, y = st->ov_y, w = st->ov_w, h = st->ov_h;
    if (!w || !h || w * h > HM_OV_MAX || x + w > HM_W || y + h > HM_H) return;
    for (uint32_t r = 0; r < h; r++) ov_row((uint16_t *)(b + (y + r) * fline), r, x, w);
    st->ov_ux = x; st->ov_uy = y; st->ov_uw = w; st->ov_uh = h;
    st->ov_saved = 1;
}


/* ---------------------------------------------------------------- "%" de la bateria a la derecha */
/* HiBy dibuja el porcentaje pegado a la IZQUIERDA de su caja (x = TOPBAR_PCT_X) y coloca el
 * Wi-Fi a la izquierda de donde quedaria el texto alineado a la derecha (pila - 2 - ancho -
 * Wi-Fi). Antes se empujaban esas columnas a la derecha y se arrastraba medio Wi-Fi (icono roto y
 * mas ancho, "%" cortado). Ahora el tema le da a HiBy cifras TRANSPARENTES de los mismos anchos
 * (topbar\batt\, su colocacion no cambia) y aqui se pinta "NN%" alineado a la derecha con los
 * glifos reales (batt_glyphs.h, generados por theme/topbar.py). Solo se escribe dentro de la caja
 * del texto actual y con el fondo de la fila 2 de cada columna: se puede repetir sin acumular. */
#include "batt_glyphs.h"
static uint32_t np_now(void);
static int sb_cap = -1; static uint32_t sb_t;
static uint16_t sb_raw[TOPBAR_Y1 - TOPBAR_Y0][TOPBAR_PCT_W];   /* el bloque del "%" tal como lo pinto HiBy */
static uint16_t sb_mix(uint16_t bg, uint16_t fg, unsigned a)
{
    unsigned r = ((bg >> 11) * (255 - a) + (fg >> 11) * a) / 255, g = (((bg >> 5) & 63) * (255 - a) + ((fg >> 5) & 63) * a) / 255;
    unsigned bl = ((bg & 31) * (255 - a) + (fg & 31) * a) / 255;
    return (uint16_t)(r << 11 | g << 5 | bl);
}
static void sb_fix(unsigned char *b)
{
    if (!b || fline < 320u * 2) return;
    uint32_t now = np_now();
    if (now - sb_t > 2000 || !sb_t) {            /* nivel de bateria: cada 2 s como mucho */
        sb_t = now ? now : 1;
        char v[8] = ""; int f = r_open("/sys/class/power_supply/battery/capacity", O_RDONLY);
        if (f >= 0) { ssize_t n = read(f, v, sizeof v - 1); if (n > 0) v[n] = 0; r_close(f); }
        sb_cap = v[0] ? atoi(v) : -1; if (sb_cap > 100) sb_cap = 100;
    }
    if (sb_cap < 0) return;
    /* solo si hay barra de estado (la pila arriba a la derecha): no en Reproduciendo ni el arranque */
    int bright = 0, red = 0;
    for (int y = 8; y < 22; y++) {
        const uint16_t *r = (const uint16_t *)(b + y * fline);
        for (int x = 286; x < 318; x++) {
            uint16_t p = r[x]; int R = p >> 11, G = (p >> 5) & 63, B = p & 31;
            if (R * 3 + G + B > 120) bright++;
            if (R >= 26 && G < 30 && B < 16) red++;   /* marco rojo de bateria baja */
        }
    }
    if (bright <= 12 && !topbar_battery((const uint16_t *)b, (int)(fline / 2))) return;      /* below 32 % only its outline is there */
    char t[4]; int n = snprintf(t, sizeof t, "%d", sb_cap);
    int x1 = TOPBAR_PCT_X + TOPBAR_PCT_W, x0 = x1 - n * TOPBAR_DW - BG_W[10];
    uint16_t col = red > 6 ? BG_RED : 0xFFFF;
    const uint16_t *bgr = (const uint16_t *)(b + 2 * fline);
    for (int y = 0; y < BG_H && TOPBAR_Y0 + y < TOPBAR_Y1; y++) {
        uint16_t *r = (uint16_t *)(b + (TOPBAR_Y0 + y) * fline);
        int x = x0;
        for (int i = 0; i <= n; i++) {
            int g = i < n ? t[i] - '0' : 10;
            for (int gx = 0; gx < BG_W[g]; gx++) {
                unsigned a = BG_A[g][y][gx]; uint16_t bg = bgr[x + gx];
                r[x + gx] = a ? sb_mix(bg, col, a) : bg;
            }
            x += BG_W[g];
        }
    }
}

/* Rayo de carga legible: HiBy pinta el relleno blanco de la pila ENCIMA del marco de carga (que
 * lleva el rayo blanco), asi que el rayo desaparecia. Si se ve el marco verde de carga, se pinta
 * un rayo oscuro alli donde hay relleno claro (fuera del relleno sigue el blanco del marco). */
static unsigned char bolt_a[20][27]; static int bolt_ok;
static void bolt_mask(void)
{
    static const float px[] = { 13.4f, 9.6f, 12.4f, 11.4f, 15.4f, 12.6f }, py[] = { 3.0f, 10.6f, 10.6f, 17.0f, 9.2f, 9.2f };
    for (int y = 0; y < 20; y++) for (int x = 0; x < 27; x++) {
        int in = 0;
        for (int sy = 0; sy < 4; sy++) for (int sx = 0; sx < 4; sx++) {
            float X = x + (sx + 0.5f) / 4, Y = y + (sy + 0.5f) / 4; int c = 0;
            for (int i = 0, j = 5; i < 6; j = i++)
                if ((py[i] > Y) != (py[j] > Y) && X < (px[j] - px[i]) * (Y - py[i]) / (py[j] - py[i]) + px[i]) c = !c;
            in += c;
        }
        bolt_a[y][x] = (unsigned char)(in * 255 / 16);
    }
    bolt_ok = 1;
}
static void sb_bolt(unsigned char *b)
{
    if (!b || fline < (TOPBAR_BATT_X + 27) * 2u) return;
    /* marco de carga: el borde superior del cuerpo es verde (GREEN de topbar.py) */
    uint16_t o = ((const uint16_t *)(b + (TOPBAR_Y0 + 4) * fline))[TOPBAR_BATT_X + 5];
    int r = o >> 11, g = (o >> 5) & 63, bl = o & 31;
    if (!(g > 2 * r + 10 && g > 2 * bl + 6)) return;
    if (!bolt_ok) bolt_mask();
    for (int y = 0; y < 20; y++) {
        uint16_t *row = (uint16_t *)(b + (TOPBAR_Y0 + y) * fline) + TOPBAR_BATT_X;
        for (int x = 0; x < 27; x++) {
            unsigned a = bolt_a[y][x]; if (!a) continue;
            uint16_t p = row[x];
            if (((p >> 11) < 26) || (((p >> 5) & 63) < 52) || ((p & 31) < 26)) continue;   /* solo sobre el relleno claro */
            unsigned na = 255 - a, d = 3;            /* casi negro */
            row[x] = (uint16_t)((((d * a + (p >> 11) * na) / 255) << 11) | (((2 * d * a + ((p >> 5) & 63) * na) / 255) << 5) | ((d * a + (p & 31) * na) / 255));
        }
    }
}

#ifdef HM_MODEL_R1
/* HiBy R1 V2.0 status bar (stock theme2, no ByOS theme yet), panel pixels. sb_fix/sb_bolt above
 * are for the R3 II's ByOS theme (transparent digits, horizontal battery) and are not used here.
 * Measured in the VM (battery-percent / battery-charging of the machine): HiBy's numview already
 * puts "NN%" right against the icon (5, 50, 76, 100 %), so the digits need no moving; the
 * battery is vertical, 20x30 at (440, 10): white frame (x 440-459, y 13-36, cap y 13-14), fill
 * from the bottom (x 444-455, y 19-32), a red frame at low charge and, while charging, a green
 * bolt (0,153,68) drawn over everything; "Full" (100 % on the charger) has no bolt. ByOS's own
 * look on the R3 II (theme/topbar.py) is a green frame while charging, a dark bolt over the
 * fill and a red "%" at low charge: sb_r1 gives the R1 the same, from HiBy's pixels only. */
#define R1B_X 440
#define R1B_Y 10
static int r1_white(uint16_t p) { return (p >> 11) >= 28 && ((p >> 5) & 63) >= 56 && (p & 31) >= 28; }
static int r1_red(uint16_t p) { return (p >> 11) >= 26 && ((p >> 5) & 63) < 20 && (p & 31) < 10; }
static int r1_green(uint16_t p) { int r = p >> 11, g = (p >> 5) & 63, bl = p & 31; return g > 2 * r + 10 && g > 2 * bl + 6; }
static uint16_t r1_scale(unsigned r8, unsigned g8, unsigned b8, unsigned a)   /* colour * a/255 */
{
    return (uint16_t)((r8 * a / 255 >> 3) << 11 | (g8 * a / 255 >> 2) << 5 | (b8 * a / 255 >> 3));
}
static void sb_r1(unsigned char *b)
{
    if (!b || fline < (size_t)PW * 2) return;
#define R1P(x, y) (((uint16_t *)(b + (size_t)(R1B_Y + (y)) * fline))[R1B_X + (x)])
    /* the icon: both sides of the frame and its top, dark just outside (not Now Playing etc.) */
    uint16_t l = R1P(1, 15), r = R1P(18, 15), t = R1P(10, 6);
    int white = r1_white(l) && r1_white(r) && r1_white(t), red = r1_red(l) && r1_red(r) && r1_red(t);
    if (!white && !red) return;
    if ((R1P(22, 15) >> 5 & 63) > 20 || (R1P(10, 0) >> 5 & 63) > 20) return;
    if (red) {
        /* low battery: HiBy's white "NN%" (numview x 388-439, rows 10-39) turns red, as ByOS's */
        for (int y = 0; y < 30; y++) {
            uint16_t *row = (uint16_t *)(b + (size_t)(R1B_Y + y) * fline);
            for (int x = 388; x < R1B_X; x++) {
                uint16_t p = row[x]; int pr = p >> 11, pg = (p >> 5) & 63, pb = p & 31;
                if (pg < 8 || abs(pr * 2 - pg) > 6 || abs(pb * 2 - pg) > 6) continue;   /* grey/white text only */
                row[x] = r1_scale(255, 69, 58, (unsigned)pg * 255 / 63);
            }
        }
        return;
    }
    int green = 0;                                   /* HiBy's charging bolt */
    for (int y = 8; y < 23; y++) for (int x = 3; x < 17; x++) green += r1_green(R1P(x, y));
    if (green < 4) return;
    for (int y = 3; y < 27; y++) for (int x = 0; x < 20; x++) {
        uint16_t *p = &R1P(x, y);
        int in = x >= 3 && x < 17 && y >= 8 && y < 24;
        if (!in) {                                   /* frame and cap: white -> green, keeping the edge's coverage */
            int pr = *p >> 11, pg = (*p >> 5) & 63, pb = *p & 31;
            if (pg && abs(pr * 2 - pg) <= 6 && abs(pb * 2 - pg) <= 6) *p = r1_scale(52, 199, 89, (unsigned)pg * 255 / 63);
            continue;
        }
        /* inside: a row of the fill (its sides white) gets the bolt dark; above it HiBy's green
         * bolt on black stays. Red measures how white a pixel is (the bolt has none). */
        if (!r1_white(R1P(4, y)) || !r1_white(R1P(15, y)) || x < 4 || x > 15) continue;
        unsigned w = (unsigned)(*p >> 11) * 255 / 31, k = 255 - w, d = 3;
        if (!k) continue;
        *p = (uint16_t)(((d * k + 31 * w) / 255) << 11 | ((2 * d * k + 63 * w) / 255) << 5 | ((d * k + 31 * w) / 255));
    }
#undef R1P
}
#endif

/* ---------------------------------------------------------------- esquinas redondeadas
 * Mascara negra con borde suavizado en las cuatro esquinas, aplicada a cada imagen justo antes
 * de que llegue al panel (fotogramas del reproductor, imagen del shell, capa). Solo se tocan
 * r*r pixeles por esquina; la tabla de cobertura se rehace si cambia el radio. */
#ifdef HM_MODEL_R1
#define CORNER_MAX 60                        /* panel pixels: the shell's radius (logical) x 1.5 */
#else
#define CORNER_MAX 40
#endif
static unsigned char corner_cov[CORNER_MAX][CORNER_MAX];    /* 0 fuera .. 255 dentro (esquina sup. izq.) */
static int corner_tab_r;
static void corner_table(int r)
{
    for (int y = 0; y < r; y++) for (int x = 0; x < r; x++) {
        int in = 0;                                          /* 4x4 muestras por pixel */
        for (int sy = 0; sy < 4; sy++) for (int sx = 0; sx < 4; sx++) {
            float dx = r - (x + (sx + 0.5f) / 4), dy = r - (y + (sy + 0.5f) / 4);
            if (dx * dx + dy * dy <= (float)r * r) in++;
        }
        corner_cov[y][x] = (unsigned char)(in * 255 / 16);
    }
    corner_tab_r = r;
}
static inline uint16_t corner_px(uint16_t p, unsigned a)
{
    if (a >= 255) return p;
    if (!a) return 0;
    unsigned rr = (p >> 11) * a / 255, g = ((p >> 5) & 63) * a / 255, b = (p & 31) * a / 255;
    return (uint16_t)(rr << 11 | g << 5 | b);
}
static void vol_publish(void);              /* al final del fichero */
/* Idempotent: every caller (partial 'P', 'O', 'R', HiBy's own partial redraws) applied the mask
 * again over corners that already had it, so the anti-aliased corner pixels got darker frame after
 * frame and jumped back to light whenever their rows were repainted: a shimmer at the four corners
 * on every volume step (scan log 12-11: 0x0885 -> 0x0021 -> 0x0000 -> 0x0885). Now, per screen
 * buffer, the value written to each edge pixel is remembered: a pixel that still holds it was not
 * repainted and is left alone; new content gets the mask once. */
static uint16_t corner_post[2][4][CORNER_MAX][CORNER_MAX];
static int corner_post_r = -1;
static inline void corner_one(uint16_t *px, uint16_t *post, unsigned a)
{
    if (*px == *post) return;                                /* still ours: already masked */
    *px = *post = corner_px(*px, a);
}
static void corners_apply(unsigned char *buf)
{
    uint32_t r = st->corner_r;
    if (!r || !buf) return;
    if (r > CORNER_MAX) r = CORNER_MAX;
    if ((int)r != corner_tab_r) corner_table((int)r);
    long bi = fbmem && fsize ? (long)((buf - fbmem) / (long)fsize) : -1;
    if (bi < 0 || bi > 1 || buf != fbmem + bi * fsize) bi = -1;
    if ((int)r != corner_post_r) { memset(corner_post, 0xA5, sizeof corner_post); corner_post_r = (int)r; }   /* never a real value twice */
    for (uint32_t y = 0; y < r; y++) {
        uint16_t *top = (uint16_t *)(buf + y * fline), *bot = (uint16_t *)(buf + (HM_H - 1 - y) * fline);
        for (uint32_t x = 0; x < r; x++) {
            unsigned a = corner_cov[y][x];
            if (a >= 255) break;                             /* el resto de la fila ya esta dentro */
            if (bi < 0) {
                top[x] = corner_px(top[x], a); top[HM_W - 1 - x] = corner_px(top[HM_W - 1 - x], a);
                bot[x] = corner_px(bot[x], a); bot[HM_W - 1 - x] = corner_px(bot[HM_W - 1 - x], a);
                continue;
            }
            corner_one(&top[x], &corner_post[bi][0][y][x], a); corner_one(&top[HM_W - 1 - x], &corner_post[bi][1][y][x], a);
            corner_one(&bot[x], &corner_post[bi][2][y][x], a); corner_one(&bot[HM_W - 1 - x], &corner_post[bi][3][y][x], a);
        }
    }
}

/* copia src -> d (bufer visible, tras frame_edge) y pone la capa en el orden del barrido:
 * filas hasta el final de la capa, la capa, el resto. Asi ninguna fila de la capa se barre
 * antes de estar puesta. */
static void copy_then_ov(unsigned char *d, const unsigned char *src)
{
    uint32_t y = st->ov_y, h = st->ov_h;
    st->ov_saved = 0;
    if (!st->ov_on || !h || y + h > HM_H) { memcpy(d, src, fsize); ov_apply(d); return; }
    size_t cut = (size_t)(y + h) * fline;
    memcpy(d, src, cut);
    ov_apply(d);
    memcpy(d + cut, src + cut, fsize - cut);
}

/* ---------------------------------------------------------------- ordenes */
static void pl_kick(void);     /* v6, al final del fichero */
static void st_kick(void);     /* v7 ajustes, al final del fichero */
static void qc_kick(void);     /* v8 posicion/cola/volumen, al final del fichero */
static void lu_kick(void);     /* actualizar la biblioteca ('U'), al final del fichero */
static void *lu_monitor(void *a);   /* publica st->lib_scan, al final del fichero */
static void al_kick(void);     /* v10: activity for the Auto-Lock ('A'), end of the file */
static void al_check(void);    /* v10: publishes HM_CAP_ACTIVITY, end of the file */

/* ---------------------------------------------------------------- registro de lo que se ve
 * Diagnostico (solo con /usr/data/hibymod/scanlog_on): un hilo lee cada 2 ms cuatro franjas del
 * bufer que esta en pantalla (barra de estado, arriba, centro, barra de inicio) y anota cada
 * cambio en /dev/shm/hibymod_scan, junto con los sucesos de quien dibuja (pan del reproductor,
 * 'P' del shell, captura, soltar). Asi se ven los fotogramas que el grabador (13 fps) no ve:
 * tools/ondevice/scanlog.py los analiza. */
#define SCAN_N 8192
struct scan_rec { uint32_t t; uint16_t h[4]; uint8_t src, y; uint16_t pad; };   /* t en 0,1 ms */
struct scan_ring { uint32_t magic, n, idx, pad; struct scan_rec r[SCAN_N]; };
static struct scan_ring *scan;
/* y una copia de la barra de estado (filas 0-31) en cada cambio de esa franja: para ver QUE asoma */
#define SCAN_IMG_N 48
#define SCAN_IMG_ROWS 32
struct scan_img { uint32_t t, pad; uint16_t px[SCAN_IMG_ROWS * HM_W]; };
struct scan_imgs { uint32_t magic, n, idx, pad; struct scan_img im[SCAN_IMG_N]; };
static struct scan_imgs *scan_im;
static int scan_band;
static volatile uint32_t scan_shown_y;
static uint32_t scan_now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint32_t)(ts.tv_sec * 10000u + ts.tv_nsec / 100000u); }
static void scan_put(uint8_t src, const uint16_t *h)
{
    if (!scan) return;
    uint32_t i = __sync_fetch_and_add(&scan->idx, 1) % SCAN_N;
    struct scan_rec *r = &scan->r[i];
    r->t = scan_now(); r->src = src; r->y = (uint8_t)(scan_shown_y ? 1 : 0);
    if (h) memcpy(r->h, h, sizeof r->h); else memset(r->h, 0, sizeof r->h);
}
static void scan_mark(uint8_t src) { if (scan) scan_put(src, 0); }
static void *scan_thread(void *a)
{
    (void)a;
    static const int band[4][2] = { { 2, 28 }, { 60, 140 }, { 200, 280 }, { 440, 476 } };
    uint16_t last[4] = { 0 };
    for (unsigned it = 0;; it++) {
        usleep(2000);
        if (!(it % 500)) {                                  /* la franja se puede cambiar en marcha (cada ~1 s) */
            FILE *c = fopen("/usr/data/hibymod/scanlog_on", "r");
            if (c) { int v = fgetc(c); scan_band = v == '3' ? 3 : v == 'p' ? 1 : 0; fclose(c); }
        }
        if (!map_fb()) continue;
        const unsigned char *b = fbmem + (size_t)scan_shown_y * fline;
        uint16_t h[4];
        for (int k = 0; k < 4; k++) {
            uint32_t acc = 0;
            if (k == 1 && scan_band == 1) {                 /* la pildora de volumen: x 288-320, y 40-200, entera */
                for (int y = 40; y < 200; y++) { const uint16_t *row = (const uint16_t *)(b + (size_t)y * fline); for (int x = 288; x < HM_W; x++) acc = acc * 31 + row[x]; }
            } else
            for (int y = band[k][0]; y < band[k][1]; y += 2) {
                const uint16_t *row = (const uint16_t *)(b + (size_t)y * fline);
                for (int x = 1; x < HM_W; x += 6) acc = acc * 31 + row[x];
            }
            h[k] = (uint16_t)(acc ^ (acc >> 16));
        }
        if (memcmp(h, last, sizeof h)) {
            /* la franja que se guarda: 0 barra de estado (por defecto), 3 barra de inicio (scanlog_on con "3") */
            if (scan_im && h[scan_band] != last[scan_band]) {
                uint32_t i = scan_im->idx++ % SCAN_IMG_N;
                scan_im->im[i].t = scan_now();
                if (scan_band == 1)                         /* 32 x 160 (x 288-320, y 40-200) en las primeras 5120 */
                    for (int y = 0; y < 160; y++) memcpy(scan_im->im[i].px + y * 32, b + (size_t)(40 + y) * fline + 288 * 2, 64);
                else {
                    int y0 = scan_band == 3 ? HM_H - SCAN_IMG_ROWS : 0;
                    for (int y = 0; y < SCAN_IMG_ROWS; y++) memcpy(scan_im->im[i].px + y * HM_W, b + (size_t)(y0 + y) * fline, HM_W * 2);
                }
            }
            memcpy(last, h, sizeof h); scan_put(0, h);
        }
    }
    return 0;
}
static void scan_start(void)
{
    if (access("/usr/data/hibymod/scanlog_on", F_OK)) return;
    { FILE *c = fopen("/usr/data/hibymod/scanlog_on", "r"); if (c) { int v = fgetc(c); if (v == '3') scan_band = 3; else if (v == 'p') scan_band = 1; fclose(c); } }
    int f = r_open("/dev/shm/hibymod_scan", O_RDWR | O_CREAT | O_TRUNC, 0644); if (f < 0) return;
    if (ftruncate(f, sizeof *scan)) { close(f); return; }
    void *m = mmap(0, sizeof *scan, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0); close(f);
    if (m == MAP_FAILED) return;
    scan = m; scan->magic = 0x5343414e; scan->n = SCAN_N; scan->idx = 0;
    f = r_open("/dev/shm/hibymod_scanimg", O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (f >= 0) {
        if (!ftruncate(f, sizeof *scan_im)) {
            void *mi = mmap(0, sizeof *scan_im, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0);
            if (mi != MAP_FAILED) { scan_im = mi; scan_im->magic = 0x494d4753; scan_im->n = SCAN_IMG_N; scan_im->idx = 0; }
        }
        close(f);
    }
    pthread_t t; if (pthread_create(&t, 0, scan_thread, 0) == 0) pthread_detach(t);
}
/* ---------------------------------------------------------------- compositor: un solo dueno del panel
 * docs/research_display_ownership.md. Activo por defecto desde 1.0.0; /usr/data/hibymod/comp_off al
 * arrancar el reproductor vuelve al modo de antes (presenta el reproductor).
 *
 * El parpadeo de siempre: hgl_fb (el motor grafico de hiby_player) copia sus rectangulos POR DMA a
 * la direccion fisica de sus bufers (smem_start + i * tamano), que eran los mismos que barre el panel
 * (sin memoria propia: el DPU los lee sin parar). Lo que pintaba en el bufer que se estaba viendo
 * salia en pantalla antes de que esta libreria pudiera taparlo; cada arreglo ganaba una carrera.
 *
 * Aqui no hay carrera:
 *  - al reproductor se le dice que el framebuffer tiene UN bufer (smem_len y yres_virtual de
 *    FBIOGET_*SCREENINFO recortados). hgl_fb calcula sus bufers como smem_len / (yres * linea), asi
 *    que solo dibuja en el bufer 0, que el panel no vuelve a barrer;
 *  - sus pans no llegan al driver: en el gancho se copia su fotograma (ya completo: el DMA es
 *    sincrono) a frames[1] y la libreria compone (inicio sustituido, capa, esquinas) en sus bufers
 *    de barrido, del 1 en adelante;
 *  - soc_fb frame_num=2 (de fabrica): un bufer de barrido. Se escribe justo tras el fin de
 *    fotograma, de arriba abajo (la copia va muy por delante del barrido). frame_num>=3: dos, doble
 *    bufer de verdad (se escribe el oculto y se presenta).
 * Mientras el shell tiene la pantalla (captura) el reproductor no presenta nada: no se come ningun
 * vsync de las animaciones del shell; su ritmo lo marcan las presentaciones de la libreria. */
#define COMP_OFF "/usr/data/hibymod/comp_off"
enum { CS_PLAYER, CS_SHELL };
#define CF_OUT 1                              /* composicion para el panel: capa, esquinas y su registro */
static int comp_req, comp, comp_n, comp_shown = -1, comp_src = CS_PLAYER, comp_cr = -1;
static uint32_t comp_veil;                    /* v11: lk_veil as of the last composition */
static uint32_t comp_st[2][2] = { { 0, PH }, { 0, PH } };   /* filas [y0,y1) por rehacer en cada bufer de barrido */
#ifdef HM_MODEL_R1
static unsigned char *pl_nat;                 /* R1: the player's last frame at panel size (frames[1] is logical) */
#endif
static struct fb_var_screeninfo comp_var;
static pthread_cond_t cv_vs = PTHREAD_COND_INITIALIZER;
static uint32_t comp_vs;                      /* presentaciones hechas: el reproductor oculto va a su ritmo */
static unsigned char *pl_priv;                /* su ultimo fotograma mientras el shell no ha creado frames */
static int pl_priv_used;
static int pl_lost;                           /* a program ('H') has drawn in buffer 0, the player's: it is not its picture any more (pl_back) */
#ifndef HM_MODEL_R1
static uint16_t pl_raw[TOPBAR_Y1 - TOPBAR_Y0][HM_W - TOPBAR_PCT_X];      /* the end of the bar as the player drew it, without sb_fix and sb_bolt */
#endif

static void comp_log(const char *fmt, ...)
{
    int f = r_open("/usr/data/hibymod/disp.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (f < 0) return;
    char b[200]; va_list a; va_start(a, fmt); int n = vsnprintf(b, sizeof b - 1, fmt, a); va_end(a);
    if (n < 0) n = 0;
    if (n > (int)sizeof b - 2) n = sizeof b - 2;
    b[n++] = '\n';
    if (write(f, b, n) < 0) {}
    r_close(f);
}
static uint32_t comp_now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000000u + t.tv_nsec / 1000u); }
static uint32_t dlg_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u); }   /* dlg_pend_ms */

/* Primer FBIOGET_*SCREENINFO del reproductor (hgl_fb los pide al abrir fb0): se decide una vez. */
static void comp_decide(int fd)
{
    static int done;
    if (done) return;
    done = 1;
    if (!comp_req) return;
    struct fb_var_screeninfo v; struct fb_fix_screeninfo x;
    if (r_ioctl(fd, FBIOGET_VSCREENINFO, &v) || r_ioctl(fd, FBIOGET_FSCREENINFO, &x)) { comp_log("compositor: sin info del fb"); return; }
    if (v.xres != PW || v.yres != PH || v.bits_per_pixel != 16 || x.line_length != PW * 2) { comp_log("compositor: fb inesperado %ux%u %u bpp", v.xres, v.yres, v.bits_per_pixel); return; }
    uint32_t n = x.smem_len / (x.line_length * PH);
    if (n < 2 || v.yres_virtual < n * PH) { comp_log("compositor: %u bufer(es), no se activa", n); return; }
#ifdef HM_MODEL_R1
    if (!(pl_nat = malloc((size_t)x.line_length * PH))) { comp_log("compositor: sin memoria"); return; }
    memset(pl_nat, 0, (size_t)x.line_length * PH);
#endif
    comp_n = n >= 3 ? 2 : 1;
    comp_var = v; comp_var.xoffset = 0;
    comp = 1;
    st->comp_on = (uint32_t)comp_n;
    st->caps |= HM_CAP_BLANK;                  /* v11: the FBIOBLANK hook works with the compositor only */
    comp_log("compositor: %u bufers en el fb, el reproductor usa 1, barrido en %d", n, comp_n);
}

static unsigned char *plf(void) { return frames ? frames + LSZ : pl_priv; }
/* frames lo crea el shell: si aparece despues, se le pasa lo que ya habia del reproductor */
static void comp_frames(void)
{
    if (frames || !map_frames()) { if (!frames && !pl_priv) pl_priv = malloc(LSZ); return; }
    if (pl_priv && pl_priv_used) { fr1_begin(); memcpy(frames + LSZ, pl_priv, LSZ); fr1_end(); }
}

static void comp_mark(uint32_t y0, uint32_t y1)
{
    if (y1 > PH) y1 = PH;
    if (y0 >= y1) return;
    for (int k = 0; k < 2; k++) {
        if (comp_st[k][0] > y0) comp_st[k][0] = y0;
        if (comp_st[k][1] < y1) comp_st[k][1] = y1;
    }
}

static void corner_row(uint16_t *row, uint32_t y, uint32_t r)
{
    uint32_t yy = y < r ? y : PH - 1 - y;
    for (uint32_t x = 0; x < r; x++) {
        unsigned a = corner_cov[yy][x];
        if (a >= 255) break;
        row[x] = corner_px(row[x], a); row[PW - 1 - x] = corner_px(row[PW - 1 - x], a);
    }
}

#ifdef HM_MODEL_R1
/* R1: overlay row r (logical rectangle x, w) over a PANEL row: each logical overlay pixel covers
 * panel columns [1.5 x, 1.5 (x + 1)) */
static void ov_row_pan(uint16_t *line, uint32_t r, uint32_t x, uint32_t w)
{
    const uint16_t *src = st->ov_rgb + r * w;
    const uint8_t *al = st->ov_a + r * w;
    uint32_t X0 = x * 3 / 2, X1 = ((x + w) * 3 + 1) / 2;
    if (X1 > PW) X1 = PW;
    for (uint32_t X = X0; X < X1; X++) {
        uint32_t i = X * 2 / 3; i = i < x ? 0 : i - x; if (i >= w) i = w - 1;
        unsigned a = al[i];
        if (!a) continue;
        if (a >= 250) { line[X] = src[i]; continue; }
        unsigned d = line[X], s = src[i], na = 255 - a;
        unsigned rr = (((s >> 11) * a + (d >> 11) * na) / 255);
        unsigned gg = ((((s >> 5) & 63) * a + ((d >> 5) & 63) * na) / 255);
        unsigned bb = (((s & 31) * a + (d & 31) * na) / 255);
        line[X] = (uint16_t)(rr << 11 | gg << 5 | bb);
    }
}

/* R1: panel rows [Y0,Y1) of the composition into d. The shell's image (logical) is scaled by 1.5;
 * the player's frame is copied at its own size (pl_nat); the launcher image that replaces HiBy's home
 * (homeimg, logical) is scaled too. The status bar rows of a substituted home stay the player's. */
#define R1_SB_ROWS 45
static int compose(unsigned char *d, int src, uint32_t Y0, uint32_t Y1, int fl)
{
    if (Y1 > PH) Y1 = PH;
    if (Y0 >= Y1 || (src == CS_SHELL && !frames) || (src == CS_PLAYER && !pl_nat)) return 0;
    const unsigned char *lp = plf();
    int home = src == CS_PLAYER && lp && st->home_sub_on && home_map() && is_home_frame(lp);
    if ((fl & CF_OUT) && comp_veil) {             /* v11: black until the lock screen is painted */
        for (uint32_t Y = Y0; Y < Y1; Y++) memset(d + Y * fline, 0, PW * 2);
        st->ov_saved = 0;
        return home;
    }
    uint32_t ox = 0, oy = 0, ow = 0, oh = 0, cr = 0;
    if ((fl & CF_OUT) && src == CS_PLAYER && st->ov_on) {
        wait_even(&st->ov_seq);
        ox = st->ov_x; oy = st->ov_y; ow = st->ov_w; oh = st->ov_h;
        if (!ow || !oh || ow * oh > HM_OV_MAX || ox + ow > HM_W || oy + oh > HM_H) ow = oh = 0;
    }
    if (fl & CF_OUT) {
        cr = st->corner_r * 3 / 2; if (cr > CORNER_MAX) cr = CORNER_MAX;
        if (cr && (int)cr != corner_tab_r) corner_table((int)cr);
    }
    for (uint32_t Y = Y0; Y < Y1; Y++) {
        uint16_t *row = (uint16_t *)(d + Y * fline);
        if (src == CS_SHELL) hm_up_line(row, (const uint16_t *)frames, (int)Y);
        else if (home && Y >= R1_SB_ROWS) hm_up_line(row, (const uint16_t *)homeimg, (int)Y);
        else memcpy(row, pl_nat + Y * fline, PW * 2);
        uint32_t y = Y * 2 / 3;
        if (oh && y >= oy && y < oy + oh) ov_row_pan(row, y - oy, ox, ow);
        if (cr && (Y < cr || Y >= PH - cr)) corner_row(row, Y, cr);
    }
    if (fl & CF_OUT) {
        if (oh) { st->ov_ux = ox; st->ov_uy = oy; st->ov_uw = ow; st->ov_uh = oh; st->ov_saved = 1; }
        else st->ov_saved = 0;
    }
    return home;
}
/* R1 'C': what the panel shows now, at the shell's size, into frames[0] (no overlay, no corners) */
static void compose_logical_player(void)
{
    const unsigned char *lp = plf();
    if (!lp || !frames) return;
    int home = st->home_sub_on && home_map() && is_home_frame(lp);
    memcpy(frames, home ? homeimg : lp, LSZ);
    if (home) memcpy(frames, lp, (size_t)HM_SB_H * HM_W * 2);
}
#else

/* Filas [y0,y1) de la imagen de 'src' en d, de arriba abajo y cada fila terminada antes de pasar a
 * la siguiente (en el modo de un bufer d es el que se ve: el barrido nunca encuentra una fila a
 * medias). Devuelve 1 si era el inicio de HiBy (sustituido por el launcher). */
static int compose(unsigned char *d, int src, uint32_t y0, uint32_t y1, int fl)
{
    if (y1 > HM_H) y1 = HM_H;
    const unsigned char *s = src == CS_SHELL ? frames : plf();
    if (!s || y0 >= y1) return 0;
    int home = src == CS_PLAYER && st->home_sub_on && home_map() && is_home_frame(s);
    if ((fl & CF_OUT) && comp_veil) {             /* v11: black until the lock screen is painted */
        for (uint32_t y = y0; y < y1; y++) memset(d + y * fline, 0, HM_W * 2);
        st->ov_saved = 0;
        return home;
    }
    uint32_t ox = 0, oy = 0, ow = 0, oh = 0, cr = 0;
    if ((fl & CF_OUT) && src == CS_PLAYER && st->ov_on) {
        wait_even(&st->ov_seq);
        ox = st->ov_x; oy = st->ov_y; ow = st->ov_w; oh = st->ov_h;
        if (!ow || !oh || ow * oh > HM_OV_MAX || ox + ow > HM_W || oy + oh > HM_H) ow = oh = 0;
    }
    if (fl & CF_OUT) {
        cr = st->corner_r; if (cr > CORNER_MAX) cr = CORNER_MAX;
        if (cr && (int)cr != corner_tab_r) corner_table((int)cr);
    }
    for (uint32_t y = y0; y < y1; y++) {
        uint16_t *row = (uint16_t *)(d + y * fline);
        memcpy(row, (home && y >= 30 ? homeimg : s) + y * fline, HM_W * 2);
        if (home && y < HM_SB_H) home_row(row, (const uint16_t *)(homeimg + y * fline), (int)y);
        if (oh && y >= oy && y < oy + oh) ov_row(row, y - oy, ox, ow);
        if (cr && (y < cr || y >= HM_H - cr)) corner_row(row, y, cr);
    }
    if (fl & CF_OUT) {          /* lo que el shell quita de sus capturas de pantalla (sin la flecha) */
        if (oh) { st->ov_ux = ox; st->ov_uy = oy; st->ov_uw = ow; st->ov_uh = oh; st->ov_saved = 1; }
        else st->ov_saved = 0;
    }
    return home;
}
#endif

/* fin del fotograma en curso (pan del mismo bufer) */
static void comp_edge(void) { comp_var.yoffset = (uint32_t)comp_shown * PH; r_ioctl(fb_fd, FBIOPAN_DISPLAY, &comp_var); }

/* The programs of the Store draw in buffers 0 and 1, and buffer 0 is the player's, that only draws what changes: after one of
 * them its screens had pieces of the program (and the bar that the shell takes from there). Its last picture goes back there
 * as soon as the panel is on a buffer of ours, never before: until then buffer 0 may be what is being seen */
static void pl_back(void)
{
    if (!pl_lost || st->held) return;
#ifdef HM_MODEL_R1
    if (pl_nat) memcpy(buf_at(0), pl_nat, fsize);
#else
    if (plf()) {
        memcpy(buf_at(0), plf(), fsize);
        for (int y = TOPBAR_Y0; y < TOPBAR_Y1; y++) memcpy((uint16_t *)(buf_at(0) + y * fline) + TOPBAR_PCT_X, pl_raw[y - TOPBAR_Y0], sizeof pl_raw[0]);
    }
#endif
    pl_lost = 0; pthread_cond_broadcast(&cv_vs);
}

/* Lleva al panel la composicion actual (con mu). Devuelve 1 si mostro el inicio sustituido. */
static int comp_present(void)
{
    if (!comp || !map_fb()) return 0;
    struct fb_var_screeninfo v;
    int real = r_ioctl(fb_fd, FBIOGET_VSCREENINFO, &v) ? -1 : (int)(v.yoffset / PH);
    if (real != comp_shown) {                 /* otro presento (una app, hibyctl, el arranque) */
        if (comp_shown >= 0) st->comp_foreign++;
        comp_shown = -1; comp_mark(0, PH);
    }
    if ((int)st->corner_r != comp_cr) { comp_cr = (int)st->corner_r; comp_mark(0, PH); }
    if (st->lk_veil != comp_veil) { comp_veil = st->lk_veil; comp_mark(0, PH); }   /* read once per composition */
    int t = comp_n == 2 && comp_shown == 1 ? 2 : 1, k = t - 1;
    uint32_t y0 = comp_st[k][0], y1 = comp_st[k][1];
    int inplace = real == t;                  /* escribir en el que se ve: tras el fin de fotograma */
    if (inplace && y0 >= y1) { pl_back(); return 0; }        /* nada cambio */
    comp_shown = real;                        /* comp_edge() presenta el mismo */
    uint32_t t0 = comp_now_us();
    if (inplace) comp_edge();                 /* fotograma acabado: copiar por delante del barrido */
    t0 = inplace ? comp_now_us() : t0;
    int home = compose(buf_at((uint32_t)t * PH), comp_src, y0, y1, CF_OUT);
    comp_st[k][0] = PH; comp_st[k][1] = 0;
    uint32_t us = comp_now_us() - t0;
    st->comp_us = us; if (us > st->comp_us_max) st->comp_us_max = us;
    if (!inplace) {
        comp_var.yoffset = (uint32_t)t * PH;
        r_ioctl(fb_fd, FBIOPAN_DISPLAY, &comp_var);     /* hasta el fin de fotograma, como antes */
    }
    comp_shown = t;
    st->yoffset = (uint32_t)t * PH; scan_shown_y = st->yoffset;
    st->comp_presents++;
    pl_back();
    comp_vs++; pthread_cond_broadcast(&cv_vs);
    return home;
}

/* el fotograma que el reproductor acaba de terminar en b -> plf(), con la barra de estado arreglada.
 * El DMA de hgl escribe en memoria y la cache de la CPU (escritura directa: sus lecturas si se
 * cachean) puede guardar lineas de antes: se invalidan antes de leer. */
static void comp_take_player(const unsigned char *b)
{
    unsigned char *d = plf();
    if (!d) return;
#ifdef __NR_cacheflush
    syscall(__NR_cacheflush, (void *)b, (int)fsize, 3);
#endif
#ifdef HM_MODEL_R1
    /* panel-size copy for the panel, logical copy (1.5 down) for the shell; the R1's own status
     * bar touches (sb_r1: charging and low battery colours) on the copy, before both */
    memcpy(pl_nat, b, fsize);
    sb_r1(pl_nat);
    if (d != pl_priv) fr1_begin();
    hm_down_frame((uint16_t *)d, pl_nat, fline);
    if (d != pl_priv) fr1_end();
#else
    if (d != pl_priv) fr1_begin();
    memcpy(d, b, fsize);
    for (int y = TOPBAR_Y0; y < TOPBAR_Y1; y++) memcpy(pl_raw[y - TOPBAR_Y0], (const uint16_t *)(d + y * fline) + TOPBAR_PCT_X, sizeof pl_raw[0]);
    sb_fix(d); sb_bolt(d);
    if (d != pl_priv) fr1_end();
#endif
    if (d == pl_priv) pl_priv_used = 1;
}

/* While a program has the panel ('H'), and during the boot animation, the player's drawing thread waits here (with mu). Its
 * keys are served by that same thread, so after HOLD_MAX_S it goes on, at the pace of the panel, but what it draws is not
 * shown while there is a shell to end the hold (up to 1.2.8 it was: HiBy's screen came up over the program after two
 * minutes). 1: this frame is not to be shown */
static int hold_wait(void)
{
    const int boot = boot_hold; boot_hold = 0;
    struct timespec until; clock_gettime(CLOCK_REALTIME, &until);
    if (!hold_free) until.tv_sec += boot ? BOOT_HOLD_S : HOLD_MAX_S;
    else if ((until.tv_nsec += 23000000) >= 1000000000) { until.tv_sec++; until.tv_nsec -= 1000000000; }
    st->waiting = 1;
    while (st->held)
        if (pthread_cond_timedwait(&cv, &mu, &until) == ETIMEDOUT) {
            if (!hold_free && (boot || st->input_mode != 2 || !st->shell_pid)) st->held = 0; else hold_free = 1;
            break;
        }
    st->waiting = 0;
    return st->held != 0;
}

static void comp_cmd(char c);
/* FBIOPAN_DISPLAY del reproductor con el compositor activo */
static int comp_player_pan(const struct fb_var_screeninfo *pv)
{
    pthread_mutex_lock(&mu);
    last_var = *pv; have_var = 1;
    if (st->held) {
        const int hide = hold_wait();
        last_var = *pv;
        if (hide) { st->frames++; pthread_mutex_unlock(&mu); return 0; }
    }
    scan_mark(st->capture ? 1 : 2);
    if (!map_fb() || pv->yoffset + PH > (uint32_t)comp_var.yres_virtual) {
        int r = r_ioctl(fb_fd, FBIOPAN_DISPLAY, (void *)pv);   /* sin memoria del fb: como de fabrica */
        pthread_mutex_unlock(&mu);
        return r;
    }
    if (st->dlg_pend_ms) {
        /* the player just opened a dialog ByOS draws itself (note_view): freeze the panel on what
         * it shows now, before this frame (the dialog's first) reaches it; the shell takes it from
         * here (its sheet, or 'R' to let HiBy's through). Only with the shell connected. */
        uint32_t age = dlg_ms() - st->dlg_pend_ms;
        st->dlg_pend_ms = 0;
        if (age < 1000 && !st->capture && st->input_mode == 2 && st->shell_pid) {
            comp_cmd('C');
            if (st->capture) st->dlg_holds++;
        }
    }
    comp_frames();
    if (!pl_lost) comp_take_player(buf_at(pv->yoffset));
    else if (st->capture) {                      /* a program has just gone: the shell's first frame gives the buffer back (pl_back) */
        struct timespec until; clock_gettime(CLOCK_REALTIME, &until);
        until.tv_nsec += 500000000; if (until.tv_nsec >= 1000000000) { until.tv_sec++; until.tv_nsec -= 1000000000; }
        while (pl_lost && st->capture)
            if (pthread_cond_timedwait(&cv_vs, &mu, &until) == ETIMEDOUT) break;
    }
    st->frames++;
    if (st->capture) {
        st->cap_frames++;
        /* oculto: a lo sumo un fotograma por presentacion de la libreria (o cada 23 ms) */
        uint32_t v0 = comp_vs; struct timespec until; clock_gettime(CLOCK_REALTIME, &until);
        until.tv_nsec += 23000000; if (until.tv_nsec >= 1000000000) { until.tv_sec++; until.tv_nsec -= 1000000000; }
        while (comp_vs == v0 && st->capture)
            if (pthread_cond_timedwait(&cv_vs, &mu, &until) == ETIMEDOUT) break;
    } else {
        comp_src = CS_PLAYER;
        comp_mark(0, PH);
        if (comp_present()) st->home_hits++;
    }
    vol_publish();
    pthread_mutex_unlock(&mu);
    return 0;
}

/* ordenes del shell con el compositor activo (con mu) */
static void comp_cmd(char c)
{
    if (c == 'C') {
        scan_mark(5);
        if (!st->held && !st->capture && map_fb() && map_frames()) {
            comp_frames();
#ifdef HM_MODEL_R1
            compose_logical_player();
#else
            compose(frames, CS_PLAYER, 0, HM_H, 0);      /* lo que se ve, sin capa ni esquinas */
#endif
            st->cap_frames = 0;
            st->capture = 1;
        }
    } else if (c == 'P') {
        scan_mark(3);
        if (st->capture && frames) {
            wait_even(&st->fr0_seq);
            uint32_t y0 = st->dirty_y0, y1 = st->dirty_y1;
            if (comp_src != CS_SHELL || !(y1 > y0 && y1 <= HM_H)) { y0 = 0; y1 = HM_H; }
            comp_src = CS_SHELL;
#ifdef HM_MODEL_R1
            hm_rows_up(y0, y1, &y0, &y1);               /* the shell's rows -> panel rows */
#endif
            comp_mark(y0, y1);
            comp_present();
        }
        st->presents++;
    } else if (c == 'H') {
        st->capture = 0; st->held = 1; hold_free = 0; pl_lost = 1;
    } else if (c == 'B') {
        /* from a program that had the whole panel ('H') straight back to the shell. With 'R' and 'C' the player's home was seen for a
         * moment, before the window of that program shrank into its icon */
        if (st->held && !st->capture && map_fb() && map_frames()) {
            comp_frames();
            comp_src = CS_PLAYER;                        /* (so the shell's first frame goes whole) */
            st->held = 0; st->cap_frames = 0; st->capture = 1;
            if (st->waiting) pthread_cond_broadcast(&cv);
        }
    } else if (c == 'R') {
        scan_mark(4);
        st->capture = 0; st->held = 0;
        comp_src = CS_PLAYER; comp_mark(0, PH);
        if (st->waiting) pthread_cond_broadcast(&cv);    /* presenta el reproductor su fotograma nuevo */
        else if (comp_present()) st->home_hits++;
        st->presents++;
    } else if (c == 'O') {
        scan_mark(6);
        if (!st->capture && !st->held) {
#ifdef HM_MODEL_R1
            uint32_t a, b;
            if (st->ov_saved) { hm_rows_up(st->ov_uy, st->ov_uy + st->ov_uh, &a, &b); comp_mark(a, b); }
            if (st->ov_on) { hm_rows_up(st->ov_y, st->ov_y + st->ov_h, &a, &b); comp_mark(a, b); }
#else
            if (st->ov_saved) comp_mark(st->ov_uy, st->ov_uy + st->ov_uh);
            if (st->ov_on) comp_mark(st->ov_y, st->ov_y + st->ov_h);
#endif
            comp_present();
        }
        st->presents++;
    }
}

static volatile uint32_t park_want;          /* v9 (below): stock UI pollers held */
static volatile uint32_t park_act_ms;        /* v9: last time the shell drove the player (command or input) */
static void park_release(const char *why);
static void *control(void *arg)
{
    (void)arg;
    for (;;) {
        int f = r_open(HM_FIFO, O_RDONLY);
        if (f < 0) { sleep(1); continue; }
        char c;
        while (read(f, &c, 1) == 1) {
            if (c == 'L') { pl_kick(); continue; }   /* v6: sin el mutex de la pantalla */
            if (c == 'S') { st_kick(); continue; }   /* v7: ajustes del reproductor, idem */
            if (c == 'Q') { qc_kick(); continue; }   /* v8: posicion/salto, cola, volumen, idem */
            if (c == 'U') { lu_kick(); continue; }   /* actualizar la biblioteca de HiBy */
            if (c == 'A') { al_kick(); continue; }   /* v10: activity for the player's Auto-Lock */
            if (c != 'P' && c != 'O') {          /* v9: the shell drives the player: let the held threads go at once */
                park_act_ms = np_now() | 1;
                if (park_want) park_release(c == 'R' ? "R: stock page" : c == 'H' ? "H" : "shell command");
            }
            pthread_mutex_lock(&mu);
            if (comp) { comp_cmd(c); pthread_mutex_unlock(&mu); continue; }
#ifdef HM_MODEL_R1
            /* R1: no compositor (comp_off, unexpected fb): the shell never gets the panel; the
             * player keeps it (the code below is for a panel the size of frames[]) */
            if (c == 'H' || c == 'R') { st->capture = 0; st->held = 0; if (st->waiting) pthread_cond_broadcast(&cv); }
            pthread_mutex_unlock(&mu); continue;
#endif
            if (c == 'C') {
                scan_mark(5);
                if (!st->held && !st->capture && map_frames()) {
                    unsigned char *d = buf_at(last_var.yoffset);
                    memcpy(frames, d, fsize);           /* la imagen congelada, sin capa: */
                    if (st->ov_saved)                   /* se quita en la copia, no en pantalla */
                        for (uint32_t r = 0; r < st->ov_uh; r++)
                            memcpy(frames + (st->ov_uy + r) * fline + st->ov_ux * 2, st->ov_under + r * st->ov_uw, st->ov_uw * 2);
                    fr1_begin(); memcpy(frames + fsize, frames, fsize); fr1_end();
                    st->cap_frames = 0;
                    st->capture = 1;
                }
            } else if (c == 'P') {
                scan_mark(3);
                if (st->capture && frames) {
                    frame_edge();                       /* primero el fin de fotograma, luego copiar */
                    wait_even(&st->fr0_seq);            /* casi siempre par: no retrasa la copia */
                    uint32_t y0 = st->dirty_y0, y1 = st->dirty_y1;
                    if (y1 > y0 && y1 <= HM_H) memcpy(buf_at(last_var.yoffset) + y0 * fline, frames + y0 * fline, (y1 - y0) * fline);
                    else memcpy(buf_at(last_var.yoffset), frames, fsize);
                    corners_apply(buf_at(last_var.yoffset));
                }
                st->presents++;
            } else if (c == 'H') {
                st->capture = 0; st->held = 1; hold_free = 0;
            } else if (c == 'R') {
                scan_mark(4);
                int was_capture = st->capture;
                st->capture = 0;
                st->held = 0;
                if (st->waiting) pthread_cond_broadcast(&cv);
                else if (have_var && fbmem) {
                    unsigned char *d = buf_at(last_var.yoffset);
                    frame_edge();
                    if (was_capture && frames) copy_then_ov(d, frames + fsize);
                    else { st->ov_saved = 0; ov_apply(d); }
                    corners_apply(d);
                }
                st->presents++;
            } else if (c == 'O') {
                scan_mark(6);
                if (!st->capture && !st->held && map_fb()) {
                    unsigned char *d = buf_at(last_var.yoffset);
                    frame_edge();            /* al empezar el vblank: quitar y poner seguidos */
                    ov_restore(d);           /* (decenas de us), nunca se barre a medias */
                    ov_apply(d);
                    corners_apply(d);
                }
                st->presents++;
            }
            pthread_mutex_unlock(&mu);
        }
        close(f);
    }
    return 0;
}

/* ---------------------------------------------------------------- entrada */
static int find_real_touch(void)
{
    for (int i = 0; i < 16; i++) {
        char p[32], name[64] = "";
        snprintf(p, sizeof p, "/dev/input/event%d", i);
        int f = r_open(p, O_RDONLY | O_NONBLOCK);
        if (f < 0) continue;
        r_ioctl(f, EVIOCGNAME(sizeof name), name);
        close(f);
        if (REAL_TS(name)) { strcpy(real_ts, p); return 1; }
    }
    return 0;
}

static int create_uinput(void)
{
    int rf = r_open(real_ts, O_RDONLY | O_NONBLOCK);
    if (rf < 0) return 0;
    char name[64] = "";
    r_ioctl(rf, EVIOCGNAME(sizeof name), name);
    uin = r_open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (uin < 0) { close(rf); return 0; }
    struct uinput_user_dev d; memset(&d, 0, sizeof d);
    snprintf(d.name, sizeof d.name, "%s", name);
    d.id.bustype = BUS_VIRTUAL; d.id.vendor = 0x4859; d.id.product = 0x4d44;
    r_ioctl(uin, UI_SET_EVBIT, EV_SYN); r_ioctl(uin, UI_SET_EVBIT, EV_KEY); r_ioctl(uin, UI_SET_EVBIT, EV_ABS);
    r_ioctl(uin, UI_SET_KEYBIT, BTN_TOUCH);
#ifdef HM_MODEL_R1
    /* Exactly the real device's axes (EVIOCGABS answers for any axis): the R1 player does not know
     * "hyn_ts" by name, and a clone with ABS_X/ABS_Y is a single-touch screen to it (every tap at
     * 0,0, measured in the VM). hyn_ts also reports ABS_MT_PRESSURE and is a direct device. */
    int axes[] = { ABS_MT_TOUCH_MAJOR, ABS_MT_WIDTH_MAJOR, ABS_MT_POSITION_X, ABS_MT_POSITION_Y, ABS_MT_TRACKING_ID, ABS_MT_PRESSURE };
    unsigned long absbits[ABS_CNT / (8 * sizeof(long)) + 1]; memset(absbits, 0, sizeof absbits);
    r_ioctl(rf, EVIOCGBIT(EV_ABS, sizeof absbits), absbits);
    r_ioctl(uin, UI_SET_PROPBIT, INPUT_PROP_DIRECT);
#else
    int axes[] = { ABS_X, ABS_Y, ABS_MT_TOUCH_MAJOR, ABS_MT_WIDTH_MAJOR, ABS_MT_POSITION_X, ABS_MT_POSITION_Y, ABS_MT_TRACKING_ID };
#endif
    for (unsigned i = 0; i < sizeof axes / sizeof axes[0]; i++) {
        struct input_absinfo ai;
#ifdef HM_MODEL_R1
        if (!((absbits[axes[i] / (8 * sizeof(long))] >> (axes[i] % (8 * sizeof(long)))) & 1)) continue;
#endif
        if (r_ioctl(rf, EVIOCGABS(axes[i]), &ai) == 0) {
            r_ioctl(uin, UI_SET_ABSBIT, axes[i]);
            d.absmin[axes[i]] = ai.minimum; d.absmax[axes[i]] = ai.maximum;
        }
    }
    close(rf);
    if (write(uin, &d, sizeof d) != sizeof d || r_ioctl(uin, UI_DEV_CREATE)) { close(uin); uin = -1; return 0; }
    char sys[64] = "";
    if (r_ioctl(uin, UI_GET_SYSNAME(sizeof sys), sys) < 0) { r_ioctl(uin, UI_DEV_DESTROY); close(uin); uin = -1; return 0; }
    char dir[96]; snprintf(dir, sizeof dir, "/sys/class/input/%s", sys);
    for (int tries = 0; tries < 200 && !virt_ts[0]; tries++) {
        DIR *dd = opendir(dir);
        if (dd) {
            struct dirent *e;
            while ((e = readdir(dd)))
                if (!strncmp(e->d_name, "event", 5)) snprintf(virt_ts, sizeof virt_ts, "/dev/input/%s", e->d_name);
            closedir(dd);
        }
        if (virt_ts[0]) {
            struct stat s;
            for (int k = 0; k < 200 && stat(virt_ts, &s); k++) usleep(5000);
            if (stat(virt_ts, &s)) virt_ts[0] = 0;
        } else usleep(5000);
    }
    if (!virt_ts[0]) { r_ioctl(uin, UI_DEV_DESTROY); close(uin); uin = -1; return 0; }
    return 1;
}

/* Shell caido: durante SHELL_GRACE_S se mantiene su ultima imagen (la captura sigue: el
 * reproductor sigue sonando y alternando bufers sin que se vea) y la tactil no llega al
 * reproductor; asi la interfaz de fabrica no asoma mientras el supervisor lo relanza. Si no
 * vuelve en ese tiempo, se suelta todo (red de seguridad: el aparato sigue siendo usable). */
#define SHELL_GRACE_S 20
static double mono_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void shell_release(void)
{
    struct input_event up[3]; memset(up, 0, sizeof up);
    up[0].type = EV_KEY; up[0].code = BTN_TOUCH; up[0].value = 0;
    up[1].type = EV_SYN; up[1].code = SYN_MT_REPORT;
    up[2].type = EV_SYN; up[2].code = SYN_REPORT;
    write(uin, up, sizeof up);
    pthread_mutex_lock(&mu);
    st->lk_arm = st->lk_veil = 0;             /* v11: nobody is left to paint a lock screen: never a black panel for good */
    if (comp) {
        st->capture = 0; st->held = 0; st->ov_on = 0;
        comp_src = CS_PLAYER; comp_mark(0, PH);
        if (st->waiting) pthread_cond_broadcast(&cv);
        else comp_present();
        pthread_mutex_unlock(&mu);
        return;
    }
#ifdef HM_MODEL_R1
    st->capture = 0; st->held = 0; st->ov_on = 0;     /* R1 without compositor: the panel was never ours */
    if (st->waiting) pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
    return;
#endif
    if (st->capture || st->held) {
        st->capture = 0; st->held = 0;
        if (st->waiting) pthread_cond_broadcast(&cv);
        else if (fbmem && frames) { frame_edge(); memcpy(buf_at(last_var.yoffset), frames + fsize, fsize); st->ov_saved = 0; corners_apply(buf_at(last_var.yoffset)); }
    }
    st->ov_on = 0;
    if (fbmem) { frame_edge(); ov_restore(buf_at(last_var.yoffset)); }
    pthread_mutex_unlock(&mu);
}

static void *input_thread(void *arg)
{
    (void)arg;
    int rf = r_open(real_ts, O_RDONLY);
    unlink(HM_SOCK);
    int ls = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    strcpy(a.sun_path, HM_SOCK);
    if (ls >= 0 && (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 1))) { close(ls); ls = -1; }
    int cl = -1; double down_t = 0;          /* down_t > 0: el shell se cayo en ese instante */
    struct input_event ev[64];
    for (;;) {
        if (down_t && mono_s() - down_t > SHELL_GRACE_S) { down_t = 0; shell_release(); }
        struct pollfd p[3]; int n = 0;
        int irf = -1, ils = -1, icl = -1;
        if (rf >= 0) { p[n].fd = rf; p[n].events = POLLIN; irf = n++; }
        if (ls >= 0 && cl < 0) { p[n].fd = ls; p[n].events = POLLIN; ils = n++; }
        if (cl >= 0) { p[n].fd = cl; p[n].events = POLLIN; icl = n++; }
        if (poll(p, n, down_t ? 500 : -1) < 0) { if (errno == EINTR) continue; sleep(1); continue; }
        if (irf >= 0 && (p[irf].revents & POLLIN)) {
            ssize_t r = read(rf, ev, sizeof ev);
            if (r > 0 && cl < 0 && !down_t) write(uin, ev, r);   /* paso directo (no mientras el shell vuelve) */
        }
        if (ils >= 0 && (p[ils].revents & POLLIN)) {
            cl = accept(ls, 0, 0);
            if (cl >= 0) {
                down_t = 0;                                    /* el shell volvio: sigue con su imagen */
                struct ucred cr; socklen_t cl_len = sizeof cr;
                st->shell_pid = getsockopt(cl, SOL_SOCKET, SO_PEERCRED, &cr, &cl_len) == 0 ? (uint32_t)cr.pid : 0;
                st->input_mode = 2;
            }
        }
        if (icl >= 0 && (p[icl].revents & (POLLIN | POLLHUP | POLLERR))) {
            ssize_t r = read(cl, ev, sizeof ev);
            if (r <= 0) {
                close(cl); cl = -1; st->input_mode = 1;
                st->lk_arm = 0;                                /* v11: the next shell arms again, if it knows how; the veil stays with the capture */
                /* el shell murio: soltar el toque a medias; su imagen se queda SHELL_GRACE_S */
                { struct input_event up[3]; memset(up, 0, sizeof up);
                  up[0].type = EV_KEY; up[0].code = BTN_TOUCH; up[0].value = 0;
                  up[1].type = EV_SYN; up[1].code = SYN_MT_REPORT;
                  up[2].type = EV_SYN; up[2].code = SYN_REPORT;
                  write(uin, up, sizeof up); }
                if (st->capture || st->held) down_t = mono_s(); else shell_release();
                continue;
            }
            r -= r % sizeof ev[0];
            if (r > 0) { park_act_ms = np_now() | 1; if (park_want) park_release("input to the player"); write(uin, ev, r); }   /* v9 */
        }
    }
    return 0;
}

/* si el shell se cuelga (sin morir) seguiria con la tactil capturada: matarlo */

/* Fin de la animacion de arranque, sin depender de la version del shell: cuando el shell da
 * senales de vida (shell_beat) o pasan BOOT_HOLD_S, se pide el final a hibyboot
 * (/tmp/hibyos_boot_stop), se espera su fundido (<= 1,5 s) y se suelta al reproductor. */
static void *boot_release(void *arg)
{
    (void)arg;
    struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
    uint32_t beat0 = st->shell_beat;
    for (;;) {
        usleep(100000);
        struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
        double el = (t.tv_sec - t0.tv_sec) + (t.tv_nsec - t0.tv_nsec) / 1e9;
        if (!st->held) break;                                  /* ya lo solto el shell ('R') */
        if (st->shell_beat != beat0 || el > BOOT_HOLD_S - 2) {
            int f = r_open("/tmp/hibyos_boot_stop", O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f >= 0) close(f);
            for (int i = 0; i < 15 && !access("/tmp/hibyos_boot", F_OK); i++) usleep(100000);
            pthread_mutex_lock(&mu);
            st->held = 0;
            if (st->waiting) pthread_cond_broadcast(&cv);
            pthread_mutex_unlock(&mu);
            break;
        }
    }
    return 0;
}

static void *watchdog(void *arg)
{
    (void)arg;
    uint32_t last = 0; int still = 0, veil = 0;
    for (;;) {
        sleep(1);
        /* v11: a veil nobody will lift (the shell that came back after a crash has no lock screen: an
         * older one, or a safe start without it): the panel gets its picture back */
        if (!st->lk_veil || st->lk_arm) veil = 0;
        else if (++veil > SHELL_GRACE_S) {
            pthread_mutex_lock(&mu);
            st->lk_veil = 0; if (comp) comp_present();
            pthread_mutex_unlock(&mu);
            veil = 0;
        }
        if (st->input_mode != 2 || !st->shell_pid) { still = 0; continue; }
        uint32_t b = st->shell_beat;
        if (b != last) { last = b; still = 0; continue; }
        if (++still >= 10) {             /* 10 s: con poca memoria el shell puede ir lento sin estar colgado */
            kill((pid_t)st->shell_pid, SIGKILL);   /* el cierre del socket hace el resto */
            still = 0;
        }
    }
    return 0;
}

/* ---------------------------------------------------------------- v9: stock UI threads behind ByOS
 * docs/research_stock_ui_shutdown.md (S1). With ByOS in front the stock UI hardly draws, but its
 * polling threads wake ~650 times a second (four 100 Hz loops), screen on or off.
 *  - Always on: the polling/service threads (by name, the set that the S1 freeze tests showed
 *    independent from playback) get nice +10, so they yield to the audio and the shell under load
 *    and never starve (no SCHED_IDLE: on one core it stalls them whenever the shell animates).
 *    Rescanned every 3 s for the first 90 s (threads appear over time), then every minute.
 *  - Experimental, only while the shell holds a lease (park_lease_ms, Settings > Developer):
 *    the three busiest pure pollers are held at their NEXT usleep()/sleep() (our interposed ones, the
 *    player imports both), i.e. where they would sleep anyway and normally hold no lock: no
 *    signals, no ptrace, nothing to undo if something dies. Each held thread waits on a futex with
 *    a 1 s timeout and re-checks, so a lost wake-up costs at most 1 s. Everything is let go when
 *    the lease runs out (shell dead, busy or restarted), at once on any command or input the shell
 *    sends to the player ('R' for a stock page, 'H', L/S/Q, forwarded touches; held again only after
 *    10 s without any), when a stock
 *    service may need them (Wi-Fi up, USB connected, Bluetooth/USB DAC output, sound that is not
 *    a local file), and for good if a thread that must run (GUI main, events, music, input; audio while it plays)
 *    stops switching for 5 s while they are held (a held thread with a lock: park_off). */
#define SVC_NICE 10
static const char *const SVC_NICE_SET[] = { "lg_message_thre", "lg_http_msg", "lg_cover_thread", "lg_playing_plan",
    "system_lister", "lg_dlna", "airplay meta", "airplay data", "link_broadcast_", "link_send_threa",
    "link_receive_th", "transport_recei", "lg_explore", "lg_most_played_", "lg_list_thread", "lg_broadcast",
    "album_cover_par", "hibylink_cover_", 0 };
/* parked: the 100/50 Hz pollers only (system_lister never: its part in jack/USB/battery is unknown) */
/* lg_message_thread is NOT parked: with it held, "next" restarted the track instead of advancing and
 * opening Tidal (the shell drives HiBy's pages) failed (VM, 18-12) */
static const char *const SVC_PARK_SET[] = { "lg_http_msg", "lg_cover_thread", "lg_playing_plan", 0 };
/* must keep running while others are held (each wakes >= 25 times a second, also paused) */
static const char *const SVC_WATCH_SET[] = { "HiBy_Event_Thre", "lg_music_player", "lg_ial", 0 };
/* the audio writer waits on a condition until the first song, so it is only watched while sound flows */
#define SVC_WATCH_AUDIO "HiBy_Main_Threa"
#define SVC_MAX 96
static struct { int tid, niced, watch, still; long vcsw; } svt[SVC_MAX];
static int nsvt;
static volatile uint32_t park_want, park_gen;
static volatile uint32_t alsa_ms;                 /* last libasound write (Bluetooth, USB DAC) */
static __thread int pk_cls;                      /* 0 = not classified, 1 = parkable, 2 = never */

static int svc_in(const char *c, const char *const *set) { for (; *set; set++) if (!strcmp(c, *set)) return 1; return 0; }
static int svc_read(const char *p, char *b, int n)
{
    int f = r_open(p, O_RDONLY); if (f < 0) return -1;
    int k = (int)read(f, b, n - 1); r_close(f); if (k < 0) return -1;
    b[k] = 0; if (k && b[k - 1] == '\n') b[k - 1] = 0;
    return k;
}
static long svc_vcsw(int tid)
{
    char p[64], b[1024]; snprintf(p, sizeof p, "/proc/self/task/%d/status", tid);
    if (svc_read(p, b, sizeof b) <= 0) return -1;
    char *m = strstr(b, "\nvoluntary_ctxt_switches:"); return m ? atol(m + 25) : -1;
}
/* names niced so far, logged in ONE line at the end of the startup window (later additions: one line each) */
static char svc_names[640];
static void svc_log_names(void)
{
    int f = r_open("/usr/data/hibymod/disp.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (f < 0) return;
    char b[760]; int n = snprintf(b, sizeof b, "svc: nice +%d -> %s (%u threads)\n", SVC_NICE, svc_names, st->svc_niced);
    if (n > (int)sizeof b - 1) n = sizeof b - 1;
    if (write(f, b, n) < 0) {}
    r_close(f);
    svc_names[0] = 0;
}
static void svc_scan(void)
{
    DIR *d = opendir("/proc/self/task"); if (!d) return;
    int pid = getpid();
    struct dirent *e;
    while ((e = readdir(d))) {
        int tid = atoi(e->d_name), i;
        if (tid <= 0) continue;
        for (i = 0; i < nsvt && svt[i].tid != tid; i++) {}
        if (i < nsvt || nsvt == SVC_MAX) continue;
        char p[64], c[24]; snprintf(p, sizeof p, "/proc/self/task/%d/comm", tid);
        if (svc_read(p, c, sizeof c) <= 0) continue;
        svt[nsvt].tid = tid; svt[nsvt].niced = 0; svt[nsvt].still = 0; svt[nsvt].vcsw = -1;
        svt[nsvt].watch = tid == pid || svc_in(c, SVC_WATCH_SET) ? 1 : !strcmp(c, SVC_WATCH_AUDIO) ? 2 : 0;
        if (svc_in(c, SVC_NICE_SET) && !setpriority(PRIO_PROCESS, (id_t)tid, SVC_NICE)) {
            svt[nsvt].niced = 1; st->svc_niced++;
            size_t u = strlen(svc_names); snprintf(svc_names + u, sizeof svc_names - u, "%s%s", u ? "," : "", c);
        }
        nsvt++;
    }
    closedir(d);
}
static void park_release(const char *why)
{
    if (!park_want) return;
    park_want = 0; park_gen++;
    syscall(SYS_futex, &park_gen, FUTEX_WAKE_PRIVATE, 0x7fffffff, 0, 0, 0);
    if (st->park_events <= 20 || st->park_events % 50 == 0 || st->park_off) comp_log("park: resume (%s)", why);
}
static int svc_is(const char *p, const char *v) { char b[16]; return svc_read(p, b, sizeof b) > 0 && !strcmp(b, v); }
static int np_local_open(void)
{
    for (int i = 0; i < HM_NP_SLOTS; i++)
        if (st->np_open[i].gen && st->np_open[i].fd >= 0 && strstr((const char *)st->np_open[i].path, "/mnt/")) return 1;
    return 0;
}
/* why parking must not happen now (0 = it may) */
static const char *park_veto(uint32_t now)
{
    uint32_t lease = st->park_lease_ms;
    if (!lease || (int32_t)(lease - now) <= 0) return "lease";
    if (st->park_off) return "off";
    if (park_act_ms && now - park_act_ms < 10000) return "shell activity";   /* 10 s quiet first */
    if (!st->capture || st->held) return "stock page";
    if (alsa_ms && now - alsa_ms < 10000) return "bluetooth/usb output";
    if (svc_is("/sys/class/net/wlan0/operstate", "up")) return "wi-fi";
    if (svc_is("/sys/class/power_supply/usb/online", "1")) return "usb";
    if (st->pcm_last_ms && now - st->pcm_last_ms < 2000 && !np_local_open()) return "stream";
    return 0;
}
/* a thread that must run did not switch for 5 s while others were held: let all go, for good */
static void park_liveness(void)
{
    uint32_t now = np_now();
    int sounding = st->pcm_last_ms && now - st->pcm_last_ms < 1000;
    for (int i = 0; i < nsvt; i++) {
        if (!svt[i].watch) continue;
        if (svt[i].watch == 2 && !sounding) { svt[i].vcsw = -1; svt[i].still = 0; continue; }
        long v = svc_vcsw(svt[i].tid);
        if (v < 0) { svt[i].watch = 0; continue; }          /* the thread ended */
        if (v != svt[i].vcsw || svt[i].vcsw < 0) { svt[i].vcsw = v; svt[i].still = 0; continue; }
        if (++svt[i].still >= 5) {
            st->park_off = 1; st->park_trips++;
            char why[64]; snprintf(why, sizeof why, "thread %d stopped answering: parking off until restart", svt[i].tid);
            park_release(why);
            return;
        }
    }
}
static void *svc_thread(void *arg)
{
    (void)arg;
    uint32_t t0 = np_now(), next = 0; const char *last = "";
    st->park_ver = 1;
    for (;;) {
        uint32_t lv = st->park_lease_ms;
        struct timespec ts = { 1, 0 };
        syscall(SYS_futex, &st->park_lease_ms, FUTEX_WAIT, lv, &ts, 0, 0);   /* 1 s, or the shell changed the lease */
        uint32_t now = np_now(), up = now - t0;
        if (up >= next) { svc_scan(); next = up + (up < 90000 ? 3000 : 60000); if (up >= 90000 && svc_names[0]) svc_log_names(); }
        const char *veto = park_veto(now);
        if (!veto && !park_want) {
            for (int i = 0; i < nsvt; i++) { svt[i].vcsw = -1; svt[i].still = 0; }
            park_want = 1; st->park_events++;
            if (st->park_events <= 20 || st->park_events % 50 == 0) comp_log("park: holding the stock UI pollers at their next sleep (%u)", st->park_events);
        } else if (veto && park_want) park_release(veto);
        else if (veto && strcmp(veto, last) && strcmp(veto, "lease") && strcmp(veto, "shell activity")) comp_log("park: not now (%s)", veto);
        if (veto) last = veto;
        if (park_want) park_liveness();
    }
    return 0;
}
/* the player's sleeps (usleep/sleep are imported, so these are the ones it calls) */
static void park_point(void)
{
    if (!pk_cls) {
        char c[24];
        pk_cls = svc_read("/proc/thread-self/comm", c, sizeof c) > 0 && svc_in(c, SVC_PARK_SET) ? 1 : 2;
    }
    if (pk_cls != 1 || !st) return;
    __sync_fetch_and_add(&st->park_n, 1);
    while (park_want) {
        uint32_t g = park_gen;
        struct timespec ts = { 1, 0 };
        if (!park_want) break;
        syscall(SYS_futex, &park_gen, FUTEX_WAIT_PRIVATE, g, &ts, 0, 0);
    }
    __sync_fetch_and_sub(&st->park_n, 1);
}
int usleep(useconds_t us)
{
    static int (*r)(useconds_t);
    if (!r) r = dlsym(RTLD_NEXT, "usleep");
    if (park_want) park_point();
    return r ? r(us) : 0;
}
unsigned int sleep(unsigned int s)
{
    static unsigned int (*r)(unsigned int);
    if (!r) r = dlsym(RTLD_NEXT, "sleep");
    if (park_want) park_point();
    return r ? r(s) : 0;
}

/* ---------------------------------------------------------------- inicio */
/* Base de datos de la biblioteca construida en el PC o el movil (SYNC_PROTOCOL 13.2 paso 5):
 * si hibysync dejo una preparada (staged.json), hibytag apply-staged la comprueba y la pone en su
 * sitio antes de que el reproductor la abra. Con un limite de 10 s: si no acaba, se mata y el
 * reproductor arranca con la de siempre (nunca se queda sin base de datos). */
static void db_log(const char *m, int v)
{
    int f = r_open("/usr/data/hibymod/disp.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (f >= 0) { char b[128]; int n = snprintf(b, sizeof b, "db: %s %d\n", m, v); if (write(f, b, n) < 0) {} close(f); }
}
static void db_apply_staged(void)
{
    static const char *tag = "/usr/data/hibymod/shell/hibytag";
    if (access("/usr/data/hibymod/sync/db/staged.json", F_OK)) return;
    if (access(tag, X_OK)) { db_log("hibytag no ejecutable", errno); return; }
    pid_t pid = fork();
    if (pid < 0) { db_log("fork", errno); return; }
    if (pid == 0) { unsetenv("LD_PRELOAD"); execl(tag, tag, "apply-staged", (char *)0); _exit(127); }
    for (int i = 0; i < 200; i++) {                 /* 200 x 50 ms */
        int stt = 0; pid_t r = waitpid(pid, &stt, WNOHANG);
        if (r == pid) { db_log("apply-staged termino, estado", stt); return; }
        if (r < 0) { db_log("waitpid", errno); return; }
        usleep(50000);
    }
    kill(pid, SIGKILL); waitpid(pid, 0, 0);
    db_log("apply-staged: mas de 10 s, cortado", 0);
}
__attribute__((constructor)) static void init(void)
{
    resolve();
    if (!r_open || !r_ioctl) return;
    char name[32] = {0};
    int f = r_open("/proc/self/comm", O_RDONLY);
    if (f >= 0) { read(f, name, sizeof name - 1); close(f); }
    if (strncmp(name, "hiby_player", 11)) return;
    db_apply_staged();                       /* biblioteca construida en el PC: antes de que main() abra la base de datos */
    int s = r_open(HM_STATE, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (s < 0) return;
    if (ftruncate(s, HM_STATE_SIZE)) { close(s); return; }
    void *m = mmap(0, HM_STATE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, s, 0);
    close(s);
    if (m == MAP_FAILED) return;
    st = m;
    memset((void *)st, 0, sizeof *st);
    comp_req = access(COMP_OFF, F_OK) != 0;  /* compositor (un solo dueno del panel), salvo comp_off */
    /* animacion de arranque (hibyboot) en pantalla: el reproductor espera en su primer pan
     * hasta que el shell lo suelte ('R') o pasen BOOT_HOLD_S; su carga sigue por debajo */
    if (!access("/tmp/hibyos_boot", F_OK) && access("/tmp/hibyos_boot_stop", F_OK)) { st->held = 1; boot_hold = 1; }
    unlink(HM_FIFO);
    if (boot_hold) { pthread_t tb; if (!pthread_create(&tb, 0, boot_release, 0)) pthread_detach(tb); else st->held = 0; }
    if (mkfifo(HM_FIFO, 0600)) return;
    pthread_t t;
    al_check();                                    /* v10: st->caps before the shell can look */
    if (pthread_create(&t, 0, control, 0)) return;
    pthread_detach(t);
    if (pthread_create(&t, 0, lu_monitor, 0) == 0) pthread_detach(t);   /* escaneos de la biblioteca */
    if (pthread_create(&t, 0, svc_thread, 0) == 0) pthread_detach(t);  /* v9: nice + parking of the stock UI pollers */
    scan_start();                                                       /* diagnostico (scanlog_on) */
    if (access("/usr/data/hibymod/no_input_bridge", F_OK) && find_real_touch() && create_uinput()) {
        if (pthread_create(&t, 0, input_thread, 0) == 0) {
            pthread_detach(t); st->input_mode = 1;
            if (pthread_create(&t, 0, watchdog, 0) == 0) pthread_detach(t);
        }
        else { r_ioctl(uin, UI_DEV_DESTROY); close(uin); uin = -1; virt_ts[0] = 0; }
    }
    st->np_magic = HM_NP_MAGIC;
    st->magic = HM_MAGIC;
    active = 1;
}

/* El reproductor recorre /dev/input y abriria tambien el tactil virtual (toques
 * duplicados): si lo abre por su nombre recibe un descriptor mudo. */
static int is_virt(const char *path) { return active && virt_ts[0] && path && !strcmp(path, virt_ts); }

static const char *redirect(const char *path)
{
    if (active && st && st->input_mode && path && real_ts[0] && !strcmp(path, real_ts)) return virt_ts;
    return path;
}

static void note_view(const char *path)
{
    if (!active || !path) return;
    size_t l = strlen(path);
    if (l > 5 && (!strcmp(path + l - 5, ".view") || !strcmp(path + l - 4, ".dlg"))) {
        const char *b = strrchr(path, '/'); b = b ? b + 1 : path;
        uint32_t s = st->vlog_seq;
        snprintf(st->vlog[s % HM_VLOG], sizeof st->vlog[0], "%s", b);
        __sync_synchronize();
        st->vlog_seq = s + 1;
        if (st->dlg_watch[0] && st->input_mode == 2) {     /* a dialog the shell draws itself */
            char k[48]; snprintf(k, sizeof k, "|%s|", b);
            if (strstr((const char *)st->dlg_watch, k)) st->dlg_pend_ms = dlg_ms() | 1;
        }
    }
}

/* ---------------------------------------------------------------- lo que suena */
static pthread_mutex_t np_mu = PTHREAD_MUTEX_INITIALIZER;   /* solo escritores de np_open[] */
static volatile int pcm_fd = -1;
static __thread int in_alsa;              /* dentro de libasound: sus ioctl no se cuentan dos veces */

static uint32_t np_now(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)t.tv_sec * 1000u + (uint32_t)(t.tv_nsec / 1000000);
}

static int is_audio(const char *p)
{
    if (strncmp(p, "/data/mnt/", 10) && strncmp(p, "/usr/data/mnt/", 14) && strncmp(p, "/mnt/", 5)) return 0;
    const char *d = strrchr(p, '.');
    if (!d || strchr(d, '/') || strlen(d) > 6) return 0;
    static const char *ext[] = { ".flac", ".mp3", ".m4a", ".aac", ".alac", ".wav", ".aif", ".aiff", ".ape",
        ".wv", ".ogg", ".oga", ".opus", ".dsf", ".dff", ".wma", ".mp2", ".iso", ".mqa", ".tak", ".tta", 0 };
    for (int i = 0; ext[i]; i++) if (!strcasecmp(d, ext[i])) return 1;
    return 0;
}

static void np_begin(void) { pthread_mutex_lock(&np_mu); st->np_seq++; __sync_synchronize(); }
static void np_end(void) { __sync_synchronize(); st->np_seq++; pthread_mutex_unlock(&np_mu); }

/* posicion inicial pedida en la orden 'L' (pos=): el reproductor abre el fichero en esa
 * posicion sin hacer lseek, asi que se anota aqui para que el contador de tramas parta de
 * ahi (si no, Reproduciendo y el estado de Podcasts/Audiolibros volvian a 0 al reanudar) */
static char np_start_path[1024];
static volatile int np_start_ms;
static volatile uint32_t np_start_until;
static int np_same_path(const char *a, const char *b)
{
    if (!a || !b) return 0;
    const char *ma = strstr(a, "/mnt/"), *mb = strstr(b, "/mnt/");
    if (ma && mb) return !strcmp(ma, mb);
    return !strcmp(a, b);
}
static void np_start_note(const char *path, int ms)
{
    if (path && ms > 0) {
        snprintf(np_start_path, sizeof np_start_path, "%s", path);
        np_start_ms = ms;
        __sync_synchronize();
        np_start_until = np_now() + 15000;
    } else {
        np_start_ms = 0;
        np_start_until = 0;
    }
}
static void note_audio_open(const char *path, int fd)
{
    np_begin();
    uint32_t now = np_now();
    /* un fd reutilizado sin que viesemos el cierre (fclose cierra por dentro de libc) */
    for (int i = 0; i < HM_NP_SLOTS; i++)
        if (st->np_open[i].gen && st->np_open[i].fd == fd) { st->np_open[i].fd = -1; st->np_open[i].close_ms = now; }
    /* ranura: una vacia; si no, la cerrada mas antigua; si no, la mas antigua */
    int k = -1;
    for (int i = 0; i < HM_NP_SLOTS && k < 0; i++) if (!st->np_open[i].gen) k = i;
    if (k < 0)
        for (int i = 0; i < HM_NP_SLOTS; i++)
            if (st->np_open[i].fd < 0 && (k < 0 || st->np_open[i].gen < st->np_open[k].gen)) k = i;
    if (k < 0) { k = 0; for (int m = 1; m < HM_NP_SLOTS; m++) if (st->np_open[m].gen < st->np_open[k].gen) k = m; }
    struct hm_np_open *e = &st->np_open[k];
    snprintf(e->path, sizeof e->path, "%s", path);
    e->fd = fd; e->tid = (uint32_t)syscall(SYS_gettid);
    e->open_ms = now; e->close_ms = 0; e->frames_at_open = st->pcm_frames;
    e->nseeks = 0; e->seek_ms = 0; e->seek_frames = 0; e->seek_lo = 0; e->seek_hi = 0;
    e->start_ms = 0;
    if (np_start_ms > 0 && now < np_start_until && np_same_path(np_start_path, path)) e->start_ms = (uint32_t)np_start_ms;
    e->gen = ++st->np_gen;
    np_end();
}

static int np_slot(int fd)
{
    for (int i = 0; i < HM_NP_SLOTS; i++) if (st->np_open[i].gen && st->np_open[i].fd == fd) return i;
    return -1;
}

static void note_close(int fd)
{
    if (fd == pcm_fd) { pcm_fd = -1; st->pcm_open = 0; }
    if (np_slot(fd) < 0) return;           /* lo normal: sin cerrojo */
    np_begin();
    int i = np_slot(fd);
    if (i >= 0) { st->np_open[i].fd = -1; st->np_open[i].close_ms = np_now(); }
    np_end();
}

static void note_seek(int fd, long long off)
{
    if (np_slot(fd) < 0) return;
    np_begin();
    int i = np_slot(fd);
    if (i >= 0) {
        struct hm_np_open *e = &st->np_open[i];
        e->seek_lo = (uint32_t)off; e->seek_hi = (uint32_t)((unsigned long long)off >> 32);
        e->seek_ms = np_now(); e->seek_frames = st->pcm_frames; e->nseeks++;
    }
    np_end();
}
/* un salto pedido con la orden 'Q' (no pasa por lseek): la pista sigue en el mismo fd o lo
 * reabre; se anota la posicion nueva para que el contador de tramas parta de ahi */
static void np_mark_seek(int ms)
{
    char path[400] = "";
    np_begin();
    int best = -1;
    for (int i = 0; i < HM_NP_SLOTS; i++)
        if (st->np_open[i].gen && st->np_open[i].fd >= 0 && (best < 0 || st->np_open[i].gen > st->np_open[best].gen)) best = i;
    if (best >= 0) {
        struct hm_np_open *e = &st->np_open[best];
        snprintf(path, sizeof path, "%s", e->path);
        e->start_ms = (uint32_t)(ms > 0 ? ms : 0);
        e->frames_at_open = st->pcm_frames;
        e->gen = ++st->np_gen;
        e->nseeks = 0; e->seek_ms = 0; e->seek_frames = 0; e->seek_lo = 0; e->seek_hi = 0;
    }
    np_end();
    if (path[0]) np_start_note(path, ms);
}

/* Proteccion del audio: el hilo que escribe al PCM (en este firmware "HiBy_Main_Thread",
 * ioctl WRITEI de tinyalsa; con BT/USB, snd_pcm_writei) esta en SCHED_FIFO 10 SOLO durante la
 * escritura (rt_enter/rt_leave alrededor de la llamada real): gana la latencia de despertar
 * cuando el DMA deja sitio. Antes se quedaba en tiempo real para siempre y ese hilo tambien
 * abre, analiza y decodifica: al empezar una pista (bufer vacio, las escrituras no bloquean)
 * ocupaba la CPU ~1 s y la interfaz se congelaba (medido: pintar un toque 974 ms en vez de
 * 12 ms). Fuera de la escritura va como en el firmware de fabrica. El kernel limita el tiempo real al 95 %
 * (sched_rt_runtime_us = 950000), asi que un fallo suyo no congela el sistema.
 * Se desactiva con /usr/data/hibymod/no_rt. El decodificador ("lg_music_player") no se toca. */
#define RT_PRIO 10
static __thread int rt_done;
static int rt_boost(void)                /* 1 = este hilo queda en tiempo real */
{
    rt_done = 1;
    if (!access("/usr/data/hibymod/no_rt", F_OK)) return 0;
    struct sched_param sp = { .sched_priority = RT_PRIO };
    int e = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    uint32_t tid = (uint32_t)syscall(SYS_gettid);
    st->rt_err = (uint32_t)e; st->rt_count++;
    if (!e) { st->rt_tid = tid; st->rt_prio = RT_PRIO; }
    int f = r_open("/usr/data/hibymod/disp.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (f >= 0) {
        char l[96], c[20] = "";
        int k = r_open("/proc/thread-self/comm", O_RDONLY);
        if (k >= 0) { ssize_t n = read(k, c, sizeof c - 1); if (n > 0) c[n - 1] = 0; r_close(k); }
        int n = snprintf(l, sizeof l, "rt: hilo %u (%s) SCHED_FIFO %d: %s\n", tid, c, RT_PRIO, e ? strerror(e) : "ok");
        if (write(f, l, n) < 0) {}
        r_close(f);
    }
    return !e;
}

static __thread int rt_on;               /* 1 = este hilo puede usar tiempo real (sin no_rt) */
static void rt_enter(void)
{
    if (!rt_done) { rt_on = rt_boost(); return; }
    if (rt_on) { struct sched_param sp = { .sched_priority = RT_PRIO }; pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp); }
}
static void rt_leave(void)
{
    if (rt_on) { struct sched_param sp = { .sched_priority = 0 }; pthread_setschedparam(pthread_self(), SCHED_OTHER, &sp); }
}
/* v9: an underrun (EPIPE on a PCM write). At a track start or right after a skip (an audio file
 * opened or a drop < 3 s ago) the player lets the ring run dry and tinyalsa recovers by itself:
 * counted apart (pcm_xruns_tc), so pcm_xruns means dropouts in the middle of a track. */
static void pcm_xrun(void)
{
    uint32_t now = np_now(), tc = st->pcm_drop_ms && now - st->pcm_drop_ms < 3000;
    for (int i = 0; i < HM_NP_SLOTS && !tc; i++)
        if (st->np_open[i].gen && st->np_open[i].open_ms && now - st->np_open[i].open_ms < 3000) tc = 1;
    if (tc) st->pcm_xruns_tc++;
    else { st->pcm_xruns++; st->pcm_xrun_ms = now; }
}
static void pcm_wrote(long n)
{
    if (n <= 0) return;
    st->pcm_frames += (uint32_t)n;
    st->pcm_last_ms = np_now();
    st->pcm_paused = 0;
}

/* dac app (15-12): pico de lo escrito al PCM para los VU de la app DAC. Solo si el shell lo
 * pidio hace < 3 s (vu_req_ms); lee 1 de cada 4 tramas de lo ya escrito (unos 0,1 ms por
 * escritura de 4096 tramas). Formatos: S16_LE, S24_LE (en 32 bits), S24_3LE, S32_LE; DSD_* y
 * DoP se marcan (vu_dsd) y no dan nivel. */
static void pcm_peak(const void *buf, long n)
{
    uint32_t now = np_now();
    if (!buf || n <= 0 || now - st->vu_req_ms > 3000) return;
    int ch = (int)st->pcm_channels, fmt = (int)st->pcm_fmt - 1;
    if (ch < 1 || ch > 8) ch = 2;
    if (fmt >= SNDRV_PCM_FORMAT_DSD_U8 && fmt <= SNDRV_PCM_FORMAT_DSD_U32_BE) { st->vu_l = st->vu_r = 0; st->vu_dsd = 1; st->vu_ms = now; return; }
    int step = n > 256 ? 4 : 1, dop = 0, cnt = 0; uint32_t pl = 0, pr = 0;
    for (long i = 0; i < n; i += step) {
        int32_t s[2];
        for (int c = 0; c < 2; c++) {
            long k = i * ch + (c < ch ? c : 0);
            int32_t v;
            if (fmt == SNDRV_PCM_FORMAT_S16_LE) v = ((const int16_t *)buf)[k];
            else if (fmt == SNDRV_PCM_FORMAT_S24_LE) { int32_t q = ((const int32_t *)buf)[k]; int mk = (q >> 16) & 0xFF; dop += mk == 0x05 || mk == 0xFA; v = (int32_t)((uint32_t)q << 8) >> 16; }
            else if (fmt == SNDRV_PCM_FORMAT_S24_3LE) { const uint8_t *b = (const uint8_t *)buf + k * 3; int mk = b[2]; dop += mk == 0x05 || mk == 0xFA; v = (int16_t)(b[1] | b[2] << 8); }
            else if (fmt == SNDRV_PCM_FORMAT_S32_LE) { int32_t q = ((const int32_t *)buf)[k]; int mk = (uint32_t)q >> 24; dop += mk == 0x05 || mk == 0xFA; v = q >> 16; }
            else return;                                   /* formato desconocido: sin nivel */
            s[c] = v < 0 ? -v : v;
            cnt++;
        }
        if ((uint32_t)s[0] > pl) pl = (uint32_t)s[0];
        if ((uint32_t)s[1] > pr) pr = (uint32_t)s[1];
    }
    int is_dop = cnt > 16 && dop * 10 > cnt * 9;
    st->vu_l = is_dop ? 0 : pl > 32767 ? 32767 : pl; st->vu_r = is_dop ? 0 : pr > 32767 ? 32767 : pr;
    st->vu_dsd = is_dop ? 2 : 0; st->vu_ms = now;
}

/* which way the player writes its PCM (once per way, to disp.log): in USB DAC mode the level was
 * missing (15-12), so every way is measured and named */
static void pcm_note_path(int k, const char *name)
{
    static int seen[8]; if (k < 0 || k >= 8 || seen[k]) return; seen[k] = 1;
    int f = r_open("/usr/data/hibymod/disp.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (f >= 0) { char l[96]; int n = snprintf(l, sizeof l, "pcm: el reproductor escribe por %s (formato %u, %u canales)\n", name, st->pcm_fmt, st->pcm_channels); if (write(f, l, n) < 0) {} r_close(f); }
}
/* non-interleaved writes (one buffer per channel): same formats as pcm_peak */
static void pcm_peak_n(void **bufs, long n)
{
    uint32_t now = np_now();
    if (!bufs || n <= 0 || now - st->vu_req_ms > 3000) return;
    int ch = (int)st->pcm_channels, fmt = (int)st->pcm_fmt - 1;
    if (ch < 1 || ch > 8) ch = 2;
    if (fmt >= SNDRV_PCM_FORMAT_DSD_U8 && fmt <= SNDRV_PCM_FORMAT_DSD_U32_BE) { st->vu_l = st->vu_r = 0; st->vu_dsd = 1; st->vu_ms = now; return; }
    uint32_t pk[2] = { 0, 0 }; int step = n > 256 ? 4 : 1;
    for (int c = 0; c < 2; c++) {
        const void *buf = bufs[c < ch ? c : 0]; if (!buf) continue;
        for (long i = 0; i < n; i += step) {
            int32_t v;
            if (fmt == SNDRV_PCM_FORMAT_S16_LE) v = ((const int16_t *)buf)[i];
            else if (fmt == SNDRV_PCM_FORMAT_S24_LE) v = (int32_t)((uint32_t)((const int32_t *)buf)[i] << 8) >> 16;
            else if (fmt == SNDRV_PCM_FORMAT_S24_3LE) { const uint8_t *b = (const uint8_t *)buf + i * 3; v = (int16_t)(b[1] | b[2] << 8); }
            else if (fmt == SNDRV_PCM_FORMAT_S32_LE) v = ((const int32_t *)buf)[i] >> 16;
            else return;
            uint32_t a = (uint32_t)(v < 0 ? -v : v); if (a > pk[c]) pk[c] = a;
        }
    }
    st->vu_l = pk[0] > 32767 ? 32767 : pk[0]; st->vu_r = pk[1] > 32767 ? 32767 : pk[1];
    st->vu_dsd = 0; st->vu_ms = now;
}

/* ioctl de tinyalsa sobre el PCM (despues de la llamada real) */
static void pcm_ioctl(unsigned long req, void *arg, int r)
{
    if (r < 0 || in_alsa) return;
    if (req == SNDRV_PCM_IOCTL_WRITEI_FRAMES && arg) { pcm_note_path(0, "ioctl WRITEI"); pcm_wrote(((struct snd_xferi *)arg)->result); pcm_peak(((struct snd_xferi *)arg)->buf, ((struct snd_xferi *)arg)->result); }
    else if (req == SNDRV_PCM_IOCTL_WRITEN_FRAMES && arg) { pcm_note_path(1, "ioctl WRITEN"); pcm_wrote(((struct snd_xfern *)arg)->result); pcm_peak_n(((struct snd_xfern *)arg)->bufs, ((struct snd_xfern *)arg)->result); }
    else if (req == SNDRV_PCM_IOCTL_HW_PARAMS && arg) {
        struct snd_pcm_hw_params *p = arg;
        st->pcm_rate = p->intervals[SNDRV_PCM_HW_PARAM_RATE - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL].min;
        st->pcm_bits = p->intervals[SNDRV_PCM_HW_PARAM_SAMPLE_BITS - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL].min;
        st->pcm_channels = p->intervals[SNDRV_PCM_HW_PARAM_CHANNELS - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL].min;
        const struct snd_mask *m = &p->masks[SNDRV_PCM_HW_PARAM_FORMAT - SNDRV_PCM_HW_PARAM_FIRST_MASK];
        st->pcm_fmt = 0;
        for (int i = 0; i < 64; i++) if (m->bits[i >> 5] >> (i & 31) & 1) { st->pcm_fmt = (uint32_t)i + 1; break; }   /* dac app (15-12) */
    }
    else if (req == SNDRV_PCM_IOCTL_DROP) { st->pcm_drops++; st->pcm_drop_ms = np_now(); }
    else if (req == SNDRV_PCM_IOCTL_PREPARE) st->pcm_prepares++;
    else if (req == SNDRV_PCM_IOCTL_PAUSE) st->pcm_paused = (uintptr_t)arg ? 1 : 0;
}

static int track(const char *path, int fd)
{
    if (active && fd >= 0 && path && !strcmp(path, "/dev/fb0")) fb_fd = fd;
    if (fd >= 0) note_view(path);
    if (active && fd >= 0 && path) {
        if (!strncmp(path, "/dev/snd/pcmC", 13) && path[strlen(path) - 1] == 'p') { pcm_fd = fd; st->pcm_open = 1; }
        else if (is_audio(path)) note_audio_open(path, fd);
    }
    return fd;
}

int open(const char *path, int flags, ...)
{
    resolve();
    mode_t m = 0;
    if (flags & O_CREAT) { va_list a; va_start(a, flags); m = va_arg(a, int); va_end(a); }
    if (is_virt(path)) return eventfd(0, (flags & O_NONBLOCK) ? EFD_NONBLOCK : 0);
    return track(path, r_open(redirect(path), flags, m));
}

int open64(const char *path, int flags, ...)
{
    resolve();
    mode_t m = 0;
    if (flags & O_CREAT) { va_list a; va_start(a, flags); m = va_arg(a, int); va_end(a); }
    if (is_virt(path)) return eventfd(0, (flags & O_NONBLOCK) ? EFD_NONBLOCK : 0);
    return track(path, r_open64(redirect(path), flags, m));
}

/* openat con ruta relativa a un directorio (recorrido de /dev/input): ruta completa */
static const char *full_at(int dfd, const char *path, char *buf, size_t n)
{
    if (!active || !path || path[0] == '/' || dfd == AT_FDCWD) return path;
    char l[32]; snprintf(l, sizeof l, "/proc/self/fd/%d", dfd);
    ssize_t k = readlink(l, buf, n - 1);
    if (k <= 0 || (size_t)k + strlen(path) + 2 > n) return path;
    buf[k] = 0;
    if (strcmp(buf, "/dev/input")) return path;
    strcat(buf, "/"); strcat(buf, path);
    return buf;
}

int openat64(int dfd, const char *path, int flags, ...)
{
    resolve();
    mode_t m = 0;
    if (flags & O_CREAT) { va_list a; va_start(a, flags); m = va_arg(a, int); va_end(a); }
    char b[96]; const char *full = full_at(dfd, path, b, sizeof b);
    if (is_virt(full)) return eventfd(0, (flags & O_NONBLOCK) ? EFD_NONBLOCK : 0);
    const char *r = redirect(full);
    return track(full, r_openat64(dfd, r == full ? path : r, flags, m));
}

int openat(int dfd, const char *path, int flags, ...)
{
    resolve();
    mode_t m = 0;
    if (flags & O_CREAT) { va_list a; va_start(a, flags); m = va_arg(a, int); va_end(a); }
    char b[96]; const char *full = full_at(dfd, path, b, sizeof b);
    if (is_virt(full)) return eventfd(0, (flags & O_NONBLOCK) ? EFD_NONBLOCK : 0);
    const char *r = redirect(full);
    return track(full, r_openat(dfd, r == full ? path : r, flags, m));
}

FILE *fopen(const char *path, const char *mode)
{
    resolve();
    FILE *f = r_fopen(path, mode);
    if (f) { note_view(path); if (active && path && is_audio(path)) note_audio_open(path, fileno(f)); }
    return f;
}

int fclose(FILE *f)
{
    static int (*r)(FILE *);
    if (!r) r = dlsym(RTLD_NEXT, "fclose");
    if (active && f && st) { int fd = fileno(f); if (fd >= 0 && np_slot(fd) >= 0) note_close(fd); }
    return r(f);
}

FILE *fopen64(const char *path, const char *mode)
{
    resolve();
    FILE *f = r_fopen64(path, mode);
    if (f) { note_view(path); if (active && path && is_audio(path)) note_audio_open(path, fileno(f)); }
    return f;
}

int ioctl(int fd, unsigned long req, ...)
{
    resolve();
    va_list a; va_start(a, req); void *arg = va_arg(a, void *); va_end(a);
    if (active && comp_req && fd == fb_fd && arg && (req == FBIOGET_FSCREENINFO || req == FBIOGET_VSCREENINFO)) {
        comp_decide(fd);
        int r = r_ioctl(fd, req, arg);
        if (!r && comp) {                    /* para el reproductor el fb tiene un solo bufer: el 0 */
            if (req == FBIOGET_FSCREENINFO) { struct fb_fix_screeninfo *x = arg; x->smem_len = x->line_length * PH; }
            else { struct fb_var_screeninfo *v = arg; v->yres_virtual = v->yres; v->yoffset = 0; }
        }
        return r;
    }
    if (active && comp && fd == fb_fd && req == FBIOBLANK) {
        /* Waking the panel (POWER) on a ByOS screen: the player unblanks, but its pans are not
         * presented while the shell holds the panel, and the DPU only starts scanning again at a
         * pan: the panel stayed dark until the next touch made the shell present (R1 VM; the App
         * Store on the R3 II VM in the 1.2.4 run). Present the current composition at once. */
        int on = (int)(intptr_t)arg == FB_BLANK_UNBLANK;
        if (!on) {
            /* v11: the panel goes off. Said before it does, and with the lock screen in use the veil
             * falls in this same call: from here to the shell's first lock screen frame the panel can
             * only get black (hm_shared.h). The player lights the panel >= 100 ms after its unblank. */
            pthread_mutex_lock(&mu);
            if (!st->blank_on) { st->blank_on = 1; st->blank_seq++; if (st->lk_arm && st->input_mode == 2) st->lk_veil = 1; }
            pthread_mutex_unlock(&mu);
        }
        int r = r_ioctl(fd, req, arg);
        if (on) {
            pthread_mutex_lock(&mu);
            st->blank_on = 0;
            struct fb_var_screeninfo v;
            if (!r && st->held && !st->capture && !st->lk_veil) {      /* a program has it: its picture again (ours is the black that its window grew to) */
                if (!r_ioctl(fb_fd, FBIOGET_VSCREENINFO, &v)) r_ioctl(fb_fd, FBIOPAN_DISPLAY, &v);
            } else if (!r) { comp_mark(0, PH); comp_present(); }
            pthread_mutex_unlock(&mu);
        }
        return r;
    }
    if (active && comp && fd == fb_fd && req == FBIOPAN_DISPLAY && arg) return comp_player_pan(arg);
#ifdef HM_MODEL_R1
    if (active && fd == fb_fd && req == FBIOPAN_DISPLAY && arg) { st->frames++; return r_ioctl(fd, req, arg); }   /* no compositor: as stock */
#endif
    if (active && fd == fb_fd && req == FBIOPAN_DISPLAY && arg) {
        pthread_mutex_lock(&mu);
        last_var = *(struct fb_var_screeninfo *)arg; have_var = 1;
        st->yoffset = last_var.yoffset;
        if (st->held) {
            const int hide = hold_wait();
            last_var = *(struct fb_var_screeninfo *)arg;
            st->yoffset = last_var.yoffset;
            if (hide) { st->frames++; pthread_mutex_unlock(&mu); return 0; }
        }
        static uint32_t shown_y = 0xffffffffu;
        if (last_var.yoffset == shown_y) { st->same_pans++; scan_mark(7); }
        scan_mark(st->capture ? 1 : 2);
        unsigned char *restore = 0;              /* bufer que deja de verse: vuelve el fotograma de HiBy */
        if (st->capture && frames) {
            unsigned char *b = buf_at(last_var.yoffset);
            /* el bloque del "%" tal cual lo dibujo HiBy (se le devuelve en "restore"), luego la barra
             * retocada EN SU BUFER y despues la copia a frames[1]: retocar la copia dejaba un hueco
             * en el que el shell (pildora, barra de las apps) leia la barra sin el "%" ni el rayo y la
             * mostraba un fotograma (medido con el probador) */
            for (int y = TOPBAR_Y0; y < TOPBAR_Y1; y++) memcpy(sb_raw[y - TOPBAR_Y0], (const uint16_t *)(b + y * fline) + TOPBAR_PCT_X, TOPBAR_PCT_W * 2);
            sb_fix(b);
            sb_bolt(b);
            /* fotograma del reproductor (ya retocado) -> frames[1], y el del shell otra vez en b. Fila a
             * fila: si el reproductor dibujo en el bufer que se esta viendo (same_pans), su imagen (el
             * espejo del inicio) se veia hasta acabar la primera copia entera; asi cada fila vuelve a
             * ser la del shell justo despues de guardarla (soak 12-11: franja del dock al subir el volumen) */
            wait_even(&st->fr0_seq);
            fr1_begin();
            for (uint32_t off = 0; off < fsize; off += fline) {
                memcpy(frames + fsize + off, b + off, fline);
                memcpy(b + off, frames + off, fline);
            }
            fr1_end();
            corners_apply(b);
            st->cap_frames++;
            if (shown_y != 0xffffffffu && shown_y != last_var.yoffset && shown_y * fline + fsize <= 2 * fsize) restore = buf_at(shown_y);
        } else {
            if (map_fb()) sb_fix(buf_at(last_var.yoffset));
            if (map_fb()) sb_bolt(buf_at(last_var.yoffset));
            if (st->home_sub_on && map_fb()) home_substitute(buf_at(last_var.yoffset));
            if (st->ov_on && map_fb()) ov_apply(buf_at(last_var.yoffset));
            else st->ov_saved = 0;
            if (map_fb()) corners_apply(buf_at(last_var.yoffset));
        }
        st->frames++;
        vol_publish();
        int r = r_ioctl(fd, req, arg);
        shown_y = last_var.yoffset; scan_shown_y = shown_y;
        /* Capturando, HiBy recibe de vuelta sus buferes con la imagen del shell dentro y luego solo
         * repinta lo que cambio ENCIMA de eso: la barra de estado salia mezclada (el Wi-Fi roto, el
         * "%" empujado dos veces bajo la pila). Tras el pan (ese bufer ya no se ve) se le devuelve
         * su ultimo fotograma, con el "%" donde el lo dibujo. ~1 ms, sin memoria extra. */
        if (restore) {
            memcpy(restore, frames + fsize, fsize);
            for (int y = TOPBAR_Y0; y < TOPBAR_Y1; y++) memcpy((uint16_t *)(restore + y * fline) + TOPBAR_PCT_X, sb_raw[y - TOPBAR_Y0], TOPBAR_PCT_W * 2);
        }
        pthread_mutex_unlock(&mu);
        return r;
    }
    if (active && fd >= 0 && fd == pcm_fd) {
        int w = !in_alsa && (req == SNDRV_PCM_IOCTL_WRITEI_FRAMES || req == SNDRV_PCM_IOCTL_WRITEN_FRAMES);
        if (w) rt_enter();
        int r = r_ioctl(fd, req, arg), e = errno;
        if (w) rt_leave();
        if (w && r < 0 && e == EPIPE) pcm_xrun();                   /* v9: underrun */
        pcm_ioctl(req, arg, r);
        errno = e;
        return r;
    }
    return r_ioctl(fd, req, arg);
}

int close(int fd)
{
    resolve();
    if (active && fd >= 0) note_close(fd);
    return r_close(fd);
}

off_t lseek(int fd, off_t off, int wh)
{
    resolve();
    off_t r = r_lseek(fd, off, wh);
    if (active && r >= 0) note_seek(fd, (long long)r);
    return r;
}

off64_t lseek64(int fd, off64_t off, int wh)
{
    resolve();
    off64_t r = r_lseek64(fd, off, wh);
    if (active && r >= 0) note_seek(fd, (long long)r);
    return r;
}

/* El fichero de estado dice vsize= con el tamano virtual de esta sesion (max(512 MiB, tope +
 * 16 MiB): con topes > 512 MB el reproductor no debe creer terminada la pista antes); si no
 * esta o no se lee, 512 MiB como siempre. Para los ficheros de /ByOS/cache/radio/ se responde
 * ese tamano en la lectura tras un SEEK_END; el ayudante escribe el flujo de verdad hasta el
 * tope de la sesion, donde lo corta en un final de trama (EOF normal) y el reproductor
 * sigue creciendo hasta ahi sin toparse con un final virtual a mitad de trama. Las
 * lecturas y los demas ftello64 siguen siendo reales. */
#define HM_RADIO_VSIZE (512LL << 20)
#define HM_RADIO_STATE "/tmp/hibyradio/state"
static long long hm_radio_vsize(void)
{
    int f = r_open ? r_open(HM_RADIO_STATE, O_RDONLY | O_CLOEXEC) : -1;
    if (f < 0) return HM_RADIO_VSIZE;
    char b[512]; ssize_t n = read(f, b, sizeof b - 1); r_close(f);
    if (n <= 0) return HM_RADIO_VSIZE;
    b[n] = 0; long long v = 0;
    for (char *l = b; l && *l; ) {
        char *e = strchr(l, '\n'); if (e) *e = 0;
        if (!strncmp(l, "vsize=", 6)) { v = atoll(l + 6); break; }
        l = e ? e + 1 : 0;
    }
    if (v < HM_RADIO_VSIZE) v = HM_RADIO_VSIZE;
    if (v > (4100LL << 20)) v = 4100LL << 20;
    comp_log("radio: tamano virtual al reproductor %lld", v);
    return v;
}
static int hm_radio_file_name(const char *p)
{
    if (!p) return 0;
    int pod = strstr(p, "/Podcasts/.stream/") != 0;
    if (!pod && !strstr(p, "/cache/radio/")) return 0;
    const char *b = strrchr(p, '/'); if (!b) return 0;
    const char *d = strrchr(b, '.'); if (!d) return 0;
    if (strcasecmp(d, ".aac") && strcasecmp(d, ".mp3")) return 0;
    if (pod) {
        /* solo mientras crece: con <key>.ok el fichero esta completo y su tamano real vale */
        const char *k = strchr(b + 1, '.'); if (!k) return 0;
        char ok[600];
        int n = snprintf(ok, sizeof ok, "%.*s%.*s.ok", (int)(b - p + 1), p, (int)(k - b - 1), b + 1);
        struct stat st;
        if (n > 0 && n < (int)sizeof ok && stat(ok, &st) == 0) return 0;
    }
    return 1;
}
static int hm_radio_file(FILE *f)
{
    char l[40], b[512]; int fd = f ? fileno(f) : -1;
    if (fd < 0 || !r_open) return 0;
    snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
    ssize_t k = readlink(l, b, sizeof b - 1);
    if (k <= 0) return 0;
    b[k] = 0;
    return hm_radio_file_name(b);
}
static struct { FILE *f; int endq; } hm_rsz[6];
static int hm_rsz_slot(FILE *f, int add)
{
    for (int i = 0; i < 6; i++) if (hm_rsz[i].f == f) return i;
    if (!add) return -1;
    for (int i = 0; i < 6; i++) if (!hm_rsz[i].f) { hm_rsz[i].f = f; hm_rsz[i].endq = 0; return i; }
    memmove(&hm_rsz[1], &hm_rsz[0], 5 * sizeof hm_rsz[0]);
    hm_rsz[0].f = f; hm_rsz[0].endq = 0;
    return 0;
}
int fseeko64(FILE *f, off64_t off, int wh)
{
    static int (*real)(FILE *, off64_t, int);
    if (!real) real = dlsym(RTLD_NEXT, "fseeko64");
    int r = real ? real(f, off, wh) : -1;
    if (r == 0 && off == 0 && wh == SEEK_END && hm_radio_file(f)) {
        int s = hm_rsz_slot(f, 1);
        if (s >= 0) hm_rsz[s].endq = 1;
    }
    return r;
}
off64_t ftello64(FILE *f)
{
    static off64_t (*real)(FILE *);
    if (!real) real = dlsym(RTLD_NEXT, "ftello64");
    off64_t r = real ? real(f) : -1;
    if (r >= 0) {
        int s = hm_rsz_slot(f, 0);
        if (s >= 0 && hm_rsz[s].endq) {
            hm_rsz[s].endq = 0;
            long long vs = hm_radio_vsize();
            if (r < vs) r = vs;
        }
    }
    return r;
}

/* v9: libasound writes = Bluetooth or USB DAC output (no parking then); -EPIPE = underrun */
static void pcm_alsa_note(long k)
{
    if (k > 0) alsa_ms = np_now();
    else if (k == -EPIPE) pcm_xrun();
}

/* libasound (Bluetooth por bluealsa, DAC USB). El reproductor la enlaza, asi que estas
 * definiciones tapan las suyas; se llama a la real con dlsym(RTLD_NEXT). */
long snd_pcm_writei(void *pcm, const void *buf, unsigned long n)
{
    static long (*r)(void *, const void *, unsigned long);
    if (!r) r = dlsym(RTLD_NEXT, "snd_pcm_writei");
    if (!r) return -38;
    int sv = in_alsa; in_alsa = 1;
    if (active && !sv) rt_enter();
    long k = r(pcm, buf, n);
    if (active && !sv) rt_leave();
    in_alsa = sv;
    if (active && !sv) { pcm_note_path(2, "snd_pcm_writei"); pcm_wrote(k); pcm_peak(buf, k); pcm_alsa_note(k); }
    return k;
}

/* the other libasound write calls, same treatment (USB DAC mode: which one the player uses is
 * logged once by pcm_note_path) */
long snd_pcm_mmap_writei(void *pcm, const void *buf, unsigned long n)
{
    static long (*r)(void *, const void *, unsigned long);
    if (!r) r = dlsym(RTLD_NEXT, "snd_pcm_mmap_writei");
    if (!r) return -38;
    int sv = in_alsa; in_alsa = 1;
    long k = r(pcm, buf, n);
    in_alsa = sv;
    if (active && !sv) { pcm_note_path(3, "snd_pcm_mmap_writei"); pcm_wrote(k); pcm_peak(buf, k); pcm_alsa_note(k); }
    return k;
}
long snd_pcm_writen(void *pcm, void **bufs, unsigned long n)
{
    static long (*r)(void *, void **, unsigned long);
    if (!r) r = dlsym(RTLD_NEXT, "snd_pcm_writen");
    if (!r) return -38;
    int sv = in_alsa; in_alsa = 1;
    long k = r(pcm, bufs, n);
    in_alsa = sv;
    if (active && !sv) { pcm_note_path(4, "snd_pcm_writen"); pcm_wrote(k); pcm_peak_n(bufs, k); pcm_alsa_note(k); }
    return k;
}
long snd_pcm_mmap_commit(void *pcm, unsigned long off, unsigned long n)
{
    static long (*r)(void *, unsigned long, unsigned long);
    if (!r) r = dlsym(RTLD_NEXT, "snd_pcm_mmap_commit");
    if (!r) return -38;
    long k = r(pcm, off, n);
    if (active && !in_alsa) pcm_note_path(5, "snd_pcm_mmap_commit (sin nivel)");
    return k;
}

int snd_pcm_hw_params(void *pcm, void *params)
{
    static int (*r)(void *, void *);
    static int (*get_rate)(const void *, unsigned *, int *);
    static int (*get_ch)(const void *, unsigned *);
    static int (*get_fmt)(const void *, int *);
    if (!r) {
        get_fmt = dlsym(RTLD_NEXT, "snd_pcm_hw_params_get_format");
        get_rate = dlsym(RTLD_NEXT, "snd_pcm_hw_params_get_rate");
        get_ch = dlsym(RTLD_NEXT, "snd_pcm_hw_params_get_channels");
        r = dlsym(RTLD_NEXT, "snd_pcm_hw_params");
    }
    if (!r) return -38;
    int sv = in_alsa; in_alsa = 1;
    int k = r(pcm, params);
    in_alsa = sv;
    if (active && !sv && k >= 0) {
        unsigned v = 0; int d = 0;
        if (get_rate && get_rate(params, &v, &d) >= 0) st->pcm_rate = v;
        if (get_ch && get_ch(params, &v) >= 0) st->pcm_channels = v;
        { int fm = -1; st->pcm_fmt = get_fmt && get_fmt(params, &fm) >= 0 && fm >= 0 ? (uint32_t)fm + 1 : 0; }   /* dac app (15-12) */
        st->pcm_bits = 0;
        st->pcm_open = 1;
    }
    return k;
}

int snd_pcm_drop(void *pcm)
{
    static int (*r)(void *);
    if (!r) r = dlsym(RTLD_NEXT, "snd_pcm_drop");
    if (!r) return -38;
    int sv = in_alsa; in_alsa = 1;
    int k = r(pcm);
    in_alsa = sv;
    if (active && !sv) { st->pcm_drops++; st->pcm_drop_ms = np_now(); }
    return k;
}

/* ---------------------------------------------------------------- v6: reproducir una lista
 * Orden 'L' por la FIFO (ver docs/research_play_list.md). INERTE si nadie la manda.
 * El shell deja la peticion en PL_REQ (texto UTF-8) y manda 'L'; un hilo propio (nunca el de
 * control, que sirve las animaciones) hace lo mismo que la interfaz de fabrica al tocar una
 * cancion de una lista (manejador 0x4b4420) y que el servidor HiBy Link (playUuid, 0x4577a0),
 * que tambien lo llama desde su propio hilo:
 *     set_param(0x17,0,0); set_param(0x15, L"ruta de lista"); set_param(8, n);
 *     get_param(0xb,&cur); set_param(0x10,cur); play_index(i, -1, 0x10002)
 * La "ruta de lista" es la clave de MANAGER_TABLE; su contenido sale de list_tb_<id>. Con
 * "f=" el hilo crea esa tabla (list_tb_7701/7702, ruta L"hibymod\q1"/"q2", alternando para
 * no tocar la que suena) usando la conexion SQLite del propio reproductor y su cerrojo.
 * Todas las direcciones se comprueban (firma de 16 bytes y punteros del contexto) antes de
 * llamar a nada: con otro firmware la orden responde rc=-ENOEXEC y no hace nada.
 * Peticion:  HMPL1 / id=N / index=I / [title=..] [mode=0..3] [pos=MS] [unscanned=1] [again=1] [check=1] [drop=1]
 *            [list=RUTA_DE_LISTA]  o  f=RUTA (una por linea, en orden; opcional "cue|ruta")
 * Respuesta: PL_RES  "id=N rc=R rows=M index=I slot=S ms=T msg" */
#define PL_REQ "/tmp/hibymod_playreq"
#define PL_RES "/tmp/hibymod_playres"
#define PL_MAX_ENTRIES 5000
#define PL_TB0 7701                       /* list_tb_7701 / list_tb_7702 */

typedef uint16_t hw16;                    /* las cadenas anchas del reproductor son UTF-16LE */
/* Addresses of ONE exact player build per model. R3 II (2025) v1.3: hiby_player
 * d1dea413a91ca3c6759c9029744bc52c. HiBy R1 V2.0 (-DHM_MODEL_R1): hiby_player
 * 22f459d543e0d340cc3ce49775d9245d (r1.upt md5 c9577de224859fc76272ca340ed6eb82), the same engine
 * linked at other addresses. Every R1 function below was matched to its R1 v1.6 twin (the table
 * before this one, in the history; v1.6 itself was matched to the R3 II) by its body masked for
 * relocation (same instructions, same struct offsets), the PEQ functions v1.6 lacks to their R3 II
 * twins; the bodies that changed were compared side by side; the data addresses are read from the
 * matched code and the jump-table cases compared one by one (os/stockui/r1port/tablecheck.py).
 * V2.0 changes that matter here: 0x9d settings (0x8f.. 0x9c appended at 0xad0..0xb04 of a 0xb08-byte
 * struct; every older id keeps its offset, so user.ini is read as before), the database context's
 * lock pair moved from +0x564/+0x568 to +0x59c/+0x5a0, seek(ms) is now the R3 II body. Every guard
 * stays: on any other build the checks fail and the command answers -ENOEXEC. */
#ifdef HM_MODEL_R1
#define HP_P            0x8ee3b8u         /* estado del reproductor; +0x48/+0x4c cerrojo */
#define HP_DBCTX        0x917c64u         /* puntero al contexto de la base: +0 sqlite3*, +0x59c/+0x5a0 cerrojo */
#define HP_DBLOCK       0x6f93a0u         /* = pl_sig[4] (guardado en el contexto, +0x59c) */
#define HP_DBUNLOCK     0x6f93c0u         /* = pl_sig[5] (+0x5a0) */
#define HP_DBLOCK_OFF   0x59c             /* V2.0: the context grew (v1.6 and R3 II: 0x564/0x568) */
#define HP_DBUNLOCK_OFF 0x5a0
static const struct { uint32_t addr, w[4]; } pl_sig[] = {
    { 0x4267a0, { 0x27bdffd0, 0xafb0001c, 0x3c10008f, 0x2610e3b8 } },   /* 0 set_param           R3 0x4366a0 */
    { 0x4269e0, { 0x27bdf540, 0xafb10aac, 0x3c11008f, 0x2631e3b8 } },   /* 1 get_param           R3 0x4368e0 */
    { 0x42eda0, { 0x27bdf348, 0xafb20cb0, 0xafb10cac, 0xafb00ca8 } },   /* 2 play_index          R3 0x43e8a0 */
    { 0x417800, { 0x27bdfdd0, 0xafb10224, 0x3c11008f, 0xafb20228 } },   /* 3 setting_set         R3 0x42baa0 */
    { 0x6f93a0, { 0x3c020091, 0x8c427c64, 0x2405ffff, 0x0811b2c0 } },   /* 4 db_lock             R3 0x70eee0 */
    { 0x6f93c0, { 0x3c020091, 0x8c427c64, 0x0811b2c8, 0x8c440594 } },   /* 5 db_unlock           R3 0x70ef00 */
    { 0x636660, { 0x27bdffd0, 0x8fa20040, 0xafa70014, 0xafa00010 } },   /* 6 sqlite3_prepare_v2  R3 0x62e740 */
    { 0x6203a0, { 0x27bdfec0, 0xafbf013c, 0xafbe0138, 0xafb70134 } },   /* 7 sqlite3_step        R3 0x618480 */
    { 0x603840, { 0x10800028, 0x00000000, 0x27bdffd0, 0xafbf002c } },   /* 8 sqlite3_finalize    R3 0x5fbae0 */
    { 0x5e3300, { 0x3c08007d, 0x810800f4, 0x27bdffd8, 0x24030002 } },   /* 9 sqlite3_bind_text16 R3 0x5db5a0 */
    { 0x5e3460, { 0x08178cf0, 0x00063fc3, 0x00000000, 0x00000000 } },   /* 10 sqlite3_bind_int   R3 0x5db700 */
    { 0x5d15a0, { 0x27bdffd8, 0xafbf0024, 0xafb00020, 0x0c171ac0 } },   /* 11 sqlite3_column_int R3 0x5c9840 */
    { 0x416840, { 0x3c02008f, 0x8c42dba0, 0x27bdffe0, 0x10400157 } },   /* 12 setting_get        R3 0x42a500 */
};
#else
#define HP_P            0x969ac8u         /* estado del reproductor; +0x48/+0x4c cerrojo */
#define HP_DBCTX        0x991364u         /* puntero al contexto de la base: +0 sqlite3*, +0x564/+0x568 cerrojo */
#define HP_DBLOCK       0x70eee0          /* = pl_sig[4] (guardado en el contexto, +0x564) */
#define HP_DBUNLOCK     0x70ef00          /* = pl_sig[5] (+0x568) */
#define HP_DBLOCK_OFF   0x564
#define HP_DBUNLOCK_OFF 0x568
static const struct { uint32_t addr, w[4]; } pl_sig[] = {
    { 0x4366a0, { 0x27bdffd0, 0xafb0001c, 0x3c100097, 0x26109ac8 } },   /* 0 set_param(id, ptr, val) */
    { 0x4368e0, { 0x27bdf540, 0xafb10aac, 0x3c110097, 0x26319ac8 } },   /* 1 get_param(id, out, out2) */
    { 0x43e8a0, { 0x27bdf348, 0xafb20cb0, 0xafb10cac, 0xafb00ca8 } },   /* 2 play_index(i, pos, flags) */
    { 0x42baa0, { 0x27bdfdd0, 0xafb10224, 0x3c110097, 0xafb20228 } },   /* 3 setting_set(id, val) */
    { 0x70eee0, { 0x3c020099, 0x8c421364, 0x2405ffff, 0x0811ed18 } },   /* 4 db_lock() */
    { 0x70ef00, { 0x3c020099, 0x8c421364, 0x0811ed20, 0x8c44055c } },   /* 5 db_unlock() */
    { 0x62e740, { 0x27bdffd0, 0x8fa20040, 0xafa70014, 0xafa00010 } },   /* 6 sqlite3_prepare_v2 */
    { 0x618480, { 0x27bdfec0, 0xafbf013c, 0xafbe0138, 0xafb70134 } },   /* 7 sqlite3_step */
    { 0x5fbae0, { 0x10800028, 0x00000000, 0x27bdffd0, 0xafbf002c } },   /* 8 sqlite3_finalize */
    { 0x5db5a0, { 0x3c080083, 0x81083a94, 0x27bdffd8, 0x24030002 } },   /* 9 sqlite3_bind_text16 */
    { 0x5db700, { 0x08176d98, 0x00063fc3, 0x00000000, 0x00000000 } },   /* 10 sqlite3_bind_int */
    { 0x5c9840, { 0x27bdffd8, 0xafbf0024, 0xafb00020, 0x0c16fb68 } },   /* 11 sqlite3_column_int */
    { 0x42a500, { 0x3c020097, 0x8c429590, 0x27bdffe0, 0x1040013b } },   /* 12 setting_get(id) */
};
#endif
typedef int (*pl_setp_t)(int, const void *, int);
typedef int (*pl_getp_t)(int, void *, void *);
typedef int (*pl_play_t)(int, int, int);
typedef int (*pl_sset_t)(int, int);
typedef intptr_t (*pl_sget_t)(int);
typedef void (*pl_void_t)(void);
typedef int (*sq_prep_t)(void *, const char *, int, void **, const char **);
typedef int (*sq_stmt_t)(void *);
typedef int (*sq_btxt_t)(void *, int, const void *, int, void *);
typedef int (*sq_bint_t)(void *, int, int);
typedef int (*sq_cint_t)(void *, int);
#define PLF(i, t) ((t)(uintptr_t)pl_sig[i].addr)

static volatile int pl_busy;

/* [a, a+n) dentro de una proyeccion legible (y ejecutable si x) de este proceso: con otro
 * binario, leer una direccion fija sin comprobarlo podria tumbar el reproductor */
static int pl_mapped(uint32_t a, uint32_t n, int x)
{
    FILE *f = r_fopen("/proc/self/maps", "r");
    if (!f) return 0;
    char l[256]; int ok = 0;
    while (!ok && fgets(l, sizeof l, f)) {
        unsigned long lo, hi; char pr[8];
        if (sscanf(l, "%lx-%lx %7s", &lo, &hi, pr) == 3 && a >= lo && a + n <= hi && pr[0] == 'r' && (!x || pr[2] == 'x')) ok = 1;
    }
    fclose(f);
    return ok;
}

static int pl_check(void)
{
    for (size_t i = 0; i < sizeof pl_sig / sizeof pl_sig[0]; i++)
        if (!pl_mapped(pl_sig[i].addr, 16, 1) || memcmp((const void *)(uintptr_t)pl_sig[i].addr, pl_sig[i].w, 16)) return -ENOEXEC;
    if (!pl_mapped(HP_P, 0x100, 0) || !pl_mapped(HP_DBCTX, 4, 0)) return -ENOEXEC;
    const uint32_t *p = (const uint32_t *)(uintptr_t)HP_P;
    if (!p[0x48 / 4] || !p[0x4c / 4]) return -EAGAIN;              /* reproductor sin iniciar */
    const uint32_t *ctx = *(uint32_t *const *)(uintptr_t)HP_DBCTX;
    if (!ctx || !pl_mapped((uint32_t)(uintptr_t)ctx, HP_DBUNLOCK_OFF + 8, 0) || !ctx[0] || ctx[HP_DBLOCK_OFF / 4] != HP_DBLOCK || ctx[HP_DBUNLOCK_OFF / 4] != HP_DBUNLOCK) return -EAGAIN;
    return 0;
}

/* UTF-8 -> UTF-16 (con sustitutos), siempre terminada; devuelve unidades sin el 0 */
static int pl_w16(const char *s, hw16 *o, int max)
{
    int n = 0;
    const unsigned char *u = (const unsigned char *)s;
    while (*u && n < max - 2) {
        uint32_t c = *u++;
        if (c >= 0xf0 && (u[0] & 0xc0) == 0x80 && (u[1] & 0xc0) == 0x80 && (u[2] & 0xc0) == 0x80) {
            c = (c & 7) << 18 | (u[0] & 63) << 12 | (u[1] & 63) << 6 | (u[2] & 63); u += 3;
        } else if (c >= 0xe0 && (u[0] & 0xc0) == 0x80 && (u[1] & 0xc0) == 0x80) {
            c = (c & 15) << 12 | (u[0] & 63) << 6 | (u[1] & 63); u += 2;
        } else if (c >= 0xc0 && (u[0] & 0xc0) == 0x80) {
            c = (c & 31) << 6 | (u[0] & 63); u += 1;
        } else if (c >= 0x80) c = 0xfffd;
        if (c >= 0x10000) { c -= 0x10000; o[n++] = (hw16)(0xd800 | c >> 10); o[n++] = (hw16)(0xdc00 | (c & 1023)); }
        else o[n++] = (hw16)c;
    }
    o[n] = 0;
    return n;
}

/* ruta Linux -> ruta del reproductor ("a:\Artista\Album\x.flac"); las que ya son "x:\" pasan */
static void pl_hpath(const char *in, char *out, size_t n)
{
    static const struct { const char *pre, *drv; } m[] = {
        { "/usr/data/mnt/sd_0/", "a:\\" }, { "/data/mnt/sd_0/", "a:\\" }, { "/mnt/sd_0/", "a:\\" },
        { "/usr/data/mnt/sd_1/", "b:\\" }, { "/data/mnt/sd_1/", "b:\\" }, { "/mnt/sd_1/", "b:\\" },  /* b: = sd_1 [I] */
    };
    const char *rest = in, *drv = "";
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++)
        if (!strncmp(in, m[i].pre, strlen(m[i].pre))) { drv = m[i].drv; rest = in + strlen(m[i].pre); break; }
    size_t k = (size_t)snprintf(out, n, "%s", drv);
    for (; *rest && k + 1 < n; rest++) out[k++] = *rest == '/' ? '\\' : *rest;
    out[k < n ? k : n - 1] = 0;
}

struct pl_db { void *db; const char *err; int rc; };

/* prepara, enlaza y ejecuta hasta DONE; si one != NULL devuelve la primera columna entera */
static int pl_sql(struct pl_db *d, const char *sql, const hw16 *t1, int n1, const hw16 *t2, int n2, int i3, int *one)
{
    if (d->rc) return d->rc;
    void *s = 0;
    int r = PLF(6, sq_prep_t)(d->db, sql, -1, &s, 0);
    if (r || !s) { d->rc = r ? r : -1; d->err = sql; return d->rc; }
    /* los textos llevan el 0 final dentro, como los guarda el reproductor (bind de wcslen+1) */
    if (t1) PLF(9, sq_btxt_t)(s, 1, t1, (n1 + 1) * 2, (void *)-1);   /* SQLITE_TRANSIENT */
    if (t2) PLF(9, sq_btxt_t)(s, 2, t2, (n2 + 1) * 2, (void *)-1);
    if (i3 != INT32_MIN) PLF(10, sq_bint_t)(s, 3, i3);
    for (;;) {
        r = PLF(7, sq_stmt_t)(s);
        if (r == 100) { if (one) { *one = PLF(11, sq_cint_t)(s, 0); one = 0; } continue; }   /* SQLITE_ROW */
        break;
    }
    PLF(8, sq_stmt_t)(s);
    if (r != 101) { d->rc = r; d->err = sql; }                    /* SQLITE_DONE */
    return d->rc;
}

#define PL_COLS "id,path,name,album,artist,genre,year,dis_id,ck_id,has_child_file,begin_time,end_time,cue_id,character," \
                "size,sample_rate,bit_rate,bit,channel,format,quality,album_pic_path,lrc_path,track_gain,track_peak,ctime,mtime"
#define PL_CREATE "(id INT,path TEXT COLLATE NOCASE,name TEXT COLLATE NOCASE,album TEXT COLLATE NOCASE,artist TEXT COLLATE NOCASE," \
    "genre TEXT COLLATE NOCASE,year INT,dis_id INT,ck_id INT,has_child_file INT,begin_time INT,end_time INT,cue_id INT," \
    "character TEXT COLLATE NOCASE,size INT,sample_rate INT,bit_rate INT,bit INT,channel INT,format INT,quality TEXT COLLATE NOCASE," \
    "album_pic_path TEXT COLLATE NOCASE,lrc_path TEXT COLLATE NOCASE,track_gain REAL,track_peak REAL,ctime INT,mtime INT," \
    "PRIMARY KEY(id, path, cue_id))"      /* = "CREATE TABLE IF NOT EXISTS %s%d(...)" del binario */

struct pl_ent { char *path; int cue; };

/* crea list_tb_<tb> con las entradas (en orden) y su fila de MANAGER_TABLE; devuelve filas o <0 */
static int pl_build(int tb, const hw16 *lpath, int lpn, struct pl_ent *e, int n, int unscanned,
                    int want, int *idx, const char **err)
{
    struct pl_db d = { *(void **)*(uint32_t *const *)(uintptr_t)HP_DBCTX, 0, 0 };
    static hw16 w[1024];
    char q[1400];
    int rows = 0, found = 0;
    PLF(4, pl_void_t)();                                          /* cerrojo de la base del reproductor */
    pl_sql(&d, "BEGIN", 0, 0, 0, 0, INT32_MIN, 0);
    if (d.rc) { *err = "BEGIN (transaccion abierta?)"; PLF(5, pl_void_t)(); return -EBUSY; }
    pl_sql(&d, "CREATE TEMP TABLE IF NOT EXISTS hm_req(pos INTEGER PRIMARY KEY, path TEXT COLLATE NOCASE, cue INT)", 0, 0, 0, 0, INT32_MIN, 0);
    pl_sql(&d, "DELETE FROM hm_req", 0, 0, 0, 0, INT32_MIN, 0);
    for (int i = 0; i < n && !d.rc; i++) {
        char hp[1024]; pl_hpath(e[i].path, hp, sizeof hp);
        int k = pl_w16(hp, w, 1024);
        snprintf(q, sizeof q, "INSERT INTO hm_req(pos, path, cue) VALUES (%d, ?1, %d)", i, e[i].cue);
        pl_sql(&d, q, w, k, 0, 0, INT32_MIN, 0);
    }
    snprintf(q, sizeof q, "DROP TABLE IF EXISTS list_tb_%d", tb);           pl_sql(&d, q, 0, 0, 0, 0, INT32_MIN, 0);
    snprintf(q, sizeof q, "CREATE TABLE IF NOT EXISTS list_tb_%d" PL_CREATE, tb); pl_sql(&d, q, 0, 0, 0, 0, INT32_MIN, 0);
    /* una fila por cancion de la biblioteca, en el orden pedido (rowid = posicion en la lista).
     * Sin unscanned, lo que no este en MEDIA_TABLE se descarta; con unscanned=1 entra con lo minimo. */
    snprintf(q, sizeof q,
        "INSERT OR IGNORE INTO list_tb_%d(" PL_COLS ") SELECT "
        "COALESCE(m.id,-1-r.pos),r.path,COALESCE(m.name,r.path),COALESCE(m.album,''),COALESCE(m.artist,''),COALESCE(m.genre,''),"
        "COALESCE(m.year,0),COALESCE(m.dis_id,0),COALESCE(m.ck_id,0),COALESCE(m.has_child_file,0),COALESCE(m.begin_time,0),"
        "COALESCE(m.end_time,0),COALESCE(m.cue_id,-1),COALESCE(m.character,''),COALESCE(m.size,0),COALESCE(m.sample_rate,0),"
        "COALESCE(m.bit_rate,0),COALESCE(m.bit,0),COALESCE(m.channel,0),COALESCE(m.format,0),COALESCE(m.quality,''),"
        "COALESCE(m.album_pic_path,''),COALESCE(m.lrc_path,''),COALESCE(m.track_gain,0),COALESCE(m.track_peak,0),"
        "COALESCE(m.ctime,0),COALESCE(m.mtime,0) "
        "FROM hm_req r LEFT JOIN MEDIA_TABLE m ON m.path = r.path AND (r.cue < 0 OR m.cue_id = r.cue) "
        "WHERE m.path IS NOT NULL OR %d ORDER BY r.pos, m.cue_id", tb, unscanned ? 1 : 0);
    pl_sql(&d, q, 0, 0, 0, 0, INT32_MIN, 0);
    snprintf(q, sizeof q, "SELECT count(*) FROM list_tb_%d", tb);   pl_sql(&d, q, 0, 0, 0, 0, INT32_MIN, &rows);
    /* indice real de la entrada pedida (pudo haber descartes o duplicados) */
    *idx = 0;
    if (want >= 0 && want < n && !d.rc) {
        char hp[1024]; pl_hpath(e[want].path, hp, sizeof hp);
        int k = pl_w16(hp, w, 1024);
        snprintf(q, sizeof q, "SELECT count(*) FROM list_tb_%d WHERE path = ?1", tb);   pl_sql(&d, q, w, k, 0, 0, INT32_MIN, &found);
        snprintf(q, sizeof q, "SELECT count(*) FROM list_tb_%d WHERE rowid < (SELECT min(rowid) FROM list_tb_%d WHERE path = ?1)", tb, tb);
        pl_sql(&d, q, w, k, 0, 0, INT32_MIN, idx);
        if (!found) *idx = 0;
    }
    pl_sql(&d, "DELETE FROM MANAGER_TABLE WHERE id = ?3 OR path = ?1", lpath, lpn, 0, 0, tb, 0);
    snprintf(q, sizeof q, "INSERT INTO MANAGER_TABLE(id, path, count, music_count, dir_count, m3u_count) VALUES (?3, ?1, %d, %d, 0, 0)", rows, rows);
    pl_sql(&d, q, lpath, lpn, 0, 0, tb, 0);
    if (!d.rc && rows <= 0) { d.rc = -1; d.err = "lista vacia (ninguna ruta esta en MEDIA_TABLE)"; }
    if (d.rc) {
        int keep = d.rc; const char *ke = d.err;
        d.rc = 0; pl_sql(&d, "ROLLBACK", 0, 0, 0, 0, INT32_MIN, 0);
        PLF(5, pl_void_t)();
        *err = ke; return keep > 0 ? -1000 - keep : -EIO;
    }
    pl_sql(&d, "COMMIT", 0, 0, 0, 0, INT32_MIN, 0);
    PLF(5, pl_void_t)();
    if (d.rc) { *err = "COMMIT"; return -1000 - d.rc; }
    return rows;
}

/* What must be free in the internal storage before a queue of n songs is written: a row takes about 450 bytes with its index, and UBIFS
 * gets very slow, and hung the player once, with nearly nothing left. Until 1.2.9 it was 6 MB plus 2 KB a song: with ByOS and the
 * library of a few thousand songs there never are 6 MB free, and no song of the library played (the owner's R3 II, 27-12: 5.3 MB). */
#define PL_ROOM(n) ((512ull << 10) + (unsigned long long)(n) * 1024)

/* disp.log for the lines that repeat (one per request): it lives on the internal flash and nothing
 * trims it, so past DLOG_MAX it starts again */
#define DLOG_MAX (128 * 1024)
static int dlog_open(void)
{
    int f = r_open("/usr/data/hibymod/disp.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (f >= 0 && r_lseek && r_lseek(f, 0, SEEK_END) > DLOG_MAX && ftruncate(f, 0)) {}
    return f;
}

static void pl_result(int id, int rc, int rows, int idx, int slot, uint32_t ms, const char *msg)
{
    char l[400];
    int n = snprintf(l, sizeof l, "id=%d rc=%d rows=%d index=%d slot=%d ms=%u %s\n", id, rc, rows, idx, slot, ms, msg ? msg : "");
    int f = r_open(PL_RES ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (f >= 0) { if (write(f, l, n) < 0) {} r_close(f); rename(PL_RES ".tmp", PL_RES); }
    f = dlog_open();
    if (f >= 0) { if (write(f, "pl: ", 4) < 0 || write(f, l, n) < 0) {} r_close(f); }
}

/* "Play song i" means "pause, or go on" to the player when that song is the one it has already (play_index 0x43e8a0 -> 0x43dfc0
 * asks 0x437800, R1 0x427920: same path, same cue number), and with the player stopped it means "the next one". So "Play" on an
 * album whose first song was on paused it, and after a library scan the list began with its second song. `again`: with another cue
 * number in the place of the current one (parameter 0x11) the song is not that one any more and it starts, from pos or from its
 * beginning. -1000 is no song's number: below zero, as without a cue (the clock that looks for the end of a cue track, 0x434984,
 * lets it be), and not the one before any other (0x437c34 would go on without opening the file again). */
#ifdef HM_MODEL_R1
#define PL_CUE_SET 0x78c62cu, 0x4268ecu            /* the case of 0x11 in set_param's jump table, and in get_param's */
#define PL_CUE_GET 0x78c6b0u, 0x426c5cu
#else
#define PL_CUE_SET 0x7f1c78u, 0x4367e4u
#define PL_CUE_GET 0x7f1cf4u, 0x436b38u
#endif
static int pl_word(uint32_t a, uint32_t v) { return pl_mapped(a, 4, 0) && *(const uint32_t *)(uintptr_t)a == v; }
static int pl_start(int i, int pos, int again)
{
    static int can = -1; int cue = -1;
    if (can < 0) can = pl_word(PL_CUE_SET) && pl_word(PL_CUE_GET);
    if (again && can) { PLF(1, pl_getp_t)(0x11, &cue, 0); PLF(0, pl_setp_t)(0x11, (const void *)(intptr_t)-1000, 0); }
    int r = PLF(2, pl_play_t)(i, pos, 0x10002);
    if (r && again && can) PLF(0, pl_setp_t)(0x11, (const void *)(intptr_t)cue, 0);      /* nothing started: as it was */
    return r;
}
static void *pl_thread(void *arg)
{
    (void)arg;
    uint32_t t0 = np_now();
    int id = -1, idx = 0, mode = -1, pos = -1, unscanned = 0, rows = 0, slot = 0, rc = 0, n = 0, check = 0, drop = 0, again = 0;
    static char cmsg[160];
    char title[64] = "", list[1024] = "";
    const char *msg = "";
    char *buf = 0;
    struct pl_ent *e = 0;
    static hw16 lw[1024];
    /* right after a start the player has not opened its database yet: a song asked for then waits for it (the shell waits 5 s) */
    for (int k = 0; (rc = pl_check()) == -EAGAIN && k < 20; k++) usleep(200000);
    if (rc) { msg = rc == -ENOEXEC ? "firmware distinto: no se llama a nada" : "reproductor sin iniciar"; goto out; }
    int f = r_open(PL_REQ, O_RDONLY);
    if (f < 0) { rc = -ENOENT; msg = PL_REQ; goto out; }
    struct stat sb;
    if (fstat(f, &sb) || sb.st_size <= 0 || sb.st_size > (1 << 20) || !(buf = malloc(sb.st_size + 1))) { r_close(f); rc = -EINVAL; msg = "peticion vacia o enorme"; goto out; }
    ssize_t got = read(f, buf, sb.st_size); r_close(f);
    if (got != sb.st_size) { rc = -EIO; msg = "lectura"; goto out; }
    buf[got] = 0;
    if (strncmp(buf, "HMPL1\n", 6)) { rc = -EINVAL; msg = "falta HMPL1"; goto out; }
    if (!(e = calloc(PL_MAX_ENTRIES, sizeof *e))) { rc = -ENOMEM; goto out; }
    for (char *l = buf + 6, *nx; l && *l; l = nx) {
        nx = strchr(l, '\n'); if (nx) *nx++ = 0;
        size_t L = strlen(l); if (L && l[L - 1] == '\r') l[--L] = 0;
        if (!strncmp(l, "id=", 3)) id = atoi(l + 3);
        else if (!strncmp(l, "index=", 6)) idx = atoi(l + 6);
        else if (!strncmp(l, "mode=", 5)) mode = atoi(l + 5);
        else if (!strncmp(l, "pos=", 4)) pos = atoi(l + 4);
        else if (!strncmp(l, "unscanned=", 10)) unscanned = atoi(l + 10);
        else if (!strncmp(l, "title=", 6)) snprintf(title, sizeof title, "%s", l + 6);
        else if (!strncmp(l, "list=", 5)) snprintf(list, sizeof list, "%s", l + 5);
        else if (!strcmp(l, "check=1")) check = 1;
        else if (!strcmp(l, "drop=1")) drop = 1;
        else if (!strcmp(l, "again=1")) again = 1;
        else if (!strncmp(l, "f=", 2) && n < PL_MAX_ENTRIES) {
            char *p = l + 2, *bar = strchr(p, '|');
            e[n].cue = -1;
            if (bar && bar - p < 6 && (bar == p || (p[0] >= '0' && p[0] <= '9') || p[0] == '-')) { e[n].cue = atoi(p); p = bar + 1; }
            e[n++].path = p;
        }
    }
    int req_idx = idx;
    if (check) {                          /* solo comprobar: firmas ok + estado actual, sin tocar nada */
        static hw16 cur[0x104]; char cu[0x104];
        memset(cur, 0, sizeof cur);
        PLF(1, pl_getp_t)(0x15, cur, 0);
        int k = 0; for (; k < 0x103 && cur[k]; k++) cu[k] = cur[k] < 0x80 ? (char)cur[k] : '?';
        cu[k] = 0;
        int ci = -1, cnt = -1; PLF(1, pl_getp_t)(0x0b, &ci, 0); PLF(1, pl_getp_t)(0x08, &cnt, 0);
        snprintf(cmsg, sizeof cmsg, "firmas ok; modo=%d lista='%s' indice=%d total=%d", (int)PLF(12, pl_sget_t)(0x1a), cu, ci, cnt);
        idx = ci; rows = cnt; msg = cmsg; goto out;
    }
    if (drop) {                           /* quitar list_tb_7701/7702 y sus filas (no la que suena) */
        static hw16 cur[0x104];
        memset(cur, 0, sizeof cur);
        PLF(1, pl_getp_t)(0x15, cur, 0);
        if (cur[0] == 'h' && cur[1] == 'i' && cur[2] == 'b' && cur[3] == 'y' && cur[7] == '\\') { rc = -EBUSY; msg = "suena una lista de hibymod: cambia de lista antes"; goto out; }
        struct pl_db d = { *(void **)*(uint32_t *const *)(uintptr_t)HP_DBCTX, 0, 0 };
        PLF(4, pl_void_t)();
        pl_sql(&d, "DROP TABLE IF EXISTS list_tb_7701", 0, 0, 0, 0, INT32_MIN, 0);
        pl_sql(&d, "DROP TABLE IF EXISTS list_tb_7702", 0, 0, 0, 0, INT32_MIN, 0);
        pl_sql(&d, "DELETE FROM MANAGER_TABLE WHERE id IN (7701, 7702)", 0, 0, 0, 0, INT32_MIN, 0);
        PLF(5, pl_void_t)();
        rc = d.rc ? -1000 - d.rc : 0; msg = d.rc ? d.err : "borradas"; goto out;
    }
    int lpn;
    if (list[0]) {                        /* lista que ya existe en el reproductor: nada que escribir */
        lpn = pl_w16(list, lw, 1024);
        rows = -1;                        /* n de la lista (param 8) = su fila de MANAGER_TABLE, si la hay */
        struct pl_db d = { *(void **)*(uint32_t *const *)(uintptr_t)HP_DBCTX, 0, 0 };
        PLF(4, pl_void_t)();
        pl_sql(&d, "SELECT count FROM MANAGER_TABLE WHERE path = ?1", lw, lpn, 0, 0, INT32_MIN, &rows);
        PLF(5, pl_void_t)();
        if (d.rc) rows = -1;
    } else {
        if (!n) { rc = -EINVAL; msg = "sin entradas f="; goto out; }
        /* la UBIFS casi llena se vuelve lentisima (GC) y ya colgo el aparato: escribir la cola solo con margen */
        { struct statvfs v; if (!statvfs("/usr/data", &v) && (unsigned long long)v.f_bavail * v.f_frsize < PL_ROOM(n))
            { rc = -ENOSPC; msg = "poco espacio en /usr/data: no se escribe la cola"; goto out; } }
        /* la ranura que no suena */
        static hw16 cur[0x104];
        memset(cur, 0, sizeof cur);
        PLF(1, pl_getp_t)(0x15, cur, 0);
        static const hw16 q1[] = { 'h','i','b','y','m','o','d','\\','q','1',0 };
        slot = memcmp(cur, q1, sizeof q1) ? 1 : 2;
        char lp[16]; snprintf(lp, sizeof lp, "hibymod\\q%d", slot);
        lpn = pl_w16(lp, lw, 1024);
        rows = pl_build(PL_TB0 + slot - 1, lw, lpn, e, n, unscanned, idx, &idx, &msg);
        if (rows < 0) { rc = rows; goto out; }
    }
    /* secuencia de la interfaz de fabrica (0x4b45c8..0x4b4634) */
    if (mode >= 0 && mode <= 3) {         /* 0 en orden, 1 repetir pista, 2 aleatorio, 3 repetir lista */
        PLF(3, pl_sset_t)(0x1a, mode);    /* como setPlayMode de HiBy Link (0x4578e0) */
        PLF(0, pl_setp_t)(0x0a, (const void *)(intptr_t)mode, 0);
    }
    if (title[0]) PLF(0, pl_setp_t)(0x1b, title, 0);
    PLF(0, pl_setp_t)(0x17, 0, 0);
    PLF(0, pl_setp_t)(0x15, lw, 0);
    if (rows > 0) PLF(0, pl_setp_t)(0x08, (const void *)(intptr_t)rows, 0);
    int curi = 0;
    PLF(1, pl_getp_t)(0x0b, &curi, 0);
    PLF(0, pl_setp_t)(0x10, (const void *)(intptr_t)curi, 0);
    const char *tpath = (req_idx >= 0 && req_idx < n) ? e[req_idx].path : "";
    if (pos > 0 && tpath[0]) np_start_note(tpath, pos);
    else np_start_note(0, 0);
    rc = pl_start(idx, pos >= 0 ? pos : -1, again);
    msg = rc ? "play_index fallo" : "ok";
out:
    pl_result(id, rc, rows, idx, slot, np_now() - t0, msg);
    free(e); free(buf);
    __sync_synchronize();
    pl_busy = 0;
    return 0;
}

static void pl_kick(void)
{
    if (__sync_lock_test_and_set(&pl_busy, 1)) {      /* solo al registro: PL_RES es de la peticion en curso */
        int f = r_open("/usr/data/hibymod/disp.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (f >= 0) { if (write(f, "pl: ocupado, orden 'L' ignorada\n", 32) < 0) {} r_close(f); }
        return;
    }
    pthread_attr_t a; pthread_t t;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 512 * 1024);    /* las funciones del reproductor usan marcos de 3-12 KB */
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &a, pl_thread, 0)) { pl_busy = 0; pl_result(-1, -EAGAIN, 0, 0, 0, 0, "pthread_create"); }
    pthread_attr_destroy(&a);
}

/* ================================================================ v7: ajustes del reproductor ('S')
 * Lee y cambia opciones del reproductor (BT, Wi-Fi, DLNA, AirPlay, HiBy Link, ganancia, MSEB,
 * line out, modo USB, balance, gapless, fundido, filtro digital, temporizador, modo de
 * reproduccion y volumen) SIN mostrar su interfaz, con la misma secuencia de llamadas que su
 * centro de control (0x54d0a0..0x54dd40) o, para el volumen, que HiBy Link (0x4578a0).
 * Detalles, evidencia y riesgos: docs/research_settings_api.md.
 *
 *   setting_get(id) 0x42a500: lectura pura de un campo de la estructura de ajustes.
 *   setting_set(id, v) 0x42baa0: guarda el campo, APLICA el cambio (BT:ON a sys_server, control
 *     del mezclador, parametro del motor de audio...) y escribe el fichero de ajustes.
 *   No se toma el cerrojo del reproductor: setting_set(0x1a) llama a set_param, que lo toma, y
 *   HiBy Link / DLNA ya llaman a setting_set desde sus propios hilos sin el.
 *
 * Todo se comprueba antes de llamar a nada (firmas de 16 bytes, tablas de saltos de
 * setting_get/setting_set para cada id usado, /proc/self/maps): con otro binario la orden
 * responde rc=-ENOEXEC y no llama a nada. Un hilo propio atiende las peticiones de una en una.
 *
 * Peticion (ST_REQ, escrita con rename atomico):  HMSET1 / id=N / op=get|set|list|check /
 *            key=NOMBRE / val=V / [force=1]
 * Respuesta (ST_RES): "id=N rc=R key=K val=V ms=T mensaje" y, para list, una linea "k=v" por
 * opcion. Una linea por peticion en disp.log ("st: ..."), salvo las lecturas sin clave que salen bien. */
#define ST_REQ "/tmp/hibymod_setreq"
#define ST_RES "/tmp/hibymod_setres"
#ifdef HM_MODEL_R1
#define HP_SETTINGS  0x8edba0u            /* void* -> estructura de ajustes (0xb08 bytes; los 0xad0 primeros como antes) */
#define HP_SGET_TBL  0x78acf0u            /* tabla de saltos de setting_get (0x9d entradas) */
#define HP_SSET_TBL  0x78af64u            /* tabla de saltos de setting_set (0x9d entradas) */
#define HP_NSET      0x9d
static const struct { uint32_t addr, w[4]; } st_sig[] = {
    { 0x416840, { 0x3c02008f, 0x8c42dba0, 0x27bdffe0, 0x10400157 } },   /* 0 setting_get   R3 0x42a500 */
    { 0x417800, { 0x27bdfdd0, 0xafb10224, 0x3c11008f, 0xafb20228 } },   /* 1 setting_set   R3 0x42baa0 */
    { 0x46ec00, { 0x3c02008f, 0x8c421888, 0x27bdff60, 0xafb00098 } },   /* 2 volume_apply  R3 0x47d0c0 */
    { 0x47d8a0, { 0x3c02008f, 0x8c424fe0, 0x10400003, 0x00000000 } },   /* 3 ui_post       R3 0x48a900 */
    { 0x4f2b40, { 0x27bdff60, 0xafb00098, 0xafbf009c, 0x0c11baa0 } },   /* 4 item_locked   R3 0x4f62e0 (by its 13 callers) */
    { 0x42a260, { 0x27bdffd8, 0xafbf0024, 0x0c109ce0, 0x00000000 } },   /* 5 mqa_playing   R3 0x439ea0 */
};
/* casos de las tablas de saltos: STC(R3 II get, set, R1 get, set) */
#define STC(g3, s3, g1, s1) g1, s1
#else
#define HP_SETTINGS  0x969590u            /* void* -> estructura de ajustes (0xad0 bytes) */
#define HP_SGET_TBL  0x7f09c0u            /* tabla de saltos de setting_get (0x8f entradas) */
#define HP_SSET_TBL  0x7f0bfcu            /* tabla de saltos de setting_set (0x8f entradas) */
#define HP_NSET      0x8f
#define STC(g3, s3, g1, s1) g3, s3
static const struct { uint32_t addr, w[4]; } st_sig[] = {
    { 0x42a500, { 0x3c020097, 0x8c429590, 0x27bdffe0, 0x1040013b } },   /* 0 setting_get(id) */
    { 0x42baa0, { 0x27bdfdd0, 0xafb10224, 0x3c110097, 0xafb20228 } },   /* 1 setting_set(id, v) */
    { 0x47d0c0, { 0x3c020097, 0x8c42cc2c, 0x27bdff60, 0xafb00098 } },   /* 2 volume_apply(v) */
    { 0x48a900, { 0x3c020097, 0x8c42e020, 0x10400003, 0x00000000 } },   /* 3 ui_post(msg) */
    { 0x4f62e0, { 0x27bdff60, 0xafb00098, 0xafbf009c, 0x0c11f3d8 } },   /* 4 item_locked(id) */
    { 0x439ea0, { 0x27bdffd8, 0xafbf0024, 0x0c10dc98, 0x00000000 } },   /* 5 mqa_playing() */
};
#endif
typedef intptr_t (*st_get_t)(int);
typedef void (*st_set_t)(int, intptr_t);
typedef int (*st_i1_t)(int);
typedef int (*st_i0_t)(void);
typedef void (*st_v1_t)(int);
#define STF(i, t) ((t)(uintptr_t)st_sig[i].addr)

enum {
    SF_LOCK   = 1,     /* se rechaza si item_locked(id) (la interfaz lo muestra en gris) */
    SF_CONF1  = 2,     /* ponerlo a 1 requiere force=1 (la interfaz pide confirmacion) */
    SF_CONFX  = 4,     /* cualquier cambio requiere force=1 */
    SF_MSEB   = 8,     /* condiciones del CC: velocidad 100 %, sin MQA sonando */
    SF_VOLUME = 16,    /* secuencia de setVolume de HiBy Link */
    SF_RO     = 32,    /* solo lectura */
    SF_POST   = 64,    /* tras setting_set, mensaje msg_on/msg_off a la cola de la interfaz (como el CC) */
    SF_OPT    = 128,   /* v8: se comprueba por separado; si su caso no casa, solo esa opcion falta */
    SF_INV    = 256,   /* v9: setting_set guarda !v (lockvol): se le pasa !v para que quede v */
    SF_EQAPPLY= 512,   /* v10: tras guardar el estilo, aplicar su curva (setting_set(0x18) solo guarda) */
    SF_PEQ    = 1024,  /* v10: secuencia del interruptor del editor PEQ de fabrica (0x4fd3c0) */
};
static const struct st_opt {
    const char *name; int id, lo, hi, flags, msg_on, msg_off;
    uint32_t get_case, set_case;          /* destinos esperados en las tablas de saltos */
} st_opt[] = {
    { "bt",        0x23,   0,   1, 0,           0,     0,     STC(0x42a8d4, 0x42c24c, 0x416c84, 0x417bf0) },
    { "wifi",      0x33,   0,   1, 0,           0,     0,     STC(0x42a854, 0x42c49c, 0x416c04, 0x4179d8) },
    { "dlna",      0x35,   0,   1, SF_POST,     0x12e, 0x12f, STC(0x42a844, 0x42c4c0, 0x416bf4, 0x417964) },
    { "airplay",   0x34,   0,   1, SF_POST,     0x130, 0x131, STC(0x42a84c, 0x42c488, 0x416bfc, 0x4179c4) },
    { "hibylink",  0x2f,   0,   1, 0,           0,     0,     STC(0x42a874, 0x42c418, 0x416c24, 0x417a44) },
    { "gain",      0x15,   0,   1, SF_LOCK,     0,     0,     STC(0x42a934, 0x42c058, 0x416ce4, 0x417d0c) },
    { "mseb",      0x3f,   0,   1, SF_MSEB,     0,     0,     STC(0x42a7f4, 0x42bdfc, 0x416ba4, 0x418340) },
    { "lineout",   0x2d,   0,   1, SF_LOCK | SF_CONF1, 0, 0,  STC(0x42a884, 0x42c3a4, 0x416c34, 0x417aa8) },
    { "usbmode",   0x08,   0,   1, SF_CONFX,    0,     0,     STC(0x42a99c, 0x42c520, 0x416d4c, 0x417f18) },
    { "balance",   0x14, -10,  10, SF_LOCK,     0,     0,     STC(0x42a93c, 0x42c078, 0x416cec, 0x417d2c) },
    { "gapless",   0x1b,   0,   1, 0,           0,     0,     STC(0x42a90c, 0x42c2b0, 0x416cbc, 0x417c88) },
    { "fade",      0x32,   0,   1, 0,           0,     0,     STC(0x42a85c, 0x42c354, 0x416c0c, 0x4179fc) },
    { "filter",    0x21,   0,   HM_FILTER_HI, SF_LOCK, 0, 0, STC(0x42a8e4, 0x42c330, 0x416c94, 0x417c74) },
    { "sleep",     0x09,   0,   1, 0,           0,     0,     STC(0x42a994, 0x42c708, 0x416d44, 0x417ef8) },
    { "sleepmin",  0x0a,   5, 120, 0,           0,     0,     STC(0x42a98c, 0x42c6e8, 0x416d3c, 0x417ed8) },
    { "playmode",  0x1a,   0,   3, 0,           0,     0,     STC(0x42a914, 0x42c2f8, 0x416cc4, 0x417cd0) },
    { "volume",    0x11,   0, 255, SF_VOLUME,   0,     0,     STC(0x42a954, 0x42c0c0, 0x416d04, 0x417d74) },
    { "volmax",    0x10,   1, 100, SF_OPT,      0,     0,     STC(0x42a95c, 0x42c14c, 0x416d0c, 0x417e00) },   /* v9: escribible (limite de la UE del shell) */
    { "speed",     0x65,   0, 255, SF_RO,       0,     0,     STC(0x42a698, 0, 0x416a48, 0) },   /* % (MSEB necesita 100) */
    /* v8 (docs/research_settings_api.md §9): pantalla y apagado por inactividad. Mismo camino
     * con cerrojo (system_lister) que sleep/sleepmin. bkltime sin control de rango dentro del
     * reproductor: lo pone lo/hi aqui. */
    { "bklon",     0x0e,   0,   1, SF_OPT,      0,     0,     STC(0x42a96c, 0x42c728, 0x416d1c, 0x417e4c) },
    { "bkltime",   0x0f,  10, 120, SF_OPT,      0,     0,     STC(0x42a964, 0x42c184, 0x416d14, 0x417e38) },
    { "idle",      0x0b,   0,   1, SF_OPT,      0,     0,     STC(0x42a984, 0x42c6c8, 0x416d34, 0x417eb8) },
    { "idlemin",   0x0c,   1,  10, SF_OPT,      0,     0,     STC(0x42a97c, 0x42c6a8, 0x416d2c, 0x417e98) },
    { "update",    0x07,   0,   1, SF_OPT,      0,     0,     STC(0x42a9a4, 0x42c540, 0x416d54, 0x417f38) },
    /* v9 (docs/STOCK_SETTINGS_INVENTORY.md §6): opciones de fabrica que faltaban en la interfaz.
     * Todas SF_OPT (si su caso de la tabla no casa, solo esa falta). lo/hi se comprueban aqui:
     * replaygain/albumskip no tienen control de rango dentro del reproductor. */
    { "eq",        0x39,   0,   1, SF_OPT,      0,     0,     STC(0x42a824, 0x42c474, 0x416bd4, 0x417938) },
    { "eqpreset",  0x18,   0,   9, SF_OPT | SF_EQAPPLY, 0, 0, STC(0x42a91c, 0x42c034, 0x416ccc, 0x417ce8) },
    { "resume",    0x1e,   0,   2, SF_OPT,      0,     0,     STC(0x42a8fc, 0x42c294, 0x416cac, 0x417c50) },
    { "replaygain",0x30,   0,   2, SF_OPT,      0,     0,     STC(0x42a86c, 0x42c400, 0x416c1c, 0x417a2c) },
    { "folderskip",0x22,   0,   1, SF_OPT,      0,     0,     STC(0x42a8dc, 0x42c280, 0x416c8c, 0x417c3c) },
    { "albumskip", 0x3b,   0,   1, SF_OPT,      0,     0,     STC(0x42a814, 0x42be34, 0x416bc4, 0x41791c) },
    { "bootvolmode",0x13,  0,   1, SF_OPT,      0,     0,     STC(0x42a944, 0x42c08c, 0x416cf4, 0x417d40) },
    { "bootvol",   0x12,   0, 100, SF_OPT,      0,     0,     STC(0x42a94c, 0x42c0a0, 0x416cfc, 0x417d54) },
    { "lockkeys",  0x06,   0,   1, SF_OPT,      0,     0,     STC(0x42a9ac, 0x42c554, 0x416d5c, 0x417f4c) },
    { "lockvol",   0x5b,   0,   1, SF_OPT | SF_INV, 0, 0,     STC(0x42a768, 0x42bc88, 0x416b18, 0x418020) },   /* valor guardado: 1 = la rueda funciona con la pantalla apagada */
    { "inline",    0x27,   0,   1, SF_OPT,      0,     0,     STC(0x42a8b4, 0x42c1bc, 0x416c64, 0x417b60) },
    { "led",       0x44,   0,   1, SF_OPT,      0,     0,     STC(0x42a758, 0x42bda4, 0x416b08, 0x417b0c) },
    { "mqadetect", 0x6e,   0,   1, SF_OPT,      0,     0,     STC(0x42a650, 0x42bfd4, 0x416a00, 0x418398) },
    { "clock24",   0x7c,   0,   1, SF_OPT,      0,     0,     STC(0x42a5d0, 0x42bbfc, 0x416980, 0x418474) },   /* reloj de la barra de estado (lo dibuja HiBy) */
    /* v10 (editores de sonido propios, docs/research_settings_api.md §10): margen de MSEB (solo
     * 40/80/200; otro valor lo guarda como 200) e interruptor del PEQ (setting_set(0x8d) solo
     * guarda: SF_PEQ hace lo que su editor, activar el modulo y cargarle las bandas) */
    { "msebrange", 0x40,  40, 200, SF_OPT,      0,     0,     STC(0x42a7ec, 0x42bdd4, 0x416b9c, 0x418318) },
    { "peqon",     0x8d,   0,   1, SF_OPT | SF_PEQ, 0,  0,     STC(0x42a548, 0x42c62c, 0x4168f8, 0x4181a8) },   /* R1: PEQ since V2.0 */
    /* v11: aviso de volumen alto de la UE armado (0x77, user.ini 0x758). El reproductor lo arma al
     * arrancar y, armado, su rueda (0x44a460 -> 0x535de0) rechaza cualquier volumen por encima del
     * umbral de la salida y abre volume_long_time_high.dlg, que queda debajo de las pantallas de
     * ByOS: la rueda "no hacia nada". ByOS tiene su propio limite (vollimit.inc.c): lo desarma */
    { "volwarn",   0x77,   0,   1, SF_OPT,      0,     0,     STC(0x42a608, 0x42bfdc, 0x4169b8, 0x41850c) },
    /* v12: Bluetooth (docs/research_settings_api.md §12). Lo que hace la lista de fabrica
     * lg_bt_listview, sin su interfaz.
     *   btcodec 0x43 (user.ini 0x454): codec preferido, el indice de su lista "Codec" (0 LDAC
     *     calidad / LDAC_HQ, 1 LDAC estandar / LDAC_SQ, 2 LDAC automatico / LDAC_ABR, 3 UAT_1200,
     *     4 UAT_900, 5 UAT_600, 6 UAT_TWS, 7 aptX, 8 AAC, 9 SBC). setting_set(0x43) NO comprueba el
     *     rango e indexa una tabla de 10 entradas (0x47e8c0): el rango lo pone lo/hi aqui. Reescribe
     *     /usr/data/alsa.conf (codec, ldac_eqmid / uat_eqmid) y, con unos auriculares conectados,
     *     manda BT:CODEC:<mac> <codec> a sys_server (SelectCodec de bluealsa: al momento).
     *   btvolsync 0x88 (0x8b0): "Bluetooth Volume Sync" = volumen absoluto: con salida Bluetooth,
     *     volume_apply manda BT:ABSVOL a los auriculares y no atenua en el HiBy. Sin rango en el
     *     reproductor. Ambas son un caso propio de setting_set (sin cerrojo de ocupado). */
    { "btcodec",   0x43,   0,   9, SF_OPT,      0,     0,     STC(0x42a760, 0x42bdac, 0x416b10, 0x418370) },
    { "btvolsync", 0x88,   0,   1, SF_OPT,      0,     0,     STC(0x42a570, 0x42c68c, 0x416920, 0x418208) },
};
#define ST_NOPT ((int)(sizeof st_opt / sizeof st_opt[0]))
#define ST_ID_LINEOUT 0x2d
#define ST_ID_VOLMAX  0x10
#define ST_ID_SPEED   0x65

static volatile int st_busy, st_again;
static struct stat st_last;               /* fichero de la ultima peticion atendida (ino + mtime) */

static int st_check(void)
{
    for (size_t i = 0; i < sizeof st_sig / sizeof st_sig[0]; i++)
        if (!pl_mapped(st_sig[i].addr, 16, 1) || memcmp((const void *)(uintptr_t)st_sig[i].addr, st_sig[i].w, 16)) return -ENOEXEC;
    if (!pl_mapped(HP_SGET_TBL, HP_NSET * 4, 0) || !pl_mapped(HP_SSET_TBL, HP_NSET * 4, 0)) return -ENOEXEC;
    const uint32_t *gt = (const uint32_t *)(uintptr_t)HP_SGET_TBL, *ss = (const uint32_t *)(uintptr_t)HP_SSET_TBL;
    for (int i = 0; i < ST_NOPT; i++) {
        if (st_opt[i].flags & SF_OPT) continue;                         /* v8: st_opt_ok() */
        if (gt[st_opt[i].id] != st_opt[i].get_case) return -ENOEXEC;
        if (st_opt[i].set_case && ss[st_opt[i].id] != st_opt[i].set_case) return -ENOEXEC;
    }
    if (!pl_mapped(HP_SETTINGS, 4, 0)) return -ENOEXEC;
    uint32_t s = *(const uint32_t *)(uintptr_t)HP_SETTINGS;
    if (!s || !pl_mapped(s, 0xad0, 0)) return -EAGAIN;              /* ajustes aun sin cargar */
    return 0;
}

/* una opcion v8 solo se usa si sus casos de las tablas de saltos son los esperados */
static int st_opt_ok(const struct st_opt *o)
{
    if (!(o->flags & SF_OPT)) return 1;
    const uint32_t *gt = (const uint32_t *)(uintptr_t)HP_SGET_TBL, *ss = (const uint32_t *)(uintptr_t)HP_SSET_TBL;
    return gt[o->id] == o->get_case && (!o->set_case || ss[o->id] == o->set_case);
}
static const struct st_opt *st_find(const char *k)
{
    for (int i = 0; i < ST_NOPT; i++) if (!strcmp(k, st_opt[i].name)) return st_opt_ok(&st_opt[i]) ? &st_opt[i] : 0;
    return 0;
}

static int st_get(int id) { return (int)STF(0, st_get_t)(id); }

/* ---- v10: editores de sonido propios (ecualizador de 10 bandas, ajuste fino de MSEB, PEQ).
 * Funciones del reproductor que usan sus editores de fabrica, comprobadas aparte: si alguna no
 * casa, solo esa parte responde -ENOEXEC. Evidencia: docs/research_settings_api.md §10.
 *   eq_apply(p) 0x503620: si el ecualizador esta activo (y la pista es de <= 48 kHz) pasa la curva
 *     del estilo p (tabla float[10][10] en 0x93bb6c, [0] = personalizado) al motor
 *     (geq_band_gain); si no, lo apaga. Es lo que llama setting_set(0x39) al encenderlo.
 *   eq_save() 0x503a80: escribe la tabla en /data/eq.ini (fabrica: solo al apagar, 0x42a4c0).
 *   mseb_apply(v) 0x4811a0: los 10 controles (0..margen, centro = margen/2) a los parametros del
 *     modulo MSEB (master_temp, bass0, bass1, thickness, vocal, female, male_vocal,
 *     female_vocal, instruments, air). v = setting_get(0x41) = ajustes+0x428 (se guardan con
 *     ellos). Lo llama su editor tras mover un control (0x54fc54).
 *   settings_save() 0x42a2a0: reescribe user.ini (lo hace setting_set al final de cada caso).
 *   peq_apply(s) 0x4faf80 / peq_enable(v) 0x485220 / peq_read(nombre, s) 0x4fae80: las bandas
 *     del PEQ (0x2d4 bytes: preamp, 10 x {fc, q, ganancia, tipo, activa}, nombre UTF-16) al
 *     modulo "PEQ Combined"; /data/peq/none.peq es lo que su editor deja activo (se carga al
 *     arrancar si el PEQ esta activo, 0x4fb120). */
#ifdef HM_MODEL_R1
static const struct { uint32_t addr, w[4]; } st_sig10[] = {
    { 0x501be0, { 0x27bdff30, 0x2c82000a, 0xafb000c4, 0xafbf00cc } },   /* 0 eq_apply        R3 0x503620 */
    { 0x501c70, { 0x3c03008c, 0x00108140, 0x24635230, 0x00908021 } },   /* 1 ... tabla 0x8c5230 (R3 0x5036b0) */
    { 0x502040, { 0x3c050079, 0x3c04007c, 0x27bdffd8, 0x24a5a8f4 } },   /* 2 eq_save         R3 0x503a80 */
    { 0x473120, { 0x27bdffb8, 0xafb00040, 0x00808025, 0x24040040 } },   /* 3 mseb_apply      R3 0x4811a0 */
    { 0x4165a0, { 0x27bdffd8, 0x3c050079, 0xafb10020, 0x3c110079 } },   /* 4 settings_save   R3 0x42a2a0 */
    { 0x4f9200, { 0x1080001c, 0x00000000, 0x27bdffd0, 0xafb20028 } },   /* 5 peq_apply       R3 0x4faf80 */
    { 0x477640, { 0x3c02008f, 0x8c421894, 0x14400004, 0x3c02008f } },   /* 6 peq_enable      R3 0x485220 */
    { 0x4f9100, { 0x10800033, 0x00000000, 0x10a00031, 0x24060104 } },   /* 7 peq_read        R3 0x4fae80 */
};
#define HP_EQTAB 0x8c5230u
#define HP_C_G18 0x416ccc                  /* casos de setting_get/set comprobados por st_vec */
#define HP_C_G41 0x416b94
#define HP_C_G40 0x416b9c
#define HP_C_G42 0x416b8c
#define HP_C_S42 0x418390
#define HP_C_G8D 0x4168f8
#else
#define HP_C_G18 0x42a91c
#define HP_C_G41 0x42a7e4
#define HP_C_G40 0x42a7ec
#define HP_C_G42 0x42a7dc
#define HP_C_S42 0x42bdcc
#define HP_C_G8D 0x42a548
static const struct { uint32_t addr, w[4]; } st_sig10[] = {
    { 0x503620, { 0x27bdff30, 0x2c82000a, 0xafb000c4, 0xafbf00cc } },   /* 0 eq_apply(estilo) */
    { 0x5036b0, { 0x3c030094, 0x00108140, 0x2463bb6c, 0x00908021 } },   /* 1 ... su tabla de curvas en 0x93bb6c */
    { 0x503a80, { 0x3c05007f, 0x3c040082, 0x27bdffd8, 0x24a50614 } },   /* 2 eq_save() */
    { 0x4811a0, { 0x27bdffb8, 0xafb00040, 0x00808025, 0x24040040 } },   /* 3 mseb_apply(int v[10]) */
    { 0x42a2a0, { 0x27bdffd8, 0x3c05007f, 0xafb10020, 0x3c11007f } },   /* 4 settings_save() */
    { 0x4faf80, { 0x1080001c, 0x00000000, 0x27bdffd0, 0xafb20028 } },   /* 5 peq_apply(s) */
    { 0x485220, { 0x3c020097, 0x8c42cc38, 0x14400004, 0x3c020097 } },   /* 6 peq_enable(v) */
    { 0x4fae80, { 0x10800033, 0x00000000, 0x10a00031, 0x24060104 } },   /* 7 peq_read(nombre, s) */
};
#define HP_EQTAB 0x93bb6cu
#endif
#define HP_PEQ_SZ 0x2d4
#define STF10(i, t) ((t)(uintptr_t)st_sig10[i].addr)
typedef void (*st_v0_t)(void);
typedef int (*st_i2p_t)(const char *, void *);
typedef void (*st_vp_t)(void *);
static int st_ok10(int i) { return pl_mapped(st_sig10[i].addr, 16, 1) && !memcmp((const void *)(uintptr_t)st_sig10[i].addr, st_sig10[i].w, 16); }
static int st_case_ok(int id, uint32_t get_case, uint32_t set_case)
{
    const uint32_t *gt = (const uint32_t *)(uintptr_t)HP_SGET_TBL, *ss = (const uint32_t *)(uintptr_t)HP_SSET_TBL;
    return (!get_case || gt[id] == get_case) && (!set_case || ss[id] == set_case);
}
static int st_peq_on(int v)                       /* = interruptor del editor PEQ (0x4fd3c0), sin la interfaz */
{
    if (!st_ok10(6) || !st_ok10(7) || !st_ok10(5)) return -ENOEXEC;
    STF10(6, st_v1_t)(v);
    if (v == 1) {
        static uint32_t s[(HP_PEQ_SZ + 64) / 4];
        memset(s, 0, sizeof s);
        if (STF10(7, st_i2p_t)("none", s) != -1) STF10(5, st_vp_t)(s);   /* sin fichero: el modulo sigue como estaba */
    }
    return 0;
}
static int st_ints(const char *t, int *v, int max)   /* "1,-2,3" -> numero de valores */
{
    int n = 0;
    while (t && *t && n < max) {
        char *e; long x = strtol(t, &e, 10);
        if (e == t) return -EINVAL;
        v[n++] = (int)x; t = e;
        while (*t == ',' || *t == ' ') t++;
    }
    return n;
}
/* op=getv / setv key=eqbands|msebv|peq vals=a,b,c: devuelve rc; getv deja "vals=..." en extra */
static int st_vec(int set, const char *key, const char *vals, char *extra, size_t en, int *cnt, const char **msg)
{
    int v[64], n = set ? st_ints(vals, v, 64) : 0;
    if (n < 0) { *msg = "vals mal formado"; return -EINVAL; }
    *cnt = n;
    if (!strcmp(key, "eqbands")) {                     /* decimas de dB; set: las 10 del personalizado */
        if (!st_ok10(0) || !st_ok10(1) || !st_ok10(2) || !pl_mapped(HP_EQTAB, 400, 0) || !st_case_ok(0x18, HP_C_G18, 0)) { *msg = "ecualizador: firmas"; return -ENOEXEC; }
        float *tab = (float *)(uintptr_t)HP_EQTAB;
        if (!set) {
            size_t k = (size_t)snprintf(extra, en, "vals=");
            for (int i = 0; i < 100 && k + 8 < en; i++) k += (size_t)snprintf(extra + k, en - k, "%s%d", i ? "," : "", (int)(tab[i] * 10 + (tab[i] >= 0 ? .5f : -.5f)));
            if (k + 2 < en) { extra[k++] = '\n'; extra[k] = 0; }
            *cnt = 100; *msg = "ok"; return 0;
        }
        if (n != 10) { *msg = "eqbands: 10 valores"; return -EINVAL; }
        for (int i = 0; i < 10; i++) if (v[i] < -120 || v[i] > 120) { *msg = "eqbands: -120..120"; return -ERANGE; }
        for (int i = 0; i < 10; i++) tab[i] = v[i] / 10.f;
        if (st_get(0x18) == 0) STF10(0, st_i1_t)(0);   /* suena el personalizado: aplicarlo ya */
        STF10(2, st_v0_t)();
        *msg = "ok"; return 0;
    }
    if (!strcmp(key, "msebv")) {                       /* 0..margen (centro = margen/2) */
        if (!st_ok10(3) || !st_ok10(4) || !st_case_ok(0x41, HP_C_G41, 0) || !st_case_ok(0x40, HP_C_G40, 0) || !st_case_ok(0x42, HP_C_G42, HP_C_S42)) { *msg = "mseb: firmas"; return -ENOEXEC; }
        int *mv = (int *)(uintptr_t)STF(0, st_get_t)(0x41);
        if (!mv || !pl_mapped((uint32_t)(uintptr_t)mv, 40, 0)) { *msg = "mseb: sin ajustes"; return -EAGAIN; }
        int range = st_get(0x40);
        if (!set) {
            size_t k = (size_t)snprintf(extra, en, "vals=");
            for (int i = 0; i < 10 && k + 8 < en; i++) k += (size_t)snprintf(extra + k, en - k, "%s%d", i ? "," : "", mv[i]);
            if (k + 24 < en) k += (size_t)snprintf(extra + k, en - k, "\nrange=%d\npreset=%d\n", range, st_get(0x42));
            *cnt = 10; *msg = "ok"; return 0;
        }
        if (n != 10) { *msg = "msebv: 10 valores"; return -EINVAL; }
        for (int i = 0; i < 10; i++) if (v[i] < 0 || v[i] > range) { *msg = "msebv: 0..margen"; return -ERANGE; }
        if (st_get(0x42) != 0) STF(1, st_set_t)(0x42, 0);   /* fuera del preajuste: ajuste a mano (como su editor) */
        memcpy(mv, v, 40);
        STF10(3, st_vp_t)(mv);
        STF10(4, st_v0_t)();
        *msg = "ok"; return 0;
    }
    if (!strcmp(key, "peq")) {                         /* preamp(0,1 dB), 10 x {fc(0,1 Hz), q(0,01), ganancia(0,1 dB), tipo, activa} */
        if (!st_ok10(5) || !st_case_ok(0x8d, HP_C_G8D, 0)) { *msg = "peq: firmas"; return -ENOEXEC; }
        if (!set) { *msg = "peq: leer /data/peq/none.peq"; return -EINVAL; }
        if (n != 51) { *msg = "peq: 51 valores"; return -EINVAL; }
        if (v[0] < -90 || v[0] > 20) { *msg = "peq: preamp"; return -ERANGE; }
        static uint32_t s[(HP_PEQ_SZ + 64) / 4];
        memset(s, 0, sizeof s);
        float *f = (float *)s; f[0] = v[0] / 10.f;
        for (int b = 0; b < 10; b++) {
            const int *q = v + 1 + b * 5; uint32_t *o = s + 1 + b * 5;
            if (q[0] < 300 || q[0] > 200000 || q[1] < 20 || q[1] > 2000 || q[2] < -90 || q[2] > 90 || q[3] < 0 || q[3] > 2 || q[4] < 0 || q[4] > 1) { *msg = "peq: banda fuera de rango"; return -ERANGE; }
            ((float *)o)[0] = q[0] / 10.f; ((float *)o)[1] = q[1] / 100.f; ((float *)o)[2] = q[2] / 10.f; o[3] = (uint32_t)q[3]; o[4] = (uint32_t)q[4];
        }
        static const uint16_t nm[] = { 'n', 'o', 'n', 'e', 0 };
        memcpy((char *)s + 4 + 200, nm, sizeof nm);
        if (st_get(0x8d) == 1) STF10(5, st_vp_t)(s);     /* apagado: se cargara al activarlo (peqon) */
        *msg = "ok"; return 0;
    }
    *msg = "clave de valores desconocida"; return -ENOENT;
}

/* aplica v con la secuencia de la interfaz de fabrica; devuelve 0 o <0 y deja el valor en *now */
static int st_set(const struct st_opt *o, int v, int force, int *now, const char **msg)
{
    int cur = st_get(o->id);
    *now = cur;
    if (o->flags & SF_RO) { *msg = "solo lectura"; return -EROFS; }
    if (v < o->lo || v > o->hi) { *msg = "fuera de rango"; return -ERANGE; }
    if (o->flags & SF_VOLUME) {
        if (v > st_get(ST_ID_VOLMAX)) { *msg = "mayor que volmax"; return -ERANGE; }
        if (st_get(ST_ID_LINEOUT) == 1) { *msg = "line out activo: volumen fijo"; return -EPERM; }
    }
    if (o->id == 0x40 && v != 40 && v != 80 && v != 200) { *msg = "margen: 40, 80 o 200"; return -ERANGE; }
    if (cur == v) { *msg = "sin cambios"; return 0; }
    if ((o->flags & SF_LOCK) && STF(4, st_i1_t)(o->id)) { *msg = "bloqueado por la salida actual (gris en la interfaz)"; return -EPERM; }
    if (((o->flags & SF_CONFX) || ((o->flags & SF_CONF1) && v == 1)) && !force) { *msg = "requiere force=1 (la interfaz pide confirmacion)"; return -EACCES; }
    if (o->flags & SF_MSEB) {
        if (st_get(ST_ID_SPEED) != 100) { *msg = "MSEB: velocidad de reproduccion distinta de 100%"; return -EPERM; }
        if (STF(5, st_i0_t)()) { *msg = "MSEB: suena MQA"; return -EPERM; }
    }
    if (o->flags & SF_VOLUME) {                       /* = setVolume de HiBy Link (0x4578a0) */
        STF(2, st_i1_t)(v & 0xff);
        STF(1, st_set_t)(o->id, v);
    } else {
        STF(1, st_set_t)(o->id, (o->flags & SF_INV) ? !v : v);   /* guarda + aplica + escribe el fichero */
        if (o->flags & SF_POST) STF(3, st_v1_t)(v ? o->msg_on : o->msg_off);   /* como el CC */
        if ((o->flags & SF_EQAPPLY) && st_ok10(0)) STF10(0, st_i1_t)(v);      /* como su lista de estilos */
        if ((o->flags & SF_PEQ) && st_peq_on(v)) { *now = st_get(o->id); *msg = "peq: firmas"; return -ENOEXEC; }
    }
    *now = st_get(o->id);
    if (*now != v) { *msg = "no aplicado (ocupado o rechazado por el reproductor)"; return -EAGAIN; }
    *msg = "ok";
    return 0;
}

static void st_result(const char *head, const char *extra)
{
    int f = r_open(ST_RES ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (f >= 0) {
        if (write(f, head, strlen(head)) < 0 || (extra && write(f, extra, strlen(extra)) < 0)) {}
        r_close(f); rename(ST_RES ".tmp", ST_RES);
    }
    /* the shell asks for all the values about once a second while music plays: a good answer to that
     * ("rc=0 key=-") is not logged, or it wrote to the flash every second */
    if (strstr(head, " rc=0 key=- ")) return;
    f = dlog_open();
    if (f >= 0) { if (write(f, "st: ", 4) < 0 || write(f, head, strlen(head)) < 0) {} r_close(f); }
}

static void st_serve(void)
{
    uint32_t t0 = np_now();
    int id = -1, rc = 0, val = 0, force = 0, now = 0;
    char buf[1024], op[16] = "", key[24] = "";
    static char vals[1024];
    vals[0] = 0;
    static char extra[2048];
    const char *msg = "";
    extra[0] = 0;
    int f = r_open(ST_REQ, O_RDONLY);
    if (f < 0) { rc = -ENOENT; msg = ST_REQ; goto out; }
    struct stat sb;
    if (fstat(f, &sb)) memset(&sb, 0, sizeof sb);
    ssize_t got = read(f, buf, sizeof buf - 1); r_close(f);
    if (got <= 0) { rc = -EINVAL; msg = "peticion vacia"; goto out; }
    buf[got] = 0;
    if (strncmp(buf, "HMSET1\n", 7)) { rc = -EINVAL; msg = "falta HMSET1"; goto out; }
    for (char *l = buf + 7, *nx; l && *l; l = nx) {
        nx = strchr(l, '\n'); if (nx) *nx++ = 0;
        size_t L = strlen(l); if (L && l[L - 1] == '\r') l[--L] = 0;
        if (!strncmp(l, "id=", 3)) id = atoi(l + 3);
        else if (!strncmp(l, "op=", 3)) snprintf(op, sizeof op, "%s", l + 3);
        else if (!strncmp(l, "key=", 4)) snprintf(key, sizeof key, "%s", l + 4);
        else if (!strncmp(l, "val=", 4)) val = atoi(l + 4);
        else if (!strcmp(l, "force=1")) force = 1;
        else if (!strncmp(l, "vals=", 5)) snprintf(vals, sizeof vals, "%s", l + 5);
    }
    /* ya atendida (otra 'S' sin peticion nueva): el cliente escribe cada una con rename, asi que
     * una peticion nueva es siempre otro inodo */
    if (sb.st_ino && sb.st_ino == st_last.st_ino && sb.st_mtim.tv_sec == st_last.st_mtim.tv_sec &&
        sb.st_mtim.tv_nsec == st_last.st_mtim.tv_nsec && sb.st_size == st_last.st_size) return;
    st_last = sb;
    if ((rc = st_check())) { msg = rc == -ENOEXEC ? "firmware distinto: no se llama a nada" : "ajustes del reproductor sin cargar"; goto out; }
    if (!strcmp(op, "check")) { msg = "firmas ok"; goto out; }
    if (!strcmp(op, "list") || (!strcmp(op, "get") && !strcmp(key, "all"))) {
        size_t k = 0;
        for (int i = 0; i < ST_NOPT && k + 40 < sizeof extra; i++)
            if (st_opt_ok(&st_opt[i])) k += (size_t)snprintf(extra + k, sizeof extra - k, "%s=%d\n", st_opt[i].name, st_get(st_opt[i].id));
        val = ST_NOPT; msg = "ok"; goto out;
    }
    if (!strcmp(op, "getv") || !strcmp(op, "setv")) { rc = st_vec(op[0] == 's', key, vals, extra, sizeof extra, &val, &msg); goto out; }
    const struct st_opt *o = st_find(key);
    if (!o) { rc = -ENOENT; msg = "opcion desconocida"; goto out; }
    if (!strcmp(op, "get")) { val = st_get(o->id); msg = "ok"; goto out; }
    if (!strcmp(op, "set")) { rc = st_set(o, val, force, &now, &msg); val = now; goto out; }
    rc = -EINVAL; msg = "op desconocida";
out:;
    char head[256];
    snprintf(head, sizeof head, "id=%d rc=%d key=%s val=%d ms=%u %s\n", id, rc, key[0] ? key : "-", val, np_now() - t0, msg);
    st_result(head, extra);
}

static void *st_thread(void *arg)
{
    (void)arg;
    for (;;) {
        while (__sync_lock_test_and_set(&st_again, 0)) st_serve();
        __sync_lock_release(&st_busy);
        __sync_synchronize();
        /* una 'S' que llego justo mientras se soltaba st_busy: atenderla aqui */
        if (!st_again || __sync_lock_test_and_set(&st_busy, 1)) break;
    }
    return 0;
}

static void st_kick(void)
{
    st_again = 1;
    __sync_synchronize();
    if (__sync_lock_test_and_set(&st_busy, 1)) return;    /* el hilo en curso la atendera */
    pthread_attr_t a; pthread_t t;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 512 * 1024);    /* marcos de hasta ~2 KB + system() del modo USB */
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &a, st_thread, 0)) {
        st_again = 0; __sync_lock_release(&st_busy);
        st_result("id=-1 rc=-11 key=- val=0 ms=0 pthread_create\n", 0);
    }
    pthread_attr_destroy(&a);
}

/* ================================================================ v8: posicion, cola y volumen ('Q')
 * Detalles, evidencia y riesgos: docs/research_seek_queue_volume.md. INERTE si nadie manda 'Q'.
 *
 *   SALTAR  seek_locked(ms) 0x437780 = cerrojo del reproductor + 0x4376a0(ms) + soltar. 0x4376a0 es
 *     lo que llaman el arrastre de la barra de progreso de fabrica (0x50c924), el avance rapido con
 *     teclas (0x510004) y setProgress de HiBy Link (0x457778, desde su hilo); el mensaje 3 de la
 *     cola del reproductor (DLNA "seek") usa 0x437780. Unidad: ms ABSOLUTOS en el fichero; la pista
 *     va de get_param(0xd) (inicio, >0 en pistas de .cue) a get_param(0xe) (fin), como hace la
 *     interfaz de fabrica: posicion = get_param(6) - inicio, duracion = fin - inicio.
 *   COLA    la lista que suena se lee de list_tb_<id> CADA VEZ que hace falta una pista (0x4341c0 ->
 *     0x71de60, sin cache), y la siguiente es indice+1 sobre n = get_param(8) (0x435fc0). Si la
 *     lista es nuestra (hibymod\q1/q2, orden = rowid) se inserta la fila detras de la actual
 *     moviendo las de detras (o al final) y despues set_param(8, n+1): no se corta nada. En
 *     aleatorio el orden es un vector de n entradas (P+0xec): solo con reshuffle=1 se rehace con
 *     0x435ce0(n+1) bajo el cerrojo del reproductor (como hace la radio de fabrica, 0x4ce554) y la
 *     nueva va justo despues de la actual. Lista ajena (album de fabrica...): rc=-ENOTSUP, o con
 *     rebuild=1 se copia a nuestra ranura 1 + la nueva y se continua en la misma pista y posicion
 *     (play_index con pos = ms absolutos, como al reanudar al encender; corte breve).
 *   VOLUMEN la secuencia de setVolume de HiBy Link (st_set de la seccion 'S'), maximo setting 0x10;
 *     como mucho una escritura cada 50 ms (cada una reescribe user.ini).
 *
 * Peticion (QC_REQ, rename atomico):  HMQ1 / id=N / op=pos|seek|next|append|vol|volget|check /
 *   [ms=MS] [val=V] [path=RUTA o N|RUTA (pista N de un .cue)] [dup=1] [unscanned=1] [reshuffle=1] [rebuild=1]
 * Respuesta (QC_RES): "id=N rc=R op=OP pos=MS dur=MS state=S index=I count=C val=V max=M ms=T mensaje"
 *   state: 0 en pausa, 1 sonando, 2 parado (0x437260). Una linea "qc: ..." en disp.log. */
#define QC_REQ "/tmp/hibymod_qreq"
#define QC_RES "/tmp/hibymod_qres"
#ifdef HM_MODEL_R1
#define HP_GET_TBL 0x78c66cu              /* tabla de saltos de get_param (0x21 entradas) */
#define HP_SET_TBL 0x78c5e8u              /* tabla de saltos de set_param (0x21 entradas) */
static const struct { uint32_t addr, off2, w[4], w2[4]; } qc_sig[] = {
    { 0x4278a0, 0x20, { 0x27bdffd8, 0xafb00020, 0x3c10008f, 0x2610e3b8 }, { 0x0c109df0, 0x8fa40018, 0x8e19004c, 0x0320f809 } }, /* 0 seek_locked  R3 0x437780 */
    /* 1 seek(ms) R3 0x4376a0: the callee of seek_locked; V2.0 has the R3 II body (v1.6 had it without
     * its two debug prints and one mode check), so the same second window */
    { 0x4277c0, 0x80, { 0x27bdffd8, 0xafb0001c, 0x3c10008f, 0x2610e3b8 }, { 0x0c10b8a0, 0x02202025, 0x2404000a, 0x0c11b310 } },
    { 0x427540, 0x2c, { 0x27bdffd8, 0xafb0001c, 0x3c10008f, 0x2610e3b8 }, { 0x0c109d30, 0x00000000, 0x00408825, 0x8e19004c } }, /* 2 track_active R3 0x437420 */
    { 0x427380, 0x2c, { 0x27bdffd8, 0xafb0001c, 0x3c10008f, 0x2610e3b8 }, { 0x0c10b8c8, 0x00000000, 0x24030001, 0x1043000e } }, /* 3 play_state   R3 0x437260 */
    { 0x425be0, 0x40, { 0x27bdffd0, 0xafb0001c, 0x3c10008f, 0x2610e3b8 }, { 0xae0000ec, 0x0c11b218, 0x001320c0, 0x10400077 } }, /* 4 shuffle_build R3 0x435ce0 */
    { 0x42e280, 0x00, { 0x00802825, 0x00003025, 0x0819ffc5, 0x24040205 }, { 0x00802825, 0x00003025, 0x0819ffc5, 0x24040205 } }, /* 5 motor seek   R3 0x43dda0 */
    { 0x423c60, 0x40, { 0x27bdfc38, 0xafbf03c4, 0xafb403c0, 0xafb303bc }, { 0x00002825, 0x2604c1d8, 0x0c104928, 0x3c13008f } }, /* 6 read_item    R3 0x4341c0 */
};
static const struct { uint32_t tbl; int id; uint32_t dst; } qc_jt[] = {   /* casos de get/set_param usados */
    { HP_GET_TBL, 0x06, 0x426d4c }, { HP_GET_TBL, 0x08, 0x426cfc }, { HP_GET_TBL, 0x0a, 0x426ce8 },
    { HP_GET_TBL, 0x0b, 0x426cd4 }, { HP_GET_TBL, 0x0d, 0x426cac }, { HP_GET_TBL, 0x0e, 0x426c98 },
    { HP_GET_TBL, 0x15, 0x426c3c }, { HP_GET_TBL, 0x18, 0x426ba0 },
    { HP_SET_TBL, 0x08, 0x426950 }, { HP_SET_TBL, 0x10, 0x4268f4 }, { HP_SET_TBL, 0x15, 0x4268ac },
    { HP_SET_TBL, 0x17, 0x4268a0 },
};
#else
#define HP_GET_TBL 0x7f1cb0u              /* tabla de saltos de get_param (0x20 entradas) */
#define HP_SET_TBL 0x7f1c34u              /* tabla de saltos de set_param (0x1f entradas) */
/* 16 bytes en la entrada + 16 en una segunda ventana (varias de estas funciones empiezan igual) */
static const struct { uint32_t addr, off2, w[4], w2[4]; } qc_sig[] = {
    { 0x437780, 0x20, { 0x27bdffd8, 0xafb00020, 0x3c100097, 0x26109ac8 }, { 0x0c10dda8, 0x8fa40018, 0x8e19004c, 0x0320f809 } }, /* 0 seek_locked(ms) */
    { 0x4376a0, 0x80, { 0x27bdffd8, 0xafb0001c, 0x3c100097, 0x26109ac8 }, { 0x0c10f768, 0x02202025, 0x2404000a, 0x0c11ed68 } }, /* 1 seek(ms), la llama 0 */
    { 0x437420, 0x2c, { 0x27bdffd8, 0xafb0001c, 0x3c100097, 0x26109ac8 }, { 0x0c10dce8, 0x00000000, 0x00408825, 0x8e19004c } }, /* 2 track_active() */
    { 0x437260, 0x2c, { 0x27bdffd8, 0xafb0001c, 0x3c100097, 0x26109ac8 }, { 0x0c10f790, 0x00000000, 0x24030001, 0x1043000e } }, /* 3 play_state() */
    { 0x435ce0, 0x40, { 0x27bdffd0, 0xafb0001c, 0x3c100097, 0x26109ac8 }, { 0xae0000ec, 0x0c11ec70, 0x001320c0, 0x10400077 } }, /* 4 shuffle_build(n, otra) */
    { 0x43dda0, 0x00, { 0x00802825, 0x00003025, 0x0819d559, 0x24040205 }, { 0x00802825, 0x00003025, 0x0819d559, 0x24040205 } }, /* 5 motor: seek, la llama 1 */
    { 0x4341c0, 0x40, { 0x27bdfc40, 0xafbf03bc, 0xafb403b8, 0xafb303b4 }, { 0x00002825, 0x26041828, 0x0c1098c0, 0x3c120097 } }, /* 6 read_item(i, &buf) */
};
static const struct { uint32_t tbl; int id; uint32_t dst; } qc_jt[] = {   /* casos de get/set_param usados */
    { HP_GET_TBL, 0x06, 0x436c28 }, { HP_GET_TBL, 0x08, 0x436bd8 }, { HP_GET_TBL, 0x0a, 0x436bc4 },
    { HP_GET_TBL, 0x0b, 0x436bb0 }, { HP_GET_TBL, 0x0d, 0x436b88 }, { HP_GET_TBL, 0x0e, 0x436b74 },
    { HP_GET_TBL, 0x15, 0x436b18 }, { HP_GET_TBL, 0x18, 0x436a7c },
    { HP_SET_TBL, 0x08, 0x436848 }, { HP_SET_TBL, 0x10, 0x4367ec }, { HP_SET_TBL, 0x15, 0x4367a4 },
    { HP_SET_TBL, 0x17, 0x436798 },
};
#endif
typedef void (*qc_seek_t)(int);
typedef int (*qc_i0_t)(void);
typedef void *(*qc_shuf_t)(int, int);
typedef int (*qc_item_t)(int, char **);
#define QCF(i, t) ((t)(uintptr_t)qc_sig[i].addr)
#define HP_ITEM_SIZE 0xa88                /* elemento de lista: +4 ruta UTF-16 (0x104), +0x424 cue_id */

static volatile int qc_busy, qc_again;
static struct stat qc_last;
static uint32_t qc_vol_ms;

/* La parte fija (codigo y tablas de solo lectura del binario) se comprueba entera la primera vez;
 * despues solo el estado que cambia en marcha (cerrojo del reproductor y contexto de la base, como
 * pl_check). Asi un deslizador de volumen no relee /proc/self/maps ~40 veces por peticion. */
static int qc_ok_static, qc_ok_settings;
static uint32_t qc_ok_ctx;
static int qc_check(void)
{
    if (qc_ok_static) {
        const uint32_t *p = (const uint32_t *)(uintptr_t)HP_P;
        if (!p[0x48 / 4] || !p[0x4c / 4]) return -EAGAIN;
        uint32_t c = *(const uint32_t *)(uintptr_t)HP_DBCTX;
        if (c && c == qc_ok_ctx) {
            const uint32_t *ctx = (const uint32_t *)(uintptr_t)c;
            if (ctx[0] && ctx[HP_DBLOCK_OFF / 4] == HP_DBLOCK && ctx[HP_DBUNLOCK_OFF / 4] == HP_DBUNLOCK) return 0;
        }
        int r = pl_check();                  /* el contexto cambio: comprobarlo entero otra vez */
        if (!r) qc_ok_ctx = *(const uint32_t *)(uintptr_t)HP_DBCTX;
        return r;
    }
    int r = pl_check();
    if (r) return r;
    for (size_t i = 0; i < sizeof qc_sig / sizeof qc_sig[0]; i++) {
        uint32_t a = qc_sig[i].addr, b = a + qc_sig[i].off2;
        if (!pl_mapped(a, 16, 1) || memcmp((const void *)(uintptr_t)a, qc_sig[i].w, 16)) return -ENOEXEC;
        if (!pl_mapped(b, 16, 1) || memcmp((const void *)(uintptr_t)b, qc_sig[i].w2, 16)) return -ENOEXEC;
    }
    for (size_t i = 0; i < sizeof qc_jt / sizeof qc_jt[0]; i++) {
        uint32_t a = qc_jt[i].tbl + (uint32_t)qc_jt[i].id * 4;
        if (!pl_mapped(a, 4, 0) || *(const uint32_t *)(uintptr_t)a != qc_jt[i].dst) return -ENOEXEC;
    }
    qc_ok_ctx = *(const uint32_t *)(uintptr_t)HP_DBCTX;
    qc_ok_static = 1;
    return 0;
}

/* st_check (seccion 'S') una vez; despues basta con que la estructura de ajustes siga siendo la misma */
static int qc_check_settings(void)
{
    static uint32_t s0;
    if (qc_ok_settings) {                    /* solo tras un st_check bueno: HP_SETTINGS esta proyectado */
        uint32_t s = *(const uint32_t *)(uintptr_t)HP_SETTINGS;
        if (s && s == s0) return 0;
    }
    int r = st_check();
    if (!r) { qc_ok_settings = 1; s0 = *(const uint32_t *)(uintptr_t)HP_SETTINGS; }
    return r;
}

static int qc_geti(int id) { int v = 0; PLF(1, pl_getp_t)(id, &v, 0); return v; }

struct qc_out { int pos, dur, state, index, count, val, max; };

/* lista que suena (UTF-16, 0x104 unidades); devuelve 1/2 si es hibymod\q1/q2, 0 si no */
static int qc_curlist(hw16 *cur)
{
    memset(cur, 0, 0x104 * sizeof *cur);
    PLF(1, pl_getp_t)(0x15, cur, 0);
    static const hw16 q[] = { 'h','i','b','y','m','o','d','\\','q' };
    if (memcmp(cur, q, sizeof q) || cur[10] || (cur[9] != '1' && cur[9] != '2')) return 0;
    return cur[9] - '0';
}

static void qc_fill(struct qc_out *o)
{
    int beg = qc_geti(0x0d), end = qc_geti(0x0e), pos = qc_geti(0x06);
    o->state = QCF(3, qc_i0_t)();
    o->dur = end > beg ? end - beg : 0;
    o->pos = pos > beg ? pos - beg : 0;
    o->index = qc_geti(0x0b);
    o->count = qc_geti(0x08);
}

static int qc_seek(int ms, struct qc_out *o, const char **msg)
{
    static hw16 cur[0x104];
    if (!QCF(2, qc_i0_t)()) { *msg = "nada cargado (parado)"; return -ENODATA; }
    qc_curlist(cur);
    if (cur[0] == 'd' && cur[1] == 'l' && cur[2] == 'n' && cur[3] == 'a') { *msg = "modo DLNA: lo controla dmrd"; return -ENOTSUP; }
    int beg = qc_geti(0x0d), end = qc_geti(0x0e), dur = end - beg;
    if (dur <= 0) { *msg = "duracion desconocida (radio/stream)"; return -ENOTSUP; }
    if (ms < 0 || ms > dur) { *msg = "fuera de la pista"; return -ERANGE; }
    int lim = dur > 1500 ? dur - 1000 : 0;   /* no saltar al ultimo segundo (fin de pista inmediato) */
    *msg = "ok";
    if (ms > lim) { ms = lim; *msg = "ok (recortado al ultimo segundo)"; }
    QCF(0, qc_seek_t)(beg + ms);             /* = 0x4376a0 bajo el cerrojo del reproductor */
    np_mark_seek(ms);
    qc_fill(o);
    return 0;
}

#define QC_SEL "COALESCE(m.name,r.path),COALESCE(m.album,''),COALESCE(m.artist,''),COALESCE(m.genre,''),"         \
    "COALESCE(m.year,0),COALESCE(m.dis_id,0),COALESCE(m.ck_id,0),COALESCE(m.has_child_file,0),COALESCE(m.begin_time,0)," \
    "COALESCE(m.end_time,0),COALESCE(m.cue_id,-1),COALESCE(m.character,''),COALESCE(m.size,0),COALESCE(m.sample_rate,0),"  \
    "COALESCE(m.bit_rate,0),COALESCE(m.bit,0),COALESCE(m.channel,0),COALESCE(m.format,0),COALESCE(m.quality,''),"         \
    "COALESCE(m.album_pic_path,''),COALESCE(m.lrc_path,''),COALESCE(m.track_gain,0),COALESCE(m.track_peak,0),"           \
    "COALESCE(m.ctime,0),COALESCE(m.mtime,0) "

/* dentro de BEGIN..COMMIT: mete la pista en list_tb_<tb> en la posicion "at" (0..n; las de detras
 * se mueven) y deja count/music_count de MANAGER_TABLE en n+1. Devuelve filas o <0 (d->rc/err). */
static int qc_put(struct pl_db *d, int tb, int at, int n, const struct pl_ent *e, int dup, int unscanned)
{
    static hw16 w[1024];
    char hp[1024], q[1700];
    int R = -1, rows = -1;
    if (at > 0) {                          /* rowid de la fila en la posicion at-1 (orden = rowid) */
        snprintf(q, sizeof q, "SELECT rowid FROM list_tb_%d ORDER BY rowid LIMIT 1 OFFSET ?3", tb);
        pl_sql(d, q, 0, 0, 0, 0, at - 1, &R);
        if (!d->rc && R < 0) { d->rc = -1; d->err = "posicion fuera de la lista"; }
    } else R = 0;
    if (at < n) {                          /* hueco en R+1: dos pasos para no chocar con el rowid unico */
        snprintf(q, sizeof q, "UPDATE list_tb_%d SET rowid = -rowid WHERE rowid > ?3", tb);   pl_sql(d, q, 0, 0, 0, 0, R, 0);
        snprintf(q, sizeof q, "UPDATE list_tb_%d SET rowid = 1 - rowid WHERE rowid < 0", tb); pl_sql(d, q, 0, 0, 0, 0, INT32_MIN, 0);
    }
    pl_sql(d, "CREATE TEMP TABLE IF NOT EXISTS hm_req(pos INTEGER PRIMARY KEY, path TEXT COLLATE NOCASE, cue INT)", 0, 0, 0, 0, INT32_MIN, 0);
    pl_sql(d, "DELETE FROM hm_req", 0, 0, 0, 0, INT32_MIN, 0);
    pl_hpath(e->path, hp, sizeof hp);
    int k = pl_w16(hp, w, 1024);
    snprintf(q, sizeof q, "INSERT INTO hm_req(pos, path, cue) VALUES (0, ?1, %d)", e->cue);
    pl_sql(d, q, w, k, 0, 0, INT32_MIN, 0);
    /* sin OR IGNORE: una pista que ya esta en la cola da SQLITE_CONSTRAINT (19) -> -EEXIST;
     * con dup=1 entra con un id negativo propio (la clave es id+path+cue_id) */
    snprintf(q, sizeof q,
        "INSERT INTO list_tb_%d(rowid," PL_COLS ") SELECT ?3,%s,r.path," QC_SEL
        "FROM hm_req r LEFT JOIN MEDIA_TABLE m ON m.path = r.path AND (r.cue < 0 OR m.cue_id = r.cue) "
        "WHERE m.path IS NOT NULL OR %d ORDER BY m.cue_id LIMIT 1",
        tb, dup ? "-1000000-?3" : "COALESCE(m.id,-1)", unscanned ? 1 : 0);
    pl_sql(d, q, 0, 0, 0, 0, R + 1, 0);
    snprintf(q, sizeof q, "SELECT count(*) FROM list_tb_%d", tb);   pl_sql(d, q, 0, 0, 0, 0, INT32_MIN, &rows);
    if (!d->rc && rows != n + 1) { d->rc = -1; d->err = "no esta en la biblioteca (MEDIA_TABLE); unscanned=1 la mete igual"; }
    snprintf(q, sizeof q, "UPDATE MANAGER_TABLE SET count = ?3, music_count = ?3 WHERE id = %d", tb);
    pl_sql(d, q, 0, 0, 0, 0, rows, 0);
    return d->rc ? -1 : rows;
}

/* "reproducir despues" (append=0) o "anadir al final" (append=1) */
static int qc_queue(const struct pl_ent *e, int append, int dup, int unscanned, int reshuffle, int rebuild,
                    struct qc_out *o, const char **msg)
{
    static hw16 cur[0x104], lw[16];
    static char cmsg[160], item[HP_ITEM_SIZE];
    int slot = qc_curlist(cur), mode = qc_geti(0x0a), ci = qc_geti(0x0b), n = qc_geti(0x08);
    if (!cur[0]) { *msg = "no hay lista cargada: usa 'L' (pc_play_list)"; return -ENODATA; }
    if (ci < 0 || ci >= n) append = 1;
    int at = append ? n : ci + 1;
    if (!slot && !rebuild) {
        int k = 0; for (; k < 60 && cur[k]; k++) cmsg[k] = cur[k] < 0x80 ? (char)cur[k] : '?';
        cmsg[k] = 0;
        snprintf(cmsg + k, sizeof cmsg - (size_t)k, ": no es una cola de hibymod (rebuild=1 la copia)");
        *msg = cmsg; return -ENOTSUP;
    }
    if (slot && mode == 2 && !reshuffle) { *msg = "aleatorio: reshuffle=1 rehace el orden aleatorio"; return -EPERM; }
    { struct statvfs v; if (!statvfs("/usr/data", &v) && (unsigned long long)v.f_bavail * v.f_frsize < PL_ROOM(n))
        { *msg = "poco espacio en /usr/data: no se escribe la cola"; return -ENOSPC; } }
    /* lista ajena: su orden puede no ser el rowid (vistas ordenadas, carpetas). Antes de copiar se
     * leen varias posiciones con el lector del propio reproductor (0x4341c0, el de "siguiente", bajo
     * su cerrojo y fuera del de la base) para comprobar despues que la copia coincide */
#define QC_NSAMP 6
    static hw16 samp[QC_NSAMP][0x104];
    int sidx[QC_NSAMP], ns = 0;
    if (!slot) {
        const int cand[QC_NSAMP] = { ci, ci + 1, 0, n / 2, n - 1, ci - 1 };
        const uint32_t *p = (const uint32_t *)(uintptr_t)HP_P;
        for (int i = 0; i < QC_NSAMP; i++) {
            int x = cand[i], seen = 0;
            if (x < 0 || x >= n) continue;
            for (int j = 0; j < ns; j++) if (sidx[j] == x) seen = 1;
            if (seen) continue;
            char *bp = item;
            memset(item, 0, sizeof item);
            ((pl_void_t)(uintptr_t)p[0x48 / 4])();
            int r = QCF(6, qc_item_t)(x, &bp);
            ((pl_void_t)(uintptr_t)p[0x4c / 4])();
            if (r || !item[4]) { *msg = "no se pudo leer la lista actual con el lector del reproductor"; return -ENOTSUP; }
            memcpy(samp[ns], item + 4, 0x103 * sizeof(hw16));
            samp[ns][0x103] = 0;
            sidx[ns++] = x;
        }
    }
    struct pl_db d = { *(void **)*(uint32_t *const *)(uintptr_t)HP_DBCTX, 0, 0 };
    char q[1200];                            /* CREATE ... PL_CREATE ~540, copia ~500 */
    int rows = -1, src = -1, same = 0;
    int tb = slot ? PL_TB0 + slot - 1 : PL_TB0;   /* lista ajena: se copia a la ranura 1 (no suena) */
    PLF(4, pl_void_t)();
    pl_sql(&d, "BEGIN", 0, 0, 0, 0, INT32_MIN, 0);
    if (d.rc) { PLF(5, pl_void_t)(); *msg = "BEGIN (transaccion abierta?)"; return -EBUSY; }
    if (slot) {                              /* la nuestra: debe seguir siendo la que conoce el reproductor */
        snprintf(q, sizeof q, "SELECT count(*) FROM list_tb_%d", tb);   pl_sql(&d, q, 0, 0, 0, 0, INT32_MIN, &rows);
        if (!d.rc && rows != n) { d.rc = -1; d.err = "la tabla no coincide con el reproductor (n distinto)"; }
    } else {
        int lpn = 0; while (lpn < 0x103 && cur[lpn]) lpn++;
        pl_sql(&d, "SELECT id FROM MANAGER_TABLE WHERE path = ?1", cur, lpn, 0, 0, INT32_MIN, &src);
        if (!d.rc && (src < 0 || src == PL_TB0 || src == PL_TB0 + 1)) { d.rc = -1; d.err = "lista virtual (sin list_tb): no se puede copiar"; }
        snprintf(q, sizeof q, "DROP TABLE IF EXISTS list_tb_%d", tb);                    pl_sql(&d, q, 0, 0, 0, 0, INT32_MIN, 0);
        snprintf(q, sizeof q, "CREATE TABLE IF NOT EXISTS list_tb_%d" PL_CREATE, tb);      pl_sql(&d, q, 0, 0, 0, 0, INT32_MIN, 0);
        if (!d.rc) {
            snprintf(q, sizeof q, "INSERT INTO list_tb_%d(" PL_COLS ") SELECT " PL_COLS " FROM list_tb_%d ORDER BY rowid", tb, src);
            pl_sql(&d, q, 0, 0, 0, 0, INT32_MIN, 0);
        }
        snprintf(q, sizeof q, "SELECT count(*) FROM list_tb_%d", tb);   pl_sql(&d, q, 0, 0, 0, 0, INT32_MIN, &rows);
        if (!d.rc && rows != n) { d.rc = -1; d.err = "la copia no tiene las n filas del reproductor"; }
        /* cada posicion leida antes por el reproductor debe tener la misma ruta en la copia (orden
         * rowid); si no, se aborta sin tocar nada */
        snprintf(q, sizeof q, "SELECT count(*) FROM (SELECT path FROM list_tb_%d ORDER BY rowid LIMIT 1 OFFSET ?3) WHERE path = ?1", tb);
        for (int i = 0; i < ns && !d.rc; i++) {
            int ipn = 0; while (ipn < 0x103 && samp[i][ipn]) ipn++;
            same = 0;
            pl_sql(&d, q, samp[i], ipn, 0, 0, sidx[i], &same);
            if (!d.rc && same != 1) { d.rc = -1; d.err = "orden distinto al del reproductor: no se copia"; }
        }
        int lpn2 = pl_w16("hibymod\\q1", lw, 16);
        pl_sql(&d, "DELETE FROM MANAGER_TABLE WHERE id = ?3 OR path = ?1", lw, lpn2, 0, 0, tb, 0);
        snprintf(q, sizeof q, "INSERT INTO MANAGER_TABLE(id, path, count, music_count, dir_count, m3u_count) VALUES (?3, ?1, %d, %d, 0, 0)", n, n);
        pl_sql(&d, q, lw, lpn2, 0, 0, tb, 0);
    }
    if (!d.rc) rows = qc_put(&d, tb, at, n, e, dup, unscanned);
    if (d.rc) {
        int keep = d.rc; const char *ke = d.err;
        d.rc = 0; pl_sql(&d, "ROLLBACK", 0, 0, 0, 0, INT32_MIN, 0);
        PLF(5, pl_void_t)();
        *msg = ke ? ke : "sql";
        if (keep == 19) { *msg = "ya esta en la cola (dup=1 para repetirla)"; return -EEXIST; }
        return keep > 0 ? -1000 - keep : (ke && !strncmp(ke, "no esta", 7)) ? -ENOENT : -ENOTSUP;
    }
    pl_sql(&d, "COMMIT", 0, 0, 0, 0, INT32_MIN, 0);
    PLF(5, pl_void_t)();
    if (d.rc) { *msg = "COMMIT"; return -1000 - d.rc; }
    if (slot) {
        if (mode == 2) {                     /* vector aleatorio de n+1 bajo el cerrojo; la nueva, la siguiente */
            const uint32_t *p = (const uint32_t *)(uintptr_t)HP_P;
            ((pl_void_t)(uintptr_t)p[0x48 / 4])();
            QCF(4, qc_shuf_t)(rows, 0);
            int32_t *arr = (int32_t *)(uintptr_t)p[0xec / 4];
            int f0 = (int)p[0xf0 / 4], sz = (int)p[0xf4 / 4];
            if (arr && sz == rows && !append && f0 >= 0 && f0 + 1 < sz)
                for (int i = 0; i < sz; i++)
                    if (arr[2 * i] == at) {      /* {indice, ya sonada}: ponerla justo tras la actual */
                        int32_t t0 = arr[2 * (f0 + 1)], t1 = arr[2 * (f0 + 1) + 1];
                        arr[2 * (f0 + 1)] = arr[2 * i]; arr[2 * (f0 + 1) + 1] = 0;
                        arr[2 * i] = t0; arr[2 * i + 1] = t1;
                        break;
                    }
            ((pl_void_t)(uintptr_t)p[0x4c / 4])();
        }
        PLF(0, pl_setp_t)(0x08, (const void *)(intptr_t)rows, 0);    /* despues de la tabla: n+1 */
        *msg = "ok";
    } else {                                 /* cambiar a la copia en la misma pista y posicion */
        int pos = qc_geti(0x06);
        pl_w16("hibymod\\q1", lw, 16);
        PLF(0, pl_setp_t)(0x17, 0, 0);
        PLF(0, pl_setp_t)(0x15, lw, 0);
        PLF(0, pl_setp_t)(0x08, (const void *)(intptr_t)rows, 0);
        PLF(0, pl_setp_t)(0x10, (const void *)(intptr_t)ci, 0);
        int r = pl_start(ci < 0 ? 0 : ci, pos > 0 ? pos : -1, 1);          /* (the song that is on: it would only pause) */
        if (r) { *msg = "copiada; play_index fallo"; return -EIO; }
        *msg = "ok (lista copiada a hibymod\\q1)";
        /* pos con estas banderas: SIN VERIFICAR (al encender se usa 0x40000). Si al cargar la pista
         * no esta cerca de pos, se salta como la barra de fabrica */
        if (pos > 3000) {
            for (int t = 0; t < 40 && !QCF(2, qc_i0_t)(); t++) usleep(50000);
            if (QCF(2, qc_i0_t)() && qc_geti(0x06) + 3000 < pos) {
                QCF(0, qc_seek_t)(pos);
                *msg = "ok (lista copiada a hibymod\\q1; posicion con seek)";
            }
        }
    }
    qc_fill(o);
    o->index = at;                           /* donde quedo la nueva */
    o->count = rows;
    return 0;
}

static void qc_result(const char *l)
{
    int f = r_open(QC_RES ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (f >= 0) { if (write(f, l, strlen(l)) < 0) {} r_close(f); rename(QC_RES ".tmp", QC_RES); }
    f = r_open("/usr/data/hibymod/disp.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (f >= 0) { if (write(f, "qc: ", 4) < 0 || write(f, l, strlen(l)) < 0) {} r_close(f); }
}

static void qc_serve(void)
{
    uint32_t t0 = np_now();
    int id = -1, rc = 0, ms = -1, val = INT32_MIN, dup = 0, uns = 0, resh = 0, reb = 0;
    char buf[1400], op[16] = "";
    static char path[1100];
    const char *msg = "";
    struct qc_out o = { 0, 0, -1, -1, -1, 0, 0 };
    path[0] = 0;
    int f = r_open(QC_REQ, O_RDONLY);
    if (f < 0) { rc = -ENOENT; msg = QC_REQ; goto out; }
    struct stat sb;
    if (fstat(f, &sb)) memset(&sb, 0, sizeof sb);
    ssize_t got = read(f, buf, sizeof buf - 1); r_close(f);
    if (got <= 0) { rc = -EINVAL; msg = "peticion vacia"; goto out; }
    buf[got] = 0;
    if (strncmp(buf, "HMQ1\n", 5)) { rc = -EINVAL; msg = "falta HMQ1"; goto out; }
    for (char *l = buf + 5, *nx; l && *l; l = nx) {
        nx = strchr(l, '\n'); if (nx) *nx++ = 0;
        size_t L = strlen(l); if (L && l[L - 1] == '\r') l[--L] = 0;
        if (!strncmp(l, "id=", 3)) id = atoi(l + 3);
        else if (!strncmp(l, "op=", 3)) snprintf(op, sizeof op, "%s", l + 3);
        else if (!strncmp(l, "ms=", 3)) ms = atoi(l + 3);
        else if (!strncmp(l, "val=", 4)) val = atoi(l + 4);
        else if (!strncmp(l, "path=", 5)) snprintf(path, sizeof path, "%s", l + 5);
        else if (!strcmp(l, "dup=1")) dup = 1;
        else if (!strcmp(l, "unscanned=1")) uns = 1;
        else if (!strcmp(l, "reshuffle=1")) resh = 1;
        else if (!strcmp(l, "rebuild=1")) reb = 1;
    }
    /* ya atendida (otra 'Q' sin peticion nueva; cada peticion es un inodo nuevo por el rename) */
    if (sb.st_ino && sb.st_ino == qc_last.st_ino && sb.st_mtim.tv_sec == qc_last.st_mtim.tv_sec &&
        sb.st_mtim.tv_nsec == qc_last.st_mtim.tv_nsec && sb.st_size == qc_last.st_size) return;
    qc_last = sb;
    int isvol = !strcmp(op, "vol") || !strcmp(op, "volget");
    if ((rc = qc_check()) || (isvol && (rc = qc_check_settings()))) {
        msg = rc == -ENOEXEC ? "firmware distinto: no se llama a nada" : "reproductor sin iniciar"; goto out;
    }
    if (!strcmp(op, "check")) {
        static hw16 cur[0x104]; static char cm[200];
        qc_curlist(cur);
        int k = 0; char cu[64]; for (; k < 63 && cur[k]; k++) cu[k] = cur[k] < 0x80 ? (char)cur[k] : '?';
        cu[k] = 0;
        qc_fill(&o);
        snprintf(cm, sizeof cm, "firmas ok; modo=%d lista='%s' activa=%d", qc_geti(0x0a), cu, QCF(2, qc_i0_t)());
        msg = cm; goto out;
    }
    if (!strcmp(op, "pos")) { qc_fill(&o); msg = "ok"; goto out; }
    if (!strcmp(op, "seek")) { rc = qc_seek(ms, &o, &msg); goto out; }
    if (!strcmp(op, "next") || !strcmp(op, "append")) {
        if (!path[0]) { rc = -EINVAL; msg = "falta path="; goto out; }
        struct pl_ent e = { path, -1 };
        char *bar = strchr(path, '|');
        if (bar && bar - path < 6 && bar > path && ((path[0] >= '0' && path[0] <= '9') || path[0] == '-')) { e.cue = atoi(path); e.path = bar + 1; }
        if (__sync_lock_test_and_set(&pl_busy, 1)) { rc = -EBUSY; msg = "hay una orden 'L' en curso"; goto out; }
        rc = qc_queue(&e, op[0] == 'a', dup, uns, resh, reb, &o, &msg);
        __sync_synchronize();
        pl_busy = 0;
        goto out;
    }
    if (isvol) {
        const struct st_opt *vo = st_find("volume");
        o.max = st_get(ST_ID_VOLMAX);
        if (!vo) { rc = -ENOENT; msg = "volume"; goto out; }
        if (!strcmp(op, "volget")) { o.val = st_get(vo->id); msg = st_get(ST_ID_LINEOUT) == 1 ? "ok (line out: volumen fijo)" : "ok"; goto out; }
        if (val == INT32_MIN) { rc = -EINVAL; msg = "falta val="; goto out; }
        uint32_t now = np_now();             /* como mucho una escritura de user.ini cada 50 ms */
        if (qc_vol_ms && now - qc_vol_ms < 50) usleep((50 - (now - qc_vol_ms)) * 1000);
        int v = 0;
        rc = st_set(vo, val, 0, &v, &msg);
        qc_vol_ms = np_now();
        o.val = v;
        goto out;
    }
    rc = -EINVAL; msg = "op desconocida";
out:;
    char l[400];
    snprintf(l, sizeof l, "id=%d rc=%d op=%s pos=%d dur=%d state=%d index=%d count=%d val=%d max=%d ms=%u %s\n",
             id, rc, op[0] ? op : "-", o.pos, o.dur, o.state, o.index, o.count, o.val, o.max, np_now() - t0, msg);
    qc_result(l);
}

static void *qc_thread(void *arg)
{
    (void)arg;
    for (;;) {
        while (__sync_lock_test_and_set(&qc_again, 0)) qc_serve();
        __sync_lock_release(&qc_busy);
        __sync_synchronize();
        if (!qc_again || __sync_lock_test_and_set(&qc_busy, 1)) break;   /* una 'Q' justo al soltar */
    }
    return 0;
}

static void qc_kick(void)
{
    qc_again = 1;
    __sync_synchronize();
    if (__sync_lock_test_and_set(&qc_busy, 1)) return;    /* el hilo en curso la atendera */
    pthread_attr_t a; pthread_t t;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 512 * 1024);    /* play_index usa marcos de ~3 KB, SQLite mas */
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &a, qc_thread, 0)) {
        qc_again = 0; __sync_lock_release(&qc_busy);
        qc_result("id=-1 rc=-11 op=- pos=0 dur=0 state=-1 index=-1 count=-1 val=0 max=0 ms=0 pthread_create\n");
    }
    pthread_attr_destroy(&a);
}

/* volumen actual del reproductor para el shell: lectura directa de su estructura de ajustes
 * (volume 0x23c, volmax 0x238; docs/research_settings_api.md). La comprobacion de que la
 * estructura esta mapeada se hace una vez (leer /proc/self/maps en cada fotograma es caro). */
static uint32_t vol_base;
static void vol_publish_ex(int now);
static void vol_publish(void) { vol_publish_ex(0); }
static void vol_publish_now(void) { vol_publish_ex(1); }   /* hilo de lu_monitor, cada 0,7 s */
static void vol_publish_ex(int now)
{
    if (!vol_base) {
        static int tries; if (!now && tries > 400) return;
        if (!now && ++tries % 25) return;                             /* unos 2 intentos por segundo */
#ifdef HM_MODEL_R1
        if (st_check()) return;          /* R1: only once the settings code is the expected one */
#endif
        if (!pl_mapped(HP_SETTINGS, 4, 0)) return;
        uint32_t s = *(const uint32_t *)(uintptr_t)HP_SETTINGS;
        if (!s || !pl_mapped(s, 0xad0, 0)) return;
        vol_base = s;
    }
    int v = *(const volatile int *)(uintptr_t)(vol_base + 0x23c), m = *(const volatile int *)(uintptr_t)(vol_base + 0x238);
    if (v >= 0 && v <= 255) st->vol_now = (uint32_t)v + 1;
    if (m > 0 && m <= 255) st->vol_max = (uint32_t)m + 1;
}

/* ================================================================ actualizar la biblioteca ('U')
 * HiBy no reescanea la tarjeta salvo con "Actualizar base de datos" (Ajustes de reproduccion) o con
 * la actualizacion automatica al insertar la SD. Ese mismo escaneo se pide con el mensaje de la
 * interfaz 0x125 (lo que hace "startScanMusic" de HiBy Link; docs/research_library_rescan.md):
 * su manejador abre music_update.dlg y lanza el hilo de escaneo EN EL HILO DE LA INTERFAZ (llamar
 * a las funciones desde aqui no es seguro). Estado del escaneo: palabra 0x93bed8 (1 libre, 0
 * escaneando). OJO: el escaneo para la musica y vacia la cola (lo hace HiBy).
 * Resultado en LU_RES: "posted" / "busy" / "nosd" / "nosig" y, al acabar, "done" (o "timeout"). */
#define LU_RES "/tmp/hibymod_libscan"
#ifdef HM_MODEL_R1
#define LU_IDLE 0x8c559cu
#define LU_IDLE_FN 0x505c20                /* scan_idle(), R3 0x507620 */
#define LU_IDLE_SIG { 0x3c02008c, 0x03e00008, 0x8c42559c, 0x00000000 }
#define LU_MSGTAB 0x7933b4                 /* entrada {0x125, manejador} de la tabla de mensajes de la interfaz */
#define LU_HANDLER 0x455b80                /* R3 0x464c40 */
#else
#define LU_IDLE 0x93bed8u
#define LU_IDLE_FN 0x507620
#define LU_IDLE_SIG { 0x3c020094, 0x03e00008, 0x8c42bed8, 0x00000000 }
#define LU_MSGTAB 0x7f88c0
#define LU_HANDLER 0x464c40
#endif
static void lu_write(const char *m)
{
    int f = r_open(LU_RES ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (f >= 0) { if (write(f, m, strlen(m)) < 0) {} r_close(f); rename(LU_RES ".tmp", LU_RES); }
    int g = r_open("/usr/data/hibymod/disp.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (g >= 0) { char l[80]; int n = snprintf(l, sizeof l, "lu: %s\n", m); if (write(g, l, n) < 0) {} r_close(g); }
}
static void *lu_watch(void *a)
{
    (void)a;
    volatile const int32_t *idle = (volatile const int32_t *)(uintptr_t)LU_IDLE;
    int started = 0;
    for (int i = 0; i < 100 && !started; i++) { if (*idle == 0) started = 1; else usleep(30000); }   /* 3 s para empezar */
    if (!started) { lu_write("done"); return 0; }                 /* tan rapido que no se vio (o no arranco) */
    for (int i = 0; i < 18000 && *idle == 0; i++) usleep(100000);  /* hasta 30 min */
    lu_write(*idle == 0 ? "timeout" : "done");
    return 0;
}
static void lu_kick(void)
{
    static const uint32_t sig_idle[4] = LU_IDLE_SIG;   /* scan_idle() */
    if (st_check() != 0 || !pl_mapped(LU_IDLE_FN, 16, 1) || memcmp((const void *)(uintptr_t)LU_IDLE_FN, sig_idle, 16) ||
        !pl_mapped(LU_MSGTAB, 8, 0) || ((const uint32_t *)(uintptr_t)LU_MSGTAB)[0] != 0x125 || ((const uint32_t *)(uintptr_t)LU_MSGTAB)[1] != LU_HANDLER ||
        !pl_mapped(LU_IDLE, 4, 0)) { lu_write("nosig"); return; }
    if (*(volatile const int32_t *)(uintptr_t)LU_IDLE != 1) { lu_write("busy"); return; }
    { /* sin tarjeta montada el escaneo encuentra 0 pistas y vacia la biblioteca */
        int ok = 0; FILE *m = r_fopen64("/proc/mounts", "r");
        if (m) { char l[256]; while (fgets(l, sizeof l, m)) if (strstr(l, " /usr/data/mnt/sd_0 ")) ok = 1; fclose(m); }
        if (!ok) { lu_write("nosd"); return; }
    }
    STF(3, st_v1_t)(0x125);
    lu_write("posted");
    pthread_t t; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &at, lu_watch, 0)) lu_write("done");
    pthread_attr_destroy(&at);
}

/* ================================================================ Auto-Lock activity ('A', v10)
 * Touches that ByOS keeps (home, gestures, its own apps) never reach the player, so its Auto-Lock
 * took them for idle time. An input event as a notice is fragile: on the R1 a clone with ABS_X is a
 * single-touch screen to the player and nothing else that leaves touches alone counts (VM, written
 * into the clone 18 s into a 30 s Auto-Lock: ABS_MISC, ABS_MT_PRESSURE alone, a lone
 * SYN_MT_REPORT, EV_MSC/MSC_TIMESTAMP: panel off at 32 s); on the R3 II the ABS_X change works but
 * is a position event that has to be kept away from touches relayed to HiBy.
 * Both players' touch handlers and their "backlight on" path end in one small function,
 * user_activity(): f(3, 0); f(5, 0), where f sets field `id` of the player's timer object under
 * that object's mutex (jump table by id: 3 zeroes the backlight idle counter at +0x44, 5 the
 * Auto Power-Off one at +0x20 and +0x9c); with no object yet f does nothing. 'A' calls it: no
 * input event at all, so it can never land inside a touch forwarded to a HiBy page.
 * Checked before the first call: the 32 bytes of the function, the 16 of f, and jump-table
 * entries 3 and 5 of f's dispatcher. Any other build: nothing is called, HM_CAP_ACTIVITY stays 0
 * (the shell keeps its own notice) and "al: nosig" is logged once.
 *   R3 II v1.3:  user_activity 0x42b180 (callers 0x4496d4, 0x463a28/0x463bb4/0x463d74 touch,
 *                0x44a990/0x44a9e0 backlight on), f 0x48ddc0, dispatcher 0x48dc20, table 0x800078
 *   R1 V2.0:     user_activity 0x416ee0 (touch 0x43a1b4, 0x454788/0x454914/0x454ad4; backlight on
 *                0x43b470/0x43b4c0), f 0x481320, dispatcher 0x481160, table 0x79b038
 *                (R1 v1.6: 0x415fe0, f 0x477ec0, dispatcher 0x477d20, table 0x7683d0) */
#ifdef HM_MODEL_R1
#define AL_FN 0x416ee0
#define AL_SIG { 0x27bdffe0, 0x00002825, 0xafbf001c, 0x0c1204c8, 0x24040003, 0x8fbf001c, 0x00002825, 0x24040005 }
#define AL_SET 0x481320
#define AL_SET_SIG { 0x3c02008f, 0x00a03025, 0x00802825, 0x08120458 }
#define AL_JT 0x79b038
#define AL_JT3 0x48129c
#define AL_JT5 0x481280
#else
#define AL_FN 0x42b180
#define AL_SIG { 0x27bdffe0, 0x00002825, 0xafbf001c, 0x0c123770, 0x24040003, 0x8fbf001c, 0x00002825, 0x24040005 }
#define AL_SET 0x48ddc0
#define AL_SET_SIG { 0x3c020097, 0x00a03025, 0x00802825, 0x08123708 }
#define AL_JT 0x800078
#define AL_JT3 0x48dd34
#define AL_JT5 0x48dd18
#endif
static int al_ok;                          /* 0 not checked yet, 1 this build, -1 another build */
static void al_check(void)
{
    static const uint32_t s_fn[8] = AL_SIG, s_set[4] = AL_SET_SIG;
    if (al_ok) return;
    al_ok = pl_mapped(AL_FN, 32, 1) && !memcmp((const void *)(uintptr_t)AL_FN, s_fn, 32) &&
            pl_mapped(AL_SET, 16, 1) && !memcmp((const void *)(uintptr_t)AL_SET, s_set, 16) &&
            pl_mapped(AL_JT, 24, 0) && ((const uint32_t *)(uintptr_t)AL_JT)[3] == AL_JT3 &&
            ((const uint32_t *)(uintptr_t)AL_JT)[5] == AL_JT5 ? 1 : -1;
    if (al_ok > 0) st->caps |= HM_CAP_ACTIVITY; else st->caps &= ~HM_CAP_ACTIVITY;
    int g = r_open("/usr/data/hibymod/disp.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (g >= 0) { const char *m = al_ok > 0 ? "al: ok\n" : "al: nosig\n"; if (write(g, m, strlen(m)) < 0) {} r_close(g); }
}
static void al_kick(void)
{
    if (!al_ok) al_check();
    if (al_ok > 0) ((void (*)(void))(uintptr_t)AL_FN)();
}

/* Vigila el escaneo de la biblioteca (lo lance ByOS, el menu de HiBy o la tarjeta al insertarse)
 * y lo publica en st->lib_scan para el aviso del shell. Lee una palabra cada 0,7 s: nada mas.
 * Sin las firmas del escaneo no hace nada. */
static void *lu_monitor(void *a)
{
    (void)a;
    static const uint32_t sig_idle[4] = LU_IDLE_SIG;
    for (int i = 0; i < 120; i++) {                 /* el reproductor tarda en estar listo */
        if (pl_mapped(LU_IDLE_FN, 16, 1) && !memcmp((const void *)(uintptr_t)LU_IDLE_FN, sig_idle, 16) && pl_mapped(LU_IDLE, 4, 0)) break;
        sleep(1);
        if (i == 119) return 0;
    }
    volatile const int32_t *idle = (volatile const int32_t *)(uintptr_t)LU_IDLE;
    for (;;) {
        uint32_t scanning = *idle == 0;
        if (scanning != st->lib_scan) { st->lib_scan = scanning; st->lib_scan_seq++; }
        vol_publish_now();                 /* el volumen tambien sin fotogramas de HiBy (inicio en reposo) */
        usleep(700000);
    }
    return 0;
}
