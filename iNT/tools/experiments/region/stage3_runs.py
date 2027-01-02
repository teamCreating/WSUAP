# SPDX-License-Identifier: GPL-3.0-only
"""Real IPA ablation and independent post-tuning comparison for X1 stage three."""
import argparse
import ctypes as ct
from ctypes import wintypes as wt
from itertools import permutations
import json
from pathlib import Path
import random
import time

from profile_runs import HERE, switches, verify_inputs
from stage2_runs import Timing, collect, schedule
from tuning_runs import selected

SEED = 310793
FEATURES = {"7": "CARRY", "8": "ARC_LINK", "9": "DISPATCH"}


class JobMembers(ct.Structure):
    _fields_ = [("assigned", wt.DWORD), ("count", wt.DWORD), ("pids", ct.c_size_t * 16)]


class CycleTiming(Timing):
    """Hold the exact engine process handle until exit. Never infer cycles from wall time."""
    def __init__(self, core):
        super().__init__(core)
        k = self.os
        k.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
        k.OpenProcess.restype = wt.HANDLE
        k.QueryFullProcessImageNameW.argtypes = [wt.HANDLE, wt.DWORD, wt.LPWSTR, ct.POINTER(wt.DWORD)]
        k.QueryProcessCycleTime.argtypes = [wt.HANDLE, ct.POINTER(ct.c_uint64)]

    def find_host(self, job, launcher, path, deadline):
        k = self.os
        members = JobMembers()
        name = ct.create_unicode_buffer(32768)
        while time.monotonic() < deadline and launcher.poll() is None:
            # JobObjectBasicProcessIdList
            if not k.QueryInformationJobObject(job, 3, ct.byref(members), ct.sizeof(members), None):
                raise ct.WinError(ct.get_last_error())
            for pid in members.pids[:members.count]:
                if pid == launcher.pid:
                    continue
                handle = k.OpenProcess(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
                if not handle:
                    continue
                size = wt.DWORD(len(name))
                if k.QueryFullProcessImageNameW(handle, 0, name, ct.byref(size)) and Path(name.value) == path:
                    return handle
                k.CloseHandle(handle)
            time.sleep(0.025)
        raise RuntimeError(f"Could not identify the benchmark process for {path.name}")

    def read_output(self, launcher, timeout):
        return launcher.communicate(timeout=timeout)

    def communicate(self, job, launcher, cmd, timeout):
        path = Path(cmd[cmd.index("--host") + 1]).resolve(strict=True)
        start = time.monotonic()
        handle = self.find_host(job, launcher, path, start + min(timeout, 5))
        try:
            output = self.read_output(launcher, timeout - (time.monotonic() - start))
            cycles = ct.c_uint64()
            if not self.os.QueryProcessCycleTime(handle, ct.byref(cycles)):
                raise ct.WinError(ct.get_last_error())
            if not cycles.value:
                raise RuntimeError("Missing host cycle measurement")
            self.cycles = cycles.value
            return output
        finally:
            self.os.CloseHandle(handle)

    def __call__(self, *args, **kwargs):
        result = super().__call__(*args, **kwargs)
        self.stats["host_cycles"] = self.cycles
        return result


def settings(label):
    """O and L run the prior executable with defaults or stage two respectively."""
    enabled = "789" if label == "R" else label
    return {**switches("O"), "IUWP_X1_STAGE2": str(int(label == "L")), "IUWP_X1_STAGE3": "0",
            **{"IUWP_X1_" + k: str(int(i in enabled)) for i, k in FEATURES.items()}}


def groups(cases, mode, seed=SEED):
    if mode == "confirm":
        # Replicate the dispatch-only result on a fresh AB/BA schedule.
        for block, case, order in schedule(cases, controls=0, seed=seed):
            yield block, case, order.replace("R", "9")
        return
    if mode not in ("isolate", "compare"):
        raise ValueError("Unknown schedule")
    rng = random.Random(seed)
    orders = ["".join(p) for p in permutations("OLR")]
    rng.shuffle(orders)
    for block in range(6):
        batch = []
        for i, case in enumerate(cases):
            reverse = (block + i) % 2
            if mode == "isolate":
                # Each feature is adjacent to a control using the same binary.
                for order in ("7B8", "9BR"):
                    batch.append((i, order[::-1] if reverse else order))
            else:
                # Every block has both O/R directions. Rotate the prior stage
                # two control through all positions in the first triple.
                trio = orders[(block + i) % 6]
                other = "ROB" if trio.index("O") < trio.index("R") else "BOR"
                batch.extend(((i, trio), (i, other)))
                if block in (0, 1, 4, 5):
                    batch.append((i, "WU" if reverse else "UW"))
        rng.shuffle(batch)
        for i, order in batch:
            yield block + 1, cases[i], order


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("mode", choices=("isolate", "compare", "confirm"))
    for field in ("original", "candidate", "unicorn", "wsm", "inputs", "sysroot", "output"):
        cli.add_argument("--" + field, required=True, type=Path)
    cli.add_argument("--core", type=int, required=True)
    cli.add_argument("--launcher", type=Path, default=HERE.parents[1] / "ipa.py")
    cli.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    cli.add_argument("--only", nargs="+")
    cli.add_argument("--seed", type=int, default=SEED)
    cli.add_argument("--cycles", action="store_true", help="also record Windows host process cycles")
    cli.add_argument("--repeat-blocks", type=int, choices=(2, 4),
                     help="repeat a complete balanced prefix of isolation blocks in a separate directory")
    args = cli.parse_args()
    args.keep_mismatch = True
    if args.repeat_blocks and args.mode != "isolate":
        cli.error("--repeat-blocks is only for the isolation sensitivity check")
    cases = selected(json.loads(args.cases.read_text(encoding="utf-8")), args.only)
    verify_inputs(args.inputs, cases)
    if len({p.resolve(strict=True) for p in (
            args.original, args.candidate, args.unicorn, args.wsm)}) != 4:
        cli.error("Specify four distinct hosts")
    plan = list(groups(cases, args.mode, args.seed))
    args.blocks, args.controls, args.replay = 6, 4 if args.mode == "compare" else 0, None
    if args.repeat_blocks:
        args.replay = (1, sum(b <= args.repeat_blocks for b, _, _ in plan))
    hosts = {"U": args.unicorn, "W": args.wsm, "O": args.original, "L": args.original}
    paths = {k: hosts.get(k, args.candidate) for k in sorted({k for _, _, order in plan for k in order})}
    collect(args, cases, paths, plan, {k: settings(k) for k in paths},
            CycleTiming if args.cycles else Timing)


if __name__ == "__main__":
    main()
