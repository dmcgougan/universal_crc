#!/usr/bin/env python3
"""Compare variable length, literal length and fixed-size CRC calls.

Run make first. Examples:
  test/perf-fixed.py --cpu 3 --sizes 7 20 60 --algorithms clmul interleaved
  test/perf-fixed.py --language rust --flags="-Copt-level=3 -Ctarget-cpu=native"
  test/perf-fixed.py --footprint --flags=-Os
  test/perf-fixed.py --footprint --cc arm-none-eabi-gcc --flags="-Os -mcpu=cortex-m4 -mthumb"

Use --full for a larger model and size sweep. Give --sizes to select a custom
batch. Footprints include thin caller adapters and exclude external runtime
symbols. Use LD and SIZE to select ELF tools for a cross target.
"""
import argparse
from collections import defaultdict
import os
from pathlib import Path
import re
import shlex
import statistics
import sys
import tempfile
import time

sys.dont_write_bytecode = True
from bench import ALGORITHMS, IEEE, ROOT, build, machine, output

SHORT = [4, 8, 20, 60, 64]
FULL = [*range(1, 10), 12, 15, 16, 17, 20, 28, 31, 32, 33, 40, 48, 60, 63, 64, 65,
        96, 127, 128, 129, 192, 255, 256, 257, 512, 1500, 4096]
MODELS = [IEEE, "CRC-32/BZIP2", "CRC-32/ISCSI", "CRC-16/ARC", "CRC-64/XZ", "CRC-12/UMTS"]
MODES = {"chain": ["general", "literal", "fixed"],
         "independent": ["general", "literal", "fixed"],
         "calc": ["general", "literal", "fixed", "via"]}


def options():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--generator", type=Path, default=ROOT / "build/universal_crc")
    p.add_argument("--language", choices=["c", "rust"], default="c")
    p.add_argument("--cc", default=os.environ.get("CC", "cc"))
    p.add_argument("--rustc", default=os.environ.get("RUSTC", "rustc"))
    p.add_argument("--flags", help="code flags, default -O3 or Rust -O -Ctarget-cpu=native")
    p.add_argument("--cpu", type=int, help="pin to a Linux logical CPU")
    p.add_argument("--models", nargs="+")
    p.add_argument("--algorithms", nargs="+", choices=ALGORITHMS, default=["clmul"])
    p.add_argument("--interleave", type=int, choices=range(1, 9))
    p.add_argument("--sizes", nargs="+", type=int)
    p.add_argument("--full", action="store_true", help="use six models and the full size sweep")
    p.add_argument("--footprint", action="store_true", help="measure code size instead of speed")
    p.add_argument("--ms", type=int, default=2, help="minimum ms per sample (default 2)")
    p.add_argument("--runs", type=int, default=7, help="samples per case (default 7)")
    a = p.parse_args()
    a.generator = a.generator.resolve()
    if not a.generator.is_file():
        p.error("Generator missing. Run make first.")
    if a.cpu is not None:
        if not hasattr(os, "sched_setaffinity") or a.cpu not in os.sched_getaffinity(0):
            p.error("CPU unavailable for pinning")
        os.sched_setaffinity(0, {a.cpu})
    if not 1 <= a.ms <= 1000 or not 1 <= a.runs <= 1000:
        p.error("--ms and --runs must be between 1 and 1000")
    if a.sizes and not all(1 <= n <= 65535 for n in a.sizes):
        p.error("sizes must be between 1 and 65535")
    a.models = a.models or (MODELS if a.full else [IEEE])
    a.rust = a.language == "rust"
    a.flags = shlex.split(a.flags or ("-O -Ctarget-cpu=native" if a.rust else "-O3"))
    if any("lto" in f for f in a.flags):
        p.error("Disable LTO to preserve the call boundaries")
    return a


