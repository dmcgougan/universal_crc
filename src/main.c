#include "catalogue.h"
#include "emit.h"
#include "error.h"
#include "format.h"
#include "gen.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Command line
 */

static void help(void)
{
    size_t i;

    printf("universal_crc version " VERSION "\n"
           "Copyright (C) 2011-2026 " CONTACT "\n\n");
    printf("Usage: %s [OPTION]... [KEY=VALUE]...\n"
           "Generate C99 or Rust code that calculates a CRC.\n\n", progname);
    printf("CRC parameters, named as in the CRC catalogue\n"
           "(https://reveng.sourceforge.io/crc-catalogue/):\n"
           "  -m, --model=NAME      start from a catalogue model, such as CRC-32 or\n"
           "                        CRC-16/MODBUS; see --list-models\n"
           "  -w, --width=BITS      register width in bits, 1-64\n"
           "  -p, --poly=HEX        polynomial in normal form, without the x^width term\n"
           "  -i, --init=HEX        initial register value (default 0)\n"
           "      --refin[=BOOL]    take each input byte least significant bit first\n"
           "                        (default false)\n"
           "      --refout[=BOOL]   reflect the register before the final XOR\n"
           "                        (default false)\n"
           "  -x, --xorout=HEX      XORed into the result (default 0)\n"
           "      --augmented-init=HEX\n"
           "                        instead of --init: the initial register of the\n"
           "                        augmented algorithm, as some specifications give\n"
           "                        it; it is converted to init\n\n"
           "  --width and --poly are required without --model; other options override\n"
           "  the model's parameters. Hexadecimal values may have a 0x prefix.\n\n"
           "  KEY=VALUE arguments with the keys width, poly, init, refin, refout,\n"
           "  xorout, check, residue and name are also accepted, so a model from the\n"
           "  catalogue can be pasted as it is. check and residue are verified, name\n"
           "  is ignored.\n\n");
    printf("Generated code:\n"
           "      --language=LANG   c (default, also c99) or rust (one no_std module)\n"
           "  -a, --algorithm=ALGO  algorithm, see below (default byte)\n"
           "      --tune=CPU        tune generated code for generic (default) or cortex-a76\n"
           "      --max-vector-bits=N  limit clmul and xor-fold to 128, 256 or 512 (default)\n"
           "      --interleave=N    CRCs calculated at once by the interleaved\n"
           "                        algorithm or fallback, 1-%u (default %u)\n"
           "      --name=NAME       C symbol prefix and output file stem (default crc)\n"
           "      --crc-type=TYPE   C only: unsigned CRC type at least as wide\n"
           "                        as the default, the smallest uintN_t that fits\n"
           "      --table-type=TYPE C only: table entry type, with the same rules\n"
           "                        (default: the CRC type)\n"
           "  -o, --output=DIR      write NAME.h and NAME.c or NAME.rs in DIR\n"
           "                        (default: one file on standard output)\n"
           "      --cpu-detect      use a client CPU detection hook for clmul or xor-fold\n"
           "      --fixed-size=N    add update_N and calc_N for exactly N bytes (1-%u)\n"
           "                        repeat for up to %u distinct sizes\n"
           "      --combine         add a function to combine two finished CRCs\n"
           "      --test            add NAME_test.c or inline Rust unit tests\n\n",
           MAX_INTERLEAVE, DEFAULT_INTERLEAVE, MAX_FIXED_SIZE, MAX_FIXED_SIZES);
    printf("Other:\n"
           "      --list-models     list the catalogue models\n"
           "      --self-check      check the built-in models\n"
           "  -h, --help            show this help\n"
           "  -V, --version         show the version\n\n");
    printf("Algorithms:\n");
    for (i = 0; i < algorithm_count; i++) {
        printf("  %-12s %s\n", algorithms[i].name, algorithms[i].description);
    }
    printf("\n"
           "  Rust selects clmul at compile time unless --cpu-detect is used.\n"
           "  For longer inputs, try xor-fold on x86-64 or little-endian ARM64.\n"
           "  For updates of 4 bytes or more, try clmul with hardware acceleration.\n"
           "  On other out-of-order 64-bit CPUs, try interleaved.\n"
           "  On 32-bit and in-order CPUs, try word or byte.\n"
           "  Use nibble for a small table, or xor-shift or bitwise for no table.\n\n");
    printf("Examples:\n"
           "  %s --model=CRC-32 --algorithm=word\n"
           "  %s --width=16 --poly=0x1021 --init=0xffff --name=crc16\n"
           "  %s width=16 poly=0x8005 init=0xffff refin=true refout=true \\\n"
           "      xorout=0x0000 check=0x4b37\n\n",
           progname, progname, progname);
    printf("Report bugs to " CONTACT ".\n");
}

