/* history.inc.c - historial de reproduccion y "Mas escuchadas" (sonix gap, 15-12). Sonix tiene
 * "history grouped by date" y "Most played"; la base de HiBy no guarda ninguno de los dos.
 *
 * Una reproduccion cuenta como en Last.fm: la pista sono al menos la mitad de su duracion o 4 min
 * (lo que llegue antes; minimo 10 s). Se anota "segundos_epoch \t ruta" al final de HIST_FILE
 * (una escritura de ~100 bytes por cancion; nada mas toca la flash). Pasadas HIST_MAX lineas se
 * reescribe con las ultimas HIST_KEEP. "Mas escuchadas" se cuenta sobre ese historial (las
 * ultimas ~2000 reproducciones), al abrir la pagina.
 * hist_tick lo llama el hilo de nowplay.inc.c (cada segundo, fuera de la interfaz). */
#ifndef HIST_FILE
#define HIST_FILE "/usr/data/hibymod/history.tsv"
#endif
#define HIST_MAX 2000
#define HIST_KEEP 1500

/* cuanto tiene que sonar una pista de dur ms para contar (ms) */
static int hist_need_ms(int dur)
{
    int need = dur > 0 ? dur / 2 : 30000;
    if (need > 240000) need = 240000;
    if (need < 10000) need = 10000;
    return need;
}
static int hist_lines = -1;
static void hist_trim(void)
{
    FILE *f = fopen(HIST_FILE, "r"); if (!f) return;
    char l[512]; int n = 0;
    while (fgets(l, sizeof l, f)) n++;
    hist_lines = n;
    if (n <= HIST_MAX) { fclose(f); return; }
    rewind(f);
    FILE *o = fopen(HIST_FILE ".tmp", "w"); if (!o) { fclose(f); return; }
    int skip = n - HIST_KEEP, k = 0;
    while (fgets(l, sizeof l, f)) if (k++ >= skip) fputs(l, o);
    fclose(f);
    if (fclose(o) == 0 && rename(HIST_FILE ".tmp", HIST_FILE) == 0) hist_lines = HIST_KEEP; else unlink(HIST_FILE ".tmp");
}
static void hist_add(const char *path)
{
    if (hist_lines < 0) hist_trim();
    FILE *f = fopen(HIST_FILE, "a"); if (!f) return;
    fprintf(f, "%ld\t%s\n", (long)time(0), path);
    fclose(f);
    if (++hist_lines > HIST_MAX) hist_trim();
}
static uint32_t hist_tid = 0xffffffffu; static char hist_path[400]; static int hist_done, hist_max;
static void hist_tick(const struct np_info *i)
{
    if ((i->source != NP_SRC_SHIM && i->source != NP_SRC_PROC) || !i->path[0]) return;   /* solo lo que suena de verdad */
    if (i->track_id != hist_tid || strcmp(i->path, hist_path)) {
        hist_tid = i->track_id; snprintf(hist_path, sizeof hist_path, "%s", i->path); hist_done = 0; hist_max = 0;
    }
    if (!i->playing || i->position_ms < 0) return;
    int need = hist_need_ms(i->duration_ms);
    if (hist_done && i->position_ms < 3000 && hist_max >= need) { hist_done = 0; hist_max = 0; }   /* repetir esta cancion: otra vez */
    if (i->position_ms > hist_max) hist_max = i->position_ms;
    if (!hist_done && hist_max >= need) { hist_done = 1; hist_add(i->path); }
}

/* ---- lectura (pagina de Musica): entradas, la mas reciente primero */
struct hist_e { long t; char *path; };
static int hist_load(char **buf, struct hist_e **ent)
{
    *buf = 0; *ent = 0;
    FILE *f = fopen(HIST_FILE, "r"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long sz = ftell(f); rewind(f);
    if (sz <= 0 || sz > 1 << 20) { fclose(f); return 0; }
    char *b = malloc((size_t)sz + 1); if (!b) { fclose(f); return 0; }
    size_t n = fread(b, 1, (size_t)sz, f); fclose(f); b[n] = 0;
    int lines = 0; for (size_t k = 0; k < n; k++) lines += b[k] == '\n';
    struct hist_e *e = malloc((size_t)(lines + 1) * sizeof *e); if (!e) { free(b); return 0; }
    int ne = 0;
    for (char *l = b, *nl; *l; l = nl + 1) {
        nl = strchr(l, '\n'); if (nl) *nl = 0;
        char *tab = strchr(l, '\t');
        if (tab && tab[1]) { *tab = 0; e[ne].t = atol(l); e[ne].path = tab + 1; if (e[ne].t > 0) ne++; }
        if (!nl) break;
    }
    for (int i = 0; i < ne / 2; i++) { struct hist_e x = e[i]; e[i] = e[ne - 1 - i]; e[ne - 1 - i] = x; }
    *buf = b; *ent = e;
    return ne;
}
