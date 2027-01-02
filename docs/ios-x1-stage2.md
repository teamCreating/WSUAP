# X1 stage two on real SwiftUI applications

**Keep stage two opt-in.** Calculator's repeated calculation took 5.65% less time in the median paired comparison. The estimate shrank to 0.85% under lower load and its full-sample interval includes a slowdown. FileManager took longer in 10 of 12 whole runs and used more CPU time in 11 of 12. Neither SwiftUI application shows a reliable end-to-end improvement. Both X1 configurations recorded shorter whole-run medians than the external engines. Those larger differences were already present with stage two disabled.

## Application Mode results

All durations are in **milliseconds**. Smaller values are faster. The four engine columns show separate medians. The change and interval use the **same 12 adjacent X1 pairs** per application. Positive values mean stage two took longer. Unicorn and WSM have four launches each per application. Those columns are context for the X1 results. They do not estimate the effect of the four new paths.

| Application | Window | Unicorn 2.1.4 | X1 off | X1 stage two | WSM fork | Paired change | 96.1% interval | Faster pairs |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Calculator | Whole | 11,436.09 | 7,162.46 | 6,946.59 | 16,031.38 | +1.6% | -12.0% to +4.5% | 5/12 |
| Calculator | First | 2,644.60 | 1,392.94 | 1,345.97 | 3,287.89 | -2.6% | -13.5% to +7.7% | 7/12 |
| Calculator | Repeat | 2,018.24 | 837.20 | 770.20 | 2,242.92 | -5.7% | -11.0% to +3.8% | 8/12 |
| Calculator | CPU | 11,062.50 | 6,742.19 | 6,625.00 | 15,492.19 | +1.8% | -8.3% to +3.0% | 5/12 |
| FileManager | Whole | 21,806.29 | 11,141.04 | 11,512.29 | 28,610.34 | +3.9% | +1.5% to +11.5% | 2/12 |
| FileManager | First | 4,892.47 | 2,566.62 | 2,640.01 | 6,179.55 | +4.8% | +0.3% to +15.1% | 2/12 |
| FileManager | Repeat | 2,202.61 | 1,016.67 | 1,057.37 | 2,486.88 | +6.0% | -2.4% to +19.3% | 3/12 |
| FileManager | CPU | 21,156.25 | 10,765.62 | 11,117.19 | 27,843.75 | +3.0% | +0.7% to +8.5% | 1/12 |
| TapLamp | Whole | 3,558.27 | 2,625.67 | 2,801.78 | 5,643.24 | +3.6% | +1.0% to +9.9% | 2/12 |
| TapLamp | First | 105.69 | 70.36 | 82.82 | 135.56 | +6.3% | +0.3% to +41.8% | 1/12 |
| TapLamp | Repeat | 74.75 | 69.92 | 69.97 | 70.24 | +0.3% | -1.3% to +1.5% | 5/12 |
| TapLamp | CPU | 3,367.19 | 2,375.00 | 2,625.00 | 5,320.31 | +3.9% | +3.0% to +10.9% | 0/12 |

[All 96 launches](ios-x1-stage2-runs.csv) · [Medians, ranges, order, MAD and intervals](ios-x1-stage2-summary.csv)

- **Calculator 1.1.1 (3)** calculates `7 + 5 =`, clears the result with AC, then calculates it again. **FileManager 1.3.3 (27)** opens Settings, returns to My Files and opens Settings again. Both are release IPAs using SwiftUI and UIKit. **TapLamp** toggles on, off and on as a UIKit fixture. [Actions, package identities and expected final pixels](../iNT/tools/experiments/region/phase_cases.json) are fixed across engines.
- **Whole** starts immediately before the run launcher process is created and ends when it exits. It includes host startup, runtime staging, reset, frame output and shutdown. The fresh install and the external image comparison fall outside that window. **First** and **Repeat** run from the first touch down of the action to the frame submission for its final tap on the guest clock. They exclude the reset. A calculator action contains four taps. These timings do not measure physical display latency.
- **CPU** is Windows job user plus kernel time for the entire launcher and its descendants. It is subject to timer quantization. A gap between CPU and wall time can include I/O and scheduling delays. Frequency and cache contention can affect both. CPU time is a diagnostic, not a correction to the guest clock.

## How much does background load change the result?

