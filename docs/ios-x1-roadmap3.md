# X1 roadmap phase three on SwiftUI release IPAs

The [expanded P9 study](ios-x1-p9.md) follows this snapshot of the original 512-body cache. Use commit `95b3f03` to reproduce the engine measured here.

Keep P7, P8 and P9 opt-in. In paired launches, the prewarmed build took 0.61% longer in Calculator and 0.17% longer in FileManager overall. Neither change was conclusive. Repeated interactions trended faster but the improvement was sensitive to the launch group. The clearest gains came from isolated 16-byte and 64-byte copies. Cache preparation alone added about 20 ms per SwiftUI launch.

[Single comparison table](ios-x1-roadmap3-table.csv) · [Raw engine runs](ios-x1-roadmap3-runs.csv) · [All paired estimates](ios-x1-roadmap3-summary.csv) · [Switch runs](ios-x1-roadmap3-isolate-runs.csv) · [Switch estimates](ios-x1-roadmap3-isolate.csv)

This report uses the original roadmap numbering. P7 covers memory copies and SIMD, P8 covers scheduling, polling and exit checks, and P9 covers persistent translation caching and startup prewarming. The [previous experiment](ios-x1-stage3.md) extended P2, P4 and P5. Its historical CLI and data labels remain available. All three of those earlier extensions were off throughout this comparison.

## Real application results

All engine columns are medians in milliseconds. Lower is faster. **Prior** (O) runs the previous X1 executable at its defaults. **Off** (B) uses the new executable with all experiments off. **Cold** (C) enables all three roadmap paths with a fresh, empty cache. **Warm** (R) enables the same paths and starts with a private copy of a previously trained pack. Both use new processes and fresh app installations. These labels describe the X1 translation cache only. The OS file cache was left alone.

| Application and window | Unicorn | Prior | Off | Cold | Warm | WSM | Warm vs prior | 96.14% interval | Faster |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | 11,308.59 | 5,917.67 | 5,876.27 | 5,881.08 | 5,985.91 | 15,480.23 | +0.61% | -2.75% to +2.25% | 4/12 |
| Calculator startup | 6,155.65 | 3,732.78 | 3,726.00 | 3,702.08 | 3,815.92 | 9,239.23 | +1.30% | +0.64% to +3.00% | 2/12 |
| Calculator first | 2,689.66 | 1,167.26 | 1,151.90 | 1,145.88 | 1,162.35 | 3,238.37 | -0.22% | -5.20% to +1.51% | 8/12 |
| Calculator repeat | 1,957.79 | 698.82 | 699.40 | 696.52 | 695.76 | 2,157.78 | -1.20% | -6.19% to +0.20% | 9/12 |
| Calculator CPU | 10,875.00 | 5,710.94 | 5,734.38 | 5,679.69 | 5,734.38 | 15,023.44 | +0.67% | -1.91% to +2.51% | 5/12 |
| FileManager whole | 19,771.46 | 10,636.47 | 10,716.37 | 10,647.39 | 10,711.09 | 27,212.80 | +0.17% | -0.49% to +2.99% | 5/12 |
| FileManager startup | 10,678.23 | 6,009.15 | 6,110.37 | 6,024.47 | 6,113.25 | 15,608.97 | +1.82% | -1.21% to +6.54% | 3/12 |
| FileManager first | 4,433.81 | 2,461.56 | 2,481.47 | 2,456.57 | 2,473.01 | 5,818.98 | -0.10% | -1.61% to +1.26% | 6/12 |
| FileManager repeat | 2,188.89 | 946.62 | 925.17 | 918.75 | 933.37 | 2,482.29 | -1.30% | -3.94% to +2.42% | 7/12 |
| FileManager CPU | 18,960.94 | 10,210.94 | 10,203.13 | 10,187.50 | 10,281.25 | 26,031.25 | +0.93% | -0.31% to +3.92% | 3/12 |
| TapLamp whole | 3,297.17 | 2,395.07 | 2,333.30 | 2,392.28 | 2,408.58 | 4,848.06 | +0.61% | -1.86% to +3.23% | 4/12 |
| TapLamp startup | 2,913.50 | 2,023.41 | 1,967.76 | 2,009.36 | 2,035.28 | 4,395.21 | +0.61% | -2.19% to +2.92% | 3/12 |
| TapLamp first | 96.47 | 70.50 | 68.97 | 69.40 | 70.57 | 120.43 | -0.21% | -6.67% to +1.09% | 7/12 |
| TapLamp repeat | 74.71 | 69.98 | 70.09 | 70.21 | 69.94 | 70.34 | -0.26% | -0.85% to +0.91% | 7/12 |
| TapLamp CPU | 3,078.13 | 2,156.25 | 2,109.38 | 2,054.69 | 2,148.44 | 4,523.44 | -0.40% | -3.62% to +4.55% | 6/12 |

