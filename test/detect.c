/*
 * Exercise the C hook with a fresh cache per invocation. In a separate
 * selection test, intercept calls before any target-specific instructions
 * so even masks that overstate the host's capabilities can be checked.
 */
#include <assert.h>
#include <pthread.h>
#include <stdlib.h>
#if defined(__linux__) && defined(__aarch64__)
#include <sys/auxv.h>
#include <asm/hwcap.h>
#endif
#include "crc.h"
#include "slow.h"

enum route { NONE, TABLE, BASIC, SHUFFLE_OR_PMULL, FOLD, WIDE, WIDE_XOR, ADVANCE, FIXED, FIXED_HARDWARE, HARDWARE, HYBRID };
static enum route selected;
static int simulate, concurrent;
static unsigned int calls;
static uint8_t provider_mask;
static unsigned char *cache_ptr;

uint8_t crc_cpu_detect(void)
{
    __atomic_fetch_add(&calls, 1, __ATOMIC_RELAXED);
    return provider_mask;
}

static int observe(enum route route)
{
    if (!concurrent) selected = route;
    return simulate;
}

#include "instrumented.c"

/* A regression that disables all probes must not pass as a portable build. */
#if !defined(CRC_NO_CLMUL) && __GCC_ATOMIC_CHAR_LOCK_FREE == 2 && !defined(CRC_CPU_ATOMICS)
#if defined(__x86_64__) && defined(__SSE2__) && (__GNUC__ >= 10 || __clang_major__ >= 12)
#error Missing x86-64 CPU detection
#elif defined(__AARCH64EL__) && defined(__ARM_NEON) && (__GNUC__ >= 13 || __clang_major__ >= 19)
#error Missing AArch64 CPU detection
#endif
#endif

static uint8_t available(void)
{
    uint8_t bits = 0;
#if defined(__x86_64__)
    if (__builtin_cpu_supports("pclmul")) bits |= UC_CPU_PCLMULQDQ;
    if (__builtin_cpu_supports("ssse3")) bits |= UC_CPU_SSSE3;
    if (__builtin_cpu_supports("avx2")) bits |= UC_CPU_AVX2;
#ifdef CRC_WIDE_TARGET
    if (__builtin_cpu_supports("vpclmulqdq")) bits |= UC_CPU_VPCLMULQDQ;
    if (__builtin_cpu_supports("avx512bw")) bits |= UC_CPU_AVX512BW;
#endif
#elif defined(__linux__) && defined(__aarch64__)
    unsigned long flags = getauxval(AT_HWCAP);
    if (flags & HWCAP_CRC32) bits |= UC_CPU_CRC32;
    if ((flags & HWCAP_AES) && (flags & HWCAP_PMULL)) bits |= UC_CPU_AES_PMULL;
#endif
    return bits;
}

static unsigned int known(void)
{
    unsigned int bits = 0;
#ifdef __PCLMUL__
    bits |= UC_CPU_PCLMULQDQ;
#endif
#ifdef __SSSE3__
    bits |= UC_CPU_SSSE3;
#endif
#ifdef __AVX2__
    bits |= UC_CPU_AVX2;
#endif
#ifdef __AVX512BW__
    bits |= UC_CPU_AVX512BW;
#endif
#ifdef __VPCLMULQDQ__
    bits |= UC_CPU_VPCLMULQDQ;
#endif
#ifdef __ARM_FEATURE_CRC32
    bits |= UC_CPU_CRC32;
#endif
#ifdef __ARM_FEATURE_AES
    bits |= UC_CPU_AES_PMULL;
#endif
    return bits;
}

static unsigned int useful(void)
{
#if defined(CRC_CLMUL) && defined(__x86_64__)
#ifdef CRC_WIDE_TARGET
    return UC_CPU_PCLMULQDQ | UC_CPU_SSSE3 | (UC_CPU_AVX2) | UC_CPU_AVX512BW | UC_CPU_VPCLMULQDQ;
#else
    return UC_CPU_PCLMULQDQ | UC_CPU_SSSE3 | (CUTOFF ? (UC_CPU_AVX2) : 0);
#endif
#elif defined(__aarch64__)
    unsigned int bits = 0;
#ifdef CRC_CLMUL
    bits |= UC_CPU_AES_PMULL;
#endif
#ifdef CRC_ARM_CRC
    bits |= UC_CPU_CRC32;
#endif
    return bits;
#else
    return 0;
#endif
}

static unsigned int should_probe(void)
{
#ifdef CRC_CPU_ATOMICS
    return (known() & useful()) != useful();
#else
    return 0;
#endif
}

#ifndef NEON_CUTOFF
#define NEON_CUTOFF 0
#endif
#if defined(__aarch64__)
static const size_t cutoff = NEON_CUTOFF;
#else
static const size_t cutoff = CUTOFF;
#endif

static const size_t wide_min = WIDE_XOR_MIN;

static enum route expected(unsigned int bits, size_t len)
{
    if (len < 4) return NONE;
    if (bits & UC_CPU_CRC32) {
        return len >= 960 && (bits & UC_CPU_AES_PMULL) ? HYBRID : HARDWARE;
    }
    if (bits & UC_CPU_AES_PMULL) {
        return cutoff && len >= cutoff ? FOLD : SHUFFLE_OR_PMULL;
    }
    if (!(bits & UC_CPU_PCLMULQDQ)) return TABLE;
    if (!(bits & UC_CPU_SSSE3)) return BASIC;
    unsigned int wide = (UC_CPU_AVX2) | UC_CPU_AVX512BW | UC_CPU_VPCLMULQDQ;
    if (len >= 256 && (bits & wide) == wide) {
        if (wide_min && len >= wide_min) return WIDE_XOR;
#ifdef MIXED_AVX2
        return WIDE;
#else
        if (wide_min || !cutoff || len < cutoff) return WIDE;
#endif
    }
    if (cutoff && (bits & (UC_CPU_AVX2)) && len >= cutoff) return FOLD;
    return SHUFFLE_OR_PMULL;
}

