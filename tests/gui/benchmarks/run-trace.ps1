#requires -version 7.0
param(
    [Parameter(Mandatory)][string]$BuildDir,
    [Parameter(Mandatory)][string]$ReportDir,
    [Parameter(Mandatory)][string]$Revision,
    [string]$QtRoot = 'C:/lang/qt/6.11.3/msvc2022_64',
    [ValidateScript({ $_ -gt 0 })][double]$NativeDpr = 2
)

$ErrorActionPreference = 'Stop'
$build = (Resolve-Path -LiteralPath $BuildDir).Path
$out = (Resolve-Path -LiteralPath $ReportDir).Path
$plan = Get-Content -Raw -LiteralPath "$out/plan.json" -Encoding utf8 | ConvertFrom-Json
$exe = (Resolve-Path -LiteralPath "$build/zopana_playback_trace.exe").Path
if (Test-Path -LiteralPath "$out/events.jsonl") { throw 'Trace already exists.' }
$paths = @($exe, "$build/zopana.exe", "$build/libmpv-2.dll") + $plan.media
& "$PSScriptRoot/save-environment.ps1" -Build $build -QtRoot $QtRoot -Reports $out -Revision $Revision -Paths $paths
$env:PATH = "$QtRoot/bin;$env:PATH"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$QtRoot/plugins/platforms"
$env:QT_SCALE_FACTOR_ROUNDING_POLICY = 'PassThrough'
$env:QT_SCALE_FACTOR = (1 / $NativeDpr).ToString('G17', [Globalization.CultureInfo]::InvariantCulture)
$mutex = [Threading.Mutex]::new($false, 'Local\zopana-ui-validation')
if (!$mutex.WaitOne(0)) { $mutex.Dispose(); throw 'Another UI validation run is active.' }
try {
    & $exe $out 2>&1 | Out-File -LiteralPath "$out/probe.log" -Encoding utf8
    if ($LASTEXITCODE) {
        Get-Content "$out/probe.log" -Tail 16
        throw "Playback trace failed (exit $LASTEXITCODE)."
    }
    $last = Get-Content "$out/events.jsonl" -Tail 1 | ConvertFrom-Json
    if ($last.kind -ne 'done' -or $last.checks -le 0) { throw 'Incomplete playback trace.' }
} finally {
    $mutex.ReleaseMutex()
    $mutex.Dispose()
}
