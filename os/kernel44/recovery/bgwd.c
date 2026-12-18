/*
 * bgwd: boot-time watchdog helper for S00bootguard (ByOS kernel prototype).
 *
 *   bgwd TIMEOUT_S DEADLINE_S OKFILE
 *
 * Arms /dev/watchdog with TIMEOUT_S and feeds it once a second until either
 *   - OKFILE exists (the system became healthy): magic close ('V'), the watchdog is
 *     disarmed and the device is free for the next owner (e.g. ByOS hibyguard); or
 *   - DEADLINE_S seconds have passed: bgwd exits WITHOUT the magic close, so the
 *     watchdog stays armed and resets the SoC TIMEOUT_S later unless someone else
 *     opens and feeds it.
 * SIGTERM/SIGINT: magic close, exit 0 (clean hand-off).
 *
 * Build (static, MIPS32r2 LE): see os/kernel44/recovery/vmtest/recovery_vm.sh.
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <linux/watchdog.h>

static int wd = -1;

static void release(int sig)
{
    (void)sig;
    if (wd >= 0) {
        if (write(wd, "V", 1) != 1) { /* nothing more to do */ }
        close(wd);
    }
    _exit(0);
}

static long now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: bgwd TIMEOUT_S DEADLINE_S OKFILE\n");
        return 2;
    }
    int to = atoi(argv[1]);
    long deadline = atol(argv[2]);
    const char *ok = argv[3];

    wd = open("/dev/watchdog", O_WRONLY | O_CLOEXEC);
    if (wd < 0) {
        printf("bgwd: cannot open /dev/watchdog: %s\n", strerror(errno));
        return 1;
    }
    signal(SIGTERM, release);
    signal(SIGINT, release);
    if (ioctl(wd, WDIOC_SETTIMEOUT, &to) < 0)
        printf("bgwd: WDIOC_SETTIMEOUT %d failed: %s\n", to, strerror(errno));
    to = 0;
    ioctl(wd, WDIOC_GETTIMEOUT, &to);
    printf("bootguard: watchdog armed, timeout %d s, fed for %ld s or until healthy\n", to, deadline);
    fflush(stdout);

    long t0 = now_s();
    for (;;) {
        if (access(ok, F_OK) == 0) {
            printf("bootguard: watchdog released (healthy)\n");
            fflush(stdout);
            release(0);
        }
        if (now_s() - t0 >= deadline) {
            printf("bootguard: watchdog no longer fed (deadline): reset in %d s\n", to);
            fflush(stdout);
            close(wd);   /* no 'V': stays armed */
            return 3;
        }
        if (ioctl(wd, WDIOC_KEEPALIVE, 0) < 0 && write(wd, "1", 1) != 1) { /* ignore */ }
        sleep(1);
    }
}
