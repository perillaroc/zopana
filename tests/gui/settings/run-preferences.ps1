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
$exe = (Resolve-Path -LiteralPath "$buildPath/zopana_playback_preferences.exe").Path
$env:PATH = "$QtRoot/bin;$env:PATH"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$QtRoot/plugins/platforms"
$env:QT_SCALE_FACTOR_ROUNDING_POLICY = 'PassThrough'
$runPath = $ReportDir
$mediaPath = Join-Path $runPath 'media'
New-Item -ItemType Directory -Path $mediaPath | Out-Null
foreach ($name in '网格 multi.mkv','portrait.mp4','motion-1080.mp4','audio.m4a') {
    Copy-Item -LiteralPath (Join-Path $fixturePath $name) -Destination $mediaPath
}
Get-ChildItem -LiteralPath $mediaPath -File | Get-FileHash -Algorithm SHA256 | ConvertTo-Json |
    Set-Content -LiteralPath "$runPath/fixture-hashes.json" -Encoding utf8
Get-FileHash -Algorithm SHA256 -LiteralPath $exe, "$buildPath/zopana.exe", "$buildPath/libmpv-2.dll" | ConvertTo-Json |
    Set-Content -LiteralPath "$runPath/build-hashes.json" -Encoding utf8
Write-Output "Evidence: $runPath"

$validationLock = [Threading.Mutex]::new($false, 'Local\zopana-ui-validation')
if (!$validationLock.WaitOne(0)) { $validationLock.Dispose(); throw 'Another UI validation run is active.' }
try {
    foreach ($percent in 100, 150, 200) {
        $env:QT_SCALE_FACTOR = (($percent / 100.0) / $NativeDpr).ToString('G17', [Globalization.CultureInfo]::InvariantCulture)
        $profilePath = Join-Path $runPath "dpr-$percent"
        foreach ($mode in 'write', 'read') {
            $log = Join-Path $runPath "dpr-$percent-$mode.log"
            $files = if ($mode -eq 'write') {
                "$profilePath/config/settings.ini", "$profilePath/view-before.png"
            } else {
                "$profilePath/view-after.png", "$profilePath/view-portrait.png"
            }
            Invoke-CheckedProbe $exe @($mode, $mediaPath, $profilePath) $mode $log -RequiredFiles $files
            if ($mode -eq 'write') {
                Copy-Item -LiteralPath "$profilePath/config/settings.ini" -Destination "$profilePath/saved-before-restart.ini"
            }
        }
    }
} finally {
    $validationLock.ReleaseMutex()
    $validationLock.Dispose()
}
