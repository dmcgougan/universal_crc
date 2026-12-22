#include "emit.h"
#include "format.h"
#include "cpu.h"
#include "error.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

/* Deterministic pseudo-random bytes for the test data (splitmix64) */
static uint64_t random_next(uint64_t *state)
{
    uint64_t z = (*state += 0x9e3779b97f4a7c15);

    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9;
    z = (z ^ (z >> 27)) * 0x94d049bb133111eb;
    return z ^ (z >> 31);
}

#define TEST_OFFSETS 8
#define TEST_INTERLEAVED_LENGTHS(interleave) (4 * 8 * (interleave) + 9)
#define TEST_CLMUL_LENGTHS (5 * CLMUL_BLOCK_BYTES * CLMUL_BLOCKS)
#define TEST_MAX_INTERLEAVED TEST_INTERLEAVED_LENGTHS(MAX_INTERLEAVE)
#define TEST_MAX_LENGTHS (TEST_MAX_INTERLEAVED > TEST_CLMUL_LENGTHS ? \
                          TEST_MAX_INTERLEAVED : TEST_CLMUL_LENGTHS)

/*
 * The lengths tested: 0 to 72 bytes; for the interleaved algorithm, enough
 * for the alignment, three groups and a tail; for clmul, enough for three
 * rounds of blocks, remaining blocks and a tail, and the interleaved code
 */
static unsigned int test_lengths(const struct gen *g)
{
    unsigned int interleaved = TEST_INTERLEAVED_LENGTHS(g->interleave);
    unsigned int clmul = TEST_CLMUL_LENGTHS;

    switch (g->algo) {
    case ALGO_INTERLEAVED:
        return interleaved;
    case ALGO_XOR_FOLD:
    case ALGO_CLMUL:
        return interleaved > clmul ? interleaved : clmul;
    default:
        return 73;
    }
}

static void test_data(const struct model *m, uint8_t *data, unsigned int size)
{
    uint64_t state = m->width ^ m->poly * 3 ^ m->init * 5 ^ m->xorout * 7 ^
                     (uint64_t)m->refin << 62 ^ (uint64_t)m->refout << 63;
    unsigned int i;

    for (i = 0; i < size; i++) {
        data[i] = (uint8_t)random_next(&state);
    }
}

void emit_test_vectors(const struct gen *g)
{
    const struct model *m = &g->m;
    unsigned int lengths = test_lengths(g);
    unsigned int size = TEST_OFFSETS + lengths;
    uint8_t data[TEST_OFFSETS + TEST_MAX_LENGTHS];
    reg_t values[TEST_OFFSETS + TEST_MAX_LENGTHS];
    unsigned int digits = (m->width + 3) / 4;
    unsigned int i, off, len;

    test_data(m, data, size);
    for (i = 0; i < size; i++) {
        values[i] = data[i];
    }

    if (g->rust) {
        emit("#[rustfmt::skip]\nstatic DATA: [u8; %u] = [\n", size);
    } else {
        emit("static const uint8_t test_data[%u] = {\n", size);
    }
    emit_values(values, size, 2, false);
    if (g->rust) {
        emit("];\n\n#[rustfmt::skip]\nstatic EXPECTED: [[${type}; %u]; %u] = [\n", lengths, TEST_OFFSETS);
    } else {
        emit("};\n\n/* CRC of test_data[offset] to test_data[offset + length - 1] */\n");
        emit("static const ${type} expected[%u][%u] = {\n", TEST_OFFSETS, lengths);
    }
    for (off = 0; off < TEST_OFFSETS; off++) {
        for (len = 0; len < lengths; len++) {
            values[len] = crc_reference(m, data + off, len);
        }
        emit(g->rust ? "[\n" : "{\n");
        emit_values(values, lengths, digits, false);
        emit(g->rust ? "]%s\n" : "}%s\n", off + 1 < TEST_OFFSETS ? "," : "");
    }
    emit(g->rust ? "];\n\n" : "};\n\n");
}

