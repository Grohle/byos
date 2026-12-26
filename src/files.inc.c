/* files.inc.c - "Archivos": explorador estilo Finder/iOS Files para 320x480.
 *  - Ubicaciones: tarjeta SD y una carpeta interna segura (/usr/data/hibymod/archivos).
 *  - Listas con icono por tipo, tamano y fecha; carpetas primero; desplazamiento de iOS (struct fling).
 *  - Entrar en carpetas con la animacion de iOS; volver con "<", o deslizando desde el borde: cada carpeta
 *    se encuentra como se dejo.
 *  - Pulsacion larga: seleccionar (Editar, Renombrar, Mover, Eliminar). "+": nueva carpeta.
 *  - Visor de imagenes (anterior/siguiente deslizando) y visor/editor de texto con teclado.
 *  - Desde abajo: volver al inicio. */

#define FS_SD "/usr/data/mnt/sd_0"
#define FS_INT "/usr/data/hibymod/archivos"
#define ROW_H 54
#define LIST_Y 92

struct fent { char *name; int dir; long long size; time_t mtime; };
static struct fent *ents; static int nents, ecap;
static char cwd[512];                 /* "" = ubicaciones */
static struct fling fsf;              /* la lista, en px */
static char move_src[600];            /* modo mover: ruta origen ("" = no) */
static char **move_list; static int move_n;   /* mover varios (seleccion) */
/* seleccion multiple (pulsacion larga): marca por fila */
static unsigned char selmask[5000]; static int sel_mode, nsel;
static int bar_h(void) { return move_src[0] || sel_mode ? 60 : 0; }
static void fs_unselect(void) { sel_mode = 0; nsel = 0; memset(selmask, 0, sizeof selmask); }

static int fs_root(void) { return !cwd[0]; }
static const char *base_name(const char *p) { const char *b = strrchr(p, '/'); return b ? b + 1 : p; }
static int sd_mounted(void)
{
    FILE *f = fopen("/proc/mounts", "r"); if (!f) return 0;
    char l[512]; int ok = 0;
    while (fgets(l, sizeof l, f)) if (strstr(l, " " FS_SD " ") || strstr(l, " /data/mnt/sd_0 ")) ok = 1;
    fclose(f); return ok;
}
/* orden "natural" como Archivos de iOS: los numeros se comparan por su valor (pista 2 antes
 * que pista 10); el resto, sin distinguir mayusculas */
static int nat_cmp(const char *a, const char *b)
{
    while (*a && *b) {
        if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
            const char *a0 = a, *b0 = b;
            while (*a == '0') a++;
            while (*b == '0') b++;
            const char *as = a, *bs = b;
            while (isdigit((unsigned char)*a)) a++;
            while (isdigit((unsigned char)*b)) b++;
            if (a - as != b - bs) return (int)(a - as) - (int)(b - bs);   /* mas cifras = mayor */
            int c = strncmp(as, bs, (size_t)(a - as)); if (c) return c;
            if ((as - a0) != (bs - b0)) return (int)(as - a0) - (int)(bs - b0);   /* "01" despues de "1" */
            continue;
        }
        int ca = tolower((unsigned char)*a), cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}
static int ent_cmp(const void *a, const void *b)
{
    const struct fent *x = a, *y = b;
    if (x->dir != y->dir) return y->dir - x->dir;
    int c = nat_cmp(x->name, y->name);
    return c ? c : strcmp(x->name, y->name);
}
static void fs_free(void) { for (int i = 0; i < nents; i++) free(ents[i].name); nents = 0; }
static int fs_sd;                      /* the card is here (not lent to the computer) */
/* what is in cwd. The list stays where it is: after a new name, a removal or a move it does not jump to the top */
static void fs_load(void)
{
    fs_free();
    if (fs_root()) { fs_sd = sd_mounted(); return; }
    DIR *d = opendir(cwd); if (!d) { toast(tr("No se puede abrir la carpeta")); return; }
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        if (nents >= ecap) { ecap = ecap ? ecap * 2 : 128; ents = realloc(ents, ecap * sizeof *ents); }
        char p[800]; snprintf(p, sizeof p, "%s/%s", cwd, e->d_name);
        struct stat s; if (stat(p, &s)) continue;
        ents[nents].name = strdup(e->d_name); ents[nents].dir = S_ISDIR(s.st_mode);
        ents[nents].size = s.st_size; ents[nents].mtime = s.st_mtime; nents++;
        if (nents >= 5000) break;
    }
    closedir(d);
    if (nents) qsort(ents, nents, sizeof *ents, ent_cmp);
}

/* tipo por extension: 0 otro, 1 audio, 2 imagen, 3 texto */
static int ftype(const char *n)
{
    const char *x = strrchr(n, '.'); if (!x) return 0; x++;
    static const char *au[] = { "flac", "mp3", "wav", "m4a", "aac", "ogg", "opus", "ape", "dsf", "dff", "wv", "aiff", "aif", "alac", "iso", 0 };
    static const char *im[] = { "jpg", "jpeg", "png", "bmp", "gif", 0 };
    static const char *tx[] = { "txt", "lrc", "cue", "m3u", "m3u8", "log", "ini", "conf", "cfg", "md", "json", "csv", "nfo", "xml", "sh", 0 };
    for (int i = 0; au[i]; i++) if (!strcasecmp(x, au[i])) return 1;
    for (int i = 0; im[i]; i++) if (!strcasecmp(x, im[i])) return 2;
    for (int i = 0; tx[i]; i++) if (!strcasecmp(x, tx[i])) return 3;
    return 0;
}
static void human_size(long long s, char *o, int n)
{
    if (s < 1024) snprintf(o, n, "%lld B", s);
    else if (s < 1024 * 1024) snprintf(o, n, "%.0f KB", s / 1024.0);
    else if (s < 1024LL * 1024 * 1024) snprintf(o, n, "%.1f MB", s / 1048576.0);
    else snprintf(o, n, "%.2f GB", s / 1073741824.0);
}
static void human_date(time_t t, char *o, int n) { lang_date(t, o, n); }   /* en el idioma actual (i18n.inc.c) */

/* ------------------------------------------------------------------ iconos dibujados */
static void icon_folder(uint16_t *d, int x, int y)
{
    fill_rrect(d, x + 1, y + 6, 14, 8, 2.5f, rgb(58, 160, 245), 255);
    fill_rrect(d, x, y + 9, 32, 21, 3.5f, rgb(90, 190, 255), 255);
    fill_rrect(d, x, y + 9, 32, 2, 1, rgb(160, 220, 255), 255);
}
static void icon_file(uint16_t *d, int x, int y, int type)
{
    static const uint16_t *dummy; (void)dummy;
    uint16_t tint = type == 1 ? rgb(255, 70, 110) : type == 2 ? rgb(52, 199, 89) : type == 3 ? rgb(142, 142, 147) : rgb(120, 120, 128);
    fill_rrect(d, x + 4, y + 2, 24, 30, 3.5f, rgb(242, 242, 247), 255);
    fill_rrect(d, x + 20, y + 2, 8, 8, 2, rgb(200, 200, 206), 255);
    if (type == 1) { fill_circle(d, x + 12, y + 23, 3.2f, tint, 255); fill_rrect(d, x + 14, y + 11, 2, 12, 1, tint, 255); fill_rrect(d, x + 14, y + 11, 7, 3, 1, tint, 255); }
    else if (type == 2) { fill_circle(d, x + 12, y + 14, 2.5f, rgb(255, 204, 0), 255); fill_rrect(d, x + 8, y + 20, 16, 8, 2, tint, 255); }
    else for (int i = 0; i < 4; i++) fill_rrect(d, x + 9, y + 11 + i * 5, i == 3 ? 9 : 14, 2, 1, tint, 255);
}
static void icon_drive(uint16_t *d, int x, int y, uint16_t col)
{
    fill_rrect(d, x + 2, y + 4, 28, 24, 5, col, 255);
    fill_rrect(d, x + 7, y + 9, 18, 3, 1.5f, rgb(255, 255, 255), 200);
    fill_circle(d, x + 24, y + 21, 2, rgb(255, 255, 255), 220);
}