- **Calculator 1.1.1 (3)** performs `7 + 5 =`, clears with AC and repeats. **FileManager 1.3.3 (27)** opens Settings, goes back to My Files and opens Settings a second time. Both are SwiftUI and UIKit release applications. TapLamp toggles on, off and on as a separate UIKit fixture. [Case definitions](../iNT/tools/experiments/region/phase_cases.json) include the archive hashes, actions, expected output and final RGB digests.
- **Startup** starts immediately before launcher creation and ends when the observer reads the first guest frame submission marker from the inherited stderr stream. The interval includes process creation, staging, opening the translation cache and guest launch. It includes pipe and observer scheduling overhead. Screen presentation time is outside this metric.
- **Whole** spans the same start through process exit, including input, reset, screenshot output, shutdown and cache publication. IPA installation, copying an existing warm pack into a clean directory and external image verification occur outside timing.
- **First** and **repeat** run from the first touch down in that action through its final guest submission. Gaps between taps count. Reset is excluded. **CPU** adds Windows job user and kernel time across the launcher and descendants. Host process cycles are sampled separately from the executable identified in that job. Cycle totals can vary with CPU frequency.
- Paired changes are the median log ratio in matched groups converted back to percent. Ratios of the unpaired column medians can differ. Each case has 12 observations apiece for O and R, six apiece for B and C, and four apiece for Unicorn and WSM. External medians describe these specific configurations.

## Individual paths on the SwiftUI applications

The isolation pass changes one switch on the new executable at a time. Each of six blocks includes the triples `7B8` and `9BC` or their reverses, alternating by application and block. Here **C** enables P9 alone with an empty directory, and **9** enables P9 alone with a prewarmed snapshot. Each contrast uses six groups. The primary estimate includes every group.

