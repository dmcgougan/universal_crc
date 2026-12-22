#include "emit.h"
#include "format.h"
#include "cpu.h"

/*
 * ARM CRC32 instructions operate directly on the running reflected state.
 * With PMULL, interleave a chain of CRC instructions with independent vector
 * folds. The seven lanes and 128-byte chain balance the two on Cortex-A76.
 */
static const char *arm_instruction(const struct gen *g)
{
    return g->m.poly == 0x04c11db7 ? "__crc32" : "__crc32c";
}

/* The hybrid always folds in the reflected order used by CRC32 instructions. */
static const char *arm_constants(const struct gen *g, unsigned int distance)
{
    struct model m = g->m;
    m.refin = true;
    return clmul_constants_for(&m, g->rust, distance);
}

void emit_arm_targets(const struct gen *g)
{
    /* Older arm_acle.h versions provide CRC32 but lack __rbit and __rbitll. */
    const char *rbit = g->m.refin ? "" :
        " && \\\n"
        "\t(__GNUC__ >= 13 || (__GNUC__ == 12 && __GNUC_MINOR__ >= 2) || \\\n"
        "\t (__GNUC__ == 11 && __GNUC_MINOR__ >= 4) || (defined(__clang__) && __clang_major__ >= 4))";

    emit("#if defined(__AARCH64EL__) && defined(__ARM_NEON) && defined(__GNUC__) && \\\n"
             "\t!defined(${NAME}_NO_CLMUL) && !defined(${NAME}_NO_CRC32) && defined(__has_include)\n"
         "#if __has_include(<arm_acle.h>)%s\n"
         "#ifdef __ARM_FEATURE_CRC32\n"
         "#define ${NAME}_ARM_CRC 1\n"
         "#define ${NAME}_CRC_TARGET\n"
         "#elif %s\n"
         "#define ${NAME}_ARM_CRC 1\n"
         "#define ${NAME}_CRC_TARGET __attribute__((target(\"+crc\")))\n"
         "#endif\n"
         "#endif\n"
         "#endif\n\n", rbit, g->detect ? str("defined(${NAME}_CLMUL)") :
         "defined(__clang__) && __clang_major__ >= 19");
}

static void emit_c_chain(const char *op, unsigned int start, unsigned int end)
{
    for (unsigned int i = start; i < end; i += 8) {
        emit("c = %sd(c, ${name}_read64(p + %u));\n", op, i);
    }
}

static const char *arm_vector(const struct gen *g, unsigned int offset)
{
    const char *p = offset ? str(g->rust ? "p.add(%u)" : "p + %u", offset) : "p";
    if (!g->m.refin) return str("vreinterpretq_u64_u8(vrbitq_u8(vld1q_u8(%s)))", p);
    return str(g->rust ? "vreinterpretq_u64_u8(vld1q_u8(%s))" : "${name}_v128_load(%s)", p);
}

/* A zero size leaves the tail tests to the variable-length loop. */
static void emit_c_crc_tail(const struct gen *g, unsigned int size)
{
    const char *op = arm_instruction(g);
    for (unsigned int i = 4; i >= 2; i /= 2) {
        if (size && !(size & i)) continue;
        const char *x = g->m.refin ? "x" : i == 4 ? "__builtin_bswap32(__rbit(x))" :
                        "(uint16_t)__builtin_bswap32(__rbit(x))";
        emit(size ? "{\n" : "if (n & %u) {\n", i);
        emit(    "uint%u_t x;\n"
                 "__builtin_memcpy(&x, p, %u);\n"
                 "c = %s%c(c, %s);\n"
                 "p += %u;\n"
             "}\n", i * 8, i, op, i == 4 ? 'w' : 'h', x, i);
    }
    if (!size || (size & 1)) {
        emit("%sc = %sb(c, %s);\n", size ? "" : "if (n & 1) ", op,
             g->m.refin ? "*p" : "(uint8_t)(__rbit(*p) >> 24)");
    }
}

/* GCC at -O2 often keeps the variable-length loop even for a constant size. */
void emit_arm_fixed_crc(const struct gen *g, unsigned int size)
{
    emit("\n#ifdef ${NAME}_ARM_CRC\n"
         "${NAME}_CRC_TARGET static uint32_t ${name}_hw_crc_%u(uint32_t c, const uint8_t *p)\n"
         "{\n", size);
    emit_c_chain(arm_instruction(g), 0, size & ~7u);
    if (size % 8) {
        if (size >= 8) emit("p += %u;\n", size & ~7u);
        emit_c_crc_tail(g, size);
    }
    emit(    "return c;\n"
         "}\n"
         "#endif\n\n");
}

