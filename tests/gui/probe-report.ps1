# A probe can exit with code zero while opening a file, before it runs the scenario.
function Assert-ProbeReport {
    param([string]$Stage, [string]$Run, [string]$Log, [string[]]$RequiredFiles,
          [string]$Json, [double]$Dpr, [int]$ExitCode)
    if ($ExitCode -ne 0) { throw "Process exit code $ExitCode" }
    $lines = @(Get-Content -LiteralPath $Log -Encoding utf8 | Where-Object { $_.Trim() })
    $checks = @($lines -cmatch '^PASS \S').Count
    if (!$checks -or ($lines -cmatch '^FAIL ') -or $lines[-1] -cne "COMPLETE $Stage $Run") {
        throw "Incomplete log ($checks checks, expected COMPLETE $Stage $Run): $Log"
    }
    foreach ($path in $RequiredFiles) {
        if (!(Test-Path -LiteralPath $path -PathType Leaf) -or !(Get-Item -LiteralPath $path).Length) {
            throw "Missing or empty output: $path"
        }
    }
    if ($Json) {
        try { $summary = Get-Content -LiteralPath $Json -Raw -Encoding utf8 | ConvertFrom-Json -NoEnumerate -ErrorAction Stop }
        catch { throw "Invalid JSON in $Json ($($_.Exception.Message))" }
        if ($summary -isnot [pscustomobject] -or $summary.passed -isnot [bool] -or !$summary.passed -or
            $summary.run -cne $Run -or $summary.stage -cne $Stage -or $summary.dpr -ne $Dpr) {
            throw "Missing, stale or unsuccessful report: $Json"
        }
    }
    return $checks
}

function Invoke-CheckedProbe {
    param([string]$Exe, [string[]]$Arguments, [string]$Stage, [string]$Log,
          [string[]]$RequiredFiles, [string]$Json, [double]$Dpr)
    $run = [guid]::NewGuid().ToString('N')
    $previous = $env:ZOPANA_PROBE_RUN
    try {
        foreach ($path in @($Log) + $RequiredFiles + @($Json)) {
            if ($path -and (Test-Path -LiteralPath $path)) { throw "Output already exists: $path" }
        }
        $env:ZOPANA_PROBE_RUN = $run
        & $Exe @Arguments 2>&1 | Out-File -LiteralPath $Log -Encoding utf8
        $checks = Assert-ProbeReport $Stage $run $Log $RequiredFiles $Json $Dpr $LASTEXITCODE
        Write-Output "PASS $Stage ($checks checks, run $run): $Log"
    } catch {
        if (Test-Path -LiteralPath $Log) { Get-Content -LiteralPath $Log -Tail 35 -Encoding utf8 }
        throw "Probe $Stage, run $run, log $Log, hashes in build-hashes.json. $($_.Exception.Message)"
    } finally {
        $env:ZOPANA_PROBE_RUN = $previous
    }
}
