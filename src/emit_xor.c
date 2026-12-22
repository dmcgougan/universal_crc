#include "emit.h"
#include "format.h"
#include "polynomial.h"
#include "rust_target.h"
#include "cpu.h"

#include <inttypes.h>

static bool shrink_sparse(const struct gen *g)
{
    return g->fold.finish == FINISH_ARC || g->fold.finish == FINISH_XMODEM;
}

/*
 * Each step eliminates the oldest 32-byte coefficient. XOR it into
 * the positions of all interior taps. The constant term wraps around
 * to the oldest slot, where it is combined with the next input block.
 * Unroll one group so the compiler can allocate the state to registers.
 */
static void emit_sparse_steps(const struct gen *g, unsigned int steps)
{
    const struct fold_plan *f = &g->fold;
    unsigned int d = f->vectors;
    const char *op = !g->rust && shrink_sparse(g) ? str("${name}_v256_xor") : "_mm256_xor_si256";

    for (unsigned int i = 0; i < steps; i++) {
        for (unsigned int j = 1; j < f->count - 1; j++) {
            unsigned int k = (i + d - f->taps[j]) % d;
            emit("a%u = %s(a%u, a%u);\n", k, op, k, i);
        }
        const char *ptr = str(g->rust ? "p.as_ptr().add(%u).cast()" : "(const void *)(p + %u)",
                              32 * i);
        emit("a%u = %s(a%u, _mm256_loadu_si256(%s));\n", i, op, i, ptr);
    }
    if (g->rust) {
        emit("p = &p[%u..];\n", 32 * steps);
    } else {
        emit("p += %u;\n"
             "n -= %u;\n", 32 * steps, 32 * steps);
    }
    if (steps < d) {
        for (unsigned int i = 0; i < steps; i++) {
            emit(g->rust ? "let old%u = a%u;\n" : "__m256i old%u = a%u;\n", i, i);
        }
        for (unsigned int i = 0; i < d - steps; i++) {
            emit("a%u = a%u;\n", i, i + steps);
        }
        for (unsigned int i = 0; i < steps; i++) {
            emit("a%u = old%u;\n", d - steps + i, i);
        }
    }
}

/*
 * For the two common degree-16 polynomials, halve the state twice
 * before handing it to CLMUL. A pair of coefficients fits a vector
 * at each scale. A delay of 2k + 1 needs the high half of vector
 * i - k - 1 and the low half of i - k. Only the first eight vectors
 * feed back. The last eight are the remainder.
 *
 * XMODEM uses delays 4, 11, 16. For ARC avoid the one-step dependency
 * by reducing modulo x^15 + x + 1 (delays 14, 15) and tracking the
 * missing x + 1 factor separately. Every elimination changes parity
 * by the parity of the coefficient. Restore it by adding a multiple
 * of the trinomial at the last scale.
 */
