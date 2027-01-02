# SPDX-License-Identifier: GPL-3.0-only
"""Record P0 phase counters on a fresh launch and two instances of an action."""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from time import perf_counter_ns

from PIL import Image

HERE = Path(__file__).resolve().parent
ORDERS = ("URW", "RWU", "WUR")
WITH_BASELINE = ("UBWR", "BRUW", "RWBU", "WURB")
MATRIX = {"O": (0, 0), "F": (1, 0), "A": (0, 1), "R": (1, 1)}


def switches(key):
    fast, regs = MATRIX[key]
    return {"IUWP_X1_FASTMEM": str(fast), "IUWP_X1_REGISTERS": str(regs)}


def orders(markers_only, baseline=False, memory_pair=False, matrix=False):
    if matrix:
        if not markers_only or baseline or memory_pair:
            raise ValueError("The X1 matrix requires a single host and guest markers")
        return tuple(row.translate(str.maketrans("UBWR", "OFAR")) for row in WITH_BASELINE)
    if memory_pair:
        if baseline or not markers_only:
            raise ValueError("The memory pair requires guest markers and exactly two hosts")
        return ("MR", "RM", "RM", "MR")
    schedule = WITH_BASELINE if baseline else ORDERS
    return tuple(row[::-1] for row in schedule) if markers_only else schedule


def verify_inputs(inputs, cases):
    for case in cases:
        with (inputs / case["archive"]).open("rb") as stream:
            if "sha256" in case and hashlib.file_digest(stream, "sha256").hexdigest() != case["sha256"]:
                raise ValueError(f"Unexpected archive digest for {case['name']}")


