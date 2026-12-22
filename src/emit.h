#ifndef UC_EMIT_H
#define UC_EMIT_H

#include "gen.h"

/* Shared expressions, tables and file headers */
const char *rconst(const struct gen *g, reg_t value);
const char *cast(const struct gen *g, const char *expr);
const char *crc_shl(const struct gen *g, unsigned int n);
const char *register_byte(const struct gen *g, const char *var, unsigned int bits,
                          unsigned int k);
const char *lookup(unsigned int part, const char *index);
void emit_values(const reg_t *values, unsigned int count, unsigned int digits,
                 bool more);
void emit_table_parts(const struct gen *g, unsigned int first, unsigned int count);
void emit_notice(void);
void emit_header_comment(const struct gen *g);
void emit_include(const struct gen *g);

/* Exact-size updates and checksums */
void emit_fixed_header(const struct gen *g);
void emit_fixed_source(const struct gen *g);
void emit_fixed_rust(const struct gen *g);
void emit_c_fixed_clmul(const struct gen *g, unsigned int n);
void emit_clmul_fixed_kernel(const struct gen *g, const struct fixed_plan *f);
void emit_rust_fixed(const struct gen *g, const struct fixed_plan *p);

/* C99 */
void emit_header(const struct gen *g);
void emit_source(const struct gen *g);
void emit_padded_word(const struct gen *g, const char *length);

/* CLMUL */
const char *clmul_constants_for(const struct model *m, bool rust, unsigned int distance);
const char *clmul_constants(const struct gen *g, unsigned int distance);
void emit_arm_targets(const struct gen *g);
void emit_arm_fixed_crc(const struct gen *g, unsigned int size);
void emit_arm_crc(const struct gen *g);
void emit_arm_dispatch(const struct gen *g, unsigned int size);
void emit_cpu_header(void);
void emit_wide(const struct gen *g);
void emit_clmul_helpers(const struct gen *g);
void emit_clmul_constants(const struct gen *g);
void emit_clmul_remainder(const struct gen *g, const char *load);
void emit_clmul_narrow(const struct gen *g);
void emit_clmul_merge(const struct gen *g);
void emit_clmul_function(const struct gen *g, bool basic);

void emit_test_vectors(const struct gen *g);
void emit_fold_test(const struct gen *g);
void emit_fixed_test(const struct gen *g);
void emit_test(const struct gen *g);

void emit_combine_clmul(const struct gen *g);
void emit_combine(const struct gen *g);

void emit_neon_fold(const struct gen *g);
void emit_sparse_halve_wide(const struct gen *g);
void emit_wide_xor(const struct gen *g);
void emit_xor_fold(const struct gen *g);
void emit_shift_reducer(const struct gen *g);
void emit_shift_bulk(const struct gen *g);
void emit_shift_next(const struct gen *g);
void emit_shift_update(const struct gen *g);
void emit_shift_four(const struct gen *g);

/* Rust */
void emit_rust_block(bool little);
void emit_rust(const struct gen *g);

#endif
