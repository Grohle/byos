/* wavify.inc.c - Spotify on the HiBy (working name "Wavify"; see docs/research_spotify_client.md
 * for the name, the measurements and the go/no-go of each mode). SPOTIFY PREMIUM ONLY: playback
 * goes through librespot as a Spotify Connect speaker (the phone or computer picks "HiBy R3 II"
 * in its own Spotify app); browsing and importing your playlists use the Spotify Web API with the
 * user's own Client ID (owner decision 15-12; a built-in ByOS Client ID path is ready for later).
 *
 * STATUS: Phase 0 prototype. Only the drawing is here (SP_RENDER_ONLY, used by
 * tests/wavify_render.c to produce the mock-ups); the app is NOT wired into the launcher.
 * Wiring it is behind BYOS_WAVIFY (nothing includes this file otherwise) and waits for the
 * device checks of docs/research_spotify_client.md §8.
 *
 * Screens (sp_draw_*):
 *   connect   - ready as a Connect speaker ("open Spotify, pick HiBy R3 II")
 *   playing   - now playing on the HiBy, sent from another device (cover, title, progress, controls)
 *   lists     - your playlists (Web API) with Liked Songs first
 *   list      - one playlist: tracks, which ones are already in the HiBy library, Import
 *   imported  - result sheet of an import (.m3u of the matches + what is missing)
 *   link      - "Conectar con Spotify": QR for the companion app/Desktop + pairing PIN
 *   noclient  - no Client ID configured yet: what to do
 * Texts: es/en/fr here (sp_tr); the other 10 languages fall back to English until the app is
 * wired and its rows move to a src/lang/ table like the other apps. */

#define SP_BG      rgb(255, 255, 255)
#define SP_GROUP   rgb(242, 242, 247)        /* iOS grouped background */
#define SP_INK     rgb(0, 0, 0)
#define SP_SEC     rgb(138, 138, 142)
#define SP_SEP     rgb(216, 216, 220)
#define SP_BLUE    rgb(10, 108, 255)
#define SP_BLUE2   rgb(58, 166, 255)
#define SP_GREEN   rgb(52, 199, 89)
#define SP_NAVH    92                         /* status bar 30 + large title */

