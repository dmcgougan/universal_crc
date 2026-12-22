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
CRC_FAST_VERSION = "1.10.0"
# Prefer dedicated one-shot functions over the generic model dispatch.
CRC_FAST = {
    IEEE: "crc32_iso_hdlc(data)",
    "CRC-32/ISCSI": "crc32_iscsi(data)",
    "CRC-64/NVME": "crc64_nvme(data)",
    "CRC-16/ARC": "checksum(crc_fast::CrcAlgorithm::Crc16Arc, data)",
    "CRC-16/XMODEM": "checksum(crc_fast::CrcAlgorithm::Crc16Xmodem, data)",
    "CRC-32/BZIP2": "checksum(crc_fast::CrcAlgorithm::Crc32Bzip2, data)",
    "CRC-64/ECMA-182": "checksum(crc_fast::CrcAlgorithm::Crc64Ecma182, data)",
    "CRC-64/XZ": "checksum(crc_fast::CrcAlgorithm::Crc64Xz, data)",
    "CRC-64/REDIS": "checksum(crc_fast::CrcAlgorithm::Crc64Redis, data)",
}
ALGORITHMS = "xor-fold clmul interleaved word byte xor-shift nibble bitwise".split()
SIZES = [4, 7, 8, 15, 16, 31, 32, 63, 64, 65, 128, 256, 512, 640, 1024, 1500,
         2048, 3072, 4096, 6144, 8192, 12288, 16384, 32768, 61440, 65536]


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def build(*args):
    subprocess.run(args, check=True, stdout=sys.stderr)


def generator_source():
    return subprocess.check_output(["sh", ROOT / "src/amalgamate.sh"])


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
    p.add_argument("--tune", choices=["generic", "cortex-a76"], default="generic",
                   help="generator CPU tuning profile")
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
    p.add_argument("--references", nargs="+", choices=["zlib", "zlib-ng", "crc-fast"], default=[])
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
    for ref in a.references:
        if ref == "crc-fast":
            if a.language != "rust" or not CRC_FAST.keys() & set(a.models):
                p.error("crc-fast requires Rust and a supported model: " + ", ".join(CRC_FAST))
        elif a.language != "c" or IEEE not in a.models:
            p.error(ref + " requires C and " + IEEE)
    if a.cpu is not None:
        if not hasattr(os, "sched_setaffinity") or a.cpu not in os.sched_getaffinity(0):
            p.error("CPU unavailable for pinning")
        os.sched_setaffinity(0, {a.cpu})
    return a


def sample(sizes, label):
    lines = output("./perf", *map(str, sizes)).splitlines()
    samples = [line.split() for line in lines]
    times = [float(t) for t, _, _ in samples]
    if len(times) != len(sizes) or not all(math.isfinite(t) and t > 0 for t in times):
        sys.exit(f"Invalid timings for {label}")
    cycles = [float(c) for _, _, c in samples]
    if not all(math.isfinite(c) and c >= 0 for c in cycles):
        sys.exit(f"Invalid cycle counts for {label}")
    return times, [int(c, 16) for _, c, _ in samples], cycles if all(cycles) else None


def fold_cutoff(header, avx, wide):
    if wide:
        if "With 512-bit CLMUL, skip the mixed AVX2 loop" in header:
            return None
        match = re.search(r"With 512-bit CLMUL, XOR folding starts at (\d+) bytes", header)
        if match:
            return int(match[1])
    arch = "x86-64" if avx else "little-endian ARM64"
    match = re.search(rf"XOR folding starts at (\d+) bytes on {arch}", header)
    return int(match[1]) if match else None


def build_crc_fast(model, rustc, flags):
    # Keep the C loop and Rust ABI wrapper identical to the generated benchmarks.
    Path("crc.rs").write_text(f"""
pub fn calc(data: &[u8]) -> u64 {{
    crc_fast::{CRC_FAST[model]} as u64
}}
""")
    Path("Cargo.toml").write_text(f"""
[package]
name = "perf"
version = "0.0.0"
edition = "2021"

[[bin]]
name = "perf"
path = "perf.rs"

[dependencies]
crc-fast = "={CRC_FAST_VERSION}"
""")
    env = dict(os.environ, RUSTC=rustc,
               CARGO_ENCODED_RUSTFLAGS="\x1f".join(["-Cpanic=abort", *flags]))
    subprocess.run(["cargo", "rustc", "--release", "--target-dir", "target", "--",
                    "-Clink-arg=" + str(Path("perf.o").resolve())],
                   env=env, check=True, stdout=sys.stderr)
    shutil.copy("target/release/perf", "perf")


