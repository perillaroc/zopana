param(
    [Parameter(Mandatory)][string]$Build,
    [Parameter(Mandatory)][string]$QtRoot,
    [Parameter(Mandatory)][string]$Reports,
    [Parameter(Mandatory)][string[]]$Paths,
    [string]$Revision
)

$ErrorActionPreference = 'Stop'
$inputs = foreach ($path in $Paths) {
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
    ffmpeg = (& ffmpeg -version | Select-Object -First 1)
    ffprobe = (& ffprobe -version | Select-Object -First 1)
    time = (Get-Date).ToString('o')
    inputs = $inputs
    graphics = @(Get-CimInstance Win32_VideoController | Select-Object Name, DriverVersion, CurrentRefreshRate)
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath "$reports/environment.json" -Encoding utf8
