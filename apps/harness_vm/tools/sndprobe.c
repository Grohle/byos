/* sndprobe - list ALSA PCM devices exposed by the harness kernel (snd-dummy/aloop).
 * Uses only the kernel UAPI so it can be built static with musl. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <sound/asound.h>

static int probe(const char *path)
{
    int fd = open(path, O_RDWR | O_NONBLOCK);
    if (fd < 0)
        return 0;
    struct snd_pcm_info info;
    memset(&info, 0, sizeof info);
    if (ioctl(fd, SNDRV_PCM_IOCTL_INFO, &info) == 0) {
        printf("%s: card=%d device=%d sub=%d stream=%d id=%s name=%s subname=%s subdevs=%u/%u\n",
               path, info.card, info.device, info.subdevice, info.stream,
               info.id, info.name, info.subname,
               info.subdevices_avail, info.subdevices_count);
    } else {
        printf("%s: INFO failed: %s\n", path, strerror(errno));
    }
    close(fd);
    return 1;
}

int main(void)
{
    int found = 0;
    static const char dirs[] = "pc";
    for (int card = 0; card < 2; card++) {
        for (int dev = 0; dev < 4; dev++) {
            for (int d = 0; d < 2; d++) {
                char path[64];
                snprintf(path, sizeof path, "/dev/snd/pcmC%dD%d%c", card, dev, dirs[d]);
                found |= probe(path);
            }
        }
    }
    if (!found) {
        fprintf(stderr, "sndprobe: no PCM devices (CONFIG_SND/SND_DUMMY?)\n");
        return 1;
    }
    printf("sndprobe: ok\n");
    return 0;
}
