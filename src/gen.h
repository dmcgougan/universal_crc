#ifndef UC_GEN_H
#define UC_GEN_H

#include "fold.h"
#include "fixed.h"
#include "tune.h"
#include "model.h"
#include "xor_shift.h"

#define VERSION "2.4"
#define AUTHOR "Danjel McGougan"
#define CONTACT AUTHOR " <danjel@mcgougan.se>"

enum algo {
    ALGO_BITWISE,
    ALGO_XOR_SHIFT,
    ALGO_NIBBLE,
    ALGO_BYTE,
    ALGO_WORD,
    ALGO_INTERLEAVED,
    ALGO_CLMUL,
    ALGO_XOR_FOLD
};

struct algorithm {
    const char *name;
    enum algo algo;
    const char *description;
};

extern const struct algorithm algorithms[];
extern const size_t algorithm_count;

/* Shared by option parsing, generation and test vector sizing. */
#define MAX_NAME_LENGTH 40u
#define MAX_INTERLEAVE 8u
#define DEFAULT_INTERLEAVE 4u

struct settings {
    const char *tune;
    struct fixed_sizes fixed;
    enum algo algo;
    unsigned int max_vector_bits;
    unsigned int interleave;
    const char *name, *crc_type, *table_type;
    bool rust, detect, combine, test;
};

/*
 * How the generated code holds the CRC register
 *
 * The register is kept in the smallest of uint8_t, uint16_t, uint32_t and
 * uint64_t that has room for it: tbits bits. With refin, it is reflected,
 * kept in the low width bits and shifted right. Without refin, it is kept in
 * the top width bits (the low shift bits are zero) and shifted left. Either
 * way, the message bytes are XORed in at the end that is shifted out first,
 * and every table lookup is indexed by a whole byte or nibble.
 *
 * Type rules:
 * - Expressions on uint8_t and uint16_t are promoted to int, so they are cast
 *   back to the CRC type (narrow; cast()).
 * - A CRC type given with --crc-type may be wider than tbits bits, so left
 *   shifts are masked to tbits bits (custom_type; crc_shl()).
 * - A table type given with --table-type may be wider and unsigned, so left
 *   shifts of uint8_t and uint16_t registers are done in uint32_t to keep the
 *   whole expression unsigned (custom_table; crc_shl()).
 */

struct gen {
    struct tuning tune;
    struct model m;
    enum algo algo;
    const char *name;           /* prefix of identifiers and file names */
    char upper[MAX_NAME_LENGTH + 1]; /* name in upper case, for macros */
    char table[MAX_NAME_LENGTH + sizeof("_table")]; /* name of the table */
    const char *crc_type;       /* generated register type */
    const char *tab_type;       /* generated table entry type */
    bool custom_type;           /* crc_type is user-defined, may be wider */
    bool custom_table;          /* tab_type is user-defined, may be wider */
    unsigned int tbits;         /* bits in the natural CRC type: 8, 16, 32 or 64 */
    unsigned int shift;         /* tbits - width */
    bool narrow;                /* expressions need a cast back to crc_type */
    reg_t tmask;                /* mask of tbits bits */
    unsigned int max_vector_bits;
    unsigned int interleave;    /* CRCs calculated at once by interleaved */
    struct fold_plan fold;
    struct wide_fold_plan wide_fold;
    bool wide_first;            /* check 512-bit support before the AVX2 fold */
    struct neon_plan neon;
    struct shift_plans shifts;
    struct fixed_sizes fixed;
    bool detect;
    bool combine;
    bool test;
    bool rust;
    bool stdout_mode;           /* all files concatenated on stdout */
    const char *command;        /* canonical command line */
};

bool uses_clmul(const struct gen *g);
reg_t init_register(const struct gen *g);
bool combine_clmul(const struct gen *g);
void init_gen(struct gen *g, struct model model, const struct settings *o);

#endif