/* Exercise the long-input kernel without embedding another large vector. */
void emit_fold_test(const struct gen *g)
{
    unsigned int cutoff = g->fold.cutoff;
    if (g->wide_fold.cutoff > cutoff) cutoff = g->wide_fold.cutoff;
    if (g->neon.cutoff > cutoff) cutoff = g->neon.cutoff;
    if (g->tune.arm_min > cutoff) cutoff = g->tune.arm_min;
    if (arm_crc32(g) && cutoff < g->tune.hybrid_min) cutoff = g->tune.hybrid_min;
    if (g->max_vector_bits == 512 && cutoff < WIDE_BYTES) cutoff = WIDE_BYTES;
    if (!cutoff) return;
    unsigned int len = cutoff + 519;
    uint8_t *data = malloc(len);
    if (!data) fail("out of memory");
    for (unsigned int i = 0; i < len; i++) {
        data[i] = (uint8_t)(i ^ (i >> 7));
    }
    const char *want = hex(crc_reference(&g->m, data, len), (g->m.width + 3) / 4);
    free(data);

    if (g->rust) {
        emit("#[test]\n"
             "fn long_input() {\n"
                 "let mut data = [0u8; %u];\n"
                 "for (i, b) in data.iter_mut().enumerate() {\n"
                     "*b = (i ^ (i >> 7)) as u8;\n"
                 "}\n"
                 "assert_eq!(calc(&data), %s);\n"
             "}\n\n", len, want);
    } else {
        /* Some 16-bit targets limit individual objects to PTRDIFF_MAX bytes. */
        emit("#if PTRDIFF_MAX >= %u\n"
             "static uint8_t data[%u];\n"
             "for (size_t i = 0; i < sizeof(data); i++) {\n"
                 "data[i] = (uint8_t)(i ^ (i >> 7));\n"
             "}\n"
             "test(${name}_calc(data, sizeof(data)) == %s, \"long input\", 0, sizeof(data));\n"
             "#endif\n\n", len, len, want);
    }
}

static void emit_fixed_check_c(const struct gen *g)
{
    unsigned int count = g->fixed.count;
    if (!count) return;

    emit("static void test_fixed(size_t n,\n"
         "                       ${type} (*fixed_step)(${type}, const void *),\n"
         "                       ${type} (*fixed_checksum)(const void *),\n"
         "                       ${type} want, ${type} fixed_prefixed)\n"
         "{\n");
    /* Select the largest requested size the target can store. */
    unsigned int n = g->fixed.sizes[--count];
    bool guarded = n > 32767;
    if (guarded) {
        const char *directive = "#if";
        while (n > 32767) {
            emit("%s PTRDIFF_MAX >= %u\n"
                 "static uint8_t fixed_sample[%u];\n", directive, n, n);
            directive = "#elif";
            n = count ? g->fixed.sizes[--count] : 1;
        }
        emit("#else\n");
    }
    emit(    "static uint8_t fixed_sample[%u];\n", n);
    if (guarded) {
        emit("#endif\n"
             "if (n > sizeof(fixed_sample)) return;\n");
    }
    emit(    "for (size_t i = 0; i < n; i++) {\n"
                 "fixed_sample[i] = (uint8_t)(0x5a ^ i ^ (i >> 7));\n"
             "}\n"
             "test(fixed_checksum(fixed_sample) == want, \"fixed calc\", 0, n);\n"
             "for (unsigned int i = 0; i < 2; i++) {\n"
                 "${type} fixed_seed = ${name}_init();\n"
                 "if (i) fixed_seed = ${name}_next(fixed_seed, 0xa5);\n"
                 "${type} fixed_state = fixed_step(fixed_seed, fixed_sample);\n"
                 "test(fixed_state == ${name}_update(fixed_seed, fixed_sample, n),\n"
                 "     \"fixed state\", i, n);\n"
                 "test(${name}_final(fixed_state) == (i ? fixed_prefixed : want),\n"
                 "     \"fixed update\", i, n);\n"
             "}\n"
         "}\n\n");
}

static void emit_fixed_check_rust(unsigned int size)
{
    emit("#[test]\n"
         "fn fixed_sizes() {\n"
             "static SAMPLE: [u8; %u] = {\n"
                 "let mut bytes = [0; %u];\n"
                 "let mut i = 0;\n"
                 "while i < bytes.len() {\n"
                     "bytes[i] = (0x5a ^ i ^ (i >> 7)) as u8;\n"
                     "i += 1;\n"
                 "}\n"
                 "bytes\n"
             "};\n\n"
             "fn check<const N: usize>(\n"
                 "\tstep: fn(${type}, &[u8; N]) -> ${type},\n"
                 "\tchecksum: fn(&[u8; N]) -> ${type},\n"
                 "\texpected: [${type}; 2],\n"
             ") {\n"
                 "let sample: &[u8; N] = SAMPLE[..N].try_into().unwrap();\n"
                 "assert_eq!(checksum(sample), expected[0]);\n"
                 "let seeds = [init(), next(init(), 0xa5)];\n"
                 "for (seed, want) in seeds.into_iter().zip(expected) {\n"
                     "let state = step(seed, sample);\n"
                     "assert_eq!(state, update(seed, sample));\n"
                     "assert_eq!(finalize(state), want);\n"
                 "}\n"
             "}\n\n", size, size);
}

