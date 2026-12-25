/* autoeq.inc.c - Ajustes > Sonido > PEQ > "Buscar en AutoEq…" (sonix gap, 15-12): el perfil de
 * ecualizacion de unos auriculares concretos, buscado por su nombre en AutoEq
 * (github.com/jaakkopasanen/AutoEq, licencia MIT: Jaakko Pasanen; medidas de oratory1990, crinacle,
 * Rtings y otros). Sonix lo tiene ("AutoEq database by headphone name"); aqui va al PEQ propio.
 *
 *   - El catalogo es results/INDEX.md (~850 KB, ~8800 perfiles: "- [Nombre](./fuente/tipo/Nombre)
 *     by fuente"). Se baja con `hibynet get` una vez (a la SD si la hay; /usr/data va justo) y se
 *     reutiliza 30 dias; se busca leyendo linea a linea (sin cargarlo en memoria).
 *   - La busqueda no distingue mayusculas ni espacios: "hd600" encuentra "Sennheiser HD 600".
 *     Primero los nombres exactos, luego oratory1990 y crinacle (las medidas de referencia).
 *   - Al elegir uno: `hibynet get .../Nombre%20ParametricEQ.txt`, sep_read() (el lector de texto de
 *     AutoEQ que ya tenia sound_ed.inc.c, con los rangos del reproductor), se guarda como preajuste
 *     /usr/data/peq/<nombre>.peq, se aplica (sep_send) y se enciende el PEQ.
 * Todo lo de red va en un hilo; la pagina sigue respondiendo (se_run la repinta cada 390 ms).
 * AEQ_RENDER_ONLY: solo el dibujo (tests/sonix_render.c). */

#define AEQ_MAX 64                            /* the bundled list (60) fits whole */
struct aeq_res { char name[80], sub[80], path[220]; int score; };
static struct aeq_res aeq_r[AEQ_MAX]; static int aeq_n, aeq_total, aeq_nb;   /* aeq_nb: los primeros, incluidos en ByOS */
enum { AQ_IDLE, AQ_INDEX, AQ_SEARCH, AQ_DONE, AQ_NET, AQ_NONET, AQ_GET, AQ_GOT, AQ_GETERR };
static volatile int aeq_state, aeq_sel = -1;
static char aeq_q[64];
static double aeq_t0;
enum { AEQ_ID_FIELD = 1, AEQ_ID_RES = 100 };

