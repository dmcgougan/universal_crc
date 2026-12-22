#!/bin/sh
# Emit the licence, private headers in dependency order, then the modules.
set -eu
CDPATH='' cd "$(dirname "$0")/.."
parts=$(cat src/manifest)

# The manifest contains one whitespace-free path per line.
# shellcheck disable=SC2086
awk '
FNR == 1 {
    if (NR > 1) print ""
    if (FILENAME ~ /\.h$/) headers[FILENAME] = 1
}
/^[[:space:]]*#[[:space:]]*include[[:space:]]*"/ {
    split($0, fields, /"/)
    if (!(("src/" fields[2]) in headers)) {
        print FILENAME ":" FNR ": header must appear earlier in src/manifest: " fields[2] | "cat >&2"
        exit 1
    }
    next
}
{ print }
' ${parts:?empty src/manifest}
