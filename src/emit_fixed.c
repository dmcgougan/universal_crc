#include "emit.h"
#include "format.h"

/* In single-file output Clang warns about unused inline definitions. */
static void emit_fixed_inline(const struct gen *g)
{
    if (g->stdout_mode) {
        emit("#if defined(__GNUC__) || defined(__clang__)\n"
             "__attribute__((unused))\n"
             "#endif\n");
    }
    emit("static inline ");
}

/*
 * For part of a word each byte needs only one lookup. Any register bytes
 * beyond the input pass through as a shift, without a lookup.
 */
static void emit_fixed_slices(const struct gen *g, unsigned int n)
{
    bool right = g->m.refin;
    const char *expr = NULL;

    if (g->rust) emit("let seed = crc.to_%s_bytes();\n", right ? "le" : "be");
    if (8 * n < g->tbits) {
        if (g->rust) expr = str("(crc %s %u)", right ? ">>" : "<<", 8 * n);
        else expr = right ? str("(crc >> %u)", 8 * n) : crc_shl(g, 8 * n);
    }
    for (unsigned int i = 0; i < n; i++) {
        unsigned int part = n - 1 - i;
        bool seeded = i < g->tbits / 8;
        const char *term;
        if (g->rust) {
            const char *byte = seeded ? str("(data[%u] ^ seed[%u])", i, i) : str("data[%u]", i);
            term = part ? str("TABLE[%u + %s as usize]", 256 * part, byte) :
                          str("TABLE[%s as usize]", byte);
        } else {
            const char *byte = seeded ?
                str("p[%u] ^ (%s)", i, register_byte(g, "crc", g->tbits, i)) : str("p[%u]", i);
            term = lookup(part, byte);
        }
        if (!expr) expr = term;
        else if (g->rust) expr = str(n == 2 ? "%s ^ %s" : "%s\n\t^ %s", expr, term);
        else expr = str("%s ^\n\t%s", expr, term);
    }
    if (g->rust) emit("%s\n", expr);
    else emit("return %s;\n", cast(g, expr));
}

static void emit_fixed_short(const struct gen *g, unsigned int n, unsigned int tail)
{
    if (!g->rust) emit("const uint8_t *p = (const uint8_t *)data;\n");
    if (n > 1 && (g->algo == ALGO_INTERLEAVED || g->algo == ALGO_WORD)) {
        if (n > tail) {
            unsigned int head = n - tail;
            if (g->rust) {
                emit("let crc = update(crc, &data[..%u]);\n"
                     "let data = &data[%u..];\n", head, head);
            } else {
                emit("crc = ${name}_update(crc, p, %u);\n"
                     "p += %u;\n", head, head);
            }
        }
        emit_fixed_slices(g, tail);
    } else if (n == 4 && g->algo == ALGO_XOR_SHIFT) {
        emit_shift_four(g);
    } else {
        const char *expr = "crc";
        for (unsigned int i = 0; i < n; i++) {
            expr = str(g->rust ? "next(%s, data[%u])" : "${name}_next(%s, p[%u])", expr, i);
        }
        emit(g->rust ? "%s\n" : "return %s;\n", expr);
    }
}

void emit_fixed_header(const struct gen *g)
{
    if (!g->fixed.count) return;
    emit("/*\n"
         " * Both update_N and calc_N read exactly N bytes from data.\n"
         " * Passing a shorter buffer causes undefined behavior.\n"
         " */\n");
    for (unsigned int i = 0; i < g->fixed.count; i++) {
        unsigned int n = g->fixed.sizes[i];
        unsigned int tail = fixed_tail(g, n);
        bool fast = fixed_clmul(g, n);
        bool arm_only = !fast && fixed_arm_crc(g, n);

        emit("/* Add exactly %u readable byte%s. */\n", n, n == 1 ? "" : "s");
        if (arm_only) emit("#ifdef __AARCH64EL__\n");
        if (fast || arm_only) {
            emit("${type} ${name}_update_%u(${type} crc, const void *data);\n\n", n);
        }
        if (!fast) {
            if (arm_only) emit("#else\n");
            emit_fixed_inline(g);
            emit("${type} ${name}_update_%u(${type} crc, const void *data)\n"
                 "{\n", n);
            if (tail) emit_fixed_short(g, n, tail);
            else emit(    "return ${name}_update(crc, data, %u);\n", n);
            emit("}\n\n");
        }
        if (arm_only) emit("#endif\n");
        emit("/* Calculate the CRC of exactly %u byte%s. */\n", n, n == 1 ? "" : "s");
        emit_fixed_inline(g);
        emit("${type} ${name}_calc_%u(const void *data)\n"
             "{\n", n);
        if (arm_only) emit("#ifdef __AARCH64EL__\n");
        if (fast || tail || arm_only) {
            emit(    "return ${name}_final(${name}_update_%u(${name}_init(), data));\n", n);
        }
        if (!fast && !tail) {
            if (arm_only) emit("#else\n");
            emit(    "return ${name}_calc(data, %u);\n", n);
        }
        if (arm_only) emit("#endif\n");
        emit("}\n\n");
    }
}

void emit_fixed_source(const struct gen *g)
{
    for (unsigned int i = 0; i < g->fixed.count; i++) {
        unsigned int n = g->fixed.sizes[i];
        if (fixed_arm_crc(g, n) || fixed_clmul(g, n)) emit_c_fixed_clmul(g, n);
    }
}

void emit_fixed_rust(const struct gen *g)
{
    for (unsigned int i = 0; i < g->fixed.count; i++) {
        unsigned int n = g->fixed.sizes[i];
        unsigned int tail = fixed_tail(g, n);
        bool fast = fixed_clmul(g, n);

        if (fast) {
            struct fixed_plan plan = plan_fixed(g, n);
            emit_rust_fixed(g, &plan);
        }
        emit("\n/// Add exactly %u byte%s to the running state.\n"
             "#[allow(dead_code)]\n"
             "#[inline]\n"
             "pub fn update_%u(crc: ${type}, data: &[u8; %u]) -> ${type} {\n", n, n == 1 ? "" : "s", n, n);
        if (fast) emit(    "fixed_%u(crc, data)\n", n);
        else if (tail) emit_fixed_short(g, n, tail);
        else emit(    "update(crc, data)\n");
        emit("}\n\n"
             "/// Calculate the CRC of exactly %u byte%s.\n"
             "#[allow(dead_code)]\n"
             "#[inline]\n"
             "pub fn calc_%u(data: &[u8; %u]) -> ${type} {\n", n, n == 1 ? "" : "s", n, n);
        /*
         * With compile-time dispatch and no partial block, Rust can fold
         * the initial state into the first load in the ordinary calc.
         * The late seed still shortens the dependency chain for update.
         */
        if (tail || (fast && (g->detect || n % 16))) emit(    "finalize(update_%u(init(), data))\n", n);
        else emit(    "calc(data)\n");
        emit("}\n");
    }
}