/* indicador de actividad de iOS: 8 radios, el brillante gira */
static void aeq_spinner(uint16_t *d, float cx, float cy, float r)
{
    int ph = (int)(now_ms() / 90) % 8;
    for (int i = 0; i < 8; i++) {
        float a = (float)(i * M_PI / 4), c = cosf(a), s = sinf(a);
        int k = (i - ph + 8) % 8, al = 255 - k * 26;
        se_line(d, cx + c * r * .45f, cy + s * r * .45f, cx + c * r, cy + s * r, r * .14f, rgb(200, 200, 205), al < 50 ? 50 : al);
    }
}
static int aeq_content_h(void) { return 12 + ROWH + 14 + 28 + (aeq_n ? aeq_n * 58 : 120) + 100; }
static void aeq_draw(uint16_t *d)
{
    int y = SE_TOP + 10 - (int)se_scroll;
    /* campo de busqueda (tocarlo: escribir otro nombre) */
    se_card(d, y, ROWH);
    if (y + ROWH > SE_TOP) {
        float cx = 36, cy = y + ROWH / 2.f;                   /* lupa */
        fill_circle(d, cx, cy - 1, 6.5f, SE_GREY, 255); fill_circle(d, cx, cy - 1, 4.8f, SE_CARD, 255);
        se_line(d, cx + 4.5f, cy + 3.5f, cx + 8.5f, cy + 7.5f, 1.2f, SE_GREY, 255);
        if (aeq_q[0]) se_text(d, 52, y + 28, aeq_q, 15, 0xFFFF, W - 52 - 32);
        else se_text(d, 52, y + 28, tr("Modelo de auriculares"), 15, SE_GREY, W - 52 - 32);
    }
    se_hit(16, y, W - 16, y + ROWH, AEQ_ID_FIELD, SEK_TAP);
    y += ROWH + 14;
    int st = aeq_state;
    if ((st == AQ_INDEX || st == AQ_SEARCH) && !aeq_nb) {
        aeq_spinner(d, W / 2.f, y + 50, 13);
        se_text_c(d, W / 2, y + 96, tr(st == AQ_INDEX ? "Descargando el catálogo de AutoEq…" : "Buscando…"), 14, SE_GREY);
        return;
    }
    if (st == AQ_NET || st == AQ_NONET) {
        y += 30; y += draw_wrapped(d, 32, y, W - 64, tr(st == AQ_NET ? "No se pudo conectar. Comprueba la Wi-Fi." : "Falta el componente de red (hibynet)"), 15, SE_GREY, 20, 1);
        return;
    }
    if (st == AQ_IDLE) { y += 8; se_footer(d, y, tr("AEQ_HELP")); return; }
    if (!aeq_n) {
        y += 30; draw_wrapped(d, 32, y, W - 64, tr("AEQ_NONE"), 15, SE_GREY, 20, 1);
        return;
    }
    char hd[64];
    if (aeq_total > aeq_n) snprintf(hd, sizeof hd, tr("%d DE %d RESULTADOS"), aeq_n, aeq_total); else snprintf(hd, sizeof hd, tr("%d RESULTADOS"), aeq_n);
    y = se_header(d, y, hd);
    se_card(d, y, aeq_n * 58);
    for (int i = 0; i < aeq_n; i++) {
        int ry = y + i * 58;
        if (ry > H) break;
        if (i) se_hsep(d, 32, ry);
        if (ry + 58 < SE_TOP) continue;
        int busy = (st == AQ_GET && aeq_sel == i);
        se_text(d, 32, ry + 25, aeq_r[i].name, 15, 0xFFFF, W - 32 - 32 - (busy ? 30 : 0));
        se_text(d, 32, ry + 44, aeq_r[i].sub, 12, SE_GREY, W - 64);
        if (busy) aeq_spinner(d, W - 44.f, ry + 29.f, 9);
        else for (int k = 0; k < 6; k++) { se_px(d, W - 38 + k, ry + 23 + k, rgb(99, 99, 102), 255); se_px(d, W - 38 + k, ry + 35 - k, rgb(99, 99, 102), 255); }
        se_hit(16, ry, W - 16, ry + 58, AEQ_ID_RES + i, SEK_TAP);
    }
    y += aeq_n * 58;
    if (st == AQ_INDEX || st == AQ_SEARCH) { aeq_spinner(d, W / 2.f, y + 24, 9); se_text_c(d, W / 2, y + 56, tr("Buscando…"), 13, SE_GREY); y += 64; }   /* the bundled ones are shown while AutoEq answers */
    se_footer(d, y, tr("AEQ_HELP"));
}

