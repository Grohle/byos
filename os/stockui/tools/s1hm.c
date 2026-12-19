/* s1hm - print the hm_state fields the S1 tests look at (/dev/shm/hibymod_fbstate, src/hm_shared.h).
 *   s1hm            one line: now, capture, held, pcm, xruns, nice, park lease/n/off/events/trips
 * Build: os/stockui/build_tools.sh (needs -I src). Emulator/test tool only. */
#include <fcntl.h>
#include <stdio.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "hm_shared.h"

int main(void)
{
    int f = open(HM_STATE, O_RDONLY);
    if (f < 0) { perror(HM_STATE); return 1; }
    const struct hm_state *s = mmap(0, HM_STATE_SIZE, PROT_READ, MAP_SHARED, f, 0);
    if (s == MAP_FAILED) { perror("mmap"); return 1; }
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    unsigned now = (unsigned)t.tv_sec * 1000u + (unsigned)(t.tv_nsec / 1000000);
    int lease = s->park_lease_ms ? (int)(s->park_lease_ms - now) : 0;
    printf("now=%u capture=%u held=%u pcm_open=%u pcm_age_ms=%d xruns=%u xruns_tc=%u xrun_age_ms=%d niced=%u park_ver=%u lease_left_ms=%d park_n=%u park_off=%u park_events=%u park_trips=%u comp_on=%u\n",
           now, s->capture, s->held, s->pcm_open, s->pcm_last_ms ? (int)(now - s->pcm_last_ms) : -1, s->pcm_xruns, s->pcm_xruns_tc,
           s->pcm_xrun_ms ? (int)(now - s->pcm_xrun_ms) : -1, s->svc_niced, s->park_ver, lease, s->park_n, s->park_off,
           s->park_events, s->park_trips, s->comp_on);
    return 0;
}
