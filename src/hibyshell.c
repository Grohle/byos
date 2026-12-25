/* hibyshell - gestos del sistema, animaciones y capas de hibymod sobre hiby_player.
 *
 * Funciona junto a hibymod_disp.so (dentro del reproductor, ver hm_shared.h):
 *   - captura la tactil real (EVIOCGRAB) y decide que toques son gestos del sistema;
 *     el resto se reenvia tal cual al reproductor por el socket del puente;
 *   - deslizar desde el borde inferior: la pantalla del reproductor (Now Playing) sube
 *     como una hoja que sigue al dedo; al soltar se completa o vuelve;
 *   - en Now Playing: boton de inicio (arriba a la derecha) y deslizar hacia abajo
 *     para cerrar la hoja;
 *   - flecha hacia arriba en el borde inferior mientras hay musica.
 * El reproductor nunca se toca: para navegar se le envian toques/deslizamientos sinteticos
 * mientras la pantalla esta "congelada" (modo captura), y se anima con sus propias imagenes.
 * Si este proceso muere, la libreria devuelve la tactil y la pantalla al reproductor.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <ctype.h>
#include <sys/statvfs.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <linux/fb.h>
#include <linux/input.h>
#include "hm_shared.h"

#define W HM_W
#define H HM_H
/* Layouts drawn for the 480-row screen of the R3 II on a taller one (HiBy R1: 533 logical rows):
 * YB(y) keeps y's distance to the bottom edge (home-swipe zone, home bar, tab bars, mini players,
 * controls), YM(y) moves it by half the extra rows (a block centred on the screen). At H = 480
 * both are y. HP_PH: height of the 96-wide previews of the screen (144 at 480 rows). */
#define YB(y) ((y) + (H - 480))
#define YM(y) ((y) + (H - 480) / 2)
#define HP_PH (144 * H / 480)
/* blurs on 8x8 blocks (Control Centre, widget glass): H / 8 block rows, and the bilinear pass reads
 * up to block ((2H - 1) * 16 - 128) >> 8 plus one (60 and 61 at 480 rows; 66 and 68 at 533, where a
 * table of 61 was read past its end: the band of garbage under the R1 Control Centre) */
#define CB_N (H / 8)
#define CB_ROWS ((((2 * H - 1) * 16 - 128) >> 8) + 2)
#define STR_(x) #x
#define XSTR(x) STR_(x)
/* Touch: the shell works in its own (logical) pixels. HiBy R1 (-DHM_MODEL_R1): the CST816S reports
 * panel pixels (480x800) and the shell's screen is 320x533: TS_IN to the shell, TS_OUT back for
 * the events the shell makes up for the player. R3 II: the touch is the screen, both are no-ops. */
#ifdef HM_MODEL_R1
#include "hm_scale.h"
#define TS_NAME "hyn_ts"
#define TS_IN(v) ((v) * 2 / 3)
#define TS_OUT(v) (((v) * 3 + 1) / 2)
#else
#define TS_NAME "goodix-ts"
#define TS_IN(v) (v)
#define TS_OUT(v) (v)
#endif
#define ASSETS "/usr/data/hibymod/shell"
#ifndef HIBYOS_VERSION
#define HIBYOS_VERSION "0.1.0"       /* version del shell (Ajustes > Informacion si falta "hibymod status"); -DHIBYOS_VERSION=... */
#endif

/* ------------------------------------------------------------------ utilidades */
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void msleep(int ms) { struct timespec t = { ms / 1000, (ms % 1000) * 1000000L }; nanosleep(&t, 0); }
/* hilos de segundo plano: por debajo de la interfaz y, sobre todo, del audio del reproductor */
static void thread_nice(int n) { setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), n); }
static FILE *logfp;
static void lg(const char *fmt, ...)
{
    if (!logfp) return;
    va_list a; va_start(a, fmt);
    fprintf(logfp, "%9.0f ", now_ms()); vfprintf(logfp, fmt, a); fputc('\n', logfp); fflush(logfp);
    va_end(a);
}

static struct hm_state *st;
static uint16_t *fr0, *fr1;          /* fr0: imagen del shell (privada); fr1: ultimo fotograma del reproductor */
static uint16_t *fr0_shm;            /* frames[0] compartido (lo que la libreria pone en pantalla) */
static uint16_t *fb;                 /* los dos bufers de pantalla */
static int fifo = -1, sock = -1, ts = -1, keys = -1;
static pthread_mutex_t sock_mu = PTHREAD_MUTEX_INITIALIZER;

static int hd_held;                  /* dlgpop.inc.c: the library froze the panel for a HiBy dialog */
static void cmd(char c)
{
    if (c == 'C' || c == 'R' || c == 'H') hd_held = 0;   /* the shell decides the panel again */
    if (write(fifo, &c, 1) != 1) lg("fifo: %s", strerror(errno));
}
#ifdef HM_MODEL_R1
/* R1: the panel is 480x800, not the shell's size: what is on screen is the shell's own image while
 * it holds the panel, else HiBy's last frame (both at the shell's size) */
static uint16_t *visible(void) { return st->capture ? fr0_shm : fr1; }
#else
static uint16_t *visible(void) { return fb + (size_t)st->yoffset * W; }
#endif
/* Rows [y0,y1) of HiBy's last frame (fr1) into the same rows of d, never half written: the library
 * writes frames[1] between odd/even fr1_seq (hm_shared.h). Copying the volume strip or the status
 * bar while it wrote left a torn strip on screen for a frame (fbrec 11-12). An older library keeps
 * fr1_seq at 0: plain copy. Waits at most ~10 ms (the library's copy takes 1-3 ms). */
static void fr1_copy(uint16_t *d, int y0, int y1)
{
    size_t off = (size_t)y0 * W, n = (size_t)(y1 - y0) * W * 2;
    for (int i = 0; i < 40; i++) {
        uint32_t q = st->fr1_seq;
        if (q & 1) { usleep(250); continue; }
        __sync_synchronize();
        memcpy(d + off, fr1 + off, n);
        __sync_synchronize();
        if (st->fr1_seq == q) return;
    }
    memcpy(d + off, fr1 + off, n);
}
/* Presentacion directa: con una app externa en pausa (SIGSTOP) la pantalla esta retenida para
 * ella y la libreria no presenta nada del shell; el shell escribe entonces en la pagina del fb
 * que esta en pantalla (la app cambia de pagina por su cuenta: se pregunta al driver). */
static int fb_fd = -1, present_direct;
static size_t fb_len;                /* smem_len: 2 bufers de fabrica, 3 o mas con el compositor */
static uint16_t *fb_shown(void)
{
    struct fb_var_screeninfo v;
    if (fb_fd < 0 || ioctl(fb_fd, FBIOGET_VSCREENINFO, &v) || ((size_t)v.yoffset + HM_PH) * HM_PW * 2 > fb_len) return fb;
    return fb + (size_t)v.yoffset * HM_PW;
}
/* the panel page on screen <-> an image of the shell's size (R3 II: a copy) */
#ifdef HM_MODEL_R1
#define fb_put(img) hm_up_frame((unsigned char *)fb_shown(), HM_PW * 2, (img))
#define fb_get(img) hm_down_frame((img), (const unsigned char *)fb_shown(), HM_PW * 2)
#else
#define fb_put(img) memcpy(fb_shown(), (img), HM_FRAME_BYTES)
#define fb_get(img) memcpy((img), fb_shown(), HM_FRAME_BYTES)
#endif

static int dirty_y0, dirty_y1;
static void lib_popup_force(void);   /* libpop.inc.c */
static int vl_in_effect(void); static void vl_key_event(int code), vl_tick(void), vl_init(void), vl_service(void);   /* vollimit.inc.c */
static void vl_wheel_key(int up), vl_wheel_tick(void);   /* vollimit.inc.c: la rueda no cambio el volumen */
static int sp_on;                  /* aviso del sistema en pantalla (syspop.inc.c) */   /* presentacion parcial: solo estas filas cambiaron */
static void present(void);
static void syspop_tick(void);
static void sync_tick(void);         /* ByOS Sync: control pipe of hibysync (sync.inc.c) */
static int oom_adj_pid(int pid);
static void syspop_after_present(void);
/* pildora de volumen (mas abajo): se mueve desde read_pkt y se pinta encima en present() */
static int hud_active, hud_in;
/* inside Tidal or Qobuz (HiBy's own apps), from the ByOS icon until the home screen: ByOS keeps
 * out of them for now (owner 13-11: "leave them as the originals"): every touch straight to the
 * app (only the bottom-edge home swipe stays, to leave), no home bar drawn over. The keyboard is
 * still ByOS's (owner 15-12): the theme makes HiBy's T9 invisible, so it is the only one there is */
static int stream_orig;
static void hud_after_present(void);
static int syspop_owns_frame(void), hud_owns_frame(void);   /* present(): el aviso o la pildora componen el fotograma entero */
static void hud_key(int code);
static int hud_step(void);
static int hud_update(int present_it);
struct pkt;
static int syspop_touch(const struct pkt *p);
static void pw_frame_cap(void);
static void cc_open(int start_y);
static int cc_conf_line(char *rest);
static void lcd_boost(void);
static int hz_hold;
static void cc_conf_save(FILE *f);
static int widgets_on;
static void widgets_draw(uint16_t *d, int ox);
static int wg_conf_line(char *rest);
static void wg_conf_save(FILE *f);
static void present_rows(int y0, int y1) { dirty_y0 = y0 < 0 ? 0 : y0; dirty_y1 = y1 > H ? H : y1; present(); }
/* Perfil generico por rafaga de fotogramas (solo si existe /tmp/hibymod/perf al arrancar):
 * dibujo = tiempo entre el final de un present y el siguiente (lo que tarda el shell en
 * componer), espera = lo que present() espera al panel. Una linea por animacion/gesto. */
static int perf_on;
static struct { double last_end, t0, draw, dmax, wait, first; int n, rows; } pf;
static void perf_flush(void)
{
    /* el primer intervalo va aparte: tras el fotograma del toque incluye lo que el dedo
     * sigue apoyado y la preparacion de la animacion */
    if (pf.n >= 3) lg("perf: t0 %.0f %d fot en %.0f ms, dibujo media %.1f max %.1f ms, espera %.1f ms, filas %d, primero %.1f ms",
                      pf.t0, pf.n, pf.last_end - pf.t0, pf.n > 2 ? pf.draw / (pf.n - 2) : 0, pf.dmax, pf.wait / pf.n, pf.rows / pf.n, pf.first);
    pf.n = 0; pf.draw = pf.dmax = pf.wait = pf.first = 0; pf.rows = 0;
}
static void perf_frame(double t_in, double t_out, int rows)
{
    double d = t_in - pf.last_end;
    if (!pf.n || d > 120) { perf_flush(); pf.t0 = t_in; }
    else if (pf.n == 1) pf.first = d;
    else { pf.draw += d; if (d > pf.dmax) pf.dmax = d; }
    pf.n++; pf.wait += t_out - t_in; pf.rows += rows; pf.last_end = t_out;
}
/* presenta frames[0] y espera a que el panel lo tenga */
/* Barra de estado del color de la app (como iOS): las apps de ByOS copian la barra del
 * reproductor (negra con iconos claros). Al presentar, si la franja es de ese tipo, se recompone
 * sobre el color de la app justo debajo (fila 30, por columna); con fondo claro, iconos negros.
 * Solo en la copia que va al panel: el fr0 de la app no se toca. Franjas que no son "negro con
 * iconos" (inicio, Centro de control, pantallas con su propia barra) se dejan como estan. */
/* Barra de inicio en las apps de ByOS (como iOS): sube y aparece al abrir una app, baja y se
 * desvanece al salir (o al empezar un gesto / abrir el Centro de control). Se pinta en present(),
 * encima de lo que presente la app; la app no la dibuja. hb_apps: apps propias abiertas
 * (launch_app); hb_block: gesto o panel del sistema en curso. */
static int hb_apps, hb_block; static double hb_k, hb_lt, hb_after;
static void homebar_layer(uint16_t *shm_dst, const uint16_t *src, int *dy0, int *dy1);
static int homebar_moving(void);
static void statusbar_tint(uint16_t *d)
{
    int dark = 0;
    for (int y = 2; y < HM_SB_H; y += 3) for (int x = 1; x < W; x += 5) { uint16_t q = d[y * W + x]; if ((q >> 11) < 2 && ((q >> 5) & 63) < 4 && (q & 31) < 2) dark++; }
    if (dark < 10 * 64 * 80 / 100) return;                      /* no es la barra negra del reproductor */
    const uint16_t *ref = d + (HM_SB_H + 1) * W;
    int lum = 0; for (int x = 0; x < W; x += 8) { uint16_t q = ref[x]; lum += (q >> 11) * 2 + ((q >> 5) & 63) + (q & 31) * 2 / 2; }
    lum /= W / 8;                                               /* ~0..157 */
    int any = 0; for (int x = 0; x < W; x += 8) if (ref[x] > 0x0841) { any = 1; break; }
    if (!any) return;                                           /* la app tambien es negra: nada que hacer */
    int light = lum > 90;
    for (int y = 0; y < HM_SB_H; y++) {
        uint16_t *row = d + y * W;
        for (int x = 0; x < W; x++) {
            uint16_t q = row[x], bg = ref[x];
            unsigned r = q >> 11, g = (q >> 5) & 63, bb = q & 31;
            unsigned al = r * 2 > g ? r * 2 : g; if (bb * 2 > al) al = bb * 2;   /* 0..63: cobertura del icono */
            if (!al) { row[x] = bg; continue; }
            uint16_t fg = light ? 0 : q;                       /* fondo claro: iconos negros */
            unsigned na = 63 - al;
            if (light) { row[x] = (uint16_t)((((bg >> 11) * na / 63) << 11) | ((((bg >> 5) & 63) * na / 63) << 5) | ((bg & 31) * na / 63)); continue; }
            unsigned br = (bg >> 11) * na / 63 + (fg >> 11), bgc = ((bg >> 5) & 63) * na / 63 + ((fg >> 5) & 63), b2 = (bg & 31) * na / 63 + (fg & 31);
            if (br > 31) br = 31; if (bgc > 63) bgc = 63; if (b2 > 31) b2 = 31;
            row[x] = (uint16_t)(br << 11 | bgc << 5 | b2);
        }
    }
}
/* ------------------------------------------------------------------ barra de estado viva
 * 19-12 (owner, 1.2.5: the volume number in the bar stayed old inside apps). The apps take
 * HiBy's bar (rows 0-29 of fr1) only when they redraw: as a plain copy (most of them; present()
 * then tints it, statusbar_tint) or processed (Music's coverage recovery mu_statusbar, the Control
 * Centre's blend over its blur; Now Playing's blend is redone by nu_poll, the home screen by the
 * main loop). Now one routine keeps every ByOS screen's bar live without redrawing the app:
 *   - sbl_sample(): at most every 150 ms, and only after the library wrote a new HiBy frame
 *     (fr1_seq), copies fr1's bar (never half written: fr1_copy) and hashes it. A real bar
 *     (has_statusbar) that differs from the last one is the current bar; the last SBL_RING bar
 *     hashes are kept;
 *   - a screen whose rows 0-29 hash to one of those older bars shows a plain copy of an old bar:
 *     it gets the current one. A processed bar is recognised by its own output: the function that
 *     made it records (sbl_note) the hash of what it wrote and the bar it read; if the screen
 *     still shows that output, made from an older bar, the same function runs again on it;
 *   - sbl_tick() (read_pkt's waits: inside every app) does that on the screen and presents rows
 *     0-30 only; present() does it on every frame that includes the bar, so an app that redraws
 *     from a page cached with the old bar still shows the new one.
 * Anything else in rows 0-29 (a dimmed sheet, a header of the app's own) matches nothing and is
 * never touched. Cost: one 19 KB hash per HiBy frame (at most ~7 per second) and per presented bar. */
#define SBL_RING 6
static uint16_t sbl_bar[HM_SB_H * W];                 /* HiBy's current bar (copy) */
static uint32_t sbl_cur, sbl_old[SBL_RING], sbl_gen; static int sbl_have, sbl_oi;
static struct { uint32_t out, src; void (*fn)(uint16_t *); } sbl_fx[SBL_RING]; static int sbl_fi;
static int has_statusbar(const uint16_t *img);
static int hud_cap;                              /* 1: capturamos una pantalla de HiBy para la pildora */
static uint32_t sbl_hash(const uint16_t *d)
{
    const uint32_t *w = (const uint32_t *)(const void *)d; uint32_t h = 2166136261u;
    for (int i = 0; i < HM_SB_H * W / 2; i++) h = (h ^ w[i]) * 16777619u;
    return h | 1;                                    /* 0 = nothing recorded */
}
static void sbl_sample(void)
{
    static double next; static uint32_t seq_seen = 0xffffffffu;
    double t = now_ms();
    if (!st || t < next) return;
    next = t + 150;
    uint32_t q = st->fr1_seq;
    if (q && q == seq_seen) return;                  /* no HiBy frame since the last look */
    seq_seen = q;
    static uint16_t tmp[HM_SB_H * W];
    fr1_copy(tmp, 0, HM_SB_H);
    if (!has_statusbar(tmp)) return;                 /* HiBy shows a page without its bar */
    uint32_t h = sbl_hash(tmp);
    if (sbl_have && h == sbl_cur) return;
    if (sbl_have) { sbl_old[sbl_oi] = sbl_cur; sbl_oi = (sbl_oi + 1) % SBL_RING; }
    memcpy(sbl_bar, tmp, sizeof sbl_bar); sbl_cur = h; sbl_have = 1; sbl_gen++;
}
/* the function that made d's bar from fr1 (processed bars) */
static void sbl_note(void (*fn)(uint16_t *), const uint16_t *d)
{
    uint32_t h = sbl_hash(d);
    for (int i = 0; i < SBL_RING; i++) if (sbl_fx[i].fn == fn && sbl_fx[i].out == h) { sbl_fx[i].src = sbl_cur; return; }
    sbl_fx[sbl_fi].out = h; sbl_fx[sbl_fi].src = sbl_cur; sbl_fx[sbl_fi].fn = fn; sbl_fi = (sbl_fi + 1) % SBL_RING;
}
/* d (rows 0-29) shows an older HiBy bar, plain or processed: bring it up to date. 1 if changed */
static int sbl_rebind(uint16_t *d)
{
    if (!sbl_have) return 0;
    uint32_t h = sbl_hash(d);
    if (h == sbl_cur) return 0;
    for (int i = 0; i < SBL_RING; i++) if (sbl_old[i] == h) { memcpy(d, sbl_bar, sizeof sbl_bar); return 1; }
    for (int i = 0; i < SBL_RING; i++)
        if (sbl_fx[i].fn && sbl_fx[i].out == h && sbl_fx[i].src != sbl_cur) { void (*fn)(uint16_t *) = sbl_fx[i].fn; fn(d); return 1; }
    return 0;
}
static void present_rows(int y0, int y1);
/* inside the apps (read_pkt's waits): the visible screen follows HiBy's bar */
static void sbl_tick(void)
{
    static uint32_t gen_done;
    sbl_sample();
    if (sbl_gen == gen_done) return;
    if (!st->capture || st->held || present_direct || sp_on || hud_cap) return;   /* not ours, or composed by a card */
    gen_done = sbl_gen;
    /* with the volume pill up (the wheel just changed the volume) its next frame is made from fr0
     * (hud_frame): it carries the new bar by itself */
    if (sbl_rebind(fr0) && !hud_active) present_rows(0, HM_SB_H);
}
static void present(void)
{
    if (present_direct) {
        fb_put(fr0);
        dirty_y0 = dirty_y1 = 0; st->shell_beat++;
        msleep(12);                                  /* ritmo de unos 60 Hz */
        return;
    }
    pw_frame_cap();
    uint32_t p = st->presents; double t = now_ms();
    int prow = dirty_y1 > dirty_y0 ? dirty_y1 - dirty_y0 : H;
    st->shell_beat++;
    /* con un aviso o la pildora encima, el fotograma lo compone entero su gancho: publicar antes
     * la imagen cruda de la app (o solo sus filas sucias sobre el compuesto) dejaba salir un
     * fotograma sin la tarjeta o mezclado (soak 12-11, aviso de la biblioteca) */
    if (syspop_owns_frame() || hud_owns_frame()) {
        dirty_y0 = dirty_y1 = 0;
        cmd('P');
        while (st->presents == p && now_ms() - t < 80) msleep(1);
        if (perf_on) perf_frame(t, now_ms(), prow);
        return;
    }
    /* a bar copied (or processed) from an older HiBy bar, e.g. from a page the app cached: the
     * current one (sbl_rebind); then the bar's rows go to the panel whole */
    if ((dirty_y1 <= dirty_y0 || dirty_y0 < HM_SB_H) && sbl_rebind(fr0) && dirty_y1 > dirty_y0) { dirty_y0 = 0; if (dirty_y1 < HM_SB_H) dirty_y1 = HM_SB_H; }
    st->fr0_seq++;                                   /* impar: copiando */
    __sync_synchronize();
    if (dirty_y1 > dirty_y0) memcpy(fr0_shm + dirty_y0 * W, fr0 + dirty_y0 * W, (dirty_y1 - dirty_y0) * W * 2);
    else memcpy(fr0_shm, fr0, HM_FRAME_BYTES);
    if (dirty_y1 <= dirty_y0 || dirty_y0 < HM_SB_H + 1) statusbar_tint(fr0_shm);   /* barra del color de la app */
    homebar_layer(fr0_shm, fr0, &dirty_y0, &dirty_y1);                    /* barra de inicio de las apps */
    st->dirty_y0 = dirty_y0; st->dirty_y1 = dirty_y1;
    __sync_synchronize();
    st->fr0_seq++;                                   /* par: lista */
    syspop_after_present();                          /* aviso del sistema encima (syspop.inc.c) */
    hud_after_present();                             /* pildora de volumen encima */
    dirty_y0 = dirty_y1 = 0;                         /* la siguiente, completa salvo que se diga */
    cmd('P');
    while (st->presents == p && now_ms() - t < 80) msleep(1);
    if (perf_on) perf_frame(t, now_ms(), prow);
}

/* ------------------------------------------------------------------ entrada al reproductor */
static double hiby_touch_ms;   /* ultimo toque (reenviado o sintetico) que se mando a HiBy */
static void inj(const struct input_event *e, int n)
{
    pthread_mutex_lock(&sock_mu);
    if (sock >= 0 && write(sock, e, n * sizeof *e) < 0) lg("socket: %s", strerror(errno));
    pthread_mutex_unlock(&sock_mu);
}
static int mkev(struct input_event *e, int type, int code, int value)
{
    memset(e, 0, sizeof *e); e->type = type; e->code = code; e->value = value; return 1;
}
/* Toques que ByOS se queda (inicio, gestos, apps propias) no llegan al reproductor, y su
 * bloqueo automatico los contaba como inactividad: apagaba la pantalla a los 30 s aunque se
 * estuviera usando. Como mucho un aviso cada 2 s.
 * 18-12: el SYN_REPORT suelto de antes no llegaba nunca: el nucleo (4.4 input.c, input_handle_event)
 * descarta un SYN_REPORT sin eventos delante, asi que el reproductor no leia nada (medido en la VM:
 * 0 eventos en su "goodix-ts" virtual y pantalla apagada a los 30 s tocando). Ahora va un ABS_X que
 * cambia (0/1) + SYN_REPORT: la tactil real no tiene ABS_X (solo ABS_MT_*; la libreria lo declara en
 * el uinput porque copia los ejes), asi que no es un toque ni mueve nada, pero llega y el bloqueo
 * automatico lo cuenta (VM: apagado 32 s despues del aviso, no 30 s despues del ultimo toque real).
 * 18-12 (2): pero un ABS_X es un dato de posicion: cerca de un toque que ByOS manda a HiBy (Cancelar
 * de un dialogo de HiBy desde la hoja de ByOS) HiBy dejaba de aceptar ese toque (VM: 0 de 5). Un
 * EV_MSC/MSC_TIMESTAMP sin posicion llega pero el bloqueo automatico no lo cuenta (VM: apagado a los
 * 14 s tocando), asi que sigue siendo ABS_X, lejos de esos toques: nunca en los 2 s siguientes a un
 * toque mandado a HiBy (ese ya cuenta como actividad) y, por poke_service, 1,5 s despues del
 * levantar y solo si entretanto no se ha mandado nada a HiBy. */
/* Auto-Lock activity with a v10 library ('A', hibymod_disp.c al_kick: the player's own
 * user_activity(), no input event at all; st->caps says so, an older library leaves it 0).
 * 19-12 (owner, 1.2.5: the panel still went off while using ByOS): the notice used to come only
 * from poke_service(): 1.5 s after a lift, only with st->capture && !st->held (never in a Store
 * app, which runs under 'H'), never during a long press or a long drag, and dropped whenever
 * anything had been sent to HiBy since the lift (hiby_touch_ms: the main loop relays lifts with
 * fwd(), the hidden navigation taps HiBy's pages). Those rules only exist because the old notice
 * was a position event; 'A' is a function call, so now EVERY touch packet ByOS reads (read_pkt,
 * the cards of syspop) and a finger held still lead to an 'A', at most one every 2 s, plus one
 * trailing 'A' 2 s after the last one when touches were skipped in between (the idle counter then
 * starts at the last touch, not up to 2 s before it). Debug: /usr/data/hibymod/debug_al exists ->
 * one shell.log line per 'A' sent and per decision to send none ("al: ..."). */
