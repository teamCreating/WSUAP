# SPDX-License-Identifier: GPL-3.0-only
"""Audit the randomized schedule, then summarize paired X1 changes and error."""
import argparse
import csv
from datetime import datetime
import json
from math import comb, expm1, isfinite, log
from pathlib import Path
from statistics import median

from phase_report import intervals, parse
from stage2_runs import HERE, schedule

METRICS = ("whole", "first", "repeat", "cpu_ms")
LOAD_LIMIT = 10.0
LOW_SYSTEM = 20.0


def median_interval(values):
    """Central, distribution-free interval for the population median.

    The binomial calculation assumes independent pairs. Return no interval
    when even the full sample range has less than 95% coverage.
    """
    values = sorted(values)
    n = len(values)
    tail = 0
    best = None
    for i in range(n // 2):
        tail += comb(n, i)
        coverage = 1 - 2 * tail / 2**n
        if coverage < 0.95:
            break
        best = values[i], values[-1-i], 100 * coverage
    return best


def checked(rows, cases, blocks=6, controls=4, seed=73019, replay=None):
    return checked_groups(rows, list(schedule(cases, blocks, controls, seed)), replay)


def checked_groups(rows, plan, replay=None):
    """Reject missing or reordered observations before computing any contrasts."""
    expected = [(n, block, case, order, host)
                for n, (block, case, order) in enumerate(plan, 1) for host in order]
    if len(rows) != len(expected) or len({r["core"] for r in rows}) != 1:
        raise ValueError("Incomplete schedule or mixed affinity")
    if replay is not None:
        if not replay or len(replay) % 2 or any(len(order) != 2 for _, _, order in plan):
            raise ValueError("Expected a nonempty interval of complete pairs")
        start = 2 * (int(replay[0]["pair"]) - 1)
        end = start + len(replay)
        if not 0 <= start < end <= len(rows):
            raise ValueError("Replay outside the original schedule")
        # Validate the full original run before making a separate sensitivity
        # estimate. Never mix faster individual measurements from each pair.
        checked_groups(rows, plan)
        if any(r["core"] != rows[0]["core"] for r in replay):
            raise ValueError("Mixed replay affinity")
        rows = rows[:start] + replay + rows[end:]
    stamps = []
    pairs = []
    for row, (n, block, case, order, host) in zip(rows, expected, strict=True):
        actual = (int(row["pair"]), int(row["block"]), row["case"], row["order"], row["host"])
        if actual != (n, block, case["name"], order, host):
            raise ValueError(f"Wrong host, pair or order at pair {n}")
        if (row["rgb"] != case["rgb"] or int(row["frames"]) !=
                1 + len(case["action"]) * 2 + len(case["reset"]) or int(row["processes"]) < 2):
            raise ValueError(f"Invalid output or incomplete accounting at pair {n}")
        stamp = datetime.fromisoformat(row["started"])
        reset = replay is not None and len(stamps) == end
        if stamp.utcoffset() is None or (stamps and not reset and stamp < stamps[-1]):
            raise ValueError(f"Clock reversal or missing offset at pair {n}")
        stamps.append(stamp)
        durations = {field: float(row[field]) for field in METRICS}
        if any(not isfinite(v) or v <= 0 for v in durations.values()):
            raise ValueError(f"Invalid duration at pair {n}")
        if durations["first"] + durations["repeat"] > durations["whole"]:
            raise ValueError(f"Invalid action boundaries at pair {n}")
        for phase in ("first", "repeat"):
            parts = [float(row[phase + suffix]) for suffix in ("_input_to_compose", "_compose")]
            # The windows include gaps between taps. The two sums only
            # cover time within each individual down-to-submit interval.
            gap = durations[phase] - sum(parts)
            if (any(not isfinite(t) or t < 0 for t in parts) or gap < -0.002 or
                    (len(case["action"]) == 1 and gap > 0.002)):
                raise ValueError(f"Inconsistent action at pair {n}")
        for key in ("system_other_pct", "core_other_pct"):
            if not -5 <= float(row[key]) <= 105:
                raise ValueError(f"Invalid CPU accounting at pair {n}")
        if host == order[0]:
            pairs.append({})
        pairs[-1][host] = row
    return pairs


def stable(pair):
    # A sensitivity check only. Keep both members or neither. Never select
    # on a benchmark time, its sign or the measurement's distance from a fit.
    a, b = pair["B"], pair["R"]
    return (max(float(r["core_other_pct"]) for r in (a, b)) <= LOAD_LIMIT and
            abs(float(a["system_other_pct"]) - float(b["system_other_pct"])) <= LOAD_LIMIT)


def verify_logs(rows, cases, folder, allowed="UBRW"):
    """Optional independent reparse of local logs. No logs or app payloads are published."""
    by_name = {case["name"]: case for case in cases}
    for row in rows:
        n, host = int(row["pair"]), row["host"]
        if len(host) != 1 or host not in allowed:
            raise ValueError("Unknown engine")
        path = folder / f"{n}-{host}.log"
        marks, state, font = parse(path.read_text(encoding="utf-8"), markers_only=True,
                                   allow_pack="pack_loaded" in row)
        case = by_name[row["case"]]
        observed = dict(intervals(case, marks, True, True))
        count = len(case["action"])
        downs = [m.ns for m in marks if m.phase == "input"][::2]
        ends = [m.ns for m in marks if m.phase == "submit"][1:]
        for phase, start in (("first", 0), ("repeat", count + len(case["reset"]))):
            gaps = sum(downs[i] - ends[i-1] for i in range(start + 1, start + count))
            residual = (float(observed[phase]) - float(observed[phase + "_input_to_compose"]) -
                        float(observed[phase + "_compose"]))
            if abs(gaps / 1e6 - residual) > 0.002:
                raise ValueError(f"Inconsistent inter-tap time for {path.name}")
        observed.update(state=str(state), font=str(font),
                        frames=str(sum(m.phase == "submit" for m in marks)))
        if any(row[k] != v for k, v in observed.items()):
            raise ValueError(f"Inconsistent timing or warning count for {path.name}")


def percent(x):
    return 100 * expm1(x)


def effects(pairs, field):
    diffs = [log(float(p["R"][field]) / float(p["B"][field])) for p in pairs]
    clean = [x for p, x in zip(pairs, diffs, strict=True) if stable(p)]
    quiet = [x for p, x in zip(pairs, diffs, strict=True)
             if stable(p) and max(float(r["system_other_pct"]) for r in p.values()) < LOW_SYSTEM]
    groups = {}
    by_order = {"BR": [], "RB": []}
    for pair, x in zip(pairs, diffs, strict=True):
        groups.setdefault(pair["B"]["block"], []).append(x)
        by_order[pair["B"]["order"]].append(x)
    if any(len(v) != 2 for v in groups.values()):
        raise ValueError("Each block needs one pair of each order")
    # Treat the two opposite-order pairs as one observation to reduce
    # sensitivity to short-term correlation and second-position effects.
    blocks = [sum(xs) / 2 for xs in groups.values()]
    center = median(diffs)
    result = dict(pairs=len(pairs), faster=sum(x < 0 for x in diffs),
                  change_pct=percent(center),
                  mad_pp=median(abs(percent(x) - percent(center)) for x in diffs),
                  br_pct=percent(median(by_order["BR"])), rb_pct=percent(median(by_order["RB"])),
                  stable_pairs=len(clean), stable_pct=percent(median(clean)) if clean else "",
                  quiet_pairs=len(quiet), quiet_pct=percent(median(quiet)) if quiet else "",
                  blocked_pct=percent(median(blocks)))
    for prefix, data in (("pair", diffs), ("block", blocks)):
        interval = median_interval(data)
        result[prefix + "_low"] = percent(interval[0]) if interval else ""
        result[prefix + "_high"] = percent(interval[1]) if interval else ""
        result[prefix + "_coverage"] = interval[2] if interval else ""
    return result


def summarize(pairs, cases):
    for case in cases:
        subset = [p for p in pairs if next(iter(p.values()))["case"] == case["name"]]
        for field in METRICS:
            row = dict(case=case["name"], metric=field)
            for host in "UBRW":
                times = [float(p[host][field]) for p in subset if host in p]
                if times:
                    for key, fn in (("min", min), ("median", median), ("max", max)):
                        row[f"{host}_{key}"] = fn(times)
            row.update(effects([p for p in subset if "B" in p], field))
            yield {k: (f"{v:.4f}" if isinstance(v, float) else v) for k, v in row.items()}


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("samples", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    cli.add_argument("--blocks", type=int, default=6)
    cli.add_argument("--controls", type=int, default=4)
    cli.add_argument("--seed", type=int, default=73019)
    cli.add_argument("--replay", type=Path, help="evaluate a separate replay of complete pairs")
    cli.add_argument("--verify-logs", action="store_true",
                     help="also reparse the .log files alongside the raw sample CSVs")
    args = cli.parse_args()
    cases = json.loads(args.cases.read_text(encoding="utf-8"))
    replay = None
    if args.replay:
        with args.replay.open(encoding="utf-8") as f:
            replay = list(csv.DictReader(f))
        if args.verify_logs:
            verify_logs(replay, cases, args.replay.parent)
    with args.samples.open(encoding="utf-8") as f:
        rows = list(csv.DictReader(f))
    pairs = checked(rows, cases, args.blocks, args.controls, args.seed, replay)
    if args.verify_logs:
        verify_logs(rows, cases, args.samples.parent)
    summary = list(summarize(pairs, cases))
    with args.output.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(summary[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(summary)


if __name__ == "__main__":
    main()
