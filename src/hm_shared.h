/* hm_shared.h: memoria compartida entre hibymod_disp.so (dentro de hiby_player) y
 * hibyshell (proceso del sistema de gestos, animaciones y launcher). */
#ifndef HM_SHARED_H
#define HM_SHARED_H
#include <stdint.h>

#define HM_MAGIC      0x34464d48u           /* "HMF4" */
#define HM_STATE      "/dev/shm/hibymod_fbstate"
#define HM_STATE_SIZE 65536
#define HM_FIFO       "/tmp/hibymod_disp"
#define HM_SOCK       "/tmp/hibymod_input.sock"
#define HM_FRAMES     "/dev/shm/hibymod_frames"  /* [0] imagen del shell, [1] ultimo fotograma del reproductor */
/* Model (compile time). Default: HiBy R3 II (2025), 320x480 panel; the shell draws at the panel's
 * size. -DHM_MODEL_R1: HiBy R1, 480x800 panel; the shell keeps its 320-wide layouts on a logical
 * 320x533 screen and the library scales it by 1.5 into the panel (src/hm_scale.h). HM_W/HM_H are
 * always the shell's (logical) screen, frames[] and HM_HOME use it; HM_PW/HM_PH are the panel. */
#ifdef HM_MODEL_R1
#define HM_MODEL_NAME "HiBy R1"
#define HM_W 320
#define HM_H 533
#define HM_PW 480
#define HM_PH 800
#else
#define HM_MODEL_NAME "HiBy R3 II"
#define HM_W 320
#define HM_H 480
#define HM_PW HM_W
#define HM_PH HM_H
#endif
/* rows of the stock status bar in the shell's pixels: R3 II 30; R1 50 panel rows = 33 */
/* the payload folder on the card (docs/INSTALLER.md): an older R3 II installer only reads
 * ByOS/payload, so the R1's lives apart and can never be installed on the other player */
#ifdef HM_MODEL_R1
#define HM_PAYLOAD "/ByOS/payload-r1"
#else
#define HM_PAYLOAD "/ByOS/payload"
#endif
/* volume keys the shell reads (shows the pill, applies the limiter): R3 II its wheel, R1 Vol+/Vol- */
#ifdef HM_MODEL_R1
#define HM_VOLKEYS "jz adc keyboard"
#define HM_KEY_VUP KEY_VOLUMEUP
#define HM_KEY_VDN KEY_VOLUMEDOWN
#else
#define HM_VOLKEYS "sa-ring-keys"
#define HM_KEY_VUP KEY_RIGHT
#define HM_KEY_VDN KEY_LEFT
#endif
#ifdef HM_MODEL_R1
#define HM_SB_H 33
#else
#define HM_SB_H 30
#endif
#define HM_FRAME_BYTES (HM_W * HM_H * 2)
#define HM_PFRAME_BYTES (HM_PW * HM_PH * 2)
/* highest value of the player's digital filter setting (0x21, user.ini 0x3c0): ES9219 0..1 (the R3 II
 * player turns 2 into 0), CS43131 of the R1 0..2 (fast roll-off, slow roll-off, minimum phase) */
#ifdef HM_MODEL_R1
#define HM_FILTER_HI 2
#else
#define HM_FILTER_HI 1
#endif
#define HM_OV_MAX (100 * 100)
#define HM_VLOG 16