#define AL_GAP_MS 2000
static double al_sent_t, al_skip_t; static unsigned al_skips; static int al_owed;
static int al_dbg(void)
{
    static double t_chk = -1e9; static int on; double t = now_ms();
    if (t - t_chk > 3000) { t_chk = t; on = !access("/usr/data/hibymod/debug_al", F_OK); }
    return on;
}
static int al_cap(void) { return st && (st->caps & HM_CAP_ACTIVITY); }
static void al_send(const char *why)
{
    double t = now_ms();
    cmd('A');
    if (al_dbg()) lg("al: A sent (%s; %.0f ms since the last; capture %u held %u; %u packets inside the 2 s gap)",
                     why, al_sent_t ? t - al_sent_t : -1, st->capture, st->held, al_skips);
    al_sent_t = t; al_skips = 0; al_owed = 0;
}
/* a touch (or a finger held down) the user made: 'A' now, or owed at the end of the 2 s gap */
static void user_activity(const char *why)
{
    if (!al_cap()) return;                            /* older library: poke_service's notice */
    double t = now_ms();
    if (t - al_sent_t >= AL_GAP_MS) { al_send(why); return; }
    al_skips++; al_owed = 1; al_skip_t = t;
}
/* idle points (read_pkt's waits, the main loop): the owed trailing 'A' */
static void al_tick(void)
{
    if (al_owed && now_ms() - al_sent_t >= AL_GAP_MS) al_send(al_skip_t ? "trailing: last touch inside the gap" : "trailing");
}
static void player_poke(void)
{
    /* ByOS Sync's dialogs (and any other caller without a touch): the same 'A' */
    if (al_cap()) { user_activity("ByOS Sync"); return; }
    static double last; static int v; double t = now_ms();
    if (t - last < 2000 || t - hiby_touch_ms < 2000) {
        if (al_dbg()) lg("al: no notice (old library, ABS_X): %s", t - last < 2000 ? "one sent < 2 s ago" : "a touch went to HiBy < 2 s ago");
        return;
    }
    last = t;
    if (al_dbg()) lg("al: ABS_X notice sent (old library without 'A')");
#ifdef HM_MODEL_R1
    /* R1 without it (another player build): no fallback. Its Auto-Lock counts no input event that
     * leaves touches alone (VM: ABS_MISC, ABS_MT_PRESSURE, a lone SYN_MT_REPORT, EV_MSC/
     * MSC_TIMESTAMP) and ABS_X would make the clone a single-touch screen */
    (void)v;
#else
    struct input_event e[2]; mkev(&e[0], EV_ABS, ABS_X, v ^= 1); mkev(&e[1], EV_SYN, SYN_REPORT, 0); inj(e, 2);
#endif
}
static void inj_contact(int x, int y, int down)
{
    hiby_touch_ms = now_ms();
#ifdef HM_MODEL_R1
    struct input_event e[10]; int n = 0;
    n += mkev(&e[n], EV_ABS, ABS_MT_PRESSURE, 64);     /* hyn_ts reports a pressure with every point */
#else
    struct input_event e[9]; int n = 0;
#endif
    if (down) n += mkev(&e[n], EV_KEY, BTN_TOUCH, 1);
    n += mkev(&e[n], EV_ABS, ABS_MT_TOUCH_MAJOR, 22);
    n += mkev(&e[n], EV_ABS, ABS_MT_WIDTH_MAJOR, 22);
    n += mkev(&e[n], EV_ABS, ABS_MT_POSITION_X, TS_OUT(x));
    n += mkev(&e[n], EV_ABS, ABS_MT_POSITION_Y, TS_OUT(y));
    n += mkev(&e[n], EV_ABS, ABS_MT_TRACKING_ID, 0);
    n += mkev(&e[n], EV_SYN, SYN_MT_REPORT, 0);
    n += mkev(&e[n], EV_SYN, SYN_REPORT, 0);
    inj(e, n);
}
static void inj_up(void)
{
    hiby_touch_ms = now_ms();
    struct input_event e[3]; int n = 0;
    n += mkev(&e[n], EV_KEY, BTN_TOUCH, 0);
    n += mkev(&e[n], EV_SYN, SYN_MT_REPORT, 0);
    n += mkev(&e[n], EV_SYN, SYN_REPORT, 0);
    inj(e, n);
}
static void inj_tap(int x, int y) { inj_contact(x, y, 1); msleep(40); inj_contact(x, y, 0); msleep(30); inj_up(); }
static void inj_swipe(int x1, int y1, int x2, int y2, int steps, int ms)
{
    inj_contact(x1, y1, 1);
    for (int i = 1; i <= steps; i++) { msleep(ms / steps); inj_contact(x1 + (x2 - x1) * i / steps, y1 + (y2 - y1) * i / steps, 0); }
    msleep(15); inj_up();
}

/* ------------------------------------------------------------------ imagenes */
static inline int lum(uint16_t p) { return ((p >> 11) * 8 * 3 + ((p >> 5) & 63) * 4 * 6 + (p & 31) * 8) / 10; }
/* k 0..32: cada canal * k / 32 (truncado). Los tres canales se separan en una palabra de 32
 * bits (g arriba, r y b abajo con huecos) y se multiplican de una vez: un solo producto en
 * vez de tres, mismo resultado bit a bit. Es lo mas usado en las animaciones (fondos). */
static inline uint16_t dim565(uint16_t p, int k)
{
    uint32_t x = ((uint32_t)p | (uint32_t)p << 16) & 0x07E0F81Fu;
    x = (x * (uint32_t)k >> 5) & 0x07E0F81Fu;
    return (uint16_t)(x | x >> 16);
}
/* n pixeles de src oscurecidos en dst (k >= 32: copia; puede ser dst == src) */
static void dim_buf(uint16_t *dst, const uint16_t *src, int n, int k)
{
    if (k >= 32) { if (dst != src) memcpy(dst, src, (size_t)n * 2); return; }
    if (k <= 0) { memset(dst, 0, (size_t)n * 2); return; }
    for (int i = 0; i < n; i++) dst[i] = dim565(src[i], k);
}
static inline uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }

/* firma de la pantalla de inicio (puntos x y r g b tolerancia) */
static int home_sig[8][6], home_sig_n;
static int sig_discarded;            /* load_home_sig dropped a black signature (see is_home) */
static void load_home_sig(void)
{
    /* firma del espejo cargado por HiBy en este arranque (ver mirror_sig_write) */
    char bid[64] = "", line[80] = "";
    { int fb = open("/proc/sys/kernel/random/boot_id", O_RDONLY); if (fb >= 0) { int k = read(fb, bid, sizeof bid - 1); if (k > 0) bid[k] = 0; close(fb); } }
    for (char *c = bid; *c; c++) if (*c == '\n') *c = 0;
    FILE *nx = fopen(ASSETS "/mirror.next.sig", "r");
    if (nx) {
        if (fgets(line, sizeof line, nx)) { for (char *c = line; *c; c++) if (*c == '\n') *c = 0; }
        fclose(nx);
        if (strcmp(line, bid)) rename(ASSETS "/mirror.next.sig", ASSETS "/mirror.sig");   /* de un arranque anterior */
    }
    FILE *f = fopen(ASSETS "/mirror.sig", "r");
    if (f) { if (!fgets(line, sizeof line, f)) { fclose(f); f = 0; } }
    int mirror = f != 0;
    if (!f) f = fopen(ASSETS "/home.sig", "r");
    if (!f) return;
    while (home_sig_n < 8 && fscanf(f, "%d %d %d %d %d %d", &home_sig[home_sig_n][0], &home_sig[home_sig_n][1],
               &home_sig[home_sig_n][2], &home_sig[home_sig_n][3], &home_sig[home_sig_n][4], &home_sig[home_sig_n][5]) == 6)
        home_sig_n++;
    fclose(f);
    /* Hasta 232b213 la firma del espejo se tomaba de una imagen ya soltada (paginas a cero): queda
     * guardada con todos los puntos en negro, sobrevive a la actualizacion (es estado del usuario)
     * y ByOS ya no reconoce el inicio de HiBy (VM, actualizacion desde 1.2.3). Una firma asi no
     * vale: se borra y se usa la de serie; la buena se vuelve a tomar en este arranque. */
    if (mirror && home_sig_n) {
        int dark = 1;
        for (int i = 0; i < home_sig_n; i++) if (home_sig[i][2] || home_sig[i][3] || home_sig[i][4]) dark = 0;
        if (dark) {
            lg("firma del inicio en negro (de una version anterior): se descarta");
            unlink(ASSETS "/mirror.sig");
            sig_discarded = 1;
            home_sig_n = 0;
            if ((f = fopen(ASSETS "/home.sig", "r"))) {
                while (home_sig_n < 8 && fscanf(f, "%d %d %d %d %d %d", &home_sig[home_sig_n][0], &home_sig[home_sig_n][1],
                           &home_sig[home_sig_n][2], &home_sig[home_sig_n][3], &home_sig[home_sig_n][4], &home_sig[home_sig_n][5]) == 6)
                    home_sig_n++;
                fclose(f);
            }
        }
    }
}
/* is_home sin los puntos de la firma que caen en filas < ymin (la franja de volumen de HiBy) */
static int is_home_below(const uint16_t *img, int ymin)
{
    int n = 0;
    for (int i = 0; i < home_sig_n; i++) {
        if (home_sig[i][1] < ymin) continue;
        uint16_t p = img[home_sig[i][1] * W + home_sig[i][0]];
        int r = (p >> 11) * 255 / 31, g = ((p >> 5) & 63) * 255 / 63, b = (p & 31) * 255 / 31, t = home_sig[i][5];
        if (abs(r - home_sig[i][2]) > t || abs(g - home_sig[i][3]) > t || abs(b - home_sig[i][4]) > t) return 0;
        n++;
    }
    return n >= 3;
}
static int sig_match(const uint16_t *img, int pts[][6], int n)
{
    if (!n) return 0;
    for (int i = 0; i < n; i++) {
        uint16_t p = img[pts[i][1] * W + pts[i][0]];
        int r = (p >> 11) * 255 / 31, g = ((p >> 5) & 63) * 255 / 63, b = (p & 31) * 255 / 31, t = pts[i][5];
        if (abs(r - pts[i][2]) > t || abs(g - pts[i][3]) > t || abs(b - pts[i][4]) > t) return 0;
    }
    return 1;
}
/* After a black signature was discarded (load_home_sig) the shell samples a new one during this
 * start (mirror.next.sig, normally used from the next start on). On a real R3 II updated from
 * 1.2.3 that meant one start with HiBy's home not recognised (no ByOS launcher) although the new
 * sample matched the screen exactly. So, only in that case, the new sample is adopted as soon as
 * it exists AND matches what is on screen (sig_discarded is set by load_home_sig). */
static int is_home(const uint16_t *img)
{
    if (sig_match(img, home_sig, home_sig_n)) return 1;
    if (!sig_discarded) return 0;
    static int cand[8][6], cand_n; static double cand_t;
    double t = now_ms();
    if (!cand_n && t - cand_t > 2000) {
        cand_t = t;
        FILE *f = fopen(ASSETS "/mirror.next.sig", "r");
        char line[80];
        if (f && fgets(line, sizeof line, f))
            while (cand_n < 8 && fscanf(f, "%d %d %d %d %d %d", &cand[cand_n][0], &cand[cand_n][1], &cand[cand_n][2],
                       &cand[cand_n][3], &cand[cand_n][4], &cand[cand_n][5]) == 6) cand_n++;
        if (f) fclose(f);
        if (cand_n < 3) cand_n = 0;
    }
    if (!cand_n || !sig_match(img, cand, cand_n)) return 0;
    memcpy(home_sig, cand, sizeof cand); home_sig_n = cand_n; sig_discarded = 0;
    rename(ASSETS "/mirror.next.sig", ASSETS "/mirror.sig");
    lg("firma del inicio tomada en este arranque (%d puntos): coincide con la pantalla", cand_n);
    return 1;
}
/* la barra de estado siempre tiene el icono de bateria arriba a la derecha */
/* Stock UI geometry, in the shell's (logical) pixels. R3 II: the stock UI is the screen.
 * HiBy R1 V2.0 (-DHM_MODEL_R1, dark theme2, measured on its 480x800 screens at 1/1.5): 50-px
 * status bar (33 rows here), back arrow at (30,59) on pages and (21,25) on Now Playing, the
 * confirm dialog's buttons fill the bottom (rows 473-533, Cancel 0x73AE, OK 0x04FE). */
#ifdef HM_MODEL_R1
#define SK_BATT_X0 296
#define SK_BATT_Y0 10
#define SK_BATT_Y1 30
#define SK_BATT_MIN 20
#define SK_PLANE_Y 487
#define SK_MODAL_Y0 483
#define SK_MODAL_Y1 513
#define SK_MODAL_GREY 0x73AE
#define SK_MODAL_DK { {20, 90}, {300, 90}, {20, 400}, {300, 400}, {160, 450} }
#define SK_BACK_X 30
#define SK_BACK_Y 59
#define SK_PLANE_BACK_X 21
#define SK_PLANE_BACK_Y 25
#define SK_LOGIN_CANCEL_X 87       /* "Cancel" of the stock login page (is_stock_login) */
#define SK_LOGIN_CANCEL_Y 186
#else
#define SK_BATT_X0 286
#define SK_BATT_Y0 8
#define SK_BATT_Y1 22
#define SK_BATT_MIN 12
#define SK_PLANE_Y 440
#define SK_MODAL_Y0 424
#define SK_MODAL_Y1 452
#define SK_MODAL_GREY 0x18E3
#define SK_MODAL_DK { {20, 90}, {300, 90}, {20, 330}, {300, 330}, {160, 370} }
#define SK_BACK_X 22
#define SK_BACK_Y 48
#define SK_PLANE_BACK_X 22
#define SK_PLANE_BACK_Y 48
#define SK_LOGIN_CANCEL_X 80
#define SK_LOGIN_CANCEL_Y 165
#endif
static int has_statusbar(const uint16_t *img)
{
    int bright = 0;
    for (int y = SK_BATT_Y0; y < SK_BATT_Y1; y++) for (int x = SK_BATT_X0; x < 318; x++) if (lum(img[y * W + x]) > 150) bright++;
#ifdef HM_MODEL_R1
    /* R1 V2.0 draws the low battery icon (5 %, VM) as a red frame (luma 77) with a thin white
     * line: 8 bright pixels, so every stock screen lost its status bar (no back, no dialogs, the
     * pull-down not seen) below ~10 %. Its red pixels count too (55 in the box at 5 %). */
    for (int y = SK_BATT_Y0; y < SK_BATT_Y1; y++) for (int x = SK_BATT_X0; x < 318; x++) {
        uint16_t p = img[y * W + x]; if ((p >> 11) >= 26 && ((p >> 5) & 63) < 20 && (p & 31) < 10) bright++;
    }
#endif
    return bright > SK_BATT_MIN;
}
/* Now Playing: sin barra de estado y con el boton circular blanco de reproducir/pausa */
static int is_plane(const uint16_t *img)
{
    if (has_statusbar(img)) return 0;
    int white = 0;
    static const int pts[][2] = { {140, SK_PLANE_Y}, {180, SK_PLANE_Y}, {160, SK_PLANE_Y - 20}, {160, SK_PLANE_Y + 20} };
    for (int i = 0; i < 4; i++) if (lum(img[pts[i][1] * W + pts[i][0]]) > 200) white++;
    return white >= 3;
}
/* Dialogo de confirmacion de HiBy (dialog/confirm.dlg y volume_long_time_high.dlg: el aviso
 * de volumen alto de la UE, borrar, restaurar...): pantalla negra bajo la barra de estado y
 * abajo (y 416-480) Cancelar gris 0x1C1C1E a la izquierda y OK azul 0x009FF6 a la derecha.
 * Se mira el borde de cada boton (lejos del texto) y el cuerpo bajo la franja de volumen. */
static int px_near(uint16_t p, uint16_t q)
{
    return abs((p >> 11) - (q >> 11)) <= 2 && abs(((p >> 5) & 63) - ((q >> 5) & 63)) <= 3 && abs((p & 31) - (q & 31)) <= 2;
}
static int is_hiby_modal(const uint16_t *img)
{
    if (!px_near(img[SK_MODAL_Y0 * W + 308], 0x04FE) || !px_near(img[SK_MODAL_Y0 * W + 12], SK_MODAL_GREY)) return 0;
    if (!px_near(img[SK_MODAL_Y1 * W + 300], 0x04FE) || !px_near(img[SK_MODAL_Y1 * W + 20], SK_MODAL_GREY)) return 0;
    static const int dk[][2] = SK_MODAL_DK;
    for (int i = 0; i < 5; i++) if (lum(img[dk[i][1] * W + dk[i][0]]) > 24) return 0;
    return has_statusbar(img);
}

/* centro de control: asa clara abajo en el centro y oscuro a los lados */
static int is_cc(const uint16_t *img)
{
#ifdef HM_MODEL_R1
    /* R1 V2.0's pull-down (hiby_pull_down_menu.view) has no handle: two rounded cards 0x18C3
     * (logical x 13-305: toggles + brightness y 39-225, music y 242-486) on black, black gap at
     * y 226-241 and black below 487, its own status bar on top. A swipe up from the bottom edge
     * closes it (VM), so the bottom gesture stays HiBy's while it is open, as on the R3 II. */
    static const int card[][2] = { {30, 45}, {30, 130}, {30, 215}, {290, 45}, {290, 130}, {30, 250}, {30, 370}, {30, 478}, {290, 300}, {290, 478} };
    static const int dark[][2] = { {160, 233}, {160, 505}, {5, 300}, {314, 130} };
    for (unsigned i = 0; i < sizeof card / sizeof *card; i++) if (!px_near(img[card[i][1] * W + card[i][0]], 0x18C3)) return 0;
    for (unsigned i = 0; i < sizeof dark / sizeof *dark; i++) if (lum(img[dark[i][1] * W + dark[i][0]]) > 8) return 0;
    return has_statusbar(img);
#endif
    int c = 0, s = 0;
    for (int x = 140; x < 180; x++) if (lum(img[460 * W + x]) > 70) c++;
    for (int x = 40; x < 80; x++) if (lum(img[460 * W + x]) > 70) s++;
    return c > 25 && s < 5 && has_statusbar(img);
}

/* pagina de inicio de sesion de fabrica con su teclado T9 (Qobuz sin sesion: es la raiz de la
 * app y no tiene flecha de atras; se sale con "Cancel", que lleva a "Stream media") */
static int is_stock_login(const uint16_t *img)
{
#ifdef HM_MODEL_R1
    /* R1 V2.0: Qobuz without a session opens hiby_tidal_login.view (VM, Wi-Fi state faked):
     * user and password fields 0x2104 (logical x 47-272, y 95-123 / 127-155, black gap at 124),
     * Cancel / Connect at y 186, its T9 below (keys 0x18E4 from y 277). It has a back arrow, but
     * Cancel is what leaves it (to Stream media), as on the R3 II. Fields: their right end (no
     * text); keys: away from the labels (0x0001 = a ByOS theme's invisible key, hibykb.inc.c). */
    static const int lbox[][2] = { {268, 100}, {268, 150}, {240, 100}, {160, 282}, {8, 350}, {312, 380}, {160, 522} };
    for (unsigned i = 0; i < sizeof lbox / sizeof *lbox; i++) {
        uint16_t px = img[lbox[i][1] * W + lbox[i][0]]; int l = lum(px);
        if (i >= 3 && px == 0x0001) continue;
        if (l < 15 || l > 40) return 0;
    }
    return lum(img[125 * W + 160]) < 8 && lum(img[250 * W + 5]) < 8 && lum(img[240 * W + 240]) < 8 && has_statusbar(img);
#endif
    static const int box[][2] = { {54, 66}, {262, 66}, {54, 123}, {262, 123}, {262, 87}, {160, 236}, {8, 300}, {312, 340}, {160, 440} };   /* fondo de las casillas (sin texto) y teclas */
    /* los 4 ultimos son teclas de su T9: con el tema de ByOS son invisibles (0x0001 exacto, ver
     * hibykb.inc.c); sin aceptarlo, el gesto de inicio no podia salir de esta pantalla */
    for (unsigned i = 0; i < sizeof box / sizeof *box; i++) {
        uint16_t px = img[box[i][1] * W + box[i][0]]; int l = lum(px);
        if (i >= 5 && px == 0x0001) continue;
        if (l < 15 || l > 40) return 0;
    }
    return lum(img[200 * W + 5]) < 8 && lum(img[165 * W + 240]) < 8 && has_statusbar(img);
}

/* ------------------------------------------------------------------ capas (sprites) */
struct sprite { int w, h; uint16_t *rgb; uint8_t *a; };
static struct sprite spr_chev, spr_bar;   /* flecha de musica (inicio) y barra de inicio (apps) */
static int load_sprite(const char *name, struct sprite *s)
{
    char p[128]; snprintf(p, sizeof p, ASSETS "/%s.ov", name);
    FILE *f = fopen(p, "rb");
    if (!f) { lg("falta %s", p); return 0; }
    char mg[4]; uint16_t wh[2];
    if (fread(mg, 1, 4, f) != 4 || memcmp(mg, "HMOV", 4) || fread(wh, 2, 2, f) != 2 || wh[0] * wh[1] > HM_OV_MAX) { fclose(f); return 0; }
    s->w = wh[0]; s->h = wh[1];
    s->rgb = malloc(s->w * s->h * 2); s->a = malloc(s->w * s->h);
    int ok = fread(s->rgb, 2, s->w * s->h, f) == (size_t)(s->w * s->h) && fread(s->a, 1, s->w * s->h, f) == (size_t)(s->w * s->h);
    fclose(f);
    return ok;
}
static const struct sprite *ov_cur; static int ov_cx, ov_cy;
static void overlay(const struct sprite *s, int x, int y)
{
    if (s == ov_cur && (!s || (x == ov_cx && y == ov_cy))) return;
    if (st->capture || st->held) return;    /* se aplicara al devolver */
    st->ov_seq++; __sync_synchronize();               /* impar: la libreria espera */
    if (s && s->w) {
        memcpy(st->ov_rgb, s->rgb, s->w * s->h * 2); memcpy(st->ov_a, s->a, s->w * s->h);
        st->ov_x = x; st->ov_y = y; st->ov_w = s->w; st->ov_h = s->h;
        st->ov_on = 1;
    } else st->ov_on = 0;
    __sync_synchronize(); st->ov_seq++;
    ov_cur = s; ov_cx = x; ov_cy = y;
    lg("capa: %s", s == &spr_chev ? "flecha" : s ? "otra" : "ninguna");
    cmd('O');
}
/* en las composiciones propias (animaciones) se dibuja igual que la libreria */
static void blend_sprite(uint16_t *img, const struct sprite *s, int x, int y)
{
    if (!s || !s->w) return;
    for (int r = 0; r < s->h; r++) {
        uint16_t *row = img + (y + r) * W + x;
        for (int i = 0; i < s->w; i++) {
            unsigned a = s->a[r * s->w + i]; if (!a) continue;
            unsigned d = row[i], c = s->rgb[r * s->w + i], na = 255 - a;
            /* rounded, not truncated: truncating the 5- and 6-bit channels apart tinted a grey sprite
             * brown/blue/green from frame to frame while it faded over a dark screen (the pill) */
            unsigned rx = (c >> 11) * a + (d >> 11) * na, gx = ((c >> 5) & 63) * a + ((d >> 5) & 63) * na, bx = (c & 31) * a + (d & 31) * na;
            unsigned r5 = (rx + 127) / 255, g6 = (gx + 127) / 255, b5 = (bx + 127) / 255;
            /* a near-grey result keeps green = 2 x red: at low levels the 5-bit red and the 6-bit
             * green round apart and a grey fade went greenish/reddish frame by frame */
            if (r5 <= 10) {                                    /* only dark: bright greys round fine */
                int dg = (int)(2 * rx) - (int)gx, db = (int)bx - (int)rx; if (dg < 0) dg = -dg; if (db < 0) db = -db;
                if (dg < 255) g6 = 2 * r5;
                if (db < 255 && dg < 255) b5 = r5;
            }
            row[i] = (uint16_t)(r5 << 11 | g6 << 5 | b5);
        }
    }
}

/* launcher (launcher.inc.c): declaraciones adelantadas */
static int launcher_on;
static void launcher_present(void);
static void launcher_present_hud(void);
static void home_publish(void);
static void launcher_park_publish(void);
static void plane_home_drag(int sy);
/* gestos configurables (gestures.inc.c) */
enum { GA_NONE, GA_HOME, GA_PLAYER, GA_CC, GA_BACK };
/* top = mitad izquierda del borde superior, top_r = mitad derecha */
static struct { int bottom_app, bottom_home, top, left, right, chevron, top_r; } G = { GA_HOME, GA_HOME, GA_CC, GA_BACK, GA_BACK, 1, GA_PLAYER };
static int last_app = -1;   /* ultima app abierta desde el launcher */
static void gestures_conf_line(char *k, char *v);
static void gestures_conf_save(FILE *f);
static void player_from_edge(int dir, int start);
static void open_cc(void);
static int launcher_resume(void);
static int open_app_nav(void);
static void mem_trim(const char *why);   /* gestor de memoria (mas abajo); cierre de Now Playing */

