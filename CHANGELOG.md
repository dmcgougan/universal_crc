# universal_crc release notes

## Changes in 2.4

- Added 512-bit VPCLMULQDQ folding on x86-64 and `--max-vector-bits`.
- Added `--tune=cortex-a76` for long ARM64 PMULL updates.
- Added ARM64 CRC32 instructions and a CRC32/PMULL hybrid for both bit
  orders of the IEEE and Castagnoli CRC-32 polynomials.
- Extended `xor-fold` to little-endian ARM64 with NEON and PMULL.
- Added `--cpu-detect` to use application CPU detection with `clmul` and
  `xor-fold` in C99 and Rust.
- Added `--combine` to combine CRCs of independent chunks in C99 and Rust.
- Added repeatable `--fixed-size` for known record lengths in C and Rust.
- Added `xor-shift` for table-free updates on 32-bit and 64-bit CPUs.
- Removed `nibble2`. Use `nibble` for a 16-entry table or `xor-shift` for no table.
- Moved generator sources to `src/` and the executable to `build/universal_crc`.
  Run `make amalgamation` to produce the standalone `build/universal_crc.c`.
- Added integration examples, detailed algorithm articles and shareable
  benchmark views to the website. Compare results on the Core i5-11400
  and Raspberry Pi 5, or speed and flash use on Cortex-M7.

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
  GCC. On an Intel Core i3-10100 with GCC 15.2 at `-O2`, it runs at 22-27 GB/s on large buffers,
  about six times `interleaved` and zlib's `crc32()`.
- The tests also run `clmul` without carry-less multiplication, and on 64-bit ARM under QEMU.

## Changes in 2.0

This version is not compatible with 1.x command lines.

- Options named as in the CRC catalogue: `--width`, `--poly`, `--init`, `--refin`, `--refout` and
  `--xorout`. `--refin` and `--refout` can differ. `--model` selects a built-in catalogue model,
  and catalogue lines can be pasted as `KEY=VALUE` arguments.
- `--augmented-init` replaces `-n`. The 1.x options `-b`, `--bits`, `--xor`, `-r`, `--reverse`
  and `--tab-type` are gone.
- New `interleaved` algorithm, for every CRC. On an Intel Core i3-10100 with GCC 15.2
  at `-O2`, it is as fast as zlib's `crc32()` on large buffers and several times faster on short ones.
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
