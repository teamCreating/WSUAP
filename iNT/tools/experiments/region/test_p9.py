# SPDX-License-Identifier: GPL-3.0-only
"""P9-only schedule, old vs expanded cache identity and coverage consistency."""
from copy import deepcopy
import unittest

from p9_report import METRICS, recheck, summarize_pairs, table, validate
from p9_runs import schedule, switches
from roadmap3_runs import pack_stats
from test_roadmap3 import COLD, WARM
from test_stage2 import CASES, samples


def sample_rows():
    template = samples()[0]
    for i, (block, case, order) in enumerate(schedule(CASES), 1):
        for k in order:
            line = COLD if k == "C" else WARM if k in "9R" else ""
            if k == "R":
                line = line.replace("loaded=4", "loaded=50001").replace(
                    "prepared=3 replayed=2", "prepared=50000 replayed=49000")
            yield dict(template, pair=i, block=block, case=case["name"], order=order, host=k,
                       startup=580 if k == "R" else 600, host_cycles=70000, **pack_stats(line, k))


class P9(unittest.TestCase):
    def test_isolation(self):
        cfg = switches()
        self.assertEqual(cfg["9"], cfg["R"])
        for k, flags in cfg.items():
            self.assertEqual(flags["IUWP_X1_PREWARM"], str(int(k in "C9R")))
            for field in ("COPY", "POLL", "ROADMAP3", "STAGE2", "STAGE3", "FASTMEM", "REGISTERS"):
                self.assertEqual(flags["IUWP_X1_" + field], "0")

    def test_order_and_report(self):
        panels = validate(list(sample_rows()), CASES)
        results = summarize_pairs(panels, CASES, ("9R", "BR", "BC", "CR", "B9"), METRICS)
        rows = list(table(panels, CASES, results))
        self.assertEqual(len(rows), len(CASES) * len(METRICS))
        for r in rows:
            self.assertEqual(r["vs_prior_n"], 6)
            self.assertEqual(r["replay_multiple"], "24500.000")
            if r["metric"] == "startup":
                self.assertEqual(r["vs_prior_faster"], 6)
                self.assertAlmostEqual(float(r["vs_off_paired_pct"]), -100/30, places=3)

    def test_reject_swapped_or_invalid_cache(self):
        rows = list(sample_rows())
        for host, field, value in (("9", "pack_prepared", 600),
                                   ("R", "pack_prepared", 60000),
                                   ("C", "pack_replayed", 1),
                                   ("R", "pack_rejected", 1),
                                   ("B", "pack_hits", 1),
                                   ("R", "startup", float("nan"))):
            copied = deepcopy(rows)
            row = next(r for r in copied if r["host"] == host)
            row[field] = value
            if host == "9":
                row["pack_loaded"] = 601
            with self.subTest(host=host, field=field), self.assertRaises(ValueError):
                validate(copied, CASES)

    def test_bounds(self):
        with self.assertRaises(ValueError):
            pack_stats(COLD.replace("added=4", "added=263169"), "C")
        with self.assertRaises(ValueError):
            pack_stats(WARM.replace("loaded=4", "loaded=262150").replace(
                "prepared=3", "prepared=262145"), "R")

    def test_repeat_preserves_whole_group(self):
        rows = list(sample_rows())
        dirty = next(r for r in rows if r["host"] == "R")
        dirty["system_other_pct"] = "37"
        panels = validate(rows, CASES)
        repeated = [dict(r, pair=1, system_other_pct="8") for r in rows if r["pair"] == dirty["pair"]]
        checked = recheck(panels, rows, repeated, CASES)
        self.assertEqual(panels[dirty["pair"]-1]["R"]["system_other_pct"], "37")
        self.assertEqual(checked[dirty["pair"]-1]["9"]["system_other_pct"], "8")
        with self.assertRaises(ValueError):
            recheck(panels, rows, repeated[:-1], CASES)
        with self.assertRaises(ValueError):
            recheck(panels, rows, [dict(r, core=8) for r in repeated], CASES)


if __name__ == "__main__":
    unittest.main()
