#include "xor_shift.h"
#include "error.h"

/*
 * Represent a sequence of XORs and shifts in one direction by a polynomial
 * in the shift operator x. Discard x^bits and higher terms. Starting at 1,
 * adding each remaining term separately always works. Search backwards for
 * shorter chains, optionally reusing the first intermediate 1 + x^seed.
 */
enum { SHIFT_SLOTS = 8, SHIFT_DEPTH = 8 };

enum shift_source { INPUT_BIT, SEED_PAIR, ACCUMULATOR };

struct shift_path {
    reg_t value;
    enum shift_source source[SHIFT_DEPTH];
    unsigned int distance[SHIFT_DEPTH];
};

static unsigned int shift_weight(reg_t x)
{
    x -= (x >> 1) & UINT64_C(0x5555555555555555);
    x = (x & UINT64_C(0x3333333333333333)) + ((x >> 2) & UINT64_C(0x3333333333333333));
    x = (x + (x >> 4)) & UINT64_C(0x0f0f0f0f0f0f0f0f);
    return (unsigned int)((x * UINT64_C(0x0101010101010101)) >> 56);
}

static void shift_append(struct shift_chain *chain, enum shift_source source, unsigned int k)
{
    unsigned int i = chain->count++;
    unsigned int index = source == ACCUMULATOR ? i : source == SEED_PAIR ? 1 : 0;
    chain->steps[i] = (struct shift_step){ i, index, k };
}

static void shift_terms(struct shift_chain *chain, reg_t terms)
{
    for (unsigned int k = 1; (terms >>= 1) != 0; k++) {
        if (terms & 1) shift_append(chain, INPUT_BIT, k);
    }
}

/* Count shifts that must wait for the immediately preceding result. */
static unsigned int dependent_shifts(const struct shift_chain *chain)
{
    unsigned int count = 0;
    for (unsigned int i = 0; i < chain->count; i++) {
        if (chain->steps[i].source == i) count++;
    }
    return count;
}

/* Invert multiplication by 1 + x^k using (1 + x^k)^2 = 1 + x^(2k). */
static reg_t undo_shift(reg_t v, unsigned int k, unsigned int bits)
{
    for (; k < bits; k *= 2) v ^= v << k;
    return v;
}

static void search_shifts(struct shift_chain *best, reg_t target, unsigned int bits,
                          unsigned int seed, uint32_t salt, bool ties)
{
    struct shift_path pool[2][SHIFT_SLOTS];
    unsigned int n = 1, base = seed != 0;
    reg_t pair = seed ? 1 ^ ((reg_t)1 << seed) : 1;
    reg_t mask = width_mask(bits);

    pool[0][0] = (struct shift_path){ .value = target };
    for (unsigned int d = 0; d < SHIFT_DEPTH && d + 1 + base < best->count + ties; d++) {
        struct shift_path *src = pool[d & 1], *dst = pool[1 - (d & 1)];
        uint32_t scores[SHIFT_SLOTS];

        for (unsigned int i = 0; i < SHIFT_SLOTS; i++) scores[i] = UINT32_MAX;
        for (unsigned int j = 0; j < n; j++) {
            reg_t v = src[j].value;
            for (int a = ACCUMULATOR; a >= INPUT_BIT; a--) {
                enum shift_source source = (enum shift_source)a;
                unsigned int end = source != SEED_PAIR ? bits : seed ? bits - seed : 1;
                for (unsigned int k = 1; k < end; k++) {
                    reg_t z = source == ACCUMULATOR ? undo_shift(v, k, bits) :
                              v ^ ((source == SEED_PAIR ? pair : 1) << k);
                    z &= mask;
                    reg_t rest = z ^ pair;
                    unsigned int weight = shift_weight(rest);

                    /* Complete the prefix directly and replay the suffix in reverse. */
                    if (weight + d + 1 + base < best->count + ties) {
                        struct shift_chain candidate = { 0 };
                        if (seed) shift_append(&candidate, INPUT_BIT, seed);
                        shift_terms(&candidate, rest);
                        shift_append(&candidate, source, k);
                        for (unsigned int i = d; i; i--) {
                            shift_append(&candidate, src[j].source[i-1], src[j].distance[i-1]);
                        }
                        if (candidate.count < best->count ||
                            dependent_shifts(&candidate) < dependent_shifts(best)) {
                            *best = candidate;
                        }
                        if (!rest && !ties) return;
                    }

                    /*
                     * Keep a few distinct candidates. Favor sparse residuals
                     * and pairs of terms that one shifted seed can remove.
                     * Vary collisions between passes to explore other paths.
                     */
                    uint32_t hash = ((uint32_t)(z ^ (z >> 32)) ^ salt) * UINT32_C(2654435761);
                    unsigned int slot = (unsigned int)(((hash >> 16) * SHIFT_SLOTS) >> 16);
                    unsigned int rank = seed ? 3 * weight - 2 * shift_weight(rest & (rest >> seed))
                                             : weight;
                    uint32_t score = ((uint32_t)rank << 16) | ((hash * UINT32_C(23876903)) >> 16);
                    if (score < scores[slot]) {
                        scores[slot] = score;
                        dst[slot] = src[j];
                        dst[slot].value = z;
                        dst[slot].source[d] = source;
                        dst[slot].distance[d] = k;
                    }
                }
            }
        }
        n = 0;
        for (unsigned int i = 0; i < SHIFT_SLOTS; i++) {
            if (scores[i] != UINT32_MAX) dst[n++] = dst[i];
        }
    }
}