/* ---- texts (es, en, fr); key = Spanish */
static const char *const SP_TR[][3] = {
    { "Spotify Connect", "Spotify Connect", "Spotify Connect" },
    { "Listo para Spotify", "Ready for Spotify", "Prêt pour Spotify" },
    { "Abre Spotify en tu móvil u ordenador, toca el icono de dispositivos y elige «%s».", "Open Spotify on your phone or computer, tap the devices icon and choose “%s”.", "Ouvrez Spotify sur votre téléphone ou ordinateur, touchez l’icône des appareils et choisissez « %s »." },
    { "Necesita Spotify Premium. La música suena en el HiBy con su DAC.", "Requires Spotify Premium. The music plays on the HiBy through its DAC.", "Nécessite Spotify Premium. La musique est jouée par le DAC du HiBy." },
    { "Dispositivos", "Devices", "Appareils" },
    { "Este dispositivo", "This device", "Cet appareil" },
    { "Reproduciendo en el HiBy", "Playing on the HiBy", "Lecture sur le HiBy" },
    { "Desde %s", "From %s", "Depuis %s" },
    { "Tus listas", "Your Playlists", "Vos playlists" },
    { "Canciones que te gustan", "Liked Songs", "Titres likés" },
    { "%d canciones", "%d songs", "%d titres" },
    { "Importar a la biblioteca", "Import to Library", "Importer dans la bibliothèque" },
    { "En tu HiBy", "On your HiBy", "Sur votre HiBy" },
    { "No está en el HiBy", "Not on the HiBy", "Pas sur le HiBy" },
    { "%d de %d ya están en tu HiBy", "%d of %d are already on your HiBy", "%d sur %d sont déjà sur votre HiBy" },
    { "Lista importada", "Playlist Imported", "Playlist importée" },
    { "«%s» está en Música › Listas con las %d canciones que tienes. Las otras %d se guardan aparte para buscarlas después.",
      "“%s” is in Music › Playlists with the %d songs you have. The other %d are kept aside to look for later.",
      "« %s » est dans Musique › Playlists avec les %d titres que vous avez. Les %d autres sont gardés à part pour plus tard." },
    { "Abrir en Música", "Open in Music", "Ouvrir dans Musique" },
    { "Listo", "Done", "OK" },
    { "Conectar con Spotify", "Connect to Spotify", "Se connecter à Spotify" },
    { "Escanea el código con el móvil que tiene la app ByOS, o abre ByOS Desktop › Spotify › Vincular HiBy.",
      "Scan the code with the phone that has the ByOS app, or open ByOS Desktop › Spotify › Link HiBy.",
      "Scannez le code avec le téléphone qui a l’app ByOS, ou ouvrez ByOS Desktop › Spotify › Lier le HiBy." },
    { "Código de vinculación", "Pairing code", "Code d’association" },
    { "Esperando al móvil…", "Waiting for the phone…", "En attente du téléphone…" },
    { "Tu contraseña nunca pasa por el HiBy.", "Your password never goes through the HiBy.", "Votre mot de passe ne passe jamais par le HiBy." },
    { "Falta el Client ID de Spotify", "Spotify Client ID Missing", "Client ID Spotify manquant" },
    { "Para ver tus listas, ByOS usa tu propia app de desarrollador de Spotify (gratis, 2 minutos):",
      "To see your playlists, ByOS uses your own Spotify developer app (free, 2 minutes):",
      "Pour voir vos playlists, ByOS utilise votre propre app développeur Spotify (gratuit, 2 minutes) :" },
    { "1. Entra en developer.spotify.com › Dashboard › Crear app.", "1. Go to developer.spotify.com › Dashboard › Create app.", "1. Allez sur developer.spotify.com › Dashboard › Créer une app." },
    { "2. Copia su Client ID.", "2. Copy its Client ID.", "2. Copiez son Client ID." },
    { "3. Pégalo en ByOS Desktop o en la app Android › Spotify.", "3. Paste it in ByOS Desktop or the Android app › Spotify.", "3. Collez-le dans ByOS Desktop ou l’app Android › Spotify." },
    { "Spotify Connect funciona sin esto.", "Spotify Connect works without this.", "Spotify Connect fonctionne sans cela." },
};
static const char *sp_tr(const char *k)
{
    int c = ui_lang == LANG_ES ? 0 : ui_lang == LANG_FR ? 2 : 1;
    for (unsigned i = 0; i < sizeof SP_TR / sizeof *SP_TR; i++) if (!strcmp(SP_TR[i][0], k)) return SP_TR[i][c];
    return k;
}

/* ---- data the screens show (filled by the app from librespot's events and the Web API) */
struct sp_track { const char *title, *artist, *album; int dur_ms, local; int cover; };
struct sp_list { const char *name, *owner; int n, cover, liked; };
/* covers: the app keeps 128x128 RGB565 images; the mock-ups pass generated ones */
static const uint16_t *(*sp_cover)(int id);

