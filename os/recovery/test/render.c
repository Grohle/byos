/* render.c - every screen of the ByOS Recovery, drawn on the PC by the program itself.
 *
 * byosrecovery.c is included whole: what is drawn and checked here is the code that runs on the
 * player, with its PC backend (canvas in memory, virtual clock, keys from a script). Nothing is
 * drawn by a second implementation, so a picture from here is what the panel will show.
 *
 *   render --src os/recovery/test --out out/recovery/render [--update] [--only CASE]
 *
 * A case (cases/NAME.case) is the set of files recovery.sh would write plus a key script. Lines
 * before the first section:
 *     use FIXTURE         the sections of fixtures/FIXTURE.fix come first (may repeat)
 *     mode menu|progress  which mode of the program runs (menu)
 *     decision TEXT       the line the run must leave in recovery.dec ("-": no file)
 *     rc N                its exit code (0)
 *     lang es|en|both     (both)
 *     elided ok           run-time text (a long version name) may be shortened in this case
 *     ends-at MS          time of the virtual clock at which the last frame must be drawn
 * Sections, copied line by line into the file of the same name: [state] [kernels] [roms] [log]
 * [clean] [prog] [pos] [keys]; [pos-after] is what recovery.pos must hold when the run ends.
 * Pictures ("shot NAME" in the keys) go to OUT/es and OUT/en.
 *
 * It FAILS (exit 1) when
 *   - a fixed text does not fit: label plus value, title, subtitle, hint, step, countdown;
 *   - a character is missing from the baked font;
 *   - a run-time text was shortened and the case does not say that this is meant;
 *   - a row that can be chosen cannot be reached with the wheel (down and up), or is not whole
 *     on the screen when selected; part of a list cannot be scrolled into view; a screen that
 *     cannot scroll has more text than fits;
 *   - an "expect" of the script fails, keys of the script were never read, a picture is taken of
 *     a frame that is out of date, two pictures have one name;
 *   - the decision, the exit code or the saved position are not the expected ones;
 *   - the sequence of screens and selected rows in recovery.trace differs from expect/NAME.path
 *     (written by --update: read them when they change);
 *   - a screen, a decision or a state of a progress plan has no case.
 * Before anything else it checks its own checks: screens broken on purpose must be caught.
 */
#define REC_NO_MAIN
#include "../byosrecovery.c"
#include <dirent.h>

enum { T_STATE, T_KERNELS, T_ROMS, T_LOG, T_CLEAN, T_PROG, T_POS, T_KEYS, T_POSAFTER, T_N };
static const char *const SECT[T_N] = { "state", "kernels", "roms", "log", "clean", "prog", "pos", "keys", "pos-after" };
static const char *const SFILE[T_N] = { "recovery.state", "recovery.kernels", "recovery.roms", "recovery.log", "recovery.clean",
                                        "recovery.prog", "recovery.pos", "keys", 0 };
#define SECT_MAX 6144
#define SETMAX 256

struct tcase {
    char name[64], dec[160];
    int progress, rc, langs, elide_ok, ends_at, nogold, trace_wraps;
    char sect[T_N][SECT_MAX];
};
struct set { char v[SETMAX][56]; int n; };

static char o_src[200] = "os/recovery/test", o_out[200] = "out/recovery/render", o_expect[240];
static int o_update, o_quiet, n_fail, n_runs, n_shots, n_updated;
static const struct tcase *cur;
static int cur_lang;
static struct set shot_names[2], shot_screens[2], decisions[2], plan_states[2], case_names;

static void failf(const char *f, ...) __attribute__((format(printf, 1, 2)));
static void failf(const char *f, ...)
{
    char b[700];
    va_list a;
    va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a);
    n_fail++;
    if (!o_quiet) fprintf(stderr, "FAIL %s [%s]: %s\n", cur ? cur->name : "-", cur_lang ? "en" : "es", b);
}
static int set_has(const struct set *s, const char *v)
{
    for (int i = 0; i < s->n; i++) if (!strcmp(s->v[i], v)) return 1;
    return 0;
}
static int set_add(struct set *s, const char *v)
{
    if (set_has(s, v)) return 0;
    if (s->n < SETMAX) scpy(s->v[s->n++], sizeof s->v[0], v);
    return 1;
}
static void mkdirs(const char *path)
{
    char b[300];
    scpy(b, sizeof b, path);
    for (char *p = b + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(b, 0755); *p = '/'; }
    mkdir(b, 0755);
}
static void write_text(const char *path, const char *txt)
{
    FILE *f = fopen(path, "w");
    if (!f || fputs(txt, f) < 0) failf("cannot write %s", path);
    if (f) fclose(f);
}

