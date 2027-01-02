# SPDX-License-Identifier: GPL-3.0-only
"""Exercise sealed startup images and exact body matching across processes."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import subprocess
import tempfile

from phase_report import EARLY, PACK


def run(exe, folder, key, *, config=None, activity=None, **expected):
    env = dict(os.environ, IUWP_REGION_CACHE=str(folder))
    env.pop("IUWP_REGION_STATS", None)
    for k in ("EARLY", "EXIT_TEMPLATE", "EARLY_REPORT"):
        env.pop("IUWP_X1_" + k, None)
    if config is not None:
        env.update(IUWP_X1_EARLY=str(config[0]), IUWP_X1_EXIT_TEMPLATE=str(config[1]))
    if activity is not None:
        env["IUWP_X1_EARLY_REPORT"] = "1"
    res = subprocess.run([exe, key], capture_output=True, env=env, text=True, timeout=30)
    log = res.stderr.strip()
    if activity is not None:
        detail, _, log = log.partition("\n")
        counters = EARLY.fullmatch(detail)
        if not counters or tuple(map(int, counters.groups())) != activity:
            raise ValueError(f"{key}: expected {activity}, got {res.stderr}")
    match = PACK.fullmatch(log)
    if res.returncode or not match:
        raise ValueError(f"{key}: {res.stderr}")
    fields = "loaded hits reused added saved rejected prepared replayed".split()
    stats = dict(zip(fields, map(int, match.groups()), strict=True))
    if any(stats[k] != n for k, n in expected.items()):
        raise ValueError(f"{key}: expected {expected}, got {stats}")
    return stats


def check_expansion(exe, root):
    for name in ("many", "edges", "collision"):
        (root / name).mkdir()
    # An existing warm pack can learn a second, much larger working set.
    d = root / "many"
    run(exe, d, "p9-few", prepared=0, added=256, saved=1)
    run(exe, d, "p9-many", prepared=256, replayed=256, added=1280, saved=1)
    run(exe, d, "p9-many", prepared=1536, replayed=1536, added=0, saved=0)
    d = root / "edges"
    run(exe, d, "p9-edges", added=8, saved=1)
    run(exe, d, "p9-edges", prepared=8, replayed=8, activity=(8, 17, 0), saved=0)
    for early in (0, 1):
        for template in (0, 1):
            run(exe, d, "p9-edges", config=(early, template), prepared=8, replayed=8,
                activity=(8 * early, 17 * early, 15 * template), saved=0)
    for name in ("edges", "edges-poll", "edges-alt", "edges"):
        run(exe, d, "p9-" + name, prepared=8, replayed=2 if name == "edges-alt" else 8,
            saved=0, added=0)
    d = root / "collision"
    run(exe, d, "p9-collision", added=2, saved=1)
    run(exe, d, "p9-collision", prepared=2, replayed=2, saved=0)


def check(exe, root):
    # The dispatch fixture contains one X1 leaf and one integer body.
    run(exe, root, "pack", loaded=0, hits=0, added=2, saved=1)
    run(exe, root, "pack", loaded=2, hits=1, added=0, saved=0, prepared=1, replayed=1)
    run(exe, root, "pack-alt", loaded=2, hits=0, added=1, saved=1, replayed=1)
    run(exe, root, "pack", loaded=3, hits=1, saved=0)
    path, = root.glob("*.pack")
    saved = path.read_bytes()
    damaged = bytearray(saved)
    damaged[len(damaged)//2] ^= 1
    # Damage the protected key, nonce, tag and ciphertext independently.
    for pos in (4, 16, 32, len(saved) - 1):
        altered = bytearray(saved)
        altered[pos] ^= 1
        path.write_bytes(altered)
        run(exe, root, "pack", loaded=0, rejected=1, saved=1, replayed=0)
    for raw in (damaged, saved[:17], bytes(1024 * 1024)):
        path.write_bytes(raw)
        run(exe, root, "pack", loaded=0, rejected=1, saved=1)
        run(exe, root, "pack", hits=1, saved=0)
    path.write_bytes(damaged)
    with path.open("rb") as held:
        run(exe, root, "pack", rejected=1, saved=0)
        if held.read() != damaged:
            raise ValueError("Replaced a snapshot held without delete sharing")
    run(exe, root, "body", prepared=0, replayed=0, saved=1)
    run(exe, root, "body", prepared=1, replayed=1, saved=0)
    run(exe, root, "body-alt", prepared=1, replayed=0, saved=0)
    for guard in ("stop", "exits", "hook", "nx"):
        run(exe, root, "p9-guard-" + guard, prepared=1, replayed=0, saved=0, activity=(0, 0, 0))
    run(exe, root, "body", prepared=1, replayed=1, saved=0)
    with ThreadPoolExecutor(max_workers=4) as pool:
        for i in range(12):
            d = root / str(i)
            d.mkdir()
            results = list(pool.map(lambda _: run(exe, d, "body", rejected=0), range(4)))
            if not any(s["saved"] for s in results):
                raise ValueError("No snapshot publisher")
            run(exe, d, "body", prepared=1, replayed=1, saved=0)
    check_expansion(exe, root)
    if list(root.rglob("*.tmp")):
        raise ValueError("Leaked temporary snapshot")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("exe", type=Path)
    args = cli.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        check(args.exe, Path(folder))
    print("X1 startup growth, collisions, both branch edges, code changes, damage and publication passed")