/* ---- small pieces */
static int sp_tw(const char *s, int size) { return tw_n(s, size, -1); }
static void sp_text(uint16_t *d, int x, int base, const char *s, int size, uint16_t col, int maxw) { draw_text(d, x, base, s, size, col, maxw, 0, H); }
static void sp_center(uint16_t *d, int cx, int base, const char *s, int size, uint16_t col, int maxw)
{
    int w = sp_tw(s, size); if (maxw > 0 && w > maxw) w = maxw;
    sp_text(d, cx - w / 2, base, s, size, col, maxw);
}
static void sp_fill(uint16_t *d, int y0, int y1, uint16_t c) { for (int y = y0 < 0 ? 0 : y0; y < y1 && y < H; y++) for (int x = 0; x < W; x++) d[y * W + x] = c; }
static void sp_hline(uint16_t *d, int x0, int x1, int y, uint16_t c) { if (y < 0 || y >= H) return; for (int x = x0; x < x1 && x < W; x++) d[y * W + x] = c; }
/* wrapped paragraph (Latin languages only in this prototype): returns the next baseline */
static int sp_para(uint16_t *d, int x, int base, const char *s, int size, uint16_t col, int maxw, int lh, int center)
{
    char line[256]; int n = 0; const char *p = s;
    while (*p) {
        const char *wend = p; while (*wend && *wend != ' ') wend++;
        char test[256]; int tl = snprintf(test, sizeof test, "%.*s%s%.*s", n, line, n ? " " : "", (int)(wend - p), p);
        if (n && sp_tw(test, size) > maxw) {
            line[n] = 0; if (center) sp_center(d, x + maxw / 2, base, line, size, col, maxw); else sp_text(d, x, base, line, size, col, maxw);
            base += lh; n = snprintf(line, sizeof line, "%.*s", (int)(wend - p), p);
        } else { memcpy(line, test, (size_t)tl + 1); n = tl; }
        p = *wend ? wend + 1 : wend;
    }
    if (n) { line[n] = 0; if (center) sp_center(d, x + maxw / 2, base, line, size, col, maxw); else sp_text(d, x, base, line, size, col, maxw); base += lh; }
    return base;
}
static void sp_cover_at(uint16_t *d, int id, int x, int y, int s, float r)
{
    const uint16_t *c = sp_cover ? sp_cover(id) : 0;
    if (!c) { fill_rrect(d, x, y, s, s, r, rgb(229, 229, 234), 255); return; }
    for (int yy = 0; yy < s; yy++) for (int xx = 0; xx < s; xx++) {
        float cx = xx < r ? r - xx - .5f : xx >= s - r ? xx - (s - r) + .5f : 0, cy = yy < r ? r - yy - .5f : yy >= s - r ? yy - (s - r) + .5f : 0;
        if (cx > 0 && cy > 0 && cx * cx + cy * cy > r * r) continue;
        int X = x + xx, Y = y + yy; if (X < 0 || X >= W || Y < 0 || Y >= H) continue;
        d[Y * W + X] = c[(yy * 128 / s) * 128 + xx * 128 / s];
    }
}
/* the three waves of the app icon, as a glyph (no image needed) */
static void sp_waves(uint16_t *d, float x0, float y0, float w, float amp, float th, uint16_t col)
{
    for (int k = 0; k < 3; k++) {
        float y = y0 + k * th * 2.1f, a = amp * (1 - .17f * k), t = th * (1 - .17f * k), ph = .2f + .9f * k;
        for (float x = 0; x <= w; x += .7f)
            fill_circle(d, x0 + x, y + a * sinf(x / w * 2 * 3.14159f * 1.25f + ph), t / 2, col, 255);
    }
}
static void sp_large_title(uint16_t *d, const char *t, const char *back)
{
    if (back) {   /* iOS back chevron + previous title */
        for (int i = 0; i < 9; i++) { fill_circle(d, 18 + i * .55f, 46 - i, 1.3f, SP_BLUE, 255); fill_circle(d, 18 + i * .55f, 46 + i, 1.3f, SP_BLUE, 255); }
        sp_text(d, 28, 52, back, 16, SP_BLUE, 140);
    }
    sp_text(d, 16, 84, t, 28, SP_INK, W - 32);
}
static void sp_button(uint16_t *d, int x, int y, int w, int h, const char *t, int filled)
{
    if (filled) fill_rrect(d, x, y, w, h, h / 2.f, SP_BLUE, 255);
    else fill_rrect(d, x, y, w, h, h / 2.f, rgb(229, 238, 255), 255);
    sp_center(d, x + w / 2, y + h / 2 + 6, t, 16, filled ? 0xFFFF : SP_BLUE, w - 20);
}
static void sp_sheet(uint16_t *d, int y0)
{
    for (int i = 0; i < W * H; i++) { uint16_t p = d[i]; d[i] = (uint16_t)(((p >> 11) * 5 / 8) << 11 | ((((p >> 5) & 63) * 5 / 8) << 5) | ((p & 31) * 5 / 8)); }
    fill_rrect(d, 0, y0, W, H - y0 + 30, 14, SP_BG, 255);
    fill_rrect(d, W / 2 - 18, y0 + 6, 36, 5, 2.5f, rgb(200, 200, 204), 255);
}
static void sp_tri(uint16_t *d, float x0, float cy, float w, float half, int dir, uint16_t col)
{
    for (int i = 0; i < (int)w; i++) { float hh = half * (1 - (i + .5f) / w); int X = (int)(dir > 0 ? x0 + i : x0 - i);
        for (int y = (int)(cy - hh); y <= (int)(cy + hh); y++) if (X >= 0 && X < W && y >= 0 && y < H) d[y * W + X] = col; }
}
static void sp_seg(uint16_t *d, float xa, float ya, float xb, float yb, float r, uint16_t col)
{
    float L = sqrtf((xb - xa) * (xb - xa) + (yb - ya) * (yb - ya)); int n = (int)(L * 2) + 1;
    for (int i = 0; i <= n; i++) fill_circle(d, xa + (xb - xa) * i / n, ya + (yb - ya) * i / n, r, col, 255);
}
static void sp_check(uint16_t *d, float cx, float cy, float s, uint16_t col)   /* checkmark, s = half width */
{
    sp_seg(d, cx - s, cy, cx - s * .3f, cy + s * .7f, s * .16f, col);
    sp_seg(d, cx - s * .3f, cy + s * .7f, cx + s, cy - s * .65f, s * .16f, col);
}
static void sp_mmss(char *b, int n, int ms) { int s = ms / 1000; snprintf(b, (size_t)n, "%d:%02d", s / 60, s % 60); }

