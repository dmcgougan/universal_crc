#include "emit.h"
#include "format.h"
#include "table.h"
#include "cpu.h"

#include <inttypes.h>

/* The body of name_next(): add one byte to the CRC */
static void emit_next_body(const struct gen *g)
{
    const struct model *m = &g->m;
    unsigned int t = g->tbits;
    const char *e;

    /* XOR the byte into the register: at the bottom with refin, else at the top */
    if (g->algo == ALGO_BITWISE || g->algo == ALGO_NIBBLE) {
        if (m->refin || t == 8) {
            emit("crc ^= byte;\n");
        } else if (t == 16 && !g->custom_type) {
            /* Promote to unsigned before shifting on targets with 16-bit int. */
            emit("crc ^= (uint16_t)((uint16_t)byte << 8);\n");
        } else {
            emit("crc ^= (${type})byte << %u;\n", t - 8);
        }
    }

    switch (g->algo) {
    case ALGO_XOR_SHIFT:
        emit_shift_next(g);
        break;

    case ALGO_BITWISE:
        emit("for (int i = 0; i < 8; i++) {\n");
        if (m->refin) {
            e = str("(crc & 1) ? (crc >> 1) ^ %s : crc >> 1",
                    rconst(g, reflect(m->poly, m->width)));
        } else {
            const char *shl = crc_shl(g, 1);
            e = str("(crc & %s) ? %s ^ %s : %s", rconst(g, (reg_t)1 << (t - 1)), shl,
                    rconst(g, m->poly << g->shift), shl);
        }
        emit(    "crc = %s;\n", cast(g, e));
        emit("}\n");
        emit("return crc;\n");
        break;

    case ALGO_NIBBLE:
        if (m->refin) {
            e = str("(crc >> 4) ^ ${table}[crc & 0xf]");
        } else {
            e = str("%s ^ ${table}[crc >> %u]", crc_shl(g, 4), t - 4);
        }
        emit("crc = %s;\n", cast(g, e));
        emit("crc = %s;\n", cast(g, e));
        emit("return crc;\n");
        break;

    case ALGO_BYTE:
    case ALGO_WORD:
    case ALGO_INTERLEAVED:
    case ALGO_XOR_FOLD:
    case ALGO_CLMUL:
        /* 256-entry table, or the first 256 entries of a larger table */
        if (t == 8) {
            e = str("${table}[crc ^ byte]");
        } else if (m->refin) {
            e = str("(crc >> 8) ^ ${table}[(crc ^ byte) & 0xff]");
        } else {
            e = str("%s ^ ${table}[(crc >> %u) ^ byte]", crc_shl(g, 8), t - 8);
        }
        emit("return %s;\n", cast(g, e));
        break;
    }
}

/* The body of name_next4() for 8-bit registers: add the bytes p[0..3] */
static void emit_next4_bytes(void)
{
    emit("return (${type})(\n"
             "\t${table}[0x300 + (crc ^ p[0])] ^\n"
             "\t${table}[0x200 + p[1]] ^\n"
             "\t${table}[0x100 + p[2]] ^\n"
             "\t${table}[p[3]]);\n");
}

/*
 * The body of name_next4() for wider registers: add a 32-bit word, first
 * byte in the low bits with refin, else in the high bits
 */