def batches(a):
    if a.footprint:
        yield []
        if not a.sizes:
            yield [60]
            yield SHORT
            yield [1, 2, 3, 4, 7, 8, 16, 20, 28, 32, 40, 48, 60, 64, 96, 128]
            return
    sizes = sorted(set(a.sizes or (FULL if a.full else SHORT)))
    for i in range(0, len(sizes), 16):
        yield sizes[i:i + 16]


def adapters(a, sizes):
    # Literal C calls see the definition. General and fixed calls see the
    # public header only. Rust gets the same array type for both known sizes.
    consumer = ["pub mod crc;"] if a.rust else ['#include "crc.h"']
    literal = ['#include "crc.c"']
    prototypes = ["uint64_t initial(void);"]
    cases = []
    if a.rust:
        consumer.append('#[no_mangle] pub extern "C" fn initial() -> u64 { crc::init() as u64 }')
    else:
        consumer.append("uint64_t initial(void) { return crc_init(); }")
        ctype = re.search(r"(uint\d+_t) crc_init\(", Path("crc.h").read_text())[1]

    def adapter(name, n, c, rust):
        prototypes.append(f"function {name};")
        if a.rust:
            # The C loop always passes at least n initialized bytes.
            data = f"&*p.cast::<[u8; {n}]>()" if n else "core::slice::from_raw_parts(p, len)"
            consumer.append(f'''#[no_mangle]
pub unsafe extern "C" fn {name}(s: u64, p: *const u8, len: usize) -> u64 {{
    let data = unsafe {{ {data} }};
    {rust} as u64
}}''')
        else:
            unit = literal if name.startswith("literal") else consumer
            unit.append(f'''uint64_t {name}(uint64_t s, const uint8_t *p, size_t len)
{{
    (void)s;
    (void)len;
    return {c};
}}''')

    def pair(tag, n=0):
        size = f"_{n}" if n else ""
        suffix = size if tag == "fixed" else ""
        length = "" if suffix else f", {n or 'len'}"
        seed = f"({ctype})s" if not a.rust else "s"
        adapter(f"{tag}_update{size}", n, f"crc_update{suffix}({seed}, p{length})",
                f"crc::update{suffix}(s as _, data)")
        adapter(f"{tag}_calc{size}", n, f"crc_calc{suffix}(p{length})",
                f"crc::calc{suffix}(data)")

    pair("general")
    for n in sizes:
        if not a.footprint:
            pair("literal", n)
        pair("fixed", n)
        if a.footprint:
            continue
        adapter(f"via_update_{n}", n, f"crc_final(crc_update_{n}(crc_init(), p))",
                f"crc::finalize(crc::update_{n}(crc::init(), data))")
        for mode, tags in MODES.items():
            op = "calc" if mode == "calc" else "update"
            for tag in tags:
                call = f"{tag}_{op}_{n}"
                if tag == "general":
                    call = f"general_{op}"
                if tag == "via":
                    call = f"via_update_{n}"
                cases.append(f'{{{n}, "{mode}_{tag}", {call}, general_{op}, '
                             f'{int(mode == "chain")}, 0}}')
    if a.rust:
        if a.footprint:
            consumer.insert(0, "#![no_std]")
        else:
            consumer.append('extern "C" { fn exercise() -> i32; }\n'
                            'fn main() { std::process::exit(unsafe { exercise() }); }')
        Path("caller.rs").write_text("\n".join(consumer))
    else:
        Path("caller.c").write_text("\n".join(consumer))
        Path("literal.c").write_text("\n".join(literal))
    Path("cases.h").write_text("\n".join(prototypes) + "\nstatic struct measurement cases[] = {\n"
                               + ",\n".join(cases) + "\n};\n")


