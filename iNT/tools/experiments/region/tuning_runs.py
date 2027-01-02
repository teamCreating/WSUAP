# SPDX-License-Identifier: GPL-3.0-only
"""Isolate P3-P6 in the original host, or compare old and revised X1 with controls."""
import argparse
from itertools import permutations
import json
from pathlib import Path
import random

from profile_runs import HERE, switches, verify_inputs
from stage2_runs import collect

FEATURES = dict(zip("3456", ("HOT", "ARC", "PIC", "METADATA")))
SEED = 84593


def options(label):
    enabled = {"L": "3456", "R": "3456", "N": "346", "Q": "346"}.get(label, label)
    return {**switches("O"), "IUWP_X1_STAGE2": "0",
            **{"IUWP_X1_" + key: str(int(code in enabled)) for code, key in FEATURES.items()}}


def groups(cases, mode, seed=SEED):
    """B/L/N and D/R/Q denote old and revised off/all/all except P5."""
    rng = random.Random(seed)
    orders = ["".join(p) for p in permutations("BLR")]
    rng.shuffle(orders)
    for block in range(6):
        batch = []
        for i, case in enumerate(cases):
            odd = (block + i) % 2
            if mode == "isolate":
                # Each isolated feature has an adjacent all-off measurement.
                orders_for_case = ("3B4", "5B6", "NL")
                batch.extend((i, s[::-1] if odd else s) for s in orders_for_case)
            else:
                # Opposite L/R order within each block. Bracket R with
                # original all-on and the revised host missing only P5.
                trio = orders[(block + i) % 6]
                quad = "QRLD" if trio.index("L") < trio.index("R") else "DLRQ"
                batch.extend(((i, trio), (i, quad)))
                if block in (0, 1, 4, 5):
                    batch.append((i, "WU" if odd else "UW"))
        rng.shuffle(batch)
        for i, order in batch:
            yield block + 1, cases[i], order


def selected(cases, names):
    if not names:
        return cases
    subset = [c for c in cases if c["name"] in names]
    if len(subset) != len(names):
        raise ValueError("Missing or duplicate case selection")
    return subset


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("mode", choices=("isolate", "compare"))
    for field in ("original", "unicorn", "wsm", "inputs", "sysroot", "output"):
        cli.add_argument("--" + field, required=True, type=Path)
    cli.add_argument("--candidate", type=Path)
    cli.add_argument("--core", type=int, required=True)
    cli.add_argument("--launcher", type=Path, default=HERE.parents[1] / "ipa.py")
    cli.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    cli.add_argument("--only", nargs="+")
    cli.add_argument("--seed", type=int, default=SEED)
    args = cli.parse_args()
    cases = selected(json.loads(args.cases.read_text(encoding="utf-8")), args.only)
    verify_inputs(args.inputs, cases)
    plan = list(groups(cases, args.mode, args.seed))
    args.blocks, args.controls, args.replay = 6, 0 if args.mode == "isolate" else 4, None
    if args.mode == "compare":
        if not args.candidate or len({p.resolve(strict=True) for p in (
                args.original, args.candidate, args.unicorn, args.wsm)}) != 4:
            cli.error("Specify four distinct hosts")
    hosts = {"U": args.unicorn, "W": args.wsm, **dict.fromkeys("DRQ", args.candidate)}
    paths = {k: hosts.get(k, args.original) for k in sorted({key for _, _, order in plan for key in order})}
    collect(args, cases, paths, plan, {k: options(k) for k in paths})


if __name__ == "__main__":
    main()
