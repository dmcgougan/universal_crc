#ifndef UC_RUST_TARGET_H
#define UC_RUST_TARGET_H

#include "cpu.h"

/* Features guaranteed by the compilation target. */
#define RUST_X86(i) i "target_arch = \"x86_64\",\n" i "target_feature = \"" RUST_PCLMUL "\",\n" \
                    i "target_feature = \"sse2\"\n"
#define RUST_ARM(i) i "target_arch = \"aarch64\",\n" i "target_feature = \"" TARGET_AES "\",\n" \
                    i "target_feature = \"neon\"\n"
#define RUST_FEATURES "any(\n\tall(\n" RUST_X86("\t\t") "\t),\n\tall(\n" RUST_ARM("\t\t") "\t)\n)"
#define RUST_CLMUL "#[cfg(" RUST_FEATURES ")]\n"
#define RUST_NO_CLMUL "#[cfg(not(" RUST_FEATURES "))]\n"

/* Runtime detection requires a baseline vector ABI. */
#define RUST_TARGET "any(\n" \
    "\tall(target_arch = \"x86_64\", target_feature = \"sse2\"),\n" \
    "\tall(\n\t\ttarget_arch = \"aarch64\",\n\t\ttarget_endian = \"little\",\n" \
    "\t\ttarget_feature = \"neon\"\n\t)\n)"
#define RUST_PORTABLE "#[cfg(not(any(\n\tall(\n" RUST_X86("\t\t") "\t),\n" \
    "\tall(\n\t\ttarget_endian = \"little\",\n" RUST_ARM("\t\t") "\t)\n)))]\n"
#define RUST_MUL_TARGET "#[cfg_attr(target_arch = \"x86_64\", target_feature(enable = \"" RUST_PCLMUL "\"))]\n" \
    "#[cfg_attr(target_arch = \"aarch64\", target_feature(enable = \"" TARGET_AES "\"))]\n"

void emit_rust_x86_cfg(enum x86_variant last);

#endif
