/* memhog: allocate and touch anonymous memory step by step, print progress.
 * usage: memhog TOTAL_MB STEP_MB DELAY_MS HOLD_S
 * Pages are filled so they compress roughly 3:1 (1 KiB pseudo-random + 3 KiB zero per 4 KiB),
 * like typical heap data; zram therefore has something realistic to do. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
static unsigned int seed = 12345;
static unsigned int rnd(void){ seed = seed*1103515245u + 12345u; return seed; }
int main(int argc, char **argv){
    int total = argc > 1 ? atoi(argv[1]) : 48, step = argc > 2 ? atoi(argv[2]) : 2;
    int delay = argc > 3 ? atoi(argv[3]) : 500, hold = argc > 4 ? atoi(argv[4]) : 30;
    char **blocks = calloc(total / step + 2, sizeof(char *));
    int n = 0, mb = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    while (mb + step <= total) {
        size_t sz = (size_t)step << 20;
        char *p = malloc(sz);
        if (!p) { printf("memhog: malloc failed at %d MB\n", mb); break; }
        for (size_t off = 0; off < sz; off += 4096) {
            unsigned int *w = (unsigned int *)(p + off);
            for (int i = 0; i < 256; i++) w[i] = rnd();
            memset(p + off + 1024, 0, 3072);
        }
        blocks[n++] = p; mb += step;
        printf("memhog: %d MB touched\n", mb);
        struct timespec ts = { delay / 1000, (delay % 1000) * 1000000L };
        nanosleep(&ts, NULL);
    }
    printf("memhog: holding %d MB for %d s\n", mb, hold);
    for (int s = 0; s < hold; s++) {
        /* re-touch one page per block per second so pages cycle through swap */
        for (int i = 0; i < n; i++) blocks[i][(s * 4096) % ((size_t)step << 20)]++;
        sleep(1);
    }
    printf("memhog: done %d MB\n", mb);
    return 0;
}