/* ---- busqueda: palabras de la consulta contenidas en el nombre, sin mayusculas ni espacios */
static void aeq_squash(const char *s, char *o, int cap)
{
    int k = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && k < cap - 1; p++) {
        unsigned char c = *p;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80) o[k++] = (char)c;
    }
    o[k] = 0;
}
/* puntos de un nombre para la consulta (-1: no vale). q: palabras aplastadas separadas por \0, nq */
static int aeq_score(const char *name, const char *src, const char *qw, int nq, const char *qall)
{
    char sq[96]; aeq_squash(name, sq, sizeof sq);
    const char *w = qw;
    for (int i = 0; i < nq; i++, w += strlen(w) + 1) if (!strstr(sq, w)) return -1;
    int sc = 0;
    if (!strcmp(sq, qall)) sc += 200;
    else { const char *e = strstr(sq, qall); if (e) sc += 80; if (e && strlen(e) == strlen(qall)) sc += 40; }   /* "...hd600" */
    if (!strcmp(src, "oratory1990")) sc += 30; else if (!strcmp(src, "crinacle")) sc += 20; else if (!strcmp(src, "Rtings")) sc += 10;
    sc -= (int)strlen(sq) / 4;                                  /* los nombres cortos (el modelo, no variantes) antes */
    return sc;
}
static void aeq_pct_decode(const char *s, char *o, int cap)
{
    int k = 0;
    while (*s && k < cap - 1) {
        if (s[0] == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) { char h[3] = { s[1], s[2], 0 }; o[k++] = (char)strtol(h, 0, 16); s += 3; }
        else o[k++] = *s++;
    }
    o[k] = 0;
}
/* una linea del indice: "- [Nombre](./fuente/tipo/Nombre) by fuente[ on banco]" */
static int aeq_parse(char *l, char **name, char **path, char **src)
{
    if (strncmp(l, "- [", 3)) return 0;
    char *e = strstr(l, "](./"); if (!e) return 0;
    *e = 0; *name = l + 3;
    char *p = e + 4, *b = 0, *x = p;
    while ((x = strstr(x, ") by "))) { b = x; x++; }             /* el ultimo: la ruta puede llevar parentesis */
    if (!b) return 0;
    *b = 0; *path = p; *src = b + 5;
    char *on = strstr(*src, " on "); if (on) *on = 0;
    char *nl = strpbrk(*src, "\r\n"); if (nl) *nl = 0;
    return 1;
}
static int aeq_search_file(const char *idx)
{
    FILE *f = fopen(idx, "r"); if (!f) return -1;
    char qw[96], qall[96]; int nq = 0, k = 0;
    for (const char *p = aeq_q; ; ) {                            /* palabras de la consulta */
        while (*p == ' ') p++;
        if (!*p) break;
        char word[64]; int n = 0; while (*p && *p != ' ' && n < 63) word[n++] = *p++; word[n] = 0;
        char sq[64]; aeq_squash(word, sq, sizeof sq);
        if (sq[0] && k + (int)strlen(sq) + 1 < (int)sizeof qw) { strcpy(qw + k, sq); k += (int)strlen(sq) + 1; nq++; }
    }
    aeq_squash(aeq_q, qall, sizeof qall);
    int n = 0, total = 0; static struct aeq_res tmp[AEQ_MAX];
    char l[600];
    while (nq && fgets(l, sizeof l, f)) {
        char *name, *path, *src;
        if (!aeq_parse(l, &name, &path, &src)) continue;
        int sc = aeq_score(name, src, qw, nq, qall); if (sc < 0) continue;
        total++;
        int pos = n; while (pos > 0 && tmp[pos - 1].score < sc) pos--;   /* insercion ordenada (los AEQ_MAX mejores) */
        if (pos >= AEQ_MAX) continue;
        if (n < AEQ_MAX) n++;
        memmove(tmp + pos + 1, tmp + pos, (size_t)(n - 1 - pos) * sizeof *tmp);
        struct aeq_res *r = &tmp[pos];
        snprintf(r->name, sizeof r->name, "%s", name); snprintf(r->path, sizeof r->path, "%s", path); r->score = sc;
        /* "oratory1990 · over-ear" (la carpeta del tipo, decodificada) */
        char kind[80] = ""; const char *s1 = strchr(path, '/');
        if (s1) { const char *s2 = strchr(s1 + 1, '/'); char enc[80]; int m = (int)((s2 ? s2 : s1 + strlen(s1)) - s1 - 1); if (m > 79) m = 79; memcpy(enc, s1 + 1, m); enc[m] = 0; aeq_pct_decode(enc, kind, sizeof kind); }
        snprintf(r->sub, sizeof r->sub, kind[0] ? "%s · %s" : "%s", src, kind);
    }
    fclose(f);
    /* after the bundled profiles (aeq_nb of them, kept first): the same model and source is not repeated */
    int nb = aeq_nb, m = nb;
    for (int i = 0; i < n && m < AEQ_MAX; i++) {
        int dup = 0; for (int j = 0; j < nb; j++) dup |= !strcmp(aeq_r[j].name, tmp[i].name) && !strncmp(aeq_r[j].sub, tmp[i].sub, strcspn(tmp[i].sub, " "));
        if (!dup) aeq_r[m++] = tmp[i]; else total--;
    }
    aeq_n = m; aeq_total = total + nb;
    return n;
}
/* Profiles that ship inside ByOS (tools/autoeq_bundle.py, shell/autoeq/INDEX: "name<TAB>source<TAB>file"):
 * found at once and without Wi-Fi, listed first; an empty query lists them all (owner 15-12: their
 * Truthear Hexa and Bose QuietComfort, and the most popular IEMs and headphones). path = "@file". */
