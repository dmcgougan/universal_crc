#include "emit.h"
#include "format.h"
#include "rust_target.h"

/* Emit one stripe, rotating the register names at generation time. */
static const char *wide_load_at(const struct gen *g, unsigned int i)
{
    return str(g->rust ? "_mm512_loadu_si512(p.as_ptr().add(%u).cast())" :
                         "_mm512_loadu_si512(p + %u)", 64 * i);
}

static const char *wide_align(const struct gen *g, const char *hi, const char *lo, unsigned int bytes)
{
    return g->rust ? str("_mm512_alignr_epi32::<%u>(%s, %s)", bytes / 4, hi, lo) :
                     str("_mm512_alignr_epi32(%s, %s, %u)", hi, lo, bytes / 4);
}

static const char *wide_temp(const struct gen *g, unsigned int *id, const char *expr)
{
    const char *name = str("v%u", (*id)++);
    emit("%s %s = %s;\n", g->rust ? "let" : "__m512i", name, expr);
    return name;
}

/* Fold triples first, keeping independent XORs available to the scheduler. */
static const char *wide_sum(const struct gen *g, unsigned int *id, const char **terms, unsigned int n)
{
    while (n >= 3) {
        const char *expr = str(g->rust ? "_mm512_ternarylogic_epi64::<0x96>(%s, %s, %s)" :
                                         "_mm512_ternarylogic_epi64(%s, %s, %s, 0x96)",
                               terms[0], terms[1], terms[2]);
        n -= 2;
        if (n == 1) return expr;
        for (unsigned int i = 0; i + 1 < n; i++) terms[i] = terms[i + 3];
        terms[n - 1] = wide_temp(g, id, expr);
    }
    return n == 1 ? terms[0] : str("_mm512_xor_si512(%s, %s)", terms[0], terms[1]);
}

/*
 * For the IEEE polynomial three delays end 40 bytes into a vector.
 * XOR before aligning, then carry the combined vector to the next
 * iteration. A lone fractional delay uses its two neighbors directly.
 */
static void emit_feedback(const struct gen *g, unsigned int i, unsigned int *id)
{
    const struct wide_fold_plan *f = &g->wide_fold;
    unsigned int d = f->vectors;
    const char *terms[9] = { wide_temp(g, id, wide_load_at(g, i)) };
    unsigned int n = 1;
    if (!i) terms[n++] = "seed";
    for (unsigned int shift = 0; shift < 64; shift += 4) {
        const char *group[7];
        unsigned int count = 0, index = 0;
        for (unsigned int j = 0; j < f->count; j++) {
            if (f->delay[j] % 64 != shift) continue;
            index = (i + d - f->delay[j] / 64) % d;
            if (shift) group[count++] = str("a%u", index);
            else terms[n++] = str("a%u", index);
        }
        if (!count) continue;
        const char *hi = group[0];
        const char *lo = str("a%u", (index + d - 1) % d);
        if (count > 1) {
            hi = wide_temp(g, id, wide_sum(g, id, group, count));
            lo = "prev";
        }
        terms[n++] = wide_temp(g, id, wide_align(g, hi, lo, 64 - shift));
        if (count > 1) emit("prev = %s;\n", hi);
    }
    emit("a%u = %s;\n", i, wide_sum(g, id, terms, n));
}

/*
 * End feedback at the stripe boundary and inject the pending terms into
 * the next stripe. A delay reaching past the history contributes zero.
 */
static const char *wide_drain(const struct gen *g, unsigned int i, unsigned int *id)
{
    const struct wide_fold_plan *f = &g->wide_fold;
    const char *terms[8] = { wide_temp(g, id, wide_load_at(g, i)) };
    unsigned int n = 1;
    for (unsigned int j = 0; j < f->count; j++) {
        unsigned int pos = 64 * (f->vectors + i) - f->delay[j];
        unsigned int k = pos / 64;
        if (k >= f->vectors) continue;
        const char *a = str("a%u", k);
        if (pos % 64) {
            const char *b = k + 1 < f->vectors ? str("a%u", k + 1) : "_mm512_setzero_si512()";
            a = wide_temp(g, id, wide_align(g, b, a, pos % 64));
        }
        terms[n++] = a;
    }
    return n == 1 ? terms[0] : wide_temp(g, id, wide_sum(g, id, terms, n));
}

