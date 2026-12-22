#!/bin/sh
# Compile the download away from the private headers.
set -eu
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cp build/universal_crc.c "$work/"
# shellcheck disable=SC2086
$CC $CPPFLAGS $CFLAGS $LDFLAGS -o "$work/tool" "$work/universal_crc.c" $LDLIBS
"$work/tool" --self-check

compare_stdout() {
    build/universal_crc "$@" > "$work/modular.out"
    "$work/tool" "$@" > "$work/standalone.out"
    cmp "$work/modular.out" "$work/standalone.out" || {
        echo "Different output for $*" >&2
        exit 1
    }
}

compare_stdout --help
compare_stdout --list-models

# Use fresh directories so a missing file cannot be masked by a previous case.
compare_code() {
    dir="$work/$lang-$1"
    mkdir -p "$dir/modular" "$dir/standalone"
    set -- --language="$lang" -a "$@" --combine --test
    compare_stdout "$@"
    set -- "$@" --name=packet
    build/universal_crc "$@" -o "$dir/modular"
    "$work/tool" "$@" -o "$dir/standalone"
    diff -r "$dir/modular" "$dir/standalone"
}

for lang in c rust; do
    compare_code bitwise -m CRC-3/GSM
    compare_code xor-shift -m CRC-16/ARC
    compare_code nibble -m CRC-16/XMODEM
    compare_code nibble -m CRC-12/UMTS
    compare_code byte width=15 poly=4599 init=1234 refin=true refout=false
    compare_code word -m CRC-16/MODBUS
    compare_code interleaved -m CRC-64/ECMA-182 --interleave=3
    compare_code clmul -m CRC-32/BZIP2 --cpu-detect --fixed-size=60 --fixed-size=7
    compare_code xor-fold -m CRC-32 --cpu-detect
done

# Test reproducibility from another path and reject omitted headers.
cp -R src "$work/"
CDPATH=. src/amalgamate.sh > "$work/env.c"
cmp "$work/universal_crc.c" "$work/env.c"
"$work/src/amalgamate.sh" > "$work/repeat.c"
cmp "$work/universal_crc.c" "$work/repeat.c"
echo '#include "unlisted.h"' >> "$work/src/main.c"
if "$work/src/amalgamate.sh" > /dev/null 2> "$work/error"; then
    echo "Accepted an unlisted header" >&2
    exit 1
fi
grep -q 'unlisted.h' "$work/error"
