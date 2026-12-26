#requires -Version 7.0
param(
    [Parameter(Mandatory)] [string]$BaselineBuild,
    [Parameter(Mandatory)] [string]$BaselineRevision,
    [Parameter(Mandatory)] [string]$CandidateBuild,
    [Parameter(Mandatory)] [string]$CandidateRevision,
    [Parameter(Mandatory)] [string]$FixtureDir,
    [Parameter(Mandatory)] [string]$ReportDir,
    [string]$QtRoot = 'C:/lang/qt/6.11.3/msvc2022_64'
)

$ErrorActionPreference = 'Stop'
$root = (New-Item -ItemType Directory -Path $ReportDir).FullName
$dirs = [Collections.Generic.List[string]]::new()
$originalPath = $env:PATH
function Measure-PlaybackInput([string]$Name, [string]$Build, [string]$Revision) {
    Write-Output "4K $Name"
    $path = Join-Path $root $Name
    try {
        & "$PSScriptRoot/run-framing.ps1" -BuildDir $Build -Revision $Revision -Diagnostics `
            -ReportDir $path -FixtureDir $FixtureDir -QtRoot $QtRoot
    } finally {
        $env:PATH = $originalPath
    }
    $dirs.Add($path)
    $summary = & python "$PSScriptRoot/framing-diagnostics.py" @dirs
    if ($LASTEXITCODE) { throw "Cannot summarize $path" }
    $summary | Set-Content -LiteralPath "$root/timelines.json" -Encoding utf8
}
foreach ($round in 1..3) {
    if ($round -ne 2) { Measure-PlaybackInput "baseline-$round" $BaselineBuild $BaselineRevision }
    Measure-PlaybackInput "candidate-$round" $CandidateBuild $CandidateRevision
    if ($round -eq 2) { Measure-PlaybackInput "baseline-$round" $BaselineBuild $BaselineRevision }
}
$rows = Get-Content -LiteralPath "$root/timelines.json" -Raw | ConvertFrom-Json
if (!($rows | Where-Object { $_.firstUs.swap -ge 1000000 -or $_.maxGap.gapUs -ge 1000000 })) {
    foreach ($n in 1..10) { Measure-PlaybackInput "extra-$n" $CandidateBuild $CandidateRevision }
}
