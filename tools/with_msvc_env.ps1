Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$Arch = 'x64'
$__DuctCommandLine = @($args)

if ($__DuctCommandLine.Count -ge 2 -and $__DuctCommandLine[0] -eq '-Arch') {
    $Arch = $__DuctCommandLine[1]
    if ($__DuctCommandLine.Count -gt 2) {
        $__DuctCommandLine = $__DuctCommandLine[2..($__DuctCommandLine.Count - 1)]
    } else {
        $__DuctCommandLine = @()
    }
} elseif (-not [string]::IsNullOrWhiteSpace($env:DUCT_MSVC_ARCH)) {
    $Arch = $env:DUCT_MSVC_ARCH
}

if ($__DuctCommandLine.Count -ge 2 -and $__DuctCommandLine[0] -eq '-CommandArgsJson') {
    $commandArgsJsonPath = $__DuctCommandLine[1]
    $__DuctCommandLine = @((Get-Content -LiteralPath $commandArgsJsonPath -Raw | ConvertFrom-Json))
}

if ($Arch -notin @('x64', 'x86', 'arm64')) {
    throw "Unsupported MSVC architecture '$Arch'. Expected x64, x86, or arm64."
}

function Join-DeduplicatedPath {
    param(
        [string[]]$Entries
    )

    $seen = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
    $deduplicated = [System.Collections.Generic.List[string]]::new()

    foreach ($entry in $Entries) {
        if ([string]::IsNullOrWhiteSpace($entry)) {
            continue
        }

        $trimmed = $entry.Trim()
        $normalized = $trimmed.TrimEnd('\')
        if ($seen.Add($normalized)) {
            $deduplicated.Add($trimmed)
        }
    }

    return [string]::Join(';', $deduplicated)
}

function Get-PathEntries {
    param(
        [string]$PathText
    )

    if ([string]::IsNullOrWhiteSpace($PathText)) {
        return @()
    }

    return $PathText -split ';'
}

function Set-DeduplicatedProcessPath {
    [System.Environment]::SetEnvironmentVariable(
        'PATH',
        (Join-DeduplicatedPath -Entries (Get-PathEntries -PathText $env:PATH)),
        'Process')
}

function Add-ProcessPathPrefix {
    param(
        [Parameter(Mandatory = $true)]
        [string]$PathPrefix
    )

    $entries = @($PathPrefix) + (Get-PathEntries -PathText $env:PATH)
    [System.Environment]::SetEnvironmentVariable(
        'PATH',
        (Join-DeduplicatedPath -Entries $entries),
        'Process')
}

function Test-LlvmBinPath {
    param(
        [string]$Path
    )

    if ([string]::IsNullOrWhiteSpace($Path)) {
        return $false
    }

    $requiredTools = @('clang-cl.exe', 'lld-link.exe', 'llvm-rc.exe')
    foreach ($tool in $requiredTools) {
        if (-not (Test-Path (Join-Path $Path $tool))) {
            return $false
        }
    }

    return $true
}

function Get-VcVarsAllPath {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $installPath = & $vswhere -latest -products * `
            -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
            -property installationPath
        if ($LASTEXITCODE -eq 0 -and -not [string]::IsNullOrWhiteSpace($installPath)) {
            $candidate = Join-Path $installPath 'VC\Auxiliary\Build\vcvarsall.bat'
            if (Test-Path $candidate) {
                return $candidate
            }
        }
    }

    $fallbackRoots = @(
        'C:\Program Files\Microsoft Visual Studio',
        'D:\Microsoft Visual Studio'
    )

    foreach ($root in $fallbackRoots) {
        if (-not (Test-Path $root)) {
            continue
        }

        $candidate = Get-ChildItem -Path $root -Filter vcvarsall.bat -Recurse -ErrorAction SilentlyContinue |
            Sort-Object FullName -Descending |
            Select-Object -First 1
        if ($null -ne $candidate) {
            return $candidate.FullName
        }
    }

    throw 'Could not locate vcvarsall.bat. Install Visual Studio C++ build tools first.'
}

function Get-LlvmBinPath {
    if (Test-LlvmBinPath -Path $env:DUCT_LLVM_BIN) {
        return $env:DUCT_LLVM_BIN
    }

    $candidates = @(
        'D:\Compiler\LLVM-x64\bin',
        'C:\Program Files\LLVM\bin',
        'C:\Program Files (x86)\LLVM\bin'
    )

    foreach ($candidate in $candidates) {
        if (Test-LlvmBinPath -Path $candidate) {
            return $candidate
        }
    }

    return $null
}

function Get-ExistingVcpkgToolPaths {
    $repoRoot = Split-Path -Parent $PSScriptRoot
    $toolsRoot = Join-Path $repoRoot 'extern\vcpkg\downloads\tools'
    if (-not (Test-Path $toolsRoot)) {
        return @()
    }

    $paths = [System.Collections.Generic.List[string]]::new()

    $ninja = Get-ChildItem -Path $toolsRoot -Filter ninja.exe -Recurse -ErrorAction SilentlyContinue |
        Sort-Object FullName -Descending |
        Select-Object -First 1
    if ($null -ne $ninja) {
        $paths.Add($ninja.DirectoryName)
    }

    $sevenZip = Get-ChildItem -Path $toolsRoot -Filter 7z.exe -Recurse -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -match '7zip-' } |
        Sort-Object FullName -Descending |
        Select-Object -First 1
    if ($null -ne $sevenZip) {
        $paths.Add($sevenZip.DirectoryName)
    }

    $cmake = Get-ChildItem -Path $toolsRoot -Filter cmake.exe -Recurse -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -match 'cmake-' -and $_.DirectoryName.EndsWith('\bin') } |
        Sort-Object FullName -Descending |
        Select-Object -First 1
    if ($null -ne $cmake) {
        $paths.Add($cmake.DirectoryName)
    }

    return $paths
}

Set-DeduplicatedProcessPath

$repoRoot = Split-Path -Parent $PSScriptRoot
[System.Environment]::SetEnvironmentVariable('VSLANG', '1033', 'Process')

if ($__DuctCommandLine.Count -gt 0 -and $__DuctCommandLine[0] -eq '--') {
    if ($__DuctCommandLine.Count -gt 1) {
        $__DuctCommandLine = $__DuctCommandLine[1..($__DuctCommandLine.Count - 1)]
    } else {
        $__DuctCommandLine = @()
    }
}

if ($__DuctCommandLine.Count -eq 0) {
    throw 'Missing command to run after MSVC environment initialization.'
}

Write-Host "[msvc-env] locating Visual Studio vcvarsall.bat"
$vcvarsall = Get-VcVarsAllPath
$quotedVcVarsAll = '"' + $vcvarsall + '"'
Write-Host "[msvc-env] initializing MSVC environment arch=$Arch"
$envDump = & cmd /d /s /c "call $quotedVcVarsAll $Arch >nul && set"
if ($LASTEXITCODE -ne 0) {
    throw "Failed to initialize MSVC environment with $vcvarsall ($Arch)."
}

$vcVarsPath = $null
foreach ($line in $envDump) {
    if ($line -match '^(.*?)=(.*)$') {
        $name = $matches[1]
        $value = $matches[2]
        if ($name -ceq 'PATH') {
            $vcVarsPath = $value
            continue
        }

        [System.Environment]::SetEnvironmentVariable($name, $value, 'Process')
    }
}

if (-not [string]::IsNullOrWhiteSpace($vcVarsPath)) {
    [System.Environment]::SetEnvironmentVariable('PATH', $vcVarsPath, 'Process')
    [System.Environment]::SetEnvironmentVariable('Path', $vcVarsPath, 'Process')
}

[System.Environment]::SetEnvironmentVariable('VSLANG', '1033', 'Process')
Set-DeduplicatedProcessPath

$buildTemp = Join-Path ([System.IO.Path]::GetPathRoot($repoRoot)) 'DeveloperCache\Duct\Temp'
New-Item -ItemType Directory -Path $buildTemp -Force | Out-Null
[System.Environment]::SetEnvironmentVariable('TEMP', $buildTemp, 'Process')
[System.Environment]::SetEnvironmentVariable('TMP', $buildTemp, 'Process')
Write-Host "[msvc-env] using build temporary directory: $buildTemp"

$llvmBin = Get-LlvmBinPath
if (-not [string]::IsNullOrWhiteSpace($llvmBin)) {
    [System.Environment]::SetEnvironmentVariable('DUCT_LLVM_BIN', $llvmBin, 'Process')
    Add-ProcessPathPrefix -PathPrefix $llvmBin
}

$vcpkgToolPaths = @(Get-ExistingVcpkgToolPaths)
foreach ($toolPath in $vcpkgToolPaths) {
    Add-ProcessPathPrefix -PathPrefix $toolPath
}

if ($vcpkgToolPaths.Count -gt 0) {
    Write-Host "[msvc-env] using local vcpkg tools: $($vcpkgToolPaths -join '; ')"
}

$localVcpkgRoot = Join-Path $repoRoot 'extern\vcpkg'
$localVcpkgToolchain = Join-Path $localVcpkgRoot 'scripts\buildsystems\vcpkg.cmake'
$localVcpkgExe = Join-Path $localVcpkgRoot 'vcpkg.exe'
if ((Test-Path $localVcpkgToolchain) -and (Test-Path $localVcpkgExe)) {
    [System.Environment]::SetEnvironmentVariable('VCPKG_ROOT', $localVcpkgRoot, 'Process')
    [System.Environment]::SetEnvironmentVariable('VCPKG_FORCE_SYSTEM_BINARIES', '1', 'Process')
    Write-Host "[msvc-env] using local VCPKG_ROOT: $localVcpkgRoot"
} elseif (Test-Path $localVcpkgToolchain) {
    Write-Host "[msvc-env] local vcpkg source exists but vcpkg.exe is missing: $localVcpkgRoot"
}

$commandArgs = @()
if ($__DuctCommandLine.Length -gt 1) {
    $commandArgs = $__DuctCommandLine[1..($__DuctCommandLine.Length - 1)]
}

Write-Host "[msvc-env] running: $($__DuctCommandLine -join ' ')"
& $__DuctCommandLine[0] @commandArgs
exit $LASTEXITCODE