#define CHEV_Y_PLANE YB(468)
#define CHEV_Y YB(468)
#define BAR_Y YB(469)
/* 1 mientras la barra de inicio tenga que moverse (entrar o salir) */
static int homebar_moving(void)
{
    int want = hb_apps > 0 && !hb_block && now_ms() >= hb_after;
    return (want && hb_k < 1) || (!want && hb_k > 0) || (hb_apps > 0 && !hb_block && hb_k <= 0 && now_ms() < hb_after + 50);
}
static void homebar_layer(uint16_t *shm_dst, const uint16_t *src, int *dy0, int *dy1)
{
    double t = now_ms(), dt = hb_lt ? t - hb_lt : 16; hb_lt = t; if (dt > 60) dt = 60;
    int want = hb_apps > 0 && !hb_block && t >= hb_after;
    static int lw = -1; if (want != lw) { lw = want; lg("barra de inicio: %s (apps %d, bloqueo %d)", want ? "entra" : "sale", hb_apps, hb_block); }
    double k0 = hb_k;
    hb_k += want ? dt / 260.0 : -dt / 160.0;           /* entra en 260 ms, sale en 160 ms */
    if (hb_k < 0) hb_k = 0; if (hb_k > 1) hb_k = 1;
    if (hb_k <= 0 && k0 <= 0) return;
    if (!spr_bar.w) return;
    double e = hb_k * hb_k * (3 - 2 * hb_k);           /* suave en los dos extremos */
    int y = BAR_Y + (int)((1 - e) * 12 + .5), x = (W - spr_bar.w) / 2, y0 = BAR_Y - 2;
    /* las filas de la barra, frescas desde la app (aunque la app solo presentara otras) */
    memcpy(shm_dst + y0 * W, src + y0 * W, (H - y0) * W * 2);
    if (hb_k > 0) {
        /* recortada al borde inferior: blend_sprite no recorta y, al entrar desde abajo, escribia
         * pasada la ultima fila (en el fotograma del reproductor: salia una barra arriba en las
         * apps, que copian su barra de estado de ahi) */
        for (int r = 0; r < spr_bar.h; r++) {
            int yy = y + r; if (yy < 0 || yy >= H) continue;
            uint16_t *row = shm_dst + yy * W;
            for (int c = 0; c < spr_bar.w; c++) {
                int xx = x + c; if (xx < 0 || xx >= W) continue;
                unsigned al = (unsigned)(spr_bar.a[r * spr_bar.w + c] * e); if (!al) continue;
                unsigned cc = spr_bar.rgb[r * spr_bar.w + c], d = row[xx], na = 255 - al;
                row[xx] = (uint16_t)((((cc >> 11) * al + (d >> 11) * na) / 255) << 11 | (((((cc >> 5) & 63) * al + ((d >> 5) & 63) * na) / 255) << 5) | (((cc & 31) * al + (d & 31) * na) / 255));
            }
        }
    }
    if (*dy1 > *dy0) { if (*dy0 > y0) *dy0 = y0; *dy1 = H; }
}

/* ------------------------------------------------------------------ composicion de la hoja */
static uint16_t img_under[W * H], img_sheet[W * H], img_cache_plane[W * H], img_cache_home[W * H];
static int have_cache_plane, have_cache_home, have_under;

/* hoja con su borde superior en "top" sobre "under" oscurecido (k 32 = sin oscurecer) */
static void compose_sheet(uint16_t *dst, const uint16_t *under, const uint16_t *sheet, int top, int k)
{
    const int R = 14;
    if (top < 0) top = 0;
    if (top > H) top = H;
    for (int y = 0; y < top; y++) {
        const uint16_t *o = under + y * W; uint16_t *d = dst + y * W;
        if (k >= 32) memcpy(d, o, W * 2); else for (int i = 0; i < W; i++) d[i] = dim565(o[i], k);
    }
    for (int y = top; y < H; y++) {
        int r = y - top;
        uint16_t *d = dst + y * W;
        /* la hoja en movimiento no lleva barra de estado propia (iOS): sus 30 primeras filas son
         * su fondo (la fila 30), y la barra es la de debajo, fija arriba (mas abajo). Antes se
         * veian dos barras, una encima de otra, al arrastrar Reproduciendo (revisor, 12-11) */
        memcpy(d, sheet + (top > 0 && r < HM_SB_H ? HM_SB_H : r) * W, W * 2);
        if (r < R && top > 0) {
            int c = R - r, cut = R - (int)(sqrtf((float)(R * R - c * c)) + 0.5f);
            const uint16_t *o = under + y * W;
            for (int i = 0; i < cut; i++) { d[i] = dim565(o[i], k); d[W - 1 - i] = dim565(o[W - 1 - i], k); }
        }
    }
    if (top > 0)                                        /* la barra de estado: la de debajo, siempre arriba */
        for (int y = top; y < HM_SB_H && y < H; y++) { const uint16_t *o = under + y * W; uint16_t *d = dst + y * W; for (int i = 0; i < W; i++) d[i] = dim565(o[i], k); }
    /* sombra suave alrededor del borde redondeado de la hoja (no una franja recta) */
    if (top <= 0) return;
    for (int y = top - 6 > 0 ? top - 6 : 0; y < top + R && y < H; y++) {
        uint16_t *d = dst + y * W;
        for (int i = 0; i < W; i++) {
            if (y >= top && i == R) i = W - R;               /* filas de las esquinas: solo las esquinas */
            int cx = i < R ? R : i >= W - R ? W - 1 - R : -1;
            float dist;
            if (cx < 0) dist = (float)(top - y);
            else { float dx = (float)(i - cx), dy = (float)(y - (top + R)); if (dy > 0) dy = 0; dist = sqrtf(dx * dx + dy * dy) - R; }
            if (dist > 0 && dist <= 6) d[i] = dim565(d[i], 32 - (int)((7 - dist) * 2));
        }
    }
}

/* ------------------------------------------------------------------ navegacion en segundo plano */
enum { NAV_NONE, NAV_TO_PLANE, NAV_BACK, NAV_HOME, NAV_APP, NAV_STOCKPLAY };
static int open_stock_play_nav(void);   /* launcher_touch.inc.c: un editor de Play de HiBy (MSEB, ecualizador, PEQ) */
static volatile int nav_req, nav_done, nav_ok;
static pthread_mutex_t nav_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t nav_cv = PTHREAD_COND_INITIALIZER;

/* espera a que el reproductor termine de dibujar tras una accion (en captura) */
static void settle(uint32_t c0, int first_ms, int quiet_ms)
{
    double t = now_ms();
    while (st->cap_frames == c0 && now_ms() - t < first_ms) msleep(5);
    uint32_t last = st->cap_frames; double q = now_ms();
    while (now_ms() - t < first_ms + 1500) {
        msleep(8); st->shell_beat++;
        if (st->cap_frames != last) { last = st->cap_frames; q = now_ms(); }
        else if (now_ms() - q > quiet_ms) break;
    }
}
static int usb_lent(void);
static int back_to_home(void)
{
    int still = 0;
    if (usb_lent()) { lg("nav: the card is on the computer: HiBy's USB page is not left"); return 0; }   /* usbpop.inc.c */
    for (int i = 0; i < 8; i++) {
        if (is_home(fr1)) return 1;
        uint32_t c = st->cap_frames;
        if (is_stock_login(fr1)) { lg("nav: inicio de sesion de fabrica -> Cancel"); inj_tap(SK_LOGIN_CANCEL_X, SK_LOGIN_CANCEL_Y); }
        else if (still >= 2) { lg("nav: la flecha no responde; deslizamiento de atras de HiBy"); inj_swipe(2, 240, 230, 240, 8, 120); still = 0; }
#ifdef HM_MODEL_R1
        else if (is_plane(fr1)) inj_tap(SK_PLANE_BACK_X, SK_PLANE_BACK_Y);
#endif
        else inj_tap(SK_BACK_X, SK_BACK_Y);
        settle(c, 500, 120);
        if (st->cap_frames == c) still++; else still = 0;
    }
    return is_home(fr1);
}
static void *nav_thread(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&nav_mu);
        while (!nav_req) pthread_cond_wait(&nav_cv, &nav_mu);
        int req = nav_req;
        pthread_mutex_unlock(&nav_mu);
        int ok = 0;
        double t0 = now_ms();
        if (req == NAV_TO_PLANE) {
            uint32_t c = st->cap_frames;
            inj_swipe(300, 240, 30, 240, 5, 60);
            settle(c, 700, 150);
            ok = is_plane(fr1);
            if (!ok) {
                lg("nav: el deslizamiento no abrio Now Playing; volviendo al inicio");
                if (back_to_home()) {
                    c = st->cap_frames;
                    inj_swipe(300, 240, 30, 240, 5, 60);
                    settle(c, 700, 150);
                    ok = is_plane(fr1);
                }
            }
        } else if (req == NAV_BACK && usb_lent()) {
            lg("nav: the card is on the computer: no back");
        } else if (req == NAV_BACK) {
            uint32_t c = st->cap_frames;
            inj_tap(SK_BACK_X, SK_BACK_Y);
            settle(c, 600, 70);
            ok = st->cap_frames != c;
        } else if (req == NAV_HOME) {
            ok = back_to_home();
        } else if (req == NAV_APP) {
            ok = open_app_nav();
        } else if (req == NAV_STOCKPLAY) {
            ok = back_to_home(); if (!ok) lg("nav: no se pudo volver al inicio de HiBy"); else ok = open_stock_play_nav();
        }
        lg("nav %d -> %s en %.0f ms", req, ok ? "ok" : "FALLO", now_ms() - t0);
        pthread_mutex_lock(&nav_mu);
        nav_ok = ok; nav_done = 1; nav_req = 0;
        pthread_cond_broadcast(&nav_cv);
        pthread_mutex_unlock(&nav_mu);
    }
    return 0;
}
static void nav_start(int req)
{
    pthread_mutex_lock(&nav_mu);
    nav_done = 0; nav_ok = 0; nav_req = req;
    pthread_cond_broadcast(&nav_cv);
    pthread_mutex_unlock(&nav_mu);
}
static int nav_wait(int ms)
{
    double t = now_ms();
    while (!nav_done && now_ms() - t < ms) { st->shell_beat++; msleep(5); }
    return nav_done ? nav_ok : -1;
}

/* ------------------------------------------------------------------ tactil real */
struct pkt { struct input_event ev[24]; int n; int x, y, down; };
static int cur_x, cur_y, cur_down;
/* Aviso de actividad diferido (player_poke): read_pkt lo apunta al levantar el dedo y se manda
 * 1,5 s despues, sin dedo, solo con ByOS delante y si entretanto no se paso ningun toque a HiBy. Mandarlo en el momento (30746ca) lo metia
 * ANTES de que quien llama reenviara ese mismo levantar a una pagina de HiBy: desde que el aviso
 * es un ABS_X de verdad (753eee5), HiBy veia un fotograma de mas dentro de cada toque y no
 * aceptaba los toques (asistente de idioma, Tidal, Inalambrico; VM 18-12). Los toques que se
 * reenvian a HiBy ya cuentan como actividad por si mismos. */
static double poke_at;
static void poke_service(void)
{
    al_tick();                                    /* v10 library: the owed 'A' (user_activity) */
    if (!poke_at || cur_down || now_ms() - poke_at < 1500) return;
    if (al_cap()) { poke_at = 0; return; }        /* v10: every touch already sent its 'A' */
    int sent_to_hiby = hiby_touch_ms >= poke_at;  /* ByOS paso un toque a HiBy tras este levantar */
    poke_at = 0;
    if (sent_to_hiby) { if (al_dbg()) lg("al: no notice (old library, ABS_X): a touch went to HiBy after the lift"); return; }
    if (st && st->capture && !st->held) player_poke();
    else if (al_dbg()) lg("al: no notice (old library, ABS_X): ByOS not in front (capture %u held %u)", st ? st->capture : 0, st ? st->held : 0);
}
static unsigned touch_drops;          /* veces que el nucleo descarto eventos (SYN_DROPPED) */
/* tras SYN_DROPPED: el estado real de la tactil (dedo y posicion) leido del nucleo */
static void touch_resync(void)
{
    unsigned long keys[KEY_MAX / (8 * sizeof(long)) + 1]; memset(keys, 0, sizeof keys);
    if (ioctl(ts, EVIOCGKEY(sizeof keys), keys) >= 0)
        cur_down = (keys[BTN_TOUCH / (8 * sizeof(long))] >> (BTN_TOUCH % (8 * sizeof(long)))) & 1;
    struct input_absinfo ai;
    if (!ioctl(ts, EVIOCGABS(ABS_MT_POSITION_X), &ai)) cur_x = TS_IN(ai.value);
    if (!ioctl(ts, EVIOCGABS(ABS_MT_POSITION_Y), &ai)) cur_y = TS_IN(ai.value);
}
/* Gesto de inicio sintetico: el Centro de control, abierto dentro de una app de ByOS, pide abrir
 * otra (USB, Archivos, Ajustes...). Solo hay una app a la vez: la de ahora se cierra con su
 * propio gesto de inicio (read_pkt devuelve un deslizamiento hacia arriba desde la barra) y el
 * bucle principal abre la pedida (pend_*). */
static int fake_home_req, fk_step;
static int pend_kind, pend_start; static char pend_id[24];   /* 1 app por id, 2 Ajustes en una pagina */
static int fake_pkt(struct pkt *p)
{
    /* 16 puntos con aceleracion suave (476 -> 160 en ~250 ms): con 9 puntos en ~100 ms la tarjeta
     * de cierre salia de golpe 100 px arriba en el primer fotograma (revisor, 12-11) */
    static const int ys[] = { YB(476), YB(474), YB(470), YB(463), YB(453), YB(440), YB(424), YB(405), YB(383), YB(358), YB(330), YB(299), YB(266), YB(232), YB(197), YB(160) };
    enum { NFK = (int)(sizeof ys / sizeof ys[0]) };
    int n = 0, k = fk_step++;
    if (k < NFK) {
        cur_down = 1; cur_x = 160; cur_y = ys[k];
        if (k == 0) n += mkev(&p->ev[n], EV_KEY, BTN_TOUCH, 1);
        n += mkev(&p->ev[n], EV_ABS, ABS_MT_POSITION_X, TS_OUT(cur_x));
        n += mkev(&p->ev[n], EV_ABS, ABS_MT_POSITION_Y, TS_OUT(cur_y));
        n += mkev(&p->ev[n], EV_SYN, SYN_MT_REPORT, 0);
        n += mkev(&p->ev[n], EV_SYN, SYN_REPORT, 0);
        msleep(16);
    } else {
        cur_down = 0; fake_home_req = 0; fk_step = 0;
        n += mkev(&p->ev[n], EV_KEY, BTN_TOUCH, 0);
        n += mkev(&p->ev[n], EV_SYN, SYN_MT_REPORT, 0);
        n += mkev(&p->ev[n], EV_SYN, SYN_REPORT, 0);
    }
    p->n = n; p->x = cur_x; p->y = cur_y; p->down = cur_down;
    return 1;
}
static double last_touch_ms;          /* ultimo toque leido (para tareas en reposo) */
static double last_pkt_ms;            /* ultimo paquete tactil leido (dedo quieto: user_activity) */
static int read_pkt(struct pkt *p, int timeout_ms)
{
    p->n = 0;
    if (fake_home_req) return fake_pkt(p);
#ifdef HM_MODEL_R1
    int pos = 0;                          /* hyn_ts: a position arrived in this packet */
#endif
    for (;;) {
        struct pollfd pf = { ts, POLLIN, 0 };
        int left = p->n ? 50 : timeout_ms, r;
        do {   /* en tramos cortos para mantener el latido (y mover los avisos del sistema) */
            int lim = sp_on || hud_active || homebar_moving() ? 16 : 250, slice = left > lim ? lim : left;
            if ((poke_at || al_owed) && slice > 50) slice = 50;    /* el aviso diferido sale a tiempo */
            /* a finger held still (long press, a drag that pauses): the panel must not go off
             * under it. Only within 10 s of its last packet: a lift the kernel lost must never
             * keep the panel on for good */
            if (cur_down && now_ms() - last_pkt_ms < 10000) user_activity("finger held down");
            poke_service();
            st->shell_beat++;
            struct pollfd pk[2] = { { ts, POLLIN, 0 }, { keys, POLLIN, 0 } };
            r = poll(pk, keys >= 0 ? 2 : 1, slice);
            if (r > 0 && keys >= 0 && (pk[1].revents & POLLIN)) {   /* rueda de volumen en cualquier app */
                struct input_event ke[16]; ssize_t kn = read(keys, ke, sizeof ke);
                for (int i = 0; i < (int)(kn / (ssize_t)sizeof ke[0]); i++)
                    if (ke[i].type == EV_KEY && ke[i].value && (ke[i].code == HM_KEY_VDN || ke[i].code == HM_KEY_VUP)) hud_key(ke[i].code);
                if (!(pk[0].revents & POLLIN)) r = 0;
            }
            pf.revents = pk[0].revents;
            left -= slice;
            if (r == 0 && timeout_ms > 0 && hud_active && !hud_in) hud_step();
            else if (r == 0 && timeout_ms != 0 && homebar_moving()) present_rows(BAR_Y - 2, H);   /* la barra de inicio sube/baja aunque la app este quieta */
            if (r == 0 && timeout_ms > 0) { syspop_tick(); sync_tick(); vl_wheel_tick(); vl_service(); sbl_tick(); }
        } while (r == 0 && left > 0);
        if (r <= 0) return 0;
        struct input_event e;
        if (read(ts, &e, sizeof e) != sizeof e) return 0;
        if (e.type == EV_SYN && e.code == SYN_DROPPED) {
            /* el nucleo perdio eventos: descartar hasta el siguiente SYN_REPORT y releer el estado;
             * el paquete que se devuelve lleva ese estado (con la pulsacion si el dedo sigue) */
            struct input_event d;
            while (read(ts, &d, sizeof d) == sizeof d && !(d.type == EV_SYN && d.code == SYN_REPORT)) {}
            int was = cur_down; touch_resync(); touch_drops++;
            lg("tactil: eventos perdidos (%u), dedo %d en %d,%d", touch_drops, cur_down, cur_x, cur_y);
            int n = 0;
            if (cur_down != was) n += mkev(&p->ev[n], EV_KEY, BTN_TOUCH, cur_down);
            if (cur_down) {
                n += mkev(&p->ev[n], EV_ABS, ABS_MT_TOUCH_MAJOR, 22);
                n += mkev(&p->ev[n], EV_ABS, ABS_MT_WIDTH_MAJOR, 22);
                n += mkev(&p->ev[n], EV_ABS, ABS_MT_POSITION_X, TS_OUT(cur_x));
                n += mkev(&p->ev[n], EV_ABS, ABS_MT_POSITION_Y, TS_OUT(cur_y));
                n += mkev(&p->ev[n], EV_ABS, ABS_MT_TRACKING_ID, 0);
            }
            n += mkev(&p->ev[n], EV_SYN, SYN_MT_REPORT, 0);
            n += mkev(&p->ev[n], EV_SYN, SYN_REPORT, 0);
            p->n = n; p->x = cur_x; p->y = cur_y; p->down = cur_down;
            last_pkt_ms = now_ms(); user_activity("touch (after lost events)");
            return 1;
        }
        if (p->n < 24) p->ev[p->n++] = e;
        if (p->n == 1) lcd_boost();                /* refresco completo antes del primer fotograma */
#ifdef HM_MODEL_R1
        if (e.type == EV_ABS && (e.code == ABS_MT_POSITION_X || e.code == ABS_MT_POSITION_Y)) pos = 1;
#endif
        if (e.type == EV_KEY && e.code == BTN_TOUCH) { cur_down = e.value; last_touch_ms = now_ms(); }
        else if (e.type == EV_ABS && e.code == ABS_MT_POSITION_X) cur_x = TS_IN(e.value);
        else if (e.type == EV_ABS && e.code == ABS_MT_POSITION_Y) cur_y = TS_IN(e.value);
        else if (e.type == EV_SYN && e.code == SYN_REPORT) {
#ifdef HM_MODEL_R1
            /* hyn_ts sends the press alone (BTN_TOUCH 1 + SYN_REPORT) and its first point ~10 ms
             * later: one packet with both, else the press would start at the previous touch's place */
            if (cur_down && !pos && p->n < 24) continue;
#endif
            p->x = cur_x; p->y = cur_y; p->down = cur_down;
            /* v10: every packet is user activity, wherever it goes next (ByOS, HiBy, a Store
             * app, a card): 'A' at most every 2 s (user_activity) */
            { static int was; last_pkt_ms = now_ms();
              user_activity(!p->down ? "touch: lift" : !was ? "touch: press" : "touch: move"); was = p->down; }
            if (sp_on && syspop_touch(p)) { p->n = 0; return 0; }      /* el toque era del aviso */
            /* Las apps propias y las hojas leen el tactil con sus propios bucles y nunca pasan
             * por el bucle principal, donde estaba el unico aviso de actividad: dentro de
             * Podcasts, Musica, Ajustes... el bloqueo automatico del reproductor apagaba la
             * pantalla a los 30 s aunque se estuviera tocando. Se apunta aqui, al levantar el
             * dedo, y poke_service() lo manda despues (nunca dentro de un toque reenviado). */
            if (!p->down && !poke_at) poke_at = now_ms();   /* el primero de una rafaga: tocando seguido tambien sale */
            return 1;
        }
    }
}
static void fwd(const struct pkt *p) { if (p->n) hiby_touch_ms = now_ms(); inj(p->ev, p->n); }
/* Bufers de trabajo de pantalla completa (300 KB) que antes se reservaban al primer uso y no se
 * soltaban nunca: con el uso iban sumando varios MB de RAM en un aparato de 57 MB. Ahora se
 * registran y se sueltan todos en reposo (bucle principal, sin gesto ni app en curso); musl los
 * devuelve al sistema (mmap). Solo para bufers que se rellenan desde cero en cada uso. */
