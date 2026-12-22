#ifndef UC_FORMAT_H
#define UC_FORMAT_H

#include "gen.h"
#include <stdio.h>

/* The caller owns g. Formatted strings live until format_free(). */
const char *str(const char *fmt, ...);
void emit(const char *fmt, ...);
void check_output_complete(void);
void format_init(const struct gen *g);
void format_output(FILE *file);
void format_free(void);
const char *hex(reg_t value, unsigned int digits);

#endif
