# X1 performance regression study on SwiftUI IPAs

**Keep P3–P6 opt-in.** Compared with the previous all-on build, the revised compiler reduced whole-run time by **3.04% on Calculator** and **1.50% on FileManager**. The first interaction improved on both applications. The repeated interaction intervals still span zero. Against the revised executable's own all-off control, whole-run changes were −0.85% and +0.04%, both inconclusive. The revision recovers a regression. Enabling all four paths by default still lacks a demonstrated benefit.

[Consolidated table](ios-x1-tuning-table.csv) · [All final launches](ios-x1-tuning-runs.csv) · [Paired estimates and sensitivity checks](ios-x1-tuning-summary.csv) · [Original per-switch samples](ios-x1-tuning-isolate-runs.csv) · [Per-switch estimates](ios-x1-tuning-isolate.csv)

## What changed on real applications

All time columns are medians in milliseconds. Smaller values are faster. **X1 off** in this table uses the revised executable with P3–P6 disabled. **Old** and **revised** enable all four. The percentage and interval compare the two enabled versions within each group. The [CSV](ios-x1-tuning-table.csv) includes the original off control and the revised build with P5 disabled.

| Application and window | Unicorn | X1 off | X1 old | X1 revised | WSM | Revised vs old | 96.14% interval | Faster |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | 11,061.31 | 5,981.60 | 6,080.67 | 5,863.34 | 15,583.80 | -3.04% | -4.21% to -1.52% | 12/12 |
| Calculator first | 2,573.12 | 1,160.41 | 1,183.70 | 1,135.58 | 3,233.32 | -2.37% | -5.17% to -1.14% | 10/12 |
| Calculator repeat | 1,993.87 | 699.33 | 697.27 | 694.34 | 2,196.07 | -0.41% | -1.61% to +1.43% | 7/12 |
| Calculator CPU | 10,804.69 | 5,695.31 | 5,820.31 | 5,710.94 | 15,062.50 | -1.62% | -3.69% to -0.55% | 10/12 |
| FileManager whole | 19,197.29 | 10,497.11 | 10,675.42 | 10,516.20 | 26,550.71 | -1.50% | -2.84% to -0.75% | 11/12 |
| FileManager first | 4,331.90 | 2,405.69 | 2,468.93 | 2,410.33 | 5,688.29 | -2.72% | -3.37% to -2.04% | 11/12 |
| FileManager repeat | 2,177.72 | 938.16 | 942.90 | 922.22 | 2,446.98 | -1.66% | -7.18% to +2.64% | 7/12 |
| FileManager CPU | 18,750.00 | 10,218.75 | 10,367.19 | 10,195.31 | 25,875.00 | -1.87% | -3.29% to -1.06% | 11/12 |
| TapLamp whole | 3,170.23 | 2,346.07 | 2,373.62 | 2,322.49 | 4,642.88 | -2.20% | -3.36% to -0.74% | 10/12 |
| TapLamp first | 76.31 | 68.07 | 70.36 | 69.32 | 108.73 | -1.44% | -4.22% to +3.85% | 7/12 |
| TapLamp repeat | 74.22 | 70.03 | 69.58 | 70.15 | 69.84 | +0.67% | -0.59% to +1.77% | 4/12 |
| TapLamp CPU | 2,976.56 | 2,117.19 | 2,156.25 | 2,101.56 | 4,429.69 | -4.24% | -5.80% to +2.22% | 8/12 |

- **Calculator 1.1.1 (3)** performs `7 + 5 =`, resets with AC and repeats the calculation. **FileManager 1.3.3 (27)** opens Settings, returns to My Files and opens Settings again. These are release IPAs using SwiftUI and UIKit. **TapLamp** is a UIKit control that toggles on, off and on. Its results are separate from the SwiftUI evidence. See the [input hashes, actions and reference images](../iNT/tools/experiments/region/phase_cases.json).
- **Whole** spans launcher creation to exit, including runtime staging, startup, reset, final output and shutdown. Each archive installation and external image comparison happens outside the timer. **First** and **repeat** run from the first touch down of the action to its last guest frame submission, including gaps between taps. Reset is excluded. These windows do not measure physical display latency.
- **CPU** sums user and kernel time across each Windows job, including its launcher and descendants. The counters are quantized. CPU time and elapsed time respond differently to waiting for the scheduler or storage. Both remain sensitive to frequency and shared cache effects.
- Each application has 12 original and 12 revised all-on runs, six runs per off control, six revised runs without P5, and four each for Unicorn and WSM. External-engine medians give context. Only the matched X1 runs estimate the effect of these changes. The two release IPAs cover specific interactions and cannot stand in for all SwiftUI workloads.