/* devuelve al sistema las paginas enteras de [p, p+n): vuelven a cero al tocarlas */
static void drop_pages(void *p, size_t n)
{
    static uintptr_t pg;
    if (!pg) { long v = sysconf(_SC_PAGESIZE); pg = v > 0 ? (uintptr_t)v : 4096; }
    uintptr_t a = ((uintptr_t)p + pg - 1) & ~(pg - 1), e = ((uintptr_t)p + n) & ~(pg - 1);
    if (e <= a) return;
    /* El kernel 4.4 de este aparato no trae madvise (devuelve ENOSYS): MADV_DONTNEED no
     * devolvia nada y los lienzos grandes se quedaban residentes tras su primer uso.
     * Un mapeo anonimo nuevo con MAP_FIXED sobre las paginas interiores hace lo mismo que
     * DONTNEED (las devuelve al sistema y vuelven a cero al tocarlas); los bordes parciales
     * se dejan intactos porque pueden compartir pagina con otros simbolos. */
    void *r = mmap((void *)a, e - a, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (r == MAP_FAILED) return;
}
static void **lazy_slot[32]; static int lazy_n;
static void *lazy_alloc(void **slot, size_t n, int zero)
{
    void *p = zero ? calloc(1, n) : malloc(n);
    if (!p) return 0;
    int k = 0; while (k < lazy_n && lazy_slot[k] != slot) k++;
    if (k == lazy_n && lazy_n < 32) lazy_slot[lazy_n++] = slot;
    return p;
}
static void lazy_release(void)
{
    for (int k = 0; k < lazy_n; k++) if (*lazy_slot[k]) { free(*lazy_slot[k]); *lazy_slot[k] = 0; }
}
/* misma pagina: menos del 3 % de muestras distintas por debajo de la barra de estado */
static int same_page(const uint16_t *a, const uint16_t *b)
{
    int diff = 0, n = 0;
    for (int y = 34; y < H; y += 4) for (int x = 2; x < W; x += 4) { n++; if (abs(lum(a[y * W + x]) - lum(b[y * W + x])) > 6) diff++; }
    return diff * 100 < n * 3;
}

/* descarta toques hasta que se levante el dedo (tras una animacion) */
static void drain_until_up(void)
{
    struct pkt p;
    while (cur_down && read_pkt(&p, 3000)) {}
}

/* ------------------------------------------------------------------ hoja de Now Playing */
static double ease_out(double t) { return 1 - (1 - t) * (1 - t) * (1 - t); }

/* anima el borde de la hoja de "from" a "to" (px) con oscurecimiento acorde */
static void animate_sheet(const uint16_t *under, const uint16_t *sheet, int from, int to, int ms, int live)
{
    double t0 = now_ms();
    for (;;) {
        double t = (now_ms() - t0) / ms; if (t > 1) t = 1;
        int top = from + (int)((to - from) * ease_out(t));
        int k = 32 - (11 * (H - top)) / H;
        compose_sheet(fr0, under, live ? fr1 : sheet, top, k);
        present();
        if (t >= 1) break;
    }
}

static int sheet_open_drag(int start_y)
{
    double t0 = now_ms();
    memcpy(img_under, visible(), sizeof img_under);
    if (st->ov_saved) {   /* quitar la flecha de la imagen de fondo */
        /* la libreria guarda lo que tapa la capa: restaurarlo en nuestra copia */
        for (uint32_t r = 0; r < st->ov_uh; r++)
            memcpy(img_under + (st->ov_uy + r) * W + st->ov_ux, st->ov_under + r * st->ov_uw, st->ov_uw * 2);
    }
    have_under = 1;
    st->ov_on = 0; ov_cur = 0;
    cmd('C');
    double tc = now_ms();
    while (!st->capture && now_ms() - tc < 200) msleep(2);
    if (!st->capture) { lg("captura no disponible"); return 0; }
    nav_start(NAV_TO_PLANE);
    const uint16_t *placeholder = have_cache_plane ? img_cache_plane : 0;
    if (!placeholder) { for (int i = 0; i < W * H; i++) img_sheet[i] = rgb(18, 18, 20); placeholder = img_sheet; }
    struct pkt p; int top = H, lasty = start_y; double lastt = now_ms(); double vel = 0;
    /* la hoja sigue al dedo */
    for (;;) {
        int got = read_pkt(&p, 0);
        while (got && p.down && read_pkt(&p, 0)) {}
        if (got) {
            if (!p.down) break;
            double t = now_ms();
            if (t > lastt) vel = 0.6 * vel + 0.4 * (p.y - lasty) / (t - lastt);
            lasty = p.y; lastt = t;
        }
        int want = lasty - 18; if (want < 0) want = 0;
        top = want;
        int ready = nav_done && nav_ok;
        int k = 32 - (11 * (H - top)) / H;
        compose_sheet(fr0, img_under, ready ? fr1 : placeholder, top, k);
        present();
        if (!cur_down) break;
    }
    int complete = vel < -0.25 || top < H * 0.55;
    lg("hoja: suelta en %d, vel %.2f -> %s", top, vel, complete ? "abrir" : "cancelar");
    if (complete) {
        int dur = 180 + top / 3;
        double ta = now_ms();
        for (;;) {   /* sube con lo que haya; si llega Now Playing a mitad, cambia a la imagen real */
            double t = (now_ms() - ta) / dur; if (t > 1) t = 1;
            int tt = top - (int)(top * ease_out(t));
            int ready = nav_done && nav_ok;
            compose_sheet(fr0, img_under, ready ? fr1 : placeholder, tt, 32 - (11 * (H - tt)) / H);
            present();
            if (t >= 1) break;
        }
        int ok = nav_wait(2500);
        if (ok == 1) {
            fr1_copy(img_cache_plane, 0, H); have_cache_plane = 1;
            if (launcher_on) { memcpy(img_cache_home, img_under, sizeof img_cache_home); have_cache_home = 1; launcher_on = 0; launcher_park_publish(); }
            cmd('R');
            lg("Now Playing abierto en %.0f ms", now_ms() - t0);
            return 1;
        }
        /* no hay musica cargada o no se pudo: la hoja vuelve a bajar */
        animate_sheet(img_under, placeholder, 0, H, 260, 0);
        if (ok == -1) nav_wait(3000);
        if (!is_home(fr1) && is_plane(fr1)) { uint32_t c = st->cap_frames; inj_tap(SK_PLANE_BACK_X, SK_PLANE_BACK_Y); settle(c, 500, 100); }
        if (!launcher_resume()) { memcpy(fr1, img_under, sizeof img_under); cmd('R'); }
        return 0;
    }
    animate_sheet(img_under, placeholder, top, H, 200, 0);
    int ok = nav_wait(3000);
    if (ok == 1) {   /* el reproductor ya habia llegado a Now Playing: volver atras sin que se vea */
        fr1_copy(img_cache_plane, 0, H); have_cache_plane = 1;
        nav_start(NAV_BACK); nav_wait(2000);
    }
    if (!launcher_resume()) cmd('R');
    return 0;
}

/* cerrar Now Playing (hacia abajo); home = ir al inicio en vez de a la pantalla anterior */
static void sheet_close(int interactive, int home)
{
    memcpy(img_sheet, visible(), sizeof img_sheet);
    if (st->ov_saved) for (uint32_t r = 0; r < st->ov_uh; r++)
        memcpy(img_sheet + (st->ov_uy + r) * W + st->ov_ux, st->ov_under + r * st->ov_uw, st->ov_uw * 2);
    memcpy(img_cache_plane, img_sheet, sizeof img_sheet); have_cache_plane = 1;
    /* debajo: la pantalla desde la que se abrio con el gesto; si no se conoce, el inicio */
    if (!have_cache_home) for (int i = 0; i < W * H; i++) img_cache_home[i] = 0;
    const uint16_t *under = (!home && have_under) ? img_under : img_cache_home;
    st->ov_on = 0; ov_cur = 0;
    cmd('C');
    double tc = now_ms();
    while (!st->capture && now_ms() - tc < 200) msleep(2);
    if (!st->capture) return;
    nav_start(home ? NAV_HOME : NAV_BACK);
    int top = 0;
    if (interactive) {
        struct pkt p; int y0 = cur_y, lasty = cur_y; double lastt = now_ms(), vel = 0;
        for (;;) {
            int got = read_pkt(&p, 0);
            while (got && p.down && read_pkt(&p, 0)) {}
            if (got) {
                if (!p.down) break;
                double t = now_ms();
                if (t > lastt) vel = 0.6 * vel + 0.4 * (p.y - lasty) / (t - lastt);
                lasty = p.y; lastt = t;
            }
            top = lasty - y0; if (top < 0) top = 0;
            compose_sheet(fr0, under, img_sheet, top, 32 - (11 * (H - top)) / H);
            present();
            if (!cur_down) break;
        }
        if (!(vel > 0.25 || top > 140)) {          /* no llega: la hoja vuelve arriba */
            /* el reproductor ya esta volviendo atras: hay que deshacerlo */
            animate_sheet(under, img_sheet, top, 0, 180, 0);
            nav_wait(2500);
            uint32_t c = st->cap_frames;
            inj_swipe(300, 240, 30, 240, 5, 60);
            settle(c, 700, 150);
            if (!is_plane(fr1)) memcpy(fr1, img_sheet, sizeof img_sheet);
            cmd('R');
            return;
        }
    }
    double ta = now_ms(); int dur = 230;
    for (;;) {
        double t = (now_ms() - ta) / dur; if (t > 1) t = 1;
        int tt = top + (int)((H - top) * ease_out(t));
        /* si la pantalla de destino ya esta lista, se ve la real debajo */
        const uint16_t *u = (nav_done && nav_ok) ? fr1 : under;
        compose_sheet(fr0, u, img_sheet, tt, 32 - (11 * (H - tt)) / H);
        present();
        if (t >= 1) break;
    }
    nav_wait(3000);
    if (launcher_resume()) { if (!sp_on && !hud_active) mem_trim("inicio"); }   /* de vuelta al inicio: lienzos al sistema ya */
    else cmd('R');
}

/* ------------------------------------------------------------------ estado de la musica */
static int player_pid;
static int music_session(void)
{
    if (!player_pid) {
        DIR *d = opendir("/proc"); struct dirent *e;
        while (d && (e = readdir(d))) {
            /* el reproductor cambia su nombre de proceso: se busca por la linea de ordenes */
            char p[64], c[128] = ""; snprintf(p, sizeof p, "/proc/%s/cmdline", e->d_name);
            FILE *f = fopen(p, "r"); if (!f) continue;
            size_t n = fread(c, 1, sizeof c - 1, f); c[n] = 0;
            fclose(f);
            const char *b = strrchr(c, '/'); b = b ? b + 1 : c;
            if (!strcmp(b, "hiby_player")) { player_pid = atoi(e->d_name); break; }
        }
        if (d) closedir(d);
    }
    char dir[48]; snprintf(dir, sizeof dir, "/proc/%d/fd", player_pid);
    /* cada 700 ms: primero el descriptor que tenia el pcm la ultima vez (un readlink) en vez
     * de recorrer los ~100 descriptores del reproductor */
    static int pcm_fd = -1, pcm_pid;
    if (pcm_fd >= 0 && pcm_pid == player_pid) {
        char p[64], l[64]; snprintf(p, sizeof p, "%s/%d", dir, pcm_fd);
        ssize_t n = readlink(p, l, sizeof l - 1);
        if (n > 0) { l[n] = 0; if (!strncmp(l, "/dev/snd/pcm", 12)) return 1; }
        pcm_fd = -1;
    }
    DIR *d = opendir(dir); if (!d) { player_pid = 0; return 0; }
    struct dirent *e; int found = 0;
    while (!found && (e = readdir(d))) {
        char p[96], l[64]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        ssize_t n = readlink(p, l, sizeof l - 1);
        if (n > 0) { l[n] = 0; if (!strncmp(l, "/dev/snd/pcm", 12)) { found = 1; pcm_fd = atoi(e->d_name); pcm_pid = player_pid; } }
    }
    closedir(d);
    return found;
}

/* ------------------------------------------------------------------ aviso de volumen (prototipo) */
/* Pildora de cristal vertical en el borde derecho, nivel blanco desde abajo; aparece
 * ensanchandose (12 -> 16 px), el nivel se anima y se desvanece a los 1,4 s sin teclas. */
#define HUD_X 289
#define HUD_Y 40      /* justo bajo la barra de estado: a la altura de la rueda fisica y lejos del teclado (peticion del usuario) */
#define HUD_W 28
#define HUD_H 160
#define HUD_PILL_H 150
static uint16_t hud_rgb[HUD_W * HUD_H];
static uint8_t hud_a[HUD_W * HUD_H];
static struct sprite spr_hud = { HUD_W, HUD_H, hud_rgb, hud_a };
static double hud_last_key = -1e9, hud_shown_at = -1e9;
static double hud_level = -1;            /* nivel dibujado (0..1), se acerca al real */
static int vol_fd = -1;
static int ocr_volume(const uint16_t *img);
static int read_volume(void)
{
    /* 1) el valor que publica la libreria de pantalla desde los ajustes del reproductor;
     * 2) si no (libreria antigua), la cifra de la barra de estado del ultimo fotograma.
     * user.ini va con retraso: solo se usa al arrancar si aun no hay ninguna lectura. */
    if (st->vol_now) {
        /* la cifra de la barra va de 0 a volmax (50 o 100 niveles segun el reproductor): la
         * pildora es la fraccion, asi cada paso de la rueda mueve lo mismo en las dos escalas */
        int mx = st->vol_max > 1 ? (int)st->vol_max - 1 : 100, v = (int)st->vol_now - 1;
        if (vl_in_effect()) mx = 100;                /* limite de la UE (volmax 50): la pildora mide sobre 100 */
        if (v > mx) v = mx;
        return (v * 100 + mx / 2) / mx;
    }
    static int last_ok = -1;
    int v = ocr_volume(st->capture ? fr1 : visible());
    if (v >= 0) { if (v != last_ok) lg("volumen leido: %d", v); last_ok = v; return v; }
    if (last_ok >= 0) return -1;
    if (vol_fd < 0) vol_fd = open("/usr/data/user.ini", O_RDONLY);
    int32_t u = -1;
    if (vol_fd < 0 || pread(vol_fd, &u, 4, 16) != 4) return -1;
    return (u >= 0 && u <= 100) ? u : -1;
}
static int vol_guess = 30;
static double hud_bump, hud_bump_t = -1e9;
static void hud_draw(double vis, double width, double level)
{
    memset(hud_a, 0, sizeof hud_a);
    double right = HUD_W - 3, left = right - width, top = (HUD_H - HUD_PILL_H) / 2.0, bot = top + HUD_PILL_H;
    double r = width / 2, fill_top = bot - HUD_PILL_H * level;
    for (int y = 0; y < HUD_H; y++) {
        for (int x = 0; x < HUD_W; x++) {
            /* distancia con signo a la pildora (rectangulo redondeado), con suavizado */
            double cx = x + 0.5, cy = y + 0.5;
            double qx = fabs(cx - (left + right) / 2) - (width / 2 - r);
            double qy = fabs(cy - (top + bot) / 2) - (HUD_PILL_H / 2.0 - r);
            double ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
            double d = sqrt(ox * ox + oy * oy) + (qx > qy ? (qx < 0 ? qx : 0) : (qy < 0 ? qy : 0)) - r;
            /* below 1/255 the pill adds nothing visible: count it as outside, so the pixel gets its
             * shadow. The right edge column (x 314) sits at d = 0.5 exactly and the rounding of d
             * changed with the swell width: cov came out 0 (shadow) or 1e-16 (alpha 0, no shadow)
             * frame after frame, a line blinking at the pill's edge (11-12, fbrec + frames[0] samples) */
            double cov = 0.5 - d; if (cov < 1.0 / 255) cov = 0; if (cov > 1) cov = 1;
            /* sombra exterior suave */
            double sh = 0; if (d > 0 && d < 3) sh = (1 - d / 3) * 0.35;
            int i = y * HUD_W + x;
            if (cov <= 0) {
                if (sh > 0) { hud_rgb[i] = 0; hud_a[i] = (uint8_t)(sh * 255 * vis); }
                continue;
            }
            double f = cy - fill_top; if (f < 0) f = 0; if (f > 1) f = 1;    /* parte llena */
            /* cristal: gris translucido con borde claro; relleno blanco */
            int edge = d > -1.2;
            int gr = edge ? 150 : 92, ga = edge ? 150 : 165;
            int rr = (int)(gr + (255 - gr) * f), aa = (int)(ga + (250 - ga) * f);
            hud_rgb[i] = rgb(rr, rr, rr + (f < 1 ? 6 : 0) > 255 ? 255 : rr + (f < 1 ? 6 : 0));
            hud_a[i] = (uint8_t)(aa * cov * vis);
        }
    }
    /* altavoz abajo, dentro de la pildora (oscuro sobre el relleno, claro sobre el cristal) */
    if (width > 13) {
        /* on whole pixels: a fractional centre moving with the width changed the (unsmoothed) glyph
         * from frame to frame, so the speaker shimmered between shapes */
        double cx = floor((left + right) / 2) + 0.5, cy = floor(bot - 11) + 0.5;
        for (int y = (int)cy - 5; y <= (int)cy + 5; y++) for (int x = (int)cx - 5; x <= (int)cx + 5; x++) {
            if (x < 0 || x >= HUD_W || y < 0 || y >= HUD_H) continue;
            double px = x + 0.5 - cx, py = y + 0.5 - cy, on = 0;
            if (px >= -4.5 && px <= -2 && fabs(py) <= 1.6) on = 1;                       /* cuerpo */
            if (px > -2 && px <= 0.8 && fabs(py) <= 1.6 + (px + 2) * 1.2) on = 1;        /* cono */
            if (level > 0.01) { double rr2 = sqrt((px - 0.5) * (px - 0.5) + py * py); if (px > 1.8 && rr2 > 2.6 && rr2 < 3.8 && fabs(py) < px * 1.3) on = 1; }
            if (!on) continue;
            int i = y * HUD_W + x; int filled = y + 0.5 > fill_top;
            hud_rgb[i] = filled ? rgb(70, 70, 76) : 0xFFFF;
            hud_a[i] = (uint8_t)(235 * vis);
        }
    }
}
/* ---- una sola forma de presentar la pildora, en cualquier pantalla:
 *  - inicio de ByOS: launcher_present_hud (solo sus filas);
 *  - app de ByOS (st->capture): encima de lo que presenta la app (gancho de present() y, si la
 *    app esta quieta, desde read_pkt), sin tocar su fr0;
 *  - pantalla de HiBy: captura ('C'): cada fotograma del reproductor (fr1, en vivo) + pildora,
 *    y se suelta ('R') al acabar. Antes iba como capa pegada a los fotogramas del reproductor
 *    y competia con su repintado: parpadeo, saltos de sitio y a veces ni aparecia. */
static uint16_t *hud_tmp;
/* HiBy's screen as it was when the pill came up: the pill is composed over this still picture
 * until it goes (owner's idea, 13-11): whatever the player redraws underneath meanwhile (its
 * volume number, its own volume box, a half-drawn frame) never reaches the screen */
static uint16_t *hud_base; static int hud_base_ok;
/* ---- Indicador de volumen: el de HiBy (vol_ui 0, por defecto) o la pildora de ByOS (1).
 * Con el de HiBy, su dialogo (volume.dlg: barra de 300x38 en x 10, y 30) se deja visible; en sus
 * pantallas se ve tal cual y en las de ByOS se copia del fotograma vivo del reproductor (fr1, que
 * sigue en su inicio debajo) mientras ese dialogo esta a la vista. */
static int vol_ui;
#ifdef HM_MODEL_R1
/* R1 V2.0 (theme2/dialog/volume.dlg: volume/bg.png 440x60 at panel x 20, y 50, the same grey
 * rgb(87,87,91)): logical x 13-306, y 33-72, a capsule of radius 20 (measured in the VM, e_vol /
 * k_vol). The ByOS theme lives in theme2 on the R1 (hibyos_install.sh); without one (R1 payloads
 * carry none yet) vol_ui_apply finds no file and HiBy's strip stays visible. */
#define VS_X 13
#define VS_Y 33
#define VS_W 294
#define VS_H 40
#define VS_R 20
#define VS_DLG "/usr/data/hibymod/theme/layout/theme2/dialog/volume.dlg"
#else
#define VS_X 10
#define VS_Y 30
#define VS_W 300
#define VS_H 38
#define VS_R 19
#define VS_DLG "/usr/data/hibymod/theme/layout/theme3/dialog/volume.dlg"
#endif
static uint8_t vs_a[VS_W * VS_H]; static int vs_a_ok;
static void vs_mask(void)                   /* la forma del fondo del dialogo: capsula de radio VS_R (19; R1 20) */
{
    for (int y = 0; y < VS_H; y++) for (int x = 0; x < VS_W; x++) {
        double px = x + 0.5, py = y + 0.5, cx = px < VS_R ? VS_R : px > VS_W - VS_R ? VS_W - VS_R : px;
        double d = sqrt((px - cx) * (px - cx) + (py - VS_R) * (py - VS_R)), c = VS_R - d + 0.5;
        vs_a[y * VS_W + x] = c <= 0 ? 0 : c >= 1 ? 255 : (uint8_t)(c * 255);
    }
    vs_a_ok = 1;
}
static int vs_grey(uint16_t p)             /* el gris del fondo del dialogo, rgb(87,87,91) */
{
    int r = p >> 11, g = (p >> 5) & 63, b = p & 31;
    return abs(r - 10) <= 1 && abs(g - 21) <= 1 && abs(b - 11) <= 1;
}
static int vs_visible(void)                 /* el dialogo de HiBy esta en el fotograma del reproductor */
{
    return st->capture && vs_grey(fr1[(VS_Y + 3) * W + 60]) && vs_grey(fr1[(VS_Y + 3) * W + 260]) && vs_grey(fr1[(VS_Y + VS_H - 4) * W + 160]);
}
/* src: la franja (VS_W x VS_H) de donde copiar; NULL = del fotograma de HiBy (fr1) */
static void vs_overlay_src(uint16_t *d, const uint16_t *src)
{
    if (!vs_a_ok) vs_mask();
    const unsigned br = 10, bg = 21, bb = 11;
    for (int y = 0; y < VS_H; y++) for (int x = 0; x < VS_W; x++) {
        unsigned a = vs_a[y * VS_W + x]; if (!a) continue;
        int i = (VS_Y + y) * W + VS_X + x;
        if (a >= 250) { d[i] = src ? src[y * VS_W + x] : fr1[i]; continue; }
        unsigned p = d[i], na = 255 - a;   /* borde: el gris del dialogo sobre lo que hay debajo (no sobre el inicio de HiBy) */
        d[i] = (uint16_t)((((br * a + (p >> 11) * na) / 255) << 11) | (((bg * a + ((p >> 5) & 63) * na) / 255) << 5) | ((bb * a + (p & 31) * na) / 255));
    }
}
static void vs_overlay(uint16_t *d) { vs_overlay_src(d, 0); }
/* Entre dos teclas HiBy rehace su dialogo y en un fotograma la franja no esta: el indicador
 * parpadeaba (medido con el probador). Se guarda la ultima franja vista y se sigue pintando
 * hasta 250 ms si acaba de pulsarse una tecla. */
static double vol_key_t;
static uint16_t vs_cache[VS_W * VS_H]; static double vs_cache_t;
/* The grace counts from the moment the strip is SEEN missing, not from the last time it was seen:
 * the shell only redraws on events (a key, a HiBy frame), so by the next HiBy frame without its
 * dialog the copy was often older than 250 ms and the strip vanished for one frame between keys
 * (HiBy's indicator "blinking by itself", 11-12, fbrec on the home screen with music playing).
 * Only a copy taken in this activation is used: never the level of an earlier one. */
#define VS_GRACE 150
static double vs_absent_since;            /* 0: seen in the last check */
static int vs_live_or_grace(double t)     /* 1 live, 2 in its grace (draw the copy), 0 gone */
{
    if (vs_visible()) { vs_absent_since = 0; return 1; }
    if (!vs_absent_since) vs_absent_since = t;
    int ours = vs_cache_t && vs_cache_t >= hud_shown_at;
    return ours && (t - vs_absent_since < VS_GRACE || (t - vs_cache_t < 250 && t - vol_key_t < 1500)) ? 2 : 0;
}
static void hud_overlay(uint16_t *d)
{
    if (vol_ui) { blend_sprite(d, &spr_hud, HUD_X, HUD_Y); return; }
    double t = now_ms();
    int s = vs_live_or_grace(t);
    if (s == 1) {
        for (int i = 0; i < 40; i++) {                 /* the strip, never half written (fr1_seq) */
            uint32_t q = st->fr1_seq;
            if (q & 1) { usleep(250); continue; }
            __sync_synchronize();
            for (int y = 0; y < VS_H; y++) memcpy(vs_cache + y * VS_W, fr1 + (VS_Y + y) * W + VS_X, VS_W * 2);
            __sync_synchronize();
            if (st->fr1_seq == q) break;
        }
        vs_cache_t = t; vs_overlay_src(d, vs_cache);
    } else if (s == 2) vs_overlay_src(d, vs_cache);
}
/* volume.dlg visible (HiBy) u oculto (ByOS): solo cambian las lineas "visible":"hide" */
static void vol_ui_apply(void)
{
    static char b[8192], o[9000];
    int f = open(VS_DLG, O_RDONLY | O_CLOEXEC); if (f < 0) return;
    int n = (int)read(f, b, sizeof b - 1); close(f); if (n <= 0) return; b[n] = 0;
    char *w = o; int prev_hide = 0;
    for (char *l = b; *l; ) {
        char *e = strchr(l, '\n'); int len = e ? (int)(e - l + 1) : (int)strlen(l);
        char *t = l; while (t < l + len && (*t == ' ' || *t == '\t')) t++;
        int is_hide = !strncmp(t, "\"visible\":\"hide\",", 17);
        int is_last = !strncmp(t, "\"imageview\":true", 16) || !strncmp(t, "\"progress_bar\":true", 19);
        if (is_hide) { if (vol_ui) { memcpy(w, l, len); w += len; } prev_hide = 1; l += len; continue; }
        /* ocultar: "visible":"hide" justo antes del ultimo campo de cada elemento (si no lo lleva ya) */
        if (vol_ui && is_last && !prev_hide && w - o + (t - l) + 24 < (int)sizeof o) { memcpy(w, l, t - l); w += t - l; w += sprintf(w, "\"visible\":\"hide\",\n"); }
        if (w - o + len >= (int)sizeof o) return;
        memcpy(w, l, len); w += len; prev_hide = 0;
        l += len;
    }
    *w = 0;
    if (!strcmp(o, b)) return;
    char tmp[sizeof VS_DLG + 8]; snprintf(tmp, sizeof tmp, "%s.tmp", VS_DLG);
    f = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0664); if (f < 0) return;
    int len = (int)strlen(o); int ok = write(f, o, len) == len; fsync(f); close(f);
    if (ok && !rename(tmp, VS_DLG)) lg("volumen: indicador de %s", vol_ui ? "ByOS" : "HiBy"); else unlink(tmp);
}
/* dialogos de HiBy que ByOS sustituye por los suyos (tarjeta de iOS): el de "actualizando la
 * biblioteca" (libpop.inc.c) no debe verse nunca. Se vuelve invisible en el tema: textos ocultos y
 * fondo y botones transparentes (ARGB, como su focus_color 0x33000000). Idempotente. */
static void hiby_dlg_quiet(const char *path)
{
    static char b[8192], o[12000];
    int f = open(path, O_RDONLY | O_CLOEXEC); if (f < 0) return;
    int n = (int)read(f, b, sizeof b - 1); close(f); if (n <= 0) return; b[n] = 0;
    if (strstr(b, "\"byos_quiet\"")) return;
    char *w = o;
    for (char *l = b; *l; ) {
        char *e = strchr(l, '\n'); int len = e ? (int)(e - l + 1) : (int)strlen(l);
        char *t = l; while (t < l + len && (*t == ' ' || *t == '\t')) t++;
        if (w - o + len + 64 >= (int)sizeof o) return;
        if (!strncmp(t, "\"textview\":true", 15)) { memcpy(w, l, t - l); w += t - l; w += sprintf(w, "\"visible\":\"hide\",\n"); }
        if (!strncmp(t, "\"color\":\"0x", 11) || !strncmp(t, "\"focus_color\":\"0x", 17)) {
            const char *q = strchr(t, ':'); memcpy(w, l, q + 1 - l); w += q + 1 - l;
            w += sprintf(w, "\"0x00000000\",\n"); l += len; continue;
        }
        if (!strncmp(t, "\"add_layout\":true", 17)) { memcpy(w, l, t - l); w += t - l; w += sprintf(w, "\"byos_quiet\":true,\n"); }
        memcpy(w, l, len); w += len; l += len;
    }
    *w = 0;
    char tmp[256]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0664); if (f < 0) return;
    int len = (int)strlen(o); int ok = write(f, o, len) == len; fsync(f); close(f);
    if (ok && !rename(tmp, path)) lg("tema: dialogo de HiBy invisible: %s", path); else unlink(tmp);
}
static void hiby_dlgs_quiet(void)
{
    hiby_dlg_quiet("/usr/data/hibymod/theme/layout/theme3/dialog/music_update.dlg");
    hiby_dlg_quiet("/usr/data/hibymod/theme/litegui/theme3/dialog/music_update.dlg");
    /* "Shutting down / 3" al mantener el boton de encendido: ByOS pone su ventana (pwrpop.inc.c) */
    hiby_dlg_quiet("/usr/data/hibymod/theme/layout/theme3/dialog/notice_second.dlg");
    hiby_dlg_quiet("/usr/data/hibymod/theme/litegui/theme3/dialog/notice_second.dlg");
}
static void hud_compose_present_ex(const uint16_t *src, int pill);
/* la capa (barra de inicio) que tenia la pantalla de HiBy al congelarla la pildora o un aviso:
 * se compone encima mientras esta congelada; antes desaparecia en cada pulsacion de volumen */