static void version(void)
{
    printf("universal_crc " VERSION "\n"
           "Copyright (C) 2011-2026 " CONTACT "\n"
           "This program is free software; you can redistribute it and/or modify\n"
           "it under the terms of the GNU General Public License as published by\n"
           "the Free Software Foundation, version 3 of the License.\n"
           "There is NO WARRANTY, to the extent permitted by law.\n\n"
           "The generated code is free to use, copy, modify and distribute for any\n"
           "purpose, without conditions.\n");
}

static void list_models(void)
{
    size_t i;

    for (i = 0; i < catalogue_size(); i++) {
        const struct catalogue_entry *e = catalogue_at(i);
        int digits = (int)(e->width + 3) / 4;

        printf("width=%u  poly=0x%0*" PRIx64 "  init=0x%0*" PRIx64 "  refin=%s  refout=%s"
               "  xorout=0x%0*" PRIx64 "  check=0x%0*" PRIx64 "  residue=0x%0*" PRIx64
               "  name=\"%s\"",
               e->width, digits, e->poly, digits, e->init,
               e->refin ? "true" : "false", e->refout ? "true" : "false",
               digits, e->xorout, digits, e->check, digits, e->residue, e->name);
        if (*e->aliases) {
            printf("  aliases=\"%s\"", e->aliases);
        }
        printf("\n");
    }
}

static int self_check(void)
{
    size_t i;
    int errors = 0;

    for (i = 0; i < catalogue_size(); i++) {
        const struct catalogue_entry *e = catalogue_at(i);
        struct model m = entry_model(e);

        if (crc_check(&m) != e->check) {
            printf("%s: check value differs\n", e->name);
            errors++;
        }
        if (crc_residue(&m) != e->residue) {
            printf("%s: residue differs\n", e->name);
            errors++;
        }
        if (find_model(e->name) != e) {
            printf("%s: name is not unique\n", e->name);
            errors++;
        }
    }
    printf("%u models: %s\n", (unsigned int)catalogue_size(), errors ? "FAIL" : "OK");
    return errors ? 1 : 0;
}

enum opt_id {
    OPT_MODEL, OPT_WIDTH, OPT_POLY, OPT_INIT, OPT_REFIN, OPT_REFOUT, OPT_XOROUT,
    OPT_AUGMENTED_INIT, OPT_CHECK, OPT_RESIDUE, OPT_MODEL_NAME,
    OPT_LANGUAGE, OPT_ALGORITHM, OPT_TUNE, OPT_VECTOR, OPT_INTERLEAVE, OPT_NAME, OPT_CRC_TYPE, OPT_TABLE_TYPE, OPT_OUTPUT,
    OPT_DETECT, OPT_FIXED_SIZE, OPT_COMBINE, OPT_TEST,
    OPT_LIST_MODELS, OPT_SELF_CHECK, OPT_HELP, OPT_VERSION
};

enum opt_arg { ARG_NONE, ARG_REQUIRED, ARG_OPTIONAL };

