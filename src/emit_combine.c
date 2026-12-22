#include "emit.h"
#include "format.h"
#include "polynomial.h"
#include "rust_target.h"

#include <inttypes.h>

static void emit_combine_powers(const struct gen *g)
{
    reg_t powers[64];

    combine_powers(&g->m, powers);
    if (g->rust) {
        emit("// x^(8 * 2^i) modulo the CRC polynomial.\n"
             "#[rustfmt::skip]\n"
             "static POWERS: [${type}; 64] = [\n");
    } else {
        emit("/* x^(8 * 2^i) modulo the CRC polynomial */\n"
             "static const uint%u_t powers[64] = {\n", g->tbits);
    }
    emit_values(powers, 64, g->tbits / 4, false);
    emit(g->rust ? "];\n\n" : "};\n\n");
}

/*
 * Split the carry-less product at degree width into L + x^width H.
 * The one-word CRC of H from zero supplies the second term modulo P.
 * Align the split on the 64-bit lane boundary. In reflected order the
 * product has width - 1 high-degree bits first, hence the extra shift.
 */
void emit_combine_clmul(const struct gen *g)
{
    bool ref = g->m.refout;
    unsigned int shift = 64 - g->m.width;
    const char *align = shift ? str(" << %u", shift) : "";
    const char *unshift = shift ? str(" >> %u", shift) : "";

    if (g->rust) {
        if (g->detect) {
            emit(RUST_MUL_TARGET
                 "unsafe fn advance_fast(mut crc: ${type}, mut len: u64) -> ${type} {\n");
        } else {
            emit(RUST_CLMUL
                 "fn advance_crc(mut crc: ${type}, mut len: u64) -> ${type} {\n");
        }
        emit_combine_powers(g);
        emit(    "while len != 0 {\n"
                     "let k = POWERS[len.trailing_zeros() as usize];\n"
                     "let product = mul::<0>(crc as u128, k as u128)%s;\n",
             ref ? str(" << %u", shift + 1) : align);
        if (ref) {
            emit(        "crc = ((product >> 64) as u64 ^ reduce(product << 64, true)) as ${type};\n");
        } else if (!shift) {
            emit(        "crc = product as u64 ^ reduce(product >> 64, true);\n");
        } else {
            emit(        "crc = ((product as u64 ^ reduce(product >> 64, true))%s) as ${type};\n",
                 unshift);
        }
        emit(        "len &= len - 1;\n"
                 "}\n"
                 "crc\n"
             "}\n");
        if (!g->detect) emit("\n");
        return;
    }

    emit("#ifdef ${NAME}_CLMUL\n"
         "${NAME}_CLMUL_TARGET static uint64_t ${name}_advance_crc(uint64_t crc, uint64_t len)\n"
         "{\n");
    emit_combine_powers(g);
    emit(    "while (len) {\n"
                 "uint64_t k = powers[__builtin_ctzll(len)];\n"
                 "uint64_t x = crc%s;\n", align);
    emit("#if defined(__aarch64__)\n"
                 "poly128_t product = vmull_p64(x, k);\n"
                 "uint64_t lo = (uint64_t)product;\n"
                 "uint64_t hi = (uint64_t)(product >> 64);\n"
         "#else\n"
                 "__m128i product = _mm_clmulepi64_si128(${name}_v128_make(0, x),\n"
                 "                                      ${name}_v128_make(0, k), 0);\n"
                 "uint64_t lo = (uint64_t)_mm_cvtsi128_si64(product);\n"
                 "uint64_t hi = (uint64_t)_mm_cvtsi128_si64(_mm_srli_si128(product, 8));\n"
         "#endif\n\n");
    if (ref) {
        emit(    "crc = ((hi << 1) | (lo >> 63)) ^ ${name}_reduce(${name}_v128_make(lo << 1, 0), 1);\n");
    } else {
        emit(    "crc = (lo ^ ${name}_reduce(${name}_v128_make(0, hi), 1))%s;\n", unshift);
    }
    emit(        "len &= len - 1;\n"
             "}\n"
             "return crc;\n"
         "}\n"
         "#endif\n\n");
}

