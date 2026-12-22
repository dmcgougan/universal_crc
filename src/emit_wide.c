#include "emit.h"
#include "format.h"
#include "polynomial.h"
#include "rust_target.h"

/*
 * Four registers hold sixteen independent 128-bit streams. Handle the
 * incomplete stripe first, so even a partial load stays within the buffer.
 * Each prefix lane moves forward by the same number of bytes, irrespective
 * of its position. The final stripe needs a different distance per lane.
 */
static bool compact_prefix(const struct gen *g)
{
    return g->m.width <= 32 && !clmul_reverse_last(&g->m);
}

/* Lane 15 is already in place. Its products vanish and we retain it by XOR. */
static void emit_wide_factors(const struct gen *g)
{
    emit(g->rust ? "const MERGE: [u128; 16] = [\n" :
                   "static const uint64_t merge[16][2] = {\n");
    for (unsigned int i = 15; i; i--) {
        if (g->rust) {
            emit("%s,\n", clmul_constants(g, 128 * i));
        } else {
            struct constants k = clmul_factors(&g->m, 128 * i);
            emit(    "{ %s, %s },\n", hex(k.lo, 16), hex(k.hi, 16));
        }
    }
    emit(g->rust ? "0,\n];\n" : "{ 0, 0 }\n};\n");
}

/*
 * For widths up to 32, a reduced power fits in half a multiplier.
 * A shift covers three further bytes without overflow. The factors
 * for the two halves of a lane differ by eight bytes (two entries).
 */
static void emit_short_powers(const struct gen *g)
{
    reg_t powers[66];

    for (unsigned int i = 0; i < 66; i++) {
        struct constants k = clmul_factors(&g->m, 8 * (4 * i + 1));
        powers[i] = g->m.refin ? k.hi >> 32 : k.lo;
    }
    emit(g->rust ? "#[rustfmt::skip]\nconst POWERS: [u32; 66] = [\n" : "static const uint32_t powers[] = {\n");
    emit_values(powers, 66, 8, false);
    emit(g->rust ? "];\n" : "};\n");
}

static void emit_wide_prefix(const struct gen *g, bool little)
{
    if (!compact_prefix(g)) {
        emit("/* Absorb 0..15 bytes so the remaining distance is in merge. */\n"
             "size_t r = d %% 16;\n"
             "if (r) {\n"
                 "static const uint8_t masks[48] = {\n"
                     "128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128,\n"
                     "0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,\n"
                     "128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128\n"
                 "};\n"
                 "__m128i x = _mm_xor_si128(s, ${name}_v128_load(p));\n"
                 "__m128i head = _mm_shuffle_epi8(x, _mm_loadu_si128((const void *)(masks + %s)));\n"
                 "__m128i rest = _mm_shuffle_epi8(s, _mm_loadu_si128((const void *)(masks + %s)));\n"
                 "s = _mm_xor_si128(rest, ${name}_v128_advance(head, %s));\n"
                 "p += r;\n"
                 "n -= r;\n"
                 "d -= r;\n"
             "}\n", little ? "r" : "32 - r", little ? "16 + r" : "16 - r", clmul_constants(g, 128));
    }
    emit("__m512i seed = _mm512_zextsi128_si512(s);\n"
         "if (d) {\n");
    if (compact_prefix(g)) {
        emit(    "/* One power per four bytes. Shift by up to three more bytes. */\n");
        emit_short_powers(g);
        emit(    "size_t q = (d - 1) / 4;\n"
                 "size_t shift = %s8 * ((d - 1) %% 4);\n"
                 "__m128i pair = ${name}_v128_make((uint64_t)powers[%s] << shift,\n"
                 "                              (uint64_t)powers[%s] << shift);\n",
             little ? "32 - " : "", little ? "q" : "q + 2", little ? "q + 2" : "q");
    } else {
        emit(    "__m128i pair = _mm_loadu_si128((const void *)merge[15 - d / 16]);\n");
    }
    emit(        "__m512i k = _mm512_broadcast_i32x4(pair);\n"
                 "__m512i first = _mm512_xor_si512(${name}_wide_load(p, d), seed);\n"
                 "v0 = ${name}_wide_fold(first, k, v0);\n");
    for (unsigned int i = 1; i < 4; i++) {
        emit(    "if (d > %u) v%u = ${name}_wide_fold(${name}_wide_load(p + %u, d - %u), k, v%u);\n",
             i * 64, i, i * 64, i * 64, i);
    }
    emit("} else {\n"
             "v0 = _mm512_xor_si512(v0, seed);\n"
         "}\n\n");
}

