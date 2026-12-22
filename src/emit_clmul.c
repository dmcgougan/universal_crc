#include "emit.h"
#include "format.h"
#include "polynomial.h"
#include "cpu.h"

#include <inttypes.h>

/*
 * The clmul algorithm: carry-less multiplication, as described by Gopal et
 * al., "Fast CRC Computation for Generic Polynomials Using PCLMULQDQ
 * Instruction" (Intel, 2009). The message is a polynomial; a 128-bit block of
 * it, multiplied by x^d mod P, moves forward over the d bits that follow it,
 * without changing the CRC. Four blocks are moved forward at a time, then
 * combined. Fold any trailing bytes into the last block and reduce it
 * modulo the CRC polynomial. Short inputs use the byte table. CPUs without
 * the instructions use the interleaved code for longer inputs.
 */

const char *clmul_constants_for(const struct model *m, bool rust, unsigned int distance)
{
    struct constants k = clmul_factors(m, distance);

    if (rust) {
        return str("0x%016" PRIx64 "%016" PRIx64, k.hi, k.lo);
    }
    return str("${name}_v128_make(%s, %s)", hex(k.hi, 16), hex(k.lo, 16));
}

const char *clmul_constants(const struct gen *g, unsigned int distance)
{
    return clmul_constants_for(&g->m, g->rust, distance);
}

/* Guard each bit separately so headers can add features in any include order. */
static void emit_cpu_flag(const char *feature, unsigned int bit)
{
    emit("#ifndef UC_CPU_%s\n"
         "#define UC_CPU_%s %u\n"
         "#elif (UC_CPU_%s) != %u\n"
         "#error \"Conflicting definition of UC_CPU_%s\"\n"
         "#endif\n", feature, feature, bit, feature, bit, feature);
}

void emit_cpu_header(void)
{
    emit("/*\n"
         " * Supply ${name}_cpu_detect or define UC_CPU_DETECT() when compiling this module.\n"
         " * Return the same OR of flags on every call, or zero if unsure. Include only\n"
         " * features usable by every caller for the life of the program, including\n"
         " * prerequisites and OS register support. Target features remain enabled.\n"
         " * Concurrent calls are possible. Do not call back into this module.\n"
         " * Bit assignments are stable across versions. Unknown bits are ignored.\n"
         " */\n");
    for (unsigned int i = X86_BASIC; i <= X86_WIDE; i++) {
        emit_cpu_flag(x86_features[i].name, x86_features[i].bit);
    }
    emit_cpu_flag(arm_features[ARM_PMULL].name, arm_features[ARM_PMULL].bit);
    emit_cpu_flag(arm_features[ARM_CRC32].name, arm_features[ARM_CRC32].bit);
    emit("\nuint8_t ${name}_cpu_detect(void);\n\n");
}

static void emit_cpu_targets(void)
{
    emit("/* The client supplies runtime features. Define ${NAME}_NO_CLMUL to use only tables. */\n"
         "#if !defined(${NAME}_NO_CLMUL) && defined(__GNUC__) && defined(__has_attribute) && defined(__has_include)\n"
         "#if __has_attribute(target)\n"
         "#if defined(__x86_64__) && defined(__SSE2__) && __has_include(<immintrin.h>)\n"
         "#define ${NAME}_CLMUL 1\n"
         "#define ${NAME}_CLMUL_TARGET __attribute__((target(\"%s\")))\n"
         "#define ${NAME}_SHUFFLE_TARGET __attribute__((target(\"%s\")))\n"
         "#elif defined(__AARCH64EL__) && defined(__ARM_NEON) && __has_include(<arm_neon.h>)\n"
         "/* Before GCC 13, the PMULL intrinsics also require the SHA target features. */\n"
         "#if __GNUC__ >= 13 || defined(__ARM_FEATURE_CRYPTO) || \\\n"
             "\t(defined(__clang__) && (defined(" C_ARM_AES ") || __clang_major__ >= 19))\n"
         "#define ${NAME}_CLMUL 1\n"
         "#ifdef " C_ARM_AES "\n"
         "#define ${NAME}_CLMUL_TARGET\n"
         "#else\n"
         "#define ${NAME}_CLMUL_TARGET __attribute__((target(\"+" TARGET_AES "\")))\n"
         "#endif\n"
         "#define ${NAME}_SHUFFLE_TARGET ${NAME}_CLMUL_TARGET\n"
         "#endif\n"
         "#endif\n"
         "#endif\n"
         "#endif\n\n", x86_targets(X86_BASIC, false), x86_targets(X86_SHUFFLE, false));
}

