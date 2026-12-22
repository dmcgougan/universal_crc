#include "emit.h"
#include "format.h"
#include "xor_shift.h"

/* Evaluate a polynomial in the shift operator with the chosen sequence of XORs. */
static const char *emit_shift_chain(const struct shift_chain *chain, const char *input,
                                    const char *type, char prefix, const char *op,
                                    unsigned int scale)
{
    const char *last = input;
    for (unsigned int i = 0; i < chain->count; i++) {
        struct shift_step s = chain->steps[i];
        const char *left = s.left ? str("%c%u", prefix, s.left) : input;
        const char *source = s.source ? str("%c%u", prefix, s.source) : input;
        const char *next = str("%c%u", prefix, i + 1);
        emit("%s %s = %s ^ (%s %s %u);\n", type, next, left, source, op, scale * s.distance);
        last = next;
    }
    return chain->padding ? str("%s %s %u", last, op, scale * chain->padding) : last;
}

static void emit_shift_body(const struct gen *g, const struct shift_plan *plan, bool square)
{
    bool right = g->m.refin;
    const char *type = g->rust ? "let" : square ? "uint64_t" : "uint32_t";
    unsigned int scale = square ? 2 : 1;

    emit(g->rust ? "// Divide by the polynomial.\n" : "/* Divide by the polynomial. */\n");
    const char *q = emit_shift_chain(&plan->quotient, "x", type, 'q', right ? "<<" : ">>", scale);
    if (g->tbits == 64) {
        if (g->rust) {
            emit(right ? "let word = (%s as u64) << 32;\n" : "let word = %s as u64;\n", q);
        } else {
            emit("uint64_t word = (uint64_t)%s%s;\n", q, right ? " << 32" : "");
            type = "uint64_t";
        }
        q = "word";
    }
    emit(g->rust ? "// Multiply the quotient by the lower coefficients.\n" :
                   "/* Multiply the quotient by the lower coefficients. */\n");
    const char *r = emit_shift_chain(&plan->remainder, q, type, 'r', right ? ">>" : "<<", scale);
    emit(g->rust ? "%s\n" : "return %s;\n", r);
}

void emit_shift_reducer(const struct gen *g)
{
    bool wide = g->tbits == 64;
    if (g->rust) {
        emit("// Reduce four bytes in input order without a lookup table.\n"
             "#[inline]\n"
             "const fn reduce32(%s: u32) -> %s {\n",
             g->m.poly ? "x" : "_x", wide ? "u64" : "u32");
    } else {
        emit("/* Reduce four bytes in input order without a lookup table. */\n"
             "static inline %s ${name}_reduce32(uint32_t x)\n{\n", wide ? "uint64_t" : "uint32_t");
    }
    if (g->m.poly) emit_shift_body(g, &g->shifts.standard, false);
    else emit(g->rust ? "0\n" : "(void)x;\nreturn 0;\n");
    emit("}\n\n");
}

#define SHIFT_64 "#if defined(UINTPTR_MAX) && UINTPTR_MAX == UINT64_MAX\n"
#define RUST_SHIFT_64 "#[cfg(target_pointer_width = \"64\")]\n"
#define RUST_SHIFT_FALLBACK "#[cfg(not(target_pointer_width = \"64\"))]\n"

/*
 * Squaring M over GF(2) gives M(x^2). Double every shift, including
 * alignment, to run the same reducer on both bit parities at once.
 */
void emit_shift_bulk(const struct gen *g)
{
    if (!g->m.poly || g->m.width > 32) return;
    for (unsigned int bits = 64; bits >= 32; bits -= 32) {
        if (bits == 32 && !g->shifts.lift) break;
        const char *what = bits == 64 ? "the square of a multiple" : "a multiple";
        if (g->rust) {
            emit(bits == 64 ? RUST_SHIFT_64 : RUST_SHIFT_FALLBACK);
            emit("// Reduce modulo %s of the CRC polynomial.\n"
                 "#[inline]\n"
                 "fn reduce_bulk(x: u%u) -> u%u {\n", what, bits, bits);
        } else {
            emit(bits == 64 ? SHIFT_64 : "#else\n");
            emit("/* Reduce modulo %s of the CRC polynomial. */\n"
                 "static inline uint%u_t ${name}_reduce_bulk(uint%u_t x)\n{\n", what, bits, bits);
        }
        emit_shift_body(g, &g->shifts.bulk, bits == 64);
        emit(g->rust ? "}\n\n" : "}\n");
    }
    if (!g->rust) emit("#endif\n\n");
}

/*
 * Use a 32-bit register for narrow CRCs, with the input end aligned to
 * the edge. For a partial word, feed leading zeros to the reducer and
 * leave the unconsumed portion of the register in c.
 */
