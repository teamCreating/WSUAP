# X1 P9 coverage on SwiftUI release IPAs

This study covers the cache at `06ffab2`. The [next study](ios-x1-p9-early.md) measures lookup before decoding and reuse of x64 exit templates against that build.

Expanded P9 replayed a median of 123,953 bodies in Calculator and 177,534.5 in FileManager, up from 512 in both. During separate startup profiles, reused code covered 37.63% and 39.03% of first-frame translations. The timing study found no reliable first-frame improvement over the prior cache. Keep P9 opt-in.

[Comparison table](ios-x1-p9-table.csv) · [All paired estimates](ios-x1-p9-summary.csv) · [Raw runs](ios-x1-p9-runs.csv) · [Repeat runs](ios-x1-p9-replay.csv) · [Adjusted estimates](ios-x1-p9-rechecked.csv) · [Phase counters](ios-x1-p9-coverage.csv) · [Setup samples](ios-x1-p9-setup.csv)

## What changed

The [original P9 cache](ios-x1-roadmap3.md) held up to 512 integer bodies, each addressed by a single slot in a 16,384-entry section. It accepted a small set of integer operations followed by B or BL. File operations also covered region leaves.

- The [private cache](../iNT/tools/experiments/region/x1-cache.c) now uses an offset index with linear probing, space for 262,144 distinct PCs and an independent 20 MiB cap on the compact body stream. Up to 1,024 region leaves remain available. Each integer record holds only its guest words, instruction offsets, machine-code prefix and matching information. A pilot capped at 131,072 records filled in FileManager. The larger bound leaves room for later interactions. The engine reserves about 23 MiB for an enabled pack, in addition to transient I/O buffers.
- [Replay](../iNT/tools/experiments/region/x1-prewarm.inc) also accepts eligible integer flag updates, logical immediates, bitfield operations, and two direct edges ending in B.cond, CBZ/CBNZ or TBZ/TBNZ. A record holds at most 16 guest instructions and 255 prefix bytes. Empty prefixes are excluded. Loads, stores, arbitrary helpers, indirect edges, watched regions, instrumentation that changes the block and local address-dependent prefixes fall back to the existing compiler.
- Every hit still requires the current PC, mode, flags, word count, exact instructions and compatible local control flow. X1 regenerates the current poll, resume point, aligned jump sites, PC updates, exits and instruction metadata. Conditional prefixes exclude the final branch displacement. The ordinary invalidation mechanism owns the reconstructed block. Two different PCs that start in the same bucket can both be reused. A code change at the same PC falls back to translation. The first recorded version of that PC remains in the pack.
- The cache file is specific to the build and host instruction set. Windows DPAPI protects a fresh, random key for each publication. Windows CNG encrypts and authenticates the full snapshot with AES-GCM. The reader checks the size, authentication, version, record boundaries and offsets before using any body. Only the trusted local user should be able to write to the cache directory. Keep snapshots out of guest data and version control. A failed import is a cache miss.
- Newly discovered PCs become available to a subsequent process. A new leaf, first training or growth of at least 1% in body count triggers a write. Smaller additions are discarded to avoid publishing a whole file for a handful of new PCs. Concurrent writers publish complete snapshots atomically and do not merge their discoveries. The last successful writer wins.

These changes are confined to the opt-in x64 Application Mode compiler. The separate native section used for System Mode is unchanged.

## Actual coverage

The original and expanded snapshots were trained independently, once per application. Calculator prepared 124,216 integer prefixes and FileManager prepared 177,590. Across six warm runs per app, actual reuse ranged from 123,927 to 124,156 and 177,511 to 177,540 respectively. All twelve warm runs used their snapshots without a rewrite.

| Application | Original whole replays | New whole replays | Multiple | New first-frame replays | First-frame translations | Coverage | Conditional replays at first frame |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator | 512 | 123,953.0 | 242.1× | 108,141 | 287,361 | 37.63% | 39,330 |
| FileManager | 512 | 177,534.5 | 346.7× | 146,513 | 375,413 | 39.03% | 48,197 |

