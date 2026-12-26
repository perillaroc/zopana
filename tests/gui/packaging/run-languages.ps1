param([string]$Archive, [string]$ReportDir)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
New-Item -Path $ReportDir -ItemType Directory | Out-Null
Write-Output "Evidence: $ReportDir"
Expand-Archive -LiteralPath $Archive -DestinationPath $ReportDir
$exe = Join-Path $ReportDir 'zopana-windows-x64/zopana.exe'
$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
Get-ChildItem Env: | Where-Object { $_.Name -like 'QT_*' -or $_.Name -eq 'CMAKE_PREFIX_PATH' } |
    ForEach-Object { Remove-Item -LiteralPath "Env:$($_.Name)" }
foreach ($language in 'en', 'zh-CN') {
    $profile = Join-Path $ReportDir $language
    New-Item -Path "$profile/config" -ItemType Directory | Out-Null
    @('[ui]', "language=$language") | Set-Content -LiteralPath "$profile/config/settings.ini" -Encoding utf8
    $expected = if ($language -eq 'en') { 'Open File…', 'Main menu' } else { '打开文件…', '主菜单' }
    $player = [Diagnostics.Process]::Start($exe, "--validation-profile ""$profile""")
    try {
        $names = @()
        $foundWindow = $false
        $startup = [Diagnostics.Stopwatch]::StartNew()
        do {
            Start-Sleep -Milliseconds 200
            $player.Refresh()
            if ($player.HasExited) { throw "Player exited before startup ($language)" }
            if ($player.MainWindowHandle -eq [IntPtr]::Zero) { continue }
            $foundWindow = $true
            $root = [Windows.Automation.AutomationElement]::FromHandle($player.MainWindowHandle)
            $names = $root.FindAll([Windows.Automation.TreeScope]::Descendants, [Windows.Automation.Condition]::TrueCondition) |
                ForEach-Object { $_.Current.Name }
            if ($names -contains $expected[0] -and $names -contains $expected[1]) { break }
        } while ($startup.Elapsed.TotalSeconds -lt 15)
        $names | Set-Content -LiteralPath "$profile/controls.txt" -Encoding utf8
        if (!$foundWindow) { throw "No packaged player window found within 15 seconds ($language)" }
        if (!$names) { throw "UI Automation returned no packaged player controls ($language)" }
        if ($names -notcontains $expected[0] -or $names -notcontains $expected[1]) {
            throw "Incorrect packaged interface language ($language)"
        }
        if (!$player.CloseMainWindow() -or !$player.WaitForExit(5000) -or $player.ExitCode) {
            throw "Player failed to close ($language)"
        }
        Write-Output "PASS packaged interface $language"
    } finally {
        if (!$player.HasExited) { $player.Kill(); $null = $player.WaitForExit(5000) }
        $player.Dispose()
    }
}
