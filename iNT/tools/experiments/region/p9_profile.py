# SPDX-License-Identifier: GPL-3.0-only
"""Measure pre-first-frame coverage separately from uninstrumented launches."""
import argparse
import json
from pathlib import Path
import re
import shutil
from tempfile import TemporaryDirectory

from bench_prewarm import run as setup
from p9_report import snapshot
from p9_runs import switches
from phase_report import intervals, parse
from roadmap3_runs import HERE, digest, pack_stats, record, selected, verify_inputs
from stage2_runs import Timing
from tuning_report import write

COVERAGE = re.compile(r"iNTX1Coverage translations=(\d+) replayed=(\d+) conditional=(\d+)")


def profile(case, key, log, size):
    text = log.read_text(encoding="utf8")
    stats = pack_stats(text, key)
    coverage, retained = [], []
    for line in text.splitlines():
        match = COVERAGE.fullmatch(line)
        if match:
            if not retained or not retained[-1].startswith("iNTPhase "):
                raise ValueError("Coverage without a phase marker")
            coverage.append(tuple(map(int, match.groups())))
        else:
            retained.append(line)
    markers, _, _ = parse("\n".join(retained), allow_pack=True)
    dict(intervals(case, markers))
    if len(coverage) != (len(markers) if key == "R" else 0):
        raise ValueError("Wrong coverage event count")
    # The backend can retry code generation after a code buffer overflow.
    # Count attempts independently of the host's completed translations.
    previous = (0, 0, 0)
    previous_gap = 0
    for marker, value in zip(markers, coverage):
        n, replay, conditional = value
        gap = n - marker.blocks
        if (gap < previous_gap or not 0 <= conditional <= replay <= n or
                any(a > b for a, b in zip(previous, value)) or
                not 0 <= conditional - previous[2] <= replay - previous[1] <= n - previous[0]):
            raise ValueError("Coverage mismatch")
        previous = value
        previous_gap = gap
    if coverage and coverage[-1][1] > stats["pack_replayed"]:
        raise ValueError("Whole-launch count is too small")
    submissions = [i for i, m in enumerate(markers) if m.phase == "submit"]
    for label, pos in (("startup", submissions[0]), ("through_first", submissions[len(case["action"])]),
                       ("through_repeat", submissions[-1])):
        m = markers[pos]
        row = dict(case=case["name"], host=key, window=label, pack_bytes=size,
                   prepared=stats["pack_prepared"], whole_replays=stats["pack_replayed"],
                   translations=m.blocks, translation_ms=f"{m.translate/1e6:.4f}",
                   codegen_attempts="", replays="", conditional="", coverage_pct="")
        if coverage:
            n, replay, conditional = coverage[pos]
            if label == "startup" and n != m.blocks:
                raise ValueError("First-frame attempts differ from completed translations")
            row.update(codegen_attempts=n, replays=replay, conditional=conditional,
                       coverage_pct=f"{100*replay/n:.4f}")
        yield row


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("study", "inputs", "sysroot", "output", "prior-bench", "candidate-bench"):
        cli.add_argument("--" + name, type=Path, required=True)
    cli.add_argument("--launcher", type=Path, default=HERE.parents[1] / "ipa.py")
    cli.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    cli.add_argument("--only", nargs="+")
    args = cli.parse_args()
    cases = selected(json.loads(args.cases.read_text(encoding="utf8")), args.only)
    verify_inputs(args.inputs, cases)
    meta = json.loads((args.study / "plan.json").read_text(encoding="utf8"))
    Timing(meta["core"])
    args.markers_only = False
    args.keep_mismatch = True
    args.output.mkdir(parents=True, exist_ok=False)
    rows, costs = [], []
    for i, case in enumerate(cases):
        sources = {k: snapshot(args.study, case, i, k)[0] for k in "9R"}
        for k in ("9R" if not i % 2 else "R9"):
            host = Path(meta["hosts"][k])
            if digest(host) != meta["hashes"][str(host)]:
                raise ValueError("Unexpected binary")
            path = sources[k]
            with TemporaryDirectory() as d:
                shutil.copyfile(path, Path(d) / path.name)
                log = args.output / f"{i}-{k}.log"
                record(args, case, host, log, {**switches()[k], "IUWP_REGION_CACHE": d})
                rows.extend(profile(case, k, log, path.stat().st_size))
                print(rows[-3], flush=True)
        for n in range(12):
            for k in ("9R" if (n+i) % 2 else "R9"):
                path = sources[k]
                exe = args.prior_bench if k == "9" else args.candidate_bench
                with TemporaryDirectory() as d:
                    shutil.copyfile(path, Path(d) / path.name)
                    ms, loaded, prepared = setup(exe, d, True)
                    costs.append(dict(case=case["name"], round=n+1, host=k, setup_ms=ms,
                                      loaded=loaded, prepared=prepared, pack_bytes=path.stat().st_size))
    write(args.output / "coverage.csv", rows)
    write(args.output / "setup.csv", costs)


if __name__ == "__main__":
    main()