def compile_case(a):
    cc = [a.cc, "-std=c99"]
    if not a.footprint:
        build(*cc, "-O2", f"-DPERF_MS={a.ms}", f"-DPERF_RUNS={a.runs}", "-I.",
              *(["-Dmain=exercise"] if a.rust else []), "-c", ROOT / "test/perf-fixed.c", "-o", "perf.o")
    if a.rust:
        flags = ["--crate-type=lib"] if a.footprint else ["-Clink-arg=perf.o", "-o", "perf"]
        build(a.rustc, "--edition=2021", "-Aunused_variables", "-Cpanic=abort", "-Ccodegen-units=1",
              *a.flags, *flags, "--emit=obj" if a.footprint else "--emit=link", "caller.rs")
        return ["caller.o"]
    build(*cc, *a.flags, "-ffunction-sections", "-fdata-sections", "-c", "caller.c", "literal.c")
    if not a.footprint:
        build(*cc, *a.flags, "caller.o", "literal.o", "perf.o", "-o", "perf")
    return ["caller.o", "literal.o"]


def footprint(a, sizes, objects):
    ld = os.getenv("LD") or output(a.cc, "-print-prog-name=ld")
    size = os.getenv("SIZE", "size")
    updates = [f"fixed_update_{n}" for n in sizes]
    calcs = [f"fixed_calc_{n}" for n in sizes]
    roots = {"unused": [], "update": updates, "calc": calcs,
             "pair": updates[:1] + calcs[:1], "all": updates + calcs}
    for label, symbols in roots.items():
        if not sizes and label != "unused":
            continue
        keep = [arg for symbol in ["general_update", "general_calc", *symbols]
                for arg in ("-u", symbol)]
        build(ld, "-r", "--gc-sections", *keep, *objects, "-o", "kept.o")
        sections = output(size, "-A", "kept.o").splitlines()
        text = sum(int(s.split()[1]) for s in sections if s.startswith(".text"))
        data = sum(int(s.split()[1]) for s in sections if s.startswith(".rodata"))
        print(f"{label:8} {text:8} {data:8} {text + data:8}")


def table(sizes, series):
    print(" bytes   chained update          independent update         calc (via fixed update last)")
    print("         general literal   fixed  general literal   fixed  general literal   fixed     via")
    for n in sizes:
        print(f"{n:6}", *(f"{statistics.median(series[n, mode + '_' + tag]):7.2f}"
                          for mode, tags in MODES.items() for tag in tags))


def timings(sizes):
    times, counts = defaultdict(list), defaultdict(list)
    for line in output("./perf").splitlines():
        n, name, ns, cycles = line.split()
        times[int(n), name].append(float(ns))
        counts[int(n), name].append(float(cycles))
    print("Median ns per call")
    table(sizes, times)
    if all(all(values) for values in counts.values()):
        print("Median user cycles per call")
        table(sizes, counts)


def main(a):
    compiler = output(a.rustc if a.rust else a.cc, "--version").splitlines()[0]
    pin = f"CPU {a.cpu}" if a.cpu is not None else "unpinned"
    print(machine(), pin, compiler, *a.flags)
    print("Linked bytes, generic calls always retained, pair means first size" if a.footprint
          else f"{a.runs} shuffled rounds, {a.ms} ms minimum per sample")
    for model in a.models:
        for algo in a.algorithms:
            extra = [f"--interleave={a.interleave}"] if a.interleave else []
            for sizes in batches(a):
                start = time.perf_counter()
                build(a.generator, "-m", model, "-a", algo, "--language", a.language, *extra,
                      *(f"--fixed-size={n}" for n in sizes), "-o", ".")
                generated = time.perf_counter()
                adapters(a, sizes)
                objects = compile_case(a)
                print(model, algo, *extra, *sizes, flush=True)
                if a.footprint:
                    source = sum(p.stat().st_size for p in Path().glob("crc.*"))
                    print(f"{source} source bytes, {(generated-start)*1000:.1f} ms generation,"
                          f" {(time.perf_counter()-generated)*1000:.1f} ms compile")
                    print("retained     text   rodata    total")
                    footprint(a, sizes, objects)
                else:
                    timings(sizes)


if __name__ == "__main__":
    args = options()
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        main(args)
