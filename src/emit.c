#include "cpu.h"
#include "emit.h"
#include "format.h"
#include "catalogue.h"
#include "table.h"

#include <inttypes.h>
#include <string.h>

/* A register-sized constant */
const char *rconst(const struct gen *g, reg_t value)
{
    return hex(value, g->tbits / 4);
}

/* expr cast back to the CRC type, if needed */
const char *cast(const struct gen *g, const char *expr)
{
    return g->narrow ? str("(${type})(%s)", expr) : expr;
}

/* The register shifted left; see the type rules above */
const char *crc_shl(const struct gen *g, unsigned int n)
{
    if (g->custom_type) {
        return str("((crc << %u) & %s)", n, rconst(g, g->tmask));
    }
    if (g->custom_table && g->tbits < 32) {
        return str("((uint32_t)crc << %u)", n);
    }
    return str("(crc << %u)", n);
}

/*
 * Byte k of a register held in var, which has bits bits, in the order the
 * register meets the message: byte 0 goes with the first message byte.
 * Masked unless it is the most significant byte.
 */
const char *register_byte(const struct gen *g, const char *var, unsigned int bits,
                                 unsigned int k)
{
    unsigned int s = g->m.refin ? 8 * k : bits - 8 * (k + 1);
    bool top = s == bits - 8;

    if (s == 0) {
        return top ? var : str("%s & 0xff", var);
    }
    return top ? str("%s >> %u", var, s) : str("(%s >> %u) & 0xff", var, s);
}

/* Lookup in 256-entry sub-table part of the table */
const char *lookup(unsigned int part, const char *index)
{
    return part ? str("${table}[0x%x + (%s)]", part * 0x100, index) : str("${table}[%s]", index);
}

/*
 * Values for an array initializer, as many on a line as fit in 80 columns
 * (a power of two). more: more values follow in the same array.
 */
void emit_values(const reg_t *values, unsigned int count, unsigned int digits,
                        bool more)
{
    unsigned int per_line = 1;
    unsigned int i;

    while (8 + (digits + 4) * per_line * 2 <= 80) {
        per_line *= 2;
    }
    for (i = 0; i < count; i++) {
        const char *sep = i + 1 < count ? ((i + 1) % per_line ? ", " : ",\n")
                                         : (more ? ",\n" : "\n");
        emit("%s%s", hex(values[i], digits), sep);
    }
}

/* Rust can put the interleaved lookups in a separately compiled table. */
void emit_table_parts(const struct gen *g, unsigned int first, unsigned int count)
{
    struct table_layout l = table_layout(g);
    unsigned int entries = 1u << l.value_bits;
    reg_t values[256];
    unsigned int part, i;

    if (g->rust) {
        emit("#[rustfmt::skip]\n"
             "static %s: [${type}; %u] = [\n", first == 1 ? "WORDS" : "TABLE", count * entries);
    } else {
        emit("const ${table_type} ${table}[%u] = {\n", table_size(g));
    }
    for (part = first; part < first + count; part++) {
        if (l.parts > 1) {
            unsigned int bytes = part_zero_bits(l, part) / 8;
            if (bytes == 0) {
                emit("/* byte */\n");
            } else {
                emit("%s/* byte followed by %u zero byte%s */\n", part == first ? "" : "\n",
                     bytes, bytes > 1 ? "s" : "");
            }
        }
        for (i = 0; i < entries; i++) {
            values[i] = table_entry(g, i, l.value_bits, part_zero_bits(l, part));
        }
        emit_values(values, entries, g->tbits / 4, part + 1 < first + count);
    }
    emit(g->rust ? "];\n" : "};\n");
}

void emit_notice(void)
{
    emit(" * Code generated with universal_crc version " VERSION " by " AUTHOR "\n"
         " * https://www.mcgougan.se/universal_crc\n"
         " *\n"
         " * This generated code is free to use, copy, modify and distribute for\n"
         " * any purpose, without conditions. It is provided as is, without\n"
         " * warranty of any kind.\n");
}