static void emit_next4_word(const struct gen *g)
{
    const struct model *m = &g->m;
    const char *var = "x";
    unsigned int bits = 32;
    const char *e = "";
    unsigned int k;

    if (g->tbits == 64) {
        /* Half of the register meets the word; the other half shifts on */
        var = "crc";
        bits = 64;
        if (m->refin) {
            emit("crc ^= w;\n");
            e = "(crc >> 32) ^\n\t";
        } else {
            emit("crc ^= (${type})w << 32;\n");
            e = str("%s ^\n\t", crc_shl(g, 32));
        }
    } else if (g->tbits == 32 && !g->custom_type) {
        emit("uint32_t x = crc ^ w;\n\n");
    } else if (m->refin || g->tbits == 32) {
        emit("uint32_t x = (uint32_t)crc ^ w;\n\n");
    } else {
        emit("uint32_t x = ((uint32_t)crc << %u) ^ w;\n\n", 32 - g->tbits);
    }

    /*
     * Keep one base for wide registers to limit register pressure.
     * With custom types, local pointer names could hide a typedef.
     */
    bool bases = bits == 32 && !g->custom_type && !g->custom_table;
    if (bases) {
        emit("const ${table_type} *t0 = ${table};\n"
             "const ${table_type} *t1 = ${table} + 256;\n"
             "const ${table_type} *t2 = ${table} + 512;\n"
             "const ${table_type} *t3 = ${table} + 768;\n\n");
    }
    for (k = 0; k < 4; k++) {
        const char *index = register_byte(g, var, bits, k);
        const char *term = bases ? str("t%u[%s]", 3 - k, index) : lookup(3 - k, index);
        e = str("%s%s%s", e, term, k < 3 ? " ^\n\t" : "");
    }
    if (g->narrow) {
        emit("return (${type})(\n\t%s);\n", e);
    } else {
        emit("return\n\t%s;\n", e);
    }
}

static void emit_load32(const struct gen *g)
{
    const struct model *m = &g->m;

    emit("/*\n"
         " * Read 4 bytes as a %s-endian value. Where supported, this becomes a\n"
         " * single load, plus a byte swap on %s-endian machines.\n"
         " */\n", m->refin ? "little" : "big", m->refin ? "big" : "little");
    if (m->refin) {
        emit("static inline uint32_t ${name}_load32(const uint8_t *p)\n"
             "{\n"
                 "return (uint32_t)p[0] | (uint32_t)p[1] << 8 |\n"
                 "       (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;\n"
             "}\n\n");
    } else {
        emit("static inline uint32_t ${name}_load32(const uint8_t *p)\n"
             "{\n"
                 "return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |\n"
                 "       (uint32_t)p[2] << 8 | (uint32_t)p[3];\n"
             "}\n\n");
    }
}

/* Pack 4-8 bytes for either table lookup or carry-less reduction. */
void emit_padded_word(const struct gen *g, const char *length)
{
    bool ref = g->m.refin;
    const char *shift = ref ? ">>" : "<<";

    emit("/* Merge overlapping loads into one zero-padded word. */\n"
         "unsigned int pad = (unsigned int)(8 - %s) * 8;\n"
         "uint64_t first = ${name}_load32(p);\n"
         "uint64_t last = ${name}_load32(p + (%s - 4));\n"
         "uint64_t word = %s;\n\n"
         "word ^= c %s pad;\n", length, length,
         ref ? "(first << pad) | (last << 32)" : "(first << (32 - pad)) | last",
         ref ? "<<" : ">>");
    if (g->tbits > 32) {
        emit("/* Keep the part of the CRC that extends past the input. */\n"
             "uint64_t rest = (c %s 32) %s (32 - pad);\n", shift, shift);
    }
}

/* Only promise aligned loads on targets where we align the pointer first. */
#define ALIGN_WORDS "!defined(__x86_64__) && !defined(_M_X64)"

static void emit_alignment_hint(unsigned int bytes)
{
    emit("#if " ALIGN_WORDS " && defined(__GNUC__)\n"
         "#define ${NAME}_ALIGNED%u(p) ((const uint8_t *)__builtin_assume_aligned((p), %u))\n"
         "#else\n"
         "#define ${NAME}_ALIGNED%u(p) (p)\n"
         "#endif\n\n", bytes, bytes, bytes);
}

static void emit_align_pointer(unsigned int bytes)
{
    emit("#if " ALIGN_WORDS "\n"
         "/* Single bytes until p is aligned for %u-bit reads */\n"
         "while (len > 0 && ((uintptr_t)p & %u) != 0) {\n"
             "crc = ${name}_next(crc, *p++);\n"
             "len--;\n"
         "}\n"
         "#endif\n\n", 8 * bytes, bytes - 1);
}

/*
 * The interleaved algorithm: interleave CRCs are calculated at once, on the
 * words of groups of interleave 64-bit words, as described by Kadatch and
 * Jenkins (2010), section 4.11. The CRCs, and the CRC while it is added a
 * word at a time, are held in uint64_t, in the same layout as the register:
 * in the top bits without refin.
 */