/* ================================================================ cases */
static void case_init(struct tcase *c, const char *name)
{
    memset(c, 0, sizeof *c);
    scpy(c->name, sizeof c->name, name);
    scpy(c->dec, sizeof c->dec, "-");
    c->langs = 3; c->ends_at = -1;
}
static void case_load(struct tcase *c, const char *path, int fixture)
{
    FILE *f = fopen(path, "r");
    char line[600];
    int k = -1;
    if (!f) { failf("cannot read %s", path); return; }
    while (fgets(line, sizeof line, f)) {
        chomp(line);
        if (line[0] == '[') {
            k = -1;
            for (int i = 0; i < T_N; i++) if (!strcmp(line + 1, fmt("%s]", SECT[i]))) k = i;
            if (k < 0) { failf("%s: unknown section %s", path, line); break; }
        } else if (k >= 0) {
            size_t l = strlen(c->sect[k]);
            if (!line[0]) continue;
            if (l + strlen(line) + 2 > SECT_MAX) { failf("%s: section [%s] is longer than %d bytes", path, SECT[k], SECT_MAX); break; }
            sprintf(c->sect[k] + l, "%s\n", line);
        } else if (line[0] && line[0] != '#') {
            char key[32] = "", val[200] = "";
            sscanf(line, "%31s %199[^\n]", key, val);
            if (!strcmp(key, "use")) { char p[440]; snprintf(p, sizeof p, "%s/fixtures/%s.fix", o_src, val); case_load(c, p, 1); }
            else if (fixture) failf("%s: '%s' before the first section", path, key);
            else if (!strcmp(key, "mode")) c->progress = !strcmp(val, "progress");
            else if (!strcmp(key, "decision")) scpy(c->dec, sizeof c->dec, val);
            else if (!strcmp(key, "rc")) c->rc = atoi(val);
            else if (!strcmp(key, "lang")) c->langs = !strcmp(val, "es") ? 1 : !strcmp(val, "en") ? 2 : 3;
            else if (!strcmp(key, "elided")) c->elide_ok = 1;
            else if (!strcmp(key, "ends-at")) c->ends_at = atoi(val);
            else failf("%s: unknown line '%s'", path, line);
        }
    }
    fclose(f);
}

/* ================================================================ what a picture cannot show
 * Called on every "shot": turns the wheel over the whole screen and puts everything back. */
static void audit(const char *shot)
{
    static unsigned char down[MAXROWS], up[MAXROWS];
    int sel0 = g.sel, scroll0 = g.scroll, guard = 0, kind = top()->kind, prev;
    memset(down, 0, sizeof down); memset(up, 0, sizeof up);
    if (g.sel >= 0 && (!selectable(g.sel) || !row_visible(g.sel)))
        failf("%s: the selected row '%s' is not whole on the screen", shot, g.scr.r[g.sel].id);
    for (int i = 0; i < g.scr.n; i++) for (int j = 0; j < i; j++)
        if (selectable(i) && selectable(j) && !strcmp(g.scr.r[i].id, g.scr.r[j].id)) failf("%s: two rows are called '%s'", shot, g.scr.r[i].id);
    if (g.mode == M_PROGRESS || kind == S_LEAVE || kind == S_NOTICE) {
        if (g.content_h > VH) failf("%s: %d px of text on a screen that cannot scroll (%d fit)", shot, g.content_h, VH);
        return;
    }
    while (move(-1) && ++guard < 600) ;
    if (g.scroll != 0) failf("%s: the top of the list cannot be reached", shot);
    if (g.sel >= 0) down[g.sel] = 1;
    for (prev = g.scroll; move(1) && ++guard < 1200; prev = g.scroll) {
        if (g.scroll - prev > VH) failf("%s: one turn of the wheel jumps over %d px of the list", shot, g.scroll - prev - VH);
        if (g.sel >= 0) { down[g.sel] = 1; if (!row_visible(g.sel)) failf("%s: row '%s' is selected while cut by the edge", shot, g.scr.r[g.sel].id); }
    }
    if (g.scroll != max_scroll()) failf("%s: the end of the list cannot be reached", shot);
    if (g.sel >= 0) up[g.sel] = 1;
    for (prev = g.scroll; move(-1) && ++guard < 1800; prev = g.scroll) {
        if (prev - g.scroll > VH) failf("%s: one turn of the wheel jumps over %d px of the list", shot, prev - g.scroll - VH);
        if (g.sel >= 0) { up[g.sel] = 1; if (!row_visible(g.sel)) failf("%s: row '%s' is selected while cut by the edge", shot, g.scr.r[g.sel].id); }
    }
    if (guard >= 1800) failf("%s: the wheel never reaches an end", shot);
    for (int i = 0; i < g.scr.n; i++) {
        if (!selectable(i)) continue;
        if (!down[i]) failf("%s: row '%s' cannot be reached turning the wheel down", shot, g.scr.r[i].id);
        if (!up[i]) failf("%s: row '%s' cannot be reached turning the wheel up", shot, g.scr.r[i].id);
    }
    g.sel = sel0; g.scroll = scroll0;
    remember();
}
static void on_shot(const char *name, const char *path)
{
    struct stat st;
    n_shots++;
    if (!set_add(&shot_names[cur_lang], name)) failf("two pictures are called %s", name);
    if (g.dirty) failf("%s: the picture is of a frame that is out of date", name);
    if (png_write(path) || stat(path, &st) || st.st_size < 500) failf("cannot write %s", path);
    set_add(&shot_screens[cur_lang], g.scr.id);
    if (g.mode == M_PROGRESS && g.pr.plan)
        set_add(&plan_states[cur_lang], fmt("%s %s", ((const struct plan *)g.pr.plan)->name,
                g.pr.end == END_NONE ? "run" : g.pr.end == END_OK ? "ok" : g.pr.end == END_FAIL ? "fail" : "restart"));
    audit(name);
}

