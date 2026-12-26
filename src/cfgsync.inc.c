/* cfgsync.inc.c - the Companion inbox: settings and audio content from ByOS Desktop / the Android
 * app (docs/COMPANION_SYNC.md). Owner request 15-12: "sincronizar ajustes... bajarte filtros de
 * audio, ecualizadores..." and the Spotify sign-in hand-off.
 *
 * Transport: the card, through the paired ByOS Sync channel the apps already use (hibysync only
 * writes the SD, nothing in /usr/data). The app PUTs
 *     ByOS/Companion/inbox/<id>.byos-settings   a settings bundle (format: SettingsBundle.kt)
 *     ByOS/Companion/inbox/<id>.export          "sections all": asks for a backup
 * and the shell answers in ByOS/Companion/outbox/:
 *     <id>.result           "applied|partial|declined|invalid <why>" + one line per section
 *     <id>.byos-settings    the backup (never with the Spotify sign-in)
 * A bundle is read whole into memory and deleted from the card at once (a Spotify sign-in must
 * not stay on a FAT card), checked line by line with the same rules as the apps (any doubt: the
 * whole bundle is refused), shown to the user in an iOS alert (sy_alert, over any screen) and only
 * applied on "Aplicar". Every write is tmp + fsync + rename.
 *
 * Polled from the main loop when idle (cfg_tick): one opendir of the inbox every 3 s. Inside a
 * ByOS app the request waits until the user is back on Home or a HiBy screen (the app shows
 * "pending").
 *
 * Spotify sign-in for the HiBy (owner 15-12, for the on-device Spotify client): the hand-off
 * lands in CF_SPOTIFY (0600). cfg_spotify_link_qr() is the device side of "sign in from your
 * phone": it shows a QR with byos-companion://spotify-link?dev=<id>&code=<6 digits>; the Android
 * app signs in and sends the bundle; the code shown is compared before it is kept. */

#define CF_IN "/usr/data/mnt/sd_0/ByOS/Companion/inbox"
#define CF_OUT "/usr/data/mnt/sd_0/ByOS/Companion/outbox"
#define CF_MAX (256 * 1024)
#define CF_LINES 4096
#define CF_SPOTIFY_DIR "/usr/data/hibymod/spotify"
#define CF_SPOTIFY CF_SPOTIFY_DIR "/token.conf"

enum { CS_HOME, CS_WIDGETS, CS_CC, CS_GEST, CS_KB, CS_UI, CS_POWER, CS_SOUND, CS_PEQ, CS_MSEB, CS_SPOTIFY, CS_N };
static const char *const CS_ID[CS_N] = { "home", "widgets", "control_center", "gestures", "keyboard", "interface", "power", "sound",
                                         "peq_presets", "mseb_presets", "spotify" };
static const char *const CS_NAME[CS_N] = { "Inicio", "Widgets", "Centro de control", "Gestos", "Idioma y teclado", "Interfaz",
                                           "Batería y energía", "Sonido", "Filtros PEQ", "Preajustes de MSEB", "Spotify" };
/* launcher.conf keys of each launcher section ("" ends a list) */
static const char *const CS_KEYS[CS_N][10] = {
    { "layout", "order", "icon", "cols", "wall", "dock", "page", "removed", "look", "" }, { "widgets", "" }, { "cc", "" }, { "gesture", "" },
    { "lang", "kb", "kbs", "" }, { "corners", "volui", "sync", "" }, { "" }, { "" }, { "" }, { "" }, { "" } };
/* player settings ('S' API names) a bundle may set; never lineout or volume */
static const struct { const char *k; int lo, hi; } CF_SND[] = { { "gain", 0, 1 }, { "balance", -10, 10 }, { "gapless", 0, 1 }, { "fade", 0, 1 },
    { "filter", 0, 1 }, { "mseb", 0, 1 }, { "playmode", 0, 3 }, { "eq", 0, 1 }, { "eqpreset", 0, 9 }, { "replaygain", 0, 2 },
    { "msebrange", 40, 200 }, { "peqon", 0, 1 }, { "dac_filter", 0, 7 } };