/*
 * Estimate the longest dependency path, giving one unit to each XOR and
 * one to each shift. Independent shifts can overlap earlier XORs.
 */
static unsigned int shift_depth(const struct shift_chain *chain)
{
    unsigned int depth[64] = { 0 };
    for (unsigned int i = 0; i < chain->count; i++) {
        struct shift_step s = chain->steps[i];
        unsigned int left = depth[s.left], right = depth[s.source] + 1;
        depth[i+1] = 1 + (left > right ? left : right);
    }
    return depth[chain->count];
}

static bool better_chain(const struct shift_chain *a, const struct shift_chain *b)
{
    if (a->count != b->count) return a->count < b->count;
    unsigned int da = shift_depth(a), db = shift_depth(b);
    if (da != db) return da < db;
    unsigned int na = dependent_shifts(a), nb = dependent_shifts(b);
    if (na != nb) return na < nb;

    /* Break remaining ties independently of the search order. */
    for (unsigned int i = 0; i < a->count; i++) {
        struct shift_step x = a->steps[i], y = b->steps[i];
        if (x.left != y.left) return x.left < y.left;
        if (x.source != y.source) return x.source < y.source;
        if (x.distance != y.distance) return x.distance < y.distance;
    }
    return false;
}

/*
 * Rewrite adjacent steps only when the intermediate has no other users.
 * Factor two shifts of b out of a ^ (b << k) ^ (b << d), or move an
 * independent shift ahead of a self-shift. Both rules work in either
 * direction and leave the number of operations unchanged.
 */
static void reorder_shifts(struct shift_chain *chain, bool factor)
{
    for (unsigned int i = 1; i + 1 < chain->count; i++) {
        struct shift_step *x = &chain->steps[i], *y = x + 1;
        if (y->left != i + 1 || y->source == i + 1) continue;
        unsigned int j = i + 2;
        while (j < chain->count && chain->steps[j].left != i + 1 &&
               chain->steps[j].source != i + 1) j++;
        if (j != chain->count) continue;

        unsigned int a = x->left, b = x->source, k = x->distance, d = y->distance;
        if (factor && a != b && b == y->source && k != d) {
            *x = (struct shift_step){ b, b, k > d ? k - d : d - k };
            *y = (struct shift_step){ a, i + 1, k < d ? k : d };
        } else if (!factor && a == b) {
            *x = (struct shift_step){ a, y->source, d };
            *y = (struct shift_step){ i + 1, a, k };
        }
    }
}

