#!/bin/bash
# Test generated Rust modules together so rustc only links one binary per build.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
rustc=${RUSTC:-rustc}
generator=./universal_crc
flags=(--edition=2021 -Dwarnings)
algorithms=(bitwise nibble nibble2 byte word interleaved clmul xor-fold)
count=0

add_case() {
    local name=crc$count
    "$generator" --language=rust --test --name="$name" -o "$work" "$@"
    echo "pub mod $name;" >> "$work/lib.rs"
    count=$((count + 1))
}

echo '#![no_std]' > "$work/lib.rs"
./universal_crc --list-models | sed 's/.*name="\([^"]*\)".*/\1/' > "$work/models"
while read -r model; do
    add_case -a "${algorithms[count % ${#algorithms[@]}]}" -m "$model"
done < "$work/models"
first=$count
for algo in "${algorithms[@]}"; do
    for model in CRC-3/GSM CRC-8/ROHC CRC-12/UMTS CRC-16/MODBUS CRC-24/OPENPGP \
                 CRC-32 CRC-40/GSM CRC-64/XZ; do
        add_case -a "$algo" -m "$model"
    done
    add_case -a "$algo" width=15 poly=4599 init=1234 refin=true refout=false xorout=abc
done
for n in {1..8}; do
    add_case -a clmul --interleave="$n" -m CRC-64/WE
    add_case -a interleaved --interleave="$n" -m CRC-32
done
add_case -a clmul --interleave=8 -m CRC-32C
add_case -a xor-fold --interleave=1 -m CRC-16/ARC
add_case -a xor-fold --interleave=8 -m CRC-32
add_case -a clmul width=8 poly=9a init=a5 refin=false refout=true xorout=0
add_case -a clmul width=9 poly=12d init=1aa refin=false refout=false xorout=0
add_case -a clmul width=1 poly=1 init=1 refin=true refout=true xorout=0
add_case -a clmul width=64 poly=42f0e1eba9ea3692 init=1 refin=true refout=true xorout=0

# Exercise the split_at loop for groups whose size is not a power of two.
${CC:-cc} -std=c99 -DCLMUL_BLOCKS=5 universal_crc.c -o "$work/five"
generator="$work/five" add_case -a clmul -m CRC-32

# Compare one-shot C with one-shot and streaming Rust on an unaligned slice.
cat > "$work/compare.c" <<'EOF'
#include <stdio.h>
#include "crc.h"

static unsigned char data[1024 * 1024 + 4];

int main(void)
{
    for (size_t i = 0; i < sizeof(data); i++)
        data[i] = (unsigned char)(i ^ (i >> 8) ^ (i >> 16));
    printf("%llu\n", (unsigned long long)crc_calc(data + 1, sizeof(data) - 1));
    return 0;
}
EOF
cat >> "$work/compare.rs" <<'EOF'
#[cfg(test)]
extern crate std;

#[test]
fn compare_with_c() {
    let data: std::vec::Vec<_> = (0..1_048_580usize)
        .map(|i| (i ^ (i >> 8) ^ (i >> 16)) as u8)
        .collect();
    let data = &data[1..];
EOF
models=(CRC-3/GSM CRC-8/ROHC CRC-12/UMTS CRC-16/MODBUS CRC-24/OPENPGP CRC-32 CRC-64/XZ CRC-32)
for i in "${!algorithms[@]}"; do
    args=(-m "${models[i]}" -a "${algorithms[i]}")
    ./universal_crc "${args[@]}" -o "$work"
    ${CC:-cc} -O2 "$work/compare.c" "$work/crc.c" -o "$work/compare"
    expected=$("$work/compare")
    cat >> "$work/compare.rs" <<EOF
    {
        use crc$count::*;
        assert_eq!(calc(data), $expected);
        assert_eq!(finalize(data.chunks(509).fold(init(), update)), $expected);
    }
EOF
    add_case "${args[@]}"
done
cat >> "$work/compare.rs" <<'EOF'
}

