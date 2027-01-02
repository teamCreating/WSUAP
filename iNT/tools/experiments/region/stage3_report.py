# SPDX-License-Identifier: GPL-3.0-only
"""Audit both X1 schedules and produce one release IPA comparison table."""
import argparse
import csv
import json
from math import log
from pathlib import Path
from statistics import median

from stage2_report import METRICS, checked_groups, percent, verify_logs
from stage3_runs import HERE, SEED, groups, settings
from tuning_report import summarize_contrasts, write
from tuning_runs import selected


def analyze(path, cases, mode, seed, verify=False, replay=None):
    with path.open(encoding="utf-8") as f:
        rows = list(csv.DictReader(f))
    plan = list(groups(cases, mode, seed))
    panels = checked_groups(rows, plan)
    if verify:
        meta = json.loads((path.parent / "plan.json").read_text(encoding="utf-8"))
        expected = {key: settings(key) for _, _, order in plan for key in order}
        if (meta["groups"] != [[b, c["name"], order] for b, c, order in plan] or
                meta["settings"] != expected or meta["core"] != int(rows[0]["core"])):
            raise ValueError("Recorded plan, affinity or switches differ")
        hosts = meta["hosts"]
        if any(hosts[k] != hosts["B"] for k in expected if k in "789R"):
            raise ValueError("Mixed candidate binaries")
        if mode == "compare" and (hosts["L"] != hosts["O"] or
                                   len({meta["hashes"][hosts[k]] for k in "ORUW"}) != 4):
            raise ValueError("Invalid control binaries")
        verify_logs(rows, cases, path.parent, "789BROLUW")
    if replay:
        if mode != "isolate":
            raise ValueError("Replay is only supported for the isolation schedule")
        with replay.open(encoding="utf-8") as f:
            later = list(csv.DictReader(f))
        size = len(later)
        if (size not in (len(rows) // 3, 2 * len(rows) // 3) or
                any(r["core"] != rows[0]["core"] for r in later)):
            raise ValueError("Expected two or four full blocks on the original core")
        prefix = plan[:size // 3]
        # Validate each continuous time series independently. Never choose
        # individual launches from within either version of a block.
        replacement = checked_groups(later, prefix)
        if verify:
            repeat = json.loads((replay.parent / "plan.json").read_text(encoding="utf-8"))
            if (repeat["replay"] != [1, len(prefix)] or
                    repeat.get("timer", "Timing") != meta.get("timer", "Timing") or
                    any(repeat[k] != meta[k] for k in ("groups", "core", "settings", "hosts", "hashes"))):
                raise ValueError("Incompatible replay plan")
            verify_logs(later, cases, replay.parent, "789BR")
        panels = replacement + panels[len(prefix):]
    contrasts = {"isolate": ("B7", "B8", "B9", "BR"), "confirm": ("B9",),
                 "compare": ("OR", "LR", "BR", "OB", "OL")}[mode]
    include_cycles = "host_cycles" in rows[0]
    if include_cycles and any(int(r["host_cycles"]) <= 0 for r in rows):
        raise ValueError("Invalid cycle count")
    if verify and include_cycles != (meta.get("timer") == "CycleTiming"):
        raise ValueError("Unexpected cycle measurement")
    metrics = (*METRICS, "host_cycles") if include_cycles else METRICS
    return summarize_pairs(panels, cases, contrasts, metrics)


def summarize_pairs(panels, cases, contrasts, metrics):
    data = list(summarize_contrasts(panels, cases, contrasts, metrics))
    for row in data:
        # A short burst can pass the whole-run load limits. Report the
        # range after dropping each *entire* block in turn, without picking
        # a preferred subset or treating this as a confidence interval.
        ref, opt, metric = row["reference"], row["option"], row["metric"]
        changes = [(p[ref]["block"], log(float(p[opt][metric]) / float(p[ref][metric])))
                   for p in panels if ref in p and opt in p and p[ref]["case"] == row["case"]]
        leave_one_out = [percent(median(d for b, d in changes if b != block))
                         for block in {b for b, _ in changes}]
        row["omit_block_min_pct"] = f"{min(leave_one_out):.4f}"
        row["omit_block_max_pct"] = f"{max(leave_one_out):.4f}"
        # The metric column specifies the units, including raw CPU cycles.
        row["reference_value"] = row.pop("reference_ms")
        row["option_value"] = row.pop("option_ms")
    return data


def joined(comparison, ablation, replay=(), confirmation=()):
    """Select medians only from the final schedule. Leave unmeasured effects empty."""
    prior = {(r["case"], r["metric"], r["option"]): r for r in ablation}
    check = {(r["case"], r["metric"], r["option"]): r for r in replay}
    dispatch = {(r["case"], r["metric"]): r for r in confirmation}
    current = {}
    for r in comparison:
        current.setdefault((r["case"], r["metric"]), {})[r["reference"] + r["option"]] = r
    for (case, metric), contrasts in current.items():
        if metric == "host_cycles":
            continue
        r = contrasts["OR"]
        result = dict(case=case, metric=metric)
        for key, label in (("U", "unicorn"), ("O", "prior_default"), ("L", "prior_stage2"),
                           ("B", "new_off"), ("R", "new_stage3"), ("W", "wsm")):
            result[label + "_ms"] = r[key + "_median"]
        for field in ("paired_pct", "paired_low", "paired_high", "n", "faster", "block_pct",
                      "stable_n", "stable_pct", "quiet_n", "quiet_pct",
                      "omit_block_min_pct", "omit_block_max_pct"):
            result["vs_prior_" + field] = r[field]
        result["vs_prior_stage2_pct"] = contrasts["LR"]["paired_pct"]
        result["vs_new_off_pct"] = contrasts["BR"]["paired_pct"]
        for key in "789R":
            label = "all" if key == "R" else "P" + key
            result["isolated_" + label + "_pct"] = prior.get((case, metric, key), {}).get("paired_pct", "")
            if check:
                result["rechecked_" + label + "_pct"] = check.get((case, metric, key), {}).get("paired_pct", "")
        if dispatch:
            followup = dispatch.get((case, metric), {})
            for field in ("paired_pct", "paired_low", "paired_high", "quiet_n", "quiet_pct"):
                result["followup_P9_" + field] = followup.get(field, "")
        cycles = current.get((case, "host_cycles"), {}).get("OR", {}) if metric == "whole" else {}
        for code, col in (("O_median", "prior_host_cycles"), ("R_median", "new_host_cycles"),
                          ("paired_pct", "host_cycles_vs_prior_pct")):
            result[col] = cycles.get(code, "")
        yield result


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    cli.add_argument("--isolate", type=Path, required=True, help="raw per-switch launch rows")
    cli.add_argument("--replay", type=Path, help="separately repeated prefix of the isolation schedule")
    cli.add_argument("--only", nargs="+", help="case names used for isolation only")
    cli.add_argument("--compare", type=Path, help="raw comparison rows when available")
    cli.add_argument("--confirm", type=Path, help="independent dispatch-only pairs on the isolation cases")
    cli.add_argument("--output", type=Path, required=True, help="output file prefix")
    cli.add_argument("--seed", type=int, default=SEED)
    cli.add_argument("--verify-logs", action="store_true")
    args = cli.parse_args()
    cases = json.loads(args.cases.read_text(encoding="utf-8"))
    isolation = selected(cases, args.only)
    prior = analyze(args.isolate, isolation, "isolate", args.seed, args.verify_logs)
    write(Path(f"{args.output}-isolate.csv"), prior)
    rechecked = []
    if args.replay:
        rechecked = analyze(args.isolate, isolation, "isolate", args.seed, args.verify_logs, args.replay)
        write(Path(f"{args.output}-rechecked.csv"), rechecked)
    if args.verify_logs:
        def binary(path):
            plan = json.loads((path.parent / "plan.json").read_text(encoding="utf-8"))
            return plan["hashes"][plan["hosts"]["B"]], plan["core"]
        if any(binary(p) != binary(args.isolate) for p in (args.compare, args.confirm) if p):
            raise ValueError("Different candidate or processor between schedules")
    confirmation = []
    if args.confirm:
        confirmation = analyze(args.confirm, isolation, "confirm", args.seed, args.verify_logs)
        write(Path(f"{args.output}-confirm.csv"), confirmation)
    if args.compare:
        final = analyze(args.compare, cases, "compare", args.seed, args.verify_logs)
        write(Path(f"{args.output}-summary.csv"), final)
        write(Path(f"{args.output}-table.csv"), list(joined(final, prior, rechecked, confirmation)))


if __name__ == "__main__":
    main()
