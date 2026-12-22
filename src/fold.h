#ifndef UC_FOLD_H
#define UC_FOLD_H

#include "model.h"

enum fold_kind { FOLD_NONE, FOLD_PERIOD, FOLD_SPARSE, FOLD_MIXED };

enum fold_finish { FINISH_CLMUL, FINISH_ARC, FINISH_XMODEM, FINISH_COMBINED };

struct fold_plan {
    enum fold_kind kind;
    unsigned int cutoff;    /* bytes */
    enum fold_finish finish;
    unsigned int count;     /* number of exponents including 0 */
    unsigned int taps[12];  /* descending, in 32-byte blocks for sparse, bytes for mixed */

    unsigned int span;      /* bytes per period, sparse group or mixed XOR group */
    unsigned int scratch;   /* bytes */
    unsigned int vectors;   /* per period, sparse group or mixed step */

    unsigned int tail;      /* maximum tail copy, in bytes */
    unsigned int overlap;   /* start of the fixed-size tail copy before shifting */

    /* Sparse reduction */
    unsigned int steps[4];  /* full group followed by partial groups, in vectors */
    unsigned int levels;    /* number of entries in steps */
    unsigned int state;     /* bytes after reduction */

    /* Mixed streams, sizes in bytes */
    unsigned int lanes;     /* CLMUL lanes */
    unsigned int stride;    /* prefix per step */
    unsigned int step;      /* suffix per step */
    unsigned int prefix;    /* prefix per group */
    unsigned int fixed;     /* initial stride and final drain */
    unsigned int group;     /* both streams per group */
    bool align;             /* align long updates in C */
};

struct wide_fold_plan {
    unsigned int cutoff;    /* zero disables 512-bit XOR folding */
    unsigned int vectors;
    unsigned int count;
    unsigned int shared_shift; /* byte offset shared by multiple delays, or zero */
    unsigned int delay[7];  /* feedback distances in bytes */
    enum fold_finish finish;
    bool sparse;            /* all delays are whole vectors */
};

struct wide_fold_plan select_wide_fold(const struct model *m, const struct fold_plan *fold);

struct neon_plan {
    unsigned int cutoff;    /* zero disables NEON folding */
    unsigned int span;      /* bytes per iteration */
    unsigned int vectors;
    unsigned int delay[2];  /* feedback distances in vectors, zero for periodic */
    bool parity;            /* restore the factor t + 1 at the end */
};

struct neon_plan select_neon_fold(const struct model *m);
struct fold_plan select_fold(const struct model *m);

#endif