Other work used 7.3–65.1% of system capacity and about 1.0–11.9% of the selected logical CPU across final launches. Calculator illustrates why the pairing matters. Its two independent whole-run medians suggest a reduction from 7.16 s to 6.95 s. Adjacent runs instead give a median **1.61% increase**. Running the candidate first or second changes the sign. The FileManager whole-run result is more consistent across order and load, with a 3.88% increase overall and a 2.63% increase at lower load. Its six-block interval still spans zero. The evidence supports keeping the changes off by default. It does not identify a single component as the cause.

| App and window | Off first | On first | Stable pairs | Lower load | Block estimate and 96.9% interval |
|---|---:|---:|---:|---:|---:|
| Calculator whole | +3.5% | -3.4% | +2.3% (8) | +2.3% (6) | +0.2% · -17.5% to +4.0% |
| Calculator repeat | +1.0% | -7.4% | -0.8% (8) | -0.8% (6) | -2.4% · -14.0% to +2.7% |
| FileManager whole | +9.8% | +2.5% | +3.0% (9) | +2.6% (7) | +4.5% · -2.7% to +19.6% |
| FileManager repeat | +7.8% | +6.0% | +5.8% (9) | +5.8% (7) | +8.6% · -5.5% to +15.7% |
| TapLamp whole | +5.7% | +3.3% | +2.3% (9) | +2.9% (5) | +7.2% · -6.3% to +16.3% |
| TapLamp repeat | +0.0% | +0.9% | -0.2% (9) | -0.2% (5) | -0.2% · -3.3% to +4.3% |

- Each of six blocks includes one off-then-on pair and one on-then-off pair for every application. The order of adjacent pairs was shuffled with seed `73019`. Four blocks also have one Unicorn/WSM pair per application with balanced order. The processes share logical CPU 4. There is one timed launch at a time. The operating system cache remains warm. No resident workloads were stopped.
- For each pair compute `log(on / off)`. The table reports `100 × (exp(median) − 1)`. Dividing the independent column medians can give a different change or sign. The third and tenth sorted log ratios give a central 96.14% distribution-free interval for the population median under independent sampling. The interval uses the exact binomial tails for 12 pairs. As a check for short-term dependence, average the two opposite-order log ratios within each block. The median and full range of six block averages give a 96.88% interval under independent blocks. Long-lived load may correlate blocks. Intervals are pointwise, with no multiple-comparison adjustment.
- Windows processor busy time minus measured job CPU time estimates the share used by other work. The system value divides by total available processor time across the machine. The core value uses only the assigned logical processor. The counters are coarse and small negative residuals are retained. **Stable** keeps a pair when other activity on that core was at most 10% in each run and system load differed by at most ten percentage points. **Lower load** additionally requires both system values below 20%. The 20% cutoff was chosen during the earlier prototype study and fixed before this run. Both subsets are descriptive checks. Parentheses give the retained pair count. The main table includes every scheduled launch.

### Separate prototype check

The earlier X1 host `7232598A1F0C1244` suppressed an existing direct conditional link when only the fall-through edge needed training. The engine fixture for branch linking detected the regression. The final build retains a patchable taken jump when that edge needs no counter. All 96 final timings were measured again with the fix.

In the earlier series a verification build on a different core overlapped pairs **13–18** from 20:54:51 to 20:56:40 UTC+08:00. A separate run repeated all six pairs in the original order after compilation ended. The sensitivity calculation replaces these complete pairs, including the external controls. It never picks the faster individual run. In that prototype the paired repeat changes were +3.38% for Calculator and +8.96% for FileManager before replacement and +3.38% and +10.92% afterwards. The [prototype run](ios-x1-stage2-prototype.csv) and [12 replay launches](ios-x1-stage2-replay.csv) are kept separate from the final table. No data from the still earlier broad-cache prototype are used.

## What the compiler actually executed

The [off](ios-x1-stage2-defaults.csv) and [on](ios-x1-stage2-flow.csv) counter passes ran separately from timing. One launch per application and configuration is sufficient to show that a path executed. Counts vary with guest scheduling. None of the diagnostic time columns are used in the latency comparison.

