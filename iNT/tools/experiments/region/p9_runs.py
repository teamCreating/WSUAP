# SPDX-License-Identifier: GPL-3.0-only
"""Compare the original and expanded P9 snapshots without P7 or P8."""
import argparse
import csv
from copy import copy
import json
from pathlib import Path
import random
import shutil

from roadmap3_runs import HERE, RoadTiming, collect, digest, prime, selected, settings, verify_inputs
from stage2_report import LOAD_LIMIT, LOW_SYSTEM, checked_groups

SEED = 911702
HOSTS = "B9RCUW"


def schedule(cases, seed=SEED):
    # Three different four-launch orders and their reverses. Run both
    # external controls before and after the centre in opposite orders.
    rng = random.Random(seed)
    for block in range(6):
        batch = []
        for i, case in enumerate(cases):
            group = ("B9RC", "9CBR", "CRB9")[block // 2]
            orders = [group, "UW"] if block in (0, 5) else [group]
            batch.extend((case, order[::-1] if (block + i) % 2 else order)
                         for order in orders)
        rng.shuffle(batch)
        for case, order in batch:
            yield block + 1, case, order


def switches():
    return {k: settings("9" if k == "R" else k, "isolate") for k in HOSTS}


def noisy_groups(plan, rows):
    """Select complete groups by measured load alone, before seeing any repeat."""
    panels = checked_groups(rows, plan)
    return [i for i, panel in enumerate(panels) if any(
        float(r["system_other_pct"]) >= LOW_SYSTEM or float(r["core_other_pct"]) > LOAD_LIMIT
        for r in panel.values())]


class P9Timing(RoadTiming):
    def snapshot(self, bundle, key):
        return self.snapshots[key][bundle]


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("original", "candidate", "unicorn", "wsm", "inputs", "sysroot", "output"):
        cli.add_argument("--" + name, type=Path, required=True)
    cli.add_argument("--core", type=int, required=True)
    cli.add_argument("--launcher", type=Path, default=HERE.parents[1] / "ipa.py")
    cli.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    cli.add_argument("--only", nargs="+")
    cli.add_argument("--recheck", type=Path, help="repeat high-load groups from a completed study")
    args = cli.parse_args()
    args.keep_mismatch = True
    cases = selected(json.loads(args.cases.read_text(encoding="utf8")), args.only)
    verify_inputs(args.inputs, cases)
    args.blocks, args.controls, args.replay, args.seed = 6, 2, None, SEED
    plan = list(schedule(cases))
    hosts = {"9": args.original, "U": args.unicorn, "W": args.wsm}
    if len({p.resolve(strict=True) for p in [*hosts.values(), args.candidate]}) != 4:
        cli.error("Use distinct host binaries")
    paths = {k: hosts.get(k, args.candidate) for k in HOSTS}
    if args.recheck:
        meta = json.loads((args.recheck / "plan.json").read_text(encoding="utf8"))
        if (meta["groups"] != [[b, c["name"], order] for b, c, order in plan] or
                meta["core"] != args.core or meta["settings"] != switches() or
                any(digest(path) != meta["hashes"][meta["hosts"][k]] for k, path in paths.items())):
            raise ValueError("The original plan, settings, core and binaries must match")
        with (args.recheck / "samples.csv").open(encoding="utf8", newline="") as f:
            indexes = noisy_groups(plan, list(csv.DictReader(f)))
        if not indexes:
            cli.error("No groups exceeded the load limits")
        plan = [plan[i] for i in indexes]

    def timer(core):
        observer = P9Timing(core, plan, {})
        for k in "9R":
            setup = copy(args)
            setup.mode, setup.candidate, setup.output = "isolate", paths[k], args.output / k
            setup.output.mkdir()
            if args.recheck:
                original = args.recheck / k
                expected = json.loads((original / "snapshots.json").read_text(encoding="utf8"))
                packs = {}
                for i, case in enumerate(cases):
                    directory = original / f"prime-{i}"
                    pack, = directory.glob("*.pack")
                    if digest(pack) != expected[case["bundle"]]:
                        raise ValueError("Changed training snapshot")
                    target = setup.output / directory.name
                    target.mkdir()
                    shutil.copyfile(directory / "prime.log", target / "prime.log")
                    packs[case["bundle"]] = shutil.copyfile(pack, target / pack.name)
            else:
                packs = prime(setup, cases)
            observer.snapshots[k] = packs
            stamps = {bundle: digest(path) for bundle, path in packs.items()}
            (setup.output / "snapshots.json").write_text(json.dumps(stamps), encoding="utf8")
        return observer

    collect(args, cases, paths, plan, switches(), timer)


if __name__ == "__main__":
    main()
