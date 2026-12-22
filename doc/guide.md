# universal_crc guide

[Quick start](../README.md#quick-start) · [Online generator](https://www.mcgougan.se/universal_crc) · [Release notes](../CHANGELOG.md)

Run the examples from the repository root.

- [Build and install](#build-and-install) · [C99](#c99-default) · [Rust](#rust)
- [Custom CRCs](#catalogue-parameters) · [Choosing an algorithm](#choosing-an-algorithm)
- [Fixed-size records](#fixed-size-records) · [Combining independent CRCs](#combining-independent-crcs)
- [CPU tuning](#cpu-tuning) · [Runtime CPU detection](#runtime-cpu-detection)
- [Command-line options](#help-text) · [Performance](#performance) · [How the algorithms work](#how-the-algorithms-work)
- [Tests](#tests) · [Web page](#web-page)

## Build and install

With a C99 compiler and GNU Make, run `make` to create `build/universal_crc`.

```sh
make
make check
make install PREFIX="$HOME/.local"
```

`make install` installs the executable and manual page under `PREFIX` (default
`/usr/local`). Use the same prefix with `make uninstall`. Run `make clean` to remove
the local build.

For a standalone source file, run `make amalgamation` and copy
`build/universal_crc.c`, or [download universal_crc.c](https://www.mcgougan.se/universal_crc/universal_crc.c).
Compile it with `cc -Os -o universal_crc universal_crc.c`.

Changing `CC`, `CPPFLAGS` or `CFLAGS` (default `-Os`) rebuilds all modules.
Changing only `LDFLAGS` or `LDLIBS` relinks the executable.

To stage a package under `$PWD/pkg/usr` without writing to the system, run

```sh
make install PREFIX=/usr DESTDIR="$PWD/pkg"
```

## C99 (default)

```sh
mkdir -p example
build/universal_crc --model=CRC-32 --algorithm=clmul --test -o example
cc -O2 -o crc_test example/crc.c example/crc_test.c
./crc_test
```

`crc_test` prints `OK` if the results match the generator's reference implementation.
Omit `--test` to generate only `crc.h` and `crc.c`. The output directory must exist.

Compile `example/crc.c` with your program and include `crc.h`. For a single buffer, use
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

`--name=crc32` changes the default C prefix from `crc` to `crc32` for functions,
tables and files. For example, `crc_calc` becomes `crc32_calc`. Without `-o`,
the generator writes a single compilable file to standard output.

The generated C uses `<stdint.h>` types. It works on any CPU and byte order without
configuration, passes the undefined behaviour sanitizer, compiles without warnings under
`-Wall -Wextra -Wconversion -Wsign-conversion`, and can be included from C++.

## Rust

Generate a single module for Rust edition 2021 or later. Table lookups in
`const fn` require rustc 1.83 or later. The module uses only `core`, requires
no allocation and works in `no_std` crates.

```sh
mkdir -p example
build/universal_crc --language=rust --model=CRC-32 --test -o example
rustc --edition=2021 --test example/crc.rs -o crc_test
./crc_test
```

In `example/main.rs`, use the same module for complete buffers and streaming data.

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

All algorithms are available. For `clmul` and `xor-fold`, Rust selects
acceleration at compile time by default.
Use `-C target-feature=+pclmulqdq` on x86-64 or `-C target-feature=+aes` on ARM64
only when the target CPU supports it. On little-endian ARM64, `+crc` enables
CRC32 instructions for the IEEE and Castagnoli CRC-32 polynomials in
either bit order. Use `+aes,+crc` for both instruction sets. Without acceleration
the module uses `interleaved`.
On x86-64, use `-C target-feature=+pclmulqdq,+ssse3` when available to speed up
partial blocks and, for non-reflected CRCs wider than 8 bits, byte reversal.
For `xor-fold`, use `-C target-feature=+pclmulqdq,+ssse3,+avx2` on x86-64
or `-C target-feature=+aes` on little-endian ARM64 with NEON and PMULL.
For 512-bit CLMUL on x86-64, use rustc 1.89 or later with
`-C target-feature=+pclmulqdq,+ssse3,+avx2,+vpclmulqdq,+avx512f,+avx512bw`.
With `--cpu-detect`, the x86-64 module compiles this path even on a generic
target. Use `--max-vector-bits=256` for older compilers.
The CRC functions are safe to call.

## Catalogue parameters

You can paste a catalogue entry directly. The generator verifies `check` and `residue`.

```sh
build/universal_crc width=16 poly=0x1021 init=0xffff refin=false refout=false xorout=0x0000 \
    check=0x29b1 residue=0x0000 name="CRC-16/IBM-3740"
```

## Choosing an algorithm

| Target or constraint | `--algorithm` | Table entries |
|---|---|---:|
| x86-64 or ARM64 with carry-less multiplication | `clmul` | 4096 |
| Long updates on x86-64 with AVX2 or ARM64 with PMULL | `xor-fold` | 4096 |
| Other out-of-order 64-bit CPUs | `interleaved` | 4096 |
| 32-bit or in-order CPUs | `word` or `byte` (default) | 1024 or 256 |
| Limited table space | `nibble` | 16 |
| No table on a 32- or 64-bit CPU | `xor-shift` | 0 |
| No table, small code | `bitwise` | 0 |

`xor-shift` uses shifts and XORs tailored to the polynomial. A bounded
search runs during generation, including for custom CRCs. The basic loop
processes four bytes at a time. For CRCs up to 32 bits, the compiler
selects the bulk loop by pointer width when available.

- On 64-bit targets, updates of at least 16 bytes process eight bytes
  per iteration before finishing with the basic loop.
- On other targets, some polynomials allow a shorter sequence for all
  but the last full word. This loop starts at eight bytes.

These loops trade extra code for speed without adding a lookup table.
Try it on 32- or 64-bit CPUs when you usually process
at least four bytes per call. Even a single byte takes a full reduction,
so compare `byte` or `nibble` for frequent short updates.

On 8- or 16-bit CPUs, the 32-bit shifts can be expensive even for narrow
CRCs. Start with `bitwise`, `nibble` or `byte` according to the space
available. Compare total code and table size on your target.

With `clmul` and `xor-fold`, each update shorter than 4 bytes uses only the first 256 entries.
For 4 bytes or more, the hardware path makes no CRC table lookups. Without
acceleration, C uses `interleaved` from 4 bytes and Rust from 8 bytes.

For CRC-32 the default C fallback table for `clmul` and `xor-fold` occupies
16 KiB, of which calls below 4 bytes use at most 1 KiB. Rust builds that guarantee carry-less
multiplication at compile time need only those 256 entries. Generic runtime
builds retain the full table. With `--interleave=1`, the full fallback table shrinks
to 2048 entries. For CRC-64 the default 4096-entry table takes 32 KiB.
On targets with a 32767-byte object limit, use `--interleave=1` or a smaller
algorithm such as `byte`.

### XOR folding

Try `build/universal_crc -m CRC-32 -a xor-fold` for large buffers. The generated
header reports the minimum size **per update** for each target with a fold.
Shorter calls, CPUs without the required features and polynomials without a
suitable fold use `clmul` and its fallbacks. Benchmark with your typical update
sizes. XOR folding adds code and uses up to 4 KiB of scratch buffers.

The same search applies to catalogue models and custom parameters.

**Little-endian ARM64 with NEON and PMULL.** The generator looks for a byte
period up to 512 or a four-term relation spanning at most 31 vectors of
16 bytes. It finds folds for 77 of 112 catalogue models. The loop folds
whole groups by XOR, then uses PMULL on the residual and tail. The cutoff
ranges from 1 to 8 KiB and scratch space is at most 1 KiB. CRC-32/ISO-HDLC
and CRC-32C retain the ARM64 `clmul` path with CRC32 instructions when available.

**x86-64 with 512-bit CLMUL.** CRC-32 (`0x04c11db7`) and CRC-32C
(`0x1edc6f41`) use wide CLMUL from 256 bytes and switch to 512-bit XOR
folding at 24 KiB. Several feedback offsets in CRC-32 share one vector
shuffle. Both loops finish with wide CLMUL. CRC-16 with polynomial
`0x8005` or `0x1021` switches from AVX2 to 512-bit folding at 16 KiB,
and `0x8bb7` or `0x1dcf` at 8 KiB. For other polynomials, wide CLMUL takes
priority over mixed AVX2 loops such as CRC-64/XZ. Periodic and sparse
AVX2 folds keep their thresholds. These choices also apply to custom models.

**x86-64 with AVX2, SSSE3 and PCLMULQDQ.** Folding starts at 4096 bytes
for CRC-32/ISO-HDLC when 512-bit CLMUL is unavailable. The generator checks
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

## Fixed-size records

If you process records of known lengths, request a pair of functions for
each length in bytes. For example, for a 20-byte header and a 60-byte payload,
use `--fixed-size=20 --fixed-size=60` with any algorithm.

```c
uint32_t header_crc = crc_calc_20(header);
uint32_t state = crc_update_20(crc_init(), header);
uint32_t message_crc = crc_final(crc_update_60(state, payload));
```

```rust
let header_crc = crc::calc_20(header);
let state = crc::update_20(crc::init(), header);
let message_crc = crc::finalize(crc::update_60(state, payload));
```

In C, each pointer must supply at least the named number of readable bytes.
Rust takes array references such as `&[u8; 20]` and `&[u8; 60]`. Both read
exactly that many bytes at any alignment. You can mix fixed and ordinary
updates on the same running state.

Request up to 16 distinct lengths from 1 to 65535. Duplicates are ignored.
On x86-64 or ARM64 with carry-less multiplication, `clmul` and `xor-fold` can reduce
short fixed records in three multiplications instead of four. This covers
9–12 bytes for CRC-32, 9–13 for CRC-24, 9–14 for CRC-16 and 9–15 for CRC-8.
Where available, ARM64 CRC32 instructions take priority for matching models.
For 4–64 bytes, the generated C uses a straight-line sequence of these
instructions. An 8-byte ISO-HDLC update needs just one load and one CRC32X.

Sizes without a specialization use inline calls to existing functions.
Specialized code costs space, so request only sizes you use. Ordinary calls
do no extra length checks.

## Combining independent CRCs

Add `--combine` to generate `<name>_combine()` in C and `combine()` in Rust.
Pass the finished CRCs of A and B in message order and the length of **B in
bytes** as a 64-bit unsigned integer. Both blocks must use the same CRC parameters.

```c
uint32_t a = crc_calc("1234", 4);
uint32_t b = crc_calc("56789", 5);
uint32_t result = crc_combine(a, b, 5);  /* CRC-32 of "123456789" */
```

```rust
let a = crc::calc(b"1234");
let b = crc::calc(b"56789");
let result = crc::combine(a, b, 5);
assert_eq!(result, crc::calc(b"123456789"));
```

This lets workers process blocks independently. Combine their results in
message order without reading the data again. For sequential input, keep
using `update` and finalise once.

The portable implementation needs no extra table. For widths above one bit
with matching input and output reflection, `clmul` and `xor-fold` can use
carry-less multiplication with 64 precomputed constants (64–512 bytes).

## CPU tuning

`--max-vector-bits` limits the explicit vector width of `clmul` and `xor-fold`.
It leaves CPU detection and compiler auto-vectorisation alone.

| Limit | x86-64 CLMUL | x86-64 XOR folding |
|---|---|---|
| 512 (default) | 128 bits, or 512 from 256 bytes when supported | AVX2 or AVX-512 |
| 256 | 128 bits | AVX2 |
| 128 | 128 bits | Disabled |

ARM64 paths use at most 128 bits. The generated header lists the XOR folding
thresholds for each target. They apply to individual updates.
For C, `-DCRC_NO_AVX512` omits just the 512-bit path at compile time.
Replace `CRC` with the upper-case prefix if using `--name`.

`--tune=generic` is the default. For long records on a Cortex-A76, try

```sh
build/universal_crc -m CRC-64/XZ -a clmul --tune=cortex-a76 -o .
```

At 2048 bytes per update, this profile widens the four-lane ARM64 PMULL
loop in `clmul` and in `xor-fold` when it uses plain PMULL. Reflected
CRC-64 uses nine lanes in C and twelve in Rust. Non-reflected CRC-64 uses
ten in both languages. Narrower reflected CRCs use seven. Dedicated CRC32
and NEON XOR paths keep their existing loops. The extra code can slow
short calls.

Tuning does not enable instructions or detect a CPU model. Every ARM64
CPU taking that PMULL path uses the selected loop. Other targets keep
their usual code. Check the generated `Algorithm` comment. If it says
`generic`, the profile had no effect and the output is byte-identical
to omitting `--tune`.

## Runtime CPU detection

For standalone `clmul` and `xor-fold` code, leave `--cpu-detect` off. Generated C
checks CPU features automatically on x86-64 with GCC or Clang. On little-endian
ARM64 with NEON it uses compile-time support or a Clang 19+ runtime check
with the required compiler runtime. Rust uses compile-time features by default.
Its runtime checks require `std`, while the generated module supports `no_std`.

Add `--cpu-detect` to either algorithm to reuse your application's CPU checks
or run one Rust binary on machines with different capabilities. Your function
replaces all automatic runtime checks in the generated code. Supply one binding
per module, even if several modules share a detector. The examples below
use an existing `example` directory.

Return the bitwise OR of the named flags for features your application can use.
Return zero if unsure. The generated code still uses features guaranteed by
the compiler target, so compile for the minimum CPU you support.

| Feature | C99 | Rust | Value |
|---|---|---|---|
| x86-64 PCLMULQDQ | `UC_CPU_PCLMULQDQ` | `crc::CPU_PCLMULQDQ` | 1 |
| x86-64 SSSE3 | `UC_CPU_SSSE3` | `crc::CPU_SSSE3` | 2 |
| x86-64 AVX2 | `UC_CPU_AVX2` | `crc::CPU_AVX2` | 4 |
| ARM64 AES and PMULL | `UC_CPU_AES_PMULL` | `crc::CPU_AES_PMULL` | 8 |
| ARM64 CRC32 and CRC32C | `UC_CPU_CRC32` | `crc::CPU_CRC32` | 16 |
| x86-64 VPCLMULQDQ | `UC_CPU_VPCLMULQDQ` | `crc::CPU_VPCLMULQDQ` | 32 |
| x86-64 AVX-512BW including AVX-512F | `UC_CPU_AVX512BW` | `crc::CPU_AVX512BW` | 64 |

C and Rust use the same bit assignments across versions. Each generated
implementation ignores unknown bits, so a shared detector can return flags
from a newer version without filtering its result for older modules.

**Safety.** Report only features allowed and usable by every caller for the
life of the program, even after migration between CPUs. Include all instruction
prerequisites and OS support for register state (YMM for AVX2, ZMM and
mask registers for AVX-512).
Keep unassigned bits clear. A false positive can cause an illegal instruction
or undefined behaviour in Rust. Omitting a feature can cost performance.

The module caches one result for updates and accelerated `combine` calls.
Concurrent first calls may run the detector more than once. It must be ready
before use, thread-safe, independent of CRC calls and return the same mask
every time. Do not rely on side effects. Updates under four bytes skip detection.
If the compiler target guarantees every feature useful to the module, no
hook call is needed.
Runtime detection requires x86-64 with SSE2 or little-endian ARM64 with NEON,
compiler support and lock-free byte atomics. For generic ARM64 builds, the C
hook enables PMULL and CRC32 with GCC 13+ or Clang 19+. Other builds use compile-time
features or the portable fallback.

### C99 binding

Save this minimal provider as `example/cpu_detect.c` to test the integration.

```c
#include "crc.h"

uint8_t crc_cpu_detect(void) { return 0; }
```

```sh
build/universal_crc -m CRC-32 -a clmul --cpu-detect --test -o example
cc -std=c99 -O2 example/crc.c example/crc_test.c example/cpu_detect.c -o crc_test
./crc_test
```

If your application already checks OS support and policy, use its predicates
in the provider. On x86-64, PCLMULQDQ alone enables multiplication. SSSE3
speeds up partial blocks. XOR folding requires both features and AVX2.
512-bit CLMUL and XOR folding require all three plus VPCLMULQDQ and AVX-512BW.
On ARM64 with NEON, `UC_CPU_AES_PMULL` enables both PMULL and XOR folding.

```c
#include "crc.h"
#include "app_cpu.h"

uint8_t crc_cpu_detect(void)
{
    uint8_t bits = 0;
    if (app_has_pclmul()) bits |= UC_CPU_PCLMULQDQ;
    if (app_has_ssse3()) bits |= UC_CPU_SSSE3;
    if (app_has_avx2()) bits |= UC_CPU_AVX2;
    if (app_has_vpclmulqdq()) bits |= UC_CPU_VPCLMULQDQ;
    if (app_has_avx512bw()) bits |= UC_CPU_AVX512BW;
    if (app_has_aes_and_pmull()) bits |= UC_CPU_AES_PMULL;
    if (app_has_arm_crc32()) bits |= UC_CPU_CRC32;
    return bits;
}
```

To share one detector across generated C implementations, define
`UC_CPU_DETECT()` in a configuration header such as `config.h`. The macro
takes precedence over each implementation's detection function.

```c
#include "app_cpu.h"
#define UC_CPU_DETECT() app_cpu_detect()
```

Include the header when compiling **each generated source**, for example with
`cc -O2 -include config.h -c example/crc.c example/packet.c`. Defining the macro in
`main.c` alone has no effect. Each implementation caches its own result.

The `UC_CPU_` names are independent of `--name`. Generated headers can be
included in any order.

With `--name=packet`, the function becomes `packet_cpu_detect`. Compile with
`-DPACKET_NO_CLMUL` to force the table paths and bypass detection for that
implementation without changing the compiler target.

### Rust binding

```sh
build/universal_crc --language=rust -m CRC-32 -a xor-fold --cpu-detect --test -o example
```

Implement the unsafe trait `CpuDetect` for `Cpu` in the crate containing the
module, even on targets that never call it. With `--name=packet`, change the
module path from `crc` to `packet`. For multiple modules, implement the trait
once per module and have each implementation call the same detector.
A `no_std` client can supply its own checks
or return zero. For a client using `std`, save this as `example/main.rs`.

```rust
mod crc;

// SAFETY: Report features usable throughout this process on every calling CPU.
unsafe impl crc::CpuDetect for crc::Cpu {
    fn cpu_detect() -> u8 {
        #[cfg(target_arch = "x86_64")]
        {
            let mut bits = 0;
            if std::is_x86_feature_detected!("pclmulqdq") { bits |= crc::CPU_PCLMULQDQ; }
            if std::is_x86_feature_detected!("ssse3") { bits |= crc::CPU_SSSE3; }
            if std::is_x86_feature_detected!("avx2") { bits |= crc::CPU_AVX2; }
            if std::is_x86_feature_detected!("vpclmulqdq") { bits |= crc::CPU_VPCLMULQDQ; }
            if std::is_x86_feature_detected!("avx512bw") { bits |= crc::CPU_AVX512BW; }
            bits
        }
        #[cfg(target_arch = "aarch64")]
        {
            let mut bits = 0;
            if std::arch::is_aarch64_feature_detected!("aes") { bits |= crc::CPU_AES_PMULL; }
            if std::arch::is_aarch64_feature_detected!("crc") { bits |= crc::CPU_CRC32; }
            bits
        }
        #[cfg(not(any(target_arch = "x86_64", target_arch = "aarch64")))]
        { 0 }
    }
}

fn main() {
    assert_eq!(crc::calc(b"123456789"), 0xcbf43926);
}
```

Run `rustc --edition=2021 --test example/main.rs -o crc_test && ./crc_test`
so the tests include the hook.

## Help text

```
universal_crc version 2.4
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
      --tune=CPU        tune generated code for generic (default) or cortex-a76
      --max-vector-bits=N  limit clmul and xor-fold to 128, 256 or 512 (default)
      --interleave=N    CRCs calculated at once by the interleaved
                        algorithm or fallback, 1-8 (default 4)
      --name=NAME       C symbol prefix and output file stem (default crc)
      --crc-type=TYPE   C only: unsigned CRC type at least as wide
                        as the default, the smallest uintN_t that fits
      --table-type=TYPE C only: table entry type, with the same rules
                        (default: the CRC type)
  -o, --output=DIR      write NAME.h and NAME.c or NAME.rs in DIR
                        (default: one file on standard output)
      --cpu-detect      use a client CPU detection hook for clmul or xor-fold
      --fixed-size=N    add update_N and calc_N for exactly N bytes (1-65535)
                        repeat for up to 16 distinct sizes
      --combine         add a function to combine two finished CRCs
      --test            add NAME_test.c or inline Rust unit tests

Other:
      --list-models     list the catalogue models
      --self-check      check the built-in models
  -h, --help            show this help
  -V, --version         show the version

Algorithms:
  bitwise      1 bit at a time, no table
  nibble       4 bits at a time, 16-entry table
  xor-shift    4 or 8 bytes at a time, shifts and XORs, no table
  byte         8 bits at a time, 256-entry table
  word         32 bits at a time, four lookups in a 1024-entry table
  interleaved  64 bits at a time, several CRCs at once, 4096-entry table
  clmul        carry-less multiplication on x86-64 and ARM64, else interleaved
  xor-fold     AVX2, AVX-512 or NEON XOR folding for selected polynomials, else clmul

  Rust selects clmul at compile time unless --cpu-detect is used.
  For longer inputs, try xor-fold on x86-64 or little-endian ARM64.
  For updates of 4 bytes or more, try clmul with hardware acceleration.
  On other out-of-order 64-bit CPUs, try interleaved.
  On 32-bit and in-order CPUs, try word or byte.
  Use nibble for a small table, or xor-shift or bitwise for no table.

Examples:
  universal_crc --model=CRC-32 --algorithm=word
  universal_crc --width=16 --poly=0x1021 --init=0xffff --name=crc16
  universal_crc width=16 poly=0x8005 init=0xffff refin=true refout=true \
      xorout=0x0000 check=0x4b37

Report bugs to Danjel McGougan <danjel@mcgougan.se>.
```

## Performance

[Explore the measurements](https://www.mcgougan.se/universal_crc#performance)
by CRC, compiler, language and update size on the Intel Core i5-11400 and
Raspberry Pi 5. The C results for CRC-32/ISO-HDLC include zlib and native
zlib-ng. The Rust charts include `crc-fast` for the measured 16-, 32- and
64-bit models. A separate Cortex-M7 comparison shows speed and flash usage.
Use the chart to find the crossover for your CRC. The first size that uses
XOR folding can be smaller than the first size where it wins.

Run `test/perf.sh` for a quick C comparison. For a full sweep,
`test/bench.py` (Python 3.9+) prints one JSON document per build.

```sh
test/bench.py --cc gcc --cpu 2 --references zlib zlib-ng > gcc.json
test/bench.py --language rust --cpu 2 --references crc-fast \
    --profile native --flags='-O -Ctarget-cpu=native' > rust.json
test/bench.py --stream-mib 64 --scan --models CRC-32/ISO-HDLC --algorithms clmul xor-fold > stream.json
```

Omit `--cpu` outside Linux. Choose a quiet core and leave its sibling idle.
C references require development packages and `pkg-config`. For Rust,
`--references crc-fast` uses Cargo to fetch and build the pinned crate
with default features. Keep `-O` or specify a nonzero optimization level in custom
flags. The runner times dedicated one-shot functions where available and
`checksum` elsewhere through the same wrapper as generated `calc`.
Models without a mapping in `test/bench.py` keep their generated results.
The Pi 5 benchmarks use `--tune=cortex-a76`. Pass the same option to
`test/bench.py` to reproduce the generator settings. The JSON records the
requested profile in `tune` and lists affected algorithms under `tuned`
for each model where it changes the code.
Use `--profile` to distinguish builds of the same compiler with different
flags. For a quick trial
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

On Linux the benchmark drivers also count user-mode CPU cycles for the
calling thread with `cycles:u`. The JSON stores cycles per call in
`cycles` alongside `ns`, with `scan_cycles` and `copy_cycles` for baselines.
Divide bytes by cycles for bytes per cycle. Both measurements come from
the same fastest run. `test/perf-fixed.py` reports separate medians.

Set `PERF_CYCLES=required` to fail if the hardware counter is unavailable
or only partially scheduled. The default (`auto`) omits incomplete cycle
series and keeps the timings. Use `PERF_CYCLES=off` for timing alone.
Existing JSON files without cycle counts remain valid.

To publish a CRC-only run, give its JSON a unique `id` such as `pi5-gcc`
(lowercase letters, digits and hyphens, with `m7` reserved). Keep this ID
stable across updates for shared measurement links. These links show the
current results for that build. Download JSON to keep an exact snapshot.
Put the file in `web/benchmarks/`, run
`python3 test/bench-test.py` and rebuild with `web/build.sh`.
Optional `revision` and `features` strings identify a development build and
its enabled CPU features. Keep the original version and source hash.
Set `code_matches` (for example, `"universal_crc 2.4"`) only after verifying
that the release generates identical code for every measured configuration
apart from version comments.
The chart offers bytes per cycle when every series for the selected CRC has
cycle counts. Cross-CPU comparisons group runs by source hash unless they
share an explicit `comparison` label. Use a shared label across revisions
only after checking the generated code and benchmark settings.

### How the algorithms work

`interleaved` calculates several CRCs at once on interleaved 64-bit words and combines them at the
end, the interleaved word-by-word CRC described by Andrew Kadatch and Bob Jenkins in *Everything we
know about CRC but afraid to forget* (2010). The CPU can then do several table lookups at the same
time. In C the first lane advances directly to the end of the last group while the other lanes
combine. Two overlapping 4-byte loads pack a 4–7 byte tail into one zero-padded word.
`--interleave` sets the number of CRCs. The default of 4 was the best
overall here. Its table has 4096 entries, half as many with `--interleave=1`.

The gain comes from out-of-order, superscalar CPUs running many lookups at once. 32-bit and in-order
CPUs, such as most microcontrollers, have little of that to offer and pay more for the 64-bit
arithmetic and the larger table, so `word` or `byte` suits them better.

`clmul` uses carry-less multiplication, as described by Vinodh Gopal et al. in *Fast CRC Computation
for Generic Polynomials Using PCLMULQDQ Instruction* (Intel, 2009). The message is a polynomial, and
a 128-bit block of it, multiplied by x^d mod P, moves forward over the d bits that follow it without
changing the CRC. The 128-bit loop processes four 128-bit blocks at a time. Each remaining whole block
folds into the oldest lane before the merge. The merge advances the first three lanes
independently by 384, 256 and 128 bits, then XORs all four lanes together.
If a partial block follows, the final 16-byte load overlaps the preceding block.
The fold replaces the overlap with bytes from the accumulator. Barrett reduction
then converts the final 128 bits to the CRC in four carry-less multiplications.

The 512-bit loop folds 256 bytes at a time in four registers. It handles
the partial stripe first, then advances all sixteen lanes directly to the
last position. The merge uses 256 bytes of constants. For widths up to
32 bits without a final byte reversal, 264 more bytes of powers cover
all prefix lengths. Other models reuse the merge constants after folding
up to 15 leading bytes.

For 4–8 bytes, two 4-byte loads form one zero-padded word. Its reduction
takes only two carry-less multiplications. For 9–15 bytes, two overlapping
8-byte loads form a 128-bit block. Both paths read only the supplied bytes.

Non-reflected CRCs normally reverse the bytes of each input block. For widths
up to 8 bits, the generator chooses folding constants that shift whole bytes.
Only the final block needs reversing.

On little-endian ARM64 with NEON, `clmul` and `xor-fold` also use CRC32
instructions for 32-bit models with polynomial `0x04c11db7` (IEEE) or
`0x1edc6f41` (Castagnoli). For non-reflected input such as CRC-32/BZIP2,
the code reverses the bits in each byte and converts the running state to
and from reflected order. Initial and final values can vary independently.
In C, this conversion requires GCC 11.4, 12.2, 13 or later, or Clang 4 or later.
From 4 bytes, CRC32 handles the update directly. From 960 bytes,
if PMULL is also available, each 240-byte stripe processes 112 bytes with
PMULL and 128 with CRC32 in parallel. Without CRC32 the usual PMULL or
interleaved path applies. `combine` uses PMULL or portable arithmetic.

By default, the generated C checks for PCLMULQDQ and SSSE3 at run time
on x86-64 with GCC or Clang. It checks AVX2 for XOR folding. GCC 11+ and
Clang 12+ also check AVX2, VPCLMULQDQ and AVX-512BW for 512-bit code.
On little-endian ARM64 with NEON enabled, the generated C uses PMULL when
the compiler targets it (`-march=armv8-a+crypto`, or by default on Apple CPUs).
Use `-march=armv8-a+crc` for CRC32 or `-march=armv8-a+crypto+crc` for both.
Clang 19 or later checks for missing target features at run time. This needs libgcc from
GCC 14 or later or compiler-rt. GCC has no such automatic check on ARM yet.
MSVC and clang-cl always use the table code.

Compile the generated C with `-DCRC_NO_CRC32` to disable just the ARM CRC32
instructions or `-DCRC_NO_CLMUL` to force the table code. If you set
`--name`, replace `CRC` with the upper-case prefix. For example, `--name=crc32` gives
`-DCRC32_NO_CLMUL`.

GCC 15 recognises some bit-at-a-time CRC loops and replaces them with its own code, which is why the
non-reflected `bitwise` figures differ so much from the reflected ones.

## Tests

- `test/build.sh` checks which modules are rebuilt when compiler and linker
  settings change across successive parallel builds.
- `make check` verifies the built-in models, runs generated C tests for each
  algorithm and checks that an invalid polynomial is rejected. It also compares
  C99 and Rust output from the modular and standalone generators for every
  algorithm. This comparison needs no Rust compiler.
- `make check-full` runs `test/test.sh`. It generates, compiles and runs test programs for
  every algorithm with widths from 1 to 64, all four combinations of refin and refout, every
  catalogue model and wider C types. They are compiled with strict warnings as errors and the
  undefined behaviour sanitizer. Both `clmul` and `xor-fold` run with and without
  carry-less multiplication. Hook tests cover feature masks, concurrent first
  calls and compile-time overrides. On Linux, guard pages check for reads outside the input buffer.
  If `aarch64-linux-gnu-gcc` and `qemu-aarch64` are installed, every catalogue
  model is also tested with `clmul` on 64-bit ARM, with and without PMULL, and with Clang 19 or
  later checking for it when the program runs. CRC-32 tests also cover CRC32
  instructions alone and alongside PMULL. If available, AVR GCC checks
  that the CRC-64/NVME test compiles with a 16-bit object size limit.
  `CC=clang test/test.sh` tests with Clang.
- `make check-rust` uses `rustc` to compile a `no_std` library and run debug and optimised
  tests. It compares all algorithms against C on long buffers and checks
  formatting if `rustfmt` is installed. On x86-64 it tests the fallback and,
  where supported, PCLMULQDQ with and without AVX2. With ARM64 Rust libraries, cross GCC and QEMU,
  it also tests all four combinations of PMULL and CRC32. Set `ARM_RUSTC` to use a separate cross compiler.
- `test/perf.sh` measures the speed, as above.
- `test/perf-fixed.py` compares general and fixed-size calls. Use
  `--language rust` for Rust or `--footprint` to measure linked size.

## Web page

`web/` contains the [online generator](https://www.mcgougan.se/universal_crc).
It runs universal_crc as WebAssembly in the browser and writes its files to memory.
`web/build.sh` builds the page into `web/build`, filling in the version and help text from the
tool. It needs clang with a WASI sysroot; on Debian and Ubuntu, the packages `clang`, `lld`,
`wasi-libc` and `libclang-rt-dev-wasm32`.
