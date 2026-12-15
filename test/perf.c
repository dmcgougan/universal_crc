/*
 * Speed of generated CRC code; test/perf.sh builds this with each generated
 * crc.c. Prints the throughput for 64 KiB buffers in GB/s, then the time of
 * one call for 64-byte buffers in nanoseconds.
 *
 * Optional arguments add timings in ns for other buffer sizes. PERF_SWEEP
 * prints only the requested sizes, one time in ns and checksum in hex per line.
 * Each time is the best of PERF_RUNS runs after calibrating the call count
 * to reach PERF_MS milliseconds. By default the buffer stays in cache.
 * PERF_STREAM_MIB moves successive calls through a larger buffer.
 * PERF_COPY copies each chunk before computing its CRC. PERF_COPY_ONLY
 * times the same copies without computing a CRC.
 * PERF_SCAN measures a read-only XOR scan using the same timing loop.
 */

#define _POSIX_C_SOURCE 199309L

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#ifndef PERF_MS
#define PERF_MS 20
#endif
#ifndef PERF_RUNS
#define PERF_RUNS 7
#endif
#if PERF_MS < 1 || PERF_RUNS < 1
#error PERF_MS and PERF_RUNS must be positive
#endif
#ifndef PERF_STREAM_MIB
#define PERF_STREAM_MIB 0
#endif
#if PERF_STREAM_MIB < 0 || PERF_STREAM_MIB > SIZE_MAX / 1048576
#error Invalid stream size
#endif

enum { SIZE = 64 * 1024 };
#if PERF_STREAM_MIB
#define REGION ((size_t)PERF_STREAM_MIB * 1048576)
#else
#define REGION SIZE
#endif

#if defined(PERF_COPY_ONLY) && !defined(PERF_COPY)
#define PERF_COPY
#endif
#if defined(PERF_COPY) || defined(PERF_SCAN)
#include <string.h>
#endif

#ifdef PERF_COPY
static uint8_t *destination;
/* Keep every memcpy call in both the baseline and the CRC measurements. */
static void *(*volatile copy_chunk)(void *, const void *, size_t) = memcpy;
#endif

#ifdef PERF_COPY_ONLY
#define CALC(data, len) 0
#elif defined(PERF_SCAN)

static uint64_t scan_words(const uint8_t *p, size_t n)
{
    uint64_t sum = 0;
    while (n >= 8) {
        uint64_t word;
        memcpy(&word, p, 8);
        sum ^= word;
        p += 8;
        n -= 8;
    }
    while (n--) {
        sum ^= *p++;
    }
    return sum;
}

#if defined(__x86_64__) && defined(__GNUC__)
#include <immintrin.h>

__attribute__((target("avx2")))
static uint64_t scan_avx2(const uint8_t *p, size_t n)
{
    __m256i a = _mm256_setzero_si256();
    __m256i b = a, c = a, d = a;

    while (n >= 128) {
        a = _mm256_xor_si256(a, _mm256_loadu_si256((const void *)p));
        b = _mm256_xor_si256(b, _mm256_loadu_si256((const void *)(p + 32)));
        c = _mm256_xor_si256(c, _mm256_loadu_si256((const void *)(p + 64)));
        d = _mm256_xor_si256(d, _mm256_loadu_si256((const void *)(p + 96)));
        p += 128;
        n -= 128;
    }
    a = _mm256_xor_si256(_mm256_xor_si256(a, b), _mm256_xor_si256(c, d));
    while (n >= 32) {
        a = _mm256_xor_si256(a, _mm256_loadu_si256((const void *)p));
        p += 32;
        n -= 32;
    }
    __m128i sum = _mm_xor_si128(_mm256_castsi256_si128(a), _mm256_extracti128_si256(a, 1));
    sum = _mm_xor_si128(sum, _mm_srli_si128(sum, 8));
    return (uint64_t)_mm_cvtsi128_si64(sum) ^ scan_words(p, n);
}
#endif