static const struct option_def {
    const char *name;
    char short_name;
    enum opt_arg arg;
    enum opt_id id;
} option_defs[] = {
    { "model", 'm', ARG_REQUIRED, OPT_MODEL },
    { "width", 'w', ARG_REQUIRED, OPT_WIDTH },
    { "poly", 'p', ARG_REQUIRED, OPT_POLY },
    { "init", 'i', ARG_REQUIRED, OPT_INIT },
    { "refin", 0, ARG_OPTIONAL, OPT_REFIN },
    { "refout", 0, ARG_OPTIONAL, OPT_REFOUT },
    { "xorout", 'x', ARG_REQUIRED, OPT_XOROUT },
    { "augmented-init", 0, ARG_REQUIRED, OPT_AUGMENTED_INIT },
    { "language", 0, ARG_REQUIRED, OPT_LANGUAGE },
    { "algorithm", 'a', ARG_REQUIRED, OPT_ALGORITHM },
    { "max-vector-bits", 0, ARG_REQUIRED, OPT_VECTOR },
    { "tune", 0, ARG_REQUIRED, OPT_TUNE },
    { "interleave", 0, ARG_REQUIRED, OPT_INTERLEAVE },
    { "name", 0, ARG_REQUIRED, OPT_NAME },
    { "crc-type", 0, ARG_REQUIRED, OPT_CRC_TYPE },
    { "table-type", 0, ARG_REQUIRED, OPT_TABLE_TYPE },
    { "output", 'o', ARG_REQUIRED, OPT_OUTPUT },
    { "cpu-detect", 0, ARG_NONE, OPT_DETECT },
    { "fixed-size", 0, ARG_REQUIRED, OPT_FIXED_SIZE },
    { "combine", 0, ARG_NONE, OPT_COMBINE },
    { "test", 0, ARG_NONE, OPT_TEST },
    { "list-models", 0, ARG_NONE, OPT_LIST_MODELS },
    { "self-check", 0, ARG_NONE, OPT_SELF_CHECK },
    { "help", 'h', ARG_NONE, OPT_HELP },
    { "version", 'V', ARG_NONE, OPT_VERSION },
};

#define OPTION_COUNT (sizeof(option_defs) / sizeof(option_defs[0]))

/* Catalogue-style KEY=VALUE arguments */
static const struct {
    const char *key;
    enum opt_id id;
} key_defs[] = {
    { "width", OPT_WIDTH }, { "poly", OPT_POLY }, { "init", OPT_INIT },
    { "refin", OPT_REFIN }, { "refout", OPT_REFOUT }, { "xorout", OPT_XOROUT },
    { "check", OPT_CHECK }, { "residue", OPT_RESIDUE }, { "name", OPT_MODEL_NAME },
};

#define KEY_COUNT (sizeof(key_defs) / sizeof(key_defs[0]))

struct options {
    const char *model;
    bool have_width, have_poly, have_init, have_refin, have_refout, have_xorout;
    bool have_check, have_residue;
    unsigned int width;
    reg_t poly, init, xorout, check, residue;
    bool refin, refout;
    bool have_augmented_init;
    reg_t augmented_init;
    struct settings settings;
    const char *output;
    bool list_models, self_check;
};

static reg_t parse_hex(const char *option, const char *value)
{
    const char *p = value;
    reg_t result = 0;
    int digits = 0;

    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
    }
    for (; *p; p++) {
        int d;
        if (*p >= '0' && *p <= '9') {
            d = *p - '0';
        } else if (*p >= 'a' && *p <= 'f') {
            d = *p - 'a' + 10;
        } else if (*p >= 'A' && *p <= 'F') {
            d = *p - 'A' + 10;
        } else {
            usage_error("invalid hexadecimal value for %s: '%s'", option, value);
            return 0;
        }
        if (result >> 60) {
            usage_error("value for %s is larger than 64 bits: '%s'", option, value);
        }
        result = result << 4 | (reg_t)d;
        digits++;
    }
    if (digits == 0) {
        usage_error("missing hexadecimal value for %s", option);
    }
    return result;
}

