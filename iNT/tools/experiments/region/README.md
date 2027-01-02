# X1 in iNT Application Mode

The opt-in Windows x64 host compiles A64 method lookup, dispatch,
compare-and-swap updates and field-mask walks while running an IPA.
[The lookup decoder](lookup.inc) and [field decoder](x1-fields.inc)
verify the graphs and exits.
The [x64 emitter](x1-x64.inc) keeps live operands in registers, defers flag
publication and emits a relocatable native body. The [patch](lookup.patch)
integrates it at a Win64 call boundary and tracks all dependent code bytes.
No firmware address list is needed.

From the repository root, prepare the standard iNT x64 host, runtime and
sysroot as described in the [iNT guide](../../../README.md), then run

```powershell
pwsh -NoProfile -File iNT/tools/experiments/region/build.ps1
```

This runs [check.c](check.c) and [cache_check.py](cache_check.py) and writes a separate host to
`iNT/build/x1-region/iuwp.exe`. Use it with `ipa.py run --host`.
Set `IUWP_REGION_STATS=1` for a diagnostic process and remove it before
timing. For persistent reuse set `IUWP_REGION_CACHE` to an existing private,
trusted, writable directory on the Windows host. Use a directory outside
guest data. Unset it to use only the per-engine memory cache. The
[Windows cache](x1-cache.c) binds records to the user and checks the
compiler and region key. Anyone running as that user is within the trust
boundary. A failed read falls back to local generation.

[benchmark.py](benchmark.py) controls both environment variables for its
children. Use `--cache DIR --compare-cache` to prime uninstrumented code and
add a fourth configuration with disk reuse disabled. The [P1–P4 IPA
comparison](../../../../docs/ios-x1-native.md) includes exact commands,
timings and diagnostic counts. [The first X1 study](../../../../docs/ios-x1-ipa.md)
documents the preceding TCG version.

The [P0 study](../../../../docs/ios-x1-phases.md) uses [profile_runs.py](profile_runs.py)
and [phase_report.py](phase_report.py) to separate translation, composition
and engine time across a first action and a repeat. SwiftUI, SwiftUICore
and AttributeGraph are tracked separately from Swift runtime samples.

The [SwiftUI follow-up](../../../../docs/ios-x1-swift.md) tests the new
regions, [two indirect destinations](links.patch) and [writable RAM
translations](writable.patch) against an earlier X1, Unicorn and WSM.
Use `--baseline-region` on the runner and `--with-baseline` on the reporter
for the four-host comparison. Use `--memory-only` and `--memory-pair`
respectively for the separate two-host control. With `--markers-only`
both comparisons also report guest input and composition intervals.

## Stage one on x64

The [stage-one study](../../../../docs/ios-x1-stage1.md) covers dynamic
accounting, a guarded RAM window and allocation across a pair of guest
blocks. The standard Unicorn host is unchanged. Both experiments are
**off by default** in X1. Use process-local settings for experiments.

| Setting | Effect in the X1 host |
| --- | --- |
| `IUWP_X1_FASTMEM=1` | Reserve a 128 GiB address range and try validated RAM on a TLB miss. |
| `IUWP_X1_WINDOW_FIRST=1` | With Fastmem, probe the window before the TLB for diagnostic comparisons. |
| `IUWP_X1_REGISTERS=1` | Enable the [two-block allocator](x1-registers.inc). |
| `IUWP_X1_PROFILE=1` | Instrument execution. Use `IUWP_PROFILE_PHASES=1` and the guest's `IUWP_FRAME_TIMING=1` to receive marker snapshots. |

[profile_runs.py](profile_runs.py) clears inherited X1 settings. Add
`--markers-only --x1-matrix` for the four combinations in a single
binary. For a multi-engine run add `--stage1` to enable both paths on R.
Pass that same executable as `--baseline-region` to measure its defaults on B.
The matching [phase reporter](phase_report.py) uses `--markers-only`
with `--x1-matrix` or `--with-baseline` respectively.

[stage1_report.py](stage1_report.py) collects separate counter and PC
sample runs with both experiments enabled and verifies the same IPA cases.
It uses [the installed cache](swift_samples.py) to group Swift runtime
samples. Keep the raw logs and cache local. Only use the guest-marker
series for latency comparisons. [bench-stage1.c](bench-stage1.c)
isolates the two mechanisms using short loops. Its results do not
predict application speed.

## Stage two on x64

The [SwiftUI study](../../../../docs/ios-x1-stage2.md) reports a paired
comparison against the same X1 executable, with Unicorn and WSM controls.
Keep these paths off by default. `IUWP_X1_STAGE2=1` enables all four.
Override any of `IUWP_X1_HOT`, `IUWP_X1_ARC`, `IUWP_X1_PIC` or
`IUWP_X1_METADATA` with `0` or `1` for a single path. The stage-one memory
and register experiments have independent switches.

