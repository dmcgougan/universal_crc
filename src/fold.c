#include "fold.h"
#include "error.h"

#include <stdlib.h>
#include <string.h>

/*
 * An XOR fold subtracts shifted copies of a sparse polynomial Q. For a
 * block size of b bits and generator polynomial P of degree w, require
 * x^w Q(x^b) = 0 mod P. The CRC already appends w zero bits, so this also
 * handles factors of x in P. Evaluating at the actual block size accounts
 * for repeated factors without factoring P.
 */

/* Choose k more positive exponents below limit. The constant term is fixed. */
static bool fold_terms(const reg_t powers[], unsigned int *taps,
                       unsigned int k, unsigned int limit, reg_t residue)
{
    for (unsigned int i = k; i < limit; i++) {
        taps[0] = i;
        reg_t r = residue ^ powers[i];
        if (k == 1 ? !r : fold_terms(powers, taps + 1, k - 1, i, r)) {
            return true;
        }
    }
    return false;
}

/*
 * Try up to six terms spanning at most 32 AVX2 vectors. For each term
 * count find the shortest span. Charge eight vectors per extra term to
 * balance the number of XORs against the cost of finishing a longer state.
 */
static struct fold_plan sparse_fold(const struct model *m)
{
    struct fold_plan best = { 0 };
    unsigned int score = 32 + 8 * 6 + 1;
    reg_t powers[33];

    powers[0] = m->poly;    /* x^w mod P */
    for (unsigned int i = 1; i <= 32; i++) {
        powers[i] = feed_bits(m, powers[i - 1], 0, 256);
    }
    for (unsigned int count = 3; count <= 6; count++) {
        struct fold_plan plan = { .kind = FOLD_SPARSE, .cutoff = 4096, .count = count };
        for (unsigned int d = count - 1; d <= 32 && d + 8 * count < score; d++) {
            if (fold_terms(powers, plan.taps + 1, count - 2, d, powers[0] ^ powers[d])) {
                plan.taps[0] = d;
                score = d + 8 * count;
                best = plan;
                break;
            }
        }
    }
    if (m->width == 16 && (m->poly == 0x1021 || m->poly == 0x8005)) {
        best.cutoff = 640;
        if (best.taps[0] == 16) {
            best.finish = m->poly == 0x8005 ? FINISH_ARC : FINISH_XMODEM;
        }
    }
    return best;
}

/*
 * Look for a sum of six, eight or twelve byte-spaced powers equal to zero.
 * Two triples with equal residues give a six-term multiple. For wider
 * CRCs, use a four-list birthday search over pairs or triples.
 * Partition triples by their residue. Fix the low bits for the whole
 * round and bucket by the next 14 bits. Keep the remaining bits for
 * exact comparisons. The caps trade search coverage for bounded work.
 */
#define FOLD_BUCKETS 16384
#define FOLD_SLOTS (UINT32_C(1) << 19)

struct fold_search {
    reg_t powers[2048];
    unsigned int head[8192], next[2048];
    unsigned int count[FOLD_BUCKETS];
    reg_t high[FOLD_BUCKETS][16];
    uint16_t terms[FOLD_BUCKETS][16][3];
    uint32_t slots[FOLD_SLOTS];
};

/*
 * Cancel matching terms, then remove the common power of x. The residues
 * include x^width, so factors of x in the generator are already covered.
 */
