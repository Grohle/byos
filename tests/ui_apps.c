/* ui_apps.c - what tests/ui_apps.sh adds to the simulator (tests/ui_sim.c) so that the apps that live from the network have lists to scroll.
 * Nothing goes out: compiled with -DAPPS_NET this file is a program that stands for hibynet and answers from /sim/net (tests/ui_apps.py).
 * Without it, it is copied into ui_sim.c: the shell may start that program (and no other), the card is seen as mounted, and an app of the
 * store finds a virtual touch panel that is only a file (its window opens as far as its first picture). */
#ifndef APPS_NET
static int apps_spawn(pid_t *p, const char *f, const posix_spawn_file_actions_t *a, const posix_spawnattr_t *b, char *const c[], char *const d[])
{
    return strstr(f, "/hibynet") && !access(f, X_OK) ? posix_spawn(p, f, a, b, c, d) : 1;
}
#define posix_spawn(p, f, a, b, c, d) apps_spawn(p, f, a, b, c, d)
static int apps_ioctl(int fd, unsigned long rq, ...)
{
    va_list l; va_start(l, rq); void *a = va_arg(l, void *); va_end(l);
    if (_IOC_TYPE(rq) != UINPUT_IOCTL_BASE) return ioctl(fd, rq, a);
    if (_IOC_NR(rq) == 44) strcpy(a, "input9");                                  /* UI_GET_SYSNAME */
    return 0;
}
#define ioctl(fd, rq, ...) apps_ioctl(fd, rq, ##__VA_ARGS__)
extern int mount(const char *, const char *, const char *, unsigned long, const void *);
__attribute__((constructor)) static void apps_card(void) { mount("/usr/data/mnt/sd_0", "/usr/data/mnt/sd_0", 0, 4096 /* MS_BIND */, 0); }
#else
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int cp(const char *a, const char *b)
{
    char part[900]; if (b) snprintf(part, sizeof part, "%s.part", b);      /* like hibynet: nobody sees a file by halves */
    FILE *f = fopen(a, "rb"), *o = b ? fopen(part, "wb") : stdout; if (!f || !o) return 2;
    char t[65536]; size_t n; while ((n = fread(t, 1, sizeof t, f)) > 0) fwrite(t, 1, n, o);
    fclose(f); if (!b) { fflush(o); return 0; }
    fclose(o); return rename(part, b) ? 2 : 0;
}
/* /sim/net/rules: one per line, "part of the address <TAB> file" (the first that matches; none: no network, 2). What is asked goes to net.log */
static int answer(const char *url, const char *out)
{
    FILE *f = fopen("/sim/net/rules", "r"), *l = fopen("/out/net.log", "a"); char s[900], p[300]; int r = 2;
    while (f && fgets(s, sizeof s, f)) {
        s[strcspn(s, "\n")] = 0; char *t = strchr(s, '\t'); if (!t) continue; *t++ = 0;
        if (strstr(url, s)) { snprintf(p, sizeof p, "/sim/net/%s", t); r = cp(p, out); break; }
    }
    if (l) { fprintf(l, "%d %s\n", r, url); fclose(l); }
    return r;
}
static int cover(const char *url, const char *out)      /* a thumbnail with the colours of its address */
{
    char p[400]; snprintf(p, sizeof p, "%s", out); char *d = strrchr(p, '.'); if (d) *d = 0; strcat(p, ".thumb.raw");
    uint32_t h = 2166136261u; for (const char *s = url; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    static uint16_t px[96 * 96]; int a = h & 31, b = (h >> 7) & 31, c = (h >> 14) & 31, k = 2 + (h >> 20) % 5;
    for (int y = 0; y < 96; y++) for (int x = 0; x < 96; x++) {
        int v = ((x * k / 16 + y / 16) & 1) * 5, r = (a + (x + y) / 12 + v) & 31, g = (b + y / 8 + v) & 31, bl = (c + x / 8 + v) & 31;
        px[y * 96 + x] = (uint16_t)(r << 11 | g << 6 | bl);
    }
    FILE *o = fopen(p, "wb"); if (!o) return 4; fwrite(px, 2, 96 * 96, o); fclose(o);
    o = fopen(out, "wb"); if (o) { fputs("jpg", o); fclose(o); } return 0;
}
int main(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "get") && argc > 3) return answer(argv[2], argv[3]);
    if (!strcmp(c, "req") && argc > 4) return answer(argv[3], argv[4]);
    if (!strcmp(c, "cover-get") && argc > 3) return cover(argv[2], argv[3]);
    if (!strcmp(c, "covers")) return cp("/sim/net/covers.tsv", 0);
    if (!strcmp(c, "lyrics") && argc > 6) {
        FILE *f = fopen("/sim/net/lyrics.tsv", "r"); char s[600], p[900]; if (!f) return 1;
        while (fgets(s, sizeof s, f)) { fputs(s, stdout); s[strcspn(s, "\t")] = 0; snprintf(p, sizeof p, "%s/%s.lrc", argv[6], s); cp(strstr(s, "txt") ? "/sim/net/lyrics.txt" : "/sim/net/lyrics.lrc", p); }
        fclose(f); fflush(stdout); return 0;
    }
    if (!strcmp(c, "lyrics-get") && argc > 3) return cp("/sim/net/lyrics.lrc", argv[3]);
    return 2;
}
#endif