/* ================================================================ one run */
/* recovery.trace -> one line per change of screen or selected row; returns the frames drawn */
static int trace_path(const char *run, char *out, size_t n, long *last)
{
    static char b[40000];
    char prev[120] = "", *line, *save;
    int frames = 0, emptied = 0;
    out[0] = 0; *last = -1;
    if (read_file(fmt("%s/recovery.trace", run), b, sizeof b) < 0) { failf("no recovery.trace"); return 0; }
    if (strncmp(b, "# byosrecovery ", 15) && !cur->trace_wraps) failf("recovery.trace does not start with the program's own line");
    for (line = strtok_r(b, "\n", &save); line; line = strtok_r(0, "\n", &save)) {
        char scr[48], row[48], crc[16], key[120];
        long ms;
        if (line[0] == '#') { if (strstr(line, "emptied")) emptied = 1; continue; }
        if (sscanf(line, "%ld %47s %47s %15s", &ms, scr, row, crc) != 4 || strlen(crc) != 8) { failf("bad trace line: %s", line); continue; }
        snprintf(key, sizeof key, "%s %s", scr, row);
        if (strcmp(key, prev)) { snprintf(out + strlen(out), n - strlen(out), "%s\n", key); scpy(prev, sizeof prev, key); }
        *last = ms; frames++;
    }
    if (emptied != cur->trace_wraps) failf("%s", emptied ? "the trace passed 16 KB and was emptied: too long a case to be checked" : "the trace was not emptied at 16 KB");
    return frames;
}
static void check_gold(const struct tcase *c, int lang, const char *path)
{
    static char gold[8192];
    char f1[400], f2[400];
    snprintf(f1, sizeof f1, "%s/%s.path", o_expect, c->name);
    snprintf(f2, sizeof f2, "%s/%s.en.path", o_expect, c->name);
    if (o_update) {
        /* one file for both languages; a second one only where English really differs (a
         * longer text moved a row out of sight) */
        if (!lang || c->langs == 2) { if (read_file(f1, gold, sizeof gold) < 0 || strcmp(gold, path)) { write_text(f1, path); n_updated++; } unlink(f2); }
        else if (read_file(f1, gold, sizeof gold) >= 0 && strcmp(gold, path)) { write_text(f2, path); n_updated++; }
        return;
    }
    const char *f = lang && !access(f2, R_OK) ? f2 : f1;
    if (read_file(f, gold, sizeof gold) < 0) { failf("%s is missing: run render.sh --update and read what it writes", f); return; }
    if (strcmp(gold, path)) {
        const char *a = gold, *b = path;
        int ln = 1;
        while (*a && *a == *b) { if (*a == '\n') ln++; a++; b++; }
        failf("the trace differs from %s at line %d (expected: %.*s, got: %.*s)", f, ln, (int)strcspn(a, "\n"), a, (int)strcspn(b, "\n"), b);
    }
}
static int run_case(const struct tcase *c, int lang)
{
    static const char *const OLD[] = { "recovery.dec", "recovery.dec.new", "recovery.trace", "recovery.beat", "recovery.pos.new" };
    static char path[8192];
    const char *ln = lang ? "en" : "es";
    char run[520], shots[520], keys[560], dec[200], pos[600];
    char *argv[14];
    int argc = 0, rc, before = n_fail, frames;
    unsigned long beats = 0;
    long last;
    cur = c; cur_lang = lang;
    snprintf(run, sizeof run, "%s/run/%s.%s", o_out, c->name, ln);
    snprintf(shots, sizeof shots, "%s/%s", o_out, ln);
    snprintf(keys, sizeof keys, "%s/keys", run);
    mkdirs(run); mkdirs(shots);
    for (int i = 0; i < T_N; i++) {
        if (!SFILE[i]) continue;
        const char *p = fmt("%s/%s", run, SFILE[i]);
        unlink(p);
        if (c->sect[i][0]) write_text(p, c->sect[i]);
    }
    for (size_t i = 0; i < sizeof OLD / sizeof OLD[0]; i++) unlink(fmt("%s/%s", run, OLD[i]));
    argv[argc++] = (char *)"byosrecovery"; argv[argc++] = (char *)(c->progress ? "progress" : "menu");
    argv[argc++] = (char *)"--host"; argv[argc++] = (char *)"--tmp"; argv[argc++] = run;
    argv[argc++] = (char *)"--lang"; argv[argc++] = (char *)ln; argv[argc++] = (char *)"--shots"; argv[argc++] = shots;
    if (c->sect[T_KEYS][0]) { argv[argc++] = (char *)"--keys"; argv[argc++] = keys; }
    rc = rec_main(argc, argv);
    if (g.trace_fd >= 0) close(g.trace_fd);
    if (g.beat_fd >= 0) close(g.beat_fd);
    n_runs++;

    if (rc != c->rc) failf("exit code %d, expected %d", rc, c->rc);
    for (int i = 0; i < g.nfit && i < 8; i++) failf("does not fit: %s", g.fit_msg[i]);
    if (g.nfit > 8) failf("and %d more texts that do not fit", g.nfit - 8);
    if (g.missing) failf("%d characters are missing from the font", g.missing);
    if (g.elided && !c->elide_ok) failf("%d run-time texts were shortened (say 'elided ok' in the case if that is meant)", g.elided);
    if (g.expect_failed) failf("an 'expect' line of the script failed (the message is above)");
    else if (g.sc_i < g.sc_n) failf("%d commands of the script were never run", g.sc_n - g.sc_i);
    if (g.sc_skipped) failf("%d keys of the script came after the menu had ended", g.sc_skipped);
    if (read_file(fmt("%s/recovery.dec", run), dec, sizeof dec) < 0) scpy(dec, sizeof dec, "-"); else chomp(dec);
    if (strcmp(dec, c->dec)) failf("decision '%s', expected '%s'", dec, c->dec);
    if (!access(fmt("%s/recovery.dec.new", run), F_OK)) failf("recovery.dec.new was left behind");
    if (c->sect[T_POSAFTER][0]) {
        if (read_file(fmt("%s/recovery.pos", run), pos, sizeof pos) < 0) pos[0] = 0;
        if (strcmp(pos, c->sect[T_POSAFTER])) failf("recovery.pos holds '%s', expected '%s'", pos, c->sect[T_POSAFTER]);
    }
    frames = trace_path(run, path, sizeof path - 240, &last);
    snprintf(path + strlen(path), 240, "= %s\n", dec);
    if (!frames) failf("no frame was drawn");
    if (c->ends_at >= 0 && last != c->ends_at) failf("the last frame was drawn at %ld ms, expected %d", last, c->ends_at);
    if (read_file(fmt("%s/recovery.beat", run), pos, sizeof pos) < 0 || sscanf(pos, "%lu", &beats) != 1 || beats < 1) failf("no heartbeat in recovery.beat");
    if (!c->nogold) check_gold(c, lang, path);
    if (!strncmp(dec, "action ", 7)) { char *sp = strchr(dec + 7, ' '); if (sp) *sp = 0; }
    set_add(&decisions[lang], dec);
    return n_fail - before;
}