static void emit_sparse_halve(const struct gen *g, unsigned int bits, bool arc)
{
    bool first = bits != 128;
    const char *type = g->rust ? "let" : str("__m%ui", bits);
    const char *op = bits == 512 ? "_mm512_xor_si512" : first ? "_mm256_xor_si256" : "_mm_xor_si128";
    const char *zero = str("zero%u", bits);
    const char *v = first ? "b" : "r";
    unsigned int even = arc ? 7 : 2;
    unsigned int odd = arc ? 7 : 5;

    emit("%s %s = %s;\n", type, zero, bits == 512 ? "_mm512_setzero_si512()" :
         first ? "_mm256_setzero_si256()" : "_mm_setzero_si128()");
    for (unsigned int i = 0; i < 16; i++) {
        const char *x = first ? str("a%u", i) :
            g->rust ? str("_mm256_extracti128_si256::<%u>(b%u)", i % 2, 8 + i / 2) :
                      str("_mm256_extracti128_si256(b%u, %u)", 8 + i / 2, i % 2);
        emit("%s %s%u = %s;\n", type, v, i, x);
        if (i >= even && i < even + 8) {
            emit("%s%s%u = %s(%s%u, %s%u);\n", g->rust ? "let " : "", v, i, op, v, i, v, i - even);
        }
        if (i >= odd && i <= odd + 8) {
            const char *lo = i == odd ? zero : str("%s%u", v, i - odd - 1);
            const char *hi = i == odd + 8 ? zero : str("%s%u", v, i - odd);
            const char *pair = bits == 512 ?
                str(g->rust ? "_mm512_alignr_epi64::<4>(%s, %s)" :
                              "_mm512_alignr_epi64(%s, %s, 4)", hi, lo) : first ?
                str(g->rust ? "_mm256_permute2x128_si256::<0x21>(%s, %s)" :
                              "_mm256_permute2x128_si256(%s, %s, 0x21)", lo, hi) :
                str(g->rust ? "_mm_alignr_epi8::<8>(%s, %s)" :
                              "_mm_alignr_epi8(%s, %s, 8)", hi, lo);
            emit("%s%s%u = %s(%s%u, %s);\n", g->rust ? "let " : "", v, i, op, v, i, pair);
        }
        if (!arc && i >= 8) {
            emit("%s%s%u = %s(%s%u, %s%u);\n", g->rust ? "let " : "", v, i, op, v, i, v, i - 8);
        }
    }
    if (arc) {
        const char *sum = first ? "parity" : "bits";
        emit("%s %s = %s0;\n", type, sum, v);
        for (unsigned int i = 1; i < 8; i++) {
            emit("%s%s = %s(%s, %s%u);\n", g->rust ? "let " : "", sum, op, sum, v, i);
        }
    }
}

void emit_sparse_halve_wide(const struct gen *g)
{
    bool arc = g->wide_fold.finish == FINISH_ARC;
    emit_sparse_halve(g, 512, arc);
    if (arc) {
        emit(g->rust ?
             "let fix = _mm512_xor_si512(parity, _mm512_alignr_epi64::<4>(parity, parity));\n"
             "let b8 = _mm512_xor_si512(b8, _mm512_maskz_mov_epi64(15, fix));\n"
             "let b15 = _mm512_xor_si512(b15, fix);\n" :
             "__m512i fix = _mm512_xor_si512(parity, _mm512_alignr_epi64(parity, parity, 4));\n"
             "b8 = _mm512_xor_si512(b8, _mm512_maskz_mov_epi64(15, fix));\n"
             "b15 = _mm512_xor_si512(b15, fix);\n");
    }
}

/* The web generator also reads this description of the selected fold. */
static void emit_fold_info(const struct gen *g)
{
    const struct fold_plan *f = &g->fold;
    const char *kind = f->kind == FOLD_PERIOD ? "periodic" :
                       f->kind == FOLD_SPARSE ? "sparse" : "mixed";

    emit("/*\n"
         " * XOR fold: %s, %u-byte scratch buffer\n"
         " * Powers of x^8: ", kind, f->scratch);
    if (f->kind == FOLD_PERIOD) {
        emit("%u, 0", f->span);
    } else {
        unsigned int scale = f->kind == FOLD_SPARSE ? 32 : 1;
        for (unsigned int i = 0; i < f->count; i++) {
            emit("%s%u", i ? ", " : "", scale * f->taps[i]);
        }
    }
    emit("\n */\n");
}