static void emit_cpu_cache(const struct gen *g)
{
    enum x86_variant last = x86_max_variant(g);

    emit(arm_crc32(g) ? "#if defined(${NAME}_CLMUL) || defined(${NAME}_ARM_CRC)\n" :
         "#ifdef ${NAME}_CLMUL\n");
    emit("#ifdef __x86_64__\n"
         "#define ${NAME}_CPU_REQUIRED (UC_CPU_%s)\n", x86_features[X86_BASIC].name);
    if (last == X86_WIDE) {
        emit("#ifndef ${NAME}_WIDE_TARGET\n"
             "#define ${NAME}_CPU_USEFUL (${NAME}_CPU_REQUIRED | (UC_CPU_SSSE3)%s)\n"
             "#else\n", g->fold.kind == FOLD_NONE ? "" : " | (UC_CPU_AVX2)");
    }
    emit("#define ${NAME}_CPU_USEFUL (${NAME}_CPU_REQUIRED");
    for (unsigned int i = X86_SHUFFLE; i <= last; i++) {
        emit(" | (UC_CPU_%s)", x86_features[i].name);
    }
    emit(")\n");
    if (last == X86_WIDE) emit("#endif\n");
    emit("#else\n"
         "#define ${NAME}_CPU_REQUIRED (UC_CPU_%s)\n", arm_features[ARM_PMULL].name);
    if (arm_crc32(g)) {
        emit("#if defined(${NAME}_ARM_CRC) && defined(${NAME}_CLMUL)\n"
             "#define ${NAME}_CPU_USEFUL (${NAME}_CPU_REQUIRED | (UC_CPU_CRC32))\n"
             "#elif defined(${NAME}_ARM_CRC)\n"
             "#define ${NAME}_CPU_USEFUL (UC_CPU_CRC32)\n"
             "#else\n");
    }
    emit("#define ${NAME}_CPU_USEFUL ${NAME}_CPU_REQUIRED\n");
    if (arm_crc32(g)) emit("#endif\n");
    emit("#endif\n\n");
    emit("/* The application cannot disable features enabled by the compiler. */\n"
         "enum {\n"
             "${name}_cpu_known = (0\n"
             "#ifdef __x86_64__\n");
    for (unsigned int i = X86_BASIC; i <= last; i++) {
        emit("#ifdef %s\n"
                 "\t| (UC_CPU_%s)\n"
             "#endif\n", x86_features[i].c_macro, x86_features[i].name);
    }
    emit(    "#elif defined(${NAME}_CLMUL) && defined(%s)\n"
                 "\t| (UC_CPU_%s)\n"
             "#endif\n", arm_features[ARM_PMULL].c_macro, arm_features[ARM_PMULL].name);
    if (arm_crc32(g)) {
        emit("#if defined(${NAME}_ARM_CRC) && defined(__ARM_FEATURE_CRC32)\n"
                 "\t| (UC_CPU_CRC32)\n"
             "#endif\n");
    }
    emit(") & ${NAME}_CPU_USEFUL\n"
         "};\n\n"
         "#if defined(__has_builtin) && defined(__GCC_ATOMIC_CHAR_LOCK_FREE) && __GCC_ATOMIC_CHAR_LOCK_FREE == 2\n"
         "#if __has_builtin(__atomic_load_n) && __has_builtin(__atomic_store_n)\n"
         "#define ${NAME}_CPU_ATOMICS 1\n"
         "#endif\n"
         "#endif\n\n");
    emit("#ifdef ${NAME}_CPU_ATOMICS\n"
         "/* Expand the client macro outside the scope of any local names. */\n"
         "static inline uint8_t ${name}_cpu_query(void)\n"
         "{\n"
             "#ifdef UC_CPU_DETECT\n"
             "return (uint8_t)(UC_CPU_DETECT());\n"
             "#else\n"
             "return ${name}_cpu_detect();\n"
             "#endif\n"
         "}\n\n"
         "/* The byte is the entire shared state. Concurrent probes are OK. */\n"
         "static inline __attribute__((cold)) unsigned int ${name}_cpu_probe(unsigned char *slot)\n"
         "{\n"
             "/* Mark even an empty answer as ready. */\n"
             "unsigned int bits = %u | ${name}_cpu_known | (${name}_cpu_query() & ${NAME}_CPU_USEFUL);\n"
             "__atomic_store_n(slot, (unsigned char)bits, __ATOMIC_RELAXED);\n"
             "return bits;\n"
         "}\n"
         "#endif\n\n"
         "static inline unsigned int ${name}_cpu_features(void)\n"
         "{\n"
             "#ifdef ${NAME}_CPU_ATOMICS\n"
             "static unsigned char cache;\n"
             "if (${name}_cpu_known != ${NAME}_CPU_USEFUL) {\n"
                 "unsigned int bits = __atomic_load_n(&cache, __ATOMIC_RELAXED);\n"
                 "return bits ? bits : ${name}_cpu_probe(&cache);\n"
             "}\n"
             "#endif\n"
             "return ${name}_cpu_known;\n"
         "}\n"
         "#endif\n\n", CPU_READY);
}