[stage2_runs.py](stage2_runs.py) records adjacent, order-balanced pairs
with Windows job CPU times and processor load estimates. Use the
[reporter](stage2_report.py) with `--verify-logs` to check local markers.
Run [stage1_report.py](stage1_report.py) separately with `--stage2`
or `--defaults` to see which paths ran. The [additional cases](stage2_cases.json)
exercise decimal input and a SwiftUI appearance change.

The [P3–P6 follow-up](../../../../docs/ios-x1-tuning.md) isolates the
original switches and compares revised X1 with both original configurations
and external engines. [tuning_runs.py](tuning_runs.py) records the run plan,
input hashes, job CPU time and background load. [tuning_report.py](tuning_report.py)
checks the complete schedule before forming paired contrasts. Use the
[small loops](bench-tuning.c) separately to check which paths a change affects.

## Roadmap phase three on x64 (P7–P9)

Use [the P7–P9 study](../../../../docs/ios-x1-roadmap3.md) for the original
roadmap. `IUWP_X1_ROADMAP3=1` enables these paths independently of the
earlier register, reference-count and dispatch experiments. Each switch
can override the group. All default to off.

| Roadmap | Switch | Scope |
| --- | --- | --- |
| P7 | `IUWP_X1_COPY` | Full-width SIMD memory operations and forwarding between compatible loads and stores |
| P8 | `IUWP_X1_POLL` | Compact scheduler budget and stop check at translated block entry |
| P9 | `IUWP_X1_PREWARM` | Persistent X1 leaves and integer bodies in a startup snapshot |

For P9, set `IUWP_REGION_CACHE` to an existing trusted private directory
per app. The first process trains the pack. Later processes open it at
engine setup and match guest code again before use. Without a directory
the in-process cache remains available. `IUWP_X1_PACK_REPORT=1` prints
one line of startup counters at shutdown. Do not share cache files.

[roadmap3_runs.py](roadmap3_runs.py) compares cold and warm launches.
[roadmap3_report.py](roadmap3_report.py) reconstructs the summary.
[bench-roadmap3.c](bench-roadmap3.c) checks short loops separately.

### Expanded P9 startup cache

The [P9 follow-up](../../../../docs/ios-x1-p9.md) compares two generations
of prewarming with P7 and P8 disabled. Set `IUWP_X1_PREWARM=1` and
`IUWP_REGION_CACHE` for the experimental host. The cache accepts
straight-line integer prefixes ending in B/BL and eligible pairs of
direct exits for B.cond, CBZ/CBNZ or TBZ/TBNZ. A compiler or CPU feature
change selects a different snapshot. The first launch trains it locally.
Use `IUWP_PROFILE_PHASES=1` in a separate diagnostic run to see cumulative
translation, replay and conditional replay counts at each phase marker.
Use `IUWP_X1_PACK_REPORT=1` for the process totals. `prepared` counts
imported bodies, `replayed` counts actual reuse and `added` counts
records selected for publication. Link standalone X1 tools with both
`-lcrypt32` and `-lbcrypt`.

[p9_runs.py](p9_runs.py) freezes separate snapshots for the two compilers.
[p9_report.py](p9_report.py) audits the paired runs and optional repeats.
[p9_profile.py](p9_profile.py) measures startup coverage and pack setup
independently of the timing study.

### P9 before decode

The [early replay study](../../../../docs/ios-x1-p9-early.md) uses the
same integer bodies. After training, X1 looks up the guest PC before
instruction translation. It verifies the current execution mode, page,
instruction limit, hooks, exit conditions, direct links and every code
byte. A miss takes the regular frontend. Entries requiring a branch
target identification check can still match after decoding.

With P9 enabled, `IUWP_X1_EARLY=0` moves matching back after decoding.
`IUWP_X1_EXIT_TEMPLATE=1` enables experimental x64 reset templates.
Only early matching defaults to on inside P9. Jump destinations, polls,
resume points and invalidation remain local to the current engine.
For diagnostics, `IUWP_X1_EARLY_REPORT=1` counts early hits, guest
instruction words covered and reset stubs installed at shutdown and
at each enabled phase marker.

Pass `--early` to all three P9 study tools for the extended schedule.
Use a saved build from `06ffab2` as the original. Each warm candidate
starts from a copy of the same frozen training pack. Keep timing and
instrumented runs separate. For an independent check, use `--confirm`
with the runner and reporter, then pass its samples to the main
`--early` report via `--holdout`.

## Earlier x64 follow-up on P2, P4 and P5

The [earlier SwiftUI comparison](../../../../docs/ios-x1-stage3.md) includes the
prior executable, same-build controls, Unicorn and WSM. Use
`IUWP_X1_STAGE3=1` for that historical group, or set `IUWP_X1_CARRY`,
`IUWP_X1_ARC_LINK` and `IUWP_X1_DISPATCH` individually. They default to
off and do not require the stage-one or stage-two group.

