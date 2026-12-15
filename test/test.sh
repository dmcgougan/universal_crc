#!/bin/bash
#
# Tests universal_crc: checks the built-in models, then generates, compiles and
# runs test programs for many CRC parameters, algorithms and options. Each test
# program compares the generated code with the reference implementation in
# universal_crc.
#
# Usage: test/test.sh [quick]
# Set CC to test with another compiler, JOBS to change the parallelism.

set -euo pipefail

cd "$(dirname "$0")/.."
CC=${CC:-cc}
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 4)}
quick=${1:-}

warnings="-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wcast-qual
          -Wcast-align -Wstrict-prototypes -Wmissing-prototypes -Werror"
export CC
export TEST_CFLAGS="-std=c99 -O1 $warnings -fsanitize=undefined -fno-sanitize-recover=all"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export work

echo "Building universal_crc"
# shellcheck disable=SC2086
$CC -std=c99 -O2 $warnings -o "$work/universal_crc" universal_crc.c

echo "Checking the built-in models"
"$work/universal_crc" --self-check

check_bounds() {
    local algo=$1 points=$2
    shift 2
    echo "Checking $algo buffer boundaries for $*"
    "$work/universal_crc" -a "$algo" -o "$work" "$@"
    "$work/universal_crc" -a bitwise --name=slow -o "$work" "$@"
    if [[ $points != 0 ]]; then
        grep -Fq "__builtin_expect(len >= ${points%%,*}, 0)" "$work/crc.c"
    elif [[ $algo == xor-fold ]]; then
        grep -Fq 'No XOR schedule selected' "$work/crc.h"
    fi
    # shellcheck disable=SC2086
    $CC -std=c99 -O2 $warnings -DPOINTS="$points" -I "$work" -o "$work/bounds" \
        test/bounds.c "$work/crc.c" "$work/slow.c"
    "$work/bounds"
}

if [[ $(uname -s) == Linux ]]; then
    check_bounds clmul 0 -m CRC-32/ISO-HDLC
    check_bounds clmul 0 -m CRC-32/BZIP2
    while read -r points args; do
        [[ $points == '#'* ]] && continue
        # shellcheck disable=SC2086
        check_bounds xor-fold "$points" $args
    done < test/fold.txt
fi