/* Ordenes por la FIFO (un byte):
 *  'C' captura: el panel queda en frames[0]; cada fotograma del reproductor va a frames[1]
 *  'P' presentar frames[0] (solo en captura)
 *  'H' retener: el hilo que presenta del reproductor espera
 *  'R' devolver (si venia de captura, se muestra frames[1])
 *  'B' after 'H': the program that had the whole panel has ended and the shell has it again (as after 'C'); what that program left on
 *      it stays there until the shell's first 'P'. An older library does nothing: capture stays 0, and it is 'R' and 'C' as before
 *  'O' redibujar la capa superpuesta sobre lo visible
 *  'L' (v6) reproducir la lista pedida en /tmp/hibymod_playreq; respuesta en /tmp/hibymod_playres
 *      (la atiende un hilo aparte; ver playctl.inc.c pc_play_list y docs/research_play_list.md)
 *  'S' (v7) leer/cambiar un ajuste del reproductor pedido en /tmp/hibymod_setreq; respuesta en
 *      /tmp/hibymod_setres (hilo aparte; ver hibyset.inc.c y docs/research_settings_api.md)
 *  'A' (v10) actividad para el bloqueo automatico del reproductor (solo con HM_CAP_ACTIVITY en caps)
 */
struct hm_state {
    volatile uint32_t magic;
    volatile uint32_t held, waiting, yoffset, frames;
    volatile uint32_t input_mode;          /* 0 sin puente, 1 paso directo, 2 shell */
    volatile uint32_t capture, cap_frames, presents;
    volatile uint32_t vlog_seq;            /* vistas abiertas: vlog[seq % HM_VLOG] */
    char vlog[HM_VLOG][40];
    /* capa superpuesta (boton de inicio, flecha, aviso de volumen) */
    volatile uint32_t ov_on, ov_x, ov_y, ov_w, ov_h;
    volatile uint32_t ov_saved, ov_ux, ov_uy, ov_uw, ov_uh;
    uint16_t ov_rgb[HM_OV_MAX];
    uint8_t ov_a[HM_OV_MAX];
    uint16_t ov_under[HM_OV_MAX];
    /* vigilancia: el shell incrementa shell_beat al menos cada 300 ms; si se para 10 s,
     * la libreria lo mata (el kernel suelta su EVIOCGRAB) y vuelve el paso directo */
    volatile uint32_t shell_beat, shell_pid;
    /* cerrojos de secuencia (impar = escribiendo): el shell escribe frames[0] y la capa;
     * la libreria nunca copia ninguno de los dos a medias */
    volatile uint32_t fr0_seq, ov_seq;
    /* filas que cambian en la proxima 'P' (y0 < y1); 0,0 = pantalla completa */
    volatile uint32_t dirty_y0, dirty_y1;
    /* sustitucion del inicio de fabrica: si un fotograma del reproductor es su inicio
     * (firma de puntos), la libreria pone la imagen del launcher (HM_HOME) antes de
     * presentarlo y cuenta home_hits; el shell entra en su launcher sin parpadeo */
    volatile uint32_t home_sub_on, home_hits, nsig;
    volatile int32_t sig[8][6];          /* x, y, r, g, b, tolerancia */

