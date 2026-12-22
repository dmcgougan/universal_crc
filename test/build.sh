#!/bin/sh
# Check incremental builds in isolation, recording each compiler output.
set -eu
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp -R Makefile src "$work/"
(
    cd "$work"
    cat > cc.sh <<'SCRIPT'
set -eu
while [ "$1" != -o ]; do shift; done
touch "$2"
echo "$2" >> log
SCRIPT

    sed -n 's|^src/\(.*\)\.c$|build/\1.o|p' src/manifest > all
    echo build/universal_crc > link-only
    cat link-only >> all
    sort -o all all
    : > none

    check() {
        : > log
        make -s -j4
        sort log | diff -u "$1" -
    }

    export CC='sh cc.sh' CPPFLAGS='' CFLAGS=-Os LDFLAGS='' LDLIBS=''
    check all
    check none
    touch src/emit_rust.c
    CPPFLAGS=-DCLMUL_BLOCKS=5
    check all
    CFLAGS="-O2 -DNAME='\"two words\"'"
    check all
    check none
    CC='sh ./cc.sh'
    check all
    LDFLAGS=-s
    check link-only
    LDLIBS=-lm
    check link-only
    check none
)
