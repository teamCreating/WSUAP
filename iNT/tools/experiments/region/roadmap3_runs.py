# SPDX-License-Identifier: GPL-3.0-only
"""P7 SIMD copies, P8 compact polling and P9 cold and prewarmed startup."""
import argparse
import json
from pathlib import Path
import random
import re
import shutil
import threading
import time

from phase_report import PACK, intervals, parse
from profile_runs import HERE, record, switches, verify_inputs
from stage2_runs import collect, digest
from stage3_runs import CycleTiming
from tuning_runs import selected

SEED = 731209
FIELDS = "loaded hits reused added saved rejected prepared replayed".split()
SWITCHES = {"7": "COPY", "8": "POLL", "9": "PREWARM"}


def settings(key, mode):
    # O is the unmodified previous X1. B is the candidate with all paths off.
    enabled = "789" if key == "R" or (key == "C" and mode == "compare") else (
        "9" if key == "C" else key)
    return {**switches("O"), "IUWP_X1_STAGE2": "0", "IUWP_X1_STAGE3": "0",
            "IUWP_X1_ROADMAP3": "0", "IUWP_X1_PACK_REPORT": str(int("9" in enabled)),
            **{"IUWP_X1_" + name: str(int(i in enabled)) for i, name in SWITCHES.items()}}


def groups(cases, mode, seed=SEED):
    rng = random.Random(seed)
    for b in range(6):
        batch = []
        for i, case in enumerate(cases):
            reverse = (b + i) % 2
            orders = ["7B8", "9BC"] if mode == "isolate" else ["BOR", "RCO"]
            if mode == "compare" and b in (0, 1, 4, 5):
                orders.append("UW")
            batch.extend((case, order[::-1] if reverse else order) for order in orders)
        rng.shuffle(batch)
        for case, order in batch:
            yield b + 1, case, order


def pack_stats(text, key):
    rows = [match.groups() for line in text.splitlines() if (match := PACK.fullmatch(line))]
    cold, warm = key == "C", key in ("9", "R", "L", "E")
    if len(rows) != int(cold or warm):
        raise ValueError("Unexpected number of startup cache reports")
    v = dict(zip(FIELDS, map(int, rows[0]) if rows else [0]*len(FIELDS), strict=True))
    if (v["rejected"] or v["loaded"] + v["added"] > 1024 + 262144
            or v["prepared"] > min(v["loaded"], 262144)
            or v["saved"] != bool(v["added"])
            or (cold and (v["loaded"] or v["hits"] or v["replayed"] or not v["added"]))
            or (warm and (not v["hits"] or not v["prepared"] or not v["replayed"]))):
        raise ValueError(f"Invalid startup cache state for {key}: {v}")
    return {"pack_" + k: n for k, n in v.items()}


class RoadTiming(CycleTiming):
    def __init__(self, core, plan, snapshots):
        super().__init__(core)
        self.launches = iter((case["bundle"], k) for _, case, order in plan for k in order)
        self.snapshots = snapshots

    def read_output(self, launcher, timeout):
        # The launcher inherits the host's stderr stream. Timestamp the
        # first submitted guest frame from before launcher creation, so
        # opening the cache is inside this interval on all engines.
        lines, stdout = [], []
        self.first_ns = None

        def stderr():
            for line in launcher.stderr:
                if self.first_ns is None and re.fullmatch(rb"iUWPFrame \d+ submit\r?\n", line):
                    self.first_ns = time.perf_counter_ns() - self.started_ns
                lines.append(line)

        readers = [threading.Thread(target=target, daemon=True) for target in
                   (stderr, lambda: stdout.append(launcher.stdout.read()))]
        for thread in readers:
            thread.start()
        launcher.wait(timeout=timeout)
        for thread in readers:
            thread.join(timeout=5)
            if thread.is_alive():
                raise RuntimeError("Launcher pipes did not close")
        return stdout[0], b"".join(lines)

    def snapshot(self, bundle, key):
        return self.snapshots[bundle]

    def __call__(self, cmd, *, env, **kwargs):
        bundle, key = next(self.launches)
        if cmd[-1] != bundle:
            raise ValueError("Wrong application in timing schedule")
        if key in "9CREL":
            # One private directory per launch. A warm run cannot train
            # the next one, and a cold run always starts completely empty.
            root = Path(cmd[cmd.index("--library") + 1]).parent / "pack"
            root.mkdir()
            if key != "C":
                source = self.snapshot(bundle, key)
                shutil.copyfile(source, root / source.name)
            env["IUWP_REGION_CACHE"] = str(root)
        result = super().__call__(cmd, env=env, **kwargs)
        if not self.first_ns or self.first_ns > self.elapsed:
            raise ValueError(f"Missing first frame for {bundle}: {result.stderr[-300:]!r}")
        self.stats["startup"] = f"{self.first_ns / 1e6:.4f}"
        self.stats.update(pack_stats(result.stderr.decode("utf8"), key))
        return result


