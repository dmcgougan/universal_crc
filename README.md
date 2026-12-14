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

All seven algorithms are available. Rust `clmul` selects acceleration at compile time.
Use `-C target-feature=+pclmulqdq` on x86-64 or `-C target-feature=+aes` on ARM64
only when the target CPU supports it. Otherwise the module uses `interleaved`.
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
| Other out-of-order 64-bit CPUs | `interleaved` | 4096 |
| 32-bit or in-order CPUs | `word` or `byte` (default) | 1024 or 256 |
| Limited table space | `nibble2` or `nibble` | 32 or 16 |
| No table | `bitwise` | 0 |

`clmul` falls back to `interleaved` when acceleration is unavailable. Both use half
as many entries with `--interleave=1`. Accelerated Rust `clmul` also uses 2048 entries
at levels 4–8. At those levels, any input long enough to interleave (at least
64 bytes) takes the hardware path.

## Help text

```
universal_crc version 2.2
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
                        algorithm, also used by clmul, 1-8 (default 4)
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

  Rust clmul uses compile-time CPU features (x86-64 pclmulqdq or ARM64 aes).
  clmul is the fastest on x86-64 and 64-bit ARM, and interleaved on other
  out-of-order 64-bit CPUs. On 32-bit and in-order CPUs, word or byte
  suits better: they cannot run many lookups at once, and the 64-bit
  arithmetic and larger table cost more. Use bitwise, nibble or nibble2
  where memory is tight.

Examples:
  universal_crc --model=CRC-32 --algorithm=word
  universal_crc --width=16 --poly=0x1021 --init=0xffff --name=crc16
  universal_crc width=16 poly=0x8005 init=0xffff refin=true refout=true \
      xorout=0x0000 check=0x4b37

Report bugs to Danjel McGougan <danjel@mcgougan.se>.
```

## Performance

C results from `test/perf.sh` on an Intel Core i3-10100 with gcc 15.2 and `-O2`. The columns
are CRC widths. The suffix r means reflected. zlib's `crc32()` is shown for comparison.

Throughput on 64 KiB buffers in GB/s (higher is better):

```
                  8     16   16 r     32   32 r     64   64 r
bitwise        0.61   0.41   0.12   0.46   0.12   0.52   0.12
nibble         0.25   0.25   0.28   0.28   0.28   0.28   0.28
nibble2        0.42   0.38   0.42   0.38   0.42   0.41   0.42
byte           0.61   0.47   0.52   0.47   0.52   0.53   0.52
word           1.70   1.40   1.50   1.52   1.56   1.38   1.42
interleaved    3.89   3.90   4.62   3.90   4.53   4.23   4.71
clmul         22.63  22.65  27.16  22.55  27.03  22.58  27.06
zlib                                       4.51
```

Time of one call on 64-byte buffers in ns (lower is better):

```
                  8     16   16 r     32   32 r     64   64 r
bitwise        66.2  137.5  514.8  120.9  512.5  103.7  511.9
nibble        241.2  239.7  203.8  204.3  205.8  203.9  204.1
nibble2       135.7  160.8  140.3  157.8  140.3  143.4  140.5
byte           65.9  111.3  101.0  118.4  101.6  100.2  101.0
word           25.7   37.7   33.2   36.4   34.1   41.2   38.5
interleaved    22.4   22.3   19.9   22.6   19.5   20.1   19.1
clmul          21.2   19.1   17.2   19.3   17.7   17.9   17.9
zlib                                       97.5
```

Rust CRC-32/ISO-HDLC with `clmul` on the same CPU, measured with `test/perf.c`
through a C ABI wrapper (rustc 1.93.1).

| Compiler flags | 64 KiB | 64 bytes |
|---|---:|---:|
| `-O` | 4.8 GB/s | 17.1 ns |
| `-O -C target-feature=+pclmulqdq` | 28.8 GB/s | 9.7 ns |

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
changing the CRC. Four blocks are moved forward at a time, then combined, and the 128 bits left are
added by table. Rust selects acceleration at compile time. The generated C checks for
PCLMULQDQ at run time on x86-64 with GCC or Clang. On 64-bit ARM it uses PMULL when
the compiler targets it (`-march=armv8-a+crypto`, or by default on Apple CPUs).
Otherwise Clang 19 or later checks for PMULL at run time, which requires libgcc from
GCC 14 or later or compiler-rt. GCC has no such check on ARM yet.
Elsewhere, on CPUs without the instructions, for data shorter than 64 bytes and for the bytes after
the last 16-byte block, it uses the `interleaved` code and its table. MSVC and clang-cl
always use the table code.

To force the table code, compile the generated C with `-DCRC_NO_CLMUL`. If you set
`--name`, replace `CRC` with the upper-case prefix. For example, `--name=crc32` gives
`-DCRC32_NO_CLMUL`.

Run the script on your own machine, with your own compiler flags:

```
test/perf.sh -O3 -march=native
```

gcc 15 recognises some bit-at-a-time CRC loops and replaces them with its own code, which is why the
non-reflected `bitwise` figures differ so much from the reflected ones.

## Tests

- `make check` verifies the built-in models, tests one generated implementation per algorithm
  and checks that an invalid polynomial is rejected. It runs the binaries locally.
- `make check-full` runs `test/test.sh`. It generates, compiles and runs test programs for
  every algorithm with widths from 1 to 64, all four combinations of refin and refout, every
  catalogue model and wider C types. They are compiled with strict warnings as errors and the
  undefined behaviour sanitizer. `clmul` is tested both with and without carry-less
  multiplication. If `aarch64-linux-gnu-gcc` and `qemu-aarch64` are installed, every catalogue
  model is also tested with `clmul` on 64-bit ARM, with and without PMULL, and with Clang 19 or
  later checking for it when the program runs. `CC=clang test/test.sh` tests with clang.
- `make check-rust` uses `rustc` to compile a `no_std` library and run debug and optimised
  tests. It compares all seven algorithms against C on long buffers and checks
  formatting if `rustfmt` is installed. On x86-64 it tests the fallback and,
  where supported, PCLMULQDQ. With ARM64 Rust libraries, cross GCC and QEMU,
  it also tests with and without PMULL. Set `ARM_RUSTC` to use a separate cross compiler.
- `test/perf.sh` measures the speed, as above.

## Web page

`web/` contains the [online generator](https://www.mcgougan.se/universal_crc).
It runs universal_crc as WebAssembly in the browser and writes its files to memory.
`web/build.sh` builds the page into `web/build`, filling in the version and help text from the
tool. It needs clang with a WASI sysroot; on Debian and Ubuntu, the packages `clang`, `lld`,
`wasi-libc` and `libclang-rt-dev-wasm32`.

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