static void emit_clmul_finish(const struct gen *g, bool arm)
{
    struct reduction r = clmul_reduction(&g->m);
    bool ref = g->m.refin;
    bool seeded = has_fixed_blocks(g);

    emit("${NAME}_%s_TARGET static inline ${name}_v128 ${name}_v128_tail(\n"
             "\t${name}_v128 a, ${name}_v128 last, ${name}_v128 k, const uint8_t *head, const uint8_t *rest)\n"
         "{\n", g->detect ? "SHUFFLE" : "CLMUL");
    if (arm) {
        emit("uint8x16_t bytes = vreinterpretq_u8_u64(a);\n"
             "uint8x16_t first = vqtbl1q_u8(bytes, vld1q_u8(head));\n"
             "uint8x16_t end = vqtbx1q_u8(vreinterpretq_u8_u64(last), bytes, vld1q_u8(rest));\n\n"
             "return veorq_u64(${name}_v128_advance(vreinterpretq_u64_u8(first), k),\n"
             "                 vreinterpretq_u64_u8(end));\n");
    } else {
        emit("__m128i first = _mm_shuffle_epi8(a, _mm_loadu_si128((const void *)head));\n"
             "__m128i mask = _mm_loadu_si128((const void *)rest);\n"
             "__m128i end = _mm_shuffle_epi8(a, mask);\n\n"
             "end = _mm_or_si128(end, _mm_and_si128(last, _mm_cmpgt_epi8(_mm_setzero_si128(), mask)));\n"
             "return _mm_xor_si128(${name}_v128_advance(first, k), end);\n");
    }
    emit("}\n\n"
         "/* Barrett reduction. A single word needs only one reciprocal product. */\n"
         "${NAME}_CLMUL_TARGET static inline uint64_t ${name}_reduce%s(${name}_v128 a, int single_word%s)\n"
         "{\n", seeded ? "_seed" : "", !seeded ? "" : arm ? ", uint64_t seed" : str(", ${name}_v128 seed"));
    if (arm) {
        emit("uint64_t lo = vgetq_lane_u64(a, 0), hi = vgetq_lane_u64(a, 1);\n"
             "const uint64_t inv_lo = %s, inv_hi = %s;\n", hex(r.lo, 16), hex(r.hi, 16));
        if (ref) {
            emit("uint64_t q = (uint64_t)vmull_p64(hi, inv_lo);\n\n"
                 "if (!single_word) {\n"
                     "q ^= (uint64_t)vmull_p64(lo, inv_hi) ^ (uint64_t)(vmull_p64(lo, inv_lo) >> 64);\n"
                 "}\n");
            if (seeded) emit("q ^= seed;\n");
            emit("return (uint64_t)(vmull_p64(q, %s) >> 64)%s;\n", hex(r.poly, 16), r.top ? " ^ q" : "");
        } else {
            emit("poly128_t cross = vmull_p64(lo, inv_hi);\n"
                 "uint64_t q = lo;\n\n"
                 "if (!single_word) {\n"
                     "cross ^= vmull_p64(hi, inv_lo);\n"
                     "q ^= (uint64_t)vmull_p64(hi, inv_hi);\n"
                 "}\n"
                 "q ^= (uint64_t)(cross >> 64);\n");
            if (seeded) emit("q ^= seed;\n");
            emit("return (uint64_t)vmull_p64(q, %s);\n", hex(r.poly, 16));
        }
    } else {
        emit("const __m128i inv = ${name}_v128_make(%s, %s);\n"
             "const __m128i mod = ${name}_v128_make(0, %s);\n",
             hex(r.hi, 16), hex(r.lo, 16), hex(r.poly, 16));
        if (ref) {
            emit("__m128i q = _mm_clmulepi64_si128(a, inv, 0x01);\n\n"
                 "if (!single_word) {\n"
                     "__m128i low = _mm_clmulepi64_si128(a, inv, 0x00);\n"
                     "q = _mm_xor_si128(q, _mm_clmulepi64_si128(a, inv, 0x10));\n"
                     "q = _mm_xor_si128(q, _mm_srli_si128(low, 8));\n"
                 "}\n");
            if (seeded) emit("q = _mm_xor_si128(q, seed);\n");
            emit("__m128i out = _mm_srli_si128(_mm_clmulepi64_si128(q, mod, 0), 8);\n");
            if (r.top) emit("out = _mm_xor_si128(out, q);\n");
        } else {
            emit("__m128i cross = _mm_clmulepi64_si128(a, inv, 0x10);\n"
                 "__m128i q = a;\n\n"
                 "if (!single_word) {\n"
                     "cross = _mm_xor_si128(cross, _mm_clmulepi64_si128(a, inv, 0x01));\n"
                     "q = _mm_xor_si128(q, _mm_clmulepi64_si128(a, inv, 0x11));\n"
                 "}\n"
                 "q = _mm_xor_si128(q, _mm_srli_si128(cross, 8));\n");
            if (seeded) emit("q = _mm_xor_si128(q, seed);\n");
            emit("__m128i out = _mm_clmulepi64_si128(q, mod, 0);\n");
        }
        emit("\nreturn (uint64_t)_mm_cvtsi128_si64(out);\n");
    }
    emit("}\n\n");
    if (seeded) {
        emit("${NAME}_CLMUL_TARGET static inline uint64_t ${name}_reduce(${name}_v128 a, int single_word)\n"
             "{\n"
                 "return ${name}_reduce_seed(a, single_word, %s);\n"
             "}\n\n", arm ? "0" : "_mm_setzero_si128()");
    }
}

static void emit_clmul_load(const struct gen *g, const char *load)
{
    bool reverse = !g->m.refin && !clmul_reverse_last(&g->m);

    emit("${NAME}_%s_TARGET static inline ${name}_v128 ${name}_v128_load(const uint8_t *p)\n"
         "{\n"
             "return %s;\n"
         "}\n\n", g->detect && reverse ? "SHUFFLE" : "CLMUL",
         reverse ? str("${name}_v128_reverse(%s)", load) : load);
}

