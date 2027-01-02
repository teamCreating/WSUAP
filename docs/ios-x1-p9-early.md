# X1 P9 early replay on SwiftUI release IPAs

**P9 now matches most reusable integer blocks before decoding.** This removed per-instruction decoding on about 37% of startup translations and cut thread cycles on an all-hit short-block test by 18.03%. The independent release IPA comparison found no consistent startup gain. Versus the previous warm P9, paired first-submission time changed by -0.93% in Calculator and +0.34% in FileManager. Both intervals include zero. Keep P9 opt-in, with early matching enabled and exit templates disabled when P9 is requested.

[Comparison table](ios-x1-p9-early-table.csv) · [Paired estimates](ios-x1-p9-early-summary.csv) · [Original launches](ios-x1-p9-early-runs.csv) · [Load repeats](ios-x1-p9-early-replay.csv) · [Sensitivity estimates](ios-x1-p9-early-rechecked.csv) · [Phase counters](ios-x1-p9-early-coverage.csv) · [Setup samples](ios-x1-p9-early-setup.csv) · [Short-block test](ios-x1-p9-early-isolated.csv) · [Integration check](ios-x1-p9-early-confirmation.csv)

## Release IPA comparison

All times are medians in milliseconds. Lower is faster. This table uses the load sensitivity data, replacing complete high-load groups once. The CSV preserves the original medians and lists these values under `rechecked_`. **Off** and **prior** use the saved X1 executable from `06ffab2` with P9 disabled or trained. **Cold** uses a new, empty cache directory for each launch. **Early** is the selected configuration. **Both** adds the optional x64 exit template. Each warm run starts with a copy of its trained snapshot. Cold training has both switches enabled but no imported bodies to replay. P7, P8 and the other optional X1 experiments are disabled. The last two columns compare Early with prior P9 in matched groups, first using the original observations, then after the repeats. In the CSV, `early_only` corresponds to Early and `warm` to Both.

| App and window | Unicorn | WSM | X1 off | Prior P9 | Cold | Early | Both | vs prior, original | vs prior, rechecked |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator startup | 6,022.8 | 9,221.9 | 3,717.4 | 3,773.0 | 3,745.5 | 3,707.0 | 3,696.4 | -0.52% | -1.08% |
| Calculator first | 2,612.9 | 3,329.2 | 1,096.5 | 1,136.7 | 1,141.8 | 1,145.5 | 1,149.3 | -1.29% | +3.28% |
| Calculator repeat | 2,006.1 | 2,220.5 | 705.2 | 693.8 | 692.9 | 691.9 | 695.6 | +0.97% | -2.06% |
| Calculator whole | 11,178.4 | 15,804.1 | 5,873.7 | 5,976.0 | 5,947.8 | 5,977.9 | 5,896.1 | -1.24% | -1.66% |
| FileManager startup | 10,457.8 | 15,114.5 | 6,056.6 | 6,022.6 | 6,133.5 | 5,923.8 | 5,978.9 | -0.18% | -0.64% |
| FileManager first | 4,382.8 | 5,639.5 | 2,454.1 | 2,469.1 | 2,476.9 | 2,449.6 | 2,524.8 | +0.13% | -0.96% |
| FileManager repeat | 2,098.0 | 2,486.7 | 926.5 | 928.9 | 907.7 | 933.2 | 925.3 | -12.75% | -1.29% |
| FileManager whole | 19,207.6 | 26,453.3 | 10,599.8 | 10,988.5 | 10,845.0 | 10,432.7 | 10,652.5 | -2.89% | -1.91% |

The [release archives and input sequences](../iNT/tools/experiments/region/phase_cases.json) match the [previous cache study](ios-x1-p9.md). Calculator 1.1.1 (3) evaluates `7 + 5 =`, clears the result and repeats. FileManager 1.3.3 (27) opens Settings, goes back to My Files and reopens Settings. Both run offline at 390 × 844.

- **Startup** starts immediately before launcher creation and ends when the observer receives the first guest frame submission. This includes launcher staging, engine setup, pack loading and pipe scheduling. The measurement ends before physical presentation.
- **First** and **repeat** cover a complete action from the first touch down to the last matching submission. Multi-tap gaps count. The intervening reset is separate.
- **Whole** includes startup, both actions, the reset, final image and shutdown, including cache publication. Installing the IPA and copying a frozen input are outside the timers.

## Independent check of the final build

