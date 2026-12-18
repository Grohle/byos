/* s1thr - per-thread scheduling / freezing experiments for hiby_player (S1 testbed).
 *
 *   s1thr idle   TID...          SCHED_IDLE (runs only when nothing else wants the CPU)
 *   s1thr batch  TID...          SCHED_BATCH nice 19
 *   s1thr other  TID...          back to SCHED_OTHER nice 0
 *   s1thr fifo P TID...          SCHED_FIFO priority P
 *   s1thr nice N TID...          setpriority(PRIO_PROCESS, tid, N) (per thread on Linux)
 *   s1thr freeze SECS TID...     stop ONLY these threads for SECS seconds (0 = until SIGINT/
 *                                SIGTERM): PTRACE_SEIZE + PTRACE_INTERRUPT per thread; the
 *                                other threads of the process keep running. Prints, per
 *                                thread, the wchan it was stopped in. Detaching resumes them.
 *   s1thr show   PID             tid, comm, policy, nice, state, wchan of every thread
 *
 * Needs root. Static musl build (os/stockui/build_tools.sh). Emulator/research tool only.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ptrace.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef SCHED_IDLE
#define SCHED_IDLE 5
#endif
#ifndef SCHED_BATCH
#define SCHED_BATCH 3
#endif
#ifndef PTRACE_SEIZE
#define PTRACE_SEIZE 0x4206
#endif
#ifndef PTRACE_INTERRUPT
#define PTRACE_INTERRUPT 0x4207
#endif

static int set_sched(int tid, int pol, int prio)
{
    struct sched_param sp = { .sched_priority = prio };
    if (syscall(SYS_sched_setscheduler, tid, pol, &sp)) {
        fprintf(stderr, "tid %d: sched_setscheduler(%d,%d): %s\n", tid, pol, prio, strerror(errno));
        return 1;
    }
    return 0;
}

static void rd(const char *path, char *b, size_t n)
{
    FILE *f = fopen(path, "r");
    b[0] = 0;
    if (!f) return;
    if (!fgets(b, (int)n, f)) b[0] = 0;
    fclose(f);
    b[strcspn(b, "\n")] = 0;
}

static volatile sig_atomic_t stop_req;
static void on_sig(int s) { (void)s; stop_req = 1; }

static int do_freeze(int secs, int n, char **tids)
{
    int ok = 0, *t = calloc((size_t)n, sizeof(int));
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int i = 0; i < n; i++) {
        int tid = atoi(tids[i]);
        if (ptrace(PTRACE_SEIZE, tid, 0, 0)) { fprintf(stderr, "seize %d: %s\n", tid, strerror(errno)); continue; }
        if (ptrace(PTRACE_INTERRUPT, tid, 0, 0)) { fprintf(stderr, "interrupt %d: %s\n", tid, strerror(errno)); ptrace(PTRACE_DETACH, tid, 0, 0); continue; }
        int st;
        if (waitpid(tid, &st, __WALL) < 0) { fprintf(stderr, "wait %d: %s\n", tid, strerror(errno)); continue; }
        t[i] = tid; ok++;
        char p[64], w[64], c[32];
        snprintf(p, sizeof p, "/proc/%d/wchan", tid); rd(p, w, sizeof w);
        snprintf(p, sizeof p, "/proc/%d/comm", tid); rd(p, c, sizeof c);
        printf("frozen %d %s (was in %s)\n", tid, c, w[0] ? w : "running");
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    printf("froze %d/%d threads in %ld ms\n", ok, n,
           (long)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000));
    fflush(stdout);
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig);
    for (int s = 0; !stop_req && (secs == 0 || s < secs * 10); s++) {
        /* a frozen thread may get a signal (e.g. group stop) -> reap the stop, keep it frozen */
        int st; pid_t r;
        while ((r = waitpid(-1, &st, __WALL | WNOHANG)) > 0) {
            if (WIFEXITED(st) || WIFSIGNALED(st)) {
                for (int i = 0; i < n; i++) if (t[i] == r) t[i] = 0;
                printf("thread %d exited\n", r);
            }
        }
        usleep(100000);
    }
    for (int i = 0; i < n; i++)
        if (t[i] && ptrace(PTRACE_DETACH, t[i], 0, 0)) fprintf(stderr, "detach %d: %s\n", t[i], strerror(errno));
    printf("resumed\n");
    return ok == n ? 0 : 1;
}

static int show(int pid)
{
    char d[64]; snprintf(d, sizeof d, "/proc/%d/task", pid);
    DIR *dir = opendir(d);
    if (!dir) { perror(d); return 1; }
    struct dirent *e;
    while ((e = readdir(dir))) {
        if (e->d_name[0] == '.') continue;
        int tid = atoi(e->d_name);
        char p[96], c[32], w[64];
        snprintf(p, sizeof p, "/proc/%d/comm", tid); rd(p, c, sizeof c);
        snprintf(p, sizeof p, "/proc/%d/wchan", tid); rd(p, w, sizeof w);
        int pol = (int)syscall(SYS_sched_getscheduler, tid);
        errno = 0; int nice = getpriority(PRIO_PROCESS, (id_t)tid);
        printf("%d %-16s pol=%d nice=%d %s\n", tid, c, pol, nice, w);
    }
    closedir(dir);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: s1thr idle|batch|other TID... | fifo P TID... | nice N TID... | freeze SECS TID... | show PID\n");
        return 2;
    }
    const char *op = argv[1];
    int rc = 0;
    if (!strcmp(op, "show")) return show(atoi(argv[2]));
    if (!strcmp(op, "freeze")) return do_freeze(atoi(argv[2]), argc - 3, argv + 3);
    if (!strcmp(op, "fifo") || !strcmp(op, "nice")) {
        int v = atoi(argv[2]);
        for (int i = 3; i < argc; i++) {
            int tid = atoi(argv[i]);
            if (op[0] == 'f') rc |= set_sched(tid, SCHED_FIFO, v);
            else if (setpriority(PRIO_PROCESS, (id_t)tid, v)) { fprintf(stderr, "nice %d: %s\n", tid, strerror(errno)); rc = 1; }
        }
        return rc;
    }
    for (int i = 2; i < argc; i++) {
        int tid = atoi(argv[i]);
        if (!strcmp(op, "idle")) rc |= set_sched(tid, SCHED_IDLE, 0);
        else if (!strcmp(op, "batch")) { rc |= set_sched(tid, SCHED_BATCH, 0); setpriority(PRIO_PROCESS, (id_t)tid, 19); }
        else if (!strcmp(op, "other")) { rc |= set_sched(tid, SCHED_OTHER, 0); setpriority(PRIO_PROCESS, (id_t)tid, 0); }
        else { fprintf(stderr, "unknown op %s\n", op); return 2; }
    }
    return rc;
}