#ifndef AEQ_BUNDLE
#define AEQ_BUNDLE "/usr/data/hibymod/shell/autoeq"
#endif
static int aeq_search_bundle(void)
{
    aeq_nb = 0; aeq_n = 0; aeq_total = 0;
    FILE *f = fopen(AEQ_BUNDLE "/INDEX", "r"); if (!f) return 0;
    char qw[96], qall[96]; int nq = 0, k = 0;
    for (const char *p = aeq_q; ; ) {
        while (*p == ' ') p++;
        if (!*p) break;
        char word[64]; int n = 0; while (*p && *p != ' ' && n < 63) word[n++] = *p++; word[n] = 0;
        char sq[64]; aeq_squash(word, sq, sizeof sq);
        if (sq[0] && k + (int)strlen(sq) + 1 < (int)sizeof qw) { strcpy(qw + k, sq); k += (int)strlen(sq) + 1; nq++; }
    }
    aeq_squash(aeq_q, qall, sizeof qall);
    int n = 0; static struct aeq_res tmp[AEQ_MAX]; char l[300];
    while (fgets(l, sizeof l, f) && n < AEQ_MAX) {
        char *t1 = strchr(l, '\t'); if (!t1) continue; *t1 = 0;
        char *t2 = strchr(t1 + 1, '\t'); if (!t2) continue; *t2 = 0;
        char *fn = t2 + 1; fn[strcspn(fn, "\r\n")] = 0;
        int sc = nq ? aeq_score(l, t1 + 1, qw, nq, qall) : 0; if (sc < 0) continue;
        int pos = n; while (pos > 0 && tmp[pos - 1].score < sc) pos--;
        memmove(tmp + pos + 1, tmp + pos, (size_t)(n - pos) * sizeof *tmp); n++;
        struct aeq_res *r = &tmp[pos]; r->score = sc;
        snprintf(r->name, sizeof r->name, "%s", l); snprintf(r->path, sizeof r->path, "@%s", fn);
        snprintf(r->sub, sizeof r->sub, "%s · %s", t1 + 1, tr("Incluido en ByOS"));
    }
    fclose(f);
    memcpy(aeq_r, tmp, (size_t)n * sizeof *tmp); aeq_nb = aeq_n = aeq_total = n;
    return n;
}

/* short model names (a Bluetooth name) in AutoEq's words: "Bose QC45" -> "Bose QuietComfort 45",
 * "Bose NC Headphones 700" -> "Bose Noise Cancelling Headphones 700"; a trailing " 2" (2nd
 * generation) is dropped, AutoEq rarely has it */