static bool mixed_terms(struct fold_plan *plan, const uint16_t *groups[], unsigned int n)
{
    unsigned int t[12];
    unsigned int count = 0;
    for (unsigned int i = 0; i < n; i++) {
        for (unsigned int j = 0; j < 3; j++) {
            unsigned int v = groups[i][j], k = 0;
            while (k < count && t[k] > v) k++;
            if (k < count && t[k] == v) {
                count--;
                for (; k < count; k++) t[k] = t[k + 1];
            } else {
                for (unsigned int p = count; p > k; p--) t[p] = t[p - 1];
                t[k] = v;
                count++;
            }
        }
    }
    /* Keep feedback loads away from recent stores in the XOR loop. */
    if (count < 4 || t[0] - t[1] < (count <= 6 ? 96 : 192) ||
        t[count - 2] - t[count - 1] < 8) {
        return false;
    }
    unsigned int shift = t[count - 1];
    for (unsigned int i = 0; i < count; i++) t[i] -= shift;
    /*
     * Prefer fewer XORs, then a smaller ring and a shorter final drain.
     * Keep the first match on ties.
     */
    if (!plan->count || count < plan->count ||
        (count == plan->count && t[0] < plan->taps[0])) {
        memcpy(plan->taps, t, count * sizeof(*t));
        plan->count = count;
    }
    return true;
}

static bool mixed_round(struct fold_search *s, struct fold_plan *plan, unsigned int n,
                        unsigned int bits, unsigned int a, unsigned int b)
{
    unsigned int mask = (1u << bits) - 1;
    unsigned int attempts = 4096;    /* includes matches that cancel completely */
    uint32_t triples = 0;

    /*
     * Insert powers below j, visiting each i > j > k at most once.
     * In the four-pair round fix k at zero. Its four copies cancel,
     * so we can use the same storage and join for pairs and triples.
     */
    memset(s->count, 0, sizeof(s->count));
    memset(s->head, 0, sizeof(s->head));
    for (unsigned int j = 1; j < n; j++) {
        if (j == 1 || bits != 4) {
            unsigned int index = (unsigned int)s->powers[j - 1] & mask;
            s->next[j - 1] = s->head[index];
            s->head[index] = j;    /* one-based */
        }
        for (unsigned int i = j + 1; i < n; i++) {
            reg_t pair = s->powers[i] ^ s->powers[j];
            for (unsigned int p = s->head[(pair ^ a) & mask]; p; p = s->next[p - 1]) {
                if (++triples > 200000) goto join;
                reg_t r = (pair ^ s->powers[p - 1]) >> bits;
                unsigned int h = r & (FOLD_BUCKETS - 1);
                unsigned int pos = s->count[h];
                if (pos == 16) continue;
                uint16_t *t = s->terms[h][pos];
                t[0] = (uint16_t)i;
                t[1] = (uint16_t)j;
                t[2] = (uint16_t)(p - 1);
                s->high[h][pos] = r >> 14;
                s->count[h]++;
                if (!b) {
                    for (unsigned int k = 0; k < pos; k++) {
                        if (s->high[h][k] == s->high[h][pos]) {
                            const uint16_t *groups[] = { t, s->terms[h][k] };
                            if (mixed_terms(plan, groups, 2)) return true;
                            if (!--attempts) return false;
                        }
                    }
                }
            }
        }
    }
join:
    if (!b) return false;

    /*
     * Pair triples whose buckets differ by the same odd b. Only the
     * high bits of the two XORs need to match. A slot holds a 10-bit
     * fingerprint, the even bucket and two four-bit positions. Check
     * the full value on a hit. Replacement may discard valid solutions.
     */
    memset(s->slots, 0, sizeof(s->slots));
    for (unsigned int h = 0; h < FOLD_BUCKETS; h += 2) {
        for (unsigned int i = 0; i < s->count[h]; i++) {
            for (unsigned int j = 0; j < s->count[h ^ b]; j++) {
                reg_t z = s->high[h][i] ^ s->high[h ^ b][j];
                uint32_t index = (uint32_t)((z * UINT64_C(0x9e3779b97f4a7c15)) >> 45);
                uint32_t old = s->slots[index];
                uint32_t tag = (uint32_t)(z & 1023) << 22;
                s->slots[index] = tag | ((uint32_t)h << 8) | (i << 4) | j;
                if (!old || (old >> 22) != (z & 1023)) continue;
                unsigned int u = (old >> 8) & (FOLD_BUCKETS - 1);
                unsigned int v = (old >> 4) & 15, w = old & 15;
                if ((s->high[u][v] ^ s->high[u ^ b][w]) != z) continue;
                const uint16_t *groups[] = { s->terms[h][i], s->terms[h ^ b][j],
                                             s->terms[u][v], s->terms[u ^ b][w] };
                mixed_terms(plan, groups, 4);
                if (!--attempts) return plan->count != 0;
            }
        }
    }
    return plan->count != 0;
}