/* ================================================================ the progress plans
 * Every plan of the program is drawn running, finished and failed, so a new plan (or a longer
 * step text) is checked without anybody writing a case for it. */
static const struct { const char *plan, *arg, *ok, *bad; } PARG[] = {
    { "verify", "", "372", "3 ficheros no coinciden con la tarjeta.|3 files do not match the card." },
    { "clean", "", "1,8 MB|1.8 MB", "No se ha podido borrar.|It could not be deleted." },
    { "layout", "", "", "No se ha podido guardar la copia.|The copy could not be saved." },
    { "savelog", "", "", "No se puede escribir en la tarjeta.|The card cannot be written." },
    { "forget", "", "", "No se han podido borrar los contadores.|The counters could not be cleared." },
    { "install", "1.2.7-alpha.4", "", "falta espacio en la memoria interna|not enough free internal storage" },
    { "reinstall", "1.2.7-alpha.3", "", "el paquete de la tarjeta está dañado|the package on the card is damaged" },
    { "rollback", "1.2.7-alpha.3", "", "la versión anterior ya no está en la tarjeta|the previous version is no longer on the card" },
    { "trialcheck", "byos-7.4.2", "", "la huella no coincide|the hash does not match" },
    { "kalways", "byos-7.4.2", "", "la prueba no está confirmada|the trial is not confirmed" },
    { "hibyui", "", "", "no hay memoria para los montajes|no memory for the mounts" },
    { "byos-off", "", "", "No se ha podido guardar la marca.|The marker could not be saved." },
    { "byos-on", "", "", "No se ha podido quitar la marca.|The marker could not be removed." },
};
static void run_plans(void)
{
    static struct tcase c;
    for (size_t i = 0; i < sizeof PLANS / sizeof PLANS[0]; i++) {
        const struct plan *p = &PLANS[i];
        const char *arg = "", *ok = "", *bad = "No se ha podido.|It could not be done.";
        int n = 0, fails = 0;
        for (size_t j = 0; j < sizeof PARG / sizeof PARG[0]; j++)
            if (!strcmp(PARG[j].plan, p->name)) { arg = PARG[j].arg; ok = PARG[j].ok; bad = PARG[j].bad; }
        while (n < 7 && p->steps[0][n]) n++;
        case_init(&c, fmt("plan-%s", p->name));
        c.progress = 1; c.nogold = 1; scpy(c.dec, sizeof c.dec, "menu");
        scpy(c.sect[T_STATE], SECT_MAX, "battery=83\nidle=30\n");
        snprintf(c.sect[T_KEYS], SECT_MAX, "feed plan %s %s\nfeed step %d\nsleep 400\nexpect progress -\nshot 7%02d-progreso-%s-1\n"
                 "feed step %d\nsleep 400\nfeed end ok %s\nsleep 400\nexpect progress back\nshot 7%02d-progreso-%s-2-hecho\nkey play\n",
                 p->name, arg, (n + 1) / 2, (int)i + 1, p->name, n, ok, (int)i + 1, p->name);
        for (int lang = 0; lang < 2; lang++) fails += run_case(&c, lang);
        case_init(&c, fmt("plan-%s-error", p->name));
        c.progress = 1; c.nogold = 1; scpy(c.dec, sizeof c.dec, "menu idle");
        scpy(c.sect[T_STATE], SECT_MAX, "battery=83\nidle=30\n");
        snprintf(c.sect[T_KEYS], SECT_MAX, "feed plan %s %s\nfeed step %d\nsleep 400\nfeed end fail %s\nsleep 400\nexpect progress back\nshot 7%02d-progreso-%s-3-error\n",
                 p->name, arg, (n + 1) / 2, bad, (int)i + 1, p->name);
        for (int lang = 0; lang < 2; lang++) fails += run_case(&c, lang);
        printf("%-4s plan %-22s es en\n", fails ? "FAIL" : "ok", p->name);
    }
}

