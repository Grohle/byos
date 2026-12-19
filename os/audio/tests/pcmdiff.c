/* pcmdiff <a.raw> <wa> <b.raw> <wb> [skip_frames_a] [ch]
 * Compare two raw little-endian PCM files with sample widths wa/wb (2=s16, 4=s32), normalised to 32 bit.
 * Prints "max=<abs diff in 32-bit units> n=<samples compared> la=<samples a> lb=<samples b> diff16=<max in 16-bit LSB>"
 * exit 0 if identical (and same length), 1 otherwise. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
static int64_t rd(FILE *f, int w, int *ok)
{
    unsigned char b[4];
    if (fread(b, w, 1, f) != 1) { *ok = 0; return 0; }
    *ok = 1;
    if (w == 2) return (int64_t)(int16_t)(b[0] | b[1] << 8) * 65536;
    return (int32_t)(b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24);
}
int main(int argc, char **argv)
{
    if (argc < 5) return 2;
    FILE *a = fopen(argv[1], "rb"), *b = fopen(argv[3], "rb");
    int wa = atoi(argv[2]), wb = atoi(argv[4]);
    long skip = argc > 5 ? atol(argv[5]) : 0;
    if (!a || !b) { puts("max=-1 (missing file)"); return 1; }
    fseek(a, 0, SEEK_END); long la = ftell(a) / wa; fseek(a, 0, SEEK_SET);
    fseek(b, 0, SEEK_END); long lb = ftell(b) / wb; fseek(b, 0, SEEK_SET);
    fseek(a, skip * wa, SEEK_SET);
    long n = 0; int64_t mx = 0; int oka, okb;
    for (;;) {
        int64_t x = rd(a, wa, &oka), y = rd(b, wb, &okb);
        if (!oka || !okb) break;
        int64_t d = x > y ? x - y : y - x;
        if (d > mx) mx = d;
        n++;
    }
    int same = (mx == 0 && n == lb && n == la - skip);
    printf("max=%lld n=%ld la=%ld lb=%ld diff16=%.3f\n", (long long)mx, n, la - skip, lb, mx / 65536.0);
    return same ? 0 : 1;
}
