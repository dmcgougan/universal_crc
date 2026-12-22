#!/bin/bash
# Fixed-size CLI and C API checks, run from test.sh.
set -euo pipefail

gen=$1/universal_crc
mkdir "$1/fixed"
cd "$1/fixed"
# shellcheck disable=SC2206
cc=($CC $TEST_CFLAGS)

echo "Checking fixed sizes"
reject() {
    local status=0
    "$gen" -m CRC-32 -o . "$@" >out 2>log || status=$?
    if [[ $status != 2 || -e crc.h || -e crc.c || -s out ]]; then
        echo "Expected a usage error without output for $*" >&2
        exit 1
    fi
    grep -q 'fixed-size' log
}

reject --fixed-size
for size in '' 0 -1 +1 ' 1' 1.0 0x10 4,8 12x 65536 18446744073709551616; do
    reject --fixed-size="$size"
done
sizes=(1 2 3 4 7 8 12 15 16 17 20 31 60 256 4097 65535)
fixed=("${sizes[@]/#/--fixed-size=}")
reject "${fixed[@]}" --fixed-size=9

# Deduplicate before applying the limit. Check sorted output, including
# the wrapped command line with the longest prefix and all optional flags.
prefix=abcdefghij012345678901234567890123456789
opts=(-m CRC-32 -a clmul --interleave=3 --cpu-detect --name="$prefix"
      --crc-type=uint64_t --table-type=uint64_t --combine --test)
"$gen" "${opts[@]}" "${fixed[@]}" >max.c
"$gen" "${opts[@]}" --fixed-size 0060 --fixed-size 65535 "${fixed[@]}" --fixed-size=1 |
    cmp - max.c
grep -oE -- '--fixed-size=[0-9]+' max.c | cmp - <(printf '%s\n' "${fixed[@]}")
"${cc[@]}" '-DUC_CPU_DETECT()=0' max.c -o max
./max

# A prefix of h bits fits one reciprocal window if h + width <= 64.
for width in 1 8 9 16 17 24 25 32 33; do
    "$gen" -a clmul width="$width" poly=1 --fixed-size={9..15} -o .
    for size in {9..15}; do
        if ((width <= 32 && 8 * (size - 8) + width <= 64)); then
            grep -q "crc_clmul_${size}(" crc.c
        elif grep -q "crc_clmul_${size}(" crc.c; then
            echo "Unexpected short kernel for width $width, size $size" >&2
            exit 1
        fi
    done
done

# A client typedef can also be a natural name for a test variable.
printf '#include <stdint.h>\ntypedef uint32_t checksum;\n' >custom.c
"$gen" -m CRC-32 --test --crc-type=checksum --fixed-size=4 >>custom.c
"${cc[@]}" custom.c -o custom
./custom

# Unused functions in single-file output must be warning-free. In split
# output the same header can be included by two callers without inlining.
opts=(-m CRC-32 -a clmul --fixed-size=7 --fixed-size=60)
"$gen" "${opts[@]}" >single.c
"${cc[@]}" -c single.c
"$gen" "${opts[@]}" -o .
cat >calc.c <<'C'
#include "crc.h"
uint32_t checksum(const void *p);
uint32_t checksum(const void *p) { return crc_calc_60(p); }
C
cat >client.c <<'C'
#include "crc.h"
uint32_t checksum(const void *p);
int main(void)
{
    uint8_t input[61] = { 1, 2, 3 };
    return crc_final(crc_update_60(crc_init(), input + 1)) != checksum(input + 1);
}
C
"${cc[@]}" -fno-inline crc.c calc.c client.c -o client
./client