static unsigned int parse_number(const char *option, const char *value, unsigned int min,
                                 unsigned int max)
{
    char *end;
    unsigned long n;

    errno = 0;
    n = strtoul(value, &end, 10);
    if (!isdigit((unsigned char)value[0]) || *end || errno || n < min || n > max) {
        usage_error("%s must be a number from %u to %u: '%s'", option, min, max, value);
    }
    return (unsigned int)n;
}

static bool parse_bool(const char *option, const char *value)
{
    if (!strcmp(value, "true") || !strcmp(value, "1") || !strcmp(value, "yes")) {
        return true;
    }
    if (!strcmp(value, "false") || !strcmp(value, "0") || !strcmp(value, "no")) {
        return false;
    }
    usage_error("%s must be true or false: '%s'", option, value);
    return false;
}

/* A C identifier that starts with a letter, so its upper case is not reserved */
static bool valid_identifier(const char *s)
{
    if (!isalpha((unsigned char)*s)) {
        return false;
    }
    for (; *s; s++) {
        if (!isalnum((unsigned char)*s) && *s != '_') {
            return false;
        }
    }
    return true;
}

/* A C type name: identifiers separated by single spaces, such as "unsigned long" */
static bool valid_type(const char *s)
{
    bool start = true;

    for (; *s; s++) {
        if (*s == ' ' && !start && s[1] && s[1] != ' ') {
            start = true;
        } else if (isalpha((unsigned char)*s) || *s == '_' ||
                   (!start && isdigit((unsigned char)*s))) {
            start = false;
        } else {
            return false;
        }
    }
    return !start;
}

static void add_fixed_size(struct fixed_sizes *fixed, unsigned int n)
{
    unsigned int i = 0;
    while (i < fixed->count && fixed->sizes[i] < n) i++;
    if (i < fixed->count && fixed->sizes[i] == n) return;
    if (fixed->count == MAX_FIXED_SIZES) {
        usage_error("--fixed-size accepts at most %u distinct sizes", MAX_FIXED_SIZES);
    }
    memmove(fixed->sizes + i + 1, fixed->sizes + i, (fixed->count - i) * sizeof(n));
    fixed->sizes[i] = n;
    fixed->count++;
}