    /* ---- v5: lo que suena (lo rellena la libreria; leer con np_get de nowplaying.inc.c).
     * Campos anadidos AL FINAL: un shell viejo no los ve y una libreria vieja deja np_magic = 0.
     * Ficheros de audio abiertos por el reproductor (cualquier hilo): ranura por apertura;
     * al reutilizar se elige la mas antigua ya cerrada, asi el fichero del decodificador
     * (abierto durante toda la cancion) no lo expulsan las lecturas rapidas de etiquetas. */
    volatile uint32_t np_magic;          /* HM_NP_MAGIC si la libreria rellena lo de abajo */
    volatile uint32_t np_seq;            /* cerrojo de secuencia de np_open[] (impar = escribiendo) */
    volatile uint32_t np_gen;            /* contador de aperturas (gen de la ultima) */
    struct hm_np_open {
        char path[400];                  /* ruta tal cual la abrio ("/data/mnt/sd_0/...") */
        int32_t fd;                      /* -1 = ya cerrado */
        uint32_t gen, tid;               /* gen 0 = ranura vacia */
        uint32_t open_ms, close_ms;      /* CLOCK_MONOTONIC en ms */
        uint32_t frames_at_open;         /* pcm_frames al abrir */
        uint32_t nseeks, seek_ms, seek_frames;
        uint32_t seek_lo, seek_hi;       /* desplazamiento de la ultima lseek */
        uint32_t start_ms;               /* posicion inicial pedida con 'L' (pos=), 0 = desde el principio */
    } np_open[8];
    /* salida PCM (tinyalsa por ioctl en hw:0 o libasound: BT/DAC USB) */
    volatile uint32_t pcm_open;          /* 1 con el PCM abierto (tambien en pausa) */
    volatile uint32_t pcm_frames;        /* tramas escritas en total (da la vuelta) */
    volatile uint32_t pcm_last_ms;       /* ultima escritura: si hace < ~400 ms, esta sonando */
    volatile uint32_t pcm_rate, pcm_bits, pcm_channels;
    volatile uint32_t pcm_drops, pcm_drop_ms;      /* vaciados (saltos, cambios de pista) */
    volatile uint32_t pcm_prepares, pcm_paused;
    /* hilo que escribe el PCM subido a SCHED_FIFO (0 = aun no / desactivado con
     * /usr/data/hibymod/no_rt); rt_err = errno si fallo */
    volatile uint32_t rt_tid, rt_prio, rt_err, rt_count;
    /* esquinas redondeadas de la pantalla: radio en px (0 = no). Lo pone el shell (Ajustes >
     * Pantalla y brillo); la libreria lo aplica a cada imagen que llega al panel */
    volatile uint32_t corner_r;
    /* volumen del reproductor leido de su estructura de ajustes en cada fotograma (+1; 0 = aun
     * no se sabe). Sustituye a leer las cifras de la barra de estado (fallaban a ratos). */
    volatile uint32_t vol_now, vol_max;
    /* diagnostico: veces que el reproductor presento el MISMO bufer que ya se veia (dibujo directo
     * en pantalla: lo que pinte se ve antes de que la libreria lo tape) */
    volatile uint32_t same_pans;
    /* escaneo de la biblioteca de HiBy (lo vigila la libreria: palabra de estado del reproductor,
     * docs/research_library_rescan.md): 1 mientras escanea; lib_scan_seq sube en cada cambio. El
     * shell muestra su aviso (syspop) en vez del dialogo de HiBy. */
    volatile uint32_t lib_scan, lib_scan_seq;
    /* compositor (docs/research_display_ownership.md): 0 = modo de siempre (el reproductor presenta
     * en el panel); 1 o 2 = bufers de barrido propios de la libreria (el reproductor dibuja fuera de
     * pantalla). comp_foreign: veces que otro (una app, hibyctl) cambio el bufer en pantalla.
     * comp_us / comp_us_max: microsegundos de la ultima composicion (copia + capas) y el maximo. */
    volatile uint32_t comp_on, comp_foreign, comp_us, comp_us_max, comp_presents;
    /* cerrojo de secuencia de frames[1] (impar = la libreria lo esta escribiendo). Una libreria
     * anterior lo deja a 0: el shell copia como siempre. Ver fr1_copy() en hibyshell.c. */
    volatile uint32_t fr1_seq;
    /* HiBy dialogs that ByOS draws as its own sheets (dlgpop.inc.c). The shell lists the files it
     * handles ("|confirm.dlg|notice.dlg|"); when the player opens one of them (dlg_pend_ms = when,
     * CLOCK_MONOTONIC ms | 1) the library freezes the panel like 'C' at the player's next frame
     * (within 1 s), so the dialog's first frame never reaches it, and counts dlg_holds. The shell
     * then shows its sheet over the frozen screen, or gives the screen back ('R') if the dialog is
     * not there. An older shell leaves dlg_watch empty: nothing changes. */
    char dlg_watch[240];
    volatile uint32_t dlg_pend_ms, dlg_holds;
    /* dac app (15-12): formato ALSA del PCM abierto (SNDRV_PCM_FORMAT_*, +1; 0 = no se sabe) y
     * medidor de pico para los VU de la app DAC (src/dacamp.inc.c). La libreria solo mide si el
     * shell lo pidio hace < 3 s (vu_req_ms = su reloj CLOCK_MONOTONIC en ms): sin nadie mirando
     * no cuesta nada. vu_l / vu_r: pico de la ultima escritura, 0..32767; vu_ms: cuando;
     * vu_dsd: 1 = DSD nativo (formato DSD_*), 2 = DoP (marcadores 0x05/0xFA en S24/S32). */
    volatile uint32_t pcm_fmt, vu_req_ms, vu_ms, vu_l, vu_r, vu_dsd;
    /* v9 (1.2.4): the stock UI's threads behind ByOS (docs/research_stock_ui_shutdown.md). Added AT
     * THE END: an older shell does not see them; an older library leaves them 0 (park_ver = 0: the
     * shell never asks to park and shows no counter).
     *  svc_niced: polling/service threads of the stock UI the library gave nice +10 (always on).
     *  pcm_xruns / pcm_xrun_ms: audio underruns since the player started (a PCM write answered
     *    EPIPE) in the middle of a track, and when the last one was (CLOCK_MONOTONIC ms).
     *    pcm_xruns_tc: the same at a track start or right after a skip (an audio file opened or a
     *    drop < 3 s before): the player lets the ring run dry between tracks, which tinyalsa
     *    recovers by itself; counted apart so the first number means real dropouts.
     *  Parking (experimental, Settings > Developer, off by default): while the shell owns the
     *    screen it keeps park_lease_ms = "park until" (its CLOCK_MONOTONIC ms) a few seconds ahead
     *    and FUTEX_WAKEs it after a change; 0 = stop now. The library then holds the parkable
     *    threads at their next sleep and lets them all go when the lease runs out, on 'R'/'H', when
     *    a stock service may need them, or for good (park_off = 1 until the player restarts) when a
     *    thread that must run stops answering. park_n = threads held now; park_events = times
     *    parking started; park_trips = liveness trips. */
    volatile uint32_t svc_niced, pcm_xruns, pcm_xrun_ms;
    volatile uint32_t park_ver, park_lease_ms, park_n, park_off, park_events, park_trips;
    volatile uint32_t pcm_xruns_tc;
    /* v10: what this library can do, added AT THE END (an older library leaves it 0).
     *  HM_CAP_ACTIVITY: 'A' calls the player's own activity function (zeroes its Auto-Lock and
     *  Auto Power-Off idle counters), checked against this player build; the shell then sends 'A'
     *  instead of its input-event notice. */
    volatile uint32_t caps;
    /* v11: the panel going off and on, and the lock screen (src/lock.inc.c). Added AT THE END: an
     * older shell never arms, an older library leaves them 0 (no HM_CAP_BLANK in caps: the shell then
     * reads the backlight file instead).
     *  blank_on: 1 while the player keeps the panel off (its FBIOBLANK); blank_seq: +1 each time it
     *    goes off.
     *  lk_arm: the shell sets it while the lock screen is in use. When the panel then goes off, lk_veil
     *    goes to 1 in that same call, and while it is 1 every picture the library gives to the panel is
     *    black, whoever presents, until the shell has painted its lock screen and sets it back to 0: what
     *    was on screen can never come back for a frame, however late the shell is. */
    volatile uint32_t blank_on, blank_seq, lk_arm, lk_veil;
};
#define HM_CAP_ACTIVITY 1u
#define HM_CAP_BLANK 2u             /* the four fields above are alive (compositor on) */
#define HM_NP_MAGIC 0x3650504eu   /* "NPP6" */
#define HM_NP_SLOTS 8
#define HM_HOME "/dev/shm/hibymod_home"   /* imagen actual del launcher (RGB565 320x480) */

#endif