/* The trace lives in RAM on a 64 MB player: a menu left open for ten minutes must not let it
 * grow past its limit. */
static void check_trace_limit(void)
{
    static struct tcase c;
    struct stat st;
    case_init(&c, "trace-limit");
    c.nogold = 1; c.trace_wraps = 1; c.ends_at = 1200000;
    scpy(c.dec, sizeof c.dec, "idle max");
    scpy(c.sect[T_STATE], SECT_MAX, "caps=boot,hiby\nreason=once\nidle=600\nmax=1200\n");
    scpy(c.sect[T_KEYS], SECT_MAX, "sleep 590000\nkey down\nsleep 590000\nkey up\n");
    int fails = run_case(&c, 0);
    if (stat(fmt("%s/run/trace-limit.es/recovery.trace", o_out), &st) || st.st_size > 17000) { failf("recovery.trace grew to %ld bytes", (long)st.st_size); fails++; }
    printf("%-4s %-27s es     (20 minutes open: the trace stays under 17 KB)\n", fails ? "FAIL" : "ok", c.name);
}

static void coverage(int lang)
{
    static const char *const SCREENS[] = { "main", "status", "log", "kernel", "kimg", "rom", "rimg", "repair", "trial", "notice-nokeys",
        "leave-boot", "leave-hiby", "leave-idle", "leave-stuck", "leave-restart", "progress",
        "confirm-ktrial", "confirm-kalways", "confirm-kprev", "confirm-rinstall", "confirm-rreinstall", "confirm-hibyui",
        "confirm-byos-off", "confirm-byos-on", "confirm-forget", "confirm-layout", "confirm-clean" };
    static const char *const DECS[] = { "boot", "hiby-kernel", "idle timeout", "idle max", "idle stuck", "idle nokeys", "restart",
        "menu", "menu idle", "menu stalled" };
    static const char *const PST[] = { "run", "ok", "fail" };
    cur = 0; cur_lang = lang;
    for (size_t i = 0; i < sizeof SCREENS / sizeof SCREENS[0]; i++)
        if (!set_has(&shot_screens[lang], SCREENS[i])) failf("no case takes a picture of the screen '%s'", SCREENS[i]);
    for (size_t i = 0; i < sizeof DECS / sizeof DECS[0]; i++)
        if (!set_has(&decisions[lang], DECS[i])) failf("no case ends with the decision '%s'", DECS[i]);
    for (int i = 0; i < X_COUNT; i++)
        if (!set_has(&decisions[lang], fmt("action %s", ACT_NAME[i]))) failf("no case reaches the action '%s' with the keys", ACT_NAME[i]);
    for (size_t i = 0; i < sizeof PLANS / sizeof PLANS[0]; i++) for (int k = 0; k < 3; k++)
        if (!set_has(&plan_states[lang], fmt("%s %s", PLANS[i].name, PST[k]))) failf("no picture of the plan '%s' in state '%s'", PLANS[i].name, PST[k]);
}

