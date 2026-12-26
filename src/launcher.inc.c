/* launcher.inc.c - inicio propio de hibyshell (incluido desde hibyshell.c).
 *
 * Mientras el reproductor esta en su pantalla de inicio, el shell la cubre (modo captura) con
 * este launcher: varias paginas que se deslizan, dock de cristal, puntos de pagina, iconos y
 * etiquetas a tamano configurable, edicion estilo iOS (pulsacion larga, temblor, arrastrar a
 * otra posicion, al dock o a otra pagina) y apertura de apps con zoom desde el icono.
 * Las apps de HiBy se abren tocando por debajo su icono en el inicio de fabrica (invisible);
 * la barra de estado (hora, bateria, volumen) es la del reproductor, copiada en vivo.
 * Configuracion: /usr/data/hibymod/shell/launcher.conf (texto). */

#define LCONF ASSETS "/launcher.conf"
#define MAXAPPS 16
#define MAXPAGES 6
#define DOCK_X 10
#define DOCK_W 300
#define DOCK_H 84
#define DOCK_Y (H - 18 - DOCK_H)          /* 18 px abajo: espacio para la flecha de musica */
#define GRID_TOP 46
#define DOTS_Y (DOCK_Y - 13)

enum { ACT_TAP, ACT_PLANE, ACT_STREAM, ACT_FILES, ACT_SETTINGS, ACT_STORE, ACT_EXT, ACT_MUSIC, ACT_BOOKS, ACT_FREEMUSIC,
       ACT_WIRELESS, ACT_RADIO, ACT_SOON, ACT_DAC, ACT_PODCASTS };
struct hpk_info;
/* definidas en launcher_touch.inc.c (definiciones provisionales de C, mismo objeto) */
static uint16_t img_app[W * H], img_base[W * H];
struct lapp {
    const char *id, *label; int act, ax, ay;
    struct sprite icon[3];          /* 48, 56, 64 */
    struct sprite lbl;
    const char *names3[3];          /* apps instaladas: nombre en es/en/fr */
    struct hpk_info *ext;           /* apps instaladas (.hpk) */
};
static struct lapp apps[40] = {
    { "music",      "Música",        ACT_MUSIC,  116, 425 },   /* app propia; (ax, ay) = la de fabrica */
    /* Ajustes lo tiene TODO (Wi-Fi, Bluetooth, USB y la personalizacion son paginas suyas).
     * Los antiguos iconos "Inalambrico" y "Personalizar" ya no existen ("wireless" vale como alias
     * de "settings": ver app_by_id). El codigo de Inalambrico sigue: es la pagina Wi-Fi/Bluetooth
     * de Ajustes (wireless_sub). "dac" vuelve a ser una app (15-12): dacamp.inc.c.
     * Los auriculares tampoco son una app desde la 1.2.8: Ajustes > Auriculares (buds.inc.c). */
    { "settings",   "Ajustes",       ACT_SETTINGS, 202, 425 },
    { "radio",      "Radio",         ACT_RADIO,    0,   0 },   /* emisoras por internet (Radio Browser + propias) */
    { "books",      "Libros",        ACT_BOOKS,  117,  74 },   /* lector propio (TXT/EPUB) */
    { "tidal",      "Tidal",         ACT_STREAM,   0,   0 },
    { "qobuz",      "Qobuz",         ACT_STREAM,   1,   0 },
    { "nowplaying", "Reproduciendo", ACT_MUSIC,    0,   0 },   /* Reproduciendo propio (nowui) */
    { "files",      "Archivos",      ACT_FILES,    0,   0 },
    { "appstore",   "Apps",          ACT_STORE,    0,   0 },
    { "freemusic",  "Vinyl",         ACT_FREEMUSIC, 0,  0 },   /* Vinyl: musica libre (Internet Archive, Jamendo, repositorios) */
    { "gutenberg",  "Gutenberg",     ACT_BOOKS,    1,   0 },   /* Libros abierto en su tienda (audiolibros + libros) */
    { "dac",        "DAC",           ACT_DAC,      0,   0 },   /* dac app (15-12): el modo DAC USB como un ampli de valvulas (dacamp.inc.c) */
    { "podcasts",   "Podcasts",      ACT_PODCASTS, 0,   0 },   /* Podcasts (15-12): directorio, suscripciones, descargas y escucha (podcast.inc.c) */
};
static int napps = 13;              /* internas + instaladas (register_installed_apps) */
#define NAPPS napps
static const char *app_label(int a) { int l = lang3(); return apps[a].names3[l] && apps[a].names3[l][0] ? apps[a].names3[l] : tr(apps[a].label); }

static struct {
    int icon, cols;
    int npages, pn[MAXPAGES], page[MAXPAGES][MAXAPPS];
    int dn, dock[4];
    char wall[200];
    int labels, dots, dockbg, dim;   /* nombres de las apps, puntos de pagina, fondo del dock, oscurecer el fondo */
} L;

/* estado de interaccion que afecta al dibujo */
static struct {
    int pressed_app;           /* app pulsada (oscurecida), -1 ninguna */
    float scroll;              /* desplazamiento horizontal en px (pagina * W) */
    int edit;                  /* modo edicion (temblor) */
    int drag_app, drag_x, drag_y, drag_slot_page, drag_slot, drag_dock;  /* arrastre (x, y: el centro del icono) */
    int lift_app;              /* held down: it has come up from the screen, its menu opens if the finger leaves now */
    int hidden_app;            /* opening, open or closing: what is seen of it is its window. Every picture of the home but the one on the panel is without its icon */
} V = { -1, 0, 0, -1, 0, 0, -1, -1, -1, -1, -1 };

/* ---- the icons in motion. Every icon has a place (its cell in the strip of pages, or its slot of the dock)
 * and three springs: how far it still is from that place, and its size. Moving an app only changes the places:
 * each icon starts from where it is seen and springs to its new one, and the order can change again half way.
 * They move only in the home on the panel (launcher_present); in any other picture of it (the start of an
 * app's zoom, the mirror) they are where they belong. */
enum { HZ_NONE, HZ_PAGE, HZ_DOCK, HZ_FREE };       /* px is given in the strip of pages, or on the screen */
static struct hicon { struct spr x, y, k; float px, py; int zone; } hi[40];
static int hi_live, hi_busy;                       /* this picture is the one on the panel; something still moves */
static struct spr hi_jig = { 0, 0, 0, 14, 1 };     /* how much the icons tremble, 0..1 */
static struct spr hi_dock;                         /* width of the dock */
static struct { struct spr s; int on; } hs;        /* the pages on their way after a swipe */
static int home_anim(void) { return V.edit || hi_busy || hs.on; }
/* the next picture of the home starts from rest: something else was on the screen meanwhile */
static void hi_reset(void)
{
    for (int a = 0; a < 40; a++) hi[a].zone = HZ_NONE;
    hi_dock.w = 0; hi_busy = 0; hi_jig.x = hi_jig.to = hi_jig.v = 0;
    if (hs.on) { hs.on = 0; V.scroll = hs.s.to; }
}

/* version del orden oficial de las apps: un launcher.conf de una version anterior se reordena
 * UNA vez al orden oficial (las apps instaladas desde Apps se quedan al final, en su orden) */
#define LCONF_ORDER 3
static int launcher_enabled = 1, cur_page;
static uint16_t wall[W * H];
static int sz_idx(void) { return L.icon <= 48 ? 0 : L.icon >= 64 ? 2 : 1; }

/* app_find: id exacto (lo que hay en launcher.conf). app_by_id: ademas el id de la app que
 * ahora es una pagina de Ajustes, para el zoom, el gesto de inicio y la tarjeta de multitarea. */
static int app_find(const char *id) { for (int i = 0; i < NAPPS; i++) if (!strcmp(apps[i].id, id)) return i; return -1; }
static int app_by_id(const char *id)
{
    if (!strcmp(id, "wireless")) id = "settings";
    return app_find(id);
}
/* Apps incluidas que NO son del sistema base: vienen instaladas, pero se pueden desinstalar (salen
 * del inicio) y volver a instalar desde Apps, como las que se bajan de un repositorio. */
static const char *const sys_removable[] = { "gutenberg", "freemusic", "dac", "podcasts" };
#define NSYSREM ((int)(sizeof sys_removable / sizeof *sys_removable))
static unsigned char app_removed[40];        /* por indice de apps[] (solo internas: indices fijos) */
static int app_sys_removable(int a)
{
    if (a < 0 || a >= NAPPS) return 0;
    for (int k = 0; k < NSYSREM; k++) if (!strcmp(apps[a].id, sys_removable[k])) return 1;
    return 0;
}
static int app_removable(int a) { return a >= 0 && a < NAPPS && (apps[a].act == ACT_EXT || app_sys_removable(a)); }
/* pagina en la que se abre Ajustes la proxima vez (la pone el Centro de control y se consume
 * en launch_app): 0 raiz, 1 USB, 2 Wi-Fi y Bluetooth, 3 personalizacion (icono "Personalizar"),
 * SET_BUDS: Auriculares (aviso de conexion, control de ruido y widget Baterias); SET_OTA: Actualización de software */
enum { SET_ROOT, SET_USB, SET_WIRELESS, SET_PERS, SET_POWER, SET_SOUND, SET_DISPLAY, SET_CCPAGE, SET_BUDS, SET_OTA };
static int settings_start;

static int per_page(void);
/* como iOS: las apps llenan los huecos desde arriba a la izquierda, pagina a pagina,
 * y no hay paginas vacias (una segunda pagina solo existe si la primera esta llena) */
