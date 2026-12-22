#ifndef UC_MODEL_H
#define UC_MODEL_H

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

typedef uint64_t reg_t;

/*
 * CRC model, using the parameters of the Rocksoft model as in the CRC
 * catalogue. The polynomial and init are in normal (non-reflected) form.
 */
struct model {
    unsigned int width;
    reg_t poly;
    reg_t init;
    bool refin;
    bool refout;
    reg_t xorout;
};

reg_t width_mask(unsigned int width);
reg_t reflect(reg_t value, unsigned int bits);
reg_t feed_bits(const struct model *m, reg_t reg, reg_t value, unsigned int nbits);
reg_t crc_reference_final(const struct model *m, reg_t reg);
reg_t crc_reference(const struct model *m, const uint8_t *data, size_t len);
reg_t crc_check(const struct model *m);
reg_t crc_residue(const struct model *m);
reg_t xpow_mod(const struct model *m, unsigned int n);

#endif
