/* syspop.inc.c - what the system says over ANY screen: headphones connected, the library being updated, the volume limit, the
 * power button, HiBy's own dialogs, the card on the computer, a new version of ByOS.
 *
 * Each kind describes itself (struct notice; its functions live in buds, libpop, vollimit, pwrpop, dlgpop, usbpop and ota) and
 * on the screen they are all the same thing: a card of glass (alert.inc.c) that grows in the centre or slides in from an edge,
 * on a spring. One that came from an edge follows the finger and leaves with its speed.
 *
 * - Over the shell's screens (home, its own apps: st->capture) it goes over what the app presents: present() hands it the
 *   frame (syspop_owns_frame) and the app's fr0 is not touched. sp_base is the app's last finished frame, never one half drawn.
 * - Over HiBy's screens the picture is frozen ('C'), the card goes over it, and it is given back at the end ('R').
 * - It moves from read_pkt's waits, the main loop and present(). Once it is still nothing is drawn until something changes. */
struct notice {
    const char *name;                    /* for the log */
    int from;                            /* 0 it grows in the centre, 1 it comes from the bottom edge, -1 from the top one */
    int dim, modal, life;                /* how much the rest darkens (of 32); every touch is its own; ms it stays (0: until over() or a touch) */
    int (*needed)(void); void (*ack)(void);              /* it has to be shown; it is being shown */
    struct al *(*alert)(void);           /* it is an alert (then the next three are not used), or 0 this time */
    void (*size)(struct gcard *c);       /* w, h and r of its card */
    void (*paint)(uint16_t *d, const struct gcard *c);   /* on the glass: what does not move */
    int (*live)(uint16_t *d, const struct gcard *c);     /* over it in every frame: what does. ms until it wants another one, 0 never */
    struct { short x, y, w, h; } box;    /* where live() draws, inside the card (kinds in the centre: it grows with the card) */
    int (*over)(void);                   /* on every turn: -1 it goes away by itself, 1 its paint is out of date */
    int (*tap)(int x, int y);            /* at (x, y) of the card, or button x of its alert: 1 it goes away */
    void (*gone)(void);
};
static const struct notice sp_k[] = {
    { "auriculares", 1, 8, 0, 6000, buds_popup_needed, buds_popup_ack, 0, bu_pop_size, bu_pop_paint, bu_pop_live, { 0, 0, 0, 0 }, bu_pop_over, bu_pop_tap, buds_popup_dismiss },
    { "biblioteca", 1, 0, 0, 0, lib_popup_needed, lib_popup_ack, 0, lib_size, lib_paint, lib_live, { 0, 0, 0, 0 }, lib_over, lib_tap, lib_popup_dismiss },
    { "volumen alto", 0, AL_DIM, 1, 0, vol_popup_needed, vol_popup_ack, vol_alert, 0, 0, 0, { 0, 0, 0, 0 }, vol_over, vol_tap, vl_popup_dismiss },
    { "apagado", 0, AL_DIM, 1, 0, pwr_popup_needed, pwr_popup_ack, 0, pwr_size, pwr_paint, pwr_live, PW_BOX, pwr_over, 0, 0 },
    { "dialogo de HiBy", 0, AL_DIM, 1, 0, hd_popup_needed, hd_popup_ack, hd_alert, hd_size, hd_paint, hd_live, HD_BOX, hd_over, hd_tap, hd_release },
    { "tarjeta en el ordenador", 0, AL_DIM, 1, 0, usb_popup_needed, usb_popup_ack, usb_alert, 0, 0, 0, { 0, 0, 0, 0 }, usb_over, usb_tap, 0 },
    { "version nueva", -1, 0, 0, 7000, ota_note_needed, ota_note_ack, 0, ota_note_size, ota_note_paint, 0, { 0, 0, 0, 0 }, 0, ota_note_tap, 0 },
};
static int sp_kind, sp_closing, sp_in_tick, sp_user;      /* the numbers of the kinds: lock.inc.c and dlgpop.inc.c know them */
static double sp_t0, sp_last_check, sp_last, sp_glass_t, sp_next;      /* sp_next: when live() wants its next frame */
static uint16_t *sp_tmp, *sp_base, *sp_lay;             /* the frame being made; the picture below; the card, at its place (only while there is one) */
static struct gcard sp_c; static struct al *sp_al; static float sp_full, sp_a;
static struct spr sp_s, sp_pr[2];                       /* px away from its place, or its size (centre, with sp_a: how much of it there is); its buttons */
static int sp_press, sp_drag, sp_held, sp_pass, sp_first, sp_lo, sp_hi, sp_dim0, sp_old, sp_moving; static unsigned sp_gen, sp_glass_gen;