#[test]
fn xor_fold_boundaries() {
    let data: std::vec::Vec<_> = (0..3 * 1024 * 1024usize)
        .map(|i| (i ^ (i >> 8) ^ (i >> 16)) as u8)
        .collect();
    macro_rules! check {
        ($module:ident, $($edge:expr),+) => {{
            use $module::*;
            let seed = update(init(), &data[..37]);
            let input = &data[1..];
            let mut want = seed;
            let mut prev = 0usize;
            let mut points = [65536usize, $($edge),+];
            points.sort_unstable();
            for edge in points {
                if edge == 0 { continue; }
                for len in prev.max(edge - 1)..=edge + 17 {
                    want = input[prev..len].iter().copied().fold(want, next);
                    prev = len;
                    let bytes = &input[..len];
                    let (a, b) = bytes.split_at(len / 3);
                    assert_eq!(update(seed, bytes), want, "length {len}");
                    assert_eq!(update(update(seed, a), b), want, "split length {len}");
                }
            }
        }};
    }
EOF
while read -r points args; do
    [[ $points == '#'* ]] && continue
    name=crc$count
    # shellcheck disable=SC2086
    add_case -a xor-fold $args
    if [[ $points != 0 ]]; then
        grep -Fq "if data.len() >= ${points%%,*} {" "$work/$name.rs"
    else
        grep -Fq 'No XOR schedule selected' "$work/$name.rs"
    fi
    echo "    check!($name, $points);" >> "$work/compare.rs"
done < test/fold.txt
echo '}' >> "$work/compare.rs"
cat "$work/compare.rs" >> "$work/lib.rs"

# stdout and -o must produce the same module.
./universal_crc --language=rust --name="crc$first" --test -a bitwise -m CRC-3/GSM |
    cmp - "$work/crc$first.rs"
for args in '--language=unknown' '--language=rust --crc-type=uint32_t' \
            '--language=rust --table-type=u32'; do
    # shellcheck disable=SC2086
    if ./universal_crc -m CRC-32 $args >/dev/null 2>&1; then
        echo "Unexpected success: $args" >&2
        exit 1
    fi
done

cd "$work"
if command -v rustfmt >/dev/null; then
    rustfmt --edition=2021 --check crc*.rs
fi
echo "Checking $count no_std modules"
"$rustc" "${flags[@]}" --crate-type=lib lib.rs
echo "Testing debug build"
"$rustc" "${flags[@]}" --test lib.rs -o debug
./debug --quiet
optimised() {
    echo "Testing optimised native build $*"
    "$rustc" "${flags[@]}" --test -O -C target-cpu=native "$@" lib.rs -o optimised
    ./optimised --quiet
}

native=$("$rustc" --print cfg -C target-cpu=native)
if grep -Fqx 'target_arch="x86_64"' <<< "$native"; then
    optimised -C target-feature=-pclmulqdq
    if grep -Fqx 'target_feature="pclmulqdq"' <<< "$native"; then
        optimised -C target-feature=+pclmulqdq,-ssse3
        if grep -Fqx 'target_feature="ssse3"' <<< "$native"; then
            optimised -C target-feature=+pclmulqdq,+ssse3
            if grep -Fqx 'target_feature="avx2"' <<< "$native"; then
                optimised -C target-feature=+pclmulqdq,+ssse3,-avx2
            fi
        fi
    fi
else
    optimised
fi

# A separate compiler can supply the cross target without changing the native build.
arm=${ARM_RUSTC:-$rustc}
target=aarch64-unknown-linux-gnu
if command -v aarch64-linux-gnu-gcc >/dev/null && command -v qemu-aarch64 >/dev/null &&
    compgen -G "$("$arm" --print target-libdir --target="$target")/libcore-*.rlib" >/dev/null; then
    for feature in -aes +aes; do
        echo "Testing ARM64 ($feature)"
        "$arm" "${flags[@]}" --target="$target" -C linker=aarch64-linux-gnu-gcc \
            -C target-feature="$feature,+crt-static" -O --test lib.rs -o arm
        qemu-aarch64 ./arm --quiet
    done
else
    echo "Skipping ARM64 Rust tests (requires target libraries, cross GCC and QEMU)"
fi