/* SSE2 byte reversal for the PCLMULQDQ path without SSSE3. */
static void emit_basic_reverse(const struct gen *g)
{
    if (g->m.refin) return;
    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_reverse_basic(${name}_v128 v)\n"
         "{\n"
             "v = _mm_or_si128(_mm_slli_epi16(v, 8), _mm_srli_epi16(v, 8));\n"
             "v = _mm_or_si128(_mm_slli_epi32(v, 16), _mm_srli_epi32(v, 16));\n"
             "return _mm_shuffle_epi32(v, 0x1b);\n"
         "}\n\n");
    if (!clmul_reverse_last(&g->m)) {
        emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_load_basic(const uint8_t *p)\n"
             "{\n"
                 "return ${name}_reverse_basic(_mm_loadu_si128((const void *)p));\n"
             "}\n\n");
    }
}

/*
 * The helpers that differ between CPUs, on 128-bit blocks. Without refin, a
 * block has its first byte most significant at reduction time.
 */
void emit_clmul_helpers(const struct gen *g)
{
    if (g->max_vector_bits == 512) {
        emit("/* Define ${NAME}_NO_AVX512 to omit the 512-bit variant. */\n"
             "#if defined(__x86_64__) && !defined(${NAME}_NO_AVX512) && \\\n"
                 "\t(__GNUC__ >= 11 || (defined(__clang__) && __clang_major__ >= 12))\n"
             "#define ${NAME}_WIDE_TARGET __attribute__((target(\"%s\")))\n"
             "#endif\n\n", x86_targets(X86_WIDE, false));
    }
    if (!g->detect && arm_crc32(g)) emit_arm_targets(g);
    if (g->detect) {
        emit_cpu_targets();
        if (arm_crc32(g)) emit_arm_targets(g);
        emit_cpu_cache(g);
        emit("#if defined(${NAME}_CLMUL) && defined(__x86_64__)\n"
             "#include <immintrin.h>\n\n"
             "typedef __m128i ${name}_v128;\n\n");
        emit_basic_reverse(g);
    } else {
        emit("/*\n"
             " * Carry-less multiplication where the CPU has it: PCLMULQDQ on x86-64 with\n"
             " * GCC or Clang, checked when the program runs; PMULL on 64-bit ARM when the\n"
             " * compiler targets it (with -march=armv8-a+crypto, or by default on Apple\n"
             " * CPUs), or else with Clang 19 or later, checked when the program runs;\n"
             " * that needs libgcc from GCC 14 or later, or compiler-rt, to link. Define\n"
             " * ${NAME}_NO_CLMUL to use only the tables.\n"
             " */\n");

        emit("#if defined(__x86_64__) && defined(__GNUC__) && !defined(${NAME}_NO_CLMUL)\n"
             "#define ${NAME}_CLMUL 1\n"
             "#define ${NAME}_CLMUL_TARGET __attribute__((target(\"%s\")))\n"
             "#include <immintrin.h>\n\n"
             "typedef __m128i ${name}_v128;\n\n"
             "/* Whether this CPU has the instructions */\n"
             "static inline int ${name}_have_clmul(void)\n"
             "{\n"
                 "return ", x86_targets(X86_SHUFFLE, false));
        for (unsigned int i = X86_BASIC; i <= X86_SHUFFLE; i++) {
            emit("%s__builtin_cpu_supports(\"%s\")", i ? " && " : "", x86_features[i].c_target);
        }
        emit(";\n"
             "}\n\n");
    }
    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_make(uint64_t hi, uint64_t lo)\n"
         "{\n"
             "return _mm_set_epi64x((long long)hi, (long long)lo);\n"
         "}\n\n");
    if (!g->m.refin) {
        emit("${NAME}_%s_TARGET static inline ${name}_v128 ${name}_v128_reverse(${name}_v128 v)\n"
             "{\n"
                 "return _mm_shuffle_epi8(v, _mm_set_epi8(0, 1, 2, 3, 4, 5, 6, 7,\n"
                 "                                        8, 9, 10, 11, 12, 13, 14, 15));\n"
             "}\n\n", g->detect ? "SHUFFLE" : "CLMUL");
    }
    emit_clmul_load(g, "_mm_loadu_si128((const void *)p)");
    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_xor(${name}_v128 a, ${name}_v128 b)\n"
         "{\n"
             "return _mm_xor_si128(a, b);\n"
         "}\n\n"
         "/* Both halves of a, multiplied by the matching halves of k, added */\n"
         "${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_advance(${name}_v128 a, ${name}_v128 k)\n"
         "{\n"
             "return _mm_xor_si128(_mm_clmulepi64_si128(a, k, 0x00),\n"
             "                     _mm_clmulepi64_si128(a, k, 0x11));\n"
         "}\n\n");

    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_fold(\n"
             "\t${name}_v128 a, ${name}_v128 k, ${name}_v128 data)\n"
         "{\n"
             "__m128i lo = _mm_clmulepi64_si128(a, k, 0x00);\n"
             "__m128i hi = _mm_clmulepi64_si128(a, k, 0x11);\n"
             "__m128i sum = _mm_xor_si128(hi, data);\n\n"
             "/* Let the first XOR run as soon as one product is ready. */\n"
             "#ifdef __has_builtin\n"
             "#if __has_builtin(__builtin_assoc_barrier)\n"
             "sum = __builtin_assoc_barrier(sum);\n"
             "#endif\n"
             "#endif\n"
             "return _mm_xor_si128(sum, lo);\n"
         "}\n\n");
    emit_clmul_finish(g, false);
    if (g->detect) {
        emit("#elif defined(${NAME}_CLMUL)\n"
             "#include <arm_neon.h>\n\n"
             "typedef uint64x2_t ${name}_v128;\n\n");
    } else {
        emit("#elif defined(__aarch64__) && defined(__AARCH64EL__) && defined(__ARM_NEON) && \\\n"
                 "\t!defined(${NAME}_NO_CLMUL) && (defined(" C_ARM_AES ") || (defined(__clang__) && __clang_major__ >= 19))\n"
             "#define ${NAME}_CLMUL 1\n"
             "#include <arm_neon.h>\n\n"
             "typedef uint64x2_t ${name}_v128;\n\n"
             "#ifdef " C_ARM_AES "\n"
             "#define ${NAME}_CLMUL_TARGET\n\n"
             "/* The compiler targets a CPU with the instructions */\n"
             "static inline int ${name}_have_clmul(void)\n"
             "{\n"
                 "return 1;\n"
             "}\n"
             "#else\n"
             "#define ${NAME}_CLMUL_TARGET __attribute__((target(\"+" TARGET_AES "\")))\n\n"
             "/* Whether this CPU has the instructions */\n"
             "static inline int ${name}_have_clmul(void)\n"
             "{\n"
                 "return __builtin_cpu_supports(\"" TARGET_AES "\");\n"
             "}\n"
             "#endif\n\n");
    }
    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_make(uint64_t hi, uint64_t lo)\n"
         "{\n"
             "return vcombine_u64(vcreate_u64(lo), vcreate_u64(hi));\n"
         "}\n\n");
    if (!g->m.refin) {
        emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_reverse(${name}_v128 v)\n"
             "{\n"
                 "const uint8x16_t order = {15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};\n\n"
                 "return vreinterpretq_u64_u8(vqtbl1q_u8(vreinterpretq_u8_u64(v), order));\n"
             "}\n\n");
    }
    emit_clmul_load(g, "vreinterpretq_u64_u8(vld1q_u8(p))");
    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_xor(${name}_v128 a, ${name}_v128 b)\n"
         "{\n"
             "return veorq_u64(a, b);\n"
         "}\n\n"
         "/* Both halves of a, multiplied by the matching halves of k, added */\n"
         "${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_advance(${name}_v128 a, ${name}_v128 k)\n"
         "{\n"
             "poly64x2_t pa = vreinterpretq_p64_u64(a);\n"
             "poly64x2_t pk = vreinterpretq_p64_u64(k);\n"
             "poly128_t lo = vmull_p64(vgetq_lane_p64(pa, 0), vgetq_lane_p64(pk, 0));\n"
             "poly128_t hi = vmull_high_p64(pa, pk);\n\n"
             "return veorq_u64(vreinterpretq_u64_p128(lo), vreinterpretq_u64_p128(hi));\n"
         "}\n\n");
    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_fold(\n"
             "\t${name}_v128 a, ${name}_v128 k, ${name}_v128 data)\n"
         "{\n"
             "return veorq_u64(${name}_v128_advance(a, k), data);\n"
         "}\n\n");
    emit_clmul_finish(g, true);
    emit("#endif\n\n");
}