static void lconf_compact(void)
{
    int all[MAXPAGES * MAXAPPS], n = 0, pp = per_page(); if (pp > MAXAPPS) pp = MAXAPPS; if (pp < 1) pp = 1;
    for (int p = 0; p < L.npages; p++) for (int i = 0; i < L.pn[p]; i++) if (L.page[p][i] >= 0) all[n++] = L.page[p][i];
    memset(L.pn, 0, sizeof L.pn); L.npages = 1;
    for (int i = 0; i < n; i++) {
        int p = L.npages - 1;
        if (L.pn[p] >= pp) { if (L.npages >= MAXPAGES) break; p = L.npages++; }
        L.page[p][L.pn[p]++] = all[i];
    }
}
/* fuera del inicio lo desinstalado, y sin paginas vacias (lo que se ve no salta: las paginas siguientes corren un sitio) */
static void lconf_drop_empty_pages(void)
{
    for (int p = 0; p < L.npages; p++) if (!L.pn[p] && L.npages > 1) {
        for (int q = p; q < L.npages - 1; q++) { L.pn[q] = L.pn[q + 1]; memcpy(L.page[q], L.page[q + 1], sizeof L.page[q]); }
        L.npages--;
        for (int a = 0; a < 40; a++) if (hi[a].zone == HZ_PAGE && hi[a].px >= (p + 1) * W) hi[a].px -= W;
        if (cur_page > p) { cur_page--; V.scroll -= W; if (hs.on) { hs.s.x -= W; hs.s.to -= W; } }
        p--;
    }
}
static void lconf_strip_removed(void)
{
    for (int p = 0; p < L.npages; p++) for (int i = 0; i < L.pn[p]; i++) if (app_removed[L.page[p][i]]) {
        memmove(&L.page[p][i], &L.page[p][i + 1], (L.pn[p] - i - 1) * sizeof(int)); L.pn[p]--; i--;
    }
    for (int i = 0; i < L.dn; i++) if (app_removed[L.dock[i]]) { memmove(&L.dock[i], &L.dock[i + 1], (L.dn - i - 1) * sizeof(int)); L.dn--; i--; }
    lconf_drop_empty_pages();
}
static void lconf_default(void)
{
    memset(&L, 0, sizeof L);
    memset(app_removed, 0, sizeof app_removed);      /* "Restablecer inicio" las vuelve a instalar */
    L.icon = 56; L.cols = 4; L.npages = 1;
    L.labels = L.dots = L.dockbg = 1; L.dim = 0;
    /* ORDEN OFICIAL de una instalacion nueva (LCONF_ORDER lo aplica una vez a las ya instaladas) */
    static const char *const p0[] = { "settings", "files", "radio", "appstore",
                                      "tidal", "qobuz", "gutenberg", "freemusic", "dac", "podcasts" };
    static const char *const d0[] = { "books", "nowplaying", "music" };
    for (unsigned i = 0; i < sizeof p0 / sizeof *p0; i++) { int a = app_find(p0[i]); if (a >= 0) L.page[0][L.pn[0]++] = a; }
    for (unsigned i = 0; i < sizeof d0 / sizeof *d0; i++) { int a = app_find(d0[i]); if (a >= 0) L.dock[L.dn++] = a; }
}

/* ------------------------------------------------------------------ espejo del inicio */
/* El inicio de fabrica tiene como fondo launcher/mirror.png (sus iconos son transparentes):
 * es la pagina 1 de este launcher, para que al volver deslizando desde una app lo que asoma
 * sea identico. HiBy carga esa imagen al arrancar: se regenera al cambiar el inicio. */
#define STBIW_ASSERT(x)
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
/* HiBy R1 (-DHM_MODEL_R1): its dark theme is theme2, and its stock UI is 480x800 with the home view
 * under a 50-row status bar. mirror.png is therefore the launcher at PANEL size, panel rows 50-799
 * (480x750), scaled from the shell's 320x533 frame exactly as the display library scales it
 * (hm_up_line): read back at 1/1.5 (hm_down_line) the stock home gives the launcher's own pixels,
 * so mirror.sig (logical points, mirror_sig_sample) matches it. R3 II: the frame's rows 30-479. */
#ifdef HM_MODEL_R1
#define MIRROR_DIR "/usr/data/hibymod/theme/litegui/theme2/launcher"
#define MIRROR_W HM_PW
#define MIRROR_Y0 50
#define MIRROR_H (HM_PH - MIRROR_Y0)
#else
#define MIRROR_DIR "/usr/data/hibymod/theme/litegui/theme3/launcher"
#endif
#define MIRROR_PNG MIRROR_DIR "/mirror.png"
static void render_launcher(uint16_t *dst, double t);
static int mirror_dirty;
static void mirror_save(void);

/* Firma del inicio de fabrica = puntos del espejo: centros de iconos de la pagina 1 y del
 * dock (unicos aunque el fondo sea negro) + dos puntos de fondo. HiBy carga el espejo al
 * arrancar, asi que la firma nueva ("next") se activa en el SIGUIENTE arranque (boot_id). */
static void boot_id(char *b, int n)
{
    b[0] = 0; int f = open("/proc/sys/kernel/random/boot_id", O_RDONLY);
    if (f >= 0) { int k = read(f, b, n - 1); if (k > 0) b[k] = 0; close(f); }
    for (char *c = b; *c; c++) if (*c == '\n') *c = 0;
}
static void cell_xy(int idx, int *x, int *y);
static void dock_xy(int idx, int n, int *x, int *y);
/* The signature is taken in two steps: mirror_save() samples the points while the mirror frame is
 * still in memory, releases the frame, and only writes the file once it knows the PNG changed. */
static int mirror_sig_sample(const uint16_t *img, int pts[8][2], uint16_t px[8])
{
    int n = 0;
    for (int i = 0; i < L.pn[0] && n < 3; i++) { int x, y; cell_xy(i, &x, &y); pts[n][0] = x + L.icon / 2; pts[n][1] = y + L.icon / 4; n++; }
    for (int i = 0; i < L.dn && n < 5; i++) { int x, y; dock_xy(i, L.dn, &x, &y); pts[n][0] = x + L.icon / 2; pts[n][1] = y + L.icon / 4; n++; }
    pts[n][0] = 6; pts[n][1] = DOCK_Y - 30; n++;              /* fondo (borde izquierdo) */
    pts[n][0] = W - 6; pts[n][1] = DOCK_Y - 60; n++;          /* fondo (borde derecho) */
    for (int i = 0; i < n; i++) px[i] = img[pts[i][1] * W + pts[i][0]];
    return n;
}
static void mirror_sig_write(int pts[8][2], const uint16_t px[8], int n)
{
    char bid[64]; boot_id(bid, sizeof bid);
    FILE *f = fopen(ASSETS "/mirror.next.sig", "w"); if (!f) return;
    fprintf(f, "%s\n", bid);
    for (int i = 0; i < n; i++) {
        uint16_t p = px[i];
        fprintf(f, "%d %d %d %d %d 26\n", pts[i][0], pts[i][1], (p >> 11) * 255 / 31, ((p >> 5) & 63) * 255 / 63, (p & 31) * 255 / 31);
    }
    fclose(f);
}

static int edit_bg_ok;
static int wg_part_y0, wg_part_y1;   /* widgets.inc.c */
/* esquinas redondeadas de toda la pantalla (Ajustes > Pantalla y brillo; "corners" en la
 * configuracion, activadas por defecto). Las dibuja la libreria de pantalla en cada imagen. */
#define CORNER_R 16
static int ui_corners = 1;
static void corners_push(void)
{
    if (!st) return;
    st->corner_r = ui_corners ? CORNER_R : 0;
    cmd('O');                                     /* repintar ya lo que se ve */
}
static void lconf_save(void)
{
    mirror_dirty = 1; edit_bg_ok = 0;
    FILE *f = fopen(LCONF ".tmp", "w");
    if (!f) return;
    fprintf(f, "# launcher de hibymod\nlayout 2\norder %d\nicon %d\ncols %d\nwall %s\ndock", LCONF_ORDER, L.icon, L.cols, L.wall[0] ? L.wall : "-");
    for (int i = 0; i < L.dn; i++) fprintf(f, " %s", apps[L.dock[i]].id);
    for (int p = 0; p < L.npages; p++) {
        if (!L.pn[p]) continue;
        fprintf(f, "\npage");
        for (int i = 0; i < L.pn[p]; i++) fprintf(f, " %s", apps[L.page[p][i]].id);
    }
    int nrem = 0; for (int a = 0; a < NAPPS; a++) if (app_removed[a]) { fprintf(f, nrem++ ? " %s" : "\nremoved %s", apps[a].id); }
    fprintf(f, "\nlook %d %d %d %d\n", L.labels, L.dots, L.dockbg, L.dim);
    gestures_conf_save(f);
    cc_conf_save(f);
    wg_conf_save(f);
    fprintf(f, "lang %s\nkb %d %d %d\nkbs %d\ncorners %d\nvolui %d\n", ui_lang_sys ? "sys" : lang_code(), kb_cfg_height, kb_cfg_numrow, kb_cfg_layout,
            kb_cfg_layouts, ui_corners, vol_ui);
    fprintf(f, "sync %d\n", sync_wifi_on);        /* ByOS Sync: conexiones por Wi-Fi (sync.inc.c) */
    fprintf(f, "park %d\n", park_on);             /* 1.2.4: pausar servicios de HiBy sin uso (experimental) */
    /* a prueba de cortes (UBIFS casi lleno, reinicio justo despues): solo se sustituye el
     * fichero si se escribio entero y llego al disco; el anterior queda como .bak */
    int bad = ferror(f) || fflush(f) || fsync(fileno(f));
    if (fclose(f) || bad) { unlink(LCONF ".tmp"); lg("launcher.conf: no se pudo guardar (se conserva el anterior)"); return; }
    if (!access(LCONF, F_OK)) { unlink(LCONF ".bak"); if (link(LCONF, LCONF ".bak")) {} }
    rename(LCONF ".tmp", LCONF);
    { int d = open(ASSETS, O_RDONLY); if (d >= 0) { fsync(d); close(d); } }
}