static void emit_fold_sparse(const struct gen *g)
{
    const struct fold_plan *f = &g->fold;
    unsigned int d = f->vectors;
    unsigned int group = f->span;
    bool arc = f->finish == FINISH_ARC;
    bool shrink = shrink_sparse(g);
    unsigned int size = f->state;

    if (g->rust) {
        emit("let (first, mut p) = data.split_at(%u);\n"
             "// SAFETY: %s guarantees AVX2. Each group fits its input slice,\n"
             "// and the final stores fit the fixed-size prefix of tmp.\n"
             "unsafe {\n"
                 "let seed = _mm256_zextsi128_si256(_mm_cvtsi64_si128(%s as i64));\n",
             group, g->detect ? "dispatch" : "cfg", g->m.refin ? "c" : "c.swap_bytes()");
    } else {
        emit("__m256i seed = _mm256_zextsi128_si256(_mm_cvtsi64_si128((long long)%s));\n",
             g->m.refin ? "c" : "__builtin_bswap64(c)");
    }
    for (unsigned int i = 0; i < d; i++) {
        emit(g->rust ? "let mut a%u = _mm256_loadu_si256(first.as_ptr().add(%u).cast());\n" :
                       "__m256i a%u = _mm256_loadu_si256((const void *)(p + %u));\n", i, 32 * i);
    }
    emit("a0 = _mm256_xor_si256(a0, seed);\n");
    if (!g->rust) {
        emit("p += %u;\n"
             "n -= %u;\n", group, group);
    }

    emit("\n");
    /* After whole groups, consume successively smaller partial groups. */
    for (unsigned int j = 0; j < f->levels; j++) {
        unsigned int steps = f->steps[j];
        const char *keyword = j == 0 ? "while" : "if";
        emit(g->rust ? "%s p.len() >= %u {\n" : "%s (n >= %u) {\n", keyword, 32 * steps);
        emit_sparse_steps(g, steps);
        emit("}\n\n");
    }

    if (shrink) {
        emit(g->rust ? "// Reduce at 128 and 64 bits per coefficient.\n" :
                       "/* Reduce at 128 and 64 bits per coefficient */\n");
        emit_sparse_halve(g, 256, arc);
        emit_sparse_halve(g, 128, arc);
        if (arc) {
            emit(g->rust ?
                 "// Restore parity with a multiple of x^15 + x + 1.\n"
                 "let bits = _mm_xor_si128(bits, _mm256_extracti128_si256::<0>(parity));\n"
                 "let bits = _mm_xor_si128(bits, _mm256_extracti128_si256::<1>(parity));\n"
                 "let fix = _mm_xor_si128(bits, _mm_srli_si128::<8>(bits));\n"
                 "let fix = _mm_unpacklo_epi64(fix, _mm_setzero_si128());\n"
                 "let r8 = _mm_xor_si128(r8, fix);\n"
                 "let r15 = _mm_xor_si128(r15, _mm_unpacklo_epi64(fix, fix));\n" :
                 "/* Restore parity with a multiple of x^15 + x + 1 */\n"
                 "bits = _mm_xor_si128(bits, _mm256_extracti128_si256(parity, 0));\n"
                 "bits = _mm_xor_si128(bits, _mm256_extracti128_si256(parity, 1));\n"
                 "__m128i fix = _mm_xor_si128(bits, _mm_srli_si128(bits, 8));\n"
                 "fix = _mm_unpacklo_epi64(fix, _mm_setzero_si128());\n"
                 "r8 = _mm_xor_si128(r8, fix);\n"
                 "r15 = _mm_xor_si128(r15, _mm_unpacklo_epi64(fix, fix));\n");
        }
    }

    /* Copy a fixed suffix ending at the input end. The state overwrites its overlap. */
    unsigned int tail = f->tail;
    emit_fold_info(g);
    if (g->rust) {
        emit("let n = p.len();\n"
             "let mut tmp = [0u8; %u];\n"
             "tmp[%u + n..%u + n].copy_from_slice(&data[data.len() - %u..]);\n",
             f->scratch, f->overlap, size, tail);
    } else {
        emit("uint8_t tmp[%u];\n"
             "memcpy(tmp + %u + n, p + n - %u, %u);\n", f->scratch, f->overlap, tail, tail);
    }
    for (unsigned int i = 0; i < (shrink ? 8 : d); i++) {
        const char *store = shrink ? "_mm_storeu_si128" : "_mm256_storeu_si256";
        emit(g->rust ? "%s(tmp.as_mut_ptr().add(%u).cast(), %s%u);\n" :
                       "%s((void *)(tmp + %u), %s%u);\n", store, (shrink ? 16 : 32) * i,
             shrink ? "r" : "a", shrink ? i + 8 : i);
    }
    if (g->rust) {
        emit(    "update_blocks(0, &tmp[..%u + n]).0\n"
             "}\n", size);
    } else {
        emit("_mm256_zeroupper();\n"
             "return ${name}_clmul(0, tmp, %u + n);\n", size);
    }
}

/*
 * The prefix representative moves past the XOR stream by groups * d + 16
 * bytes. Split the group count into two hex digits, including the extra
 * block in the low digit. Generate the powers by stepping d bytes at a
 * time modulo P so even the longest distance works with 16-bit int.
 */
