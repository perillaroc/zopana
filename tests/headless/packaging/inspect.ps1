param(
    [Parameter(Mandatory)][string]$Archive,
    [string]$ExpectedSha256,
    [Parameter(Mandatory)][string]$EvidenceRoot
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/archive.ps1"
$folder = (New-Item -ItemType Directory -Path (Join-Path $EvidenceRoot ([guid]::NewGuid())) -Force).FullName
$record = [ordered]@{ status = 'FAILED'; checks = [ordered]@{} }
try {
    $null = Expand-VerifiedArchive $Archive $ExpectedSha256 $folder $record
    $record.status = 'PREFLIGHT_ONLY'
    Write-Output "Verified $($record.manifestFiles) files in $Archive"
} finally {
    $record | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath "$folder/result.json" -Encoding utf8
}
