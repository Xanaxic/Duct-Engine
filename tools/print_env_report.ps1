param(
    [string]$Triplet = 'x64-windows',
    [string]$InstallRoot = 'build\debug\vcpkg_installed'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$scriptDir = Split-Path -Parent $PSCommandPath
$repoRoot = Split-Path -Parent $scriptDir

function Resolve-RepoPath {
    param([Parameter(Mandatory = $true)][string]$Path)

    if ([System.IO.Path]::IsPathRooted($Path)) {
        return [System.IO.Path]::GetFullPath($Path)
    }

    return [System.IO.Path]::GetFullPath((Join-Path $repoRoot $Path))
}

function Write-Value {
    param(
        [Parameter(Mandatory = $true)][string]$Name,
        [AllowNull()][object]$Value
    )

    if ($null -eq $Value -or [string]::IsNullOrWhiteSpace([string]$Value)) {
        Write-Host ("{0}: <unset>" -f $Name)
        return
    }

    Write-Host ("{0}: {1}" -f $Name, $Value)
}

function Get-CommandPathOrMissing {
    param([Parameter(Mandatory = $true)][string]$Name)

    $command = Get-Command $Name -ErrorAction SilentlyContinue
    if ($null -eq $command) {
        return '<missing>'
    }

    return $command.Source
}

function Invoke-TextCommand {
    param(
        [Parameter(Mandatory = $true)][string]$FilePath,
        [string[]]$Arguments = @()
    )

    $command = Get-Command $FilePath -ErrorAction SilentlyContinue
    if ($null -eq $command) {
        return '<missing>'
    }

    $output = & $command.Source @Arguments 2>&1
    if ($LASTEXITCODE -ne 0) {
        return "<failed exit=$LASTEXITCODE> $($output -join ' ')"
    }

    return ($output -join ' ').Trim()
}

function Test-PathText {
    param([Parameter(Mandatory = $true)][string]$Path)

    if (Test-Path -LiteralPath $Path) {
        return 'yes'
    }

    return 'no'
}

$installRootAbs = Resolve-RepoPath -Path $InstallRoot
$vcpkgRoot = Join-Path $repoRoot 'extern\vcpkg'
$vcpkgExe = Join-Path $vcpkgRoot 'vcpkg.exe'
$vcpkgToolchain = Join-Path $vcpkgRoot 'scripts\buildsystems\vcpkg.cmake'
$installedPrefix = Join-Path $installRootAbs $Triplet

Write-Host '[env-report] Duct Engine local environment'
Write-Value 'repo root' $repoRoot
Write-Value 'git commit' (Invoke-TextCommand -FilePath 'git' -Arguments @('-C', $repoRoot, 'rev-parse', '--short', 'HEAD'))
Write-Value 'git status' (Invoke-TextCommand -FilePath 'git' -Arguments @('-C', $repoRoot, 'status', '--short'))
Write-Value 'PowerShell' $PSVersionTable.PSVersion
Write-Value 'OS' ([System.Environment]::OSVersion.VersionString)
Write-Value 'PROCESSOR_ARCHITECTURE' $env:PROCESSOR_ARCHITECTURE
Write-Value 'cmake path' (Get-CommandPathOrMissing -Name 'cmake')
Write-Value 'cmake version' (Invoke-TextCommand -FilePath 'cmake' -Arguments @('--version'))
Write-Value 'ninja path' (Get-CommandPathOrMissing -Name 'ninja')
Write-Value 'ninja version' (Invoke-TextCommand -FilePath 'ninja' -Arguments @('--version'))
Write-Value 'clang-format path' (Get-CommandPathOrMissing -Name 'clang-format')
Write-Value 'clang-format version' (Invoke-TextCommand -FilePath 'clang-format' -Arguments @('--version'))
$clangFormatPin = Join-Path $repoRoot 'tools\clang-format-version.txt'
if (Test-Path -LiteralPath $clangFormatPin) {
    Write-Value 'clang-format pin' ((Get-Content -LiteralPath $clangFormatPin -Raw).Trim())
}
Write-Value 'cl path' (Get-CommandPathOrMissing -Name 'cl')
Write-Value 'VCPKG_ROOT' $env:VCPKG_ROOT
Write-Value 'VCPKG_INSTALLED_DIR' $env:VCPKG_INSTALLED_DIR
Write-Value 'VCPKG_TARGET_TRIPLET' $env:VCPKG_TARGET_TRIPLET
Write-Value 'triplet' $Triplet
Write-Value 'install root' $installRootAbs
Write-Value 'installed prefix exists' (Test-PathText -Path $installedPrefix)
Write-Value 'extern/vcpkg exists' (Test-PathText -Path $vcpkgRoot)
Write-Value 'extern/vcpkg/vcpkg.exe exists' (Test-PathText -Path $vcpkgExe)
Write-Value 'extern/vcpkg toolchain exists' (Test-PathText -Path $vcpkgToolchain)

if (Test-Path -LiteralPath $vcpkgExe) {
    Write-Value 'vcpkg version' (& $vcpkgExe version 2>&1 | Out-String).Trim()
}