def prime(args, cases):
    result = {}
    args.markers_only = True
    for i, case in enumerate(cases):
        folder = args.output / f"prime-{i}"
        folder.mkdir()
        log = folder / "prime.log"
        env = {**settings("C", args.mode), "IUWP_REGION_CACHE": str(folder)}
        record(args, case, args.candidate, log, env)
        text = log.read_text(encoding="utf8")
        pack_stats(text, "C")
        marks, _, _ = parse(text, markers_only=True, allow_pack=True)
        dict(intervals(case, marks, True, True))
        path, = folder.glob("*.pack")
        result[case["bundle"]] = path
    return result


def reuse(args, cases):
    """Keep the original warm inputs byte-identical for a load sensitivity run."""
    source = args.repeat_first_block
    stamps = json.loads((source / "snapshots.json").read_text(encoding="utf8"))
    result = {}
    for i, case in enumerate(cases):
        prior = source / f"prime-{i}"
        path, = prior.glob("*.pack")
        if digest(path) != stamps[case["bundle"]]:
            raise ValueError("Changed prewarm snapshot")
        folder = args.output / prior.name
        folder.mkdir()
        shutil.copyfile(prior / "prime.log", folder / "prime.log")
        result[case["bundle"]] = shutil.copyfile(path, folder / path.name)
    return result


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("mode", choices=("isolate", "compare"))
    for name in ("original", "candidate", "unicorn", "wsm", "inputs", "sysroot", "output"):
        cli.add_argument("--" + name, type=Path, required=True)
    cli.add_argument("--core", type=int, required=True)
    cli.add_argument("--launcher", type=Path, default=HERE.parents[1] / "ipa.py")
    cli.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    cli.add_argument("--only", nargs="+")
    cli.add_argument("--seed", type=int, default=SEED)
    cli.add_argument("--repeat-first-block", type=Path, metavar="ORIGINAL_COMPARE_DIR",
                     help="repeat the entire first comparison block with identical warm inputs")
    args = cli.parse_args()
    args.keep_mismatch = True
    cases = selected(json.loads(args.cases.read_text(encoding="utf8")), args.only)
    verify_inputs(args.inputs, cases)
    args.blocks, args.controls, args.replay = 6, 4 if args.mode == "compare" else 0, None
    plan = list(groups(cases, args.mode, args.seed))
    if args.repeat_first_block:
        if args.mode != "compare":
            cli.error("Only comparison schedules support the first-block sensitivity run")
        args.replay = (1, sum(b == 1 for b, _, _ in plan))
    hosts = dict(O=args.original, W=args.wsm, U=args.unicorn)
    if len({p.resolve(strict=True) for p in [*hosts.values(), args.candidate]}) != 4:
        cli.error("Use distinct host binaries")
    paths = {k: hosts.get(k, args.candidate) for k in sorted({k for _, _, o in plan for k in o})}

    def timer(core):
        # collect creates the directory before constructing the timer.
        observer = RoadTiming(core, plan, {})
        observer.snapshots = reuse(args, cases) if args.repeat_first_block else prime(args, cases)
        stamps = {k: digest(p) for k, p in observer.snapshots.items()}
        (args.output / "snapshots.json").write_text(json.dumps(stamps), encoding="utf8")
        return observer

    collect(args, cases, paths, plan, {k: settings(k, args.mode) for k in paths}, timer)


if __name__ == "__main__":
    main()