static struct fold_plan mixed_fold(const struct model *m)
{
    struct fold_plan plan = { 0 };
    struct fold_search *s = malloc(sizeof(*s));
    if (!s) fail("out of memory");
    unsigned int width = m->width;
    for (reg_t p = m->poly; !(p & 1); p >>= 1) width--;
    reg_t r = m->poly;
    for (unsigned int i = 0; i < 2048; i++) {
        /* Mix high bits into the bucket index without changing XOR relations. */
        s->powers[i] = r ^ (r >> 17) ^ (r >> 37) ^ (r >> 51);
        r = feed_bits(m, r, 0, 8);
    }
    /*
     * Try two triples at small effective widths, then four pairs up to
     * 52 bits, then four triples. Bound the work by ranking only the
     * matches within the first successful four-list round.
     * Vary the low bits a and the odd bucket difference b in a fixed
     * order so the result depends only on the model, never elapsed time.
     */
    for (unsigned int round = 0; round < 8; round++) {
        unsigned int a = (1731 + 2417 * round) & 8191;
        unsigned int b = (5377u + 6178u * round) & (FOLD_BUCKETS - 1);
        if ((width <= 34 && mixed_round(s, &plan, 512, 8, a & 255, 0)) ||
            (width <= 42 && mixed_round(s, &plan, 1024, 10, a & 1023, 0)) ||
            (width <= 52 && mixed_round(s, &plan, 2048, 4, a & 15, b)) ||
            mixed_round(s, &plan, 2048, 13, a, b)) {
            plan.kind = FOLD_MIXED;
            plan.cutoff = plan.count <= 6 && plan.taps[0] <= 1024 ? 16384 : 61440;
            break;
        }
    }
    free(s);
    return plan;
}

static unsigned int byte_period(const struct model *m)
{
    reg_t r = m->poly;
    for (unsigned int i = 1; i <= 512; i++) {
        r = feed_bits(m, r, 0, 8);
        if (r == m->poly) return i;
    }
    return 0;
}

/*
 * Cortex-A76: a single XOR per vector can pay even with a 511-byte
 * period. With feedback, keep the state below 32 registers and limit
 * the hot loop to three XORs per input vector.
 */
struct neon_plan select_neon_fold(const struct model *m)
{
    struct neon_plan plan = { 0 };
    if (!m->poly) return plan;
    unsigned int period = byte_period(m);
    if (period) {
        plan.span = period <= 128 ? 128 / period * period : period;
        plan.vectors = (plan.span + 15) / 16;
    } else {
        reg_t powers[32] = { m->poly };
        for (unsigned int d = 1; d < 32; d++) {
            powers[d] = feed_bits(m, powers[d - 1], 0, 128);
            unsigned int taps[2];
            if (!fold_terms(powers, taps, 2, d, powers[0] ^ powers[d])) continue;
            plan.parity = d == 16 && taps[0] == 15 && taps[1] == 2;
            plan.vectors = plan.parity ? 15 : d;
            plan.span = 16 * plan.vectors;
            plan.delay[0] = d - taps[0];
            plan.delay[1] = d - taps[1];
            break;
        }
        if (!plan.span) return plan;
    }
    if (plan.span <= 128) plan.cutoff = 1024;
    else if (plan.span <= 256) plan.cutoff = 2048;
    else plan.cutoff = period ? 4096 : 8192;
    return plan;
}