static void emit_shift_state(const struct gen *g)
{
    unsigned int bits = g->tbits == 64 ? 64 : 32;
    unsigned int shift = g->m.refin ? 0 : bits - g->tbits;
    if (g->rust) {
        if (shift) emit("let mut c = (crc as u32) << %u;\n", shift);
        else emit("let mut c = %s;\n", g->tbits < 32 ? "crc as u32" : "crc");
    } else {
        const char *convert = shift || g->custom_type ? str("(uint%u_t)", bits) : "";
        emit("uint%u_t c = %scrc%s;\n", bits, convert, shift ? str(" << %u", shift) : "");
    }
}

static void emit_shift_result(const struct gen *g)
{
    unsigned int shift = !g->m.refin && g->tbits < 32 ? 32 - g->tbits : 0;
    const char *result = shift ? str("(c >> %u)", shift) : "c";
    if (g->rust) emit(g->tbits < 32 ? "%s as ${type}\n" : "%s\n", result);
    else emit(g->tbits < 32 ? "return (${type})%s;\n" : "return %s;\n", result);
}

static const char *shift_byte(const struct gen *g)
{
    if (g->m.refin) {
        const char *low = g->tbits != 64 ? "c" : g->rust ? "c as u32" : "(uint32_t)c";
        return str("(%s ^ %s) << 24", low, g->rust ? "byte as u32" : "byte");
    }
    const char *high = g->tbits != 64 ? "(c >> 24)" :
                       g->rust ? "(c >> 56) as u32" : "(uint32_t)(c >> 56)";
    return str("%s ^ %s", high, g->rust ? "byte as u32" : "byte");
}

void emit_shift_next(const struct gen *g)
{
    emit_shift_state(g);
    emit(g->rust ? "let x = %s;\n" : "uint32_t x = %s;\n", shift_byte(g));
    emit(g->rust ? "c = (c %s 8) ^ reduce32(x);\n" :
                   "c = (c %s 8) ^ ${name}_reduce32(x);\n", g->m.refin ? ">>" : "<<");
    emit_shift_result(g);
}

/*
 * Leave eight bytes. The first word drains the other half of the 64-bit
 * state into c. The next ordinary reduction restores the aligned CRC
 * because multiplying by x^32 cancels any multiple of P modulo P*x^(32-w).
 */
static void emit_squared_loop(const struct gen *g)
{
    bool right = g->m.refin;
    if (g->rust) {
        const char *order = right ? "le" : "be";
        emit(RUST_SHIFT_64
             "if rest.len() >= 16 {\n"
                 "let mut s = %s;\n"
                 "while rest.len() >= 16 {\n"
                     "let word = u64::from_%s_bytes(rest[..8].try_into().unwrap());\n"
                     "s = reduce_bulk(s ^ word);\n"
                     "rest = &rest[8..];\n"
                 "}\n"
                 "// Merge the two halves before the last full word.\n"
                 "let word = u32::from_%s_bytes(rest[..4].try_into().unwrap());\n"
                 "c = reduce32(word ^ %s) ^ %s;\n"
                 "rest = &rest[4..];\n"
             "}\n", right ? "c as u64" : "(c as u64) << 32", order, order,
             right ? "s as u32" : "(s >> 32) as u32", right ? "(s >> 32) as u32" : "s as u32");
    } else {
        emit("if (len >= 16) {\n"
                 "uint64_t s = (uint64_t)c%s;\n"
                 "do {\n"
                     "uint64_t word = (uint64_t)${name}_load32(%s) << 32 | ${name}_load32(%s);\n"
                     "s = ${name}_reduce_bulk(s ^ word);\n"
                     "p += 8;\n"
                     "len -= 8;\n"
                 "} while (len >= 16);\n"
                 "/* Merge the two halves before the last full word. */\n"
                 "c = ${name}_reduce32(${name}_load32(p) ^ (uint32_t)%s) ^ (uint32_t)%s;\n"
                 "p += 4;\n"
                 "len -= 4;\n"
             "}\n", right ? "" : " << 32", right ? "p + 4" : "p", right ? "p" : "p + 4",
             right ? "s" : "(s >> 32)", right ? "(s >> 32)" : "s");
    }
}

static void emit_shift_tail(const struct gen *g)
{
    const char *op = g->m.refin ? ">>" : "<<";
    emit("/* Pack the tail at the end of a zero-filled word. */\n"
         "x = 0;\n"
         "do {\n"
             "uint8_t byte = *p++;\n"
             "x = (x %s 8) ^ (%s);\n"
             "c %s= 8;\n"
         "} while (--len);\n", op, shift_byte(g), op);
}