## Which switch caused the slowdown?

The first schedule used the original X1 binary throughout. Each cell is the median paired change in elapsed or CPU time. Positive values mean more time. The first four columns enable one switch from all-off. The last adds P5 to an already active P3, P4 and P6. There are six matched contrasts per cell.

| Original host | P3 vs B | P4 vs B | P5 vs B | P6 vs B | L vs N |
| --- | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | +1.72% | -0.78% | +1.72% | +0.02% | +0.58% |
| Calculator first | +2.72% | -0.44% | +5.66% | -0.57% | +0.80% |
| Calculator repeat | +2.25% | +0.86% | +0.63% | -0.10% | +4.55% |
| Calculator CPU | +1.51% | -0.94% | +1.24% | +1.55% | +0.54% |
| FileManager whole | +1.88% | -1.70% | -0.37% | -0.83% | +2.83% |
| FileManager first | +4.06% | -0.05% | +0.52% | +1.76% | +0.62% |
| FileManager repeat | +1.26% | -1.17% | -0.10% | -2.50% | -1.02% |
| FileManager CPU | +1.73% | -1.59% | -0.45% | -0.60% | +3.24% |

The strongest signal on **FileManager** came from adding P5 to the other three paths. All six runs took longer and all six used more CPU, with individual median intervals of **+0.11% to +5.52%** for wall time and **+0.43% to +5.34%** for CPU. P5 alone measured −0.37% for wall time with a range of −2.30% to +2.30%. The mix of indirect calls changes when other passes fuse returns. P3 alone raised median whole time on both applications. Its intervals cross zero, so the standalone contribution is uncertain. Neither P4 nor P6 alone showed a consistent whole-run penalty across both applications. The five contrasts cannot be added together or used to assign an exact share to each internal instruction.

All 96 launches met the lower-load criteria. Other activity ranged from 6.71% to 16.09% across the machine and 0.73% to 5.58% on the pinned CPU. This schedule followed the [previous combined test](ios-x1-stage2.md) and has separate controls. No timings were pooled across studies.

## How the revised compiler changes execution

| Path | Implementation and reason | Evidence outside the timed launches |
|---|---|---|
| [P3 hot edges](../iNT/tools/experiments/region/x1-tier.inc) | Check eligibility and translate the source code page once for both edges. Prefer repeated tests, known outcomes and multi-operation conditional tails. Leave plain returns and direct jumps linked. Previously a promoted return could lose two patchable jump slots and add a helper lookup. | Launch promotions dropped from 1,570 to 89 on Calculator and 1,896 to 120 on FileManager. Repeated branch eliminations remained close at 304,151 → 299,375 and 63,250 → 63,347. |
| [P4 reference updates](../iNT/tools/experiments/region/x1-x64.inc) | On an atomic update, store the observed word with MOV and branch on the equality result from CMPXCHG. Publish ARM equal flags on success. On failure compute observed minus saved to restore the ARM operand order. | Revised repeat actions executed 425,470 and 100,422 equal updates respectively. A separate success loop checks the common path. |
| [P5 target lookup](../iNT/tools/experiments/region/x1-target.inc) | Split send and return helpers and fold the source hash at translation. A wrong last-return prediction now goes to the CPU cache without trying three more ways. Sends retain four ways. Epoch, target, translation flags and invalidation checks still precede reuse. | Repeat return lookups fell from 720,868 to 457,004 and 438,119 to 131,276 across the full revision. This includes the effect of fewer P3 promotions. Revised message hits were 115,331/121,374 and 332,262/353,438. |
| [P6 metadata](../iNT/tools/experiments/region/x1-metadata.inc) | On a direct TLB miss, check the current address space's victim TLB for an exact plain read tag. Reuse the live mapping for one aligned load. Retain the normal retry on mismatches, access faults and polls. | Repeat memory retries fell from 20,263 and 13,142 to zero in these traces. The revised runs found 31,451 and 15,188 victim entries. FileManager still had one retry each at launch and during first interaction. |

