param([string]$NetworkFolder)

$ErrorActionPreference = 'Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    if (-not (Test-Path -LiteralPath 'build\Smoke.exe')) {
        throw 'Run build.cmd test before running these checks.'
    }

    $denied = Join-Path (Join-Path $PWD 'build') ('Denied-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $denied | Out-Null
    Set-Content -LiteralPath (Join-Path $denied 'fixture.txt') -Value 'Access-denied test fixture'
    $original = Get-Acl -LiteralPath $denied
    $acl = Get-Acl -LiteralPath $denied
    $account = [Security.Principal.WindowsIdentity]::GetCurrent().User
    $rule = [Security.AccessControl.FileSystemAccessRule]::new(
        $account, [Security.AccessControl.FileSystemRights]::ListDirectory,
        [Security.AccessControl.AccessControlType]::Deny)
    $acl.AddAccessRule($rule)

    $failures = 0
    try {
        Set-Acl -LiteralPath $denied -AclObject $acl
        try {
            [void][IO.Directory]::GetFileSystemEntries($denied)
            throw 'Windows allowed listing the denied test folder.'
        } catch {
            if ($_.Exception.InnerException -isnot [UnauthorizedAccessException]) { throw }
        }
        & .\build\Smoke.exe --denied-folder $denied
        if ($LASTEXITCODE -ne 0) { $failures++ }
    } finally {
        Set-Acl -LiteralPath $denied -AclObject $original
    }

    if ($NetworkFolder) {
        & .\build\Smoke.exe --stalled-network $NetworkFolder
        if ($LASTEXITCODE -ne 0) { $failures++ }
    }
    if ($failures -ne 0) { exit 1 }
} finally {
    Pop-Location
}
