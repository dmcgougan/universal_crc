#!/usr/bin/env python3
"""Measure generated CRCs on cached or streaming input and write JSON to stdout."""

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
IEEE = "CRC-32/ISO-HDLC"
MODELS = [IEEE, "CRC-3/GSM", "CRC-8/SMBUS", "CRC-16/XMODEM", "CRC-16/ARC",
          "CRC-32/BZIP2", "CRC-32/ISCSI", "CRC-64/ECMA-182", "CRC-64/XZ",
          "CRC-64/NVME", "CRC-64/REDIS"]
ALGORITHMS = "xor-fold clmul interleaved word byte nibble2 nibble bitwise".split()
SIZES = [4, 7, 8, 15, 16, 31, 32, 63, 64, 65, 128, 256, 512, 640, 1024, 1500,
         2048, 3072, 4096, 6144, 8192, 12288, 16384, 32768, 61440, 65536]


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def build(*args):
    subprocess.run(args, check=True, stdout=sys.stderr)


def machine():
    info = Path("/proc/cpuinfo")
    if info.exists():
        for line in info.read_text().splitlines():
            if line.split(":")[0].strip() == "model name":
                return line.split(":", 1)[1].strip()
    return platform.processor() or platform.machine()


def options():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--language", choices=["c", "rust"], default="c")
    p.add_argument("--cc", default=os.environ.get("CC", "cc"))
    p.add_argument("--rustc", default=os.environ.get("RUSTC", "rustc"))
    p.add_argument("--flags", help="generated code flags, default -O2 for C or -O for Rust")
    p.add_argument("--cpu", type=int, help="pin to a Linux logical CPU")
    p.add_argument("--machine", default=machine(), help="CPU label")
    p.add_argument("--memory", type=str.strip, help="memory configuration, e.g. '2 × 4 GiB DDR4-2133'")
    p.add_argument("--profile", help="short label for builds with different flags")
    p.add_argument("--models", nargs="+", default=MODELS, help="catalogue names")
    p.add_argument("--algorithms", nargs="+", choices=ALGORITHMS, default=ALGORITHMS)
    p.add_argument("--sizes", nargs="+", type=int, default=SIZES, help="bytes per call")
    p.add_argument("--stream-mib", type=int, metavar="N",
                   help="walk N MiB of input instead of reusing one buffer")
    mode = p.add_mutually_exclusive_group()
    mode.add_argument("--copy", action="store_true",
                      help="time memcpy alone and memcpy followed by a CRC of the destination")
    mode.add_argument("--scan", action="store_true", help="also time a read-only scan without CRC")
    p.add_argument("--references", nargs="+", choices=["zlib", "zlib-ng"], default=[])
    p.add_argument("--ms", type=int, default=3, help="calibration time in ms (default 3)")
    p.add_argument("--runs", type=int, default=7, help="timed runs per size (default 7)")
    a = p.parse_args()
    if not 1 <= a.ms <= 1000 or not 1 <= a.runs <= 1000:
        p.error("--ms and --runs must be between 1 and 1000")
    if not all(1 <= n <= 65536 for n in a.sizes):
        p.error("sizes must be between 1 and 65536")
    if a.stream_mib is not None and not 1 <= a.stream_mib <= 4095:
        p.error("--stream-mib must be between 1 and 4095")
    a.sizes = sorted(set(a.sizes))
    if a.references and (a.language != "c" or IEEE not in a.models):
        p.error("references require C and " + IEEE)
    if a.cpu is not None:
        if not hasattr(os, "sched_setaffinity") or a.cpu not in os.sched_getaffinity(0):
            p.error("CPU unavailable for pinning")
        os.sched_setaffinity(0, {a.cpu})
    return a


def sample(sizes, label):
    lines = output("./perf", *map(str, sizes)).splitlines()
    samples = [line.split() for line in lines]
    times = [float(t) for t, _ in samples]
    if len(times) != len(sizes) or not all(math.isfinite(t) and t > 0 for t in times):
        sys.exit(f"Invalid timings for {label}")
    return times, [int(c, 16) for _, c in samples]


