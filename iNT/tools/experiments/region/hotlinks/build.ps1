#requires -Version 7.0
# SPDX-License-Identifier: GPL-3.0-only
[CmdletBinding()]
param(
    [string]$Output = "$PSScriptRoot/../../../../build/x1-hotlinks",
    [string]$Revision = 'HEAD'
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../../../..").Path
$out = [IO.Path]::GetFullPath($Output, $PWD.Path).TrimEnd('\','/')
if ($out -eq (Join-Path $root 'build')) { throw 'Use a separate X1 output directory.' }
$zig = "$root/.venv/Lib/site-packages/ziglang/zig.exe"
$commit = git -C "$root/.." rev-parse --verify --end-of-options "$Revision^{commit}"
if ($LASTEXITCODE) { throw 'Cannot resolve X1 base revision.' }
$work = (New-Item -ItemType Directory -Path "$out/inputs-$([guid]::NewGuid())" -Force).FullName
try {
    # Keep the measured host, engine and headers at one revision. Only the
    # private copy receives the extra patch, included in the stock build key.
    git -C "$root/.." archive --format=tar "--output=$work/source.tar" $commit -- `
        iNT/src iNT/third_party core/macho engines/ios iNT/tools/unicorn `
        iNT/tools/build-unicorn.ps1 iNT/tools/experiments/region
    if ($LASTEXITCODE) { throw 'Cannot export X1 inputs.' }
    tar -xf "$work/source.tar" -C $work
    if ($LASTEXITCODE) { throw 'Cannot extract X1 inputs.' }
    $src = "$work/iNT"
    $region = "$src/tools/experiments/region"
    Add-Content -LiteralPath "$region/roadmap3.patch" -Value ("`n" + (Get-Content "$PSScriptRoot/engine.patch" -Raw))
    $archive = "$out/unicorn.a"
    & "$src/tools/build-unicorn.ps1" -Source "$root/.cache/unicorn-src" -ZigPath $zig `
        -Output $archive -LookupRegion -ForwardRegisters
    & $zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra "-I$out/include" "-I$region" `
        "$PSScriptRoot/check.c" $archive -lcrypt32 -lbcrypt -o "$out/check-hotlinks.exe"
    if ($LASTEXITCODE) { throw 'Cannot link adaptive branch tests.' }
    & "$out/check-hotlinks.exe"
    if ($LASTEXITCODE) { throw 'Adaptive branch verification failed.' }
    & $zig c++ -target x86_64-windows-gnu -std=c++20 -O2 -Wall -Wextra -municode -DIUWP_X1_STAGE1 `
        "-I$src/third_party/idroid" "-I$out/include" "-I$src/src" `
        "$src/src/main.cpp" "$src/src/windows/desktop.cpp" "$work/engines/ios/unicorn.cpp" `
        $archive -luser32 -lgdi32 -lbcrypt -lntdll -lole32 -luuid -limm32 -lws2_32 -liphlpapi `
        -lcrypt32 -lwinmm -o "$out/iuwp.exe"
    if ($LASTEXITCODE) { throw 'Cannot link the hot link host.' }
    if (Test-Path "$root/build/iuwp_phase3.dll") {
        Copy-Item -LiteralPath "$root/build/iuwp_phase3.dll" -Destination $out -Force
    }
    Write-Output "Built $out/iuwp.exe on $commit"
} finally {
    if ([IO.Path]::GetDirectoryName($work) -eq $out -and [IO.Path]::GetFileName($work) -like 'inputs-*') {
        Remove-Item -LiteralPath $work -Recurse -Force
    }
}
