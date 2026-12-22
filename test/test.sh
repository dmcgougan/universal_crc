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
# shellcheck disable=SC2046,SC2086
$CC -std=c99 -O2 $warnings -o "$work/universal_crc" $(grep '\.c$' src/manifest)

echo "Checking the built-in models"
"$work/universal_crc" --self-check

# An ineffective profile must also disappear from the reproduction command.
for lang in c rust; do
    for args in '-a byte -m CRC-64/XZ' '-a clmul -m CRC-16/XMODEM' \
                '-a clmul -m CRC-32' '-a xor-fold -m CRC-16/ARC'; do
        # shellcheck disable=SC2086
        "$work/universal_crc" --language="$lang" $args >"$work/generic"
        # shellcheck disable=SC2086
        "$work/universal_crc" --language="$lang" $args --tune=cortex-a76 | cmp - "$work/generic"
    done
    opts=(--language="$lang" -m CRC-32 -a xor-fold)
    for cap in 128 256 512; do
        "$work/universal_crc" "${opts[@]}" --max-vector-bits="$cap" >"$work/$cap"
    done
    "$work/universal_crc" "${opts[@]}" | cmp - "$work/512"
    grep -q 'wide_xor(' "$work/512"
    grep -q '_mm512_' "$work/512"
    grep -q '_mm256_' "$work/256"
    if grep -q '_mm512_' "$work/256" || grep -Eq '_mm(256|512)_' "$work/128"; then
        echo "Generated vectors exceed requested width" >&2
        exit 1
    fi
    opts=(--language="$lang" -m CRC-64/XZ -a clmul)
    "$work/universal_crc" "${opts[@]}" >"$work/generic"
    "$work/universal_crc" "${opts[@]}" --tune=generic | cmp - "$work/generic"
    "$work/universal_crc" "${opts[@]}" --tune=cortex-a76 >"$work/tuned"
    grep -q -- '--tune=cortex-a76' "$work/tuned"
    grep -q 'Algorithm: clmul (cortex-a76)' "$work/tuned"
    lanes=9
    if [[ $lang == rust ]]; then lanes=12; fi
    grep -qi "k$((128 * lanes))" "$work/tuned"
    "$work/universal_crc" --language="$lang" -m CRC-64/ECMA-182 -a clmul --tune=cortex-a76 >"$work/tuned"
    grep -qi 'k1280' "$work/tuned"
    "$work/universal_crc" --language="$lang" -m CRC-16/ARC -a clmul --tune=cortex-a76 >"$work/tuned"
    grep -qi 'k896' "$work/tuned"
done

# Exercise the lifted loop even on a 64-bit host.
for model in CRC-16/ARC CRC-24/LTE-B; do
    "$work/universal_crc" -m "$model" -a xor-shift --test -o "$work"
    grep -q 'uint32_t crc_reduce_bulk' "$work/crc.c"
    sed 's/UINTPTR_MAX/UINT16_MAX/g' "$work/crc.c" > "$work/shift.c"
    # shellcheck disable=SC2086
    $CC $TEST_CFLAGS -o "$work/shift" "$work/shift.c" "$work/crc_test.c"
    "$work/shift"
done