static const struct sprite *cap_ov, *cap_pend;   /* cap_pend: seen before the first 'C' of a try */
/* the bar goes back into shared memory BEFORE 'R', so the library draws it in the same copy that
 * gives the screen back (otherwise one frame, or up to a main-loop poll, without it) */
static void cap_ov_restore(void);
static void hud_compose_present(const uint16_t *src) { hud_compose_present_ex(src, 1); }
static void hud_compose_present_ex(const uint16_t *src, int pill)
{
    if (!hud_tmp && !(hud_tmp = lazy_alloc((void **)&hud_tmp, HM_FRAME_BYTES, 0))) return;   /* se devuelve en reposo */
    memcpy(hud_tmp, src, HM_FRAME_BYTES);
    /* lo mismo que lleva un fotograma normal, para que nada cambie entre los de la app y los de la
     * pildora (si no: la barra de inicio y la de estado aparecian y desaparecian a cada paso) */
    if (!hud_cap) {
        statusbar_tint(hud_tmp);
        int a = 0, b = 0; homebar_layer(hud_tmp, src, &a, &b);
    } else if (cap_ov == &spr_bar && spr_bar.w) blend_sprite(hud_tmp, &spr_bar, (W - spr_bar.w) / 2, BAR_Y);   /* la barra de las pantallas de HiBy */
    if (pill) hud_overlay(hud_tmp);
    st->fr0_seq++; __sync_synchronize();
    memcpy(fr0_shm, hud_tmp, HM_FRAME_BYTES);
    st->dirty_y0 = 0; st->dirty_y1 = H;
    __sync_synchronize(); st->fr0_seq++;
}
static int hud_main;                        /* 1: llamada desde el bucle principal (se ve el inicio) */
static void hud_frame(void)
{
    /* el atajo de solo filas del inicio vale SOLO si lo que se ve es el inicio (bucle principal):
     * con una app o el Centro de control abiertos encima, launcher_on sigue a 1 y pintaba la
     * franja del inicio por encima de la app */
    if (launcher_on && hud_main) { launcher_present_hud(); return; }
    if (!hud_cap && !st->capture && !st->held) {           /* pantalla de HiBy: tomarla */
        if (ov_cur) cap_pend = ov_cur;                     /* su barra de inicio se sigue viendo (revisor r3) */
        st->ov_on = 0; ov_cur = 0; cmd('C');
        double t = now_ms(); while (!st->capture && now_ms() - t < 200) msleep(2);
        if (!st->capture) return;                          /* otro intento: cap_pend se conserva */
        cap_ov = cap_pend; cap_pend = 0;
        hud_cap = 1; hud_base_ok = 0;
    }
    const uint16_t *src = hud_cap ? fr1 : fr0;
    if (hud_cap) {
        if (!hud_base) { hud_base = lazy_alloc((void **)&hud_base, HM_FRAME_BYTES, 0); hud_base_ok = 0; }
        if (hud_base && !hud_base_ok) { fr1_copy(hud_base, 0, H); hud_base_ok = 1; }
        if (hud_base) src = hud_base;
    }
    uint32_t p = st->presents; double t = now_ms();
    hud_compose_present(src);
    cmd('P'); while (st->presents == p && now_ms() - t < 60) msleep(1);
}
static void hud_end(void)
{
    if (hud_cap) { hud_cap = 0; cap_ov_restore(); cmd('R'); double t = now_ms(); while ((st->capture || st->held) && now_ms() - t < 200) msleep(2); return; }
    if (st->capture && !(launcher_on && hud_main)) {       /* app de ByOS: su imagen, con las mismas capas */
        uint32_t p = st->presents; double t = now_ms();
        /* con la barra de estado y la de inicio como cualquier fotograma de la app: la imagen
         * cruda (fr0) salia un fotograma sin ellas al irse la pildora (parpadeo, soak 12-11) */
        hud_compose_present_ex(fr0, 0);
        cmd('P'); while (st->presents == p && now_ms() - t < 60) msleep(1);
    }
}
/* present() con la pildora activa sobre una app: la compone entera (0 si ya no esta) */
static int hud_owns_frame(void)
{
    if (!hud_active || hud_cap || hud_in) return 0;
    hud_in = 1; int on = hud_update(0); if (on) hud_compose_present(fr0); hud_in = 0;
    return on;
}
/* gancho de present(): una app de ByOS presento; la pildora encima */
static void hud_after_present(void)
{
    if (!hud_active || hud_cap || hud_in) return;
    hud_in = 1;
    if (hud_update(0)) hud_compose_present(fr0);   /* avanza aunque la app no deje tiempo libre */
    hud_in = 0;
}
static void hud_upload(void)
{
    if (st->capture || st->held) return;
    st->ov_seq++; __sync_synchronize();
    memcpy(st->ov_rgb, hud_rgb, sizeof hud_rgb); memcpy(st->ov_a, hud_a, sizeof hud_a);
    st->ov_x = HUD_X; st->ov_y = HUD_Y; st->ov_w = HUD_W; st->ov_h = HUD_H;
    st->ov_on = 1;
    __sync_synchronize(); st->ov_seq++;
    ov_cur = &spr_hud; ov_cx = HUD_X; ov_cy = HUD_Y;
    uint32_t p = st->presents; double t = now_ms();
    cmd('O');
    while (st->presents == p && now_ms() - t < 60) msleep(1);   /* al ritmo del panel */
}
static void update_overlay(void);
static int hiby_modal;                      /* un dialogo de HiBy en pantalla: todo es suyo */
static void hud_key(int code)
{
    double t = now_ms(); vol_key_t = t;
    if (sp_on) { lcd_boost(); return; }           /* su ventana es modal: la rueda no la atraviesa */
    vl_service();                                 /* desarma el aviso oculto de HiBy si aun lo estaba */
    vl_key_event(code);                           /* limite de volumen: ventana propia al pasar de 50 */
    if (!hiby_modal) vl_wheel_key(code == HM_KEY_VUP);   /* por si el reproductor no la aplica */
    if (hiby_modal) { lcd_boost(); lg("volumen: tecla %d (dialogo de HiBy en pantalla)", code); return; }
    /* indicador de HiBy: en sus pantallas lo dibuja el reproductor; nada que hacer aqui */
    if (!vol_ui && !st->capture) { lcd_boost(); lg("volumen: tecla %d (indicador de HiBy)", code); return; }
    if (!hud_active) { hud_shown_at = t; hud_active = 1; hud_bump = 0; int v = read_volume(); if (v >= 0) vol_guess = v; hud_level = vol_guess / 100.0; }
    hud_last_key = t; lcd_boost();
    hud_bump_t = t;                                 /* la pildora se ensancha un instante (iOS), suave */
    /* sin barra de estado (Now Playing): se sigue el paso de la rueda */
    if (!st->vol_now && ocr_volume(st->capture ? fr1 : visible()) < 0) { vol_guess += code == HM_KEY_VUP ? 1 : -1; if (vol_guess < 0) vol_guess = 0; if (vol_guess > 100) vol_guess = 100; }
    lg("volumen: tecla %d (pans al bufer visible: %u)", code, st->same_pans);
}
/* un paso de animacion; devuelve 1 mientras siga activo. present = 0: solo avanza el estado y
 * dibuja la pildora (una app de ByOS esta animando y la pinta encima en su present()) */
static int hud_update(int present_it);
static int hud_step(void) { return hud_update(1); }
static int hud_update(int present_it)
{
    if (!hud_active) return 0;
    double t = now_ms();
    static double last_upd; if (!present_it && t - last_upd < 14) return 1;   /* a ritmo de panel */
    last_upd = t;
    int v = read_volume(); if (v >= 0) vol_guess = v;
    double target = vol_guess / 100.0;
    /* suavizado exponencial (tau 45 ms): estable con cualquier intervalo entre fotogramas y sin
     * pasarse. El muelle de antes, con 40-90 ms entre llamadas, se pasaba y oscilaba (0,03 -> 0,20
     * -> 0,04 en 90 ms con el volumen bajando de 8 a 7: la barra subia y bajaba sola) */
    static double lt; double dms = lt ? t - lt : 16; lt = t; if (dms > 200) dms = 200; if (dms < 0) dms = 0;
    hud_level += (target - hud_level) * (1 - exp(-dms / 45.0));
    if (fabs(target - hud_level) < 0.002) hud_level = target;
    if (hud_level < 0) hud_level = 0; if (hud_level > 1) hud_level = 1;
    /* the swell (iOS): grows while keys keep coming and relaxes after, never restarting. The old
     * pulse, sin(pi*u) from 0 on every key, made the width saw-tooth on a quick wheel turn (the pill
     * "flickering by itself", owner 12-11; seen frame by frame with the scan log) */
    { double tgt = t - hud_bump_t < 160 ? 1 : 0, tau = tgt > hud_bump ? 55.0 : 140.0;
      hud_bump += (tgt - hud_bump) * (1 - exp(-dms / tau)); if (fabs(tgt - hud_bump) < 0.01) hud_bump = tgt; }
    double in = (t - hud_shown_at) / 220.0; if (in > 1) in = 1;
    double idle = t - hud_last_key;
    double out = idle < 1400 ? 1 : 1 - (idle - 1400) / 300.0;
    /* indicador de HiBy: dura lo que su dialogo (aparece unos ms despues de la tecla) */
    if (!vol_ui) out = (idle < 600 || vs_live_or_grace(t)) && idle < 6000 ? 1 : 0;
    if (out <= 0) {
        hud_active = 0;
        if (!present_it) return 0;            /* la app presentara su siguiente fotograma sin pildora */
        if (launcher_on && hud_main) { launcher_present_hud(); return 0; }
        hud_end();
        update_overlay();
        return 0;
    }
    double e = ease_out(in);
    double o = out < 1 ? out : 1;
    if (perf_on) { static double lt2; if (t - lt2 > 40) { lt2 = t; lg("hud: v=%d raw=%u/%u nivel=%.2f vis=%.2f via=%s cap=%d capt=%d main=%d hb=%.2f", vol_guess, st->vol_now, st->vol_max, hud_level, e * out,
        present_it ? "propio" : "app", hud_cap, (int)st->capture, hud_main, hb_k); } }
    hud_draw(e * out, (12 + 5 * e + 3 * hud_bump) * (0.7 + 0.3 * o), hud_level);
    if (present_it) { hud_in = 1; hud_frame(); hud_in = 0; }
    return 1;
}

/* decide la capa segun lo que se ve */
static int music_on;
static void cap_ov_restore(void)
{
    const struct sprite *s = cap_ov; cap_ov = 0; cap_pend = 0;
    if (!s || !s->w) return;
    int x = (W - s->w) / 2, y = s == &spr_chev ? CHEV_Y : BAR_Y;
    st->ov_seq++; __sync_synchronize();
    memcpy(st->ov_rgb, s->rgb, s->w * s->h * 2); memcpy(st->ov_a, s->a, s->w * s->h);
    st->ov_x = x; st->ov_y = y; st->ov_w = s->w; st->ov_h = s->h; st->ov_on = 1;
    __sync_synchronize(); st->ov_seq++;
    ov_cur = s; ov_cx = x; ov_cy = y;
}
static void update_overlay(void)
{
    if (st->capture || st->held || hud_active || launcher_on || hiby_modal) return;
    if (stream_orig) { if (st->ov_on) { st->ov_on = 0; ov_cur = 0; cmd('O'); } return; }
    /* mirar la imagen visible sin la capa */
    const uint16_t *v = visible();
    /* arranque: nada encima de la animacion mientras hibyboot la muestra. (Antes se esperaba a
     * ver el inicio DESDE aqui, pero con el inicio de ByOS activo esta funcion no se llama: la
     * barra de inicio no salia en los dos primeros minutos tras cada arranque.) */
    if (!access("/tmp/hibyos_boot", F_OK)) { overlay(0, 0, 0); return; }
    int plane = is_plane(v), cc = is_cc(v);
    /* Over HiBy's screens nothing is drawn any more (no home bar, no music chevron): the library
     * pasted it into every HiBy frame, and when HiBy redrew the buffer on screen the bar vanished
     * and came back (flicker, 13-11). The bottom swipe still works the same, just invisible. */
    overlay(0, 0, 0);
    if (!plane && !cc && is_home(v)) { memcpy(img_cache_home, v, sizeof img_cache_home); have_cache_home = 1; }
}

/* ------------------------------------------------------------------ boot / loading screen
 * From the moment the shell is up until the player shows its first real page, the panel still
 * shows the ByOS logo: the rest frame hibyboot left and then the player's own
 * boot_animation/0.png (the same image), for as long as the player takes to load. For the main
 * loop that was "a HiBy screen" like any other: a swipe up from the bottom took it for an app,
 * shrank it into a card and showed the home screen behind it (up to 3 s, nav_wait) before the
 * logo came back, and the other edges went "back" from it or slid the player or the Control
 * Centre over it (owner, 24-12: the loading screen must not be left like an app).
 * boot_gate is 1 while that screen is in front: edge_dispatch (gestures.inc.c) then runs no
 * system gesture. It goes to 0, for the rest of this start, at the first of:
 *   - the ByOS home is in (launcher_on) or the library has put it in a frame (home_hits);
 *   - the player shows a page of its own: one with the status bar, its home, or Now Playing;
 *   - BOOT_GATE_MS after this shell reached its main loop, whatever is on screen (a player
 *     stuck on the logo, a first page with no status bar): the gestures never stay blocked.
 * BOOT_SHOWN (tmpfs) remembers it: the player starts once per power-on (hiby_player.sh restarts
 * the device when it exits), so a shell started again later in the same start (rejuvenated,
 * crashed, restarted by an update) blocks nothing. */
#define BOOT_SHOWN "/tmp/hibymod/boot_shown"
#define BOOT_GATE_MS 60000
static int boot_gate; static double boot_gate_t0;
static void boot_gate_start(void)
{
    boot_gate_t0 = now_ms();
    boot_gate = access(BOOT_SHOWN, F_OK) != 0;
    if (boot_gate) lg("arranque: pantalla de carga delante, sin gestos de sistema hasta la primera pantalla (como mucho %d s)", BOOT_GATE_MS / 1000);
}
static void boot_gate_tick(void)
{
    if (!boot_gate) return;
    const char *why = 0;
    if (launcher_on || st->home_hits) why = "inicio de ByOS";
    else if (now_ms() - boot_gate_t0 > BOOT_GATE_MS) why = "tiempo maximo";
    else {
        const uint16_t *v = fr1;                 /* the player's last frame, captured or not */
        if (has_statusbar(v) || is_home(v) || is_plane(v)) why = "pantalla del reproductor";
    }
    if (!why) return;
    boot_gate = 0;
    mkdir("/tmp/hibymod", 0755);
    { int f = open(BOOT_SHOWN, O_WRONLY | O_CREAT | O_CLOEXEC, 0644); if (f >= 0) close(f); }
    lg("arranque: fin de la pantalla de carga a los %.1f s del bucle (%s): gestos de sistema activos", (now_ms() - boot_gate_t0) / 1000, why);
}
/* 1 while the boot / loading screen is what is on screen (looked at again right now) */
static int boot_gate_up(void) { boot_gate_tick(); return boot_gate; }

/* ------------------------------------------------------------------ launcher */
static void draw_toast(uint16_t *dst);
static int back_zone(int sx, int sy);
#define G_TOP 48        /* zona de arriba (centro de control / reproductor): el dedo real llega a y 34-39 */
static int np_card(uint16_t *d);
static int np_app_run(const uint16_t *home, int ix, int iy);
static int own_home_gesture(int sx, int sy, int self);
static uint16_t *own_card; static int own_card_app;   /* captura de la ultima app propia (nowui.inc.c) */
static int app_back_gesture(int sx, int sy);
/* ByOS Sync (sync.inc.c): option saved in launcher.conf, row of the Settings root */
static int sync_wifi_on;
static void nav_sync(void);
/* 1.2.4: pause the stock UI's unused pollers while ByOS is in front (experimental, Settings >
 * Developer, saved as "park" in launcher.conf; the shim does the work, see hm_shared.h v9) */
static int park_on;
static const char *v_sync_root(void);
#include "i18n.inc.c"
#include "text.inc.c"
#include "launcher.inc.c"
#include "launcher_touch.inc.c"
#include "settings.inc.c"
#include "kb_ime.inc.c"                 /* teclado: distribuciones de los 13 idiomas, hangul, kana, pinyin */
#include "keyboard.inc.c"
#include "hibykb.inc.c"                  /* el teclado de ByOS sobre el T9 de HiBy */
#include "tageditor.inc.c"
#include "nowplaying.inc.c"
static void play_mem_room(void);        /* memory before a play request (next to mem_watch, further down) */
#define PC_MEM_ROOM() play_mem_room()
#include "playctl.inc.c"
#include "history.inc.c"               /* sonix gap (15-12): historial y Mas escuchadas (lo anota el hilo de nowplay) */
#include "scrobble_core.inc.c"          /* scrobbling (15-12): Last.fm y ListenBrainz (cola, reglas, red) */
#include "nowplay.inc.c"
#include "files.inc.c"
#include "gestures.inc.c"
#include "power.inc.c"
/* gestor de memoria y de recursos (mas abajo): datos para Ajustes > General > Memoria */
static int memg_trims, memg_last_before, memg_last_after, guard_changes; static double memg_last_t;
static int mem_avail_kb(void);
static int mem_room_kb(int *avail);
static void mem_trim(const char *why);
#include "settings_app.inc.c"
#include "cc.inc.c"
#include "ota.inc.c"
#include "lyrics.inc.c"
#include "music.inc.c"
#include "nowui.inc.c"
#include "widgets.inc.c"
#include "hpk.h"
#include "hpk.inc.c"
#include "store.inc.c"
#include "books.inc.c"
#include "wireless.inc.c"
#include "freemusic.inc.c"
#include "radio.inc.c"                 /* app Radio (emisoras por internet; ayudante hibynet radio) */
#include "autoeq.inc.c"                /* sonix gap (15-12): PEQ > Buscar en AutoEq (perfil por modelo de auriculares) */
#include "dacamp.inc.c"                /* dac app (15-12): el modo DAC USB como un ampli de valvulas */
#include "podcast.inc.c"               /* Podcasts (15-12): directorio, suscripciones, descargas, escucha */
#include "ytmusic.inc.c"               /* Música online: interfaz sin servicio; lo pone un paquete con provides=onlinemusic (docs/YT_MUSIC.md) */
#include "ccbt.inc.c"                  /* modulo de Bluetooth del centro de control */
#include "ccair.inc.c"                 /* modo avion y boton de Wi-Fi del centro de control */
#include "libpop.inc.c"                /* aviso "Actualizando la biblioteca" (lo presenta syspop) */
#include "vollimit.inc.c"              /* limite de volumen seguro de la UE y su aviso */
#include "pwrpop.inc.c"                /* el boton de encendido mantenido: ventana "Apagando" */
#include "dlgpop.inc.c"                /* HiBy's dialogs as ByOS sheets (presented by syspop) */
#include "usbpop.inc.c"                /* USB storage: the card on the computer, ByOS steps aside (presented by syspop) */
#include "syspop.inc.c"                /* avisos del sistema sobre cualquier pantalla */
#include "sync.inc.c"                  /* ByOS Sync: demonio hibysync, pagina de Ajustes y avisos de emparejamiento */
#include "cfgsync.inc.c"               /* Companion inbox: settings, audio content and the Spotify hand-off from the apps (docs/COMPANION_SYNC.md) */
#include "backup.inc.c"                /* Ajustes > General > Copia de seguridad: ByOS backups on the card (backup_core.inc.c) */
#include "health.inc.c"                /* a good start (safe-mode counter) and HiBy's settings kept safe (user.ini) */

/* ------------------------------------------------------------------ volumen de la barra */
/* Lee la cifra del volumen de la barra de estado del reproductor (fondo negro): cada
 * digito se compara con los de la fuente del sistema a 16 px (la misma que usa HiBy). */
static float ocr_fg(uint16_t p)
{
    int r = (p >> 11) << 3, g = ((p >> 5) & 63) << 2, b = (p & 31) << 3, m = r > g ? r : g; if (b > m) m = b;
    return m / 255.f;
}
#ifdef HM_MODEL_R1
#include "digits_r1.h"                  /* the R1's stock bar: its own figures and place */
#else
#include "digits.h"
#endif
/* Plantillas binarias reales de HiBy (digits.h); cada digito de la barra (fondo negro) se
 * compara con desplazamientos de +-1 px y gana el de menos pixeles distintos. */
static int ocr_on(const uint16_t *img, int x, int y) { return ocr_fg(img[y * W + x]) > 0.55f; }
/* cifras del volumen en la barra de ByOS (theme/topbar.py: topbar_nv_speaker en x=144) */
#define VOL_X0 TOPBAR_VOL_X0
#define VOL_X1 TOPBAR_VOL_X1
static int ocr_volume(const uint16_t *img)
{
    if (!img || !has_statusbar(img)) return -1;
    int x = VOL_X0, val = 0, nd = 0;
    while (x < VOL_X1 && nd < 3) {
        while (x < VOL_X1) { int any = 0; for (int y = 4; y < 25; y++) if (ocr_on(img, x, y)) { any = 1; break; } if (any) break; x++; }
        if (x >= VOL_X1) break;
        int s = x;
        for (;;) { int any = 0; for (int y = 4; y < 25; y++) if (ocr_on(img, x, y)) { any = 1; break; } if (!any || x >= VOL_X1 + 6) break; x++; }
        int e = x, top = 99, bot = -1;
        for (int y = 4; y < 25; y++) for (int xx = s; xx < e; xx++) if (ocr_on(img, xx, y)) { if (y < top) top = y; if (y > bot) bot = y; }
        int hgt = bot - top + 1;
        if (hgt < 10 || hgt > 14 || e - s > 11) break;                 /* icono, no digito */
        int best = -1; float be = 1e9f;
        for (int d = 0; d <= 9; d++) {
            const struct dtpl *T = &DIGITS[d];
            for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                int bw = T->w > e - s ? T->w : e - s, bh = T->h > hgt ? T->h : hgt, diff = 0;
                for (int yy = 0; yy < bh; yy++) for (int xx = 0; xx < bw; xx++) {
                    int tv = (xx < T->w && yy < T->h) ? T->rows[yy][xx] == '#' : 0;
                    int px = s + xx + dx, py = top + yy + dy;
                    int iv = (px >= 0 && px < W && py >= 0 && py < H) ? ocr_on(img, px, py) : 0;
                    diff += tv != iv;
                }
                float sc = diff / (float)(bw * bh);
                if (sc < be) { be = sc; best = d; }
            }
        }
        if (best < 0 || be > 0.22f) break;
        val = val * 10 + best; nd++;
    }
    return nd && val <= 100 ? val : -1;
}

/* ------------------------------------------------------------------ Now Playing -> inicio */
/* Desde la flecha inferior de Now Playing, hacia arriba: la tarjeta se encoge siguiendo al
 * dedo (como cerrar una app en iOS) y deja ver el inicio; al soltar se completa o vuelve. */
static void plane_frame(const uint16_t *home_dim, const uint16_t *plane, double p)
{
    if (p < 0) p = 0; if (p > 1) p = 1;
    double s = 1 - 0.62 * p;
    int w = (int)(W * s), h = (int)(H * s);
    int x = (W - w) / 2, y = (int)((H - h) * 0.42 - 40 * p);
    memcpy(fr0, home_dim, HM_FRAME_BYTES);
    draw_scaled(fr0, plane, x, y, w, h, (float)(28 * p + (p > 0 ? 6 : 0)));
}
static void plane_home_drag(int sy)
{
    uint16_t *plane = img_sheet, *home = img_base, *home_dim = img_app;
    memcpy(plane, visible(), HM_FRAME_BYTES);
    if (st->ov_saved) for (uint32_t r = 0; r < st->ov_uh; r++)        /* sin la flecha */
        memcpy(plane + (st->ov_uy + r) * W + st->ov_ux, st->ov_under + r * st->ov_uw, st->ov_uw * 2);
    if (launcher_enabled) render_launcher(home, now_ms());
    else if (have_cache_home) memcpy(home, img_cache_home, HM_FRAME_BYTES);
    else memset(home, 0, HM_FRAME_BYTES);
    dim_buf(home_dim, home, W * H, 22);
    have_under = 0;
    cmd('C');
    double tc = now_ms(); while (!st->capture && now_ms() - tc < 200) msleep(2);
    if (!st->capture) return;
    ov_cur = 0;
    struct pkt p; double vel = 0, lt = now_ms(); int ly = sy; double prog = 0;
    for (;;) {
        int got = read_pkt(&p, 0);
        while (got && p.down && read_pkt(&p, 0)) {}
        if (got) {
            if (!p.down) break;
            double t = now_ms(); if (t > lt) vel = 0.6 * vel + 0.4 * (p.y - ly) / (t - lt);
            ly = p.y; lt = t;
        }
        prog = (sy - ly) / 340.0;
        plane_frame(home_dim, plane, prog);
        present();
        if (!cur_down) break;
    }
    if (prog > 0.22 || vel < -0.45) {
        lg("Now Playing -> inicio");
        nav_start(NAV_HOME);
        double t0 = now_ms(), p0 = prog < 0 ? 0 : prog;
        for (;;) {   /* la tarjeta se va hacia el centro y el inicio recupera su brillo */
            double t = (now_ms() - t0) / 240.0; if (t > 1) t = 1;
            double e = ease_out(t), pr = p0 + (1.0 - p0) * e;
            int k = 22 + (int)(10 * e);
            dim_buf(fr0, home, W * H, k);
            if (t < 1) {
                double s = (1 - 0.62 * pr) * (1 - 0.7 * e);      /* encoge mas al final */
                int w = (int)(W * s), h = (int)(H * s);
                int x = (W - w) / 2, y = (int)((H - h) * 0.42 - 40 * pr);
                draw_scaled(fr0, plane, x, y, w, h, (float)(34 * pr));
            }
            present();
            if (t >= 1) break;
        }
        memcpy(fr0, home, HM_FRAME_BYTES); present();
        nav_wait(3000);
        if (!launcher_resume()) cmd('R');
        return;
    }
    double t0 = now_ms(), p0 = prog;   /* no llega: vuelve con un pequeno rebote */
    for (;;) {
        double t = (now_ms() - t0) / 220.0; if (t > 1) t = 1;
        double e = 1 - (1 - t) * (1 - t) * (1 - t);
        plane_frame(home_dim, plane, p0 * (1 - e));
        present();
        if (t >= 1) break;
    }
    cmd('R');
}

