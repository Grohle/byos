/* backup_core.inc.c - ByOS backups: one file on the card with everything the user set up
 * (owner 15-12: "guardar mis ajustes, repositorios desde los que se baja musica, ajustes,
 * filtros, orden de las cosas etc en una copia de seguridad en Drive o en local").
 *
 * The file: SD:/ByOS/backup/byos-backup-YYYYMMDD-HHMM.tar, a plain ustar archive so any tool
 * (and the Android/desktop apps, core/backup/Backup.kt) can open it:
 *     byos-backup.info          "#BYOS-BACKUP 1" + created/version/model/secrets (read for lists)
 *     settings.byos-settings    the player settings, as the Companion bundle (cfgsync.inc.c)
 *     data/<path>               files of /usr/data, from the BAK_ITEMS list only
 *     MANIFEST                  the info lines + "f <size> <crc32> <name>" for every entry above
 * Restore reads the archive twice: first every entry is checked against the manifest (size,
 * CRC-32, a name BAK_ITEMS allows, limits); only if all of it is right are the files written,
 * each one tmp + fsync + rename. Account secrets (Last.fm/ListenBrainz sessions, Spotify sign-in,
 * API keys) only go in when the user asks for them (BAK.secrets).
 *
 * No UI here (backup.inc.c) and no shell state: the tests build it on the PC (tests/backup_test.c)
 * with BAK_ROOT and BAK_SD_ROOT pointing at folders. The shell gives two hooks:
 *     bak_settings_text(buf, cap)    the settings bundle text (cf_export_text), returns its length
 *     bak_settings_apply(buf, n)     applies a bundle read from a backup (cf_apply_backup) */

#ifndef BAK_ROOT
#define BAK_ROOT "/usr/data"
#endif
#ifndef BAK_SD_ROOT
#define BAK_SD_ROOT "/usr/data/mnt/sd_0"
#endif
#define BAK_DIR BAK_SD_ROOT "/ByOS/backup"
#define BAK_CONF BAK_ROOT "/hibymod/backup.conf"
#define BAK_MAXFILE (2 << 20)          /* a bigger file is left out (it is not a setting) */
#define BAK_MAXTOTAL (16 << 20)
#define BAK_MAXENT 800
#define BAK_MAXSET (256 * 1024)       /* settings bundle (CF_MAX) */
#define BAK_MAXMAN (128 * 1024)
#define BAK_KEEP_AUTO 4               /* automatic backups kept (the user's own are never deleted) */
#define BAK_AUTO_DAYS 7

enum { BAKI_DIR = 1, BAKI_SECRET = 2 };
/* what a backup holds, relative to /usr/data. Paths from the modules that own them:
 * launcher.inc.c (home, dock, widgets, Control Center incl. "cc v2 npwide", gestures, language,
 * keyboard layouts, wallpaper choice), keyboard.inc.c, power.inc.c, settings_app.inc.c (audio.conf,
 * override/), vollimit.inc.c, sound_ed.inc.c (MSEB presets, /usr/data/peq PEQ/AutoEq presets),
 * store.inc.c (app store repositories), history.inc.c, widgets.inc.c (listening stats),
 * buds (headphones: known devices and preferences), appdata/ (free-music sources and settings,
 * radio stations and sources, podcast subscriptions/episodes/sources, books positions, the data
 * of installed apps), fondos/ (own wallpapers), scrobble_core.inc.c. */
static const struct { const char *rel; int fl; } BAK_ITEMS[] = {
    { "hibymod/shell/launcher.conf", 0 },
    { "hibymod/shell/keyboard.conf", 0 },
    { "hibymod/shell/wall_custom.raw", 0 },
    { "hibymod/power.conf", 0 },
    { "hibymod/audio.conf", 0 },
    { "hibymod/vlim.state", 0 },
    { "hibymod/override", BAKI_DIR },
    { "hibymod/mseb_presets.txt", 0 },
    { "hibymod/store_repos.conf", 0 },
    { "hibymod/history.tsv", 0 },
    { "hibymod/listen.dat", 0 },
    { "hibymod/scrobble.q", 0 },
    { "hibymod/backup.conf", 0 },
    { "hibymod/buds", BAKI_DIR },
    { "hibymod/appdata", BAKI_DIR },
    { "hibymod/fondos", BAKI_DIR },
    { "peq", BAKI_DIR },
    { "hibymod/scrobble.conf", BAKI_SECRET },
    { "hibymod/lastfm_api.txt", BAKI_SECRET },
    { "hibymod/spotify", BAKI_DIR | BAKI_SECRET },
};
#define BAK_NITEMS ((int)(sizeof BAK_ITEMS / sizeof *BAK_ITEMS))
/* The lock screen (lock.inc.c): its settings and its picture, never the code (nobody must find a code on the player that
 * they do not know, and its hash stays in the player) nor the count of wrong ones. In the archive they are under appdata/,
 * which every ByOS and every app already accept: with a path of its own they would refuse the whole backup. */
