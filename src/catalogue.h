#ifndef UC_CATALOGUE_H
#define UC_CATALOGUE_H

#include "model.h"

struct catalogue_entry {
    const char *name;
    const char *aliases;    /* comma-separated */
    unsigned int width;
    reg_t poly;
    reg_t init;
    bool refin;
    bool refout;
    reg_t xorout;
    reg_t check;
    reg_t residue;
};

size_t catalogue_size(void);
const struct catalogue_entry *catalogue_at(size_t index);
const struct catalogue_entry *find_model(const char *name);
const struct catalogue_entry *match_model(const struct model *m);
struct model entry_model(const struct catalogue_entry *e);

#endif