/*
 * The body of a function that adds a word to a CRC: c is the CRC XORed with
 * the word. The eight lookups are in parts first_part to first_part + 7.
 */
static void emit_word_step(const struct gen *g, unsigned int first_part)
{
    const char *e = "";
    unsigned int k;

    for (k = 0; k < 8; k++) {
        e = str("%s%s%s", e, lookup(first_part + 7 - k, register_byte(g, "c", 64, k)),
                k < 7 ? " ^\n\t" : "");
    }
    if (g->tbits == 64 && !g->narrow) {
        emit("return\n\t%s;\n", e);
    } else if (g->tbits == 64 || g->m.refin) {
        emit("return (uint64_t)(\n\t%s);\n", e);
    } else {
        emit("return (uint64_t)(\n\t%s) << %u;\n", e, 64 - g->tbits);
    }
}

static void emit_interleaved_helpers(const struct gen *g)
{
    const struct model *m = &g->m;

    emit_alignment_hint(8);
    emit("/*\n"
         " * Read 8 bytes as a %s-endian value. Where supported, this becomes a\n"
         " * single load, plus a byte swap on %s-endian machines.\n"
         " */\n", m->refin ? "little" : "big", m->refin ? "big" : "little");
    if (m->refin) {
        emit("static inline uint64_t ${name}_load64(const uint8_t *p)\n"
             "{\n"
                 "return (uint64_t)p[0] | (uint64_t)p[1] << 8 | (uint64_t)p[2] << 16 |\n"
                 "       (uint64_t)p[3] << 24 | (uint64_t)p[4] << 32 | (uint64_t)p[5] << 40 |\n"
                 "       (uint64_t)p[6] << 48 | (uint64_t)p[7] << 56;\n"
             "}\n\n");
    } else {
        emit("static inline uint64_t ${name}_load64(const uint8_t *p)\n"
             "{\n"
                 "return (uint64_t)p[0] << 56 | (uint64_t)p[1] << 48 | (uint64_t)p[2] << 40 |\n"
                 "       (uint64_t)p[3] << 32 | (uint64_t)p[4] << 24 | (uint64_t)p[5] << 16 |\n"
                 "       (uint64_t)p[6] << 8 | (uint64_t)p[7];\n"
             "}\n\n");
    }

    emit("/* Add a word to the CRC; c is the CRC XORed with the word */\n"
         "static inline uint64_t ${name}_word(uint64_t c)\n"
         "{\n");
    emit_word_step(g, 0);
    emit("}\n\n");

    if (g->interleave > 1) {
        emit("/*\n"
             " * Add a word to one of the interleaved CRCs, and skip the other %u word%s\n"
             " * of the group; c is the CRC XORed with the word\n"
             " */\n"
             "static inline uint64_t ${name}_word_skip(uint64_t c)\n"
             "{\n", g->interleave - 1, g->interleave == 2 ? "" : "s");
        emit_word_step(g, 8);
        emit("}\n\n");
    }
}

/* The register, crc, as a uint64_t in the layout of ${name}_word() */
static const char *crc_to_word(const struct gen *g)
{
    if (!g->m.refin && g->tbits < 64) {
        return str("(uint64_t)crc << %u", 64 - g->tbits);
    }
    return g->custom_type ? "(uint64_t)crc" : "crc";
}

/* And back: c, in the layout of ${name}_word(), as a register value */
static const char *crc_from_word(const struct gen *g, const char *c)
{
    if (!g->m.refin && g->tbits < 64) {
        return str("(${type})(%s >> %u)", c, 64 - g->tbits);
    }
    return g->tbits == 64 && !g->custom_type ? c : str("(${type})%s", c);
}