static void bak_remote_create(const char *id, const char *path), bak_remote_restore(const char *id, const char *path);   /* backup.inc.c */
static int cf_link_code = -1; static double cf_link_until;   /* "sign in from your phone" code (cf_spotify_link_url) */
static int cf_sec(const char *id) { for (int i = 0; i < CS_N; i++) if (!strcmp(id, CS_ID[i])) return i; return -1; }
static int cf_launcher_sec(const char *key)   /* the launcher section that owns a launcher.conf key, or -1 */
{
    for (int s = 0; s < CS_N; s++) for (int k = 0; CS_KEYS[s][k][0]; k++) if (!strcmp(CS_KEYS[s][k], key)) return s;
    return -1;
}
static int cf_snd(const char *k) { for (unsigned i = 0; i < sizeof CF_SND / sizeof *CF_SND; i++) if (!strcmp(k, CF_SND[i].k)) return (int)i; return -1; }
/* "a,b,c" with exactly n integers in [lo, hi] */
static int cf_ints(const char *s, int *v, int n, int lo, int hi)
{
    int k = 0;
    while (*s && k < n) {
        char *e; long x = strtol(s, &e, 10); if (e == s || x < lo || x > hi) return 0;
        v[k++] = (int)x; s = e; while (*s == ' ') s++;
        if (*s == ',') s++; else break;
    }
    while (*s == ' ') s++;
    return k == n && !*s;
}
/* preset name the sound editors take as a file name (sound_ed.inc.c se_safe_name) */
static int cf_safe(const char *s, int n)
{
    if (n <= 0 || n > 32 || s[0] == '.' || s[0] == ' ' || s[n - 1] == ' ') return 0;
    for (int i = 0; i < n; i++) { unsigned char c = (unsigned char)s[i]; if (c < 32 || c > 126 || strchr("/\\:*?\"<>|", c)) return 0; }
    return !(n == 4 && !strncasecmp(s, "none", 4));
}
static int cf_mseb_line(const char *l)        /* "name\trange\tv0,...,v9" */
{
    const char *t1 = strchr(l, '\t'); if (!t1 || !cf_safe(l, (int)(t1 - l))) return 0;
    char *e; long r = strtol(t1 + 1, &e, 10); if (*e != '\t' || (r != 40 && r != 80 && r != 200)) return 0;
    int v[10]; return cf_ints(e + 1, v, 10, 0, (int)r);
}
static int cf_apo(const char *b, const char *end)   /* at least one "Filter N: ON|OFF TYPE Fc X Hz" line */
{
    int f = 0;
    for (const char *p = b; p < end; ) {
        const char *nl = p; while (nl < end && *nl != '\n' && *nl) nl++;   /* a parsed bundle ends its lines with NUL */
        char l[160]; int n = (int)(nl - p); if (n > (int)sizeof l - 1) n = sizeof l - 1; memcpy(l, p, n); l[n] = 0;
        char on[8], ty[8]; float fc;
        if (sscanf(l, "Filter %*d: %7s %7s Fc %f Hz", on, ty, &fc) == 3 && fc >= 10 && fc <= 24000) f++;
        p = nl + 1;
    }
    return f > 0;
}

/* ---- a parsed bundle: line pointers into one buffer */
struct cf_file { const char *name; const char *b, *e; };
static struct {
    char *buf; char *ln[CF_LINES]; int nl;
    char from[64], kind[16], title[40];
    int has[CS_N];
    int sec_of[CF_LINES];                 /* section of each content line (-1: not content) */
    struct cf_file f[32]; int nf;
    char why[96];
} CB;

static int cf_bad(const char *fmt, const char *a) { snprintf(CB.why, sizeof CB.why, fmt, a ? a : ""); return 0; }

