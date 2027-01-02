# SPDX-License-Identifier: GPL-3.0-only
"""Checks for the paired experiment, load sensitivity and stage two counters."""
from collections import Counter
import unittest

from stage1_report import FIELDS, STAGE2, flow_rows
from stage2_report import checked, effects, median_interval, stable, summarize
from stage2_runs import schedule
from test_phase_report import trace


CASES = [dict(name=name, action=["tap"], reset=["tap"], rgb="expected")
         for name in ("A", "B", "C")]


def samples():
    rows = []
    for n, (block, case, order) in enumerate(schedule(CASES), 1):
        for host in order:
            rows.append(dict(case=case["name"], pair=n, block=block, order=order, host=host,
                             whole="900" if host == "R" else "1000", cpu_ms="800", first="200",
                             first_input_to_compose="120", first_compose="80", repeat="50",
                             repeat_input_to_compose="40", repeat_compose="10",
                             started="2027-01-01T00:00:00+08:00", frames=4, rgb=case["rgb"],
                             processes=3, core=4, core_other_pct="1", system_other_pct="15"))
    return rows


class StageTwo(unittest.TestCase):
    def test_schedule(self):
        plan = list(schedule(CASES))
        self.assertEqual(plan, list(schedule(CASES)))
        self.assertNotEqual(plan, list(schedule(CASES, seed=2)))
        self.assertEqual(len(plan), 48)
        for case in CASES:
            orders = Counter(order for _, c, order in plan if c == case)
            self.assertEqual(orders, {"BR": 6, "RB": 6, "UW": 2, "WU": 2})
            for b in range(1, 7):
                self.assertCountEqual([o for i, c, o in plan if i == b and c == case and "B" in o],
                                      ["BR", "RB"])
        for blocks, controls in ((0, 0), (2, 4), (4, 3)):
            with self.assertRaises(ValueError):
                list(schedule(CASES, blocks, controls))

    def test_interval(self):
        self.assertIsNone(median_interval(range(5)))
        self.assertEqual(median_interval(range(6)), (0, 5, 96.875))
        self.assertEqual(median_interval(range(12)), (2, 9, 96.142578125))
        self.assertEqual(median_interval([1] * 12), (1, 1, 96.142578125))

    def test_pairing_and_load(self):
        pairs = checked(samples(), CASES)
        data = [p for p in pairs if "B" in p and p["B"]["case"] == "A"]
        self.assertEqual(len(data), 12)
        data[0]["R"].update(whole="50000", core_other_pct="20")
        data[1]["B"]["system_other_pct"] = "26"
        for run in data[2].values():
            run["system_other_pct"] = "49"
        self.assertFalse(stable(data[0]))
        self.assertFalse(stable(data[1]))
        self.assertTrue(stable(data[2]))
        r = effects(data, "whole")
        self.assertEqual((r["pairs"], r["stable_pairs"], r["faster"]), (12, 10, 11))
        self.assertEqual(r["quiet_pairs"], 9)
        self.assertAlmostEqual(r["quiet_pct"], -10)
        for field in ("change_pct", "stable_pct", "pair_low", "pair_high", "blocked_pct"):
            self.assertAlmostEqual(r[field], -10)
        self.assertGreater(r["block_high"], 0)
        rows = list(summarize(pairs, CASES))
        self.assertEqual(len(rows), 12)
        self.assertEqual(rows[0]["R_max"], "50000.0000")

    def test_replay(self):
        rows = samples()
        later = [dict(r, started="2027-01-01T01:00:00+08:00", whole="1200") for r in rows[2:6]]
        pairs = checked(rows, CASES, replay=later)
        self.assertTrue(all(r["whole"] == "1200" for p in pairs[1:3] for r in p.values()))
        self.assertNotEqual(rows[2]["whole"], "1200")
        for bad in ([], later[:3], later[1:3], later[::-1], [dict(later[0], core=5), later[1]]):
            with self.assertRaises(ValueError):
                checked(rows, CASES, replay=bad)

    def test_order_effect(self):
        pairs = checked(samples(), CASES)
        data = [p for p in pairs if "B" in p and p["B"]["case"] == "A"]
        for p in data:
            p["R"]["whole"] = "1250" if p["B"]["order"] == "BR" else "800"
        r = effects(data, "whole")
        self.assertAlmostEqual(r["br_pct"], 25)
        self.assertAlmostEqual(r["rb_pct"], -20)
        self.assertAlmostEqual(r["blocked_pct"], 0)
        self.assertAlmostEqual(r["change_pct"], 0)

    def test_reject_partial_or_inconsistent_samples(self):
        base = samples()
        for rows in [base[:-1], base[::-1], [base[0], *base[:-1]]]:
            with self.assertRaises(ValueError):
                checked(rows, CASES)
        for key, value in dict(core=1, rgb="stale", frames=3, processes=1, repeat="nan",
                               first="0", whole="199", first_compose="32", started="2027-01-01",
                               core_other_pct="inf").items():
            with self.subTest(key=key), self.assertRaises(ValueError):
                checked([dict(base[0], **{key: value}), *base[1:]], CASES)

    def test_inter_tap_gaps(self):
        cases = [dict(case, action=["tap", "tap"]) for case in CASES]
        rows = [dict(r, frames=6, first="225", repeat="55") for r in samples()]
        checked(rows, cases)
        with self.assertRaises(ValueError):
            checked([dict(rows[0], repeat="48"), *rows[1:]], cases)

    def test_stage_two_snapshots(self):
        def log(**counters):
            values = dict(insns=50, hot_taken=1, hot_tail=3, arc_equal=2, arc_return=1, cas=2,
                          metadata=1, witness=1, witness_tail=3, pic=5, pic_hit=3, returns=2,
                          predicted=1, messages=3, message_hit=2)
            values.update(counters)
            for n, m in enumerate(trace(), 1):
                yield f"iNTPhase {m.phase} {m.ns} {m.engine} {m.translate} {m.blocks} {m.events}"
                yield "iNTX1 " + " ".join(f"{k}={n * values.get(k, 0)}" for k in sorted(FIELDS | STAGE2))
                yield f"iUWPFrame {m.ns // 1000} {m.phase}"
        good = list(log())
        last = list(flow_rows(CASES[0], "\n".join(good)))[-1]
        self.assertEqual((last["charged"], last["region_slots"]), (7 * 64, 7 * 14))
        def with_victims(n):
            return "\n".join(line + f" metadata_victim={n * (i // 3 + 1)}"
                             if line.startswith("iNTX1 ") else line for i, line in enumerate(good))
        tuned = list(flow_rows(CASES[0], with_victims(1)))[-1]
        self.assertEqual(tuned["metadata_victim"], tuned["metadata"])
        with self.assertRaises(ValueError):
            list(flow_rows(CASES[0], with_victims(2)))
        for key in ("pic_hit", "arc_equal", "witness_tail", "hot_tail"):
            with self.subTest(key=key), self.assertRaises(ValueError):
                list(flow_rows(CASES[0], "\n".join(log(**{key: 0}))))
        good[1] = "iNTX1 " + " ".join(f"{k}=0" for k in FIELDS)
        with self.assertRaises(ValueError):
            list(flow_rows(CASES[0], "\n".join(good)))


if __name__ == "__main__":
    unittest.main()