static void set_option(struct options *o, enum opt_id id, const char *option, const char *value)
{
    size_t i;

    switch (id) {
    case OPT_MODEL:
        o->model = value;
        break;
    case OPT_WIDTH:
        o->width = parse_number(option, value, 1, 64);
        o->have_width = true;
        break;
    case OPT_POLY:
        o->poly = parse_hex(option, value);
        o->have_poly = true;
        break;
    case OPT_INIT:
        o->init = parse_hex(option, value);
        o->have_init = true;
        break;
    case OPT_REFIN:
        o->refin = value ? parse_bool(option, value) : true;
        o->have_refin = true;
        break;
    case OPT_REFOUT:
        o->refout = value ? parse_bool(option, value) : true;
        o->have_refout = true;
        break;
    case OPT_XOROUT:
        o->xorout = parse_hex(option, value);
        o->have_xorout = true;
        break;
    case OPT_CHECK:
        o->check = parse_hex(option, value);
        o->have_check = true;
        break;
    case OPT_RESIDUE:
        o->residue = parse_hex(option, value);
        o->have_residue = true;
        break;
    case OPT_MODEL_NAME:
        break;
    case OPT_AUGMENTED_INIT:
        o->augmented_init = parse_hex(option, value);
        o->have_augmented_init = true;
        break;
    case OPT_LANGUAGE:
        if (strcmp(value, "rust") && strcmp(value, "c") && strcmp(value, "c99")) {
            usage_error("--language must be c, c99 or rust");
        }
        o->settings.rust = !strcmp(value, "rust");
        break;
    case OPT_ALGORITHM:
        for (i = 0; i < algorithm_count; i++) {
            if (!strcmp(value, algorithms[i].name)) {
                o->settings.algo = algorithms[i].algo;
                return;
            }
        }
        usage_error("unknown algorithm '%s'", value);
        break;
    case OPT_VECTOR:
        o->settings.max_vector_bits = parse_number(option, value, 128, 512);
        break;
    case OPT_TUNE:
        o->settings.tune = value;
        break;
    case OPT_INTERLEAVE:
        o->settings.interleave = parse_number(option, value, 1, MAX_INTERLEAVE);
        break;
    case OPT_NAME:
        if (!valid_identifier(value) || strlen(value) > MAX_NAME_LENGTH) {
            usage_error("--name must start with a letter and contain at most %u characters "
                        "(letters, digits or underscores): '%s'", MAX_NAME_LENGTH, value);
        }
        o->settings.name = value;
        break;
    case OPT_CRC_TYPE:
    case OPT_TABLE_TYPE:
        if (!valid_type(value) || strlen(value) > MAX_NAME_LENGTH) {
            usage_error("invalid C type for %s: '%s'", option, value);
        }
        if (id == OPT_CRC_TYPE) {
            o->settings.crc_type = value;
        } else {
            o->settings.table_type = value;
        }
        break;
    case OPT_OUTPUT:
        o->output = value;
        break;
    case OPT_DETECT:
        o->settings.detect = true;
        break;
    case OPT_FIXED_SIZE:
        add_fixed_size(&o->settings.fixed, parse_number(option, value, 1, MAX_FIXED_SIZE));
        break;
    case OPT_COMBINE:
        o->settings.combine = true;
        break;
    case OPT_TEST:
        o->settings.test = true;
        break;
    case OPT_LIST_MODELS:
        o->list_models = true;
        break;
    case OPT_SELF_CHECK:
        o->self_check = true;
        break;
    case OPT_HELP:
        help();
        exit(0);
    case OPT_VERSION:
        version();
        exit(0);
    }
}

static void parse_args(struct options *o, int argc, char *argv[])
{
    /* An option such as --refin given without its optional value */
    const char *bare_option = NULL;
    int i;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];
        const struct option_def *def = NULL;
        const char *value = NULL;
        char option[48];
        size_t k;

        if (arg[0] == '-' && arg[1] == '-') {
            const char *eq = strchr(arg + 2, '=');
            size_t len = eq ? (size_t)(eq - arg - 2) : strlen(arg + 2);

            for (k = 0; k < OPTION_COUNT; k++) {
                if (strlen(option_defs[k].name) == len &&
                    !strncmp(option_defs[k].name, arg + 2, len)) {
                    def = &option_defs[k];
                }
            }
            if (!def) {
                usage_error("unknown option '%s'", arg);
                return;
            }
            snprintf(option, sizeof(option), "--%s", def->name);
            if (eq) {
                if (def->arg == ARG_NONE) {
                    usage_error("%s does not take a value", option);
                }
                value = eq + 1;
            } else if (def->arg == ARG_REQUIRED) {
                if (i + 1 >= argc) {
                    usage_error("%s needs a value", option);
                }
                value = argv[++i];
            }
        } else if (arg[0] == '-' && arg[1]) {
            for (k = 0; k < OPTION_COUNT; k++) {
                if (option_defs[k].short_name == arg[1]) {
                    def = &option_defs[k];
                }
            }
            if (!def) {
                usage_error("unknown option '%s'", arg);
                return;
            }
            snprintf(option, sizeof(option), "-%c", def->short_name);
            if (def->arg == ARG_REQUIRED) {
                if (arg[2]) {
                    value = arg + 2;
                } else if (i + 1 < argc) {
                    value = argv[++i];
                } else {
                    usage_error("%s needs a value", option);
                }
            } else if (arg[2]) {
                usage_error("unknown option '%s'", arg);
            }
        } else {
            const char *eq = strchr(arg, '=');
            size_t len = eq ? (size_t)(eq - arg) : 0;

            for (k = 0; eq && k < KEY_COUNT; k++) {
                if (strlen(key_defs[k].key) == len && !strncmp(key_defs[k].key, arg, len)) {
                    snprintf(option, sizeof(option), "%s=", key_defs[k].key);
                    set_option(o, key_defs[k].id, option, eq + 1);
                    break;
                }
            }
            if (!eq && bare_option) {
                usage_error("unexpected argument '%s'; to give --%s a value, write --%s=%s",
                            arg, bare_option, bare_option, arg);
            }
            if (!eq || k == KEY_COUNT) {
                usage_error("unexpected argument '%s'", arg);
            }
            bare_option = NULL;
            continue;
        }
        set_option(o, def->id, option, value);
        bare_option = def->arg == ARG_OPTIONAL && !value ? def->name : NULL;
    }
}

