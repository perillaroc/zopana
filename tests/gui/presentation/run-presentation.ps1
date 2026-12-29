#requires -version 7.0
param(
    [Parameter(Mandatory)][string]$BuildDir,
    [Parameter(Mandatory)][ValidateSet('wgl','d3d11')][string]$Presenter,
    [Parameter(Mandatory)][string]$FixtureDir,
    [Parameter(Mandatory)][string]$ReportDir,
    [ValidateSet('presentation','stress','compare-fixed','pin-fixed','compare-switch','pin-switch','idle-switch','production-perf')]
    [string]$Mode = 'presentation',
    [ValidateSet('none','unavailable','register','transfer')][string]$Fault = 'none',
    [ValidateSet(0,32,96,256,512)][int]$Rounds = 0,
    [ValidateSet('alternate','reopen','idle')][string]$Scenario = 'alternate',
    [switch]$Readback,
    [switch]$TraceLoads,
    [switch]$EventLoop,
    [switch]$TraceEngine,
    [switch]$TraceDrags,
    [ValidateSet(0,1)][int]$SwapInterval,
    [ValidateRange(0,3)][int]$MaxFrameLatency,
    [ValidateScript({ $_ -gt 0 })][double]$NativeDpr = 2,
    [ValidateSet(100,125,150,200)][int]$Scale = 100,
    [string]$QtRoot = 'C:/lang/qt/6.11.3/msvc2022_64'
)