static int launcher_resume(void)
{
    if (!launcher_enabled || !is_home(fr1)) { launcher_on = 0; return 0; }
    launcher_on = 1; widgets_on = 0; stream_orig = 0;
    V.scroll = cur_page * W; V.pressed_app = -1; V.drag_app = -1; V.edit = 0;
    launcher_present();
    lg("launcher de vuelta");
    return 1;
}

/* ------------------------------------------------------------------ principal */
static void *map_file(const char *path, size_t size, int create)
{
    int f = open(path, O_RDWR | (create ? O_CREAT : 0), 0600);
    if (f < 0) return 0;
    if (create && ftruncate(f, size)) { close(f); return 0; }
    void *m = mmap(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0);
    close(f);
    return m == MAP_FAILED ? 0 : m;
}

static int open_touch(void)
{
    for (int i = 0; i < 16; i++) {
        char p[32], name[64] = ""; snprintf(p, sizeof p, "/dev/input/event%d", i);
        int f = open(p, O_RDONLY);
        if (f < 0) continue;
        ioctl(f, EVIOCGNAME(sizeof name), name);
        struct input_id id; ioctl(f, EVIOCGID, &id);
        if (!strcmp(name, TS_NAME) && id.bustype != BUS_VIRTUAL) return f;
        close(f);
    }
    return -1;
}

/* La memoria interna (UBIFS, ~36 MB) va justa y casi llena se vuelve lentisima; la SD sobra.
 * Las caches de las apps (listas y miniaturas de Libros, Vinyl, letras y caratulas, tienda...)
 * se pueden rehacer: /usr/data/hibymod/cache pasa a ser un enlace a ByOS/cache/int de la SD.
 * Sin tarjeta al arrancar, vuelve a ser una carpeta interna (nada se rompe; solo no hay cache). */
static void cache_to_sd(void)
{
    static const char *C = "/usr/data/hibymod/cache", *S = "/usr/data/mnt/sd_0/ByOS/cache/int";
    struct stat sb; int islink = !lstat(C, &sb) && S_ISLNK(sb.st_mode), isdir = !islink && !lstat(C, &sb) && S_ISDIR(sb.st_mode);
    if (sd_mounted()) {
        /* the project was called HiByOS: its SD folder becomes ByOS (the installer merges the
         * case where both exist) and a cache link to the old folder is redone */
        if (!access("/usr/data/mnt/sd_0/HiByOS", F_OK) && access("/usr/data/mnt/sd_0/ByOS", F_OK)
            && !rename("/usr/data/mnt/sd_0/HiByOS", "/usr/data/mnt/sd_0/ByOS")) lg("SD: carpeta HiByOS -> ByOS");
        if (islink) {
            char t[200]; ssize_t n = readlink(C, t, sizeof t - 1);
            if (n > 0 && (t[n] = 0, !strcmp(t, S)) && !access(S, W_OK)) return;
            unlink(C); islink = 0;
        }
        mkdir("/usr/data/mnt/sd_0/ByOS", 0755);
        mkdir("/usr/data/mnt/sd_0/ByOS/cache", 0755); mkdir(S, 0755);
        if (access(S, W_OK)) return;
        if (isdir) { if (system("rm -rf /usr/data/hibymod/cache")) {} }
        if (symlink(S, C)) { lg("cache: no se pudo enlazar a la SD (%s)", strerror(errno)); mkdir(C, 0755); }
        else lg("cache: en la SD (%s)", S);
    } else if (islink) {
        /* SD aun sin montar (al arrancar tarda unos segundos) o en el PC por USB: se deja el
         * enlace (escribir falla sin mas) en vez de crear la cache en la memoria interna, que va
         * justa; guard_tick lo vuelve a mirar cada 10 s */
        static int said; if (!said) { said = 1; lg("cache: SD no montada, se espera"); }
    }
}

/* ------------------------------------------------------------------ arranque que se repara solo
 * ASSETS/starts cuenta los arranques seguidos que no llegaron a 25 s de vida. Con 2 seguidos se
 * apartan los ficheros de estado (pueden haber quedado a medias tras un apagado brusco) y se
 * arranca con los valores de fabrica; con 4, tambien las caches. Los apartados quedan como
 * *.bad (uno por fichero, se sobrescribe) para poder mirarlos. */
#define STARTS_FILE ASSETS "/starts"
static int starts_pending;                     /* hay que poner el contador a 0 cuando llevemos 25 s */
static double starts_t0;
static void starts_write(int n)
{
    FILE *f = fopen(STARTS_FILE ".tmp", "w"); if (!f) return;
    fprintf(f, "%d\n", n); fflush(f); fsync(fileno(f)); fclose(f);
    rename(STARTS_FILE ".tmp", STARTS_FILE);
}
static void self_heal(void)
{
    int n = 0; FILE *f = fopen(STARTS_FILE, "r"); if (f) { if (fscanf(f, "%d", &n) != 1) n = 0; fclose(f); }
    if (n < 0 || n > 1000) n = 0;
    /* Solo ante un bucle de cierres de verdad (5 arranques seguidos sin llegar a 25 s): con 2
     * bastaban dos reinicios del vigilante o de desarrollo y el usuario perdia sus ajustes
     * (widgets desactivados que volvian). */
    if (n >= 4) {
        static const char *st_files[] = { ASSETS "/launcher.conf", "/usr/data/hibymod/power.conf", ASSETS "/airplane",
                                          "/usr/data/hibymod/appdata/radio/config", 0 };
        for (int i = 0; st_files[i]; i++) if (!access(st_files[i], F_OK)) {
            char bad[300]; snprintf(bad, sizeof bad, "%s.bad", st_files[i]);
            rename(st_files[i], bad); lg("auto-reparacion: %s apartado", st_files[i]);
        }
        if (n >= 5) unlink(ASSETS "/launcher.conf.bak");   /* la copia anterior tampoco arranca */
    }
    if (n >= 6) {
        struct stat sb;
        if (!lstat("/usr/data/hibymod/cache", &sb)) { if (S_ISLNK(sb.st_mode)) unlink("/usr/data/hibymod/cache"); else if (system("rm -rf /usr/data/hibymod/cache")) {} }
        if (sd_mounted() && system("rm -rf /usr/data/mnt/sd_0/ByOS/cache/int /usr/data/mnt/sd_0/ByOS/cache/music")) {}
        lg("auto-reparacion: caches borradas");
    }
    if (n) lg("arranque %d seguido sin llegar a 25 s", n + 1);
    starts_write(n + 1); starts_pending = 1; starts_t0 = now_ms();
}
static void starts_tick(void)
{
    if (starts_pending && now_ms() - starts_t0 > 25000) { starts_pending = 0; starts_write(0); }
}

/* ------------------------------------------------------------------ Wi-Fi: supresion de ACK de TCP
 * El driver de Broadcom (cywdhd, BCM43438) trae activada la "supresion de ACK de TCP": con
 * trafico TCP sostenido (radio por internet, descargas, ADB por Wi-Fi) agota su reserva de
 * bloques ("No more free tdata_psh_info", miles de lineas) y el nucleo acaba cayendo
 * (hibymod/logs/crash_*.txt). Se desactiva con la variable del driver "tcpack_suppress" (ioctl
 * privado de DHD); se vuelve a mirar cada 30 s por si el Wi-Fi se reinicio. Si el driver no la
 * conoce, el ioctl falla y no pasa nada. */
struct dhd_ioc { uint32_t cmd; void *buf; uint32_t len, set, used, needed, driver; };
static int dhd_iovar(int s, int set, uint32_t *val)
{
    char b[32]; memset(b, 0, sizeof b);
    strcpy(b, "tcpack_suppress"); memcpy(b + 16, val, 4);
    struct dhd_ioc io = { set ? 3 /* DHD_SET_VAR */ : 2 /* DHD_GET_VAR */, b, 20, (uint32_t)set, 0, 0, 0x00444944 /* DHD_IOCTL_MAGIC */ };
    struct ifreq ifr; memset(&ifr, 0, sizeof ifr); strcpy(ifr.ifr_name, "wlan0"); ifr.ifr_data = (void *)&io;
    if (ioctl(s, SIOCDEVPRIVATE, &ifr) < 0) return -errno;
    if (!set) memcpy(val, b, 4);
    return 0;
}
static void wifi_tcpack_off(void)
{
    static double next; static int said; double t = now_ms();
    if (t < next) return;
    next = t + 30000;
    int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0); if (s < 0) return;
    uint32_t v = 0; int r = dhd_iovar(s, 0, &v);
    if (!r && v) { uint32_t z = 0; int w = dhd_iovar(s, 1, &z); lg("wifi: tcpack_suppress %u -> 0 (%s)", v, w ? strerror(-w) : "ok"); }
    else if (r && r != -ENODEV && !said) { said = 1; lg("wifi: tcpack_suppress no disponible (%s)", strerror(-r)); }
    close(s);
}

/* ------------------------------------------------------------------ primera puesta en marcha
 * En una instalacion limpia el inicio de ByOS no puede tapar al de fabrica hasta que el
 * reproductor carga launcher/mirror.png, y solo lo hace al arrancar. Sin esto se veia el menu
 * original por encima de ByOS hasta que alguien reiniciaba. Aqui: en reposo se genera el
 * espejo y, si el instalador aun no lo ha activado, se reinicia UNA vez (sin musica sonando). */
/* Reiniciar de verdad: en este aparato "reboot" lo APAGA (hay que encenderlo a mano). El
 * watchdog de hardware abierto y sin alimentar reinicia el chip en ~30 s y arranca solo.
 * El descriptor se queda abierto en este proceso (al cerrarlo el controlador lo desactiva). */
static void sys_restart(void)
{
    sync();
    int f = open("/dev/watchdog", O_WRONLY), e = errno;
    if (f < 0 && e == EBUSY) {
        /* /dev/watchdog admits one opener and hibyguard holds it (armed at boot): "reboot" here
         * would power the player off. Ask the guard, which restarts through its own descriptor
         * (hibyguard.c REBOOT_REQ, checked every second; "requested" restarts never count as
         * watchdog restarts). */
        int r = open("/tmp/hibymod/guard_reboot", O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
        if (r >= 0) { close(r); lg("reinicio: watchdog en uso por hibyguard, reinicio pedido al guardian"); return; }
    }
    health_uncount("shell");                 /* a restart asked for: not a failed start (health.inc.c) */
    if (f < 0) { lg("reinicio: sin watchdog (%s), se usa reboot", strerror(e)); if (system("reboot")) {} return; }
    if (write(f, "1", 1) != 1) lg("reinicio: watchdog sin escritura");
    lg("reinicio: watchdog armado (~30 s)");
    /* no se cierra f */
}
#define FIRST_SETUP_DONE "/usr/data/hibymod/first_setup_reboot"
static void first_setup_tick(void)
{
    static double next; double t = now_ms();
    if (t < next) return;
    next = t + 3000;
    /* HiBy R1 too (theme2, mirror.png at panel size: see MIRROR_DIR in launcher.inc.c). Without the
     * ByOS theme installed, mirror_save() does nothing and MIRROR_PNG never appears: no restart. */
    if (mirror_dirty && !launcher_on) mirror_save();
    if (access(MIRROR_PNG, F_OK) || !access("/usr/data/hibymod/mirror_on", F_OK) || !access(FIRST_SETUP_DONE, F_OK)) return;
    if (st->pcm_open && t - st->pcm_last_ms < 2000) return;          /* sonando: esperar */
    int f = open(FIRST_SETUP_DONE, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f < 0) return; close(f);
    lg("primera puesta en marcha: espejo del inicio listo, reiniciando para activarlo");
    sys_restart();
}

/* ------------------------------------------------------------------ gestor de recursos
 * Vigilante silencioso (cada 10 s en reposo, ~1 ms): reparte prioridades para que, si falta
 * memoria o CPU, ceda siempre lo prescindible y nunca el sonido.
 *   - memoria (oom_score_adj; el nucleo mata primero al de valor mas alto):
 *       reproductor sonando -1000/-900 (el audio, siempre reservado) > shell -800 >
 *       lo esencial del sistema (adbd, Wi-Fi, sys_server, dbus, Bluetooth) -500 >
 *       apps de la tienda 0 > ayudantes de ByOS (caratulas, red, etiquetas, mezclas) 600:
 *       los primeros en ceder.
 *       17-12 (presupuesto dinamico): el reproductor PARADO baja a -500 (hibyguard lo aplica;
 *       aqui solo como reserva si el guardia no corre). No es memoria apartada: su RSS es
 *       sobre todo codigo/librerias mapeadas que el nucleo puede reutilizar; asi la RAM de un
 *       reproductor en pausa queda disponible para la app en primer plano y, si el sistema se
 *       queda sin memoria de verdad, el OOM se lo lleva antes que al shell o a esa app (con el
 *       aparato sin memoria de verdad algo tiene que morir; el reproductor parado es la
 *       eleccion menos visible). Sonando vuelve a -1000 en <10 s (protege el camino de audio).
 *   - CPU: los ayudantes van con nice 10 como minimo (el reproductor ya tiene su hilo de audio
 *     en tiempo real; ver hibymod_disp.c).
 * Solo escribe cuando el valor no es ya el que toca. */
struct guard_rule { const char *comm; int oom, nice; };
static const struct guard_rule guard_rules[] = {
    { "system_main_thr", -900, -99 }, { "hiby_player", -900, -99 },   /* sonando; parado lo baja hibyguard (-500) */
    { "hibyshell", -800, -99 },
    { "adbd", -500, -99 }, { "wpa_supplicant", -500, -99 }, { "sys_server", -500, -99 },
    { "dbus-daemon", -500, -99 }, { "bluetoothd", -400, -99 }, { "bluealsa", -400, -99 },
    { "hibywall", 600, 10 }, { "hibynet", 600, 10 }, { "hibytag", 600, 10 }, { "hibymix", 600, 10 },
    { "hibysync", 600, 19 },          /* ByOS Sync: only its nice; it owns its oom_score_adj (-700 with a session, 600 idle) */
};
/* hibyguard es el dueno del oom_score_adj del reproductor (sonando/parado); si el usuario lo
 * desactiva (guard_off) o el guardia murio, la reserva la pone el shell con el mismo criterio
 * (guard_tick ve si corre en su misma pasada por /proc: antes era otra pasada entera cada vez) */
/* sonando = el PCM esta abierto y se le escribio hace menos de 2 s (hm_shared.h; igual que
 * hibyguard, que lee el mismo estado compartido) */
static int player_oom_adj(void)
{
    return (st && st->pcm_open && now_ms() - (double)st->pcm_last_ms < 2000) ? -900 : -500;
}
/* -700 is the reserve a ByOS component takes on purpose while someone waits for its work: hibytag
 * gives it to itself while it copies or swaps the library database (htdb_protect), hibysync while
 * it has a session (and what it starts inherits it). A helper fresh from the shell has the
 * shell's -800 instead, so exactly -700 is never an accident. Before, the helpers' rule (600)
 * was written over it within 10 s and the memory watchers then cut hibytag in the middle of the
 * database (they spare it only at -500 or below). Now only force takes a -700 away: the player's
 * planned drop, and hibynet's, whose reserve is the shell's own to give and take (guard_tick). */
#define GUARD_HELD_ADJ (-700)
static int guard_write(const char *path, int v, int force)
{
    char cur[16] = ""; int f = open(path, O_RDONLY | O_CLOEXEC);
    if (f >= 0) { ssize_t n = read(f, cur, sizeof cur - 1); close(f); if (n > 0) { cur[n] = 0; int c = atoi(cur); if (c == v || (!force && ((v < 0 && c < v) || (c == GUARD_HELD_ADJ && v > c)))) return 0; } }   /* mas protegido ya (hibyguard: reproductor -1000, adbd -800; una reserva tomada a proposito): no se le quita, salvo que sea nuestra baja planificada */
    f = open(path, O_WRONLY | O_CLOEXEC); if (f < 0) return -1;
    char b[16]; int n = snprintf(b, sizeof b, "%d", v), ok = write(f, b, n) == n; close(f);
    return ok ? 1 : -1;
}
/* diagnostico: con /tmp/hibymod/memmap, que bloques de 16 KB de los datos estaticos estan en
 * memoria (mincore); se cruzan con los simbolos de un binario sin recortar (nm) */
static void memmap_dump(void)
{
    if (access("/tmp/hibymod/memmap", F_OK)) return;
    unlink("/tmp/hibymod/memmap");
    FILE *m = fopen("/proc/self/maps", "r"); if (!m) return;
    char l[256]; unsigned long a0 = 0, a1 = 0, prev = 0; int found = 0;
    while (fgets(l, sizeof l, m)) {
        unsigned long x, y; char perm[8]; if (sscanf(l, "%lx-%lx %7s", &x, &y, perm) != 3) continue;
        if (!found) {
            if (strstr(l, "hibyshell") && perm[1] == 'w') { prev = y; continue; }  /* segmento de datos */
            if (prev && x == prev && perm[1] == 'w' && !strchr(l, '/')) { a0 = x; a1 = prev = y; found = 1; }
        } else if (x == prev && perm[1] == 'w' && !strchr(l, '/')) { a1 = prev = y; }   /* trozos tras drop_pages */
        else break;
    }
    fclose(m);
    if (!a0) return;
    FILE *o = fopen("/tmp/hibymod/memmap.txt", "w"); if (!o) return;
    size_t n = (a1 - a0) / 4096; unsigned char *v = malloc(n); if (!v) { fclose(o); return; }
    if (mincore((void *)a0, a1 - a0, v)) { free(v); fclose(o); return; }
    fprintf(o, "bss %lx %lx\n", a0, a1);
    for (size_t i = 0; i < n; i += 4) { int k = 0; for (int j = 0; j < 4 && i + j < n; j++) k += v[i + j] & 1; if (k) fprintf(o, "%lx %d\n", a0 + i * 4096, k * 4); }
    free(v);
    /* todas las asignaciones anonimas escribibles (monticulo musl, pilas de hilos, lienzos
     * malloc): KB mapeados y residentes segun mincore */
    m = fopen("/proc/self/maps", "r");
    while (m && fgets(l, sizeof l, m)) {
        unsigned long x, y; char perm[8]; if (sscanf(l, "%lx-%lx %7s", &x, &y, perm) != 3) continue;
        if (perm[0] != 'r' || perm[1] != 'w' || strchr(l, '/')) continue;
        size_t np = (y - x) / 4096; if (!np || np > 16384) continue;
        unsigned char *vv = malloc(np); if (!vv) continue;
        if (!mincore((void *)x, y - x, vv)) {
            int res = 0; for (size_t k = 0; k < np; k++) res += vv[k] & 1;
            if (res) fprintf(o, "map %lx %lx %d %d\n", x, y, (int)(np * 4), res * 4);
        }
        free(vv);
    }
    if (m) fclose(m);
    fclose(o);
}
/* ------------------------------------------------------------------ servicios bajo demanda
 * El reproductor arranca/para shairport (AirPlay) y dmrd (DLNA) con los mensajes ui_post que la
 * libreria manda al cambiar el ajuste (docs/research_settings_api.md). Pero pueden quedar
 * residentes de una sesion anterior (arranque con el ajuste ya apagado, cambio con el
 * reproductor ocupado...): ~0,5 + ~0,9 MB de RAM sin trabajo. Aqui se recogen: si el ajuste esta
 * apagado (confirmado por el reproductor o por user.ini), el demonio fuera, igual que haria
 * HiBy ("killall dmrd"). Solo en esa direccion: si estan encendidos no se tocan. */
static int proc_kill_name(const char *comm)
{
    int killed = 0;
    DIR *d = opendir("/proc"); struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        char pth[64], c[32] = ""; snprintf(pth, sizeof pth, "/proc/%s/comm", e->d_name);
        int f = open(pth, O_RDONLY | O_CLOEXEC); if (f < 0) continue;
        ssize_t n = read(f, c, sizeof c - 1); close(f); if (n <= 0) continue;
        c[n] = 0; if (c[n - 1] == '\n') c[n - 1] = 0;
        if (!strcmp(c, comm) && kill(atoi(e->d_name), SIGTERM) == 0) killed++;
    }
    if (d) closedir(d);
    return killed;
}
/* ------------------------------------------------------------------ the Headphones app is gone
 * A player that updates from a version that had it can still have its daemon running (hibybudsd was
 * started detached and outlives the shell that started it) with its dbus-monitor child, the daemon's
 * files in /tmp, its data folder and, if the install had no file list to compare with, its binary
 * and sprites. All of that goes once, here. On every later start nothing is left, so this is a
 * dozen failed access() calls; the pass over /proc and the waiting are in a thread of their own.
 * The shell restarts in place (execv, same pid), so the daemon can still be its child: every pid
 * is also waited for, or the dead daemon would stay as a zombie until the next reboot. */
#define BUDS_OLD_DATA "/usr/data/hibymod/buds"
static const char *const buds_old_files[] = {
    "/tmp/hibybudsd.pid", "/tmp/hibybuds.cmd", "/tmp/hibybuds.evt", "/tmp/hibybuds.state", "/tmp/hibybudsd.log",
    ASSETS "/hibybudsd", ASSETS "/hibybuds.fake", ASSETS "/cc_buds.ov",
    ASSETS "/icons/headphones_48.ov", ASSETS "/icons/headphones_56.ov", ASSETS "/icons/headphones_64.ov" };
/* the arguments the daemon gave its dbus-monitor, as /proc/<pid>/cmdline has them: a dbus-monitor
 * that lost its parent is ended only if it carries exactly these (never another program's) */
static const char buds_old_mon[] = "/usr/bin/dbus-monitor\0--system\0"
    "type='signal',sender='org.bluez',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'\0"
    "type='signal',sender='org.bluez',interface='org.freedesktop.DBus.ObjectManager'";
