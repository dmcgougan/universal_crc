#include "gen.h"
#include "error.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

const struct algorithm algorithms[] = {
    { "bitwise", ALGO_BITWISE, "1 bit at a time, no table" },
    { "nibble", ALGO_NIBBLE, "4 bits at a time, 16-entry table" },
    { "xor-shift", ALGO_XOR_SHIFT, "4 or 8 bytes at a time, shifts and XORs, no table" },
    { "byte", ALGO_BYTE, "8 bits at a time, 256-entry table" },
    { "word", ALGO_WORD, "32 bits at a time, four lookups in a 1024-entry table" },
    { "interleaved", ALGO_INTERLEAVED,
      "64 bits at a time, several CRCs at once, 4096-entry table" },
    { "clmul", ALGO_CLMUL,
      "carry-less multiplication on x86-64 and ARM64, else interleaved" },
    { "xor-fold", ALGO_XOR_FOLD,
      "AVX2, AVX-512 or NEON XOR folding for selected polynomials, else clmul" },
};

const size_t algorithm_count = sizeof(algorithms) / sizeof(algorithms[0]);

bool uses_clmul(const struct gen *g)
{
    return g->algo == ALGO_CLMUL || g->algo == ALGO_XOR_FOLD;
}

reg_t init_register(const struct gen *g)
{
    const struct model *m = &g->m;

    return m->refin ? reflect(m->init, m->width) : m->init << g->shift;
}

/*
 * A and the empty message enter B with different states. Their difference
 * advances through B as if its bytes were zero. In final CRC coordinates,
 * this is multiplication by x^(8 * len_b) in the output bit order.
 * The existing Barrett reducer operates in input order.
 */
bool combine_clmul(const struct gen *g)
{
    return g->combine && uses_clmul(g) && g->m.refin == g->m.refout && g->m.width > 1;
}

/*
 * The bits a standard unsigned integer type has at least, 0 for a standard
 * signed type, or -1 for a type that is not known, such as a typedef
 */
static int type_bits(const char *type)
{
    static const struct {
        const char *name;
        int bits;
    } types[] = {
        { "unsigned char", 8 }, { "unsigned short", 16 }, { "unsigned short int", 16 },
        { "unsigned", 16 }, { "unsigned int", 16 }, { "unsigned long", 32 },
        { "unsigned long int", 32 }, { "unsigned long long", 64 },
        { "unsigned long long int", 64 }, { "uintmax_t", 64 },
        { "char", 0 }, { "signed char", 0 }, { "short", 0 }, { "short int", 0 },
        { "signed short", 0 }, { "signed short int", 0 }, { "int", 0 }, { "signed", 0 },
        { "signed int", 0 }, { "long", 0 }, { "long int", 0 }, { "signed long", 0 },
        { "signed long int", 0 }, { "long long", 0 }, { "long long int", 0 },
        { "signed long long", 0 }, { "signed long long int", 0 }, { "intmax_t", 0 },
    };
    /* <stdint.h> types: [u]intN_t, [u]int_leastN_t and [u]int_fastN_t */
    static const char *prefixes[] = {
        "uint_least", "uint_fast", "uint", "int_least", "int_fast", "int"
    };
    size_t i;

    for (i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        if (!strcmp(type, types[i].name)) {
            return types[i].bits;
        }
    }
    for (i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
        size_t len = strlen(prefixes[i]);

        if (!strncmp(type, prefixes[i], len)) {
            const char *n = type + len;
            int bits = !strcmp(n, "8_t") ? 8 : !strcmp(n, "16_t") ? 16 :
                       !strcmp(n, "32_t") ? 32 : !strcmp(n, "64_t") ? 64 : -1;

            if (bits > 0) {
                return type[0] == 'u' ? bits : 0;
            }
        }
    }
    return -1;
}

/* Refuses a --crc-type or --table-type that cannot hold the register */
static void check_type(const char *option, const char *type, unsigned int bits)
{
    int b = type ? type_bits(type) : -1;

    if (b == 0) {
        usage_error("%s must be an unsigned type: '%s'", option, type);
    }
    if (b > 0 && (unsigned int)b < bits) {
        usage_error("%s=%s is too narrow: this CRC needs a type of at least %u bits",
                    option, type, bits);
    }
}

