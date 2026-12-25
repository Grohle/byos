/* vollimit.inc.c - limite de volumen seguro (UE, EN 50332-3), al estilo de iOS.
 *
 * - Activado por defecto. Con el limite, el volumen maximo del reproductor (volmax, ajuste 0x10)
 *   se pone a 50: la propia rueda no pasa de ahi, sin saltos audibles ni correcciones a destiempo.
 * - Al intentar subir por encima (rueda hacia arriba estando en 50) aparece SU PROPIA VENTANA,
 *   centrada y modal como la de "Apagando" (no la tarjeta de abajo de la biblioteca): "Volumen
 *   alto" con Mantener / Subir el volumen. Se queda hasta que se responde.
 *   Subir devuelve volmax a 100 hasta que se acumulen 20 horas de escucha; entonces se vuelve a
 *   limitar (el reproductor baja a 50) y se vuelve a preguntar, como pide la norma.
 * - El nivel se sigue tambien por los pasos de la rueda (estimacion local): el publicado por la
 *   biblioteca va con retraso y una vuelta rapida de la rueda fisica llegaba a 50 sin aviso,
 *   dejando el volumen "estatico" en el tope.
 * - Ajustes > Sonido: "Limitar el volumen (UE)" enciende o quita el limite (con confirmacion) y
 *   "Aviso de volumen alto (UE)" enciende o apaga esta ventana (al apagarla no se limita en
 *   silencio: volmax vuelve a 100). El aviso negro de HiBy (vol_warn_enable,
 *   volume_long_time_high.dlg) queda apagado: este lo sustituye.
 * Estado en VL_STATE ("on ack segundos warn"), escrito con rename. */
#define VL_LIMIT 50
#define VL_FULL 100
#define VL_STATE "/usr/data/hibymod/vlim.state"
#define VL_REARM_S (20 * 3600)
static int vl_on = 1, vl_ack, vl_loaded, vl_warn = 1;
static double vl_listen;                 /* segundos escuchados desde que se acepto subir */
static double vl_pop_req, vl_saved_at;
static int vl_pop_rearm;                 /* el aviso sale porque se cumplieron las 20 h */
static int vl_est = -1;                  /* nivel estimado con los pasos de la rueda (0..50) */
static double vl_est_t;

static void vl_save(void)
{
    char tmp[64]; snprintf(tmp, sizeof tmp, "%s.tmp", VL_STATE);
    FILE *f = fopen(tmp, "w"); if (!f) return;
    fprintf(f, "%d %d %.0f %d\n", vl_on, vl_ack, vl_listen, vl_warn);
    int ok = !ferror(f); if (fclose(f)) ok = 0;
    if (ok) rename(tmp, VL_STATE); else unlink(tmp);
    vl_saved_at = now_ms();
}
static void vl_load(void)
{
    vl_loaded = 1;
    FILE *f = fopen(VL_STATE, "r");
    if (f) {
        int on = 1, ack = 0, warn = 1; double ls = 0;
        int n = fscanf(f, "%d %d %lf %d", &on, &ack, &ls, &warn);
        if (n == 3 || n == 4) { vl_on = !!on; vl_ack = !!ack; vl_listen = ls; vl_warn = n == 4 ? !!warn : 1; }
        fclose(f);
    }
    vl_est = -1;
}
/* el limite esta puesto ahora mismo (la pildora mide entonces sobre 100, no sobre volmax).
 * Sin aviso no se limita en silencio: el tope a 50 solo vale mientras la ventana puede explicarlo. */
