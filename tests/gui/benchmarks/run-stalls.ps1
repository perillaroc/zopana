#requires -version 7.0
param(
    [Parameter(Mandatory)][string]$BuildDir,
    [Parameter(Mandatory)][string]$ReportDir,
    [Parameter(Mandatory)][string]$Revision,
    [string]$QtRoot = 'C:/lang/qt/6.11.3/msvc2022_64'
)
$ErrorActionPreference = 'Stop'
$build = (Resolve-Path -LiteralPath $BuildDir).Path
$out = (Resolve-Path -LiteralPath $ReportDir).Path
$env:ZOPANA_STALL_PLAN = "$out/plan.json"
$plan = Get-Content -LiteralPath $env:ZOPANA_STALL_PLAN -Raw -Encoding utf8 | ConvertFrom-Json
$media = (Resolve-Path -LiteralPath $plan.path).Path
$destination = "$out/trial"
if (Test-Path -LiteralPath $destination) { throw 'Use a fresh output directory.' }
switch ($plan.probe) {
    'navigation' {
        $exe = "$build/zopana_navigation_trace.exe"
        $options = @($media, $destination, $plan.scenario, $plan.mode)
    }
    'framing' {
        $exe = "$build/zopana_framing_trace.exe"
        $options = @((Split-Path -Parent $media), $destination, $plan.scenario, $plan.mode)
        if ($plan.selection) { $options += '--selection' }
    }
    'inspection' {
        $exe = "$build/zopana_inspection_trace.exe"
        $options = @($media, $destination)
    }
    default { throw 'Unknown timing probe.' }
}
$paths = @($exe, "$build/zopana.exe", "$build/libmpv-2.dll", $media)
if ($plan.source) { $paths += $plan.source }
& "$PSScriptRoot/save-environment.ps1" -Build $build -QtRoot $QtRoot -Reports $out -Revision $Revision -Paths $paths
$env:PATH = "$QtRoot/bin;$env:PATH"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$QtRoot/plugins/platforms"
$env:QT_SCALE_FACTOR_ROUNDING_POLICY = 'PassThrough'
$env:QT_SCALE_FACTOR = '1'
$lock = [Threading.Mutex]::new($false, 'Local\zopana-ui-validation')
try {
    if (!$lock.WaitOne(0)) { throw 'Another desktop validation is active.' }
    try {
        & $exe @options 2>&1 | Out-File -LiteralPath "$out/probe.log" -Encoding utf8
        if ($LASTEXITCODE -or !(Test-Path -LiteralPath "$destination/results.json" -PathType Leaf)) {
            Get-Content "$out/probe.log" -Tail 20
            throw "Incomplete timing probe ($LASTEXITCODE)."
        }
    } finally { $lock.ReleaseMutex() }
} finally { $lock.Dispose() }
