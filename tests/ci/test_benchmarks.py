# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "benchmarks"))
from collect import verify, verify_batch, verify_bindings


class Samples(unittest.TestCase):
    def test_binding_counts(self):
        rows = [f"mapped.{case} changed_groups=101 changed_layouts=0 n=101"
                for case in ("repeat", "shared", "replace")]
        verify_bindings(rows)
        for bad in (rows[:-1], rows + rows[:1],
                    [rows[0].replace("groups=101", "groups=102"), *rows[1:]],
                    [rows[0].replace("layouts=0", "layouts=-1"), *rows[1:]]):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                verify_bindings(bad)

    def test_batch(self):
        rows = ["material-batch-ok"]
        for name in ("shared", "distinct", "rebuild", "partial"):
            rows.extend([f"batch.{name}.prepare n=101", f"batch.{name}.to_publish n=101",
                         f"batch.{name} changed_groups=101"])
        verify_batch(rows)
        for bad in (rows[1:], rows[:-1], rows + rows[-2:],
                    rows[:-1] + ["batch.partial changed_groups=405"]):
            with self.assertRaises(ValueError):
                verify_batch(bad)

    def test_nearest_rank(self):
        line = ("transfer.upload n=101 p50_us=0.051 p95_us=0.096 p99_us=0.100 "
                "payload=4096 warmup=8 samples_ns=" + ",".join(map(str, range(101, 0, -1))))
        self.assertEqual(verify(line), ("transfer.upload", "4096"))
        for bad in (line[:-2], line.replace("0.096", "0.095"), line.replace("101,", "-1,"),
                    line.replace("warmup=8", "warmup=0"), line.replace("n=101", "n=100")):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                verify(bad)