/* splits and checks the bundle in CB.buf (NUL-terminated); 1 = valid */
static int cf_parse(void)
{
    memset(CB.has, 0, sizeof CB.has); CB.nl = 0; CB.nf = 0; CB.from[0] = CB.kind[0] = CB.title[0] = CB.why[0] = 0;
    for (char *p = CB.buf; *p; p++) { unsigned char c = (unsigned char)*p; if (c < 32 && c != '\n' && c != '\t' && c != '\r') return cf_bad("control character", 0); }
    for (char *p = CB.buf, *nx; p && *p && CB.nl < CF_LINES; p = nx) {
        nx = strchr(p, '\n'); if (nx) *nx++ = 0;
        size_t n = strlen(p); if (n && p[n - 1] == '\r') p[n - 1] = 0;
        CB.ln[CB.nl++] = p;
    }
    if (CB.nl >= CF_LINES) return cf_bad("too many lines", 0);
    const char *h = CB.nl ? CB.ln[0] : "";
    if (!strncmp(h, "\xEF\xBB\xBF", 3)) h += 3;
    if (strncmp(h, "#BYOS-SETTINGS ", 15) || atoi(h + 15) != 1) return cf_bad("not a version 1 ByOS settings file", 0);
    int cur = -1, infile = 0;
    for (int i = 1; i < CB.nl; i++) {
        char *l = CB.ln[i]; CB.sec_of[i] = -1;
        if (infile) {
            if (!strcmp(l, "@endfile")) { CB.f[CB.nf - 1].e = l; infile = 0; *l = 0; }
            continue;
        }
        if (!*l) continue;
        if (!strncmp(l, "@meta ", 6)) {
            char *k = l + 6, *v = strchr(k, ' '); if (!v) continue; *v++ = 0;
            if (!strcmp(k, "from")) snprintf(CB.from, sizeof CB.from, "%s", v);
            else if (!strcmp(k, "kind")) snprintf(CB.kind, sizeof CB.kind, "%s", v);
            else if (!strcmp(k, "title")) snprintf(CB.title, sizeof CB.title, "%s", v);
            continue;
        }
        if (!strncmp(l, "@section ", 9)) { cur = cf_sec(l + 9); if (cur < 0 || cur == CS_PEQ) return cf_bad("unknown section %s", l + 9); continue; }
        if (!strncmp(l, "@file ", 6)) {
            const char *nm = l + 6, *sl = strchr(nm, '/'); if (!sl || CB.nf >= 32) return cf_bad("bad file %s", nm);
            const char *leaf = sl + 1; int ln = (int)strlen(leaf);
            int peq = sl - nm == 3 && !strncmp(nm, "peq", 3), mseb = sl - nm == 4 && !strncmp(nm, "mseb", 4);
            if (!(peq && ln > 4 && !strcmp(leaf + ln - 4, ".peq") && cf_safe(leaf, ln - 4)) && !(mseb && ln > 4 && !strcmp(leaf + ln - 4, ".txt") && cf_safe(leaf, ln - 4)))
                return cf_bad("unsafe file name %s", nm);
            CB.f[CB.nf].name = nm; CB.f[CB.nf].b = i + 1 < CB.nl ? CB.ln[i + 1] : l; CB.f[CB.nf].e = 0; CB.nf++;
            CB.has[peq ? CS_PEQ : CS_MSEB] = 1; infile = 1; cur = -1;
            continue;
        }
        if (l[0] == '@') return cf_bad("unknown line %.40s", l);
        if (cur < 0) return cf_bad("line outside a section", 0);
        if (strlen(l) > 500) return cf_bad("line too long in %s", CS_ID[cur]);
        char key[24]; int kn = 0; while (l[kn] && l[kn] != ' ' && l[kn] != '\t' && kn < 23) { key[kn] = l[kn]; kn++; } key[kn] = 0;
        const char *val = l + kn; while (*val == ' ') val++;
        if (cur <= CS_UI) { if (cf_launcher_sec(key) != cur) return cf_bad("\"%s\" is not a launcher key of that section", key); }
        else if (cur == CS_POWER) { if ((strcmp(key, "mode") || atoi(val) < 0 || atoi(val) > 2) && (strcmp(key, "nocharge") || (strcmp(val, "0") && strcmp(val, "1")))) return cf_bad("bad power line %s", key); }
        else if (cur == CS_SOUND) {
            int v[10], s = cf_snd(key);
            if (s >= 0) { char *e; long x = strtol(val, &e, 10); if (e == val || *e || x < CF_SND[s].lo || x > CF_SND[s].hi || (!strcmp(key, "msebrange") && x != 40 && x != 80 && x != 200)) return cf_bad("sound %s out of range", key); }
            else if (!strcmp(key, "eqbands")) { if (!cf_ints(val, v, 10, -120, 120)) return cf_bad("eqbands needs 10 values", 0); }
            else if (!strcmp(key, "msebv")) { if (!cf_ints(val, v, 10, 0, 200)) return cf_bad("msebv needs 10 values", 0); }
            else return cf_bad("unknown sound setting %s", key);
        } else if (cur == CS_MSEB) { if (!cf_mseb_line(l)) return cf_bad("bad MSEB preset", 0); }
        else if (cur == CS_SPOTIFY) {
            if (!strcmp(key, "client_id")) { int ok = strlen(val) == 32; for (const char *q = val; ok && *q; q++) ok = isxdigit((unsigned char)*q); if (!ok) return cf_bad("bad client id", 0); }
            else if (!strcmp(key, "refresh_token")) { int n = (int)strlen(val), ok = n > 0 && n <= 600; for (const char *q = val; ok && *q; q++) ok = isalnum((unsigned char)*q) || strchr("-._~", *q); if (!ok) return cf_bad("bad token", 0); }
            else if (!strcmp(key, "link")) { if (cf_link_code < 0 || now_ms() > cf_link_until || atoi(val) != cf_link_code) return cf_bad("the code does not match the one on this HiBy", 0); }
            else if (strcmp(key, "account") && strcmp(key, "scope")) return cf_bad("unknown spotify line %s", key);
        }
        CB.has[cur] = 1; CB.sec_of[i] = cur;
    }
    if (infile) return cf_bad("a file has no @endfile", 0);
    for (int k = 0; k < CB.nf; k++) {               /* the files' content */
        const char *b = CB.f[k].b, *e = CB.f[k].e;
        if (e - b > 16 * 1024) return cf_bad("%s is too large", CB.f[k].name);
        if (!strncmp(CB.f[k].name, "peq/", 4)) { if (!cf_apo(b, e)) return cf_bad("%s is not a parametric EQ", CB.f[k].name); }
        else for (const char *p = b; p < e; p += strlen(p) + 1) { if (*p && !cf_mseb_line(p)) return cf_bad("bad MSEB preset", 0); }
    }
    if (CB.has[CS_SPOTIFY]) {                       /* the sign-in needs both pieces */
        int ci = 0, rt = 0;
        for (int i = 1; i < CB.nl; i++) if (CB.sec_of[i] == CS_SPOTIFY) { ci |= !strncmp(CB.ln[i], "client_id ", 10); rt |= !strncmp(CB.ln[i], "refresh_token ", 14); }
        if (!ci || !rt) return cf_bad("incomplete Spotify sign-in", 0);
    }
    int any = 0; for (int s = 0; s < CS_N; s++) any |= CB.has[s];
    return any ? 1 : cf_bad("empty", 0);
}