/* The loop advances a whole group. The merge needs each shorter distance. */
void emit_clmul_constants(const struct gen *g)
{
    for (unsigned int i = 1; i <= g->tune.lanes; i++) {
        unsigned int bits = 8 * CLMUL_BLOCK_BYTES * i;
        emit(g->rust ? "const K%u: u128 = %s;\n" : "const ${name}_v128 k%u = %s;\n",
             bits, clmul_constants(g, bits));
    }
}

/*
 * Each remaining block is one group ahead of the oldest lane. Fold it
 * there and rotate so the merge still sees the lanes in message order.
 * A partial group visits each lane at most once. Explicit assignments
 * let rustc keep the lanes in registers where rotate_left can spill them.
 */
void emit_clmul_remainder(const struct gen *g, const char *load)
{
    unsigned int b = g->tune.lanes;

    if (b == 1) return;
    emit(g->rust ? "// Fold each remaining block into the oldest lane.\n" :
                   "/* Fold each remaining block into the oldest lane. */\n");
    for (unsigned int i = 0; i + 1 < b; i++) {
        unsigned int offset = CLMUL_BLOCK_BYTES * i;
        if (g->rust) {
            emit("if tail.len() >= %u {\n"
                     "let next = advance(lanes[0], K%u) ^ block(&tail[%u..%u]);\n",
                 offset + CLMUL_BLOCK_BYTES, 8 * CLMUL_BLOCK_BYTES * b, offset, offset + CLMUL_BLOCK_BYTES);
        } else {
            emit("if (n >= %u) {\n"
                     "${name}_v128 next = ${name}_v128_fold(a0, k%u, %s(p%s));\n",
                 offset + CLMUL_BLOCK_BYTES, 8 * CLMUL_BLOCK_BYTES * b, load, offset ? str(" + %u", offset) : "");
        }
        for (unsigned int j = 0; j + 1 < b; j++) {
            emit(g->rust ? "lanes[%u] = lanes[%u];\n" : "a%u = a%u;\n", j, j + 1);
        }
        emit(g->rust ? "lanes[%u] = next;\n" : "a%u = next;\n", b - 1);
        emit(    "}\n");
    }
    emit("\n");
}