void emit_combine(const struct gen *g)
{
    const struct model *m = &g->m;
    bool ref = m->refout;
    reg_t top = (reg_t)1 << (m->width - 1);
    reg_t k = xpow_mod(m, 8);
    reg_t empty = crc_reference(m, NULL, 0);
    const char *high = rconst(g, top);
    const char *poly = rconst(g, ref ? reflect(m->poly, m->width) : m->poly);
    const char *first = rconst(g, ref ? reflect(k, m->width) : k);
    const char *delta = empty ? str("a ^ %s", rconst(g, empty)) : "a";
    const char *mask = rconst(g, width_mask(m->width));

    emit("\n");
    if (combine_clmul(g) && !(g->rust && g->detect)) emit_combine_clmul(g);
    if (g->rust) {
        if (combine_clmul(g)) emit(g->detect ? RUST_PORTABLE : RUST_NO_CLMUL);
        emit("fn %s(mut crc: ${type}, mut len: u64) -> ${type} {\n",
             g->detect && combine_clmul(g) ? "advance_soft" : "advance_crc");
        emit(    "fn multiply(mut x: ${type}, y: ${type}) -> ${type} {\n"
                     "let mut product = 0;\n"
                     "for i in 0..%u {\n"
                         "if y & (%s %s i) != 0 {\n"
                             "product ^= x;\n"
                         "}\n"
                         "let carry = x & %s != 0;\n",
             m->width, ref ? high : "1", ref ? ">>" : "<<", ref ? "1" : high);
        if (ref || !g->shift) {
            emit(        "x %s= 1;\n", ref ? ">>" : "<<");
        } else {
            emit(        "x = (x << 1) & %s;\n", mask);
        }
        emit(            "if carry {\n"
                             "x ^= %s;\n"
                         "}\n"
                     "}\n"
                     "product\n"
                 "}\n\n"
                 "let mut k = %s;\n"
                 "while len != 0 {\n"
                     "if len & 1 != 0 {\n"
                         "crc = multiply(crc, k);\n"
                     "}\n"
                     "len >>= 1;\n"
                     "if len != 0 {\n"
                         "k = multiply(k, k);\n"
                     "}\n"
                 "}\n"
                 "crc\n"
             "}\n\n"
             "/// CRC of A followed by B, given their final CRCs and the byte length of B.\n"
             "pub fn combine(a: ${type}, b: ${type}, len_b: u64) -> ${type} {\n"
                 "advance_crc(%s, len_b) ^ b\n"
             "}\n", poly, first, delta);
    } else {
        emit("/* Multiply modulo the CRC polynomial in output bit order. */\n"
             "static uint64_t ${name}_multiply(uint64_t x, uint64_t y)\n"
             "{\n"
                 "uint64_t product = 0;\n\n"
                 "for (unsigned int i = 0; i < %u; i++) {\n"
                     "if (y & ((uint64_t)%s %s i)) product ^= x;\n"
                     "uint64_t carry = x & %s;\n",
             m->width, ref ? high : "1", ref ? ">>" : "<<", ref ? "1" : high);
        if (ref || m->width == 64) {
            emit(    "x %s= 1;\n", ref ? ">>" : "<<");
        } else {
            emit(    "x = (x << 1) & %s;\n", mask);
        }
        emit(        "if (carry) x ^= %s;\n"
                 "}\n"
                 "return product;\n"
             "}\n\n"
             "${type} ${name}_combine(${type} a, ${type} b, uint64_t len_b)\n"
             "{\n"
                 "uint64_t crc = %s;\n"
                 "uint64_t k = %s;\n\n", poly, g->custom_type ? str("(uint64_t)(%s)", delta) : delta, first);
        if (combine_clmul(g)) {
            emit("#ifdef ${NAME}_CLMUL\n"
                     "if (%s) {\n"
                         "return (${type})${name}_advance_crc(crc, len_b) ^ b;\n"
                     "}\n"
                 "#endif\n", str(g->detect ?
                 "len_b && ((${name}_cpu_known & ${NAME}_CPU_REQUIRED) || (${name}_cpu_features() & ${NAME}_CPU_REQUIRED))" :
                 "${name}_have_clmul()"));
        }
        emit(    "while (len_b) {\n"
                     "if (len_b & 1) crc = ${name}_multiply(crc, k);\n"
                     "len_b >>= 1;\n"
                     "if (len_b) k = ${name}_multiply(k, k);\n"
                 "}\n"
                 "return (${type})crc ^ b;\n"
             "}\n");
    }
}