static int buds_old_comm(int pid, const char *comm)
{
    char pth[48], c[32] = ""; snprintf(pth, sizeof pth, "/proc/%d/comm", pid);
    int f = open(pth, O_RDONLY | O_CLOEXEC); if (f < 0) return 0;
    ssize_t n = read(f, c, sizeof c - 1); close(f); if (n <= 0) return 0;
    c[n] = 0; if (c[n - 1] == '\n') c[n - 1] = 0;
    return !strcmp(c, comm);
}
static void *buds_old_thread(void *a)
{
    (void)a; thread_nice(10);
    int pids[12], np = 0, nd = 0, mpid[8], mpp[8], mown[8], nm = 0, ended = 0, left = 0;
    DIR *d = opendir("/proc"); struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        char pth[48], b[512], stt = 0; int pid = atoi(e->d_name), pp = -1;
        snprintf(pth, sizeof pth, "/proc/%d/stat", pid);
        int f = open(pth, O_RDONLY | O_CLOEXEC); if (f < 0) continue;
        ssize_t n = read(f, b, sizeof b - 1); close(f); if (n <= 0) continue;
        b[n] = 0; char *c0 = strchr(b, '('), *c1 = strrchr(b, ')');           /* "pid (comm) state ppid ..." */
        if (!c0 || !c1 || c1 < c0 || sscanf(c1 + 1, " %c %d", &stt, &pp) != 2) continue;
        *c1 = 0; c0++;
        if (stt == 'Z') { if (!strcmp(c0, "hibybudsd")) waitpid(pid, 0, WNOHANG); continue; }   /* already dead: only collect it if it is ours */
        if (!strcmp(c0, "hibybudsd")) { if (nd < 4) pids[nd++] = pid; }
        else if (!strcmp(c0, "dbus-monitor") && nm < 8) {
            snprintf(pth, sizeof pth, "/proc/%d/cmdline", pid);
            f = open(pth, O_RDONLY | O_CLOEXEC); n = f >= 0 ? read(f, b, sizeof b) : -1; if (f >= 0) close(f);
            mpid[nm] = pid; mpp[nm] = pp; mown[nm++] = n == (ssize_t)sizeof buds_old_mon && !memcmp(b, buds_old_mon, sizeof buds_old_mon);
        }
    }
    if (d) closedir(d);
    /* its dbus-monitor: the daemon's child, or an orphan (the daemon was killed before) with the
     * daemon's own arguments. Any other dbus-monitor stays */
    np = nd;
    for (int i = 0; i < nm; i++) { int child = 0; for (int k = 0; k < nd; k++) child |= mpp[i] == pids[k]; if (child || (mpp[i] == 1 && mown[i])) pids[np++] = mpid[i]; }
    for (int i = 0; i < np; i++) if (!kill(pids[i], SIGTERM)) ended++;
    /* on SIGTERM the daemon ends its monitor and leaves; one that is inside a BlueZ call gets 2 s */
    for (int w = 0; w < 20 && np; w++) { int alive = 0; for (int i = 0; i < np; i++) { waitpid(pids[i], 0, WNOHANG); alive |= !kill(pids[i], 0); } if (!alive) break; msleep(100); }
    for (int i = 0; i < np; i++) if (buds_old_comm(pids[i], i < nd ? "hibybudsd" : "dbus-monitor")) { kill(pids[i], SIGKILL); waitpid(pids[i], 0, 0); }   /* (not ours: ECHILD at once) */
    for (unsigned i = 0; i < sizeof buds_old_files / sizeof *buds_old_files; i++) if (unlink(buds_old_files[i]) && errno != ENOENT) left++;
    /* the data folder held files only (known devices, preferences, a log): they go one by one and
     * then the folder; never a walk down a tree. Anything else in it stays, and the log says so */
    DIR *bd = opendir(BUDS_OLD_DATA);
    if (bd) {
        while ((e = readdir(bd))) { char p[400]; if (e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2]))) continue; snprintf(p, sizeof p, BUDS_OLD_DATA "/%s", e->d_name); unlink(p); }
        closedir(bd);
        if (rmdir(BUDS_OLD_DATA)) left++;
    }
    lg("auriculares: app retirada, restos borrados (%d procesos terminados%s)", ended, left ? "; algo no se pudo borrar" : "");
    return 0;
}
static void buds_old_cleanup(void)
{
    int any = !access(BUDS_OLD_DATA, F_OK);
    for (unsigned i = 0; !any && i < sizeof buds_old_files / sizeof *buds_old_files; i++) any = !access(buds_old_files[i], F_OK);
    if (!any) return;
    pthread_t th; if (!pthread_create(&th, 0, buds_old_thread, 0)) pthread_detach(th);
}
#define SVC_SWEEP(n) ((n) == 2 || ((n) > 2 && (n) % 30 == 2))   /* rounds of 20 s with the setting off */
static void svc_demand_tick(void)
{
    static double next; double t = now_ms();
    static int ap_off, dl_off;                      /* vueltas seguidas con el ajuste apagado */
    if (t < next) return;
    next = t + 20000;
    if (!ps_thr) ps_start();                        /* hilo de ajustes (256 KB), para poder leer */
    if (!ps_ok[PS_AIRPLAY] || !ps_ok[PS_DLNA]) ps_load_ini();   /* user.ini: valores guardados */
    /* dos vueltas seguidas apagado (40 s): descarta lecturas de user.ini a medias y deja tiempo
     * a que el propio reproductor haya parado el demonio tras el ui_post */
    ap_off = (ps_ok[PS_AIRPLAY] && !ps_v[PS_AIRPLAY] && !ps_queued(PS_AIRPLAY)) ? ap_off + 1 : 0;
    dl_off = (ps_ok[PS_DLNA] && !ps_v[PS_DLNA] && !ps_queued(PS_DLNA)) ? dl_off + 1 : 0;
    /* each look is a pass over /proc, in the interface's thread: when the setting has just been
     * seen off twice, and then once every 10 min in case the daemon came back. Before, both
     * passes ran every 20 s for as long as the settings stayed off, which is the usual state. */
    if (SVC_SWEEP(ap_off) && proc_kill_name("shairport"))
        lg("streaming: AirPlay apagado -> shairport fuera (~0,5 MB)");
    if (SVC_SWEEP(dl_off) && proc_kill_name("dmrd"))
        lg("streaming: DLNA apagado -> dmrd fuera (~0,9 MB)");
}
/* 1.2.4 (hm_shared.h v9): keep the parking lease while the shell owns the screen and the
 * option is on; called from the idle loop, so a busy, stuck or dead shell lets it run out and the
 * shim resumes the threads by itself. 0 = stop now (FUTEX_WAKE: the shim notices at once). */
static void park_lease(int on)
{
    if (!st || !st->park_ver) return;
    uint32_t v = on ? (np_ms() + 6000) | 1 : 0;
    if (!on && !st->park_lease_ms) return;
    st->park_lease_ms = v;
    syscall(SYS_futex, &st->park_lease_ms, 1 /* FUTEX_WAKE */, 1, 0, 0, 0);
}
static void park_tick(void)
{
    static double next; double t = now_ms();
    if (t < next) return;
    next = t + 2000;
    park_lease(park_on && st && st->capture && !st->held);
    static uint32_t xr;                           /* audio underruns counted by the shim */
    static uint32_t xt;
    if (st && (st->pcm_xruns != xr || st->pcm_xruns_tc != xt)) {
        lg("audio: %u cortes (underrun) a mitad de pista, %u al empezar pista o saltar", st->pcm_xruns, st->pcm_xruns_tc);
        xr = st->pcm_xruns; xt = st->pcm_xruns_tc;
    }
}
static void guard_tick(void)
{
    static double next; double t = now_ms();
    if (t < next) return;
    next = t + 10000;
    memmap_dump();                                /* diagnostico bajo demanda (fichero disparador) */
    lib_auto_tick();                              /* biblioteca tras descargas (sysset.inc.c) */
    vl_tick();                                    /* limite de volumen (vollimit.inc.c) */
    cache_to_sd();                                /* la SD pudo montarse (o volver del PC) */
    svc_demand_tick();                            /* shairport/dmrd fuera si su ajuste esta apagado */
    DIR *d = opendir("/proc"); if (!d) return;
    struct dirent *e; int changed = 0;
    int guard_seen = 0, pl_pid[2], pl_n = 0;      /* hibyguard runs; the player (its turn comes after the pass) */
    while ((e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        char p[64], comm[32] = ""; snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        int f = open(p, O_RDONLY | O_CLOEXEC); if (f < 0) continue;
        ssize_t n = read(f, comm, sizeof comm - 1); close(f);
        if (n <= 0) continue;
        comm[n] = 0; if (comm[n - 1] == '\n') comm[n - 1] = 0;
        if (!strcmp(comm, "hibyguard")) { guard_seen = 1; continue; }
        for (unsigned i = 0; i < sizeof guard_rules / sizeof *guard_rules; i++) {
            if (strcmp(comm, guard_rules[i].comm)) continue;
            /* the player: hibyguard applies its value (sounding -1000, stopped -500, every 10 s);
             * whether the guard runs is only known when this pass is over */
            if (!strcmp(comm, "system_main_thr") || !strcmp(comm, "hiby_player")) { if (pl_n < 2) pl_pid[pl_n++] = atoi(e->d_name); break; }
            snprintf(p, sizeof p, "/proc/%s/oom_score_adj", e->d_name);
            /* lo que esta sonando hereda la reserva: con la radio en marcha su ayudante de red
             * queda justo detras del reproductor (y sin nice), no entre lo prescindible. Los
             * ayudantes de Podcasts en primer plano (feed, busqueda, descarga o reproduccion en
             * curso) tienen la misma reserva: matarlos a medias cortaba la descarga y dejaba
             * "no se pudo bajar" justo en los podcasts buscados, que aun no estan en cache. */
            int radio = ((!strcmp(comm, "hibynet") && (ra_active() || pd_net_foreground() || ym_net_foreground())) || (fg_helper_pid && atoi(e->d_name) == (int)fg_helper_pid));
            /* hibysync sets its own value (one owner): before, this rule wrote 600 over the 0
             * the daemon left after a transfer with the phone still connected, and hibyguard
             * then cut it */
            int own = !strcmp(comm, "hibysync");
            /* hibynet's reserve is the shell's (given just below while something of ours plays or
             * waits): when that is over the shell takes it back. Any other helper at -700 gave
             * it to itself and keeps it (GUARD_HELD_ADJ). */
            int ours = !radio && !strcmp(comm, "hibynet");
            if (!own && guard_write(p, radio ? -700 : guard_rules[i].oom, ours) > 0) changed++;
            if (radio) break;
            if (guard_rules[i].nice > -99) {
                int pid = atoi(e->d_name);
                errno = 0; int nv = getpriority(PRIO_PROCESS, (id_t)pid);
                if (!errno && nv < guard_rules[i].nice && !setpriority(PRIO_PROCESS, (id_t)pid, guard_rules[i].nice)) changed++;
            }
            break;
        }
    }
    closedir(d);
    /* sin guardia, el shell pone el valor del reproductor (y si queda una reserva vieja, la reajusta) */
    for (int k = 0; !guard_seen && k < pl_n; k++) {
        char p[64]; snprintf(p, sizeof p, "/proc/%d/oom_score_adj", pl_pid[k]);
        if (guard_write(p, player_oom_adj(), 1) > 0) changed++;
    }
    if (changed) { guard_changes += changed; lg("recursos: %d prioridades ajustadas", changed); }
}

/* ------------------------------------------------------------------ vigilante de memoria critica
 * Un hilo propio (no depende de que el inicio este en reposo: dentro de una app el bucle
 * principal no corre). Cada MEMW_LOOK_S s mira la memoria; por debajo de MEM_CRIT_KB corta en
 * seco lo prescindible para que el sonido y la app en pantalla sigan: los ayudantes de ByOS
 * (caratulas, etiquetas, mezclas y red, salvo el de la radio si esta sonando).
 * El reproductor, el shell y lo esencial del sistema no se tocan (y tienen la reserva del gestor
 * de recursos). Los lienzos del shell los devuelve mem_guard en reposo (no desde aqui: una app
 * podria estar usandolos).
 *
 * 24-12, what it costs and what it measures. Before, it looked every 2 s at MemAvailable alone,
 * walked /proc on every look under 4500 kB (one comm file per process, and this player idles at
 * 4.3-4.5 MB on HiBy's kernel) and wrote 2 to /proc/sys/vm/drop_caches whenever it acted. Now:
 *   - the level is MemAvailable + SwapFree (mem_room_kb): what the kernel can still hand out by
 *     itself. With the ByOS kernel's zram a low MemAvailable is the normal state (the kernel
 *     fills the RAM with cache and compresses what nobody touches), not an emergency; on HiBy's
 *     kernel SwapFree is 0 and the level is the one it was;
 *   - nothing is written to drop_caches, ever: that also throws away the cached pages of every
 *     file nobody has open, which come back from the flash at 1-2 MB/s (the freezes). The only
 *     action left is cutting helpers, which frees their memory at once;
 *   - above the level a look is one read of /proc/meminfo, every MEMW_LOOK_S s. /proc is walked
 *     only under it, and when a walk found nothing to cut, not again until MEMW_WALK_MS have
 *     passed or the memory has fallen MEMW_WORSE_KB further (a helper that eats memory is still
 *     cut on the next look; one that does not gets the time to finish). */
#define MEM_CRIT_KB 4500
#define MEMW_LOOK_S 2            /* s entre dos miradas a /proc/meminfo: una lectura. Con 5 s un ayudante que
                                  * crece 8 MB en 3 s (hibywall) agotaba la memoria del nucleo de HiBy antes
                                  * de la siguiente mirada */
#define MEMW_WALK_MS 30000       /* critica y sin nada que cortar: /proc no se recorre otra vez antes de esto */
#define MEMW_WORSE_KB 256        /* ... salvo que la memoria caiga tanto desde ese recorrido */
#define MEMW_HOLD_LOG_MS 600000  /* maximo un aviso de "aguantando" cada 10 min */
static int memw_kills;
static int oom_adj_pid(int pid)            /* oom_score_adj de otro proceso (0 si no se lee) */
{
    char p[48], b[16] = ""; snprintf(p, sizeof p, "/proc/%d/oom_score_adj", pid);
    int f = open(p, O_RDONLY | O_CLOEXEC); if (f < 0) return 0;
    ssize_t n = read(f, b, sizeof b - 1); close(f); if (n <= 0) return 0; b[n] = 0;
    return atoi(b);
}
/* victima del vigilante critico: 1 si el comm es de un ayudante cortable ahora mismo */
static int memw_victim(const char *comm, int pid)
{
    return !strcmp(comm, "hibywall") || !strcmp(comm, "hibymix")
        || (!strcmp(comm, "hibytag") && oom_adj_pid(pid) > -500)   /* -700: base de datos en curso */
        /* hibynet con reserva (-700): radio/podcast/ayudante en primer plano; el resto, cortable */
        || (!strcmp(comm, "hibynet") && !ra_active() && !pd_net_foreground() && !ym_net_foreground()
            && !(fg_helper_pid && pid == (int)fg_helper_pid) && oom_adj_pid(pid) > -500);
}
/* corta los ayudantes que ahora mismo son prescindibles; cuantos. Una pasada por /proc: solo se
 * llama con la memoria critica (mem_watch, y play_mem_room desde el hilo que manda reproducir) */
static int memw_cut(void)
{
    int killed = 0;
    DIR *d = opendir("/proc"); struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        char pth[64], comm[32] = ""; snprintf(pth, sizeof pth, "/proc/%s/comm", e->d_name);
        int f = open(pth, O_RDONLY | O_CLOEXEC); if (f < 0) continue;
        ssize_t n = read(f, comm, sizeof comm - 1); close(f); if (n <= 0) continue;
        comm[n] = 0; if (comm[n - 1] == '\n') comm[n - 1] = 0;
        if (memw_victim(comm, atoi(e->d_name)) && kill(atoi(e->d_name), SIGKILL) == 0) killed++;
    }
    if (d) closedir(d);
    return killed;
}
static void *mem_watch(void *arg)
{
    (void)arg; thread_nice(-5);
    double walk_t = 0, said_t = 0; int walk_kb = 0;       /* el ultimo recorrido que no encontro nada que cortar */
    for (;;) {
        sleep(MEMW_LOOK_S);
        int avail = 0, kb = mem_room_kb(&avail);
        if (kb < 0) continue;
        if (kb >= MEM_CRIT_KB) { walk_t = 0; continue; }         /* fuera de criticidad */
        double t = now_ms();
        if (walk_t && t - walk_t < MEMW_WALK_MS && kb > walk_kb - MEMW_WORSE_KB) continue;
        int killed = memw_cut();
        if (!killed) {
            walk_t = t; walk_kb = kb;
            if (t - said_t > MEMW_HOLD_LOG_MS) {
                lg("memoria baja: %d KB disponibles (%d con el intercambio), nada que cortar", avail, kb);
                said_t = t;
            }
            continue;
        }
        walk_t = 0; memw_kills += killed;
        lg("memoria CRITICA: %d KB disponibles (%d con el intercambio) -> %d ayudantes cortados", avail, kb, killed);
        sleep(3);                                         /* dar tiempo a que se note */
    }
    return 0;
}
/* Before a play request (playctl.inc.c PC_MEM_ROOM; in the thread that sends it: the interface's,
 * or the radio's and the online queues' own). The player is about to ask for memory: one read of
 * /proc/meminfo, and only when the kernel has almost nothing left to give (the watcher's own
 * level) the helpers go now instead of on the watcher's next look. */
static void play_mem_room(void)
{
    int avail = 0, kb = mem_room_kb(&avail);
    if (kb < 0 || kb >= MEM_CRIT_KB) return;
    int killed = memw_cut();
    if (killed) lg("reproducir: %d KB disponibles (%d con el intercambio) -> %d ayudantes cortados", avail, kb, killed);
}

/* ------------------------------------------------------------------ guardian de memoria
 * Cada 5 s en reposo se mira MemAvailable; por debajo de MEM_LOW_KB se devuelven al sistema las
 * paginas de los lienzos de trabajo y de las caches con bandera (se rehacen al usarlas): el shell
 * vuelve a su tamano de recien arrancado en vez de crecer hasta ahogar al aparato.
 * MEM_LOW_KB 8500 (antes 7000): con el reproductor a 12-13,5 MB el reposo real del aparato son
 * 4,3-6,2 MB libres, asi que antes casi nunca se llegaba a recortar salvo ya ahogado. ByOS Sync
 * ya no se para aqui (sync.inc.c): 168 KB no justifican cortar la sincronizacion. */
#define MEM_LOW_KB 8500
static void shell_trim_extra(void);            /* lienzos de los modulos (al final del fichero) */
static int mem_avail_kb(void)
{
    char b[600]; int f = open("/proc/meminfo", O_RDONLY | O_CLOEXEC); if (f < 0) return -1;
    int n = (int)read(f, b, sizeof b - 1); close(f); if (n <= 0) return -1; b[n] = 0;
    char *m = strstr(b, "MemAvailable:"); return m ? atoi(m + 13) : -1;
}
/* MemAvailable + SwapFree (KB; -1 if it cannot be read): what the kernel can still hand out by
 * itself, by giving up cache and, with the ByOS kernel's zram, by compressing memory nobody
 * touches. HiBy's kernel has no swap: SwapFree is 0 there and this is MemAvailable. It is the
 * level the critical watcher and the play request go by (mem_watch, play_mem_room).
 * *avail (may be 0): MemAvailable alone. */
static int mem_room_kb(int *avail)
{
    char b[1024]; int f = open("/proc/meminfo", O_RDONLY | O_CLOEXEC); if (f < 0) return -1;
    int n = (int)read(f, b, sizeof b - 1); close(f); if (n <= 0) return -1; b[n] = 0;
    char *m = strstr(b, "MemAvailable:"), *s = strstr(b, "SwapFree:");
    if (!m) return -1;
    int a = atoi(m + 13), sw = s ? atoi(s + 9) : 0;
    if (avail) *avail = a;
    return a + (sw > 0 ? sw : 0);
}
static void mem_trim(const char *why)
{
    static double last_log;
    int kb = mem_avail_kb();
    lazy_release();
    have_cache_plane = 0; drop_pages(img_cache_plane, sizeof img_cache_plane);
    have_under = 0; drop_pages(img_under, sizeof img_under); drop_pages(img_sheet, sizeof img_sheet);
    /* img_app/img_base: solo son lienzos de apertura/guardado; en edicion img_app guarda el
     * fondo y no se sueltan hasta salir de ella. */
    if (!V.edit && V.drag_app < 0) { drop_pages(img_app, sizeof img_app); drop_pages(img_base, sizeof img_base); }
    shell_trim_extra();
    memg_trims++; memg_last_t = now_ms(); memg_last_before = kb; memg_last_after = mem_avail_kb();
    /* se cuenta siempre (pagina Memoria), pero si no solto nada no hace falta escribirlo en el
     * log cada 20 s: como mucho un "sin cambios" cada 5 min */
    if (memg_last_after - kb >= 128 || now_ms() - last_log > 300000) {
        lg("memoria (%s): %d KB libres -> lienzos y caches devueltos (ahora %d KB)", why, kb, memg_last_after);
        last_log = now_ms();
    }
}
/* Rejuvenecer: el shell crece con el uso (paginas de lienzos, monticulo fragmentado) y no hay
 * swap; recien arrancado ocupa ~4,5 MB. En reposo en el inicio, si ocupa mas de REJUV_RSS_KB (o
 * hibyguard lo pide), se reemplaza a si mismo con exec (mismo proceso): la libreria mantiene la
 * ultima imagen mientras vuelve (~1 s) y nada mas cambia.
 * 17-12: REJUV_RSS_KB 6500 -> 5600 y fuera el freno "y ademas hay menos de 6500 KB libres": con
 * el shell hinchado a 6-7,4 MB casi nunca se cumplia (el propio shell era quien se comia la
 * memoria) y el inicio seguia pesado. Ahora al volver al inicio con el shell hinchado se
 * rejuvenece siempre que no haya app/edicion/dialogo, con un enfriamiento de 90 s entre
 * rejuvenecimientos para no convertirlo en un exec continuo.
 * 17-12 (tarde): el recrecimiento era que madvise() no existe en este kernel 4.4 (ENOSYS), asi
 * que drop_pages() no devolvia nada; ya se devuelven los lienzos/caches de verdad (drop_pages
 * con MAP_FIXED). Tras recorrer todas las apps el shell queda en ~5,2-5,3 MB; se restaura 6500
 * para no rejuvenecer por caches legitimos (tarjeta de multitarea, glifos), y quedan la peticion
 * de hibyguard y el umbral para una fuga real. */
#define REJUV_RSS_KB 6500
#define REJUV_COOLDOWN_MS 90000
/* 19-12 (owner, 1.2.5): hibyguard asked once a minute for five minutes with music and Bluetooth on
 * (3 MB free, no thrash) and the request skipped the cool-down, so every return to the home screen
 * was a restart that froze the screen under the user's finger. A request is now obeyed only if the
 * shell is big enough for a restart to gain something and at most once every 10 min (otherwise it
 * is dropped and logged); and any restart, requested or not, waits on the home screen until nobody
 * has touched it for 20 s (also with the panel off): the ~1 s with the last image kept is not seen
 * under a finger. Never inside an app (launcher_on). */
#define REJUV_REQ_MIN_KB 5600
#define REJUV_REQ_COOLDOWN_MS 600000
#define REJUV_IDLE_MS 20000
static double shell_t0;
static int self_rss_kb(void)
{
    char b[96]; int f = open("/proc/self/statm", O_RDONLY | O_CLOEXEC); if (f < 0) return -1;
    int n = (int)read(f, b, sizeof b - 1); close(f); if (n <= 0) return -1; b[n] = 0;
    long sz = 0, res = 0; if (sscanf(b, "%ld %ld", &sz, &res) != 2) return -1;
    return (int)(res * (sysconf(_SC_PAGESIZE) / 1024));
}
/* enfriamiento: hora del ultimo rejuvenecimiento (la primera cifra de la ultima linea del registro) */
static int rejuv_cool(double t, double gap_ms)
{
    char l[64] = ""; double last = 0;
    FILE *f = fopen("/tmp/hibymod/rejuv_count", "r"); if (!f) return 1;
    while (fgets(l, sizeof l, f)) {}
    fclose(f);
    return !(sscanf(l, "%lf", &last) == 1 && t - last < gap_ms);
}
static void maybe_rejuvenate(int avail_kb)
{
    double t = now_ms();
    if (t - shell_t0 < 120000 || !launcher_on || V.edit || V.drag_app >= 0 || hud_active || cur_down || sp_on) return;
    /* ByOS Sync pairing, installing, or a RESCAN/UPDATE request read but not handled yet (its
     * alert waits for the screen): later. A transfer goes on: sync_handover. */
    if (SY.sas_sid || SY.pair_ui || SY.up_phase != UP_NONE || SY.rescan_req || SY.up_req) return;
    int req = !access("/tmp/hibymod/rejuv_req", F_OK);
    int rss = self_rss_kb();
    if (rss < 0) return;
    if (req && (rss < REJUV_REQ_MIN_KB || !rejuv_cool(t, REJUV_REQ_COOLDOWN_MS))) {
        unlink("/tmp/hibymod/rejuv_req");
        lg("rejuvenecer: pedido por hibyguard, no se hace (%s; shell %d KB, %d KB libres)",
           rss < REJUV_REQ_MIN_KB ? "el shell ya es pequeno: no liberaria casi nada" : "hubo uno hace menos de 10 min", rss, avail_kb);
        return;
    }
    if (rss < REJUV_RSS_KB && !req) return;
    if (!req && !rejuv_cool(t, REJUV_COOLDOWN_MS)) return;
    /* nobody using it (the request waits; the restart must never freeze the screen under a finger) */
    double last_in = last_pkt_ms > last_touch_ms ? last_pkt_ms : last_touch_ms;
    if (t - last_in < REJUV_IDLE_MS) return;
    unlink("/tmp/hibymod/rejuv_req");
    lg("rejuvenecer: shell %d KB, %d KB libres%s -> exec", rss, avail_kb, req ? " (pedido por hibyguard)" : "");
    sync_handover();                              /* hibysync keeps running: the new shell takes it over */
    if (logfp) fflush(logfp);
    { FILE *f = fopen("/tmp/hibymod/rejuv_count", "a"); if (f) { fprintf(f, "%.0f %d %d\n", t, rss, avail_kb); fclose(f); } }
    char *av[] = { (char *)"/usr/data/hibymod/shell/hibyshell", 0 };
    execv(av[0], av);
    sync_handover_undo();
    lg("rejuvenecer: exec fallo (%s)", strerror(errno));
}
static void mem_guard(void)
{
    static double next, last_trim; double t = now_ms();
    if (t < next) return;
    next = t + 5000;
    int kb = mem_avail_kb();
    if (kb >= 0) maybe_rejuvenate(kb);
    if (kb < 0 || kb >= MEM_LOW_KB || t - last_trim < 20000) return;
    last_trim = t;
    mem_trim("auto");
}

/* Antes el aviso de volumen alto parpadeaba sin parar y OK no respondia: en el inicio de ByOS el
 * bucle soltaba la pantalla (el fotograma no era el inicio), la pildora de volumen la volvia a
 * capturar, la libreria pegaba la imagen del inicio en los fotogramas de HiBy y la barra de
 * inicio y el gesto de abajo tapaban los botones. Mientras se vea el dialogo, ByOS se aparta. */
