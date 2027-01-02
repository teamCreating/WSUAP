# SPDX-License-Identifier: GPL-3.0-only
"""Validate the P9 schedule, then report paired timing and accepted cache bodies."""
import argparse
import csv
import json
from pathlib import Path
from statistics import median

from p9_runs import HOSTS, SEED, noisy_groups, schedule, switches
from roadmap3_runs import FIELDS, HERE, digest, pack_stats, selected
from roadmap3_report import METRICS
from stage2_report import checked_groups, verify_logs
from stage3_report import summarize_pairs
from tuning_report import write


def snapshot(folder, case, i, host):
    root = folder / host
    stamps = json.loads((root / "snapshots.json").read_text(encoding="utf8"))
    prime = root / f"prime-{i}"
    path, = prime.glob("*.pack")
    if digest(path) != stamps[case["bundle"]]:
        raise ValueError("Training snapshot changed")
    stats = pack_stats((prime / "prime.log").read_text(encoding="utf8"), "C")
    return path, stats["pack_added"]


def validate(rows, cases, folder=None, plan=None):
    if plan is None:
        plan = list(schedule(cases))
    panels = checked_groups(rows, plan)
    trained = {}
    if folder:
        meta = json.loads((folder / "plan.json").read_text(encoding="utf8"))
        hosts = meta["hosts"]
        if (meta["groups"] != [[b, c["name"], order] for b, c, order in plan] or
                meta["seed"] != SEED or meta["timer"] != "P9Timing" or
                meta["settings"] != switches() or meta["core"] != int(rows[0]["core"]) or
                len({hosts[k] for k in "BRC"}) != 1 or
                len({meta["hashes"][hosts[k]] for k in "B9UW"}) != 4):
            raise ValueError("Unexpected P9 plan or binaries")
        verify_logs(rows, cases, folder, HOSTS)
        for i, case in enumerate(cases):
            for k in "9R":
                _, trained[case["name"], k] = snapshot(folder, case, i, k)
    for r in rows:
        key = r["host"]
        if not (0 < float(r["startup"]) < float(r["whole"]) and int(r["host_cycles"]) > 0):
            raise ValueError("Missing first submission or host cycles")
        if folder:
            log = (folder / f"{r['pair']}-{key}.log").read_text(encoding="utf8")
        else:
            data = " ".join(f"{k}={r['pack_' + k]}" for k in FIELDS)
            log = "iNTX1Pack " + data if key in "9CR" else ""
        if any(str(r[k]) != str(v) for k, v in pack_stats(log, key).items()):
            raise ValueError("Cache report differs")
        prepared, loaded = int(r["pack_prepared"]), int(r["pack_loaded"])
        if (key == "9" and (prepared > 512 or loaded > 1024)) or (
                folder and key in "9R" and trained[r["case"], key] != loaded):
            raise ValueError("Incorrect training snapshot")
    return panels


def recheck(panels, rows, repeated, cases, source=None, other=None):
    plan = list(schedule(cases))
    indexes = noisy_groups(plan, rows)
    if not indexes or not repeated or rows[0]["core"] != repeated[0]["core"]:
        raise ValueError("Invalid repeat selection or CPU affinity")
    if source and other:
        for name in ("9/snapshots.json", "R/snapshots.json"):
            if digest(source / name) != digest(other / name):
                raise ValueError("Repeat used different training inputs")
        metas = [json.loads((p / "plan.json").read_text(encoding="utf8")) for p in (source, other)]
        if metas[0]["hashes"] != metas[1]["hashes"]:
            raise ValueError("Repeat binary or input changed")
    replacement = validate(repeated, cases, other, [plan[i] for i in indexes])
    result = panels.copy()
    for i, group in zip(indexes, replacement, strict=True):
        result[i] = group
    return result


def table(panels, cases, estimates):
    index = {(r["case"], r["metric"], r["reference"] + r["option"]): r for r in estimates}
    for case in cases:
        name = case["name"]
        groups = [p for p in panels if "R" in p and p["R"]["case"] == name]
        for metric in METRICS:
            ref = index[name, metric, "9R"]
            row = dict(case=name, metric=metric)
            for key, label in zip("UB9CRW", ("unicorn", "off", "prior_warm", "cold", "warm", "wsm"),
                                  strict=True):
                row[label] = ref[key + "_median"]
            for diff, label in (("9R", "vs_prior"), ("BR", "vs_off"), ("BC", "cold_vs_off")):
                result = index[name, metric, diff]
                for k in ("paired_pct", "paired_low", "paired_high", "n", "faster",
                          "quiet_n", "quiet_pct", "omit_block_min_pct", "omit_block_max_pct"):
                    row[label + "_" + k] = result[k]
            for key, label in (("9", "prior"), ("R", "expanded")):
                data = [int(p[key]["pack_replayed"]) for p in groups]
                row[label + "_replayed"] = median(data)
            row["replay_multiple"] = f"{row['expanded_replayed']/row['prior_replayed']:.3f}"
            yield row


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("samples", type=Path)
    cli.add_argument("--output", type=Path, required=True)
    cli.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    cli.add_argument("--only", nargs="+")
    cli.add_argument("--verify-logs", action="store_true")
    cli.add_argument("--recheck", type=Path)
    args = cli.parse_args()
    cases = selected(json.loads(args.cases.read_text(encoding="utf8")), args.only)
    with args.samples.open(encoding="utf8", newline="") as f:
        rows = list(csv.DictReader(f))
    panels = validate(rows, cases, args.samples.parent if args.verify_logs else None)
    contrasts = ("9R", "BR", "BC", "CR", "B9")
    estimates = summarize_pairs(panels, cases, contrasts, METRICS)
    write(Path(f"{args.output}-summary.csv"), estimates)
    comparison = list(table(panels, cases, estimates))
    if args.recheck:
        with args.recheck.open(encoding="utf8", newline="") as f:
            repeated = list(csv.DictReader(f))
        checked = recheck(panels, rows, repeated, cases,
                          args.samples.parent if args.verify_logs else None,
                          args.recheck.parent if args.verify_logs else None)
        adjusted = summarize_pairs(checked, cases, contrasts, METRICS)
        write(Path(f"{args.output}-rechecked.csv"), adjusted)
        for orig, new in zip(comparison, table(checked, cases, adjusted), strict=True):
            for key in ("vs_prior", "vs_off", "cold_vs_off"):
                for field in ("paired_pct", "paired_low", "paired_high"):
                    orig["rechecked_" + key + "_" + field] = new[key + "_" + field]
    write(Path(f"{args.output}-table.csv"), comparison)


if __name__ == "__main__":
    main()
