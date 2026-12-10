param(
    [Parameter(Mandatory)][string]$Suite,
    [Parameter(Mandatory)][string]$Runner,
    [Parameter(Mandatory)][string]$BuildDir,
    [Parameter(Mandatory)][string]$QtRoot,
    [Parameter(Mandatory)][string]$FixtureDir,
    [Parameter(Mandatory)][string]$Archive,
    [string]$Variant
)
$ErrorActionPreference = 'Stop'
$env:PATH = "$QtRoot/bin;$env:PATH"
$env:QT_QPA_PLATFORM = 'windows'
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$QtRoot/plugins/platforms"
$env:QT_SCALE_FACTOR_ROUNDING_POLICY = 'PassThrough'
$env:QT_SCALE_FACTOR = '1'
$env:PYTHONUTF8 = '1'
$culture = [Globalization.CultureInfo]::InvariantCulture
$dpr = & "$BuildDir/zopana_rendering.exe" --native-dpr
if ($LASTEXITCODE) { throw 'Could not measure the primary display DPI.' }
$nativeDpr = [double]::Parse($dpr, $culture)
$reportDir = Join-Path $BuildDir ("reports/$Suite-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
$entry = Get-Command (Join-Path $PSScriptRoot $Runner)
$available = @{
    Suite = $Suite; BuildDir = $BuildDir; QtRoot = $QtRoot; FixtureDir = $FixtureDir
    Archive = $Archive; ReportDir = $reportDir; NativeDpr = $nativeDpr
}
$parameters = @{}
foreach ($key in $available.Keys) {
    if ($entry.Parameters.ContainsKey($key)) { $parameters[$key] = $available[$key] }
}
if ($Variant) { $parameters[$Variant] = $true }
# Direct script invocations and concurrent CTest processes share this desktop.
$mutex = [Threading.Mutex]::new($false, 'Local\zopana-ui-validation')
try {
    if (!$mutex.WaitOne(0)) { throw 'Another desktop validation is active.' }
    try { & $entry @parameters } finally { $mutex.ReleaseMutex() }
} finally { $mutex.Dispose() }
