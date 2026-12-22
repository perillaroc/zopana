function Expand-VerifiedArchive {
    param([string]$Archive, [string]$ExpectedSha256, [string]$Folder, [System.Collections.IDictionary]$Record)

    $record.archive = (Resolve-Path -LiteralPath $Archive).Path
    $record.sha256 = (Get-FileHash -LiteralPath $record.archive -Algorithm SHA256).Hash.ToLowerInvariant()
    if (!$ExpectedSha256) {
        $ExpectedSha256 = ((Get-Content -LiteralPath "$Archive.sha256" -Raw).Trim() -split '\s+')[0]
    }
    if ($record.sha256 -ne $ExpectedSha256) { throw 'Release ZIP SHA-256 mismatch.' }
    # Use an actual non-ASCII path on Windows PowerShell 5.1 and on PowerShell 7.
    $extract = Join-Path $folder ("$([char]0x53D1)$([char]0x5E03)$([char]0x5305) Windows x64")
    Expand-Archive -LiteralPath $record.archive -DestinationPath $extract
    $appDir = Join-Path $extract 'zopana-windows-x64'
    $exe = Join-Path $appDir 'zopana.exe'
    $requiredFiles = 'zopana.exe','README.txt','qt.conf','Qt6Core.dll','Qt6Gui.dll','Qt6Widgets.dll','Qt6OpenGL.dll','Qt6OpenGLWidgets.dll','Qt6Svg.dll','platforms/qwindows.dll','libmpv-2.dll',
        'opengl32sw.dll','iconengines/qsvgicon.dll','notices/lucide-LICENSE.txt','notices/SOURCES.txt','notices/libmpv-LICENSE.LGPL','notices/LGPL-3.0-only.txt','notices/GPL-3.0-only.txt',
        'notices/qtbase-6.11.3.spdx.json','notices/qtsvg-6.11.3.spdx.json','notices/qttranslations-6.11.3.spdx.json',
        'notices/qttranslations-BSD-3-Clause.txt','notices/manifest.json'
    foreach ($file in $requiredFiles) {
        if (!(Test-Path -LiteralPath (Join-Path $appDir $file) -PathType Leaf)) { throw "Missing packaged file $file." }
    }
    if ((Get-Item -LiteralPath $exe).Name -cne 'zopana.exe') { throw 'Expected lowercase zopana.exe.' }
    $guide = Get-Content -LiteralPath (Join-Path $appDir 'README.txt') -Raw -Encoding UTF8
    if (!$guide.Contains('English') -or !$guide.Contains((-join [char[]](0x7B80,0x4F53,0x4E2D,0x6587)))) { throw 'Missing bilingual package guide.' }
    if (Get-ChildItem -LiteralPath $appDir -Filter '*.qm' -Recurse) { throw 'Expected embedded translation catalogs.' }
    $manifest = Get-Content -LiteralPath (Join-Path $appDir 'notices/manifest.json') -Raw -Encoding UTF8 | ConvertFrom-Json
    $files = @{}
    foreach ($file in (Get-ChildItem -LiteralPath $appDir -Recurse -File -Force)) {
        $relative = $file.FullName.Substring($appDir.Length + 1).Replace('\', '/')
        if ($relative -ne 'notices/manifest.json') { $files.Add($relative, $file) }
    }
    foreach ($entry in $manifest.files) {
        $file = $files[$entry.path]
        if (!$file -or $file.Length -ne $entry.bytes -or
            (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash -ne $entry.sha256) {
            throw "Packaged file does not match the manifest: $($entry.path)"
        }
        $files.Remove($entry.path)
    }
    if ($files.Count) { throw "Unlisted packaged files: $($files.Keys -join ', ')." }
    $record.checks.manifest = $true
    $record.manifestFiles = @($manifest.files).Count
    $record.executable = $exe
    $record.exeSha256 = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash.ToLowerInvariant()
    return $appDir
}