/* the picture below: the last one the app finished, with its status bar as it is seen */
static void sp_take(const uint16_t *src) { memcpy(sp_base, src, HM_FRAME_BYTES); if (!sb_raw) statusbar_tint(sp_base); sp_gen++; }
static int sp_bar(void) { return sp_cap ? cap_ov == &spr_bar && spr_bar.w : hb_apps > 0 && !hb_block; }       /* there is a home bar: the card stays above it */
/* the card, whole: its glass over the picture of now and what does not move */
static void sp_paint(void)
{
    const struct notice *n = &sp_k[sp_kind];
    sp_al = n->alert ? n->alert() : 0;
    if (sp_al) { al_layout(sp_al); sp_c = sp_al->c; }
    else { n->size(&sp_c); sp_c.x = (W - sp_c.w) / 2; sp_c.y = !n->from ? (H - sp_c.h) / 2 : n->from > 0 ? (sp_bar() ? BAR_Y - 7 : H - 8) - sp_c.h : HM_SB_H + 5; }
    sp_full = n->from > 0 ? H - sp_c.y + 14 : sp_c.y + sp_c.h + 14;
    card_glass(sp_lay, sp_tmp, sp_base, &sp_c);
    if (sp_al) al_paint(sp_lay, sp_al); else n->paint(sp_lay, &sp_c);
    sp_old = 0; sp_glass_gen = sp_gen; sp_glass_t = now_ms();
}
static int sp_at(void) { return sp_k[sp_kind].from * (int)floorf(sp_s.x + .5f); }           /* px down from its place (kinds from an edge) */
/* the frame: the notice over the picture below, into the buffer the library shows. all: everything may have changed, not only
 * the card's rows */
