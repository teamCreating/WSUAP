# SPDX-License-Identifier: GPL-3.0-only
"""Regression checks for individual switches and balanced paired contrasts."""
from collections import Counter
from itertools import permutations
import unittest

from stage2_report import checked_groups
from test_stage2 import CASES, samples
from tuning_report import summary, table
from tuning_runs import FEATURES, groups, options, selected


def synthetic(mode):
    template = samples()[0]
    plan = list(groups(CASES, mode))
    times = dict(B=1000, L=1100, R=990, D=1000, Q=900)
    rows = [dict(template, case=c["name"], pair=n, block=b, order=o, host=h, whole=times.get(h, 910))
            for n, (b, c, o) in enumerate(plan, 1) for h in o]
    return rows, plan


class Tuning(unittest.TestCase):
    def test_switches(self):
        for key in "BLRNQD3456UW":
            env = options(key)
            active = "".join(i for i, name in FEATURES.items() if env["IUWP_X1_" + name] == "1")
            self.assertEqual(active, {"L": "3456", "R": "3456", "N": "346", "Q": "346"}.get(
                key, key if key.isdigit() else ""))
            for flag in ("FASTMEM", "REGISTERS", "STAGE2"):
                self.assertEqual(env["IUWP_X1_" + flag], "0")
        for invalid in (["A", "A"], ["absent"]):
            with self.assertRaises(ValueError):
                selected(CASES, invalid)

    def test_orders(self):
        for mode in ("isolate", "compare"):
            rows, plan = synthetic(mode)
            self.assertEqual(plan, list(groups(CASES, mode)))
            self.assertNotEqual(plan, list(groups(CASES, mode, 19)))
            for case in CASES:
                orders = Counter(o for _, c, o in plan if c == case)
                if mode == "isolate":
                    self.assertEqual(orders, dict.fromkeys(("3B4", "4B3", "5B6", "6B5", "NL", "LN"), 3))
                else:
                    expected = dict.fromkeys(("".join(p) for p in permutations("BLR")), 1)
                    self.assertEqual(orders, dict(expected, QRLD=3, DLRQ=3, WU=2, UW=2))
                    for block in range(1, 7):
                        directions = [o.index("R") > o.index("L") for b, c, o in plan
                                      if b == block and c == case and "R" in o]
                        self.assertCountEqual(directions, [True, False])
            for bad in (rows[:-1], [rows[1], rows[0], *rows[2:]]):
                with self.assertRaises(ValueError):
                    checked_groups(bad, plan)

    def test_contrasts(self):
        for mode, expected in (("isolate", {"B3": -9, "B4": -9, "B5": -9, "B6": -9,
                                            "NL": 100 * (1100 / 910 - 1)}),
                               ("compare", {"LR": -10, "BR": -1, "BL": 10, "QR": 10,
                                            "DR": -1, "DQ": -10})):
            rows, plan = synthetic(mode)
            panels = checked_groups(rows, plan)
            results = list(summary(panels, CASES, mode))
            self.assertEqual(len(results), 4 * len(CASES) * len(expected))
            for r in results:
                pair = r["reference"] + r["option"]
                self.assertEqual(r["n"], 12 if pair == "LR" else 6)
                self.assertEqual(r["before_n"], r["after_n"])
                if r["metric"] == "whole":
                    for k in ("paired_pct", "block_pct", "quiet_pct"):
                        self.assertAlmostEqual(float(r[k]), expected[pair], places=4)

    def test_load_is_pair_specific(self):
        rows, plan = synthetic("compare")
        noisy = next(r for r in rows if r["case"] == "A" and r["host"] == "B")
        noisy.update(whole=12000, core_other_pct=40)
        results = list(summary(checked_groups(rows, plan), CASES, "compare"))
        self.assertEqual([r["stable_n"] for r in results[:6]], [12, 5, 5, 6, 6, 6])
        self.assertEqual(results[0]["B_max"], "12000.0000")

    def test_combined_table(self):
        def report(mode):
            rows, plan = synthetic(mode)
            return list(summary(checked_groups(rows, plan), CASES, mode))
        prior = [r for r in report("isolate") if r["case"] != "C"]
        data = list(table(report("compare"), prior))
        self.assertEqual(len(data), len(CASES) * 4)
        self.assertEqual(float(data[0]["revised_all_ms"]), 990)
        self.assertEqual(float(data[0]["revised_vs_old_paired_pct"]), -10)
        self.assertEqual(float(data[0]["revised_add_P5_pct"]), 10)
        self.assertEqual(float(data[0]["old_P3_pct"]), -9)
        self.assertEqual(data[-1]["old_P3_pct"], "")


if __name__ == "__main__":
    unittest.main()