def measure(a):
    rust = a.language == "rust"
    driver = ROOT / "test/perf.c"
    flags = shlex.split(a.flags if a.flags is not None else ("-O" if rust else "-O2"))
    # Without an explicit level, rustc defaults to 0 and Cargo release to 3.
    if "crc-fast" in a.references and not re.search(
            r"(?:^| )(-O|-C ?opt-level=[123sz])(?: |$)", " ".join(flags)):
        sys.exit("Include -O or a nonzero optimization level in --flags for crc-fast")
    if any(f.startswith("-flto") for f in flags):
        sys.exit("Disable LTO so the compiler cannot hoist repeated CRC calls")
    cc = [a.cc, "-std=c99"]
    source = generator_source()
    Path("universal_crc.c").write_bytes(source)
    build(*cc, "-O2", "universal_crc.c", "-o", "generator")
    catalogue = re.findall(r' name="([^"]+)"', output("./generator", "--list-models"))
    for model in a.models:
        if model not in catalogue:
            sys.exit("Use the full catalogue model name: " + model)
    defines = [f"-DPERF_RUNS={a.runs}", f"-DPERF_MS={a.ms}"]
    compiler = output(a.rustc if rust else a.cc, "--version").splitlines()[0]
    result = dict(version=output("./generator", "--version").splitlines()[0],
                  source=hashlib.sha256(source).hexdigest(),
                  cpu=a.machine, arch=platform.machine(), pin=a.cpu,
                  language="Rust" if rust else "C99", compiler=compiler, flags=flags,
                  sizes=a.sizes, runs=a.runs, ms=a.ms, references={}, models={})
    result["tune"] = a.tune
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
        result[label + "_ns"], _, cycles = sample(a.sizes, label)
        if cycles:
            result[label + "_cycles"] = cycles
    if rust:
        shutil.copy(ROOT / "test/perf.rs", "perf.rs")
        result["driver"] = output(a.cc, "--version").splitlines()[0]
        build(*cc, "-O2", *defines, "-DPERF_RUST", "-Dmain=exercise", "-c", driver, "-o", "perf.o")
        features = output(a.rustc, *flags, "--print", "cfg")
        avx = 'target_arch="x86_64"' in features and all(
            f'target_feature="{f}"' in features for f in ("sse2", "pclmulqdq", "ssse3", "avx2"))
        wide = avx and all(f'target_feature="{f}"' in features for f in ("vpclmulqdq", "avx512bw"))
        neon = all(f in features for f in ('target_arch="aarch64"', 'target_endian="little"',
                                           'target_feature="aes"', 'target_feature="neon"'))
    else:
        probe = """int main(void)
{
#if defined(__x86_64__) && defined(__GNUC__) && !defined(CRC_NO_CLMUL)
    if (!(__builtin_cpu_supports("avx2") && __builtin_cpu_supports("ssse3") &&
          __builtin_cpu_supports("pclmul"))) return 1;
#if !defined(CRC_NO_AVX512) && (__GNUC__ >= 11 || (defined(__clang__) && __clang_major__ >= 12))
    if (__builtin_cpu_supports("vpclmulqdq") && __builtin_cpu_supports("avx512bw")) return 3;
#endif
    return 0;
#elif defined(__aarch64__) && defined(__AARCH64EL__) && defined(__ARM_NEON) && !defined(CRC_NO_CLMUL)
#ifdef __ARM_FEATURE_AES
    return 2;
#elif defined(__clang__) && __clang_major__ >= 19
    return __builtin_cpu_supports("aes") ? 2 : 1;
#else
    return 1;
#endif
#else
    return 1;
#endif
}
"""
        Path("probe.c").write_text(probe)
        build(*cc, *flags, "probe.c", "-o", "probe")
        status = subprocess.run(["./probe"]).returncode
        avx, neon, wide = status in (0, 3), status == 2, status == 3
    for model in dict.fromkeys(a.models):
        row = dict(cutoff=None, ns={})
        result["models"][model] = row
        checks = None
        supported = model in CRC_FAST if rust else model == IEEE
        for algo in dict.fromkeys(a.algorithms + (a.references if supported else [])):
            print(model, algo, file=sys.stderr, flush=True)
            if algo == "crc-fast":
                result["references"][algo] = CRC_FAST_VERSION
                build_crc_fast(model, a.rustc, flags)
            elif algo in a.references:
                result["references"][algo] = output("pkg-config", "--modversion", algo)
                libs = shlex.split(output("pkg-config", "--cflags", "--libs", algo))
                macro = "-DPERF_ZLIB" if algo == "zlib" else "-DPERF_ZLIB_NG"
                build(*cc, *flags, *defines, macro, driver, *libs, "-o", "perf")
            else:
                build("./generator", "-m", model, "-a", algo, "--language", a.language,
                      "--tune", a.tune, "-o", ".")
                if algo in ("clmul", "xor-fold"):
                    header = Path("crc.rs" if rust else "crc.h").read_text()
                    if f"--tune={a.tune}" in header:
                        row.setdefault("tuned", []).append(algo)
                    if algo == "xor-fold" and (avx or neon):
                        row["cutoff"] = fold_cutoff(header, avx, wide)
                if rust:
                    build(a.rustc, "--edition=2021", "-Cpanic=abort", *flags,
                          "-Clink-arg=perf.o", "perf.rs", "-o", "perf")
                else:
                    build(*cc, *flags, *defines, "-I.", driver, "crc.c", "-o", "perf")
            times, values, cycles = sample(a.sizes, f"{model} {algo}")
            if checks is not None and checks != values:
                sys.exit(f"CRC mismatch for {model} {algo}")
            checks = values
            row["ns"][algo] = times
            if cycles:
                row.setdefault("cycles", {})[algo] = cycles
    if any("cycles" in row for row in result["models"].values()) or any(
            key in result for key in ("scan_cycles", "copy_cycles")):
        result["cycle_event"] = "cycles:u"
    else:
        print("Timing only, no hardware cycles recorded", file=sys.stderr)
    return result


if __name__ == "__main__":
    args = options()
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        data = measure(args)
    # Keep one timing series per line for readable diffs.
    text = json.dumps(data, indent=2)
    print(re.sub(r"\[[0-9.,\s]+\]", lambda m: " ".join(m[0].split()), text))