/* ================================================================ the checks, checked */
static void fake_begin(int kind)
{
    memset(&g, 0, sizeof g);
    g.trace_fd = g.beat_fd = -1; g.sel = -1; g.shown_secs = -1;
    g.be = &HOST; g.host = 1; g.depth = 1; g.nav[0].kind = kind;
    head("fake", "Fake", 0, "", 0);
}
static void fake_end(void)
{
    layout();
    for (int i = 0; i < g.scr.n && g.sel < 0; i++) if (selectable(i)) g.sel = i;
}
static int audit_fails(void)
{
    int before = n_fail, n;
    o_quiet = 1; audit("self-test"); o_quiet = 0;
    n = n_fail - before; n_fail = before;
    return n;
}
static int quiet_run(const struct tcase *c)
{
    int before = n_fail, n;
    o_quiet = !getenv("RENDER_LOUD"); run_case(c, 0); o_quiet = 0;      /* RENDER_LOUD=1: see why a self-test run fails */
    n = n_fail - before; n_fail = before;
    return n;
}
static int selftest(void)
{
    static struct tcase c;
    int n = 0, ok = 0;
    char keep[240];
#define MUST(what, cond) do { n++; if (cond) ok++; else fprintf(stderr, "SELF-TEST FAIL: %s\n", what); } while (0)
    /* label plus value: 32 + 2 + 10 columns do not fit in 38 */
    fake_begin(S_MAIN); add_item("a", "Una etiqueta fija bastante larga", "y un valor", A_NONE, 0, 0); fake_end();
    MUST("a fixed label plus value that do not fit are reported", g.nfit == 1 && strstr(g.fit_msg[0], "label+value"));
    fake_begin(S_MAIN); add_item("a", "Una etiqueta fija bastante larga", "y un valor", A_NONE, 0, 0)->wide = 1; fake_end();
    MUST("the same row written for two lines is accepted", g.nfit == 0 && g.scr.r[0].two);
    fake_begin(S_MAIN); add_item("a", "Etiqueta de veintiséis col", "diez colum", A_NONE, 0, 0); fake_end();
    MUST("label plus value of 36 columns stay on one line", g.nfit == 0 && !g.scr.r[0].two);
    fake_begin(S_MAIN); add_item("a", "Una etiqueta fija que no cabe en la pantalla", "", A_NONE, 0, 0); fake_end();
    MUST("a fixed label wider than the screen is reported", g.nfit == 1);
    fake_begin(S_MAIN); add_item("a", "Una versión con un nombre que no cabe en la pantalla", "", A_NONE, 0, 0)->ldyn = 1; fake_end();
    MUST("a run-time label wider than the screen is shortened and counted", g.nfit == 0 && g.elided == 1 && u8len(g.scr.r[0].label) == COLS);
    fake_begin(S_MAIN); head("fake", "Un título fijo de 27 column", 0, "", 0); fake_end();
    MUST("a fixed title of 27 characters is reported", g.nfit == 1 && strstr(g.fit_msg[0], "title"));
    fake_begin(S_MAIN); head("fake", "Un título fijo de 26 colum", 0, "", 0); fake_end();
    MUST("a fixed title of 26 characters is accepted", g.nfit == 0);
    fake_begin(S_MAIN); head("fake", "Fake", 0, "Un subtítulo fijo que no cabe en una línea", 0); fake_end();
    MUST("a subtitle wider than the screen is reported", g.nfit == 1);
    fake_begin(S_MAIN); hint("uno\ndos\ntres", 0); fake_end();
    MUST("a hint of three lines is reported", g.nfit == 1);
    fake_begin(S_MAIN); add_sec("UNA SECCIÓN CON UN NOMBRE QUE NO CABE EN ELLA"); fake_end();
    MUST("a section name wider than the screen is reported", g.nfit == 1);
    fake_begin(S_MAIN); text(0, 0, "\xE6\xBC\xA2", &F16, C_FG);
    MUST("a character that the font lacks is counted", g.missing > 0);
    /* rows that the wheel cannot reach */
    fake_begin(S_MAIN);
    for (int i = 0; i < 40; i++) add_item(fmt("r%d", i), fmt("Fila %d", i), "", A_NONE, 0, 0);
    fake_end();
    MUST("a list of 40 rows that scrolls passes the audit", audit_fails() == 0 && g.content_h > VH);
    fake_begin(S_MAIN);
    add_item("a", "Uno", "", A_NONE, 0, 0); add_item("b", "Dos", "", A_NONE, 0, 0); add_item("c", "Tres", "", A_NONE, 0, 0);
    fake_end();
    g.scr.r[1].h = VH + 20; g.scr.r[2].y = (short)(g.scr.r[1].y + g.scr.r[1].h); g.content_h = g.scr.r[2].y + g.scr.r[2].h;
    MUST("a row taller than the list (never whole on the screen) is caught", audit_fails() > 0);
    fake_begin(S_MAIN); add_item("a", "Uno", "", A_NONE, 0, 0); add_item("a", "Dos", "", A_NONE, 0, 0); fake_end();
    MUST("two rows with one name are caught", audit_fails() > 0);
    fake_begin(S_LEAVE);
    for (int i = 0; i < 30; i++) add_info(CL_PLAIN, 0, "Una línea de texto.");
    fake_end();
    MUST("more text than fits on a screen that cannot scroll is caught", audit_fails() > 0);
    /* whole runs with one thing wrong */
    case_init(&c, "selftest"); c.nogold = 1; c.langs = 1;
    scpy(c.sect[T_STATE], SECT_MAX, "caps=boot,hiby\nreason=once\n");
    scpy(c.dec, sizeof c.dec, "boot"); scpy(c.sect[T_KEYS], SECT_MAX, "expect main boot\nkey play\n");
    MUST("a correct run passes", quiet_run(&c) == 0);
    scpy(c.sect[T_KEYS], SECT_MAX, "expect status\nkey play\n"); c.rc = 7; scpy(c.dec, sizeof c.dec, "-");
    fflush(stderr);
    { int e = dup(2), nul = open("/dev/null", O_WRONLY);          /* the program's own message would read as a failure */
      dup2(nul, 2); MUST("a wrong 'expect' is caught (exit 7, no decision)", quiet_run(&c) == 1); fflush(stderr); dup2(e, 2); close(e); close(nul); }
    c.rc = 0; scpy(c.dec, sizeof c.dec, "hiby-kernel"); scpy(c.sect[T_KEYS], SECT_MAX, "key play\n");
    MUST("a wrong decision is caught", quiet_run(&c) == 1);
    scpy(c.dec, sizeof c.dec, "boot"); scpy(c.sect[T_KEYS], SECT_MAX, "key play\nsleep 1000\nkey down\n");
    MUST("keys that come after the menu ended are caught", quiet_run(&c) == 1);
    scpy(c.sect[T_KEYS], SECT_MAX, "key play\n"); c.ends_at = 5;
    MUST("a wrong end time is caught", quiet_run(&c) == 1);
    c.ends_at = -1;
    scpy(c.sect[T_STATE], SECT_MAX, "caps=boot,hiby\nreason=once\nrom=1.2.7-alpha.4-una-versión-con-un-nombre-larguísimo-de-verdad\n");
    MUST("a shortened run-time text is caught unless the case allows it", quiet_run(&c) == 1);
    c.elide_ok = 1;
    MUST("and passes when the case allows it", quiet_run(&c) == 0);
    /* the expected path */
    c.elide_ok = 0; c.nogold = 0; scpy(c.sect[T_STATE], SECT_MAX, "caps=boot,hiby\nreason=once\n");
    scpy(keep, sizeof keep, o_expect);
    snprintf(o_expect, sizeof o_expect, "%s/run/selftest-expect", o_out);
    mkdirs(o_expect);
    { int u = o_update; o_update = 0;
      unlink(fmt("%s/selftest.path", o_expect));
      MUST("a case without its expected path is caught", quiet_run(&c) == 1);
      write_text(fmt("%s/selftest.path", o_expect), "main boot\nleave-hiby -\n= boot\n");
      MUST("a trace that differs from the expected path is caught", quiet_run(&c) == 1);
      write_text(fmt("%s/selftest.path", o_expect), "main boot\nleave-boot -\n= boot\n");
      MUST("a trace equal to the expected path passes", quiet_run(&c) == 0);
      o_update = u; }
    scpy(o_expect, sizeof o_expect, keep);
#undef MUST
    printf("self-test: %d of %d checks behave\n", ok, n);
    memset(shot_names, 0, sizeof shot_names); memset(shot_screens, 0, sizeof shot_screens);
    memset(decisions, 0, sizeof decisions); memset(plan_states, 0, sizeof plan_states);
    n_runs = n_shots = 0;
    return ok != n;
}

