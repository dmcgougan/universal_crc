#include "emit.h"
#include "format.h"
#include "rust_target.h"

static unsigned int neon_offset(const struct neon_plan *p, unsigned int i)
{
    /* Overlap the last load and store for periods not divisible by 16. */
    return 16 * i + 16 <= p->span ? 16 * i : p->span - 16;
}

static const char *neon_load(bool rust, unsigned int offset)
{
    return str(rust ? "vld1q_u8(p.add(%u))" : "vld1q_u8(p + %u)", offset);
}

static void neon_xor(const char *dst, const char *src)
{
    emit("%s = veorq_u8(%s, %s);\n", dst, dst, src);
}

static void neon_advance(bool rust, unsigned int span)
{
    emit(rust ? "p = p.add(%u);\n" : "p += %u;\n", span);
    emit("n -= %u;\n", span);
}

/*
 * For t = x^128, the ARC identity factors as (t + 1)(t^15 + t + 1).
 * Fold by the trinomial and retain the parity of the discarded coefficients.
 * Adjacent feedback pairs already contain their XOR. Restore the discarded
 * contribution, parity times the trinomial, once before the PMULL finish.
 */
static void neon_parity_loop(bool rust)
{
    neon_xor("r[14]", "r[0]");
    for (unsigned int i = 0; i < 14; i++) {
        neon_xor(str("r[%u]", i), str("r[%u]", i + 1));
    }
    for (unsigned int i = 0; i < 15; i++) {
        if (!(i % 2)) neon_xor("parity", str("r[%u]", i));
        neon_xor(str("r[%u]", i), neon_load(rust, 16 * i));
    }
}

static void neon_store(bool rust, unsigned int offset, const char *value)
{
    emit(rust ? "vst1q_u8(out.add(%u), %s);\n" : "vst1q_u8(out + %u, %s);\n", offset, value);
}

void emit_neon_fold(const struct gen *g)
{
    const struct neon_plan *p = &g->neon;
    if (!p->cutoff) return;
    bool rust = g->rust;
    bool sparse = p->delay[0] != 0;
    unsigned int prefix = p->parity ? 16 : 0;
    unsigned int state = prefix + p->span;
    if (g->detect && rust) emit("\n");
    emit("/*\n"
         " * NEON XOR fold: %s, %u-byte scratch buffer\n"
         " * Powers of x^8: %u, ", sparse ? "sparse" : "periodic", 2 * state, state);
    if (sparse) emit("%u, %u, ", state - 16 * p->delay[0], state - 16 * p->delay[1]);
    emit("0\n */\n");
    if (rust) {
        emit("#[inline(never)]\n");
        emit(g->detect ? "#[cfg(target_arch = \"aarch64\")]\n"
             "#[target_feature(enable = \"" TARGET_AES "\")]\nunsafe " :
             "#[cfg(all(\n\ttarget_endian = \"little\",\n" RUST_ARM("\t") "))]\n");
        emit("fn neon_fold(c: u64, data: &[u8]) -> u64 {\n"
                 "use core::arch::aarch64::*;\n\n"
                 "let mut p = data.as_ptr();\n"
                 "let mut n = data.len();\n"
                 "assert!(n >= %u);\n"
                 "let mut scratch = core::mem::MaybeUninit::<[u8; %u]>::uninit();\n"
                 "let out = scratch.as_mut_ptr().cast::<u8>();\n"
                 "// SAFETY: Each step reads one full group. The final copy ends at\n"
                 "// the input end. Vector stores initialize the prefix before use.\n"
                 "unsafe {\n"
                     "let mut r = [vdupq_n_u8(0); %u];\n", p->cutoff, 2 * state, p->vectors);
        if (p->parity) emit("let mut parity = vdupq_n_u8(0);\n");
    } else {
        emit("#if defined(__aarch64__) && defined(${NAME}_CLMUL)\n"
             "${NAME}_CLMUL_TARGET static uint64_t ${name}_neon_fold(uint64_t c, const uint8_t *p, size_t n)\n"
             "{\n"
                 "uint8_t out[%u];\n"
                 "uint8x16_t r[%u]%s;\n", 2 * state, p->vectors, sparse ? "" : " = {0}");
        if (p->parity) emit("uint8x16_t parity = vdupq_n_u8(0);\n");
    }
    if (sparse) {
        for (unsigned int i = 0; i < p->vectors; i++) {
            emit("r[%u] = %s;\n", i, neon_load(rust, 16 * i));
        }
        const char *seed = g->m.refin ? "c" : rust ? "c.swap_bytes()" : "__builtin_bswap64(c)";
        emit(rust ? "let seed = vcombine_u64(vcreate_u64(%s), vdup_n_u64(0));\n" :
             "uint64x2_t seed = vcombine_u64(vcreate_u64(%s), vdup_n_u64(0));\n", seed);
        neon_xor("r[0]", "vreinterpretq_u8_u64(seed)");
        neon_advance(rust, p->span);
    }
    emit(rust ? "while n >= %u {\n" : "while (n >= %u) {\n", p->span);
    if (p->parity) {
        emit(rust ? "// Fold by t^15 + t + 1 and reuse adjacent pairs for parity.\n" :
             "/* Fold by t^15 + t + 1 and reuse adjacent pairs for parity. */\n");
        neon_parity_loop(rust);
    } else {
        for (unsigned int i = 0; i < p->vectors; i++) {
            const char *lane = str("r[%u]", i);
            if (sparse) {
                for (unsigned int j = 0; j < 2; j++) {
                    neon_xor(str("r[%u]", (i + p->delay[j]) % p->vectors), lane);
                }
            }
            neon_xor(lane, neon_load(rust, neon_offset(p, i)));
        }
    }
    neon_advance(rust, p->span);
    emit("}\n\n");
    if (rust) emit("core::ptr::copy_nonoverlapping(p.add(n).sub(%u), out.add(n), %u);\n", state, state);
    else emit("__builtin_memcpy(out + n, p + n - %u, %u);\n", state, state);
    if (p->parity) {
        neon_store(rust, 0, "parity");
        neon_xor("r[13]", "parity");
        neon_xor("r[14]", "parity");
    }
    for (unsigned int i = 0; i < p->vectors; i++) {
        neon_store(rust, prefix + neon_offset(p, i), str("r[%u]", i));
    }
    if (rust) {
        emit(        "let tail = core::slice::from_raw_parts(out, %u + n);\n"
                     "%s(%s, tail).0\n"
                 "}\n"
             "}\n", state, g->detect ? "basic" : "update_blocks", sparse ? "0" : "c");
        if (!g->detect) emit("\n");
    } else {
        emit(    "return ${name}_clmul(%s, out, %u + n);\n"
             "}\n#endif\n\n", sparse ? "0" : "c", state);
    }
}
