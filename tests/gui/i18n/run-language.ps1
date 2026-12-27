param([string]$BuildDir, [string]$FixtureDir, [string]$ReportDir, [double]$NativeDpr)
$ErrorActionPreference = 'Stop'
Write-Output "Evidence: $ReportDir"
foreach ($percent in 100, 125, 150, 200) {
    $env:QT_SCALE_FACTOR = ($percent / 100.0 / $NativeDpr).ToString('G17', [Globalization.CultureInfo]::InvariantCulture)
    $profile = "$ReportDir/dpi-$percent/profile"
    New-Item -ItemType Directory -Path "$profile/config" | Out-Null
    @('[ui]', 'language=en') | Set-Content -LiteralPath "$profile/config/settings.ini" -Encoding utf8
    foreach ($step in 'en', 'zh-CN', 'en-again') {
        $output = "$ReportDir/dpi-$percent/$step"
        $language = if ($step -eq 'zh-CN') { 'zh-CN' } else { 'en' }
        $action = if ($step -eq 'en-again') { 'keep' } else { 'switch' }
        & "$BuildDir/zopana_language.exe" "$FixtureDir/grid.mp4" $output $profile $language $action $percent *> "$output.log"
        $code = $LASTEXITCODE
        $complete = Select-String -LiteralPath "$output.log" -Pattern '^COMPLETE language checks$' -Quiet
        if ($code -or !$complete) {
            Get-Content -LiteralPath "$output.log" -Tail 15
            throw "Language test failed at $percent% ($step, exit $code, complete $complete)"
        }
        Write-Output "PASS $percent% $step"
    }
}