[Original counters](ios-x1-stage2-flow.csv) · [Revised counters](ios-x1-tuning-flow.csv). These are separate diagnostic launches with profiling enabled. Counts can change between runs. A victim hit precedes the budget check and may still lead to a poll. Its count need not equal the number of previous retries. Each result pair above lists Calculator first.

### Mechanism checks

| Loop | Old cycles | Revised cycles | Paired change | Faster |
| --- | ---: | ---: | ---: | ---: |
| linked | 22.60 | 6.02 | -72.80% | 8/8 |
| arc | 34.83 | 31.89 | -8.69% | 8/8 |
| witness | 22.09 | 18.74 | -12.37% | 8/8 |
| adjacent | 13.81 | 13.58 | +0.01% | 4/8 |
| conflict | 191.38 | 16.83 | -91.16% | 8/8 |

The [fixture](../iNT/tools/experiments/region/bench-tuning.c) uses identical A64 inputs against the two all-on archives. A separate diagnostic engine runs 4,096 iterations with counters. The timed engine warms up for 4,096 iterations then executes 1,048,576 iterations with profiling disabled. Each row reports Windows thread cycles per iteration using eight rounds alternating the process order. The [raw file](ios-x1-tuning-loops.csv) includes both the diagnostic counts and the timed cycles. The original binary lacks the appended victim counter. Its zero in that column indicates no such path.

The linked loop used to promote a plain return and make 4,031 correct return predictions in the diagnostic pass. The revised loop retains the linked return and needs zero predictions. The conflict loop deliberately collides two TLB entries. The original path retried all 4,096 iterations, while the revision resolved 4,096 victim hits including one budget poll. The adjacent-page loop checks the ordinary hit path. These tests isolate mechanisms under synthetic conditions. They do not predict application speedups.

## Same-binary checks and load sensitivity

The following controls all use the revised executable. **Add P5** compares all-on against P3, P4 and P6 together, the same contrast that identified the old FileManager regression. **All vs off** and **without P5 vs off** compare to the revised default. Each comparison uses six pairs. Intervals across six pairs are necessarily wide.

| Revised executable only | Add P5 | P5 interval | All vs off | All interval | Without P5 vs off |
| --- | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | +1.72% | -5.31% to +2.92% | -0.85% | -4.67% to +1.89% | -1.48% |
| Calculator first | +4.39% | -10.75% to +8.12% | -0.53% | -4.88% to +8.04% | -2.54% |
| Calculator repeat | +0.27% | -13.22% to +4.77% | -1.07% | -14.56% to +4.16% | -1.09% |
| Calculator CPU | +2.23% | -6.49% to +5.68% | +1.37% | -4.51% to +3.37% | -0.69% |
| FileManager whole | -0.19% | -2.96% to +3.54% | +0.04% | -2.35% to +4.20% | +0.36% |
| FileManager first | +1.38% | -5.68% to +1.78% | +0.01% | -4.17% to +1.40% | -0.31% |
| FileManager repeat | -7.20% | -17.48% to +7.78% | -3.16% | -14.16% to +10.03% | +3.33% |
| FileManager CPU | -0.15% | -2.51% to +2.63% | -0.23% | -0.46% to +3.13% | +0.77% |
| TapLamp whole | +0.38% | -2.07% to +4.19% | -1.15% | -6.02% to +4.33% | -0.06% |
| TapLamp first | +0.11% | -11.98% to +4.63% | -1.90% | -35.29% to +11.67% | -0.14% |
| TapLamp repeat | -0.69% | -2.49% to +3.16% | +0.41% | -2.48% to +1.36% | +0.65% |
| TapLamp CPU | -0.36% | -0.75% to +0.75% | -0.37% | -4.20% to +2.27% | -0.37% |

On FileManager the estimate for adding P5 changed from +2.83% in the original stack to −0.19% in the revision. The revised interval still allows a slowdown. On Calculator, adding P5 costs an estimated +1.72% with an interval spanning zero. The corresponding old and new measurements came from separate schedules. The direct comparison of enabled builds in the first table gives stronger evidence for the combined revision. The individual optimizations share execution paths, so the data cannot establish which change earned each millisecond.

### Background activity and order