# Generates code for one case in its own directory, then compiles and runs the
# test program. Also test accelerated algorithms with hardware support disabled.
# Set ARM to cross-compile with ARM_CC and ARM_FLAGS and run under QEMU.
# Arguments: case number, then universal_crc options.
run_case() {
    local n=$1
    shift
    local dir="$work/case$n"
    mkdir "$dir"
    if ! "$work/universal_crc" -o "$dir" --test "$@" 2>"$dir/log" ||
        ! ls "$dir"/*.h >/dev/null 2>&1; then
        echo "FAIL (generate): $*"; cat "$dir/log"; return 1
    fi
    local name variant
    name=$(basename "$dir"/*.h .h)
    local variants=("")
    if [[ " $* " =~ " --algorithm="(clmul|xor-fold)" " ]]; then
        variants+=("-D${name^^}_NO_CLMUL")
    fi
    for variant in "${variants[@]}"; do
        if [[ ${ARM:-} ]]; then
            # shellcheck disable=SC2086
            if ! $ARM_CC $ARM_FLAGS $variant -o "$dir/test" "$dir/$name.c" \
                "$dir/${name}_test.c" 2>"$dir/log"; then
                echo "FAIL (compile for ARM $variant): $*"; head -20 "$dir/log"; return 1
            fi
            if ! qemu-aarch64 "$dir/test" >"$dir/log" 2>&1; then
                echo "FAIL (run on ARM $variant): $*"; head -10 "$dir/log"; return 1
            fi
            continue
        fi
        # shellcheck disable=SC2086
        if ! $CC $TEST_CFLAGS $variant -o "$dir/test" "$dir/$name.c" "$dir/${name}_test.c" \
            2>"$dir/log"; then
            echo "FAIL (compile $variant): $*"; head -20 "$dir/log"; return 1
        fi
        if ! "$dir/test" >"$dir/log" 2>&1; then
            echo "FAIL (run $variant): $*"; head -10 "$dir/log"; return 1
        fi
    done
    rm -rf "$dir"
}
export -f run_case

# Random hexadecimal value of the given width, from bash's seeded RANDOM
RANDOM=2011
random_hex() {
    local width=$1 value=0 i
    for i in 1 2 3 4 5; do
        value=$(( (value << 15) ^ RANDOM ))
    done
    if (( width < 64 )); then
        value=$(( value & ((1 << width) - 1) ))
    fi
    printf '0x%x' "$value"
}

algorithms=(bitwise nibble nibble2 byte word interleaved clmul xor-fold)
widths="1 2 3 4 5 7 8 9 12 15 16 17 23 24 31 32 33 40 47 48 56 63 64"
if [[ $quick ]]; then
    widths="3 8 12 16 24 32 40 64"
fi

cases=()

# Every width, reflection and algorithm, with random parameters
for width in $widths; do
    for refin in false true; do
        for refout in false true; do
            for algo in "${algorithms[@]}"; do
                cases+=("--width=$width --poly=$(random_hex "$width")
                    --init=$(random_hex "$width") --refin=$refin --refout=$refout
                    --xorout=$(random_hex "$width") --algorithm=$algo")
            done
        done
    done
done

# Every catalogue model, with the algorithms in turn
i=0
while read -r model; do
    cases+=("--model=$model --algorithm=${algorithms[i % ${#algorithms[@]}]}")
    i=$(( i + 1 ))
done < <("$work/universal_crc" --list-models | sed 's/.*name="\([^"]*\)".*/\1/')

# C types wider than needed
if echo '__uint128_t x;' | $CC -std=c99 -Wpedantic -Werror -x c -fsyntax-only - 2>/dev/null; then
    for algo in "${algorithms[@]}"; do
        cases+=("--model=CRC-64/ECMA-182 --algorithm=$algo --crc-type=__uint128_t")
    done
fi
for width in 5 16 24 32; do
    for refin in false true; do
        for algo in "${algorithms[@]}"; do
            cases+=("--width=$width --poly=$(random_hex "$width")
                --init=$(random_hex "$width") --refin=$refin --refout=$refin
                --xorout=$(random_hex "$width") --algorithm=$algo
                --crc-type=uint64_t --table-type=uint64_t --name=wide")
        done
    done
done
for width in 5 12 16; do
    for refin in false true; do
        for algo in "${algorithms[@]}"; do
            cases+=("--width=$width --poly=$(random_hex "$width")
                --init=$(random_hex "$width") --refin=$refin --refout=$refin
                --xorout=$(random_hex "$width") --algorithm=$algo --table-type=uint32_t")
        done
    done
done
# Every interleave level
for level in 1 2 3 4 5 6 7 8; do
    for width in 8 16 32 64; do
        cases+=("--width=$width --poly=$(random_hex "$width") --init=$(random_hex "$width")
            --refin=$(( level % 2 )) --refout=$(( level % 2 )) --xorout=$(random_hex "$width")
            --algorithm=interleaved --interleave=$level")
    done
done
cases+=("--model=CRC-32 --algorithm=clmul --interleave=1")
cases+=("--model=CRC-64/WE --algorithm=clmul --interleave=8")
cases+=("--model=CRC-16/ARC --algorithm=xor-fold --interleave=1 --name=arc")
cases+=("--model=CRC-32 --algorithm=xor-fold --interleave=8 --name=ieee")
cases+=("--model=CRC-64/NVME --algorithm=xor-fold")
cases+=("--width=64 --poly=8563acd628fa3172 --init=1234 --refin=true --algorithm=xor-fold")
# Non-reflected folding changes byte order above eight bits.
cases+=("--width=8 --poly=9a --init=a5 --algorithm=clmul --crc-type=uint64_t")
cases+=("--width=9 --poly=12d --init=1aa --algorithm=clmul")
cases+=("--model=CRC-16/KERMIT --algorithm=word --crc-type=uint_fast16_t")
cases+=("--model=CRC-12/UMTS --algorithm=word --table-type=uint32_t")

# The augmented init of CRC-16/SPI-FUJITSU, with its check value
cases+=("--width=16 --poly=0x1021 --augmented-init=0xffff check=0xe5cc --algorithm=nibble2")

echo "Running ${#cases[@]} generated test programs with $CC, $JOBS at a time"
# One case per line; the unquoted echo joins each case's lines
# shellcheck disable=SC2086
for c in "${cases[@]}"; do echo $c; done | nl -ba |
    xargs -P "$JOBS" -L 1 bash -c 'run_case "$@"' run_case

# 64-bit ARM, under QEMU: every model with clmul, with PMULL chosen when
# compiling, without PMULL, and with Clang 19 or later, checked when running
if command -v aarch64-linux-gnu-gcc >/dev/null && command -v qemu-aarch64 >/dev/null; then
    arm_cases=("--model=CRC-16/XMODEM --algorithm=xor-fold"
               "--model=CRC-16/DNP --algorithm=xor-fold"
               "--model=CRC-32 --algorithm=xor-fold")
    while read -r model; do
        arm_cases+=("--model=$model --algorithm=clmul")
    done < <("$work/universal_crc" --list-models | sed 's/.*name="\([^"]*\)".*/\1/')
    arm_builds=("aarch64-linux-gnu-gcc|-march=armv8-a+crypto" "aarch64-linux-gnu-gcc|-march=armv8-a")
    if command -v clang >/dev/null &&
        clang_major=$(clang -dM -E -x c /dev/null | sed -n 's/^#define __clang_major__ //p') &&
        (( ${clang_major:-0} >= 19 )); then
        arm_builds+=("clang --target=aarch64-linux-gnu|-march=armv8-a")
        echo "Checking the ARM table fallback with NEON disabled"
        "$work/universal_crc" -m CRC-32 -a xor-fold |
            clang --target=aarch64-linux-gnu -mgeneral-regs-only -std=c99 -x c -fsyntax-only -
    else
        echo "Skipping the ARM test of the CPU check: it needs Clang 19 or later"
    fi
    for build in "${arm_builds[@]}"; do
        echo "Running ${#arm_cases[@]} test programs for ARM (${build/|/ }) under QEMU"
        export ARM=1 ARM_CC=${build%%|*}
        export ARM_FLAGS="-std=c99 -O1 -static ${build#*|} $warnings"
        printf '%s\n' "${arm_cases[@]}" | nl -ba |
            xargs -P "$JOBS" -L 1 bash -c 'run_case "$@"' run_case
        unset ARM ARM_CC ARM_FLAGS
    done
else
    echo "Skipping the ARM tests: aarch64-linux-gnu-gcc or qemu-aarch64 is missing"
fi

failures=0
echo "Checking the single-file output and C++"
"$work/universal_crc" --model=CRC-32C --algorithm=word --name=crc32c --test > "$work/single.c"
# shellcheck disable=SC2086
$CC $TEST_CFLAGS -o "$work/single" "$work/single.c"
if [[ $("$work/single") != OK ]]; then
    echo "FAIL: single-file output"
    failures=$((failures + 1))
fi
"$work/universal_crc" --model=CRC-16/ARC -a word -o "$work"
if ! ${CXX:-c++} -std=c++11 -Wall -Wextra -Werror -fsyntax-only -x c++ \
    -include "$work/crc.h" /dev/null; then
    echo "FAIL: C++"
    failures=$((failures + 1))
fi

if command -v avr-gcc >/dev/null; then
    echo "Checking generated tests with a 16-bit object size limit"
    "$work/universal_crc" -m CRC-64/NVME -a xor-fold --interleave=1 --test |
        avr-gcc -mmcu=atmega2560 -std=c99 -x c -fsyntax-only -
fi

echo "Checking that bad arguments are refused"
for args in "--width=0 --poly=1" "--width=65 --poly=1" "--width=16 --poly=0x1ffff" \
            "--width=8" "--poly=7" "--model=CRC-99" "--width=8 --poly=7 --init=xyz" \
            "--width=8 --poly=7 -a tab99" "--width=8 --poly=7 --name=1crc" \
            "--width=8 --poly=7 --crc-type=int;" "--model=CRC-8 check=0x00" \
            "--width=8 --poly=7 --init=1 --augmented-init=1" "--bogus" \
            "width=8 poly=7 color=red" "-b 8 -p 7" "--width=8 --poly=7 -r" \
            "--width=8 --poly=7 -a tabiw" "--width=8 --poly=7 --interleave=2" \
            "--width=8 --poly=7 -a interleaved --interleave=9" "--model=CRC-8 --name=_crc" \
            "--model=CRC-16/ARC --crc-type=uint8_t" "--model=CRC-32 --table-type=uint16_t" \
            "--model=CRC-8 --crc-type=int8_t" "--model=CRC-8 --table-type=int" \
            "--model=CRC-8 --refin true"; do
    # shellcheck disable=SC2086
    if "$work/universal_crc" $args >/dev/null 2>&1; then
        echo "FAIL: accepted: $args"
        failures=$((failures + 1))
    fi
done

if (( failures )); then
    echo "$failures FAILED"
    exit 1
fi
echo "All tests passed"