/* Process whole words and any 4-7 byte tail. */
static void emit_interleaved_loop(const struct gen *g)
{
    unsigned int n = g->interleave;
    unsigned int group = 8 * n;
    unsigned int j;

    emit_align_pointer(8);
    emit("uint64_t c = %s;\n\n", crc_to_word(g));

    if (n > 1) {
        const char *others = "";

        for (j = 1; j < n; j++) {
            others = str("%s, c%u = 0", others, j);
        }
        emit("if (len >= %u) {\n"
                 "/* %u interleaved CRCs, one for each word of a %u-byte group */\n"
                 "uint64_t c0 = c%s;\n\n"
                 "/* All groups but the last */\n"
                 "while (len >= %u) {\n", group, n, group, others, 2 * group);
        for (j = 0; j < n; j++) {
            emit(    "c%u = ${name}_word_skip(c%u ^ ${name}_load64(${NAME}_ALIGNED8(p%s)));\n",
                     j, j, j ? str(" + %u", 8 * j) : "");
        }
        emit(        "p += %u;\n"
                     "len -= %u;\n"
                 "}\n\n"
                 "/* Advance the first lane to the end independently of the others. */\n"
                 "c0 = ${name}_word_skip(c0 ^ ${name}_load64(${NAME}_ALIGNED8(p)));\n"
                 "c = ${name}_word(c1 ^ ${name}_load64(${NAME}_ALIGNED8(p + 8)));\n",
                 group, group);
        for (j = 2; j < n; j++) {
            emit("c = ${name}_word(c ^ c%u ^ ${name}_load64(${NAME}_ALIGNED8(p + %u)));\n",
                 j, 8 * j);
        }
        emit(    "c ^= c0;\n"
                 "p += %u;\n"
                 "len -= %u;\n"
             "}\n", group, group);
    }

    emit("/* Whole words */\n"
         "while (len >= 8) {\n"
             "c = ${name}_word(c ^ ${name}_load64(${NAME}_ALIGNED8(p)));\n"
             "p += 8;\n"
             "len -= 8;\n"
         "}\n");
    emit("if (len >= 4) {\n");
    emit_padded_word(g, "len");
    emit(    "c = ${name}_word(word)%s;\n"
             "return %s;\n"
         "}\n"
         "crc = %s;\n", g->tbits > 32 ? " ^ rest" : "",
         crc_from_word(g, "c"), crc_from_word(g, "c"));
}

static void emit_final_body(const struct gen *g)
{
    const struct model *m = &g->m;
    unsigned int t = g->tbits;
    bool shift = g->shift && !m->refin;
    const char *e;

    if (m->refin != m->refout) {
        /* Bit-reverse all tbits bits of the register */
        static const reg_t masks[] = {
            0x5555555555555555, 0x3333333333333333, 0x0f0f0f0f0f0f0f0f,
            0x00ff00ff00ff00ff, 0x0000ffff0000ffff, 0x00000000ffffffff
        };
        unsigned int s, i;

        emit("/* Reflect the register, since refin != refout */\n");
        for (s = 1, i = 0; s < t; s *= 2, i++) {
            const char *mask = rconst(g, masks[i] & g->tmask);
            e = str("((crc >> %u) & %s) | ((crc & %s) << %u)", s, mask, mask, s);
            emit("crc = %s;\n", cast(g, e));
        }
        /* The reflected register is aligned the other way */
        shift = g->shift && m->refin;
    }

    if (shift && m->xorout) {
        emit("return %s;\n", cast(g, str("(crc >> %u) ^ %s", g->shift, rconst(g, m->xorout))));
    } else if (shift) {
        emit("return %s;\n", cast(g, str("crc >> %u", g->shift)));
    } else if (m->xorout) {
        emit("return %s;\n", cast(g, str("crc ^ %s", rconst(g, m->xorout))));
    } else {
        emit("return crc;\n");
    }
}

