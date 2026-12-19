/* evlog DEV SECS OUT: log input events of DEV for SECS seconds into OUT (text), then exit */
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
int main(int argc, char **argv)
{
    if (argc < 4) return 2;
    int f = open(argv[1], O_RDONLY | O_NONBLOCK);
    if (f < 0) { perror("open"); return 1; }
    FILE *o = fopen(argv[3], "w");
    if (!o) return 1;
    struct timespec t0, t; clock_gettime(CLOCK_MONOTONIC, &t0);
    double lim = atof(argv[2]);
    for (;;) {
        clock_gettime(CLOCK_MONOTONIC, &t);
        double el = (t.tv_sec - t0.tv_sec) + (t.tv_nsec - t0.tv_nsec) / 1e9;
        if (el > lim) break;
        struct pollfd p = { f, POLLIN, 0 };
        if (poll(&p, 1, 100) <= 0) continue;
        struct input_event e[64];
        ssize_t n = read(f, e, sizeof e);
        for (int i = 0; i < n / (ssize_t)sizeof e[0]; i++)
            fprintf(o, "%ld.%06ld %d %d %d\n", (long)e[i].input_event_sec, (long)e[i].input_event_usec, e[i].type, e[i].code, e[i].value);
    }
    fclose(o);
    return 0;
}