| Application and window | Compared with off unless noted | Change | 96.88% interval | Faster | Quiet (n) | Omit one block |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | P7 | -0.14% | -2.96% to +6.93% | 3/6 | -0.14% (6) | -0.43% to +0.15% |
| Calculator whole | P8 | -1.07% | -5.20% to +6.97% | 3/6 | -1.07% (6) | -2.85% to +0.75% |
| Calculator whole | P9 warm | +0.08% | -1.90% to +3.99% | 3/6 | +0.08% (6) | -0.58% to +0.75% |
| Calculator whole | P9 cold | -0.98% | -3.90% to +3.34% | 3/6 | -0.98% (6) | -2.40% to +0.45% |
| Calculator whole | P9 warm vs cold | +0.85% | -3.75% to +5.91% | 2/6 | +0.85% (6) | +0.83% to +0.87% |
| Calculator startup | P7 | +0.53% | -1.77% to +5.43% | 2/6 | +0.53% (6) | +0.31% to +0.74% |
| Calculator startup | P8 | -0.77% | -4.40% to +7.22% | 3/6 | -0.77% (6) | -3.08% to +1.60% |
| Calculator startup | P9 warm | +0.16% | -4.56% to +4.08% | 3/6 | +0.16% (6) | -1.64% to +1.99% |
| Calculator startup | P9 cold | -1.07% | -10.19% to +4.90% | 3/6 | -1.07% (6) | -2.32% to +0.19% |
| Calculator startup | P9 warm vs cold | +0.51% | -1.76% to +6.27% | 2/6 | +0.51% (6) | +0.32% to +0.70% |
| Calculator first | P7 | -0.29% | -9.52% to +15.15% | 3/6 | -0.29% (6) | -1.02% to +0.44% |
| Calculator first | P8 | -2.17% | -10.64% to +4.27% | 3/6 | -2.17% (6) | -6.43% to +2.29% |
| Calculator first | P9 warm | -2.94% | -4.57% to +12.51% | 4/6 | -2.94% (6) | -3.45% to -2.43% |
| Calculator first | P9 cold | +1.15% | -6.47% to +8.40% | 3/6 | +1.15% (6) | -0.05% to +2.37% |
| Calculator first | P9 warm vs cold | +3.13% | -11.96% to +8.95% | 2/6 | +3.13% (6) | +3.02% to +3.23% |
| Calculator repeat | P7 | -0.93% | -4.07% to +3.72% | 4/6 | -0.93% (6) | -1.69% to -0.17% |
| Calculator repeat | P8 | -1.51% | -5.23% to +9.74% | 5/6 | -1.51% (6) | -2.37% to -0.64% |
| Calculator repeat | P9 warm | +2.27% | -10.30% to +14.68% | 3/6 | +2.27% (6) | -0.75% to +5.39% |
| Calculator repeat | P9 cold | -0.42% | -6.33% to +16.10% | 4/6 | -0.42% (6) | -0.63% to -0.22% |
| Calculator repeat | P9 warm vs cold | -0.46% | -4.24% to +6.05% | 4/6 | -0.46% (6) | -0.53% to -0.39% |
| FileManager whole | P7 | -0.13% | -1.28% to +6.20% | 4/6 | -0.13% (6) | -0.15% to -0.12% |
| FileManager whole | P8 | +0.79% | -1.62% to +3.70% | 1/6 | +0.79% (6) | +0.70% to +0.89% |
| FileManager whole | P9 warm | +0.47% | -5.88% to +4.35% | 3/6 | +0.47% (6) | -0.20% to +1.15% |
| FileManager whole | P9 cold | +0.07% | -6.69% to +2.15% | 2/6 | +0.07% (6) | +0.00% to +0.14% |
| FileManager whole | P9 warm vs cold | +0.65% | -2.30% to +4.35% | 2/6 | +0.65% (6) | +0.42% to +0.88% |
| FileManager startup | P7 | -0.15% | -1.30% to +13.24% | 3/6 | -0.15% (6) | -0.51% to +0.21% |
| FileManager startup | P8 | +1.31% | -1.43% to +7.41% | 2/6 | +1.31% (6) | +1.14% to +1.48% |
| FileManager startup | P9 warm | +1.10% | -7.95% to +3.34% | 1/6 | +1.10% (6) | +1.04% to +1.16% |
| FileManager startup | P9 cold | +0.15% | -7.86% to +3.25% | 2/6 | +0.15% (6) | +0.08% to +0.22% |
| FileManager startup | P9 warm vs cold | +0.29% | -2.02% to +3.60% | 3/6 | +0.29% (6) | -0.09% to +0.68% |
| FileManager first | P7 | +1.05% | -0.98% to +2.76% | 2/6 | +1.05% (6) | +0.90% to +1.20% |
| FileManager first | P8 | +1.36% | -0.93% to +3.65% | 2/6 | +1.36% (6) | +1.10% to +1.62% |
| FileManager first | P9 warm | -0.27% | -3.51% to +7.66% | 3/6 | -0.27% (6) | -1.03% to +0.50% |
| FileManager first | P9 cold | -0.15% | -9.09% to +2.02% | 3/6 | -0.15% (6) | -0.36% to +0.07% |
| FileManager first | P9 warm vs cold | +1.86% | -2.99% to +7.59% | 2/6 | +1.86% (6) | +0.86% to +2.87% |
| FileManager repeat | P7 | -3.64% | -8.90% to +1.30% | 4/6 | -3.64% (6) | -3.80% to -3.48% |
| FileManager repeat | P8 | -3.62% | -9.20% to +15.14% | 4/6 | -3.62% (6) | -3.73% to -3.51% |
| FileManager repeat | P9 warm | -0.90% | -6.38% to +11.65% | 3/6 | -0.90% (6) | -3.39% to +1.65% |
| FileManager repeat | P9 cold | -0.61% | -4.74% to +2.19% | 3/6 | -0.61% (6) | -1.97% to +0.76% |
| FileManager repeat | P9 warm vs cold | +0.83% | -4.50% to +9.75% | 1/6 | +0.83% (6) | +0.78% to +0.88% |

