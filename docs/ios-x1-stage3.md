# X1 follow-up on register carry, ARC and dynamic dispatch

**Numbering correction.** The labels P7, P8 and P9 in this historical
experiment refer to extensions of roadmap P2, P4 and P5 respectively.
The old switch names and CSV identifiers remain unchanged for reproduction.
See [roadmap phase three](ios-x1-roadmap3.md) for SIMD copies, scheduling
and persistent startup caches.

**Keep the three new paths opt-in.** Compared with the previous default X1, enabling all three changed paired whole-run time by **+0.29% on Calculator** and **−0.49% on FileManager**. Both intervals include zero. The host cycle changes were −0.06% and −0.49%, also inconclusive. The new build was substantially faster than both external engines on these two workloads. Most of that advantage already existed in the prior X1.

The choice of baseline matters. Compared with **the prior experimental P3–P6 configuration**, the new group cut FileManager whole time by 2.03% and first interaction time by 2.87%, each in six out of six pairs. The repeat interval spans zero. Calculator did not show a clear change against that baseline. Keep the defaults as the primary comparison for a rollout decision.

[Combined engine and switch table](ios-x1-stage3-table.csv) · [Final raw launches](ios-x1-stage3-runs.csv) · [All matched estimates](ios-x1-stage3-summary.csv)

## Same actions on each engine

All times are medians in milliseconds. Lower is faster. **Prior** is the saved X1 executable at `6bb84fa` with its defaults (O). **Prior P3–P6** enables the previous experimental group on that same executable (L). **New off** runs the new executable with all experimental groups disabled (B). **New P7–P9** runs that executable with only the three new switches enabled (R). The release host and the two older experimental groups retain their previous defaults.

| App and window | Unicorn | Prior | Prior P3–P6 | New off | New P7–P9 | WSM | R vs O | 96.14% interval | R faster |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | 11,052.23 | 5,896.49 | 5,859.75 | 5,943.07 | 5,903.55 | 15,488.28 | +0.29% | -2.08% to +1.25% | 5/12 |
| Calculator first | 2,592.55 | 1,133.90 | 1,133.96 | 1,157.86 | 1,138.27 | 3,223.74 | +0.60% | -1.63% to +5.67% | 6/12 |
| Calculator repeat | 1,985.56 | 696.83 | 694.82 | 700.94 | 695.69 | 2,191.39 | -0.13% | -0.87% to +0.91% | 7/12 |
| Calculator CPU | 10,859.38 | 5,710.94 | 5,695.31 | 5,726.56 | 5,664.06 | 15,015.63 | -1.09% | -1.64% to +0.55% | 9/12 |
| FileManager whole | 19,388.47 | 10,469.09 | 10,797.18 | 10,508.44 | 10,495.25 | 27,179.34 | -0.49% | -2.14% to +0.90% | 6/12 |
| FileManager first | 4,416.97 | 2,417.78 | 2,496.56 | 2,423.27 | 2,409.95 | 5,773.52 | -0.20% | -1.78% to +0.59% | 7/12 |
| FileManager repeat | 2,123.36 | 953.62 | 935.96 | 937.87 | 942.56 | 2,525.20 | -0.22% | -7.26% to +5.27% | 6/12 |
| FileManager CPU | 18,914.06 | 10,257.81 | 10,320.31 | 10,164.06 | 10,218.75 | 26,281.25 | -0.46% | -3.63% to +1.55% | 6/12 |
| TapLamp whole | 3,258.41 | 2,349.54 | 2,364.18 | 2,288.81 | 2,343.10 | 4,664.07 | -0.13% | -2.17% to +1.58% | 6/12 |
| TapLamp first | 74.93 | 70.25 | 70.54 | 67.70 | 70.37 | 117.61 | +0.37% | -3.26% to +7.22% | 5/12 |
| TapLamp repeat | 74.60 | 70.36 | 69.92 | 70.24 | 70.59 | 70.00 | +0.29% | -0.37% to +0.90% | 4/12 |
| TapLamp CPU | 3,046.88 | 2,117.19 | 2,156.25 | 2,093.75 | 2,140.63 | 4,406.25 | 0.00% | -1.48% to +2.94% | 5/12 |

