/* spohiby_ogg.c - glue between librespot (Spotify Connect, Premium) and the stock player.
 *
 * librespot runs with `--passthrough --backend subprocess --device "spohiby_ogg DIR"`: it hands
 * the Ogg Vorbis stream it receives from Spotify (decrypted in memory by librespot itself, as for
 * any Premium speaker) to our stdin, one track after another in ONE chained Ogg stream. The stock
 * engine only plays files (docs/RADIO.md: not URLs, not /tmp), so this splits the chain at each
 * beginning-of-stream page into one short-lived file per track on the SD card:
 *     DIR/<n>.ogg   (n = 1, 2, ...)   and   DIR/state  ("cur=N bytes=B done=0|1 n=N\n")
 * The shell hands DIR/<n>.ogg to the player as a one-song list when it holds enough audio (the
 * same growing-file technique as the Radio), and deletes it when it has played.
 * TRANSIENT BUFFER, NOT A DOWNLOAD: only the current and the previous track exist at any time
 * (older files are deleted here), the directory is wiped at start (and by the shell when it
 * stops playing), and nothing is ever added to the library. See docs/research_spotify_client.md §6 (owner decision).
 *
 * Bounded memory: one Ogg page at a time (<= 65 307 bytes). No allocation after start.
 *   spohiby_ogg DIR            (reads stdin until EOF)
 * Built static for the HiBy like the other helpers; tests/spohiby_ogg_test.sh checks it on the PC. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *dir;
static int cur, out = -1;                /* current track number and its file */
static long long bytes;

static int rd_full(unsigned char *b, size_t n)
{
    size_t got = 0;
    while (got < n) {
        ssize_t k = read(0, b + got, n - got);
        if (k == 0) return got ? -1 : 0;        /* -1: cut in the middle of a page */
        if (k < 0) { if (errno == EINTR) continue; return -1; }
        got += (size_t)k;
    }
    return 1;
}
static int wr_full(int f, const unsigned char *b, size_t n)
{
    while (n) { ssize_t k = write(f, b, n); if (k < 0) { if (errno == EINTR) continue; return -1; } b += k; n -= (size_t)k; }
    return 0;
}
static void path_of(char *p, size_t sz, int n) { snprintf(p, sz, "%s/%d.ogg", dir, n); }
static void put_state(int done)
{
    char p[512], t[512], s[96];
    snprintf(p, sizeof p, "%s/state", dir); snprintf(t, sizeof t, "%s/state.tmp", dir);
    int n = snprintf(s, sizeof s, "cur=%d bytes=%lld done=%d n=%d\n", cur, bytes, done, cur);
    int f = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (f < 0) return;
    if (wr_full(f, (const unsigned char *)s, (size_t)n) == 0) rename(t, p);   /* readers never see half a line */
    close(f);
}
static void wipe(void)
{
    DIR *d = opendir(dir); struct dirent *e; char p[512];
    while (d && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l > 4 && !strcmp(e->d_name + l - 4, ".ogg")) { snprintf(p, sizeof p, "%s/%s", dir, e->d_name); unlink(p); }
    }
    if (d) closedir(d);
}
static int next_track(void)
{
    char p[512];
    if (out >= 0) { fsync(out); close(out); }
    if (cur >= 2) { path_of(p, sizeof p, cur - 1); unlink(p); }       /* keep only the previous one */
    cur++; bytes = 0;
    path_of(p, sizeof p, cur);
    out = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    return out < 0 ? -1 : 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: spohiby_ogg DIR < chained.ogg\n"); return 2; }
    dir = argv[1];
    mkdir(dir, 0755);
    wipe(); put_state(0);
    static unsigned char pg[27 + 255 + 255 * 255];
    uint32_t serial = 0; int have = 0, r; long long since = 0;
    for (;;) {
        r = rd_full(pg, 27);
        if (r <= 0) break;
        while (memcmp(pg, "OggS", 4) || pg[4] != 0) {               /* lost sync: slide to the next "OggS" */
            int k = 1;
            while (k < 27 && pg[k] != 'O') k++;
            memmove(pg, pg + k, (size_t)(27 - k));
            if (rd_full(pg + 27 - k, (size_t)k) <= 0) goto end;
        }
        int ns = pg[26];
        if (rd_full(pg + 27, (size_t)ns) <= 0) break;
        size_t body = 0; for (int i = 0; i < ns; i++) body += pg[27 + i];
        if (body && rd_full(pg + 27 + ns, body) <= 0) break;
        uint32_t s = (uint32_t)pg[14] | (uint32_t)pg[15] << 8 | (uint32_t)pg[16] << 16 | (uint32_t)pg[17] << 24;
        int bos = pg[5] & 2;
        if (!have || (bos && s != serial)) {                         /* a new track starts here */
            if (next_track() < 0) { perror("spohiby_ogg: open"); return 1; }
            serial = s; have = 1; put_state(0); since = 0;
        }
        size_t len = 27 + (size_t)ns + body;
        if (wr_full(out, pg, len) < 0) { perror("spohiby_ogg: write"); return 1; }
        bytes += (long long)len; since += (long long)len;
        if (since >= 64 * 1024) { put_state(0); since = 0; }        /* ~1.6 s of 320 kbit/s */
    }
end:
    if (out >= 0) { fsync(out); close(out); }
    put_state(1);
    return 0;
}
