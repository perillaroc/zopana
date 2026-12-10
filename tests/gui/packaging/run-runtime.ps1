param([string]$BuildDir, [string]$Archive, [string]$FixtureDir, [string]$ReportDir)
$ErrorActionPreference = 'Stop'
& python "$PSScriptRoot/verify-runtime.py" $BuildDir $Archive "$FixtureDir/grid.mp4" $ReportDir
if ($LASTEXITCODE) { throw 'Portable runtime smoke test failed.' }
