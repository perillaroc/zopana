param(
    [Parameter(Mandatory)] [string]$BuildDir,
    [Parameter(Mandatory)] [string]$ReportDir,
    [Parameter(Mandatory)] [string]$FixtureDir,
    [string]$QtRoot = 'C:/lang/qt/6.11.3/msvc2022_64',
    [ValidateScript({ $_ -gt 0 })] [double]$NativeDpr = 1
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../probe-report.ps1"
$buildPath = (Resolve-Path -LiteralPath $BuildDir).Path
$fixturePath = (Resolve-Path -LiteralPath $FixtureDir).Path
$exe = (Resolve-Path -LiteralPath "$buildPath/zopana_playback_rotation.exe").Path
$env:PATH = "$QtRoot/bin;$env:PATH"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$QtRoot/plugins/platforms"
$env:QT_SCALE_FACTOR_ROUNDING_POLICY = 'PassThrough'
$runPath = $ReportDir
New-Item -ItemType Directory -Path $runPath | Out-Null
Write-Output "Evidence: $runPath"
& python "$PSScriptRoot/../../fixtures/rotation.py" $fixturePath "$runPath/media"
if ($LASTEXITCODE) { throw "Fixture generation failed ($LASTEXITCODE)" }
& python "$PSScriptRoot/../../fixtures/inspection.py" "$runPath/media/inspection"
if ($LASTEXITCODE) { throw "Pixel fixture generation failed ($LASTEXITCODE)" }
Get-FileHash -Algorithm SHA256 -LiteralPath $exe, "$buildPath/libmpv-2.dll" |
    ConvertTo-Json | Set-Content -LiteralPath "$runPath/build-hashes.json" -Encoding utf8

$validationLock = [Threading.Mutex]::new($false, 'Local\zopana-ui-validation')
if (!$validationLock.WaitOne(0)) { $validationLock.Dispose(); throw 'Another UI validation run is active.' }
try {
    foreach ($percent in 100, 125, 150, 200) {
        $dpr = ($percent / 100.0).ToString('G17', [Globalization.CultureInfo]::InvariantCulture)
        $env:QT_SCALE_FACTOR = (($percent / 100.0) / $NativeDpr).ToString('G17', [Globalization.CultureInfo]::InvariantCulture)
        $profile = Join-Path $runPath "dpr-$percent"
        $probeArgs = @("$runPath/media", $profile, $dpr)
        Invoke-CheckedProbe $exe $probeArgs rotation "$runPath/dpr-$percent.log" `
            -RequiredFiles "$profile/window-layout-minimum.png", "$profile/config/settings.ini" -Json "$profile/results.json" -Dpr ($percent / 100.0)
        Invoke-CheckedProbe $exe ($probeArgs + '--read') restart "$runPath/restart-$percent.log" `
            -Json "$profile/restart.json" -Dpr ($percent / 100.0)
    }
} finally {
    $validationLock.ReleaseMutex()
    $validationLock.Dispose()
}