static void emit_mixed_powers(const struct gen *g, unsigned int d)
{
    const struct model *m = &g->m;
    reg_t step = xpow_mod(m, 8 * d);
    reg_t x = xpow_mod(m, 8 * d - m->refin);

    emit(g->rust ? "const POWERS: [u128; 31] = [\n" : "static const uint64_t powers[31][2] = {\n");
    for (unsigned int i = 0; i <= 240; i++) {
        if (i < 16 || i % 16 == 0) {
            reg_t lo = !i ? xpow_mod(m, 128 - m->refin) :
                       i < 16 ? feed_bits(m, x, 0, 128) : x;
            reg_t hi = feed_bits(m, lo, 0, 64);
            if (m->refin) {
                reg_t tmp = reflect(hi, 64);
                hi = reflect(lo, 64);
                lo = tmp;
            }
            if (g->rust) {
                emit("0x%016" PRIx64 "%016" PRIx64 ",\n", hi, lo);
            } else {
                emit("{ %s, %s },\n", hex(lo, 16), hex(hi, 16));
            }
        }
        if (i) {
            reg_t product = 0;
            for (reg_t b = step; b; b >>= 1) {
                if (b & 1) product ^= x;
                x = feed_bits(m, x, 0, 1);
            }
            x = product;
        }
    }
    emit(g->rust ? "];\n\n" : "};\n\n");
}

/*
 * At offset i, a delay b reads ring[d+i-b]. For i < b the first copy
 * supplies the previous group, otherwise the second supplies this group.
 * The shortest delay must cover a full vector, even in the final drain.
 */
static void emit_mixed_vector(const struct gen *g, unsigned int d, unsigned int offset, bool drain)
{
    const struct fold_plan *f = &g->fold;

    if (g->rust) {
        emit("let v = mix(&bytes[i..], &ring[i..]);\n"
             "ring[i..i + 32].copy_from_slice(&v);\n");
        if (!drain) emit("ring[i + %u..i + %u].copy_from_slice(&v);\n", d, d + 32);
        return;
    }
    emit("__m256i v%u = _mm256_loadu_si256((const void *)(p + i%s));\n",
         offset, offset ? str(" + %u", offset) : "");
    for (unsigned int j = 1; j < f->count; j++) {
        unsigned int delta = d + offset - (f->taps[0] - f->taps[j]);
        emit("v%u = _mm256_xor_si256(v%u, _mm256_loadu_si256((const void *)(ring + i + %u)));\n",
             offset, offset, delta);
    }
    emit("_mm256_storeu_si256((void *)(ring + i + %u), v%u);\n", offset, offset);
    if (!drain) emit("_mm256_storeu_si256((void *)(ring + i + %u), v%u);\n", d + offset, offset);
}

static void emit_mixed_rust_helpers(const struct gen *g, unsigned int d)
{
    const struct fold_plan *f = &g->fold;

    emit_rust_block(g->m.refin);
    emit(g->detect ? "#[inline(always)]\n" : "#[inline]\n");
    emit("fn fold(x: u128, k: u128, data: u128) -> u128 {\n"
             "// SAFETY: %s requires PCLMULQDQ. Both types hold any 128 bits.\n"
             "unsafe {\n"
                 "let a = core::mem::transmute::<u128, __m128i>(x);\n"
                 "let b = core::mem::transmute::<u128, __m128i>(k);\n"
                 "let v = core::mem::transmute::<u128, __m128i>(data);\n"
                 "let lo = _mm_clmulepi64_si128::<0x00>(a, b);\n"
                 "let hi = _mm_clmulepi64_si128::<0x11>(a, b);\n"
                 "// Keep the XOR in vector registers across iterations.\n"
                 "let sum = _mm_xor_si128(_mm_xor_si128(lo, hi), v);\n"
                 "core::mem::transmute::<__m128i, u128>(sum)\n"
             "}\n"
         "}\n\n"
         "%s", g->detect ? "dispatch" : "cfg", g->detect ? "#[inline(always)]\n" : "#[inline]\n");
    emit("fn mix(bytes: &[u8], history: &[u8]) -> [u8; 32] {\n"
             "let load = |s: &[u8]| {\n"
                 "let b: [u8; 32] = s[..32].try_into().unwrap();\n"
                 "// SAFETY: both types hold any 256 bits.\n"
                 "unsafe { core::mem::transmute::<[u8; 32], __m256i>(b) }\n"
             "};\n"
             "// SAFETY: %s requires AVX2. Both types hold any 256 bits.\n"
             "unsafe {\n"
                 "let mut v = load(bytes);\n", g->detect ? "dispatch" : "cfg");
    for (unsigned int j = 1; j < f->count; j++) {
        unsigned int delta = d - (f->taps[0] - f->taps[j]);
        emit(    "v = _mm256_xor_si256(v, load(&history[%u..]));\n", delta);
    }
    emit(        "core::mem::transmute::<__m256i, [u8; 32]>(v)\n"
             "}\n"
         "}\n\n");
}

