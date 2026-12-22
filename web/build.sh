#!/bin/bash
#
# Builds the web page into web/build: universal_crc compiled to WebAssembly,
# the page with the version and help text filled in, and the C source to
# download. Needs clang with a WASI sysroot (Debian and Ubuntu: clang lld
# wasi-libc libclang-rt-dev-wasm32) and a native C compiler.
#
# Usage: web/build.sh [--preview]
# --preview marks the page as a preview, for the local network.

set -euo pipefail

preview=
if [[ ${1:-} == --preview ]]; then
    preview=1
elif [[ $# -gt 0 ]]; then
    echo "Usage: web/build.sh [--preview]" >&2
    exit 2
fi

cd "$(dirname "$0")/.."
out=web/build
CC=${CC:-cc}

rm -rf "$out"
mkdir -p "$out"

source_file="$out/universal_crc.c"
sh src/amalgamate.sh > "$source_file.tmp"
mv "$source_file.tmp" "$source_file"
clang --target=wasm32-wasi -Oz -flto -Wl,--strip-all -o "$out/universal_crc.wasm" "$source_file"

# The version and help text come from the tool itself
$CC -std=c99 -O2 -o "$out/universal_crc" "$source_file"
version=$("$out/universal_crc" --version | sed -n '1s/^universal_crc //p')
"$out/universal_crc" --help | sed 's/&/\&amp;/g; s/</\&lt;/g; s/>/\&gt;/g' > "$out/help.txt"
rm "$out/universal_crc"

# Keep cached scripts and WASM in sync, even between previews of the same version.
# Ship the chart and its measurements in the same versioned module as the form.
{
    printf 'const benchmarks = [\n'
    for file in web/benchmarks/*.json; do
        if [[ ! -s $file ]]; then
            echo "Missing or empty benchmark: $file" >&2
            exit 1
        fi
        cat "$file"
        printf ',\n'
    done
    printf '];\n'
    cat web/chart.js web/performance.js web/usage.js
} > "$out/module.js"
assets=$(cat "$out/module.js" web/app.js web/wasi.js "$out/universal_crc.wasm" "$source_file" | cksum | awk '{print $1}')
mv "$out/module.js" "$out/app.js"
sed "s/@ASSETS@/$assets/g" web/app.js >> "$out/app.js"

awk -v version="$version" -v help="$out/help.txt" -v preview="$preview" -v assets="$assets" '
    /^@PREVIEW@$/ {
        if (preview) {
            print "<p class=\"note\">"
            print "Preview of universal_crc " version ", visible on the local network only."
            print "</p>"
            print ""
        }
        next
    }
    /^@HELP@$/ {
        while ((getline line < help) > 0) {
            print line
        }
        next
    }
    {
        gsub(/@VERSION@/, version)
        gsub(/@ASSETS@/, assets)
        print
    }' web/index.html > "$out/index.html"
rm "$out/help.txt"

cp web/wasi.js "$out/"
echo "Built universal_crc $version${preview:+ as a preview} in $out:"
ls -l "$out"
