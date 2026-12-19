/* s1stat - cheap /proc snapshot for the S1 testbed (one process, no forks).
 *
 *   s1stat threads        one line per thread of every process:
 *                         pid tid comm state utime stime prio nice policy vcsw nvcsw wchan
 *   s1stat procs          pid oom=ADJ VmRSS:=.. VmSwap:=.. VmLck:=.. | cmdline
 *   s1stat smaps PID      Rss/Pss/Anonymous/Private_Dirty/Swap/Locked summed per class of
 *                         mapping (hgl_dma, fb, shm, lib_text, lib_data, exe_text, exe_data,
 *                         [heap], [stack], [anon], file:<path>)
 *
 * The busybox-loop version of s1snap.sh forked ~3 processes per thread (~12 s of guest
 * time per snapshot under TCG) and its own CPU swamped the numbers; this is ~0.1 s.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int rdfile(const char *p, char *b, size_t n)
{
    FILE *f = fopen(p, "r");
    if (!f) { b[0] = 0; return -1; }
    size_t k = fread(b, 1, n - 1, f);
    fclose(f);
    b[k] = 0;
    return (int)k;
}

static void status_vals(const char *path, long *vcsw, long *nvcsw, char *extra, size_t en)
{
    FILE *f = fopen(path, "r");
    char l[256];
    *vcsw = *nvcsw = 0;
    if (extra) extra[0] = 0;
    if (!f) return;
    while (fgets(l, sizeof l, f)) {
        if (!strncmp(l, "voluntary_ctxt_switches:", 24)) *vcsw = atol(l + 24);
        else if (!strncmp(l, "nonvoluntary_ctxt_switches:", 27)) *nvcsw = atol(l + 27);
        else if (extra && (!strncmp(l, "VmRSS:", 6) || !strncmp(l, "VmSwap:", 7) || !strncmp(l, "VmLck:", 6) ||
                      !strncmp(l, "RssAnon:", 8) || !strncmp(l, "RssFile:", 8) || !strncmp(l, "RssShmem:", 9) ||
                      !strncmp(l, "VmData:", 7) || !strncmp(l, "VmPTE:", 6))) {
            char k[16]; long v;
            if (sscanf(l, "%15s %ld", k, &v) == 2) {
                size_t u = strlen(extra);
                snprintf(extra + u, en - u, "%s=%ld ", k, v);
            }
        }
    }
    fclose(f);
}

static void thread_line(int pid, int tid)
{
    char p[96], b[1024], comm[64], wchan[64];
    snprintf(p, sizeof p, "/proc/%d/task/%d/stat", pid, tid);
    if (rdfile(p, b, sizeof b) <= 0) return;
    char *rp = strrchr(b, ')');
    if (!rp) return;
    snprintf(p, sizeof p, "/proc/%d/task/%d/comm", pid, tid);
    rdfile(p, comm, sizeof comm);
    comm[strcspn(comm, "\n")] = 0;
    for (char *c = comm; *c; c++) if (isspace((unsigned char)*c)) *c = '_';
    /* fields after ") ": 3 state ... 14 utime 15 stime 18 prio 19 nice ... 41 policy */
    char *f[64]; int n = 0;
    for (char *t = strtok(rp + 2, " "); t && n < 64; t = strtok(NULL, " ")) f[n++] = t;
    if (n < 39) return;
    snprintf(p, sizeof p, "/proc/%d/task/%d/wchan", pid, tid);
    rdfile(p, wchan, sizeof wchan);
    long v, nv;
    snprintf(p, sizeof p, "/proc/%d/task/%d/status", pid, tid);
    status_vals(p, &v, &nv, NULL, 0);
    printf("%d %d %s %s %s %s %s %s %s %ld %ld %s\n", pid, tid, comm[0] ? comm : "?", f[0], f[11], f[12],
           f[15], f[16], f[38], v, nv, wchan[0] ? wchan : "0");
}

static int isnum(const char *s) { for (; *s; s++) if (!isdigit((unsigned char)*s)) return 0; return 1; }

static void threads(int procs)
{
    DIR *d = opendir("/proc");
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!isnum(e->d_name)) continue;
        int pid = atoi(e->d_name);
        if (procs) {
            char p[64], cmd[256], extra[160], adj[16];
            snprintf(p, sizeof p, "/proc/%d/cmdline", pid);
            int k = rdfile(p, cmd, 120);
            for (int i = 0; i < k; i++) if (!cmd[i]) cmd[i] = ' ';
            snprintf(p, sizeof p, "/proc/%d/oom_score_adj", pid);
            rdfile(p, adj, sizeof adj); adj[strcspn(adj, "\n")] = 0;
            long v, nv;
            snprintf(p, sizeof p, "/proc/%d/status", pid);
            status_vals(p, &v, &nv, extra, sizeof extra);
            printf("%d oom=%s %s| %s\n", pid, adj, extra, cmd);
            continue;
        }
        char p[64];
        snprintf(p, sizeof p, "/proc/%d/task", pid);
        DIR *t = opendir(p);
        if (!t) continue;
        struct dirent *te;
        while ((te = readdir(t))) if (isnum(te->d_name)) thread_line(pid, atoi(te->d_name));
        closedir(t);
    }
    closedir(d);
}