/* ------------------------------------------------------------------ dibujo de la lista */
static int fs_hot;                     /* the button under the finger: 1 back, 2 the one at the right, 3.. those of the bar, from the left */
static uint16_t fs_ink(uint16_t c, int b) { return fs_hot == b ? dim565(c, 13) : c; }      /* pressed, it dims (iOS) */
static struct spr fs_sk, fs_bk; static double fs_at;     /* px the rows make room for the circles of the selection, px of the bar in view; their clock */
static int fs_lit_i = -1, fs_lit_k = 32; static double fs_lit_t;                      /* the folder we came back from: its row is still lit for a moment */
static struct { int sel, en[4], root; char txt[120]; } fs_bar;                        /* what the bar says: it goes away saying it */

static void fs_header(uint16_t *d, const char *title, int back, const char *right)
{
    fr1_copy(d, 0, HM_SB_H); memset(d + HM_SB_H * W, 0, (LIST_Y - HM_SB_H) * W * 2);
    if (back) {
        /* "<" fino estilo iOS + "Atras" */
        const uint16_t c = fs_ink(rgb(10, 132, 255), 1);
        for (int i = 0; i < 9; i++) { fill_rrect(d, 12 + i, 58 - i, 3, 3, 1.2f, c, 255); fill_rrect(d, 12 + i, 58 + i, 3, 3, 1.2f, c, 255); }
        draw_text(d, 28, 64, tr("Atrás"), 16, c, 0, 0, H);
        int tw = tw_n(title, 17, -1); if (tw > 170) tw = 170;
        draw_text(d, (W - tw) / 2, 64, title, 17, 0xFFFF, 170, 0, H);
    } else draw_text(d, 16, 76, title, 28, 0xFFFF, 0, 0, H);
    if (right) { const int big = right[0] == '+', z = big ? 24 : 16; draw_text(d, W - 16 - tw_n(right, z, -1), big ? 66 : 64, right, z, fs_ink(rgb(10, 132, 255), 2), 0, 0, H); }
    for (int x = 0; x < W; x++) d[(LIST_Y - 1) * W + x] = rgb(38, 38, 40);
}
static uint16_t fs_row_tmp[W * 40];            /* fila temporal del icono (se suelta en reposo) */
/* a row with its top at y. lit: 0..32; mark: with the selection on, 1 chosen, 0 not */
static void fs_row(uint16_t *d, int y, int icon, int type, const char *name, const char *sub, int chevron, int lit, int mark)
{
    const int y0 = LIST_Y, y1 = H - (int)(fs_bk.x + .5f), xo = (int)(fs_sk.x + .5f), wide = 48 + xo;
    if (y + ROW_H <= y0 || y >= y1) return;
    if (lit > 0) { const uint16_t c = rgb(44 * lit / 32, 44 * lit / 32, 48 * lit / 32); for (int yy = y; yy < y + ROW_H; yy++) if (yy >= y0 && yy < y1) for (int x = 0; x < W; x++) d[yy * W + x] = c; }
    /* the icon and the circle are drawn apart and only the rows inside the list are copied: its edges cut them */
    uint16_t *tmp = fs_row_tmp;
    for (int yy = 0; yy < 40; yy++) { int sy = y + 4 + yy; if (sy >= y0 && sy < y1) memcpy(tmp + yy * W, d + sy * W, wide * 2); else memset(tmp + yy * W, 0, wide * 2); }
    if (icon == 0) icon_folder(tmp, 12 + xo, 4); else if (icon == 1) icon_file(tmp, 12 + xo, 4, type);
    else icon_drive(tmp, 12 + xo, 4, icon == 2 ? rgb(255, 159, 10) : rgb(94, 92, 230));
    if (xo > 0) {                              /* the circle comes in from the left with the rows */
        const float cx = xo - 10, cy = 23;
        if (mark) {
            fill_circle(tmp, cx, cy, 11, rgb(10, 132, 255), 255);
            for (float k = 0; k <= 4.01f; k += .5f) fill_circle(tmp, cx - 4.6f + k, cy + .4f + k, 1.1f, 0xFFFF, 255);
            for (float k = 0; k <= 7.51f; k += .5f) fill_circle(tmp, cx - .6f + k * .72f, cy + 4.4f - k, 1.1f, 0xFFFF, 255);
        } else { fill_circle(tmp, cx, cy, 11, rgb(100, 100, 106), 255); fill_circle(tmp, cx, cy, 9.5f, 0, 255); }
    }
    for (int yy = 0; yy < 40; yy++) { int sy = y + 4 + yy; if (sy >= y0 && sy < y1) memcpy(d + sy * W, tmp + yy * W, wide * 2); }
    draw_text(d, 60 + xo, y + (sub ? 24 : 33), name, 15, 0xFFFF, (chevron ? 228 : 244) - xo, y0, y1);
    if (sub) draw_text(d, 60 + xo, y + 42, sub, 12, rgb(142, 142, 147), 244 - xo, y0, y1);
    if (chevron) for (int i = 0; i < 6; i++) {
        int cy = y + ROW_H / 2, ya = cy - 6 + i, yb = cy + 6 - i;
        if (ya >= y0 && ya < y1) { d[ya * W + W - 22 + i] = rgb(90, 90, 96); d[ya * W + W - 21 + i] = rgb(90, 90, 96); }
        if (yb >= y0 && yb < y1) { d[yb * W + W - 22 + i] = rgb(90, 90, 96); d[yb * W + W - 21 + i] = rgb(90, 90, 96); }
    }
    int sy = y + ROW_H - 1;
    if (sy >= y0 && sy < y1) for (int x = 60 + xo; x < W; x++) d[sy * W + x] = rgb(38, 38, 40);
}
static int fs_count(void) { return fs_root() ? 2 : nents; }
static int fs_top(void) { return fs_root() ? 28 : 0; }          /* over the first row: "UBICACIONES" */
static int fs_audio(void)                                       /* everything that is selected is music (its tags can be edited) */
{
    int a = nsel > 0; for (int i = 0; i < nents && i < 5000; i++) if (selmask[i] && ftype(ents[i].name) != 1) a = 0;
    return a;
}
static void fs_limits(void) { fsf.dim = H - LIST_Y - bar_h(); fsf.hi = fs_top() + fs_count() * ROW_H + (bar_h() ? 0 : 16) - fsf.dim; }
static int fs_hit(int y)                                        /* the row at y, or -1 */
{
    int o = y - LIST_Y - fs_top() + fl_px(&fsf);
    return y >= LIST_Y && y < H - bar_h() && o >= 0 && o / ROW_H < fs_count() ? o / ROW_H : -1;
}
/* the actions of the bar, and where the cell of each one begins: all the same, or as wide as its word needs when one is
 * longer (German, Russian: they ran into each other). Returns the size of the letters */