static int vl_in_effect(void) { return vl_on && vl_warn && !vl_ack; }
static int vl_want_max(void) { return vl_in_effect() ? VL_LIMIT : VL_FULL; }
/* volmax del reproductor = lo que pide el estado (por la cola de ajustes: no bloquea) */
static void vl_apply(void)
{
    ps_start();
    if (!ps_ok[PS_VOLMAX]) ps_load_ini();                        /* user.ini al instante (no esperar al hilo) */
    if (!ps_ok[PS_VOLMAX]) { ps_refresh(); return; }            /* sin leer aun: en el siguiente paso */
    if (ps_unsup[PS_VOLMAX] || ps_v[PS_LINEOUT]) return;          /* salida de linea: volumen fijo */
#ifdef HM_MODEL_R1
    if (ps_api < 0) return;      /* the library cannot set it on this player yet (-ENOEXEC): no retry 4 times a second */
#endif
    /* el aviso negro de HiBy: el reproductor lo vuelve a armar al arrancar; desarmado aqui */
    if (!ps_unsup[PS_VOLWARN] && ps_ok[PS_VOLWARN] && ps_sh[PS_VOLWARN] == 1 && !ps_busy()) {
        lg("volumen: aviso de HiBy armado: se desarma (lo sustituye el limite de ByOS)");
        ps_set_now(PS_VOLWARN, 0);
        return;
    }
    int want = vl_want_max();
    if (ps_sh[PS_VOLMAX] != want && !ps_busy()) { lg("volumen: limite %s (volmax %d -> %d)", vl_in_effect() ? "puesto" : "quitado", ps_sh[PS_VOLMAX], want); ps_set_now(PS_VOLMAX, want); vl_est = -1; }
}
static void vl_init(void)
{
    vl_load();
    if (cfg_get("vol_warn_enable", 1)) cfg_set("vol_warn_enable", 0);   /* el aviso negro de HiBy: lo sustituye este */
    vl_apply();
}
/* servicio frecuente (reposo del bucle principal, esperas de apps, teclas): desarma el aviso
 * oculto de HiBy que el reproductor arma al arrancar y aplica el volmax. Antes solo corria en
 * guard_tick (bucle principal): dentro de una app recien arrancada el aviso seguia armado y la
 * rueda fisica no cambiaba el volumen por encima de 34/28 (volumen "estatico"). */
static void vl_service(void)
{
    static double last_ref;
    double t = now_ms();
    if (!vl_loaded) vl_load();
    if (t - last_ref > 10000) { last_ref = t; ps_refresh(); }    /* si el reproductor lo rearmara, verlo */
    vl_apply();
}
/* rueda: nivel estimado con los pasos (el publicado por la biblioteca llega hasta 0,7 s tarde).
 * Subir en el tope (o pasar de 50 en una vuelta rapida) abre la ventana; el nivel se sincroniza
 * con el real en reposo (>= 700 ms sin teclas) para no arrastrar errores. */
static void vl_key_event(int code)
{
    if (!vl_in_effect() || (ps_ok[PS_LINEOUT] && ps_v[PS_LINEOUT])) { vl_est = -1; return; }
    double t = now_ms();
    int up = code == HM_KEY_VUP;
    int real = st->vol_now ? (int)st->vol_now - 1 : ocr_volume(st->capture ? fr1 : visible());
    if (vl_est < 0 || t - vl_est_t > 700) vl_est = real;
    if (vl_est < 0) { lg("volumen: sin lectura del nivel para el limite"); return; }
    if (up) {
        if (vl_est >= VL_LIMIT) {
            if (t - vl_pop_req > 1200) { vl_pop_req = t; vl_pop_rearm = 0; lg("volumen: en el limite (%d): aviso", vl_est); }
        } else vl_est++;
    } else if (vl_est > 0) vl_est--;
    vl_est_t = t;
}
/* sonando de verdad: PCM abierto, sin pausa y escrito hace menos de 1,5 s (solo lee el estado
 * compartido de la libreria) */
