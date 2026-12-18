/* gen_signal <rate> <bits 16|24> <seconds> <out.raw>
 * Deterministic stereo test signal: L = log sweep 20 Hz..20 kHz + low noise, R = noise + 440 Hz tone.
 * Output interleaved little-endian: bits==16 -> s16; bits==24 -> s32 left-justified (low byte 0),
 * i.e. exactly the layout byos-decode emits for such sources. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>
static uint32_t lcg = 12345;
static double rnd(void) { lcg = lcg * 1664525u + 1013904223u; return ((lcg >> 8) / (double)(1 << 24)) * 2.0 - 1.0; }
int main(int argc, char **argv)
{
    if (argc < 5) return 2;
    int rate = atoi(argv[1]), bits = atoi(argv[2]);
    double sec = atof(argv[3]);
    FILE *f = fopen(argv[4], "wb");
    if (!f) return 1;
    long n = (long)(sec * rate);
    double f0 = 20, f1 = 20000, ph = 0, k = log(f1 / f0) / sec;
    double scale = bits == 16 ? 32767.0 : 8388607.0;
    for (long i = 0; i < n; i++) {
        double t = (double)i / rate;
        double fi = f0 * exp(k * t);
        ph += 2 * M_PI * fi / rate;
        double l = 0.5 * sin(ph) + 0.05 * rnd();
        double r = 0.25 * rnd() + 0.2 * sin(2 * M_PI * 440 * t);
        double v[2] = { l, r };
        for (int c = 0; c < 2; c++) {
            long q = lrint(v[c] * scale);
            if (bits == 16) { int16_t s = (int16_t)q; fwrite(&s, 2, 1, f); }
            else { int32_t s = (int32_t)(q * 256); fwrite(&s, 4, 1, f); }
        }
    }
    fclose(f);
    return 0;
}
