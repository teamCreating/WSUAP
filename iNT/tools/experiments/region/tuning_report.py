# SPDX-License-Identifier: GPL-3.0-only
"""Reconstruct every contrast from the raw tuning samples, including noisy runs."""
import argparse
import csv
from itertools import chain
import json
from math import log
from pathlib import Path
from statistics import median

from stage2_report import (LOW_SYSTEM, METRICS, checked_groups, median_interval,
                           percent, stable, verify_logs)
from tuning_runs import HERE, SEED, groups, selected


def contrast(panels, control, tested, field):
    pairs = [{"B": p[control], "R": p[tested]} for p in panels if control in p and tested in p]
    if not pairs:
        raise ValueError("Missing comparison")
    diffs = [log(float(p["R"][field]) / float(p["B"][field])) for p in pairs]
    subsets = {"stable": [], "quiet": [], "before": [], "after": []}
    blocks = {}
    for pair, diff in zip(pairs, diffs, strict=True):
        order = pair["B"]["order"]
        subsets["before" if order.index(tested) < order.index(control) else "after"].append(diff)
        blocks.setdefault(pair["B"]["block"], []).append(diff)
        if stable(pair):
            subsets["stable"].append(diff)
            if max(float(r["system_other_pct"]) for r in pair.values()) < LOW_SYSTEM:
                subsets["quiet"].append(diff)
    if len(subsets["before"]) != len(subsets["after"]):
        raise ValueError("Unbalanced contrast")
    result = dict(reference=control, option=tested, n=len(diffs), faster=sum(x < 0 for x in diffs),
                  reference_ms=median(float(p["B"][field]) for p in pairs),
                  option_ms=median(float(p["R"][field]) for p in pairs))
    for label, values in (("paired", diffs), ("block", [sum(v) / len(v) for v in blocks.values()])):
        low, high, coverage = median_interval(values)
        result.update({label + "_pct": percent(median(values)), label + "_low": percent(low),
                       label + "_high": percent(high), label + "_coverage": coverage})
    result["mad_pp"] = median(abs(percent(x) - result["paired_pct"]) for x in diffs)
    for label, values in subsets.items():
        result[label + "_n"] = len(values)
        result[label + "_pct"] = percent(median(values)) if values else ""
    return result


def summary(panels, cases, mode):
    contrasts = (("B3", "B4", "B5", "B6", "NL") if mode == "isolate"
                 else ("LR", "BR", "BL", "QR", "DR", "DQ"))
    yield from summarize_contrasts(panels, cases, contrasts)


def summarize_contrasts(panels, cases, contrasts, metrics=METRICS):
    for case in cases:
        subset = [p for p in panels if next(iter(p.values()))["case"] == case["name"]]
        for field in metrics:
            stats = {}
            for host in sorted(set(chain.from_iterable(subset))):
                data = [float(p[host][field]) for p in subset if host in p]
                stats.update({host + "_n": len(data), host + "_median": median(data),
                              host + "_min": min(data), host + "_max": max(data)})
            for ref, option in contrasts:
                row = dict(case=case["name"], metric=field,
                           **contrast(subset, ref, option, field), **stats)
                yield {k: f"{v:.4f}" if isinstance(v, float) else v for k, v in row.items()}


def table(comparison, isolation):
    """Keep medians from the final schedule separate from the earlier switch effects."""
    earlier = {(r["case"], r["metric"], r["reference"] + r["option"]): r for r in isolation}
    current = {}
    for r in comparison:
        current.setdefault((r["case"], r["metric"]), {})[r["reference"] + r["option"]] = r
    for (case, metric), rows in current.items():
        r = rows["LR"]
        out = dict(case=case, metric=metric)
        for code, name in (("U", "unicorn"), ("B", "old_off"), ("L", "old_all"),
                           ("D", "revised_off"), ("Q", "revised_without_P5"),
                           ("R", "revised_all"), ("W", "wsm")):
            out[name + "_ms"] = r[code + "_median"]
        for field in ("paired_pct", "paired_low", "paired_high", "faster", "n", "quiet_pct", "quiet_n"):
            out["revised_vs_old_" + field] = r[field]
        out["revised_vs_revised_off_pct"] = rows["DR"]["paired_pct"]
        out["revised_add_P5_pct"] = rows["QR"]["paired_pct"]
        for pair, name in (("B3", "P3"), ("B4", "P4"), ("B5", "P5"), ("B6", "P6"), ("NL", "add_P5")):
            out["old_" + name + "_pct"] = earlier.get((case, metric, pair), {}).get("paired_pct", "")
        yield out


def write(path, data):
    with path.open("w", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(data[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(data)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("mode", choices=("isolate", "compare"))
    cli.add_argument("samples", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    cli.add_argument("--only", nargs="+")
    cli.add_argument("--seed", type=int, default=SEED)
    cli.add_argument("--verify-logs", action="store_true")
    cli.add_argument("--table", type=Path, help="single comparison table in CSV format")
    cli.add_argument("--isolation-summary", type=Path, help="optional earlier isolation summary for the table")
    args = cli.parse_args()
    if (args.table and args.mode != "compare") or (args.isolation_summary and not args.table):
        cli.error("Use --table and optional --isolation-summary in compare mode")
    cases = selected(json.loads(args.cases.read_text(encoding="utf-8")), args.only)
    plan = list(groups(cases, args.mode, args.seed))
    with args.samples.open(encoding="utf-8") as f:
        rows = list(csv.DictReader(f))
    panels = checked_groups(rows, plan)
    if args.verify_logs:
        verify_logs(rows, cases, args.samples.parent, "BLNDRQ3456UW")
    data = list(summary(panels, cases, args.mode))
    write(args.output, data)
    if args.table:
        earlier = []
        if args.isolation_summary:
            with args.isolation_summary.open(encoding="utf-8") as f:
                earlier = list(csv.DictReader(f))
        write(args.table, list(table(data, earlier)))


if __name__ == "__main__":
    main()