static struct fold_plan choose_fold(const struct model *m)
{
    struct fold_plan plan = { 0 };

    /*
     * Precomputed folds beyond the search limits. For the dense CRCs,
     * byte-spaced taps let the XOR loop run in parallel with CLMUL.
     */
    if (m->width == 24 && m->poly == 0x864cfb) {
        plan = (struct fold_plan){
            .kind = FOLD_SPARSE, .cutoff = 8192, .count = 8,
            .taps = { 33, 28, 19, 14, 12, 4, 3, 0 }
        };
    } else if (m->width == 32 && m->poly == 0xaf) {
        plan = (struct fold_plan){
            .kind = FOLD_SPARSE, .cutoff = 8192, .count = 7,
            .taps = { 32, 7, 5, 3, 2, 1, 0 }
        };
    } else if (m->width == 32 && m->poly == 0x04c11db7) {
        plan = (struct fold_plan){
            .kind = FOLD_MIXED, .cutoff = 4096, .count = 5,
            .finish = m->refin ? FINISH_COMBINED : FINISH_CLMUL,
            .taps = { 300, 155, 117, 89, 0 }
        };
    } else if (m->width == 64 && m->poly == UINT64_C(0x42f0e1eba9ea3693)) {
        plan = (struct fold_plan){
            .kind = FOLD_MIXED, .cutoff = 16384, .count = 8,
            .taps = { 1403, 1286, 1251, 1162, 1008, 509, 153, 0 }
        };
    } else if (m->width == 64 && m->poly == UINT64_C(0xad93d23594c93659)) {
        plan = (struct fold_plan){
            .kind = FOLD_MIXED, .cutoff = 32768, .count = 10,
            .taps = { 1973, 1567, 1548, 1479, 1350, 1218, 935, 625, 135, 0 }
        };
    }
    if (plan.kind != FOLD_NONE) return plan;

    /* A short byte period permits a simple striped XOR accumulator. */
    if (!m->poly) {
        return plan;
    }
    unsigned int i = byte_period(m);
    if (i) {
        /* Fit short periods into four vectors, otherwise cover at least 127 bytes. */
        plan.kind = FOLD_PERIOD;
        plan.span = i <= 16 ? 128 / i * i : (126 / i + 1) * i;
        plan.cutoff = plan.span <= 256 ? 1024 : 2048;
        return plan;
    }
    plan = sparse_fold(m);
    if (plan.kind != FOLD_NONE) return plan;

    return mixed_fold(m);
}

struct fold_plan select_fold(const struct model *m)
{
    struct fold_plan plan = choose_fold(m);
    if (plan.kind == FOLD_NONE) return plan;
    if (plan.kind == FOLD_PERIOD) {
        if (plan.span < 32 || plan.span > plan.cutoff) {
            fail("internal error: invalid periodic folding schedule");
        }
        plan.vectors = (plan.span + 31) / 32;
        plan.scratch = 2 * plan.span;
        return plan;
    }

    /* Verify both searched and precomputed taps, including factors of x. */
    unsigned int bits = plan.kind == FOLD_MIXED ? 8 : 256;
    reg_t check = 0;
    for (unsigned int i = 0; i < plan.count; i++) {
        check ^= feed_bits(m, m->poly, 0, bits * plan.taps[i]);
    }
    if (check) fail("internal error: invalid XOR folding polynomial");

    if (plan.kind == FOLD_SPARSE) {
        bool shrink = plan.finish != FINISH_CLMUL;
        plan.vectors = plan.taps[0];
        plan.span = 32 * plan.vectors;
        plan.levels = shrink ? 4 : 3;
        plan.steps[0] = plan.vectors;
        for (unsigned int i = 1; i < plan.levels; i++) {
            plan.steps[i] = (plan.steps[i - 1] + 1) / 2;
        }
        plan.state = shrink ? plan.span / 4 : plan.span;
        plan.tail = plan.steps[plan.levels - 1] * 32;
        plan.scratch = plan.state + plan.tail;
        if (plan.span > plan.cutoff || plan.tail > plan.state) {
            fail("internal error: invalid sparse folding schedule");
        }
        plan.overlap = plan.state - plan.tail;
        return plan;
    }

