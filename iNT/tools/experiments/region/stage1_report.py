# SPDX-License-Identifier: GPL-3.0-only
"""Collect X1 counter snapshots and a separate Swift PC sample pass on the same actions."""
import argparse
from collections import Counter
import csv
import json
from pathlib import Path

from phase_report import intervals, parse
from profile_runs import HERE, record, switches, verify_inputs
from swift_samples import runtime_index, sample_rows

FIELDS = set("""blocks insns loop_insns loads stores atomics load_tlb store_tlb atomic_tlb
load_fast store_fast atomic_fast gpr_load gpr_store direct direct_reset indirect way0 way1
unlinked trace trace_insns trace_edges trace_tail trace_forward trace_dead trace_vector
trace_flags trace_poll lookup field_poll leaf_load leaf_store extra cas field collision
memory_exit lookup_slow auth_exit promoted""".split())


def snapshots(text):
    clean, readings = [], []
    for line in text.splitlines():
        if not line.startswith("iNTX1 "):
            clean.append(line)
            continue
        if not clean or not clean[-1].startswith("iNTPhase "):
            raise ValueError("Unexpected X1 snapshot")
        point = {}
        for item in line.split()[1:]:
            key, _, value = item.partition("=")
            if key in point or not value.isdecimal():
                raise ValueError("Invalid counter")
            point[key] = int(value)
        if point.keys() != FIELDS or (readings and any(point[k] < readings[-1][k] for k in FIELDS)):
            raise ValueError("Missing or decreasing counter")
        # A mistake at a single paint marker can disappear when totals
        # are aggregated over the whole action. Check every delta first.
        prior = readings[-1] if readings else Counter()
        for name in ("load", "store", "atomic"):
            total, tlb, fast = (point[name + s] - prior[name + s]
                                for s in ("s", "_tlb", "_fast"))
            if total < tlb + fast:
                raise ValueError(f"Excess {name} hits at marker {len(readings) + 1}")
        readings.append(point)
        clean.append("")
    marks, state, font = parse("\n".join(clean))
    if not readings or len(marks) != len(readings):
        raise ValueError("Expected a snapshot at every host marker")
    return marks, readings, state, font


def ratio(top, bottom):
    return f"{100 * top / bottom:.5f}" if bottom else ""


def derived(c, metrics):
    charged = c["insns"] + c["trace_tail"] + c["loop_insns"] + c["extra"]
    # Lookup owns the CMP and B. Its initial LDP is ordinary TCG. Include
    # only committed tails, with the original decoder handling auth exits.
    covered = c["trace_insns"] + 2 * c["lookup"] + c["extra"]
    hit = c["way0"] + c["way1"] - c["unlinked"]
    if not (charged and covered <= charged and c["direct_reset"] <= c["direct"] and
            0 <= hit <= c["way0"] + c["way1"] <= c["indirect"] and
            c["trace_edges"] + c["trace_poll"] <= c["trace"]):
        raise ValueError("Inconsistent region or dispatch counters")
    per_million = float(metrics["engine_ex_jit_ms"]) * 1e6 / charged
    out = dict(charged=charged, region_slots=covered, region_pct=ratio(covered, charged),
               reloads=c["gpr_load"] + c["leaf_load"], writebacks=c["gpr_store"] + c["leaf_store"],
               engine_ex_jit_ms_per_million=f"{per_million:.5f}",
               direct_link_pct=ratio(c["direct"] - c["direct_reset"], c["direct"]),
               indirect_link_pct=ratio(hit, c["indirect"]),
               trace_taken=c["trace"] - c["trace_edges"] - c["trace_poll"])
    probes = tlb = fast = 0
    for name in ("load", "store", "atomic"):
        total, found, window = (c[name + suffix] for suffix in ("s", "_tlb", "_fast"))
        if total < found + window:
            raise ValueError("Memory hit count exceeds probes")
        out[name + "_slow"] = total - found - window
        probes += total
        tlb += found
        fast += window
    out.update(tlb_pct=ratio(tlb, probes), window_of_misses_pct=ratio(fast, probes - tlb),
               slow_pct=ratio(probes - tlb - fast, probes))
    return out


def flow_rows(case, text):
    marks, data, state, font = snapshots(text)
    groups = dict(intervals(case, marks))
    downs = [i for i, m in enumerate(marks) if m.phase == "input"][::2]
    ends = [i for i, m in enumerate(marks) if m.phase == "submit"]
    n = len(case["action"])
    bounds = {"launch": (None, ends[0]), "first": (downs[0], ends[n]),
              "through_first": (None, ends[n]), "repeat": (downs[-n], ends[-1])}
    for phase, metrics in groups.items():
        start, end = bounds[phase]
        base = Counter() if start is None else data[start]
        counts = {k: value - base[k] for k, value in data[end].items()}
        yield dict(case=case["name"], phase=phase, state_warnings=state, font_warnings=font,
                   **metrics, **derived(counts, metrics), **counts)


def write(path, rows):
    with path.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def capture(args, cases, passes):
    verify_inputs(args.inputs, cases)
    args.directory.mkdir(parents=True, exist_ok=False)
    for mode in passes:
        args.markers_only = mode == "swift"
        setting = "IUWP_PROFILE_GUEST" if args.markers_only else "IUWP_X1_PROFILE"
        settings = {setting: "1", **switches("O" if args.defaults else "R")}
        for i, case in enumerate(cases):
            path = args.directory / f"{mode}-{i}.log"
            _, submits, _ = record(args, case, args.region, path, settings)
            print(mode, case["name"], submits, "frames verified", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="local log directory, created when --region is set")
    parser.add_argument("--sysroot", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True, help="CSV filename prefix")
    parser.add_argument("--cases", type=Path, default=HERE / "phase_cases.json")
    parser.add_argument("--launcher", type=Path, default=HERE.parents[1] / "ipa.py")
    parser.add_argument("--region", type=Path, help="record with this X1 host before analysis")
    parser.add_argument("--inputs", type=Path)
    parser.add_argument("--defaults", action="store_true",
                        help="collect only the counter control with both experimental paths off")
    args = parser.parse_args()
    cases = json.loads(args.cases.read_text(encoding="utf-8"))
    passes = ("flow",) if args.defaults else ("flow", "swift")
    if args.region:
        if not args.inputs:
            parser.error("Recording requires --inputs")
        capture(args, cases, passes)
    for name in passes:
        if name == "swift":
            index = runtime_index(args.sysroot)
        rows = []
        for i, case in enumerate(cases):
            path = args.directory / f"{name}-{i}.log"
            text = path.read_text(encoding="utf-8")
            rows.extend(flow_rows(case, text) if name == "flow" else sample_rows(case, text, index))
        if args.defaults and any(r["trace"] or r["load_fast"] or r["store_fast"] or
                                 r["atomic_fast"] for r in rows):
            raise ValueError("Unexpected fast path in defaults control")
        suffix = "defaults" if args.defaults else name
        write(Path(f"{args.output}-{suffix}.csv"), rows)


if __name__ == "__main__":
    main()