static int fs_cells(const char **lb, int *x)
{
    lb[0] = tr("Editar"); lb[1] = tr("Renombrar"); lb[2] = tr("Mover"); lb[3] = tr("Eliminar"); x[0] = 0;
    for (int s = 14; ; s--) {
        int w[4], sum = 0, mx = 0; for (int k = 0; k < 4; k++) { w[k] = tw_n(lb[k], s, -1); sum += w[k]; if (w[k] > mx) mx = w[k]; }
        if (mx > W / 4 - 6 && sum + 40 > W && s > 11) continue;
        for (int k = 0; k < 4; k++) x[k + 1] = mx <= W / 4 - 6 ? (k + 1) * W / 4 : x[k] + w[k] + (W - sum) / 4;
        return s;
    }
}
static void fs_bar_draw(uint16_t *d, int by)                    /* the bar at the bottom, with its top at by */
{
    const uint16_t blue = rgb(10, 132, 255);
    for (int i = by * W; i < W * H; i++) d[i] = rgb(22, 22, 24);
    for (int x = 0; x < W; x++) d[by * W + x] = rgb(44, 44, 48);
    if (fs_bar.sel) {                                           /* acciones de la seleccion */
        draw_text(d, (W - tw_n(fs_bar.txt, 12, -1)) / 2, by + 17, fs_bar.txt, 12, rgb(142, 142, 147), 0, 0, H);
        const char *lb[4]; int cx[5]; const int s = fs_cells(lb, cx);
        for (int k = 0; k < 4; k++) draw_text(d, (cx[k] + cx[k + 1] - tw_n(lb[k], s, -1)) / 2, by + 42, lb[k], s, !fs_bar.en[k] ? rgb(70, 70, 76) : fs_ink(k == 3 ? rgb(255, 69, 58) : blue, 3 + k), 0, 0, H);
        return;
    }
    draw_text(d, 16, by + 22, fs_bar.txt, 12, rgb(142, 142, 147), W - 32, 0, H);
    draw_text(d, 16, by + 46, tr("Cancelar"), 15, fs_ink(blue, 3), 0, 0, H);
    if (!fs_bar.root) { int w = tw_n(tr("Mover aquí"), 15, -1); fill_rrect(d, W - 28 - w, by + 26, w + 20, 28, 14, fs_hot == 4 ? dim565(blue, 24) : blue, 255); draw_text(d, W - 18 - w, by + 45, tr("Mover aquí"), 15, 0xFFFF, 0, 0, H); }
}
static void fs_render(uint16_t *d, int sel)
{
    const int px = fl_px(&fsf), y1 = H - (int)(fs_bk.x + .5f);
    #define FS_LIT(i) (sel == (i) ? 32 : fs_lit_i == (i) ? fs_lit_k : 0)
    memset(d + LIST_Y * W, 0, (size_t)(H - LIST_Y) * W * 2);
    if (sel_mode) {
        snprintf(fs_bar.txt, sizeof fs_bar.txt, tr("%d seleccionados"), nsel);
        fs_bar.sel = 1; fs_bar.en[0] = fs_audio(); fs_bar.en[1] = nsel == 1; fs_bar.en[2] = fs_bar.en[3] = nsel > 0;
    } else if (move_src[0]) {
        if (move_n > 1) snprintf(fs_bar.txt, sizeof fs_bar.txt, tr("Mover %d elementos"), move_n); else snprintf(fs_bar.txt, sizeof fs_bar.txt, tr("Mover «%s»"), base_name(move_src));
        fs_bar.sel = 0; fs_bar.root = fs_root();
    }
    if (fs_root()) {
        fs_header(d, tr("Archivos"), 0, 0);
        draw_text(d, 16, LIST_Y + 20 - px, tr("UBICACIONES"), 12, rgb(142, 142, 147), 0, LIST_Y, y1);
        fs_row(d, LIST_Y + 28 - px, 2, 0, tr("Tarjeta SD"), fs_sd ? 0 : tr("En uso por el ordenador (USB)"), fs_sd, FS_LIT(0), 0);
        fs_row(d, LIST_Y + 28 + ROW_H - px, 3, 0, tr("En el HiBy"), 0, 1, FS_LIT(1), 0);
    } else {
        const char *title = !strcmp(cwd, FS_SD) ? tr("Tarjeta SD") : !strcmp(cwd, FS_INT) ? tr("En el HiBy") : base_name(cwd);
        fs_header(d, title, 1, sel_mode ? tr("Listo") : move_src[0] ? 0 : "+");
        if (!nents) draw_text(d, (W - tw_n(tr("Carpeta vacía"), 15, -1)) / 2, 220 - px, tr("Carpeta vacía"), 15, rgb(142, 142, 147), 0, LIST_Y, y1);
        for (int i = px > 0 ? px / ROW_H : 0; i < nents && LIST_Y + i * ROW_H - px < y1; i++) {
            char sub[64], a[24], b[24];
            human_date(ents[i].mtime, b, sizeof b);
            if (ents[i].dir) snprintf(sub, sizeof sub, "%s", b);
            else { human_size(ents[i].size, a, sizeof a); snprintf(sub, sizeof sub, "%s · %s", a, b); }
            fs_row(d, LIST_Y + i * ROW_H - px, ents[i].dir ? 0 : 1, ftype(ents[i].name), ents[i].name, sub, ents[i].dir && fs_sk.x < 15, FS_LIT(i), i < 5000 && selmask[i]);
        }
    }
    #undef FS_LIT
    if (y1 < H) fs_bar_draw(d, y1);
}
static void fs_view(uint16_t *d, int sel) { fs_render(d, sel); sb_draw(d, &fsf, LIST_Y, H - (int)(fs_bk.x + .5f), 0xFFFF); }
static void fs_present(int sel) { fs_view(fr0, sel); present(); }
/* the circles, the bar and the light of a row, each frame; 1: something moved, draw */
static int fs_anim(void)
{
    fs_sk.to = sel_mode ? 30 : 0; fs_bk.to = bar_h();
    const double t = now_ms(); const int lit = fs_lit_i >= 0;
    if (lit && (fs_lit_k = 32 - (int)((t - fs_lit_t) * 32 / 260)) <= 0) fs_lit_i = -1;
    if (fs_sk.x == fs_sk.to && fs_bk.x == fs_bk.to) { fs_at = 0; return lit; }
    float dt = mo_dt(&fs_at); spr_tick(&fs_sk, dt, .3f); spr_tick(&fs_bk, dt, .3f);
    return 1;
}
static void fs_settle(void) { fs_sk = spr_make(sel_mode ? 30 : 0, sel_mode ? 30 : 0, .34f, 1); fs_bk = spr_make(bar_h(), bar_h(), .36f, 1); fs_at = 0; fs_lit_i = -1; }     /* another page: nothing of the last one's still moves */

/* n px of row y of the page that is left behind, at k of 32. Dithered in 2x2, not cut as dim_buf does: these greys are 2 or 3
 * of 31, and each channel fell a step at its own moment, so the page turned green or purple while it moved */
static inline void fs_dim(uint16_t *d, const uint16_t *s, int n, int y, uint32_t k)
{
    const uint32_t add[2] = { (y & 1 ? 28 : 4) * 0x00200801u, (y & 1 ? 12 : 20) * 0x00200801u };
    for (int x = 0; x < n; x++) {
        uint32_t p = ((uint32_t)s[x] | (uint32_t)s[x] << 16) & 0x07E0F81Fu; p = ((p * k + add[x & 1]) >> 5) & 0x07E0F81Fu;
        d[x] = (uint16_t)(p | p >> 16);
    }
}
/* one frame of a page that comes in or goes: its left edge at off, over the other one, which follows a third of the
 * way and darkens (iOS). The icons of the status bar stay where they are: the player's black bar is in both pages and takes the colour
 * of each in present(); a page with a colour of its own there (Now Playing) keeps it, and the pages pass under the icons */
static int pgv_pair(const uint16_t *a, const uint16_t *b, const uint16_t **sa, const uint16_t **sb); static void pgv_pair_icons(uint16_t *d, int x);      /* gestures.inc.c */
static int fs_bar_done;                      /* the frame has its bar already: win_present() */
static void fs_slide_frame(const uint16_t *bot, const uint16_t *top, int off)
{
    const int bx = (W - off) / 3; const uint32_t k = 22 + 10 * off / W; const uint16_t *ba = bot, *bb = top; fs_bar_done = 0;
    if (off <= 0 || off >= W) { memcpy(fr0, off <= 0 ? top : bot, HM_FRAME_BYTES); return; }
    fs_bar_done = pgv_pair(bot, top, &ba, &bb);
    for (int y = fs_bar_done ? 0 : HM_SB_H; y < H; y++) {
        uint16_t *dr = fr0 + y * W; fs_dim(dr, (y < HM_SB_H ? ba : bot) + y * W + bx, off, y, k);
        for (int s = 1; s <= 6 && s <= off; s++) dr[off - s] = dim565(dr[off - s], 20 + s * 2);   /* the shadow of its edge */
        memcpy(dr + off, (y < HM_SB_H ? bb : top) + y * W, (W - off) * 2);
    }
    if (fs_bar_done) pgv_pair_icons(fr0, off);
    else for (int y = 0; y < HM_SB_H; y++) { memcpy(fr0 + y * W, bot + y * W, off * 2); memcpy(fr0 + y * W + off, top + y * W + off, (W - off) * 2); }
}
/* transicion de pila estilo iOS: dir>0 entrar (la nueva desde la derecha), dir<0 volver (con la velocidad del
 * dedo si fue el gesto de atras); start: lo que ya lleva hecho (0..1) */
static void page_slide(const uint16_t *under, const uint16_t *top, int from, int to, void (*frame)(const uint16_t *, const uint16_t *, int));   /* gestures.inc.c */
static void fs_transition(const uint16_t *from, const uint16_t *to, int dir, float start)
{
    if (dir > 0) page_slide(from, to, W - (int)(W * start), 0, fs_slide_frame);
    else page_slide(to, from, (int)(W * start), W, fs_slide_frame);
}
static void fs_modal_frame(const uint16_t *under, const uint16_t *top, int off)      /* the picture that falls (image_viewer): top, off px down, over the other one, darker */
{
    if (off < 0) off = 0; if (off > H) off = H;
    const int k = 20 + 12 * off / H;
    for (int y = 0; y < off; y++) fs_dim(fr0 + y * W, under + y * W, W, y, y < off - 5 || off >= H ? k : k * (30 - 2 * (y - off + 5)) / 32);
    memcpy(fr0 + off * W, top, (size_t)(H - off) * W * 2);
}
/* a page that asks for one thing and closes (iOS's modal ones): it comes up from the bottom over the other (dir > 0),
 * and goes back down. Both pass under the status bar, whose icons stay where they are (compose_sheet) */
