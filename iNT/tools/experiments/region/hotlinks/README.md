# Adaptive indirect links for X1

SwiftUI-backed apps can switch call and return targets between launch and interaction. Ordinary direct edges already link almost all repeated branches. This experiment changes only the second guarded destination at eligible AArch64 `BR`, `BLR` and `RET` sites on the x64 X1 backend. It does not depend on application IDs, symbols or guest addresses.

## Build and enable

From the repository root with the iNT Windows x64 prerequisites installed, run

```powershell
& ./iNT/tools/experiments/region/hotlinks/build.ps1 -Revision 06ffab2
$env:IUWP_X1_HOT_LINKS = '1'
```

Select `iNT/build/x1-hotlinks/iuwp.exe` as the Application Mode host. Set the switch to `0` for a same-binary control. Restart the host between settings. The builder defaults to HEAD, exports a clean revision and applies the extra patch only inside its temporary tree. It runs `check-hotlinks.exe` before linking the host. The regular X1 build is unchanged.

## Linking policy

- Keep the first target. Ignore primary hits when measuring a run. A secondary hit breaks the run. Eight consecutive misses to the same guest PC request a replacement via the ordinary reset stub.
- Store candidate PCs, source tags and countdowns in a 32 KiB per-CPU table. A collision can interrupt training. The table supplies no executable address. The CPU performs its normal lookup, page, domain and block checks before replacing a link. A rejected run backs off for 256 more matching misses.
- Reset the old native jump and detach its incoming edge before installing the new link. Keep the target entry poll, invalidation and fault handling. The tests exercise both dispatch paths, profiling, mixed targets, cross-domain rejection, code changes, execute protection, budget stops and two sites sharing a vote bucket and destination.

## Offline Application Mode results

On Windows 11 x64 build 26300, the test used the engine from `06ffab2`, the hot link patch and existing clean x64 host objects. The two verified IPA inputs and action sequences are in [phase_cases.json](../phase_cases.json). The measured executable had SHA-256 `669afd56d3c1ffc4609f2d6bf16591e24854fd71fc37ba6eb2e65b9247ccde77`. The build script compiles the host from source, so debug paths and build keys can change the binary hash.

[Timing samples](samples.csv) use [record](../profile_runs.py) in markers-only mode and [CycleTiming](../stage3_runs.py) on logical CPU 6 at below-normal priority. Each app has one off/on and one on/off pair. Values below compare the two medians within each setting. Time includes the complete scripted action for each interaction window. Calculator has four taps per action and FileManager has one. Repeated actions exclude the reset. Whole time covers the launcher through exit after installation. CPU cycles cover only the host. [Link counters](flow.csv) come from four additional launches on CPU 10 with `IUWP_X1_PROFILE=1` and regular phase logging, using [flow_rows](../stage1_report.py). The repeat percentage is `100 * (way0 + way1 - unlinked) / indirect` across guest code in the action window.

| Application | Repeat links, off → on | First action (ms) | Repeat (ms) | Whole (ms) | Host cycles |
| --- | ---: | ---: | ---: | ---: | ---: |
| Calculator | 54.29% → 66.15% | 1457.5 → 1432.1 | 819.3 → 938.4 | 7752.6 → 7108.7 | −3.40% |
| FileManager | 58.27% → 68.70% | 2805.6 → 2892.6 | 1364.9 → 1213.7 | 13035.3 → 12594.6 | −2.17% |

Keep the experiment opt-in. Repeat latency changed by +0.7% and +29.0% in the two Calculator pairs, and −1.7% and −19.3% in the FileManager pairs. Core background time ranged from 3.5% to 6.1% and system background from 17.5% to 25.6%. Calculator had less system background work with linking enabled in both pairs. These samples cannot establish a consistent speedup.

The first implementation wrote counters in the translation block header. Its two-pair CPU 6 trial increased host cycles by 20.5% on Calculator and 11.2% on FileManager. The replacement uses separate CPU data. During earlier CPU 10 timing trials of the header version, two Calculator controls failed exact image checks by 137 and 175 pixels near the plus button. The cause is unresolved. Those interrupted attempts are outside the final dataset. All 12 final launches passed the exact RGB and submission checks.
