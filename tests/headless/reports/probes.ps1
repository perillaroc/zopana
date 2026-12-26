$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../../gui/probe-report.ps1"
$dir = (New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString('N')))).FullName
$log = "$dir/stage.log"
$json = "$dir/report.json"
$ini = "$dir/settings.ini"
function Confirm-Rejection([scriptblock]$Test, [string]$Pattern) {
    try { & $Test }
    catch {
        if ($_.Exception.Message -notmatch $Pattern) { throw }
        return
    }
    throw "Accepted invalid evidence ($Pattern)"
}
try {
    'profile' | Set-Content $ini
    foreach ($stage in 'write', 'read', 'rotation', 'restart') {
        $marker = "COMPLETE $stage current"
        foreach ($bad in '', $marker, "PASS open fixture", "PASS ok`nCOMPLETE $stage stale",
                 "PASS ok`n$marker`ntrailing data", "FAIL one`nPASS two`n$marker") {
            $bad | Set-Content $log
            Confirm-Rejection { Assert-ProbeReport $stage current $log } 'Incomplete log'
        }
        "PASS ok`n$marker" | Set-Content $log
        Confirm-Rejection { Assert-ProbeReport $stage current $log -ExitCode 1 } 'exit code'
        Confirm-Rejection { Assert-ProbeReport $stage current $log -RequiredFiles "$ini.missing" } 'Missing'
        if ((Assert-ProbeReport $stage current $log -RequiredFiles $ini) -ne 1) { throw "Wrong check count" }
        if ($stage -in 'write', 'read') { continue }
        $report = @{passed=$true; run='current'; stage=$stage; dpr=1.25}
        $validate = { Assert-ProbeReport $stage current $log -Json $json -Dpr 1.25 }
        Confirm-Rejection $validate 'Invalid JSON'
        foreach ($bad in '{', '', 'null', '[]', '{"passed":true}') {
            $bad | Set-Content $json
            Confirm-Rejection $validate 'Invalid JSON|unsuccessful'
        }
        foreach ($pair in @{run='old'}, @{passed=$false}, @{passed='true'}, @{stage='other'}, @{dpr=2}) {
            $wrong = $report.Clone()
            foreach ($key in $pair.Keys) { $wrong[$key] = $pair[$key] }
            $wrong | ConvertTo-Json | Set-Content $json
            Confirm-Rejection $validate 'unsuccessful'
        }
        $report | ConvertTo-Json | Set-Content $json
        if ((& $validate) -ne 1) { throw "Good report rejected" }
        Remove-Item -LiteralPath $json
    }
    # Refuse to reuse files even when they have plausible names and contents.
    Confirm-Rejection { Invoke-CheckedProbe unused @() write "$dir/unused.log" -RequiredFiles $ini } 'already exists'
    Write-Output 'PASS complete, interrupted, zero-check, missing, malformed and stale probe evidence'
} finally {
    Remove-Item -LiteralPath $dir -Recurse
}
