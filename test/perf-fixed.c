/*
 * Shared C and Rust timing loop for perf-fixed.py. All implementations enter
 * through the same indirect call in a separate translation unit.
 */
#include "perf-clock.h"

typedef uint64_t function(uint64_t state, const uint8_t *data, size_t len);

struct measurement {
    size_t len;
    const char *name;
    function *call;
    function *reference;
    int chained;
    size_t calls;
};

#include "cases.h"

static uint32_t random_state = 12345;
static volatile uint64_t sink;
static uint64_t seeds[16];

static uint32_t next_random(void)
{
    random_state = random_state * 1664525 + 1013904223;
    return random_state;
}

/* Consecutive chained records, or independent records at offsets 0 through 15. */
static struct timing measure(const struct measurement *m, const uint8_t *data)
{
    size_t len = m->len;
    uint64_t sum = seeds[0];
    struct counter before = read_counter();
    double start = now();

    if (m->chained) {
        size_t pos = 13;
        for (size_t i = 0; i < m->calls; i++) {
            sum = m->call(sum, data + pos, len);
            pos += len;
            if (pos >= 16384) pos = 13;
        }
    } else {
        for (size_t i = 0; i < m->calls; i++) {
            sum += m->call(seeds[i & 15], data + (i & 15), len);
        }
    }
    sink = sum;
    return finish(start, before);
}

int main(void)
{
    open_counter();
    static uint8_t data[16384 + 65535];
    const size_t count = sizeof(cases) / sizeof(cases[0]);

    for (size_t i = 0; i < sizeof(data); i++) {
        data[i] = (uint8_t)(next_random() >> 24);
    }
    for (size_t i = 0; i < 16; i++) {
        seeds[i] = general_update(initial(), data, i);
    }
    for (size_t i = 0; i < count; i++) {
        struct measurement *m = &cases[i];
        for (size_t j = 0; j < 16; j++) {
            if (m->call(seeds[j], data + j, m->len) !=
                m->reference(seeds[j], data + j, m->len)) {
                fprintf(stderr, "Mismatch at %zu bytes, %s, offset %zu\n", m->len, m->name, j);
                return 1;
            }
        }
        m->calls = 1;
        while (measure(m, data).seconds < PERF_MS / 1000.0) m->calls *= 2;
    }
    for (unsigned int round = 0; round < PERF_RUNS; round++) {
        for (size_t i = count - 1; i; i--) {
            size_t j = next_random() % (i + 1);
            struct measurement tmp = cases[i];
            cases[i] = cases[j];
            cases[j] = tmp;
        }
        for (size_t i = 0; i < count; i++) {
            struct measurement *m = &cases[i];
            struct timing t = measure(m, data);
            printf("%zu %s %.6f %.6f\n", m->len, m->name,
                   t.seconds * 1e9 / (double)m->calls, t.cycles / (double)m->calls);
        }
    }
    return 0;
}