/* ---- writing */
static int cf_write(const char *path, const void *d, size_t n, int mode)
{
    char tmp[300]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int f = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode); if (f < 0) return 0;
    int ok = write(f, d, n) == (ssize_t)n && !fsync(f); if (close(f)) ok = 0;
    if (ok) ok = !rename(tmp, path); else unlink(tmp);
    if (ok) { char dir[300]; snprintf(dir, sizeof dir, "%s", path); char *sl = strrchr(dir, '/'); if (sl) { *sl = 0; int dfd = open(dir, O_RDONLY | O_CLOEXEC); if (dfd >= 0) { fsync(dfd); close(dfd); } } }
    return ok;
}
static void cf_mkdirs(const char *p) { char b[300]; snprintf(b, sizeof b, "%s", p); for (char *s = b + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(b, 0755); *s = '/'; } mkdir(b, 0755); }
static void cf_result(const char *id, const char *text)
{
    cf_mkdirs(CF_OUT);
    char p[200]; snprintf(p, sizeof p, CF_OUT "/%s.result", id);
    cf_write(p, text, strlen(text), 0644);
}

/* launcher sections: launcher.conf without the keys of the sections that came, plus their lines */
static int cf_apply_launcher(void)
{
    int want = 0; for (int s = 0; s <= CS_UI; s++) want |= CB.has[s];
    if (!want) return 1;
    static char nb[64 * 1024]; size_t n = 0;
    FILE *f = fopen(LCONF, "r"); char l[600];
    while (f && fgets(l, sizeof l, f)) {
        char key[24] = ""; sscanf(l, "%23s", key);
        int s = cf_launcher_sec(key);
        if (s >= 0 && CB.has[s]) continue;
        size_t k = strlen(l); if (n + k + 1 >= sizeof nb) break; memcpy(nb + n, l, k); n += k;
        if (k && l[k - 1] != '\n') nb[n++] = '\n';
    }
    if (f) fclose(f);
    for (int i = 1; i < CB.nl; i++) {
        int s = CB.sec_of[i]; if (s < 0 || s > CS_UI) continue;
        size_t k = strlen(CB.ln[i]); if (n + k + 2 >= sizeof nb) return 0;
        memcpy(nb + n, CB.ln[i], k); n += k; nb[n++] = '\n';
    }
    if (!access(LCONF, F_OK)) { unlink(LCONF ".bak"); if (link(LCONF, LCONF ".bak")) {} }
    if (!cf_write(LCONF, nb, n, 0644)) return 0;
    lconf_load(); relabel_apps(); lconf_save();          /* load it the way the shell starts, then normalize it */
    home_prev_ok = 0; wg_cache_ok = 0;
    return 1;
}
static int cf_apply_power(void)
{
    if (!CB.has[CS_POWER]) return 1;
    for (int i = 1; i < CB.nl; i++) {
        if (CB.sec_of[i] != CS_POWER) continue;
        int v = atoi(strchr(CB.ln[i], ' ') + 1);
        if (!strncmp(CB.ln[i], "mode", 4)) { pw_mode = pw_mode_ok(v); pw_apply(); } else pw_set_nocharge(v != 0);
    }
    return 1;
}
/* sound: the vectors first (the Custom EQ curve before the style picks it), then the scalars */
static int cf_apply_sound(char *bad, size_t bn)
{
    if (!CB.has[CS_SOUND]) return 1;
    int ok = 1;
    for (int pass = 0; pass < 2; pass++) for (int i = 1; i < CB.nl; i++) {
        if (CB.sec_of[i] != CS_SOUND) continue;
        char key[24] = ""; sscanf(CB.ln[i], "%23s", key); const char *val = CB.ln[i] + strlen(key); while (*val == ' ') val++;
        int vec = !strcmp(key, "eqbands") || !strcmp(key, "msebv");
        if (vec != !pass) continue;
        int rc;
        if (vec) { struct hs_res r; rc = hs_wait_ex(hs_write_v("setv", key, 0, 0, val), &r, 0, 0, 4000); }
        else if (!strcmp(key, "dac_filter")) {
            int n, x = atoi(val); const int *vv = filt_vals(&n); rc = -ENOENT;
            for (int k = 0; k < n; k++) if (vv[k] == x) { au_filt_i = k; apply_filter(); rc = 0; }
        } else rc = hs_set(key, atoi(val));
        if (rc < 0) { ok = 0; size_t k = strlen(bad); snprintf(bad + k, bn - k, "%s%s", k ? "," : "", key); lg("companion: sonido %s no aplicado (%d)", key, rc); }
        st->shell_beat++;
    }
    ps_refresh();
    return ok;
}
static int cf_apply_files(void)
{
    int ok = 1;
    for (int k = 0; k < CB.nf; k++) {
        const char *nm = CB.f[k].name, *b = CB.f[k].b, *e = CB.f[k].e;
        static char body[16 * 1024 + 64]; size_t n = 0;
        for (const char *p = b; p < e && n < sizeof body - 2; p += strlen(p) + 1) { size_t l = strlen(p); if (n + l + 1 >= sizeof body) break; memcpy(body + n, p, l); n += l; body[n++] = '\n'; }
        if (!strncmp(nm, "peq/", 4)) {
            mkdir(SE_PEQDIR, 0755);
            char path[200]; snprintf(path, sizeof path, SE_PEQDIR "/%s", nm + 4);
            ok &= cf_write(path, body, n, 0644);
        } else {                                       /* MSEB presets: merged by name (24 at most) */
            body[n] = 0;
            for (char *p = body, *nx; p && *p; p = nx) {
                nx = strchr(p, '\n'); if (nx) *nx++ = 0;
                char *t = strchr(p, '\t'); if (!t) continue; *t = 0;
                char name[40]; snprintf(name, sizeof name, "%s", p); *t = '\t';
                int r = atoi(t + 1); char *v = strchr(t + 1, '\t'); int vv[10];
                if (!v || !cf_ints(v + 1, vv, 10, 0, r)) continue;
                int sr = sem_range, sv[10]; memcpy(sv, sem_v, sizeof sv);
                sem_range = r; memcpy(sem_v, vv, sizeof sv);
                ok &= sem_preset_io(name, 0, 0);
                sem_range = sr; memcpy(sem_v, sv, sizeof sv);
            }
        }
    }
    for (int i = 1; i < CB.nl; i++) if (CB.sec_of[i] == CS_MSEB) {   /* MSEB presets given as section lines */
        char line[300]; snprintf(line, sizeof line, "%s", CB.ln[i]);
        char *t = strchr(line, '\t'); if (!t) continue; *t = 0;
        int r = atoi(t + 1); char *v = strchr(t + 1, '\t'); int vv[10]; if (!v || !cf_ints(v + 1, vv, 10, 0, r)) continue;
        int sr = sem_range, sv[10]; memcpy(sv, sem_v, sizeof sv);
        sem_range = r; memcpy(sem_v, vv, sizeof sv); ok &= sem_preset_io(line, 0, 0);
        sem_range = sr; memcpy(sem_v, sv, sizeof sv);
    }
    return ok;
}
static int cf_apply_spotify(void)
{
    if (!CB.has[CS_SPOTIFY]) return 1;
    char b[1400]; int n = snprintf(b, sizeof b, "# ByOS: Spotify sign-in handed over by %s (docs/COMPANION_SYNC.md)\n", CB.from[0] ? CB.from : "the companion app");
    for (int i = 1; i < CB.nl && n < (int)sizeof b - 700; i++) if (CB.sec_of[i] == CS_SPOTIFY) n += snprintf(b + n, sizeof b - n, "%s\n", CB.ln[i]);
    n += snprintf(b + n, sizeof b - n, "time %ld\n", (long)time(0));
    mkdir(CF_SPOTIFY_DIR, 0700); chmod(CF_SPOTIFY_DIR, 0700);
    int ok = cf_write(CF_SPOTIFY, b, n, 0600);
    memset(b, 0, sizeof b);
    return ok;
}

