#include "table.h"

struct table_layout table_layout(const struct gen *g)
{
    struct table_layout none = { 0, 0, 0, 0, 0 };
    struct table_layout nibble = { 1, 4, 0, 0, 0 };
    struct table_layout byte = { 1, 8, 0, 0, 0 };
    struct table_layout word = { 4, 8, 8, 0, 0 };
    /*
     * Parts 0-7: a byte of a 64-bit word, followed by the rest of the word as
     * 0-7 zero bytes. Parts 8-15, unless the interleave level is 1: the same,
     * also followed by the other interleave - 1 words of the group.
     */
    struct table_layout interleaved = {
        g->interleave > 1 ? 16 : 8, 8, 8, 8, g->interleave > 1 ? 64 * (g->interleave - 2) : 0
    };

    switch (g->algo) {
    case ALGO_XOR_SHIFT:
    case ALGO_BITWISE: return none;
    case ALGO_NIBBLE: return nibble;
    case ALGO_BYTE: return byte;
    case ALGO_WORD: return word;
    case ALGO_INTERLEAVED: return interleaved;
    case ALGO_XOR_FOLD:
    case ALGO_CLMUL: return interleaved;
    }
    return none;
}

unsigned int part_zero_bits(struct table_layout l, unsigned int part)
{
    return part * l.zero_bits + (part >= l.skip_from ? l.skip_bits : 0);
}

unsigned int table_size(const struct gen *g)
{
    struct table_layout l = table_layout(g);

    return l.parts << l.value_bits;
}

/*
 * Table entry: the register, in the generated code's layout, after
 * processing `bits` bits of value from a zero register, followed by
 * zero_bits zero bits
 */
reg_t table_entry(const struct gen *g, unsigned int value, unsigned int bits,
                         unsigned int zero_bits)
{
    const struct model *m = &g->m;
    reg_t reg;

    if (m->refin) {
        reg = feed_bits(m, 0, reflect(value, bits), bits);
        reg = feed_bits(m, reg, 0, zero_bits);
        return reflect(reg, m->width);
    }
    reg = feed_bits(m, 0, value, bits);
    reg = feed_bits(m, reg, 0, zero_bits);
    return reg << g->shift;
}