/* Pairwise XOR also handles a group with an odd number of lanes. */
static void emit_clmul_sum(const struct gen *g, unsigned int b)
{
    for (unsigned int step = 1; step < b; step *= 2) {
        for (unsigned int i = 0; i + step < b; i += 2 * step) {
            if (g->rust) {
                emit("lanes[%u] ^= lanes[%u];\n", i, i + step);
            } else {
                emit("a%u = ${name}_v128_xor(a%u, a%u);\n", i, i, i + step);
            }
        }
    }
}

/*
 * Distribute the serial fold over XOR. Each lane advances by the number of
 * blocks after it, so none of the products depends on another product.
 */
void emit_clmul_merge(const struct gen *g)
{
    unsigned int b = g->tune.lanes;

    if (b == 1) return;
    emit(g->rust ? "// Advance the lanes independently, then combine them.\n" :
                   "/* Advance the lanes independently, then combine them. */\n");
    for (unsigned int i = 0; i + 1 < b; i++) {
        emit(g->rust ? "lanes[%u] = advance(lanes[%u], K%u);\n" :
                       "a%u = ${name}_v128_advance(a%u, k%u);\n",
             i, i, 8 * CLMUL_BLOCK_BYTES * (b - i - 1));
    }
    emit_clmul_sum(g, b);
}

/*
 * At a known length the input can fold independently of the running CRC.
 * The low lane of q contains its contribution to the reduction quotient.
 */
static void emit_clmul_seed(const struct gen *g, const struct fixed_plan *f)
{
    bool hi = g->m.refin || g->tbits > 32;
    bool lo = !g->m.refin || g->tbits > 32;

    emit("/* Carry the incoming CRC directly to the final reduction. */\n"
         "#ifdef __x86_64__\n"
         "__m128i seed = ${name}_v128_make(0, c);\n"
         "__m128i factor = ${name}_v128_make(%s, %s);\n",
         hi ? hex(f->seed.hi, 16) : "0", lo ? hex(f->seed.lo, 16) : "0");
    if (hi) emit("__m128i q = _mm_clmulepi64_si128(seed, factor, 0x10);\n");
    if (lo) {
        emit("__m128i %s = _mm_srli_si128(_mm_clmulepi64_si128(seed, factor, 0x00), 8);\n",
             hi ? "cross" : "q");
        if (hi) emit("q = _mm_xor_si128(q, cross);\n");
    }
    emit("#else\n");
    if (hi) emit("uint64_t q = (uint64_t)vmull_p64(c, %s);\n", hex(f->seed.hi, 16));
    if (lo) emit("%s (uint64_t)(vmull_p64(c, %s) >> 64);\n",
                 hi ? "q ^=" : "uint64_t q =", hex(f->seed.lo, 16));
    emit("#endif\n");
}

static void emit_clmul_short(const struct gen *g, const struct fixed_plan *f)
{
    const struct short_reduction *s = &f->short_crc;
    emit("/* Keep only the prefix of the first load and include the entire CRC. */\n"
         "uint64_t first = (${name}_load64(p) & %s) ^ c;\n"
         "uint64_t last = ${name}_load64(p + %u);\n"
         "#ifdef __x86_64__\n"
         "__m128i a = ${name}_v128_make(0, first);\n"
         "__m128i b = ${name}_v128_make(0, last);\n"
         "__m128i inv = ${name}_v128_make(%s, %s);\n"
         "__m128i mod = ${name}_v128_make(0, %s);\n\n"
         "/* One reciprocal product per input word, then one for the remainder. */\n"
         "__m128i q = _mm_clmulepi64_si128(a, inv, 0x00);\n"
         "q = _mm_xor_si128(q, _mm_clmulepi64_si128(b, inv, 0x10));\n",
         hex(s->mask, 16), f->size - 8, hex(s->last, 16), hex(s->first, 16), hex(s->poly, 16));
    if (!g->m.refin) emit("q = _mm_xor_si128(b, _mm_srli_si128(q, 8));\n");
    emit("__m128i out = _mm_clmulepi64_si128(q, mod, 0);\n");
    if (g->m.refin) emit("out = _mm_srli_si128(out, 8);\n");
    emit("return (uint64_t)_mm_cvtsi128_si64(out);\n"
         "#else\n"
         "poly128_t q = vmull_p64(first, %s) ^ vmull_p64(last, %s);\n",
         hex(s->first, 16), hex(s->last, 16));
    if (g->m.refin) emit("return (uint64_t)(vmull_p64((uint64_t)q, %s) >> 64);\n", hex(s->poly, 16));
    else emit("return (uint64_t)vmull_p64(last ^ (uint64_t)(q >> 64), %s);\n", hex(s->poly, 16));
    emit("#endif\n");
}

