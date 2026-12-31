# SPDX-License-Identifier: MIT
"""Boundary cases of the Chapter 11 reference rows."""
from fractions import Fraction
import math
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ref_stat_rows import desc_row, exact_ranks, pair_row, percentile_interval, quantile_has_interval, run


class ReferenceRows(unittest.TestCase):
    def test_no_usable_mean_pair(self):
        a = [run(0, y=1), run(1)]
        for b, common in (([run(2, y=1)], 0), ([run(0), run(1, y=2)], 2)):
            with self.subTest(common=common):
                row = pair_row(42, "MEAN", 0, 0, 0.95, a, b)
                self.assertEqual(row["n_common"], common)
                for field in ("diff", "ci_lo", "ci_hi", "p", "r_ab"):
                    self.assertIsNone(row.get(field))

    def test_constant_mean_difference(self):
        for value, count in ((0.0, 10), (0.1, 3)):
            with self.subTest(value=value):
                a = [run(i, y=value) for i in range(count)]
                b = [run(i, y=0.0) for i in range(count)]
                row = pair_row(42, "MEAN", 0, 0, 0.95, a, b)
                self.assertEqual(row["method"], "T")
                self.assertAlmostEqual(row["diff"], value)
                self.assertEqual(row["ci_lo"], row["diff"])
                self.assertEqual(row["ci_hi"], row["diff"])
                self.assertIsNone(row.get("p"))

    def test_quantile_boundary(self):
        level = 0.8873729705810547  # (1 - level) / 2 = (3/4)^10
        runs = [run(i, s=[-998000], n=1) for i in range(10)]
        row = desc_row(29, "QUANT", 0.75, level, runs)
        self.assertEqual(row.get("method"), "BOOT_PCT")
        self.assertEqual((row["ci_lo"], row["ci_hi"]), (-998000, -998000))
        self.assertFalse(quantile_has_interval(0.75, 10, math.nextafter(level, 1.0)))
        self.assertTrue(quantile_has_interval(0.25, 10, level))
        # The binary64 product of 26 factors is one step above the tail probability.
        self.assertFalse(quantile_has_interval(0.9, 26, 0.8707783622154665))
        paired = pair_row(29, "QUANT", 0.75, 0.25, level, runs, runs)
        self.assertEqual(paired.get("method"), "BOOT_PCT")
        self.assertEqual((paired["ci_lo"], paired["ci_hi"]), (0, 0))

    def test_rank_tolerance(self):
        tail = Fraction(1, 40)
        self.assertEqual(exact_ranks(9999, tail), (250, 9750))
        self.assertEqual(exact_ranks(9999, tail - Fraction(1, 10**14)), (250, 9750))
        self.assertEqual(exact_ranks(9999, tail - Fraction(1, 10**12)), (249, 9751))
        self.assertEqual(exact_ranks(9999, tail + Fraction(1, 10**12)), (250, 9750))
        # In binary64 this level lies just outside the tolerance.
        self.assertEqual(percentile_interval(list(range(1, 10000)), 0.9500000000002), (249, 9751, "BOOT_PCT"))


if __name__ == "__main__":
    unittest.main()