After selecting early matching alone, a [new comparison](ios-x1-p9-early-holdout.csv) trained fresh snapshots on the prior and final builds. Each app ran six paired rounds in balanced order with three launches of each configuration first. The two builds use the same clean host objects. The final engine includes an intervening P7 change with its switch disabled. The [independent estimates](ios-x1-p9-early-holdout-summary.csv) are kept separate from the earlier groups.

| App and window | Prior P9 ms | Final early ms | Paired change | Sign interval | Faster |
| --- | ---: | ---: | ---: | ---: | ---: |
| Calculator startup | 3,738.2 | 3,730.7 | -0.93% | -5.66% to +1.23% | 4/6 |
| Calculator first | 1,110.4 | 1,116.4 | -0.01% | -2.96% to +4.92% | 3/6 |
| Calculator repeat | 705.9 | 692.8 | -1.96% | -9.28% to +10.43% | 5/6 |
| Calculator whole | 5,943.1 | 5,920.9 | -0.25% | -4.03% to +1.77% | 3/6 |
| FileManager startup | 5,983.0 | 5,999.9 | +0.34% | -2.29% to +2.90% | 2/6 |
| FileManager first | 2,488.1 | 2,411.5 | -3.55% | -5.49% to +8.85% | 4/6 |
| FileManager repeat | 930.4 | 936.2 | -1.37% | -4.39% to +4.34% | 4/6 |
| FileManager whole | 10,685.1 | 10,623.4 | -0.49% | -3.70% to +2.78% | 4/6 |

All 24 launches and 168 expected submissions passed. Median system background was 8.66% with a peak of 13.12%. Peak other work on the selected core was 4.28%. Every launch stayed within the load limits. The earlier FileManager whole-time improvement of 1.91% shrank to 0.49% in the independent comparison. Every independent interval for startup, actions and whole time crosses zero. Paired host cycles changed by -0.18% and -0.53%. For further startup work, profile the remaining translations and SwiftUI work outside the compiler before adding more exit machinery.

## Changes to the compiler

1. The [frontend](../iNT/tools/experiments/region/lookup.inc) probes the trained PC index after A64 context initialization, instruction limits and the initial run-until check. It checks translation flags, page bounds, remaining stops, instrumentation and both local branch destinations. The [code TLB check](../iNT/tools/experiments/region/roadmap3.patch) accepts only a current unflagged hit backed by a full executable RAM page. One byte comparison checks every instruction of the candidate against the current mapping. A hit bypasses per-instruction fetch, decode and IR construction. It still reads the guest bytes.
2. A miss takes normal translation. Entries with nonzero branch type still pass through the current frontend's branch target identification checks and can use the late matcher. The existing build-keyed, authenticated snapshot format and integer eligibility rules stay in place. Code generation receives the actual matching record, avoiding a second index probe.
3. The [x64 backend](../iNT/tools/experiments/region/x1-prewarm.inc) emits the invariant reset instructions once per engine. It patches the current guest PC, local block and edge, and return trampoline for each reuse. An out-of-range displacement uses the ordinary emitter. Jump slots, poll and resume logic, instruction boundaries and invalidation still belong to the current engine. No live links are saved to disk.

`IUWP_X1_PREWARM` remains off by default. With P9 enabled, `IUWP_X1_EARLY` defaults to one. Set `IUWP_X1_EARLY=0` for the late matcher or `IUWP_X1_EXIT_TEMPLATE=1` to enable reset templates independently. Use `IUWP_X1_EARLY_REPORT=1` in separate diagnostic runs.

## Effects of the two changes

Each warm candidate launch uses a copy of the same frozen per-app pack. **L** runs the original late matcher inside the new binary. **E** enables only early matching. **R** enables both changes. The prior build (**9**) uses its own compatible training snapshot. **B** is the prior build with P9 off. **C**, **U** and **W** denote cold training, Unicorn and WSM. Each cell below shows the paired percentage change in the original study / load sensitivity check. Negative values favor the configuration to the left of “vs”.