$ErrorActionPreference = 'Stop'
$setInterval = $PSBoundParameters.ContainsKey('SwapInterval')
$setLatency = $PSBoundParameters.ContainsKey('MaxFrameLatency')
if (($setInterval -or $setLatency) -and ($Presenter -ne 'd3d11' -or $Fault -ne 'none')) {
    throw 'Pacing controls require a D3D11 run without injection.'
}
if ($setInterval -and $setLatency) { throw 'Change only one presentation setting at a time.' }
if ($Fault -ne 'none' -and ($Mode -ne 'presentation' -or $Presenter -ne 'd3d11')) {
    throw 'Only the D3D11 presentation check supports injection.'
}
if ($TraceDrags -and $Mode -notin 'compare-fixed','compare-switch') {
    throw 'Drag timing requires comparison mode.'
}
if (($EventLoop -or $TraceEngine) -and !$TraceLoads) {
    throw 'Event loop and engine timing require -TraceLoads.'
}
if ($Rounds -and ($Mode -ne 'presentation' -or $Fault -ne 'none')) {
    throw 'Measurements require presentation mode without injection.'
}
if (!$Rounds -and ($TraceLoads -or $Readback -or $PSBoundParameters.ContainsKey('Scenario'))) {
    throw 'Set -Rounds to select a measurement scenario.'
}
$build = (Resolve-Path -LiteralPath $BuildDir).Path
$fixtures = (Resolve-Path -LiteralPath $FixtureDir).Path
$reports = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($ReportDir)
if (Test-Path -LiteralPath $reports) { throw 'Choose a fresh report directory.' }
$performance = $Mode -eq 'production-perf'
$exe = if ($performance) { "$build/zopana_rendering.exe" } else { "$build/zopana_playback_release.exe" }
$inputs = @($exe, "$build/libmpv-2.dll", "$QtRoot/plugins/platforms/qwindows.dll")
foreach ($qt in 'Core','Gui','Widgets','OpenGL','OpenGLWidgets','Svg','Test') {
    $inputs += "$QtRoot/bin/Qt6$qt.dll"
}
if ($Mode -eq 'presentation') {
    foreach ($clip in 'switch-a','switch-b') {
        $record = Get-Content -LiteralPath "$fixtures/$clip.json" -Raw | ConvertFrom-Json
        if ($record.sha256 -ne (Get-FileHash -LiteralPath "$fixtures/$clip.mp4").Hash) {
            throw "Invalid clip identity for $clip."
        }
        $inputs += "$fixtures/$clip.mp4","$fixtures/$clip.json"
    }
} elseif ($performance) {
    $inputs += "$fixtures/网格 multi.mkv","$fixtures/motion-1080.mp4","$fixtures/motion-4k.mp4"
} else {
    $inputs += "$fixtures/长片 A.mp4","$fixtures/长片 B.mp4","$fixtures/motion-4k.mp4"
}
$hashes = Get-FileHash -LiteralPath $inputs
$null = New-Item -ItemType Directory -Path $reports
$plan = [ordered]@{ fault = $Fault.ToLowerInvariant() }
if ($TraceDrags) { $plan.traceDrags = $true }
if ($Rounds) {
    $plan.rounds = $Rounds
    $plan.scenario = $Scenario.ToLowerInvariant()
    $plan.readback = $Readback.IsPresent
    if ($TraceLoads) { $plan.traceLoads = $true }
    if ($EventLoop) { $plan.eventLoop = $true }
    if ($TraceEngine) { $plan.traceEngine = $true }
}
$plan | ConvertTo-Json | Set-Content -LiteralPath "$reports/plan.json" -Encoding utf8
[ordered]@{
    testDesktop = $env:ZOPANA_TEST_DESKTOP
    presenter = $Presenter.ToLowerInvariant()
    mode = $Mode.ToLowerInvariant()
    scale = $Scale
    nativeDpr = $NativeDpr
    swapInterval = if ($setInterval) { $SwapInterval }
    maxFrameLatency = if ($setLatency) { $MaxFrameLatency }
    time = (Get-Date).ToString('o')
    processors = @(Get-CimInstance Win32_Processor | Select-Object Name, NumberOfCores, NumberOfLogicalProcessors)
    graphics = @(Get-CimInstance Win32_VideoController | Select-Object Name, DriverVersion, CurrentRefreshRate)
    hashes = $hashes
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath "$reports/environment.json" -Encoding utf8

$mutex = [Threading.Mutex]::new($false, 'Local\zopana-ui-validation')
if (!$mutex.WaitOne(0)) { $mutex.Dispose(); throw 'Another UI validation run is active.' }
$variables = 'PATH', 'QT_QPA_PLATFORM_PLUGIN_PATH', 'QT_SCALE_FACTOR_ROUNDING_POLICY', 'QT_SCALE_FACTOR'
$variables += 'QT_D3D_MAX_FRAME_LATENCY', 'ZOPANA_TEST_SWAP_INTERVAL'
$saved = @{}
foreach ($var in $variables) { $saved[$var] = [Environment]::GetEnvironmentVariable($var) }
try {
    $env:PATH = "$QtRoot/bin;$env:PATH"
    $env:QT_QPA_PLATFORM_PLUGIN_PATH = "$QtRoot/plugins/platforms"
    $env:QT_SCALE_FACTOR_ROUNDING_POLICY = 'PassThrough'
    $env:QT_SCALE_FACTOR = ($Scale / 100 / $NativeDpr).ToString('G17', [Globalization.CultureInfo]::InvariantCulture)
    # Distinguish a missing variable from an empty string, which Qt may read as zero.
    $env:QT_D3D_MAX_FRAME_LATENCY = $null
    $env:ZOPANA_TEST_SWAP_INTERVAL = $null
    if ($setLatency) { $env:QT_D3D_MAX_FRAME_LATENCY = [string]$MaxFrameLatency }
    if ($setInterval) { $env:ZOPANA_TEST_SWAP_INTERVAL = [string]$SwapInterval }
    $case = $Mode.ToLowerInvariant()
    & $exe $case $fixtures $reports 2>&1 | Out-File -LiteralPath "$reports/$case.log" -Encoding utf8
    if ($LASTEXITCODE) { throw "Presentation probe failed ($LASTEXITCODE). See $reports/$case.log." }
    $record = if ($performance) { 'results' } else { $case }
    $result = Get-Content -LiteralPath "$reports/$record.json" -Raw | ConvertFrom-Json
    $details = $result.details
    $dpr = if ($performance) { $details.devicePixelRatio } else { $details.dpr }
    if (!$result.passed -or !$result.checks.Count -or @($result.checks | Where-Object { !$_.passed }).Count -or
        $details.presenter -ne $Presenter -or $details.fault -ne $Fault -or $dpr -ne $Scale / 100) {
        throw 'Missing, failed or mismatched presentation checks.'
    }
    if ($Presenter -eq 'd3d11') {
        $interop = $details.interop
        if ($null -eq $interop.requestedInterval -or $null -eq $interop.frameLatencySetting -or
            ($setInterval -and $interop.requestedInterval -ne $SwapInterval) -or
            (!$setInterval -and $interop.requestedInterval -ne 1) -or
            $interop.frameLatencySetting -ne [string]$env:QT_D3D_MAX_FRAME_LATENCY) {
            throw 'Unexpected D3D11 presentation settings.'
        }
    }
    if ($Rounds) {
        $expected = if ($Scenario -eq 'idle') { 1 } else { $Rounds + 1 }
        if ($details.rounds -ne $Rounds -or $details.scenario -ne $Scenario -or $details.loads -ne $expected -or
            $details.readback -ne $Readback.IsPresent -or [bool]$details.traceLoads -ne $TraceLoads.IsPresent) {
            throw 'Incomplete presentation run.'
        }
        & python -B "$PSScriptRoot/review.py" $reports
        if ($LASTEXITCODE) { throw 'Presentation record review failed.' }
    } elseif ($Mode -eq 'presentation' -and $details.frames.Count -ne 3) { throw 'Incomplete picture checks.' }
    if ($Mode -eq 'stress' -and $details.checkpointResources.Count -ne 8) { throw 'Incomplete stress run.' }
    if ($performance) {
        $metrics = $details.performance
        if (($metrics.media -join ',') -ne 'motion-1080.mp4,motion-4k.mp4') { throw 'Missing playback.' }
        foreach ($entry in $metrics) {
            if ($entry.hwdec -ne 'no' -or $entry.memorySamples.Count -ne 24 -or $entry.submissionsUs.Count -lt 2 -or
                $null -eq $entry.firstFrameMs -or $entry.firstFrameMs -lt 0 -or $entry.sampleMs -lt 6000 -or
                $entry.fps -ne 30 -or $entry.frameDropAfter -lt $entry.frameDropBefore -or
                $entry.decoderDropAfter -lt $entry.decoderDropBefore) {
                throw 'Incomplete software playback.'
            }
        }
    } elseif ($case -notin 'presentation','stress' -and
        ($details.group -ne $case -or $details.automatic -or $details.hwdec -ne 'no' -or
         $details.checkpointResources.Count -ne 24 -or $details.roundTimes.Count -ne 96)) {
        throw 'Incomplete 96-round inspection or unexpected decoder.'
    }
    if ($TraceDrags) {
        & python -B "$PSScriptRoot/review.py" $reports $case
        if ($LASTEXITCODE) { throw 'Divider timing review failed.' }
    }
    foreach ($file in $hashes) {
        if ((Get-FileHash -LiteralPath $file.Path).Hash -ne $file.Hash) { throw "Changed input $($file.Path)." }
    }
    Write-Output "PASS $case $Presenter $Fault ($($result.checks.Count) checks)"
} finally {
    $mutex.ReleaseMutex()
    $mutex.Dispose()
    foreach ($var in $variables) {
        if ($null -eq $saved[$var]) {
            if (Test-Path -LiteralPath "Env:$var") { Remove-Item -LiteralPath "Env:$var" }
        } else {
            [Environment]::SetEnvironmentVariable($var, $saved[$var], 'Process')
        }
    }
}