static void sp_compose(int all)
{
    const struct notice *n = &sp_k[sp_kind]; const int mid = !n->from, pill = hud_active && !hud_in && !sp_cap, tst = !sp_cap && toast_state();
    float u = mid ? sp_a * sp_a * (3 - 2 * sp_a) : 1 - sp_s.x / sp_full; if (u < 0) u = 0; if (u > 1) u = 1;
    const int dim = (int)(n->dim * u + .5f), al = mid ? (int)(255 * u) : 255, dy = mid ? 0 : sp_at(), rest = !mid || (al >= 255 && fabsf(sp_s.x - 1) < .002f);
    struct gcard c = sp_c; c.y += dy;
    int lo = c.y - 16, hi = c.y + c.h + 16, a = lo < sp_lo ? lo : sp_lo, b = hi > sp_hi ? hi : sp_hi; sp_lo = lo; sp_hi = hi;
    if (dim || sp_dim0 || pill) a = 0, b = H; sp_dim0 = dim;
    if (tst) { a = 0; if (b < TOAST_ROWS) b = TOAST_ROWS; }
    const int bar = !sp_cap && (hb_k > 0 || homebar_moving()), by = BAR_Y - 2;      /* the app's home bar, below everything */
    if (bar || b > H) b = H; if (a < 0) a = 0; if (bar && a > by) a = by; if (a > b) a = b;
    dim_buf(sp_tmp + a * W, sp_base + a * W, (b - a) * W, 32 - dim);
    if (bar) { int p = 0, q = 0; homebar_layer(sp_tmp, sp_base, &p, &q); if (dim && spr_bar.w) dim_buf(sp_tmp + by * W, sp_tmp + by * W, (H - by) * W, 32 - dim); }
    int more = 0;
    if (n->live && !sp_al && !rest) {    /* what moves grows with its card */
        static uint16_t keep[112 * 112]; const int x = sp_c.x + n->box.x, y = sp_c.y + n->box.y, w = n->box.w, h = n->box.h;
        for (int i = 0; i < h; i++) memcpy(keep + i * w, sp_lay + (y + i) * W + x, (size_t)w * 2);
        more = n->live(sp_lay, &sp_c); card_over(sp_tmp, sp_lay, &sp_c, sp_s.x, 0, al, 0, a, b);
        for (int i = 0; i < h; i++) memcpy(sp_lay + (y + i) * W + x, keep + i * w, (size_t)w * 2);
    } else {
        card_over(sp_tmp, sp_lay, &sp_c, mid ? sp_s.x : 1, dy, al, sp_held && !mid && !sp_drag ? 2 : 0, a, b);
        if (n->live && !sp_al && u > 0) more = n->live(sp_tmp, &c);
        if (sp_al && rest) al_pressed(sp_tmp, sp_lay, sp_al, sp_pr);
    }
    if (tst) toast_over(sp_tmp, sp_base);
    if (pill) { hud_in = 1; if (hud_update(0)) hud_overlay(sp_tmp); hud_in = 0; }
    sp_next = more > 0 ? now_ms() + more : 0; sp_need = 0;
    st->fr0_seq++; __sync_synchronize();
    if (all && a > 0) memcpy(fr0_shm, sp_base, (size_t)a * W * 2);
    memcpy(fr0_shm + a * W, sp_tmp + a * W, (size_t)(b - a) * W * 2);
    if (all && b < H) memcpy(fr0_shm + b * W, sp_base + b * W, (size_t)(H - b) * W * 2);
    st->dirty_y0 = all ? 0 : a; st->dirty_y1 = all ? H : b;
    __sync_synchronize(); st->fr0_seq++;
}
static void sp_show(void)                /* the frame that has just been made goes to the panel */
{
    if (present_direct) { if (lk_on) { lk_unveil(); fb_put(fr0_shm); } msleep(12); return; }        /* the lock screen over a Store app */
    uint32_t p = st->presents; double t = now_ms(); cmd('P'); while (st->presents == p && now_ms() - t < 80) msleep(1);
}
/* the springs, up to now: 1 something moves (or has just come to rest: that frame has the exact size, its text is sharp), -1 it has gone */
static int sp_step(void)
{
    const int mid = !sp_k[sp_kind].from; float dt = mo_dt(&sp_last); if (sp_first && dt > .03f) dt = .03f; sp_first = 0;
    int go = sp_drag ? 0 : spr_tick(&sp_s, dt, mid ? .002f : .4f);
    for (int i = 0; i < 2; i++) { sp_pr[i].to = sp_press == i; go |= spr_tick(&sp_pr[i], dt, .01f); }
    if (mid && (sp_closing ? sp_a > 0 : sp_a < 1)) { sp_a += sp_closing ? -dt / .15f : dt / .12f; go = 1; if (sp_a > 1) sp_a = 1; if (sp_a < 0) sp_a = 0; }
    if (sp_closing && (mid ? sp_a <= 0 : sp_s.x > sp_full - 3)) { if (!mid) sp_s.x = sp_full + 8; return -1; }
    const int was = sp_moving; sp_moving = go; return go || was;
}
static void sp_close(int user)           /* user: 0 when something more urgent takes its place */
{
    if (!sp_on || sp_closing) return;
    sp_closing = 1; sp_press = -1; sp_user = user; sp_drag = 0;
    if (sp_k[sp_kind].from) { spr_kind(&sp_s, .34f, 1); sp_s.to = sp_full + 10; if (sp_s.v < 0) sp_s.v = 0; } else { spr_kind(&sp_s, .28f, 1); sp_s.to = .90f; }
}
static void sp_end(void)
{
    const struct notice *n = &sp_k[sp_kind];
    sp_on = sp_closing = sp_modal = sp_moving = 0; sp_al = 0;
    if (sp_kind == 1 && !sp_user) lib_popup_again(); else if (n->gone) n->gone();
    free(sp_tmp); free(sp_base); free(sp_lay); sp_tmp = sp_base = sp_lay = 0;
    lg("aviso: %s cerrado", n->name);
}
static void sp_start(int kind)
{
    const struct notice *n = &sp_k[kind];
    if (!sp_tmp) sp_tmp = malloc(HM_FRAME_BYTES); if (!sp_base) sp_base = malloc(HM_FRAME_BYTES); if (!sp_lay) sp_lay = malloc(HM_FRAME_BYTES);
    n->ack(); sp_kind = kind; sp_user = 1;
    if (!sp_tmp || !sp_base || !sp_lay) { lg("aviso: sin memoria"); sp_end(); return; }
    sp_cap = 0;
    /* la pildora de volumen se aparta ante un aviso modal; si tenia congelada una pantalla de HiBy, el aviso se queda con
     * ella: sin esto los dos presentaban a la vez y la tarjeta parpadeaba (aparecia en uno de cada dos fotogramas) */
    int took = 0;
    if (kind == 4 && hd_held && st->capture && !launcher_on) {
        /* the library froze HiBy's screen as its dialog came up (dlg_holds): the sheet goes over
         * what was on the panel then (frames[0], composed by the freeze), never over the dialog */
        hd_held = 0; hud_active = 0; hud_cap = 0;
        if (ov_cur) cap_pend = ov_cur;
        st->ov_on = 0; ov_cur = 0;
        cap_ov = cap_pend; cap_pend = 0;
        memcpy(sp_base, fr0_shm, HM_FRAME_BYTES);
        sp_cap = 1; took = 1;
    }
    const int home = launcher_on && !hb_apps && !hb_block && st->capture, pill = hud_active;
    if (!took && hud_cap) { hud_active = hud_cap = 0; memcpy(sp_base, fr1, HM_FRAME_BYTES); sp_cap = 1; took = 1; }
    if (n->modal || !st->capture) hud_active = 0;
    if (!took && !st->capture && !st->held && !launcher_on) {      /* pantalla de HiBy: congelarla */
        if (ov_cur) cap_pend = ov_cur;
        st->ov_on = 0; ov_cur = 0;
        cmd('C');
        double t = now_ms(); while (!st->capture && now_ms() - t < 200) msleep(2);
        if (!st->capture) { lg("aviso: no se pudo congelar la pantalla de HiBy"); sp_end(); return; }
        cap_ov = cap_pend; cap_pend = 0;
        memcpy(sp_base, fr0_shm, HM_FRAME_BYTES);
        sp_cap = 1;
    }
    if (sp_cap) { if (cap_ov == &spr_bar && spr_bar.w) blend_sprite(sp_base, &spr_bar, (W - spr_bar.w) / 2, BAR_Y); sp_gen++; }      /* la barra de la pantalla de HiBy */
    else {
        if (home && pill && lclean_ok) memcpy(fr0, img_cache_home, HM_FRAME_BYTES);        /* (the home draws the pill in its own picture) */
        sp_take(fr0);
    }
    sp_on = 1; sp_modal = n->modal; sp_closing = sp_drag = sp_held = 0; sp_press = -1; sp_pass = cur_down; sp_first = 1; sp_last = 0; sp_next = 0; sp_need = 1;
    sp_lo = H; sp_hi = 0; sp_dim0 = 0; sp_a = 0; sp_t0 = now_ms();
    sp_paint();
    sp_s = n->from ? spr_make(sp_full, 0, .46f, .76f) : spr_make(.80f, 1, .38f, .66f); sp_pr[0] = sp_pr[1] = spr_make(0, 0, .24f, .60f);
    lcd_boost();
    lg("aviso: %s (%s)", n->name, sp_cap ? "sobre HiBy" : "sobre el shell");
}
/* a turn of the notice that is up: it moves, and there is a new frame if there is anything new to see. 1: there was */
static int sp_turn(void)
{
    const struct notice *n = &sp_k[sp_kind]; double t = now_ms();
    if (!sp_closing) {
        int o = n->over ? n->over() : 0;
        if (o < 0 || (n->life && !sp_held && t - sp_t0 > n->life)) sp_close(1); else if (o > 0) sp_old = 1;
    }
    int go = sp_step();
    if (go < 0) {                        /* gone: the picture below as it was */
        const int cap = sp_cap; sp_a = 0; sp_compose(1); sp_show();
        if (cap && sp_kind == 4) hd_finish_wait();                 /* never a frame of its dialog on the way out */
        sp_end();
        if (cap) {                       /* a HiBy screen: back to the player */
            sp_cap = 0; cap_ov_restore(); cmd('R');
            t = now_ms(); while ((st->capture || st->held) && now_ms() - t < 200) msleep(2);
            update_overlay();
        }
        return 1;
    }
    /* what is seen through the glass has changed: not in every frame of the app below, that nobody sees */
    if (!sp_closing && (sp_old || (sp_gen != sp_glass_gen && t - sp_glass_t > (sp_kind ? 160 : 1000)))) { sp_paint(); sp_need = 1; }
    if (!go && !sp_need && !(sp_next && t >= sp_next) && (sp_cap || (toast_state() != 2 && !homebar_moving() && !hud_active))) return 0;
    sp_compose(0); sp_show();
    return 1;
}
/* how long whoever waits may sleep while there is a notice */
static int sp_slice(void)
{
    if (sp_moving || sp_need) return 1;
    double d = sp_next ? sp_next - now_ms() : 50; return d < 1 ? 1 : d > 50 ? 50 : (int)d;
}
/* un paso: lo llaman read_pkt mientras espera y el bucle principal */
static void syspop_tick(void)
{
    if (sp_in_tick) return;
    sp_in_tick = 1;
    double t = now_ms();
    if (sp_on && sp_kind != 3 && !sp_closing && pwr_popup_needed()) sp_close(0);   /* the power window goes before any card */
    /* a HiBy dialog goes before the cards (it is modal for the player: it waits for an answer), and the volume limit (the wheel is turning) before the ones that only tell something */
    int hd = !(sp_on && sp_kind == 4) && hd_popup_needed();
    if (sp_on && sp_kind != 3 && sp_kind != 4 && !sp_closing && (hd || (!sp_modal && vol_popup_needed()))) sp_close(0);
    if (!sp_on && (t - sp_last_check > 300 || pwr_popup_needed() || hd || usb_popup_needed()) && (!st->held || st->capture || lk_on)) {      /* (a Store app has the panel: later) */
        static const uint8_t order[] = { 3, 4, 5, 2, 0, 1, 6 };
        sp_last_check = t;
        for (unsigned i = 0; i < sizeof order; i++) if (order[i] == 4 ? hd : sp_k[order[i]].needed()) { sp_start(order[i]); break; }
    }
    if (sp_on) sp_turn();
    sp_in_tick = 0;
}
/* present() con el aviso sobre una app: lo compone entero sobre fr0 (0 si no hay aviso) */
static int syspop_owns_frame(void)
{
    if (!sp_on || sp_cap) return 0;
    sp_take(fr0);                        /* la app acaba de terminar este fotograma */
    if (sp_in_tick) return 1;            /* dentro de un paso: lo presenta el paso, con tarjeta */
    if (sp_step() < 0) { sp_end(); return 0; }
    sp_compose(1);
    return 1;
}
/* what a tap on a notice opens: a page of Settings (SET_...) or, -1, the music. From the home or a HiBy screen the main loop does it
 * (sp_open_req); an app of ByOS closes first, with its own home gesture */
