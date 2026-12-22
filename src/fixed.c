#include "fixed.h"
#include "gen.h"
#include "error.h"
#include "cpu.h"

bool fixed_arm_crc(const struct gen *g, unsigned int size)
{
    return !g->rust && size >= 4 && size <= 64 && arm_crc32(g);
}

bool fixed_clmul(const struct gen *g, unsigned int size)
{
    if (!uses_clmul(g) || size < 9 || size > 256) return false;
    if (g->fold.kind != FOLD_NONE && size >= g->fold.cutoff) return false;
    return size >= 16 || (g->m.width <= 32 && 8 * (size - 8) + g->m.width <= 64);
}

bool has_fixed_clmul(const struct gen *g)
{
    for (unsigned int i = 0; i < g->fixed.count; i++) {
        if (fixed_clmul(g, g->fixed.sizes[i])) return true;
    }
    return false;
}

/* Only complete blocks need the shared reducer with a separate seed. */
bool has_fixed_blocks(const struct gen *g)
{
    for (unsigned int i = 0; i < g->fixed.count; i++) {
        unsigned int size = g->fixed.sizes[i];
        if (size >= 16 && fixed_clmul(g, size)) return true;
    }
    return false;
}

/*
 * Let h be the prefix length in bits before the last 64 input bits.
 * With h + width <= 64, one 64-bit window of the Barrett reciprocal
 * covers every prefix coefficient that can reach the remainder. For
 * reflected inputs the final product uses only the top width bits of
 * the quotient. For normal inputs it uses only the bottom width bits.
 *
 * XOR the entire register into the masked prefix, even if it extends
 * into the last word. The same window covers those extra bits because
 * 2 * width <= 64. The last load therefore needs no seed adjustment.
 */
static struct short_reduction short_reduction(const struct model *m, unsigned int size)
{
    unsigned int h = 8 * (size - 8);
    struct reduction r = clmul_reduction(m);
    unsigned int shift = m->refin ? 64 - h : h;
    struct short_reduction s;
    s.mask = m->refin ? width_mask(h) : ~width_mask(64 - h);
    s.first = (r.hi << shift) | (r.lo >> (64 - shift));
    s.last = m->refin ? r.lo : r.hi;
    s.poly = r.poly;
    return s;
}

/*
 * Specialize just the tail of a portable update. For full words the
 * ordinary loop already does the work. C interleaved also packs tails
 * of four or more bytes into one word.
 */
unsigned int fixed_tail(const struct gen *g, unsigned int size)
{
    if (size == 1 || (uses_clmul(g) && size < 4)) return size;
    if (g->algo == ALGO_XOR_SHIFT && size == 4) return size;
    if (size > 64) return 0;
    if (g->algo == ALGO_INTERLEAVED) {
        if (size <= 8) return size;
        unsigned int tail = size % 8;
        if (tail >= 2 && (g->rust || tail < 4)) return tail;
    }
    if (g->algo == ALGO_WORD && size % 4 >= 2) return size % 4;
    return 0;
}

struct fixed_plan plan_fixed(const struct gen *g, unsigned int size)
{
    struct fixed_plan p = {0};

    if (!fixed_clmul(g, size)) fail("internal error: invalid fixed CLMUL size");
    p.size = size;
    if (size < 16) {
        p.short_crc = short_reduction(&g->m, size);
        return p;
    }
    p.blocks = size / 16;
    unsigned int limit = sizeof(p.advance) / sizeof(p.advance[0]);
    p.lanes = p.blocks < limit ? p.blocks : limit;
    p.tail = size % 16;
    p.seed = clmul_seed(&g->m, size);

    /* Count the complete blocks following the final block in each lane. */
    for (unsigned int i = 0; i < p.lanes; i++) {
        unsigned int after = (p.blocks - 1 - i) % p.lanes;
        p.advance[i] = 8 * (16 * after + p.tail);
    }

    /* The load at size - 16 overlaps the last block. Keep only the new bytes. */
    unsigned int bits = 8 * p.tail;
    if (g->m.refin || clmul_reverse_last(&g->m)) {
        p.mask.hi = ~width_mask(bits < 64 ? 64 - bits : 0);
        p.mask.lo = ~width_mask(128 - bits);
    } else {
        p.mask.hi = width_mask(bits > 64 ? bits - 64 : 0);
        p.mask.lo = width_mask(bits);
    }
    return p;
}