static int is_case(const struct dirent *d) { size_t l = strlen(d->d_name); return l > 5 && !strcmp(d->d_name + l - 5, ".case"); }
static int is_path(const struct dirent *d) { size_t l = strlen(d->d_name); return l > 5 && !strcmp(d->d_name + l - 5, ".path"); }

int main(int argc, char **argv)
{
    static struct tcase c;
    struct dirent **list;
    const char *only = 0;
    int n;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--update")) o_update = 1;
        else if (i + 1 < argc && !strcmp(argv[i], "--src")) scpy(o_src, sizeof o_src, argv[++i]);
        else if (i + 1 < argc && !strcmp(argv[i], "--out")) scpy(o_out, sizeof o_out, argv[++i]);
        else if (i + 1 < argc && !strcmp(argv[i], "--only")) only = argv[++i];
        else { fprintf(stderr, "usage: render [--src DIR] [--out DIR] [--update] [--only CASE]\n"); return 2; }
    }
    snprintf(o_expect, sizeof o_expect, "%s/expect", o_src);
    mkdirs(o_expect);
    rec_hook_shot = on_shot;
    if (selftest()) { fprintf(stderr, "render: the checks themselves are broken; nothing else was run\n"); return 1; }

    n = scandir(fmt("%s/cases", o_src), &list, is_case, alphasort);
    if (n <= 0) { fprintf(stderr, "render: no cases in %s/cases\n", o_src); return 1; }
    for (int i = 0; i < n; i++) {
        char name[64];
        int fails = 0, shots = n_shots;
        scpy(name, sizeof name, list[i]->d_name); name[strlen(name) - 5] = 0;
        free(list[i]);
        set_add(&case_names, name);
        if (only && strcmp(only, name)) continue;
        case_init(&c, name);
        cur = &c; cur_lang = 0;
        fails = n_fail;
        case_load(&c, fmt("%s/cases/%s.case", o_src, name), 0);
        for (int lang = 0; lang < 2; lang++) if (c.langs >> lang & 1) run_case(&c, lang);
        fails = n_fail - fails;
        printf("%-4s %-27s %s %s  %d pictures\n", fails ? "FAIL" : "ok", name, c.langs & 1 ? "es" : "  ", c.langs & 2 ? "en" : "  ", n_shots - shots);
    }
    free(list);
    if (!only) {
        run_plans();
        check_trace_limit();
        coverage(0); coverage(1);
        /* an expected path whose case is gone would never be compared again */
        n = scandir(o_expect, &list, is_path, alphasort);
        for (int i = 0; i < n; i++) {
            char name[64];
            scpy(name, sizeof name, list[i]->d_name);
            free(list[i]);
            *strstr(name, ".") = 0;
            cur = 0;
            if (!set_has(&case_names, name)) failf("expect/%s.path has no case", name);
        }
        if (n >= 0) free(list);
    }
    printf("render: %d runs, %d pictures, %d failures%s\n", n_runs, n_shots, n_fail, o_update ? fmt(" (%d expected paths written)", n_updated) : "");
    return n_fail ? 1 : 0;
}