/* Fold complete blocks in lanes, then advance each lane to the exact end. */
void emit_clmul_fixed_kernel(const struct gen *g, const struct fixed_plan *f)
{
    unsigned int b = f->lanes;

    emit("\n#ifdef ${NAME}_CLMUL\n"
         "${NAME}_%s_TARGET static uint64_t ${name}_clmul_%u(uint64_t c, const uint8_t *p)\n"
         "{\n", g->detect && b && !g->m.refin ? "SHUFFLE" : "CLMUL", f->size);
    if (!b) {
        emit_clmul_short(g, f);
        emit("}\n#endif\n\n");
        return;
    }
    emit_clmul_seed(g, f);
    if (f->blocks > b) {
        emit("const ${name}_v128 k = %s;\n", clmul_constants(g, 8 * CLMUL_BLOCK_BYTES * b));
    }
    for (unsigned int i = 0; i < b; i++) {
        emit("${name}_v128 a%u = ${name}_v128_load(p%s);\n", i,
             i ? str(" + %u", CLMUL_BLOCK_BYTES * i) : "");
    }
    for (unsigned int i = b; i < f->blocks; i++) {
        emit("a%u = ${name}_v128_fold(a%u, k, ${name}_v128_load(p + %u));\n",
             i % b, i % b, CLMUL_BLOCK_BYTES * i);
    }
    for (unsigned int i = 0; i < b; i++) {
        if (f->advance[i]) {
            emit("a%u = ${name}_v128_advance(a%u, %s);\n", i, i, clmul_constants(g, f->advance[i]));
        }
    }
    if (f->tail) {
        emit("/* Ignore the overlap with the preceding block. */\n"
             "${name}_v128 mask = ${name}_v128_make(%s, %s);\n"
             "#ifdef __x86_64__\n"
             "${name}_v128 a%u = _mm_and_si128(${name}_v128_load(p + %u), mask);\n"
             "#else\n"
             "${name}_v128 a%u = vandq_u64(${name}_v128_load(p + %u), mask);\n"
             "#endif\n",
             hex(f->mask.hi, 16), hex(f->mask.lo, 16),
             b, f->size - CLMUL_BLOCK_BYTES, b, f->size - CLMUL_BLOCK_BYTES);
    }
    emit_clmul_sum(g, b + (f->tail != 0));
    if (clmul_reverse_last(&g->m)) emit("a0 = ${name}_v128_reverse(a0);\n");
    emit("return ${name}_reduce_seed(a0, 0, q);\n"
         "}\n"
         "#endif\n\n");
}

static void emit_c_fold_loop(unsigned int lanes, const char *load)
{
    unsigned int bytes = CLMUL_BLOCK_BYTES * lanes;

    emit("/* %u blocks at a time, each multiplied forward over the %u that follow */\n"
         "while (n >= %u) {\n", lanes, lanes, bytes);
    for (unsigned int j = 0; j < lanes; j++) {
        emit("a%u = ${name}_v128_fold(a%u, k%u, %s(p%s));\n",
             j, j, 8 * bytes, load, j ? str(" + %u", CLMUL_BLOCK_BYTES * j) : "");
    }
    emit(    "p += %u;\n"
             "n -= %u;\n"
         "}\n\n", bytes, bytes);
}

/*
 * After widening from b to b + extra lanes, each of the oldest extra
 * lanes is b blocks behind its partner. Fold those pairs and retain
 * the newest b lanes in order for the ordinary loop and final merge.
 */
void emit_clmul_narrow(const struct gen *g)
{
    unsigned int b = g->tune.lanes;
    unsigned int extra = g->tune.arm_lanes - b;

    emit(g->rust ? "// Fold the oldest lanes into the last %u blocks.\n" :
                   "/* Fold the oldest lanes into the last %u blocks. */\n", b);
    for (unsigned int i = 0; i < extra; i++) {
        emit(g->rust ? "wide[%u] ^= advance(wide[%u], K%u);\n" :
                       "a%u = ${name}_v128_fold(a%u, k%u, a%u);\n",
             b + i, i, 8 * CLMUL_BLOCK_BYTES * b, b + i);
    }
    for (unsigned int i = 0; i < b; i++) {
        emit(g->rust ? "lanes[%u] = wide[%u];\n" : "a%u = a%u;\n", i, i + extra);
    }
}

static void emit_c_long_fold(const struct gen *g, const char *load)
{
    unsigned int b = g->tune.lanes;
    unsigned int lanes = g->tune.arm_lanes;
    unsigned int extra = CLMUL_BLOCK_BYTES * (lanes - b);
    unsigned int bits = 8 * CLMUL_BLOCK_BYTES * lanes;

    emit("#ifdef __aarch64__\n"
         "if (n >= %u) {\n"
             "const ${name}_v128 k%u = %s;\n",
         g->tune.arm_min - CLMUL_BLOCK_BYTES * b, bits, clmul_constants(g, bits));
    for (unsigned int j = b; j < lanes; j++) {
        emit("${name}_v128 a%u = %s(p + %u);\n", j, load, CLMUL_BLOCK_BYTES * (j - b));
    }
    emit(    "p += %u;\n"
             "n -= %u;\n\n", extra, extra);
    emit_c_fold_loop(lanes, load);
    emit_clmul_narrow(g);
    emit("}\n"
         "#endif\n");
}