| Repeat operation | Covered slots off → on | Hot paths compiled | Inlined hot slots | Checks folded | ARC equal / returned | Message hits / probes | Return first-choice hits / probes | Metadata steps / retries | Witness returns |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Calculator | 0.94% → 2.05% | 144 | 2,569,799 | 304,151 | 433,717 / 430,937 | 112,312 / 120,117 | 218,600 / 720,868 | 20,649 / 20,263 | 32,543 |
| FileManager | 1.39% → 2.60% | 74 | 2,477,664 | 63,250 | 100,439 / 99,715 | 328,707 / 353,432 | 245,760 / 438,119 | 15,007 / 13,142 | 31,751 |
| TapLamp | 1.36% → 1.96% | 13 | 14,372 | 0 | 0 / 0 | 3,999 / 4,394 | 475 / 729 | 0 / 0 | 0 |

The coverage denominator counts charged guest slots, including fused tails. Coverage includes both the x64 leaves and TCG operations lowered by X1. A partial block can be charged before a fault or poll. Coverage is an accounting estimate rather than a measurement of retired instructions or time saved. An enabled loop adds seven slots per completed metadata iteration. Each inlined return adds one slot, and a witness tail adds three. The analyzer validates counter deltas between adjacent frame markers before aggregating them.

Both SwiftUI repeats reached every new mechanism. The coverage totals remain small. The message cache hit 93.5% and 93.0% of its probes, but only 30.3% and 56.1% of inlined return probes hit their first prediction. The guarded metadata reads fell back on 49.5% and 46.7% of the completed-or-retried attempts. These rates describe eligible sites only. The next useful experiment is to time each switch in isolation, especially the extra return lookup and the metadata guard. The grouped comparison cannot separate the cost of training, probing and retranslating from the savings on a successful match.

## Implementation and limits

| Switch | Work performed with `IUWP_X1_STAGE2=1` |
|---|---|
| [P3 · IUWP_X1_HOT](../iNT/tools/experiments/region/x1-tier.inc) | Eligible conditional edges count executions inside generated code, including directly chained entries. At 64 traversals the winning edge exits, unlinks and retires its source. The next translation rereads the guest bytes and can merge a forward successor with up to five register instructions and a terminator. It propagates constants, drops overwritten constant stores, folds proven branch conditions and keeps side exits. The bounded hint table contains no executable destination. |
| [P4 · IUWP_X1_ARC](../iNT/tools/experiments/region/x1-fields.inc) | A successful atomic reference update determines the following equality flags. The [x64 leaf](../iNT/tools/experiments/region/x1-x64.inc) publishes the corresponding NZCV, preserves the observed word and can join a plain return after a separate poll check. Negative results, races, slow reference counts, deinitializers and allocator work remain guest operations. |
| [P5 · IUWP_X1_PIC](../iNT/tools/experiments/region/x1-target.inc) | Fused method dispatch and inlined returns use a bounded four-way translation cache with a last-target prediction. Each message still reads the guest method data and resolves its actual destination. CPU state, code validity and the translation epoch guard reuse. An earlier version probed ordinary indirect branches too and added overhead. The final path leaves their two existing links alone. |
| [P6 · IUWP_X1_METADATA](../iNT/tools/experiments/region/x1-metadata.inc) | A guarded generic argument walk can execute one indexed read and its register operations in a native leaf. It decodes registers and shifts, validates the live read TLB entry, preserves flags and resumes at the original load on a miss. A separate low-bit guard can inline a pointer and zero-status witness return. The guest still owns metadata, allocation and initialization. |

The settings default to off. Each individual switch overrides the group. The [stage-one](ios-x1-stage1.md) Fastmem and register experiments stay off in this comparison. X1 is still a specialized extension to the project's Unicorn backend. None of these paths depends on an application identifier, image load address or Swift symbol name. Coverage is limited to decoded forms, guarded ordinary RAM and same-page extensions. Hot hints can collide and a previously hot path can cool down. This implementation does not yet continuously rerank promoted edges.

The [integration patch](../iNT/tools/experiments/region/stage2.patch) records the whole source span for invalidation while charging the head and each entered successor separately. Moving a run's stop address into previously compiled code now retires the overlapping translation before execution. This fixes a failure discovered by changing the stop address after warm-up. A failed tail reservation leaves execution at the original successor with the preceding block committed.

## Reproduction

The test machine ran Windows 11 Pro x64 build 26300 on an Intel Core Ultra 5 225H with PowerShell 7.7.0, Zig 0.14.1 and the iOS 27.3 24C69 sysroot. Windows 10 was not tested. All launches ran in offline iNT **Application Mode** with private libraries and homes, network disabled, no notifyd or pasteboard, no X1 disk cache and no host profiling during timing.