/* teclado por defecto segun el idioma: el suyo (cada idioma tiene el suyo; su id es el LANG_*) */
static int kb_layout_for(int l) { return lang_ok(l) ? l : LANG_EN; }
/* idioma nuevo (Ajustes o "igual que el sistema"): su teclado se activa y pasa a ser el actual (iOS) */
static void kb_lang_added(int l) { l = kb_layout_for(l); kb_cfg_layouts |= 1 << l; kb_cfg_layout = l; }
static int lconf_order_migrated;     /* lconf_load reordeno al orden oficial o descarto ids que ya no existen: hay que guardarlo */
static void relabel_apps(void);
/* "Igual que el sistema": si el usuario cambio el idioma en los ajustes de HiBy, seguirlo */
static void lang_sys_poll(void)
{
    if (!ui_lang_sys) return;
    int l = lang_system();
    if (l != ui_lang) { ui_lang = l; relabel_apps(); kb_lang_added(l); lconf_save(); }
}
static void lconf_load0(void)
{
    lconf_default();
    ui_lang_sys = 1; ui_lang = lang_system();        /* sin "lang" (instalacion nueva): el del sistema */
    kb_cfg_layout = kb_layout_for(ui_lang); kb_cfg_layouts = 0;
    FILE *f = fopen(LCONF, "r");
    if (!f) { kb_cfg_layouts = 1 << kb_cfg_layout | 1 << LANG_EN; return; }
    char line[512]; int pages = 0, seen[40] = {0}, got_dock = 0, layout2 = 0, got_kb = 0, order = 0, hp_app = 0;
    int npn[MAXPAGES] = {0}, np[MAXPAGES][MAXAPPS], nd = 0, dk[4];
    while (fgets(line, sizeof line, f)) {
        char *t = strtok(line, " \t\r\n");
        if (!t || t[0] == '#') continue;
        if (!strcmp(t, "layout")) { char *v = strtok(0, " \t\r\n"); layout2 = v && atoi(v) >= 2; }
        else if (!strcmp(t, "order")) { char *v = strtok(0, " \t\r\n"); order = v ? atoi(v) : 0; }
        else if (!strcmp(t, "icon")) { char *v = strtok(0, " \t\r\n"); if (v) { int s = atoi(v); L.icon = s <= 48 ? 48 : s >= 64 ? 64 : 56; } }
        else if (!strcmp(t, "cols")) { char *v = strtok(0, " \t\r\n"); if (v) { int c = atoi(v); L.cols = c < 3 ? 3 : c > 5 ? 5 : c; } }
        else if (!strcmp(t, "corners")) { char *v = strtok(0, " \t\r\n"); ui_corners = v ? atoi(v) != 0 : 1; }
        else if (!strcmp(t, "volui")) { char *v = strtok(0, " \t\r\n"); vol_ui = v ? atoi(v) != 0 : 0; }
        else if (!strcmp(t, "sync")) { char *v = strtok(0, " \t\r\n"); sync_wifi_on = v ? atoi(v) != 0 : 0; }
        else if (!strcmp(t, "park")) { char *v = strtok(0, " \t\r\n"); park_on = v ? atoi(v) != 0 : 0; }
        else if (!strcmp(t, "lang")) { char *v = strtok(0, " \t\r\n"); int l = v ? lang_from_code(v) : -1; if (l >= 0) { ui_lang = l; ui_lang_sys = 0; } }
        else if (!strcmp(t, "kb")) { char *a = strtok(0, " \t\r\n"), *b = strtok(0, " \t\r\n"), *c = strtok(0, " \t\r\n");
            if (a && b && c) { int lv = atoi(c); kb_cfg_height = atoi(a) % 3; kb_cfg_numrow = atoi(b) != 0; kb_cfg_layout = lang_ok(lv) ? lv : LANG_EN; got_kb = 1; } }
        else if (!strcmp(t, "kbs")) { char *v = strtok(0, " \t\r\n"); kb_cfg_layouts = v ? atoi(v) & ((1 << LANG_N) - 1) : 0; }
        else if (!strcmp(t, "look")) { char *a = strtok(0, " \t\r\n"), *b = strtok(0, " \t\r\n"), *c = strtok(0, " \t\r\n"), *d = strtok(0, " \t\r\n");
            if (a && b && c && d) { L.labels = atoi(a) != 0; L.dots = atoi(b) != 0; L.dockbg = atoi(c) != 0; L.dim = atoi(d) != 0; } }
        /* widgets, cc, removed, dock, page: un id que ya no existe (app, control o widget retirado,
         * p.ej. la app "headphones") se descarta y el fichero se guarda sin el en este arranque */
        else if (!strcmp(t, "widgets")) { if (wg_conf_line(strtok(0, "\r\n"))) lconf_order_migrated = 1; }
        else if (!strcmp(t, "cc")) { if (cc_conf_line(strtok(0, "\r\n"))) lconf_order_migrated = 1; }
        else if (!strcmp(t, "gesture")) { char *k = strtok(0, " \t\r\n"); char *v = strtok(0, " \t\r\n"); gestures_conf_line(k, v); }
        else if (!strcmp(t, "wall")) { char *v = strtok(0, "\r\n"); if (v && strcmp(v, "-")) snprintf(L.wall, sizeof L.wall, "%s", v); }
        else if (!strcmp(t, "removed")) { while ((t = strtok(0, " \t\r\n"))) { int a = app_find(t); if (a < 0) { lconf_order_migrated = 1; hp_app |= !strcmp(t, "headphones"); } if (app_sys_removable(a)) app_removed[a] = 1; } }
        else if (!strcmp(t, "dock")) { got_dock = 1; while ((t = strtok(0, " \t\r\n"))) { int a = app_find(t); if (a < 0) { lconf_order_migrated = 1; hp_app |= !strcmp(t, "headphones"); } if (a >= 0 && !seen[a] && nd < 4) { dk[nd++] = a; seen[a] = 1; } } }
        else if (!strcmp(t, "page") && pages < MAXPAGES) {
            while ((t = strtok(0, " \t\r\n"))) { int a = app_find(t); if (a < 0) { lconf_order_migrated = 1; hp_app |= !strcmp(t, "headphones"); } /* app que ya no existe (p.ej. "wireless"): guardar sin ella */ if (a >= 0 && !seen[a] && npn[pages] < MAXAPPS) { np[pages][npn[pages]++] = a; seen[a] = 1; } }
            if (npn[pages]) pages++;
        }
    }
    fclose(f);
    /* hasta la 1.2.6 todo launcher.conf nombra la app "headphones"; el de la 1.2.7, que la quito con su
     * control de ruido, no: a ese se le devuelve el control (cc.inc.c) */
    if (!hp_app && cc_noise_back()) lconf_order_migrated = 1;
    if (!got_kb) kb_cfg_layout = kb_layout_for(ui_lang);
    /* sin "kbs" (instalacion nueva o conf anterior): el del idioma, el ingles y el que estaba elegido */
    if (!kb_cfg_layouts) kb_cfg_layouts = 1 << kb_layout_for(ui_lang) | 1 << LANG_EN | 1 << kb_cfg_layout;
    if (!(kb_cfg_layouts >> kb_cfg_layout & 1)) kb_cfg_layouts |= 1 << kb_cfg_layout;
    if (!got_dock && !pages) return;
    if (order < 2) {
        /* conf anterior al orden oficial: se queda el orden oficial (ya puesto por lconf_default)
         * y detras, en el orden en que estaban, las apps que no son del sistema (instaladas) */
        int in[40] = {0}, pp = per_page(); if (pp > MAXAPPS) pp = MAXAPPS; if (pp < 1) pp = 1;
        for (int i = 0; i < L.dn; i++) in[L.dock[i]] = 1;
        for (int i = 0; i < L.pn[0]; i++) in[L.page[0][i]] = 1;
        for (int k = 0; k < nd + pages; k++) {
            const int *v = k < nd ? &dk[k] : np[k - nd]; int n = k < nd ? 1 : npn[k - nd];
            for (int i = 0; i < n; i++) if (!in[v[i]]) {
                int p = L.npages - 1;
                if (L.pn[p] >= pp) { if (L.npages >= MAXPAGES) break; p = L.npages++; L.pn[p] = 0; }
                L.page[p][L.pn[p]++] = v[i]; in[v[i]] = 1;
            }
        }
        for (int a = 0; a < NAPPS; a++) if (!in[a]) {
            int p = L.npages - 1;
            if (L.pn[p] >= pp) { if (L.npages >= MAXPAGES) break; p = L.npages++; L.pn[p] = 0; }
            L.page[p][L.pn[p]++] = a;
        }
        lconf_order_migrated = 1;
        return;
    }
    if (order < 3 && nd < 4) {   /* orden 3: Libros pasa al dock, el primero por la izquierda (una vez, si cabe) */
        int b = app_find("books"), at = 0;
        for (int i = 0; i < nd; i++) if (dk[i] == b) at = 1;
        if (b >= 0 && !at) {
            for (int q = 0; q < pages; q++) for (int i = 0; i < npn[q]; i++) if (np[q][i] == b) {
                memmove(&np[q][i], &np[q][i + 1], (npn[q] - i - 1) * sizeof np[q][0]); npn[q]--; i--;
            }
            memmove(&dk[1], &dk[0], nd * sizeof dk[0]); dk[0] = b; nd++; seen[b] = 1;
        }
    }
    if (order < LCONF_ORDER) lconf_order_migrated = 1;
    L.dn = nd; memcpy(L.dock, dk, sizeof dk);
    L.npages = pages; memcpy(L.pn, npn, sizeof npn); memcpy(L.page, np, sizeof np);
    /* apps nuevas (no listadas) en el primer hueco libre al final */
    int pp = per_page(); if (pp > MAXAPPS) pp = MAXAPPS;
    for (int a = 0; a < NAPPS; a++) if (!seen[a] && !app_removed[a]) {
        if (!L.npages) L.npages = 1;
        int p = L.npages - 1;
        if (L.pn[p] >= pp && L.npages < MAXPAGES) { p = L.npages++; L.pn[p] = 0; }
        if (L.pn[p] < pp) L.page[p][L.pn[p]++] = a;
    }
    if (!layout2) lconf_compact();                 /* una vez: todo arriba a la izquierda */
    lconf_drop_empty_pages();
}
static void lconf_load(void)
{
    /* sin launcher.conf (apartado por la auto-reparacion o un guardado cortado): la copia buena anterior */
    if (access(LCONF, F_OK) && !access(LCONF ".bak", F_OK) && !link(LCONF ".bak", LCONF)) lg("launcher.conf recuperado de la copia anterior");
    lconf_load0(); lconf_strip_removed(); corners_push(); vol_ui_apply(); hiby_dlgs_quiet(); vl_init(); }

