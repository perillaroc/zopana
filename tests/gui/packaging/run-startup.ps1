param([string]$Archive, [string]$FixtureDir, [string]$ReportDir)
$ErrorActionPreference = 'Stop'
& "$PSScriptRoot/check-windows.ps1" -Archive $Archive -EvidenceRoot $ReportDir -StartupOnly -Fixture "$FixtureDir/motion-1080.mp4"