#define BAK_LOCK "hibymod/appdata/byos-lockscreen"
#define BAK_LOCK_CONF "hibymod/shell/lock.conf"
#define BAK_LOCK_WALL "hibymod/shell/lock_wall.raw"

static struct { int automatic, secrets; long last; } BAK = { 0, 0, 0 };
static char bak_err[96];

static int bak_settings_text(char *buf, size_t cap);
static int bak_settings_apply(char *buf, size_t n);

/* ---- names */
static int bak_suffix(const char *s, const char *suf) { size_t a = strlen(s), b = strlen(suf); return a >= b && !strcmp(s + a - b, suf); }
/* a secret inside an allowed folder: API keys and saved passwords of the free-music sources */
static int bak_secret_name(const char *rel)
{
    const char *leaf = strrchr(rel, '/'); leaf = leaf ? leaf + 1 : rel;
    if (!strncmp(rel, "hibymod/appdata/freemusic/", 26) && (!strcmp(leaf, "jamendo_client_id") || !strncmp(leaf, "pw_", 3))) return 1;
    return strstr(leaf, "token") != 0 || strstr(leaf, "secret") != 0 || strstr(leaf, "password") != 0;
}
/* never kept: half-written files, logs, caches inside the folders */
static int bak_junk_name(const char *rel)
{
    const char *leaf = strrchr(rel, '/'); leaf = leaf ? leaf + 1 : rel;
    return leaf[0] == '.' || bak_suffix(leaf, ".tmp") || bak_suffix(leaf, ".log") || bak_suffix(leaf, ".bak") || bak_suffix(leaf, ".pid") ||
           !strcmp(leaf, "log") || strstr(rel, "/cache/") != 0;
}
/* rel: a safe relative path; returns the item flags | 0x100 if BAK_ITEMS allows it, else 0 */
static int bak_allowed(const char *rel)
{
    size_t n = strlen(rel);
    if (!n || n > 200 || rel[0] == '/' || strstr(rel, "//") || rel[n - 1] == '/') return 0;
    for (const char *p = rel; *p; p++) { unsigned char c = (unsigned char)*p; if (c < 32 || c == '\\' || c == 127) return 0; }
    for (const char *p = rel; p; p = strchr(p, '/')) { if (*p == '/') p++; if (!strncmp(p, "..", 2) && (p[2] == '/' || !p[2])) return 0; if (p[0] == '.' && (p[1] == '/' || !p[1])) return 0; }
    if (bak_junk_name(rel)) return 0;
    for (int i = 0; i < BAK_NITEMS; i++) {
        size_t k = strlen(BAK_ITEMS[i].rel);
        if (!strcmp(rel, BAK_ITEMS[i].rel) && !(BAK_ITEMS[i].fl & BAKI_DIR)) return 0x100 | BAK_ITEMS[i].fl;
        if ((BAK_ITEMS[i].fl & BAKI_DIR) && !strncmp(rel, BAK_ITEMS[i].rel, k) && rel[k] == '/') return 0x100 | BAK_ITEMS[i].fl | (bak_secret_name(rel) ? BAKI_SECRET : 0);
    }
    return 0;
}

