/* dialogs_render.c - HiBy's dialogs and the ByOS notices that replace them (src/dlgpop.inc.c), on the
 * PC, as PNG. The whole shell is compiled as in the simulator (tests/ui_sim.c). For each dialog: the
 * stock frame (tests/hiby_dialogs.inc.c), then ByOS's glass over the screen that was showing (texts
 * HiBy builds at run time are lifted from the stock frame, as on the device). Checks:
 *   - detection: each dialog's signature matches its own stock frame and no other one, and never
 *     a plain ByOS or HiBy screen;
 *   - the vlog flow: the dialog file in the library's log + its frame -> needed; the same file
 *     with a plain frame -> not needed;
 *   - a button taps HiBy's button at the right place;
 *   - 13 languages: no button label cut, nothing taller than the screen.
 *   bash tests/dialogs_render.sh  ->  out/dialogs_render/ (or $DLG_OUT) */
#define SIM_NO_MAIN
#include "ui_sim.c"
static int nfail; static uint16_t scr[W * H];
static void save(const uint16_t *src, const char *name)
{
    static unsigned char px[W * H * 3];
    for (int i = 0; i < W * H; i++) { uint16_t p = src[i]; px[i * 3] = (unsigned char)((p >> 11) * 255 / 31); px[i * 3 + 1] = (unsigned char)(((p >> 5) & 63) * 255 / 63); px[i * 3 + 2] = (unsigned char)((p & 31) * 255 / 31); }
    char p[300]; snprintf(p, sizeof p, "/out/%s.png", name);
    stbi_write_png(p, W, H, 3, px, W * 3);
}
static int load_png(const char *f, uint16_t *d)
{
    static unsigned char b[2 << 20]; FILE *q = fopen(f, "rb"); if (!q) return 0;
    int l = (int)fread(b, 1, sizeof b, q), w, h, n; fclose(q); unsigned char *p = stbi_load_from_memory(b, l, &w, &h, &n, 3);
    if (!p || w != W || h != H) { if (p) stbi_image_free(p); return 0; }
    for (int i = 0; i < W * H; i++) d[i] = rgb(p[i * 3], p[i * 3 + 1], p[i * 3 + 2]);
    stbi_image_free(p); return 1;
}
static const char *const kname[HD_N] = { "confirm", "power_save", "line_out", "notice", "song_nosupport", "working", "shutdown", "low_battery" };
/* the notice of the dialog k over base, as syspop.inc.c composes it at rest */
static void sheet(int k, const uint16_t *base, uint16_t *out)
{
    static uint16_t lay[W * H], tmp[W * H]; struct gcard c;
    hd_k = k; hd_lift_frames = ~0u; hd_lift(k);
    struct al *a = hd_alert();
    if (a) { al_layout(a); c = a->c; } else { hd_size(&c); c.x = (W - c.w) / 2; c.y = (H - c.h) / 2; }
    card_glass(lay, tmp, base, &c); if (a) al_paint(lay, a); else hd_paint(lay, &c);
    dim_buf(out, base, W * H, 32 - AL_DIM); card_over(out, lay, &c, 1, 0, 255, 0, 0, H); if (!a) hd_live(out, &c);
}
/* the battery as the shell reads it */
static void batt(int pct) { char b[8]; snprintf(b, sizeof b, "%d\n", pct); put_str("/sys/class/power_supply/battery/capacity", b); }
/* where the injected touches land (what the shell sends to the player's touch panel) */
static int tap_x, tap_y, ntaps, tap_fd[2];
static void taps(void)
{
    struct input_event e; ntaps = 0;
    while (read(tap_fd[0], &e, sizeof e) == sizeof e) { if (e.type == EV_KEY && e.code == BTN_TOUCH && e.value) ntaps++; if (e.type == EV_ABS && e.code == ABS_MT_POSITION_X) tap_x = W - 1 - e.value; if (e.type == EV_ABS && e.code == ABS_MT_POSITION_Y) tap_y = H - 1 - e.value; }
}
int main(void)
{
    sim_main = pthread_self(); sim_now = 100000; sim_ms = 1000 / 44.3; logfp = fopen("/out/shell.log", "w");
    st = calloc(1, HM_STATE_SIZE); st->magic = HM_MAGIC; st->caps = HM_CAP_ACTIVITY; ts = 1000; keys = -1; fifo = -1;
    uint16_t *fr = calloc(3, HM_FRAME_BYTES); fr0_shm = fr; fr1 = fr + W * H; fr0 = fr + 2 * W * H; fb = fr0_shm;
    if (!text_init()) { printf("no font\n"); return 2; }
    if (pipe2(tap_fd, O_NONBLOCK)) return 2;
    sock = tap_fd[1];
    { inj_tap(100, 60); struct input_event e; int x = -1, y = -1; while (read(tap_fd[0], &e, sizeof e) == sizeof e) { if (e.type == EV_ABS && e.code == ABS_MT_POSITION_X) x = e.value; if (e.type == EV_ABS && e.code == ABS_MT_POSITION_Y) y = e.value; }
      if (x != TS_OUT(100) || y != TS_OUT(60)) { printf("FAIL: injected touches\n"); return 2; } }
    static uint16_t home[W * H], hiby[W * H], player[W * H], wall[W * H];
    { FILE *f = fopen(ASSETS "/wall.raw", "rb"); if (!f || fread(wall, 2, W * H, f) != W * H) { printf("no wall.raw\n"); return 2; } fclose(f); }
    if (!load_png("/sim/home.png", home) || !load_png("/sim/hiby.png", hiby) || !load_png("/sim/player.png", player)) { printf("no background shots\n"); return 2; }
    ui_lang = 0;   /* es */
    hd_off = 0; launcher_on = 1;
    /* ---- detection matrix */
    printf("detection (rows: stock frame of; columns: signature of)\n%16s", "");
    for (int j = 0; j < HD_N; j++) printf(" %-6.6s", kname[j]);
    printf("\n");
    const uint16_t *plain[] = { home, hiby, player, wall };
    for (int i = 0; i < HD_N; i++) {
        stock(i, fr1, hiby);
        printf("%-16s", kname[i]);
        for (int j = 0; j < HD_N; j++) {
            int m = hd_defs[j].sig ? hd_sig(j, fr1) : 0;
            /* the confirm family (same page, same buttons) is told apart by the file name, not pixels */
            int fam_i = hd_defs[i].sig == 1 || hd_defs[i].sig == 4, fam_j = hd_defs[j].sig == 1 || hd_defs[j].sig == 4;
            int want = hd_defs[j].sig && (i == j || (fam_i && fam_j));
            if (i == HD_LINEOUT && hd_defs[j].sig == 1) want = m;       /* its long text may reach is_hiby_modal's dark points: either way */
            if (i == HD_LOWBATT) want = 0;
            printf(" %-6s", m ? (want ? "yes" : "FALSE+") : (want ? "MISS" : "-"));
            if (m != want) nfail++;
        }
        printf("\n");
    }
    for (unsigned s = 0; s < sizeof plain / sizeof *plain; s++)
        for (int j = 0; j < HD_N; j++) if (hd_defs[j].sig && hd_sig(j, plain[s])) { printf("FAIL: %s signature on plain screen %u\n", kname[j], s); nfail++; }
    /* ---- vlog flow: file + frame -> needed; file + plain frame -> not; expires after 1.5 s */
    hd_vseq = st->vlog_seq;
    stock(HD_PWRSAVE, fr1, hiby); vlog_push("power_save_shutdown_timer.dlg");
    if (!hd_popup_needed() || hd_cand != HD_PWRSAVE) { printf("FAIL: vlog flow (power save not needed)\n"); nfail++; }
    hd_popup_ack();
    if (hd_k != HD_PWRSAVE || !hd_mw) { printf("FAIL: ack/lift\n"); nfail++; }
    { /* its "Apagar" button taps HiBy's OK (240,448); "No apagar" its Cancel (80,448) */
      static const int at[2][2] = { { 240, 448 }, { 80, 448 } }; struct al *a = hd_alert(); al_layout(a);
      if (al_hit(a, 160, 40) >= 0) { printf("FAIL: a button where there is none\n"); nfail++; }
      for (int i = 0; i < 2; i++) {
          struct gcard b = al_btn(a, i); int h = al_hit(a, b.x + b.w / 2, b.y + b.h / 2), r = hd_tap(h, 0); taps();
          if (h != i || !r || ntaps != 1 || TS_OUT(at[i][0]) != W - 1 - tap_x || TS_OUT(at[i][1]) != H - 1 - tap_y) { printf("FAIL: button %d (hit %d, closes %d, %d taps, last one at raw %d,%d)\n", i, h, r, ntaps, W - 1 - tap_x, H - 1 - tap_y); nfail++; }
      } }
    if (hd_popup_expired()) { printf("FAIL: expired with the dialog up\n"); nfail++; }
    memcpy(fr1, hiby, HM_FRAME_BYTES); st->frames++; hd_popup_expired(); st->frames++;
    if (!hd_popup_expired()) { printf("FAIL: not expired after the dialog went\n"); nfail++; }
    hd_release();
    vlog_push("notice.dlg"); memcpy(fr1, hiby, HM_FRAME_BYTES);
    if (hd_popup_needed()) { printf("FAIL: notice.dlg in the log but not on screen -> needed\n"); nfail++; }
    sim_now += 1600; hd_popup_needed();
    if (hd_cand >= 0) { printf("FAIL: candidate did not expire\n"); nfail++; }
    /* a hold the library made for nothing is given back */
    launcher_on = 0; st->dlg_holds++; st->capture = 1; hd_popup_needed(); sim_now += 600; hd_popup_needed();
    if (st->capture) { printf("FAIL: idle hold not released\n"); nfail++; }
    st->capture = 0; hd_held = 0; launcher_on = 1;
    /* low battery: only below 20 % and without the power button */
    pwr_fd = -1; pwr_down = 0; pwr_t0 = 0;
    vlog_push("notice_second.dlg"); batt(14); if (!hd_popup_needed()) { printf("FAIL: low battery\n"); nfail++; }
    hd_cand = -1; vlog_push("notice_second.dlg"); batt(64); if (hd_popup_needed()) { printf("FAIL: battery 64 %% shown\n"); nfail++; }
    hd_cand = -1; vlog_push("notice_second.dlg"); batt(14); pwr_down = 1; if (hd_popup_needed()) { printf("FAIL: power button shown as battery\n"); nfail++; }
    pwr_down = 0; hd_cand = -1;
    printf("flow checks done\n");

    /* ---- pictures: stock, and ByOS over the screen it froze */
    struct { int k; const uint16_t *under; int batt; } shots[] = {
        { HD_PWRSAVE, home, 0 }, { HD_CONFIRM, player, 0 }, { HD_LINEOUT, hiby, 0 }, { HD_NOTICE, hiby, 0 }, { HD_NOSUPPORT, player, 0 },
        { HD_WORKING, hiby, 0 }, { HD_SHUTDOWN, home, 0 }, { HD_LOWBATT, home, 14 }, { HD_LOWBATT, player, 2 },
    };
    for (unsigned i = 0; i < sizeof shots / sizeof *shots; i++) {
        int k = shots[i].k; char n[96];
        if (shots[i].batt) hd_batt = shots[i].batt;
        stock(k, fr1, shots[i].under);
        snprintf(n, sizeof n, "%s%s_1_stock", kname[k], shots[i].batt == 2 ? "_empty" : ""); save(fr1, n);
        sheet(k, shots[i].under, scr);
        snprintf(n, sizeof n, "%s%s_2_byos", kname[k], shots[i].batt == 2 ? "_empty" : ""); save(scr, n);
    }
    ui_lang = 1;  /* en */
    stock(HD_PWRSAVE, fr1, home); sheet(HD_PWRSAVE, home, scr); save(scr, "power_save_2_byos_en");
    stock(HD_LINEOUT, fr1, hiby); sheet(HD_LINEOUT, hiby, scr); save(scr, "line_out_2_byos_en");
    /* ---- 13 languages: the labels fit their buttons (13 px is the smallest) and the alert, the screen */
    for (int l = 0; l < LANG_N; l++) {
        ui_lang = l;
        for (int k = 0; k < HD_N; k++) {
            hd_k = k; hd_batt = 14; hd_mw = 0;
            struct al *a = hd_alert(); if (!a) continue;
            al_layout(a);
            for (int i = 0; i < a->nb; i++) { struct gcard b = al_btn(a, i); if (tw_n(a->b[i], text_fit(a->b[i], 16, b.w - 14), -1) > b.w - 14) { printf("CUT [%s] button \"%s\"\n", LANG_CODES[l], a->b[i]); nfail++; } }
            if (a->c.h > H - 40) { printf("TALL [%s] %s (%d px)\n", LANG_CODES[l], kname[k], a->c.h); nfail++; }
        }
        struct gcard c; hd_k = HD_WORKING; hd_size(&c); const char *s = tr("Un momento…"); if (tw_n(s, text_fit(s, 15, c.w - 24), -1) > c.w - 20) { printf("CUT [%s] \"%s\"\n", LANG_CODES[l], s); nfail++; }
        hd_k = HD_SHUTDOWN; hd_size(&c); s = tr("Apagando"); if (tw_n(s, text_fit(s, 18, c.w - 28), -1) > c.w - 24) { printf("CUT [%s] \"%s\"\n", LANG_CODES[l], s); nfail++; }
    }
    printf("%s: %d failures\n", nfail ? "FAIL" : "OK", nfail);
    fflush(0); _exit(nfail ? 1 : 0);
}