The secondary contrasts below use the independent final schedule. Here C and R both have P7 and P8 enabled. Comparing cold and warm captures the difference between training and reusing the cache. Comparing warm with off removes the change in executable from the comparison.

| Application and window | Cold vs prior | 96.88% interval | Warm vs cold | 96.88% interval | Warm vs off | 96.88% interval |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | -1.02% | -1.75% to +0.93% | +1.85% | +1.05% to +4.95% | +0.84% | -7.15% to +2.86% |
| Calculator startup | -0.81% | -2.41% to +0.27% | +2.60% | +1.62% to +8.00% | +1.62% | -10.02% to +3.71% |
| Calculator repeat | -1.38% | -5.91% to +3.49% | -0.36% | -3.86% to +1.88% | -0.92% | -7.01% to +2.35% |
| Calculator host cycles | -0.94% | -1.60% to +1.05% | +1.37% | +0.14% to +4.39% | -0.23% | -7.37% to +2.77% |
| FileManager whole | -0.38% | -2.62% to +2.57% | +0.67% | -1.13% to +13.59% | +0.81% | -2.46% to +4.91% |
| FileManager startup | -0.57% | -3.40% to +6.87% | +1.76% | -1.42% to +5.03% | +2.71% | -4.37% to +6.51% |
| FileManager repeat | -3.50% | -8.47% to -0.51% | +1.17% | -1.87% to +45.05% | +1.12% | -0.88% to +1.35% |
| FileManager host cycles | -0.89% | -1.34% to +1.40% | +0.71% | -0.07% to +12.61% | +1.15% | -0.93% to +5.71% |
| TapLamp whole | -0.59% | -3.07% to +1.42% | +1.84% | -2.64% to +3.90% | +2.60% | -0.94% to +3.75% |
| TapLamp startup | -0.68% | -4.06% to +0.93% | +2.27% | -2.96% to +5.23% | +2.48% | -1.66% to +3.88% |
| TapLamp repeat | +0.54% | -1.26% to +1.67% | -0.16% | -1.42% to +1.48% | -0.51% | -2.48% to +0.92% |
| TapLamp host cycles | -0.57% | -4.00% to +2.61% | +1.65% | -3.25% to +4.73% | +1.28% | -2.08% to +2.63% |

## Compiler paths and coverage

### P7. SIMD memory copies

Single 128-bit transfers use the existing checked vector memory operation when the guest register width, byte order and memory mode allow it. For compatible loads followed by stores, X1 keeps up to four complete vectors in volatile XMM registers. The source still updates architectural state. Both transfers keep their own TLB checks. A slow load restores the forwarded lanes from architectural state before continuing. A store fault therefore observes the completed load. Labels, calls, intervening vector operations, duplicate registers or a different lane order prevent forwarding. The [implementation](../iNT/tools/experiments/region/x1-copy.inc) runs inside a single translated block.

### P8. Scheduling, polling and exits

The x64 entry guard folds a separate zero-extension and OR into one word-sized memory OR. This combines the exit bit with the instruction overflow bit in the scratch register, preserves the upper block count and leaves the stored charge unchanged. The scheduler still polls at the original boundaries. Thread quantum, clock checks, stop requests and fault callbacks are unchanged. The experiment targets the repeated check at block entry. It does not reschedule SwiftUI tasks.

[Counter runs](ios-x1-roadmap3-flow.csv) enable P7 and P8 without startup packs. The counts include bytes forwarded through the fast store path, completed entries through the compact guard and translations recorded in the instrumented window. The launch window for these counters starts at the first host profile marker. Use the separate wall-clock startup column above for latency.

| Application and window | Bytes forwarded | Compact entries | Translations |
| --- | ---: | ---: | ---: |
| Calculator launch | 10,165,648 | 118,519,060 | 287,741 |
| Calculator first | 15,731,872 | 71,365,794 | 41,921 |
| Calculator repeat | 14,725,024 | 59,707,783 | 255 |
| FileManager launch | 17,650,848 | 229,439,054 | 378,132 |
| FileManager first | 8,285,008 | 89,558,721 | 73,583 |
| FileManager repeat | 3,564,048 | 50,110,341 | 214 |