/* ---- CRC-32 (IEEE, the zip/PNG one: java.util.zip.CRC32 on the apps) */
static uint32_t bak_crc_tab[256];
static uint32_t bak_crc(uint32_t c, const void *d, size_t n)
{
    if (!bak_crc_tab[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t x = i; for (int k = 0; k < 8; k++) x = x & 1 ? 0xEDB88320u ^ (x >> 1) : x >> 1; bak_crc_tab[i] = x; }
    const unsigned char *p = d; c = ~c;
    while (n--) c = bak_crc_tab[(c ^ *p++) & 255] ^ (c >> 8);
    return ~c;
}

/* ---- small file helpers */
static void bak_mkdirs(const char *p) { char b[400]; snprintf(b, sizeof b, "%s", p); for (char *s = b + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(b, 0755); *s = '/'; } mkdir(b, 0755); }
static void bak_fsync_dir(const char *path) { char d[400]; snprintf(d, sizeof d, "%s", path); char *s = strrchr(d, '/'); if (!s) return; *s = 0; int f = open(d, O_RDONLY | O_CLOEXEC); if (f >= 0) { fsync(f); close(f); } }
static int bak_wall(int f, const void *d, size_t n) { const char *p = d; while (n) { ssize_t w = write(f, p, n); if (w <= 0) { if (w < 0 && errno == EINTR) continue; return 0; } p += w; n -= (size_t)w; } return 1; }
static int bak_rall(int f, void *d, size_t n) { char *p = d; while (n) { ssize_t r = read(f, p, n); if (r <= 0) { if (r < 0 && errno == EINTR) continue; return 0; } p += r; n -= (size_t)r; } return 1; }
static int bak_sd_ok(void)
{
    struct stat a, b;
    if (stat(BAK_SD_ROOT, &a) || stat(BAK_SD_ROOT "/..", &b)) return 0;
#ifdef BAK_SD_ANY
    return 1;
#else
    return a.st_dev != b.st_dev;                   /* mounted */
#endif
}

/* ---- settings of the backup page itself: backup.conf */
static void bak_conf_load(void)
{
    FILE *f = fopen(BAK_CONF, "r"); char l[80];
    while (f && fgets(l, sizeof l, f)) { long v; char k[24]; if (sscanf(l, "%23s %ld", k, &v) != 2) continue;
        if (!strcmp(k, "auto")) BAK.automatic = v != 0; else if (!strcmp(k, "secrets")) BAK.secrets = v != 0; else if (!strcmp(k, "last")) BAK.last = v; }
    if (f) fclose(f);
}
static void bak_conf_save(void)
{
    char t[300]; snprintf(t, sizeof t, "%s.tmp", BAK_CONF);
    FILE *f = fopen(t, "w"); if (!f) return;
    fprintf(f, "# ByOS backups (backup.inc.c)\nauto %d\nsecrets %d\nlast %ld\n", BAK.automatic, BAK.secrets, BAK.last);
    fflush(f); fsync(fileno(f)); fclose(f); rename(t, BAK_CONF);
}

/* ---- ustar */
static int bak_tar_head(int f, const char *name, long long size, long mtime)
{
    unsigned char h[512]; memset(h, 0, sizeof h);
    size_t n = strlen(name);
    if (n <= 99) memcpy(h, name, n);
    else {                                          /* prefix (155) / name (100), cut at a '/' */
        const char *cut = 0;
        for (const char *p = name; (p = strchr(p, '/')); p++) if (p - name <= 155 && n - (size_t)(p - name) - 1 <= 99) { cut = p; break; }
        if (!cut) return 0;
        memcpy(h + 345, name, (size_t)(cut - name)); memcpy(h, cut + 1, n - (size_t)(cut - name) - 1);
    }
    snprintf((char *)h + 100, 8, "%07o", 0644); snprintf((char *)h + 108, 8, "%07o", 0); snprintf((char *)h + 116, 8, "%07o", 0);
    snprintf((char *)h + 124, 12, "%011llo", size); snprintf((char *)h + 136, 12, "%011lo", mtime > 0 ? mtime : 0);
    h[156] = '0'; memcpy(h + 257, "ustar", 6); memcpy(h + 263, "00", 2);
    memset(h + 148, ' ', 8);
    unsigned sum = 0; for (int i = 0; i < 512; i++) sum += h[i];
    snprintf((char *)h + 148, 8, "%06o", sum); h[155] = ' ';
    return bak_wall(f, h, 512);
}
static int bak_tar_pad(int f, long long size) { static const char z[512]; int r = (int)(size % 512); return !r || bak_wall(f, z, 512 - r); }
static long long bak_oct(const unsigned char *p, int n) { long long v = 0; int i = 0; while (i < n && p[i] == ' ') i++; for (; i < n && p[i] >= '0' && p[i] <= '7'; i++) v = v * 8 + (p[i] - '0'); return v; }
/* reads one header: 1 = entry (name, size), 0 = end of archive, -1 = damaged */
static int bak_tar_next(int f, char *name, size_t cap, long long *size)
{
    unsigned char h[512];
    if (!bak_rall(f, h, 512)) return -1;
    int zero = 1; for (int i = 0; i < 512 && zero; i++) zero = !h[i];
    if (zero) return 0;
    unsigned sum = 0; for (int i = 0; i < 512; i++) sum += i >= 148 && i < 156 ? ' ' : h[i];
    if (bak_oct(h + 148, 8) != (long long)sum || memcmp(h + 257, "ustar", 5)) return -1;
    if (h[156] != '0' && h[156] != 0) return -1;     /* files only */
    char pre[156], nm[101]; memcpy(pre, h + 345, 155); pre[155] = 0; memcpy(nm, h, 100); nm[100] = 0;
    if (pre[0]) snprintf(name, cap, "%s/%s", pre, nm); else snprintf(name, cap, "%s", nm);
    *size = bak_oct(h + 124, 12);
    return *size >= 0 ? 1 : -1;
}

/* ---- writing a backup */
struct bak_ent { char name[208]; long long size; uint32_t crc; };
static struct bak_ent *bak_ents; static int bak_nent; static long long bak_total;

static int bak_add_mem(int f, const char *name, const void *d, size_t n)
{
    if (bak_nent >= BAK_MAXENT) return 0;
    if (!bak_tar_head(f, name, (long long)n, (long)time(0)) || !bak_wall(f, d, n) || !bak_tar_pad(f, (long long)n)) return 0;
    struct bak_ent *e = &bak_ents[bak_nent++]; snprintf(e->name, sizeof e->name, "%s", name); e->size = (long long)n; e->crc = bak_crc(0, d, n);
    bak_total += (long long)n; return 1;
}
static int bak_add_file_as(int f, const char *rel, const char *as)
{
    char src[400]; snprintf(src, sizeof src, BAK_ROOT "/%s", rel);
    struct stat st; if (lstat(src, &st) || !S_ISREG(st.st_mode) || st.st_size > BAK_MAXFILE) return 1;   /* gone, a link or too big: skipped */
    if (bak_nent >= BAK_MAXENT || bak_total + st.st_size > BAK_MAXTOTAL) return 1;
    int in = open(src, O_RDONLY | O_CLOEXEC); if (in < 0) return 1;
    char name[220]; snprintf(name, sizeof name, "data/%s", as);
    if (!bak_tar_head(f, name, st.st_size, (long)st.st_mtime)) { close(in); return 1; }   /* name too long: skipped */
    static char buf[16384]; long long left = st.st_size; uint32_t c = 0;
    while (left > 0) {
        ssize_t r = read(in, buf, left < (long long)sizeof buf ? (size_t)left : sizeof buf);
        if (r <= 0) { memset(buf, 0, sizeof buf); r = left < (long long)sizeof buf ? (ssize_t)left : (ssize_t)sizeof buf; }   /* shrank meanwhile: zeros keep the archive whole */
        c = bak_crc(c, buf, (size_t)r);
        if (!bak_wall(f, buf, (size_t)r)) { close(in); return 0; }
        left -= r;
    }
    close(in);
    if (!bak_tar_pad(f, st.st_size)) return 0;
    struct bak_ent *e = &bak_ents[bak_nent++]; snprintf(e->name, sizeof e->name, "%s", name); e->size = st.st_size; e->crc = c;
    bak_total += st.st_size; return 1;
}
static int bak_add_file(int f, const char *rel) { return bak_add_file_as(f, rel, rel); }
/* lock.conf in t (n bytes, cap room), rewritten without the code line, or with the one given (then the lock screen is on:
 * a code without it is nothing). Its length; 0 = not a whole one: its last line is "end 1" */
static size_t bak_lock_text(char *t, size_t n, size_t cap, const char *code)
{
    char *o = t; int whole = 0;
    if (strlen(t) != n) return 0;
    for (char *l = t, *nx; *l && !whole; l = nx) {
        nx = l + strcspn(l, "\n"); if (*nx) nx++;
        const char *k = l + strspn(l, " \t"); size_t kn = strcspn(k, " \t\r\n"), len = (size_t)(nx - l);
        if (kn == 3 && !strncmp(k, "end", 3)) { whole = 1; break; }
        if (kn == 4 && !strncmp(k, "code", 4)) continue;
        memmove(o, l, len); o += len;
    }
    size_t at = (size_t)(o - t); if (!whole) return 0;
    int k = snprintf(o, cap - at, "%s%send 1\n", code[0] ? "on 1\n" : "", code);
    return k > 0 && (size_t)k < cap - at ? at + (size_t)k : 0;
}
static size_t bak_lock_read(char *t, size_t cap)          /* the player's own */
{
    int f = open(BAK_ROOT "/" BAK_LOCK_CONF, O_RDONLY | O_CLOEXEC); if (f < 0) return 0;
    ssize_t n = read(f, t, cap - 1); close(f); if (n < 0) n = 0;
    t[n] = 0; return (size_t)n;
}
static int bak_add_lock(int f)
{
    char t[8192]; size_t n = bak_lock_read(t, sizeof t - 64); if (n) n = bak_lock_text(t, n, sizeof t, "");
    return !n || (bak_add_mem(f, "data/" BAK_LOCK "/lock.conf", t, n) && bak_add_file_as(f, BAK_LOCK_WALL, BAK_LOCK "/lock_wall.raw"));
}
static int bak_add_tree(int f, const char *rel, int secrets, int depth)
{
    char p[400]; snprintf(p, sizeof p, BAK_ROOT "/%s", rel);
    DIR *d = opendir(p); if (!d) return 1;
    struct dirent *e; int ok = 1;
    char (*names)[128] = malloc(256 * 128); int nn = 0;
    if (!names) { closedir(d); return 1; }
    while ((e = readdir(d)) && nn < 256) if (e->d_name[0] != '.' && strlen(e->d_name) < 128) snprintf(names[nn++], 128, "%s", e->d_name);
    closedir(d);
    for (int i = 0; i < nn && ok; i++) {
        char r[400]; snprintf(r, sizeof r, "%s/%s", rel, names[i]); if (!strcmp(r, BAK_LOCK)) continue;     /* (left by an older ByOS that restored one: bak_add_lock puts the real ones) */
        char full[420]; snprintf(full, sizeof full, BAK_ROOT "/%s", r);
        struct stat st; if (lstat(full, &st)) continue;
        if (S_ISDIR(st.st_mode)) { if (depth < 4 && strcmp(names[i], "cache")) ok = bak_add_tree(f, r, secrets, depth + 1); continue; }
        int a = bak_allowed(r); if (!a || ((a & BAKI_SECRET) && !secrets)) continue;
        ok = bak_add_file(f, r);
    }
    free(names);
    return ok;
}
#ifndef HM_MODEL_NAME
#define HM_MODEL_NAME "HiBy R3 II"       /* hm_shared.h (the test includes only this file) */
#endif
static void bak_info_lines(char *b, size_t cap, const char *version, int secrets)
{
    time_t t = time(0); struct tm tm; gmtime_r(&t, &tm);
    snprintf(b, cap, "#BYOS-BACKUP 1\ncreated %04d-%02d-%02dT%02d:%02d:%02dZ\nversion %s\nmodel " HM_MODEL_NAME "\nsecrets %d\n",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, version, secrets);
}
/* kind: "" (the user's), "auto", "before-restore"; out: the file name made. 1 = done */
static int bak_create(const char *kind, int secrets, const char *version, char *out, size_t on)
{
    bak_err[0] = 0;
    if (!bak_sd_ok()) { snprintf(bak_err, sizeof bak_err, "no SD card"); return 0; }
    bak_mkdirs(BAK_DIR);
    time_t t = time(0); struct tm tm; localtime_r(&t, &tm);
    char base[96]; snprintf(base, sizeof base, "byos-backup%s%s-%04d%02d%02d-%02d%02d", kind[0] ? "-" : "", kind, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
    char path[400], tmp[420];
    snprintf(path, sizeof path, BAK_DIR "/%s.tar", base);
    for (int k = 2; !access(path, F_OK) && k < 20; k++) snprintf(path, sizeof path, BAK_DIR "/%s-%d.tar", base, k);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    bak_ents = calloc(BAK_MAXENT, sizeof *bak_ents); bak_nent = 0; bak_total = 0;
    char *set = malloc(BAK_MAXSET), *man = malloc(BAK_MAXMAN);
    int f = bak_ents && set && man ? open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644) : -1;
    int ok = f >= 0;
    if (!ok) snprintf(bak_err, sizeof bak_err, bak_ents && set && man ? "the card is read-only" : "not enough memory");
    char info[300]; bak_info_lines(info, sizeof info, version, secrets);
    if (ok) ok = bak_add_mem(f, "byos-backup.info", info, strlen(info));
    if (ok) { int n = bak_settings_text(set, BAK_MAXSET); if (n > 0) ok = bak_add_mem(f, "settings.byos-settings", set, (size_t)n); }
    for (int i = 0; ok && i < BAK_NITEMS; i++) {
        if ((BAK_ITEMS[i].fl & BAKI_SECRET) && !secrets) continue;
        if (BAK_ITEMS[i].fl & BAKI_DIR) ok = bak_add_tree(f, BAK_ITEMS[i].rel, secrets, 0);
        else ok = bak_add_file(f, BAK_ITEMS[i].rel);
    }
    if (ok) ok = bak_add_lock(f);
    if (ok) {
        size_t n = (size_t)snprintf(man, BAK_MAXMAN, "%sfiles %d\nbytes %lld\n", info, bak_nent, bak_total);
        for (int i = 0; i < bak_nent && n < BAK_MAXMAN; i++) n += (size_t)snprintf(man + n, BAK_MAXMAN - n, "f %lld %08x %s\n", bak_ents[i].size, (unsigned)bak_ents[i].crc, bak_ents[i].name);
        ok = n < BAK_MAXMAN;
        int nent = bak_nent;
        if (ok) ok = bak_tar_head(f, "MANIFEST", (long long)n, (long)t) && bak_wall(f, man, n) && bak_tar_pad(f, (long long)n);
        bak_nent = nent;
        static const char z[1024]; if (ok) ok = bak_wall(f, z, sizeof z);
        if (!ok && !bak_err[0]) snprintf(bak_err, sizeof bak_err, "the card is full");
    } else if (!bak_err[0]) snprintf(bak_err, sizeof bak_err, "the card is full");
    if (f >= 0) { if (ok) ok = !fsync(f); if (close(f)) ok = 0; }
    if (ok) ok = !rename(tmp, path); else unlink(tmp);
    if (ok) bak_fsync_dir(path);
    free(bak_ents); bak_ents = 0; free(set); free(man);
    if (ok && out) { const char *s = strrchr(path, '/'); snprintf(out, on, "%s", s ? s + 1 : path); }
    return ok;
}

/* ---- the list on the card (newest first) */
struct bak_file { char name[96]; long long size; long mtime; int automatic, before; };
static int bak_name_ok(const char *n) { return !strncmp(n, "byos-backup", 11) && bak_suffix(n, ".tar") && strlen(n) < 96 && !strchr(n, '/'); }
static int bak_cmp(const void *a, const void *b) { return strcmp(((const struct bak_file *)b)->name + 0, ((const struct bak_file *)a)->name + 0); }
/* date part of a name, for sorting: byos-backup[-auto|-before-restore]-YYYYMMDD-HHMM[-k].tar */
static const char *bak_stamp(const char *n) { const char *p = n; for (; *p; p++) if (isdigit((unsigned char)p[0]) && strlen(p) >= 13 && p[8] == '-') return p; return n; }
static int bak_cmp_date(const void *a, const void *b) { int r = strcmp(bak_stamp(((const struct bak_file *)b)->name), bak_stamp(((const struct bak_file *)a)->name)); return r ? r : bak_cmp(a, b); }
static int bak_list(struct bak_file *o, int max)
{
    DIR *d = opendir(BAK_DIR); if (!d) return 0;
    int n = 0; struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (!bak_name_ok(e->d_name)) continue;
        char p[400]; snprintf(p, sizeof p, BAK_DIR "/%s", e->d_name);
        struct stat st; if (stat(p, &st) || !S_ISREG(st.st_mode)) continue;
        struct bak_file *f = &o[n++]; snprintf(f->name, sizeof f->name, "%s", e->d_name);
        f->size = st.st_size; f->mtime = (long)st.st_mtime;
        f->automatic = !strncmp(e->d_name, "byos-backup-auto-", 17); f->before = !strncmp(e->d_name, "byos-backup-before-", 19);
    }
    closedir(d);
    qsort(o, n, sizeof *o, bak_cmp_date);
    return n;
}
/* automatic and "before restore" copies beyond the newest `keep` of each kind go */
static void bak_prune(int keep)
{
    struct bak_file *l = malloc(64 * sizeof *l); if (!l) return;
    int n = bak_list(l, 64), na = 0, nb = 0;
    for (int i = 0; i < n; i++) {
        int *c = l[i].automatic ? &na : l[i].before ? &nb : 0; if (!c) continue;
        if (++*c > keep) { char p[400]; snprintf(p, sizeof p, BAK_DIR "/%s", l[i].name); unlink(p); }
    }
    free(l);
}

