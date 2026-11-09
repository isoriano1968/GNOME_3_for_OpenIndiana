/* the boot block's loop in C: 100M x (add, eor, rol 3, subq, bne) */
#include <stdio.h>
#include <time.h>
int main(void){ volatile unsigned n = 100000000u; unsigned c = n, a = 1, b = 7, d = 3;
 struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
 while (c) { b += a; d ^= b; d = (d << 3) | (d >> 29); __asm__ volatile("" : "+r"(a), "+r"(b), "+r"(d), "+r"(c)); c--; }
 clock_gettime(CLOCK_MONOTONIC, &t1);
 printf("cloop_seconds=%.3f (%u)\n", (t1.tv_sec-t0.tv_sec)+(t1.tv_nsec-t0.tv_nsec)/1e9, d); return 0; }