- **U** is iNT's patched [Unicorn 2.1.4](https://github.com/unicorn-engine/unicorn/releases/tag/2.1.4), the latest stable release checked, SHA-256 prefix `2CAD442C575C2CC6`.
- **W** is the iNT WSM JIT-auth build with the 35-bit page table, host `D81037D80AA5A908` and DLL `8607C42B4BCDDECD`. [WSM's vendor tree](https://github.com/teamCreating/wsm/tree/95ba711142ab6847c0d8241c1a1dc85e673ce93b/vendor) and the [local build pin](../iNT/tools/wsm/fork.ps1) both select [Dynarmic f731984](https://github.com/yushu789/dynarmic/tree/f73198472ce627e58ede463caaacba3558f4741c).
- **B and R** use identical host bytes `001DCE4B41B833A3` and the same archive `92D195E3BE8D789D`. The baseline disables the four switches within this build. It does not compare against an earlier binary. The timing build used the committed desktop source at `598565c` to isolate unrelated local desktop changes. UIKit was `024CE6412862A2AC` across engines. The runner records full input and binary hashes locally and checks them again at the end.

The [differential suite](../iNT/tools/experiments/region/check.c) passed 424 prior cases, 558 stage-one cases and [392 stage-two comparisons](../iNT/tools/experiments/region/check-stage2.inc). Checks include forward and taken promotion, secondary exits, register widths, flags, an inner stop after training, changed tail bytes, replaceable method pointers, unmapping and remapping a predicted return target, alias rejection, memory faults and exact poll/resume state. All 19 engine fixtures passed with the group disabled and enabled, including the conditional-link regression check. Cache verification passed 12 concurrent publication rounds. All 19 Python analysis tests passed.

All 96 final launches passed the archive, exit, stdout, frame count and final RGB checks. A separate reparse verified 576 submissions and all action intervals, including the gaps between calculator taps. Every SwiftUI run reported one saved-state permission warning. FileManager also reported one fallback font warning in every timed run. The warnings were consistent across engines. TapLamp reported neither. Final RGB equality checks only the last submitted image.

The [additional SwiftUI actions](../iNT/tools/experiments/region/stage2_cases.json) repeated `12.5 − 3.5 = 9` after clearing and switched FileManager from Light Blue & Black to Light Blue & White twice, restoring the default in between. The final X1 build reproduced the standard host's final pixels and all 20 and 7 submissions respectively, with stage two alone and with both stage-one options added. These are correctness runs only.

Run from the repository root after preparing the three Application Mode hosts, runtime and authorized [input IPAs](ios-x1-phases.md). Set `$inputs` to the archive directory and `$output` to a new local study directory. Change the logical CPU if needed. Use separate directories for timed and diagnostic launches.

```powershell
$tools = "iNT/tools/experiments/region"
$hostDir = "iNT/build/x1-stage2"
$python = "iNT/.venv/Scripts/python.exe"
$sysroot = (Get-Content "iNT/.cache/application-sysroot.txt" -Raw).Trim()
& "$tools/build.ps1" -Output $hostDir
$base = @("--region", "$hostDir/iuwp.exe", "--sysroot", $sysroot, "--inputs", $inputs)
$timing = @("--unicorn", "iNT/build/iuwp.exe", "--wsm", "iNT/build/iuwp-dynarmic.exe", "--core", "4")
& $python -B "$tools/stage2_runs.py" @base @timing --output "$output/paired"
& $python -B "$tools/stage2_report.py" "$output/paired/samples.csv" "$output/summary.csv" --verify-logs
& $python -B "$tools/stage1_report.py" "$output/off" @base --output "$output/flow" --defaults
& $python -B "$tools/stage1_report.py" "$output/on" @base --output "$output/flow" --stage2
& $python -B -m unittest discover -s $tools
```

The CSVs also work without the private logs. Omit `--verify-logs` to recompute the summary from the published rows. For the separate prototype check, supply `ios-x1-stage2-prototype.csv` as input and add `--replay docs/ios-x1-stage2-replay.csv`. The runner accepts `--replay 13 18` with a new output directory for this kind of check. Keep installation files, sysroot images, raw logs and executable code outside source control.