| App and window | L vs 9 | E vs L | R vs E | R vs L | E vs B |
| --- | ---: | ---: | ---: | ---: | ---: |
| Calculator startup | +1.01% / -0.24% | -1.06% / -0.03% | -0.80% / +0.07% | -2.63% / -1.95% | -0.83% / +0.33% |
| Calculator first | +1.72% / -0.16% | -1.43% / +0.16% | +0.18% / +1.24% | -1.40% / +1.30% | -2.54% / +3.94% |
| Calculator repeat | +6.33% / -0.71% | -4.11% / -4.41% | -1.51% / -0.38% | -2.64% / -2.98% | +1.03% / -2.42% |
| Calculator whole | +1.22% / +0.19% | -0.56% / -0.18% | -0.97% / -1.15% | -2.81% / -0.89% | -0.41% / +0.76% |
| FileManager startup | +2.98% / -0.19% | -2.20% / -0.94% | +0.39% / +1.12% | +0.51% / +1.03% | -1.68% / -2.01% |
| FileManager first | +7.79% / +9.86% | -9.39% / -9.26% | -0.18% / +3.64% | -4.46% / -5.96% | -5.51% / -2.35% |
| FileManager repeat | +9.92% / +3.63% | -18.82% / -7.69% | +9.38% / -0.51% | -8.89% / -7.59% | -3.33% / +2.33% |
| FileManager whole | +6.97% / +2.55% | -5.67% / -3.87% | -0.11% / +2.81% | -1.72% / +0.39% | -1.66% / -2.14% |

Within the same binary, early matching alone reduced the paired first-submission estimate by 0.03% for Calculator and 0.94% for FileManager after the repeats. Adding templates changed those estimates by +0.07% and +1.12%. For FileManager, all six rechecked whole runs and job CPU times were higher with templates than with early matching alone. The paired changes were +2.81% (range +0.02% to +9.26%) and +2.33% (+0.62% to +9.52%). The original whole-time result was -0.11%. Given that sensitivity and the lack of a clear isolated template gain, the template is available for explicit testing only.

The original plan treated R as the primary candidate. Its paired change in startup vs prior P9 was -2.81% / -2.85% for Calculator and -0.86% / -0.54% for FileManager. All four intervals include zero. The E vs prior and E vs off contrasts were added after reviewing the switch comparisons. Their original and rechecked estimates are exploratory. Pairwise medians are computed independently and do not add up across columns.

## How much work moved before decoding

[Instrumented launches](../iNT/tools/experiments/region/p9_profile.py) used fresh copies of the same training packs after the main comparison and repeats. The table shows counts through first submission on E, the optional reset stub count on R and the cumulative translation timer for each path. Each diagnostic uses one process per application and configuration. Counters describe actual reuse. Differences between single instrumented timings are descriptive.

| App | Translations | Replays | Before decode | Guest words | R stubs | 9 ms | L ms | E ms | R ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator | 287,397 | 108,166 | 105,225 | 244,443 | 147,510 | 1,010.0 | 984.1 | 970.7 | 972.9 |
| FileManager | 375,422 | 146,488 | 142,368 | 325,441 | 194,700 | 1,314.4 | 1,327.7 | 1,381.6 | 1,323.0 |

By first submission, E matched **97.28% and 97.19% of replays** before decoding. The denominators for all translations are much larger. Early hits accounted for **36.61% and 37.92% of all translation events** in Calculator and FileManager. The similar replay counts across paths show that the gain is in work avoided on an existing hit. A translation event is neither a unique address nor an execution count. The diagnostics separate code generation attempts from completed translations because the backend can retry.

Median [cache setup](ios-x1-p9-early-setup.csv) in 12 fresh process pairs per app was 14.77 → 14.26 ms and 17.16 → 17.14 ms from prior P9 to the candidate. Candidate snapshots were 9,527,624 and 13,341,920 bytes. The setup timer wraps engine prewarming only. These costs are already inside the startup measurements.

## First traversal in isolation

The [short-block benchmark](../iNT/tools/experiments/region/bench_p9.py) uses 1,536 integer blocks on a 16 KiB page. Two direct branches and one conditional fall-through per group give 3,584 guest words and 2,048 potential reset stubs. Each of the 24 possible orders of the four switch combinations runs once on the same core. Every sample starts a fresh process, validates its final register and checks its counters and snapshot identity. Windows thread cycle counts cover only first translation and traversal. Cache opening, launcher time and screen drawing are outside this window.

| Configuration | Median thread cycles per block | Paired change vs late | Sign interval |
| --- | ---: | ---: | ---: |
| Late | 3,020.55 | — | — |
| Template only | 3,010.23 | -0.47% | -2.80% to +3.25% |
| Early only | 2,485.53 | -18.03% | -21.24% to -14.99% |
| Both | 2,484.09 | -16.72% | -19.48% to -14.82% |