/* the settings part of a ByOS backup (backup.inc.c, after the user said Restore): only the player
 * settings and the battery mode. The launcher, the presets and the PEQ files come back as the
 * backup's own files; a backup never carries the Spotify hand-off. buf: NUL-terminated, n bytes. */
static int cf_apply_backup(char *buf, size_t n)
{
    (void)n;
    CB.buf = buf;
    int ok = cf_parse();
    if (ok) {
        for (int i = 1; i < CB.nl; i++) { int s = CB.sec_of[i]; if (s >= 0 && s != CS_POWER && s != CS_SOUND) CB.sec_of[i] = -1; }
        for (int s = 0; s < CS_N; s++) if (s != CS_POWER && s != CS_SOUND) CB.has[s] = 0;
        CB.nf = 0;
        char bad[120] = "";
        ok = cf_apply_power();
        ok &= cf_apply_sound(bad, sizeof bad);
        if (!ok) lg("copia: ajustes de sonido no aplicados: %s", bad);
    } else lg("copia: ajustes no validos: %s", CB.why);
    CB.buf = 0;
    return ok;
}

/* the alert's texts: what arrived, in the user's language */
static void cf_summary(char *t, size_t tn, char *m, size_t mn, const char **yes)
{
    const char *from = CB.from[0] ? CB.from : tr("otro dispositivo");
    *yes = tr("Aplicar");
    if (!strcmp(CB.kind, "peq") && CB.nf == 1) {
        char nm[40]; snprintf(nm, sizeof nm, "%s", CB.f[0].name + 4); nm[strlen(nm) - 4] = 0;
        snprintf(t, tn, tr("¿Añadir el filtro PEQ «%s»?"), nm);
        snprintf(m, mn, "%s", tr("Lo encontrarás en Ajustes › Sonido › EQ paramétrico › Preajustes.")); *yes = tr("Añadir"); return;
    }
    if (!strcmp(CB.kind, "eq")) {
        snprintf(t, tn, tr("¿Usar la curva «%s» en el ecualizador?"), CB.title[0] ? CB.title : "EQ");
        snprintf(m, mn, "%s", tr("Sustituye tu curva personalizada y enciende el ecualizador.")); return;
    }
    if (CB.has[CS_SPOTIFY]) {
        char acc[64] = "";
        for (int i = 1; i < CB.nl; i++) if (CB.sec_of[i] == CS_SPOTIFY && !strncmp(CB.ln[i], "account ", 8)) snprintf(acc, sizeof acc, "%s", CB.ln[i] + 8);
        snprintf(t, tn, "%s", tr("¿Usar tu cuenta de Spotify en este HiBy?"));
        snprintf(m, mn, tr("%s quiere darle a este HiBy acceso de solo lectura a la cuenta %s (listas y canciones guardadas)."), from, acc[0] ? acc : "Spotify");
        *yes = tr("Permitir"); return;
    }
    snprintf(t, tn, tr("¿Aplicar ajustes de %s?"), from);
    size_t k = 0; m[0] = 0;
    for (int s = 0; s < CS_N; s++) if (CB.has[s]) k += snprintf(m + k, mn > k ? mn - k : 0, "%s%s", k ? ", " : "", tr(CS_NAME[s]));
    if (k < mn) snprintf(m + k, mn - k, ". %s", tr("El resto de tus ajustes no cambia."));
}