/* ------------------------------------------------------------------ geometria */
static int per_page(void)
{
    int rowh = L.icon + 5 + 14 + 16;
    int rows = (DOTS_Y - 8 - GRID_TOP + 16) / rowh;
    return rows * L.cols;
}
static void cell_xy(int idx, int *x, int *y)
{
    int cw = (W - 36) / L.cols, col = idx % L.cols, row = idx / L.cols;
    *x = 18 + col * cw + (cw - L.icon) / 2;
    *y = GRID_TOP + row * (L.icon + 5 + 14 + 16);
}
/* Dock como el de iOS: el cristal ABRAZA a los iconos con el mismo margen por los cuatro lados
 * (el vertical: (DOCK_H - icono) / 2) y su esquina es concentrica con la de los iconos. La
 * separacion es la que deja 4 iconos de lado a lado, la misma de la rejilla. */
static int dock_pad(void) { return (DOCK_H - L.icon) / 2; }
static int dock_gap(void) { int g = (DOCK_W - 2 * dock_pad() - 4 * L.icon) / 3; return g < 6 ? 6 : g; }
static int dock_width(int n) { int w = n > 0 ? n * L.icon + (n - 1) * dock_gap() + 2 * dock_pad() : 0; return w > DOCK_W ? DOCK_W : w; }
static void dock_xy(int idx, int n, int *x, int *y)
{
    int gap = dock_gap(), tot = n * L.icon + (n - 1) * gap;
    *x = (W - tot) / 2 + idx * (L.icon + gap);
    *y = DOCK_Y + (DOCK_H - L.icon) / 2;
}

/* ------------------------------------------------------------------ dibujo */
static void blit(uint16_t *dst, const struct sprite *s, int x, int y, int k, int alpha)
{
    if (!s || !s->w) return;
    for (int r = 0; r < s->h; r++) {
        int yy = y + r; if (yy < 0 || yy >= H) continue;
        uint16_t *row = dst + yy * W;
        const uint16_t *src = s->rgb + r * s->w; const uint8_t *al = s->a + r * s->w;
        for (int i = 0; i < s->w; i++) {
            int xx = x + i; if (xx < 0 || xx >= W) continue;
            unsigned a = al[i] * alpha / 255; if (!a) continue;
            unsigned c = k < 32 ? dim565(src[i], k) : src[i];
            if (a >= 250) { row[xx] = c; continue; }
            unsigned d = row[xx], na = 255 - a;
            row[xx] = (uint16_t)((((c >> 11) * a + (d >> 11) * na) / 255) << 11 | (((((c >> 5) & 63) * a + ((d >> 5) & 63) * na) / 255) << 5) | (((c & 31) * a + (d & 31) * na) / 255));
        }
    }
}
/* Primitivas suavizadas. La cobertura de cada pixel es la de siempre (distancia con signo,
 * centro del pixel), pero solo se calcula en los bordes: la distancia es convexa y simetrica
 * en cada fila, asi que desde el primer pixel lleno por la izquierda hasta su simetrico todo
 * esta lleno y se rellena sin coma flotante (alpha 255: se escribe el color tal cual). Mismo
 * resultado que el pixel a pixel, ~10x menos trabajo en las tarjetas grandes de las listas. */
#define AA_BLEND(dp, a) do { unsigned a_ = (a), na_ = 255 - a_, d0_ = *(dp); \
    *(dp) = (uint16_t)((((col >> 11) * a_ + (d0_ >> 11) * na_) / 255) << 11 | (((((col >> 5) & 63) * a_ + ((d0_ >> 5) & 63) * na_) / 255) << 5) | (((col & 31) * a_ + (d0_ & 31) * na_) / 255)); } while (0)
static void aa_span(uint16_t *row, int xa, int xb, uint16_t col, int alpha)
{
    if (xa >= xb) return;
    if (alpha >= 255) { for (int x = xa; x < xb; x++) row[x] = col; return; }
    for (int x = xa; x < xb; x++) AA_BLEND(row + x, (unsigned)alpha);
}
static void fill_circle(uint16_t *dst, float cx, float cy, float r, uint16_t col, int alpha)
{
    const int x0 = (int)(cx - r - 1), x1 = (int)(cx + r + 1);
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++) {
        if (y < 0 || y >= H) continue;
        uint16_t *row = dst + y * W;
        const float dy2 = (y + .5f - cy) * (y + .5f - cy);
        #define CI_COV(x) (r + .5f - sqrtf(((x) + .5f - cx) * ((x) + .5f - cx) + dy2))
        int fl = x1 + 1, fr = x1;
        for (int x = x0; x <= x1; x++) {
            float cov = CI_COV(x); if (cov <= 0) continue;
            if (cov >= 1) { fl = x; break; }
            if (x >= 0 && x < W) AA_BLEND(row + x, (unsigned)(alpha * cov));
        }
        if (fl > x1) continue;
        for (; fr > fl; fr--) {
            float cov = CI_COV(fr); if (cov >= 1) break;
            if (cov > 0 && fr >= 0 && fr < W) AA_BLEND(row + fr, (unsigned)(alpha * cov));
        }
        #undef CI_COV
        aa_span(row, fl < 0 ? 0 : fl, fr + 1 > W ? W : fr + 1, col, alpha);
    }
}
/* rectangulo redondeado relleno (con suavizado) */
static void fill_rrect(uint16_t *dst, int x0, int y0, int w, int h, float r, uint16_t col, int alpha)
{
    if (w <= 0 || h <= 0) return;
    const float hw = w / 2.f, hh = h / 2.f;
    const int xa = x0 < 0 ? 0 : x0, xb = x0 + w > W ? W : x0 + w;
    if (xa >= xb) return;
    for (int y = y0 < 0 ? 0 : y0; y < y0 + h && y < H; y++) {
        uint16_t *row = dst + y * W;
        const float py = y + .5f - y0;
        const float qy = fabsf(py - hh) - (hh - r), oy = qy > 0 ? qy : 0;
        #define RR_COV(x) ({ float qx_ = fabsf((x) + .5f - x0 - hw) - (hw - r), ox_ = qx_ > 0 ? qx_ : 0; \
            .5f - (sqrtf(ox_ * ox_ + oy * oy) + (qx_ > qy ? (qx_ < 0 ? qx_ : 0) : (qy < 0 ? qy : 0)) - r); })
        int fl = x0 + w, fr = x0 + w - 1;
        for (int x = x0; x < x0 + w; x++) {           /* primer pixel lleno por la izquierda */
            float cov = RR_COV(x); if (cov <= 0) continue;
            if (cov >= 1) { fl = x; break; }
            if (x >= xa && x < xb) AA_BLEND(row + x, (unsigned)(alpha * cov));
        }
        if (fl >= x0 + w) continue;                   /* fila de borde sin pixeles llenos: ya esta */
        for (; fr > fl; fr--) {                       /* ultimo lleno por la derecha */
            float cov = RR_COV(fr); if (cov >= 1) break;
            if (cov > 0 && fr >= xa && fr < xb) AA_BLEND(row + fr, (unsigned)(alpha * cov));
        }
        #undef RR_COV
        aa_span(row, fl < xa ? xa : fl, fr + 1 > xb ? xb : fr + 1, col, alpha);
    }
}

/* ---- the dock and the buttons of the edit mode: Liquid Glass (glass.inc.c) over the wallpaper, blurred once
 * per wallpaper. The dock hugs its icons and its corner is concentric with theirs. */