static void emit_mixed_stride(const struct gen *g, const char *offset)
{
    for (unsigned int i = 0; i < g->fold.lanes; i++) {
        if (g->rust) {
            emit("a%u = fold(a%u, k, block(&pre[%s%u..%s%u]));\n",
                 i, i, offset, 16 * i, offset, 16 * (i + 1));
        } else {
            emit("a%u = ${name}_v128_fold(a%u, k, ${name}_v128_load(prefix + %u));\n", i, i, 16 * i);
        }
    }
}

/*
 * One loop advances independent streams. CLMUL covers the prefix, XOR the
 * suffix. Drain one extra group of input into the first half of the ring.
 * Zeroing the second half discards feedback beyond the end of that group.
 */
static void emit_fold_mixed(const struct gen *g)
{
    const struct fold_plan *f = &g->fold;
    unsigned int step = f->step;
    unsigned int d = f->span;
    unsigned int lanes = f->lanes;
    unsigned int stride = f->stride;
    unsigned int a = f->prefix;
    unsigned int tail = f->tail;
    unsigned int start = f->overlap;
    bool combine = f->finish == FINISH_COMBINED;
    const char *k = clmul_constants(g, stride * 8);

    emit_fold_info(g);
    if (g->rust) emit_mixed_rust_helpers(g, d);
    emit_mixed_powers(g, d);
    if (g->rust) {
        emit("let mut data = data;\n"
             "let mut c = c;\n"
             "while data.len() >= %u {\n"
                 "// Advance the prefix by CLMUL and the suffix by XOR in parallel.\n"
                 "let groups = ((data.len() - %u) / %u).min(255);\n", f->cutoff, f->fixed, f->group);
        if (combine) {
            emit("// Fold whole strides into the prefix unless another full group remains.\n"
                 "let rem = data.len() - %u - groups * %u;\n"
                 "let head = if rem < %u { rem / %u * %u } else { 0 };\n"
                 "let (prefix, rest) = data.split_at(%u + groups * %u + head);\n",
                 f->fixed, f->group, f->group, stride, stride, stride, a);
        } else {
            emit("let (prefix, rest) = data.split_at(%u + groups * %u);\n", stride, a);
        }
        emit(    "let (suffix, rest) = rest.split_at(groups * %u);\n"
                 "let (bytes, tail) = rest.split_at(%u);\n"
                 "let mut ring = [0u8; %u];\n"
                 "let k = %s;\n", d, d, f->scratch, k);
    } else {
        /* Amortise alignment over long updates with two XOR vectors per step. */
        if (f->align) {
            emit("/* Fold 16 to 47 bytes to align both streams on a 32-byte boundary. */\n"
                 "if (n >= 32768 && ((uintptr_t)p & 31)) {\n"
                     "size_t lead = 16 + (-(uintptr_t)(p + 16) & 31);\n"
                     "c = ${name}_clmul(c, p, lead);\n"
                     "p += lead;\n"
                     "n -= lead;\n"
                 "}\n\n");
        }
        emit("while (n >= %u) {\n"
                 "/* Advance the prefix by CLMUL and the suffix by XOR in parallel. */\n"
                 "size_t groups = (n - %u) / %u;\n"
                 "if (groups > 255) groups = 255;\n"
                 "const uint8_t *prefix = p;\n"
                 "uint8_t ring[%u] __attribute__((aligned(32)));\n"
                 "/* The second copy only supplies bytes written in this group. */\n"
                 "memset(ring, 0, %u);\n"
                 "const __m128i k = %s;\n", f->cutoff, f->fixed, f->group, f->scratch, d, k);
    }
    for (unsigned int i = 0; i < lanes; i++) {
        if (g->rust) {
            emit("let mut a%u = block(&prefix[%u..%u]);\n", i, 16 * i, 16 * (i + 1));
        } else {
            emit("__m128i a%u = ${name}_v128_load(prefix + %u);\n", i, 16 * i);
        }
    }
    if (g->rust) {
        emit(    "a0 ^= %s;\n\n", g->m.refin ? "c as u128" : "(c as u128) << 64");
        if (combine) {
            emit("let (first, rest_prefix) = prefix[%u..].split_at(head);\n"
                 "for pre in first.chunks_exact(%u) {\n", stride, stride);
            emit_mixed_stride(g, "");
            emit("}\n"
                 "let prefix = rest_prefix.chunks_exact(%u);\n", a);
        } else {
            emit("let prefix = prefix[%u..].chunks_exact(%u);\n", stride, a);
        }
        emit(    "for (pre, bytes) in prefix.zip(suffix.chunks_exact(%u)) {\n"
                     "for j in 0..%u {\n"
                         "let i = j * %u;\n", d, d / step, step);
    } else {
        emit(    "a0 = _mm_xor_si128(a0, ${name}_v128_make(%s));\n"
                 "prefix += %u;\n", g->m.refin ? "0, c" : "c, 0", stride);
        if (combine) {
            emit("n -= %u + groups * %u;\n"
                 "/* Fold whole strides into the prefix unless another full group remains. */\n"
                 "while (n >= %u && n < %u) {\n",
                 f->fixed, f->group, stride, f->group);
            emit_mixed_stride(g, "");
            emit(    "prefix += %u;\n"
                     "n -= %u;\n"
                 "}\n"
                 "p = prefix + groups * %u;\n\n",
                 stride, stride, a);
        } else {
            emit("p = prefix + groups * %u;\n"
                 "n -= %u + groups * %u;\n\n", a, f->fixed, f->group);
        }
        emit(    "for (size_t group = 0; group < groups; group++) {\n"
                     "for (size_t i = 0; i < %u; i += %u) {\n", d, step);
    }
    for (unsigned int j = 0; j < f->vectors; j++) {
        if (g->rust && j) emit("let i = i + 32;\n");
        emit_mixed_vector(g, d, j * 32, false);
    }
    if (g->rust) emit("let pos = j * %u;\n", stride);
    emit_mixed_stride(g, "pos + ");
    if (g->rust) {
        emit(        "}\n"
                 "}\n\n"
                 "// Move the prefix past the XOR stream in two base-16 steps.\n"
                 "let mut z = a%u;\n", lanes - 1);
    } else {
        emit(            "prefix += %u;\n"
                     "}\n"
                     "p += %u;\n"
                 "}\n\n"
                 "/* Move the prefix past the XOR stream in two base-16 steps. */\n"
                 "__m128i z = a%u;\n", stride, d, lanes - 1);
    }
    for (unsigned int i = 0; i + 1 < lanes; i++) {
        const char *merge = clmul_constants(g, (lanes - 1 - i) * 128);
        emit(g->rust ? "z = fold(a%u, %s, z);\n" :
                       "z = _mm_xor_si128(z, ${name}_v128_advance(a%u, %s));\n", i, merge);
    }
    if (g->rust) {
        emit(    "z = fold(z, POWERS[groups & 15], 0);\n"
                 "if groups >= 16 {\n"
                     "z = fold(z, POWERS[15 + (groups >> 4)], 0);\n"
                 "}\n\n"
                 "// Drain only the feedback from preceding groups.\n"
                 "ring[%u..].fill(0);\n"
                 "for i in (0..%u).step_by(32) {\n"
                     "let v = mix(&bytes[i..], &ring[i..]);\n"
                     "ring[i..i + 32].copy_from_slice(&v);\n"
                 "}\n"
                 "let first = block(&ring[..16]) ^ z;\n"
                 "ring[..16].copy_from_slice(&first.to_%s_bytes());\n", d, d, g->m.refin ? "le" : "be");
        if (combine) {
            emit("let extra = if tail.len() < %u { tail.len() } else { 0 };\n"
                 "if extra != 0 {\n"
                     "// Append the tail with a fixed-size copy, then restore the overlap.\n"
                     "let saved: [u8; %u] = ring[%u..%u].try_into().unwrap();\n"
                     "ring[%u + extra..%u + extra].copy_from_slice(&rest[%u + extra..%u + extra]);\n"
                     "ring[%u..%u].copy_from_slice(&saved);\n"
                 "}\n",
                 tail, tail, start, d, start, d, start, d, start, d);
        } else {
            emit("let extra = if tail.len() < %u { tail.len() } else { 0 };\n"
                 "ring[%u..%u + extra].copy_from_slice(&tail[..extra]);\n", tail, d, d);
        }
        emit(    "c = update_blocks(0, &ring[..%u + extra]).0;\n"
                 "data = &tail[extra..];\n"
             "}\n"
             "if data.is_empty() {\n"
                 "c\n"
             "} else {\n"
                 "update_blocks(c, data).0\n"
             "}\n", d);
    } else {
        emit(    "z = ${name}_v128_advance(z, _mm_loadu_si128((const void *)powers[groups & 15]));\n"
                 "if (groups >= 16) {\n"
                     "z = ${name}_v128_advance(z, _mm_loadu_si128((const void *)powers[15 + (groups >> 4)]));\n"
                 "}\n\n"
                 "/* Drain only the feedback from preceding groups. */\n"
                 "memset(ring + %u, 0, %u);\n"
                 "for (size_t i = 0; i < %u; i += 32) {\n", d, d, d);
        emit_mixed_vector(g, d, 0, true);
        emit(    "}\n"
                 "p += %u;\n"
                 "z = _mm_xor_si128(z, ${name}_v128_load(ring));\n"
                 "_mm_storeu_si128((void *)ring, %s);\n", d, g->m.refin ? "z" : str("${name}_v128_reverse(z)"));
        if (combine) {
            emit("if (n < %u) {\n"
                     "/* Append the tail with a fixed-size copy, then restore the overlap. */\n"
                     "uint8_t saved[%u];\n"
                     "memcpy(saved, ring + %u, %u);\n"
                     "memcpy(ring + %u + n, p + n - %u, %u);\n"
                     "memcpy(ring + %u, saved, %u);\n"
                     "_mm256_zeroupper();\n"
                     "return ${name}_clmul(0, ring, %u + n);\n"
                 "}\n"
                 "_mm256_zeroupper();\n",
                 tail, tail, start, tail, start, tail, tail, start, tail, d);
        } else {
            emit("_mm256_zeroupper();\n"
                 "if (n < %u) {\n"
                     "memcpy(ring + %u, p, n);\n"
                     "return ${name}_clmul(0, ring, %u + n);\n"
                 "}\n", tail, d, d);
        }
        emit(    "c = ${name}_clmul(0, ring, %u);\n"
             "}\n"
             "return ${name}_clmul(c, p, n);\n",
             d);
    }
}

