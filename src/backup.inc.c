/* backup.inc.c - Ajustes > General > Copia de seguridad (owner 15-12: "guardar mis ajustes,
 * repositorios desde los que se baja musica, ajustes, filtros, orden de las cosas etc en una copia
 * de seguridad en Drive o en local, en el hiby, en el desktop o android app").
 *
 * The backup itself (what goes in, the file, the checks) is backup_core.inc.c. Here: the page
 * (make one now, weekly automatic copies, include accounts, the copies on the card with Restore and
 * Delete), the weekly tick of the main loop, and the Companion requests the apps send through the
 * inbox (cfgsync.inc.c): "<id>.backup-create" makes one (never with accounts) and answers
 * "created <name> <bytes>"; "<id>.backup-restore" ("file <name>") asks the user on the HiBy and
 * restores it. The apps list, download and upload the files of ByOS/backup with ByOS Sync, so the
 * copy can go to the computer, the phone or Google Drive through the system's pickers.
 * After a restore the shell starts again (the same exec as maybe_rejuvenate), so it reads the
 * restored files the way it does at boot. */

#include "backup_core.inc.c"

/* hooks of backup_core: the player settings as the Companion bundle (cfgsync.inc.c) */
#ifndef BAK_RENDER_ONLY
static int bak_settings_text(char *buf, size_t cap) { return cf_export_text(buf, cap); }
static int bak_settings_apply(char *buf, size_t n) { return cf_apply_backup(buf, n); }
#endif

#ifndef BAK_RENDER_ONLY
/* the installed ByOS (payload_version); /usr/bin/hibymod only knows the firmware build's version */
static const char *bak_version(void)
{
    static char b[40]; char v[24] = "";
    FILE *f = fopen("/usr/data/hibymod/payload_version", "r");
    if (f) { if (fgets(v, sizeof v, f)) v[strcspn(v, "\r\n")] = 0; fclose(f); }
    if (v[0]) { snprintf(b, sizeof b, "ByOS %s", v); return b; }
    const char *s = v_version(); return s && *s ? s : HIBYOS_VERSION;
}
static void bak_restart_shell(void)
{
    lg("copia: restaurada, se reinicia el shell");
    sync();
    sync_handover();                              /* hibysync keeps running: the new shell takes it over */
    if (logfp) fflush(logfp);
    char *av[] = { (char *)"/usr/data/hibymod/shell/hibyshell", 0 };
    execv(av[0], av);
    sync_handover_undo();
    lg("copia: exec fallo (%s)", strerror(errno));
}
#endif