[Small loops](../iNT/tools/experiments/region/bench-roadmap3.c) use the same engine archive, 4,096 warm-up iterations and 2,097,152 measured iterations per run, alternating switch order across 12 pairs. Values are Windows thread cycles per iteration. [Raw counts](ios-x1-roadmap3-loops.csv) include every trial.

| Loop | Off | On | Paired change | 96.14% interval | Faster |
| --- | ---: | ---: | ---: | ---: | ---: |
| Q16 | 8.28 | 6.14 | -21.73% | -29.13% to -13.59% | 12/12 |
| Q32 | 7.99 | 8.86 | +10.31% | -11.52% to +18.97% | 4/12 |
| Q64 | 9.39 | 8.60 | -8.15% | -11.76% to -4.78% | 12/12 |
| Poll | 3.21 | 3.18 | +0.30% | -3.05% to +22.09% | 6/12 |

The 16-byte and 64-byte loops improved in all twelve pairs. The 32-byte estimate moved in the other direction and has a wide interval. The isolated polling loop also has no clear improvement. Loop savings did not translate proportionally to application time.

### P9. Persistent startup cache

The opt-in [startup pack](../iNT/tools/experiments/region/x1-cache.c) replaces repeated per-leaf file operations with a bounded, user-protected image. The format holds up to 1,024 records. At most 512 are straight-line integer bodies. The reader validates the sealed image, build version, length and keys before reconstructing an in-memory index. [Body replay](../iNT/tools/experiments/region/x1-prewarm.inc) requires a compatible x64 feature set, the original address, translation flags, every guest instruction and an eligible operation sequence. The backend rebuilds local jumps, exits, fault metadata and polls. No guest state or patched host addresses are persisted. A changed instruction falls back to ordinary translation.

Each app has a separate snapshot. One unscored launch per case trains each schedule. The runner copies that same snapshot for every warm run. Small changes in which leaves are encountered can still result in additional records at shutdown. The following ranges are from the final warm launches. **Leaf hits** count lookups, while **prepared** and **replayed** count integer bodies made available and accepted, respectively.

| Application | Launches | Loaded records | Leaf hits | Prepared | Replayed | Added |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator | 12 | 522 | 69–70 | 512 | 512 | 0 |
| FileManager | 12 | 522 | 81–82 | 512 | 512 | 0 |
| TapLamp | 12 | 521 | 59–60 | 512 | 512 | 0 |

Even 512 reused integer bodies are few compared with the hundreds of thousands of translation events in the separate launch profiles. The cache still decodes instructions for matching, validates the pack and rebuilds local edges. Prewarming a record is not a guarantee of a time saving.

#### Cost before executing guest code

The [setup benchmark](../iNT/tools/experiments/region/bench_prewarm.py) measures only `iuwp_enable_identity_ram` using the Windows performance counter. Each application has 12 pairs of fresh processes on logical CPU 4, alternating order and using the same trained snapshot as the comparison. The timed section includes first use of Windows data protection and rebuilding the index. It excludes launcher creation, staging and guest translation. [Setup samples](ios-x1-roadmap3-setup.csv) record the loaded and prepared counts.

| Application | Off (ms) | Prewarm (ms) | Paired difference (ms) | 96.14% interval (ms) |
| --- | ---: | ---: | ---: | ---: |
| Calculator | 0.044 | 20.207 | 20.163 | 19.757 to 20.764 |
| FileManager | 0.044 | 20.120 | 20.076 | 19.736 to 20.583 |
| TapLamp | 0.043 | 5.526 | 5.483 | 5.307 to 6.082 |

The 512 replays amount to less than 0.2% of the translation count in each SwiftUI launch profile. This is a comparison of scale across separate runs. The roughly 20 ms setup cost accounts for only part of the observed startup difference. These measurements cannot attribute the remaining difference to a particular code path.

## Load and run order

The runner pins the launcher and descendants to logical CPU 4, checks the inherited affinity, records process cycles, and estimates competing activity by subtracting job CPU time from core and system busy time. These measurements cover the launch as a whole. They cannot fully separate frequency changes, short bursts during an interaction or thermal effects.