static void cf_handle_bundle(const char *path, const char *id)
{
    struct stat sb;
    if (stat(path, &sb) || sb.st_size <= 0 || sb.st_size > CF_MAX) { unlink(path); cf_result(id, "invalid too large\n"); return; }
    char *raw = malloc(sb.st_size + 1); CB.buf = malloc(sb.st_size + 1);
    if (!raw || !CB.buf) { free(raw); free(CB.buf); CB.buf = 0; return; }   /* low memory: left in the inbox for later */
    int f = open(path, O_RDONLY | O_CLOEXEC); ssize_t n = f >= 0 ? read(f, raw, sb.st_size) : -1; if (f >= 0) close(f);
    unlink(path); { int d = open(CF_IN, O_RDONLY | O_CLOEXEC); if (d >= 0) { fsync(d); close(d); } }   /* off the card at once */
    if (n != sb.st_size) { free(raw); free(CB.buf); CB.buf = 0; return; }
    raw[n] = 0; memcpy(CB.buf, raw, n + 1);          /* CB.buf is split in place; raw stays whole */
    char res[400];
    if (!cf_parse()) {
        lg("companion: %s rechazado: %s", id, CB.why);
        snprintf(res, sizeof res, "invalid %s\n", CB.why); cf_result(id, res);
        toast(tr("Ajustes recibidos no válidos"));
    } else {
        char t[200], m[400]; const char *yes;
        cf_summary(t, sizeof t, m, sizeof m, &yes);
        lg("companion: %s de %s (%s)", id, CB.from, CB.kind);
        int r = sy_alert(t, 0, m, tr("Ahora no"), yes, 0, 0);
        if (r == -2) {                                 /* the screen could not be taken: asked again later */
            if (CB.has[CS_SPOTIFY]) cf_result(id, "declined busy\n");   /* a sign-in never goes back to the card */
            else { char back[200]; snprintf(back, sizeof back, CF_IN "/%s.byos-settings", id); cf_write(back, raw, n, 0644); }
        } else if (r != 1) {
            cf_result(id, "declined\n");
        } else {
            char bad[120] = "";
            int ok = cf_apply_launcher(); if (!ok) snprintf(bad, sizeof bad, "home");
            ok &= cf_apply_power();
            ok &= cf_apply_sound(bad, sizeof bad);
            if (!cf_apply_files()) { ok = 0; size_t k = strlen(bad); snprintf(bad + k, sizeof bad - k, "%sfiles", k ? "," : ""); }
            if (!cf_apply_spotify()) { ok = 0; size_t k = strlen(bad); snprintf(bad + k, sizeof bad - k, "%sspotify", k ? "," : ""); }
            size_t k = (size_t)snprintf(res, sizeof res, ok ? "applied\n" : "partial %s\n", bad);
            for (int s = 0; s < CS_N && k < sizeof res; s++) if (CB.has[s]) k += snprintf(res + k, sizeof res - k, "%s\n", CS_ID[s]);
            cf_result(id, res);
            toast(tr(ok ? "Ajustes aplicados" : "Algunos ajustes no se pudieron aplicar"));
            if (launcher_on) launcher_present();
        }
    }
    /* a sign-in must not linger in memory either */
    memset(CB.buf, 0, n); free(CB.buf); CB.buf = 0; memset(raw, 0, n); free(raw);
}