static int wg_page_enabled(void);            /* widgets.inc.c: la pagina de widgets existe */
#define HB_Y0 20                             /* rows of the buttons (they come in from there) */
#define HB_H 52
static uint16_t dock_src[W * DOCK_H], hbtn_src[W * HB_H];
static void home_glass(void)
{
    glass_blur_v(wall, dock_src - DOCK_Y * W, 256, 256, DOCK_Y, DOCK_Y + DOCK_H, 56, 40);
    glass_blur_v(wall, hbtn_src - HB_Y0 * W, 236, 256, HB_Y0, HB_Y0 + HB_H, 66, 44);
}
static void dock_draw(uint16_t *dst, float width, int dx)
{
    static const struct glass g = { 0, 0, 128, 10, 14, 0, 0 };          /* the veil is in dock_src */
    int w = (int)(width / 2 + .5f) * 2; if (w < 16) return;
    float r = L.icon * 0.2237f + dock_pad();                  /* concentrico con el icono */
    glass_pane(dst, dock_src - DOCK_Y * W - dx, (W - w) / 2 + dx, DOCK_Y, w, DOCK_H, r, &g, 255, 0, H);
}

static int wall_gen;                 /* cambia con cada fondo cargado (widgets: cristal precalculado) */
static int load_wall(void)
{
    wall_gen++;
    const char *p = ASSETS "/wall_custom.raw";
    int f = L.wall[0] ? open(p, O_RDONLY) : -1;
    int def = f < 0;
    if (f < 0) f = open(ASSETS "/wall.raw", O_RDONLY);
    if (f < 0) { for (int i = 0; i < W * H; i++) wall[i] = rgb(40, 30, 90); home_glass(); return 0; }
    ssize_t n = read(f, wall, sizeof wall); close(f);
    /* el fondo de serie trae en las filas 0-29 (detras de la barra de estado) una COPIA de las
     * 30-59: en un degradado se veia un corte en la fila 30. Reflejadas (29 = 30, 28 = 31...)
     * el degradado sigue sin salto. */
    if (def) for (int y = 0; y < HM_SB_H; y++) memcpy(wall + y * W, wall + (2 * HM_SB_H - 1 - y) * W, W * 2);
    if (L.dim) dim_buf(wall, wall, W * H, 21);   /* "Oscurecer fondo" (~65 %) */
    home_glass();
    mirror_dirty = 1; edit_bg_ok = 0;
    return n == (ssize_t)sizeof wall;
}

/* etiqueta bajo el icono: como en iOS, recortada con "…" al ancho de su celda (los nombres
 * largos como "Reproduciendo" o "Personalizar" ya no pisan a los vecinos) */
static void app_label_sprite(int a)
{
    const char *s = app_label(a);
    int maxw = (W - 36) / (L.cols > 0 ? L.cols : 4) - 4;
    char b[128]; snprintf(b, sizeof b, "%s", s);
    if (text_width(b, 12.5f) > maxw) {
        int n = (int)strlen(b);
        while (n > 0) {
            do n--; while (n > 0 && ((unsigned char)b[n] & 0xC0) == 0x80);
            while (n > 0 && b[n - 1] == ' ') n--;
            b[n] = 0;
            char t[136]; snprintf(t, sizeof t, "%s…", b);
            if (text_width(t, 12.5f) <= maxw) { snprintf(b, sizeof b, "%s", t); break; }
        }
    }
    text_sprite(&apps[a].lbl, b, 12.5f, 0xFFFF, 1);
}
static int load_icons(void)
{
    static const int sizes[3] = { 48, 56, 64 };
    for (int a = 0; a < NAPPS; a++) {
        for (int s = 0; s < 3; s++) {
            free(apps[a].icon[s].rgb); free(apps[a].icon[s].a); memset(&apps[a].icon[s], 0, sizeof apps[a].icon[s]);
            char n[96]; if (apps[a].act == ACT_EXT) snprintf(n, sizeof n, "../apps/%s/icon_%d", apps[a].id + 2, sizes[s]); else snprintf(n, sizeof n, "icons/%s_%d", apps[a].id, sizes[s]);
            load_sprite(n, &apps[a].icon[s]);
        }
        app_label_sprite(a);
    }
    return 1;
}

static struct sprite pill_done, pill_cfg;
static void draw_pill(uint16_t *dst, int x, int y, const struct sprite *lbl, int w, int alpha)
{
    static const struct glass g = { 0, 0, 140, 7, 9, 0, 0 };
    glass_pane(dst, hbtn_src - HB_Y0 * W, x, y, w, 30, 15, &g, alpha, 0, H);
    blit(dst, lbl, x + (w - lbl->w) / 2, y + (30 - lbl->h) / 2, 32, alpha);
}

/* a sprite turned ang radians and k times its size, its centre at (cx, cy): bilinear, with smooth edges and no
 * jumps from pixel to pixel. Inside, an icon is opaque: four samples at a time, packed; only its rim is slow. */
static void blit_xy(uint16_t *dst, const struct sprite *s, float cx, float cy, float ang, float kx, float ky, int alpha, int dim)
{
    float k = kx > ky ? kx : ky;
    if (!s || !s->w || kx < .02f || ky < .02f || alpha <= 2) return;
    int w = s->w, h = s->h; float co = cosf(ang), si = sinf(ang);
    float ex = (fabsf(co) * w + fabsf(si) * h) * k / 2 + 1, ey = (fabsf(si) * w + fabsf(co) * h) * k / 2 + 1;
    int x0 = (int)floorf(cx - ex), x1 = (int)ceilf(cx + ex), y0 = (int)floorf(cy - ey), y1 = (int)ceilf(cy + ey);
    if (x0 < 0) x0 = 0; if (x1 > W) x1 = W; if (y0 < 0) y0 = 0; if (y1 > H) y1 = H;
    if (x0 >= x1) return;
    int fc = (int)(co / kx * 65536), fs = (int)(si / ky * 65536);
    for (int y = y0; y < y1; y++) {
        uint16_t *row = dst + y * W; float rx = x0 + .5f - cx, ry = y + .5f - cy;
        int u = (int)(((rx * co + ry * si) / kx + w / 2.f - .5f) * 65536), v = (int)(((ry * co - rx * si) / ky + h / 2.f - .5f) * 65536);
        for (int x = x0; x < x1; x++, u += fc, v -= fs) {
            int iu = u >> 16, iv = v >> 16;
            if (iu < -1 || iv < -1 || iu >= w || iv >= h) continue;
            uint16_t col; unsigned a;
            if (iu >= 0 && iv >= 0 && iu + 1 < w && iv + 1 < h) {
                int i = iv * w + iu; const uint8_t *m = s->a + i;
                if ((m[0] & m[1] & m[w] & m[w + 1]) == 255) {
                    const uint16_t *q = s->rgb + i; uint32_t wx = u >> 11 & 31, wy = v >> 11 & 31;
                    uint32_t p0 = PX_X(q[0]), p1 = PX_X(q[1]), q0 = PX_X(q[w]), q1 = PX_X(q[w + 1]);
                    p0 = (p0 + ((p1 - p0) * wx >> 5)) & PX_A; q0 = (q0 + ((q1 - q0) * wx >> 5)) & PX_A;
                    p0 = (p0 + ((q0 - p0) * wy >> 5)) & PX_A; col = (uint16_t)(p0 | p0 >> 16);
                    if (dim < 32) col = dim565(col, dim);
                    row[x] = alpha >= 250 ? col : mix565(col, row[x], (unsigned)alpha);
                    continue;
                }
                if (!(m[0] | m[1] | m[w] | m[w + 1])) continue;
            }
            unsigned fx = u >> 8 & 255, fy = v >> 8 & 255, sa = 0, sr = 0, sg = 0, sb = 0;
            for (int j = 0; j < 4; j++) {
                int px = iu + (j & 1), py = iv + (j >> 1);
                unsigned wg = ((j & 1) ? fx : 256 - fx) * ((j >> 1) ? fy : 256 - fy);         /* 0..65536 */
                if (px < 0 || py < 0 || px >= w || py >= h || !wg) continue;
                unsigned b = s->a[py * w + px] * wg >> 8; if (!b) continue;                   /* 0..65280 */
                uint16_t p = s->rgb[py * w + px]; sa += b; sr += (p >> 11) * b; sg += (p >> 5 & 63) * b; sb += (p & 31) * b;
            }
            if (!sa || !(a = (sa >> 8) * (unsigned)alpha / 255)) continue;
            col = (uint16_t)((sr / sa) << 11 | (sg / sa) << 5 | (sb / sa)); if (dim < 32) col = dim565(col, dim);
            row[x] = a >= 252 ? col : mix565(col, row[x], a);
        }
    }
}

static void blit_xf(uint16_t *dst, const struct sprite *s, float cx, float cy, float ang, float k, int alpha, int dim) { blit_xy(dst, s, cx, cy, ang, k, k, alpha, dim); }

