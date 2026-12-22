#ifndef UC_ERROR_H
#define UC_ERROR_H

extern const char progname[];

void fail(const char *fmt, ...);
void usage_error(const char *fmt, ...);

#endif