/*
 * A shift by one period leaves the CRC contribution of each byte unchanged.
 * XOR complete periods together and reduce once with the original seed. For
 * a partial last vector, overlapping stores write identical bytes. Copying
 * a full period from the end before those stores keeps the suffix in place.
 */
static void emit_fold_period(const struct gen *g)
{
    const struct fold_plan *f = &g->fold;
    unsigned int d = f->span;
    unsigned int vectors = f->vectors;

    emit_fold_info(g);
    if (g->rust) {
        emit("let tail = data.len() %% %u;\n"
             "let mut buf = [0u8; %u];\n"
             "buf[tail..tail + %u].copy_from_slice(&data[data.len() - %u..]);\n"
             "// SAFETY: AVX2 is enabled. Every 32-byte access fits in one stripe.\n"
             "unsafe {\n", d, f->scratch, d, d);
    } else {
        emit("size_t tail = n %% %u;\n"
             "uint8_t buf[%u];\n\n"
             "memcpy(buf + tail, p + n - %u, %u);\n", d, f->scratch, d, d);
    }
    for (unsigned int i = 0; i < vectors; i++) {
        emit(g->rust ? "let mut a%u = _mm256_setzero_si256();\n" :
                       "__m256i a%u = _mm256_setzero_si256();\n", i);
    }
    emit(g->rust ? "for stripe in data.chunks_exact(%u) {\n" :
                   "for (size_t i = 0; i < n - tail; i += %u) {\n", d);
    for (unsigned int i = 0; i < vectors; i++) {
        unsigned int off = i + 1 == vectors ? d - 32 : 32 * i;
        emit(g->rust ? "a%u = _mm256_xor_si256(a%u, _mm256_loadu_si256(stripe.as_ptr().add(%u).cast()));\n" :
                       "a%u = _mm256_xor_si256(a%u, _mm256_loadu_si256((const void *)(p + i + %u)));\n",
             i, i, off);
    }
    emit("}\n");
    for (unsigned int i = 0; i < vectors; i++) {
        unsigned int off = i + 1 == vectors ? d - 32 : 32 * i;
        emit(g->rust ? "_mm256_storeu_si256(buf.as_mut_ptr().add(%u).cast(), a%u);\n" :
                       "_mm256_storeu_si256((void *)(buf + %u), a%u);\n", off, i);
    }
    if (g->rust) {
        emit("}\n"
             "update_blocks(c, &buf[..%u + tail]).0\n", d);
    } else {
        emit("_mm256_zeroupper();\n"
             "return ${name}_clmul(c, buf, %u + tail);\n", d);
    }
}

