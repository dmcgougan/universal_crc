#!/bin/bash
#
# Measures the speed of the generated code for each algorithm, for reflected
# and non-reflected CRCs of 8 to 64 bits, and prints two tables: throughput on
# 64 KiB buffers in GB/s (higher is better), and the time of one call on
# 64-byte buffers in ns (lower is better). zlib's crc32() is included for
# comparison when zlib is installed.
#
# Usage: test/perf.sh [CFLAGS...]    (default -O2)
# Example: test/perf.sh -O3 -march=native
# Set CC to use another compiler, CPU to pin the runs to one CPU with taskset.

set -euo pipefail

cd "$(dirname "$0")/.."
CC=${CC:-cc}
if (( $# )); then
    cflags=("$@")
else
    cflags=(-O2)
fi

models=(CRC-8/SMBUS CRC-16/XMODEM CRC-16/ARC CRC-32/BZIP2 CRC-32/ISO-HDLC CRC-64/ECMA-182
        CRC-64/XZ)
labels=("8" "16" "16 r" "32" "32 r" "64" "64 r")
algorithms=(bitwise nibble nibble2 byte word interleaved clmul)

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

pin=()
if [[ ${CPU:-} ]]; then
    pin=(taskset -c "$CPU")
fi

$CC -std=c99 -O2 -o "$work/universal_crc" universal_crc.c

echo "CPU:      $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2- | sed 's/^ //' ||
    uname -m)"
echo "Compiler: $($CC --version | head -1)"
echo "Flags:    ${cflags[*]}"
echo "Columns:  CRC width, r = reflected (${models[*]})"
echo

declare -A speed latency
# shellcheck disable=SC2034  # read through the nameref in table()
for i in "${!models[@]}"; do
    for algo in "${algorithms[@]}"; do
        "$work/universal_crc" --model="${models[i]}" --algorithm="$algo" -o "$work"
        $CC -std=c99 "${cflags[@]}" -I "$work" -o "$work/perf" test/perf.c "$work/crc.c"
        read -r s l < <("${pin[@]}" "$work/perf")
        speed[$algo,$i]=$s
        latency[$algo,$i]=$l
        printf '.' >&2
    done
done
printf '\n\n' >&2

# zlib's crc32() is CRC-32/ISO-HDLC; its column
zlib=
zlib_column=0
for i in "${!models[@]}"; do
    if [[ ${models[i]} == CRC-32/ISO-HDLC ]]; then
        zlib_column=$i
    fi
done
if $CC -std=c99 "${cflags[@]}" -DPERF_ZLIB -o "$work/perf_zlib" test/perf.c -lz 2>/dev/null; then
    read -r zs zl < <("${pin[@]}" "$work/perf_zlib")
    zlib=1
fi

table() {
    local title=$1 zvalue=$3
    local -n values=$2
    printf '%s\n%-12s' "$title" ""
    printf '%7s' "${labels[@]}"
    printf '\n'
    for algo in "${algorithms[@]}"; do
        printf '%-12s' "$algo"
        for i in "${!models[@]}"; do
            printf '%7s' "${values[$algo,$i]}"
        done
        printf '\n'
    done
    if [[ $zlib ]]; then
        printf '%-12s%*s%7s\n' "zlib" $(( 7 * zlib_column )) "" "$zvalue"
    fi
    printf '\n'
}

table "GB/s, 64 KiB buffers (higher is better)" speed "${zs:-}"
table "ns per call, 64-byte buffers (lower is better)" latency "${zl:-}"
