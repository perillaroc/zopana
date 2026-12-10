param([Parameter(Mandatory)] [string]$Executable)

$ErrorActionPreference = 'Stop'
$protectedDir = Join-Path ([IO.Path]::GetTempPath()) ('zopana-acl-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $protectedDir | Out-Null
$ini = Join-Path $protectedDir 'settings.ini'
'[audio]', 'volume=35' | Set-Content -LiteralPath $ini -Encoding ascii
try {
    $originalAcl = Get-Acl -LiteralPath $protectedDir
    $protectedAcl = Get-Acl -LiteralPath $protectedDir
    $userSid = [Security.Principal.WindowsIdentity]::GetCurrent().User
    $denyCreate = [Security.AccessControl.FileSystemAccessRule]::new($userSid, 'CreateFiles, CreateDirectories', 'Deny')
    $protectedAcl.AddAccessRule($denyCreate)
    Set-Acl -LiteralPath $protectedDir -AclObject $protectedAcl
    try {
        & $Executable $protectedDir
        if ($LASTEXITCODE) { throw 'The settings write-protection test failed.' }
    } finally {
        Set-Acl -LiteralPath $protectedDir -AclObject $originalAcl
    }
} finally {
    Remove-Item -LiteralPath $ini
    Remove-Item -LiteralPath $protectedDir
}