static void try_orderings(struct shift_chain *best, struct shift_chain chain)
{
    if (chain.count > best->count) return;
    if (better_chain(&chain, best)) *best = chain;
    struct shift_chain moved = chain;
    reorder_shifts(&moved, false);
    if (better_chain(&moved, best)) *best = moved;
    reorder_shifts(&chain, true);
    if (better_chain(&chain, best)) *best = chain;
    reorder_shifts(&chain, false);
    if (better_chain(&chain, best)) *best = chain;
}

/* Factoring different pairs of shifts can produce the same intermediate. */
static void reuse_shifts(struct shift_chain *chain)
{
    unsigned int index[64] = { 0 };
    unsigned int count = 0;
    for (unsigned int i = 0; i < chain->count; i++) {
        struct shift_step s = chain->steps[i];
        s.left = index[s.left];
        s.source = index[s.source];
        unsigned int j;
        for (j = 0; j < count; j++) {
            struct shift_step t = chain->steps[j];
            if (t.left == s.left && t.source == s.source && t.distance == s.distance) break;
        }
        if (j == count) chain->steps[count++] = s;
        index[i+1] = j + 1;
    }
    chain->count = count;
}

static void find_chain(struct shift_chain *best, reg_t target, unsigned int bits, bool schedule)
{
    struct shift_chain direct = { 0 };
    shift_terms(&direct, target);
    *best = direct;
    if (direct.count < 2) return;

    /*
     * The first pass preserves the original shortest-chain search.
     * For CRCs through 32 bits also try three other seed orders and
     * repeat each search allowing equal-length completions.
     */
    for (unsigned int pass = 0; pass < (schedule ? 8u : 1u); pass++) {
        uint32_t salt = (pass / 2) * UINT32_C(0x8357a61d);
        struct shift_chain chain = direct;
        for (unsigned int round = 0; round < 17 && chain.count > 1; round++) {
            unsigned int seed = (round + (unsigned int)(salt % 17)) % 17;
            if (seed + 1 < bits) search_shifts(&chain, target, bits, seed, salt, pass % 2 != 0);
        }
        if (!schedule) *best = chain;
        else try_orderings(best, chain);
    }
}

static void plan_shifts(struct shift_chain *chain, reg_t target, unsigned int bits,
                        bool schedule)
{
    if (!target) fail("internal error: zero XOR shift target");
    unsigned int padding = 0;
    while (!(target & 1)) {
        target >>= 1;
        padding++;
        bits--;
    }
    find_chain(chain, target, bits, schedule);
    if (schedule) reuse_shifts(chain);
    chain->padding = padding;

    /* A symbolic input of 1 gives the coefficients for every input bit. */
    reg_t value[64] = { 1 };
    for (unsigned int i = 0; i < chain->count; i++) {
        struct shift_step s = chain->steps[i];
        if (s.left > i || s.source > i || !s.distance || s.distance >= bits) {
            fail("internal error: invalid XOR shift");
        }
        value[i+1] = value[s.left] ^ (value[s.source] << s.distance);
    }
    if ((value[chain->count] & width_mask(bits)) != target) fail("internal error: invalid XOR shift chain");
}

static void plan_reducer(reg_t poly, unsigned int width, bool schedule, struct shift_plan *plan)
{
    /*
     * With the leading coefficient first, invert the monic divisor modulo
     * x^32. Cancel each successive nonzero bit by multiplying both sides
     * by 1 + x^i. The quotient always has 32 bits, even for wider CRCs.
     */
    uint32_t divisor = 1 | ((uint32_t)reflect(poly, width) << 1);
    uint32_t inverse = 1;
    for (unsigned int i = 1; i < 32; i++) {
        if ((divisor >> i) & 1) {
            divisor ^= divisor << i;
            inverse ^= inverse << i;
        }
    }
    plan_shifts(&plan->quotient, inverse, 32, schedule);
    plan_shifts(&plan->remainder, poly, width, schedule);
    plan->remainder.padding += (width > 32 ? 64 : 32) - width;
}