/* ---- reading one: check everything first, then write */
struct bak_info { char created[32], version[48]; int secrets, files; long long bytes; };
static int bak_parse_info(const char *t, struct bak_info *in)
{
    memset(in, 0, sizeof *in);
    if (strncmp(t, "#BYOS-BACKUP ", 13) || atoi(t + 13) != 1) return 0;
    for (const char *l = t; l && *l; l = strchr(l, '\n'), l = l ? l + 1 : 0) {
        if (!strncmp(l, "created ", 8)) sscanf(l + 8, "%31s", in->created);
        else if (!strncmp(l, "version ", 8)) { int k = (int)strcspn(l + 8, "\n"); snprintf(in->version, sizeof in->version, "%.*s", k, l + 8); }
        else if (!strncmp(l, "secrets ", 8)) in->secrets = atoi(l + 8);
        else if (!strncmp(l, "files ", 6)) in->files = atoi(l + 6);
        else if (!strncmp(l, "bytes ", 6)) in->bytes = atoll(l + 6);
    }
    return 1;
}
/* the first entry only (lists): 1 = a ByOS backup */
static int bak_read_info(const char *name, struct bak_info *in)
{
    char p[400]; snprintf(p, sizeof p, BAK_DIR "/%s", name);
    int f = open(p, O_RDONLY | O_CLOEXEC); if (f < 0) return 0;
    char nm[256]; long long sz; char t[512]; int ok = 0;
    if (bak_tar_next(f, nm, sizeof nm, &sz) == 1 && !strcmp(nm, "byos-backup.info") && sz < (long long)sizeof t && bak_rall(f, t, (size_t)sz)) { t[sz] = 0; ok = bak_parse_info(t, in); }
    close(f); return ok;
}
static int bak_bad(const char *why, const char *a) { snprintf(bak_err, sizeof bak_err, why, a ? a : ""); return 0; }
/* pass 1: whole archive checked against its MANIFEST. 1 = good */
static int bak_verify(const char *path, struct bak_info *in)
{
    bak_err[0] = 0;
    int f = open(path, O_RDONLY | O_CLOEXEC); if (f < 0) return bak_bad("cannot open the file", 0);
    struct bak_ent *ents = calloc(BAK_MAXENT, sizeof *ents); char *man = malloc(BAK_MAXMAN + 1); static char buf[16384];
    int n = 0, ok = ents && man, have_man = 0, end = 0; long long total = 0;
    if (!ok) bak_bad("not enough memory", 0);
    while (ok) {
        char nm[256]; long long sz; int r = bak_tar_next(f, nm, sizeof nm, &sz);
        if (r == 0) { end = 1; break; }
        if (r < 0) { ok = bak_bad("damaged archive", 0); break; }
        if (have_man) { ok = bak_bad("data after the manifest", 0); break; }
        if (!strcmp(nm, "MANIFEST")) {
            if (sz > BAK_MAXMAN || !bak_rall(f, man, (size_t)sz)) { ok = bak_bad("bad manifest", 0); break; }
            man[sz] = 0; have_man = 1;
        } else {
            int is_data = !strncmp(nm, "data/", 5);
            if (!is_data && strcmp(nm, "byos-backup.info") && strcmp(nm, "settings.byos-settings")) { ok = bak_bad("unexpected entry %s", nm); break; }
            if (is_data && !bak_allowed(nm + 5)) { ok = bak_bad("not allowed: %s", nm); break; }
            if (sz > (is_data ? BAK_MAXFILE : BAK_MAXSET) || n >= BAK_MAXENT || (total += sz) > BAK_MAXTOTAL) { ok = bak_bad("too large: %s", nm); break; }
            for (int i = 0; i < n; i++) if (!strcmp(ents[i].name, nm)) { ok = bak_bad("twice: %s", nm); break; }
            if (!ok) break;
            if (n == 0 && strcmp(nm, "byos-backup.info")) { ok = bak_bad("not a ByOS backup", 0); break; }
            uint32_t c = 0; long long left = sz;
            while (left > 0 && ok) { size_t k = left < (long long)sizeof buf ? (size_t)left : sizeof buf; if (!bak_rall(f, buf, k)) ok = bak_bad("cut short", 0); else { c = bak_crc(c, buf, k); left -= (long long)k; } }
            snprintf(ents[n].name, sizeof ents[n].name, "%s", nm); ents[n].size = sz; ents[n].crc = c; n++;
        }
        if (ok && sz % 512 && lseek(f, 512 - sz % 512, SEEK_CUR) < 0) ok = bak_bad("cut short", 0);
    }
    close(f);
    if (ok && (!end || !have_man)) ok = bak_bad("no manifest", 0);
    if (ok && !bak_parse_info(man, in)) ok = bak_bad("not a ByOS backup", 0);
    if (ok) {                                       /* every entry listed, with its size and CRC, and nothing else */
        int listed = 0;
        for (char *l = man, *nx; ok && l && *l; l = nx) {
            nx = strchr(l, '\n'); if (nx) *nx++ = 0;
            if (strncmp(l, "f ", 2)) continue;
            long long sz; unsigned c; int off = 0;
            if (sscanf(l + 2, "%lld %x %n", &sz, &c, &off) < 2 || !off) { ok = bak_bad("bad manifest line", 0); break; }
            const char *nm = l + 2 + off; int hit = 0;
            for (int i = 0; i < n; i++) if (!strcmp(ents[i].name, nm)) { hit = 1; if (ents[i].size != sz || ents[i].crc != c) ok = bak_bad("changed: %s", nm); }
            if (!hit) ok = bak_bad("missing: %s", nm);
            listed++;
        }
        if (ok && listed != n) ok = bak_bad("entries not in the manifest", 0);
        if (ok && in->files && in->files != n) ok = bak_bad("file count", 0);
    }
    free(ents); free(man);
    return ok;
}
/* the lock screen of a backup, over the player's: whatever code the archive says is dropped, the player's own stays */
static int bak_lock_restore(char *t, size_t n, size_t cap)
{
    char now[8192], code[200] = "", tmp[400]; size_t k = bak_lock_read(now, sizeof now - 64);
    if (k && strstr(now, "\nend 1")) for (char *l = now; l; l = strchr(l, '\n'), l = l ? l + 1 : 0) if (!strncmp(l, "code ", 5) && strcspn(l, "\n") < sizeof code - 2) snprintf(code, sizeof code, "%.*s\n", (int)strcspn(l, "\n"), l);
    if (!(n = bak_lock_text(t, n, cap, code))) return 1;                /* not a whole one: as if it was not in the backup */
    snprintf(tmp, sizeof tmp, "%s.bktmp", BAK_ROOT "/" BAK_LOCK_CONF); bak_mkdirs(BAK_ROOT "/hibymod/shell");
    int o = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600), ok = o >= 0 && bak_wall(o, t, n) && !fsync(o);
    if (o >= 0 && close(o)) ok = 0;
    if (ok) ok = !rename(tmp, BAK_ROOT "/" BAK_LOCK_CONF);
    if (ok) bak_fsync_dir(BAK_ROOT "/" BAK_LOCK_CONF); else unlink(tmp);
    return ok;
}
/* where an entry of data/ is written; 0 = nowhere */
static const char *bak_dest(const char *rel)
{
    if (strncmp(rel, BAK_LOCK "/", sizeof BAK_LOCK)) return rel;
    return !strcmp(rel + sizeof BAK_LOCK, "lock_wall.raw") ? BAK_LOCK_WALL : 0;
}
/* pass 2 (after bak_verify): writes the files and applies the settings. 1 = all of it */
static int bak_restore(const char *path)
{
    int f = open(path, O_RDONLY | O_CLOEXEC); if (f < 0) return bak_bad("cannot open the file", 0);
    static char buf[16384]; int ok = 1, nfiles = 0; char *set = 0; size_t setn = 0;
    for (;;) {
        char nm[256]; long long sz; int r = bak_tar_next(f, nm, sizeof nm, &sz);
        if (r <= 0) { if (r < 0) ok = bak_bad("damaged archive", 0); break; }
        const char *rel = !strncmp(nm, "data/", 5) && bak_allowed(nm + 5) ? bak_dest(nm + 5) : 0;
        if (!strcmp(nm, "data/" BAK_LOCK "/lock.conf") && sz < 8192) {
            if (!bak_rall(f, buf, (size_t)sz)) { ok = bak_bad("cut short", 0); break; }
            buf[sz] = 0; if (!bak_lock_restore(buf, (size_t)sz, sizeof buf) && ok) ok = bak_bad("could not write %s", "lock.conf");
        } else if (rel) {
            char dst[400], tmp[420]; snprintf(dst, sizeof dst, BAK_ROOT "/%s", rel); snprintf(tmp, sizeof tmp, "%s.bktmp", dst);
            char dir[400]; snprintf(dir, sizeof dir, "%s", dst); char *s = strrchr(dir, '/'); if (s) { *s = 0; bak_mkdirs(dir); }
            int mode = !strncmp(nm + 5, "hibymod/spotify/", 16) || !strcmp(nm + 5, "hibymod/scrobble.conf") ? 0600 : 0644;
            int o = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
            long long left = sz; int fok = o >= 0;
            while (left > 0) { size_t k = left < (long long)sizeof buf ? (size_t)left : sizeof buf; if (!bak_rall(f, buf, k)) { fok = 0; ok = bak_bad("cut short", 0); break; } if (fok && !bak_wall(o, buf, k)) fok = 0; left -= (long long)k; }
            if (o >= 0) { if (fok) fok = !fsync(o); if (close(o)) fok = 0; }
            if (fok) fok = !rename(tmp, dst); else unlink(tmp);
            if (fok) { bak_fsync_dir(dst); nfiles++; } else if (ok) ok = bak_bad("could not write %s", nm + 5);
            if (left > 0) break;
        } else if (!strcmp(nm, "settings.byos-settings") && sz <= BAK_MAXSET) {
            set = malloc((size_t)sz + 1);
            if (!set || !bak_rall(f, set, (size_t)sz)) { ok = bak_bad("cut short", 0); break; }
            set[sz] = 0; setn = (size_t)sz;
        } else if (lseek(f, sz, SEEK_CUR) < 0) { ok = bak_bad("cut short", 0); break; }
        if (sz % 512 && lseek(f, 512 - sz % 512, SEEK_CUR) < 0) { ok = bak_bad("cut short", 0); break; }
    }
    close(f);
    if (set) { if (!bak_settings_apply(set, setn) && ok) ok = bak_bad("some player settings were not applied", 0); memset(set, 0, setn); free(set); }
    (void)nfiles;
    return ok;
}