| Schedule | Launches | Submissions | Other core use | Other system use | System mean |
| --- | ---: | ---: | ---: | ---: | ---: |
| Isolation | 72 | 504 | 1.07–7.25% | 6.77–16.55% | 9.59% |
| Final | 132 | 792 | 0.00–9.18% | 6.60–29.13% | 9.79% |
| First block repeated | 24 | 144 | 0.99–9.33% | 6.46–21.30% | 9.70% |

Each final block contains `BOR` and `RCO` or their reverses, giving both O/R orders within every block. The external engines alternate order in four blocks. Groups are shuffled with seed 731209. Timed runs are sequential, without compilation, host profiling or other benchmarks running alongside them.

- **Stable** requires both core background estimates at or below 10% and a difference in system load of at most 10 percentage points. **Quiet** also requires other system activity below 20% on both launches. These checks depend only on load.
- **By block** averages the two opposite-order log ratios within each block before taking the median. **Omit one block** gives the range of paired estimates when removing each of the six complete blocks in turn. It measures sensitivity, with no selection of a preferred subset.
- The central sign intervals use order statistics three and ten for twelve pairs, and the entire range for six. Coverage assumes independent observations. Shared controls, multiple metrics and correlation over time limit the strength of individual findings.

| Application and window | Warm vs prior | By block | Block interval | Stable (n) | Quiet (n) | Omit one block | Warm first | Prior first |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | +0.61% | +0.18% | -1.08% to +2.66% | +0.61% (12) | +0.60% (11) | +0.44% to +0.75% | +0.99% | +0.12% |
| Calculator startup | +1.30% | +1.54% | -0.61% to +3.05% | +1.30% (12) | +1.16% (11) | +1.06% to +1.66% | +2.44% | +0.96% |
| Calculator first | -0.22% | -1.31% | -4.24% to +3.01% | -0.22% (12) | -0.36% (11) | -0.42% to -0.05% | +0.40% | -1.48% |
| Calculator repeat | -1.20% | -1.11% | -8.72% to +0.27% | -1.20% (12) | -0.50% (11) | -2.05% to -0.47% | -1.36% | -1.17% |
| Calculator CPU | +0.67% | +0.06% | -0.81% to +1.96% | +0.67% (12) | +0.27% (11) | -0.00% to +1.08% | +0.67% | +0.41% |
| Calculator host cycles | +0.39% | -0.10% | -0.46% to +1.11% | +0.39% (12) | +0.22% (11) | +0.21% to +0.58% | +0.63% | +0.21% |
| FileManager whole | +0.17% | +1.35% | -1.06% to +6.90% | +0.17% (12) | +0.17% (12) | +0.01% to +1.36% | +2.71% | +0.01% |
| FileManager startup | +1.82% | +3.73% | -2.24% to +4.61% | +1.82% (12) | +1.82% (12) | +1.44% to +2.56% | +4.74% | +1.09% |
| FileManager first | -0.10% | -0.03% | -2.85% to +8.08% | -0.10% (12) | -0.10% (12) | -0.91% to +0.69% | -1.10% | +0.69% |
| FileManager repeat | -1.30% | -2.40% | -3.19% to +19.42% | -1.30% (12) | -1.30% (12) | -2.52% to +0.39% | -0.86% | -1.30% |
| FileManager CPU | +0.93% | +1.47% | -1.22% to +7.59% | +0.93% (12) | +0.93% (12) | +0.54% to +0.99% | +2.48% | +0.54% |
| FileManager host cycles | +0.16% | +1.26% | -0.83% to +6.43% | +0.16% (12) | +0.16% (12) | -0.03% to +0.86% | +2.85% | -0.36% |
| TapLamp whole | +0.61% | +0.12% | -1.64% to +3.99% | +0.61% (12) | +0.72% (11) | +0.38% to +0.77% | +0.61% | -0.53% |
| TapLamp startup | +0.61% | +0.29% | -1.83% to +4.02% | +0.61% (12) | +0.86% (11) | +0.22% to +0.91% | +0.66% | -0.68% |
| TapLamp first | -0.21% | -1.50% | -14.13% to +3.25% | -0.21% (12) | -0.28% (11) | -0.39% to -0.05% | +0.38% | -0.39% |
| TapLamp repeat | -0.26% | -0.12% | -0.94% to +0.85% | -0.26% (12) | -0.07% (11) | -0.57% to +0.10% | +0.59% | -0.61% |
| TapLamp CPU | -0.40% | +0.53% | -4.21% to +3.35% | -0.40% (12) | +0.71% (11) | -1.84% to +0.72% | +2.61% | -1.84% |
| TapLamp host cycles | +0.31% | +0.20% | -1.97% to +2.96% | +0.31% (12) | +0.33% (11) | +0.23% to +0.36% | +0.90% | -0.58% |