#define NC 96
struct cls { char name[80]; long rss, pss, anon, pd, swap, lk; } C[NC];
static int nc;

static struct cls *getc_(const char *n)
{
    for (int i = 0; i < nc; i++) if (!strcmp(C[i].name, n)) return &C[i];
    if (nc == NC) return &C[NC - 1];
    snprintf(C[nc].name, sizeof C[nc].name, "%s", n);
    return &C[nc++];
}

static void smaps(int pid)
{
    char p[64], l[512], cur[80] = "[anon]";
    snprintf(p, sizeof p, "/proc/%d/smaps", pid);
    FILE *f = fopen(p, "r");
    int vsz_only = 0;
    if (!f) {   /* stock 4.4 kernel: no CONFIG_PROC_PAGE_MONITOR -> virtual sizes from maps */
        snprintf(p, sizeof p, "/proc/%d/maps", pid);
        if (!(f = fopen(p, "r"))) return;
        vsz_only = 1;
    }
    struct cls *c = getc_(cur);
    while (fgets(l, sizeof l, f)) {
        unsigned long a, b;
        char perm[8], path[400] = "";
        if (sscanf(l, "%lx-%lx %7s %*s %*s %*s %399[^\n]", &a, &b, perm, path) >= 3 && strchr(l, '-') < strchr(l, ' ')) {
            char *nm = path; while (*nm == ' ') nm++;
            const char *bn = strrchr(nm, '/'); bn = bn ? bn + 1 : nm;
            if (!*nm) snprintf(cur, sizeof cur, "[anon]");
            else if (strstr(nm, "sa_hgl_dma")) snprintf(cur, sizeof cur, "hgl_dma");
            else if (!strncmp(nm, "/dev/fb", 7)) snprintf(cur, sizeof cur, "fb");
            else if (!strncmp(nm, "/dev/shm", 8) || strstr(nm, "SYSV")) snprintf(cur, sizeof cur, "shm:%s", bn);
            else if (strstr(bn, ".so")) snprintf(cur, sizeof cur, "%s", strchr(perm, 'x') ? "lib_text" : "lib_data");
            else if (nm[0] == '[') snprintf(cur, sizeof cur, "%.40s", nm);
            else if (!strcmp(bn, "hiby_player") || !strcmp(bn, "hibyshell") || !strcmp(bn, "sys_server"))
                snprintf(cur, sizeof cur, "%s", strchr(perm, 'x') ? "exe_text" : "exe_data");
            else snprintf(cur, sizeof cur, "file:%.70s", nm);
            c = getc_(cur);
            if (vsz_only) c->rss += (long)((b - a) / 1024);
            continue;
        }
        long v;
        if (sscanf(l, "Rss: %ld", &v) == 1) c->rss += v;
        else if (sscanf(l, "Pss: %ld", &v) == 1) c->pss += v;
        else if (sscanf(l, "Anonymous: %ld", &v) == 1) c->anon += v;
        else if (sscanf(l, "Private_Dirty: %ld", &v) == 1) c->pd += v;
        else if (sscanf(l, "Swap: %ld", &v) == 1) c->swap += v;
        else if (sscanf(l, "Locked: %ld", &v) == 1) c->lk += v;
    }
    fclose(f);
    if (vsz_only) printf("(no smaps in this kernel: rss= below is the VIRTUAL size of the mappings)\n");
    for (int i = 0; i < nc; i++)
        if (C[i].rss || C[i].swap)
            printf("%s rss=%ld pss=%ld anon=%ld pdirty=%ld swap=%ld locked=%ld\n", C[i].name, C[i].rss,
                   C[i].pss, C[i].anon, C[i].pd, C[i].swap, C[i].lk);
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "threads")) threads(0);
    else if (argc > 1 && !strcmp(argv[1], "procs")) threads(1);
    else if (argc > 2 && !strcmp(argv[1], "smaps")) smaps(atoi(argv[2]));
    else { fprintf(stderr, "usage: s1stat threads|procs|smaps PID\n"); return 2; }
    return 0;
}
