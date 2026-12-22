#!/bin/bash
#
# Measures the speed of the generated code for each algorithm, for reflected
# and non-reflected CRCs of 8 to 64 bits, and prints throughput on
# 64 KiB buffers in GB/s (higher is better), and the time of one call on
# 64-byte buffers in ns (lower is better). For CRC-32/ISO-HDLC, also time
# updates through 16 KiB and compare with zlib and native zlib-ng when installed.
#
# When available, report bytes per CPU cycle and cycles per call as well.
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
algorithms=(bitwise nibble xor-shift byte word interleaved clmul xor-fold)

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

pin=()
if [[ ${CPU:-} ]]; then
    pin=(taskset -c "$CPU")
fi

# shellcheck disable=SC2046,SC2086
$CC -std=c99 -O2 -o "$work/universal_crc" $(grep '\.c$' src/manifest)

echo "CPU:      $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2- | sed 's/^ //' ||
    uname -m)"
echo "Compiler: $($CC --version | head -1)"
echo "Flags:    ${cflags[*]}"
echo "Columns:  CRC width, r = reflected (${models[*]})"
echo

declare -A speed latency short throughput cost short_cycles
have_cycles=1
sizes=(4 7 8 15 16 31 32 63 65 1500 4096 16384)
references=()

# shellcheck disable=SC2034  # Tables read the arrays through namerefs.
measure() {
    local algo=$1 i=$2 results s l times
    local extra=()
    if [[ ${models[i]} == CRC-32/ISO-HDLC && $algo =~ ^(clmul|xor-fold|interleaved|zlib|zlib-ng)$ ]]; then
        extra=("${sizes[@]}")
    fi
    results=$("${pin[@]}" "$work/perf" 65536 64 "${extra[@]}" | LC_ALL=C awk '
        !$3 { missing = 1 }
        NR == 1 { ns = sprintf("%.2f", 65536 / $1); if ($3) c = sprintf("%.2f", 65536 / $3); next }
        { ns = ns sprintf(" %.1f", $1); c = c sprintf(" %.1f", $3) }
        END { print ns; if (!missing) print c }')
    read -r s l times <<< "$results"
    speed[$algo,$i]=$s
    latency[$algo,$i]=$l
    if [[ $times ]]; then short[$algo]=$times; fi
    if [[ $results == *$'\n'* ]]; then
        read -r s l times <<< "${results#*$'\n'}"
        throughput[$algo,$i]=$s
        cost[$algo,$i]=$l
        if [[ $times ]]; then short_cycles[$algo]=$times; fi
    else
        have_cycles=0
    fi
}

for i in "${!models[@]}"; do
    for algo in "${algorithms[@]}"; do
        "$work/universal_crc" --model="${models[i]}" --algorithm="$algo" -o "$work"
        $CC -std=c99 "${cflags[@]}" -I "$work" -o "$work/perf" test/perf.c "$work/crc.c"
        measure "$algo" "$i"
        printf '.' >&2
    done
done
printf '\n\n' >&2

reference() {
    local name=$1 macro=$2 i
    shift 2
    if $CC -std=c99 "${cflags[@]}" "-D$macro" -o "$work/perf" test/perf.c "$@" 2>/dev/null; then
        references+=("$name")
        for i in "${!models[@]}"; do
            if [[ ${models[i]} == CRC-32/ISO-HDLC ]]; then
                measure "$name" "$i"
            fi
        done
    fi
}

reference zlib PERF_ZLIB -lz
ng=(-lz-ng)
if flags=$(pkg-config --cflags --libs zlib-ng 2>/dev/null); then
    read -ra ng <<< "$flags"
fi
reference zlib-ng PERF_ZLIB_NG "${ng[@]}"

table() {
    local title=$1
    local -n values=$2
    printf '%s\n%-12s' "$title" ""
    printf ' %7s' "${labels[@]}"
    printf '\n'
    for algo in "${algorithms[@]}" "${references[@]}"; do
        printf '%-12s' "$algo"
        for i in "${!models[@]}"; do
            printf ' %7s' "${values[$algo,$i]:-}"
        done
        printf '\n'
    done
    printf '\n'
}

by_size() {
    local -n values=$2
    local algo times
    echo "CRC-32/ISO-HDLC, $1 per call by buffer size in bytes (lower is better)"
    printf '%-12s' ""
    printf ' %7s' "${sizes[@]}"
    printf '\n'
    for algo in interleaved clmul xor-fold "${references[@]}"; do
        read -ra times <<< "${values[$algo]}"
        printf '%-12s' "$algo"
        printf ' %7s' "${times[@]}"
        printf '\n'
    done
}

table "GB/s, 64 KiB buffers (higher is better)" speed
table "ns per call, 64-byte buffers (lower is better)" latency
by_size ns short
if (( have_cycles )); then
    echo
    table "Bytes per user cycle, 64 KiB buffers (higher is better)" throughput
    table "User cycles per call, 64-byte buffers (lower is better)" cost
    by_size "user cycles" short_cycles
fi
