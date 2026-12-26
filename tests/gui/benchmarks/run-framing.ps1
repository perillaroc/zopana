param(
    [Parameter(Mandatory)] [string]$BuildDir,
    [Parameter(Mandatory)] [string]$FixtureDir,
    [Parameter(Mandatory)] [string]$ReportDir,
    [Parameter(Mandatory)] [string]$Revision,
    [string]$QtRoot = 'C:/lang/qt/6.11.3/msvc2022_64',
    [ValidateSet('outline', 'skip', 'hidden')] [string]$PreviewMode,
    [switch]$Diagnostics,
    [switch]$IncludePausedGrid,
    [ValidateSet('hidden', 'open')][string]$DiagnosticPanel = 'hidden',
    [switch]$Selection,
    [switch]$Record
)

$ErrorActionPreference = 'Stop'
if (($IncludePausedGrid -or $DiagnosticPanel -eq 'open') -and !$Diagnostics) { throw 'Choose -Diagnostics first.' }
if (($PreviewMode -and ($Selection -or $Diagnostics -or $Record)) -or ($Diagnostics -and ($Selection -or $Record))) {
    throw 'Preview and diagnostic runs must be separate from each other and from selection or recording.'
}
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

$paths = $exe, "$build/libmpv-2.dll", "$fixtures/grid.mp4", "$fixtures/motion-4k.mp4"
& "$PSScriptRoot/save-environment.ps1" -Build $build -QtRoot $QtRoot -Reports $reports -Revision $Revision -Paths $paths

$lock = [Threading.Mutex]::new($false, 'Local\zopana-ui-validation')
try {
    if (!$lock.WaitOne(0)) { throw 'Another desktop validation is active.' }
    try {
        foreach ($media in 'grid', '4k') {
            foreach ($panel in 'hidden', 'open') {
                if ($PreviewMode -and $media -ne 'grid') { continue }
                if ($Diagnostics -and ($panel -ne $DiagnosticPanel -or ($media -eq 'grid' -and !$IncludePausedGrid))) { continue }
                $output = Join-Path $reports "$media-$panel"
                & $exe $fixtures $output $media $panel @options 2>&1 | Out-File -LiteralPath "$output.log" -Encoding utf8
                if ($LASTEXITCODE -or !(Test-Path -LiteralPath "$output/results.json" -PathType Leaf)) {
                    Get-Content -LiteralPath "$output.log" -Tail 15
                    throw "$media-$panel failed ($LASTEXITCODE)"
                }
                Write-Output "PASS $media-$panel"
            }
        }
    } finally { $lock.ReleaseMutex() }
} finally { $lock.Dispose() }