static int vl_playing(void)
{
    struct hm_state *s = np_map();
    return s && s->pcm_open && !s->pcm_paused && np_ms() - s->pcm_last_ms < 1500;
}
/* cada 10 s (guard_tick): tiempo de escucha, las 20 h y que volmax siga como debe */
static void vl_tick(void)
{
    if (!vl_loaded) return;
    if (vl_on && vl_ack && vl_playing()) {
        vl_listen += 10;
        if (vl_listen >= VL_REARM_S) {
            vl_ack = 0; vl_listen = 0; vl_save();
            vl_est = -1;
            lg("volumen: 20 h de escucha por encima del limite: se vuelve a limitar");
            vl_pop_req = now_ms(); vl_pop_rearm = 1;
        } else if (now_ms() - vl_saved_at > 300000) vl_save();
    }
    static double lr; if (now_ms() - lr > 60000) { lr = now_ms(); ps_refresh(); }   /* aviso re-armado, volmax */
    vl_apply();
}
/* ---- la rueda y el volumen del reproductor ----
 * La rueda la atiende el reproductor (el shell no la captura). Si tras girarla su volumen no se ha
 * movido en 600 ms (visto con unos auriculares Bluetooth: la pildora se movia y el numero no),
 * ByOS aplica los pasos por la API de ajustes (la secuencia setVolume de HiBy Link), dentro del
 * volmax del reproductor y nunca con la salida de linea. Queda en el registro con lo que habia. */
static int vw_steps, vw_base = -1; static double vw_t0;
static int vw_now(void) { return st->vol_now ? (int)st->vol_now - 1 : -1; }
static void vl_wheel_key(int up)
{
    if (!vw_steps) { vw_base = vw_now(); vw_t0 = now_ms(); }
    vw_steps += up ? 1 : -1;
}
static void vl_wheel_tick(void)
{
    if (!vw_steps || now_ms() - vw_t0 < 600) return;
    int steps = vw_steps, base = vw_base, cur = vw_now(); vw_steps = 0; vw_base = -1;
    if (base < 0 || cur < 0 || cur != base) return;                  /* el reproductor la aplico */
    if (sysfs_get(BL_PATH, 1) == 0) return;                           /* pantalla apagada: la rueda puede estar bloqueada a proposito */
    int mx = st->vol_max ? (int)st->vol_max - 1 : 100, want = base + steps;
    if (want < 0) want = 0; if (want > mx) want = mx;
    if (want == base || ps_v[PS_LINEOUT]) return;                     /* en el tope, o volumen fijo */
    lg("volumen: la rueda no cambio el volumen del reproductor (%d, %+d pasos, max %d, aviso %d): ByOS pone %d",
       base, steps, mx, ps_ok[PS_VOLWARN] ? ps_sh[PS_VOLWARN] : -1, want);
    ps_start(); ps_set_now(PS_VOL, want);
}
static void vl_accept(void)
{
    vl_ack = 1; vl_listen = 0; vl_est = -1; vl_save();
    lg("volumen: el usuario acepta pasar del limite");
    vl_apply();
}
/* Ajustes > Sonido: activar o quitar el limite */
static void vl_set_on(int on)
{
    vl_on = !!on; vl_ack = 0; vl_listen = 0; vl_est = -1; vl_save(); vl_apply();
}
/* Ajustes > Sonido: activar o desactivar la ventana de aviso. Sin aviso no se limita en silencio:
 * vl_in_effect() exige vl_warn, asi que apagarlo devuelve volmax a 100 (la rueda no queda muerta). */
static void vl_set_warn(int on)
{
    vl_warn = !!on; vl_est = -1; vl_save(); vl_apply();
}

