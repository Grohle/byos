/* simstep.c - part E of tools/simtest_install.sh: stands for every tool the installer calls (one link per tool,
 * first in its PATH). It counts the calls and, just before the calls named in STEP_AT, runs STEP_ACT with the
 * word that goes with each ("12:pull 14:back"): the card goes away, or the power goes off, at any moment of an
 * installation that the test wants. Then it becomes the real tool.
 *   STEP_N    file with the count     STEP_PATH  where the real tools are */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    (void)argc;
    const char *cnt = getenv("STEP_N"), *at = getenv("STEP_AT"), *act = getenv("STEP_ACT"), *path = getenv("STEP_PATH");
    char b[600]; int n = 0;
    int f = cnt ? open(cnt, O_RDWR | O_CREAT, 0644) : -1;
    if (f >= 0) {
        flock(f, LOCK_EX);                        /* pipelines: several at once */
        int r = (int)pread(f, b, 30, 0); b[r > 0 ? r : 0] = 0; n = atoi(b) + 1;
        r = snprintf(b, sizeof b, "%d\n", n); if (pwrite(f, b, r, 0) != r) return 125;
        for (const char *p = at; p && *p && act; p = strchr(p, ' ') ? strchr(p, ' ') + 1 : "") {
            int k; char w[20];
            if (sscanf(p, "%d:%19[a-z]", &k, w) == 2 && k == n) { snprintf(b, sizeof b, "%s %s", act, w); if (system(b)) {} }
        }
        close(f);
    }
    const char *me = strrchr(argv[0], '/'); me = me ? me + 1 : argv[0];
    for (const char *p = path; p && *p; ) {
        const char *e = strchr(p, ':'); int l = e ? (int)(e - p) : (int)strlen(p);
        snprintf(b, sizeof b, "%.*s/%s", l, p, me); execv(b, argv);
        p = e ? e + 1 : "";
    }
    fprintf(stderr, "simstep: %s: not found\n", me);
    return 127;
}