/* app a belongs at (x, y): what is left to get there is up to its springs. A dragged icon goes with the finger */
static float hi_sx(int zone, float px) { return zone == HZ_PAGE ? px - V.scroll : px; }
static struct { int a; float dx, dy, k, vx, vy, vk; double t; } hi_land = { -1, 0, 0, 0, 0, 0, 0, 0 };   /* the window that has just landed in icon a: how far, how big and how fast it was (win_home) */
static struct hicon *hi_put(int a, int zone, float x, float y)
{
    struct hicon *h = &hi[a];
    if (h->zone == HZ_NONE) {
        h->x = h->y = spr_make(0, 0, .44f, .70f); h->k = spr_make(1, 1, .36f, .58f);
        if (hi_land.a == a) {
            if (now_ms() - hi_land.t < 300) { h->x.x = hi_land.dx; h->x.v = hi_land.vx; h->y.x = hi_land.dy; h->y.v = hi_land.vy; h->k.x = hi_land.k; h->k.v = hi_land.vk; hi_busy = 1; }
            hi_land.a = -1;
        }
    }
    else if (h->zone != zone || (zone != HZ_FREE && (h->px != x || h->py != y))) { h->x.x += hi_sx(h->zone, h->px) - hi_sx(zone, x); h->y.x += h->py - y; hi_busy = 1; }
    h->zone = zone; h->px = x; h->py = y;
    return h;
}
static void hi_step(double t)
{
    static double last; float dt = t - last > 0 && t - last < 100 ? (float)(t - last) / 1000 : 0.0226f; last = t;      /* the first one after a rest: one frame of the panel */
    int b = 0;
    hi_jig.to = V.edit ? 1 : 0; b |= spr_tick(&hi_jig, dt, .01f);
    for (int a = 0; a < NAPPS; a++) {
        struct hicon *h = &hi[a]; if (!h->zone) continue;
        h->k.to = a == V.drag_app ? 1.16f : a == V.lift_app ? 1.13f : 1;
        b |= spr_tick(&h->x, dt, .3f) | spr_tick(&h->y, dt, .3f) | spr_tick(&h->k, dt, .003f);
    }
    if (hi_dock.w > 0) b |= spr_tick(&hi_dock, dt, .3f);
    if (hs.on) { hs.on = spr_tick(&hs.s, dt, .4f); V.scroll = hs.s.x; b = 1; }
    hi_busy = b;
}
/* the tremble of iOS: a small turn and a smaller hop, every icon at its own pace */
static void hi_tremble(int a, double t, float *ang, float *dy)
{
    double T = 230 + a * 47 % 61, U = 163 + a * 29 % 41;
    *ang = .037f * sinf((float)(fmod(t + a * 131, T) / T) * 6.2831853f); *dy = .8f * sinf((float)(fmod(t + a * 71, U) / U) * 6.2831853f);
}
static int app_badge(int a);                 /* what the red circle of an app says (0: none) */
static int hi_plain;                         /* without badges: the mirror of the home */
static void draw_badge(uint16_t *dst, float cx, float cy, float k, int n)
{
    char b[8]; snprintf(b, sizeof b, "%d", n > 99 ? 99 : n);
    fill_circle(dst, cx, cy, 9.6f * k, rgb(255, 59, 48), 255);
    draw_text(dst, (int)(cx - tw_n(b, 14, -1) / 2.f + .5f), (int)(cy + 5.5f), b, 14, 0xFFFF, 0, 0, H);
}
/* the round "-" of an app that can be uninstalled */
static void draw_minus(uint16_t *dst, float cx, float cy, float k, int alpha)
{
    fill_circle(dst, cx, cy, 9.4f * k, rgb(226, 226, 232), alpha * 236 / 255);
    fill_rrect(dst, (int)(cx - 4.5f * k + .5f), (int)(cy - k + .5f), (int)(9 * k + .5f), 2, 1, rgb(40, 40, 46), alpha);
}

/* modo de dibujo del launcher: 0 todo, 1 sin iconos (fondo mientras se mueven), 2 solo iconos */
static int rl_mode;
/* an icon with its label and its badges, its corner at (x, y) */
static void draw_app_at(uint16_t *dst, int a, float x, float y, int show_label, double t)
{
    const struct hicon *h = hi_live ? &hi[a] : 0;
    float k = 1, ang = 0, hop = 0, c = L.icon / 2.f; int gone = !hi_live && a == V.hidden_app;
    if (h) {
        x += h->x.x; y += h->y.x; k = h->k.x;
        if (hi_jig.x > 0) { hi_tremble(a, t, &ang, &hop); float u = hi_jig.x * (k > 1 ? 1 - (k - 1) * 9 : 1); if (u < 0) u = 0; ang *= u; hop *= u; }
    }
    if (x < -L.icon - 40 || x > W + 40) return;
    float cx = x + c, cy = y + c + hop;
    if (k > 1.004f) {                                         /* up from the screen: its shadow */
        int w = (int)(L.icon * k); float u = (k - 1) / .16f; if (u > 1.2f) u = 1.2f;
        glass_shadow(dst, (int)(cx - w / 2.f), (int)(cy - w / 2.f), w, w, w * .2237f, (int)(8 + 9 * u), (int)(13 * u), 0, H);
    }
    if (show_label && L.labels && apps[a].lbl.w) {
        const struct sprite *l = &apps[a].lbl; int al = k > 1 ? (int)(255 * (1 - (k - 1) * 9)) : 255;
        if (al > 0) blit(dst, l, (int)floorf(x + .5f) + (L.icon - l->w) / 2, (int)floorf(y + .5f) + L.icon + 3, 32, al);
    }
    if (gone) return;
    const struct sprite *ic = &apps[a].icon[sz_idx()]; int dim = a == V.pressed_app ? 22 : 32;
    if (k != 1 || ang != 0 || hop != 0 || (h && (h->x.x != 0 || h->y.x != 0))) {
        float kk = k;
        if (k > 1.02f && sz_idx() < 2 && apps[a].icon[2].w) { kk = k * L.icon / apps[a].icon[2].w; ic = &apps[a].icon[2]; }   /* bigger than itself: from the big picture */
        blit_xf(dst, ic, cx, cy, ang, kk, 255, dim);
    } else blit(dst, ic, (int)x, (int)y, dim, 255);
    float co = cosf(ang), si = sinf(ang), e = (c - 3) * k;    /* the corners, turned with the icon */
    int n = hi_plain ? 0 : app_badge(a);
    if (n) draw_badge(dst, cx + e * co + e * si, cy + e * si - e * co, k, n);
    if (h && hi_jig.x > .02f && a != V.drag_app && app_removable(a)) draw_minus(dst, cx - e * co + e * si, cy - e * si - e * co, hi_jig.x > 1 ? 1 : hi_jig.x, 255);
}

/* barra de estado transparente (ver render_launcher) sobre el fondo, filas 0-29 */
static void compose_statusbar_on(uint16_t *dst, const uint16_t *bg);
static void compose_statusbar(uint16_t *dst) { compose_statusbar_on(dst, wall); }
/* la misma barra sobre otro fondo (filas 0-29 de bg): la pagina de widgets la desenfoca */
/* la barra del reproductor (negra opaca con el texto encima) es la fuente del reloj y los
 * iconos. Tras cerrar una app propia, fr1 puede llevar aun la barra de la app (el reproductor
 * recibe de vuelta sus buferes con la imagen del shell) hasta que redibuja la suya: se usa la
 * ultima buena (si no, la barra del inicio salia negra ~0,6 s, revisor 12-11) */
static uint16_t sb_good[HM_SB_H * W]; static int sb_good_ok;
static const uint16_t *sb_source(void)
{
    int black = 0, n = 0;
    for (int y = 1; y < HM_SB_H; y += 4) for (int x = 2; x < W; x += 6) { uint16_t q = fr1[y * W + x]; n++; if (q < 0x0841) black++; }
    if (black * 100 >= n * 80 && has_statusbar(fr1)) { memcpy(sb_good, fr1, sizeof sb_good); sb_good_ok = 1; return fr1; }      /* (and not the black top of a page without it) */
    return sb_good_ok ? sb_good : fr1;
}
static int sb_noclock;                                       /* 1: without its little clock (the lock screen has the big one: lock_ui.inc.c) */
/* t: the player's bar. The clock is what comes first from the left, up to the first wide gap: the columns it takes, 0 if there is none */
static int sb_clock_w(const uint16_t *t)
{
    for (int x = 0, last = -1; x < W / 2; x++) {
        int on = 0; for (int y = 4; y < HM_SB_H - 2 && !on; y++) on = (t[y * W + x] >> 5 & 63) > 12;
        if (on) last = x; else if (last >= 0 && x - last >= 12) return last + 3;
    }
    return 0;
}
static void sb_clock_off(uint16_t *t) { const size_t w = (size_t)sb_clock_w(t); for (int y = 0; w && y < HM_SB_H; y++) memset(t + y * W, 0, w * 2); }
static struct { uint16_t bg[HM_SB_H * W]; uint32_t h; int ink; } sb_last;      /* what is behind the icons of the last bar that was made here, what that bar hashes to and how much of it is icons (window.inc.c) */
static void compose_statusbar_on(uint16_t *dst, const uint16_t *bg)
{
    if (bg != dst) memcpy(dst, bg, HM_SB_H * W * 2);
    static uint16_t sb_tmp[HM_SB_H * W];                     /* the bar + the headphone battery (buds.inc.c) */
    sb_last.ink = 0;
    memcpy(sb_tmp, sb_source(), sizeof sb_tmp); if (sb_noclock) sb_clock_off(sb_tmp); buds_sb_draw(sb_tmp);
    const uint16_t *src = sb_tmp;
    for (int y = 0; y < HM_SB_H; y++) {
        uint16_t *d = dst + y * W; const uint16_t *s = src + y * W;
        int k = 22 + y * 10 / 30;
        for (int x = 0; x < W; x++) {
            uint16_t p = s[x];
            unsigned r = p >> 11, g = (p >> 5) & 63, b = p & 31;
            unsigned a = r * 2 > g ? r * 2 : g; if (b * 2 > a) a = b * 2;
            uint16_t bg = sb_last.bg[y * W + x] = dim565(d[x], k);
            if (!a) { d[x] = bg; continue; }
            unsigned na = 63 - a; sb_last.ink++;
            unsigned br = (bg >> 11) * na / 63 + r, bgc = ((bg >> 5) & 63) * na / 63 + g, bb = (bg & 31) * na / 63 + b;
            if (br > 31) br = 31; if (bgc > 63) bgc = 63; if (bb > 31) bb = 31;
            d[x] = (uint16_t)(br << 11 | bgc << 5 | bb);
        }
    }
    sb_last.h = sbl_hash(dst);
}

