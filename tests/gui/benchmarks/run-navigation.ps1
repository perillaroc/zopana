#requires -Version 7.0
param(
    [Parameter(Mandatory)][string]$BuildDir,
    [Parameter(Mandatory)][string]$FixtureDir,
    [Parameter(Mandatory)][string]$ReportDir,
    [Parameter(Mandatory)][string]$Revision,
    [Parameter(Mandatory)][ValidateSet('geometry', 'image')][string]$Mode,
    [string]$QtRoot = 'C:/lang/qt/6.11.3/msvc2022_64',
    [switch]$Stress
)
$ErrorActionPreference = 'Stop'
$build = (Resolve-Path -LiteralPath $BuildDir).Path
$fixtures = (Resolve-Path -LiteralPath $FixtureDir).Path
$exe = (Resolve-Path -LiteralPath "$build/zopana_navigation_trace.exe").Path
$cases = [ordered]@{
    'grid-paused' = "$fixtures/grid.mp4"
    '4k-paused' = "$fixtures/motion-4k.mp4"
    '4k-playing' = "$fixtures/motion-4k.mp4"
}
if ($Stress) {
    $cases = [ordered]@{ 'stress' = (Resolve-Path -LiteralPath "$fixtures/../zopana-ui-m2-v1/long-grid.mp4").Path }
}
$reports = (New-Item -ItemType Directory -Path $ReportDir).FullName
$env:PATH = "$QtRoot/bin;$env:PATH"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$QtRoot/plugins/platforms"
$env:QT_SCALE_FACTOR_ROUNDING_POLICY = 'PassThrough'
$env:QT_SCALE_FACTOR = '1'
$paths = @($exe, "$build/zopana.exe", "$build/libmpv-2.dll") + @($cases.Values | Select-Object -Unique)
& "$PSScriptRoot/save-environment.ps1" -Build $build -QtRoot $QtRoot -Reports $reports -Revision $Revision -Paths $paths
$lock = [Threading.Mutex]::new($false, 'Local\zopana-ui-validation')
try {
    if (!$lock.WaitOne(0)) { throw 'Another desktop validation is active.' }
    try {
        foreach ($case in $cases.Keys) {
            $output = Join-Path $reports $case
            & $exe $cases[$case] $output $case $Mode 2>&1 | Out-File -LiteralPath "$output.log" -Encoding utf8
            if ($LASTEXITCODE -or !(Test-Path -LiteralPath "$output/results.json" -PathType Leaf)) {
                Get-Content -LiteralPath "$output.log" -Tail 16
                throw "Incomplete $case $Mode run ($LASTEXITCODE)"
            }
            Write-Output "PASS $case $Mode"
        }
    } finally { $lock.ReleaseMutex() }
} finally { $lock.Dispose() }