/* name_clmul(): the same for every CPU, on the helpers above */
void emit_clmul_function(const struct gen *g, bool basic)
{
    unsigned int b = g->tune.lanes;
    unsigned int j;
    bool reverse_last = clmul_reverse_last(&g->m);
    bool ref = g->m.refin;
    bool little = ref || reverse_last;
    const char *shift = ref ? "<<" : ">>";
    const char *load = str(basic && !little ? "${name}_load_basic" : "${name}_v128_load");

    if (basic) {
        emit("#if defined(${NAME}_CLMUL) && defined(__x86_64__)\n");
    } else {
        emit("#ifdef ${NAME}_CLMUL\n");
    }
    emit("/*\n"
         " * Process at least 4 bytes. XOR the running CRC into the input.\n"
         " * Keep the last 16 bytes of input available for a partial final fold.\n"
         " */\n"
         "${NAME}_%s_TARGET static uint64_t ${name}_clmul%s(uint64_t c, const uint8_t *p, size_t n)\n"
         "{\n"
             "const uint8_t *end = p + n;\n"
             "size_t tail = n & 15;\n\n"
             "if (n <= 8) {\n",
         g->detect && !basic ? "SHUFFLE" : "CLMUL", basic ? "_basic" : "");
    emit_padded_word(g, "n");
    emit(        "return ${name}_reduce(${name}_v128_make(%s), 1)%s;\n"
             "}\n"
             "if (n < 16) {\n"
                 "/* Keep the prefix from the first load and the full last word. */\n"
                 "unsigned int bits = (unsigned int)(n - 8) * 8;\n"
                 "uint64_t first = ${name}_load64(p) ^ c;\n"
                 "uint64_t last = ${name}_load64(p + (n - 8)) ^ (c %s bits);\n\n"
                 "first %s= 64 - bits;\n"
                 "return ${name}_reduce(${name}_v128_make(%s), 0);\n"
             "}\n\n", ref ? "word, 0" : "0, word", g->tbits > 32 ? " ^ rest" : "",
             ref ? ">>" : "<<", shift, ref ? "last, first" : "first, last");
    if (reverse_last) {
        emit("/* These constants shift whole bytes. Reverse only before reduction. */\n");
    }
    emit_clmul_constants(g);
    emit(    "${name}_v128 a0 = ${name}_v128_xor(%s(p), ${name}_v128_make(%s));\n",
             load, reverse_last ? "0, c >> 56" : g->m.refin ? "0, c" : "c, 0");
    emit(    "\nn -= tail;\n");
    if (b > 1) {
        emit("if (n < %u) {\n"
                 "for (size_t i = 16; i < n; i += 16) {\n"
                     "a0 = ${name}_v128_fold(a0, k128, %s(p + i));\n"
                 "}\n"
             "} else {\n", CLMUL_BLOCK_BYTES * b, load);
    }
    for (j = 1; j < b; j++) {
        emit(    "${name}_v128 a%u = %s(p + %u);\n", j, load, CLMUL_BLOCK_BYTES * j);
    }
    emit(        "\np += %u;\n"
                 "n -= %u;\n\n", CLMUL_BLOCK_BYTES * b, CLMUL_BLOCK_BYTES * b);
    if (!basic && g->tune.arm_lanes) emit_c_long_fold(g, load);
    emit_c_fold_loop(b, load);
    emit_clmul_remainder(g, load);
    emit_clmul_merge(g);
    if (b > 1) emit("}\n");
    emit(    "\nif (tail) {\n"
                 "/* Advance the first tail bytes and replace the overlap in the last load. */\n");
    if (basic) {
        emit(    "uint8_t window[32] = { 0 };\n"
                 "_mm_storeu_si128((void *)(window%s), %s(end - 16));\n"
                 "_mm_storeu_si128((void *)(window + %s), a0);\n"
                 "${name}_v128 head = _mm_loadu_si128((const void *)(window%s));\n"
                 "${name}_v128 rest = _mm_loadu_si128((const void *)(window%s));\n"
                 "a0 = ${name}_v128_xor(${name}_v128_advance(head, k128), rest);\n",
             little ? " + 16" : "", load, little ? "16 - tail" : "tail",
             little ? "" : " + 16", little ? " + 16" : "");
    } else {
        emit(    "static const uint8_t masks[48] = {\n"
                     "128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128,\n"
                     "0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,\n"
                     "128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128\n"
                 "};\n\n"
                 "a0 = ${name}_v128_tail(a0, ${name}_v128_load(end - 16), k128,\n"
                 "                    masks + %s, masks + %s);\n",
             little ? "tail" : "32 - tail", little ? "16 + tail" : "16 - tail");
    }
    emit(    "}\n"
             "return ${name}_reduce(%s, 0);\n"
         "}\n"
         "#endif\n\n", !reverse_last ? "a0" :
         str(basic ? "${name}_reverse_basic(a0)" : "${name}_v128_reverse(a0)"));
}