check_bounds() {
    local algo=$1 points=$2
    shift 2
    echo "Checking $algo buffer boundaries for $*"
    "$work/universal_crc" -a "$algo" -o "$work" "${fixed[@]}" "$@"
    if [[ ${1:-} == --cpu-detect || ${1:-} == --max-vector-bits=* ]]; then shift; fi
    "$work/universal_crc" -a bitwise --name=slow -o "$work" "$@"
    if [[ $algo == xor-fold && $points != 0 ]]; then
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
    sizes=({1..8} 15 16 17 31 60 255 256 257)
    printf 'FIXED(%s)\n' "${sizes[@]}" > "$work/fixed.inc"
    fixed=("${sizes[@]/#/--fixed-size=}")
    check_bounds xor-shift 0 -m CRC-32
    check_bounds xor-shift 0 -m CRC-16/ARC
    check_bounds xor-shift 0 -m CRC-24/LTE-B
    check_bounds xor-shift 0 -m CRC-64/ECMA-182
    check_bounds word 0 -m CRC-16/ARC
    check_bounds word 0 -m CRC-64/XZ
    check_bounds word 0 -m CRC-32/ISO-HDLC
    check_bounds interleaved 0 -m CRC-32/BZIP2
    check_bounds interleaved 0 -m CRC-64/XZ
    check_bounds interleaved 0 -m CRC-64/ECMA-182
    check_bounds clmul 1024,1500 -m CRC-32/ISO-HDLC
    check_bounds clmul 1024,1500 -m CRC-64/XZ
    check_bounds clmul 1024,1500 -m CRC-64/ECMA-182
    check_bounds clmul 1024,1500 width=33 poly=100000000 init=1
    check_bounds clmul 0 -m CRC-32/BZIP2
    check_bounds clmul 0 --cpu-detect -m CRC-3/GSM
    check_bounds clmul 0 --cpu-detect -m CRC-32/BZIP2
    check_bounds clmul 0 --cpu-detect -m CRC-64/XZ
    # Check both overlapping loads against guard pages for every prefix length.
    sizes=({9..15})
    printf 'FIXED(%s)\n' "${sizes[@]}" > "$work/fixed.inc"
    fixed=("${sizes[@]/#/--fixed-size=}")
    check_bounds clmul 960,1200 -m CRC-32
    check_bounds clmul 0 --cpu-detect -m CRC-32/BZIP2
    check_bounds clmul 0 -m CRC-8/SMBUS
    check_bounds clmul 0 -m CRC-16/ARC
    check_bounds clmul 0 -m CRC-24/BLE
    # The long XOR-fold cases exercise their own boundary lengths.
    fixed=()
    : > "$work/fixed.inc"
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
    if ! "$work/universal_crc" -o "$dir" --combine --test "$@" 2>"$dir/log" ||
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

algorithms=(bitwise xor-shift nibble byte word interleaved clmul xor-fold)
echo "Checking --cpu-detect option combinations"
for lang in c c99 rust; do
    for algo in "${algorithms[@]}"; do
        status=0
        "$work/universal_crc" -m CRC-32 --cpu-detect --language="$lang" -a "$algo" \
            >/dev/null 2>&1 || status=$?
        expected=2
        if [[ $algo == clmul || $algo == xor-fold ]]; then expected=0; fi
        if (( status != expected )); then
            echo "FAIL: --cpu-detect --language=$lang -a $algo returned $status"
            exit 1
        fi
    done
done
bash test/detect.sh "$work"
bash test/fixed.sh "$work"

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

# Local table pointers must not hide a caller's typedefs.
printf 'typedef unsigned long t0;\ntypedef unsigned long t1;\n' > "$work/types.h"
"$work/universal_crc" -m CRC-32 -a word --crc-type=t0 --table-type=t1 --test -o "$work"
# shellcheck disable=SC2086
$CC $TEST_CFLAGS -include "$work/types.h" "$work/crc.c" "$work/crc_test.c" -o "$work/types"
"$work/types"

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
                --crc-type=uint64_t --table-type=uint64_t --name=wide
                --fixed-size=4 --fixed-size=7 --fixed-size=17")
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
# Exercise the longest accepted prefix and reject one more character below.
prefix=abcdefghij012345678901234567890123456789
cases+=("--model=CRC-32 --algorithm=interleaved --interleave=8 --name=$prefix")

# Every length in the short CLMUL range, plus both boundaries.
for ((first=1; first<=257; first+=16)); do
    sizes=()
    for ((i=first; i<first+16; i++)); do sizes+=("--fixed-size=$i"); done
    cases+=("--model=CRC-32 --algorithm=clmul ${sizes[*]}")
done
cases+=("--width=33 --poly=100000000 --init=1 --refout=true --algorithm=clmul
    --fixed-size=17 --fixed-size=60 --fixed-size=127")
cases+=("--model=CRC-64/ECMA-182 --algorithm=clmul --fixed-size=31 --fixed-size=96")

prefix_sizes=(--fixed-size={9..15})
for model in CRC-8/DARC CRC-16/XMODEM CRC-24/LTE-B CRC-32/BZIP2; do
    cases+=("--model=$model --algorithm=xor-fold ${prefix_sizes[*]}")
done
cases+=("--width=17 --poly=132ae --init=12345 --refout=true --crc-type=uint64_t
    --algorithm=clmul ${prefix_sizes[*]}")
cases+=("--width=31 --poly=0 --init=12345 --refin=true --algorithm=clmul ${prefix_sizes[*]}")

# A short update can leave some of the incoming register unconsumed.
short=(--fixed-size={1..8} --fixed-size={10,11,15,62,63,64,65})
for algo in xor-shift word interleaved; do
    for model in CRC-64/XZ CRC-64/ECMA-182; do
        cases+=("--model=$model --algorithm=$algo ${short[*]}")
    done
done

# Zero, even and dense polynomials exercise different XOR shift plans.
cases+=("--algorithm=xor-shift --model=CRC-16/NRSC-5")
cases+=("--algorithm=xor-shift --model=CRC-12/GSM")
cases+=("--algorithm=xor-shift --width=1 --poly=1 --init=1 --refin=true")
cases+=("--algorithm=xor-shift --width=17 --poly=132ae --init=12345 --refout=true")
cases+=("--algorithm=xor-shift --width=24 --poly=0 --init=abcdef")
cases+=("--algorithm=xor-shift --width=32 --poly=71f47e4a --init=12345678")
cases+=("--algorithm=xor-shift --width=64 --poly=0 --init=1234 --refin=true")
cases+=("--algorithm=xor-shift --width=33 --poly=100000000 --init=1")
cases+=("--algorithm=xor-shift --width=64 --poly=ffffffffffffffff --refin=true")
cases+=("--algorithm=xor-shift --width=32 --poly=80000000 --refin=true")

# Every interleave level
for level in 1 2 3 4 5 6 7 8; do
    for width in 8 16 32 64; do
        cases+=("--width=$width --poly=$(random_hex "$width") --init=$(random_hex "$width")
            --refin=$(( level % 2 )) --refout=$(( level % 2 )) --xorout=$(random_hex "$width")
            --algorithm=interleaved --interleave=$level --fixed-size=7 --fixed-size=60")
    done
done
cases+=("--model=CRC-32 --algorithm=clmul --interleave=1")
cases+=("--model=CRC-32 --algorithm=xor-fold --max-vector-bits=128")
cases+=("--model=CRC-32 --algorithm=xor-fold --max-vector-bits=256")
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
cases+=("--width=16 --poly=0x1021 --augmented-init=0xffff check=0xe5cc --algorithm=nibble")

echo "Running ${#cases[@]} generated test programs with $CC, $JOBS at a time"
# One case per line; the unquoted echo joins each case's lines
# shellcheck disable=SC2086
for c in "${cases[@]}"; do echo $c; done | nl -ba |
    xargs -P "$JOBS" -L 1 bash -c 'run_case "$@"' run_case

# 64-bit ARM, under QEMU: every model with clmul, with PMULL chosen when
# compiling, without PMULL, and with Clang 19 or later, checked when running
if command -v aarch64-linux-gnu-gcc >/dev/null && command -v qemu-aarch64 >/dev/null; then
    # Exercise the scalar and hybrid ARM paths with custom initial and final states.
    for feature in +crc +crypto+crc; do
        export ARM=1 ARM_CC=aarch64-linux-gnu-gcc
        export ARM_FLAGS="-std=c99 -O1 -static -march=armv8-a$feature $warnings"
        run_case 0 --algorithm=clmul -m CRC-32C --crc-type=uint64_t --fixed-size={4..16} --fixed-size={60,63,64}
        run_case 1 --algorithm=xor-fold --name=packet width=32 poly=04c11db7 \
            refin=true refout=false init=12345678 xorout=87654321 --fixed-size={7,8,12,15,20,61,62,65}
        run_case 2 --algorithm=clmul -m CRC-32/BZIP2 --crc-type=uint64_t --fixed-size={4..16} --fixed-size={60,63,64}
        run_case 3 --algorithm=xor-fold width=32 poly=1edc6f41 refin=false refout=true \
            init=12345678 xorout=87654321 --fixed-size={7,8,12,15,20,61,62,65}
        unset ARM ARM_CC ARM_FLAGS
    done
    arm_cases=("--model=CRC-64/XZ --algorithm=clmul --tune=cortex-a76 --fixed-size=60"
               "--model=CRC-64/ECMA-182 --algorithm=clmul --tune=cortex-a76"
               "--model=CRC-64/NVME --algorithm=xor-fold --tune=cortex-a76"
               "--model=CRC-16/ARC --algorithm=xor-shift"
               "--model=CRC-24/LTE-B --algorithm=xor-shift"
               "--model=CRC-16/XMODEM --algorithm=xor-fold"
               "--model=CRC-16/DNP --algorithm=xor-fold"
               "--model=CRC-16/ARC --algorithm=xor-fold"
               "--model=CRC-16/CMS --algorithm=xor-fold"
               "--model=CRC-10/ATM --algorithm=xor-fold"
               "--model=CRC-32/CD-ROM-EDC --algorithm=xor-fold"
               "--algorithm=xor-fold width=16 poly=4006 init=ab23 refin=true"
               "--model=CRC-32 --algorithm=xor-fold --fixed-size=60 --fixed-size=4097")
    while read -r model; do
        arm_cases+=("--model=$model --algorithm=clmul --fixed-size=9 --fixed-size=12 \
                    --fixed-size=20 --fixed-size=60 --fixed-size=96 --fixed-size=256")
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
"$work/universal_crc" --model=CRC-32C --algorithm=word --name=crc32c --combine --test > "$work/single.c"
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
    for hook in "" --cpu-detect; do
        "$work/universal_crc" -m CRC-64/NVME -a xor-fold --interleave=1 --combine --test \
            --fixed-size=65535 --fixed-size=17 ${hook:+"$hook"} |
            avr-gcc -mmcu=atmega2560 -std=c99 -x c -fsyntax-only -
    done
fi

echo "Checking that bad arguments are refused"
for args in "--model=CRC-32 --tune=unknown" "--model=CRC-32 --name=${prefix}x" \
            "--width=0 --poly=1" "--width=65 --poly=1" "--width=16 --poly=0x1ffff" \
            "--width=8" "--poly=7" "--model=CRC-99" "--width=8 --poly=7 --init=xyz" \
            "--model=CRC-32 -a nibble2" "--width=8 --poly=7 -a tab99" "--width=8 --poly=7 --name=1crc" \
            "--width=8 --poly=7 --crc-type=int;" "--model=CRC-8 check=0x00" \
            "--width=8 --poly=7 --init=1 --augmented-init=1" "--bogus" \
            "width=8 poly=7 color=red" "-b 8 -p 7" "--width=8 --poly=7 -r" \
            "--width=8 --poly=7 -a tabiw" "--width=8 --poly=7 --interleave=2" \
            "--width=8 --poly=7 -a interleaved --interleave=9" "--model=CRC-8 --name=_crc" \
            "--model=CRC-16/ARC --crc-type=uint8_t" "--model=CRC-32 --table-type=uint16_t" \
            "--model=CRC-8 --crc-type=int8_t" "--model=CRC-8 --table-type=int" \
            "-m CRC-32 -a byte --max-vector-bits=128" "-m CRC-32 -a clmul --max-vector-bits=192" \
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