/* Build the model from the options and check it */
static struct model make_model(const struct options *o)
{
    struct model m = { 0, 0, 0, false, false, 0 };
    reg_t mask;

    if (o->model) {
        const struct catalogue_entry *e = find_model(o->model);
        if (!e) {
            usage_error("unknown model '%s'; see --list-models", o->model);
            return m;
        }
        m = entry_model(e);
    }
    if (o->have_width) m.width = o->width;
    if (o->have_poly) m.poly = o->poly;
    if (o->have_init && o->have_augmented_init) {
        usage_error("give either --init or --augmented-init, not both");
    }
    if (o->have_init) m.init = o->init;
    if (o->have_augmented_init) m.init = o->augmented_init;
    if (o->have_refin) m.refin = o->refin;
    if (o->have_refout) m.refout = o->refout;
    if (o->have_xorout) m.xorout = o->xorout;

    if (!m.width || (!o->model && !o->have_poly)) {
        usage_error("--width and --poly are required, unless --model is given");
    }
    mask = width_mask(m.width);
    if (m.poly & ~mask) {
        usage_error("poly 0x%" PRIx64 " has more than %u bits", m.poly, m.width);
    }
    if (m.init & ~mask) {
        usage_error("init 0x%" PRIx64 " has more than %u bits", m.init, m.width);
    }
    if (m.xorout & ~mask) {
        usage_error("xorout 0x%" PRIx64 " has more than %u bits", m.xorout, m.width);
    }

    if (o->have_augmented_init) {
        /*
         * The augmented algorithm shifts the message through the register and
         * appends width zero bits. Its initial register, shifted by width zero
         * bits, is the initial register of the direct algorithm.
         */
        m.init = feed_bits(&m, m.init, 0, m.width);
    }

    if (o->have_check && crc_check(&m) != o->check) {
        fail("check=0x%" PRIx64 " was given, but these parameters give 0x%" PRIx64,
             o->check, crc_check(&m));
    }
    if (o->have_residue && crc_residue(&m) != o->residue) {
        fail("residue=0x%" PRIx64 " was given, but these parameters give 0x%" PRIx64,
             o->residue, crc_residue(&m));
    }
    return m;
}

struct command_line {
    const char *text;
    size_t column;
};

static void add_word(struct command_line *cmd, const char *word)
{
    size_t len = strlen(word);

    if (cmd->column + 1 + len > 70) {
        cmd->text = str("%s \\\n *     %s", cmd->text, word);
        cmd->column = 4 + len;
    } else {
        cmd->text = str("%s %s", cmd->text, word);
        cmd->column += 1 + len;
    }
}

