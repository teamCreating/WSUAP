#requires -Version 7.4
# Use a unique install path for WSM's single-instance channel and private stores
# for both platforms. No firmware or running guest is required.
param([string]$LauncherDirectory = "$PSScriptRoot/../build/Launcher")
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
$repo = (Resolve-Path "$PSScriptRoot/..").Path
$fixture = [IO.Directory]::CreateDirectory("$repo/build/platform-$([Guid]::NewGuid().ToString('N'))")
$bin = Join-Path $fixture.FullName 'Launcher'
Copy-Item -LiteralPath $LauncherDirectory -Destination $bin -Recurse
$iosExe = Join-Path $bin 'WSUAP.Launcher.exe'
$macExe = Join-Path $bin 'wsmyushu/Wsm.Launcher.exe'
if (!(Test-Path $macExe)) { throw 'Build the combined launcher first.' }
function Get-PlatformWindow($name, $path) {
    Get-Process -Name $name -ErrorAction Ignore | Where-Object { $_.Path -eq $path -and $_.MainWindowHandle -ne 0 }
}
function Wait-PlatformControl($process, $id) {
    $deadline = [DateTime]::UtcNow.AddSeconds(25)
    $property = [Windows.Automation.AutomationElement]::AutomationIdProperty
    $condition = [Windows.Automation.PropertyCondition]::new($property, $id)
    do {
        $process.Refresh()
        if ($process.HasExited) { throw "Process exited while waiting for $id" }
        if ($process.MainWindowHandle -ne 0) {
            $window = [Windows.Automation.AutomationElement]::FromHandle($process.MainWindowHandle)
            $element = $window.FindFirst([Windows.Automation.TreeScope]::Descendants, $condition)
            if ($element -and $element.Current.IsEnabled) { return $element }
        }
        Start-Sleep -Milliseconds 150
    } while ([DateTime]::UtcNow -lt $deadline)
    throw "Missing platform control $id"
}
function Switch-Platform($process, $id) {
    $control = Wait-PlatformControl $process $id
    $control.GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern).Toggle()
}
$ios = Start-Process -FilePath $iosExe -WindowStyle Hidden -PassThru -Environment @{
    INT_MANAGER_PROFILE = "$($fixture.FullName)\iOS"
    LOCALAPPDATA = $fixture.FullName
}
try {
    [void](Wait-PlatformControl $ios 'HomeItem')
    Switch-Platform $ios 'PlatformMac'
    $deadline = [DateTime]::UtcNow.AddSeconds(20)
    do {
        Start-Sleep -Milliseconds 250
        $mac = Get-PlatformWindow 'Wsm.Launcher' $macExe
    } until ($mac -or [DateTime]::UtcNow -gt $deadline)
    if (!$mac) { throw 'No WSM window after selecting macOS' }
    foreach ($id in 'HomeItem','Firmware','NewInstance','ImportInstance','ManageFirmware','Settings') {
        [void](Wait-PlatformControl $mac $id)
    }
    Switch-Platform $mac 'PlatformIOS'
    Start-Sleep -Milliseconds 800
    if (@(Get-PlatformWindow 'WSUAP.Launcher' $iosExe).Count -ne 1 -or $ios.HasExited) {
        throw 'Switching to iOS should reuse the application library.'
    }
    [void](Wait-PlatformControl $ios 'LaunchApps')
    [void]$mac.CloseMainWindow()
    Start-Sleep -Milliseconds 800
    Switch-Platform $ios 'PlatformMac'
    [void](Wait-PlatformControl $mac 'NewInstance')
    if (@(Get-PlatformWindow 'Wsm.Launcher' $macExe).Count -ne 1) { throw 'Duplicate macOS launcher' }
    'Platform switching, native WSM commands and tray restoration OK'
} finally {
    # WSM closes to tray. Only terminate this disposable fixture's own shells.
    foreach ($process in (Get-Process Wsm.Launcher,WSUAP.Launcher -ErrorAction Ignore)) {
        if ($process.Path -in $macExe,$iosExe) {
            $process.Kill()
            [void]$process.WaitForExit(5000)
        }
    }
    "Fixture $fixture"
}