- **Calculator 1.1.1 (3)** enters `7 + 5 =`, clears with AC and repeats. **FileManager 1.3.3 (27)** opens Settings, returns to My Files and reopens Settings. These are release IPAs combining SwiftUI and UIKit. **TapLamp** toggles on, off and on. It is a UIKit fixture, reported separately from the two SwiftUI workloads. [Inputs, hashes, actions and expected images](../iNT/tools/experiments/region/phase_cases.json).
- **Whole** covers launcher creation through exit, including runtime staging, launch, both actions, reset, final image output and shutdown. Each fresh installation and the external pixel check fall outside this interval. **First** and **repeat** span the first touch down of the action to its final guest frame submission, including gaps between taps and excluding reset. Physical display time was outside the test.
- **CPU** is aggregate user and kernel time for the launcher and its descendants in a Windows job. The final schedule also records [process cycles](https://learn.microsoft.com/en-us/windows/win32/api/realtimeapiset/nf-realtimeapiset-queryprocesscycletime) for the engine alone. The runner identifies the process by its full executable path in that job and holds its handle through exit. Cycle totals are sensitive to frequency changes and measure neither guest instructions nor elapsed milliseconds.
- Only matched observations estimate the X1 changes. Their percentages use the median of the log time ratios within groups, converted back to a percentage. Dividing the two displayed medians can give a different result. The external medians provide context. Each app has 12 runs apiece for O and R, six apiece for B and L, and four apiece for Unicorn and WSM.

## Isolating each compiler change

All comparisons here use the **same new executable**. Each of the six blocks contains `7B8` and `9BR`, or the reverse. The two adjacent comparisons in a triple share the control. Each individual switch is tested alone. The combined measurement captures interactions, so adding up the three percentages would be misleading.

| App and window | Enabled | vs B | 96.88% interval | Faster | Quiet (n) | With replay | Replay interval |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | P7 | -0.22% | -6.18% to +6.36% | 3/6 | -0.22% (6) | -2.10% | -6.18% to +2.97% |
| Calculator whole | P8 | -1.04% | -5.38% to +13.50% | 4/6 | -1.61% (5) | -1.26% | -5.38% to +0.02% |
| Calculator whole | P9 | -0.66% | -11.83% to +0.49% | 5/6 | -0.47% (5) | -0.66% | -2.79% to +0.49% |
| Calculator whole | P7–P9 | +1.28% | -1.00% to +3.23% | 2/6 | +2.06% (5) | +0.27% | -1.00% to +2.75% |
| Calculator first | P7 | -1.96% | -8.06% to +28.21% | 4/6 | -1.96% (6) | -4.19% | -8.06% to +2.96% |
| Calculator first | P8 | -1.96% | -5.14% to +27.92% | 4/6 | -3.18% (5) | -3.65% | -5.14% to -0.72% |
| Calculator first | P9 | -1.54% | -10.59% to +5.67% | 5/6 | -1.35% (5) | -1.06% | -4.42% to +5.67% |
| Calculator first | P7–P9 | +1.74% | -7.68% to +7.88% | 2/6 | +1.74% (5) | +1.31% | -7.68% to +7.88% |
| Calculator repeat | P7 | +2.36% | -7.44% to +10.50% | 1/6 | +2.36% (6) | +0.39% | -7.44% to +10.50% |
| Calculator repeat | P8 | +1.72% | -1.28% to +9.33% | 2/6 | +0.25% (5) | +3.29% | -0.08% to +4.53% |
| Calculator repeat | P9 | -5.63% | -21.46% to +0.01% | 5/6 | -4.64% (5) | -5.63% | -7.81% to +0.01% |
| Calculator repeat | P7–P9 | -0.48% | -11.95% to +1.05% | 4/6 | -0.09% (5) | -0.41% | -11.95% to +1.05% |
| FileManager whole | P7 | -1.14% | -4.76% to +1.40% | 5/6 | -1.14% (6) | +0.65% | -3.57% to +2.88% |
| FileManager whole | P8 | -1.96% | -6.03% to +7.39% | 5/6 | -2.31% (5) | -1.13% | -6.03% to +2.71% |
| FileManager whole | P9 | -2.77% | -5.90% to +6.42% | 4/6 | -2.77% (6) | -2.51% | -5.90% to +2.53% |
| FileManager whole | P7–P9 | +2.45% | -4.52% to +50.22% | 3/6 | -2.62% (4) | -0.50% | -4.52% to +11.60% |
| FileManager first | P7 | -2.44% | -10.93% to +0.12% | 5/6 | -2.44% (6) | -0.33% | -5.88% to +4.94% |
| FileManager first | P8 | -0.46% | -9.11% to +6.96% | 4/6 | -0.54% (5) | +0.15% | -9.11% to +2.90% |
| FileManager first | P9 | -2.06% | -7.16% to +5.70% | 4/6 | -2.06% (6) | -3.75% | -7.16% to +5.42% |
| FileManager first | P7–P9 | -1.06% | -9.25% to +56.20% | 3/6 | -2.68% (4) | -2.71% | -9.25% to +0.66% |
| FileManager repeat | P7 | +3.41% | -18.66% to +27.07% | 3/6 | +3.41% (6) | +4.44% | -10.09% to +27.07% |
| FileManager repeat | P8 | -8.10% | -15.30% to +0.83% | 5/6 | -6.89% (5) | -2.80% | -9.28% to +13.86% |
| FileManager repeat | P9 | -6.09% | -32.15% to +10.52% | 4/6 | -6.09% (6) | -6.09% | -32.15% to +34.33% |
| FileManager repeat | P7–P9 | -7.82% | -37.17% to +77.97% | 4/6 | -7.82% (4) | -7.82% | -37.17% to +3.72% |

P9 gave the most consistent point estimates for repeated interaction across both IPAs. The intervals include zero on both applications. P7 and P8 were effective on the isolated loops below, with mixed results on the release workloads. In particular, P7 alone had a higher repeat time on both apps and P8's repeat estimate changed considerably for FileManager on replay.

[All isolation runs](ios-x1-stage3-isolate-runs.csv) · [Original estimates](ios-x1-stage3-isolate.csv) · [Repeated blocks](ios-x1-stage3-replay.csv) · [Sensitivity estimates](ios-x1-stage3-rechecked.csv)

### Independent P9 follow-up

The two initial repeat estimates prompted a fresh comparison of P9 alone against B on the same executable. Each app has six blocks, each containing a pair in both orders. These 48 additional launches use the same processor and the final schedule's cycle timer. The estimates are separate from the original six pairs per app.

| App and window | P9 vs B | 96.14% interval | Faster | By block | Quiet (n) | Omit one block |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | -0.77% | -2.00% to +1.60% | 6/12 | -0.45% | -0.77% (12) | -1.71% to +0.27% |
| Calculator first | -0.88% | -4.70% to +3.54% | 7/12 | -0.46% | -0.88% (12) | -1.20% to -0.22% |
| Calculator repeat | +0.23% | -2.17% to +1.02% | 6/12 | +0.29% | +0.23% (12) | -0.28% to +0.79% |
| Calculator CPU | +0.41% | -0.83% to +1.12% | 3/12 | +0.20% | +0.41% (12) | +0.27% to +0.55% |
| Calculator host cycles | -0.64% | -1.49% to +0.67% | 7/12 | -0.29% | -0.64% (12) | -1.07% to +0.13% |
| FileManager whole | -0.94% | -1.64% to -0.24% | 10/12 | -1.07% | -0.94% (12) | -1.09% to -0.93% |
| FileManager first | -0.68% | -2.72% to +0.75% | 9/12 | -0.93% | -0.68% (12) | -0.99% to -0.43% |
| FileManager repeat | +1.29% | -4.93% to +8.08% | 6/12 | +1.60% | +1.29% (12) | -1.35% to +4.43% |
| FileManager CPU | -0.61% | -1.36% to +0.75% | 8/12 | -0.81% | -0.61% (12) | -0.92% to -0.38% |
| FileManager host cycles | -0.89% | -1.38% to -0.33% | 11/12 | -0.91% | -0.89% (12) | -1.00% to -0.75% |

**The apparent 5–6% repeat gain did not recur.** The new repeat estimates were +0.23% and +1.29%, both uncertain. FileManager did show a smaller whole-run signal. P9 finished faster in 10 of 12 pairs, with 0.94% lower elapsed time and 0.89% fewer engine cycles. The six-block interval for elapsed time widens to −1.59% through +0.13%, while the cycle interval remains negative (−1.55% to −0.40%). Calculator's whole-run interval spans zero. This makes P9 the strongest candidate for further work on dispatch-heavy applications. It does not establish a general benefit for SwiftUI.

**Failed attempt.** In an earlier run, Calculator on B (all three disabled) exited normally and submitted all ten frames but its final RGB hash began `3d2bcc3a74cbf9fb` rather than the reference `ebd92ba315398c07`. The temporary frame was already gone. The cause remains unresolved. Stage-three runs now retain a mismatching bitmap next to the private log and still abort on the mismatch. The full follow-up restarted with the original input, hash and schedule. The failed attempt is excluded as a unit. For transparency, its four complete blocks before the failure had repeat changes of −4.15% on Calculator and −2.15% on FileManager (eight pairs each).

[Follow-up launches](ios-x1-stage3-confirm-runs.csv) · [Follow-up estimates](ios-x1-stage3-confirm.csv)

## Separating load and build effects

All schedules used logical CPU 4 and seed 310793. The runner checked launcher affinity and measured busy time on that processor and the entire system, subtracting the job's CPU time. These are estimates over the full run. They cannot rule out short bursts during a tap, thermal drift or cache effects.

| Schedule | Launches | Submissions | Other CPU on core | Other system CPU | System mean |
| --- | ---: | ---: | ---: | ---: | ---: |
| Isolation | 72 | 504 | 0.27–7.93% | 6.19–27.67% | 11.67% |
| Replay | 24 | 168 | 0.81–4.11% | 6.47–10.80% | 8.50% |
| Final | 132 | 792 | 0.00–8.13% | 5.51–15.47% | 8.67% |
| P9 follow-up | 48 | 336 | 0.52–6.07% | 7.11–11.68% | 8.52% |

The first two isolation blocks averaged 15.77% other system CPU. A separate repeat of **both entire blocks** averaged 8.50%. The replay column substitutes these 24 launches for the original 24 and retains blocks 3–6. The original sample remains primary. Even in block 3 one FileManager group went from 9.99% other system CPU on B to 21.69% on R, with elapsed time increasing from 10.42 to 15.65 seconds. That observation stays in both estimates.

The final schedule is independent. Each block includes one permutation of O, L and R per app and a second triple of B, O and R with the opposite O/R order. All six permutations occur once per app. The external engines alternate order in four blocks. A preliminary attempt stopped after two recorded launches when the Windows job had not finished exit accounting. The runner now allows up to one second for accounting to settle after the timer stops. The complete schedule restarted from its first group. No partial group entered the data.

| App and window | R vs O | 96.14% interval | By block | Block interval | Stable (n) | Quiet (n) | R first | O first | Omit one block |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | +0.29% | -2.08% to +1.25% | -0.65% | -1.11% to +4.73% | +0.29% (12) | +0.29% (12) | -1.21% | +1.13% | -0.48% to +0.78% |
| Calculator first | +0.60% | -1.63% to +5.67% | +1.44% | -2.08% to +5.62% | +0.60% (12) | +0.60% (12) | +0.31% | +2.63% | -0.61% to +2.43% |
| Calculator repeat | -0.13% | -0.87% to +0.91% | -0.04% | -3.45% to +2.90% | -0.13% (12) | -0.13% (12) | -0.24% | -0.01% | -0.21% to -0.01% |
| Calculator CPU | -1.09% | -1.64% to +0.55% | -1.03% | -3.30% to +2.01% | -1.09% (12) | -1.09% (12) | -1.09% | -0.96% | -1.09% to -0.96% |
| Calculator host cycles | -0.06% | -1.38% to +1.27% | -0.48% | -0.74% to +3.69% | -0.06% (12) | -0.06% (12) | -0.60% | +0.15% | -0.56% to +0.29% |
| FileManager whole | -0.49% | -2.14% to +0.90% | -0.52% | -5.91% to +3.43% | -0.49% (12) | -0.49% (12) | -0.24% | -0.61% | -1.17% to +0.32% |
| FileManager first | -0.20% | -1.78% to +0.59% | -0.40% | -2.99% to +5.78% | -0.20% (12) | -0.20% (12) | +0.48% | -0.75% | -0.23% to +0.06% |
| FileManager repeat | -0.22% | -7.26% to +5.27% | -0.67% | -10.51% to +7.68% | -0.22% (12) | -0.22% (12) | -1.96% | +2.54% | -1.96% to +2.54% |
| FileManager CPU | -0.46% | -3.63% to +1.55% | -0.92% | -4.23% to +4.09% | -0.46% (12) | -0.46% (12) | -0.23% | -1.22% | -1.22% to +0.38% |
| FileManager host cycles | -0.49% | -1.47% to +0.68% | -0.32% | -4.49% to +3.68% | -0.49% (12) | -0.49% (12) | -0.49% | -0.55% | -0.83% to -0.22% |
| TapLamp whole | -0.13% | -2.17% to +1.58% | -0.74% | -2.42% to +2.52% | -0.13% (12) | -0.13% (12) | -0.13% | -0.63% | -1.31% to +0.45% |
| TapLamp first | +0.37% | -3.26% to +7.22% | +0.04% | -2.99% to +9.09% | +0.37% (12) | +0.37% (12) | -1.86% | +0.46% | -0.06% to +0.46% |
| TapLamp repeat | +0.29% | -0.37% to +0.90% | +0.50% | -0.85% to +1.37% | +0.29% (12) | +0.29% (12) | +0.50% | +0.11% | +0.11% to +0.50% |
| TapLamp CPU | 0.00% | -1.48% to +2.94% | +0.55% | -1.48% to +3.41% | 0.00% (12) | 0.00% (12) | 0.00% | -0.02% | -0.74% to +0.73% |
| TapLamp host cycles | -0.96% | -2.02% to +0.63% | -0.45% | -1.85% to +0.89% | -0.96% (12) | -0.96% (12) | -1.36% | -0.03% | -1.36% to -0.46% |

- **Stable** retains a pair when other CPU on the selected core is at most 10% on both runs and system load differs by at most 10 percentage points. **Quiet** also requires other system CPU below 20% on both runs. The rules use only load. Every completed launch remains in the primary estimate.
- **By block** averages the two opposite-order log ratios in each block before taking the median of the six block values. The two order columns separate runs by which version ran first.
- **Omit one block** gives the range of the paired estimate after removing each of the six whole blocks in turn. This checks sensitivity to bursts that pass the load limits. In the final comparison, all 12 O/R pairs per app met the quiet rule, including FileManager group 46 where system load fell from 15.42% to 12.39% and then to 9.65% across R, O and B. Omitting a block is a sensitivity check only.
- The central sign intervals use the third through tenth ordered changes for twelve pairs and the full range for six. Nominal coverage assumes independent observations and applies individually. Shared controls, temporal correlation and testing multiple outcomes limit generalization. A range spanning zero leaves the direction uncertain.

The next contrasts separate the previously enabled prototype (R vs L), the cost of enabling the new switches within the current executable (R vs B), and the difference between disabled builds (B vs O). Each uses its six matched groups.

| App and window | R vs L | 96.88% interval | R vs B | 96.88% interval | B vs O | 96.88% interval |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator whole | +0.67% | -0.98% to +5.24% | -1.51% | -3.48% to +2.12% | +1.13% | -5.38% to +5.37% |
| Calculator first | +3.47% | -1.27% to +7.55% | -4.80% | -11.03% to +9.71% | +1.84% | -7.45% to +11.38% |
| Calculator repeat | -0.12% | -0.46% to +1.36% | +0.15% | -1.48% to +5.21% | +0.10% | -6.50% to +1.25% |
| Calculator host cycles | +0.27% | -1.18% to +1.94% | -0.41% | -2.29% to +2.02% | +0.55% | -4.26% to +2.96% |
| FileManager whole | -2.03% | -6.88% to -0.16% | -0.48% | -1.31% to +14.48% | -1.63% | -6.62% to +1.51% |
| FileManager first | -2.87% | -4.77% to -0.51% | -0.03% | -2.67% to +12.85% | -0.54% | -2.37% to +3.03% |
| FileManager repeat | +2.04% | -8.54% to +8.94% | -0.60% | -7.03% to +13.04% | -1.37% | -12.70% to +0.61% |
| FileManager host cycles | -1.78% | -4.98% to -0.74% | -0.52% | -1.41% to +14.42% | -0.66% | -5.91% to +1.10% |
| TapLamp whole | -0.91% | -6.29% to -0.01% | +3.07% | -4.35% to +6.65% | -2.57% | -5.61% to +2.39% |
| TapLamp first | -0.02% | -4.91% to +1.84% | +2.63% | -1.08% to +10.38% | -3.97% | -9.81% to +12.20% |
| TapLamp repeat | +0.67% | -0.50% to +2.17% | +0.77% | -1.26% to +1.46% | -0.15% | -0.84% to +1.68% |
| TapLamp host cycles | -0.90% | -7.01% to +1.96% | +1.98% | -3.13% to +4.70% | -2.65% | -4.44% to +1.06% |

## What the compiler executes

- **P7** (`IUWP_X1_CARRY`) keeps the full checked 64-bit guest register in RBX through eligible conditional branches. The fall-through must have no intervening code or label. The taken edge must be a uniquely folded branch. An exact register match can skip the destination reload for guards, shifts and zero extension as well as established arithmetic consumers. The entry poll still runs and callback edits win.
- **P8** (`IUWP_X1_ARC_LINK`) recognizes a guarded atomic reference update with a same-page return through X30. It reserves four instructions, carries the potential fifth charge across the compare-and-swap, and rechecks the stop condition before committing the return. Successful updates use two patchable slots for actual return targets. A poll at the return sees the updated memory and equal flags. Collisions, faults and negative branches retain precise exits.
- **P9** (`IUWP_X1_DISPATCH`) probes the existing CPU jump cache from a shared x64 stub after eligible indirect guards or fused sends. Authentication and target computation still run. The probe matches the PC, address base, AArch64 flags including dynamic BTYPE, trace state, cluster and translation validity. A miss uses the existing helper, including its second way and refill logic. If P5 is selected, its fused send and return cache retains precedence.

[Separate diagnostic launches](ios-x1-stage3-flow.csv) count actual paths. The skip count includes pre-existing eligible register transfers. A dispatch hit is a probe that avoided the helper. These are execution counts, with no attribution of wall time to individual paths.

| App and window | Reloads skipped | Linked returns | Return polls | Dispatch probes | Helper calls | Avoided |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Calculator first | 4,638,818 | 398,514 | 1,548 | 4,637,088 | 753,842 | 83.74% |
| Calculator repeat | 4,263,744 | 407,792 | 1,631 | 4,750,684 | 986,863 | 79.23% |
| FileManager first | 5,218,088 | 198,278 | 787 | 7,198,977 | 1,297,192 | 81.98% |
| FileManager repeat | 2,909,131 | 99,969 | 370 | 4,270,122 | 1,102,682 | 74.18% |

[Small loops](../iNT/tools/experiments/region/bench-stage3.c) compare one switch at a time, alternating order for 12 pairs. Each engine warms for 4,096 iterations before 1,048,576 timed iterations. A separate profiled invocation verifies that each path ran. [Raw thread cycles](ios-x1-stage3-loops.csv) give the following medians per iteration. P9's eight-target loop leaves the direction uncertain despite frequent hits on real workloads.

| Loop | Off | On | Paired change | 96.14% interval | Faster |
| --- | ---: | ---: | ---: | ---: | ---: |
| P7 integer guard | 2.94 | 2.56 | -15.94% | -17.73% to -8.11% | 12/12 |
| P8 atomic update and return | 31.22 | 28.61 | -8.66% | -10.52% to -5.68% | 11/12 |
| P9 eight indirect targets | 13.49 | 13.57 | -4.45% | -13.99% to +1.71% | 9/12 |

## Versions and checks

Windows 11 Pro x64 build 26300, Intel Core Ultra 5 225H, PowerShell 7.7.0, Zig 0.14.1, iOS 27.3 (24C69). Windows 10 was unavailable for these measurements. All launches used offline iNT Application Mode with a fresh private library, notifyd and pasteboard disabled, and the X1 disk cache disabled. Timed launches used guest frame markers only. System Mode and release settings were unchanged.

| Component | Version and SHA-256 prefix |
| --- | --- |
| U | iNT's patched build of the latest stable [Unicorn 2.1.4](https://github.com/unicorn-engine/unicorn/releases/tag/2.1.4) at the time of the run, `2CAD442C575C2CC6` |
| W | [WSM vendor pin](https://github.com/teamCreating/wsm/tree/95ba711142ab6847c0d8241c1a1dc85e673ce93b/vendor) for [Dynarmic f731984](https://github.com/yushu789/dynarmic/tree/f73198472ce627e58ede463caaacba3558f4741c), JIT authentication and a 35-bit page table, `D81037D80AA5A908`, DLL `8607C42B4BCDDECD` |
| O, L | Prior X1 from the [P3–P6 study](ios-x1-tuning.md), `36CEB0D33E7B063C` |
| B, 7, 8, 9, R | X1 with stage-three support, `7DB0B320618B2B5A`. The two X1 executables used identical clean launcher, desktop and host adapter objects and their own engine archives. |
| Runtime | UIKit `024CE6412862A2AC`, phase DLL `1B6C1BB1E418619D` |

Across the four completed schedules, all 276 launches passed archive, exit, standard output, submission count, resolution and final RGB checks. Local log verification reproduced the tap windows for 1,800 submissions. Intermediate frames were counted. Pixel checks covered the final frame only. Each SwiftUI launch reported one saved-state permission warning and each FileManager launch one additional font fallback. The TapLamp fixture reported neither. The two interrupted attempts described above are outside these totals.

[Default counters](ios-x1-stage3-defaults.csv) confirmed no experimental activity. Separate [additional actions](../iNT/tools/experiments/region/stage2_cases.json) checked Calculator decimal subtraction and FileManager appearance changes with stage three alone and with all nine switches enabled. Both configurations matched the final reference pixels with 20 and 7 submissions respectively.

[Engine checks](../iNT/tools/experiments/region/check-stage3.inc) passed 424 original, 558 stage-one, 404 stage-two and 70 stage-three differential cases, plus targeted assertions on conditional edges, callback replacement, collisions, return polls, changing message targets, translation invalidation and authentication. All 19 host fixtures passed with the group off and on. Cache tests passed 12 concurrent publication rounds. All 32 Python tests passed.

## Reproduction

To regenerate the tables from the published CSV files, run these commands in PowerShell 7 at the repository root.

```powershell
$tools = "iNT/tools/experiments/region"
$python = "iNT/.venv/Scripts/python.exe"
$output = ".local/x1-reproduction"
New-Item -ItemType Directory -Force -Path $output | Out-Null
& $python -B "$tools/stage3_report.py" --isolate docs/ios-x1-stage3-isolate-runs.csv `
    --only Calculator FileManager --replay docs/ios-x1-stage3-replay.csv `
    --confirm docs/ios-x1-stage3-confirm-runs.csv `
    --compare docs/ios-x1-stage3-runs.csv --output "$output/stage3"
```

To collect fresh measurements, first prepare the [archives and fixture](ios-x1-phases.md), sysroot, runtime, standard iNT and WSM hosts, and a saved X1 host from `6bb84fa`. Set `$inputs` to the private directory containing the authorized archives. Use a new output directory for each study. Select an available logical CPU and keep it fixed across schedules.

```powershell
$sysroot = (Get-Content "iNT/.cache/application-sysroot.txt" -Raw).Trim()
$old = "iNT/build/x1-tuned"
$new = "iNT/build/x1-stage3"
& "$tools/build.ps1" -Output $new
$base = @("--original", "$old/iuwp.exe", "--candidate", "$new/iuwp.exe",
          "--unicorn", "iNT/build/iuwp.exe", "--wsm", "iNT/build/iuwp-dynarmic.exe",
          "--sysroot", $sysroot, "--inputs", $inputs, "--core", "4")
& $python -B "$tools/stage3_runs.py" isolate @base --only Calculator FileManager --output "$output/isolate"
& $python -B "$tools/stage3_runs.py" isolate @base --only Calculator FileManager --repeat-blocks 2 --output "$output/replay"
& $python -B "$tools/stage3_runs.py" compare @base --cycles --output "$output/compare"
& $python -B "$tools/stage3_runs.py" confirm @base --only Calculator FileManager --cycles --output "$output/confirm"
& $python -B "$tools/stage3_report.py" --isolate "$output/isolate/samples.csv" `
    --only Calculator FileManager --replay "$output/replay/samples.csv" `
    --confirm "$output/confirm/samples.csv" `
    --compare "$output/compare/samples.csv" --verify-logs --output "$output/stage3"
foreach ($mode in "defaults","stage3") {
    & $python -B "$tools/stage1_report.py" "$output/$mode" --region "$new/iuwp.exe" `
        --inputs $inputs --sysroot $sysroot --output "$output/flow" "--$mode"
}
& $python -B -m unittest discover -s $tools
$zig = "iNT/.venv/Lib/site-packages/ziglang/zig.exe"
& $zig cc -target x86_64-windows-gnu -O2 "-I$new/include" "$tools/bench-stage3.c" `
    "$new/unicorn.a" -lcrypt32 -lbcrypt -o "$output/loops.exe"
& "$output/loops.exe" > "$output/loops.csv"
```

For a manual X1 launch, set `$env:IUWP_X1_STAGE3 = "1"` in the launcher process. Individual switches override the group. Remove the environment variable to restore defaults. Keep binaries, system images, private logs and application payloads outside version control.
