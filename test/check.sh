#!/bin/sh
# Native smoke tests for make check. Use test/test.sh for full coverage.
set -eu

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

./universal_crc --self-check

check() {
    echo "Testing $1 with $2"
    ./universal_crc --algorithm="$1" --model="$2" --test -o "$work"
    # Allow compiler wrappers and multiple flags from make.
    # shellcheck disable=SC2086
    $CC $CPPFLAGS $CFLAGS $LDFLAGS -o "$work/test" "$work/crc.c" "$work/crc_test.c" $LDLIBS
    "$work/test"
}

check bitwise CRC-3/GSM
check nibble CRC-16/XMODEM
check nibble2 CRC-12/UMTS
check byte CRC-8/SMBUS
check word CRC-16/MODBUS
check interleaved CRC-64/ECMA-182
check clmul CRC-32
check xor-fold CRC-16/XMODEM
check xor-fold CRC-32/ISCSI

# Each standalone file carries the generator credit and permission notice.
./universal_crc --language=rust --model=CRC-32 --test -o "$work"
version=$(./universal_crc --version | awk 'NR == 1 {print $2}')
for file in crc.h crc.c crc_test.c crc.rs; do
    grep -Fxq " * Code generated with universal_crc version $version by Danjel McGougan" "$work/$file"
    grep -Fxq ' * https://www.mcgougan.se/universal_crc' "$work/$file"
    grep -Fq 'without conditions' "$work/$file"
done

if ./universal_crc --width=8 --poly=0x100 >/dev/null 2>&1; then
    echo "Accepted a polynomial wider than the register" >&2
    exit 1
else
    status=$?
    [ "$status" -eq 2 ] || exit "$status"
fi