void init_gen(struct gen *g, struct model model, const struct settings *o)
{
    size_t i;

    if (!o->name || strlen(o->name) > MAX_NAME_LENGTH || o->interleave > MAX_INTERLEAVE) {
        fail("internal error: invalid generator settings");
    }
    memset(g, 0, sizeof(*g));
    if (o->fixed.count > MAX_FIXED_SIZES) fail("internal error: too many fixed sizes");
    for (i = 0; i < o->fixed.count; i++) {
        unsigned int n = o->fixed.sizes[i];
        if (!n || n > MAX_FIXED_SIZE || (i && n <= o->fixed.sizes[i-1])) {
            fail("internal error: invalid fixed size");
        }
    }
    g->fixed = o->fixed;
    g->m = model;
    g->algo = o->algo;
    if (o->max_vector_bits && !uses_clmul(g)) {
        usage_error("--max-vector-bits requires clmul or xor-fold");
    }
    if (uses_clmul(g)) {
        g->max_vector_bits = o->max_vector_bits ? o->max_vector_bits : 512;
        if (g->max_vector_bits != 128 && g->max_vector_bits != 256 && g->max_vector_bits != 512) {
            usage_error("--max-vector-bits must be 128, 256 or 512");
        }
    }
    if (g->algo == ALGO_XOR_FOLD) {
        if (g->max_vector_bits >= 256) g->fold = select_fold(&g->m);
        if (g->max_vector_bits == 512) {
            g->wide_fold = select_wide_fold(&g->m, &g->fold);
            /* Wide CLMUL beats the mixed AVX2 loop on Rocket Lake. */
            g->wide_first = g->wide_fold.cutoff || g->fold.kind == FOLD_MIXED;
        }
        g->neon = select_neon_fold(&g->m);
    } else if (g->algo == ALGO_XOR_SHIFT && model.poly) {
        plan_xor_shift(&model, &g->shifts);
    }
    if (o->interleave && g->algo != ALGO_INTERLEAVED && !uses_clmul(g)) {
        usage_error("--interleave is only for interleaved, clmul and xor-fold");
    }
    g->interleave = o->interleave ? o->interleave : DEFAULT_INTERLEAVE;
    g->name = o->name;
    for (i = 0; g->name[i]; i++) {
        g->upper[i] = (char)toupper((unsigned char)g->name[i]);
    }
    snprintf(g->table, sizeof(g->table), "%s_table", g->name);
    g->tbits = g->m.width <= 8 ? 8 : g->m.width <= 16 ? 16 : g->m.width <= 32 ? 32 : 64;
    g->shift = g->tbits - g->m.width;
    g->tmask = width_mask(g->tbits);
    g->rust = o->rust;
    if (o->rust && (o->crc_type || o->table_type)) {
        usage_error("--crc-type and --table-type are only for C");
    }
    g->crc_type = o->crc_type;
    g->custom_type = o->crc_type != NULL;
    g->custom_table = o->table_type != NULL;
    if (!g->crc_type) {
        static const char *rust[] = { "u8", "u16", "u32", "u64" };
        static const char *types[] = { "uint8_t", "uint16_t", "uint32_t", "uint64_t" };
        unsigned int index = g->tbits == 8 ? 0 : g->tbits == 16 ? 1 : g->tbits == 32 ? 2 : 3;

        g->crc_type = g->rust ? rust[index] : types[index];
    }
    g->tab_type = o->table_type ? o->table_type : g->crc_type;
    check_type("--crc-type", o->crc_type, g->tbits);
    check_type("--table-type", o->table_type, g->tbits);
    g->narrow = g->tbits < 32 || o->crc_type || o->table_type;
    if (o->detect && !uses_clmul(g)) {
        usage_error("--cpu-detect requires clmul or xor-fold");
    }
    g->detect = o->detect;
    g->combine = o->combine;
    g->test = o->test;
    g->tune = select_tuning(g, o->tune);
}
