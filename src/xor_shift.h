#ifndef UC_XOR_SHIFT_H
#define UC_XOR_SHIFT_H

#include "model.h"

/* Step i produces value i+1 from value left XOR a shifted value source. */
struct shift_step {
    unsigned int left, source, distance;
};

struct shift_chain {
    struct shift_step steps[63];
    unsigned int count, padding;
};

struct shift_plan {
    struct shift_chain quotient, remainder;
};

struct shift_plans {
    struct shift_plan standard, bulk;
    bool lift;
};

/* The zero polynomial needs no reduction. */
void plan_xor_shift(const struct model *m, struct shift_plans *plans);

#endif