static void sp_go(int what)
{
    if (lk_on) return;
    if (!(hb_apps > 0 && st->capture && !sp_cap)) { sp_open_req = what < 0 ? -1 : 1 + what; return; }
    if (what < 0) { if (last_app == app_by_id("music")) return; snprintf(pend_id, sizeof pend_id, "music"); }
    pend_kind = what < 0 ? 1 : 2; pend_start = what; fake_home_req = 1; fk_step = 0;
}
/* a finger on the notice: all of its gesture, until it lifts */
static void sp_finger(void)
{
    const struct notice *n = &sp_k[sp_kind]; const int from = n->from, y0 = cur_y, held = sp_al && al_hit(sp_al, cur_x, cur_y) >= 0;
    int gy = y0, ly = y0; float g0 = 0, v = 0; double lt = now_ms();
    sp_held = 1; sp_press = held ? al_hit(sp_al, cur_x, cur_y) : -1; sp_need = 1;
    while (cur_down && sp_on && !sp_closing) {
        if (!touch_more(sp_turn() ? 0 : 60) || !sp_on || sp_closing) continue;
        double t = now_ms(); if (t > lt) { v = .5f * v + .5f * (cur_y - ly) * 1000 / (float)(t - lt); ly = cur_y; lt = t; }
        if (!cur_down) break;
        if (from && !sp_drag && abs(cur_y - y0) > 8) { sp_drag = 1; gy = cur_y; g0 = sp_s.x; }
        if (sp_drag) { float d = g0 + (cur_y - gy) * from; sp_s.x = d > 0 ? d : rb_give(d, 60); sp_s.v = 0; sp_need = 1; }
        else if (held) sp_press = al_hit(sp_al, cur_x, cur_y);        /* from one button to the other, as on iOS */
    }
    while (cur_down) { if (sp_on) sp_turn(); touch_more(30); }       /* it went away meanwhile: the rest of the gesture is nobody's */
    int drag = sp_drag, b = sp_press; sp_held = sp_drag = 0; sp_press = -1; sp_need = 1;
    if (!sp_on || sp_closing) return;
    if (n->life && sp_t0 + n->life < now_ms() + 2500) sp_t0 = now_ms() + 2500 - n->life;
    if (drag) {
        if (now_ms() - lt > 90) v = 0; v *= from; sp_s.v = v;
        if (v > 350 || (sp_s.x > sp_c.h * .35f && v > -200)) sp_close(1); else { spr_kind(&sp_s, .42f, .70f); sp_s.to = 0; }
    } else if (from ? n->tap && n->tap(cur_x - sp_c.x, cur_y - sp_c.y - sp_at()) : sp_al && b >= 0 && n->tap(b, 0)) sp_close(1);
}
/* gancho de read_pkt: un toque que empieza en el aviso es suyo. Devuelve 1 si se lo queda */
static int syspop_touch(const struct pkt *p)
{
    if (!p->down) { sp_pass = 0; return 0; }
    if (sp_in_tick || sp_closing || (sp_pass && !sp_modal)) return 0;      /* (sp_pass: a gesture that began before the notice, or outside it) */
    const int y = p->y - sp_at();
    if (!sp_modal && (p->x < sp_c.x || p->x >= sp_c.x + sp_c.w || y < sp_c.y || y >= sp_c.y + sp_c.h)) {
        sp_pass = 1; if (sp_cap) sp_close(1);            /* over a HiBy screen a touch anywhere else takes it away */
        return 0;
    }
    sp_in_tick = 1;
    if (sp_pass) { while (cur_down) { if (sp_on) sp_turn(); touch_more(30); } sp_pass = 0; }     /* that gesture ends here */
    else sp_finger();
    sp_in_tick = 0;
    return 1;
}