Early only used fewer cycles than late in 24 of 24 matched rounds. Adding the template to early matching changed cycles by +0.17% (-3.91% to +4.46%, 12 of 24 faster). The 24-pair sign intervals have 97.73% nominal coverage under independence. This workload deliberately executes only eligible cache hits. It excludes most of the work of starting a SwiftUI app.

## Load and verification

The [runner](../iNT/tools/experiments/region/p9_runs.py) pins the process tree to logical CPU 4 and runs one launch at a time. It checks idle capacity in 300 ms intervals for at most six seconds before each timed launch. Original X1 groups use three five-way orders and their reverses, giving six observations per app and setting. Separate cold and external control groups use four runs per app and setting. Cross-group comparisons are descriptive. Each compiler trains once per app. The runner freezes and hashes the snapshots, so an earlier measured launch cannot train a later one.

Other work above 10% on the selected core or at least 20% system-wide flagged 28 of 84 original launches. The runner repeated all 58 launches in the affected 14 of 20 groups once in the same order, with the same binaries, inputs and frozen packs. Repeats replaced complete groups only in the sensitivity analysis. All 58 repeats remained within the limits. Median system background load was 17.6% initially and 8.28% on repeat. Peak other work on the selected core reached 6.98% and 5.57%, respectively.

| Early startup vs prior P9 | Faster | Sign interval | Quiet pairs | Quiet change | Omit one round |
| --- | ---: | ---: | ---: | ---: | ---: |
| Calculator original | 4/6 | -7.67% to +44.31% | 4/6 | -2.72% | -0.88% to -0.16% |
| Calculator rechecked | 4/6 | -6.33% to +5.20% | 6/6 | -1.08% | -1.28% to -0.88% |
| FileManager original | 3/6 | -6.62% to +7.52% | 2/6 | +0.50% | -2.73% to +2.43% |
| FileManager rechecked | 5/6 | -7.24% to +3.83% | 6/6 | -0.64% | -0.76% to -0.53% |

Quiet pairs require both launches below 20% system background, a difference of at most ten percentage points between them, and at most 10% other work on the selected core. A blank estimate means no pairs qualified.

[Analysis](../iNT/tools/experiments/region/p9_report.py) uses medians of paired log time ratios converted to percent. This can differ from dividing column medians. With six independent pairs the full observed range gives a 96.875% sign interval for the population median. Shared load and multiple comparisons limit inference. The full CSV also reports launch order, job CPU time, host cycles, and the range after omitting one complete round at a time.

All 142 main and repeat launches and 994 expected submissions passed the schedule, cache diagnostics, process result, frame count and final image checks. Only the final RGB image is compared. Each run retained the known saved-state permission warning and FileManager retained one font fallback warning.

The final build passed 1,524 differential cases, 18 standalone fixtures with P9 off, training and warm, and 45 Python tests. The [pack tests](../iNT/tools/experiments/region/pack_check.py) check all four early/template combinations with both edges of conditional branches, the default settings, poll and resume, changed bytes, PC collisions, corrupt snapshots and concurrent publication. Identical code under a stop within the block, an exit list, an instruction hook or revoked execute permission must yield zero early replays and preserve the expected result or fault. The previous P9 and P7–P9 reports regenerate byte for byte.

The available machine ran Windows 11 Pro x64 build 26300 with a Core Ultra 5 225H, Zig 0.14.1 and iOS 27.3 (24C69). Windows 10 was unavailable. All tests use Application Mode. All X1 builds were linked against the same clean host objects. External controls use the same runtime and host binaries as the [preceding comparison](ios-x1-p9.md).

