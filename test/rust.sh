#!/bin/bash
# Test generated Rust modules together so rustc only links one binary per build.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
rustc=${RUSTC:-rustc}
generator=build/universal_crc
flags=(--edition=2021 -Dwarnings)
algorithms=(bitwise xor-shift nibble byte word interleaved clmul xor-fold)
fixed=(--fixed-size={1..8} --fixed-size={16,17,60,127,255,256,257})
count=0

add_case() {
    local name=crc$count
    "$generator" --language=rust --combine --test --name="$name" -o "$work" "$@"
    echo "pub mod $name;" >> "$work/lib.rs"
    count=$((count + 1))
}

echo '#![no_std]' > "$work/lib.rs"
"$generator" --list-models | sed 's/.*name="\([^"]*\)".*/\1/' > "$work/models"
while read -r model; do
    add_case -a "${algorithms[count % ${#algorithms[@]}]}" -m "$model"
done < "$work/models"
# Same 2^63-byte suffix as the C smoke test.
cat >> "$work/lib.rs" <<EOF
#[test]
fn long_combine() {
    use crc$count::*;
    assert_eq!(combine(calc(b"1234"), 0x4dbdf21c, 1 << 63), 0x62dafcba);
}
EOF
add_case -a clmul -m CRC-32
first=$count
for algo in "${algorithms[@]}"; do
    for model in CRC-3/GSM CRC-8/ROHC CRC-12/UMTS CRC-16/MODBUS CRC-24/OPENPGP \
                 CRC-32 CRC-40/GSM CRC-64/XZ; do
        add_case -a "$algo" -m "$model"
    done
    add_case -a "$algo" width=15 poly=4599 init=1234 refin=true refout=false xorout=abc "${fixed[@]}"
done
for n in {1..8}; do
    add_case -a clmul --interleave="$n" -m CRC-64/WE
    add_case -a interleaved --interleave="$n" -m CRC-32 --fixed-size=7 --fixed-size=60
done
# Force the 32-bit reducer in temporary modules on any host.
for model in CRC-16/ARC CRC-24/LTE-B; do
    file="$work/crc$count.rs"
    add_case -a xor-shift -m "$model"
    grep -q 'fn reduce_bulk(x: u32)' "$file"
    sed 's/target_pointer_width = "64"/any()/g' \
        "$file" > "$work/shift.rs"
    mv "$work/shift.rs" "$file"
done
add_case -a xor-shift -m CRC-16/NRSC-5
add_case -a xor-shift -m CRC-12/GSM
add_case -a xor-shift -m CRC-24/LTE-B
add_case -a xor-shift width=1 poly=1 init=1 refin=true
add_case -a xor-shift width=17 poly=132ae init=12345 refout=true
add_case -a xor-shift width=24 poly=0 init=abcdef
add_case -a xor-shift width=32 poly=71f47e4a init=12345678
add_case -a xor-shift width=64 poly=0 init=1234 refin=true
add_case -a xor-shift width=33 poly=100000000 init=1
add_case -a xor-shift width=64 poly=ffffffffffffffff refin=true
add_case -a xor-shift width=32 poly=80000000 refin=true
echo "pub mod crc$count;" > "$work/arm_crc.rs"
add_case -a clmul --interleave=8 -m CRC-32C
add_case -a xor-fold -m CRC-32 --max-vector-bits=128
add_case -a xor-fold -m CRC-32 --max-vector-bits=256
echo "pub mod crc$count;" >> "$work/arm_crc.rs"
add_case -a xor-fold width=32 poly=04c11db7 refin=true refout=false init=12345678 xorout=87654321 --fixed-size=60
echo "pub mod crc$count;" >> "$work/arm_crc.rs"
add_case -a clmul -m CRC-32/BZIP2 --fixed-size=60
echo "pub mod crc$count;" >> "$work/arm_crc.rs"
add_case -a xor-fold width=32 poly=1edc6f41 refin=false refout=true init=12345678 xorout=87654321 --fixed-size=12
add_case -a xor-fold --interleave=1 -m CRC-16/ARC
add_case -a xor-fold --interleave=8 -m CRC-32
add_case -a clmul width=8 poly=9a init=a5 refin=false refout=true xorout=0 "${fixed[@]}"
add_case -a clmul width=9 poly=12d init=1aa refin=false refout=false xorout=0 "${fixed[@]}"
add_case -a clmul width=1 poly=1 init=1 refin=true refout=true xorout=0 "${fixed[@]}"
add_case -a clmul width=64 poly=42f0e1eba9ea3692 init=1 refin=true refout=true xorout=0 "${fixed[@]}"
add_case -a clmul width=33 poly=100000000 init=1 refout=true "${fixed[@]}"
for model in CRC-8/DARC CRC-8/SMBUS CRC-16/ARC CRC-24/LTE-B CRC-32/BZIP2; do
    add_case -a clmul -m "$model" --fixed-size={9..15}