In the final series, other work used **0.45–8.39%** of the pinned CPU and **6.57–14.07%** of total system capacity. Every comparison qualified for both sensitivity subsets. No high-load contrast is available in this series. Both SwiftUI whole-run changes have the same sign in either order and across all six block averages. The repeated actions have more uncertainty. In the table R is the revised all-on build and L is the old all-on build.

| Revised vs old | R before L | L before R | Stable (n) | Lower load (n) | Six blocks | 96.88% interval |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | -3.19% | -1.84% | -3.04% (12) | -3.04% (12) | -2.46% | -5.01% to -1.52% |
| Calculator first | -3.76% | -1.94% | -2.37% (12) | -2.37% (12) | -2.61% | -4.78% to -1.42% |
| Calculator repeat | -0.97% | +0.59% | -0.41% (12) | -0.41% (12) | +0.10% | -4.50% to +1.24% |
| Calculator CPU | -2.56% | -1.07% | -1.62% (12) | -1.62% (12) | -1.80% | -6.04% to +0.13% |
| FileManager whole | -1.47% | -1.52% | -1.50% (12) | -1.50% (12) | -1.31% | -3.08% to -0.78% |
| FileManager first | -2.66% | -2.72% | -2.72% (12) | -2.72% (12) | -2.72% | -4.75% to -0.97% |
| FileManager repeat | -2.80% | -0.10% | -1.66% (12) | -1.66% (12) | -2.31% | -6.31% to +4.78% |
| FileManager CPU | -1.72% | -2.19% | -1.87% (12) | -1.87% (12) | -2.14% | -3.38% to -0.46% |
| TapLamp whole | -2.37% | -1.88% | -2.20% (12) | -2.20% (12) | -2.12% | -4.81% to +0.19% |
| TapLamp first | -3.15% | +0.05% | -1.44% (12) | -1.44% (12) | -2.73% | -6.05% to +9.47% |
| TapLamp repeat | +0.30% | +1.33% | +0.67% (12) | +0.67% (12) | +0.82% | -1.23% to +2.37% |
| TapLamp CPU | -1.07% | -4.29% | -4.24% (12) | -4.24% (12) | -3.38% | -5.03% to +2.60% |

- The runner pins the launcher and children to logical CPU 4, checks the inherited affinity and records a Windows job for each run. Busy time minus job CPU time estimates competing activity for the selected CPU and for the whole system. Small negative residuals are retained. All timed launches run serially. Builds, loop tests and profiled runs are outside both timing schedules. Existing background workloads remained in place. The OS file cache can stay warm.
- The original study labels are **B** for off, **3/4/5/6** for a single option, **N** for all except P5 and **L** for all. The isolation schedule shuffles `3B4`, `5B6` and `NL` groups and reverses them in alternate blocks. Each single option has an adjacent off run. Two options share each off measurement. The final schedule adds **D** for revised off, **Q** for revised without P5 and **R** for revised all. Each application runs all six permutations of `BLR` across six blocks. Each block also contains `DLRQ` or `QRLD` with the opposite L/R order. The R/Q comparison is always adjacent. Four blocks include **U** and **W** in balanced order. Both schedules use shuffle seed `84593`. The local plan records hashes, settings and groups before timing.
- Within each group compute `log(tested / reference)`. The reported change is `100 × (exp(median) − 1)`. Ratios of column medians can differ from the paired change, even in sign. For 12 pairs the third and tenth sorted log ratios give a central 96.14% distribution-free median interval assuming independence. The minimum and maximum give 96.88% for six pairs. The block estimate first averages opposite-order log ratios within each block. Intervals are pointwise and have no adjustment for multiple comparisons. Persistent load can correlate blocks.
- **Stable** retains both members when other activity on the pinned CPU is at most 10% each and system activity differs by at most ten percentage points. **Lower load** further requires system activity below 20% for both. These limits follow the preceding study. Parentheses give retained pair counts. No sample was removed from the primary analysis. The summary CSV includes the order splits, block intervals, CPU measures, median absolute deviation and all off-control contrasts.

## Builds and validation

Windows 11 Pro x64 build 26300, Intel Core Ultra 5 225H, PowerShell 7.7.0, Zig 0.14.1 and iOS 27.3 24C69. Windows 10 was unavailable for this run. Tests used offline iNT Application Mode with fresh private libraries, no notifyd or pasteboard, no X1 disk cache, and no host profiling during timing. The independent stage-one fast memory and register switches were off. The release runtime, standalone hosts and System Mode configuration were unchanged.

