/*
 * Put each end of the input against an inaccessible page in turn.
 * In particular, the overlapping load for a partial block must stay in bounds.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
#include "crc.h"
#include "slow.h"

#ifdef UC_CPU_PCLMULQDQ
/* Exercise the basic x86 kernel even on hosts that support SSSE3. */
uint8_t crc_cpu_detect(void)
{
#ifdef __x86_64__
    if (__builtin_cpu_supports("pclmul")) return UC_CPU_PCLMULQDQ;
#endif
    return 0;
}
#endif

static int check(const uint8_t *data, size_t size, size_t len)
{
    size_t cut = len / 3;
    for (int end = 0; end <= 1; end++) {
        const uint8_t *p = end ? data + size - len : data;
        /* Feed a prefix so the accelerated call starts from a running state. */
        uint64_t want = slow_update(slow_update(slow_init(), data, 37), p, len);
        /* test.sh supplies the same sizes to the generator and this driver. */
#define FIXED(n) \
        if (len == (n) && (crc_update_##n(crc_update(crc_init(), data, 37), p) != want || \
                           crc_calc_##n(p) != slow_calc(p, len))) { \
            fprintf(stderr, "Fixed-size CRC mismatch, length %zu\n", len); \
            return 1; \
        }
#include "fixed.inc"
#undef FIXED
        if (crc_update(crc_update(crc_init(), data, 37), p, len) != want ||
            crc_update(crc_update(crc_init(), p, cut), p + cut, len - cut) !=
                crc_update(crc_init(), p, len) ||
            (len <= 256 && crc_calc(p, len) != slow_calc(p, len))) {
            fprintf(stderr, "CRC mismatch at %s of buffer, length %zu\n",
                    end ? "end" : "start", len);
            return 1;
        }
    }
    return 0;
}

int main(void)
{
    static const size_t points[] = { POINTS, 65536 };
    long page = sysconf(_SC_PAGESIZE);
    if (page < 256) {
        return 1;
    }
    size_t guard = (size_t)page;
    size_t size = guard;
    for (size_t i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
        while (size < points[i] + 17) {
            size += guard;
        }
    }
    uint8_t *map = mmap(NULL, size + 2 * guard, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (map == MAP_FAILED || mprotect(map + guard, size, PROT_READ | PROT_WRITE)) {
        perror("guard pages");
        return 1;
    }
    uint8_t *data = map + guard;
    for (size_t i = 0; i < size; i++) {
        data[i] = (uint8_t)(i ^ (i >> 8) ^ (i >> 16));
    }
    for (size_t len = 0; len <= 769; len++) {
        if (check(data, size, len)) {
            return 1;
        }
    }
    for (size_t i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
        size_t edge = points[i];
        if (!edge) {
            continue;
        }
        for (size_t len = edge - 1; len <= edge + 17; len++) {
            if (check(data, size, len)) {
                return 1;
            }
        }
    }
    return munmap(map, size + 2 * guard) != 0;
}
