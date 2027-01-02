# SPDX-License-Identifier: GPL-3.0-only
"""Regression checks for the original P7/P8/P9 schedule and cache accounting."""
from collections import Counter
import csv
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from roadmap3_report import audit, joined
from roadmap3_runs import SWITCHES, groups, pack_stats, settings
from test_stage2 import CASES, samples


COLD = "iNTX1Pack loaded=0 hits=0 reused=1 added=4 saved=1 rejected=0 prepared=0 replayed=0"
WARM = "iNTX1Pack loaded=4 hits=2 reused=0 added=0 saved=0 rejected=0 prepared=3 replayed=2"


def sample_rows(mode, cases):
    template = samples()[0]
    for n, (block, case, order) in enumerate(groups(cases, mode), 1):
        for k in order:
            report = COLD if k == "C" else WARM if k in "9R" else ""
            yield dict(template, pair=n, block=block, case=case["name"], order=order, host=k,
                       host_cycles=100000, startup=500 if k != "R" else 480, **pack_stats(report, k))


def save(path, rows):
    with path.open("w", encoding="utf8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)


class Roadmap(unittest.TestCase):
    def test_orders(self):
        for case in CASES:
            for mode in ("isolate", "compare"):
                plan = list(groups(CASES, mode))
                self.assertEqual(plan, list(groups(CASES, mode)))
                orders = [o for b, c, o in plan if c == case]
                if mode == "isolate":
                    self.assertEqual(Counter(orders), {k: 3 for k in ["7B8", "8B7", "9BC", "CB9"]})
                else:
                    self.assertEqual(Counter("".join(orders)), dict(B=6, C=6, R=12, O=12, U=4, W=4))
                    for block in range(1, 7):
                        self.assertCountEqual([o.index("O") < o.index("R") for b, c, o in plan
                                               if b == block and c == case and "R" in o], [True, False])

    def test_switches(self):
        for mode in ("isolate", "compare"):
            for k in "789ROCUBW":
                flags = settings(k, mode)
                active = "".join(i for i, name in SWITCHES.items() if flags["IUWP_X1_"+name] == "1")
                self.assertEqual(active, k if k.isdigit() else {
                    "R": "789", "C": "9" if mode == "isolate" else "789"}.get(k, ""))
                for name in ("FASTMEM", "REGISTERS", "STAGE2", "STAGE3", "ROADMAP3"):
                    self.assertEqual(flags["IUWP_X1_"+name], "0")

    def test_cache_accounting(self):
        for row, k in [(WARM, "C"), (COLD, "R"), (WARM, "B"), ("", "9"),
                       (WARM + "\n" + WARM, "9"), (WARM.replace("replayed=2", "replayed=0"), "9"),
                       (COLD.replace("saved=1", "saved=0"), "C")]:
            with self.subTest(row=row, k=k), self.assertRaises(ValueError):
                pack_stats(row, k)

    def test_table(self):
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "raw.csv"
            save(path, list(sample_rows("isolate", CASES[:2])))
            earlier = audit(path, CASES[:2], "isolate")
            rows = list(sample_rows("compare", CASES))
            save(path, rows)
            table = list(joined(audit(path, CASES, "compare"), earlier))
            self.assertEqual(len(table), 15)
            self.assertEqual(float(table[1]["warm_vs_prior_paired_pct"]), -4)
            self.assertEqual(table[0]["warm_vs_prior_n"], 12)
            self.assertEqual(table[-1]["isolated_P9_warm_pct"], "")
            repeated = Path(tmp) / "replay.csv"
            prefix = [dict(r, whole=1200 if r["host"] == "R" else r["whole"])
                      for r in rows if r["block"] == 1]
            save(repeated, prefix)
            again = audit(path, CASES, "compare", replay=repeated)
            self.assertEqual(float(again[0]["R_max"]), 1200)
            self.assertIn("recheck_warm_vs_prior_paired_pct",
                          next(joined(audit(path, CASES, "compare"), earlier, again)))
            for invalid in (prefix[:-1], [dict(r, core=2) for r in prefix]):
                save(repeated, invalid)
                with self.assertRaises(ValueError):
                    audit(path, CASES, "compare", replay=repeated)
            for bad in (rows[:-1], rows[::-1], [dict(rows[0], startup=0), *rows[1:]],
                        [dict(rows[0], pack_rejected=1), *rows[1:]]):
                save(path, bad)
                with self.assertRaises(ValueError):
                    audit(path, CASES, "compare")