The whole counts are medians of the six timed warm launches per application. The first-frame columns come from a separate profiled launch using the identical snapshot and the same process for numerator and denominator. The counters start with engine translation and stop at the first submitted guest frame. They count translation events, including any repeats after invalidation. A replay still incurs fetch, decode, matching and local exit generation. Coverage measures translations. CPU cost and execution frequency vary across blocks.

| Application | Original file (MiB) | New file (MiB) | Original setup (ms) | New setup (ms) | Original translation to first frame (ms) | New translation to first frame (ms) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator | 0.30 | 9.09 | 19.82 | 13.35 | 999.49 | 1,002.22 |
| FileManager | 0.30 | 12.73 | 20.05 | 17.45 | 1,316.06 | 1,327.32 |

Setup is the median of 12 alternating fresh-process pairs per app timing only `iuwp_enable_identity_ram`. Both use their own trained snapshot. Translation time is a cumulative host counter in a separate instrumented launch per host and app. This diagnostic is descriptive. The paired end-to-end study below determines whether the change helps startup.

## Paired release IPA timing

All wall times are medians in ms. Lower is faster. **Off** is the candidate with P9 disabled. **Prior** runs the previous P9 on a trained pack. **Cold** runs the expanded P9 with an empty directory. **Warm** starts a fresh process with the expanded snapshot. P7, P8 and other experimental switches are disabled throughout. The two external control medians have only two samples per application.

| Application and metric | Unicorn | Off | Prior | Cold | Warm | WSM | Warm vs prior | 96.88% interval | Warm vs off |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | 11,113.0 | 5,837.2 | 5,802.0 | 5,866.5 | 6,011.3 | 15,504.0 | +3.22% | -1.67% to +17.06% | +1.18% |
| Calculator startup | 6,011.7 | 3,689.9 | 3,668.5 | 3,689.1 | 3,800.2 | 9,271.3 | +2.66% | -1.25% to +17.69% | +0.99% |
| Calculator first | 2,564.4 | 1,127.5 | 1,087.4 | 1,117.8 | 1,132.4 | 3,209.0 | +2.52% | -0.34% to +18.40% | -0.13% |
| Calculator repeat | 2,054.5 | 697.0 | 695.5 | 693.3 | 689.9 | 2,099.7 | -0.71% | -7.05% to +10.05% | -1.00% |
| FileManager whole | 18,867.6 | 10,611.3 | 10,384.1 | 10,671.2 | 10,547.1 | 26,668.5 | +1.54% | -12.43% to +3.31% | -1.69% |
| FileManager startup | 10,307.4 | 6,078.2 | 5,922.3 | 6,050.3 | 6,024.6 | 15,284.4 | +0.94% | -6.30% to +3.68% | -2.36% |
| FileManager first | 4,268.8 | 2,369.2 | 2,406.5 | 2,448.6 | 2,406.7 | 5,756.1 | -0.13% | -9.98% to +4.49% | +1.84% |
| FileManager repeat | 2,053.7 | 926.9 | 893.0 | 925.3 | 926.8 | 2,423.3 | +3.66% | -32.89% to +10.20% | -1.86% |

- [Calculator and FileManager](../iNT/tools/experiments/region/phase_cases.json) are the same release IPAs and scripts as the preceding study. Calculator evaluates `7 + 5 =`, clears the result and repeats. FileManager visits Settings, returns to My Files and reopens Settings.
- **Startup** measures launcher creation through observation of the first guest frame submission. It includes engine and cache initialization, staging and pipe scheduling. The screen presentation itself falls outside this window. **Whole** continues through interactions, the final image and shutdown, including any snapshot write. Copying a frozen input and installing the IPA are outside both timers.
- **First** and **repeat** span the first touch down through the final submission for each action, including gaps between taps and excluding the reset. The CSV also records Windows job CPU time and host process cycles.
- Paired changes use the median of matched log time ratios, converted to percent. Ratios of unpaired column medians can differ. The sign interval for six pairs covers the full range, assuming independent pairs. Correlation, multiple metrics and load variation limit inference.