[stage3_runs.py](stage3_runs.py) separates the individual switches from
the final engine comparison. [stage3_report.py](stage3_report.py) checks
both schedules and can evaluate a separate complete-block replay.
The optional `confirm` schedule runs fresh P9-only pairs in both orders.
Use [stage1_report.py](stage1_report.py) with `--stage3` for execution
counts outside the timed runs. [bench-stage3.c](bench-stage3.c) measures
single-switch loops in thread cycles.

## Earlier standalone X1 / X2 experiments

在 Windows x64 仓库根目录运行。需先用项目构建脚本准备 Zig 0.14.1 和
`build/x64/unicorn.a`，并自行提供 iOS 27.3 24C69 的完整系统目录。

```powershell
.venv/Scripts/python.exe -B tools/experiments/region/run.py --sysroot .cache/sysroot
```

`build/arch-region/verification.json` 记录本次结果，`work` 指向独立的产物目录。
其中有从本机固件读取的字节和派生代码，仅用于本地实验。脚本不修改默认宿主。

## X1 · 短块边界

本机 Aidoku 历史采样中，`libobjcMsgSend.dylib` 的 `0x18800083c`、
`0x188000854` 和 `0x188000858` 三个入口各出现 34、32、36 次。
`translate.py` 按子缓存 UUID、执行映射和指令摘要限定这三个块，解码六条
A64 指令。命中、空槽和需要回绕时均交回区域外的客体 PC。间接调用不在范围内。

两种译法用同一个编译器生成 x64 DLL。独立块分别调用不可内联的函数，回到
PC 分派器。区域版在函数内直接跳转，比较后只在退出时还原 NZCV。两者在
每个块入口检查指令与块预算。夹具仅允许读取 16 KiB 合成表中对齐的键值对。
输入不在范围内时，保留当前块入口和可恢复状态，未接入生产缺页处理。

`probe.c` 用仓库的 Unicorn 执行原始六条指令，对照 X0 至 X17、NZCV、PC 和两类剩余
预算，再补足预算从保存的 PC 续跑。另建一个预热的 Unicorn 实例，在区域外加
四条 A64 驱动指令以重复查找，使用项目的内联预算、每 256 块轮询一次。宿主
候选通过 C 循环反复调用。两种驱动的开销不同，Unicorn 列仅作参照。

2026-12-19 15:49 UTC+08:00，Windows 10 19045 x64，另有 iUWP 实例运行。
390 组状态和续跑对照、3 组地址拒绝通过。下表是每个深度正反顺序各四轮的
每次查找耗时中位数，单位为 ns。深度表示命中前累计访问的槽数，含命中槽。

| 深度 | 独立块 | 合并区域 | 独立块 / 区域 | Unicorn 客体循环 |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 12.08 | 7.76 | 1.56× | 9.96 |
| 2 | 30.81 | 16.62 | 1.85× | 25.98 |
| 8 | 117.54 | 51.20 | 2.30× | 91.70 |
| 64 | 807.55 | 349.11 | 2.31× | 681.33 |

深度 8、64 在独立块对照上超过两倍。还需采集真实查找深度分布，并计入运行时
区域入口、地址转换、线程调度、异常恢复和回退成本。尚无真实应用加速证据。

## X2 · 编译成本与进程间共享

父进程为本轮产物保存缓存键和 DLL 摘要。键覆盖子缓存身份、指令摘要和入口、
目标与编译标志、Zig 版本、状态 ABI 头和翻译器。新子进程复用同一 DLL，
通过 Windows 加载器重定位，表与寄存器仍由各进程提供。输入键失配和 DLL
截短均在启动前拒绝。实验要求可信工作目录，每次重跑均重新编译，未实现
跨会话信任、持久缓存发布、并发替换防护或通用 TCG 机器码序列化。

同一轮中，两种译法共用 4096 B 的 DLL。从固件取指、翻译、编译、摘要检查
至首次子进程完成四槽查找并退出共 1628.10 ms，其中编译 849.45 ms。计时
单列测试程序自身的构建，未清系统和编译器文件缓存。交替启动两组新进程
各八次，均从父进程核验固件到子进程退出。复用 DLL 的中位数为 39.13 ms，
新建 Unicorn 的中位数为 41.66 ms，两组有明显重叠。

单看子进程内部，DLL 加载、符号查找和首次执行合计中位数 771.2 µs。
Unicorn 已初始化并映射后，第一次 `uc_emu_start` 的中位数为 295.9 µs。
实际 IPA 仍要初始化 Unicorn，单片段独立加载成本可能高于即时翻译。下一步
宜先统计可共用一次映射的热点规模。尚未达到跨进程应用启动的验收门槛。