/* ---- the backup (<id>.export): the same format, never the Spotify sign-in */
static int cf_ini32(int off, int *v) { int f = open("/usr/data/user.ini", O_RDONLY | O_CLOEXEC); if (f < 0) return 0; int32_t x; int ok = pread(f, &x, 4, off) == 4; close(f); if (ok) *v = x; return ok; }
/* the bundle text of this HiBy's settings into b (also the settings part of a backup, backup.inc.c);
 * its length, or -1 if it did not fit */
static int cf_export_text(char *b, size_t cap)
{
    size_t n = 0; char l[600];
    time_t now = time(0); struct tm tm; gmtime_r(&now, &tm);
#define CFP(...) do { if (n < cap) n += (size_t)snprintf(b + n, cap - n, __VA_ARGS__); } while (0)
    CFP("#BYOS-SETTINGS 1\n@meta from " HM_MODEL_NAME "\n@meta created %04d-%02d-%02dT%02d:%02d:%02dZ\n", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    for (int s = 0; s <= CS_UI; s++) {             /* launcher.conf, grouped by section */
        FILE *f = fopen(LCONF, "r"); int head = 0;
        while (f && fgets(l, sizeof l, f)) {
            char key[24] = ""; if (sscanf(l, "%23s", key) != 1 || cf_launcher_sec(key) != s) continue;
            size_t k = strlen(l); while (k && (l[k - 1] == '\n' || l[k - 1] == '\r')) l[--k] = 0;
            if (!head++) CFP("@section %s\n", CS_ID[s]);
            CFP("%s\n", l);
        }
        if (f) fclose(f);
    }
    CFP("@section power\nmode %d\nnocharge %d\n", pw_mode, pw_nocharge);
    CFP("@section sound\n");
    for (unsigned i = 0; i < sizeof CF_SND / sizeof *CF_SND; i++) {
        int v;
        if (!strcmp(CF_SND[i].k, "dac_filter")) { if (au_filt_cur >= 0) CFP("dac_filter %d\n", au_filt_cur); continue; }
        if (hs_ini_get(CF_SND[i].k, &v)) {         /* keys user.ini's table lacks: the shell's own offsets (sysset.inc.c ps_def) */
            int ok = 0; for (int p = 0; p < PS_N; p++) if (!strcmp(ps_def[p].key, CF_SND[i].k)) ok = cf_ini32(ps_def[p].off, &v);
            if (!ok) continue;
        }
        if (v >= CF_SND[i].lo && v <= CF_SND[i].hi) CFP("%s %d\n", CF_SND[i].k, v);
    }
    seq_load();
    CFP("eqbands "); for (int i = 0; i < 10; i++) { int t = (int)floorf(seq_tab[0][i] * 10 + .5f); if (t < -120) t = -120; if (t > 120) t = 120; CFP("%s%d", i ? "," : "", t); } CFP("\n");
    sem_load(); CFP("msebv "); for (int i = 0; i < 10; i++) CFP("%s%d", i ? "," : "", sem_v[i]); CFP("\n");
    { FILE *f = fopen(SE_MSEBPRE, "r"); int head = 0;
      while (f && fgets(l, sizeof l, f)) { size_t k = strlen(l); while (k && (l[k - 1] == '\n' || l[k - 1] == '\r')) l[--k] = 0; if (!cf_mseb_line(l)) continue; if (!head++) CFP("@section mseb_presets\n"); CFP("%s\n", l); }
      if (f) fclose(f); }
    sep_list();                                     /* PEQ presets, as APO text (HiBy's binary ones converted) */
    char names[24][40]; int np = se_npre; for (int i = 0; i < np; i++) snprintf(names[i], sizeof names[i], "%s", se_presets[i]);
    for (int i = 0; i < np && n + 2048 < cap; i++) {
        char p[160]; snprintf(p, sizeof p, SE_PEQDIR "/%s.peq", names[i]);
        if (!cf_safe(names[i], (int)strlen(names[i])) || !sep_read(p)) continue;
        CFP("@file peq/%s.peq\nPreamp: %.1f dB\n", names[i], sep.pre);
        for (int k = 0, fn = 1; k < 10; k++) {
            const struct sep_band *o = &sep.b[k]; if (!o->on && o->g == 0) continue;
            CFP("Filter %d: %s %s Fc %.0f Hz Gain %.1f dB Q %.2f\n", fn++, o->on ? "ON" : "OFF", o->mode == 0 ? "LSC" : o->mode == 2 ? "HSC" : "PK", o->f, o->g, o->q);
        }
        CFP("@endfile\n");
    }
#undef CFP
    return n < cap ? (int)n : -1;
}
static void cf_export(const char *id)
{
    static char b[CF_MAX]; int n = cf_export_text(b, sizeof b);
    cf_mkdirs(CF_OUT);
    char path[200]; snprintf(path, sizeof path, CF_OUT "/%s.byos-settings", id);
    if (n > 0 && cf_write(path, b, (size_t)n, 0644)) { lg("companion: copia de ajustes %s (%u bytes)", id, (unsigned)n); toast(tr("Copia de ajustes enviada")); }
    else cf_result(id, "invalid the backup could not be written\n");
}

/* main loop, idle: one look at the inbox every 3 s */
static int cf_busy;
static void cfg_tick(void)
{
    static double next;
    double t = now_ms();
    if (cf_busy || t < next || !sy_ui_ok() || SY.modal) return;
    next = t + 3000;
    DIR *d = opendir(CF_IN); if (!d) return;
    char name[200] = ""; struct dirent *e;
    while ((e = readdir(d))) {
        size_t k = strlen(e->d_name);
        if (e->d_name[0] == '.' || k >= sizeof name || k > 120) continue;
        if ((k > 7 && !strcmp(e->d_name + k - 7, ".export")) || (k > 14 && !strcmp(e->d_name + k - 14, ".byos-settings")) ||
            (k > 14 && !strcmp(e->d_name + k - 14, ".backup-create")) || (k > 15 && !strcmp(e->d_name + k - 15, ".backup-restore"))) { snprintf(name, sizeof name, "%s", e->d_name); break; }
    }
    closedir(d);
    if (!name[0]) return;
    char id[64]; snprintf(id, sizeof id, "%.*s", (int)(strcspn(name, ".") < sizeof id - 1 ? strcspn(name, ".") : sizeof id - 1), name);
    for (char *q = id; *q; q++) if (!isalnum((unsigned char)*q) && *q != '-' && *q != '_') *q = '_';
    char path[300]; snprintf(path, sizeof path, CF_IN "/%s", name);
    cf_busy = 1; SY.modal = 1;
    if (strstr(name, ".export")) { unlink(path); cf_export(id); }
    else if (strstr(name, ".backup-create")) bak_remote_create(id, path);      /* backup.inc.c */
    else if (strstr(name, ".backup-restore")) bak_remote_restore(id, path);
    else cf_handle_bundle(path, id);
    SY.modal = 0; cf_busy = 0;
}

/* ---- "sign in from your phone" for the on-device Spotify client (ready for the Spohiby app):
 * a QR the Android app scans; it signs in with Spotify (PKCE on the phone) and sends the
 * `spotify` bundle with `link CODE`; only a bundle carrying the code shown here is kept.
 * cf_spotify_link_url gives the QR's text (a new code every 10 minutes); the caller (the Spotify app)
 * draws it with qr.inc.c and shows the 6 digits under it. dev = the BTP device id, so the phone
 * sends the bundle to this HiBy (it must be paired with it). */
static void cf_spotify_link_url(char *out, size_t n)
{
    if (cf_link_code < 0 || now_ms() > cf_link_until) { unsigned r = 0; int f = open("/dev/urandom", O_RDONLY | O_CLOEXEC); if (f >= 0) { if (read(f, &r, sizeof r) != sizeof r) r = (unsigned)now_ms(); close(f); } cf_link_code = (int)(r % 1000000); cf_link_until = now_ms() + 10 * 60000; }
    snprintf(out, n, "byos-companion://spotify-link?dev=%s&code=%06d", sy_devid[0] ? sy_devid : "unknown", cf_link_code);
}