## Load sensitivity and validation

The [runner](../iNT/tools/experiments/region/p9_runs.py) pins the launch tree to logical CPU 4 and uses three four-way orders and their reverses. Every pair of X1 configurations appears in both orders equally often. Snapshot hashes, executable hashes, application archives, affinity and exit results were checked. All timing runs were sequential. Compilations and profiling were run separately.

The original 56 launches averaged 9.72% competing system use. One FileManager off run reached 37.34% and one Calculator warm run reached 20.73%. The repeat rule selected all groups where any member had at least 20% other system use or above 10% competing core use. Eight launches repeated the two groups with identical binaries, frozen snapshots and order. The repeat averaged 8.02% competing system use, peaking at 12.45%. The [analysis](../iNT/tools/experiments/region/p9_report.py) replaces whole groups only in the sensitivity estimate. The primary results retain every original sample.

| Application and metric | Original vs prior | Repeat vs prior | Repeat interval | Repeat vs off | Repeat interval |
| --- | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | +3.22% | +1.12% | -1.67% to +6.46% | +1.04% | -0.56% to +3.62% |
| Calculator startup | +2.66% | +0.04% | -1.25% to +9.28% | +0.64% | -0.29% to +4.93% |
| Calculator first | +2.52% | +1.37% | -0.83% to +5.15% | +0.44% | -5.50% to +3.57% |
| Calculator repeat | -0.71% | -0.71% | -7.05% to +7.65% | -1.00% | -6.64% to +13.35% |
| FileManager whole | +1.54% | -0.11% | -12.43% to +3.04% | -1.69% | -7.58% to +4.54% |
| FileManager startup | +0.94% | +0.13% | -6.30% to +2.20% | -2.36% | -10.52% to +3.94% |
| FileManager first | -0.13% | +1.79% | -9.98% to +4.49% | +1.84% | -8.48% to +2.71% |
| FileManager repeat | +3.66% | -0.23% | -32.89% to +10.04% | -0.12% | -5.99% to +10.39% |

After repeating the two groups, the estimated startup changes versus prior P9 were +0.04% for Calculator and +0.13% for FileManager. All reported startup intervals include zero. Cold training changed total time versus off by +1.16% and +0.86% in the sensitivity analysis. The larger cache opened faster than its predecessor in the setup benchmark. In the diagnostic runs, time spent in translation through first submission changed little. These results do not isolate the cost of each step within translation.

All 64 measured launches and 448 expected submissions passed the scripted action, process status, output size and final RGB checks. The verification compares only the last image. Both apps retained one saved-state permission warning per run and FileManager also retained one font fallback warning. The 41 Python tests passed. The [cache fixtures](../iNT/tools/experiments/region/pack_check.py) exercised growth from 256 to 1,536 bodies, two colliding PCs, taken and untaken branches, poll and resume, code changes, key and data corruption, locked images and concurrent publication.

The study used offline Application Mode on the available Windows 11 Pro x64 build 26300 host with an Intel Core Ultra 5 225H, Zig 0.14.1 and iOS 27.3 (24C69). Windows 10 was unavailable. The prior and candidate used the same clean host objects. The external binaries match the [preceding study](ios-x1-roadmap3.md).