void emit_header_comment(const struct gen *g)
{
    const struct model *m = &g->m;
    const struct catalogue_entry *e = match_model(m);
    unsigned int digits = (m->width + 3) / 4;
    size_t i;

    emit("/*\n * ${name}.%s\n *\n", g->rust ? "rs" : "h");
    if (e) {
        emit(" * %s", e->name);
        if (*e->aliases) {
            const char *a;
            emit(", also known as ");
            for (a = e->aliases; *a; a++) {
                emit(*a == ',' ? ", " : "%c", *a);
            }
        }
        emit("\n *\n");
    }
    emit_notice();
    emit(" *\n"
         " * Command line:\n");
    emit(" *   %s\n *\n", g->command);
    emit(" * CRC parameters, as named in the CRC catalogue\n"
         " * (https://reveng.sourceforge.io/crc-catalogue/):\n");
    emit(" *   width    %u\n", m->width);
    emit(" *   poly     %s\n", hex(m->poly, digits));
    emit(" *   init     %s\n", hex(m->init, digits));
    emit(" *   refin    %s\n", m->refin ? "true" : "false");
    emit(" *   refout   %s\n", m->refout ? "true" : "false");
    emit(" *   xorout   %s\n", hex(m->xorout, digits));
    emit(" *   check    %s (the CRC of the ASCII string \"123456789\")\n",
         hex(crc_check(m), digits));
    emit(" *   residue  %s\n *\n", hex(crc_residue(m), digits));
    for (i = 0; i < algorithm_count; i++) {
        if (algorithms[i].algo == g->algo) {
            emit(" * Algorithm: %s (%s), %s\n *\n", algorithms[i].name,
                 g->tune.name ? g->tune.name : "generic", algorithms[i].description);
        }
    }
    if (g->tune.arm_lanes) {
        emit(" * ARM64 PMULL: use %u lanes from %u bytes, otherwise %u.\n *\n",
             g->tune.arm_lanes, g->tune.arm_min, g->tune.lanes);
    }
    if (arm_crc32(g)) {
        emit(" * Little-endian AArch64: use CRC32 instructions when available and mix\n"
             " * them with PMULL from %u bytes when both are available.\n *\n", g->tune.hybrid_min);
    }
    if (g->max_vector_bits == 512) {
        emit(" * x86-64: CLMUL uses 512-bit vectors from %u bytes with PCLMULQDQ,\n"
             " * SSSE3, AVX2, VPCLMULQDQ and AVX-512BW (including AVX-512F).\n", WIDE_BYTES);
        if (g->rust) emit(" * Compiling this path requires rustc 1.89 or later.\n");
        emit(" *\n");
    }
    if (g->algo == ALGO_XOR_FOLD) {
        if (g->fold.kind != FOLD_NONE) {
            emit(" * XOR folding starts at %u bytes on x86-64 with AVX2, SSSE3 and PCLMULQDQ.\n",
                 g->fold.cutoff);
            if (g->wide_fold.cutoff) {
                emit(g->wide_fold.sparse ?
                     " * With 512-bit CLMUL, switch from AVX2 to 512-bit XOR folding at %u bytes.\n" :
                     " * With 512-bit CLMUL, XOR folding starts at %u bytes instead.\n",
                     g->wide_fold.cutoff);
            } else if (g->wide_first) {
                emit(" * With 512-bit CLMUL, skip the mixed AVX2 loop and use clmul.\n");
            }
        }
        if (g->neon.cutoff) {
            emit(" * XOR folding starts at %u bytes on little-endian ARM64 with NEON and PMULL.\n",
                 g->neon.cutoff);
        } else if (g->fold.kind == FOLD_NONE) {
            emit(g->max_vector_bits == 128 ?
                 " * No XOR schedule selected at this vector width. Uses clmul.\n" :
                 " * No XOR schedule selected for this polynomial. Uses clmul.\n");
        }
        emit(" *\n");
    }
    if (g->rust) {
        if (uses_clmul(g)) {
            if (g->detect) {
                emit(" * Implement CpuDetect for Cpu in the including crate. Return 0 if unsure.\n"
                     " * Build tests through the client wrapper containing that implementation.\n"
                     " *\n");
            } else {
                emit(" * Rust selects acceleration at compile time. Enable pclmulqdq on x86-64\n"
                     " * or %s on ARM64. Otherwise use interleaved.\n",
                     arm_crc32(g) ? "aes and/or crc" : "aes");
                emit(" * On x86-64, ssse3 speeds up partial blocks%s.\n",
                     !m->refin && m->width > 8 ? " and byte reversal" : "");
                emit(" *\n");
            }
        }
        emit(" * Use calc(data) or pass the state from init() through update() or next()\n"
             " * and call finalize(state) once. All functions use core only.\n"
             " */\n\n");
        return;
    }
    emit(" * Usage, all at once:\n"
         " *   ${type} crc = ${name}_calc(data, len);\n"
         " *\n"
         " * or in pieces:\n"
         " *   ${type} crc = ${name}_init();\n"
         " *   crc = ${name}_update(crc, data1, len1);\n"
         " *   crc = ${name}_update(crc, data2, len2);\n"
         " *   crc = ${name}_final(crc);\n"
         " *\n"
         " * The values between ${name}_init() and ${name}_final() are internal state, not\n"
         " * CRC values. ${name}_next() adds a single byte.\n"
         " */\n\n");
}

void emit_include(const struct gen *g)
{
    if (g->stdout_mode) {
        /* Lets the concatenated output compile as a single file */
        emit("#ifndef ${NAME}_H\n#include \"${name}.h\"\n#endif\n");
    } else {
        emit("#include \"${name}.h\"\n");
    }
}
