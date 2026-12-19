/* backend.c - backend program of the app package org.byos.onlinemusic.yt (bin/omusic-yt).
 *
 * ByOS has a generic "Online Music" interface (search, home shelves, album / artist / playlist
 * pages, a play queue that feeds the stock player) with no service code in it. A package whose
 * manifest says provides=onlinemusic brings the service: this program. The shell runs it once
 * per request, with the arguments below, and reads the file it writes (docs/APP_FORMAT.md,
 * "Service providers"; docs/YT_MUSIC.md).
 *
 *   omusic-yt home LANG OUT.tsv
 *   omusic-yt search songs|albums|artists|playlists LANG QUERY OUT.tsv
 *   omusic-yt album|playlist|artist LANG ID OUT.tsv
 *   omusic-yt play LANG ID OUT [TITLE ARTIST ALBUM]
 *
 * Exit codes: 0 done, 1 not found / no playable audio, 2 network, 3 usage, 4 input/output.
 * stderr: messages, and "progress GOT TOTAL" lines while "play" downloads.
 * Environment: HIBYNET_TIMEOUT, HIBYNET_CA, HIBYNET_VERBOSE (src/hibynet_core.inc.c).
 * Without arguments it prints one line and exits 0: it is not an app with a screen.
 *
 * Independent third-party client: not affiliated with, endorsed or sponsored by Google or
 * YouTube. Sources: this file, yt_cmd.inc.c, yt_inner.inc.c and the HTTPS core it shares with
 * the firmware's network helper (src/hibynet_core.inc.c). */
#define _GNU_SOURCE
#define NET_LOGNAME "omusic-yt"
#include <math.h>
#include "hibynet_core.inc.c"
#include "yt_cmd.inc.c"

/* the client identifies itself the same way whatever the shell uses for its own requests */
#define YTB_UA "ByOS-YouTubeMusic/1.0 (https://github.com/Grohle/byos)"

static const char YTB_USAGE[] =
    "omusic-yt: service backend of the ByOS Online Music app; usage: omusic-yt "
    "home LANG OUT | search TYPE LANG QUERY OUT | album|playlist|artist LANG ID OUT | "
    "play LANG ID OUT [TITLE ARTIST ALBUM]";

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    if (argc < 2) { puts(YTB_USAGE); return 0; }
    net_env_init();
    g_ua = YTB_UA;
    int rc = cmd_yt(argc - 1, argv + 1);
    if (rc == E_USAGE) { fputs(YTB_USAGE, stderr); fputc('\n', stderr); }
    fflush(stdout);
    return rc;
}