done
add_case -a xor-fold width=17 poly=132ae init=12345 refout=true --fixed-size={9..16}
add_case -a clmul width=31 poly=0 init=12345 refin=true --fixed-size=9
add_case -a clmul -m CRC-64/ECMA-182 "${fixed[@]}"
add_case -a clmul -m CRC-32 --fixed-size=65535 "${fixed[@]}"
for algo in xor-shift word interleaved; do
    add_case -a "$algo" -m CRC-64/XZ --fixed-size={1..8} --fixed-size={10,11,15,62,63,64,65}
    add_case -a "$algo" -m CRC-64/ECMA-182 --fixed-size={1..8} --fixed-size={10,11,15,62,63,64,65}
done

# Unused fixed helpers in private modules must compile with warnings denied.
opts=(--language=rust -m CRC-32 -a clmul --fixed-size=60 -o "$work")
"$generator" "${opts[@]}" --name=neither
"$generator" "${opts[@]}" --name=calc_only
"$generator" "${opts[@]}" --name=update_only --fixed-size=17
cat >> "$work/lib.rs" <<'EOF'
mod neither;
mod calc_only;
mod update_only;
pub use neither::calc;
pub use calc_only::calc_60;
pub use update_only::update_60;
EOF

add_case -a clmul -m CRC-64/XZ --tune=cortex-a76 --fixed-size=60
add_case -a clmul -m CRC-64/ECMA-182 --tune=cortex-a76
add_case -a xor-fold -m CRC-64/NVME --tune=cortex-a76