The initial comparison block included 29.13% competing system activity during one Calculator run. A separate [24-launch repeat](ios-x1-roadmap3-replay.csv) used identical snapshot hashes and group order. The [sensitivity analysis](ios-x1-roadmap3-rechecked.csv) replaces that whole first block while retaining the other five. The primary estimates above retain the original schedule.

| Application and window | Original | With repeated block | 96.14% interval | Quiet (n) |
| --- | ---: | ---: | ---: | ---: |
| Calculator whole | +0.61% | +0.61% | -1.83% to +1.11% | +0.61% (12) |
| Calculator startup | +1.30% | +1.30% | -1.04% to +2.64% | +1.30% (12) |
| Calculator repeat | -1.20% | -0.47% | -2.20% to +0.50% | -0.47% (12) |
| FileManager whole | +0.17% | +0.27% | -0.49% to +2.48% | +0.27% (12) |
| FileManager startup | +1.82% | +1.72% | -1.21% to +5.08% | +1.72% (12) |
| FileManager repeat | -1.30% | -1.26% | -4.10% to +2.42% | -1.26% (12) |
| TapLamp whole | +0.61% | +0.77% | -0.56% to +3.63% | +0.77% (12) |
| TapLamp startup | +0.61% | +0.91% | -0.51% to +4.00% | +0.91% (12) |
| TapLamp repeat | -0.26% | -0.08% | -0.85% to +0.91% | -0.08% (12) |

The other system load averaged 14.16% in the original first block and 9.70% in the repeat. Calculator startup was slower than the same build with a cold cache in all six primary pairs (+2.60%). Against prior X1, the initial Calculator startup interval excluded zero but the interval with the repeated block crossed zero. The repeat also reduced the estimated Calculator interaction benefit from 1.20% to 0.47%. These results do not establish a general SwiftUI speedup. Keep P7 independently selectable for further copy testing, and measure P9 preparation costs alongside translation savings before expanding its coverage.

## Versions and verification

Tests used offline iNT Application Mode on the available Windows 11 Pro x64 build 26300 host, Intel Core Ultra 5 225H, PowerShell 7.7.0, Zig 0.14.1 and iOS 27.3 (24C69). Windows 10 was unavailable. The tests ran without notifyd or pasteboard. System Mode was unchanged.