/* ---- the page */
#define BAK_NSHOW 10
static struct bak_file bak_l[BAK_NSHOW]; static int bak_n, bak_loaded;
static char bak_title[BAK_NSHOW][48], bak_val[BAK_NSHOW][40], bak_foot[160];
static long bak_stamp_time(const char *name)          /* the local time in the name, or 0 */
{
    const char *p = bak_stamp(name); struct tm tm; memset(&tm, 0, sizeof tm);
    if (sscanf(p, "%4d%2d%2d-%2d%2d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min) != 5) return 0;
    tm.tm_year -= 1900; tm.tm_mon -= 1; tm.tm_isdst = -1;
    return (long)mktime(&tm);
}
static void bak_fmt_size(long long b, char *o, int n) { if (b >= (1 << 20)) snprintf(o, n, "%.1f MB", b / 1048576.0); else snprintf(o, n, "%lld KB", (b + 1023) >> 10); }
static void bak_when(long t, char *o, int n)
{
    if (t <= 0) { snprintf(o, n, "—"); return; }
    char d[48]; lang_date((time_t)t, d, sizeof d);
    struct tm tm; time_t tt = (time_t)t; localtime_r(&tt, &tm);
    snprintf(o, n, "%s, %02d:%02d", d, tm.tm_hour, tm.tm_min);
}
static void bak_reload(void)
{
    bak_n = bak_sd_ok() ? bak_list(bak_l, BAK_NSHOW) : 0; bak_loaded = 1;
    for (int i = 0; i < bak_n; i++) {
        long t = bak_stamp_time(bak_l[i].name); if (!t) t = bak_l[i].mtime;
        bak_when(t, bak_title[i], sizeof bak_title[i]);
        char sz[24]; bak_fmt_size(bak_l[i].size, sz, sizeof sz);
        if (bak_l[i].automatic) snprintf(bak_val[i], sizeof bak_val[i], "%s", tr("Automática"));   /* the kind, not the size: room for the date */
        else if (bak_l[i].before) snprintf(bak_val[i], sizeof bak_val[i], "%s", tr("Anterior"));
        else snprintf(bak_val[i], sizeof bak_val[i], "%s", sz);
    }
    if (BAK.last > 0) { char w[64]; bak_when(BAK.last, w, sizeof w); snprintf(bak_foot, sizeof bak_foot, tr("Última copia: %s."), w); }
    else snprintf(bak_foot, sizeof bak_foot, "%s", tr("BAK_AUTO_HELP"));
}
#ifndef BAK_RENDER_ONLY
static void bak_busy(const char *m) { toast(m); draw_toast(fr0); present(); }   /* shown before the work blocks the loop */
static void bak_now(void)
{
    if (!bak_sd_ok()) { toast(tr("Inserta una tarjeta SD")); return; }
    bak_busy(tr("Haciendo copia…"));
    char name[96];
    if (bak_create("", BAK.secrets, bak_version(), name, sizeof name)) {
        BAK.last = (long)time(0); bak_conf_save();
        lg("copia: %s", name); toast(tr("Copia guardada en la tarjeta SD"));
    } else { lg("copia: fallo (%s)", bak_err); toast(tr("No se pudo hacer la copia")); }
    bak_reload();
}
static void bak_do_restore(const char *name)
{
    char path[400]; snprintf(path, sizeof path, BAK_DIR "/%s", name);
    struct bak_info in;
    bak_busy(tr("Comprobando la copia…"));
    if (!bak_verify(path, &in)) { lg("copia: %s no valida (%s)", name, bak_err); ss_alert(tr("Esta copia no se puede restaurar"), tr("BAK_BAD_HELP"), tr("Aceptar"), 0); return; }
    char before[96];                               /* what the user has now, in case they want it back */
    if (!bak_create("before-restore", BAK.secrets, bak_version(), before, sizeof before)) lg("copia: sin copia previa (%s)", bak_err);
    bak_prune(2);
    bak_busy(tr("Restaurando…"));
    int ok = bak_restore(path);
    lg("copia: restaurada %s (%s)%s%s", name, in.version, ok ? "" : ": ", ok ? "" : bak_err);
    bak_busy(tr(ok ? "Copia restaurada" : "Algunos ajustes no se pudieron restaurar"));
    usleep(900 * 1000);
    bak_restart_shell();
}
static void bak_tap(int i)
{
    if (i < 0 || i >= bak_n) return;
    char t[120]; snprintf(t, sizeof t, "%s · %s", bak_title[i], bak_val[i]);
    const char *opts[] = { tr("Restaurar esta copia"), tr("Eliminar") };
    int r = action_sheet(t, opts, 2, 1);
    if (r == 0) {
        if (!ss_alert(tr("¿Restaurar esta copia?"), tr("BAK_RESTORE_HELP"), tr("Restaurar"), 1)) return;
        bak_do_restore(bak_l[i].name);
    } else if (r == 1) {
        if (!ss_alert(tr("¿Eliminar esta copia?"), tr("Se borra de la tarjeta SD. No se puede deshacer."), tr("Eliminar"), 1)) return;
        char p[400]; snprintf(p, sizeof p, BAK_DIR "/%s", bak_l[i].name);
        if (unlink(p)) toast(tr("No se pudo eliminar")); bak_reload();
    }
}
#else
static void bak_now(void) {}
static void bak_tap(int i) { (void)i; }
#endif
#define BAKT(k) static void bak_tap##k(void) { bak_tap(k); } static const char *bak_v##k(void) { return bak_val[k]; }
BAKT(0) BAKT(1) BAKT(2) BAKT(3) BAKT(4) BAKT(5) BAKT(6) BAKT(7) BAKT(8) BAKT(9)
static void (*const BAK_TAP[BAK_NSHOW])(void) = { bak_tap0, bak_tap1, bak_tap2, bak_tap3, bak_tap4, bak_tap5, bak_tap6, bak_tap7, bak_tap8, bak_tap9 };
static const char *(*const BAK_VAL[BAK_NSHOW])(void) = { bak_v0, bak_v1, bak_v2, bak_v3, bak_v4, bak_v5, bak_v6, bak_v7, bak_v8, bak_v9 };
static void bak_apply_auto(void) { bak_conf_save(); if (BAK.automatic && !BAK.last) BAK.last = 1; }   /* the first weekly copy comes at the next idle moment */
static void bak_apply_secrets(void) { bak_conf_save(); }
static const char *v_backup(void) { return BAK.automatic ? tr("Semanal") : ""; }

static void page_backup(struct spage *p)
{
    if (!bak_loaded) bak_reload();
    *p = (struct spage){ "Copia de seguridad" };
    p->secs[0] = (struct ssec){ 0, "BAK_HELP", { (struct srow){ "Hacer copia ahora", R_ACTION, 0, 0, 0, bak_now, 0, 0, 0, 0, !bak_sd_ok(), 0 } }, 1 };
    p->secs[1] = (struct ssec){ 0, bak_foot, { (struct srow){ "Copia automática semanal", R_TOGGLE, &BAK.automatic, 0, 0, bak_apply_auto, 0, 0, 0, 0, 0, 0 } }, 1 };
    p->secs[2] = (struct ssec){ 0, "BAK_SECRETS_HELP", { (struct srow){ "Incluir cuentas y claves", R_TOGGLE, &BAK.secrets, 0, 0, bak_apply_secrets, 0, 0, 0, 0, 0, 0 } }, 1 };
    struct ssec *s = &p->secs[3];
    *s = (struct ssec){ "COPIAS EN LA TARJETA SD", "BAK_LIST_HELP" };
    if (!bak_sd_ok()) s->rows[s->n++] = (struct srow){ "Inserta una tarjeta SD", R_INFO, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0 };
    else if (!bak_n) s->rows[s->n++] = (struct srow){ "Aún no hay copias", R_INFO, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0 };
    for (int i = 0; i < bak_n && s->n < 12; i++) s->rows[s->n++] = (struct srow){ bak_title[i], R_NAV, 0, 0, 0, BAK_TAP[i], BAK_VAL[i], 0, 0, 0, 0, 0 };
    p->nsec = 4;
}
#ifndef BAK_RENDER_ONLY
static void nav_backup(void) { bak_conf_load(); bak_reload(); open_page(page_backup, "General"); }

/* main loop, idle on Home: the weekly copy (keeps BAK_KEEP_AUTO) */
static void bak_tick(void)
{
    static double next; static int loaded;
    double t = now_ms();
    if (t < next) return;
    next = t + 10 * 60000;                         /* a look every 10 minutes */
    if (!loaded) { loaded = 1; bak_conf_load(); }
    if (!BAK.automatic || !launcher_on || V.edit || hud_active) return;
    time_t now = time(0);
    if (now < 1700000000L || (BAK.last > 1 && now - BAK.last < BAK_AUTO_DAYS * 86400L) || !bak_sd_ok()) return;   /* clock not set yet, done this week or no card */
    char name[96];
    if (bak_create("auto", BAK.secrets, bak_version(), name, sizeof name)) { BAK.last = (long)now; bak_conf_save(); bak_prune(BAK_KEEP_AUTO); lg("copia automatica: %s", name); }
    else { lg("copia automatica: fallo (%s)", bak_err); next = t + 6 * 3600000.0; }
}

/* Companion requests (cfgsync.inc.c, cfg_tick) */
static void bak_remote_create(const char *id, const char *path)
{
    unlink(path);
    char name[96], res[200];
    if (bak_create("", 0, bak_version(), name, sizeof name)) {      /* never the accounts: the file leaves the HiBy */
        char p[400]; snprintf(p, sizeof p, BAK_DIR "/%s", name); struct stat st; long long sz = stat(p, &st) ? 0 : st.st_size;
        BAK.last = (long)time(0); bak_conf_save();
        snprintf(res, sizeof res, "created %s %lld\n", name, sz); toast(tr("Copia guardada en la tarjeta SD"));
    } else snprintf(res, sizeof res, "invalid %s\n", bak_err);
    cf_result(id, res);
}
static void bak_remote_restore(const char *id, const char *path)
{
    char b[200] = ""; int f = open(path, O_RDONLY | O_CLOEXEC); if (f >= 0) { ssize_t n = read(f, b, sizeof b - 1); if (n > 0) b[n] = 0; close(f); }
    unlink(path);
    char name[100] = ""; if (sscanf(b, "file %99s", name) != 1 || !bak_name_ok(name)) { cf_result(id, "invalid not a backup name\n"); return; }
    char full[400]; snprintf(full, sizeof full, BAK_DIR "/%s", name); struct bak_info in;
    if (!bak_verify(full, &in)) { char r[160]; snprintf(r, sizeof r, "invalid %s\n", bak_err); cf_result(id, r); return; }
    char t[160], m[300]; char when[64] = "";
    long st = bak_stamp_time(name); bak_when(st, when, sizeof when);
    snprintf(t, sizeof t, "%s", tr("¿Restaurar esta copia?"));
    snprintf(m, sizeof m, "%s\n%s", when, tr("BAK_RESTORE_HELP"));
    int r = sy_alert(t, 0, m, tr("Ahora no"), tr("Restaurar"), 0, 0);
    if (r == -2) { char back[300]; snprintf(back, sizeof back, CF_IN "/%s.backup-restore", id); cf_write(back, b, strlen(b), 0644); return; }   /* asked again later */
    if (r != 1) { cf_result(id, "declined\n"); return; }
    char before[96]; if (!bak_create("before-restore", BAK.secrets, bak_version(), before, sizeof before)) lg("copia: sin copia previa (%s)", bak_err);
    bak_prune(2);
    int ok = bak_restore(full);
    lg("copia: restaurada desde la app %s%s%s", name, ok ? "" : ": ", ok ? "" : bak_err);
    { char r2[160]; snprintf(r2, sizeof r2, ok ? "applied\n" : "partial %s\n", bak_err); cf_result(id, r2); }
    bak_busy(tr(ok ? "Copia restaurada" : "Algunos ajustes no se pudieron restaurar"));
    usleep(900 * 1000);
    bak_restart_shell();
}
#endif
