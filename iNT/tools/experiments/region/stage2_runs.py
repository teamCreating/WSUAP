# SPDX-License-Identifier: GPL-3.0-only
"""Run adjacent X1 pairs and interleaved engine controls on one logical CPU."""
import argparse
import csv
import ctypes as ct
from ctypes import wintypes as wt
from datetime import datetime
import hashlib
import json
from pathlib import Path
import random
import subprocess
import time

from phase_report import intervals, parse
from profile_runs import HERE, record, switches, verify_inputs


def schedule(cases, blocks=6, controls=4, seed=73019):
    """One AB and one BA per app per block. Rotate the other engines."""
    if not (0 <= controls <= blocks and controls % 2 == 0 and blocks > 0):
        raise ValueError("Use a positive block count and an even subset for controls")
    rng = random.Random(seed)
    for block in range(1, blocks + 1):
        pairs = [(i, order) for i in range(len(cases)) for order in ("BR", "RB")]
        if (block * controls // blocks) != ((block - 1) * controls // blocks):
            turn = block * controls // blocks
            pairs.extend((i, "UW" if (turn + i) % 2 else "WU") for i in range(len(cases)))
        rng.shuffle(pairs)
        for i, order in pairs:
            yield block, cases[i], order


class Accounting(ct.Structure):
    _fields_ = [(n, ct.c_int64) for n in ("user", "kernel", "period_user", "period_kernel")]
    _fields_ += [(n, wt.DWORD) for n in ("faults", "processes", "active", "terminated")]


class Processor(ct.Structure):
    _fields_ = [(n, ct.c_int64) for n in ("idle", "kernel", "user", "dpc", "interrupt")]
    _fields_ += [("count", wt.DWORD)]


class Timing:
    """Time the launcher and its descendants with an anonymous Windows job."""

    def __init__(self, core):
        self.core = core
        self.os = k = ct.WinDLL("kernel32", use_last_error=True)
        self.nt = ct.WinDLL("ntdll")
        k.GetCurrentProcess.restype = k.CreateJobObjectW.restype = wt.HANDLE
        k.GetActiveProcessorCount.argtypes = [wt.WORD]
        self.count = k.GetActiveProcessorCount(0xffff)
        if not 0 <= core < self.count <= 64:
            raise ValueError("A single processor group and valid logical CPU are required")
        k.GetProcessAffinityMask.argtypes = [wt.HANDLE, ct.c_void_p, ct.c_void_p]
        k.SetProcessAffinityMask.argtypes = [wt.HANDLE, ct.c_size_t]
        k.AssignProcessToJobObject.argtypes = [wt.HANDLE, wt.HANDLE]
        k.QueryInformationJobObject.argtypes = [wt.HANDLE, ct.c_int, ct.c_void_p, wt.DWORD,
                                               ct.c_void_p]
        k.CloseHandle.argtypes = [wt.HANDLE]
        if not k.SetProcessAffinityMask(k.GetCurrentProcess(), 1 << core):
            raise ct.WinError(ct.get_last_error())

    def ticks(self):
        buf = (Processor * self.count)()
        returned = wt.DWORD()
        # SystemProcessorPerformanceInformation reports kernel time including idle.
        if self.nt.NtQuerySystemInformation(8, buf, ct.sizeof(buf), ct.byref(returned)) or (
                returned.value != ct.sizeof(buf)):
            raise RuntimeError("Cannot read CPU times")
        return [(x.kernel + x.user, x.kernel + x.user - x.idle) for x in buf]

    def communicate(self, job, launcher, cmd, timeout):
        return launcher.communicate(timeout=timeout)

    def __call__(self, cmd, *, env, capture_output, timeout):
        k = self.os
        job = k.CreateJobObjectW(None, None)
        if not job:
            raise ct.WinError(ct.get_last_error())
        try:
            start = self.ticks()
            self.started_ns = t = time.perf_counter_ns()
            with subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as p:
                try:
                    mask, system = ct.c_size_t(), ct.c_size_t()
                    if not k.AssignProcessToJobObject(job, int(p._handle)):
                        raise ct.WinError(ct.get_last_error())
                    if not k.GetProcessAffinityMask(int(p._handle), ct.byref(mask), ct.byref(system)):
                        raise ct.WinError(ct.get_last_error())
                    if mask.value != 1 << self.core:
                        raise RuntimeError("Launcher did not inherit affinity")
                    stdout, stderr = self.communicate(job, p, cmd, timeout)
                except BaseException:
                    k.TerminateJobObject(wt.HANDLE(job), 1)
                    p.kill()
                    raise
            self.elapsed = time.perf_counter_ns() - t
            end = self.ticks()
            a = Accounting()
            # Job exit accounting may lag the process handle becoming signaled.
            # Keep the wait outside the measured interval and bound it.
            deadline = time.monotonic() + 1
            while True:
                if not k.QueryInformationJobObject(job, 1, ct.byref(a), ct.sizeof(a), None):
                    raise ct.WinError(ct.get_last_error())
                if not a.active:
                    break
                if time.monotonic() >= deadline:
                    raise RuntimeError(f"Job still has {a.active} active processes")
                time.sleep(0.001)
            if a.processes < 2:
                raise RuntimeError(f"Incomplete launcher and host job ({a.processes} processes)")
            cpu = a.user + a.kernel
            dt = [e[0] - s[0] for s, e in zip(start, end)]
            busy = [e[1] - s[1] for s, e in zip(start, end)]
            self.stats = dict(core=self.core, processes=a.processes, cpu_ms=f"{cpu / 1e4:.4f}",
                              core_other_pct=f"{100 * (busy[self.core] - cpu) / dt[self.core]:.3f}",
                              system_other_pct=f"{100 * (sum(busy) - cpu) / sum(dt):.3f}")
            return subprocess.CompletedProcess(cmd, p.returncode, stdout, stderr)
        finally:
            k.CloseHandle(job)


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def run(args):
    cases = json.loads(args.cases.read_text(encoding="utf-8"))
    verify_inputs(args.inputs, cases)
    paths = dict(B=args.region, R=args.region, U=args.unicorn, W=args.wsm)
    if len({p.resolve(strict=True) for p in paths.values()}) != 3:
        raise ValueError("Use distinct engines")
    plan = list(schedule(cases, args.blocks, args.controls, args.seed))
    settings = {k: {**switches("O"), "IUWP_X1_STAGE2": str(int(k == "R"))} for k in paths}
    collect(args, cases, paths, plan, settings)


def collect(args, cases, paths, plan, settings, timer=Timing):
    """Run a predeclared sequence of small groups with unique labels in each group."""
    files = set(paths.values()) | {args.launcher, args.cases, args.wsm.with_name("iuwp_wsm.dll"),
                                   args.unicorn.parent / "Runtime" / "iUWPUIKit.dylib"}
    files.update(path.parent / "iuwp_phase3.dll" for path in paths.values()
                 if (path.parent / "iuwp_phase3.dll").exists())
    files.update(args.inputs / c["archive"] for c in cases)
    hashes = {p: digest(p) for p in files}
    args.output.mkdir(parents=True, exist_ok=False)
    observer = timer(args.core)
    args.markers_only = True
    if args.replay and not 1 <= args.replay[0] <= args.replay[1] <= len(plan):
        raise ValueError("Replay requires whole pairs within the original schedule")
    meta = dict(blocks=args.blocks, controls=args.controls, seed=args.seed, core=args.core,
                replay=args.replay, hashes={str(k): v for k, v in hashes.items()},
                settings=settings, hosts={k: str(p) for k, p in paths.items()}, timer=type(observer).__name__,
                groups=[(b, c["name"], order) for b, c, order in plan])
    (args.output / "plan.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
    with (args.output / "samples.csv").open("x", encoding="utf-8", newline="") as stream:
        writer = None
        for pair, (block, case, order) in enumerate(plan, 1):
            if args.replay and not args.replay[0] <= pair <= args.replay[1]:
                continue
            for key in order:
                log = args.output / f"{pair}-{key}.log"
                when = datetime.now().astimezone().isoformat(timespec="seconds")
                _, frames, rgb = record(args, case, paths[key], log, settings[key], run=observer)
                marks, state, font = parse(log.read_text(encoding="utf-8"), True,
                                           allow_pack="pack_loaded" in observer.stats)
                durations = dict(intervals(case, marks, True, True))
                row = dict(pair=pair, block=block, case=case["name"], order=order, host=key,
                           started=when, whole=f"{observer.elapsed / 1e6:.4f}", **durations,
                           **observer.stats, frames=frames, rgb=rgb, state=state, font=font)
                if not writer:
                    writer = csv.DictWriter(stream, fieldnames=list(row), lineterminator="\n")
                    writer.writeheader()
                writer.writerow(row)
                stream.flush()
                print(pair, case["name"], key, row["whole"], row["repeat"],
                      row["cpu_ms"], row["system_other_pct"], flush=True)
    if any(digest(p) != v for p, v in hashes.items()):
        raise RuntimeError("An executable or input changed during timing")


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    for field in ("region", "unicorn", "wsm", "sysroot", "inputs", "output"):
        cli.add_argument("--" + field, required=True, type=Path)
    cli.add_argument("--launcher", type=Path, default=HERE.parents[1] / "ipa.py")
    cli.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    cli.add_argument("--core", type=int, required=True)
    cli.add_argument("--blocks", type=int, default=6)
    cli.add_argument("--controls", type=int, default=4)
    cli.add_argument("--seed", type=int, default=73019)
    cli.add_argument("--replay", nargs=2, type=int, metavar=("FIRST", "LAST"),
                     help="repeat an inclusive interval of pairs in a separate output directory")
    run(cli.parse_args())


if __name__ == "__main__":
    main()
