param(
    [Parameter(Mandatory)] [string]$BuildDir,
    [Parameter(Mandatory)] [string]$ReportDir,
    [Parameter(Mandatory)] [string]$FixtureDir,
    [string]$QtRoot = 'C:/lang/qt/6.11.3/msvc2022_64',
    [ValidateScript({ $_ -gt 0 })][double]$NativeDpr = 2,
    [switch]$Reference,
    [switch]$ReferenceImages,
    [switch]$Study,
    [string]$StudyMedia,
    [ValidateSet('no','d3d11va-copy')][string]$StudyDecoder,
    [string]$Revision,
    [switch]$Cadence,
    [switch]$RenderTimeout,
    [switch]$SlowSettings
)

$ErrorActionPreference = 'Stop'
if (([int]$Reference.IsPresent + [int]$ReferenceImages.IsPresent + [int]$Study.IsPresent + [int]$Cadence.IsPresent + [int]$RenderTimeout.IsPresent + [int]$SlowSettings.IsPresent) -gt 1) {
    throw 'Choose one focused frame-step mode.'
}
if ($StudyDecoder -and !$Revision) { throw 'Decoder studies require -Revision.' }
if ($StudyMedia -and !$Study) { throw 'StudyMedia requires -Study.' }
if (($StudyDecoder -and !$Study -and !$Cadence) -or ($Cadence -and !$StudyDecoder)) {
    throw 'Choose -Study or -Cadence with a decoder request.'
}
$buildPath = (Resolve-Path -LiteralPath $BuildDir).Path
$fixtures = (Resolve-Path -LiteralPath $FixtureDir).Path
$exe = (Resolve-Path -LiteralPath "$buildPath/zopana_playback_frames.exe").Path
$runPath = $ReportDir
New-Item -ItemType Directory -Path $runPath | Out-Null

function New-Fixture {
    & ffmpeg -hide_banner -loglevel error @args
    if ($LASTEXITCODE) { throw "FFmpeg failed to generate $($args[-1])" }
}

function Get-AudioPacketCount([string]$Path) {
    $count = & ffprobe -v error -select_streams a:0 -count_packets -show_entries stream=nb_read_packets -of csv=p=0 $Path
    if ($LASTEXITCODE -or !$count -or $count -notmatch '^[1-9][0-9]*$') { throw "Cannot count audio packets in $Path" }
    return [int]$count
}

function Get-CompletedProbeChecks([string]$Path, [string]$Completion, [int]$Code) {
    $lines = @(Get-Content -LiteralPath $Path -Encoding utf8)
    $count = @($lines -cmatch '^PASS ').Count
    if ($Code -ne 0 -or !$count -or $lines -cnotcontains $Completion) {
        Get-Content -LiteralPath $Path -Tail 65 -Encoding utf8 | Out-Host
        throw "Incomplete frame probe in $Path (exit $Code, $count checks, expected '$Completion')."
    }
    return $count
}

$testsrc = @('-f', 'lavfi', '-i', 'testsrc2=s=160x90:r=25:d=9')
$encode = @('-c:v', 'libx264', '-g', '150', '-bf', '2', '-sc_threshold', '0')
if ($Cadence) { $encode += @('-fflags', '+bitexact', '-flags:v', '+bitexact', '-threads', '1') }
New-Fixture @testsrc @encode "$runPath/cfr.mkv"
New-Fixture @testsrc -vf "select='lt(t,3)+between(t,3,6)*not(mod(n,5))+gt(t,6)*not(mod(n,2))'" -fps_mode vfr @encode "$runPath/vfr.mkv"
$marker = "drawbox=x=312:y=160:w=16:h=12:c=lime:t=fill:enable='eq(n,25)',drawbox=x=300:y=180:w=16:h=12:c=blue:t=fill:enable='eq(n,26)'"
New-Fixture -f lavfi -i 'color=c=0x202020:s=640x360:r=25:d=3' -vf $marker @encode "$runPath/marker.mkv"
# The single PNG already supplies exactly one cover. A video frame limit can
# end the mux before FFmpeg has copied the entire audio stream.
$audio = "$fixtures/audio.m4a"
$cover = "$runPath/audio-cover.m4a"
New-Fixture -i $audio -i "$fixtures/grid.png" -map '0:a' -map '1:v' '-c:a' copy '-c:v' mjpeg '-disposition:v:0' attached_pic $cover
if ((Get-AudioPacketCount $cover) -ne (Get-AudioPacketCount $audio)) {
    throw "Attaching the cover changed the audio packet count in $cover"
}

$media = [ordered]@{ cfr = "$runPath/cfr.mkv"; vfr = "$runPath/vfr.mkv"; '4k' = "$fixtures/motion-4k.mp4" }
if ($StudyMedia) { $media['4k'] = (Resolve-Path -LiteralPath $StudyMedia).Path }
if ($Study) {
    $files = $exe, "$buildPath/zopana.exe", "$buildPath/libmpv-2.dll", $media['4k']
    & "$PSScriptRoot/../benchmarks/save-environment.ps1" -Build $buildPath -QtRoot $QtRoot -Reports $runPath -Paths $files -Revision $Revision
} elseif ($Cadence) {
    $files = $exe, "$buildPath/zopana.exe", "$buildPath/libmpv-2.dll", $media['cfr'], $media['vfr']
    & "$PSScriptRoot/../benchmarks/save-environment.ps1" -Build $buildPath -QtRoot $QtRoot -Reports $runPath -Paths $files -Revision $Revision
}
foreach ($name in $media.Keys) {
    & ffprobe -v error -select_streams v:0 -show_entries frame=best_effort_timestamp_time,key_frame -of json $media[$name] |
        Out-File -LiteralPath "$runPath/$name-frames.json" -Encoding utf8
    if ($LASTEXITCODE) { throw "FFprobe failed to read frames from $($media[$name])" }
}

