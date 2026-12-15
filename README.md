# universal_crc

**universal_crc** generates portable, optimized C99 or Rust code for CRCs. It supports
widths from 1 to 64 bits, any polynomial and all the parameters of the
[CRC catalogue](https://reveng.sourceforge.io/crc-catalogue/). All 112 catalogue models
up to 64 bits are built in.

## Build and install

Use a C99 compiler and GNU Make.

```sh
make
make check
make install PREFIX="$HOME/.local"
```

`make install` installs the executable and manual page under `PREFIX` (default
`/usr/local`). Use the same prefix with `make uninstall`. Run `make clean` to remove
the local build. To build without Make, run `cc -Os -o universal_crc universal_crc.c`.

The build honours `CC`, `CPPFLAGS`, `CFLAGS` (default `-Os`), `LDFLAGS` and `LDLIBS`. To stage a package
under `$PWD/pkg/usr` without writing to the system, run

```sh
make install PREFIX=/usr DESTDIR="$PWD/pkg"
```

## C99 (default)

```sh
mkdir -p src
./universal_crc --model=CRC-32 --algorithm=clmul --test -o src
cc -O2 -o crc_test src/crc.c src/crc_test.c
./crc_test
```

`crc_test` prints `OK` if the results match the generator's reference implementation.
Omit `--test` to generate only `crc.h` and `crc.c`. The output directory must exist.

Compile `src/crc.c` with your program and include `crc.h`. For a single buffer, use
`crc_calc`.

```c
#include "crc.h"

uint32_t crc = crc_calc(data, len);
```

For data arriving in pieces, carry the register between calls and finalise once.

```c
uint32_t crc = crc_init();
crc = crc_update(crc, part1, len1);
crc = crc_update(crc, part2, len2);
crc = crc_final(crc);
```

`--name=crc32` renames the functions, the table and the files, so several CRCs can live in one
program. Without `-o`, the generator writes a single compilable file to standard output.

The generated C uses `<stdint.h>` types. It works on any CPU and byte order without
configuration, passes the undefined behaviour sanitizer, compiles without warnings under
`-Wall -Wextra -Wconversion -Wsign-conversion`, and can be included from C++.

## Rust

Generate a single module for Rust 2021 or later. It uses only `core`, requires no allocation
and works in `no_std` crates.

```sh
mkdir -p src
./universal_crc --language=rust --model=CRC-32 --test -o src
rustc --edition=2021 --test src/crc.rs -o crc_test
./crc_test
```

In `src/main.rs`, use the same module for complete buffers and streaming data.

```rust
mod crc;

fn main() {
    let expected = crc::calc(b"123456789");
    assert_eq!(expected, 0xcbf43926);

    let state = crc::update(crc::init(), b"1234");
    let state = crc::next(state, b'5');
    let state = crc::update(state, b"6789");
    assert_eq!(crc::finalize(state), expected);
}
```

`--name=crc32` writes `crc32.rs` for use with `mod crc32;`. Function names stay the same.
The register and table use the smallest of `u8`, `u16`, `u32` and `u64` that fits.
`--test` adds inline tests that also run with `cargo test`.

All eight algorithms are available. For `clmul` and `xor-fold`, Rust selects
acceleration at compile time.
Use `-C target-feature=+pclmulqdq` on x86-64 or `-C target-feature=+aes` on ARM64
only when the target CPU supports it. Otherwise the module uses `interleaved`.
On x86-64, use `-C target-feature=+pclmulqdq,+ssse3` when available to speed up
partial blocks and, for non-reflected CRCs wider than 8 bits, byte reversal.
For `xor-fold`, use `-C target-feature=+pclmulqdq,+ssse3,+avx2`.
The public API is safe. Only the hardware-specific folding code uses `unsafe`.

## Catalogue parameters

You can paste a catalogue entry directly. The generator verifies `check` and `residue`.

```sh
./universal_crc width=16 poly=0x1021 init=0xffff refin=false refout=false xorout=0x0000 \
    check=0x29b1 residue=0x0000 name="CRC-16/IBM-3740"
```

## Choosing an algorithm

| Target or constraint | `--algorithm` | Table entries |
|---|---|---:|
| x86-64 or ARM64 with carry-less multiplication | `clmul` | 4096 |
| Long updates on x86-64 with AVX2, SSSE3 and PCLMULQDQ | `xor-fold` | 4096 |
| Other out-of-order 64-bit CPUs | `interleaved` | 4096 |
| 32-bit or in-order CPUs | `word` or `byte` (default) | 1024 or 256 |
| Limited table space | `nibble2` or `nibble` | 32 or 16 |
| No table | `bitwise` | 0 |

With `clmul` and `xor-fold`, each update shorter than 4 bytes uses only the first 256 entries.
For 4 bytes or more, the hardware path makes no CRC table lookups. Without
acceleration, updates use the byte table below 8 bytes and `interleaved` otherwise.

For CRC-32 the default C fallback table for `clmul` and `xor-fold` occupies
16 KiB, of which short calls use at most 1 KiB. Accelerated Rust builds include
only those 256 entries. With `--interleave=1`, the full fallback table shrinks
to 2048 entries. For CRC-64 the default 4096-entry table takes 32 KiB.
On targets with a 32767-byte object limit, use `--interleave=1` or a smaller
algorithm such as `byte`.

### XOR folding

Try `./universal_crc -m CRC-32 -a xor-fold` for large buffers. The generated
header reports the minimum size **per update** (4096 bytes for CRC-32/ISO-HDLC).
Shorter calls, CPUs without the required features and polynomials without a
suitable fold use `clmul` and its fallbacks. Benchmark with your typical update
sizes. XOR folding adds code and uses up to 4 KiB of scratch buffers.

The generator treats catalogue and custom parameters alike. It checks
precomputed folds, short byte periods and sparse multiples that let it
eliminate 32-byte blocks by XOR. For denser polynomials it searches for byte
offsets whose CRC contributions cancel. These folds process a prefix with
CLMUL and a suffix with XOR in parallel, then use 496 bytes of constants
to combine them. For reflected CRC-32 with polynomial
`0x04c11db7`, the prefix absorbs whole 96-byte strides so the last 0–95 bytes
can share the XOR result’s final CLMUL reduction.

The search matches two triples of offsets, four pairs or four triples.
For four groups it ranks candidates from the first successful round by
fewest XORs, then shortest span. It verifies the fold against the original
polynomial. The generator uses up to 5.7 MiB of search space for up to eight
rounds. It finds folds for all 112 catalogue models. Custom polynomials
can exhaust the search budget. The generated code does no searching.

[How XOR folding works](https://www.mcgougan.se/universal_crc#xor-fold) walks
through CRC-32/ISO-HDLC. Select `xor-fold` in the online generator to see the
identity and scratch buffer size for your polynomial.

Related work includes [Glaise’s two-step reduction](https://doi.org/10.1147/rd.416.0705)
and [Sam Russell’s Chorba](https://arxiv.org/abs/2412.16398).

## Help text

```
universal_crc version 2.3
Copyright (C) 2011-2026 Danjel McGougan <danjel@mcgougan.se>

Usage: universal_crc [OPTION]... [KEY=VALUE]...
Generate C99 or Rust code that calculates a CRC.

CRC parameters, named as in the CRC catalogue
(https://reveng.sourceforge.io/crc-catalogue/):
  -m, --model=NAME      start from a catalogue model, such as CRC-32 or
                        CRC-16/MODBUS; see --list-models
  -w, --width=BITS      register width in bits, 1-64
  -p, --poly=HEX        polynomial in normal form, without the x^width term
  -i, --init=HEX        initial register value (default 0)
      --refin[=BOOL]    take each input byte least significant bit first
                        (default false)
      --refout[=BOOL]   reflect the register before the final XOR
                        (default false)
  -x, --xorout=HEX      XORed into the result (default 0)
      --augmented-init=HEX
                        instead of --init: the initial register of the
                        augmented algorithm, as some specifications give
                        it; it is converted to init

  --width and --poly are required without --model; other options override
  the model's parameters. Hexadecimal values may have a 0x prefix.

  KEY=VALUE arguments with the keys width, poly, init, refin, refout,
  xorout, check, residue and name are also accepted, so a model from the
  catalogue can be pasted as it is. check and residue are verified, name
  is ignored.

Generated code:
      --language=LANG   c (default, also c99) or rust (one no_std module)
  -a, --algorithm=ALGO  algorithm, see below (default byte)
      --interleave=N    CRCs calculated at once by the interleaved
                        algorithm or fallback, 1-8 (default 4)
      --name=NAME       C symbol prefix and output file stem (default crc)
      --crc-type=TYPE   C only: unsigned CRC type at least as wide
                        as the default, the smallest uintN_t that fits
      --table-type=TYPE C only: table entry type, with the same rules
                        (default: the CRC type)
  -o, --output=DIR      write NAME.h and NAME.c or NAME.rs in DIR
                        (default: one file on standard output)
      --test            add NAME_test.c or inline Rust unit tests

Other:
      --list-models     list the catalogue models
      --self-check      check the built-in models
  -h, --help            show this help
  -V, --version         show the version

Algorithms:
  bitwise      1 bit at a time, no table
  nibble       4 bits at a time, 16-entry table
  nibble2      8 bits at a time, two lookups in a 32-entry table
  byte         8 bits at a time, 256-entry table
  word         32 bits at a time, four lookups in a 1024-entry table
  interleaved  64 bits at a time, several CRCs at once, 4096-entry table
  clmul        carry-less multiplication on x86-64 and ARM64, else interleaved
  xor-fold     AVX2 XOR folding for selected polynomials, else clmul

  Rust selects clmul at compile time (x86-64 pclmulqdq or ARM64 aes).
  For longer inputs, try xor-fold on x86-64 with AVX2, SSSE3 and PCLMULQDQ.
  For updates of 4 bytes or more, try clmul with hardware acceleration.
  On other out-of-order 64-bit CPUs, try interleaved.
  On 32-bit and in-order CPUs, try word or byte. Use bitwise, nibble or
  nibble2 where memory is tight.

Examples:
  universal_crc --model=CRC-32 --algorithm=word
  universal_crc --width=16 --poly=0x1021 --init=0xffff --name=crc16
  universal_crc width=16 poly=0x8005 init=0xffff refin=true refout=true \
      xorout=0x0000 check=0x4b37

Report bugs to Danjel McGougan <danjel@mcgougan.se>.
```

## Performance

[Explore the measurements](https://www.mcgougan.se/universal_crc#performance)
by CRC, compiler, language and update size. The Intel Core i3-10100 runs cover
all eight algorithms. CRC-32/ISO-HDLC also includes zlib and native zlib-ng.
Use the chart to find the crossover for your CRC. The first size that uses
XOR folding can be smaller than the first size where it wins.

Run `test/perf.sh` for a quick C comparison. For a full sweep,
`test/bench.py` (Python 3.9+) prints one JSON document per build.

```sh
test/bench.py --cc gcc --cpu 2 --references zlib zlib-ng > gcc.json
test/bench.py --language rust --cpu 2 --profile native --flags='-O -Ctarget-cpu=native' > rust.json
test/bench.py --stream-mib 64 --scan --models CRC-32/ISO-HDLC --algorithms clmul xor-fold > stream.json
```

Omit `--cpu` outside Linux. Choose a quiet core and leave its sibling idle.
References require development packages and `pkg-config`. Use `--profile` to
distinguish builds of the same compiler with different flags. For a quick trial
add `--models CRC-32/ISO-HDLC --sizes 64 1500 4096 65536 --ms 1 --runs 3`.

By default the C driver reuses one cached buffer. `--stream-mib N` walks
successive buffers in a region of N MiB, wrapping at the end. Choose a region
larger than the last-level cache to exercise main memory. Use `--memory` to
record the RAM configuration. `--scan` times a read-only XOR scan of the same
data for comparison. Rust uses the same driver through a C ABI wrapper.

To measure a producer and consumer on one thread, use `--copy`.

```sh
test/bench.py --copy --stream-mib 128 --models CRC-32/ISO-HDLC \
    --algorithms clmul xor-fold --sizes 1500 4096 16384 65536 > copy.json
```

Each call copies a chunk with `memcpy` and immediately checksums the destination.
Both regions advance together and wrap at the end (128 MiB each here).
Omit `--stream-mib` to reuse the same source and destination. The model timings
include both operations. `copy_ns` records copying alone. Count each payload
byte once for GB/s. Use this mode separately from `--scan`.

Each timing is the best of seven runs by default, after calibrating the call
count. At each size the runner checks that all implementations return the
same CRC for the first buffer.
The JSON records the generator hash, CPU, compiler, flags and calibration.
`stream_mib` records the region size for streaming runs. Each model's `ns`
arrays and the optional `scan_ns` array follow `sizes` in bytes. Divide
bytes by nanoseconds to get GB/s. A null `cutoff` means the run has no active
XOR fold.

To publish a CRC-only run, put its JSON in `web/benchmarks/`, run
`python3 test/bench-test.py` and rebuild with `web/build.sh`.

### How the algorithms work

`interleaved` calculates several CRCs at once on interleaved 64-bit words and combines them at the
end, the interleaved word-by-word CRC described by Andrew Kadatch and Bob Jenkins in *Everything we
know about CRC but afraid to forget* (2010). The CPU can then do several table lookups at the same
time. Words left over, and buffers too short to interleave, are added 8 bytes at a time, so it is
also fast on short buffers. `--interleave` sets the number of CRCs; 4, the default, was the best
overall here. Its table has 4096 entries, half as many with `--interleave=1`.

The gain comes from out-of-order, superscalar CPUs running many lookups at once. 32-bit and in-order
CPUs, such as most microcontrollers, have little of that to offer and pay more for the 64-bit
arithmetic and the larger table, so `word` or `byte` suits them better.

`clmul` uses carry-less multiplication, as described by Vinodh Gopal et al. in *Fast CRC Computation
for Generic Polynomials Using PCLMULQDQ Instruction* (Intel, 2009). The message is a polynomial, and
a 128-bit block of it, multiplied by x^d mod P, moves forward over the d bits that follow it without
changing the CRC. The loop processes four 128-bit blocks at a time. Each remaining whole block
folds into the oldest lane before the merge. The merge advances the first three lanes
independently by 384, 256 and 128 bits, then XORs all four lanes together.
If a partial block follows, the final 16-byte load overlaps the preceding block.
The fold replaces the overlap with bytes from the accumulator. Barrett reduction
then converts the final 128 bits to the CRC in four carry-less multiplications.

For 4–8 bytes, two 4-byte loads form one zero-padded word. Its reduction
takes only two carry-less multiplications. For 9–15 bytes, two overlapping
8-byte loads form a 128-bit block. Both paths read only the supplied bytes.

Non-reflected CRCs normally reverse the bytes of each input block. For widths
up to 8 bits, the generator chooses folding constants that shift whole bytes.
Only the final block needs reversing.

Rust selects acceleration at compile time. The generated C checks for
PCLMULQDQ and SSSE3 at run time on x86-64 with GCC or Clang, and for AVX2
when using XOR folding. On little-endian ARM64 with NEON enabled, it uses PMULL when
the compiler targets it (`-march=armv8-a+crypto`, or by default on Apple CPUs).
Otherwise Clang 19 or later checks for PMULL at run time, which requires libgcc from
GCC 14 or later or compiler-rt. GCC has no such check on ARM yet.
MSVC and clang-cl always use the table code.

To force the table code, compile the generated C with `-DCRC_NO_CLMUL`. If you set
`--name`, replace `CRC` with the upper-case prefix. For example, `--name=crc32` gives
`-DCRC32_NO_CLMUL`.

GCC 15 recognises some bit-at-a-time CRC loops and replaces them with its own code, which is why the
non-reflected `bitwise` figures differ so much from the reflected ones.

## Tests

- `make check` verifies the built-in models, tests at least one implementation per algorithm
  and checks that an invalid polynomial is rejected. It runs the binaries locally.
- `make check-full` runs `test/test.sh`. It generates, compiles and runs test programs for
  every algorithm with widths from 1 to 64, all four combinations of refin and refout, every
  catalogue model and wider C types. They are compiled with strict warnings as errors and the
  undefined behaviour sanitizer. Both `clmul` and `xor-fold` run with and without
  carry-less multiplication. On Linux, guard pages check for reads outside the input buffer.
  If `aarch64-linux-gnu-gcc` and `qemu-aarch64` are installed, every catalogue
  model is also tested with `clmul` on 64-bit ARM, with and without PMULL, and with Clang 19 or
  later checking for it when the program runs. If available, AVR GCC checks
  that the CRC-64/NVME test compiles with a 16-bit object size limit.
  `CC=clang test/test.sh` tests with Clang.
- `make check-rust` uses `rustc` to compile a `no_std` library and run debug and optimised
  tests. It compares all eight algorithms against C on long buffers and checks
  formatting if `rustfmt` is installed. On x86-64 it tests the fallback and,
  where supported, PCLMULQDQ with and without AVX2. With ARM64 Rust libraries, cross GCC and QEMU,
  it also tests with and without PMULL. Set `ARM_RUSTC` to use a separate cross compiler.
- `test/perf.sh` measures the speed, as above.

## Web page

`web/` contains the [online generator](https://www.mcgougan.se/universal_crc).
It runs universal_crc as WebAssembly in the browser and writes its files to memory.
`web/build.sh` builds the page into `web/build`, filling in the version and help text from the
tool. It needs clang with a WASI sysroot; on Debian and Ubuntu, the packages `clang`, `lld`,
`wasi-libc` and `libclang-rt-dev-wasm32`.

## Changes in 2.3

- New `xor-fold` algorithm for long updates on x86-64 with AVX2, SSSE3 and
  PCLMULQDQ. The generator finds a fold for all 112 catalogue models and
  searches custom polynomials. Short calls and unsupported configurations
  use `clmul` and its fallbacks.
- Faster `clmul` code in C99 and Rust, including short buffers and
  non-reflected CRCs.
- Generated C falls back to tables on ARM64 builds with NEON disabled.
  Generated C tests skip the long XOR-fold buffer if it exceeds `PTRDIFF_MAX`.
- Find models by alias in the online generator, download complete file sets
  and get build and test examples for your selection.
- Compare algorithms by CRC, language and update size in the interactive
  chart or run `test/bench.py` on your own hardware.

## Changes in 2.2

- Generate a dependency-free `no_std` Rust module for any algorithm with
  `--language=rust` or select Rust in the online generator. C99 remains the default.
- Build, test and install with Make. A manual page is included.

## Changes in 2.1

- New `clmul` algorithm: carry-less multiplication on x86-64 and 64-bit ARM, for every CRC, with
  the `interleaved` code elsewhere. The CPU is checked when the program runs, except on ARM with
  GCC. On the machine above, it runs at 22-27 GB/s on large buffers,
  about six times `interleaved` and zlib's `crc32()`.
- The tests also run `clmul` without carry-less multiplication, and on 64-bit ARM under QEMU.

## Changes in 2.0

This version is not compatible with 1.x command lines.

- Options named as in the CRC catalogue: `--width`, `--poly`, `--init`, `--refin`, `--refout` and
  `--xorout`. `--refin` and `--refout` can differ. `--model` selects a built-in catalogue model,
  and catalogue lines can be pasted as `KEY=VALUE` arguments.
- `--augmented-init` replaces `-n`. The 1.x options `-b`, `--bits`, `--xor`, `-r`, `--reverse`
  and `--tab-type` are gone.
- New `interleaved` algorithm, for every CRC. On the machine above, it is as fast as zlib's
  `crc32()` on large buffers and several times faster on short ones.
- The algorithms have new names: `bit` is `bitwise`, `tab16` is `nibble`, `tab16i` is
  `nibble2` and `tab` is `byte`. `tabi` and `tabiw` are merged into `word`, and `tabw` is gone.
  The default is now `byte`.
- The generated code is portable: `word` reads 32-bit words byte by byte in a fixed order, which
  compilers turn into a single load. `ARCH_LITTLE_ENDIAN` is gone, as are the separate little- and
  big-endian tables.
- New in the generated API: `crc_update()` for data in pieces, `--name`, `-o`, C++ guards, and
  `const void *` data. `crc_calc()`, `crc_init()`, `crc_next()` and `crc_final()` work as before.
- The header comment names the catalogue model and lists the parameters, check and residue, and the
  command line that generates the same code.
- The test programs use fixed test data, so the output is the same on every platform.
- New test and benchmark scripts.
- Licensed under the GPL version 3 instead of version 2, and the generated code is explicitly free
  to use.

## License

universal_crc is licensed under the GNU General Public License, version 3; see [LICENSE](LICENSE).

The code it generates is not covered by the GPL. It is free to use, copy, modify and distribute for
any purpose, without conditions, including in closed-source and commercial products. Each generated
file says so.

## Contact

Bug reports and feedback are highly welcome!
Contact: **<danjel@mcgougan.se>**
