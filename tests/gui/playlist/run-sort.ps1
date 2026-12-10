param(
    [Parameter(Mandatory)] [string]$BuildDir,
    [Parameter(Mandatory)] [string]$ReportDir,
    [Parameter(Mandatory)] [string]$FixtureDir,
    [string]$QtRoot = 'C:/lang/qt/6.11.3/msvc2022_64',
    [ValidateScript({ $_ -gt 0 })] [double]$NativeDpr = 2,
    [ValidateSet('1','1.5','2')] [string[]]$Dpr = @('1','1.5','2'),
    [ValidateSet('ui','write','read','throughput','recovery')]
    [string[]]$Checks = @('ui','write','read','throughput','recovery')
)

$ErrorActionPreference = 'Stop'
$build = (Resolve-Path -LiteralPath $BuildDir).Path
$fixtures = (Resolve-Path -LiteralPath $FixtureDir).Path
$exe = (Resolve-Path -LiteralPath "$build/zopana_playlist_sort.exe").Path
$app = (Resolve-Path -LiteralPath "$build/zopana.exe").Path
$long = (Resolve-Path -LiteralPath "$fixtures/../zopana-ui-m2-v1/long-grid.mp4").Path
$bulk = (Resolve-Path -LiteralPath "$fixtures/../zopana-ui-m3-v1/large").Path
$run = $ReportDir
$media = Join-Path $run 'media'
New-Item -ItemType Directory -Path $run | Out-Null
& python "$PSScriptRoot/../../fixtures/metadata.py" $fixtures $media
if ($LASTEXITCODE) { throw 'Could not generate metadata fixtures' }
Copy-Item -LiteralPath $long -Destination "$media/playing-long.mp4"
Copy-Item -LiteralPath "$fixtures/external.srt" -Destination $media
$tagged = Join-Path $media '未播放 第02集.mp4'
$short = Join-Path $media 'new-version.mp4'
& ffmpeg -hide_banner -loglevel error -nostdin -n -i $tagged -t 3 -map 0 -c copy -metadata 'title=Replacement title' $short
if ($LASTEXITCODE) { throw 'Could not generate the replacement fixture' }
if ($Checks -contains 'throughput') {
    New-Item -ItemType Directory -Path "$media/bulk" | Out-Null
    Get-ChildItem -LiteralPath $bulk -File -Filter '*.mp4' | Sort-Object Name | Select-Object -First 999 | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination "$media/bulk"
    }
}
$sources = @($exe, $app, "$build/libmpv-2.dll") + (Get-ChildItem -LiteralPath $media -Recurse -File).FullName
Get-FileHash -Algorithm SHA256 -LiteralPath $sources | ConvertTo-Json | Set-Content -LiteralPath "$run/hashes.json" -Encoding utf8
Write-Output "Evidence: $run"

$saved = @{}
foreach ($name in 'PATH', 'QT_QPA_PLATFORM_PLUGIN_PATH', 'QT_SCALE_FACTOR_ROUNDING_POLICY', 'QT_SCALE_FACTOR') {
    $saved[$name] = [Environment]::GetEnvironmentVariable($name)
}
$lock = [Threading.Mutex]::new($false, 'Local\zopana-ui-validation')
if (!$lock.WaitOne(0)) { $lock.Dispose(); throw 'Another UI validation run is active.' }
try {
    $env:PATH = "$QtRoot/bin;$env:PATH"
    $env:QT_QPA_PLATFORM_PLUGIN_PATH = "$QtRoot/plugins/platforms"
    $env:QT_SCALE_FACTOR_ROUNDING_POLICY = 'PassThrough'
    $culture = [Globalization.CultureInfo]::InvariantCulture
    for ($index = 0; $index -lt $Dpr.Count; ++$index) {
        $scale = $Dpr[$index]
        $env:QT_SCALE_FACTOR = ([double]::Parse($scale, $culture) / $NativeDpr).ToString('G17', $culture)
        foreach ($mode in $Checks) {
            if ($index -and $mode -ne 'ui') { continue }
            $output = Join-Path $run "$scale-$mode"
            if ($mode -in 'write', 'read') { $output = Join-Path $run "$scale-preferences" }
            New-Item -ItemType Directory -Path $output -Force | Out-Null
            if ($mode -eq 'ui') { Copy-Item -LiteralPath $tagged -Destination "$media/replacement.mp4" -Force }
            $log = Join-Path $output "$mode.log"
            & $exe $mode $media $output 2>&1 | Out-File -LiteralPath $log -Encoding utf8
            if ($LASTEXITCODE) {
                Get-Content -LiteralPath $log -Tail 70 -Encoding utf8
                throw "Stage 5 $mode at DPR $scale failed ($LASTEXITCODE)."
            }
            $result = Get-Content -LiteralPath "$output/$mode.json" -Raw -Encoding utf8 | ConvertFrom-Json
            if (!$result.passed) { throw "Stage 5 $mode did not report success." }
            Write-Output "PASS $mode at DPR $scale ($($result.checks.Count) checks)"
        }
    }


} finally {
    $lock.ReleaseMutex()
    $lock.Dispose()
    foreach ($name in $saved.Keys) {
        [Environment]::SetEnvironmentVariable($name, $saved[$name], 'Process')
    }
}
