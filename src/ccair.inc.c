/* ccair.inc.c - Centro de control: modo avion y boton de Wi-Fi.
 *
 * Modo avion (como iOS): apaga Wi-Fi y Bluetooth recordando cual estaba encendido; al quitarlo
 * vuelve a encender solo esos. El estado se guarda en AIR_FILE ("wifi bt" anteriores), asi
 * sobrevive a un reinicio. Si el usuario enciende Wi-Fi o Bluetooth a mano, el modo avion se
 * da por terminado (cc_air_radio_on). Con ADB por Wi-Fi pide confirmacion antes de cortar.
 * Los ajustes del reproductor se cambian en un hilo: el panel nunca se bloquea. */
#define AIR_FILE "/usr/data/hibymod/shell/airplane"

static int air_on = -1, air_prev_wifi, air_prev_bt;
static volatile int air_busy;
static volatile int air_wifi_want = -1;   /* Wi-Fi button: what was asked, until its thread is done */

static void air_load(void)
{
    if (air_on >= 0) return;
    air_on = 0;
    FILE *f = fopen(AIR_FILE, "r"); if (!f) return;
    int w = 0, b = 0;
    if (fscanf(f, "%d %d", &w, &b) == 2) { air_on = 1; air_prev_wifi = w != 0; air_prev_bt = b != 0; }
    fclose(f);
}
static void air_save(void)
{
    if (!air_on) { unlink(AIR_FILE); return; }
    FILE *f = fopen(AIR_FILE, "w"); if (!f) return;
    fprintf(f, "%d %d\n", air_prev_wifi, air_prev_bt); fclose(f);
}
static int cc_air_state(void) { air_load(); return air_on > 0; }
static void cc_air_radio_on(void) { air_load(); if (air_on > 0) { air_on = 0; air_save(); lg("modo avion: fin (radio encendida a mano)"); } }

/* a: bit0 cambiar Wi-Fi, bit1 su valor, bit2 cambiar Bluetooth, bit3 su valor */
static void *air_thread(void *a)
{
    int v = (int)(intptr_t)a;
    if (v & 4) {
        int bv = v >> 3 & 1;
        if (wl_bt_apply(bv) < 0) { int r = -1; if (!hs_get("bt", &r) && r >= 0) ccbt_on = r; }
    }
    if (v & 1) wl_hs_set("wifi", v >> 1 & 1);
    if (wl_started) { wl_push(&wl_qw, J_HSREAD, 0, 0, 0); wl_push(&wl_qw, J_REFRESH, 0, 0, 0); wl_push(&wl_qb, J_REFRESH, 0, 0, 0); }
    air_wifi_want = -1;
    air_busy = 0;
    return 0;
}
static int air_wifi_now(void)
{
    if (air_busy && air_wifi_want >= 0) return air_wifi_want;   /* optimista, como iOS */
    int w = 0;
    if (hs_ini_get("wifi", &w)) w = 0;
    if (wl_started) { pthread_mutex_lock(&wl_mu); if (WS.wpend) w = WS.wpend - 1; else if (WS.wset >= 0) w = WS.wset; pthread_mutex_unlock(&wl_mu); }
    return w != 0;
}
static int cc_air_toggle(const char **why)
{
    air_load();
    if (why) *why = 0;
    if (air_busy || ccbt_busy) { if (why) *why = tr("Espera a que termine la operación"); return -1; }
    int on = !air_on, job;
    if (on) {
        int w = air_wifi_now(), b = cc_bt_state();
        /* ADB por Wi-Fi: apagar el Wi-Fi corta la sesion; hay que confirmarlo (sin rotulo si se cancela) */
        if (w && wl_adb_wifi() && !confirm(tr("WL_ADB_WARN"), tr("Desactivar Wi-Fi"))) return -1;
        air_prev_wifi = w; air_prev_bt = b;
        job = (w ? 1 : 0) | (b ? 4 : 0);                   /* apagar lo que este encendido */
        if (b) ccbt_on = 0;
    } else {
        job = (air_prev_wifi ? 1 | 2 : 0) | (air_prev_bt ? 4 | 8 : 0);   /* encender lo que lo estaba */
        if (air_prev_bt) ccbt_on = 1;
    }
    air_on = on; air_save();
    lg("modo avion: %s (wifi %d, bt %d)", on ? "activado" : "desactivado", air_prev_wifi, air_prev_bt);
    if (job) {
        air_busy = 1;
        pthread_t t;
        if (pthread_create(&t, 0, air_thread, (void *)(intptr_t)job)) {      /* sin hilo no se cambia nada: deshacer */
            air_busy = 0; air_on = !on; air_save(); ccbt_on = -1;
            if (why) *why = tr("No se pudo cambiar el ajuste");
            return -1;
        }
        pthread_detach(t);
    }
    return on;
}

/* Wi-Fi button of the Control Centre (19-12, owner): a tap switches Wi-Fi, like iOS (it opened
 * Wireless and, inside an app, closed the app); holding it opens Wireless. The same thread and
 * the same ADB-over-Wi-Fi confirmation as Airplane Mode; switching it on ends Airplane Mode. */
static int cc_wifi_toggle(const char **why)
{
    if (why) *why = 0;
    if (air_busy || ccbt_busy) { if (why) *why = tr("Espera a que termine la operación"); return -1; }
    int on = !air_wifi_now();
    if (!on && wl_adb_wifi() && !confirm(tr("WL_ADB_WARN"), tr("Desactivar Wi-Fi"))) return -1;
    if (on) cc_air_radio_on();
    air_wifi_want = on; air_busy = 1;
    pthread_t t;
    if (pthread_create(&t, 0, air_thread, (void *)(intptr_t)(1 | (on ? 2 : 0)))) {
        air_busy = 0; air_wifi_want = -1;
        if (why) *why = tr("No se pudo cambiar el ajuste");
        return -1;
    }
    pthread_detach(t);
    lg("cc: Wi-Fi %s", on ? "on" : "off");
    return on;
}
