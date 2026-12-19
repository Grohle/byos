/* memhog - simulate memory pressure in the HiBy harness.
 *
 *   memhog MB                     legacy: MB anonymous + mlock() (non-evictable)
 *   memhog --anon MB --file MB    realistic: anonymous (swappable) + file-backed (evictable)
 *   memhog --lock MB              same as legacy MB
 *
 * The old form stays compatible with existing scripts. File-backed memory uses a
 * temporary file under /var/tmp (the guest rootfs is ext4), so the kernel can
 * reclaim those pages like the code/file pages of the real player.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static void *touch_anon(size_t n, int lock)
{
    char *p = mmap(NULL, n, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        perror("mmap anon");
        return NULL;
    }
    for (size_t i = 0; i < n; i += 4096)
        p[i] = (char)(i >> 12);
    if (lock && mlock(p, n) != 0)
        perror("mlock");
    return p;
}

static void *touch_file(size_t n)
{
    char path[64];
    snprintf(path, sizeof path, "/var/tmp/memhog.%ld", (long)getpid());
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) {
        fprintf(stderr, "memhog: open %s: %s (fallback anon)\n", path, strerror(errno));
        return touch_anon(n, 0);
    }
    if (ftruncate(fd, (off_t)n) != 0) {
        perror("ftruncate");
        close(fd);
        return touch_anon(n, 0);
    }
    char *p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        perror("mmap file");
        close(fd);
        return touch_anon(n, 0);
    }
    for (size_t i = 0; i < n; i += 4096)
        p[i] = (char)(i >> 12);
    close(fd);
    return p;
}

static long mb_arg(const char *s)
{
    char *e = NULL;
    long v = strtol(s, &e, 10);
    if (e == s || v < 0) {
        fprintf(stderr, "memhog: invalid MB '%s'\n", s);
        exit(2);
    }
    return v;
}

int main(int argc, char **argv)
{
    long anon_mb = -1, file_mb = 0, lock_mb = 0;
    if (argc >= 2 && argv[1][0] != '-') {
        lock_mb = mb_arg(argv[1]);
    } else {
        for (int i = 1; i < argc; i++) {
            if (!strcmp(argv[i], "--anon") && i + 1 < argc)
                anon_mb = mb_arg(argv[++i]);
            else if (!strcmp(argv[i], "--file") && i + 1 < argc)
                file_mb = mb_arg(argv[++i]);
            else if (!strcmp(argv[i], "--lock") && i + 1 < argc)
                lock_mb = mb_arg(argv[++i]);
            else {
                fprintf(stderr, "usage: %s MB | --anon MB --file MB | --lock MB\n", argv[0]);
                return 2;
            }
        }
    }
    if (anon_mb < 0) anon_mb = 0;
    if (anon_mb) {
        size_t n = (size_t)anon_mb << 20;
        if (!touch_anon(n, 0)) return 1;
    }
    if (file_mb) {
        size_t n = (size_t)file_mb << 20;
        if (!touch_file(n)) return 1;
    }
    if (lock_mb) {
        size_t n = (size_t)lock_mb << 20;
        if (!touch_anon(n, 1)) return 1;
    }
    fprintf(stderr, "memhog: anon=%ld MB file=%ld MB lock=%ld MB (pid %d)\n",
            anon_mb, file_mb, lock_mb, getpid());
    for (;;) pause();
}