static void emit_c_crc(const struct gen *g)
{
    const char *op = arm_instruction(g);

    emit("#ifdef ${NAME}_ARM_CRC\n"
         "#include <arm_acle.h>\n\n");
    if (!g->detect) {
        emit("static inline int ${name}_have_crc32(void)\n"
             "{\n"
                 "#ifdef __ARM_FEATURE_CRC32\n"
                 "return 1;\n"
                 "#else\n"
                 "return __builtin_cpu_supports(\"crc\");\n"
                 "#endif\n"
             "}\n\n");
    }
    if (!g->m.refin) {
        emit("/* Reverse the bits in each input byte for the reflected CRC instructions. */\n");
    }
    emit("static inline uint64_t ${name}_read64(const uint8_t *p)\n"
         "{\n"
             "uint64_t x;\n"
             "__builtin_memcpy(&x, p, 8);\n"
             "return %s;\n"
         "}\n\n", g->m.refin ? "x" : "__builtin_bswap64(__rbitll(x))");
    emit("${NAME}_CRC_TARGET static uint32_t ${name}_hw_crc(uint32_t c, const uint8_t *p, size_t n)\n"
         "{\n"
             "if (n >= 16) {\n"
                 "const uint8_t *end = p + (n & ~(size_t)63);\n"
                 "while (p != end) {\n");
    emit_c_chain(op, 0, 64);
    emit(            "p += 64;\n"
                 "}\n"
                 "n &= 63;\n"
                 "while (n >= 16) {\n");
    emit_c_chain(op, 0, 16);
    emit(            "p += 16;\n"
                     "n -= 16;\n"
                 "}\n"
             "}\n"
             "if (n >= 8) {\n"
                 "c = %sd(c, ${name}_read64(p));\n"
                 "p += 8;\n"
                 "n -= 8;\n"
             "}\n"
             "if (!n) return c;\n", op);
    emit_c_crc_tail(g, 0);
    emit(    "return c;\n"
         "}\n\n");

    emit("#ifdef ${NAME}_CLMUL\n"
         "/* Each stripe starts with seven vectors and ends with a separate CRC chain. */\n"
         "#ifdef __ARM_FEATURE_AES\n"
         "${NAME}_CRC_TARGET\n"
         "#else\n"
         "__attribute__((target(\"+aes,+crc\")))\n"
         "#endif\n"
         "static uint32_t ${name}_hybrid(uint32_t c, const uint8_t *p, size_t n)\n"
         "{\n"
             "const ${name}_v128 k = %s;\n", arm_constants(g, ARM_STRIPE * 8));
    for (unsigned int i = 0; i < ARM_LANES; i++) {
        emit("${name}_v128 a%u = vdupq_n_u64(0);\n", i);
    }
    emit(    "do {\n"
                 "/* Feed the preceding chain into the start of this stripe. */\n"
                 "${name}_v128 first = veorq_u64(%s, ${name}_v128_make(0, c));\n"
                 "a0 = ${name}_v128_fold(a0, k, first);\n", arm_vector(g, 0));
    for (unsigned int i = 1; i < ARM_LANES; i++) {
        emit(    "a%u = ${name}_v128_fold(a%u, k, %s);\n", i, i, arm_vector(g, 16 * i));
    }
    emit(        "c = 0;\n");
    emit_c_chain(op, ARM_LANES * 16, ARM_STRIPE);
    emit(        "p += %u;\n"
                 "n -= %u;\n"
             "} while (n >= %u);\n\n"
             "/* Advance each lane past its suffix, then reduce the sum once. */\n",
         ARM_STRIPE, ARM_STRIPE, ARM_STRIPE);
    for (unsigned int i = 0; i < ARM_LANES; i++) {
        emit("%s${name}_v128_advance(a%u, %s)%s;\n",
             i ? "z = veorq_u64(z, " : str("${name}_v128 z = "), i,
             arm_constants(g, (ARM_STRIPE - (i + 1) * 16) * 8), i ? ")" : "");
    }
    emit(    "c ^= %sd(%sd(0, vgetq_lane_u64(z, 0)), vgetq_lane_u64(z, 1));\n"
             "return ${name}_hw_crc(c, p, n);\n"
         "}\n"
         "#endif\n"
         "#endif\n\n", op, op);
}

