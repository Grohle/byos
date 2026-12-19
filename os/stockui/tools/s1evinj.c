/* s1evinj - write input events into an evdev node (the kernel injects them into that device:
 * every reader, e.g. hiby_player on the shim's uinput "goodix-ts", receives them).
 *   s1evinj /dev/input/eventN TYPE CODE VALUE [TYPE CODE VALUE ...]
 * Numbers are decimal. Example (an empty SYN_REPORT): s1evinj /dev/input/event5 0 0 0
 * Emulator/test tool only (S1 Auto-Lock investigation). */
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc < 5 || (argc - 2) % 3) { fprintf(stderr, "usage: s1evinj DEV TYPE CODE VALUE [...]\n"); return 2; }
    int f = open(argv[1], O_WRONLY);
    if (f < 0) { perror(argv[1]); return 1; }
    for (int i = 2; i + 2 < argc; i += 3) {
        struct input_event e; memset(&e, 0, sizeof e);
        e.type = (unsigned short)atoi(argv[i]); e.code = (unsigned short)atoi(argv[i + 1]); e.value = atoi(argv[i + 2]);
        if (write(f, &e, sizeof e) != sizeof e) { perror("write"); return 1; }
    }
    close(f);
    return 0;
}
