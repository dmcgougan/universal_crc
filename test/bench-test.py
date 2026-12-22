#!/usr/bin/env python3
"""Smoke-test the benchmark runner and check published measurements."""

import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.dont_write_bytecode = True
import bench


class BenchmarkTests(unittest.TestCase):
    def check_times(self, sizes, samples, label):
        self.assertEqual(len(samples), len(sizes), label)
        self.assertTrue(all(type(t) in (int, float) and math.isfinite(t) and t > 0
                            for t in samples), label)

    def validate(self, data):
        sizes = data["sizes"]
        self.assertTrue(sizes)
        self.assertEqual(sizes, sorted(set(sizes)))
        self.assertTrue(all(type(n) is int and 1 <= n <= 65536 for n in sizes))
        self.assertIn(data["language"], ("C99", "Rust"))
        self.assertRegex(data["source"], r"^[0-9a-f]{64}$")
        for field in ("version", "cpu", "arch", "compiler"):
            self.assertTrue(data[field].strip(), field)
        if "memory" in data:
            self.assertTrue(data["memory"].strip())
        self.assertIsInstance(data["flags"], list)
        self.assertTrue(all(isinstance(f, str) for f in data["flags"]))
        for field in ("ms", "runs"):
            self.assertGreater(data[field], 0)
        if "stream_mib" in data:
            self.assertIs(type(data["stream_mib"]), int)
            self.assertTrue(1 <= data["stream_mib"] <= 4095)
        self.assertFalse("scan_ns" in data and "copy_ns" in data)
        for key in ("scan_ns", "copy_ns"):
            if key in data:
                self.check_times(sizes, data[key], key)
        have_counts = False
        for label in ("scan", "copy"):
            key = label + "_cycles"
            if key in data:
                have_counts = True
                self.assertIn(label + "_ns", data)
                self.check_times(sizes, data[key], key)
        refs = set(data["references"])
        rust = data["language"] == "Rust"
        self.assertLessEqual(refs, {"crc-fast"} if rust else {"zlib", "zlib-ng"})
        supported = set(bench.CRC_FAST) if rust else {bench.IEEE}
        if refs:
            self.assertTrue(supported.intersection(data["models"]))
        self.assertTrue(data["models"])
        for name, row in data["models"].items():
            with self.subTest(model=name):
                times = row["ns"]
                self.assertTrue(set(times) & set(bench.ALGORITHMS))
                self.assertEqual(set(times) - set(bench.ALGORITHMS),
                                 refs if name in supported else set())
                for algo, samples in times.items():
                    self.check_times(sizes, samples, algo)
                for algo, samples in row.get("cycles", {}).items():
                    have_counts = True
                    self.assertIn(algo, times)
                    self.check_times(sizes, samples, algo)
                if row["cutoff"] is not None:
                    self.assertIn("xor-fold", times)
                    self.assertIs(type(row["cutoff"]), int)
                    self.assertGreater(row["cutoff"], 0)

        self.assertEqual("cycle_event" in data, have_counts)
        if have_counts:
            self.assertEqual(data["cycle_event"], "cycles:u")

    def test_cycle_series(self):
        for count, expected in ((10, [2.5, 10.0]), (0, None)):
            with patch.object(bench, "output", return_value=f"1.0 ab 2.5\n4.0 cd {count}"):
                self.assertEqual(bench.sample([4, 8], "test"),
                                 ([1.0, 4.0], [0xab, 0xcd], expected))
        for count in ("nan", "-1", "inf"):
            with patch.object(bench, "output", return_value=f"1.0 ab {count}"):
                with self.assertRaises(SystemExit):
                    bench.sample([4], "test")

    @staticmethod
    def build_generator(work, snapshot):
        source = Path(work) / "universal_crc.c"
        source.write_bytes(snapshot)
        gen = Path(work) / "generator"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c99", source, "-o", gen], check=True)
        return gen

    def test_fold_cutoff(self):
        with tempfile.TemporaryDirectory() as work:
            gen = self.build_generator(work, bench.generator_source())
            for model, avx2, wide in [(bench.IEEE, 4096, 24576), ("CRC-64/XZ", 16384, None),
                                      ("CRC-16/ARC", 640, 640), ("CRC-8/SMBUS", 1024, 1024)]:
                header = subprocess.check_output([gen, "-m", model, "-a", "xor-fold"], text=True)
                self.assertEqual(bench.fold_cutoff(header, True, False), avx2)
                self.assertEqual(bench.fold_cutoff(header, True, True), wide)

    def test_published(self):
        files = sorted((bench.ROOT / "web/benchmarks").glob("*.json"))
        self.assertTrue(files)
        ids = {"m7"}
        snapshot = bench.generator_source()
        digest = hashlib.sha256(snapshot).hexdigest()
        with tempfile.TemporaryDirectory() as work:
            gen = self.build_generator(work, snapshot)
            version = subprocess.check_output([gen, "--version"], text=True).splitlines()[0]
            for path in files:
                with self.subTest(file=path.name):
                    data = json.loads(path.read_text())
                    self.validate(data)
                    self.assertRegex(data["id"], r"^[a-z0-9-]+$")
                    self.assertNotIn(data["id"], ids)
                    ids.add(data["id"])
                    self.assertNotIn("copy_ns", data, "The web chart shows CRC-only timings")
                    if data["source"] != digest and data.get("code_matches") != version:
                        self.skipTest("Different generator revision, skipping cutoff comparison")
                    lang = "rust" if data["language"] == "Rust" else "c"
                    for name, row in data["models"].items():
                        tune = data.get("tune", "generic")
                        for algo in ("clmul", "xor-fold"):
                            if algo not in row["ns"]:
                                continue
                            command = [gen, "-m", name, "-a", algo, "--language", lang, "--tune", tune]
                            text = subprocess.check_output(command, text=True)
                            self.assertEqual(algo in row.get("tuned", []), "ARM64 PMULL: use" in text, name)
                            if algo == "xor-fold" and row["cutoff"] is not None:
                                self.assertIn(f'XOR folding starts at {row["cutoff"]} bytes', text, name)

    def test_source_change(self):
        with tempfile.TemporaryDirectory() as work:
            root = Path(work)
            shutil.copytree(bench.ROOT / "src", root / "src")
            (root / "test").mkdir()
            for name in ("bench.py", "perf.c", "perf-clock.h"):
                shutil.copy(bench.ROOT / "test" / name, root / "test")
            with (root / "src/model.c").open("a") as part:
                part.write("\n/* Local edit */\n")
            snapshot = subprocess.check_output(["sh", root / "src/amalgamate.sh"])
            digest = hashlib.sha256(snapshot).hexdigest()
            self.assertNotEqual(digest, hashlib.sha256(bench.generator_source()).hexdigest())
            output = subprocess.check_output([
                sys.executable, root / "test/bench.py", "--models", bench.IEEE,
                "--algorithms", "byte", "--sizes", "4", "--ms", "1", "--runs", "1"])
            self.assertEqual(json.loads(output)["source"], digest)

    def test_sweep(self):
        digest = hashlib.sha256(bench.generator_source()).hexdigest()
        stream = ["--stream-mib", "1", "--memory", "2 × 4 GiB"]
        cases = [("c", []), ("c", ["--scan", *stream]), ("c", ["--copy"]),
                 ("c", ["--copy", *stream])]
        if shutil.which(os.environ.get("RUSTC", "rustc")):
            cases.extend([("rust", ["--scan"]), ("rust", ["--copy", *stream])])
        for lang, extra in cases:
            with self.subTest(language=lang, options=extra):
                output = subprocess.check_output([
                    sys.executable, bench.__file__, "--language", lang, "--models", bench.IEEE,
                    "--algorithms", "byte", "xor-fold", "--sizes", "65536", "4", "4", "1500",
                    "--ms", "1", "--runs", "1", *extra])
                data = json.loads(output)
                self.validate(data)
                mode = os.getenv("PERF_CYCLES", "auto")
                if mode == "required":
                    row = data["models"][bench.IEEE]
                    self.assertEqual(set(row["cycles"]), set(row["ns"]))
                    self.assertEqual("copy_cycles" in data, "--copy" in extra)
                    self.assertEqual("scan_cycles" in data, "--scan" in extra)
                elif mode == "off":
                    self.assertNotIn("cycle_event", data)
                self.assertEqual("copy_ns" in data, "--copy" in extra)
                self.assertEqual("scan_ns" in data, "--scan" in extra)
                self.assertEqual("stream_mib" in data, "--stream-mib" in extra)
                if "--stream-mib" in extra:
                    self.assertEqual(data["stream_mib"], 1)
                    self.assertEqual(data["memory"], "2 × 4 GiB")
                self.assertEqual(data["source"], digest)
                self.assertEqual(data["language"], "C99" if lang == "c" else "Rust")
                self.assertEqual(data["sizes"], [4, 1500, 65536])
                self.assertEqual(set(data["models"]), {bench.IEEE})
                self.assertEqual(set(data["models"][bench.IEEE]["ns"]), {"byte", "xor-fold"})

    def test_tuning(self):
        languages = ["c"]
        if shutil.which(os.environ.get("RUSTC", "rustc")):
            languages.append("rust")
        for lang in languages:
            with self.subTest(language=lang):
                data = json.loads(subprocess.check_output([
                    sys.executable, bench.__file__, "--language", lang, "--tune=cortex-a76",
                    "--models", "CRC-64/ECMA-182", bench.IEEE, "--algorithms", "byte", "clmul",
                    "--sizes", "2048", "--ms", "1", "--runs", "1"]))
                self.assertEqual(data["tune"], "cortex-a76")
                self.assertEqual(data["models"]["CRC-64/ECMA-182"]["tuned"], ["clmul"])
                self.assertNotIn("tuned", data["models"][bench.IEEE])

    def test_invalid(self):
        for args in ("--sizes 0", "--sizes 65537", "--ms 0", "--runs -1",
                     "--copy --scan", "--stream-mib 0", "--stream-mib 4096",
                     "--language rust --references crc-fast --flags=-Ctarget-cpu=native",
                     "--references crc-fast", "--language rust --models CRC-8/SMBUS --references crc-fast",
                     "--language rust --references zlib", "--models CRC-8/SMBUS --references zlib"):
            with self.subTest(args=args):
                result = subprocess.run([sys.executable, bench.__file__, *args.split()],
                                        capture_output=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse(result.stdout)


if __name__ == "__main__":
    unittest.main()
