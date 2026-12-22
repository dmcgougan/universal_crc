# universal_crc

[**Generate code online**](https://www.mcgougan.se/universal_crc) ·
[Benchmarks](https://www.mcgougan.se/universal_crc#performance) ·
[How it works](https://www.mcgougan.se/universal_crc#how)

Generate **standalone C99 or Rust code** for any CRC from 1 to 64 bits.
Choose one of 112 built-in [CRC models](https://reveng.sourceforge.io/crc-catalogue/)
or supply your own polynomial and parameters.

The generated code can deliver **world-class performance**. For CRC-32/ISO-HDLC
on a cached 64 KiB buffer, generated Rust exceeded the throughput of
`crc-fast` 1.10.0 by
[46% on a Core i5-11400](https://www.mcgougan.se/universal_crc#section=performance&bench-id=i5-11400-rust&bench-model=CRC-32%2FISO-HDLC&bench-size=65536&bench-rate=ns&bench-unit=GB%2Fs&bench-show=xor-fold%2Ccrc-fast) with `xor-fold`
and [87% on a Raspberry Pi 5](https://www.mcgougan.se/universal_crc#section=performance&bench-id=pi5-rust&bench-model=CRC-32%2FISO-HDLC&bench-size=65536&bench-rate=ns&bench-unit=GB%2Fs&bench-show=clmul%2Ccrc-fast) with `clmul`.

Use the generated files directly in your project. They have no external
dependencies and are free to use for any purpose, including commercial
software. Rust output works in `no_std` crates.

## Quick start

From a checkout, build the generator with GNU Make and a C99 compiler.

```sh
make
mkdir -p example
```

### C99

Generate CRC-32/ISO-HDLC and run its self-test. A successful run prints `OK`.

```sh
build/universal_crc -m CRC-32 -a clmul --test -o example
cc -O2 example/crc.c example/crc_test.c -o example/crc_test
./example/crc_test
```

Compile `crc.c` with your program and include `crc.h`. Omit `--test` to skip
generating `crc_test.c`.

```c
#include "crc.h"
#include <assert.h>

int main(void)
{
    assert(crc_calc("123456789", 9) == 0xcbf43926);
    return 0;
}
```

### Rust

Generate a single module with inline tests and run them with Rust 1.83 or later.

```sh
build/universal_crc --language=rust -m CRC-32 -a clmul --test -o example
rustc --edition=2021 --test example/crc.rs -o example/crc_test_rs
./example/crc_test_rs
```

Put `crc.rs` next to `main.rs`.

```rust
mod crc;

fn main() {
    assert_eq!(crc::calc(b"123456789"), 0xcbf43926);
}
```

## Choosing an algorithm

| Use case | Start with |
|---|---|
| Desktops and servers with x86-64 or ARM64 acceleration | `clmul` |
| Long buffers on those CPUs | Compare `xor-fold` with `clmul` for your polynomial |
| Other out-of-order 64-bit CPUs | `interleaved` |
| 32-bit microcontrollers | `word` for speed or `xor-shift` for no lookup table |
| Small targets | `byte` (CLI default), `nibble` for a 16-entry table or `bitwise` for no table |

For CRC-32/ISO-HDLC on a cached 64 KiB buffer, `xor-fold` reached **19.78 bytes
per cycle** and `clmul` reached **15.84** on a Core i5-11400 (GCC 15.2, `-O2`).
[Compare your CRC and buffer size](https://www.mcgougan.se/universal_crc#performance).

Both accelerated algorithms have portable fallbacks. On x86-64, generated C
checks CPU support at runtime with GCC or Clang. Rust uses compile-time
features by default. See [CPU detection](doc/guide.md#runtime-cpu-detection)
and [Rust build flags](doc/guide.md#rust).

## Going further

- Run `build/universal_crc --list-models` or specify [custom parameters](doc/guide.md#catalogue-parameters).
- Stream data with the update functions in [C99](doc/guide.md#c99-default) or [Rust](doc/guide.md#rust).
- Use [`--fixed-size`](doc/guide.md#fixed-size-records) for known record lengths or
  [`--combine`](doc/guide.md#combining-independent-crcs) to join independently calculated CRCs.
- See the [full guide](doc/guide.md) for installation, CLI options, tuning and tests,
  or read the [release notes](CHANGELOG.md).

## License and contact

The generator is licensed under [GPLv3](LICENSE). The generated code is free
to use, copy, modify and distribute without conditions.

Bug reports and feedback are welcome at <danjel@mcgougan.se>.
