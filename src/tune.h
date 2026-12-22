#ifndef UC_TUNE_H
#define UC_TUNE_H

/* The build override also exercises non-power-of-two groups in tests. */
#ifndef CLMUL_BLOCKS
#define CLMUL_BLOCKS 4
#endif
#if CLMUL_BLOCKS < 1
#error "CLMUL_BLOCKS must be positive"
#endif

struct tuning {
    const char *name;          /* NULL when the requested profile has no effect */
    unsigned int lanes;        /* common loop and final merge */
    unsigned int arm_lanes;    /* wider PMULL loop, zero when unused */
    unsigned int arm_min;      /* minimum input length for the wider loop */
    unsigned int hybrid_min;   /* minimum length for CRC32 with PMULL */
};

struct gen;
struct tuning select_tuning(const struct gen *g, const char *name);

#endif
