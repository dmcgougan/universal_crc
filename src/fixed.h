#ifndef UC_FIXED_H
#define UC_FIXED_H

#include "polynomial.h"

#define MAX_FIXED_SIZES 16u
#define MAX_FIXED_SIZE 65535u

struct fixed_sizes {
    unsigned int count;
    unsigned int sizes[MAX_FIXED_SIZES]; /* distinct and increasing */
};

/* For 9–15 bytes, two overlapping loads and three carry-less products. */
struct short_reduction {
    reg_t mask, first, last, poly;
};

struct fixed_plan {
    struct short_reduction short_crc; /* used when blocks == 0 */
    unsigned int size;       /* bytes */
    unsigned int blocks;     /* complete 16-byte blocks */
    unsigned int lanes;
    unsigned int tail;       /* bytes after the last block */
    unsigned int advance[4]; /* bits from each lane's last block to the end */
    struct constants mask;   /* tail of the last, possibly overlapping load */
    struct constants seed;   /* reciprocal window for the incoming register */
};

struct gen;
bool fixed_arm_crc(const struct gen *g, unsigned int size);
bool fixed_clmul(const struct gen *g, unsigned int size);
bool has_fixed_clmul(const struct gen *g);
bool has_fixed_blocks(const struct gen *g);
unsigned int fixed_tail(const struct gen *g, unsigned int size);
struct fixed_plan plan_fixed(const struct gen *g, unsigned int size);

#endif