| Host | SHA-256 prefix |
| --- | --- |
| [Unicorn 2.1.4](https://github.com/unicorn-engine/unicorn/releases/tag/2.1.4) | `2CAD442C575C2CC6` |
| [WSM Dynarmic fork f731984](https://github.com/yushu789/dynarmic/tree/f73198472ce627e58ede463caaacba3558f4741c) | `D81037D80AA5A908`, DLL `8607C42B4BCDDECD` |
| Prior X1 at `95b3f03` | `4FB14D06E8141033` |
| Expanded P9 timing and profiles | `F6849E187E79679B` |
| Final X1 after diagnostic counter correction | `C89263B9787F1A51` |

The final change to the compiler increments the existing folded-branch site counter when a cached Jcc is installed. A branch-link assertion exposed the omitted diagnostic in the timing build. The generated guest code and replay counter are unchanged. The timing table has not been rerun on the corrected build. The corrected build passed all 1,524 differential cases and 18 standalone engine fixtures with the cache off, training and warm.

A [separate final-build confirmation](ios-x1-p9-confirmation.csv) used six fresh launches, one training, one ordinary warm and one instrumented warm run per app. All final image hashes and submission counts matched. Ordinary warm launches reused 124,031 and 177,500 bodies. The profiled launches reused 108,040 of 287,373 translations (37.60%) for Calculator and 146,484 of 375,367 (39.02%) for FileManager by first submission. Both the timing and final builds matched completed translation counts at startup. FileManager recorded one more code-generation attempt than completed translations after startup. Backend retries can cause this difference. The exact reason for that one event was not instrumented. The CSV distinguishes the two counters.

## Reproduction

The local [region guide](../iNT/tools/experiments/region/README.md) describes the switches. Enable P9 alone with `IUWP_X1_PREWARM=1` and `IUWP_REGION_CACHE` set to an existing, private, writable directory for that application. The first process trains the snapshot. Set `IUWP_X1_PACK_REPORT=1` to inspect the shutdown counters. The older snapshot is left untouched.

Regenerate the comparison and load sensitivity tables in PowerShell 7 from the repository root.

```powershell
$tools = "iNT/tools/experiments/region"
$python = "iNT/.venv/Scripts/python.exe"
$out = ".local/p9-reproduction"
New-Item -ItemType Directory -Force -Path $out | Out-Null
& $python -B "$tools/p9_report.py" docs/ios-x1-p9-runs.csv --only Calculator FileManager `
    --recheck docs/ios-x1-p9-replay.csv --output "$out/result"
& $python -B -m unittest discover -s $tools
```

For fresh measurements use a saved X1 build from `95b3f03` for the prior and the [same authorized archives and runtime](ios-x1-phases.md). Set `$inputs` to the private IPA directory. Keep the standard iNT and WSM builds unchanged. Select an available logical processor on the local machine. Use a new study directory for each run.

```powershell
$prior = "iNT/build/x1-roadmap3"
$candidate = "iNT/build/x1-p9"
$sysroot = (Get-Content "iNT/.cache/application-sysroot.txt" -Raw).Trim()
& "$tools/build.ps1" -Output $candidate
$base = @("--original", "$prior/iuwp.exe", "--candidate", "$candidate/iuwp.exe",
          "--unicorn", "iNT/build/iuwp.exe", "--wsm", "iNT/build/iuwp-dynarmic.exe",
          "--inputs", $inputs, "--sysroot", $sysroot, "--core", "4",
          "--only", "Calculator", "FileManager")
& $python -B "$tools/p9_runs.py" @base --output "$out/compare"
& $python -B "$tools/p9_report.py" "$out/compare/samples.csv" --verify-logs `
    --only Calculator FileManager --output "$out/result"
```

If the study has complete groups exceeding the load limits, run the sensitivity check with the exact original inputs.

```powershell
& $python -B "$tools/p9_runs.py" @base --recheck "$out/compare" --output "$out/repeat"
& $python -B "$tools/p9_report.py" "$out/compare/samples.csv" --verify-logs `
    --only Calculator FileManager --recheck "$out/repeat/samples.csv" --output "$out/result"
```

Capture separate phase and setup diagnostics after the timed work.

```powershell
$zig = "iNT/.venv/Lib/site-packages/ziglang/zig.exe"
foreach ($dir in @($prior, $candidate)) {
    & $zig cc -target x86_64-windows-gnu -O2 "-I$dir/include" "$tools/bench-roadmap3.c" `
        "$dir/unicorn.a" -lcrypt32 -lbcrypt -o "$dir/loops.exe"
}
& $python -B "$tools/p9_profile.py" --study "$out/compare" --inputs $inputs --sysroot $sysroot `
    --only Calculator FileManager --prior-bench "$prior/loops.exe" `
    --candidate-bench "$candidate/loops.exe" --output "$out/diagnostics"
```