/* Keep the compiler from hoisting scans of the same input out of the loop. */
static uint64_t (*volatile scan)(const uint8_t *, size_t) = scan_words;
#define CALC(data, len) scan((data), (len))
#elif defined(PERF_ZLIB)
#include <zlib.h>
#define CALC(data, len) crc32(0, (data), (uInt)(len))
#elif defined(PERF_ZLIB_NG)
#include <zlib-ng.h>
#define CALC(data, len) zng_crc32(0, (data), (uint32_t)(len))
#elif defined(PERF_RUST)
extern uint64_t rust_crc(const void *, size_t);
#define CALC(data, len) rust_crc((data), (len))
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

static inline uint64_t process(const uint8_t *data, size_t pos, size_t len)
{
#ifdef PERF_COPY
    copy_chunk(destination + pos, data + pos, len);
    data = destination;
#endif
    return CALC(data + pos, len);
}

static double run(const uint8_t *data, size_t len, unsigned long calls, size_t *cursor)
{
    size_t pos = *cursor;
    double start = now();
    uint64_t sum = 0;

    for (unsigned long i = 0; i < calls; i++) {
        sum += process(data, pos, len);
        if (PERF_STREAM_MIB) {
            pos += len;
            if (pos > REGION - len) {
                pos = 0;
            }
        }
    }
    *cursor = pos;
    sink = sum;
    return now() - start;
}

/* Best time of one call, in seconds */
static double time_per_call(const uint8_t *data, size_t len)
{
    unsigned long calls = 1;
    /* Continue across samples even when one run covers only part of the buffer. */
    size_t cursor = 0;
    double best;

    while (run(data, len, calls, &cursor) < PERF_MS / 1000.0) {
        calls *= 2;
    }
    best = run(data, len, calls, &cursor);
    for (int i = 1; i < PERF_RUNS; i++) {
        double t = run(data, len, calls, &cursor);
        if (t < best) {
            best = t;
        }
    }
    return best / (double)calls;
}

int main(int argc, char **argv)
{
#if defined(PERF_SCAN) && defined(__x86_64__) && defined(__GNUC__)
    if (__builtin_cpu_supports("avx2")) {
        scan = scan_avx2;
    }
#endif
#ifdef PERF_SWEEP
    if (argc < 2) {
        return 1;
    }
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] < '0' || argv[i][0] > '9') {
            return 1;
        }
    }
#endif
    uint8_t *data = malloc(REGION);
    uint32_t x = 12345;

    if (!data) {
        return 1;
    }
#ifdef PERF_COPY
    destination = malloc(REGION);
    if (!destination) {
        free(data);
        return 1;
    }
    /* Fault in the destination pages before timing. */
    memset(destination, 0xff, REGION);
#endif
    for (size_t i = 0; i < REGION; i++) {
        x = x * 1103515245 + 12345;
        data[i] = (uint8_t)(x >> 16);
    }

#ifndef PERF_SWEEP
    printf("%.2f %.1f", SIZE / time_per_call(data, SIZE) * 1e-9,
           time_per_call(data, 64) * 1e9);
#endif
    int status = 0;
    for (int i = 1; i < argc; i++) {
        char *end;
        unsigned long len = strtoul(argv[i], &end, 10);
        if (!len || len > SIZE || *end) {
            status = 1;
            break;
        }
#ifdef PERF_SWEEP
        double ns = time_per_call(data, len) * 1e9;
        uint64_t check = process(data, 0, len);
#ifdef PERF_COPY
        if (memcmp(destination, data, len) || check != CALC(data, len)) {
            fprintf(stderr, "Copy verification failed at %lu bytes\n", len);
            status = 1;
            break;
        }
#endif
        printf("%.6f %llx\n", ns, (unsigned long long)check);
#else
        printf(" %.1f", time_per_call(data, len) * 1e9);
#endif
    }
#ifndef PERF_SWEEP
    putchar('\n');
#endif
#ifdef PERF_COPY
    free(destination);
#endif
    free(data);
    return status;
}
