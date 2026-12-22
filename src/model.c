#include "model.h"

/*
 * Reference CRC implementation, slow but simple; used to generate tables
 * and test vectors
 */

reg_t width_mask(unsigned int width)
{
    return width >= 64 ? ~(reg_t)0 : ((reg_t)1 << width) - 1;
}

reg_t reflect(reg_t value, unsigned int bits)
{
    reg_t result = 0;
    unsigned int i;

    for (i = 0; i < bits; i++) {
        result = (result << 1) | (value & 1);
        value >>= 1;
    }
    return result;
}

/*
 * Feed the low nbits of value, most significant first, into a normal
 * register; bits above the 64 of value are zero
 */
reg_t feed_bits(const struct model *m, reg_t reg, reg_t value, unsigned int nbits)
{
    reg_t top = (reg_t)1 << (m->width - 1);
    reg_t mask = width_mask(m->width);

    while (nbits > 0) {
        bool in = --nbits < 64 && ((value >> nbits) & 1);
        bool out = (reg & top) != 0;
        reg = (reg << 1) & mask;
        if (in != out) {
            reg ^= m->poly;
        }
    }
    return reg;
}

reg_t crc_reference_final(const struct model *m, reg_t reg)
{
    return (m->refout ? reflect(reg, m->width) : reg) ^ m->xorout;
}

reg_t crc_reference(const struct model *m, const uint8_t *data, size_t len)
{
    reg_t reg = m->init;
    size_t i;

    for (i = 0; i < len; i++) {
        reg = feed_bits(m, reg, m->refin ? reflect(data[i], 8) : data[i], 8);
    }
    return crc_reference_final(m, reg);
}

reg_t crc_check(const struct model *m)
{
    return crc_reference(m, (const uint8_t *)"123456789", 9);
}

/*
 * The residue as defined in the CRC catalogue: the register after reading
 * a codeword without errors, reflected if refout, without the final XOR
 */
reg_t crc_residue(const struct model *m)
{
    reg_t reg = m->refout ? reflect(m->xorout, m->width) : m->xorout;

    reg = feed_bits(m, reg, 0, m->width);
    return m->refout ? reflect(reg, m->width) : reg;
}

/* x^n mod P, in normal form */
reg_t xpow_mod(const struct model *m, unsigned int n)
{
    return feed_bits(m, 1, 0, n);
}
