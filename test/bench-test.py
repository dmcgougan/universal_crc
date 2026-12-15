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
        refs = set(data["references"])
        self.assertLessEqual(refs, {"zlib", "zlib-ng"})
        if refs:
            self.assertEqual(data["language"], "C99")
            self.assertIn(bench.IEEE, data["models"])
        self.assertTrue(data["models"])
        for name, row in data["models"].items():
            with self.subTest(model=name):
                times = row["ns"]
                self.assertTrue(set(times) & set(bench.ALGORITHMS))
                self.assertEqual(set(times) - set(bench.ALGORITHMS),
                                 refs if name == bench.IEEE else set())
                for algo, samples in times.items():
                    self.check_times(sizes, samples, algo)
                if row["cutoff"] is not None:
                    self.assertIn("xor-fold", times)
                    self.assertIs(type(row["cutoff"]), int)
                    self.assertGreater(row["cutoff"], 0)

    def test_published(self):
        files = sorted((bench.ROOT / "web/benchmarks").glob("*.json"))
        self.assertTrue(files)
        source = bench.ROOT / "universal_crc.c"
        digest = hashlib.sha256(source.read_bytes()).hexdigest()
        with tempfile.TemporaryDirectory() as work:
            gen = Path(work) / "generator"
            subprocess.run([os.environ.get("CC", "cc"), "-std=c99", source, "-o", gen], check=True)
            for path in files:
                with self.subTest(file=path.name):
                    data = json.loads(path.read_text())
                    self.validate(data)
                    self.assertNotIn("copy_ns", data, "The web chart shows CRC-only timings")
                    if data["source"] != digest:
                        self.skipTest("Different generator revision, skipping cutoff comparison")
                    lang = "rust" if data["language"] == "Rust" else "c"
                    for name, row in data["models"].items():
                        if row["cutoff"] is not None:
                            command = [gen, "-m", name, "-a", "xor-fold", "--language", lang]
                            text = subprocess.check_output(command, text=True)
                            self.assertIn(f'XOR folding starts at {row["cutoff"]} bytes', text, name)

    def test_sweep(self):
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
                self.assertEqual("copy_ns" in data, "--copy" in extra)
                self.assertEqual("scan_ns" in data, "--scan" in extra)
                self.assertEqual("stream_mib" in data, "--stream-mib" in extra)
                if "--stream-mib" in extra:
                    self.assertEqual(data["stream_mib"], 1)
                    self.assertEqual(data["memory"], "2 × 4 GiB")
                self.assertEqual(data["source"], hashlib.sha256(
                    (bench.ROOT / "universal_crc.c").read_bytes()).hexdigest())
                self.assertEqual(data["language"], "C99" if lang == "c" else "Rust")
                self.assertEqual(data["sizes"], [4, 1500, 65536])
                self.assertEqual(set(data["models"]), {bench.IEEE})
                self.assertEqual(set(data["models"][bench.IEEE]["ns"]), {"byte", "xor-fold"})

    def test_invalid(self):
        for args in ("--sizes 0", "--sizes 65537", "--ms 0", "--runs -1",
                     "--copy --scan", "--stream-mib 0", "--stream-mib 4096",
                     "--language rust --references zlib", "--models CRC-8/SMBUS --references zlib"):
            with self.subTest(args=args):
                result = subprocess.run([sys.executable, bench.__file__, *args.split()],
                                        capture_output=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse(result.stdout)


if __name__ == "__main__":
    unittest.main()
