# SPDX-License-Identifier: GPL-3.0-only
"""Validate the P9 schedule, then report paired timing and accepted cache bodies."""
import argparse
import csv
import json
from pathlib import Path
from statistics import median

from p9_runs import EARLY_HOSTS, HOSTS, SEED, confirmation, noisy_groups, schedule, switches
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


def validate(rows, cases, folder=None, plan=None, early=False):
    if plan is None:
        plan = list(schedule(cases, early=early))
    panels = checked_groups(rows, plan)
    trained = {}
    if folder:
        meta = json.loads((folder / "plan.json").read_text(encoding="utf8"))
        hosts = meta["hosts"]
        if (meta["groups"] != [[b, c["name"], order] for b, c, order in plan] or
                meta["seed"] != SEED or meta["timer"] != ("EarlyTiming" if early else "P9Timing") or
                meta["settings"] != switches(early) or meta["core"] != int(rows[0]["core"]) or
                len({hosts[k] for k in ("LERC" if early else "BRC")}) != 1 or
                (early and hosts["B"] != hosts["9"]) or
                len({meta["hashes"][hosts[k]] for k in "R9UW"}) != 4):
            raise ValueError("Unexpected P9 plan or binaries")
        verify_logs(rows, cases, folder, EARLY_HOSTS if early else HOSTS)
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
            log = "iNTX1Pack " + data if key in "9CREL" else ""
        if any(str(r[k]) != str(v) for k, v in pack_stats(log, key).items()):
            raise ValueError("Cache report differs")
        prepared, loaded = int(r["pack_prepared"]), int(r["pack_loaded"])
        if (not early and key == "9" and (prepared > 512 or loaded > 1024)) or (
                folder and key in "9REL" and trained[r["case"], "9" if key == "9" else "R"] != loaded):
            raise ValueError("Incorrect training snapshot")
    if early:
        for case in cases:
            for keys in ("9", "LER"):
                inputs = {(r["pack_loaded"], r["pack_prepared"]) for r in rows
                          if r["case"] == case["name"] and r["host"] in keys}
                if len(inputs) > 1:
                    raise ValueError("Inconsistent warm inputs")
    return panels


def recheck(panels, rows, repeated, cases, source=None, other=None, early=False):
    plan = list(schedule(cases, early=early))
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
    replacement = validate(repeated, cases, other, [plan[i] for i in indexes], early)
    result = panels.copy()
    for i, group in zip(indexes, replacement, strict=True):
        result[i] = group
    return result


EARLY_PAIRS = (("9R", "vs_prior"), ("BR", "vs_off"), ("LE", "early_vs_late"),
               ("ER", "template_vs_early"), ("LR", "vs_late"), ("9L", "late_vs_prior"),
               ("9E", "early_vs_prior"), ("BE", "early_vs_off"))


def table(panels, cases, estimates, early=False):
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
            if early:
                row["new_late"] = ref["L_median"]
                row["early_only"] = ref["E_median"]
            pairs = EARLY_PAIRS if early else (("9R", "vs_prior"), ("BR", "vs_off"), ("BC", "cold_vs_off"))
            for diff, label in pairs:
                result = index[name, metric, diff]
                for k in ("paired_pct", "paired_low", "paired_high", "n", "faster",
                          "quiet_n", "quiet_pct", "omit_block_min_pct", "omit_block_max_pct"):
                    row[label + "_" + k] = result[k]
            for key, label in (("9", "prior"), ("R", "expanded")):
                data = [int(p[key]["pack_replayed"]) for p in groups]
                row[label + "_replayed"] = median(data)
            row["replay_multiple"] = f"{row['expanded_replayed']/row['prior_replayed']:.3f}"
            yield row


def confirm_rows(rows, cases, folder):
    panels = validate(rows, cases, folder, list(confirmation(cases)), early=True)
    return summarize_pairs(panels, cases, ("9E",), METRICS)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("samples", type=Path)
    cli.add_argument("--output", type=Path, required=True)
    cli.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    cli.add_argument("--only", nargs="+")
    cli.add_argument("--verify-logs", action="store_true")
    cli.add_argument("--recheck", type=Path)
    cli.add_argument("--early", action="store_true", help="validate early-hit schedules and controls")
    cli.add_argument("--confirm", action="store_true", help="report a fresh early-only comparison")
    cli.add_argument("--holdout", type=Path, help="append independent pairs to the early study table")
    args = cli.parse_args()
    if args.holdout and (args.confirm or not args.early):
        cli.error("--holdout requires the main --early study")
    cases = selected(json.loads(args.cases.read_text(encoding="utf8")), args.only)
    with args.samples.open(encoding="utf8", newline="") as f:
        rows = list(csv.DictReader(f))
    folder = args.samples.parent if args.verify_logs else None
    if args.confirm:
        if args.recheck:
            cli.error("The confirmation is independent of the original schedule")
        write(Path(f"{args.output}-summary.csv"), confirm_rows(rows, cases, folder))
        return
    panels = validate(rows, cases, folder, early=args.early)
    contrasts = [k for k, _ in EARLY_PAIRS] if args.early else ("9R", "BR", "BC", "CR", "B9")
    estimates = summarize_pairs(panels, cases, contrasts, METRICS)
    write(Path(f"{args.output}-summary.csv"), estimates)
    comparison = list(table(panels, cases, estimates, args.early))
    if args.recheck:
        with args.recheck.open(encoding="utf8", newline="") as f:
            repeated = list(csv.DictReader(f))
        checked = recheck(panels, rows, repeated, cases,
                          args.samples.parent if args.verify_logs else None,
                          args.recheck.parent if args.verify_logs else None, args.early)
        adjusted = summarize_pairs(checked, cases, contrasts, METRICS)
        write(Path(f"{args.output}-rechecked.csv"), adjusted)
        labels = [name for _, name in EARLY_PAIRS] if args.early else ("vs_prior", "vs_off", "cold_vs_off")
        for orig, new in zip(comparison, table(checked, cases, adjusted, args.early), strict=True):
            if args.early:
                for host in ("unicorn", "off", "prior_warm", "cold", "warm", "wsm", "new_late", "early_only"):
                    orig["rechecked_" + host] = new[host]
            for key in labels:
                for field in ("paired_pct", "paired_low", "paired_high"):
                    orig["rechecked_" + key + "_" + field] = new[key + "_" + field]
    if args.holdout:
        with args.holdout.open(encoding="utf8", newline="") as f:
            independent = list(csv.DictReader(f))
        if not independent or rows[0]["core"] != independent[0]["core"]:
            raise ValueError("Missing holdout or changed core")
        results = confirm_rows(independent, cases, args.holdout.parent if args.verify_logs else None)
        for orig, result in zip(comparison, results, strict=True):
            orig["holdout_prior_warm"] = result["9_median"]
            orig["holdout_early_only"] = result["E_median"]
            for field in ("paired_pct", "paired_low", "paired_high", "n", "faster", "quiet_n", "quiet_pct"):
                orig["holdout_" + field] = result[field]
    write(Path(f"{args.output}-table.csv"), comparison)


if __name__ == "__main__":
    main()
