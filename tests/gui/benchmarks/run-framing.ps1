param(
    [Parameter(Mandatory)] [string]$BuildDir,
    [Parameter(Mandatory)] [string]$FixtureDir,
    [Parameter(Mandatory)] [string]$ReportDir,
    [Parameter(Mandatory)] [string]$Revision,
    [string]$QtRoot = 'C:/lang/qt/6.11.3/msvc2022_64',
    [ValidateSet('outline', 'skip', 'hidden')] [string]$PreviewMode,
    [switch]$Diagnostics,
    [switch]$Selection,
    [switch]$Record
)

$ErrorActionPreference = 'Stop'
$build = (Resolve-Path -LiteralPath $BuildDir).Path
$fixtures = (Resolve-Path -LiteralPath $FixtureDir).Path
$exe = Join-Path $build 'zopana_framing_trace.exe'
$options = @()
if ($Selection) { $options += '--selection' }
if ($Diagnostics) { $options += '--diagnostics' }
if ($PreviewMode) { $options += "--preview-$PreviewMode" }
if ($Record) { $options += '--record' }
$reports = (New-Item -ItemType Directory -Path $ReportDir).FullName
$env:PATH = "$QtRoot/bin;$env:PATH"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$QtRoot/plugins/platforms"
$env:QT_SCALE_FACTOR_ROUNDING_POLICY = 'PassThrough'
$env:QT_SCALE_FACTOR = '1'

$inputs = foreach ($path in $exe, "$build/libmpv-2.dll", "$fixtures/grid.mp4", "$fixtures/motion-4k.mp4") {
    [ordered]@{ name = Split-Path -Leaf $path; sha256 = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash }
}
[ordered]@{
    revision = $Revision
    testDesktop = $env:ZOPANA_TEST_DESKTOP
    desktopMode = if ($env:ZOPANA_TEST_DESKTOP) { 'background' } else { 'foreground' }
    processors = @(Get-CimInstance Win32_Processor | Select-Object Name, NumberOfCores, NumberOfLogicalProcessors)
    playerSha256 = (Get-FileHash -LiteralPath "$build/zopana.exe").Hash
    qtLibraries = @(foreach ($name in 'Core', 'Gui', 'Widgets', 'OpenGL', 'OpenGLWidgets', 'Test') {
        [ordered]@{ name = "Qt6$name.dll"; sha256 = (Get-FileHash -LiteralPath "$QtRoot/bin/Qt6$name.dll").Hash }
    })
    time = (Get-Date).ToString('o')
    inputs = $inputs
    graphics = @(Get-CimInstance Win32_VideoController | Select-Object Name, DriverVersion, CurrentRefreshRate)
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath "$reports/environment.json" -Encoding utf8

$lock = [Threading.Mutex]::new($false, 'Local\zopana-ui-validation')
try {
    if (!$lock.WaitOne(0)) { throw 'Another desktop validation is active.' }
    try {
        foreach ($media in 'grid', '4k') {
            foreach ($panel in 'hidden', 'open') {
                if ($PreviewMode -and $media -ne 'grid') { continue }
                if ($Diagnostics -and "$media-$panel" -ne '4k-hidden') { continue }
                $output = Join-Path $reports "$media-$panel"
                & $exe $fixtures $output $media $panel @options 2>&1 | Out-File -LiteralPath "$output.log" -Encoding utf8
                if ($LASTEXITCODE) {
                    Get-Content -LiteralPath "$output.log" -Tail 15
                    throw "$media-$panel failed ($LASTEXITCODE)"
                }
                Write-Output "PASS $media-$panel"
            }
        }
    } finally { $lock.ReleaseMutex() }
} finally { $lock.Dispose() }
