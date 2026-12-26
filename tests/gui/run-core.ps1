param(
    [Parameter(Mandatory)][string]$Suite,
    [Parameter(Mandatory)][string]$BuildDir,
    [Parameter(Mandatory)][string]$FixtureDir,
    [Parameter(Mandatory)][string]$ReportDir,
    [Parameter(Mandatory)][double]$NativeDpr
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Path $ReportDir | Out-Null
Write-Output "Evidence: $ReportDir"
$culture = [Globalization.CultureInfo]::InvariantCulture

function Invoke-Probe([string]$Program, [string]$Name, [string[]]$Arguments) {
    $log = Join-Path $ReportDir "$Name.log"
    & "$BuildDir/$Program.exe" @Arguments *> $log
    if ($LASTEXITCODE) {
        Select-String -LiteralPath $log -Pattern '^FAIL ' | Select-Object -First 10
        Get-Content -LiteralPath $log -Tail 12
        throw "$Name failed ($LASTEXITCODE)"
    }
    if ($Program -eq 'zopana_control_window' -and
        !(Select-String -LiteralPath $log -Pattern '^COMPLETE control window$' -Quiet)) {
        Get-Content -LiteralPath $log -Tail 12
        throw "$Name exited without completing the control window checks"
    }
    Write-Output "PASS $Name"
}

switch ($Suite) {
    { $_ -in 'interface.opacity', 'interface.topmost', 'interface.resize' } {
        $name = $Suite.Split('.')[-1]
        $scales = if ($name -eq 'resize') { 100, 125, 150, 200 } else { 100, 125, 150 }
        foreach ($percent in $scales) {
            $env:QT_SCALE_FACTOR = ($percent / 100.0 / $NativeDpr).ToString('G17', $culture)
            Invoke-Probe "zopana_$name" "$name-$percent" @($FixtureDir, "$ReportDir/dpi-$percent")
        }
    }
    'interface.control_window' {
        $profile = Join-Path $ReportDir 'profile'
        Invoke-Probe zopana_control_window 'controls' @($FixtureDir, $profile)
        Invoke-Probe zopana_control_window 'restart' @($FixtureDir, $profile, '--restart')
    }
    { $_ -in 'interface.clipboard_fit', 'interface.clipboard_crop' } {
        $mode = $Suite.Split('_')[-1]
        Invoke-Probe zopana_control_window $mode @($FixtureDir, $ReportDir, "--clipboard-$mode")
    }
    { $_ -in 'interface.shortcuts', 'interface.about', 'interface.stress' } {
        $mode = $Suite.Split('.')[-1]
        Invoke-Probe zopana_interface_release $mode @($mode, $FixtureDir, $ReportDir)
    }
    'playlist.lifecycle' {
        Invoke-Probe zopana_queue 'lifecycle' @('--lifecycle', $FixtureDir, $ReportDir)
    }
    'settings.abrupt_exit' {
        & "$PSScriptRoot/settings/abrupt-exit.ps1" -BuildDir $BuildDir -FixtureDir $FixtureDir -ReportDir $ReportDir
    }
    'settings.fullscreen_restart' {
        Invoke-Probe zopana_session 'write' @('write-fullscreen', $FixtureDir, $ReportDir)
        Invoke-Probe zopana_session 'read' @('read', $FixtureDir, $ReportDir)
    }
    default {
        foreach ($percent in 100, 150, 200) {
            $env:QT_SCALE_FACTOR = ($percent / 100.0 / $NativeDpr).ToString('G17', $culture)
            $profile = Join-Path $ReportDir "dpi-$percent"
            switch ($Suite) {
                'interface.main_window' { Invoke-Probe zopana_main_window "ui-$percent" @($FixtureDir, "$ReportDir/qa-$percent") }
                'playback.input' { Invoke-Probe zopana_input "input-$percent" @($FixtureDir, $profile) }
                'playlist.queue' { Invoke-Probe zopana_queue "queue-$percent" @($FixtureDir, $profile) }
                'playback.tracks_capture' { Invoke-Probe zopana_tracks_capture "tracks-$percent" @($FixtureDir, $profile) }
                'playback.renderer_recovery' {
                    Invoke-Probe zopana_tracks_capture "recovery-$percent" @('--engine-recovery', $FixtureDir, $profile)
                }
                'settings.dialog_history' { Invoke-Probe zopana_session "settings-$percent" @('ui', $FixtureDir, $profile) }
                'settings.restart' {
                    foreach ($mode in 'write', 'read') {
                        Invoke-Probe zopana_session "$mode-$percent" @($mode, $FixtureDir, $profile)
                        Copy-Item -LiteralPath "$profile/results.json" -Destination "$profile/$mode-results.json"
                    }
                }
                default { throw "Unknown GUI suite $Suite" }
            }
        }
        if ($Suite -eq 'settings.restart') {
            Invoke-Probe zopana_session 'cross-dpi' @('read', $FixtureDir, "$ReportDir/dpi-100")
        }
        if ($Suite -eq 'interface.main_window') {
            & python "$PSScriptRoot/interface/analyze-interface.py" $ReportDir
            if ($LASTEXITCODE) { throw 'UI contrast checks failed.' }
        }
    }
}
