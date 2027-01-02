# SPDX-License-Identifier: GPL-3.0-only
"""P9-only schedule, old vs expanded cache identity and coverage consistency."""
from copy import deepcopy
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from p9_profile import profile
from p9_report import EARLY_PAIRS, METRICS, confirm_rows, recheck, summarize_pairs, table, validate
from p9_runs import confirmation, schedule, switches
from roadmap3_runs import pack_stats
from test_phase_report import trace
from test_roadmap3 import COLD, WARM
from test_stage2 import CASES, samples


def sample_rows(early=False):
    template = samples()[0]
    for i, (block, case, order) in enumerate(schedule(CASES, early=early), 1):
        for k in order:
            line = COLD if k == "C" else WARM if k in "9REL" else ""
            if k == "R" or (early and k in "9LE"):
                line = line.replace("loaded=4", "loaded=50001").replace(
                    "prepared=3 replayed=2", "prepared=50000 replayed=49000")
            yield dict(template, pair=i, block=block, case=case["name"], order=order, host=k,
                       startup=580 if k == "R" else 600, host_cycles=70000, **pack_stats(line, k))


class P9(unittest.TestCase):
    def test_early_profile(self):
        case = dict(name="fixture", action=["tap"], reset=["tap"])
        lines = []
        for m in trace():
            lines.append(f"iNTPhase {m.phase} {m.ns} {m.engine} {m.translate} {m.blocks} {m.events}")
            lines.append(f"iNTX1Coverage translations={m.blocks} replayed=1 conditional=1")
            lines.append("iNTX1Early hits=1 words=3 stubs=2")
            lines.append(f"iUWPFrame {m.ns // 1000} {m.phase}")
        lines.extend(["iNTX1Early hits=2 words=5 stubs=3", WARM])
        text = "\n".join(lines)
        with TemporaryDirectory() as d:
            log = Path(d) / "test.log"
            log.write_text(text, encoding="utf8")
            rows = list(profile(case, "R", log, 512, early=True))
            self.assertEqual([r["early_words"] for r in rows], [3, 3, 3])
            self.assertEqual(rows[0]["whole_replays"], 2)
            for k in ("L", "E", "9"):
                with self.subTest(host=k), self.assertRaises(ValueError):
                    list(profile(case, k, log, 512, early=True))
            for old, new in (("words=3", "words=17"), ("hits=1", "hits=2"),
                             ("stubs=3", "stubs=1"), (lines[2] + "\n", "")):
                log.write_text(text.replace(old, new, 1), encoding="utf8")
                with self.subTest(field=old), self.assertRaises(ValueError):
                    list(profile(case, "R", log, 512, early=True))

    def test_early_schedule(self):
        cfg = switches(True)
        for key, flags in cfg.items():
            self.assertEqual(flags["IUWP_X1_PREWARM"], str(int(key in "9LERC")))
            self.assertEqual(flags.get("IUWP_X1_EARLY", "0"), str(int(key in "ERC")))
            self.assertEqual(flags.get("IUWP_X1_EXIT_TEMPLATE", "0"), str(int(key in "RC")))
            self.assertEqual(flags["IUWP_X1_COPY"], "0")
            self.assertEqual(flags["IUWP_X1_POLL"], "0")
        rows = list(sample_rows(True))
        panels = validate(rows, CASES, early=True)
        results = summarize_pairs(panels, CASES, [k for k, _ in EARLY_PAIRS], METRICS)
        for r in table(panels, CASES, results, True):
            self.assertEqual(r["vs_prior_n"], 6)
            self.assertEqual(r["early_vs_late_paired_pct"], "0.0000")
            self.assertEqual(r["replay_multiple"], "1.000")
        # One altered input must not be treated as a paired warm launch.
        next(r for r in rows if r["host"] == "E")["pack_prepared"] -= 1
        with self.assertRaisesRegex(ValueError, "warm inputs"):
            validate(rows, CASES, early=True)

    def test_confirmation(self):
        plan = list(confirmation(CASES))
        rows = list(sample_rows(True))
        selected = [dict(next(r for r in rows if r["block"] == block and r["host"] == k and
                              r["case"] == case["name"]), order=order, pair=i)
                    for i, (block, case, order) in enumerate(plan, 1) for k in order]
        for r in confirm_rows(selected, CASES, None):
            self.assertEqual((r["before_n"], r["after_n"]), (3, 3))
        with self.assertRaises(ValueError):
            confirm_rows(selected[:-1], CASES, None)

    def test_early_repeat(self):
        rows = list(sample_rows(True))
        for key in ("W", "L"):
            dirty = next(r for r in rows if r["host"] == key)
            dirty["core_other_pct"] = "14"
        panels = validate(rows, CASES, early=True)
        repeats = []
        for panel in panels:
            if any(float(r["core_other_pct"]) > 10 for r in panel.values()):
                pair = 1 if not repeats else 2
                repeats.extend(dict(r, pair=pair, core_other_pct="2") for r in panel.values())
        self.assertEqual(len(repeats), 8)
        fixed = recheck(panels, rows, repeats, CASES, early=True)
        self.assertTrue(all(float(r["core_other_pct"]) <= 10 for panel in fixed for r in panel.values()))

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