void emit_header(const struct gen *g)
{
    emit_header_comment(g);
    emit("#ifndef ${NAME}_H\n#define ${NAME}_H\n\n");
    emit("#include <stddef.h>\n#include <stdint.h>\n\n");
    emit("#ifdef __cplusplus\nextern \"C\" {\n#endif\n\n");

    if (g->detect) emit_cpu_header();
    if (table_size(g)) {
        emit("extern const ${table_type} ${table}[%u];\n\n", table_size(g));
    }

    if (g->shift && !g->m.refin) {
        emit("/* Start a CRC calculation; the register is the top %u bits of the value */\n",
             g->m.width);
    } else {
        emit("/* Start a CRC calculation */\n");
    }
    emit("static inline ${type} ${name}_init(void)\n{\n");
    emit(    "return %s;\n"
         "}\n\n", rconst(g, init_register(g)));

    if (g->algo == ALGO_XOR_SHIFT) emit_shift_reducer(g);
    emit("/* Add one byte */\n");
    emit("static inline ${type} ${name}_next(${type} crc, uint8_t byte)\n{\n");
    emit_next_body(g);
    emit("}\n\n");

    emit("/* Add len bytes */\n");
    emit("${type} ${name}_update(${type} crc, const void *data, size_t len);\n\n");

    emit("/* Finish the calculation; returns the CRC */\n");
    emit("static inline ${type} ${name}_final(${type} crc)\n{\n");
    emit_final_body(g);
    emit("}\n\n");

    emit("/* The CRC of len bytes */\n");
    emit("${type} ${name}_calc(const void *data, size_t len);\n\n");

    emit_fixed_header(g);
    if (g->combine) {
        emit("/* CRC of A followed by B, given their final CRCs and the byte length of B */\n"
             "${type} ${name}_combine(${type} a, ${type} b, uint64_t len_b);\n\n");
    }

    emit("#ifdef __cplusplus\n}\n#endif\n\n#endif /* ${NAME}_H */\n");
}

static void emit_byte_tail(void)
{
    emit("while (len > 0) {\n"
             "crc = ${name}_next(crc, *p++);\n"
             "len--;\n"
         "}\n");
}

static void emit_cpu_update(const struct gen *g)
{
    emit("if (bits & ${NAME}_CPU_REQUIRED) {\n"
             "#ifdef __x86_64__\n"
             "if (!(bits & (UC_CPU_%s))) {\n"
                 "return %s;\n"
             "}\n", x86_features[X86_SHUFFLE].name,
         crc_from_word(g, str("${name}_clmul_basic(%s, p, len)", crc_to_word(g))));
    emit(    "#endif\n");
}

static void emit_avx2_dispatch(const struct gen *g)
{
    if (g->fold.kind == FOLD_NONE) return;
    emit("#ifdef __x86_64__\n"
         "if (__builtin_expect(len >= %u, 0) && %s) {\n"
             "return %s;\n"
         "}\n"
         "#endif\n", g->fold.cutoff,
         g->detect ? "(bits & (UC_CPU_AVX2))" : "__builtin_cpu_supports(\"avx2\")",
         crc_from_word(g, str("${name}_xor_fold(%s, p, len)", crc_to_word(g))));
}

/* Fixed and ordinary updates share the feature cache. */
void emit_c_fixed_clmul(const struct gen *g, unsigned int n)
{
    bool arm = fixed_arm_crc(g, n);
    bool fast = fixed_clmul(g, n);

    if (arm) emit_arm_fixed_crc(g, n);
    if (fast) {
        struct fixed_plan plan = plan_fixed(g, n);
        emit_clmul_fixed_kernel(g, &plan);
    } else {
        /* Only the ARM64 header declares an external function for this size. */
        emit("#ifdef __AARCH64EL__\n");
    }
    emit("${type} ${name}_update_%u(${type} crc, const void *data)\n"
         "{\n", n);
    emit(arm ? "#if defined(${NAME}_CLMUL) || defined(${NAME}_ARM_CRC)\n" :
         "#ifdef ${NAME}_CLMUL\n");
    emit(    "const uint8_t *p = (const uint8_t *)data;\n\n");
    if (g->detect) {
        emit("unsigned int bits = ${name}_cpu_features();\n");
    }
    emit_arm_dispatch(g, n);
    if (arm) emit("#ifdef ${NAME}_CLMUL\n");
    if (g->detect) {
        emit("if (bits & ${NAME}_CPU_REQUIRED) {\n");
        if (n >= 16 && !g->m.refin) {
            emit(    "#ifdef __x86_64__\n"
                     "if (!(bits & (UC_CPU_%s))) {\n"
                         "return %s;\n"
                     "}\n"
                     "#endif\n", x86_features[X86_SHUFFLE].name,
                 crc_from_word(g, str("${name}_clmul_basic(%s, p, %u)", crc_to_word(g), n)));
        }
    } else {
        emit("if (${name}_have_clmul()) {\n");
    }
    const char *call = fast ? str("${name}_clmul_%u(%s, p)", n, crc_to_word(g)) :
                       str("${name}_clmul(%s, p, %u)", crc_to_word(g), n);
    emit(        "return %s;\n"
             "}\n", crc_from_word(g, call));
    if (arm) emit("#endif\n");
    emit(    "return ${name}_fallback(crc, p, %u);\n"
             "#else\n"
             "return ${name}_update(crc, data, %u);\n"
             "#endif\n"
         "}\n", n, n);
    if (!fast) emit("#endif\n");
}