static void emit_c_dispatch(const struct gen *g, unsigned int size)
{
    const char *seed = g->m.refin ? "(uint32_t)crc" : "__rbit((uint32_t)crc)";
    const char *len = size ? str("%u", size) : "len";
    emit("#ifdef ${NAME}_ARM_CRC\n"
         "if (%s) {\n", g->detect ? "bits & (UC_CPU_CRC32)" : str("${name}_have_crc32()"));
    if (!size) {
        const char *call = str("${name}_hybrid(%s, p, len)", seed);
        emit("#ifdef ${NAME}_CLMUL\n"
             "if (len >= %u && (%s)) {\n"
                 "return %s;\n"
             "}\n"
             "#endif\n", g->tune.hybrid_min,
             g->detect ? str("bits & ${NAME}_CPU_REQUIRED") : str("${name}_have_clmul()"),
             g->m.refin ? call : str("__rbit(%s)", call));
    }
    const char *call = fixed_arm_crc(g, size) ? str("${name}_hw_crc_%u(%s, p)", size, seed) :
                       str("${name}_hw_crc(%s, p, %s)", seed, len);
    emit(    "return %s;\n"
         "}\n"
         "#endif\n", g->m.refin ? call : str("__rbit(%s)", call));
}

static void emit_rust_arm_cfg(const struct gen *g, bool hybrid)
{
    if (g->detect) {
        emit("#[cfg(target_arch = \"aarch64\")]\n");
    } else {
        emit("#[cfg(all(\n"
             "\ttarget_arch = \"aarch64\",\n"
             "\ttarget_endian = \"little\",\n"
             "\ttarget_feature = \"neon\",\n");
        if (hybrid) emit("\ttarget_feature = \"aes\",\n");
        emit("\ttarget_feature = \"crc\"\n"
             "))]\n");
    }
}

static void emit_rust_crc_word(const struct gen *g, unsigned int bytes, const char *slice)
{
    char suffix = bytes == 8 ? 'd' : bytes == 4 ? 'w' : 'h';
    const char *word = str("u%u::from_%s_bytes(%s.try_into().unwrap())",
                           8 * bytes, g->m.refin ? "le" : "be", slice);
    if (!g->m.refin) {
        emit("let x = %s.reverse_bits();\n", word);
        word = "x";
    }
    emit("c = %s%c(c, %s);\n", arm_instruction(g), suffix, word);
}

static void emit_rust_chain(const struct gen *g, unsigned int start, unsigned int end)
{
    for (unsigned int i = start; i < end; i += 8) {
        emit_rust_crc_word(g, 8, str("s[%u..%u]", i, i + 8));
    }
}