static void emit_wide_stripe(const struct gen *g, unsigned int *id)
{
    const struct wide_fold_plan *f = &g->wide_fold;
    unsigned int d = f->vectors;
    const char *var = g->rust ? "let mut" : "__m512i";
    emit("%s seed = _mm512_zextsi128_si512(%s);\n", g->rust && f->sparse ? "let" : var,
         g->rust ? (g->m.refin ? "_mm_cvtsi64_si128(c as i64)" : "_mm_cvtsi64_si128(c.swap_bytes() as i64)") :
                   str("${name}_v128_make(0, %s)", g->m.refin ? "c" : "__builtin_bswap64(c)"));
    for (unsigned int i = 0; i < d; i++) {
        emit("%s a%u = %s;\n", var, i, f->sparse ? wide_load_at(g, i) : "_mm512_setzero_si512()");
    }
    if (f->sparse) {
        emit("a0 = _mm512_xor_si512(a0, seed);\n");
        if (g->rust) emit("p = &p[%u..];\n", 64 * d);
        else emit("p += %u;\nn -= %u;\n", 64 * d, 64 * d);
    } else if (f->shared_shift) {
        emit("%s prev = _mm512_setzero_si512();\n", var);
    }

    /* Dense schedules leave a full stripe for the drain. */
    unsigned int need = (f->sparse ? 64 : 128) * d;
    emit(g->rust ? "while p.len() >= %u {\n" : "while (n >= %u) {\n", need);
    for (unsigned int i = 0; i < d; i++) {
        if (f->sparse) {
            for (unsigned int j = 0; j + 1 < f->count; j++) {
                unsigned int k = (i + f->delay[j] / 64) % d;
                emit("a%u = _mm512_xor_si512(a%u, a%u);\n", k, k, i);
            }
            emit("a%u = _mm512_xor_si512(a%u, %s);\n", i, i, wide_load_at(g, i));
        } else {
            emit_feedback(g, i, id);
        }
    }
    if (!f->sparse) emit("seed = _mm512_setzero_si512();\n");
    if (g->rust) emit(    "p = &p[%u..];\n", 64 * d);
    else emit(    "p += %u;\nn -= %u;\n", 64 * d, 64 * d);
    emit("}\n\n");
}

void emit_wide_xor(const struct gen *g)
{
    const struct wide_fold_plan *f = &g->wide_fold;
    unsigned int span = f->delay[f->count - 1];
    unsigned int size = 64 * f->vectors;
    bool halve = f->finish != FINISH_CLMUL;
    unsigned int state = halve ? size / 2 : size;
    if (g->rust) {
        if (g->detect) {
            emit("#[cfg(target_arch = \"x86_64\")]\n"
                 "#[target_feature(enable = \"%s\")]\n", x86_targets(X86_WIDE, true));
        } else {
            emit_rust_x86_cfg(X86_WIDE);
        }
        emit("#[inline(never)]\n"
             "%sfn wide_xor(c: u64, mut p: &[u8]) -> u64 {\n"
                 "use core::arch::x86_64::*;\n\n", g->detect ? "unsafe " : "");
    } else {
        emit("#if defined(${NAME}_CLMUL) && defined(${NAME}_WIDE_TARGET)\n"
             "#include <string.h>\n\n"
             "${NAME}_WIDE_TARGET __attribute__((noinline))\n"
             "static uint64_t ${name}_wide_xor(uint64_t c, const uint8_t *p, size_t n)\n"
             "{\n");
    }
    emit("/*\n"
         " * AVX-512 XOR fold: %s, %u-byte scratch buffer\n"
         " * Powers of x^8: %u", f->sparse ? "sparse" : "grouped", state + size, span);
    for (unsigned int i = 0; i < f->count; i++) emit(", %u", span - f->delay[i]);
    emit("\n */\n");
    if (g->rust) {
        emit("assert!(p.len() >= %u);\n"
             "// SAFETY: %s guarantees the vector features. The cutoff covers\n"
             "// two stripes plus any alignment prefix. Each loop checks the\n"
             "// remaining input. The final state and tail fit in tmp.\n"
             "unsafe {\n", f->cutoff, g->detect ? "dispatch" : "cfg");
    }
    if (f->sparse) {
        if (g->rust) {
            emit("// Consume 16 to 79 bytes when needed to align subsequent loads.\n"
                 "let c = if p.as_ptr() as usize & 63 != 0 {\n"
                     "let lead = 16 + (p.as_ptr().add(16) as usize).wrapping_neg() %% 64;\n"
                     "let head = &p[..lead];\n"
                     "p = &p[lead..];\n"
                     "%s(c, head).0\n"
                 "} else {\n"
                     "c\n"
                 "};\n", g->detect ? "shuffle" : "update_blocks");
        } else {
            emit("/* Consume 16 to 79 bytes when needed to align subsequent loads. */\n"
                 "if ((uintptr_t)p & 63) {\n"
                     "size_t lead = 16 + (-(uintptr_t)(p + 16) & 63);\n"
                     "c = ${name}_clmul(c, p, lead);\n"
                     "p += lead;\n"
                     "n -= lead;\n"
                 "}\n");
        }
    }
    unsigned int id = 0;
    emit_wide_stripe(g, &id);
    if (halve) emit_sparse_halve_wide(g);
    emit(g->rust ? "let mut tmp = [0u8; %u];\n" : "uint8_t tmp[%u];\n", state + size);
    for (unsigned int i = 0; i < state / 64; i++) {
        const char *value = f->sparse ? (halve ? str("b%u", i + 8) : str("a%u", i)) : wide_drain(g, i, &id);
        emit(g->rust ? "_mm512_storeu_si512(tmp.as_mut_ptr().add(%u).cast(), %s);\n" :
                       "_mm512_storeu_si512(tmp + %u, %s);\n", 64 * i, value);
    }
    if (!f->sparse) {
        if (g->rust) emit("p = &p[%u..];\n", size);
        else emit("p += %u;\nn -= %u;\n", size, size);
    }
    if (g->rust) {
        emit(    "tmp[%u..%u + p.len()].copy_from_slice(p);\n"
                 "wide(0, &tmp[..%u + p.len()])\n"
             "}\n"
         "}\n\n", state, state, state);
    } else {
        emit(    "memcpy(tmp + %u, p, n);\n"
                 "return ${name}_wide(0, tmp, %u + n);\n"
             "}\n"
             "#endif\n\n", state, state);
    }
}