| Timing host | SHA-256 prefix |
| --- | --- |
| [Unicorn 2.1.4](https://github.com/unicorn-engine/unicorn/releases/tag/2.1.4), iNT build | `2CAD442C575C2CC6` |
| [WSM Dynarmic fork f731984](https://github.com/yushu789/dynarmic/tree/f73198472ce627e58ede463caaacba3558f4741c), 35-bit page table | `D81037D80AA5A908`, DLL `8607C42B4BCDDECD` |
| Prior X1 at `06ffab2` | `C89263B9787F1A51` |
| Early P9 timing and diagnostics | `4F6758CE5D08B3CD` |

The timing binary was built from `06ffab2` plus this P9 work. An independent P7 change landed in `f9c12b4` during measurement. The earlier executable remained fixed for every main run and repeat. The final integrated build at SHA-256 prefix `FD45701F1409320B` includes the new P7 source with P7 disabled and defaults to E when P9 is requested. It is the binary used for the independent pairs. A separate [six-launch check](ios-x1-p9-early-confirmation.csv) exercised training, warm reuse and phase counters with no explicit early or template override. It recorded 105,209 and 142,403 early startup hits and no template emissions. Both scripts and final image hashes matched.

## Reproduction

The local [region guide](../iNT/tools/experiments/region/README.md) describes the switches. Enable P9 alone with `IUWP_X1_PREWARM=1` and `IUWP_REGION_CACHE` set to an existing, private, writable directory for that application. The first process trains the snapshot. Set `IUWP_X1_PACK_REPORT=1` to inspect the shutdown counters. Set `IUWP_X1_EARLY_REPORT=1` for extra counters outside timed measurements. Keep packs private to the local user. A new build trains its own snapshot.

Regenerate the comparison and load sensitivity tables in PowerShell 7 from the repository root.

```powershell
$tools = "iNT/tools/experiments/region"
$python = "iNT/.venv/Scripts/python.exe"
$out = ".local/p9-early-reproduction"
New-Item -ItemType Directory -Force -Path $out | Out-Null
& $python -B "$tools/p9_report.py" --early docs/ios-x1-p9-early-runs.csv --only Calculator FileManager `
    --recheck docs/ios-x1-p9-early-replay.csv --holdout docs/ios-x1-p9-early-holdout.csv `
    --output "$out/result"
& $python -B "$tools/p9_report.py" --confirm docs/ios-x1-p9-early-holdout.csv `
    --only Calculator FileManager --output "$out/check"
& $python -B -m unittest discover -s $tools
```

To repeat the design on a current build, use a saved X1 build from `06ffab2` for the prior and the [same authorized archives and runtime](ios-x1-phases.md). Set `$inputs` to the private IPA directory. Keep the standard iNT and WSM builds unchanged. Select an available logical processor on the local machine. Use a new study directory for each run.

```powershell
$prior = "iNT/build/x1-p9"
$candidate = "iNT/build/x1-p9-early"
$sysroot = (Get-Content "iNT/.cache/application-sysroot.txt" -Raw).Trim()
& "$tools/build.ps1" -Output $candidate
& $python -B "$tools/pack_check.py" "$candidate/check.exe"
& $python -B "$tools/bench_p9.py" "$candidate/check.exe" "$out/isolated.csv" --core 4
$base = @("--early", "--original", "$prior/iuwp.exe", "--candidate", "$candidate/iuwp.exe",
          "--unicorn", "iNT/build/iuwp.exe", "--wsm", "iNT/build/iuwp-dynarmic.exe",
          "--inputs", $inputs, "--sysroot", $sysroot, "--core", "4",
          "--only", "Calculator", "FileManager")
& $python -B "$tools/p9_runs.py" @base --output "$out/compare"
& $python -B "$tools/p9_report.py" --early "$out/compare/samples.csv" --verify-logs `
    --only Calculator FileManager --output "$out/result"
```

If the study has complete groups exceeding the load limits, run the sensitivity check with the exact original inputs.

```powershell
& $python -B "$tools/p9_runs.py" @base --recheck "$out/compare" --output "$out/repeat"
& $python -B "$tools/p9_report.py" --early "$out/compare/samples.csv" --verify-logs `
    --only Calculator FileManager --recheck "$out/repeat/samples.csv" --output "$out/result"
```

Capture separate phase and setup diagnostics after the timed work.

```powershell
$zig = "iNT/.venv/Lib/site-packages/ziglang/zig.exe"
foreach ($dir in @($prior, $candidate)) {
    & $zig cc -target x86_64-windows-gnu -O2 "-I$dir/include" "$tools/bench-roadmap3.c" `
        "$dir/unicorn.a" -lcrypt32 -lbcrypt -o "$dir/loops.exe"
}
& $python -B "$tools/p9_profile.py" --early --study "$out/compare" --inputs $inputs --sysroot $sysroot `
    --only Calculator FileManager --prior-bench "$prior/loops.exe" `
    --candidate-bench "$candidate/loops.exe" --output "$out/diagnostics"
```

Run an independent prior vs early-only confirmation with fresh training snapshots.

```powershell
& $python -B "$tools/p9_runs.py" @base --confirm --output "$out/holdout"
& $python -B "$tools/p9_report.py" "$out/holdout/samples.csv" --verify-logs --confirm `
    --only Calculator FileManager --output "$out/check"
```