void emit_source(const struct gen *g)
{
    /*
     * The word algorithm reads 32-bit words, except for registers of 8 bits
     * or less, where indexing with the single bytes is faster
     */
    bool word = g->algo == ALGO_WORD && g->tbits > 8;
    bool bytes4 = g->algo == ALGO_WORD && g->tbits == 8;
    bool interleaved = g->algo == ALGO_INTERLEAVED || uses_clmul(g);
    bool clmul = uses_clmul(g);
    bool dispatch = g->detect || g->fold.kind != FOLD_NONE || g->max_vector_bits == 512;

    emit("/*\n * ${name}.c\n");
    if (!g->stdout_mode) {
        emit(" *\n");
        emit_notice();
    }
    emit(" */\n\n");
    emit_include(g);
    emit("\n");

    if (table_size(g)) {
        emit_table_parts(g, 0, table_layout(g).parts);
        emit("\n");
    }

    if (g->algo == ALGO_XOR_SHIFT) {
        emit_load32(g);
        emit_shift_bulk(g);
    } else if (word) {
        emit_alignment_hint(4);
        emit_load32(g);
        emit("/* Add 4 bytes, read with ${name}_load32() */\n");
        emit("static inline ${type} ${name}_next4(${type} crc, uint32_t w)\n{\n");
        emit_next4_word(g);
        emit("}\n\n");
    } else if (interleaved) {
        emit_load32(g);
        emit_interleaved_helpers(g);
        if (clmul) {
            emit_clmul_helpers(g);
            emit_clmul_function(g, false);
            if (g->max_vector_bits == 512) emit_wide(g);
            if (g->detect) emit_clmul_function(g, true);
            if (arm_crc32(g)) emit_arm_crc(g);
            emit_xor_fold(g);
            emit_neon_fold(g);
        }
    } else if (bytes4) {
        emit("/* Add 4 bytes */\n");
        emit("static inline ${type} ${name}_next4(${type} crc, const uint8_t *p)\n{\n");
        emit_next4_bytes();
        emit("}\n\n");
    }

    if (clmul) {
        if (has_fixed_clmul(g)) {
            emit("/* Share one table fallback even when GCC sees several constant lengths. */\n"
                 "#if defined(__has_attribute)\n"
                 "#if __has_attribute(noinline) && __has_attribute(noclone)\n"
                 "__attribute__((noinline, noclone))\n"
                 "#endif\n"
                 "#endif\n");
        }
        /* Keep the fallback's register saves out of the accelerated path. */
        emit("static ${type} ${name}_fallback(${type} crc, const uint8_t *p, size_t len)\n"
             "{\n");
        emit_interleaved_loop(g);
        emit_byte_tail();
        emit(    "return crc;\n"
             "}\n\n");
    }

    /*
     * With multiple hardware paths GCC can inline the table fallback into
     * update and call update from calc. Share the dispatch instead so
     * both entry points can reach CLMUL without another call or spills.
     */
    emit("%s${type} ${name}_%s(${type} crc, const void *data, size_t len)\n"
         "{\n"
             "const uint8_t *p = (const uint8_t *)data;\n\n",
         dispatch ? "static inline " : "", dispatch ? "dispatch" : "update");
    if (word) {
        emit_align_pointer(4);
        emit("if (len >= 4) {\n"
                 "const uint8_t *end = p + len / 4 * 4;\n"
                 "do {\n"
                     "crc = ${name}_next4(crc, ${name}_load32(${NAME}_ALIGNED4(p)));\n"
                     "p += 4;\n"
                 "} while (p != end);\n"
                 "len %%= 4;\n"
             "}\n");
    } else if (bytes4) {
        emit("while (len >= 4) {\n"
                 "crc = ${name}_next4(crc, p);\n"
                 "p += 4;\n"
                 "len -= 4;\n"
             "}\n");
    } else if (clmul) {
        emit("if (len >= %u) {\n", CLMUL_MIN_BYTES);
        if (g->detect) {
            emit(arm_crc32(g) ? "#if defined(${NAME}_CLMUL) || defined(${NAME}_ARM_CRC)\n" :
                 "#ifdef ${NAME}_CLMUL\n");
            emit("unsigned int bits = ${name}_cpu_features();\n"
                 "#endif\n");
        }
        emit_arm_dispatch(g, 0);
        emit(    "#ifdef ${NAME}_CLMUL\n");
        if (g->detect) {
            emit_cpu_update(g);
        } else if (g->fold.kind != FOLD_NONE) {
            emit(    "#ifdef __x86_64__\n"
                     "if (__builtin_expect(${name}_have_clmul(), 1))\n"
                     "#else\n"
                     "if (${name}_have_clmul())\n"
                     "#endif\n"
                     "{\n");
        } else {
            emit(    "if (${name}_have_clmul()) {\n");
        }
        if (!g->wide_first) emit_avx2_dispatch(g);
        if (g->max_vector_bits == 512) {
            emit(        "#ifdef ${NAME}_WIDE_TARGET\n");
            if (g->detect) {
                emit(    "const unsigned int wide = (UC_CPU_AVX2) | (UC_CPU_VPCLMULQDQ) | (UC_CPU_AVX512BW);\n"
                         "if (len >= %u && (bits & wide) == wide) {\n", WIDE_BYTES);
            } else {
                emit(    "if (len >= %u && __builtin_cpu_supports(\"avx2\") &&\n"
                         "    __builtin_cpu_supports(\"vpclmulqdq\") && __builtin_cpu_supports(\"avx512bw\")) {\n",
                     WIDE_BYTES);
            }
            if (g->wide_fold.cutoff) {
                emit(        "if (len >= %u) {\n"
                                 "return %s;\n"
                             "}\n", g->wide_fold.cutoff,
                     crc_from_word(g, str("${name}_wide_xor(%s, p, len)", crc_to_word(g))));
                if (g->wide_fold.sparse) {
                    emit(    "if (len >= %u) {\n"
                                 "return %s;\n"
                             "}\n", g->fold.cutoff,
                         crc_from_word(g, str("${name}_xor_fold(%s, p, len)", crc_to_word(g))));
                }
            }
            emit(            "return %s;\n"
                         "}\n"
                         "#endif\n", crc_from_word(g, str("${name}_wide(%s, p, len)", crc_to_word(g))));
        }
        if (g->wide_first) emit_avx2_dispatch(g);
        if (g->neon.cutoff) {
            emit(        "#ifdef __aarch64__\n"
                         "if (len >= %u) {\n"
                             "return %s;\n"
                         "}\n"
                         "#endif\n", g->neon.cutoff,
                 crc_from_word(g, str("${name}_neon_fold(%s, p, len)", crc_to_word(g))));
        }
        emit(        "return %s;\n"
                 "}\n"
                 "#endif\n"
                 "return ${name}_fallback(crc, p, len);\n"
             "}\n", crc_from_word(g, str("${name}_clmul(%s, p, len)", crc_to_word(g))));
    } else if (interleaved) {
        emit_interleaved_loop(g);
    }
    if (g->algo == ALGO_XOR_SHIFT) {
        emit_shift_update(g);
    } else if (word || bytes4 || interleaved) {
        emit_byte_tail();
    } else {
        emit("for (size_t i = 0; i < len; i++) {\n"
                 "crc = ${name}_next(crc, p[i]);\n"
             "}\n");
    }
    if (g->algo != ALGO_XOR_SHIFT) emit("return crc;\n");
    emit("}\n\n");

    if (dispatch) {
        emit("${type} ${name}_update(${type} crc, const void *data, size_t len)\n"
             "{\n"
                 "return ${name}_dispatch(crc, data, len);\n"
             "}\n\n");
    }
    emit("${type} ${name}_calc(const void *data, size_t len)\n"
         "{\n"
             "return ${name}_final(${name}_%s(${name}_init(), data, len));\n"
         "}\n", dispatch ? "dispatch" : "update");
    emit_fixed_source(g);
    if (g->combine) emit_combine(g);
}