static void render_launcher(uint16_t *dst, double t)
{
    /* fondo a pantalla completa y barra de estado TRANSPARENTE: la del reproductor es negra
     * opaca con iconos/texto encima, asi que su brillo es la cobertura (alfa premultiplicado):
     * resultado = fondo * (1 - a) + pixel. La franja se oscurece un poco para leerse siempre. */
    const int sc = (int)floorf(V.scroll + .5f), top_shift = V.edit ? 22 : 0;
    if (rl_mode != 2) {
        memcpy(dst + HM_SB_H * W, wall + HM_SB_H * W, (H - HM_SB_H) * W * 2);
        compose_statusbar(dst);
        float e = hi_live ? hi_jig.x : V.edit;                  /* the buttons of the edit mode come down and fade in */
        if (e > .02f) {
            int al = e >= 1 ? 255 : (int)(255 * e), y = 34 - (int)(14 * (1 - e));
            draw_pill(dst, 12, y, &pill_cfg, pill_cfg.w + 30, al);
            draw_pill(dst, W - 12 - pill_done.w - 34, y, &pill_done, pill_done.w + 34, al);
        }
    }
    /* pagina de widgets (izquierda de la primera). Desactivada en Ajustes: no existe; el rebote
     * del borde solo deja ver el fondo, sin dibujar ni cargar nada de los widgets */
    if (sc < 0 && rl_mode != 2 && wg_page_enabled()) widgets_draw(dst, -W - sc);
    /* what is up from the screen, or on a long way, goes over the rest */
    struct { int a, label; float x, y; } up[8]; int nu = 0;
    #define ICON(a_, x_, y_, l_) do { const struct hicon *h_ = &hi[a_]; \
        if (hi_live && nu < 8 && (h_->k.x > 1.004f || fabsf(h_->x.x) + fabsf(h_->y.x) > L.icon * 1.6f)) { up[nu].a = a_; up[nu].x = x_; up[nu].y = y_; up[nu++].label = l_; } \
        else draw_app_at(dst, a_, x_, y_, l_, t); } while (0)
    /* paginas visibles (una mas a la izquierda mientras algo viene de ella) */
    int p0 = (int)floorf((float)sc / W);
    for (int p = p0 - (hi_live && hi_busy); p <= p0 + 1; p++) {
        if (p < 0 || p >= L.npages) continue;
        int ox = p * W - sc, n = L.pn[p], slot = 0;
        for (int i = 0; i <= n; i++) {
            /* hueco donde caeria la app arrastrada */
            if (V.drag_app >= 0 && V.drag_dock < 0 && p == V.drag_slot_page && slot == V.drag_slot) slot++;
            if (i == n) break;
            int a = L.page[p][i];
            if (a == V.drag_app) continue;
            int x, y; cell_xy(slot, &x, &y); y += top_shift;
            if (hi_live) hi_put(a, HZ_PAGE, p * W + x, y);
            if (rl_mode != 1) ICON(a, x + ox, y, 1);
            slot++;
        }
    }
    /* puntos de pagina */
    if (L.npages > 1 && L.dots && rl_mode != 2 && sc > -W / 2) {
        int tot = L.npages * 12 - 6, x0 = (W - tot) / 2;
        float cur = V.scroll / W;
        for (int p = 0; p < L.npages; p++) {
            float d = fabsf(cur - p); if (d > 1) d = 1;
            fill_circle(dst, x0 + p * 12 + 3, DOTS_Y, 3.2f, 0xFFFF, (int)(255 - 150 * d));
        }
    }
    /* dock */
    /* el dock se va con la primera pagina hacia los widgets; sin pagina de widgets, el
     * desplazamiento es solo el rebote del borde y el dock se queda quieto (iOS; revisor 12-11) */
    int dkx = sc < 0 && wg_page_enabled() ? -sc : 0;
    if (dkx < W) {
        int n = L.dn, slot = 0, total = n + (V.drag_app >= 0 && V.drag_dock >= 0 ? 1 : 0);
        for (int i = 0; i < n; i++) if (L.dock[i] == V.drag_app) total--;
        float dw = dock_width(total);
        if (hi_live) { if (hi_dock.w <= 0) hi_dock = spr_make(dw, dw, .44f, .70f); hi_dock.to = dw; dw = hi_dock.x; }
        if (rl_mode != 2 && L.dockbg) dock_draw(dst, dw, dkx);
        for (int i = 0; i <= n; i++) {
            if (V.drag_app >= 0 && V.drag_dock >= 0 && slot == V.drag_dock) slot++;
            if (i == n) break;
            int a = L.dock[i]; if (a == V.drag_app) continue;
            int x, y; dock_xy(slot, total, &x, &y);
            if (hi_live) hi_put(a, HZ_DOCK, x, y);
            if (rl_mode != 1) ICON(a, x + dkx, y, 0);
            slot++;
        }
    }
    #undef ICON
    if (rl_mode != 1) {
        for (int i = 0; i < nu; i++) draw_app_at(dst, up[i].a, up[i].x, up[i].y, up[i].label, t);
        if (V.drag_app >= 0) {                                   /* app arrastrada: con el dedo, sobre todo */
            float x = V.drag_x - L.icon / 2.f, y = V.drag_y - L.icon / 2.f;
            if (hi_live) hi_put(V.drag_app, HZ_FREE, x, y);
            draw_app_at(dst, V.drag_app, x, y, 0, t);
        }
    }
    /* flecha de musica (en modo captura la libreria no pone capas) */
    if (music_on && G.chevron && !V.edit && rl_mode != 2) blend_sprite(dst, &spr_chev, (W - spr_chev.w) / 2, CHEV_Y);
}

/* Imagen "limpia" del launcher (sin aviso de volumen) en img_cache_home: el aviso y la
 * barra de estado se actualizan despues copiando y presentando solo sus filas. */
static int lclean_ok;
static int edit_bg_ok;          /* fondo guardado mientras los iconos se mueven (invalidado al cambiar el inicio) */
static void launcher_present(void)
{
    static double acc_r, acc_p; static int nfr; static double t_last;
    double t0 = now_ms(), t1;
    hi_step(t0);
    /* icons in motion over a home that is still: the background once (img_app), and only the icons every frame */
    static uint32_t edit_bg_cap; int moving = V.edit || hi_busy, bg = 0;
    if (moving && !hs.on && !widgets_on && V.scroll == cur_page * W && !hud_active && hi_jig.x == hi_jig.to && hi_dock.w > 0 && hi_dock.x == hi_dock.to) {
        int dn = L.dn + (V.drag_app >= 0 && V.drag_dock >= 0); for (int i = 0; i < L.dn; i++) dn -= L.dock[i] == V.drag_app;
        bg = dock_width(dn) == (int)hi_dock.to;                  /* the dock is about to change: not still */
    }
    hi_live = 1;
    if (bg) {
        static int was_edit;
        if (!edit_bg_ok || edit_bg_cap != st->cap_frames || was_edit != V.edit) {
            rl_mode = 1; render_launcher(img_app, t0); rl_mode = 0;
            edit_bg_ok = 1; edit_bg_cap = st->cap_frames; was_edit = V.edit;
        }
        memcpy(fr0, img_app, HM_FRAME_BYTES);
        rl_mode = 2; render_launcher(fr0, t0); rl_mode = 0;
        lclean_ok = 0;
        hi_live = 0; t1 = now_ms(); present();
    } else {
        edit_bg_ok = 0;
        render_launcher(img_cache_home, t0); have_cache_home = 1; lclean_ok = 1; hi_live = 0;
        memcpy(fr0, img_cache_home, HM_FRAME_BYTES);
        if (hud_active && !sp_on) hud_overlay(fr0);              /* (con un aviso encima la pone el) */
        /* widgets: si solo cambiaron unas tarjetas (datos nuevos) y lo ultimo presentado fue esta
         * misma pagina, se presentan solo sus filas */
        static uint32_t lp_presents;
        if (wg_part_y1 > wg_part_y0 && widgets_on && V.scroll == -W && !hs.on && !hud_active && st->presents == lp_presents) { dirty_y0 = wg_part_y0; dirty_y1 = wg_part_y1; }
        wg_part_y0 = wg_part_y1 = 0;
        t1 = now_ms();
        /* the pill is already in fr0: present()'s hook must not blend it a second time (one darker
         * pill frame per volume key on the home screen, the "pill flickering by itself") */
        { int hi_ = hud_in; hud_in = 1; present(); hud_in = hi_; }
        lp_presents = st->presents;
    }
    double t2 = now_ms();
    /* perfil: cada ~3 s con animacion continua, tiempo medio de dibujo y de presentacion */
    acc_r += t1 - t0; acc_p += t2 - t1; nfr++;
    if (t2 - t_last > 3000) { if (nfr > 20) lg("perfil launcher%s: %d fot, dibujo %.1f ms, presentar %.1f ms", bg ? " (iconos)" : "", nfr, acc_r / nfr, acc_p / nfr); acc_r = acc_p = 0; nfr = 0; t_last = t2; }
}
static void launcher_present_hud(void)
{
    if (!lclean_ok || home_anim() || V.drag_app >= 0) { launcher_present(); return; }
    int y0 = vol_ui ? HUD_Y : VS_Y, h = vol_ui ? HUD_H : VS_H;   /* pildora de ByOS o dialogo de HiBy */
    memcpy(fr0 + y0 * W, img_cache_home + y0 * W, h * W * 2);
    if (hud_active) hud_overlay(fr0);
    { int hi = hud_in; hud_in = 1; present_rows(y0, y0 + h); hud_in = hi; }   /* drawn here, once */
}
static void launcher_statusbar(void)
{
    /* en la pagina de widgets la barra va sobre el fondo desenfocado: se recompone todo (si no,
     * la barra nitida del fondo normal aparecia sobre el oscurecido y no iban a la par) */
    if (!lclean_ok || V.scroll < 0 || home_anim()) { launcher_present(); return; }
    compose_statusbar(img_cache_home);
    memcpy(fr0, img_cache_home, HM_SB_H * W * 2);
    { int hi = hud_in; hud_in = 1; present_rows(0, HM_SB_H); hud_in = hi; }   /* the pill already in fr0 stays as is */
}