$log = Join-Path $runPath 'probe.log'
Write-Output "Evidence: $runPath"
$validationLock = [Threading.Mutex]::new($false, 'Local\zopana-ui-validation')
if (!$validationLock.WaitOne(0)) { $validationLock.Dispose(); throw 'Another UI validation run is active.' }
$previousPath = $env:PATH
$previousPlatform = $env:QT_QPA_PLATFORM_PLUGIN_PATH
$previousScale = $env:QT_SCALE_FACTOR
try {
    $env:PATH = "$QtRoot/bin;$env:PATH"
    $env:QT_QPA_PLATFORM_PLUGIN_PATH = "$QtRoot/plugins/platforms"
    $probeArgs = @($fixtures, $runPath)
    if ($Reference) { $probeArgs += '--reference' }
    if ($ReferenceImages) { $probeArgs += '--reference-images' }
    if ($Cadence) { $probeArgs += @('--cadence', $StudyDecoder) }
    elseif ($StudyDecoder) { $probeArgs += @('--study-decoder', $StudyDecoder, $media['4k']) }
    elseif ($Study) { $probeArgs += @('--study', $media['4k']) }
    if ($RenderTimeout) { $probeArgs += '--render-timeout' }
    if ($SlowSettings) { $probeArgs += '--slow-settings' }
    $completion = if ($Reference -or $ReferenceImages) { 'COMPLETE reference comparison' }
        elseif ($StudyDecoder) { 'COMPLETE decoder study' }
        elseif ($RenderTimeout) { 'COMPLETE render timeout' }
        elseif ($SlowSettings) { 'COMPLETE slow settings' }
        # The unmodified baseline also runs -Study and emits this final assertion.
        elseif ($Study) { 'PASS the 4K image returns to the original without additional stepping' }
        else { 'COMPLETE frame step' }
    & $exe @probeArgs 2>&1 | Out-File -LiteralPath $log -Encoding utf8
    $checks = Get-CompletedProbeChecks $log $completion $LASTEXITCODE
    if ($StudyDecoder -and !(Test-Path -LiteralPath "$runPath/decoder.json" -PathType Leaf)) {
        throw 'Missing decoder path evidence.'
    }
    if ($Study) {
        $steps = Get-Content -LiteralPath "$runPath/4k-timings.json" -Raw | ConvertFrom-Json
        if ($steps.Count -ne 30) { throw 'Missing timing samples.' }
    }
    $environment = (Select-String -LiteralPath $log -Pattern '^Qt ').Line
    if ($Reference -or $ReferenceImages) {
        & python "$PSScriptRoot/../../fixtures/inspection.py" "$runPath/inspection"
        if ($LASTEXITCODE) { throw 'Could not create the lossless inspection fixtures.' }
        $scales = if ($Reference) { 100 } else { 100, 125, 150, 200 }
        $culture = [Globalization.CultureInfo]::InvariantCulture
        foreach ($percent in $scales) {
            $env:QT_SCALE_FACTOR = ($percent / 100.0 / $NativeDpr).ToString('G17', $culture)
            $folder = "$runPath/comparison-$percent"
            $arguments = @($fixtures, $folder, '--compare', ($percent / 100.0).ToString('G17', $culture))
            if ($Reference) { $arguments += '--clipboard' }
            & $exe @arguments 2>&1 | Out-File -LiteralPath "$folder.log" -Encoding utf8
            $null = Get-CompletedProbeChecks "$folder.log" 'COMPLETE sliding comparison' $LASTEXITCODE
            & python "$PSScriptRoot/verify-comparison.py" $folder
            if ($LASTEXITCODE) { throw "Pixel verification failed at $percent%." }
        }
    }
    if ($Reference) {
        Write-Output "PASS reference comparison ($checks checks, $environment)"
    } elseif ($ReferenceImages) {
        Write-Output "PASS reference images without clipboard access ($checks checks, $environment)"
    } elseif ($RenderTimeout) {
        Write-Output "PASS render timeout recovery ($checks checks, $environment)"
        Select-String -LiteralPath $log -Pattern '^4K render stall ' | ForEach-Object Line
    } elseif ($SlowSettings) {
        Write-Output "PASS slow settings write ($checks checks, $environment)"
        Select-String -LiteralPath $log -Pattern '^4K |^First settings write held ' | ForEach-Object Line
        $restartLog = Join-Path $runPath 'restart.log'
        & $exe $fixtures $runPath --read-slow-settings 2>&1 | Out-File -LiteralPath $restartLog -Encoding utf8
        $null = Get-CompletedProbeChecks $restartLog 'COMPLETE settings restart' $LASTEXITCODE
        Write-Output 'PASS restart restores last settings'
    } else {
        Write-Output "PASS frame step ($checks checks, $environment)"
        Select-String -LiteralPath $log -Pattern '^4K ' | ForEach-Object Line
    }
} finally {
    $env:PATH = $previousPath
    $env:QT_QPA_PLATFORM_PLUGIN_PATH = $previousPlatform
    $env:QT_SCALE_FACTOR = $previousScale
    $validationLock.ReleaseMutex()
    $validationLock.Dispose()
}