def record(args, case, host, target, settings=None, run=subprocess.run):
    env = os.environ.copy()
    for key in ("IUWP_PROFILE_FRAMES", "IUWP_PROFILE_TRANSLATION", "IUWP_PROFILE_DISPATCH",
                "IUWP_PROFILE_GUEST", "IUWP_REGION_CACHE", "IUWP_REGION_STATS",
                "IUWP_X1_PROFILE", "IUWP_X1_FASTMEM", "IUWP_X1_REGISTERS",
                "IUWP_X1_WINDOW_FIRST", "IUWP_X1_STAGE2", "IUWP_X1_HOT",
                "IUWP_X1_ARC", "IUWP_X1_PIC", "IUWP_X1_METADATA", "IUWP_X1_STAGE3",
                "IUWP_X1_CARRY", "IUWP_X1_ARC_LINK", "IUWP_X1_DISPATCH",
                "IUWP_X1_ROADMAP3", "IUWP_X1_COPY", "IUWP_X1_POLL", "IUWP_X1_PREWARM",
                "IUWP_X1_PACK_REPORT", "IUWP_X1_EARLY", "IUWP_X1_EXIT_TEMPLATE",
                "IUWP_X1_EARLY_REPORT", "IUWP_DYLD_PREWARM", "IUWP_DYLD_RECORD"):
        env.pop(key, None)
    if args.markers_only:
        env.pop("IUWP_PROFILE_PHASES", None)
    else:
        env["IUWP_PROFILE_PHASES"] = "1"
    if settings:
        env.update(settings)
    with tempfile.TemporaryDirectory() as folder:
        cli = [sys.executable, "-B", args.launcher, "--library", Path(folder) / "apps"]
        ipa = args.inputs / case["archive"]
        install = subprocess.run([*cli, "install", "--expected-id", case["bundle"], ipa],
                                 capture_output=True, check=True, timeout=90)
        if install.stdout.decode().strip() != case["bundle"]:
            raise ValueError("Unexpected installed bundle")
        bmp = Path(folder) / "last.bmp"
        cmd = [*cli, "run", "--host", host, "--network", "off", "--timeout-ms", "120000",
               "--instruction-limit", "10000000000", "--uikit", "--sysroot", args.sysroot,
               "--no-notifyd", "--no-pasteboard", "--display", case["display"], "--frame", bmp,
               "--guest-env", "IUWP_FRAME_TIMING=1"]
        taps = case["action"] + case["reset"] + case["action"]
        for tap in taps:
            cmd += ["--tap", tap]
        start = perf_counter_ns()
        result = run([*cmd, case["bundle"]], env=env, capture_output=True, timeout=150)
        elapsed = perf_counter_ns() - start
        target.write_bytes(result.stderr)
        if result.returncode or result.stdout != case["stdout"].encode():
            raise RuntimeError(f"Unexpected exit or stdout, see {target}")
        with Image.open(bmp) as frame:
            digest = hashlib.sha256(frame.convert("RGB").tobytes()).hexdigest()
            if frame.size != tuple(map(int, case["display"].split("x"))) or digest != case["rgb"]:
                # The temporary library is removed on exit. Retain a mismatch
                # beside the private log so a failing run can be diagnosed.
                if getattr(args, "keep_mismatch", False):
                    shutil.copyfile(bmp, target.with_suffix(".mismatch.bmp"))
                raise ValueError(f"Unexpected final pixels {digest}, see {target}")
        if args.markers_only:
            count = sum(line.startswith(b"iUWPFrame ") and line.endswith(b" submit")
                        for line in result.stderr.splitlines())
        else:
            count = sum(line.startswith(b"iNTPhase submit ") for line in result.stderr.splitlines())
        if count != 1 + len(taps):
            raise ValueError(f"Expected a launch and one submission per tap, got {count}, see {target}")
        return elapsed, count, digest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("region", "sysroot", "inputs", "output"):
        parser.add_argument("--" + field, type=Path, required=True)
    parser.add_argument("--unicorn", type=Path)
    parser.add_argument("--wsm", type=Path)
    parser.add_argument("--launcher", type=Path, default=HERE.parents[1] / "ipa.py")
    parser.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    parser.add_argument("--baseline-region", type=Path,
                        help="measure B (previous X1, or the same build at defaults with --stage1)")
    parser.add_argument("--memory-only", type=Path,
                        help="pair a memory-only control M with R using --markers-only")
    parser.add_argument("--x1-matrix", action="store_true",
                        help="test Fastmem and cross-block allocation independently in one build")
    parser.add_argument("--stage1", action="store_true",
                        help="enable both experimental switches for R in a multi-engine run")
    parser.add_argument("--markers-only", action="store_true",
                        help="reverse host order and keep only the UIKit guest clock")
    args = parser.parse_args()
    if args.stage1 and (args.x1_matrix or args.memory_only):
        parser.error("--stage1 is only available for multi-engine runs")
    if args.x1_matrix:
        if not args.markers_only or args.unicorn or args.wsm or args.baseline_region or args.memory_only:
            parser.error("--x1-matrix requires --markers-only and only the --region host")
        paths = {"R": args.region}
    elif args.memory_only:
        if not args.markers_only or args.unicorn or args.wsm or args.baseline_region:
            parser.error("--memory-only requires --markers-only and --region as the only other host")
        paths = {"M": args.memory_only, "R": args.region}
    else:
        if not args.unicorn or not args.wsm:
            parser.error("provide --unicorn and --wsm for the multi-engine schedule")
        paths = {"U": args.unicorn, "R": args.region, "W": args.wsm}
        if args.baseline_region:
            paths["B"] = args.baseline_region
    hosts = {key: path.resolve(strict=True) for key, path in paths.items()}
    # A same-file B/R comparison is meaningful only with different settings.
    controls = hosts.copy()
    if args.stage1 and controls.get("B") == controls["R"]:
        del controls["B"]
    if len(set(controls.values())) != len(controls):
        parser.error("use distinct hosts")
    cases = json.loads(args.cases.read_text(encoding="utf-8"))
    verify_inputs(args.inputs, cases)
    args.output.mkdir(parents=True, exist_ok=True)
    with (args.output / "runs.csv").open("x", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["case", "round", "position", "host", "elapsed_ns", "submits", "rgb_sha256"])
        schedule = orders(args.markers_only, "B" in hosts, "M" in hosts, args.x1_matrix)
        for group, order in enumerate(schedule, 1):
            for index, case in enumerate(cases):
                for pos, key in enumerate(order, 1):
                    target = args.output / f"{index}-{group}-{key}.log"
                    enabled = args.x1_matrix or (args.stage1 and key == "R")
                    row = record(args, case, hosts["R" if args.x1_matrix else key], target,
                                 switches(key) if enabled else None)
                    writer.writerow([case["name"], group, pos, key, *row])
                    stream.flush()
                    print(case["name"], group, key, row[:2], flush=True)


if __name__ == "__main__":
    main()
