# SPDX-License-Identifier: GPL-3.0-only
"""Time pack load and preparation separately from guest code, in fresh processes."""
import argparse
import csv
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from phase_report import PACK
from roadmap3_runs import HERE, settings
from stage2_runs import Timing, digest


def run(exe, folder, enabled):
    env = {k: v for k, v in os.environ.items() if not k.startswith(("IUWP_X1_", "IUWP_REGION_"))}
    env.update(settings("9" if enabled else "B", "isolate"))
    if enabled:
        env["IUWP_REGION_CACHE"] = str(folder)
    result = subprocess.run([exe, "startup"], capture_output=True, env=env,
                            text=True, check=True, timeout=30)
    ms = float(result.stdout)
    if not 0 <= ms < 30000:
        raise ValueError("Invalid time")
    if enabled:
        match = PACK.fullmatch(result.stderr.strip())
        if not match:
            raise ValueError("Missing cache counters")
        loaded, hits, reused, added, saved, rejected, prepared, replayed = map(int, match.groups())
        if not (loaded >= prepared > 0) or any((hits, reused, added, saved, rejected, replayed)):
            raise ValueError("Expected prepared records and zero execution")
    else:
        if result.stderr:
            raise ValueError("Unexpected diagnostics for the off control")
        loaded = prepared = 0
    return ms, loaded, prepared


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("study", type=Path, help="complete local comparison directory")
    parser.add_argument("output", type=Path)
    parser.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    args = parser.parse_args()
    plan = json.loads((args.study / "plan.json").read_text(encoding="utf8"))
    stamps = json.loads((args.study / "snapshots.json").read_text(encoding="utf8"))
    Timing(plan["core"])  # inherit the comparison's processor affinity
    cases = json.loads(args.cases.read_text(encoding="utf8"))
    with args.output.open("x", encoding="utf8", newline="") as f:
        out = csv.writer(f, lineterminator="\n")
        out.writerow(["case", "round", "enabled", "setup_ms", "loaded", "prepared"])
        for i, case in enumerate(cases):
            pack, = (args.study / f"prime-{i}").glob("*.pack")
            if digest(pack) != stamps[case["bundle"]]:
                raise ValueError("The original snapshot changed")
            for n in range(12):
                for enabled in (n % 2, 1 - n % 2):
                    with tempfile.TemporaryDirectory() as folder:
                        if enabled:
                            shutil.copyfile(pack, Path(folder) / pack.name)
                        out.writerow([case["name"], n + 1, enabled, *run(args.exe, folder, enabled)])


if __name__ == "__main__":
    main()
