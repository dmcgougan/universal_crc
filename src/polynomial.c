#include "polynomial.h"

/*
 * For a normal CRC of at most eight bits we can fold in input byte order
 * and reverse just the final block. In GF(2), (x^n mod P)^8 is congruent
 * to x^(8n). The eighth power puts one coefficient in each byte, so a
 * product shifts whole bytes without changing the order of bits in them.
 *
 * With the first byte in the low lane, coefficient i goes in byte 7-i.
 * After reversing the product this advances a byte by i-7 positions.
 * To advance by d bytes, use n=d+7 for the low lane and n=d-1 for the
 * high lane, whose input starts eight bytes later.
 */
bool clmul_reverse_last(const struct model *m)
{
    return !m->refin && m->width <= 8;
}

static reg_t clmul_byte_constant(const struct model *m, unsigned int n)
{
    reg_t r = xpow_mod(m, n);
    reg_t k = 0;

    for (unsigned int i = 0; i < 8; i++) {
        k = (k << 8) | ((r >> i) & 1);
    }
    return k;
}

/*
 * The constants for moving a 128-bit block forward over distance bits:
 * x^(distance + 64) mod P for its first 64 bits and x^distance mod P for the
 * others. With refin, the block's first 64 bits are in the low lane, and the
 * constants are reflected, and one less in degree, as a reflected carry-less
 * product comes out one bit lower than the reflected product.
 */
struct constants clmul_factors(const struct model *m, unsigned int distance)
{
    reg_t hi, lo;

    if (clmul_reverse_last(m)) {
        hi = clmul_byte_constant(m, distance / 8 - 1);
        lo = clmul_byte_constant(m, distance / 8 + 7);
    } else if (m->refin) {
        hi = reflect(xpow_mod(m, distance - 1), 64);
        lo = reflect(xpow_mod(m, distance + 63), 64);
    } else {
        hi = xpow_mod(m, distance + 64);
        lo = xpow_mod(m, distance);
    }
    return (struct constants){ hi, lo };
}

/*
 * Barrett reduction of a folded block A. Pad P to degree 64 so the
 * remainder of A*x^64 has the same alignment as the running CRC.
 * Divide x^192 by this modulus to get a 129-bit reciprocal. Bits 128
 * through 191 of A times the reciprocal give the low 64 quotient bits,
 * all we need to recover the remainder with one more multiplication.
 * For a single 64-bit word the leading half of A is zero, leaving only
 * one product with the reciprocal. The reflected layout puts the word
 * in the high lane, the normal layout in the low lane.
 */
struct reduction clmul_reduction(const struct model *m)
{
    reg_t p = m->poly << (64 - m->width);
    reg_t rem = p, hi = 0, lo = 0;

    /* The leading quotient bit is implicit. Divide for 128 more bits. */
    for (unsigned int i = 0; i < 128; i++) {
        reg_t bit = rem >> 63;
        rem = (rem << 1) ^ (bit ? p : 0);
        hi = (hi << 1) | (lo >> 63);
        lo = (lo << 1) | bit;
    }
    if (m->refin) {
        /* Reflect all 129 and 65 bits, including the leading ones. */
        return (struct reduction){ (reflect(lo, 64) << 1) | (hi & 1),
                                  (reflect(hi, 64) << 1) | 1,
                                  (reflect(p, 64) << 1) | 1, (p & 1) != 0 };
    }
    return (struct reduction){ hi, lo, p, false };
}

void combine_powers(const struct model *m, reg_t powers[64])
{
    reg_t k = xpow_mod(m, 8);

    for (unsigned int i = 0; i < 64; i++) {
        reg_t square = 0;

        powers[i] = m->refout ? reflect(k, m->width) : k;
        for (reg_t bits = k, x = k; bits; bits >>= 1) {
            if (bits & 1) square ^= x;
            x = feed_bits(m, x, 0, 1);
        }
        k = square;
    }
}

/*
 * The seed's quotient over 8*size zero bits is its carry-less product
 * with the reciprocal of the monic divisor, leading bit first. Only the
 * last 64 quotient bits reach the final reduction. Retain the last 128
 * reciprocal bits to multiply by a seed of up to 64 bits.
 */
struct constants clmul_seed(const struct model *m, unsigned int size)
{
    reg_t taps = reflect(m->poly, m->width);
    reg_t state = 1, hi = 0, lo = 0;

    for (unsigned int i = 0; i < 8 * size; i++) {
        reg_t bit = state & 1;
        lo = (lo >> 1) | (hi << 63);
        hi = (hi >> 1) | (bit << 63);
        state = (state >> 1) ^ (bit ? taps : 0);
    }
    if (!m->refin) {
        /* Normal registers are left aligned, with the opposite product offset. */
        reg_t first = reflect(lo, 64);
        reg_t last = reflect(hi, 64);
        hi = (first << 1) | (last >> 63);
        lo = last << 1;
    }
    return (struct constants){ hi, lo };
}
