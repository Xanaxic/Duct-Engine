param(
    [string]$Triplet = 'x64-windows',
    [string]$InstallRoot = 'build\debug\vcpkg_installed',
    [string]$VcpkgRoot = 'extern\vcpkg',
    [string]$PinnedCommit = '',
    [switch]$AllowClone,
    [switch]$ForceBootstrap,
    [switch]$NoInstall,
    [switch]$DryRun,
    [switch]$CleanInstalled
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$scriptDir = Split-Path -Parent $PSCommandPath
$repoRoot = Split-Path -Parent $scriptDir
$pinFile = Join-Path $repoRoot 'cmake\vcpkg-version.txt'

function Write-Step {
    param([Parameter(Mandatory = $true)][string]$Message)
    Write-Host "[vcpkg-bootstrap] $Message"
}

function Resolve-RepoPath {
    param([Parameter(Mandatory = $true)][string]$Path)

    if ([System.IO.Path]::IsPathRooted($Path)) {
        return [System.IO.Path]::GetFullPath($Path)
    }

    return [System.IO.Path]::GetFullPath((Join-Path $repoRoot $Path))
}

function Test-DirectoryEmpty {
    param([Parameter(Mandatory = $true)][string]$Path)

    if (-not (Test-Path -LiteralPath $Path)) {
        return $true
    }

    $item = Get-ChildItem -LiteralPath $Path -Force -ErrorAction Stop | Select-Object -First 1
    return $null -eq $item
}

function Test-UnderPath {
    param(
        [Parameter(Mandatory = $true)][string]$Child,
        [Parameter(Mandatory = $true)][string]$Parent
    )

    $childFull = [System.IO.Path]::GetFullPath($Child).TrimEnd('\', '/') + '\'
    $parentFull = [System.IO.Path]::GetFullPath($Parent).TrimEnd('\', '/') + '\'
    return $childFull.StartsWith($parentFull, [System.StringComparison]::OrdinalIgnoreCase)
}

function Invoke-Native {
    param(
        [Parameter(Mandatory = $true)][string]$FilePath,
        [string[]]$Arguments = @(),
        [Parameter(Mandatory = $true)][string]$Action
    )

    Write-Step "$Action`: $FilePath $($Arguments -join ' ')"
    if ($DryRun) {
        return
    }

    & $FilePath @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Action failed with exit code $LASTEXITCODE."
    }
}

function Get-GitOutput {
    param(
        [Parameter(Mandatory = $true)][string]$WorkTree,
        [string[]]$Arguments = @()
    )

    $output = & git -C $WorkTree @Arguments 2>&1
    if ($LASTEXITCODE -ne 0) {
        throw "git -C $WorkTree $($Arguments -join ' ') failed: $($output -join ' ')"
    }

    return ($output -join "`n").Trim()
}

function Ensure-GitAvailable {
    if ($null -eq (Get-Command git -ErrorAction SilentlyContinue)) {
        throw 'git was not found on PATH; cannot clone or verify pinned vcpkg.'
    }
}

if ([string]::IsNullOrWhiteSpace($PinnedCommit)) {
    if (-not (Test-Path -LiteralPath $pinFile)) {
        throw "Pinned vcpkg commit file not found: $pinFile"
    }

    $PinnedCommit = (Get-Content -LiteralPath $pinFile -Raw).Trim()
} else {
    Write-Step "using pinned commit override: $PinnedCommit"
}

if ($PinnedCommit -notmatch '^[0-9a-fA-F]{40}$') {
    throw "Pinned vcpkg commit must be a full 40-character SHA: '$PinnedCommit'"
}

$vcpkgRootAbs = Resolve-RepoPath -Path $VcpkgRoot
$installRootAbs = Resolve-RepoPath -Path $InstallRoot
$manifestRoot = $repoRoot
$vcpkgExe = Join-Path $vcpkgRootAbs 'vcpkg.exe'
$bootstrapBat = Join-Path $vcpkgRootAbs 'bootstrap-vcpkg.bat'
$toolchainFile = Join-Path $vcpkgRootAbs 'scripts\buildsystems\vcpkg.cmake'
$installedPrefix = Join-Path $installRootAbs $Triplet

Write-Step "repo root: $repoRoot"
Write-Step "vcpkg root: $vcpkgRootAbs"
Write-Step "pinned commit: $PinnedCommit"
Write-Step "triplet: $Triplet"
Write-Step "install root: $installRootAbs"
Write-Step "manifest: $manifestRoot\vcpkg.json"

if (-not (Test-UnderPath -Child $installRootAbs -Parent $repoRoot)) {
    throw "Install root must stay under the repository by default: $installRootAbs"
}

$vcpkgExists = Test-Path -LiteralPath $vcpkgRootAbs
$vcpkgEmpty = Test-DirectoryEmpty -Path $vcpkgRootAbs

if ((-not $vcpkgExists) -or $vcpkgEmpty) {
    if (-not $AllowClone) {
        throw "extern/vcpkg is empty or missing. Run: .\tools\bootstrap_vcpkg.ps1 -Triplet $Triplet -AllowClone"
    }

    Ensure-GitAvailable
    $parent = Split-Path -Parent $vcpkgRootAbs
    if (-not (Test-Path -LiteralPath $parent)) {
        if (-not $DryRun) {
            New-Item -ItemType Directory -Path $parent | Out-Null
        }
    }

    Invoke-Native -FilePath 'git' -Arguments @('clone', 'https://github.com/microsoft/vcpkg.git', $vcpkgRootAbs) -Action 'clone vcpkg'
}

if (-not $DryRun) {
    if (-not (Test-Path -LiteralPath $bootstrapBat) -or -not (Test-Path -LiteralPath $toolchainFile)) {
        throw "extern/vcpkg is not a valid vcpkg checkout: $vcpkgRootAbs"
    }
}

Ensure-GitAvailable
if (-not $DryRun) {
    $gitDir = Join-Path $vcpkgRootAbs '.git'
    if (-not (Test-Path -LiteralPath $gitDir)) {
        throw "extern/vcpkg exists but is not a git checkout: $vcpkgRootAbs"
    }

    $currentCommit = Get-GitOutput -WorkTree $vcpkgRootAbs -Arguments @('rev-parse', 'HEAD')
    if ($currentCommit -ne $PinnedCommit) {
        $status = Get-GitOutput -WorkTree $vcpkgRootAbs -Arguments @('status', '--porcelain')
        if (-not [string]::IsNullOrWhiteSpace($status)) {
            throw "extern/vcpkg has local changes and is not at the pinned commit. Current=$currentCommit Expected=$PinnedCommit"
        }

        $commitExists = $true
        & git -C $vcpkgRootAbs cat-file -e "$PinnedCommit^{commit}" 2>$null
        if ($LASTEXITCODE -ne 0) {
            $commitExists = $false
        }

        if (-not $commitExists) {
            Invoke-Native -FilePath 'git' -Arguments @('-C', $vcpkgRootAbs, 'fetch', '--depth', '1', 'origin', $PinnedCommit) -Action 'fetch pinned vcpkg commit'
        }

        Invoke-Native -FilePath 'git' -Arguments @('-C', $vcpkgRootAbs, 'checkout', '--detach', $PinnedCommit) -Action 'checkout pinned vcpkg commit'
    } else {
        Write-Step "vcpkg checkout already at pinned commit"
    }
}

if ($ForceBootstrap -or -not (Test-Path -LiteralPath $vcpkgExe)) {
    Invoke-Native -FilePath $bootstrapBat -Arguments @('-disableMetrics') -Action 'bootstrap vcpkg'
}

if ($NoInstall) {
    Write-Step 'NoInstall set; skipping manifest install'
    exit 0
}

if ($CleanInstalled) {
    if (-not (Test-UnderPath -Child $installRootAbs -Parent $repoRoot)) {
        throw "Refusing to clean install root outside repository: $installRootAbs"
    }
    Write-Step "clean install root: $installRootAbs"
    if (-not $DryRun -and (Test-Path -LiteralPath $installRootAbs)) {
        Remove-Item -LiteralPath $installRootAbs -Recurse -Force
    }
}

Invoke-Native -FilePath $vcpkgExe -Arguments @(
    'install',
    '--triplet', $Triplet,
    "--x-manifest-root=$manifestRoot",
    "--x-install-root=$installRootAbs"
) -Action 'install manifest dependencies'

if ($DryRun) {
    Write-Step 'DryRun set; skipping post-install validation'
    exit 0
}

$requiredDirs = @(
    (Join-Path $installedPrefix 'share\assimp'),
    (Join-Path $installedPrefix 'share\stb')
)

foreach ($dir in $requiredDirs) {
    if (-not (Test-Path -LiteralPath $dir)) {
        throw "Expected vcpkg package directory was not found after install: $dir"
    }
}

Write-Step "vcpkg exe: $vcpkgExe"
Write-Step "vcpkg version: $((& $vcpkgExe version 2>&1 | Out-String).Trim())"
Write-Step 'install complete'