void emit_xor_fold(const struct gen *g)
{
    if (g->fold.kind == FOLD_NONE) return;
    if (g->wide_fold.cutoff) emit_wide_xor(g);
    if (g->rust) {
        if (g->detect) {
            emit("#[cfg(target_arch = \"x86_64\")]\n"
                 "#[target_feature(enable = \"%s\")]\n"
                 "unsafe ", x86_targets(X86_XOR_FOLD, true));
        } else {
            emit_rust_x86_cfg(X86_XOR_FOLD);
        }
        emit("fn xor_fold(c: u64, data: &[u8]) -> u64 {\n"
                 "use core::arch::x86_64::*;\n\n");
        if (g->detect) {
            emit(    "#[inline]\n"
                     "fn update_blocks(c: u64, data: &[u8]) -> (u64, &[u8]) {\n"
                         "// SAFETY: xor_fold requires PCLMULQDQ and SSSE3.\n"
                         "unsafe { shuffle(c, data) }\n"
                     "}\n\n");
        }
    } else {
        emit("#if defined(__x86_64__) && defined(${NAME}_CLMUL)\n"
             "#include <string.h>\n\n");
        if (shrink_sparse(g)) {
            /*
             * GCC 15 merges integer XORs across the 16-vector loop and
             * spills live vectors. VXORPS is bitwise and keeps the original
             * dependency chains. The casts generate no instructions.
             */
            emit("__attribute__((target(\"" TARGET_AVX2 "\")))\n"
                 "static inline __m256i ${name}_v256_xor(__m256i a, __m256i b)\n"
                 "{\n"
                     "__m256 x = _mm256_castsi256_ps(a);\n"
                     "__m256 y = _mm256_castsi256_ps(b);\n"
                     "return _mm256_castps_si256(_mm256_xor_ps(x, y));\n"
                 "}\n\n");
        }
        emit("__attribute__((target(\"%s,%s\"), noinline))\n"
             "static uint64_t ${name}_xor_fold(uint64_t c, const uint8_t *p, size_t n)\n"
             "{\n", x86_features[X86_XOR_FOLD].c_target, x86_targets(X86_SHUFFLE, false));
    }
    switch (g->fold.kind) {
    case FOLD_PERIOD: emit_fold_period(g); break;
    case FOLD_SPARSE: emit_fold_sparse(g); break;
    case FOLD_MIXED: emit_fold_mixed(g); break;
    case FOLD_NONE: break;
    }
    if (g->rust && g->detect) emit("}\n");
    else emit(g->rust ? "}\n\n" : "}\n#endif\n\n");
}
