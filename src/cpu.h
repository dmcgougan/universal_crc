#ifndef UC_CPU_H
#define UC_CPU_H

#include <stdbool.h>

struct gen;

/* Target names also used in compile-time guards. */
#define RUST_PCLMUL "pclmulqdq"
#define TARGET_SSSE3 "ssse3"
#define TARGET_AVX2 "avx2"
#define TARGET_AES "aes"
#define C_ARM_AES "__ARM_FEATURE_AES"

/*
 * Each x86 variant needs the features of its predecessors plus one more.
 * The first feature is required and all features through the last enabled
 * variant are useful. The two AArch64 features are independent.
 */
enum x86_variant { X86_BASIC, X86_SHUFFLE, X86_XOR_FOLD, X86_VPCLMUL, X86_WIDE };

struct cpu_feature {
    const char *name;
    unsigned int bit;
    const char *c_target;
    const char *c_macro;
    const char *rust_target;
};

extern const struct cpu_feature x86_features[];
enum arm_feature { ARM_PMULL, ARM_CRC32 };
extern const struct cpu_feature arm_features[];
bool arm_crc32(const struct gen *g);

#define ARM_LANES 7u
#define ARM_STRIPE (ARM_LANES * CLMUL_BLOCK_BYTES + 128u)
enum x86_variant x86_max_variant(const struct gen *g);
const char *x86_targets(enum x86_variant variant, bool rust);

#define WIDE_BYTES 256u
#define CPU_READY 128u

#define CLMUL_MIN_BYTES 4u
#define CLMUL_BLOCK_BYTES 16u

#endif
