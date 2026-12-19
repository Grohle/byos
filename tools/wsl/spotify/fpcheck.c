/* fpcheck.c - is the FPU real or emulated by the kernel? 50 M dependent float multiply-adds:
 * with a hardware FPU (XBurst, QEMU 24Kf) ~0.1-0.3 s of CPU; with kernel FP emulation ~10-100x
 * more. Used by vm_bench.sh to read the decode benchmarks correctly. */
#include <stdio.h>
#include <time.h>
int main(void)
{
    volatile float a = 1.0001f, b = 0.9999f; float x = 1.0f;
    clock_t c0 = clock();
    for (int i = 0; i < 50000000; i++) x = x * a + b * 1e-9f;
    printf("fpcheck: 50M fmadd in %.2f s CPU (x=%g)\n", (double)(clock() - c0) / CLOCKS_PER_SEC, x);
    volatile int ia = 3; int y = 1; c0 = clock();
    for (int i = 0; i < 50000000; i++) y = y * ia + 1;
    printf("intcheck: 50M imadd in %.2f s CPU (y=%d)\n", (double)(clock() - c0) / CLOCKS_PER_SEC, y);
    return 0;
}
