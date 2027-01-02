# SPDX-License-Identifier: GPL-3.0-only
"""Check switch isolation, paired orders, telemetry and load sensitivity."""
from collections import Counter
import csv
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from PIL import Image

from profile_runs import record
from stage1_report import FIELDS, STAGE2, STAGE3, TUNED, flow_rows
from stage2_report import checked_groups
from stage3_report import analyze, joined
from stage3_runs import FEATURES, SEED, groups, settings
from test_phase_report import trace
from test_stage2 import CASES, samples
from tuning_report import summarize_contrasts


def synthetic(cases, mode):
    template = samples()[0]
    plan = list(groups(cases, mode))
    times = dict(O=1000, B=1000, L=1100, R=990)
    rows = [dict(template, case=c["name"], pair=n, block=b, order=o, host=h, whole=times.get(h, 910))
            for n, (b, c, o) in enumerate(plan, 1) for h in o]
    return rows, plan


class StageThree(unittest.TestCase):
    def test_private_mismatch(self):
        def draw(cmd, **kwargs):
            Image.new("RGB", (1, 1)).save(cmd[cmd.index("--frame") + 1])
            return SimpleNamespace(stdout=b"", stderr=b"", returncode=0)

        case = dict(bundle="example", archive="test.ipa", action=[], reset=[], stdout="",
                    display="1x1", rgb="invalid")
        with TemporaryDirectory() as folder, patch("profile_runs.subprocess.run") as install:
            install.return_value.stdout = b"example"
            args = SimpleNamespace(launcher="example", inputs=Path(folder), sysroot=folder,
                                   markers_only=True)
            target = Path(folder) / "host.log"
            for keep in (False, True):
                args.keep_mismatch = keep
                with self.assertRaisesRegex(ValueError, "Unexpected final pixels"):
                    record(args, case, "example", target, run=draw)
                self.assertEqual(target.with_suffix(".mismatch.bmp").exists(), keep)

    def test_settings(self):
        for key in "789BROLUW":
            env = settings(key)
            self.assertEqual(env["IUWP_X1_STAGE2"], str(int(key == "L")))
            for k in ("FASTMEM", "REGISTERS", "STAGE3"):
                self.assertEqual(env["IUWP_X1_" + k], "0")
            enabled = [i for i, name in FEATURES.items() if env["IUWP_X1_" + name] == "1"]
            self.assertEqual("".join(enabled), "789" if key == "R" else key if key.isdigit() else "")

    def test_balance(self):
        for mode in ("compare", "isolate", "confirm"):
            rows, plan = synthetic(CASES, mode)
            self.assertEqual(plan, list(groups(CASES, mode)))
            self.assertNotEqual(plan, list(groups(CASES, mode, SEED + 1)))
            for case in CASES:
                orders = [o for _, c, o in plan if c == case]
                if mode == "isolate":
                    self.assertEqual(Counter(orders), dict.fromkeys(("7B8", "8B7", "9BR", "RB9"), 3))
                elif mode == "confirm":
                    for block in range(1, 7):
                        self.assertCountEqual([o for b, c, o in plan if c == case and b == block], ["B9", "9B"])
                else:
                    self.assertEqual(Counter("".join(orders)), dict(B=6, L=6, R=12, O=12, W=4, U=4))
                    for block in range(1, 7):
                        directions = [o.index("O") < o.index("R") for b, c, o in plan
                                      if b == block and c == case and "R" in o]
                        self.assertCountEqual(directions, [True, False])
            for bad in (rows[:-1], [rows[1], rows[0], *rows[2:]]):
                with self.assertRaises(ValueError):
                    checked_groups(bad, plan)

    def test_combined_report(self):
        def report(folder, mode, cases):
            rows, _ = synthetic(cases, mode)
            path = Path(folder) / f"{mode}.csv"
            with path.open("w", newline="", encoding="utf-8") as f:
                writer = csv.DictWriter(f, fieldnames=list(rows[0]))
                writer.writeheader()
                writer.writerows(rows)
            return analyze(path, cases, mode, SEED)
        with TemporaryDirectory() as folder:
            data = list(joined(report(folder, "compare", CASES), report(folder, "isolate", CASES[:2]),
                               confirmation=report(folder, "confirm", CASES[:2])))
            self.assertEqual(len(data), 12)
            self.assertEqual(data[0]["vs_prior_n"], 12)
            self.assertEqual(float(data[0]["vs_prior_paired_pct"]), -1)
            self.assertEqual(float(data[0]["vs_prior_stage2_pct"]), -10)
            self.assertEqual(float(data[0]["isolated_P7_pct"]), -9)
            self.assertEqual(data[-1]["isolated_all_pct"], "")
            self.assertEqual(float(data[0]["followup_P9_paired_pct"]), -9)
            self.assertEqual(data[-1]["followup_P9_paired_pct"], "")
            self.assertEqual(float(data[0]["vs_prior_omit_block_min_pct"]), -1)
            self.assertEqual(float(data[0]["vs_prior_omit_block_max_pct"]), -1)

    def test_load(self):
        rows, plan = synthetic(CASES, "compare")
        panels = checked_groups(rows, plan)
        data = [p for p in panels if "O" in p and p["O"]["case"] == "A"]
        data[0]["O"].update(core_other_pct=14, whole=99000)
        data[1]["R"].update(system_other_pct=23)
        data[2]["O"].update(system_other_pct=37)
        r = next(summarize_contrasts(panels, CASES, ("OR",)))
        self.assertEqual((r["n"], r["stable_n"], r["quiet_n"]), (12, 10, 9))
        self.assertEqual(r["O_max"], "99000.0000")

    def test_cycles(self):
        rows, _ = synthetic(CASES, "compare")
        for r in rows:
            r["host_cycles"] = 900 if r["host"] == "R" else 1000
        with TemporaryDirectory() as folder:
            path = Path(folder) / "cycles.csv"
            def analyze_rows():
                with path.open("w", newline="", encoding="utf-8") as f:
                    writer = csv.DictWriter(f, fieldnames=list(rows[0]))
                    writer.writeheader()
                    writer.writerows(rows)
                return analyze(path, CASES, "compare", SEED)
            data = list(joined(analyze_rows(), []))
            self.assertEqual(len(data), 12)
            self.assertEqual(float(data[0]["host_cycles_vs_prior_pct"]), -10)
            self.assertEqual(data[1]["host_cycles_vs_prior_pct"], "")
            rows[0]["host_cycles"] = 0
            with self.assertRaises(ValueError):
                analyze_rows()

    def test_replay(self):
        rows, _ = synthetic(CASES, "isolate")
        with TemporaryDirectory() as folder:
            path, replay = (Path(folder) / f for f in ("orig.csv", "repeat.csv"))
            def save(where, data):
                with where.open("w", newline="", encoding="utf-8") as f:
                    writer = csv.DictWriter(f, fieldnames=list(rows[0]))
                    writer.writeheader()
                    writer.writerows(data)
            save(path, rows)
            later = [dict(r, whole=2000, started="2027-01-02T01:00:00+08:00")
                     for r in rows if r["block"] <= 2]
            save(replay, later)
            self.assertEqual(float(analyze(path, CASES, "isolate", SEED, replay=replay)[0]["B_max"]), 2000)
            self.assertEqual(float(analyze(path, CASES, "isolate", SEED)[0]["B_max"]), 1000)
            for bad in (later[:-1], later[::-1], [dict(later[0], core=10), *later[1:]]):
                save(replay, bad)
                with self.assertRaises(ValueError):
                    analyze(path, CASES, "isolate", SEED, replay=replay)

    def test_telemetry(self):
        def run(**extra):
            values = dict(insns=80, blocks=8, carry_skip=5, arc_link=1, arc_link_poll=1,
                          arc_equal=2, arc_return=1, cas=2, dispatch_probe=3, dispatch_miss=1)
            values.update(extra)
            lines = []
            for n, m in enumerate(trace(), 1):
                lines.append(f"iNTPhase {m.phase} {m.ns} {m.engine} {m.translate} {m.blocks} {m.events}")
                lines.append("iNTX1 " + " ".join(f"{k}={n * values.get(k, 0)}"
                             for k in sorted(FIELDS | STAGE2 | TUNED | STAGE3)))
                lines.append(f"iUWPFrame {m.ns // 1000} {m.phase}")
            return list(flow_rows(CASES[0], "\n".join(lines)))
        self.assertEqual(run()[-1]["dispatch_miss"], 7)
        for k, v in (("dispatch_miss", 4), ("carry_skip", 9), ("arc_link", 2), ("arc_link_poll", 2)):
            with self.subTest(k=k), self.assertRaises(ValueError):
                run(**{k: v})


if __name__ == "__main__":
    unittest.main()
