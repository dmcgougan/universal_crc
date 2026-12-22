#ifndef UC_POLYNOMIAL_H
#define UC_POLYNOMIAL_H

#include "model.h"

struct constants {
    reg_t hi, lo;
};

struct reduction {
    reg_t hi, lo, poly;
    bool top;
};

bool clmul_reverse_last(const struct model *m);
struct constants clmul_factors(const struct model *m, unsigned int distance);
struct constants clmul_seed(const struct model *m, unsigned int size);
struct reduction clmul_reduction(const struct model *m);
void combine_powers(const struct model *m, reg_t powers[64]);

#endif