static void emit_c_wide(const struct gen *g)
{
    bool reverse = clmul_reverse_last(&g->m);
    bool little = g->m.refin || reverse;

    emit("#if defined(${NAME}_CLMUL) && defined(${NAME}_WIDE_TARGET)\n"
         "${NAME}_WIDE_TARGET static inline __m512i ${name}_wide_fold(__m512i x, __m512i k, __m512i data)\n"
         "{\n"
             "__m512i lo = _mm512_clmulepi64_epi128(x, k, 0);\n"
             "__m512i hi = _mm512_clmulepi64_epi128(x, k, 17);\n"
             "return _mm512_ternarylogic_epi64(lo, hi, data, 0x96);\n"
         "}\n\n"
         "/* At least 64 bytes are readable, even for the prefix before a full stripe. */\n"
         "${NAME}_WIDE_TARGET static inline __m512i ${name}_wide_load(const uint8_t *p, size_t count)\n"
         "{\n"
             "__m512i x = _mm512_loadu_si512(p);\n"
             "if (count < 64) x = _mm512_maskz_mov_epi8((UINT64_C(1) << count) - 1, x);\n");
    if (!little) {
        emit("const __m128i order = _mm_set_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);\n"
             "x = _mm512_shuffle_epi8(x, _mm512_broadcast_i32x4(order));\n");
    }
    emit(    "return x;\n"
         "}\n\n"
         "${NAME}_WIDE_TARGET __attribute__((noinline))\n"
         "static uint64_t ${name}_wide(uint64_t c, const uint8_t *p, size_t n)\n"
         "{\n");
    emit_wide_factors(g);
    emit("size_t d = n %% 256;\n");
    for (unsigned int i = 0; i < 4; i++) {
        emit("__m512i v%u = ${name}_wide_load(p + d + %u, 64);\n", i, i * 64);
    }
    emit("__m128i s = ${name}_v128_make(%s);\n", reverse ? "0, c >> 56" : little ? "0, c" : "c, 0");
    emit_wide_prefix(g, little);
    emit("p += d + 256;\n"
         "n -= d + 256;\n"
         "const __m512i step = _mm512_broadcast_i32x4(%s);\n"
         "while (n) {\n", clmul_constants(g, 2048));
    for (unsigned int i = 0; i < 4; i++) {
        emit(    "v%u = ${name}_wide_fold(v%u, step, ${name}_wide_load(p + %u, 64));\n", i, i, i * 64);
    }
    emit(    "p += 256;\n"
             "n -= 256;\n"
         "}\n\n"
         "/* Move all sixteen lanes directly to the last position. */\n");
    for (unsigned int i = 0; i < 4; i++) {
        emit("v%u = ${name}_wide_fold(v%u, _mm512_loadu_si512(merge + %u), %s);\n",
             i, i, i * 4, i == 3 ? "_mm512_maskz_mov_epi64(0xc0, v3)" : "_mm512_setzero_si512()");
    }
    emit(    "__m512i sum = _mm512_xor_si512(_mm512_xor_si512(v0, v1), _mm512_xor_si512(v2, v3));\n"
             "__m256i h = _mm256_xor_si256(_mm512_castsi512_si256(sum), _mm512_extracti64x4_epi64(sum, 1));\n"
             "__m128i x = _mm_xor_si128(_mm256_castsi256_si128(h), _mm256_extracti128_si256(h, 1));\n"
             "return ${name}_reduce(%s, 0);\n"
         "}\n"
         "#endif\n\n", reverse ? str("${name}_v128_reverse(x)") : "x");
}

