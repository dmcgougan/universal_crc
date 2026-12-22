#!/bin/bash
# C CPU hook integration and dispatch tests, run from test.sh.
set -euo pipefail

work=$1
gen=$work/universal_crc
dir=$work/detect
mkdir "$dir"
cd "$dir"
# shellcheck disable=SC2206
cc=($CC $TEST_CFLAGS)
if [[ $(uname -m) == x86_64 ]]; then cc+=(-march=x86-64); fi
opts=(-m CRC-32 -a xor-fold --cpu-detect --combine --fixed-size=4 --fixed-size=5)

echo "Checking C CPU hook bindings"
"$gen" "${opts[@]}" --test -o .
"$gen" "${opts[@]}" --name=crc_cpu -o .
cat >client.cpp <<'CPP'
#include "crc.h"
#include "crc_cpu.h"
uint8_t crc_cpu_detect() { return 0; }
uint8_t crc_cpu_cpu_detect() { return 0; }
int main()
{
    uint32_t first = crc_cpu_update_4(crc_cpu_init(), "1234");
    uint32_t second = crc_cpu_calc_5("56789");
    return crc_combine(crc_calc_4("1234"), second, 5) != crc_calc("123456789", 9) ||
           crc_cpu_final(crc_cpu_update_5(first, "56789")) != crc_cpu_calc("123456789", 9);
}
CPP
"${cc[@]}" -c crc.c crc_cpu.c crc_test.c
${CXX:-c++} -std=c++11 -Wall -Wextra -Werror -c client.cpp
"${cc[@]}" crc.o crc_cpu.o client.o -o client
./client

# Single-file output and the default binding.
"$gen" "${opts[@]}" --test >single.c
echo 'uint8_t crc_cpu_detect(void) { return 0; }' >>single.c
"${cc[@]}" single.c -o single
./single

# Insert a future flag inside the feature block. A guard around the whole
# block would hide it when the older header is included first.
awk '
    /^#ifndef UC_CPU_AES_PMULL$/ {
        print "#ifndef UC_CPU_FUTURE"
        print "#define UC_CPU_FUTURE 128"
        print "#endif"
    }
    { print }
' crc_cpu.h >newer.h
cat >shared.c <<'EOF_SHARED'
#ifdef NEW_FIRST
#include "newer.h"
#include "crc.h"
#else
#include "crc.h"
#include "newer.h"
#endif
#if UC_CPU_PCLMULQDQ != 1 || UC_CPU_SSSE3 != 2 || UC_CPU_AVX2 != 4 || UC_CPU_AES_PMULL != 8 || UC_CPU_CRC32 != 16 || UC_CPU_FUTURE != 128
#error Missing or inconsistent CPU flags
#endif
int main(void)
{
    return crc_calc("123456789", 9) != crc_cpu_calc("123456789", 9);
}
EOF_SHARED
# Without parentheses this conflict can parse as 2 & (255 != 4).
if "${cc[@]}" '-DUC_CPU_AVX2=2 & 255' -fsyntax-only shared.c 2>log; then
    echo "Conflicting CPU flag accepted" >&2
    exit 1
fi
grep -q 'Conflicting definition of UC_CPU_AVX2' log

# Both generated sources use one macro without per-CRC provider functions.
cat >config.h <<'EOF_CONFIG'
/* A client expression may use names local to the cache and probe. */
static inline unsigned int bits(void)
{
#ifdef __x86_64__
    return __builtin_cpu_supports("pclmul") ? 1u : 0u;
#else
    return 0;
#endif
}
#define UC_CPU_DETECT() bits() | 0u
EOF_CONFIG
"${cc[@]}" -include config.h -c crc.c -o override.o
"${cc[@]}" -include config.h -c crc_cpu.c -o other.o
"${cc[@]}" override.o crc_test.o -o override
./override
for order in -DNEW_FIRST -UNEW_FIRST; do
    "${cc[@]}" "$order" -DUC_CPU_SSSE3=2u shared.c override.o other.o -o shared
    ./shared
done