def measure(a):
    rust = a.language == "rust"
    source = ROOT / "universal_crc.c"
    driver = ROOT / "test/perf.c"
    flags = shlex.split(a.flags if a.flags is not None else ("-O" if rust else "-O2"))
    if any(f.startswith("-flto") for f in flags):
        sys.exit("Disable LTO so the compiler cannot hoist repeated CRC calls")
    cc = [a.cc, "-std=c99"]
    build(*cc, "-O2", source, "-o", "generator")
    catalogue = re.findall(r' name="([^"]+)"', output("./generator", "--list-models"))
    for model in a.models:
        if model not in catalogue:
            sys.exit("Use the full catalogue model name: " + model)
    defines = ["-DPERF_SWEEP", f"-DPERF_RUNS={a.runs}", f"-DPERF_MS={a.ms}"]
    compiler = output(a.rustc if rust else a.cc, "--version").splitlines()[0]
    result = dict(version=output("./generator", "--version").splitlines()[0],
                  source=hashlib.sha256(source.read_bytes()).hexdigest(),
                  cpu=a.machine, arch=platform.machine(), pin=a.cpu,
                  language="Rust" if rust else "C99", compiler=compiler, flags=flags,
                  sizes=a.sizes, runs=a.runs, ms=a.ms, references={}, models={})
    if a.profile:
        result["profile"] = a.profile
    if a.memory:
        result["memory"] = a.memory
    if a.stream_mib:
        result["stream_mib"] = a.stream_mib
        defines.append(f"-DPERF_STREAM_MIB={a.stream_mib}")
    if a.copy:
        defines.append("-DPERF_COPY")
    if a.scan or a.copy:
        label, macro = ("copy", "-DPERF_COPY_ONLY") if a.copy else ("scan", "-DPERF_SCAN")
        print("Reference:", label, file=sys.stderr, flush=True)
        driver_flags = ["-O2"] if rust else flags
        build(*cc, *driver_flags, *defines, macro, driver, "-o", "perf")
        result[label + "_ns"], _ = sample(a.sizes, label)
    if rust:
        shutil.copy(ROOT / "test/perf.rs", "perf.rs")
        result["driver"] = output(a.cc, "--version").splitlines()[0]
        build(*cc, "-O2", *defines, "-DPERF_RUST", "-Dmain=exercise", "-c", driver, "-o", "perf.o")
        features = output(a.rustc, *flags, "--print", "cfg")
        avx = 'target_arch="x86_64"' in features and all(
            f'target_feature="{f}"' in features for f in ("sse2", "pclmulqdq", "ssse3", "avx2"))
    else:
        probe = """int main(void)
{
#if defined(__x86_64__) && defined(__GNUC__) && !defined(CRC_NO_CLMUL)
    return !(__builtin_cpu_supports("avx2") && __builtin_cpu_supports("ssse3") &&
             __builtin_cpu_supports("pclmul"));
#else
    return 1;
#endif
}
"""
        Path("probe.c").write_text(probe)
        build(*cc, *flags, "probe.c", "-o", "probe")
        avx = subprocess.run(["./probe"]).returncode == 0
    for model in dict.fromkeys(a.models):
        row = dict(cutoff=None, ns={})
        result["models"][model] = row
        checks = None
        for algo in dict.fromkeys(a.algorithms + (a.references if model == IEEE else [])):
            print(model, algo, file=sys.stderr, flush=True)
            if algo in a.references:
                result["references"][algo] = output("pkg-config", "--modversion", algo)
                libs = shlex.split(output("pkg-config", "--cflags", "--libs", algo))
                macro = "-DPERF_ZLIB" if algo == "zlib" else "-DPERF_ZLIB_NG"
                build(*cc, *flags, *defines, macro, driver, *libs, "-o", "perf")
            else:
                build("./generator", "-m", model, "-a", algo, "--language", a.language, "-o", ".")
                if algo == "xor-fold" and avx:
                    header = Path("crc.rs" if rust else "crc.h").read_text()
                    match = re.search(r"XOR folding starts at (\d+) bytes", header)
                    if match:
                        row["cutoff"] = int(match[1])
                if rust:
                    build(a.rustc, "--edition=2021", "-Cpanic=abort", *flags,
                          "-Clink-arg=perf.o", "perf.rs", "-o", "perf")
                else:
                    build(*cc, *flags, *defines, "-I.", driver, "crc.c", "-o", "perf")
            times, values = sample(a.sizes, f"{model} {algo}")
            if checks is not None and checks != values:
                sys.exit(f"CRC mismatch for {model} {algo}")
            checks = values
            row["ns"][algo] = times
    return result


if __name__ == "__main__":
    args = options()
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        data = measure(args)
    # Keep one timing series per line for readable diffs.
    text = json.dumps(data, indent=2)
    print(re.sub(r"\[[0-9.,\s]+\]", lambda m: " ".join(m[0].split()), text))
