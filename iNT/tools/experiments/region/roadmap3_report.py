# SPDX-License-Identifier: GPL-3.0-only
"""Audit the roadmap P7–P9 runs and combine matched changes with engine medians."""
import argparse
import csv
import json
import math
from pathlib import Path

from roadmap3_runs import FIELDS, HERE, SEED, groups, pack_stats, selected, settings
from stage2_report import checked_groups, verify_logs
from stage2_runs import digest
from stage3_report import summarize_pairs
from tuning_report import write

METRICS = ("whole", "startup", "first", "repeat", "cpu_ms", "host_cycles")
CONTRASTS = {"isolate": ("B7", "B8", "B9", "BC", "C9"),
             "compare": ("OR", "OC", "CR", "BR", "OB")}


def read(path):
    return json.loads(path.read_text(encoding="utf8"))


def read_panels(path, cases, mode, seed, verify, prefix=False):
    with path.open(encoding="utf8") as f:
        rows = list(csv.DictReader(f))
    plan = list(groups(cases, mode, seed))
    panels = checked_groups(rows, [step for step in plan if step[0] == 1] if prefix else plan)
    folder = path.parent
    if verify:
        meta = read(folder / "plan.json")
        expected = {k: settings(k, mode) for _, _, order in plan for k in order}
        hosts = meta["hosts"]
        if (meta["replay"] != ([1, len(panels)] if prefix else None)
                or meta["timer"] != "RoadTiming" or meta["core"] != int(rows[0]["core"])
                or meta["settings"] != expected or meta["seed"] != seed
                or meta["groups"] != [[b, c["name"], order] for b, c, order in plan]
                or any(hosts[k] != hosts["B"] for k in expected if k in "789RC")):
            raise ValueError("Unexpected clock, schedule, affinity, settings or engine")
        if mode == "compare" and len({meta["hashes"][hosts[k]] for k in "OBUW"}) != 4:
            raise ValueError("Repeated control binary")
        stamps = read(folder / "snapshots.json")
        for i, case in enumerate(cases):
            prime = folder / f"prime-{i}"
            pack, = prime.glob("*.pack")
            if digest(pack) != stamps[case["bundle"]]:
                raise ValueError("Warm snapshot changed")
            pack_stats((prime / "prime.log").read_text(encoding="utf8"), "C")
        verify_logs(rows, cases, folder, "789BCORUW")
    for row in rows:
        first = float(row["startup"])
        if not (math.isfinite(first) and 0 < first < float(row["whole"])
                and int(row["host_cycles"]) > 0):
            raise ValueError("Invalid first frame or host cycle measurement")
        key = row["host"]
        values = [row["pack_" + k] for k in FIELDS]
        if verify:
            body = (folder / f"{row['pair']}-{key}.log").read_text(encoding="utf8")
        elif key in "9RC":
            body = "iNTX1Pack " + " ".join(f"{k}={v}" for k, v in zip(FIELDS, values, strict=True))
        else:
            body = ""
        if any(row[k] != str(v) for k, v in pack_stats(body, key).items()):
            raise ValueError("Inconsistent cache report")
    return panels, rows[0]["core"]


def audit(path, cases, mode, seed=SEED, verify=False, replay=None):
    panels, core = read_panels(path, cases, mode, seed, verify)
    if replay:
        if mode != "compare":
            raise ValueError("Only a comparison block can be replaced")
        first, other_core = read_panels(replay, cases, mode, seed, verify, prefix=True)
        if other_core != core:
            raise ValueError("Mixed processor affinity in replay")
        if verify:
            a, b = (read(p.parent / "plan.json") for p in (path, replay))
            if (a["hashes"] != b["hashes"] or a["hosts"] != b["hosts"] or
                    read(path.parent / "snapshots.json") != read(replay.parent / "snapshots.json")):
                raise ValueError("Different study inputs for the repeated block")
        panels = first + panels[len(first):]
    return summarize_pairs(panels, cases, CONTRASTS[mode], METRICS)


def joined(primary, isolation, replay=()):
    repeated = {(r["case"], r["metric"]): r for r in replay
                if r["reference"] == "O" and r["option"] == "R"}
    earlier = {(r["case"], r["metric"], r["reference"] + r["option"]): r for r in isolation}
    all_results = {}
    for r in primary:
        panel = all_results.setdefault((r["case"], r["metric"]), {})
        panel[r["reference"] + r["option"]] = r
    for (case, metric), panel in all_results.items():
        main = panel["OR"]
        if metric == "host_cycles":
            continue
        result = dict(case=case, metric=metric)
        for k, name in (("U", "unicorn"), ("O", "prior_x1"), ("B", "new_off"),
                        ("C", "new_cold"), ("R", "new_warm"), ("W", "wsm")):
            result[name + "_ms"] = main[k + "_median"]
        for field in ("n", "faster", "paired_pct", "paired_low", "paired_high", "block_pct",
                      "quiet_n", "quiet_pct", "omit_block_min_pct", "omit_block_max_pct"):
            result["warm_vs_prior_" + field] = main[field]
        for pair, col in (("OC", "cold_vs_prior"), ("BR", "warm_vs_off"), ("CR", "warm_vs_cold")):
            result[col + "_pct"] = panel[pair]["paired_pct"]
        if repeated:
            r = repeated[case, metric]
            for col in ("paired_pct", "paired_low", "paired_high"):
                result["recheck_warm_vs_prior_" + col] = r[col]
        for pair, col in (("B7", "P7"), ("B8", "P8"), ("BC", "P9_cold"), ("B9", "P9_warm"),
                          ("C9", "P9_warm_vs_cold")):
            result["isolated_" + col + "_pct"] = earlier.get((case, metric, pair), {}).get("paired_pct", "")
        result["host_cycles_vs_prior_pct"] = (all_results[case, "host_cycles"]["OR"]["paired_pct"]
                                               if metric == "whole" else "")
        yield result


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    cli.add_argument("--isolate", type=Path, required=True)
    cli.add_argument("--compare", type=Path)
    cli.add_argument("--replay", type=Path, help="separate repeat of the full first comparison block")
    cli.add_argument("--output", type=Path, required=True)
    cli.add_argument("--seed", type=int, default=SEED)
    cli.add_argument("--only", nargs="+", help="cases used for isolation")
    cli.add_argument("--verify-logs", action="store_true")
    args = cli.parse_args()
    if args.replay and not args.compare:
        cli.error("--replay requires --compare")
    cases = read(args.cases)
    isolated = audit(args.isolate, selected(cases, args.only), "isolate", args.seed, args.verify_logs)
    write(Path(f"{args.output}-isolate.csv"), isolated)
    if args.compare:
        primary = audit(args.compare, cases, "compare", args.seed, args.verify_logs)
        if args.verify_logs:
            def identity(path):
                m = read(path.parent / "plan.json")
                return m["hashes"][m["hosts"]["B"]], m["core"]
            if identity(args.isolate) != identity(args.compare):
                raise ValueError("Candidate or CPU changed between schedules")
        write(Path(f"{args.output}-summary.csv"), primary)
        repeated = []
        if args.replay:
            repeated = audit(args.compare, cases, "compare", args.seed, args.verify_logs, args.replay)
            write(Path(f"{args.output}-rechecked.csv"), repeated)
        write(Path(f"{args.output}-table.csv"), list(joined(primary, isolated, repeated)))


if __name__ == "__main__":
    main()