prepare() {
    local algo=$1
    shift
    wide_xor=0
    if [[ $algo == xor-fold && ${1:-} == -m && ${2:-} == CRC-32* ]]; then wide_xor=24576; fi
    echo "Checking C CPU dispatch for $algo $*"
    "$gen" -a "$algo" --cpu-detect --combine --fixed-size=8 --fixed-size=60 --fixed-size=4097 -o . "$@"
    "$gen" -a bitwise --name=slow --combine -o . "$@"
    # Instrument the dispatch only, ignoring calls from one kernel to another.
    awk '
        /static unsigned char cache;/ { print; print "    if (!concurrent) cache_ptr = &cache;"; next }
        /^static .* crc_fallback\(/ { dispatch = 1 }
        dispatch && /return .*crc_hw_crc\(/      { print "        if (observe(HARDWARE)) return 0;" }
        dispatch && /return .*crc_hw_crc_[0-9]+\(/ { print "        if (observe(FIXED_HARDWARE)) return 0;" }
        dispatch && /return .*crc_hybrid\(/      { print "        if (observe(HYBRID)) return 0;" }
        dispatch && /return .*crc_fallback\(/    { print "        if (observe(TABLE)) return 0;" }
        dispatch && /return .*crc_wide_xor\(/    { print "        if (observe(WIDE_XOR)) return 0;" }
        dispatch && /return .*crc_wide\(/        { print "        if (observe(WIDE)) return 0;" }
        dispatch && /return .*crc_clmul_basic\(/ { print "        if (observe(BASIC)) return 0;" }
        dispatch && /return .*crc_clmul\(/       { print "        if (observe(SHUFFLE_OR_PMULL)) return 0;" }
        dispatch && /return .*crc_clmul_60\(/    { print "        if (observe(FIXED)) return 0;" }
        dispatch && /return .*crc_(xor|neon)_fold\(/ { print "        if (observe(FOLD)) return 0;" }
        dispatch && /return .*crc_advance_crc\(/ { print "        if (observe(ADVANCE)) return 0;" }
        { print }
    ' crc.c >instrumented.c
}

run() {
    local cutoff=$1 combine=$2
    shift 2
    "${cc[@]}" -pthread -I. -DCUTOFF="$cutoff" -DWIDE_XOR_MIN="$wide_xor" -DFAST_COMBINE="$combine" "$@" \
        "$OLDPWD/test/detect.c" slow.c -o detect
    "${runner[@]}" ./detect
    for mask in 0 1 3 6 15 16 24 31 39 71 103; do "${runner[@]}" ./detect "$mask"; done
}

runner=()
prepare xor-fold -m CRC-32
# An equivalent expression must still select AVX2 only when its bit is set.
run 4096 1 '-DUC_CPU_AVX2=0 | 4'
./detect 15 race
./detect 0 race
run 4096 1 -DCRC_NO_AVX512
run 4096 1 -DCRC_NO_CLMUL
run 4096 1 -U__GCC_ATOMIC_CHAR_LOCK_FREE
if [[ $(uname -m) == x86_64 ]]; then
    if "${cc[@]}" -dM -E crc.c | grep '^#define CRC_CPU_ATOMICS ' >/dev/null; then
        if "${cc[@]}" crc.o crc_test.o -o missing 2>log; then
            echo "Missing CPU hook accepted" >&2
            exit 1
        fi
        grep -q 'crc_cpu_detect' log
    fi
    run 4096 1 -mno-sse2
    native=$($CC -march=native -dM -E -x c /dev/null)
    if grep -q '__PCLMUL__' <<<"$native"; then
        run 4096 1 -mpclmul -mno-ssse3
        run 4096 1 -mpclmul -mno-ssse3 -U__GCC_ATOMIC_CHAR_LOCK_FREE
    fi
    if grep -q '__SSSE3__' <<<"$native"; then run 4096 1 -mssse3 -mno-pclmul; fi
    run 4096 1 -march=native
fi

prepare xor-fold -m CRC-64/XZ
run 16384 1 -DMIXED_AVX2
run 16384 1 -DMIXED_AVX2 -DCRC_NO_AVX512
prepare clmul -m CRC-64/ECMA-182
run 0 1
prepare clmul width=1 poly=1
run 0 0
prepare xor-fold width=13 poly=188d init=1f0 refout=true xorout=111
run 4096 0 -DNEON_CUTOFF=8192
prepare xor-fold width=64 poly=0 init=1234 refin=true
run 0 0

if command -v aarch64-linux-gnu-gcc >/dev/null && command -v qemu-aarch64 >/dev/null; then
    runner=(qemu-aarch64)
    prepare xor-fold -m CRC-32
    cc=(aarch64-linux-gnu-gcc -std=c99 -O2 -static)
    run 4096 1 -march=armv8-a
    run 4096 1 -march=armv8-a+crypto
    run 4096 1 -march=armv8-a+crc
    run 4096 1 -march=armv8-a+crypto+crc
    run 4096 1 -march=armv8-a+crypto+crc -DCRC_NO_CRC32
    run 4096 1 -mgeneral-regs-only
    prepare xor-fold -m CRC-32/BZIP2
    run 4096 1 -march=armv8-a
    run 4096 1 -march=armv8-a+crypto+crc -DCRC_NO_CRC32
    prepare xor-fold width=13 poly=188d init=1f0 refout=true xorout=111
    run 4096 0 -march=armv8-a -DNEON_CUTOFF=8192
    if command -v clang >/dev/null; then
        prepare xor-fold -m CRC-32
        cc=(clang --target=aarch64-linux-gnu -std=c99 -O2 -static)
        run 4096 1 -march=armv8-a
    fi
fi