| Component | Version and SHA-256 prefix |
| --- | --- |
| Unicorn | iNT build of the latest stable [Unicorn 2.1.4](https://github.com/unicorn-engine/unicorn/releases/tag/2.1.4) at the time of this test, `2CAD442C575C2CC6` |
| WSM | [WSM vendor pin](https://github.com/teamCreating/wsm/tree/95ba711142ab6847c0d8241c1a1dc85e673ce93b/vendor) for [Dynarmic f731984](https://github.com/yushu789/dynarmic/tree/f73198472ce627e58ede463caaacba3558f4741c), JIT authentication and a 35-bit page table, `D81037D80AA5A908`, DLL `8607C42B4BCDDECD` |
| Prior X1 | `501569f`, `7DB0B320618B2B5A` |
| Roadmap X1 | `4FB14D06E8141033`. Both X1 builds link the same clean launcher, desktop and host adapter objects against their respective engine archives. |
| Shared runtime | UIKit `024CE6412862A2AC`, phase DLL `1B6C1BB1E418619D` |

All 228 timed launches completed with 1,440 expected guest submission markers. The action sequences, exit status, output dimensions and final RGB hashes matched. Image checks cover the last frame only. The SwiftUI runs logged an existing saved-state permission warning and FileManager also reported fallback fonts. TapLamp ran without those warnings. Six additional untimed runs checked decimal entry and appearance changes with the new group alone (cold and warm) and with the first two groups enabled (cold). They matched the expected final hashes and submission counts of 20 and 7, respectively.

The engine passed 1,524 differential cases including 48 SIMD and 20 polling cases. Additional tests covered overlapping transfers, unmapped page crossings, rejected instruction sequences, callbacks, budget exhaustion and resumed PCs. Cache checks covered an altered second instruction at an unchanged address, invalidation, corrupt or locked snapshots and concurrent publication. The application engine fixtures passed in both switch configurations (19 cases), as did the 36 Python tests. The earlier comparison summaries regenerated byte for byte.

An earlier development build without integer-body prewarming failed one Calculator image check. The number displayed was 12, with 176 differing pixels in the plus-button area. The cause remains unconfirmed. No tolerance, masking or reference image change was applied. The development run is outside the measured samples.

## Reproduction

For a local launch use [the region host](../iNT/tools/experiments/region/README.md) and an existing trusted, private cache directory per application. The first run trains the snapshot. Set the following environment variables for that launcher only, using the directory of your choice for `$privateCache`.

```powershell
$env:IUWP_X1_ROADMAP3 = "1"
$env:IUWP_REGION_CACHE = $privateCache
```

The individual overrides are `IUWP_X1_COPY`, `IUWP_X1_POLL` and `IUWP_X1_PREWARM`. Setting `IUWP_X1_PACK_REPORT=1` emits the pack counters at shutdown. All experiments remain opt-in. The older `IUWP_X1_STAGE3` switch retains its historical meaning.

Regenerate the estimates from the published CSV files in PowerShell 7 from the project root.

```powershell
$tools = "iNT/tools/experiments/region"
$python = "iNT/.venv/Scripts/python.exe"
$output = ".local/x1-roadmap-reproduction"
New-Item -ItemType Directory -Force -Path $output | Out-Null
& $python -B "$tools/roadmap3_report.py" --isolate docs/ios-x1-roadmap3-isolate-runs.csv `
    --only Calculator FileManager --compare docs/ios-x1-roadmap3-runs.csv `
    --replay docs/ios-x1-roadmap3-replay.csv --output "$output/study"
```

For fresh measurements prepare the [authorized IPAs, fixture and runtime](ios-x1-phases.md), standard iNT and WSM hosts and a saved prior X1 build from `501569f`. Set `$inputs` to the private archive directory. Use a new output folder for each study and the same available logical CPU throughout. The runner resets experimental environment variables before applying each configuration.

```powershell
$sysroot = (Get-Content "iNT/.cache/application-sysroot.txt" -Raw).Trim()
$new = "iNT/build/x1-roadmap3"
& "$tools/build.ps1" -Output $new
$base = @("--original", "iNT/build/x1-stage3/iuwp.exe", "--candidate", "$new/iuwp.exe",
          "--unicorn", "iNT/build/iuwp.exe", "--wsm", "iNT/build/iuwp-dynarmic.exe",
          "--sysroot", $sysroot, "--inputs", $inputs, "--core", "4")
& $python -B "$tools/roadmap3_runs.py" isolate @base --only Calculator FileManager --output "$output/isolate"
& $python -B "$tools/roadmap3_runs.py" compare @base --output "$output/compare"
& $python -B "$tools/roadmap3_runs.py" compare @base --repeat-first-block "$output/compare" --output "$output/replay"
& $python -B "$tools/roadmap3_report.py" --isolate "$output/isolate/samples.csv" `
    --only Calculator FileManager --compare "$output/compare/samples.csv" `
    --replay "$output/replay/samples.csv" --verify-logs --output "$output/study"
& $python -B -m unittest discover -s $tools
$zig = "iNT/.venv/Lib/site-packages/ziglang/zig.exe"
& $zig cc -target x86_64-windows-gnu -O2 "-I$new/include" "$tools/bench-roadmap3.c" `
    "$new/unicorn.a" -lcrypt32 -lbcrypt -o "$output/loops.exe"
& "$output/loops.exe" > "$output/loops.csv"
& $python -B "$tools/bench_prewarm.py" "$output/loops.exe" "$output/compare" "$output/setup.csv"
& $python -B "$tools/stage1_report.py" "$output/diagnostics" --region "$new/iuwp.exe" `
    --inputs $inputs --sysroot $sysroot --output "$output/flow" --roadmap3
```

Keep private logs, startup snapshots, binaries, system images and application payloads out of version control.