static void emit_rust_wide(const struct gen *g)
{
    bool reverse = clmul_reverse_last(&g->m);
    bool little = g->m.refin || reverse;

    if (g->detect) {
        emit("\n");
        emit("#[cfg(target_arch = \"x86_64\")]\n"
             "#[target_feature(enable = \"%s\")]\n", x86_targets(X86_WIDE, true));
    } else {
        emit_rust_x86_cfg(X86_WIDE);
    }
    emit("#[inline(never)]\n"
         "%sfn wide(c: u64, data: &[u8]) -> u64 {\n"
             "use core::arch::x86_64::*;\n"
             "use core::mem::transmute;\n\n", g->detect ? "unsafe " : "");
    emit_wide_factors(g);
    emit("let d = data.len() %% 256;\n"
         "let (first, rest) = data[d..].split_at(256);\n"
         "let seed = %s;\n", reverse ? "(c >> 56) as u128" :
         little ? "c as u128" : "(c as u128) << 64");
    if (!compact_prefix(g)) {
        emit("// Absorb 0..15 bytes so the remaining distance is in MERGE.\n"
             "let r = d %% 16;\n"
             "let seed = if r == 0 {\n"
                 "seed\n"
             "} else {\n"
                 "let bits = r * 8;\n"
                 "let x = seed ^ u128::from_%s_bytes(data[..16].try_into().unwrap());\n"
                 "(seed %s bits) ^ advance(x %s (128 - bits), %s)\n"
             "};\n"
             "let data = &data[r..];\n"
             "let d = d - r;\n", little ? "le" : "be", little ? ">>" : "<<",
             little ? "<<" : ">>", clmul_constants(g, 128));
    }
    emit("// SAFETY: %s guarantees the vector features. The arrays and\n"
         "// vectors have identical sizes and accept every bit pattern.\n"
         "unsafe {\n"
             "let fold = |x, k, next| {\n"
                 "let lo = _mm512_clmulepi64_epi128::<0>(x, k);\n"
                 "let hi = _mm512_clmulepi64_epi128::<17>(x, k);\n"
                 "_mm512_ternarylogic_epi64::<0x96>(lo, hi, next)\n"
             "};\n"
             "// A full stripe follows the prefix, so 64 bytes are always readable.\n"
             "let load = |bytes: &[u8], count: usize| {\n"
                 "let x = transmute::<[u8; 64], __m512i>(bytes[..64].try_into().unwrap());\n"
                 "let x = if count >= 64 {\n"
                     "x\n"
                 "} else {\n"
                     "_mm512_maskz_mov_epi8((1u64 << count) - 1, x)\n"
                 "};\n",
         g->detect ? "dispatch" : "cfg above");
    if (little) {
        emit(    "x\n");
    } else {
        emit(    "let order = _mm_set_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);\n"
                 "_mm512_shuffle_epi8(x, _mm512_broadcast_i32x4(order))\n");
    }
    emit(    "};\n");
    for (unsigned int i = 0; i < 4; i++) {
        emit("let mut v%u = load(&first[%u..], 64);\n", i, i * 64);
    }
    emit("let start = transmute::<[u128; 4], __m512i>([seed, 0, 0, 0]);\n"
         "if d == 0 {\n"
             "v0 = _mm512_xor_si512(v0, start);\n"
         "} else {\n");
    if (compact_prefix(g)) {
        emit(    "// One power per four bytes. Shift by up to three more bytes.\n");
        emit_short_powers(g);
        emit(    "let q = (d - 1) / 4;\n"
                 "let shift = %s8 * ((d - 1) %% 4);\n"
                 "let pair = (((POWERS[%s] as u128) << 64) | POWERS[%s] as u128) << shift;\n",
             little ? "32 - " : "", little ? "q" : "q + 2", little ? "q + 2" : "q");
    } else {
        emit(    "let pair = MERGE[15 - d / 16];\n");
    }
    emit(        "let k = transmute::<[u128; 4], __m512i>([pair; 4]);\n"
                 "v0 = fold(_mm512_xor_si512(load(data, d), start), k, v0);\n");
    for (unsigned int i = 1; i < 4; i++) {
        emit(    "if d > %u {\n"
                     "v%u = fold(load(&data[%u..], d - %u), k, v%u);\n"
                 "}\n", i * 64, i, i * 64, i * 64, i);
    }
    emit("}\n"
         "let step = transmute::<[u128; 4], __m512i>([%s; 4]);\n"
         "for stripe in rest.chunks_exact(256) {\n", clmul_constants(g, 2048));
    for (unsigned int i = 0; i < 4; i++) {
        emit(    "v%u = fold(v%u, step, load(&stripe[%u..], 64));\n", i, i, i * 64);
    }
    emit("}\n\n"
         "// Move all sixteen lanes directly to the last position.\n"
         "let k = transmute::<[u128; 16], [__m512i; 4]>(MERGE);\n");
    for (unsigned int i = 0; i < 4; i++) {
        emit("v%u = fold(v%u, k[%u], %s);\n", i, i, i,
             i == 3 ? "_mm512_maskz_mov_epi64(0xc0, v3)" : "_mm512_setzero_si512()");
    }
    emit(        "let sum = _mm512_xor_si512(_mm512_xor_si512(v0, v1), _mm512_xor_si512(v2, v3));\n"
                 "let lanes = transmute::<__m512i, [u128; 4]>(sum);\n"
                 "let x = lanes[0] ^ lanes[1] ^ lanes[2] ^ lanes[3];\n"
                 "reduce(x%s, false)\n"
             "}\n"
         "}\n", reverse ? ".swap_bytes()" : "");
    if (!g->detect) emit("\n");
}

void emit_wide(const struct gen *g)
{
    if (g->rust) emit_rust_wide(g);
    else emit_c_wide(g);
}
