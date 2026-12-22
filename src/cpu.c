#include "cpu.h"
#include "gen.h"
#include "format.h"

/* Stable public detector bits. CPU_READY marks a cached result. */
const struct cpu_feature x86_features[] = {
    [X86_BASIC]    = { "PCLMULQDQ", 1u, "pclmul", "__PCLMUL__", RUST_PCLMUL },
    [X86_SHUFFLE]  = { "SSSE3", 2u, TARGET_SSSE3, "__SSSE3__", TARGET_SSSE3 },
    [X86_XOR_FOLD] = { "AVX2", 4u, TARGET_AVX2, "__AVX2__", TARGET_AVX2 },
    [X86_VPCLMUL]  = { "VPCLMULQDQ", 32u, "vpclmulqdq", "__VPCLMULQDQ__", "vpclmulqdq" },
    [X86_WIDE]     = { "AVX512BW", 64u, "avx512bw", "__AVX512BW__", "avx512bw" }
};

const struct cpu_feature arm_features[] = {
    [ARM_PMULL] = { "AES_PMULL", 8u, TARGET_AES, C_ARM_AES, TARGET_AES },
    [ARM_CRC32] = { "CRC32", 16u, "crc", "__ARM_FEATURE_CRC32", "crc" }
};

bool arm_crc32(const struct gen *g)
{
    return uses_clmul(g) && g->m.width == 32 &&
           (g->m.poly == 0x04c11db7 || g->m.poly == 0x1edc6f41);
}

enum x86_variant x86_max_variant(const struct gen *g)
{
    if (g->max_vector_bits == 512) return X86_WIDE;
    return g->fold.kind == FOLD_NONE ? X86_SHUFFLE : X86_XOR_FOLD;
}

const char *x86_targets(enum x86_variant variant, bool rust)
{
    const char *targets = "";

    for (unsigned int i = X86_BASIC; i <= variant; i++) {
        const struct cpu_feature *f = &x86_features[i];
        targets = str("%s%s%s", targets, i ? "," : "", rust ? f->rust_target : f->c_target);
    }
    return targets;
}