/* ------------------------------------------------------------------ guardian de memoria (modulos)
 * Lienzos de trabajo que se rellenan enteros en cada uso y caches con su bandera de validez.
 * Solo se llama en reposo desde mem_guard (hibyshell.c). */
static void shell_trim_extra(void)
{
    drop_pages(bk_cscr, sizeof bk_cscr);                     /* Libros: lienzo de portadas generadas */
    drop_pages(ab_gen_buf, sizeof ab_gen_buf);               /* audiolibros: idem */
    drop_pages(wg_scr, sizeof wg_scr);                       /* widgets: lienzo de un widget */
    st_tabbar_key = -1; drop_pages(st_tabbar, sizeof st_tabbar);   /* tienda: barra de pestanas en cache */
    ab_tabbar_key = -1; drop_pages(ab_tabbar_cache, sizeof ab_tabbar_cache);   /* libros/audiolibros: pestanas */
    drop_pages(fs_row_tmp, sizeof fs_row_tmp);               /* Archivos: fila temporal del icono */
    sel_mode = 0; nsel = 0; drop_pages(selmask, sizeof selmask);   /* Archivos: seleccion */
    if (!widgets_on) wg_wall_blur_release();                 /* widgets: fondo desenfocado (fuera de su pagina) */
    pc_have = 0; drop_pages(pc_base, sizeof pc_base);         /* tarjeta de progreso (no hay ninguna en reposo) */
}