static void emit_lifted_loop(const struct gen *g)
{
    if (g->rust) {
        emit(RUST_SHIFT_FALLBACK
             "while rest.len() >= 8 {\n"
                 "let word = u32::from_%s_bytes(rest[..4].try_into().unwrap());\n"
                 "c = reduce_bulk(c ^ word);\n"
                 "rest = &rest[4..];\n"
             "}\n", g->m.refin ? "le" : "be");
    } else {
        emit("while (len >= 8) {\n"
                 "c = ${name}_reduce_bulk(c ^ ${name}_load32(p));\n"
                 "p += 4;\n"
                 "len -= 4;\n"
             "}\n"
             "/* The last word restores the ordinary CRC register. */\n"
             "if (len >= 4) {\n"
                 "c = ${name}_reduce32(c ^ ${name}_load32(p));\n"
                 "p += 4;\n"
                 "len -= 4;\n"
             "}\n"
             "if (len) {\n"
                 "uint32_t x;\n");
        emit_shift_tail(g);
        emit(    "c ^= ${name}_reduce32(x);\n"
             "}\n");
    }
}

void emit_shift_update(const struct gen *g)
{
    bool right = g->m.refin;
    const char *op = right ? ">>" : "<<";
    const char *word = g->tbits != 64 ? "c" :
                       g->rust ? (right ? "c as u32" : "(c >> 32) as u32") :
                                 (right ? "(uint32_t)c" : "(uint32_t)(c >> 32)");
    const char *advance = g->tbits == 64 ? str("c %s= 32;", op) : "c = 0;";

    emit_shift_state(g);
    if (g->rust) emit("let mut rest = data;\n");
    if (g->m.poly && g->m.width <= 32) {
        if (!g->rust) emit(SHIFT_64);
        emit_squared_loop(g);
        if (!g->rust && !g->shifts.lift) emit("#endif\n");
    }
    if (g->rust) {
        if (g->shifts.lift) emit_lifted_loop(g);
        emit("while !rest.is_empty() {\n"
                 "let mut x;\n"
                 "if let &[b0, b1, b2, b3, ref tail @ ..] = rest {\n"
                     "x = u32::from_%s_bytes([b0, b1, b2, b3]) ^ %s;\n"
                     "%s\n"
                     "rest = tail;\n"
                 "} else {\n"
                     "// Pack the tail at the end of a zero-filled word.\n"
                     "x = 0;\n"
                     "while let Some((&byte, more)) = rest.split_first() {\n"
                         "x = (x %s 8) ^ (%s);\n"
                         "c %s= 8;\n"
                         "rest = more;\n"
                     "}\n"
                 "}\n"
                 "c ^= reduce32(x);\n"
             "}\n", right ? "le" : "be", word, advance, op, shift_byte(g), op);
    } else {
        emit("while (len) {\n"
                 "uint32_t x;\n"
                 "if (len >= 4) {\n"
                     "x = ${name}_load32(p) ^ %s;\n"
                     "%s\n"
                     "p += 4;\n"
                     "len -= 4;\n"
                 "} else {\n", word, advance);
        emit_shift_tail(g);
        emit(    "}\n"
                 "c ^= ${name}_reduce32(x);\n"
             "}\n");
        if (g->shifts.lift) {
            emit("#else\n");
            emit_lifted_loop(g);
            emit("#endif\n");
        }
    }
    emit_shift_result(g);
}

/* Exactly one complete word, with no tail or alignment requirement. */
void emit_shift_four(const struct gen *g)
{
    bool right = g->m.refin;
    emit_shift_state(g);
    if (g->rust) {
        emit("let word = u32::from_%s_bytes(*data);\n", right ? "le" : "be");
    } else {
        emit("uint32_t word = %s;\n", right ?
             "(uint32_t)p[0] | (uint32_t)p[1] << 8 |\n\t(uint32_t)p[2] << 16 | (uint32_t)p[3] << 24" :
             "(uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |\n\t(uint32_t)p[2] << 8 | (uint32_t)p[3]");
    }
    if (g->tbits == 64) {
        const char *seed = g->rust ? (right ? "c as u32" : "(c >> 32) as u32") :
                                     (right ? "(uint32_t)c" : "(uint32_t)(c >> 32)");
        emit(g->rust ? "c = (c %s 32) ^ reduce32(word ^ %s);\n" :
                       "c = (c %s 32) ^ ${name}_reduce32(word ^ %s);\n",
             right ? ">>" : "<<", seed);
    } else {
        emit(g->rust ? "c = reduce32(word ^ c);\n" : "c = ${name}_reduce32(word ^ c);\n");
    }
    emit_shift_result(g);
}
