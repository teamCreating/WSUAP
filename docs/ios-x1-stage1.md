# X1 stage one on SwiftUI workloads

**Keep Fastmem and two-block allocation opt-in.** Enabling both cut Calculator's repeat median by 19.3% on the current host. FileManager's repeat changed by only 0.3%, its whole run took 5.9% longer and TapLamp's whole run took 21.1% longer. On the earlier common runtime both SwiftUI repeats regressed when the new paths were enabled. The larger advantage over the other engines was already present in the [previous X1](ios-x1-swift.md). The new execution counters make it possible to tell which paths the applications actually used.

## Current host comparison

All times are **milliseconds**, lower is better. Values are medians of four fresh processes per app and configuration on 2027-01-02. This is offline **iNT Application Mode**. Standard iNT uses a patched [Unicorn 2.1.4](https://github.com/unicorn-engine/unicorn/releases/tag/2.1.4), the latest stable release checked for this study. WSM uses the [fork pinned by WSM](https://github.com/teamCreating/wsm/tree/d3c26310fa4c2d42900e952988d1a53e191466a5/vendor) at [f731984](../iNT/tools/wsm/fork.ps1) with JIT authentication. The two X1 columns use the **same executable** with different settings. [Individual measurements](ios-x1-stage1-current.csv) include all four rounds, run order and final RGB hashes.

| Workload | Interval | Unicorn | X1 defaults | X1 both | WSM |
| --- | --- | ---: | ---: | ---: | ---: |
| Calculator | Through first | 10,133.66 | 7,312.41 | 7,516.14 | 21,618.21 |
| Calculator | First | 3,109.99 | 2,144.19 | 1,383.10 | 6,304.11 |
| Calculator | Repeat | 2,490.67 | 1,346.92 | 1,087.41 | 4,009.70 |
| Calculator | Whole run | 14,322.64 | 9,831.66 | 9,565.37 | 28,435.92 |
| FileManager | Through first | 21,548.45 | 12,820.78 | 11,934.92 | 31,962.97 |
| FileManager | First | 7,639.96 | 3,782.24 | 4,048.68 | 9,615.79 |
| FileManager | Repeat | 2,834.00 | 1,662.82 | 1,657.68 | 4,107.64 |
| FileManager | Whole run | 29,160.74 | 17,200.26 | 18,214.82 | 45,279.55 |
| TapLamp | Through first | 3,309.81 | 2,494.73 | 3,226.00 | 4,434.59 |
| TapLamp | First | 144.29 | 104.10 | 153.23 | 146.24 |
| TapLamp | Repeat | 76.47 | 69.33 | 71.32 | 69.71 |
| TapLamp | Whole run | 4,512.34 | 3,573.76 | 4,328.24 | 6,073.17 |

Calculator won all four repeats with both switches enabled relative to the defaults. Its first action was 35.5% shorter by median, while the whole run was only 2.7% shorter. FileManager won two repeats and one whole run. Its first action took 7.0% longer by median. Both X1 configurations completed both release IPA workflows sooner than Unicorn and WSM on every whole-run trial. These are comparisons between integrations on this workstation. The aspirational 5 s and 9 s whole runs, 500 ms and 600 ms repeats and 60 ms control repeat were not reached.

For Calculator's repeat, the input-to-composition median fell by 249 ms against defaults. In FileManager that window rose by 29 ms despite the shorter composition time. The current results do not justify enabling either experiment for all apps.

- **Calculator 1.1.1 (3)** entered `7 + 5 =`, cleared with AC and repeated. **FileManager 1.3.3 (27)** opened Settings from My Files, returned and opened Settings again. Both are release IPAs with SwiftUI and UIKit. **TapLamp** is a UIKit control toggled on, off and on again.
- **Through first** starts at the guest's `loaded` marker and ends with submission of the first completed action. It omits early startup. **First** and **repeat** run from the first touch down to the action's last submission. The reset sits outside both windows.
- **Whole run** includes the Python launch, loading, initial frame, both actions, reset, final frame transfer and exit. Installation is excluded. The guest clock ends at submission. It cannot establish visible FPS, GPU latency or desktop responsiveness.
- All intervals use the guest clock except the whole run. Host counters, PC sampling and disk reuse of X1 bodies were off during timing. Each app used order `RWBU WURB UBWR BRUW`, balancing positions and ordered neighbors. U is Unicorn, W is WSM, B is the default X1 and R enables both experiments. Time changes compare medians in the same series. Round wins compare matching rounds.

### Where SwiftUI spent time

The input column sums touch down to composition for each tap in the action. Composition sums the time from there to submission, including paint. Gaps before the next tap remain outside these sums. Column medians need not add to action medians.

| Workload | Interval | Unicorn | X1 defaults | X1 both | WSM |
| --- | --- | ---: | ---: | ---: | ---: |
| Calculator | First input | 2,764.91 | 1,904.81 | 1,220.27 | 5,894.30 |
| Calculator | First composition | 365.06 | 126.76 | 90.04 | 282.90 |
| Calculator | Repeat input | 1,827.32 | 1,060.55 | 811.29 | 3,544.08 |
| Calculator | Repeat composition | 350.51 | 157.38 | 117.12 | 279.36 |
| FileManager | First input | 7,362.50 | 3,721.82 | 3,971.42 | 9,500.49 |
| FileManager | First composition | 215.59 | 60.42 | 52.87 | 124.04 |
| FileManager | Repeat input | 2,690.80 | 1,602.40 | 1,631.88 | 3,922.45 |
| FileManager | Repeat composition | 143.20 | 44.47 | 34.21 | 151.70 |
| TapLamp | First input | 116.21 | 100.14 | 137.53 | 140.15 |
| TapLamp | First composition | 9.00 | 4.33 | 9.06 | 7.04 |
| TapLamp | Repeat input | 68.69 | 65.83 | 68.08 | 66.60 |
| TapLamp | Repeat composition | 7.83 | 3.50 | 2.73 | 3.46 |

In the separate counter pass, 960 of 1,079 sampled entries in SwiftUI, SwiftUICore and AttributeGraph on Calculator's repeat were between input and composition. The corresponding FileManager count was 415 of 415. TapLamp recorded no graph samples during its repeats. These windows include event delivery and waits. They put the next profiling effort on the work before composition.

## Isolating the changes

Two additional series use the [earlier common runtime](ios-x1-phases.md#setup-checks-and-limits) and a separate logical processor. **Compare within each four-column group.** The [first group](ios-x1-stage1.csv) compares prior X1 `9af5cce` with a candidate that enables both changes. It also includes Unicorn and WSM. The [second group](ios-x1-stage1-matrix.csv) uses one candidate binary for every run and varies only its two switches. Its order was `OFAR FROA RAFO AORF`. O disables both, F enables only Fastmem, A enables only the allocator and R enables both.

| Workload | Interval | Unicorn | Prior X1 | Both | WSM | Matrix off | RAM | Registers | Matrix both |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator | Through first | 10,484.60 | 6,220.58 | 6,200.37 | 10,202.25 | 5,962.58 | 6,162.10 | 6,176.17 | 6,200.50 |
| Calculator | First | 3,371.68 | 1,750.02 | 1,687.00 | 2,225.82 | 1,642.47 | 1,727.16 | 1,597.98 | 1,793.02 |
| Calculator | Repeat | 2,625.68 | 1,029.09 | 1,003.67 | 1,144.86 | 987.74 | 1,052.73 | 1,011.38 | 1,116.41 |
| Calculator | Whole run | 14,592.46 | 8,232.82 | 8,371.44 | 13,212.98 | 8,210.35 | 8,226.85 | 8,156.53 | 8,321.60 |
| FileManager | Through first | 19,652.63 | 10,770.54 | 11,442.12 | 16,378.02 | 10,637.85 | 11,308.59 | 10,697.23 | 11,555.59 |
| FileManager | First | 6,033.35 | 3,307.31 | 3,712.53 | 4,546.98 | 3,410.42 | 3,376.52 | 3,627.64 | 3,798.25 |
| FileManager | Repeat | 2,990.59 | 1,478.94 | 1,701.78 | 1,457.33 | 1,295.56 | 1,446.86 | 1,434.48 | 1,467.63 |
| FileManager | Whole run | 26,610.40 | 14,647.63 | 15,891.39 | 21,279.67 | 14,161.07 | 15,030.35 | 14,470.09 | 15,382.31 |
| TapLamp | Through first | 3,146.02 | 2,175.17 | 2,131.83 | 3,856.25 | 2,056.56 | 2,074.11 | 2,035.63 | 2,156.92 |
| TapLamp | First | 113.79 | 84.08 | 89.49 | 137.08 | 72.60 | 97.56 | 72.22 | 87.66 |
| TapLamp | Repeat | 76.16 | 71.03 | 70.51 | 69.52 | 71.98 | 70.81 | 70.95 | 70.84 |
| TapLamp | Whole run | 4,150.37 | 3,114.62 | 3,008.55 | 5,250.31 | 2,930.20 | 2,919.74 | 2,950.40 | 3,068.98 |

The older host's whole-run medians with both changes increased by **1.7% on Calculator and 8.5% on FileManager** relative to the previous X1. Calculator's first action improved by 3.6% and won three rounds. FileManager's first action slowed by 12.3% and lost all four. WSM beat the candidate on every FileManager repeat here. On the same-binary matrix, enabling both increased the repeat medians by **13.0% and 13.3%** compared with disabling both. Fastmem alone increased them by 6.6% and 11.7%. Allocation alone increased them by 2.4% and 10.7%. The one-factor results and the older engine comparison answer different questions.

## What the engine counted

The [flow data](ios-x1-stage1-flow.csv) comes from a separate instrumented run of each app on the earlier common runtime, using the final engine with both switches enabled. It includes launch, first, launch through first and repeat. Through first overlaps the other intervals. Counters are cumulative at each host phase marker. The reporter checks ordering, monotonicity, clock containment and counter bounds before taking deltas.

| App | Action | Charged M | X1 share | Engine ms/M | TLB | Window hits | Misses served | Direct | Indirect | GPR reads M | GPR writes M |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator | first | 303.88 | 1.50% | 29.15 | 93.95% | 4,160,091 | 88.96% | 99.92640% | 54.62% | 136.33 | 174.40 |
| Calculator | repeat | 318.03 | 1.53% | 37.70 | 93.09% | 5,247,209 | 92.92% | 99.99745% | 53.25% | 142.86 | 186.08 |
| FileManager | first | 421.13 | 2.16% | 32.32 | 94.74% | 3,985,100 | 70.79% | 99.90649% | 58.56% | 190.65 | 248.71 |
| FileManager | repeat | 233.90 | 2.05% | 30.26 | 88.07% | 6,096,670 | 84.76% | 99.99939% | 58.18% | 106.86 | 139.69 |
| TapLamp | first | 4.22 | 1.83% | 55.04 | 84.37% | 131,163 | 86.47% | 99.29806% | 62.33% | 1.91 | 2.33 |
| TapLamp | repeat | 4.65 | 2.15% | 47.71 | 87.84% | 129,227 | 93.03% | 99.99409% | 49.31% | 1.98 | 2.70 |

In the [default control](ios-x1-stage1-defaults.csv), the repeat TLB hit rates were 99.50% for Calculator and 97.98% for FileManager. With both changes they fell to 93.09% and 88.07%. The RAM window supplied 92.92% and 84.76% of the **new configuration's** inline misses. A window hit leaves the conflicting TLB slot untouched. A subsequent access can take the same detour again. Despite 5.25 and 6.10 million window hits, slow accesses per million charged slots fell only from 1,289 to 1,257 and from 5,224 to 4,688. The numbers come from one run per setting, with different dynamic instruction totals. This is a reason to test selective installation of hot translations and measure helper avoidance per million before extending the memory window.

On repeats, X1 coverage grew from 0.87% to 1.53% in Calculator and from 1.39% to 2.05% in FileManager. The two-block path continued across 271,492 and 204,265 edges respectively. It skipped 237,260 and 160,316 intermediate flag publications, forwarded 35,691 and 47,095 scalar operands, and forwarded just **12 and zero vector operands**. Generated writebacks per million slots changed from 599,857 to 585,108 and from 599,409 to 597,240. Direct links were already near saturation. Roughly half the eligible indirect branches reached a linked destination. Prioritize repeated high-cost lookup sites and scalar combinations with demonstrable reuse before adding more vector patterns.

- **Charged M** is millions of guest instruction slots charged by polled blocks, extra RAM-loop iterations, the second part of each trace and additional lookup, CAS or field instructions after refunds. It can include a faulting block's remaining instructions. Native replay and unpolled execution are outside this count.
- **X1 share** counts the trace head and any executed tail, the lookup comparison and branch and additional committed region slots. Dispatch uses the normal decoder for the authenticated branch. This metric describes guest-region coverage. Host instruction mix is outside its scope. **Engine ms/M** divides instrumented engine time excluding translation by charged millions. The counter pass preserves host flags around register instrumentation and has substantial overhead. Only compare action latency in the uninstrumented series.
- **TLB** counts generated memory probes hitting the ordinary inline translation cache. A pair or vector access is a single probe. **Window hits** are validated Fastmem accesses after an inline miss. **Misses served** divides them by all inline misses. Load, store and atomic slow counts are the remaining probes. They can include victim hits, alignment checks, permission faults, observers and helpers. The separate host event counter measures TLB fills. Handwritten field and CAS checks have their own memory exit counter.
- **Direct** counts eligible jump slots bypassing the reset stub. **Indirect** counts the two guarded destinations, subtracting matches whose jump was reset. Other dispatch paths are outside these denominators. GPR reads and writes count generated accesses to architectural general-purpose registers in the TCG load/store emitter and X1 leaves. They exclude helper internals, vector traffic and unrelated stack spills.
- The CSV separates taken first branches, continued traces, budget exits, CAS mismatches, lookup retries, refunded dispatches and memory checks. It also records reused scalar and vector operands, overwritten definitions and skipped intermediate NZCV materializations.

### Swift runtime attribution

A [second diagnostic pass](ios-x1-stage1-swift.csv) sampled block entries at the existing clock polls, at most once per 2 ms. The analyzer reads the local arm64e cache, matches PCs against function starts inside the Swift runtime's text section and assigns a category only when a start has a corresponding symbol. Hidden or absent names stay unknown. Named functions outside the recognized runtime families stay separate. No raw PC stream or system image is published.

| App | Action | All PCs | Swift runtime | ARC | Metadata | Witness | Cast | Allocation | Access | Other named | Unknown |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator | first | 1021 | 277 | 53 | 48 | 1 | 2 | 9 | 6 | 19 | 139 |
| Calculator | repeat | 490 | 122 | 39 | 13 | 1 | 0 | 4 | 2 | 12 | 51 |
| FileManager | first | 2235 | 412 | 74 | 62 | 3 | 3 | 7 | 19 | 20 | 224 |
| FileManager | repeat | 1102 | 133 | 27 | 23 | 2 | 1 | 4 | 8 | 14 | 54 |
| TapLamp | first | 43 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 1 |
| TapLamp | repeat | 19 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

ARC and metadata were the two largest identifiable groups in both SwiftUI apps. Together they accounted for 52 of 122 runtime samples on Calculator's repeat and 50 of 133 on FileManager's. Unknown functions accounted for 51 and 54 respectively. For each input, composition or entire action window the CSV reports category counts and an estimate in milliseconds equal to the measured window duration times that category's fraction of **all** samples in the window. Windows with no observations have blank estimates. Polling opportunities are uneven and waits need not produce samples. Treat estimates as a way to prioritize inspection. They are unsuitable for per-function CPU billing or latency comparisons.

## Implementation and limits

**P0.** [The patch](../iNT/tools/experiments/region/stage1.patch) attaches dynamic counters to the polled x64 path. The dedicated X1 profiler keeps the region, RAM-loop and two-way link optimizations available. The existing dispatch profiler retains its original behavior when used alone. The [analyzer](../iNT/tools/experiments/region/stage1_report.py) rejects incomplete or impossible traces. One diagnostic run exposed misclassification of vector stores because the two Q-transfer directions share a helper ABI. The final build reads the direction from the Q descriptor. We discarded the affected run, reran it and verified hits against probes at every adjacent pair of markers. This correction changes the destination counter when profiling is active. The timing runs had no counter instructions.

**P1.** [The memory window](../iNT/tools/experiments/region/x1-window.c) reserves 128 GiB of virtual address space on Windows x64 and commits an 8 MiB page map plus eligible RAM on demand. Only ordinary, aligned 16 KiB identity pages outside the shared cache can acquire window backing. A checked write with matching readable and writable tags and backing publishes the page. [The emitted guard](../iNT/tools/experiments/region/x1-fastmem.inc) bounds the full access and rejects misalignment. Validated accesses reuse the original scalar, pair, vector or atomic operation. Other cases keep normal translation and fault handling. There is no host execute permission on window memory. Mapping changes, rearming and TLB flushes revoke eligibility. Snapshots disable further publication. Observed, external, executable and device memory retain ordinary handling. Failed reservation leaves conventional RAM in use.

**P2.** [The allocator](../iNT/tools/experiments/region/x1-registers.inc) combines two short blocks on one resident code page. Each has at most six guest instructions including its terminal branch. Three volatile scalar registers and four vector registers can hold dirty results across the edge. Supported operations include integer arithmetic, logic, integer NEON operations and compare ladders. Overwritten definitions can lose a writeback. The first compare can defer NZCV publication until an observable exit. Each tail still checks the cooperative stop and instruction budget. Early exits publish only the head state. Look-ahead code bytes participate in invalidation. General loads, calls, floating-point exceptions and arbitrary multi-block graphs remain outside this allocator.

### Mechanism tests

The [small loops](../iNT/tools/experiments/region/bench-stage1.c) isolate specific cases. Each uses 4,096 warm-up iterations and 1,048,576 measured iterations, alternating order for eight pairs. Separate counter checks verify which path ran. The figures below use median Windows thread cycles per iteration on logical CPU 12. [All loop observations](ios-x1-stage1-loops.csv) came from the timing build before the direction counter fix.

| Loop | Changed feature | Off | On | On wins |
| --- | --- | ---: | ---: | ---: |
| Conflicting pages | Fastmem | 1,089.48 | 41.25 | 8 / 8 |
| Adjacent pages | Fastmem | 32.80 | 32.17 | 6 / 8 |
| Two integer blocks | Allocation | 15.28 | 46.44 | 0 / 8 |

Two deliberately colliding TLB entries benefit from a second way to reach RAM. Adjacent pages show little difference. In the integer loop, saving a guest writeback still leaves a call boundary, budget test and exit selection. The loop does not predict a SwiftUI speedup. **Use the IPA results to decide defaults.**

## Validation and environment

- The three timing series cover **144 clean-home launches and 864 submissions**. [Cases](../iNT/tools/experiments/region/phase_cases.json) check release IPA hashes, bundle IDs, exits, stdout, marker order, frame counts, dimensions and final RGB SHA-256. Each release app reported a permission warning when saving restorable state. FileManager also fell back to LastResort for an unavailable font. No other diagnostics were accepted. Final pixels cannot establish that all intermediate frames or saved state were correct.
- The [differential suite](../iNT/tools/experiments/region/check.c) includes 424 existing and [558 new](../iNT/tools/experiments/region/check-stage1.inc) cases. They compare scalar and vector state, branches, NZCV, poll and resume behavior. Additional guards cover tail-only code changes, inner stops, memory protection, dirty rearming, split unmaps, snapshots, external backing, observer callbacks, out-of-window addresses, colliding pages, atomic compare-exchanges and Q transfers. All 558 cases ran both with and without instrumentation. The final archive passed 19 additional engine fixtures in each configuration, 12 concurrent cache publication rounds and 11 Python tests. Six fresh launches of the rebuilt working-tree executable verified the same cases with the default settings and with both experiments enabled. They are excluded from timing medians.
- These are small samples on a shared Intel Core Ultra 5 225H workstation with Windows 11 Pro x64 build 26300, PowerShell 7, Zig 0.14.1 and the iOS 27.3 24C69 sysroot. Windows 10 was not tested. The OS cache stayed warm. Processes within a series ran serially. Work on separate logical processors overlapped, including compilation, diagnostic passes and part of the two host comparisons. With both paths enabled on the current host, individual FileManager repeats ranged from 1.39 to 3.42 seconds and Calculator repeats ranged from 0.70 to 1.34 seconds. Keep all rounds and treat close differences cautiously.
- The current series ran on logical CPU 11 with the working-tree launcher, UIKit `024CE6412862A2AC`, U `2CAD442C575C2CC6`, B and R `30C5217B592393CA`, W `D81037D80AA5A908` and W DLL `8607C42B4BCDDECD`. Identifiers are SHA-256 prefixes. The current WSM engine is the [JIT-auth build](../iNT/tools/build-jit.ps1) with iNT's loader, guest bridge and [35-bit fast page table](../core/ipc/src/vm.rs). The earlier WSM probe used a [private 37-bit table](../iNT/tools/wsm/build.ps1). The current and earlier series use different host builds, runtime files, processor assignments and run periods. Changes between series cannot be attributed to one engine.
- The two earlier series ran on logical CPU 6 with a common host based on `dce4468` plus the phase instrumentation, the matching launcher, UIKit `86BB315F2EA954C7` and the earlier [guest-clock WSM probe](ios-x1-swift.md#environment-and-reproduction). U `03B55FFBB09E626D`, B `3F4FB332407BA3BB`, R `D7F4C0E3D61CDC08`, W `7CA34A19A30A00B6`, W DLL `1F0DDF3CA9184188`. The first candidate enabled both paths by default. The retained build requires explicit switches. The counter control used host `AE5969695A64ED5D` with no window. The corrected diagnostics used host `4ACF3035FB3F5B9E`, archive `A6F7E8FE558E6938`. The rebuilt working-tree host used for final checks is `71D0AE2D43EF16CE`. The phase 3 DLL prefix was `1B6C1BB1E418619D`.
- All runs were offline with a fresh application library, no pasteboard and no notifyd. No System Mode service profile or boot timing was involved.

## Reproduce

Prepare the x64 host, guest bridge, sysroot and three archives with the [P0 instructions](ios-x1-phases.md#reproduce). Use the [JIT build](../iNT/tools/build-jit.ps1) for the WSM host. The example uses current sources, a new output directory and a single processor for all new measurements. Set `$inputs` and `$sysroot` to the local paths. Use a processor available on the test machine.

```powershell
$py = 'iNT/.venv/Scripts/python.exe'
$p = 'iNT/tools/experiments/region'
$dir = Join-Path $env:LOCALAPPDATA ("iNT-X1-" + [guid]::NewGuid())
& pwsh -NoProfile -File "$p/build.ps1" -Output "$dir/host"
& $py -B "$p/test_phase_report.py"
$region = "$dir/host/iuwp.exe"
$common = @('--region', $region, '--sysroot', $sysroot, '--inputs', $inputs)
[Diagnostics.Process]::GetCurrentProcess().ProcessorAffinity = 2048
& $py -B "$p/profile_runs.py" @common --markers-only --stage1 --unicorn iNT/build/iuwp.exe --wsm iNT/build/iuwp-dynarmic.exe --baseline-region $region --output "$dir/current"
& $py -B "$p/phase_report.py" "$dir/current" --markers-only --with-baseline --output "$dir/current.csv"
& $py -B "$p/profile_runs.py" @common --markers-only --x1-matrix --output "$dir/matrix"
& $py -B "$p/phase_report.py" "$dir/matrix" --markers-only --x1-matrix --output "$dir/matrix.csv"
& $py -B "$p/stage1_report.py" "$dir/profile" @common --output "$dir/analysis"
& $py -B "$p/stage1_report.py" "$dir/control" @common --defaults --output "$dir/analysis"
& iNT/.venv/Lib/site-packages/ziglang/zig.exe cc -target x86_64-windows-gnu -O2 "-I$dir/host/include" "$p/bench-stage1.c" "$dir/host/unicorn.a" -lcrypt32 -lbcrypt -o "$dir/loops.exe"
& "$dir/loops.exe" > "$dir/loops.csv"
```

For a previous-X1 comparison, use a distinct prior build at `--baseline-region` and keep the launch and guest runtime snapshot fixed. Group rows by app and host, divide `elapsed_ns` by one million and take the median of each column. Use `--launcher` to pin a specific launcher. For analysis of existing local traces omit `--region` and `--inputs` and supply the original matching sysroot. Keep guest images, IPA files, raw logs and compiled code local.