static uint8_t data[65537];

static void check(size_t len, unsigned int bits)
{
    const uint8_t *p = data + 1;
    selected = NONE;
    uint64_t result = crc_calc(p, len);
    assert(selected == expected(bits, len));
    if (!simulate) {
        size_t cut = len / 3;
        assert(result == slow_calc(p, len));
        selected = NONE;
        assert(result == crc_final(crc_update(crc_init(), p, len)));
        assert(selected == expected(bits, len));
        assert(result == crc_final(crc_update(crc_update(crc_init(), p, cut),
                                             p + cut, len - cut)));
    }
}

static void routes(void)
{
    unsigned int required = useful() & (UC_CPU_PCLMULQDQ | UC_CPU_AES_PMULL);
    unsigned int bits = known() & useful();
    unsigned int probe = should_probe();
    if (probe) bits |= provider_mask & useful();
    assert(crc_next(crc_init(), 42) == slow_next(slow_init(), 42));
    for (size_t n = 0; n < 4; n++) check(n, bits);
    assert(crc_combine(1, 1, 0) == slow_combine(1, 1, 0));
    assert(selected == NONE);
    assert(!calls);

    /* A combine-first probe must also cache the update features. */
    uint64_t result = crc_combine(1, 0, UINT64_C(1) << 63);
    assert(selected == (FAST_COMBINE && (bits & required) ? ADVANCE : NONE));
    assert(calls == (probe && FAST_COMBINE && required && !(known() & required)));
    if (!simulate) assert(result == slow_combine(1, 0, UINT64_C(1) << 63));
    check(65536, bits);
    assert(calls == probe);
    check(4, bits);
    check(255, bits);
    check(256, bits);
    if (wide_min) {
        check(wide_min - 1, bits);
        check(wide_min, bits);
    }

    selected = NONE;
    uint64_t short_crc = crc_calc_8(data + 1);
    if (bits & UC_CPU_CRC32) assert(selected == FIXED_HARDWARE);
    if (!simulate) assert(short_crc == slow_calc(data + 1, 8));

    /* With PCLMUL alone, normal CRCs may still use the basic kernel. */
    selected = NONE;
    uint64_t fixed = crc_calc_60(data + 1);
    if (bits & UC_CPU_CRC32) {
        assert(selected == FIXED_HARDWARE);
    } else if (bits & UC_CPU_PCLMULQDQ) {
        assert(selected == FIXED || (selected == BASIC && !(bits & UC_CPU_SSSE3)));
    } else if (bits & UC_CPU_AES_PMULL) {
        assert(selected == FIXED);
    } else {
        assert(selected == expected(bits, 60));
    }
    if (!simulate) {
        /* Fixed calls must share the cached mask with the ordinary API. */
        assert(fixed == slow_calc(data + 1, 60));
        assert(crc_update_4097(crc_update_60(crc_init(), data), data + 60) ==
               slow_update(slow_init(), data, 4157));
        for (size_t n = 5; n <= 513; n++) check(n, bits);
        if (bits & UC_CPU_CRC32) {
            for (size_t n = 959; n <= 1201; n++) check(n, bits);
        }
        if (cutoff) {
            for (size_t n = cutoff - 1; n <= cutoff + 1; n++) check(n, bits);
        }
    }
    assert(calls == probe);
    if (probe) assert(cache_ptr && *cache_ptr == (128 | bits));
}

static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;

static void *worker(void *arg)
{
    pthread_mutex_lock(&gate);
    pthread_mutex_unlock(&gate);
    assert(crc_calc(data, sizeof(data)) == slow_calc(data, sizeof(data)));
    return arg;
}

static void race(void)
{
    pthread_t threads[4];
    concurrent = 1;
    pthread_mutex_lock(&gate);
    for (int i = 0; i < 4; i++) assert(!pthread_create(&threads[i], NULL, worker, NULL));
    pthread_mutex_unlock(&gate);
    for (int i = 0; i < 4; i++) assert(!pthread_join(threads[i], NULL));
    unsigned int count = calls;
    if (should_probe()) assert(count >= 1 && count <= 4);
    else assert(!count);
    worker(NULL);
    assert(count == calls);
}

int main(int argc, char **argv)
{
    assert(UC_CPU_PCLMULQDQ == 1 && UC_CPU_SSSE3 == 2 &&
           (UC_CPU_AVX2) == 4 && UC_CPU_AES_PMULL == 8 && UC_CPU_CRC32 == 16 &&
           UC_CPU_VPCLMULQDQ == 32 && UC_CPU_AVX512BW == 64);
    for (size_t i = 0; i < sizeof(data); i++) data[i] = (uint8_t)(i ^ (i >> 7));
    if (argc == 1) {
        /* Only the single-threaded selection test resets the private cache. */
        simulate = 1;
        for (unsigned int i = 0; i < 256; i++) {
            if (cache_ptr) *cache_ptr = 0;
            calls = 0;
            provider_mask = (uint8_t)i;
            routes();
        }
    } else {
        provider_mask = (uint8_t)atoi(argv[1]) & available();
        if (argc > 2) race();
        else routes();
    }
    return 0;
}
