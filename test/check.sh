#!/bin/sh
# Native smoke tests for make check. Use test/test.sh for full coverage.
set -eu

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

build/universal_crc --self-check

check() {
    echo "Testing $1 with $2"
    algo=$1 model=$2
    shift 2
    build/universal_crc --algorithm="$algo" --model="$model" --test "$@" -o "$work"
    # Allow compiler wrappers and multiple flags from make.
    # shellcheck disable=SC2086
    $CC $CPPFLAGS $CFLAGS $LDFLAGS -o "$work/test" "$work/crc.c" "$work/crc_test.c" $LDLIBS
    "$work/test"
}

check bitwise CRC-3/GSM --fixed-size=1
check xor-shift CRC-32
check xor-shift CRC-64/XZ --combine --fixed-size=4
check nibble CRC-16/XMODEM
check nibble CRC-12/UMTS --fixed-size=2
check byte CRC-8/SMBUS --fixed-size=3
check word CRC-16/MODBUS --fixed-size=7
check interleaved CRC-64/ECMA-182 --fixed-size=20
check clmul CRC-32 --combine --fixed-size=60 --fixed-size=16

# CRC-32 of "1234" followed by 2^63 zero bytes, computed by matrix squaring.
cat > "$work/long.c" <<'EOF'
#include "crc.h"
int main(void)
{
    return crc_combine(crc_calc("1234", 4), 0x4dbdf21c, UINT64_C(1) << 63) != 0x62dafcba;
}
EOF
# shellcheck disable=SC2086
$CC $CPPFLAGS $CFLAGS $LDFLAGS -o "$work/long" "$work/crc.c" "$work/long.c" $LDLIBS
"$work/long"

check xor-fold CRC-16/XMODEM
check xor-fold CRC-32/ISCSI --fixed-size=127

# Each standalone file carries the generator credit and permission notice.
build/universal_crc --language=rust --model=CRC-32 --test -o "$work"
version=$(build/universal_crc --version | awk 'NR == 1 {print $2}')
for file in crc.h crc.c crc_test.c crc.rs; do
    grep -Fxq " * Code generated with universal_crc version $version by Danjel McGougan" "$work/$file"
    grep -Fxq ' * https://www.mcgougan.se/universal_crc' "$work/$file"
    grep -Fq 'without conditions' "$work/$file"
done

if build/universal_crc --width=8 --poly=0x100 >/dev/null 2>&1; then
    echo "Accepted a polynomial wider than the register" >&2
    exit 1
else
    status=$?
    [ "$status" -eq 2 ] || exit "$status"
fi