# Exercise the split_at loop for groups whose size is not a power of two.
# shellcheck disable=SC2046,SC2086
${CC:-cc} -std=c99 -DCLMUL_BLOCKS=5 -o "$work/five" $(grep '\.c$' src/manifest)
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
models=(CRC-3/GSM CRC-32 CRC-8/ROHC CRC-16/MODBUS CRC-24/OPENPGP CRC-32 CRC-64/XZ CRC-32)
for i in "${!algorithms[@]}"; do
    args=(-m "${models[i]}" -a "${algorithms[i]}")
    "$generator" "${args[@]}" -o "$work"
    ${CC:-cc} -O2 "$work/compare.c" "$work/crc.c" -o "$work/compare"
    expected=$("$work/compare")
    cat >> "$work/compare.rs" <<EOF
    {
        use crc$count::*;
        assert_eq!(calc(data), $expected);
        let (a, b) = data.split_at(509);
        assert_eq!(combine(calc(a), calc(b), b.len() as u64), $expected);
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
"$generator" --language=rust --name="crc$first" --combine --test -a bitwise -m CRC-3/GSM |
    cmp - "$work/crc$first.rs"
for args in '--language=rust --cpu-detect -a byte' \
            '--language=unknown' '--language=rust --crc-type=uint32_t' \
            '--language=rust --table-type=u32'; do
    # shellcheck disable=SC2086
    if "$generator" -m CRC-32 $args >/dev/null 2>&1; then
        echo "Unexpected success: $args" >&2
        exit 1
    fi
done

# The client hook must work in an ordinary module without std or Cargo.
mkdir "$work/detect"
cp test/detect.rs test/available.rs "$work/detect/"
opts=(--language=rust --cpu-detect --combine -a xor-fold -m CRC-32 --fixed-size=12 --fixed-size=60 --fixed-size=4097)
"$generator" "${opts[@]}" -o "$work/detect"
"$generator" "${opts[@]}" | cmp - "$work/detect/crc.rs"
"$generator" --language=rust --cpu-detect -a clmul -m CRC-64/XZ --name=plain --test -o "$work/detect"

cp test/available.rs "$work/"
echo 'include!("available.rs");' >> "$work/lib.rs"
# Exercise each folding schedule against independently generated test vectors.
for args in '-m CRC-64/XZ --tune=cortex-a76' '-m CRC-32' '-m CRC-32/BZIP2' '-m CRC-16/ARC' '-m CRC-3/GSM' \
            'width=32 poly=1edc6f41 refin=false refout=true init=12345678 xorout=87654321' \
            'width=64 poly=1 refin=true refout=false' 'width=64 poly=0'; do
    name=crc$count
    # shellcheck disable=SC2086
    add_case --cpu-detect -a xor-fold --fixed-size=9 --fixed-size=31 --fixed-size=60 $args
    echo "detector!($name);" >> "$work/lib.rs"
done

cd "$work"
if command -v rustfmt >/dev/null; then
    rustfmt --edition=2021 --check crc*.rs detect/{crc,plain}.rs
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
cross=no
if command -v aarch64-linux-gnu-gcc >/dev/null && command -v qemu-aarch64 >/dev/null &&
    compgen -G "$("$arm" --print target-libdir --target="$target")/libcore-*.rlib" >/dev/null; then
    cross=yes
    for feature in -aes,-crc +aes,-crc -aes,+crc +aes,+crc; do
        echo "Testing ARM64 ($feature)"
        suite=lib.rs
        if [[ $feature == *,+crc ]]; then suite=arm_crc.rs; fi
        "$arm" "${flags[@]}" --target="$target" -C linker=aarch64-linux-gnu-gcc \
            -C target-feature="$feature,+crt-static" -O --test "$suite" -o arm
        qemu-aarch64 ./arm --quiet
    done
else
    echo "Skipping ARM64 Rust tests (requires target libraries, cross GCC and QEMU)"
fi

# Use separate processes for each mask and for concurrent initialisation.
cd detect
echo "Testing Rust runtime detection"
"$rustc" "${flags[@]}" --crate-type=lib detect.rs
if "$rustc" "${flags[@]}" --crate-type=lib crc.rs 2>missing; then
    echo "Missing CpuDetect impl accepted" >&2
    exit 1
fi
grep -q 'CpuDetect' missing
# Observe the selected kernels in this temporary copy only.
awk '
    /CACHE.store/ { print "                assert_eq!(bits & !(READY | USEFUL), 0);" }
    { print }
    /fn portable\(/        { print "    crate::ROUTES.fetch_or(1, crate::Relaxed);" }
    /unsafe fn basic\(/    { print "    crate::ROUTES.fetch_or(2, crate::Relaxed);" }
    /unsafe fn shuffle\(/  { print "    crate::ROUTES.fetch_or(4, crate::Relaxed);" }
    /unsafe fn wide_xor\(/ { print "    crate::ROUTES.fetch_or(256, crate::Relaxed);" }
    /unsafe fn wide\(/     { print "    crate::ROUTES.fetch_or(128, crate::Relaxed);" }
    /unsafe fn xor_fold\(/ { print "    crate::ROUTES.fetch_or(8, crate::Relaxed);" }
    /unsafe fn hw_crc\(/   { print "    crate::ROUTES.fetch_or(32, crate::Relaxed);" }
    /unsafe fn hybrid\(/   { print "    crate::ROUTES.fetch_or(64, crate::Relaxed);" }
    /unsafe fn fast\(/     { print "    crate::ROUTES.fetch_or(16, crate::Relaxed);" }
' crc.rs >instrumented.rs
mv instrumented.rs crc.rs
"$rustc" "${flags[@]}" --test detect.rs -o debug
./debug --exact concurrent
./debug plain::
"$rustc" "${flags[@]}" --test -O detect.rs -o generic
for mask in {0..15} 16 24 31 39 71 99 103 255; do
    CRC_MASK=$mask ./generic --exact routes --quiet
done
"$rustc" "${flags[@]}" --test -O -C target-cpu=native detect.rs -o native
./native --exact routes
if grep -Fqx 'target_feature="pclmulqdq"' <<< "$native"; then
    "$rustc" "${flags[@]}" --test -O -C target-feature=+pclmulqdq detect.rs -o partial
    CRC_MASK=6 ./partial --exact routes
fi

if [[ $cross == yes ]]; then
    "$arm" "${flags[@]}" --target="$target" -C linker=aarch64-linux-gnu-gcc \
        -C target-feature=-aes,+crt-static -O --test detect.rs -o arm
    for mask in 0 8 16 24 32 56; do
        CRC_MASK=$mask qemu-aarch64 ./arm --exact routes
    done
fi