/* ------------------------------------------------------------------ entrar / salir */
static void launcher_enter_ex(int instant);
static void launcher_enter(void) { launcher_enter_ex(0); }
static void launcher_enter_ex(int instant)
{
    if (launcher_on || !launcher_enabled) return;
    stream_orig = 0;                             /* back home: out of Tidal/Qobuz */
    lang_sys_poll();
    st->ov_on = 0; ov_cur = 0;
    cmd('C');
    double t = now_ms();
    while (!st->capture && now_ms() - t < 200) msleep(2);
    if (!st->capture) return;
    memcpy(fr0, fr0_shm, HM_FRAME_BYTES);        /* la imagen congelada (inicio de fabrica) */
    launcher_on = 1; hi_reset();
    V.scroll = cur_page * W; V.pressed_app = -1; V.drag_app = V.lift_app = V.hidden_app = -1; V.edit = 0;
    if (instant) { lg("launcher activo (directo)"); if (instant < 2) { launcher_present(); mem_trim("inicio directo"); } return; }   /* 2: the caller draws the first picture (an app whose window shrinks), and that window is in one of the canvases that mem_trim gives back */
    /* fundido corto desde el inicio de fabrica */
    uint16_t *from = img_under, *to = img_sheet;          /* reutilizados: no hay hoja abierta */
    have_under = 0;
    memcpy(from, fr0, W * H * 2);
    render_launcher(to, now_ms());
    for (int s = 1; s <= 4; s++) {
        int a = s * 64; if (a > 255) a = 255;
        for (int i = 0; i < W * H; i++) {
            unsigned c = to[i], d = from[i], na = 255 - a;
            fr0[i] = (uint16_t)((((c >> 11) * a + (d >> 11) * na) / 255) << 11 | (((((c >> 5) & 63) * a + ((d >> 5) & 63) * na) / 255) << 5) | (((c & 31) * a + (d & 31) * na) / 255));
        }
        present();
    }
    launcher_present();
    lg("launcher activo");
    mem_trim("vuelta al inicio");               /* fundido y zoom: sus lienzos ya no hacen falta */
}

/* imagen del launcher para la libreria (sustituye al inicio de fabrica al volver):
 * filas 0-29 = fondo sin barra (la libreria compone encima la barra transparente) */
static uint16_t *home_shm;
static void home_publish(void)
{
    if (!home_shm || !have_cache_home) return;
    memcpy(home_shm + HM_SB_H * W, img_cache_home + HM_SB_H * W, (H - HM_SB_H) * W * 2);
    memcpy(home_shm, wall, HM_SB_H * W * 2);
}

/* home_publish dejando antes el inicio en su pagina de iconos: si se sale con la pagina de
 * widgets a la vista (Reproduciendo, panel -> reproductor, Musica -> biblioteca de HiBy), la
 * libreria seguia poniendo esa imagen cada vez que aparecia el inicio de fabrica, aunque la
 * pagina de widgets estuviera desactivada. */
static void launcher_park_publish(void)
{
    if (widgets_on || V.scroll != cur_page * W || !have_cache_home || hi_busy) {
        hi_reset(); widgets_on = 0; V.scroll = cur_page * W;
        int h = hud_active; hud_active = 0; V.pressed_app = -1; render_launcher(img_cache_home, now_ms()); hud_active = h;
        have_cache_home = 1;
    }
    home_publish();
}

static void launcher_leave(void)
{
    if (!launcher_on) return;
    hi_reset();
    if (widgets_on || V.scroll != cur_page * W) { widgets_on = 0; V.scroll = cur_page * W; }   /* el inicio vuelve a su pagina */
    { int h = hud_active; hud_active = 0; V.pressed_app = -1; render_launcher(img_cache_home, now_ms()); hud_active = h; }
    have_cache_home = 1;
    home_publish();
    launcher_on = 0; V.edit = 0; V.drag_app = V.lift_app = -1; V.pressed_app = -1;
    cmd('R');
    lg("launcher fuera");
}

static void mirror_save(void)
{
    if (access(MIRROR_DIR, F_OK)) return;
    float s = V.scroll; int e = V.edit, pa = V.pressed_app, da = V.drag_app, hd = V.hidden_app, mo = music_on, ha = hud_active;
    V.scroll = 0; V.edit = 0; V.pressed_app = -1; V.drag_app = V.hidden_app = -1; music_on = 0; hud_active = 0; hi_plain = 1;
    render_launcher(img_sheet, now_ms());
    V.scroll = s; V.edit = e; V.pressed_app = pa; V.drag_app = da; V.hidden_app = hd; music_on = mo; hud_active = ha; hi_plain = 0;
    have_under = 0;                                    /* img_sheet reutilizado */
#ifdef HM_MODEL_R1
    /* panel rows MIRROR_Y0..HM_PH of the frame scaled like the library does (see MIRROR_DIR) */
    unsigned char *rgbb = malloc((size_t)MIRROR_W * MIRROR_H * 3);
    if (!rgbb) return;
    {
        uint32_t row32[HM_PW / 2]; uint16_t row[HM_PW];      /* hm_up_line stores 32-bit words */
        for (int Y = MIRROR_Y0; Y < HM_PH; Y++) {
            hm_up_line((uint16_t *)row32, img_sheet, Y);
            memcpy(row, row32, sizeof row);
            unsigned char *o = rgbb + (size_t)(Y - MIRROR_Y0) * MIRROR_W * 3;
            for (int x = 0; x < MIRROR_W; x++) {
                uint16_t p = row[x];
                o[x * 3] = (uint8_t)((p >> 11) * 255 / 31); o[x * 3 + 1] = (uint8_t)(((p >> 5) & 63) * 255 / 63); o[x * 3 + 2] = (uint8_t)((p & 31) * 255 / 31);
            }
        }
    }
#else
    unsigned char *rgbb = malloc(W * (H - 30) * 3);
    if (!rgbb) return;
    for (int i = 0; i < W * (H - 30); i++) {
        uint16_t p = img_sheet[30 * W + i];
        rgbb[i * 3] = (uint8_t)((p >> 11) * 255 / 31); rgbb[i * 3 + 1] = (uint8_t)(((p >> 5) & 63) * 255 / 63); rgbb[i * 3 + 2] = (uint8_t)((p & 31) * 255 / 31);
    }
#endif
    /* sample the signature BEFORE the frame goes: drop_pages() really zeroes it since 5dae822 */
    int sig_pts[8][2]; uint16_t sig_px[8]; int sig_n = mirror_sig_sample(img_sheet, sig_pts, sig_px);
    drop_pages(img_sheet, sizeof img_sheet);   /* solo era el fotograma del espejo */
    stbi_write_png_compression_level = 3;
    int len = 0;
#ifdef HM_MODEL_R1
    unsigned char *png = stbi_write_png_to_mem(rgbb, MIRROR_W * 3, MIRROR_W, MIRROR_H, 3, &len);
#else
    unsigned char *png = stbi_write_png_to_mem(rgbb, W * 3, W, H - 30, 3, &len);
#endif
    free(rgbb);
    mirror_dirty = 0;
    if (!png) return;
    /* solo se escribe si cambio (la flash no se gasta en cada arranque) */
    int same = 0, f = open(MIRROR_PNG, O_RDONLY);
    if (f >= 0) {
        struct stat sb;
        if (!fstat(f, &sb) && sb.st_size == len) {
            unsigned char *old = malloc(len);
            if (old && read(f, old, len) == len && !memcmp(old, png, len)) same = 1;
            free(old);
        }
        close(f);
    }
    if (!same) {
        f = open(MIRROR_PNG ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (f >= 0 && write(f, png, len) == len && !fsync(f) && !close(f)) {
            rename(MIRROR_PNG ".tmp", MIRROR_PNG);
            mirror_sig_write(sig_pts, sig_px, sig_n);
            lg("espejo del inicio actualizado (se vera tras reiniciar)");
        } else if (f >= 0) close(f);
    } else if (access(ASSETS "/mirror.sig", F_OK) && access(ASSETS "/mirror.next.sig", F_OK)) mirror_sig_write(sig_pts, sig_px, sig_n);
    STBIW_FREE(png);
}