/* Al cerrar una app: sus lienzos y pilas de paginas vuelven al sistema. Las paginas devueltas se
 * leen como ceros, igual que al arrancar el shell, y cada app las rehace al abrirse (raiz nueva,
 * profundidad 0); las caches con indice se vacian a la vez. Sin esto el shell crecia de 5 a 8 MB
 * despues de recorrer las apps y el aparato quedaba con 3 MB libres.
 * 17-12: ademas mem_trim (lienzos comunes, buferes lazy, monticulo devuelto por musl) en el
 * propio cierre, no solo en reposo cada 20 s: al salir de una app el shell debe volver a su
 * tamano de recien arrancado. */
static void app_exit_release(void)
{
    double t0 = now_ms();
    shell_trim_extra();
    drop_pages(wl_pages, sizeof wl_pages);                   /* Inalambrico: pila de paginas */
    drop_pages(bu_pages, sizeof bu_pages);                   /* Auriculares: idem */
    drop_pages(kb_ovbuf, sizeof kb_ovbuf);                   /* teclado: lo que tapaba */
    kb_nmk = kb_mk_used = 0; drop_pages(kb_mk_pool, sizeof kb_mk_pool);   /* teclado: mascaras */
    mt.n = 0; drop_pages(mt.ln, sizeof mt.ln);               /* texto de varias lineas (Files, etiquetas largas) */
    ab_feed_drop(); drop_pages(&ab_feed, sizeof ab_feed);     /* Libros: catalogo abierto */
    ab_res.n = 0; ab_res_state = 0; ab_res_key[0] = 0; drop_pages(&ab_res, sizeof ab_res);   /* busqueda */
    drop_pages(img_app, sizeof img_app); drop_pages(img_base, sizeof img_base);   /* zoom de apertura: se rehacen */
    edit_bg_ok = 0;                                          /* (the home keeps its background in img_app while its icons move) */
    have_under = 0; drop_pages(img_under, sizeof img_under); drop_pages(img_sheet, sizeof img_sheet);
    have_cache_plane = 0; drop_pages(img_cache_plane, sizeof img_cache_plane);
    if (!sp_on && !hud_active) mem_trim("cierre de app");   /* con un aviso o la pilula de volumen en
                                              * pantalla no: el reposo lo recortara 20 s despues */

    lg("app cerrada: memoria devuelta en %.0f ms (%d KB libres)", now_ms() - t0, mem_avail_kb());
}
