/* pin_time.c - how long one PIN check takes on this board: hashes a PIN once, then verifies it N times.
 * Usage: pin_time [N]   (default 5).  Prints the milliseconds per verify, the cost the lockout screen waits for. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "../common/pin_hash.h"

static double ms_since(const struct timespec *a)
{
    struct timespec b;
    clock_gettime(CLOCK_MONOTONIC, &b);
    return (double)(b.tv_sec - a->tv_sec) * 1000.0 + (double)(b.tv_nsec - a->tv_nsec) / 1e6;
}

int main(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) : 5;
    if (n < 1) n = 1;
    char h[200];
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    if (pin_hash("0000", h, sizeof h) != 0) { fprintf(stderr, "pin_time: hashing failed\n"); return 1; }
    printf("hash: %.1f ms  (%s)\n", ms_since(&t), h);
    clock_gettime(CLOCK_MONOTONIC, &t);
    for (int i = 0; i < n; i++)
        if (!pin_verify("0000", h)) { fprintf(stderr, "pin_time: verify failed\n"); return 1; }
    printf("verify: %.1f ms each over %d runs\n", ms_since(&t) / n, n);
    return 0;
}