    /* More taps leave room for more independent CLMUL lanes. */
    plan.vectors = plan.count <= 6 ? 2 : 1;
    plan.lanes = (m->refin ? 6u : 4u) + (plan.count > 8);
    plan.stride = 16 * plan.lanes;
    plan.step = 32 * plan.vectors;
    plan.span = (plan.taps[0] + plan.step - 1) / plan.step * plan.step;
    plan.prefix = plan.span / plan.step * plan.stride;
    plan.fixed = plan.stride + plan.span;
    plan.group = plan.prefix + plan.span;
    plan.scratch = 2 * plan.span;
    plan.tail = plan.finish == FINISH_COMBINED ? plan.stride : 16;
    plan.align = plan.vectors == 2 && plan.lanes % 2 == 0 && plan.cutoff < 32768;

    /* Allow at least one group and a full vector of feedback during the drain. */
    if (plan.cutoff < plan.fixed + plan.group || plan.taps[0] - plan.taps[1] < 32 ||
        plan.tail > plan.span) {
        fail("internal error: invalid mixed folding schedule");
    }
    plan.overlap = plan.span - plan.tail;
    return plan;
}

/*
 * A delayed XOR at byte d contributes x^(8*(span-d)) to the multiple.
 * For CRC-32, favor delays with the same residue modulo 64 so one align
 * can serve several taps. For selected sparse CRC-16 folds, squaring
 * the AVX2 multiple doubles all distances without adding terms.
 */
struct wide_fold_plan select_wide_fold(const struct model *m, const struct fold_plan *fold)
{
    struct wide_fold_plan p = { 0 };
    if (fold->kind == FOLD_NONE) return p;
    if (m->width == 32 && m->poly == 0x04c11db7) {
        p = (struct wide_fold_plan){
            .cutoff = 24576, .count = 6, .delay = { 488, 648, 704, 744, 1600, 1768 }
        };
    } else if (m->width == 32 && m->poly == 0x1edc6f41) {
        p = (struct wide_fold_plan){
            .cutoff = 24576, .count = 7, .delay = { 284, 320, 384, 400, 704, 896, 1088 }
        };
    } else if (m->width == 16 && fold->kind == FOLD_SPARSE &&
               (m->poly == 0x8005 || m->poly == 0x1021 || m->poly == 0x8bb7 || m->poly == 0x1dcf)) {
        p.sparse = true;
        p.finish = fold->finish;
        p.cutoff = p.finish == FINISH_CLMUL ? 8192 : 16384;
        p.count = fold->count - 1;
        for (unsigned int i = 0; i < p.count; i++) {
            p.delay[i] = 64 * (fold->vectors - fold->taps[i + 1]);
        }
    } else {
        return p;
    }

    unsigned int span = p.delay[p.count - 1];
    p.vectors = (span + 63) / 64;
    reg_t check = feed_bits(m, m->poly, 0, 8 * span);
    for (unsigned int i = 0; i < p.count; i++) {
        unsigned int d = p.delay[i];
        if (d < 64 || d > span || d % 4) fail("internal error: invalid wide XOR delay");
        unsigned int shift = d % 64;
        for (unsigned int j = 0; shift && j < i; j++) {
            if (p.delay[j] % 64 != shift) continue;
            if (p.shared_shift && p.shared_shift != shift) fail("internal error: multiple shared shifts");
            p.shared_shift = shift;
        }
        check ^= feed_bits(m, m->poly, 0, 8 * (span - d));
    }
    if (check || p.vectors > 28 || p.cutoff < 128 * p.vectors) {
        fail("internal error: invalid wide XOR schedule");
    }
    return p;
}