/* Stream the sample once for both initial states and all requested sizes. */
void emit_fixed_test(const struct gen *g)
{
    if (!g->fixed.count) return;
    const struct model *m = &g->m;
    unsigned int digits = (m->width + 3) / 4;
    reg_t plain = m->init;
    reg_t prefixed = feed_bits(m, m->init, 0xa5, 8);
    unsigned int pos = 0;

    if (g->rust) emit_fixed_check_rust(g->fixed.sizes[g->fixed.count - 1]);
    for (unsigned int i = 0; i < g->fixed.count; i++) {
        unsigned int n = g->fixed.sizes[i];
        while (pos < n) {
            reg_t byte = (uint8_t)(0x5a ^ pos ^ (pos >> 7));
            if (m->refin) byte = reflect(byte, 8);
            plain = feed_bits(m, plain, byte, 8);
            prefixed = feed_bits(m, prefixed, byte, 8);
            pos++;
        }
        const char *a = hex(crc_reference_final(m, plain), digits);
        const char *b = hex(crc_reference_final(m, prefixed), digits);
        if (g->rust) {
            emit(    "let expected = [%s, %s];\n"
                     "check(update_%u, calc_%u, expected);\n", a, b, n, n);
        } else {
            emit("test_fixed(%u, ${name}_update_%u, ${name}_calc_%u,\n"
                 "           %s, %s);\n", n, n, n, a, b);
        }
    }
    emit(g->rust ? "}\n\n" : "\n");
}

void emit_test(const struct gen *g)
{
    const struct model *m = &g->m;
    unsigned int lengths = test_lengths(g);
    unsigned int digits = (m->width + 3) / 4;

    emit("/*\n * ${name}_test.c - checks ${name}.c against the reference implementation\n"
         " * in universal_crc\n");
    if (!g->stdout_mode) {
        emit(" *\n");
        emit_notice();
    }
    emit(" */\n\n");
    emit("#include <stdio.h>\n\n");
    emit_include(g);
    emit("\n");

    emit_test_vectors(g);

    emit("static int errors;\n\n"
         "static void test(int ok, const char *what, size_t offset, size_t length)\n"
         "{\n"
             "if (!ok && errors++ < 10) {\n"
                 "printf(\"FAIL: %%s, offset %%u, length %%u\\n\",\n"
                 "       what, (unsigned int)offset, (unsigned int)length);\n"
             "}\n"
         "}\n\n");

    emit_fixed_check_c(g);
    emit("int main(void)\n"
         "{\n");
    emit_fold_test(g);
    emit_fixed_test(g);
    emit(    "test(${name}_calc(\"123456789\", 9) == %s, \"check value\", 0, 9);\n\n"
             "for (size_t offset = 0; offset < %u; offset++) {\n"
                 "for (size_t length = 0; length < %u; length++) {\n"
                     "const uint8_t *p = test_data + offset;\n"
                     "${type} want = expected[offset][length];\n"
                     "${type} crc;\n\n"
                     "test(${name}_calc(p, length) == want, \"calc\", offset, length);\n\n"
                     "crc = ${name}_init();\n"
                     "for (size_t i = 0; i < length; i++) {\n"
                         "crc = ${name}_next(crc, p[i]);\n"
                     "}\n"
                     "test(${name}_final(crc) == want, \"next\", offset, length);\n\n",
         hex(crc_check(m), digits), TEST_OFFSETS, lengths);
    if (g->combine) {
        emit(            "size_t split = length / 2;\n"
                         "${type} a = ${name}_calc(p, split);\n"
                         "${type} b = ${name}_calc(p + split, length - split);\n"
                         "test(${name}_combine(a, b, length - split) == want, \"combine\", offset, length);\n\n");
    }
    emit(            "for (size_t cut = 0; cut <= length; cut++) {\n"
                         "crc = ${name}_update(${name}_init(), p, cut);\n"
                         "crc = ${name}_update(crc, p + cut, length - cut);\n"
                         "test(${name}_final(crc) == want, \"update in two parts\",\n"
                         "     offset, length);\n"
                     "}\n"
                 "}\n"
             "}\n\n"
             "printf(errors ? \"FAIL\\n\" : \"OK\\n\");\n"
             "return errors ? 1 : 0;\n"
         "}\n");
}