static void aeq_expand(char *q, int cap)
{
    char o[96] = ""; int k = 0;
    for (const char *p = q; *p && k < (int)sizeof o - 20; ) {
        int word = p == q || p[-1] == ' ';
        if (word && !strncmp(p, "QC", 2) && (p[2] == ' ' || isdigit((unsigned char)p[2]) || !p[2])) {
            k += snprintf(o + k, sizeof o - k, "QuietComfort%s", isdigit((unsigned char)p[2]) ? " " : ""); p += 2; continue;
        }
        if (word && !strncmp(p, "NC ", 3)) { k += snprintf(o + k, sizeof o - k, "Noise Cancelling "); p += 3; continue; }
        o[k++] = *p++; o[k] = 0;
    }
    int n = (int)strlen(o); if (n > 2 && !strcmp(o + n - 2, " 2")) o[n - 2] = 0;
    snprintf(q, cap, "%s", o);
}
#ifndef AEQ_RENDER_ONLY
#define AEQ_URL "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/"
#define AEQ_TMP "/tmp/hibymod_autoeq.txt"
static const char *aeq_index_path(void)
{
    /* en la SD si esta (850 KB); si no, en /usr/data/hibymod/cache */
    return !access("/usr/data/mnt/sd_0/ByOS", F_OK) ? "/usr/data/mnt/sd_0/ByOS/cache/autoeq_index.md" : "/usr/data/hibymod/cache/autoeq_index.md";
}
/* hibynet get URL OUT (con 60 s de plazo por llamada: el indice tarda en una Wi-Fi lenta). 0 ok */
static int aeq_get(const char *url, const char *out)
{
    char part[300]; snprintf(part, sizeof part, "%s.part", out);
    char *argv[] = { "/bin/sh", "-c", "HIBYNET_TIMEOUT=60 exec \"$0\" get \"$1\" \"$2\" >/dev/null 2>&1", NETBIN, (char *)url, part, 0 };
    pid_t pid; if (posix_spawn(&pid, argv[0], 0, 0, argv, environ)) return -1;
    int stt = 0; while (waitpid(pid, &stt, 0) < 0 && errno == EINTR) {}
    struct stat s;
    if (!WIFEXITED(stt) || WEXITSTATUS(stt) || stat(part, &s) || s.st_size < 64) { unlink(part); return -1; }
    return rename(part, out);
}
static void *aeq_thread(void *a)
{
    int job = (int)(intptr_t)a;
    if (job == 1) {
        if (!aeq_q[0]) {
            /* no query and the widgets page had no name to lend (page off, or not shown since the
             * headphones connected): ask BlueZ once, here, off the interface thread */
            struct wdata *w = calloc(1, sizeof *w);
            if (w) {
                wg_bt_scan(w);
                if (w->nbt > 0 && w->bt[0].name[0]) { char q[sizeof aeq_q]; snprintf(q, sizeof q, "%s", w->bt[0].name); aeq_expand(q, sizeof q); snprintf(aeq_q, sizeof aeq_q, "%s", q); }
                free(w);
            }
        }
        int nb = aeq_search_bundle();
        if (nb) aeq_state = AQ_SEARCH;                              /* already shown while the catalogue loads */
        if (!aeq_q[0]) { lg("autoeq: %d perfiles incluidos", nb); aeq_state = AQ_DONE; return 0; }   /* empty: just the bundled list */
        const char *idx = aeq_index_path();
        struct stat s; int have = !stat(idx, &s) && s.st_size > 100000, fresh = have && time(0) - s.st_mtime < 30 * 86400;
        if (!fresh) {
            if (access(NETBIN, X_OK)) { if (!have) { aeq_state = nb ? AQ_DONE : AQ_NONET; return 0; } }
            else {
                aeq_state = AQ_INDEX;
                char dir[200]; snprintf(dir, sizeof dir, "%s", idx); char *sl = strrchr(dir, '/'); if (sl) { *sl = 0; mkdir(dir, 0755); }
                if (aeq_get(AEQ_URL "INDEX.md", idx) && !have) { aeq_state = nb ? AQ_DONE : AQ_NET; return 0; }
            }
        }
        aeq_state = AQ_SEARCH;
        int n = aeq_search_file(idx);
        lg("autoeq: \"%s\" -> %d incluidos + %d (de %d)", aeq_q, nb, n, aeq_total);
        aeq_state = n < 0 && !nb ? AQ_NET : AQ_DONE;
    } else {
        int i = aeq_sel; if (i < 0 || i >= aeq_n) { aeq_state = AQ_DONE; return 0; }
        /* .../fuente/tipo/Nombre/Nombre%20ParametricEQ.txt (el ultimo componente ya va codificado) */
        const char *p = aeq_r[i].path, *last = strrchr(p, '/'); last = last ? last + 1 : p;
        if (p[0] == '@') {                                          /* incluido en ByOS: sin red */
            char src[300]; snprintf(src, sizeof src, AEQ_BUNDLE "/%s", p + 1);
            FILE *in = fopen(src, "rb"), *out = in ? fopen(AEQ_TMP, "wb") : 0; char b[1024]; size_t k; int ok = in && out;
            while (ok && (k = fread(b, 1, sizeof b, in)) > 0) ok = fwrite(b, 1, k, out) == k;
            if (in) fclose(in); if (out && fclose(out)) ok = 0;
            aeq_state = ok ? AQ_GOT : AQ_GETERR;
            lg("autoeq: perfil incluido %s -> %s", aeq_r[i].name, ok ? "ok" : "error");
            return 0;
        }
        char url[700]; snprintf(url, sizeof url, AEQ_URL "%s/%s%%20ParametricEQ.txt", p, last);
        aeq_state = aeq_get(url, AEQ_TMP) ? AQ_GETERR : AQ_GOT;
        lg("autoeq: perfil %s -> %s", aeq_r[i].name, aeq_state == AQ_GOT ? "ok" : "error");
    }
    return 0;
}
static void aeq_start(int job)
{
    aeq_state = job == 1 ? AQ_SEARCH : AQ_GET; aeq_t0 = now_ms();
    pthread_t th;
    if (pthread_create(&th, 0, aeq_thread, (void *)(intptr_t)job)) { aeq_state = AQ_NET; return; }
    pthread_detach(th);
}
/* nombre de preajuste valido (se_safe_name: ASCII sin / ni \, <= 32) a partir del del perfil */
static void aeq_preset_name(const char *in, char *o, int cap)
{
    int k = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && k < cap - 1 && k < 32; p++) {
        unsigned char c = *p;
        if (c >= 0x80) { if ((c & 0xC0) == 0x80) continue; c = '_'; }   /* un caracter no ASCII = un "_" */
        if (c < 32 || c == '/' || c == '\\') c = '_';
        o[k++] = (char)c;
    }
    while (k && o[k - 1] == ' ') k--;
    o[k] = 0;
    if (!se_safe_name(o)) snprintf(o, cap, "AutoEq");
}
static int aeq_busy(void) { int s = aeq_state; return s == AQ_INDEX || s == AQ_SEARCH || s == AQ_GET; }
static int aeq_ask(void)
{
    char b[64]; snprintf(b, sizeof b, "%s", aeq_q);
    if (!line_edit(tr("AutoEq"), tr("Modelo de auriculares"), b, sizeof b)) return 0;
    char *s = b; while (*s == ' ') s++;
    if (!*s) return 0;
    snprintf(aeq_q, sizeof aeq_q, "%s", s);
    aeq_n = 0; aeq_start(1);
    return 1;
}
static void aeq_tick(void)
{
    if (aeq_state != AQ_GOT && aeq_state != AQ_GETERR) return;
    int i = aeq_sel;
    if (aeq_state == AQ_GETERR || i < 0) { aeq_state = AQ_DONE; aeq_sel = -1; toast(tr("No se pudo descargar el perfil")); return; }
    aeq_state = AQ_DONE; aeq_sel = -1;
    if (!sep_read(AEQ_TMP)) { unlink(AEQ_TMP); toast(tr("El perfil no se pudo leer")); return; }
    unlink(AEQ_TMP);
    char nm[40]; aeq_preset_name(aeq_r[i].name, nm, sizeof nm);
    char p[160]; snprintf(p, sizeof p, SE_PEQDIR "/%s.peq", nm);
    sep_write(p, nm);
    sep_send();                                                 /* none.peq + aplicar */
    if (!ps_v[PS_PEQON]) ps_set_now(PS_PEQON, 1);
    static char msg[120]; snprintf(msg, sizeof msg, tr("Aplicado: %s"), aeq_r[i].name);
    toast(msg); se_done = 1;
}
static void aeq_tap(const struct se_hit *h, int x, int y)
{
    (void)x; (void)y;
    if (aeq_busy()) return;
    if (h->id == AEQ_ID_FIELD) { aeq_ask(); return; }
    if (h->id >= AEQ_ID_RES && h->id < AEQ_ID_RES + aeq_n) { aeq_sel = h->id - AEQ_ID_RES; aeq_start(2); }
}
static void aeq_drag(const struct se_hit *h, int sx, int sy, int ph) { (void)h; (void)sx; (void)sy; (void)ph; }
static void aeq_draw_fn(uint16_t *d) { aeq_tick(); aeq_draw(d); }
/* nombre de los auriculares Bluetooth conectados para empezar la busqueda: el que ya tiene la
 * pagina de widgets (sin coste); si no lo tiene, aeq_thread se lo pide a BlueZ */
static void aeq_guess(void)
{
    if (aeq_q[0]) return;
    if (WDs.nbt > 0 && WDs.bt[0].name[0]) { snprintf(aeq_q, sizeof aeq_q, "%s", WDs.bt[0].name); aeq_expand(aeq_q, sizeof aeq_q); }
}
static void aeq_open(void)
{
    aeq_guess();
    if (aeq_state != AQ_DONE || !aeq_n) { aeq_state = AQ_IDLE; aeq_n = 0; }
    if (aeq_state == AQ_IDLE) aeq_start(1);                     /* sin consulta: la lista de incluidos */
    static const struct se_ui u = { "AutoEq", "PEQ", aeq_draw_fn, aeq_content_h, aeq_drag, aeq_tap, 0, 0 };
    int nh = se_nh; se_run(&u); se_nh = nh;
}
#endif
