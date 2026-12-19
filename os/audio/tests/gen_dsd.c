/* gen_dsd <dsf|dff> <out file> <expected.raw> <seconds>
 * Writes a valid stereo DSD64 (2.8224 MHz) file: 2nd-order 1-bit sigma-delta of a 1 kHz (L) / 2 kHz (R) sine,
 * and <expected.raw> = the byte stream `byos-decode --dsd-raw` must reproduce, in the packing the FFmpeg
 * demuxer delivers:
 *   dsf: LSB-first bytes, planar per packet: [ch0: 4096 bytes][ch1: 4096 bytes] per block; the last partial
 *        block is trimmed to the real sample count (ch0 tail then ch1 tail), file padding dropped.
 *   dff: MSB-first bytes, interleaved one byte per channel (L R L R ...) exactly as in the DSD chunk.
 * Sample count is chosen as a multiple of 8 and NOT a multiple of the 4096-byte block, to exercise the tail. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#define CH 2
#define RATE 2822400
#define BLK 4096
static void w32(FILE *f, uint32_t v) { fwrite(&v, 4, 1, f); }
static void w64(FILE *f, uint64_t v) { fwrite(&v, 8, 1, f); }
static void b32(FILE *f, uint32_t v) { unsigned char b[4] = { v >> 24, v >> 16, v >> 8, v }; fwrite(b, 4, 1, f); }
static void b64(FILE *f, uint64_t v) { b32(f, v >> 32); b32(f, (uint32_t)v); }
int main(int argc, char **argv)
{
    if (argc < 5) return 2;
    int dsf = !strcmp(argv[1], "dsf");
    double sec = atof(argv[4]);
    long nbits = ((long)(sec * RATE) / 8) * 8 + 8 * 123;          /* multiple of 8, ragged vs. block size */
    long nbytes = nbits / 8;
    uint8_t *d[CH];
    double fr[CH] = { 1000, 2000 }, amp[CH] = { 0.4, 0.3 };
    for (int c = 0; c < CH; c++) {
        d[c] = calloc(nbytes, 1);
        double i1 = 0, i2 = 0; int y = 1;
        for (long i = 0; i < nbits; i++) {
            double x = amp[c] * sin(2 * M_PI * fr[c] * i / RATE);
            i1 += x - y; i2 += i1 - y;
            y = i2 >= 0 ? 1 : -1;
            int bit = y > 0;
            /* time order: sample 0 first. dsf = LSB-first (bit0 oldest), dff = MSB-first (bit7 oldest) */
            if (dsf) d[c][i >> 3] |= bit << (i & 7);
            else     d[c][i >> 3] |= bit << (7 - (i & 7));
        }
    }
    FILE *f = fopen(argv[2], "wb"), *e = fopen(argv[3], "wb");
    if (!f || !e) return 1;
    long nblk = (nbytes + BLK - 1) / BLK;
    if (dsf) {
        uint64_t dsize = (uint64_t)nblk * BLK * CH;
        fwrite("DSD ", 4, 1, f); w64(f, 28); w64(f, 28 + 52 + 12 + dsize); w64(f, 0);
        fwrite("fmt ", 4, 1, f); w64(f, 52); w32(f, 1); w32(f, 0); w32(f, 2); w32(f, CH); w32(f, RATE);
        w32(f, 1 /* LSB first */); w64(f, nbits); w32(f, BLK); w32(f, 0);
        fwrite("data", 4, 1, f); w64(f, 12 + dsize);
        for (long b = 0; b < nblk; b++) {
            long off = b * BLK, n = nbytes - off < BLK ? nbytes - off : BLK;
            for (int c = 0; c < CH; c++) {
                uint8_t blk[BLK] = { 0 };
                memcpy(blk, d[c] + off, n);
                fwrite(blk, BLK, 1, f);
                fwrite(d[c] + off, n, 1, e);   /* expected: per packet planar; for the last packet n bytes per channel */
            }
        }
    } else {
        uint64_t dsz = (uint64_t)nbytes * CH;
        uint64_t prop = 4 + (12 + 4) + (12 + 2 + 8) + (12 + 4 + 1 + 14 + 1);   /* SND  + FS   + CHNL + CMPR(padded) */
        fwrite("FRM8", 4, 1, f); b64(f, 4 + 16 + (12 + prop) + (12 + dsz)); fwrite("DSD ", 4, 1, f);
        fwrite("FVER", 4, 1, f); b64(f, 4); b32(f, 0x01050000);
        fwrite("PROP", 4, 1, f); b64(f, prop); fwrite("SND ", 4, 1, f);
        fwrite("FS  ", 4, 1, f); b64(f, 4); b32(f, RATE);
        fwrite("CHNL", 4, 1, f); b64(f, 2 + 8); fputc(0, f); fputc(CH, f); fwrite("SLFTSRGT", 8, 1, f);
        fwrite("CMPR", 4, 1, f); b64(f, 4 + 1 + 14); fwrite("DSD ", 4, 1, f); fputc(14, f); fwrite("not compressed", 14, 1, f); fputc(0, f);
        fwrite("DSD ", 4, 1, f); b64(f, dsz);
        for (long i = 0; i < nbytes; i++)
            for (int c = 0; c < CH; c++) { fputc(d[c][i], f); fputc(d[c][i], e); }
    }
    fclose(f); fclose(e);
    return 0;
}
