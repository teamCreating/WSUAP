#requires -Version 7.3
# Compile WSM in a private build directory, retaining its session protocol.
[CmdletBinding()]
param([switch]$UseBuiltRuntime, [ValidateRange(1,32)][int]$Jobs = 4)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/..").Path
$mac = "$root/wsmyushu"
if (!(Test-Path "$mac/launcher/Wsm.slnx")) {
    throw 'Run git submodule update --init --recursive wsmyushu first.'
}
. "$root/tools/wsm/dynarmic.ps1"
Initialize-WsmBuildTools
Push-Location $mac
try {
    # Parent Cargo config otherwise redirects output to the legacy WSM tree.
    $env:CARGO_TARGET_DIR = "$mac/target"
    if (!$UseBuiltRuntime) {
        if (!(Test-Path 'vendor/dynarmic/CMakeLists.txt')) {
            throw 'Run git submodule update --init --recursive wsmyushu first.'
        }
        $env:CMAKE_BUILD_PARALLEL_LEVEL = "$Jobs"
        Invoke-ProbeTool cargo build --locked --release --workspace -j $Jobs
        Invoke-ProbeTool pwsh -NoProfile -File "$mac/scripts/build-vgpu.ps1"
    }
    $overlay = "$mac/target/wsuap"
    $project = "$overlay/launcher"
    $build = "$overlay/target"
    $graphics = "$mac/target/wsm-vgpu/release"
    $packages = "$root/build/LauncherDeps/packages"
    [void][IO.Directory]::CreateDirectory("$build/release")
    [void][IO.Directory]::CreateDirectory($project)
    Copy-Item -Path "$mac/launcher/*" -Destination $project -Recurse -Force
    Copy-Item -LiteralPath "$PSScriptRoot/native/PlatformSwitch.h" -Destination $project -Force
    Invoke-ProbeTool git apply --no-index --ignore-space-change --directory=target/wsuap/launcher "$PSScriptRoot/native/mac-platform.patch"
    Copy-Item -LiteralPath 'target/release/wsm_host.dll.lib' -Destination "$build/release" -Force
    $env:CL = "$env:CL /MP$Jobs"
    Invoke-ProbeTool msbuild.exe "$project/Wsm.slnx" /p:Configuration=Release /p:Platform=x64 /v:minimal `
        "/p:Packages=$packages" "/p:ReleaseDir=$mac/target/release" "/p:GraphicsDir=$graphics"
    Copy-Item -LiteralPath "$mac/LICENSE" -Destination "$build/launcher/WSM-LICENSE.txt" -Force
    Copy-Item -LiteralPath "$mac/vendor/dynarmic/LICENSE.txt" -Destination "$build/launcher/Dynarmic-LICENSE.txt" -Force
} finally {
    Pop-Location
}