| Host | Source and SHA-256 prefix |
|---|---|
| U | iNT's patched [Unicorn 2.1.4](https://github.com/unicorn-engine/unicorn/releases/tag/2.1.4), the latest stable release checked, `2CAD442C575C2CC6` |
| W | [WSM vendor pin](https://github.com/teamCreating/wsm/tree/95ba711142ab6847c0d8241c1a1dc85e673ce93b/vendor) for [Dynarmic f731984](https://github.com/yushu789/dynarmic/tree/f73198472ce627e58ede463caaacba3558f4741c), iNT JIT-auth build with a 35-bit page table, `D81037D80AA5A908`, DLL `8607C42B4BCDDECD` |
| B, 3–6, N, L | Original X1 at `ba4bba4`, `001DCE4B41B833A3` |
| D, Q, R | Revised X1, `36CEB0D33E7B063C`. Both X1 builds use the same clean launcher, desktop and host adapter objects linked against their respective engine archives. |
| Shared runtime | UIKit `024CE6412862A2AC`, phase DLL `1B6C1BB1E418619D` |

All 96 isolation launches and 150 final launches passed input, exit, stdout, frame count and final RGB checks. Re-parsing the local logs verified 672 and 900 frame submissions respectively and the action intervals, including inter-tap gaps. Every SwiftUI launch reported one saved-state permission warning. Every FileManager launch also reported one font fallback warning. TapLamp reported neither. Only the final image was pixel-checked.

Additional [SwiftUI correctness runs](../iNT/tools/experiments/region/stage2_cases.json) repeated a decimal subtraction after reset and changed FileManager's appearance twice with a reset in between. The revised build reproduced the reference final pixels and 20 and 7 frame submissions respectively, both with stage two alone and with both stage-one switches added. The [default diagnostic run](ios-x1-tuning-defaults.csv) verified the experimental paths remained inactive when disabled.

The [engine tests](../iNT/tools/experiments/region/check-stage2.inc) passed 424 original, 558 stage-one and 404 stage-two differential cases plus dedicated linked-return and target tests. The conflict test also unmaps the original data page and enters the cached guard again. It requires an unmapped read at the original load PC, with the index unchanged. All 19 host fixtures passed with the group off and on. Cache tests passed 12 concurrent publication rounds. All 24 Python checks passed.

## Reproduction

Prepare the [release archives and fixture](ios-x1-phases.md), runtime, standard iNT and WSM hosts, and a saved original X1 host built at `ba4bba4`. Set `$inputs` to the directory with the authorized archives and `$output` to a private study directory. From the project root use separate destinations for each run.

```powershell
$tools = "iNT/tools/experiments/region"
$python = "iNT/.venv/Scripts/python.exe"
$sysroot = (Get-Content "iNT/.cache/application-sysroot.txt" -Raw).Trim()
$old = "iNT/build/x1-stage2"
$new = "iNT/build/x1-tuned"
& "$tools/build.ps1" -Output $new
$base = @("--original", "$old/iuwp.exe", "--unicorn", "iNT/build/iuwp.exe",
          "--wsm", "iNT/build/iuwp-dynarmic.exe", "--sysroot", $sysroot, "--inputs", $inputs, "--core", "4")
& $python -B "$tools/tuning_runs.py" isolate @base --only Calculator FileManager --output "$output/isolate"
& $python -B "$tools/tuning_report.py" isolate "$output/isolate/samples.csv" "$output/isolate.csv" --only Calculator FileManager --verify-logs
& $python -B "$tools/tuning_runs.py" compare @base --candidate "$new/iuwp.exe" --output "$output/compare"
& $python -B "$tools/tuning_report.py" compare "$output/compare/samples.csv" "$output/compare.csv" --verify-logs --table "$output/table.csv" --isolation-summary "$output/isolate.csv"
& $python -B "$tools/stage1_report.py" "$output/diag" --region "$new/iuwp.exe" --inputs $inputs --sysroot $sysroot --output "$output/flow" --stage2
& $python -B -m unittest discover -s $tools
```

To rebuild the estimates from the published samples, use the two report commands with `docs/ios-x1-tuning-isolate-runs.csv` and `docs/ios-x1-tuning-runs.csv` as inputs and omit `--verify-logs`. Keep the raw logs, binaries, sysroot and application payloads private.