/* Canonical command line for the header comment, wrapped to fit it */
static const char *make_command(const struct gen *g)
{
    const struct model *m = &g->m;
    unsigned int digits = (m->width + 3) / 4;
    struct command_line cmd = { "universal_crc", sizeof("universal_crc") - 1 };
    size_t i;

    if (g->rust) add_word(&cmd, "--language=rust");
    if (g->detect) add_word(&cmd, "--cpu-detect");
    add_word(&cmd, str("--width=%u", m->width));
    add_word(&cmd, str("--poly=%s", hex(m->poly, digits)));
    add_word(&cmd, str("--init=%s", hex(m->init, digits)));
    add_word(&cmd, str("--refin=%s", m->refin ? "true" : "false"));
    add_word(&cmd, str("--refout=%s", m->refout ? "true" : "false"));
    add_word(&cmd, str("--xorout=%s", hex(m->xorout, digits)));
    for (i = 0; i < algorithm_count; i++) {
        if (algorithms[i].algo == g->algo) {
            add_word(&cmd, str("--algorithm=%s", algorithms[i].name));
            if (uses_clmul(g) && g->max_vector_bits != 512) {
                add_word(&cmd, str("--max-vector-bits=%u", g->max_vector_bits));
            }
            if (g->tune.name) add_word(&cmd, str("--tune=%s", g->tune.name));
            if (g->algo == ALGO_INTERLEAVED || uses_clmul(g)) {
                add_word(&cmd, str("--interleave=%u", g->interleave));
            }
        }
    }
    if (strcmp(g->name, "crc")) {
        add_word(&cmd, str("--name=%s", g->name));
    }
    if (g->custom_type) {
        add_word(&cmd, str("--crc-type='%s'", g->crc_type));
    }
    if (g->custom_table) {
        add_word(&cmd, str("--table-type='%s'", g->tab_type));
    }
    for (i = 0; i < g->fixed.count; i++) {
        add_word(&cmd, str("--fixed-size=%u", g->fixed.sizes[i]));
    }
    if (g->combine) {
        add_word(&cmd, "--combine");
    }
    if (g->test) {
        add_word(&cmd, "--test");
    }

    return cmd.text;
}

static FILE *open_output(const char *dir, const char *name, const char *suffix)
{
    FILE *f = stdout;

    if (dir) {
        const char *path = str("%s/%s%s", dir, name, suffix);
        f = fopen(path, "w");
        if (!f) {
            fail("cannot write %s: %s", path, strerror(errno));
        }
    }
    format_output(f);
    return f;
}

static void close_output(FILE *f)
{
    check_output_complete();
    if (fflush(f) || ferror(f) || (f != stdout && fclose(f))) {
        fail("write error: %s", strerror(errno));
    }
}

int main(int argc, char *argv[])
{
    struct options o;
    struct gen g;
    FILE *output;

    memset(&o, 0, sizeof(o));
    o.settings.algo = ALGO_BYTE;
    o.settings.name = "crc";
    parse_args(&o, argc, argv);

    if (o.list_models) {
        list_models();
        return 0;
    }
    if (o.self_check) {
        return self_check();
    }

    init_gen(&g, make_model(&o), &o.settings);
    format_init(&g);
    g.stdout_mode = o.output == NULL;
    g.command = make_command(&g);

    if (g.rust) {
        output = open_output(o.output, g.name, ".rs");
        emit_rust(&g);
        close_output(output);
    } else if (g.stdout_mode) {
        output = open_output(NULL, g.name, NULL);
        emit_header(&g);
        emit("\n");
        emit_source(&g);
        if (g.test) {
            emit("\n");
            emit_test(&g);
        }
        close_output(output);
    } else {
        output = open_output(o.output, g.name, ".h");
        emit_header(&g);
        close_output(output);
        output = open_output(o.output, g.name, ".c");
        emit_source(&g);
        close_output(output);
        if (g.test) {
            output = open_output(o.output, g.name, "_test.c");
            emit_test(&g);
            close_output(output);
        }
    }
    format_free();
    return 0;
}