#define FS_OUT (H * 1.12f)                                      /* down, the spring aims past the edge: its tail there would only be a wait */
static void fs_modal(const uint16_t *under, const uint16_t *top, int dir)
{
    const float end = dir > 0 ? 0 : H;
    struct spr s = spr_make(home_left ? end : H - end, home_left ? end : dir > 0 ? 0 : FS_OUT, dir > 0 ? 0.42f : 0.36f, 1); double last = now_ms() - 16;      /* (home_left: nobody sees it) */
    int go = 1, held = cur_down, hurry = 0;
    while (go) {
        go = spr_tick(&s, mo_dt(&last), 0.7f) && (dir > 0 || s.x < H);
        struct pollfd pf = { ts, POLLIN, 0 };
        if (go && !held && poll(&pf, 1, 0) > 0) {              /* a finger: it is attended at once */
            if (fabsf(s.x - end) < H / 5.f) go = 0; else if (!hurry) { hurry = 1; spr_kind(&s, 0.18f, 1); }
        }
        const int off = (int)(go ? s.x + 0.5f : end);
        if (off <= 0 || off >= H) { memcpy(fr0, off <= 0 ? top : under, HM_FRAME_BYTES); present(); }
        else { compose_sheet(fr0, under, top, off, 20 + 12 * off / H); win_present(); }
    }
}
/* the bar that asks where to move something stays in its place while the folders pass */
static void fs_slide_bar(const uint16_t *bot, const uint16_t *top, int off)
{
    fs_slide_frame(bot, top, off); memcpy(fr0 + (H - 60) * W, (off > W / 2 ? bot : top) + (H - 60) * W, 60 * W * 2);
}
static void ls_rest(struct fling *f); static int sp_pop;          /* gestures.inc.c, settings_app.inc.c */
static void fs_show_row(int i)                                  /* the list at rest, with row i in view */
{
    if (i >= 0) { float y = fs_top() + i * ROW_H; if (fsf.pos > y) fsf.pos = y; if (fsf.pos < y + ROW_H - fsf.dim) fsf.pos = y + ROW_H - fsf.dim; }
    ls_rest(&fsf);
}
/* the list again, with the page that was over it (its last picture is in img_under) going off to the right; row i, where
 * it came from, is still lit for a moment and in view */
static void fs_uncover(int i)
{
    fs_limits(); fs_settle(); sp_pop = 0; fs_show_row(i); fs_render(img_base, i);
    page_slide(img_base, img_under, 0, W, move_src[0] ? fs_slide_bar : fs_slide_frame);
    fs_lit_i = i; fs_lit_t = now_ms(); fs_lit_k = 32; sb_flash(&fsf);
}
static float fs_was[24]; static int fs_deep;                     /* where the list of each folder above this one was left */
static void fs_go(const char *path)                             /* into a folder, or back (0) */
{
    memcpy(img_under, fr0, HM_FRAME_BYTES); have_under = 0;     /* the page that goes, as it is on the screen */
    char from[256]; snprintf(from, sizeof from, "%s", base_name(cwd));
    int lit = !strcmp(cwd, FS_SD) ? 0 : !strcmp(cwd, FS_INT) ? 1 : -1;
    if (path) { if (fs_deep < 24) fs_was[fs_deep] = fsf.pos; fs_deep++; snprintf(cwd, sizeof cwd, "%s", path); }
    else { char *s = strrchr(cwd, '/'); if (lit >= 0 || !s) cwd[0] = 0; else *s = 0; if (fs_deep > 0) fs_deep--; }
    fs_load(); fl_stop(&fsf); fsf.pos = path || fs_deep >= 24 ? 0 : fs_was[fs_deep];
    if (!path) { for (int i = 0; i < nents && lit < 0; i++) if (!strcmp(ents[i].name, from)) lit = i; fs_uncover(lit); return; }
    fs_limits(); fs_settle(); fs_render(img_base, -1);
    page_slide(img_under, img_base, W, 0, move_src[0] ? fs_slide_bar : fs_slide_frame); sb_flash(&fsf);
}

