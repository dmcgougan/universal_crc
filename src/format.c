#include "format.h"
#include "error.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

/* The code generator being run, for the placeholders */
static const struct gen *current;

/*
 * Returns a copy of fmt, to free, with these placeholders replaced:
 *   ${name}        prefix of the identifiers, such as crc
 *   ${NAME}        the prefix in upper case, for macros
 *   ${type}        generated register type
 *   ${table}       name of the table
 *   ${table_type}  table entry type for C
 */
static char *expand(const char *fmt)
{
    static const char *keys[] = { "${name}", "${NAME}", "${type}", "${table}", "${table_type}" };
    size_t size = strlen(fmt) + 1, len = 0;
    char *result = malloc(size);
    const char *p = fmt;

    while (result && *p) {
        const char *value = NULL;
        size_t skip = 1, vlen;

        if (p[0] == '$' && p[1] == '{') {
            const char *values[] = {
                current->name, current->upper, current->crc_type, current->table,
                current->tab_type
            };
            size_t k = 0;

            while (k < 5 && strncmp(p, keys[k], strlen(keys[k]))) {
                k++;
            }
            if (k == 5) {
                fail("internal error: unknown placeholder in \"%s\"", fmt);
            }
            value = values[k];
            skip = strlen(keys[k]);
        }
        vlen = value ? strlen(value) : 1;
        if (len + vlen + 1 > size) {
            size = 2 * (len + vlen + 1);
            result = realloc(result, size);
            if (!result) {
                break;
            }
        }
        memcpy(result + len, value ? value : p, vlen);
        len += vlen;
        p += skip;
    }
    if (!result) {
        fail("out of memory");
    }
    result[len] = 0;
    return result;
}

/*
 * Strings for building expressions. They are kept until free_strings(), so
 * they can be combined freely.
 */
struct string {
    struct string *next;
    char s[];
};

static struct string *strings;

/* vsprintf to a new string, with the placeholders of expand() */
static const char *vstr(const char *fmt, va_list ap)
{
    char *f = expand(fmt);
    struct string *s;
    va_list ap2;
    int len;

    va_copy(ap2, ap);
    len = vsnprintf(NULL, 0, f, ap2);
    va_end(ap2);
    s = len < 0 ? NULL : malloc(sizeof(*s) + (size_t)len + 1);
    if (!s) {
        fail("out of memory");
        free(f);
        return "";
    }
    vsnprintf(s->s, (size_t)len + 1, f, ap);
    free(f);
    s->next = strings;
    strings = s;
    return s->s;
}

/* sprintf to a new string, with the placeholders of expand() */
const char *str(const char *fmt, ...)
{
    const char *s;
    va_list ap;

    va_start(ap, fmt);
    s = vstr(fmt, ap);
    va_end(ap);
    return s;
}

static void free_strings(void)
{
    while (strings) {
        struct string *next = strings->next;
        free(strings);
        strings = next;
    }
}

/*
 * Output of generated code, indented by the braces that are open: a line
 * that ends with { opens a block, and one that starts with } closes it.
 * Tabs at the start of a line add to the indentation, for continued lines.
 * Rust array literals also open blocks. C preprocessor lines and the inside
 * of extern "C" { } are not indented.
 */
static FILE *out;
static char *out_line;          /* the line being written */
static size_t out_len, out_size;
static unsigned int depth;      /* blocks open */
static bool extern_c;           /* inside extern "C" { } */

static void write_line(void)
{
    const char *text = out_line + strspn(out_line, "\t");
    unsigned int tabs = (unsigned int)(text - out_line);
    size_t len = strlen(text);
    unsigned int i;

    if (strstr(text, "${")) {
        fail("internal error: placeholder in an argument of emit(): %s", text);
    }
    if (text[0] == '}' || (current->rust && text[0] == ']')) {
        if (depth > 0) {
            depth--;
        } else if (extern_c) {
            extern_c = false;
        } else {
            fail("internal error: unbalanced } in the generated code");
        }
    }
    if (text[0] && (current->rust || text[0] != '#')) {
        for (i = 0; i < depth + tabs; i++) {
            fputs(current->rust ? "    " : "\t", out);
        }
    }
    fprintf(out, "%s\n", text);
    if (len > 0 && (text[len - 1] == '{' || (current->rust && text[len - 1] == '['))) {
        if (!strcmp(text, "extern \"C\" {")) {
            extern_c = true;
        } else {
            depth++;
        }
    }
    out_len = 0;
}

/* Writes generated code: printf with the placeholders of expand() */
void emit(const char *fmt, ...)
{
    const char *s;
    va_list ap;

    va_start(ap, fmt);
    s = vstr(fmt, ap);
    va_end(ap);
    for (; *s; s++) {
        if (out_len + 1 >= out_size) {
            out_size = 2 * out_size + 256;
            out_line = realloc(out_line, out_size);
            if (!out_line) {
                fail("out of memory");
            }
        }
        if (*s == '\n') {
            out_line[out_len] = 0;
            write_line();
        } else {
            out_line[out_len++] = *s;
        }
    }
}

/* Checks that a generated file ended with all its lines and blocks closed */
void check_output_complete(void)
{
    if (out_len || depth || extern_c) {
        fail("internal error: unbalanced braces in the generated code");
    }
}

void format_init(const struct gen *g)
{
    current = g;
}

void format_output(FILE *file)
{
    out = file;
}

void format_free(void)
{
    free_strings();
    free(out_line);
    out_line = NULL;
    out_size = 0;
    out = NULL;
    current = NULL;
}

const char *hex(reg_t value, unsigned int digits)
{
    return str("0x%0*" PRIx64, (int)digits, value);
}
