#ifndef UC_TABLE_H
#define UC_TABLE_H

#include "gen.h"

/*
 * Table layout: parts sub-tables of 2^value_bits entries each. An entry is
 * the register after processing its index as value_bits message bits,
 * followed by part_zero_bits() zero bits.
 */
struct table_layout {
    unsigned int parts;
    unsigned int value_bits;
    unsigned int zero_bits;     /* zero bits per part */
    unsigned int skip_from;     /* parts from skip_from have skip_bits more */
    unsigned int skip_bits;
};

struct table_layout table_layout(const struct gen *g);
unsigned int part_zero_bits(struct table_layout l, unsigned int part);
unsigned int table_size(const struct gen *g);
reg_t table_entry(const struct gen *g, unsigned int value, unsigned int bits,
                  unsigned int zero_bits);

#endif