/* Count a shift/XOR pair as one step, plus any final alignment shift. */
static unsigned int reducer_steps(const struct shift_plan *plan)
{
    return plan->quotient.count + plan->remainder.count + (plan->remainder.padding != 0);
}

struct shift_candidate {
    uint32_t poly;
    unsigned int steps, depth;
};

static struct shift_candidate rank_reducer(uint32_t poly, const struct shift_plan *plan)
{
    unsigned int depth = shift_depth(&plan->quotient) + shift_depth(&plan->remainder) +
                         (plan->remainder.padding != 0);
    return (struct shift_candidate){ poly, reducer_steps(plan), depth };
}

static bool better_reducer(struct shift_candidate a, struct shift_candidate b)
{
    if (a.steps != b.steps) return a.steps < b.steps;
    if (a.depth != b.depth) return a.depth < b.depth;
    return a.poly < b.poly;
}

/*
 * Find monic degree-32 multiples of P. For any term t, choose the low
 * coefficients so x^32 + t + ((x^32 + t) mod P) is divisible by P.
 * Also try P and its repeated squares, padded to degree 32.
 */
static unsigned int shift_candidates(const struct model *m, uint32_t candidates[38])
{
    unsigned int count = 0;
    uint32_t rem = (uint32_t)xpow_mod(m, 32);
    candidates[count++] = rem;
    for (unsigned int i = m->width; i < 32; i++) {
        candidates[count++] = rem ^ (UINT32_C(1) << i) ^ (uint32_t)xpow_mod(m, i);
    }
    uint32_t poly = (uint32_t)m->poly;
    for (unsigned int width = m->width; ; width *= 2) {
        candidates[count++] = poly << (32 - width);
        if (width > 16) break;
        uint32_t square = 0;
        for (unsigned int i = 0; i < width; i++) {
            square |= ((poly >> i) & 1u) << (2 * i);
        }
        poly = square;
    }
    return count;
}

void plan_xor_shift(const struct model *m, struct shift_plans *plans)
{
    plan_reducer(m->poly, m->width, m->width <= 32, &plans->standard);
    plans->lift = false;
    if (m->width > 32) return;
    plans->bulk = plans->standard;
    if (m->width == 32) return;

    /* Rank distinct candidates with one pass. Fully schedule only the best two. */
    uint32_t candidates[38]; /* 1 remainder, up to 31 terms and 6 padded powers */
    unsigned int count = shift_candidates(m, candidates);
    struct shift_plan trial;
    struct shift_candidate best[2] = { { 0 }, { 0 } };
    for (unsigned int i = 0; i < count; i++) {
        uint32_t poly = candidates[i];
        unsigned int j = 0;
        while (j < i && candidates[j] != poly) j++;
        if (j != i) continue;
        plan_reducer(poly, 32, false, &trial);
        struct shift_candidate c = rank_reducer(poly, &trial);
        if (!best[0].poly || better_reducer(c, best[0])) {
            best[1] = best[0];
            best[0] = c;
        } else if (!best[1].poly || better_reducer(c, best[1])) {
            best[1] = c;
        }
    }

    /* A zero tie-break key keeps the standard reducer on equal cost. */
    struct shift_candidate chosen = rank_reducer(0, &plans->standard);
    for (unsigned int i = 0; i < 2 && best[i].poly; i++) {
        uint32_t poly = best[i].poly;
        if (poly == m->poly << (32 - m->width)) continue;
        plan_reducer(poly, 32, true, &trial);
        struct shift_candidate c = rank_reducer(poly, &trial);
        if (better_reducer(c, chosen)) {
            plans->bulk = trial;
            chosen = c;
        }
    }
    /* The lifted loop must earn its code space. */
    unsigned int standard = reducer_steps(&plans->standard);
    plans->lift = chosen.steps + 3 <= standard && 4 * chosen.steps <= 3 * standard;
}