static int hiby_modal_clear;
static int hiby_modal_tick(void)
{
    const uint16_t *v = st->capture ? fr1 : visible();
    if (!hiby_modal) {
        if (hd_busy()) return 0;                      /* one ByOS draws itself (dlgpop.inc.c) */
        if (!is_hiby_modal(v)) return 0;
        hiby_modal = 1; hiby_modal_clear = 0;
        hud_active = 0; hud_cap = 0;
        if (launcher_on) launcher_leave();
        else if (st->capture) { cmd('R'); double t = now_ms(); while (st->capture && now_ms() - t < 200) msleep(2); }
        st->home_sub_on = 0;
        if (st->ov_on) { st->ov_on = 0; ov_cur = 0; cmd('O'); }
        lg("dialogo de HiBy en pantalla: la pantalla y los toques son suyos");
        return 1;
    }
    if (is_hiby_modal(v)) { hiby_modal_clear = 0; return 1; }
    if (++hiby_modal_clear < 3) return 1;     /* tres vueltas seguidas sin el (~180 ms) */
    hiby_modal = 0; st->home_sub_on = 1;
    lg("dialogo de HiBy cerrado");
    update_overlay();
    return 0;
}

/* A ByOS payload that reached the card while it was away (the HiBy restarted into USB storage
 * mode with the cable in, after the Windows app sent a new ByOS): the boot script only installs
 * from the card at boot, so it waited forever. When the card comes back, install it now (the
 * installer exits at once when the card's ByOS/payload is not newer) and restart. */
/* heal_tries: repairs from the card's installer (self-repair below and verify), at most 2 per player */
static int heal_tries_take(void)
{
    int tries = 0;
    FILE *f = fopen("/usr/data/hibymod/heal_tries", "r");
    if (f) { if (fscanf(f, "%d", &tries) != 1) tries = 0; fclose(f); }
    if (tries >= 2) return 0;
    if ((f = fopen("/usr/data/hibymod/heal_tries", "w"))) { fprintf(f, "%d\n", tries + 1); fclose(f); }
    return 1;
}
/* the card's installer (its newer revision, HIBYOS_SELF=sys: no hand-over to another copy) */
static pid_t card_installer(const char *mode)
{
    pid_t p = 0;
    char *argv[] = { "/bin/sh", FS_SD HM_PAYLOAD "/sys/hibyos_install.sh", (char *)mode, 0 };
    char *envp[] = { "HIBYOS_SELF=sys", "PATH=/usr/bin:/bin:/usr/sbin:/sbin", 0 };
    if (posix_spawn(&p, argv[0], 0, 0, argv, envp)) p = 0;
    return p;
}
static void sd_return_tick(void)
{
    enum { CK_LATE, CK_REPAIR, CK_VERIFY };
    static double next; static int prev = -1, seen, kind; static pid_t child;
    static char vver[32];
    double t = now_ms(); if (t < next) return; next = t + 2000;
    if (child > 0) {
        int stt; pid_t r = waitpid(child, &stt, WNOHANG);
        if (r == 0) return;
        child = 0;
        int rc = r > 0 && WIFEXITED(stt) ? WEXITSTATUS(stt) : -1;
        if (kind == CK_VERIFY) {
            if (rc == 0) {
                FILE *f = fopen("/usr/data/hibymod/verified", "w");
                if (f) { fprintf(f, "%s\n", vver); fclose(f); }
                lg("sd: ByOS %s checked against the card: every installed file is right", vver);
            } else if (rc == 1 && heal_tries_take() && (child = card_installer("install")) > 0) {
                kind = CK_REPAIR;
                lg("sd: ByOS %s does not match the card (install.log names the files); reinstalling it from the card once", vver);
            } else if (rc == 1) {
                lg("sd: ByOS %s does not match the card, but the repair limit is reached (Settings: reinstall from the card)", vver);
            } else lg("sd: could not check ByOS %s against the card now (verify exit %d); at the next start", vver, rc);
            return;
        }
        if (rc == 0) {
            lg(kind == CK_REPAIR ? "sd: ByOS reinstalled from the card; restarting"
                                 : "sd: ByOS installed from the card after USB storage; restarting");
            ota_st.restart = OTA_RS_REBOOT;
            progress_card(tr("Reiniciando para actualizar…"), 0, 1);
            act_ota_restart();
        } else lg(kind == CK_REPAIR ? "sd: the reinstall from the card failed (see install.log)" : "sd: card back, nothing newer to install");
        return;
    }
    int m = sd_mounted();
    /* Self-repair of an update from the card that two installers broke (shells before 1.2.4 also
     * ran "late" at the first mount: VM 18-12). It leaves install_failed = "<version>\nrev <n>"
     * and the rootfs installer of the same revision never retries it, while this new shell is
     * already in place. If the card still holds that version and its installer is a newer
     * revision (it has the install lock), run that one once. At most twice per player. */
    if (m == 1 && !child) {
        static int heal_done;
        if (!heal_done) {
            heal_done = 1;
            char fv[32] = "", fr[32] = "", sv[32] = "", sl[96] = "";
            int frev = -1, srev = -1, tries = 0;
            FILE *f = fopen("/usr/data/hibymod/install_failed", "r");
            if (f) { if (fgets(fv, sizeof fv, f) && fgets(fr, sizeof fr, f)) sscanf(fr, "rev %d", &frev); fclose(f); }
            f = fopen(FS_SD HM_PAYLOAD "/VERSION", "r");
            if (f) { if (!fgets(sv, sizeof sv, f)) sv[0] = 0; fclose(f); }
            int has_verify = 0;
            f = fopen(FS_SD HM_PAYLOAD "/sys/hibyos_install.sh", "r");
            if (f) {
                while (fgets(sl, sizeof sl, f)) {
                    if (srev < 0) sscanf(sl, "# HIBYOS_SYS_REV=%d", &srev);
                    if (!strncmp(sl, "  verify)", 9)) has_verify = 1;
                }
                fclose(f);
            }
            f = fopen("/usr/data/hibymod/heal_tries", "r");
            if (f) { if (fscanf(f, "%d", &tries) != 1) tries = 0; fclose(f); }
            fv[strcspn(fv, "\r\n")] = 0; sv[strcspn(sv, "\r\n")] = 0;
            if (fv[0] && !strcmp(fv, sv) && frev >= 0 && srev > frev && tries < 2 && heal_tries_take()) {
                if ((child = card_installer("install")) > 0) {
                    kind = CK_REPAIR;
                    lg("sd: ByOS %s did not finish installing (installer rev %d); retrying once with the card's rev %d", fv, frev, srev);
                }
                return;
            }
            /* The update finished, but before rev 4 two installers could run at once and leave a
             * wrong file that no later check notices (VM 18-12: 1.2.3 -> 1.2.4 from the card put the
             * About layout in the status bar's topbar.view; the status bar vanished and ByOS never
             * recognised HiBy's home again). Once per version, on the first start that has the same
             * version on the card: the card's installer compares every installed file with the
             * payload; if one differs it reinstalls (same limit as above) and the shell restarts. */
            char iv[32] = "", done[32] = "";
            if ((f = fopen("/usr/data/hibymod/payload_version", "r"))) { if (!fgets(iv, sizeof iv, f)) iv[0] = 0; fclose(f); }
            if ((f = fopen("/usr/data/hibymod/verified", "r"))) { if (!fgets(done, sizeof done, f)) done[0] = 0; fclose(f); }
            iv[strcspn(iv, "\r\n")] = 0; done[strcspn(done, "\r\n")] = 0;
            if (iv[0] && !strcmp(iv, sv) && strcmp(done, iv) && has_verify) {
                snprintf(vver, sizeof vver, "%s", iv);
                if ((child = card_installer("verify")) > 0) {
                    kind = CK_VERIFY;
                    lg("sd: first start of ByOS %s: checking every installed file against the card", iv);
                }
                return;
            }
        }
    }
    /* only a card that comes BACK (it was mounted earlier in this run, e.g. lent to the PC as USB
     * storage): its first mount after start-up is S95hibymod's job, and running "late" then too
     * made two installers fail each other (VM 18-12, update from the card). But a card that the
     * PC already had at start-up and gives back later (the owner's R3 II, 19-12: the 1.2.6 payload
     * sat on the card and nothing installed it) is past S95's 60 s wait: after 75 s of this run the
     * first mount counts as a return too (the installer's lock makes any overlap harmless). */
    static double t_start; if (!t_start) t_start = now_ms();
    if ((seen || now_ms() - t_start > 75000) && prev == 0 && m == 1 && !access("/usr/bin/hibyos_install.sh", X_OK) && access("/data/.hibymod_noinstall", F_OK)) {
        char *argv[] = { "/usr/bin/hibyos_install.sh", "late", 0 };
        if (posix_spawn(&child, argv[0], 0, 0, argv, environ)) child = 0;
        else { kind = CK_LATE; lg("sd: card back, checking for a ByOS update on it"); }
    }
    if (m == 1) seen = 1;
    prev = m;
}
int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (argc > 1 && !strcmp(argv[1], "--abdl")) return ab_worker_main();   /* descargas de Libros (books_ab.inc.c) */
    signal(SIGPIPE, SIG_IGN);
    logfp = fopen("/tmp/hibymod/shell.log", "a");
    /* Sobrecompromiso permitido (lo mismo que hibymod_tune.sh del firmware, para quien aun no lo
     * tenga): en modo heuristico el nucleo rechaza fork() de procesos con pilas de hilos grandes
     * (adbd, este shell) en cuanto quedan pocos MB libres: "adb shell" -> "error: closed" y los
     * ayudantes (hibywall, hibynet, hibytag) no arrancan. */
    { int f = open("/proc/sys/vm/overcommit_memory", O_WRONLY); if (f >= 0) { if (write(f, "1", 1) != 1) lg("overcommit: no se pudo"); close(f); } }
    perf_on = !access("/tmp/hibymod/perf", F_OK);
    shell_t0 = now_ms();
    sync_adopt();                                 /* rejuvenated: the running hibysync is ours again (sync.inc.c) */
    self_heal();
    /* guardian de estabilidad (hibyguard.c): proceso aparte, bloqueado en RAM y en tiempo real,
     * que vigila la memoria y el vigilante de hardware. Una sola instancia (el se separa solo y
     * sale si ya hay otra); desactivar del todo: /usr/data/hibymod/guard_off */
    if (access("/usr/data/hibymod/guard_off", F_OK) && !access("/usr/data/hibymod/shell/hibyguard", X_OK)) {
        pid_t g = fork();
        if (g == 0) { execl("/usr/data/hibymod/shell/hibyguard", "hibyguard", (char *)0); _exit(127); }
        if (g > 0) waitpid(g, 0, 0);
    }
    cache_to_sd();
    { pthread_t mt; if (!pthread_create(&mt, 0, mem_watch, 0)) pthread_detach(mt); }
    for (int i = 0; i < 300 && !(st = map_file(HM_STATE, HM_STATE_SIZE, 0)); i++) msleep(200);
    if (!st) { lg("sin estado compartido"); return 1; }
    for (int i = 0; i < 300 && st->magic != HM_MAGIC; i++) msleep(200);
    if (st->magic != HM_MAGIC || st->input_mode == 0) { lg("libreria no activa (magic %x, entrada %u)", st->magic, st->input_mode); return 1; }
    uint16_t *fr = map_file(HM_FRAMES, 2 * HM_FRAME_BYTES, 1);
    if (!fr) { lg("sin frames"); return 1; }
    fr0_shm = fr; fr1 = fr + W * H;
    fr0 = malloc(HM_FRAME_BYTES);
    if (!fr0) { lg("sin memoria"); return 1; }
    memcpy(fr0, fr0_shm, HM_FRAME_BYTES);
    int fbf = open("/dev/fb0", O_RDWR);
    struct fb_fix_screeninfo x; ioctl(fbf, FBIOGET_FSCREENINFO, &x);
    fb = mmap(0, x.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fbf, 0);
    fb_fd = fbf; fb_len = x.smem_len;
    if (fb == MAP_FAILED) { lg("sin fb"); return 1; }
    fifo = open(HM_FIFO, O_WRONLY);
    if (fifo < 0) { lg("sin fifo"); return 1; }
    load_home_sig();
    load_sprite("chevron", &spr_chev);
    load_sprite("home_bar", &spr_bar);

    sock = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    strcpy(a.sun_path, HM_SOCK);
    if (connect(sock, (struct sockaddr *)&a, sizeof a)) { lg("socket: %s", strerror(errno)); return 1; }
    ts = open_touch();
    /* los procesos que lance el shell (hibynet, hibymix...) no deben
     * heredar la tactil: el "grab" es del fichero abierto y un hijo que sobreviva al shell la
     * dejaria capturada (el shell siguiente no podria leerla) */
    { int fds[] = { ts, fbf, fifo, sock }; for (unsigned i = 0; i < 4; i++) if (fds[i] >= 0) fcntl(fds[i], F_SETFD, FD_CLOEXEC); }
    if (ts < 0 || ioctl(ts, EVIOCGRAB, 1)) { lg("no se pudo capturar la tactil"); return 1; }
    keys = -1;
    for (int i = 0; i < 16 && keys < 0; i++) {
        char pth[32], name[64] = ""; snprintf(pth, sizeof pth, "/dev/input/event%d", i);
        int f = open(pth, O_RDONLY | O_NONBLOCK);
        if (f < 0) continue;
        ioctl(f, EVIOCGNAME(sizeof name), name);
        if (!strcmp(name, HM_VOLKEYS)) { keys = f; fcntl(f, F_SETFD, FD_CLOEXEC); } else close(f);
    }
    pthread_t th; pthread_create(&th, 0, nav_thread, 0);
    text_init();
    register_installed_apps();
    {   /* animacion de arranque: pedir el final, esperar al fundido (<= 1,5 s) y soltar al reproductor */
        int f = open("/tmp/hibyos_boot_stop", O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f >= 0) close(f);
        double tb = now_ms(); while (!access("/tmp/hibyos_boot", F_OK) && now_ms() - tb < 1500) msleep(20);
        if (st->held || st->capture) cmd('R');      /* tambien la captura que dejo un shell anterior caido */
    }
    lconf_load();
    if (lconf_order_migrated) { lconf_order_migrated = 0; lconf_save(); }   /* orden oficial: una vez */
    /* instalacion limpia (sin configuracion): se guarda la de serie y se pide el espejo del
     * inicio, que el reproductor solo carga al arrancar (first_setup_tick lo completa) */
    if (access(LCONF, F_OK)) lconf_save();
    if (access(MIRROR_PNG, F_OK)) mirror_dirty = 1;
    pw_load();
    npx_tick_hook = podcast_bg_tick;
    npx_start();
    scr_start();                     /* scrobbling: hilo de envio (no hace nada sin cuenta) */
    audio_boot();
    buds_old_cleanup();              /* app Auriculares retirada: su demonio y sus ficheros, una vez */
    load_wall();
    load_icons();
    relabel_apps();
    if (!access("/usr/data/hibymod/no_launcher", F_OK)) launcher_enabled = 0;
    /* sustitucion del inicio de fabrica en la libreria */
    home_shm = map_file(HM_HOME, HM_FRAME_BYTES, 1);
    st->nsig = 0;
    for (int i = 0; i < home_sig_n && i < 8; i++) for (int k = 0; k < 6; k++) st->sig[i][k] = home_sig[i][k];
    st->nsig = home_sig_n < 8 ? home_sig_n : 8;
    if (launcher_enabled && home_shm) {
        render_launcher(img_cache_home, now_ms()); have_cache_home = 1; home_publish();
        st->home_sub_on = 1;
    }
    lg("hibyshell activo (firma inicio %d puntos, fuente %s, launcher %s)", home_sig_n, font_ok ? "ok" : "NO", launcher_enabled ? "si" : "no");
    health_start();                             /* good start + HiBy's settings (health.inc.c) */
    hd_poll();                                  /* the dialogs ByOS draws itself, for the library (dlg_watch) */
    {   /* toques hechos durante el arranque (animacion, carga de iconos y fondo): fuera. Llegaban de
         * golpe al primer bucle y abrian la multitarea antes de que el inicio estuviera listo; el
         * arranque se quedaba un rato pillado. Si el dedo sigue puesto, se espera a que se suelte */
        struct pkt bp; int nd = 0; double tb = now_ms();
        while (read_pkt(&bp, 0)) nd++;
        while (cur_down && now_ms() - tb < 8000) { if (read_pkt(&bp, 200)) nd++; else if (cur_down) touch_resync(); }
        if (nd) lg("arranque: %d paquetes tactiles del arranque descartados", nd);
    }
    boot_gate_start();                          /* the logo is still up: no system gestures on it */

    double next_poll = 0, home_t = 1;
    uint32_t home_hits_seen = st->home_hits;
    uint32_t home_frames = st->frames, last_cap = st->cap_frames;
    for (;;) {
        double t = now_ms();
        if (t >= next_poll) {
            int m = music_session();
            if (m != music_on) lg("musica: %s (pid %d)", m ? "si" : "no", player_pid);
            music_on = m; update_overlay(); next_poll = t + 700;
        }
        /* teclas de volumen (rueda) sin capturarlas: el reproductor sigue cambiando el volumen */
        st->shell_beat++;
        boot_gate_tick();                       /* before every "continue" below: it always gets its time limit */
        if (perf_on && pf.n && t - pf.last_end > 300) perf_flush();
        vl_wheel_tick();
        pw_tick();
        sd_return_tick();
        struct pollfd pf[2] = { { ts, POLLIN, 0 }, { keys, POLLIN, 0 } };
        int pr = poll(pf, keys >= 0 ? 2 : 1, hud_active || (pend_kind && !fake_home_req) ? 0 : sp_on ? 16 : launcher_on ? (V.edit ? 0 : now_ms() < toast_until ? 30 : 250) : 60);
        if (keys >= 0 && pr > 0 && (pf[1].revents & POLLIN)) {
            struct input_event ke[16];
            ssize_t n = read(keys, ke, sizeof ke);
            for (int i = 0; i < n / (ssize_t)sizeof ke[0]; i++)
                if (ke[i].type == EV_KEY && ke[i].value && (ke[i].code == HM_KEY_VDN || ke[i].code == HM_KEY_VUP)) hud_key(ke[i].code);
        }
        if (usb_lent_tick()) {
            /* the card is on the computer (usbpop.inc.c): every touch goes to the player, but its
             * back arrow only once the computer has let the card go (panel off: the player ignores
             * touches, so the card is not released for nothing) */
            syspop_tick();
            if (pr > 0 && (pf[0].revents & POLLIN)) {
                struct pkt mp;
                if (read_pkt(&mp, 300) && mp.n) {
                    if (mp.down && usb_back_hit(mp.x, mp.y) && sysfs_get(BL_PATH, 1) > 0 && !usb_release()) { drain_until_up(); usb_pop_req = 1; }
                    else { fwd(&mp); while (cur_down && read_pkt(&mp, 5000)) fwd(&mp); }
                }
            }
            continue;
        }
        if (hiby_modal_tick()) {
            /* dialogo de HiBy (p. ej. el aviso de volumen alto): ni inicio, ni pildora, ni barra
             * de inicio, ni gestos de borde; cada toque va entero al reproductor */
            if (pr > 0 && (pf[0].revents & POLLIN)) {
                struct pkt mp;
                if (read_pkt(&mp, 300)) { fwd(&mp); while (cur_down && read_pkt(&mp, 5000)) fwd(&mp); }
            }
            continue;
        }
        if (hud_active) { hud_main = 1; hud_step(); hud_main = 0; }
        /* avisos del sistema (biblioteca, volumen alto) tambien en el inicio en reposo y
         * sobre las pantallas de HiBy: antes solo se movian dentro de las apps (read_pkt) */
        syspop_tick();
        if (sp_on) {
            if (pr > 0 && (pf[0].revents & POLLIN)) { struct pkt sp; read_pkt(&sp, 0); }   /* el toque lo atiende syspop_touch */
            continue;
        }
        if (launcher_on) {
            /* el reproductor dibujo algo: barra de estado nueva, o cambio de pantalla por su cuenta */
            if (st->cap_frames != last_cap) {
                last_cap = st->cap_frames;
                /* su dialogo de volumen tapa la firma; al aparecer y desaparecer (fundido) no es ni
                 * inicio ni dialogo: salir ahi mostraba un fotograma del inicio de HiBy (barra negra) */
                int vol_band = now_ms() - vol_key_t < 2500 && is_home_below(fr1, VS_Y + VS_H);
                if (!is_home(fr1) && !vs_visible() && !vol_band && !st->lib_scan && !hd_busy()) { lg("el reproductor cambio de pantalla"); launcher_leave(); }
                else launcher_statusbar();
            } else if (now_ms() < toast_until + 40 || V.edit) launcher_present();   /* aviso o temblor */
            else if (widgets_on && (wg_fresh || npx_changed || now_ms() - WD.t > 10000 || (int)(time(0) / 60) != wg_cache_min)) launcher_present();
            else if (mirror_dirty && pr == 0 && !hud_active) mirror_save();      /* en reposo */
            else if (wg_page_on && !wg_cache_ok && pr == 0 && !hud_active && !widgets_on) { if (!WD.t) wg_refresh(); wg_compose(); }   /* widgets listos de antemano (no si la pagina esta desactivada) */
        } else if (launcher_enabled && !st->capture && !st->held && st->home_hits != home_hits_seen) {
            /* la libreria ya puso la imagen del launcher en un fotograma del inicio: entrar ya */
            home_hits_seen = st->home_hits;
            launcher_enter_ex(1); last_cap = st->cap_frames;
        } else if (launcher_enabled && !st->capture && !st->held) {
            /* volver al launcher cuando el inicio de fabrica queda quieto en pantalla */
            uint32_t f = st->frames; double tn = now_ms();
            if (f != home_frames) { home_frames = f; home_t = tn; }
            else if (home_t && tn - home_t > 80) {
                home_t = 0;
                const uint16_t *vv = visible();
                if (is_home(vv)) { launcher_enter(); last_cap = st->cap_frames; }
                else if (is_hiby_kb(vv)) { hk_session(); home_frames = st->frames; last_cap = st->cap_frames; }   /* Qobuz, Tidal, contrasenas: the ByOS theme hides HiBy's T9 (e68fded), so ours must come up in Tidal/Qobuz too (without it the keyboard area stayed empty) */
                else if (stream_launched && is_stream_page(vv)) {
                    /* volviendo de Tidal/Qobuz: saltar la pagina intermedia hasta el inicio */
                    stream_launched = 0;
                    st->ov_on = 0; ov_cur = 0;
                    cmd('C');
                    double tc = now_ms(); while (!st->capture && now_ms() - tc < 200) msleep(2);
                    if (st->capture && !usb_lent()) {
                        inj_tap(SK_BACK_X, SK_BACK_Y);
                        double tw = now_ms(); while (!is_home(fr1) && now_ms() - tw < 1500) { msleep(10); st->shell_beat++; }
                        if (!launcher_resume()) cmd('R');
                        last_cap = st->cap_frames;
                    }
                } else if (!is_stream_page(vv) && !is_home(vv)) { /* sigue en la app */ }
            }
        }
        boot_gate_tick();                       /* the home may have come in just above, and a touch on it can open an app below */
        starts_tick();
        if (pend_kind && !fake_home_req && launcher_on) {      /* lo que pidio el Centro de control dentro de una app */
            int k = pend_kind; pend_kind = 0;
            if (k == 1) cc_open_app(pend_id); else cc_open_settings(pend_start);
            continue;
        }
        poke_service();
        if (pr <= 0 || !(pf[0].revents & POLLIN)) { if (!cur_down) { if (!hud_active) lazy_release(); if (!hud_active) { mem_guard(); wifi_tcpack_off(); first_setup_tick(); guard_tick(); park_tick(); vl_service(); sync_tick(); podcast_bg_tick(); cfg_tick(); bak_tick(); zr_tick(0); } } continue; }
        struct pkt p;
        if (!read_pkt(&p, 300)) continue;
        if (launcher_on && p.down && p.n) { launcher_touch(&p); last_cap = st->cap_frames; continue; }
        if (!p.down || p.n == 0) { fwd(&p); continue; }
        /* inicio de un toque */
        const uint16_t *v = visible();
        int plane = !stream_orig && is_plane(v);
        /* gestos del sistema desde los bordes (configurables); en Tidal/Qobuz solo el de abajo */
        if ((!stream_orig || p.y >= H - 24) && edge_dispatch(&p, v, plane)) { while (cur_down && read_pkt(&p, 5000)) fwd(&p); continue; }
        if (plane && p.y > 70 && p.y < 330) {
            /* en Now Playing: deslizar hacia abajo cierra la hoja */
            struct pkt held[16]; int nh = 0; held[nh++] = p;
            int sx = p.x, sy = p.y, decided = 0;
            while (!decided && read_pkt(&p, 1000)) {
                if (!p.down) { decided = 1; break; }
                int dy = p.y - sy, dx = abs(p.x - sx), rx = p.x - sx;
                if (dy > 16 && dy > dx * 2) { decided = 2; break; }
                if (dy < -16 && -dy > dx * 2) { decided = 3; break; }     /* arriba: al inicio */
                if (rx > 16 && rx > abs(dy) * 2) { decided = 4; break; }  /* derecha: centro de control */
                if (dx > 16 || dy < -16) { decided = 1; break; }
                if (nh < 16) held[nh++] = p; else { decided = 1; break; }
            }
            if (decided == 3) { lg("Now Playing: arriba -> inicio"); plane_up(sy); drain_until_up(); update_overlay(); continue; }
            if (decided == 4) { lg("Now Playing -> centro de control"); cc_from_player(sx); drain_until_up(); update_overlay(); continue; }
            if (decided == 2) {
                lg("cerrar Now Playing deslizando");
                cur_y = sy;
                sheet_close(1, 0);
                drain_until_up();
                update_overlay();
                continue;
            }
            for (int i = 0; i < nh; i++) fwd(&held[i]);
            fwd(&p);
            continue;
        }
        fwd(&p);
        /* el resto del toque pasa directo */
        while (cur_down && read_pkt(&p, 5000)) fwd(&p);
        next_poll = 0;
    }
}
