/*
 * Speed of generated CRC code; test/perf.sh builds this with each generated
 * crc.c. Prints the throughput for 64 KiB buffers in GB/s, then the time of
 * one call for 64-byte buffers in nanoseconds.
 *
 * Each figure is the best of several runs of at least 20 ms, with the data
 * in the cache. Built with -DPERF_ZLIB, it measures zlib's crc32() instead.
 */

#define _POSIX_C_SOURCE 199309L

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#ifdef PERF_ZLIB
#include <zlib.h>
#define CALC(data, len) crc32(0, (data), (uInt)(len))
#else
#include "crc.h"
#define CALC(data, len) crc_calc((data), (len))
#endif

static double now(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

static volatile uint64_t sink;

static double run(const uint8_t *data, size_t len, unsigned long calls)
{
    double start = now();
    uint64_t sum = 0;

    for (unsigned long i = 0; i < calls; i++) {
        sum += CALC(data, len);
    }
    sink = sum;
    return now() - start;
}

/* Best time of one call, in seconds */
static double time_per_call(const uint8_t *data, size_t len)
{
    unsigned long calls = 1;
    double best;

    while (run(data, len, calls) < 0.02) {
        calls *= 2;
    }
    best = run(data, len, calls);
    for (int i = 0; i < 6; i++) {
        double t = run(data, len, calls);
        if (t < best) {
            best = t;
        }
    }
    return best / (double)calls;
}

int main(void)
{
    enum { SIZE = 64 * 1024 };
    uint8_t *data = malloc(SIZE);
    uint32_t x = 12345;

    if (!data) {
        return 1;
    }
    for (size_t i = 0; i < SIZE; i++) {
        x = x * 1103515245 + 12345;
        data[i] = (uint8_t)(x >> 16);
    }

    printf("%.2f %.1f\n", SIZE / time_per_call(data, SIZE) * 1e-9,
           time_per_call(data, 64) * 1e9);
    free(data);
    return 0;
}
