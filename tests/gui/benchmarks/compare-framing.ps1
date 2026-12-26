#requires -Version 7.0
param(
    [Parameter(Mandatory)] [string]$BaselineBuild,
    [Parameter(Mandatory)] [string]$BaselineRevision,
    [Parameter(Mandatory)] [string]$CandidateBuild,
    [Parameter(Mandatory)] [string]$CandidateRevision,
    [Parameter(Mandatory)] [string]$FixtureDir,
    [Parameter(Mandatory)] [string]$ReportDir,
    [switch]$SelfCompare,
    [switch]$Selection,
    [string]$QtRoot = 'C:/lang/qt/6.11.3/msvc2022_64'
)

$ErrorActionPreference = 'Stop'
$builds = @{ baseline = $BaselineBuild; candidate = $CandidateBuild }
$revisions = @{ baseline = $BaselineRevision; candidate = $CandidateRevision }
foreach ($path in $builds.Values) {
    if (!(Test-Path -LiteralPath "$path/zopana_framing_trace.exe" -PathType Leaf)) {
        throw "Build zopana_framing_trace first in $path"
    }
}
$sameBuild = (Resolve-Path -LiteralPath $BaselineBuild).Path -eq (Resolve-Path -LiteralPath $CandidateBuild).Path
if ($SelfCompare -and (!$sameBuild -or $BaselineRevision -ne $CandidateRevision)) {
    throw 'Self-comparison requires one build and one revision.'
}
if (!$SelfCompare -and $sameBuild) { throw 'Use -SelfCompare to measure variation within a single build.' }
$root = (New-Item -ItemType Directory -Path $ReportDir).FullName
$variables = 'PATH', 'QT_QPA_PLATFORM_PLUGIN_PATH', 'QT_SCALE_FACTOR_ROUNDING_POLICY', 'QT_SCALE_FACTOR'
$saved = @{}
foreach ($name in $variables) { $saved[$name] = [Environment]::GetEnvironmentVariable($name) }
try {
    foreach ($round in 1..3) {
        $order = if ($round -eq 2) { 'candidate', 'baseline' } else { 'baseline', 'candidate' }
        foreach ($role in $order) {
            Write-Output "Round $round $role"
            & "$PSScriptRoot/run-framing.ps1" -BuildDir $builds[$role] -Revision $revisions[$role] `
                -FixtureDir $FixtureDir -QtRoot $QtRoot -ReportDir "$root/$role-$round" -Selection:$Selection
            $env:PATH = $saved['PATH']
        }
    }
} finally {
    foreach ($name in $variables) { [Environment]::SetEnvironmentVariable($name, $saved[$name]) }
}
$options = @()
if ($Selection) { $options += '--paired-selection' }
& python "$PSScriptRoot/framing-evidence.py" $root @options
if ($LASTEXITCODE) { throw 'The framing reports could not be paired.' }