static int rm_rf(const char *p)
{
    struct stat s; if (lstat(p, &s)) return -1;
    if (S_ISDIR(s.st_mode)) {
        DIR *d = opendir(p); if (!d) return -1;
        struct dirent *e; int r = 0;
        while ((e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            char c[900]; snprintf(c, sizeof c, "%s/%s", p, e->d_name);
            r |= rm_rf(c); st->shell_beat++;
        }
        closedir(d);
        return r | rmdir(p);
    }
    return unlink(p);
}

/* Mover entre la SD y la memoria interna: rename() no cruza sistemas de ficheros (EXDEV).
 * Se copia (64 KB a la vez, con suma de cada fichero), se fuerza a disco, se vuelve a leer la
 * copia y se compara la suma; solo si todo cuadra se borra el original. Con progreso. */
struct fs_mv { long long done, tot; double last; const char *name; int err; };
static long long fs_du(const char *p)
{
    struct stat s; if (lstat(p, &s)) return 0;
    if (!S_ISDIR(s.st_mode)) return s.st_size;
    long long t = 0; DIR *d = opendir(p); struct dirent *e;
    while (d && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char c[900]; snprintf(c, sizeof c, "%s/%s", p, e->d_name); t += fs_du(c);
    }
    if (d) closedir(d);
    return t;
}
static void fs_mv_progress(struct fs_mv *m)
{
    double t = now_ms(); if (t - m->last < 120 && m->done < m->tot) return;
    m->last = t; st->shell_beat++;
    progress_card(tr("Moviendo…"), m->name, m->tot > 0 ? (double)m->done / m->tot : 0);
}
static uint32_t fs_sum(uint32_t a, const uint8_t *b, ssize_t n)   /* Adler-32 */
{
    uint32_t s1 = a & 0xFFFF, s2 = a >> 16;
    for (ssize_t i = 0; i < n; i++) { s1 = (s1 + b[i]) % 65521; s2 = (s2 + s1) % 65521; }
    return s2 << 16 | s1;
}
static int fs_copy_file(const char *src, const char *dst, mode_t mode, struct fs_mv *m)
{
    static uint8_t *buf; if (!buf) buf = lazy_alloc((void **)&buf, 65536, 0);
    if (!buf) return -1;
    int fi = open(src, O_RDONLY); if (fi < 0) return -1;
    int fo = open(dst, O_WRONLY | O_CREAT | O_EXCL, mode & 0777); if (fo < 0) { close(fi); return -1; }
    uint32_t a = 1; ssize_t n; int bad = 0;
    while ((n = read(fi, buf, 65536)) > 0) {
        if (write(fo, buf, n) != n) { bad = 1; break; }
        a = fs_sum(a, buf, n); m->done += n; fs_mv_progress(m);
    }
    if (n < 0) bad = 1;
    close(fi);
    if (fsync(fo)) bad = 1;
    if (close(fo)) bad = 1;
    if (!bad) {                                       /* verificar: releer la copia */
        uint32_t b = 1; int fv = open(dst, O_RDONLY);
        if (fv < 0) bad = 1; else { while ((n = read(fv, buf, 65536)) > 0) b = fs_sum(b, buf, n); if (n < 0) bad = 1; close(fv); }
        if (b != a) bad = 1;
    }
    if (bad) unlink(dst);
    return bad ? -1 : 0;
}
static int fs_copy_tree(const char *src, const char *dst, struct fs_mv *m)
{
    struct stat s; if (lstat(src, &s)) return -1;
    if (S_ISLNK(s.st_mode)) return -1;                 /* (FAT de la SD: no hay enlaces) */
    if (!S_ISDIR(s.st_mode)) return fs_copy_file(src, dst, s.st_mode, m);
    if (mkdir(dst, 0755) && errno != EEXIST) return -1;
    DIR *d = opendir(src); if (!d) return -1;
    struct dirent *e; int r = 0;
    while (!r && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char a[900], b[900]; snprintf(a, sizeof a, "%s/%s", src, e->d_name); snprintf(b, sizeof b, "%s/%s", dst, e->d_name);
        r = fs_copy_tree(a, b, m);
    }
    closedir(d);
    return r;
}
/* 0 movido; -1 no se pudo (el original queda intacto; una copia a medias se borra) */
static int fs_move(const char *src, const char *dst)
{
    if (!rename(src, dst)) return 0;
    if (errno != EXDEV) return -1;
    struct fs_mv m = { 0, fs_du(src), 0, base_name(src), 0 };
    struct statvfs v;
    { char dir[900]; snprintf(dir, sizeof dir, "%s", dst); char *sl = strrchr(dir, '/'); if (sl) *sl = 0;
      if (!statvfs(dir, &v) && (long long)v.f_bavail * v.f_frsize < m.tot + (1 << 20)) { toast(tr("No hay espacio suficiente")); return -1; } }
    fs_mv_progress(&m);
    if (fs_copy_tree(src, dst, &m)) { rm_rf(dst); return -1; }
    return rm_rf(src) ? -1 : 0;   /* copia completa y verificada: ya se puede borrar el original */
}

/* ------------------------------------------------------------------ visor de imagenes
 * One picture per screen: the finger takes it and the next one comes behind it, as in Photos; pulled down, it closes.
 * hibywall reads them into /tmp, one at a time, in a process of its own: the one in view first, then its neighbours.
 * The one in view has memory of its own; the neighbours wait in img_sheet and img_app, where the gestures and the
 * Control Centre also write: each is checked (iv_sum) before it is shown, and read again if it is not what it was. */
#define IV_GAP 20                              /* black between two of them */
#define IV_OUT "/tmp/hibymod/view.raw"
struct ivpic { int i, st; uint16_t *px; uint32_t sum; };                              /* its entry (-1 none); st: 0 not read yet, 1 there, -1 it cannot be read */
static struct ivpic iv_p[3]; static uint16_t *iv_own;                                 /* the one before, the one in view, the one after */
static struct fling iv_f, iv_v;                /* sideways, with the one in view at 0; and up and down */
static pid_t iv_pid; static int iv_job = -1, iv_low, iv_dir = 1, iv_on, iv_late, iv_list; static double iv_since, iv_in, iv_clk, iv_mute; static float iv_bar;
static int fs_gone;                            /* salio con el gesto de inicio: el inicio ya esta en pantalla */

static int iv_next(int i, int dir)
{
    if (i < 0) return -1;
    do i += dir; while (i >= 0 && i < nents && ftype(ents[i].name) != 2);
    return i >= 0 && i < nents ? i : -1;
}
static uint32_t iv_sum(const uint16_t *p) { uint32_t h = 7; for (int i = 0; i < W * H; i += 397) h = h * 31 + p[i]; return h; }
static void iv_ends(void) { iv_f.lo = iv_p[0].i >= 0 ? -(W + IV_GAP) : 0; iv_f.hi = iv_p[2].i >= 0 ? W + IV_GAP : 0; iv_f.dim = W; }
static void iv_check(void) { for (int k = 0; k < 3; k++) if (iv_p[k].st == 1 && iv_sum(iv_p[k].px) != iv_p[k].sum) iv_p[k].st = 0; }
/* the reader: 1 if something came (or could not). go: it may start with another one; 2: something is moving, only the one in
 * view and with low priority */
static int iv_pump(int go)
{
    int got = 0;
    if (iv_pid > 0) {
        int stt = 0, k = 0; while (k < 3 && (iv_p[k].i != iv_job || iv_p[k].st)) k++;
        if (k > 2 || (k != 1 && !iv_p[1].st) || now_ms() - iv_since > 20000) { kill(iv_pid, SIGKILL); if (k < 3 && k != 1) k = 3; }      /* nobody wants it any more, or the one in view is waiting for it */
        if (waitpid(iv_pid, &stt, WNOHANG) == 0) return 0;
        iv_pid = 0;
        if (k < 3) {
            struct ivpic *q = &iv_p[k]; const int f = WIFEXITED(stt) && !WEXITSTATUS(stt) ? open(IV_OUT, O_RDONLY) : -1;
            q->st = f >= 0 && read(f, q->px, HM_FRAME_BYTES) == HM_FRAME_BYTES ? 1 : -1; if (f >= 0) close(f);
            q->sum = iv_sum(q->px); if (k == 1) iv_in = now_ms();
            got = 1;
        }
        unlink(IV_OUT);
    }
    if (go == 1 && iv_pid && iv_job == iv_p[1].i && iv_low) { iv_low = 0; setpriority(PRIO_PROCESS, (id_t)iv_pid, 0); }      /* everything is still: all the time for it */
    for (int n = 0; go && !iv_pid && n < (go > 1 ? 1 : 3); n++) {
        struct ivpic *q = &iv_p[n == 0 ? 1 : n == 1 ? 1 + iv_dir : 1 - iv_dir]; if (q->i < 0 || q->st) continue;
        char path[800]; snprintf(path, sizeof path, "%s/%s", cwd, ents[q->i].name);
        char *argv[] = { ASSETS "/hibywall", path, IV_OUT, XSTR(W), XSTR(H), "fit", 0 };
        iv_job = q->i; iv_since = now_ms();
        if (posix_spawn(&iv_pid, argv[0], 0, 0, argv, environ)) { iv_pid = 0; q->st = -1; got = 1; continue; }
        if ((iv_low = n || go > 1)) setpriority(PRIO_PROCESS, (id_t)iv_pid, 10);       /* the neighbours do not take time from the finger */
    }
    return got;
}
static void iv_stop(void) { if (iv_pid > 0) { kill(iv_pid, SIGKILL); waitpid(iv_pid, 0, 0); iv_pid = 0; unlink(IV_OUT); } }
static void iv_turn(int dir)                   /* the next one (or the one before) is the one in view from now on, wherever it is */
{
    struct ivpic *a = &iv_p[1 - dir], *b = &iv_p[1], *c = &iv_p[1 + dir]; uint16_t *px = a->px;
    *a = *b; *b = *c; *c = (struct ivpic){ iv_next(b->i, dir), 0, px, 0 };
    iv_f.pos -= dir * (W + IV_GAP); iv_dir = dir; iv_in = iv_mute = 0; iv_ends();
}
static void iv_keep(void)                      /* the one in view, into the memory that is only ours */
{
    for (int k = 0; k < 3; k += 2) if (iv_p[k].px == iv_own) {
        uint16_t t[W], *a = iv_own, *b = iv_p[1].px; iv_p[k].px = b; iv_p[1].px = iv_own;
        for (int y = 0; y < H; y++, a += W, b += W) { memcpy(t, a, sizeof t); memcpy(a, b, sizeof t); memcpy(b, t, sizeof t); }
        return;
    }
}
static int iv_anim(void)                       /* the bar that comes and goes, the picture that has just been read; 1: draw */
{
    const float to = iv_on && iv_v.pos > -6 ? 1 : 0, was = iv_bar; const int late = !iv_p[1].st && now_ms() > iv_mute;      /* the first one is given a moment before it says that it is loading */
    if (iv_bar == to) iv_clk = 0; else { const float d = mo_dt(&iv_clk) / .16f; iv_bar = to > iv_bar ? (iv_bar + d > 1 ? 1 : iv_bar + d) : iv_bar - d < 0 ? 0 : iv_bar - d; }
    if (iv_in > 0) { if (now_ms() - iv_in > 200) iv_in = 0; return 1; }
    if (late != iv_late) { iv_late = late; return 1; }
    return iv_bar != was || iv_bar != to;
}
static int iv_hot;
static void iv_draw(uint16_t *d)
{
    const int ox = -fl_px(&iv_f), dy = -fl_px(&iv_v), y0 = dy > 0 ? dy : 0, y1 = dy < 0 ? H + dy : H, k = (int)(iv_bar * 32 + .5f);
    if (dy > 0) {                              /* pulled down: the list is behind */
        if (!iv_list) { iv_list = 1; fs_limits(); fs_settle(); fs_show_row(iv_p[1].i); fs_render(img_under, iv_p[1].i); }
        dim_buf(d, img_under, y0 * W, 20 + 12 * y0 / H);
        for (int y = y0 - 5; y < y0; y++) if (y >= 0) dim_buf(d + y * W, d + y * W, W, 30 - 2 * (y - y0 + 5));
    }
    memset(d + y0 * W, 0, (size_t)(H - y0) * W * 2);
    for (int n = 0; n < 3; n++) {
        const struct ivpic *q = &iv_p[n]; const int x = ox + (n - 1) * (W + IV_GAP), a = x > 0 ? x : 0, b = x + W < W ? x + W : W; if (a >= b || q->i < 0) continue;
        const int in = n == 1 && iv_in > 0 ? (int)((now_ms() - iv_in) * 32 / 180) : 32;
        if (q->st == 1) for (int y = y0; y < y1; y++) { if (in < 32) dim_buf(d + y * W + a, q->px + (y - dy) * W + a - x, b - a, in); else memcpy(d + y * W + a, q->px + (y - dy) * W + a - x, (size_t)(b - a) * 2); }
        const char *s = q->st < 0 ? tr("No se pudo abrir la imagen") : !q->st && (n != 1 || iv_late) ? tr("Cargando…") : 0;
        if (s) { const int tx = x + (W - tw_n(s, 14, -1)) / 2; if (tx >= 0) draw_text(d, tx, H / 2 + dy, s, 14, rgb(142, 142, 147), 0, y0, H); }
    }
    if (k <= 0) return;
    uint16_t *keep = img_base; if (k < 32) memcpy(keep, d, 74 * W * 2);
    fr1_copy(d, 0, HM_SB_H); dim_buf(d + HM_SB_H * W, d + HM_SB_H * W, (74 - HM_SB_H) * W, 10);
    const uint16_t c = iv_hot ? dim565(rgb(10, 132, 255), 13) : rgb(10, 132, 255);
    for (int i = 0; i < 9; i++) { fill_rrect(d, 12 + i, 52 - i, 3, 3, 1.2f, c, 255); fill_rrect(d, 12 + i, 52 + i, 3, 3, 1.2f, c, 255); }
    draw_text(d, 30, 58, ents[iv_p[1].i].name, 14, 0xFFFF, W - 46, 0, H);
    if (k < 32) for (int y = 0; y < 74; y++) mix_row(d + y * W, keep + y * W, d + y * W, W, k);
}
static void iv_touched(void *u, int lit) { iv_hot = lit && *(int *)u; iv_draw(fr0); iv_hot = 0; }
static void iv_swipe(int sx)                   /* the finger takes them sideways, until it leaves */
{
    struct pkt p; int idle = 0; fl_rebase(&iv_f, cur_x > sx ? sx + 6 : sx - 6); fl_drag(&iv_f, cur_x);
    while (cur_down) {
        iv_pump(0); const int an = iv_anim(); iv_draw(fr0); present();
        if (GRABBED(1, read_pkt(&p, an ? 0 : 1000))) { while (cur_down && GRABBED(1, read_pkt(&p, 0))) {} fl_drag(&iv_f, cur_x); idle = 0; } else if (!an && ++idle >= 4) break;
    }
    const float x = iv_f.pos, far = (W + IV_GAP) / 2.f; fl_lift(&iv_f); float v = iv_f.vel;
    const int dir = v > .25f ? 1 : v < -.25f ? -1 : x > far ? 1 : x < -far ? -1 : 0;
    if (dir * x > 0 && iv_p[1 + dir].i >= 0) iv_turn(dir); else if (x < iv_f.lo || x > fl_hi(&iv_f) || !dir) v *= .35f;
    const float most = 14 * fabsf(iv_f.pos) / 1000; if (v > most) v = most; if (v < -most) v = -most;      /* it arrives without passing: the one after the next is not shown */
    fl_spring_to(&iv_f, 0, 14, v);
}
/* from entry idx on. It comes in over the list (fr0) and goes away showing it, unless it went home (fs_gone) */
static void image_viewer(int idx)
{
    if (!iv_own && !(iv_own = lazy_alloc((void **)&iv_own, HM_FRAME_BYTES, 0))) { toast(tr("No se pudo abrir")); return; }
    iv_p[0] = (struct ivpic){ iv_next(idx, -1), 0, img_sheet, 0 }; iv_p[1] = (struct ivpic){ idx, 0, iv_own, 0 }; iv_p[2] = (struct ivpic){ iv_next(idx, 1), 0, img_app, 0 };
    memset(&iv_f, 0, sizeof iv_f); memset(&iv_v, 0, sizeof iv_v); iv_v.dim = H; iv_dir = 1; iv_bar = iv_on = 1; iv_in = 0; iv_late = iv_list = 0; iv_mute = now_ms() + 700; iv_ends();
    memcpy(img_under, fr0, HM_FRAME_BYTES); have_under = 0; iv_draw(img_base);
    iv_clk = 0; iv_pump(2);
    page_slide(img_under, img_base, W, 0, fs_slide_frame);
    int hot = 0, need = 1, down = 0; struct pkt p;
    struct ltouch lt = { .f = &iv_v, .draw = iv_touched, .u = &hot, .anim = iv_anim, .self = app_by_id("files") };
    for (;;) {
        const int mv = fl_step(&iv_f) | fl_step(&iv_v), got = iv_pump(mv ? 2 : 1), an = iv_anim();
        if (need || mv || got || an) { need = 0; iv_draw(fr0); present(); }
        if (!mv) iv_keep();
        if (!read_pkt(&p, mv || an ? 0 : iv_pid > 0 || !iv_p[1].st ? 15 : 400)) continue;
        if (!p.down) continue;
        const int sx = p.x, sy = p.y, caught = fl_moving(&iv_f);
        iv_check(); iv_list = 0; need = 1; fl_press(&iv_f, sx);
        hot = iv_on && sy >= 30 && sy < 74 && sx < 90; lt.press = hot;
        lt.back = back_zone(sx, sy) == 1; lt.side = !lt.back;          /* from the left edge it goes back; from the rest, the pictures move */
        const int r = ls_touch(&lt, sx, sy);
        if (r == LT_SIDE) { iv_swipe(sx); continue; }
        fl_spring_to(&iv_f, 0, 14, 0); iv_f.held = 0;
        if (r == LT_HOME) { fs_gone = 1; break; }
        iv_check();
        if (r == LT_BACK || (r == LT_TAP && hot)) break;
        if (r == LT_TAP && !caught) iv_on = !iv_on;
        if (r == LT_NONE && !touch_cut && (iv_v.pos < -64 || (iv_v.pos < -20 && iv_v.vel < -.5f))) { down = 1; break; }
    }
    iv_stop(); if (fs_gone) return;
    if (!down) { memcpy(img_under, fr0, HM_FRAME_BYTES); have_under = 0; fs_uncover(iv_p[1].i); return; }
    iv_keep(); struct spr s = spr_make(-iv_v.pos, FS_OUT, .36f, 1); s.v = -iv_v.vel * 1000; double t = 0;
    if (iv_p[1].st != 1) memset(iv_own, 0, HM_FRAME_BYTES);
    do { spr_tick(&s, mo_dt(&t), .7f); fs_modal_frame(img_under, iv_own, (int)(s.x + .5f)); present(); } while (s.x < H);
    fs_lit_i = iv_p[1].i; fs_lit_t = now_ms(); fs_lit_k = 32; sb_flash(&fsf);
}

/* ------------------------------------------------------------------ visor / editor de texto */
#define TXT_CAP (96 * 1024)
#define TX_Y 88                                             /* the text (mt, tageditor.inc.c) is seen from here down */
static int tx_ro, tx_hot; static const char *tx_name;       /* tx_hot, the button under the finger: 1 back, 2 Edit or Save */
static void tx_head(uint16_t *d)
{
    const uint16_t blue = rgb(10, 132, 255), c = tx_hot == 1 ? dim565(blue, 13) : blue;
    fr1_copy(d, 0, HM_SB_H); memset(d + HM_SB_H * W, 0, (TX_Y - HM_SB_H) * W * 2);
    for (int i = 0; i < 9; i++) { fill_rrect(d, 12 + i, 58 - i, 3, 3, 1.2f, c, 255); fill_rrect(d, 12 + i, 58 + i, 3, 3, 1.2f, c, 255); }
    int tw = tw_n(tx_name, 15, -1); if (tw > 160) tw = 160;
    draw_text(d, (W - tw) / 2, 64, tx_name, 15, 0xFFFF, 160, 0, H);
    const char *rb = tx_ro ? tr("Solo lectura") : mt.edit ? tr("Guardar") : tr("Editar");
    draw_text(d, W - 14 - tw_n(rb, 15, -1), 64, rb, 15, tx_ro ? rgb(142, 142, 147) : tx_hot == 2 ? dim565(blue, 13) : blue, 0, 0, H);
    for (int x = 0; x < W; x++) d[85 * W + x] = rgb(38, 38, 40);
}
static void tx_redraw(uint16_t *d, int pressed)
{
    mt_prep(); tx_head(d); mt_text(d);
    const int foot = mt_foot(); if (foot < H) memset(d + foot * W, 0, (size_t)(H - foot) * W * 2);
    if (mt.edit) kb_draw(d, pressed);
}
static void tx_touched(void *u, int lit)                    /* ls_touch */
{
    const int hot = *(int *)u; mt_moved();
    if (hot) { tx_hot = lit ? hot : 0; tx_head(fr0); tx_hot = 0; dirty_y0 = 0; }
}
static uint32_t tx_sum; static int tx_len;                  /* the text as it is in the file */
static int tx_lose(void) { return mt.sum != tx_sum || mt.len != tx_len; }
static void tx_run(const char *path, const char *name)
{
    static char *buf; if (!buf) buf = lazy_alloc((void **)&buf, TXT_CAP, 0);
    if (!buf) { toast(tr("No se pudo abrir")); return; }
    int f = open(path, O_RDONLY);
    int n = f >= 0 ? (int)read(f, buf, TXT_CAP - 1) : 0; if (n < 0) n = 0;
    struct stat s; tx_ro = f < 0 || (fstat(f, &s) == 0 && s.st_size > TXT_CAP / 2);
    if (f >= 0) close(f);
    buf[n] = 0;
    mt_open(buf, n, tx_ro ? n + 1 : TXT_CAP / 2 + 1024, 0); mt.y = TX_Y; mt.x = 12; mt.size = 14; mt.lh = 20; mt.pad = 4; mt.col = rgb(230, 230, 235); tx_name = name;
    kb_layer = 0; kb_shift = 0; kb_layout(tr("intro"));
    memcpy(img_under, fr0, HM_FRAME_BYTES); have_under = 0; tx_redraw(img_base, -1);
    page_slide(img_under, img_base, W, 0, fs_slide_frame); sb_flash(&mt.f);
    tx_sum = mt.sum; tx_len = mt.len; int need = 1, at = 0, hot = 0; const int self = app_by_id("files"); struct pkt p;
    struct ltouch lt = { .f = &mt.f, .draw = tx_touched, .u = &hot, .top = TX_Y, .back = 1 };
    for (;;) {
        const int mv = fl_step(&mt.f) && fl_px(&mt.f) != at;
        if (need == 1) { tx_redraw(fr0, -1); sb_draw(fr0, &mt.f, TX_Y, mt_foot(), 0xFFFF); present(); }
        else if (need || mv || (sb_active(&mt.f) && !sb_fade(fr0, &mt.f))) { if (need) tx_head(fr0); mt_moved(); if (need) dirty_y0 = 0; present(); }      /* the keyboard stays as it is */
        need = 0; at = fl_px(&mt.f);
        if (!read_pkt(&p, mv ? 0 : mt.f.mode ? 8 : sb_wait(&mt.f, 300))) continue;
        if (!p.down) continue;
        kb_map(&p);
        const int sx = p.x, sy = p.y, hy = p.y - kb_pg; int home = 0;
        if (mt.edit && sy >= KB_Y) {
            const int r = kb_touch(&p, &mt.e, fr0, tx_redraw, 1); mt_prep(); at = fl_px(&mt.f);
            if (r != K_HOME) continue;
            home = 1;                                     /* inicio con el teclado abierto */
        } else if (tx_lose() && sy >= YB(456)) {           /* desde abajo, con cambios: antes de ir al inicio se pregunta */
            if (bar_up(hy) <= 0) continue;
            home = 1;
        }
        if (home) {
            need = 1;
            if (tx_lose() && !ask_lose()) { drain_until_up(); continue; }
            tx_redraw(fr0, -1);
            if (own_home_gesture(sx, hy, self)) { if (mt.edit) kb_end(); fs_gone = 1; return; }
            continue;
        }
        hot = sy < 30 || sy >= 86 ? 0 : sx < 90 ? 1 : sx > W - 110 && !tx_ro ? 2 : 0;
        lt.press = hot != 0; lt.bot = mt_foot() < H ? mt_foot() : 0; lt.self = tx_lose() ? -1 : self;
        const int r = ls_touch(&lt, sx, sy);
        if (r == LT_HOME) { if (mt.edit) kb_end(); fs_gone = 1; return; }
        if (r == LT_NONE) { need = 2; continue; }
        need = 1;
        if (r == LT_BACK || hot == 1) {
            if (tx_lose() && !ask_lose()) continue;
            if (mt.edit) kb_end();                         /* the keyboard goes with the page */
            return;
        }
        if (hot == 2) {
            if (!mt.edit) {                                /* the caret, at the end if it is in view; if not, on the first line that is: the text does not jump */
                int l = (fl_px(&mt.f) - mt.pad + mt.lh - 1) / mt.lh; if (l > mt.n - 1) l = mt.n - 1; if (l < 0) l = 0;
                mt.e.cur = mt.n * mt.lh <= mt.f.pos + mt.f.dim ? mt.e.len : mt.ln[l];
                mt.edit = 1; kb_scroll_area(TX_Y); kb_set_vmove(mt_vmove); kb_begin(&mt.e, fr0, tx_redraw);
            }
            else {   /* guardar: fichero temporal y renombrado (nunca se queda a medias) */
                char tmp[820]; snprintf(tmp, sizeof tmp, "%s.hibymod_tmp", path);
                int o = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (o >= 0 && write(o, mt.e.b, mt.e.len) == mt.e.len && !fsync(o) && !close(o) && !rename(tmp, path)) { tx_sum = mt.sum; tx_len = mt.len; toast(tr("Guardado")); }
                else { if (o >= 0) close(o); unlink(tmp); toast(tr("No se pudo guardar")); }
                kb_ctx(&mt.e, fr0, tx_redraw); kb_hide(); kb_end();   /* el teclado se va deslizandose */
                mt.edit = 0;
            }
            continue;
        }
        if (mt.edit && sy >= TX_Y && sy < KB_Y) { mt_tap(sx, sy); if (kb_off) kb_reveal(fr0, tx_redraw); }      /* colocar el cursor */
    }
}
/* it comes in over the list (fr0) and leaves its last picture there (or it went home: fs_gone) */
static void text_editor(const char *path, const char *name)
{
    int (*lose)(void) = home_lose; home_lose = tx_lose; tx_sum = mt.sum; tx_len = mt.len; ed_open++;
    tx_run(path, name);
    home_lose = lose; ed_open--;
}

/* ------------------------------------------------------------------ app */
static void file_info(const char *path, const struct fent *e)
{
    char sz[32], dt[32], t[200];
    human_size(e->size, sz, sizeof sz); human_date(e->mtime, dt, sizeof dt);
    if (e->dir) snprintf(t, sizeof t, tr("Carpeta · modificada el %s"), dt);
    else snprintf(t, sizeof t, tr("%s · modificado el %s"), sz, dt);
    const char *o[1] = { t };
    (void)path;
    action_sheet(e->name, o, 1, -1);
}

static void fs_move_end(void) { move_src[0] = 0; for (int i = 0; i < move_n; i++) free(move_list[i]); move_n = 0; }
static void fs_pick(int i) { if (i < 5000) { selmask[i] = !selmask[i]; nsel += selmask[i] ? 1 : -1; } }
static int fs_find(const char *name) { for (int i = 0; i < nents; i++) if (!strcmp(ents[i].name, name)) return i; return -1; }
static void fs_new_folder(void)
{
    char name[256] = "", np[800];
    if (!line_edit(tr("Nueva carpeta"), tr("Nombre"), name, sizeof name)) return;
    snprintf(np, sizeof np, "%s/%s", cwd, name);
    if (mkdir(np, 0755)) { toast(tr("No se pudo crear")); return; }
    fs_load(); fs_limits(); fs_show_row(fs_find(name)); toast(tr("Carpeta creada"));
}
static void fs_move_here(void)
{
    int nlist = move_n ? move_n : 1, bad = 0, ok = 0;
    for (int i = 0; i < nlist; i++) {
        const char *src = move_n ? move_list[i] : move_src;
        char dst[900]; snprintf(dst, sizeof dst, "%s/%s", cwd, base_name(src));
        if (!strncmp(cwd, src, strlen(src)) && (cwd[strlen(src)] == '/' || !cwd[strlen(src)])) { bad++; continue; }
        if (!access(dst, F_OK) || fs_move(src, dst)) bad++; else ok++;
    }
    if (!bad) toast(tr("Movido")); else toast(nlist == 1 ? tr("No se pudo mover") : tr("Algunos no se pudieron mover"));
    if (ok || !bad) fs_move_end();
    fs_load();
}
/* the buttons of the selection: 0 edit the tags, 1 rename, 2 move, 3 delete */
static void fs_sel_action(int k)
{
    int first = -1; for (int i = 0; i < nents && i < 5000; i++) if (selmask[i]) { first = i; break; }
    if (first < 0) return;
    if (k == 0) {
        char **pp = calloc(nsel, sizeof(char *)); int n = 0; if (!pp) return;
        for (int i = 0; i < nents && i < 5000; i++) if (selmask[i]) { char b[900]; snprintf(b, sizeof b, "%s/%s", cwd, ents[i].name); pp[n++] = strdup(b); }
        tag_editor(pp, n);
        for (int i = 0; i < n; i++) free(pp[i]);
        free(pp); fs_unselect(); fs_load();
    } else if (k == 1) {
        struct fent *e = &ents[first]; char path[900]; snprintf(path, sizeof path, "%s/%s", cwd, e->name);
        char name[256]; snprintf(name, sizeof name, "%s", e->name);
        if (line_edit(tr("Renombrar"), tr("Nombre"), name, sizeof name) && strcmp(name, e->name)) {
            char np[900]; snprintf(np, sizeof np, "%s/%s", cwd, name);
            if (!access(np, F_OK)) toast(tr("Ya existe uno con ese nombre"));
            else if (rename(path, np)) toast(tr("No se pudo renombrar")); else toast(tr("Renombrado"));
        }
        fs_unselect(); fs_load();
    } else if (k == 2) {
        move_list = realloc(move_list, nsel * sizeof(char *)); move_n = 0;
        for (int i = 0; i < nents && i < 5000; i++) if (selmask[i]) { char b[900]; snprintf(b, sizeof b, "%s/%s", cwd, ents[i].name); move_list[move_n++] = strdup(b); }
        snprintf(move_src, sizeof move_src, "%s", move_list[0]);
        fs_unselect(); toast(tr("Elige la carpeta de destino"));
    } else {
        char q[300]; snprintf(q, sizeof q, tr("¿Eliminar %d elementos? No se puede deshacer."), nsel);
        if (nsel == 1) snprintf(q, sizeof q, tr("¿Eliminar «%s»? No se puede deshacer."), ents[first].name);
        if (!confirm(q, tr("Eliminar"))) return;
        progress_card(0, 0, -1);
        int done = 0, bad = 0;
        for (int i = 0; i < nents && i < 5000; i++) if (selmask[i]) {
            char b[900]; snprintf(b, sizeof b, "%s/%s", cwd, ents[i].name);
            char sub[48]; snprintf(sub, sizeof sub, tr("%d de %d"), done + 1, nsel);
            progress_card(tr("Eliminando…"), sub, (double)done / nsel);
            if (rm_rf(b)) bad++;
            done++;
        }
        toast(bad ? tr("No se pudo eliminar del todo") : tr("Eliminado"));
        fs_unselect(); fs_load();
    }
}
/* the button at (x, y), as fs_hot counts them; 0: none */
static int fs_button(int x, int y)
{
    if (y >= 30 && y < LIST_Y && !fs_root()) return x < 100 ? 1 : sel_mode ? (x > W - 80 ? 2 : 0) : !move_src[0] && x > W - 60 ? 2 : 0;
    if (!bar_h() || y < H - bar_h()) return 0;
    if (sel_mode) { const char *lb[4]; int cx[5], k = 0; fs_cells(lb, cx); while (k < 3 && x >= cx[k + 1]) k++; return fs_bar.en[k] ? 3 + k : 0; }
    return x < 120 ? 3 : fs_root() ? 0 : 4;
}
static struct { int row, b; } fs_on;                             /* what the finger came down on */
static void fs_touched(void *u, int lit) { (void)u; fs_hot = lit ? fs_on.b : 0; fs_view(fr0, lit ? fs_on.row : -1); fs_hot = 0; }      /* ls_touch */

static void files_app(int ix, int iy)
{
    fs_unselect(); fs_move_end();                                /* la seleccion no sobrevive a salir con el gesto de inicio */
    have_under = 0;   /* Archivos reutiliza img_under */
    cwd[0] = 0; fs_load(); fs_deep = 0; fs_gone = 0; memset(&fsf, 0, sizeof fsf);
    mkdir(FS_INT, 0755);
    fs_limits(); fs_settle();
    render_launcher(img_base, now_ms()); fs_render(img_app, -1);
    app_zoom_open(img_base, img_app, ix, iy);
    int need = 1, at = 0; double seen = now_ms(); struct pkt p;
    struct ltouch lt = { .f = &fsf, .draw = fs_touched, .anim = fs_anim, .top = LIST_Y, .self = app_by_id("files"), .back = 1 };
    for (;;) {
        if (fs_root() && now_ms() - seen > 1000) { seen = now_ms(); const int sd = sd_mounted(); if (sd != fs_sd) { fs_sd = sd; need = 1; } }      /* lent to the computer, or back */
        fs_limits();
        const int mv = fl_step(&fsf) && fl_px(&fsf) != at, an = fs_anim();
        if (need || mv || an || (sb_active(&fsf) && !sb_fade(fr0, &fsf))) fs_present(-1);
        need = 0; at = fl_px(&fsf);
        if (!read_pkt(&p, mv || an ? 0 : fsf.mode ? 8 : sb_wait(&fsf, 400))) continue;
        if (!p.down) continue;
        const int sx = p.x, sy = p.y, row = fs_hit(sy), b = fs_button(sx, sy);
        fs_on.row = row; fs_on.b = b; lt.press = row >= 0 || b; lt.bot = bar_h() ? H - bar_h() : 0;
        lt.hold = row >= 0 && !fs_root() && !bar_h() ? 450 : 0;
        const int r = ls_touch(&lt, sx, sy); need = 1;
        if (r == LT_HOME) { fs_gone = 1; break; }
        if (r == LT_BACK || (r == LT_TAP && b == 1)) { if (fs_root()) break; fs_unselect(); fs_go(0); continue; }
        if (r == LT_HOLD) {                                      /* seleccion multiple (como en Fotos de iOS) */
            sel_mode = 1; fs_pick(row);
            for (int idle = 0, m = 1; cur_down && idle < 4; m = fs_anim()) { if (m) fs_present(-1); if (read_pkt(&p, m ? 0 : 1000)) idle = 0; else if (!m) idle++; }      /* what moves goes on while the finger stays */
            continue;
        }
        if (r != LT_TAP) continue;
        if (b == 2) { if (sel_mode) fs_unselect(); else fs_new_folder(); continue; }
        if (b) {
            if (sel_mode) fs_sel_action(b - 3); else if (b == 3) fs_move_end(); else fs_move_here();
            if (fs_gone) break;
            continue;
        }
        if (row < 0) continue;
        if (fs_root()) { if (row == 0 && !fs_sd) toast(tr("La SD está conectada al ordenador")); else fs_go(row == 0 ? FS_SD : FS_INT); continue; }
        if (sel_mode) { fs_pick(row); continue; }
        struct fent *e = &ents[row]; const int ty = ftype(e->name);
        char path[900]; snprintf(path, sizeof path, "%s/%s", cwd, e->name);
        if (e->dir) { fs_go(path); continue; }
        if (ty == 2) image_viewer(row);
        else if (ty == 3) {
            text_editor(path, e->name); if (fs_gone) break;
            memcpy(img_under, fr0, HM_FRAME_BYTES); have_under = 0; fs_load(); fs_uncover(fs_find(base_name(path)));
        }
        else if (ty == 1) toast(tr("Para reproducir, usa Música › Carpetas"));
        else file_info(path, e);
        if (fs_gone) break;
    }
    /* salir: la ventana se encoge hacia su icono (si no lo hizo ya el gesto de inicio) */
    if (!fs_gone) { memcpy(img_app, fr0, HM_FRAME_BYTES); render_launcher(img_base, now_ms()); app_zoom_close(img_base, img_app, ix, iy); }
    fs_gone = 0;
    fs_free();
    drain_until_up();
    launcher_present();
}
