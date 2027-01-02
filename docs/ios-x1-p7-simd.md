# X1 P7 continuous SIMD copies

The clearest streaming result was two adjacent 32-byte loads followed by their two stores. The selected implementation lowered paired elapsed time by **5.45% aligned** and **7.11% unaligned** in this microbenchmark. A single 32-byte transfer at advancing addresses was inconclusive. Keep `IUWP_X1_COPY` opt-in. This study measures CPU copy loops only. SwiftUI startup and interaction times remain unmeasured for this change.

## Elapsed time per guest copy

Each column in nanoseconds is a separate median. The paired change uses the median log ratio within rounds, so it can differ from the ratio of the two displayed medians. Negative values favor the selected version. The interval uses the 7th and 18th ordered ratios of 24 paired observations (nominal 97.73% sign interval under independent rounds). The intervals are exploratory given background load, multiple shapes and selection on the same data.

| Guest copy | Prior ns | Selected ns | Paired time | Interval | Faster | Paired thread cycles |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Fixed 16 B | 2.085 | 2.076 | −0.93% | −6.53% to +4.41% | 13/24 | −1.61% |
| Fixed 32 B | 2.767 | 2.149 | −22.23% | −28.42% to −11.32% | 20/24 | −22.82% |
| Fixed 64 B | 2.883 | 3.000 | +1.93% | −2.48% to +8.71% | 8/24 | +1.94% |
| Stream 32 B | 2.780 | 2.727 | −2.94% | −19.62% to +10.96% | 12/24 | −4.31% |
| Unaligned 32 B | 2.913 | 2.915 | +0.35% | −5.21% to +4.67% | 11/24 | −0.41% |
| Stream 2 × 32 B | 4.184 | 3.953 | −5.45% | −11.35% to −4.11% | 19/24 | −5.22% |
| Unaligned 2 × 32 B | 4.580 | 4.337 | −7.11% | −10.52% to −1.43% | 20/24 | −8.62% |
| Stream 4 × 16 B | 5.956 | 5.835 | −3.29% | −6.71% to +6.24% | 15/24 | −3.50% |

[Paired samples](ios-x1-p7-simd-samples.csv) include process order, total thread cycles and elapsed ns per copy. Prior uses the existing X1 archive from the `06ffab2` baseline. Each prototype replaces the x64 TCG object in a private copy of that archive. All four builds enable P7. The wide prototype uses AVX2 for every even number of Q registers per instruction. The XMM prototype keeps 128-bit moves throughout. The selected implementation uses AVX2 only for one matching 32-byte load and store. For the two streaming pairs, the wide prototype changed elapsed time by −3.84% aligned and −5.66% unaligned. The XMM prototype measured −6.64% and −8.57% respectively. The differences between prototypes could include timing noise.

Even the XMM prototype improved the fixed 32-byte loop by 14.02% with the same move width as prior. The 22.23% fixed-address result therefore cannot be attributed entirely to AVX2. The test repeatedly reuses a small memory range and includes loop overhead. Concurrent work and changes in CPU frequency can affect the results.

## Implementation and checks

[Forwarding](../iNT/tools/experiments/region/x1-copy.inc) tracks up to four distinct Q registers in a straight-line block. Equal-width loads can feed stores in a different order. Every instruction keeps its own address checks, writeback and fault point. A slow load or store can clobber volatile registers. The backend restores only the lanes still needed by later stores from guest vector state. Repeated load destinations, branches, intervening vector operations, memory hooks and unmatched sequences block the affected optimization.

The [region build](../iNT/tools/experiments/region/build.ps1) runs [172 comparisons](../iNT/tools/experiments/region/check-p7.c) with P7 off and on. They cover profile settings, register permutations, reversed stores, overlap, writeback, page crossings and faults. Both the normal backend and a temporary build with AVX and AVX2 detection forced off passed these and the existing 48 SIMD and 20 scheduler checks. The default backend also passed the general and stage 1–3 region checks. The fallback run used the same physical CPU.

## Reproducing the two main columns

Use the same [benchmark source](../iNT/tools/experiments/region/bench-p7.c) for each archive. From the repository root in PowerShell 7, set `$out` to a separate output directory for each X1 archive built with `-LookupRegion -ForwardRegisters`. Compile with the matching headers and run in a clean shell with other X1 and region switches unset.

```powershell
& iNT/.venv/Lib/site-packages/ziglang/zig.exe cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    "-I$out/include" iNT/tools/experiments/region/bench-p7.c "$out/unicorn.a" `
    -lcrypt32 -lbcrypt -o "$out/bench-p7.exe"
$env:IUWP_X1_COPY = '1'
& "$out/bench-p7.exe"
```

The study used Zig 0.14.1, Windows 11 Pro build 26300 and an Intel Core Ultra 5 225H. Windows 10 was unavailable. Pin the runner and children to the same logical CPU (6 here). Alternate forward and reverse process order, rotating the starting build after each pair of rounds. Keep all 24 rounds. Each process warms each shape for 8,192 copies, times 4,194,304 copies and checks output bytes and final pointers. Streams advance for 64 copies before resetting. Unaligned sources start three bytes past alignment and destinations seven bytes past alignment.