static void emit_rust_crc(const struct gen *g)
{
    const char *op = arm_instruction(g);

    if (!g->m.refin) {
        emit("// Big-endian loads followed by bit reversal preserve the byte order\n"
             "// and reverse each byte for the reflected CRC instructions.\n");
    }
    emit_rust_arm_cfg(g, false);
    emit("#[target_feature(enable = \"crc\")]\n"
         "unsafe fn hw_crc(mut c: u32, data: &[u8]) -> u32 {\n"
             "use core::arch::aarch64::*;\n"
             "let mut s = data;\n"
             "if s.len() >= 16 {\n"
                 "let mut blocks = data.chunks_exact(64);\n"
                 "for s in &mut blocks {\n");
    emit_rust_chain(g, 0, 64);
    emit(        "}\n"
                 "s = blocks.remainder();\n"
                 "while s.len() >= 16 {\n");
    emit_rust_chain(g, 0, 16);
    emit(            "s = &s[16..];\n"
                 "}\n"
             "}\n"
             "if s.len() >= 8 {\n");
    emit_rust_crc_word(g, 8, "s[..8]");
    emit(        "s = &s[8..];\n"
             "}\n"
             "if s.is_empty() {\n"
                 "return c;\n"
             "}\n");
    for (unsigned int i = 4; i >= 2; i /= 2) {
        emit("if s.len() >= %u {\n", i);
        emit_rust_crc_word(g, i, str("s[..%u]", i));
        emit(    "s = &s[%u..];\n"
             "}\n", i);
    }
    emit(    "if !s.is_empty() {\n"
                 "c = %sb(c, s[0]%s);\n"
             "}\n"
             "c\n"
         "}\n\n", op, g->m.refin ? "" : ".reverse_bits()");

    emit_rust_arm_cfg(g, true);
    emit("#[target_feature(enable = \"aes,crc\")]\n"
         "unsafe fn hybrid(mut c: u32, data: &[u8]) -> u32 {\n"
             "use core::arch::aarch64::*;\n"
             "use core::mem::transmute;\n\n"
             "// Keep both halves in vector registers across stripes.\n"
             "#[inline(always)]\n"
             "unsafe fn fold(x: uint64x2_t, k: u128) -> uint64x2_t {\n"
                 "// SAFETY: hybrid requires PMULL. All 128-bit patterns are valid.\n"
                 "unsafe {\n"
                     "let lo = vmull_p64(vgetq_lane_u64::<0>(x), k as u64);\n"
                     "let hi = vmull_high_p64(transmute(x), transmute(k));\n"
                     "veorq_u64(transmute(lo), transmute(hi))\n"
                 "}\n"
             "}\n\n"
             "const K: u128 = %s;\n"
             "let mut stripes = data.chunks_exact(%u);\n",
         arm_constants(g, ARM_STRIPE * 8), ARM_STRIPE);
    for (unsigned int i = 0; i < ARM_LANES; i++) {
        emit("let mut a%u = vdupq_n_u64(0);\n", i);
    }
    emit(    "for s in &mut stripes {\n"
                 "// Feed the preceding chain into the start of this stripe.\n"
                 "let seed = vcombine_u64(vcreate_u64(c as u64), vdup_n_u64(0));\n");
    /*
     * With bit reversal, putting the scalar chain first helps rustc 1.93
     * overlap unaligned scalar loads with vector work on Cortex-A76.
     */
    if (!g->m.refin) {
        emit(    "c = 0;\n");
        emit_rust_chain(g, ARM_LANES * 16, ARM_STRIPE);
    }
    emit(        "// SAFETY: each 16-byte load fits in the stripe. PMULL is enabled.\n"
                 "unsafe {\n"
                     "let p = s.as_ptr();\n"
                     "let first = veorq_u64(seed, %s);\n"
                     "a0 = veorq_u64(fold(a0, K), first);\n", arm_vector(g, 0));
    for (unsigned int i = 1; i < ARM_LANES; i++) {
        emit(        "let x = %s;\n"
                     "a%u = veorq_u64(fold(a%u, K), x);\n", arm_vector(g, i * 16), i, i);
    }
    emit(        "}\n");
    if (g->m.refin) {
        emit(    "c = 0;\n");
        emit_rust_chain(g, ARM_LANES * 16, ARM_STRIPE);
    }
    emit(    "}\n"
             "// Advance each lane past its suffix, then reduce the sum once.\n"
             "// SAFETY: hybrid requires both PMULL and CRC.\n"
             "unsafe {\n");
    for (unsigned int i = 0; i < ARM_LANES; i++) {
        emit(    "%sfold(a%u, %s)%s;\n", i ? "z = veorq_u64(z, " : "let mut z = ", i,
             arm_constants(g, (ARM_STRIPE - (i + 1) * 16) * 8), i ? ")" : "");
    }
    emit(        "let lo = %sd(0, vgetq_lane_u64::<0>(z));\n"
                 "c ^= %sd(lo, vgetq_lane_u64::<1>(z));\n"
                 "hw_crc(c, stripes.remainder())\n"
             "}\n"
         "}\n\n", op, op);
}

static void emit_rust_dispatch_crc(const struct gen *g, unsigned int size)
{
    emit_rust_arm_cfg(g, false);
    emit("if %s {\n"
             "// SAFETY: the target or detector guarantees the selected instructions.\n",
         g->detect ? "bits & CPU_CRC32 != 0" :
         size ? "cfg!(target_feature = \"crc\")" : str("data.len() >= %u", CLMUL_MIN_BYTES));
    if (!size && g->detect) {
        if (!g->m.refin) emit("let c = ((c >> 32) as u32).reverse_bits();\n");
        const char *seed = g->m.refin ? "c as u32" : "c";
        emit("let result = if data.len() >= %u && bits & REQUIRED != 0 {\n"
                 "unsafe { hybrid(%s, data) }\n"
             "} else {\n"
                 "unsafe { hw_crc(%s, data) }\n"
             "};\n"
             "return (%s, &[]);\n", g->tune.hybrid_min, seed, seed,
             g->m.refin ? "result as u64" : "(result.reverse_bits() as u64) << 32");
    } else {
        const char *reverse = g->m.refin ? "" : ".reverse_bits()";
        if (!g->m.refin) emit("let crc = crc.reverse_bits();\n");
        if (!size) {
            emit("#[cfg(target_feature = \"aes\")]\n"
                 "if data.len() >= %u {\n"
                     "return unsafe { hybrid(crc, data) }%s;\n"
                 "}\n", g->tune.hybrid_min, reverse);
        }
        emit("return unsafe { hw_crc(crc, data) }%s;\n", reverse);
    }
    emit("}\n");
}

void emit_arm_crc(const struct gen *g)
{
    if (g->rust) emit_rust_crc(g);
    else emit_c_crc(g);
}

void emit_arm_dispatch(const struct gen *g, unsigned int size)
{
    if (!arm_crc32(g)) return;
    if (g->rust) emit_rust_dispatch_crc(g, size);
    else emit_c_dispatch(g, size);
}