/* ---- ventana propia del aviso (la presenta syspop.inc.c, sp_kind 2, centrada y modal) ---- */
static uint32_t vp_shown;
static int vol_popup_needed(void) { return vl_pop_req && now_ms() - vl_pop_req < 2000 && vp_shown != (uint32_t)vl_pop_req; }
static void vol_popup_ack(void) { vp_shown = (uint32_t)vl_pop_req; }
/* sin respuesta se mantiene; solo se cierra al pulsar o si el ajuste se apaga mientras tanto */
static int vol_popup_expired(double t_open) { (void)t_open; return !vl_on || !vl_warn; }
static void vl_popup_dismiss(void) { vl_est = -1; }
#define VW_W 276
#define VW_H 202
static int vp_window_top(float progress) { return (H - VW_H) / 2 + (int)((1 - progress) * 18); }
static void vp_speaker(uint16_t *d, int cx, int cy, uint16_t bg, uint16_t fg)
{
    fill_circle(d, cx, cy, 21, bg, 255);                              /* naranja de aviso de iOS */
    fill_rrect(d, cx - 11, cy - 5, 6, 10, 1, fg, 255);                 /* altavoz: caja + cono */
    for (int i = 0; i < 9; i++) fill_rrect(d, cx - 6 + i, cy - 5 - i * 6 / 9, 1, 10 + i * 12 / 9, 0, fg, 255);
    fill_rrect(d, cx + 7, cy - 7, 3, 9, 1, fg, 255);                   /* "!" */
    fill_circle(d, cx + 8.5f, cy + 6, 1.8f, fg, 255);
}
static void vol_popup_draw(uint16_t *d, float progress)
{
    if (progress <= 0) return;
    if (progress > 1) progress = 1;
    dim_buf(d, d, W * H, 32 - (int)(12 * progress));                  /* como la ventana de apagado */
    int x = (W - VW_W) / 2, y = vp_window_top(progress);
    fill_rrect(d, x, y, VW_W, VW_H, 22, rgb(38, 38, 40), (int)(235 * progress));
    if (progress < 0.35f) return;
    int k = (int)(32 * progress);
    uint16_t fg = blend565(rgb(38, 38, 40), 0xFFFF, k);
    uint16_t sub = blend565(rgb(38, 38, 40), rgb(152, 152, 159), k);
    uint16_t bodyc = blend565(rgb(38, 38, 40), rgb(220, 220, 225), k);
    uint16_t orange = blend565(rgb(38, 38, 40), rgb(255, 159, 10), k);
    vp_speaker(d, x + 44, y + 51, orange, fg);
    draw_text(d, x + 76, y + 36, tr(vl_pop_rearm ? "Volumen limitado de nuevo" : "Volumen alto"), 16, fg, VW_W - 92, 0, H);
    draw_text(d, x + 76, y + 58, tr("Por encima de 50"), 12, sub, VW_W - 92, 0, H);
    draw_wrapped(d, x + 16, y + 88, VW_W - 32, tr(vl_pop_rearm ? "VOLPOP_REARM" : "VOLPOP_BODY"), 13, bodyc, 17, 1);
    /* botones */
    int by = y + VW_H - 50, bw = (VW_W - 16 * 2 - 10) / 2;
    fill_rrect(d, x + 16, by, bw, 36, 18, blend565(rgb(38, 38, 40), rgb(58, 58, 62), k), 255);
    fill_rrect(d, x + 16 + bw + 10, by, bw, 36, 18, blend565(rgb(38, 38, 40), rgb(10, 132, 255), k), 255);
    const char *b1 = tr("Mantener"), *b2 = tr("Subir el volumen");
    int w1 = tw_n(b1, 15, (int)strlen(b1)), w2 = tw_n(b2, 15, (int)strlen(b2));
    draw_text(d, x + 16 + (bw - w1) / 2, by + 24, b1, 15, 0xFFFF, bw - 8, 0, H);
    draw_text(d, x + 16 + bw + 10 + (bw - (w2 < bw - 8 ? w2 : bw - 8)) / 2, by + 24, b2, 15, 0xFFFF, bw - 8, 0, H);
}
/* 1 = mantener (cerrar), 3 = subir, 2 = resto de la ventana o fuera (modal: se consume y no cierra) */
static int vol_popup_hit(int x, int y, float progress)
{
    (void)progress;
    int x0 = (W - VW_W) / 2, y0 = (H - VW_H) / 2;
    if (x < x0 || x > x0 + VW_W || y < y0 || y > y0 + VW_H) return 2;
    int by = y0 + VW_H - 50, bw = (VW_W - 16 * 2 - 10) / 2;
    if (y >= by - 6 && y <= by + 42) return x < x0 + 16 + bw + 5 ? 1 : 3;
    return 2;
}
