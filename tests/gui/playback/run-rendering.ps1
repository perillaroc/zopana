param(
    [Parameter(Mandatory)][string]$BuildDir,
    [Parameter(Mandatory)][string]$FixtureDir,
    [Parameter(Mandatory)][string]$ReportDir
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Path $ReportDir | Out-Null
function Run-Case([string]$mode, [double]$factor, [string]$name) {
    $env:QT_SCALE_FACTOR = $factor.ToString('G17', [Globalization.CultureInfo]::InvariantCulture)
    & "$BuildDir/zopana_rendering.exe" $mode $FixtureDir "$ReportDir/$name" 2>&1 | Out-File -Encoding utf8 "$ReportDir/$name.log"
    if ($LASTEXITCODE) {
        Get-Content -LiteralPath "$ReportDir/$name.log" -Tail 20
        throw "Rendering check $name failed ($LASTEXITCODE)"
    }
    Write-Output "PASS $name"
}
Run-Case 'info' 1 'environment'
$nativeDpr = (Get-Content -Raw -Encoding utf8 -LiteralPath "$ReportDir/environment/results.json" | ConvertFrom-Json).details.devicePixelRatio
foreach ($percent in @(100, 150, 200)) {
    $factor = ($percent / 100.0) / $nativeDpr
    $baselineMode = if ($percent -eq 100) { 'baseline-perf' } else { 'baseline' }
    Run-Case $baselineMode $factor "baseline-$percent"
    Run-Case 'probe' $factor "probe-$percent"
}
& python "$PSScriptRoot/analyze-rendering.py" $ReportDir
if ($LASTEXITCODE) { throw 'Rendering image analysis failed' }
$identities = Get-ChildItem -LiteralPath $PSScriptRoot -File | Get-FileHash -Algorithm SHA256
$identities | Select-Object Path,Hash | ConvertTo-Json | Set-Content -Encoding utf8 "$ReportDir/probe-source-hashes.json"
Write-Output "Evidence: $ReportDir"
