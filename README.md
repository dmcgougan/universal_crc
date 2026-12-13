# universal_crc

**universal_crc** generates portable, optimized C code that calculates a CRC: any width from 1
to 64 bits, any polynomial, and all the parameters of the
[CRC catalogue](https://reveng.sourceforge.io/crc-catalogue/). All 112 catalogue models up to
64 bits are built in.

## Building

```
cc -O2 -o universal_crc universal_crc.c
```

Any C99 compiler works.

## Quick start

```
universal_crc --model=CRC-32 --algorithm=clmul -o src
```

writes `src/crc.h` and `src/crc.c`. Use them like this:

```c
#include "crc.h"

uint32_t crc = crc_calc(data, len);       /* all at once */

uint32_t crc = crc_init();                /* or in pieces */
crc = crc_update(crc, part1, len1);
crc = crc_update(crc, part2, len2);
crc = crc_final(crc);
```

`--name=crc32` renames the functions, the table and the files, so several CRCs can live in one
program. `--test` also writes a test program that checks the generated code against the
reference implementation in universal_crc. Without `-o`, everything is written to standard
output as one file that compiles on its own.

The generated code is plain C99 with `<stdint.h>` types. It works on any CPU and byte order without
configuration, passes the undefined behaviour sanitizer, compiles without warnings under
`-Wall -Wextra -Wconversion -Wsign-conversion`, and can be included from C++.

A CRC can also be given as it is printed in the catalogue; `check` and `residue` are verified:

```
universal_crc width=16 poly=0x1021 init=0xffff refin=false refout=false xorout=0x0000 \
    check=0x29b1 residue=0x0000 name="CRC-16/IBM-3740"
```

## Help text

```
universal_crc version 2.1
Copyright (C) 2011-2026 Danjel McGougan <danjel@mcgougan.se>

Usage: universal_crc [OPTION]... [KEY=VALUE]...
Generate C code that calculates a CRC.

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
  -a, --algorithm=ALGO  algorithm, see below (default byte)
      --interleave=N    CRCs calculated at once by the interleaved
                        algorithm, also used by clmul, 1-8 (default 4)
      --name=NAME       prefix of the functions and table, and the file
                        name (default crc)
      --crc-type=TYPE   C type of the CRC: an unsigned type at least as wide
                        as the default, the smallest uintN_t that fits
      --table-type=TYPE C type of the table entries, with the same rules
                        (default: the CRC type)
  -o, --output=DIR      write NAME.h and NAME.c in DIR; without -o, all
                        files are written to standard output
      --test            also generate a test program (NAME_test.c)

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

From `test/perf.sh` on an Intel Core i3-10100 with gcc 15.2 and `-O2`. The columns are CRC widths;
r means reflected. zlib's `crc32()` is shown for comparison.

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
added by table. It uses PCLMULQDQ on x86-64 with GCC or Clang, checked when the program runs. On
64-bit ARM it uses PMULL when the compiler targets it, with `-march=armv8-a+crypto` or by default on
Apple CPUs; otherwise, with Clang 19 or later, it checks for PMULL when the program runs, which
needs libgcc from GCC 14 or later, or compiler-rt, to link. GCC has no such check on ARM yet.
Elsewhere, on CPUs without the instructions, for data shorter than 64 bytes and for the bytes after
the last 16-byte block, it uses the `interleaved` code and its table. Define `CRC_NO_CLMUL`
(`NAME_NO_CLMUL` with `--name=name`) to use only the table code. With MSVC and clang-cl it uses the
table code for now.

Run the script on your own machine, with your own compiler flags:

```
test/perf.sh -O3 -march=native
```

gcc 15 recognises some bit-at-a-time CRC loops and replaces them with its own code, which is why the
non-reflected `bitwise` figures differ so much from the reflected ones.

## Tests

- `test/test.sh` checks the built-in models, then generates, compiles and runs test programs for
  every algorithm with widths from 1 to 64, all four combinations of refin and refout, every
  catalogue model and wider C types. They are compiled with strict warnings as errors and the
  undefined behaviour sanitizer. `clmul` is tested both with and without carry-less
  multiplication. If `aarch64-linux-gnu-gcc` and `qemu-aarch64` are installed, every catalogue
  model is also tested with `clmul` on 64-bit ARM, with and without PMULL, and with Clang 19 or
  later checking for it when the program runs. `CC=clang test/test.sh` tests with clang.
- `test/perf.sh` measures the speed, as above.

## Web page

`web/` holds the page at <https://www.mcgougan.se/>, where the code can be generated in the
browser: universal_crc, compiled to WebAssembly, runs there and writes its files to memory.
`web/build.sh` builds the page into `web/build`, filling in the version and help text from the
tool. It needs clang with a WASI sysroot; on Debian and Ubuntu, the packages `clang`, `lld`,
`wasi-libc` and `libclang-rt-dev-wasm32`.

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
