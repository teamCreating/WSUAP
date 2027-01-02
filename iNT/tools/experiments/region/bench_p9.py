# SPDX-License-Identifier: GPL-3.0-only
"""Isolate P9 first traversal on one page, independently of IPA timings."""
import argparse
import csv
from itertools import permutations
import os
from pathlib import Path
import random
import subprocess
from tempfile import TemporaryDirectory

from p9_runs import SEED
from phase_report import EARLY, PACK
from roadmap3_runs import settings
from stage2_runs import Timing, digest


def trial(exe, folder, early, template, train=False):
    env = {k: v for k, v in os.environ.items() if not k.startswith(("IUWP_X1_", "IUWP_REGION_"))}
    env.update(settings("9", "isolate"))
    env.update(IUWP_REGION_CACHE=folder, IUWP_X1_EARLY=str(early),
               IUWP_X1_EXIT_TEMPLATE=str(template), IUWP_X1_EARLY_REPORT="1")
    res = subprocess.run([exe, "p9-replay"], env=env, capture_output=True, text=True,
                         check=True, timeout=30)
    groups, cycles = map(int, res.stdout.split())
    detail, pack = res.stderr.splitlines()
    counters, snapshot = EARLY.fullmatch(detail), PACK.fullmatch(pack)
    if not counters or not snapshot or min(groups, cycles) <= 0:
        raise ValueError("Invalid replay benchmark")
    n = 3 * groups
    expected = (0, 0, 0, n, 1, 0, 0, 0) if train else (n, 0, 0, 0, 0, 0, n, n)
    if tuple(map(int, snapshot.groups())) != expected:
        raise ValueError(pack)
    if tuple(map(int, counters.groups())) != (early * n, early * 7 * groups, template * 4 * groups):
        raise ValueError(detail)
    return n, cycles


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("exe", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--core", type=int, required=True)
    args = cli.parse_args()
    Timing(args.core)
    # Every switch combination occurs in each position six times.
    orders = list(permutations(((0, 0), (0, 1), (1, 0), (1, 1))))
    random.Random(SEED).shuffle(orders)
    with TemporaryDirectory() as folder, args.output.open("x", encoding="utf8", newline="") as f:
        trial(args.exe, folder, 0, 0, train=True)
        path, = Path(folder).glob("*.pack")
        expected = digest(path)
        out = csv.writer(f, lineterminator="\n")
        out.writerow(["round", "position", "early", "template", "blocks", "thread_cycles"])
        for i, order in enumerate(orders, 1):
            for j, (early, template) in enumerate(order, 1):
                out.writerow([i, j, early, template, *trial(args.exe, folder, early, template)])
                if digest(path) != expected:
                    raise ValueError("Snapshot changed")


if __name__ == "__main__":
    main()