/* ---- screens */
static void sp_draw_connect(uint16_t *d, const char *devname)
{
    sp_fill(d, 30, H, SP_BG);
    sp_large_title(d, sp_tr("Spotify Connect"), 0);
    /* hero: the HiBy as a speaker, waves coming out of it */
    fill_rrect(d, 112, 104, 52, 84, 12, rgb(28, 28, 32), 255);       /* R3 II body */
    fill_rrect(d, 116, 110, 44, 60, 6, rgb(70, 140, 255), 255);       /* screen */
    sp_waves(d, 124, 128, 28, 3, 4, 0xFFFF);
    fill_rrect(d, 164, 124, 3, 14, 1.5f, rgb(60, 60, 66), 255);       /* side buttons */
    fill_rrect(d, 164, 142, 3, 10, 1.5f, rgb(60, 60, 66), 255);
    for (int k = 0; k < 3; k++) {                                     /* sound going out, right */
        float r = 20 + k * 13; for (float a = -.7f; a <= .7f; a += .02f) fill_circle(d, 176 + r * cosf(a), 146 + r * sinf(a), 2.2f - k * .3f, SP_BLUE, 255 - k * 60);
    }
    sp_center(d, W / 2, 224, sp_tr("Listo para Spotify"), 22, SP_INK, W - 40);
    char b[300]; snprintf(b, sizeof b, sp_tr("Abre Spotify en tu móvil u ordenador, toca el icono de dispositivos y elige «%s»."), devname);
    int y = sp_para(d, 28, 252, b, 15, SP_SEC, W - 56, 20, 1);
    /* what the phone shows: a mini device picker */
    y += 2;
    fill_rrect(d, 24, y, W - 48, 100, 14, SP_GROUP, 255);
    sp_text(d, 40, y + 24, sp_tr("Dispositivos"), 13, SP_SEC, 200);
    sp_text(d, 40, y + 52, sp_tr("Este dispositivo"), 15, SP_INK, 200);
    sp_hline(d, 40, W - 40, y + 64, SP_SEP);
    fill_rrect(d, 40, y + 74, 20, 20, 5, SP_BLUE, 255); sp_waves(d, 44, y + 80, 12, 1.4f, 2, 0xFFFF);
    sp_text(d, 68, y + 90, devname, 15, SP_BLUE, 200);
    sp_check(d, W - 50, y + 84, 6, SP_BLUE);
    sp_para(d, 28, H - 28, sp_tr("Necesita Spotify Premium. La música suena en el HiBy con su DAC."), 12, SP_SEC, W - 56, 16, 1);
}
static void sp_draw_playing(uint16_t *d, const struct sp_track *t, int pos_ms, int playing, const char *from, int tint)
{
    /* background: the cover's colour, darkened, like iOS Now Playing */
    int r = tint >> 16 & 255, g = tint >> 8 & 255, b = tint & 255;
    for (int y = 30; y < H; y++) { float k = .55f - .35f * (y - 30) / (float)(H - 30); uint16_t c = rgb((int)(r * k), (int)(g * k), (int)(b * k)); for (int x = 0; x < W; x++) d[y * W + x] = c; }
    /* "playing on the HiBy" pill */
    char pill[96]; snprintf(pill, sizeof pill, "%s", sp_tr("Reproduciendo en el HiBy"));
    int pw = sp_tw(pill, 12) + 36; fill_rrect(d, (W - pw) / 2, 40, pw, 24, 12, 0xFFFF, 40);
    sp_waves(d, (W - pw) / 2 + 10, 48, 12, 1.3f, 2, SP_BLUE2);
    sp_text(d, (W - pw) / 2 + 28, 57, pill, 12, 0xFFFF, pw - 32);
    sp_cover_at(d, t->cover, 40, YM(76), 240, 12);
    sp_text(d, 28, YB(352), t->title, 21, 0xFFFF, W - 56);
    sp_text(d, 28, YB(375), t->artist, 16, rgb(220, 220, 226), W - 56);
    /* progress */
    int bx = 28, bw = W - 56, fp = t->dur_ms ? (int)((long long)pos_ms * bw / t->dur_ms) : 0;
    fill_rrect(d, bx, YB(392), bw, 5, 2.5f, 0xFFFF, 70); fill_rrect(d, bx, YB(392), fp < 5 ? 5 : fp, 5, 2.5f, 0xFFFF, 235);
    char a[16], c[16]; sp_mmss(a, sizeof a, pos_ms); sp_mmss(c + 1, sizeof c - 1, t->dur_ms - pos_ms); c[0] = '-';
    sp_text(d, bx, YB(414), a, 11, rgb(220, 220, 226), 60); sp_text(d, bx + bw - sp_tw(c, 11), YB(414), c, 11, rgb(220, 220, 226), 60);
    /* controls */
    int cy = YB(442);
    if (playing) { fill_rrect(d, W / 2 - 11, cy - 15, 8, 30, 2.5f, 0xFFFF, 255); fill_rrect(d, W / 2 + 3, cy - 15, 8, 30, 2.5f, 0xFFFF, 255); }
    else sp_tri(d, W / 2 - 10, cy, 26, 15, 1, 0xFFFF);
    sp_tri(d, W / 2 - 64, cy, 13, 10, -1, 0xFFFF); sp_tri(d, W / 2 - 51, cy, 13, 10, -1, 0xFFFF);
    sp_tri(d, W / 2 + 51, cy, 13, 10, 1, 0xFFFF); sp_tri(d, W / 2 + 64, cy, 13, 10, 1, 0xFFFF);
    char f[96]; snprintf(f, sizeof f, sp_tr("Desde %s"), from);
    sp_center(d, W / 2, H - 8, f, 11, rgb(200, 200, 206), W - 40);
}
static void sp_row_list(uint16_t *d, int y, const struct sp_list *l)
{
    if (l->liked) {    /* Liked Songs: blue gradient tile with a heart */
        for (int yy = 0; yy < 52; yy++) for (int xx = 0; xx < 52; xx++) { float k = (xx + yy) / 104.f; d[(y + yy) * W + 16 + xx] = rgb((int)(40 + 30 * k), (int)(90 + 60 * k), 255); }
        fill_circle(d, 36, y + 22, 7, 0xFFFF, 255); fill_circle(d, 48, y + 22, 7, 0xFFFF, 255); sp_tri(d, 29, y + 25, 1, 1, 1, 0xFFFF);
        for (int i = 0; i < 12; i++) for (int x = 29 + i; x <= 55 - i; x++) if (x >= 0) d[(y + 25 + i) * W + x] = 0xFFFF;
    } else sp_cover_at(d, l->cover, 16, y, 52, 6);
    sp_text(d, 80, y + 22, l->name, 16, SP_INK, W - 96);
    char b[64]; snprintf(b, sizeof b, sp_tr("%d canciones"), l->n);
    char s[160]; snprintf(s, sizeof s, "%s · %s", b, l->owner); sp_text(d, 80, y + 42, s, 13, SP_SEC, W - 96);
    sp_hline(d, 80, W, y + 59, SP_SEP);
}
static void sp_draw_lists(uint16_t *d, const struct sp_list *ls, int n)
{
    sp_fill(d, 30, H, SP_BG);
    sp_large_title(d, sp_tr("Tus listas"), 0);
    for (int i = 0; i < n && 104 + i * 60 < H; i++) sp_row_list(d, 104 + i * 60, &ls[i]);
}
static void sp_draw_list(uint16_t *d, const struct sp_list *l, const struct sp_track *t, int n)
{
    sp_fill(d, 30, H, SP_BG);
    sp_large_title(d, "", sp_tr("Tus listas"));
    sp_cover_at(d, l->cover, 16, 66, 84, 10);
    sp_text(d, 112, 92, l->name, 20, SP_INK, W - 128);
    int have = 0; for (int i = 0; i < n; i++) have += t[i].local;
    char b[96]; snprintf(b, sizeof b, sp_tr("%d de %d ya están en tu HiBy"), have, n);
    sp_text(d, 112, 114, b, 13, SP_SEC, W - 128);
    sp_button(d, 112, 124, W - 128, 30, sp_tr("Importar a la biblioteca"), 1);
    int y = 170;
    for (int i = 0; i < n && y + 50 < H; i++, y += 52) {
        sp_text(d, 16, y + 20, t[i].title, 15, t[i].local ? SP_INK : SP_SEC, W - 80);
        sp_text(d, 16, y + 38, t[i].artist, 12, SP_SEC, W - 80);
        if (t[i].local) { fill_circle(d, W - 28, y + 24, 9, SP_GREEN, 255); sp_check(d, W - 28, y + 24, 4.6f, 0xFFFF); }
        else { for (float a = 0; a < 6.3f; a += .05f) fill_circle(d, W - 28 + 9 * cosf(a), y + 24 + 9 * sinf(a), .9f, SP_SEP, 255); }
        sp_hline(d, 16, W, y + 49, SP_SEP);
    }
}
static void sp_draw_imported(uint16_t *d, const char *name, int found, int total)
{
    sp_sheet(d, 190);
    fill_circle(d, W / 2, 236, 24, SP_GREEN, 255);
    sp_check(d, W / 2, 236, 12, 0xFFFF);
    sp_center(d, W / 2, 286, sp_tr("Lista importada"), 20, SP_INK, W - 40);
    char b[400]; snprintf(b, sizeof b, sp_tr("«%s» está en Música › Listas con las %d canciones que tienes. Las otras %d se guardan aparte para buscarlas después."), name, found, total - found);
    int y = sp_para(d, 28, 312, b, 14, SP_SEC, W - 56, 19, 1);
    (void)y;
    sp_button(d, 24, H - 100, W - 48, 40, sp_tr("Abrir en Música"), 1);
    sp_button(d, 24, H - 52, W - 48, 40, sp_tr("Listo"), 0);
}
static void sp_draw_link(uint16_t *d, const char *payload, const char *pin, int waiting)
{
    sp_sheet(d, 44);
    sp_center(d, W / 2, 86, sp_tr("Conectar con Spotify"), 20, SP_INK, W - 40);
    int y = sp_para(d, 28, 110, sp_tr("Escanea el código con el móvil que tiene la app ByOS, o abre ByOS Desktop › Spotify › Vincular HiBy."), 13, SP_SEC, W - 56, 18, 1);
    static struct qr q; int ok = qr_encode(payload, (int)strlen(payload), &q, -1) != 0;
    int sz = 168, x0 = (W - sz) / 2, y0 = y + 4;
    fill_rrect(d, x0 - 10, y0 - 10, sz + 20, sz + 20, 12, 0xFFFF, 255);
    if (ok) { int m = sz / q.n, off = (sz - m * q.n) / 2;
        for (int yy = 0; yy < q.n; yy++) for (int xx = 0; xx < q.n; xx++) if (q.m[yy][xx])
            for (int a = 0; a < m; a++) for (int b2 = 0; b2 < m; b2++) d[(y0 + off + yy * m + a) * W + x0 + off + xx * m + b2] = 0; }
    y = y0 + sz + 34;
    sp_center(d, W / 2, y, sp_tr("Código de vinculación"), 12, SP_SEC, W - 40);
    char sp[32]; snprintf(sp, sizeof sp, "%.3s %.3s", pin, pin + 3);
    sp_center(d, W / 2, y + 32, sp, 28, SP_INK, W - 40);
    if (waiting) {
        for (int k = 0; k < 8; k++) { float a = k * .785f; fill_circle(d, W / 2 - 74 + 6 * cosf(a), y + 58 + 6 * sinf(a), 1.6f, SP_SEC, 60 + k * 24); }
        sp_text(d, W / 2 - 62, y + 63, sp_tr("Esperando al móvil…"), 14, SP_SEC, 160);
    }
    sp_center(d, W / 2, H - 14, sp_tr("Tu contraseña nunca pasa por el HiBy."), 11, SP_SEC, W - 40);
}
static void sp_draw_noclient(uint16_t *d)
{
    sp_fill(d, 30, H, SP_GROUP);
    sp_large_title(d, sp_tr("Tus listas"), 0);
    fill_rrect(d, 16, 104, W - 32, 318, 14, SP_BG, 255);
    fill_circle(d, W / 2, 140, 20, rgb(255, 159, 10), 255);
    fill_rrect(d, W / 2 - 2, 128, 4, 15, 2, 0xFFFF, 255); fill_circle(d, W / 2, 149, 2.4f, 0xFFFF, 255);
    sp_center(d, W / 2, 186, sp_tr("Falta el Client ID de Spotify"), 17, SP_INK, W - 56);
    int y = sp_para(d, 32, 210, sp_tr("Para ver tus listas, ByOS usa tu propia app de desarrollador de Spotify (gratis, 2 minutos):"), 13, SP_SEC, W - 64, 18, 0);
    y += 6;
    y = sp_para(d, 32, y, sp_tr("1. Entra en developer.spotify.com › Dashboard › Crear app."), 13, SP_INK, W - 64, 18, 0) + 4;
    y = sp_para(d, 32, y, sp_tr("2. Copia su Client ID."), 13, SP_INK, W - 64, 18, 0) + 4;
    y = sp_para(d, 32, y, sp_tr("3. Pégalo en ByOS Desktop o en la app Android › Spotify."), 13, SP_INK, W - 64, 18, 0);
    sp_button(d, 32, 372, W - 64, 36, sp_tr("Spotify Connect"), 0);
    sp_center(d, W / 2, 448, sp_tr("Spotify Connect funciona sin esto."), 12, SP_SEC, W - 40);
}
