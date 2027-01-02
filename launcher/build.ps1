#requires -Version 7.3
param(
    [version]$Version,
    [switch]$IosOnly,
    [switch]$UseBuiltMacRuntime,
    [ValidatePattern('^Launcher(-[A-Za-z0-9]+)*$')][string]$OutputName = 'Launcher'
)
$ErrorActionPreference = 'Stop'
& "$PSScriptRoot/icons.ps1"
if (!$Version) {
    $tag = git -C $PSScriptRoot describe --tags --abbrev=0 --match 'v[0-9]*.[0-9]*.[0-9]*' --match '[0-9]*.[0-9]*.[0-9]*' --exclude '*-*' 2>$null
    $Version = if ($tag -match '^v?(\d+\.\d+\.\d+)$') { $Matches[1] } else { '0.0.0' }
}
& "$PSScriptRoot/native/build.ps1" -Version $Version -IosOnly:$IosOnly -UseBuiltMacRuntime:$UseBuiltMacRuntime -OutputName $OutputName
