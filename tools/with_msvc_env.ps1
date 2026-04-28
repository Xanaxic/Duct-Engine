param(
    [Parameter(Mandatory = $true, Position = 0, ValueFromRemainingArguments = $true)]
    [string[]]$Command,

    [ValidateSet('x64', 'x86', 'arm64')]
    [string]$Arch = 'x64'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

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

Set-DeduplicatedProcessPath

$vcvarsall = Get-VcVarsAllPath
$quotedVcVarsAll = '"' + $vcvarsall + '"'
$envDump = & cmd /d /s /c "$quotedVcVarsAll $Arch >nul && set"
if ($LASTEXITCODE -ne 0) {
    throw "Failed to initialize MSVC environment with $vcvarsall ($Arch)."
}

foreach ($line in $envDump) {
    if ($line -match '^(.*?)=(.*)$') {
        [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process')
    }
}

Set-DeduplicatedProcessPath

$llvmBin = Get-LlvmBinPath
if (-not [string]::IsNullOrWhiteSpace($llvmBin)) {
    [System.Environment]::SetEnvironmentVariable('DUCT_LLVM_BIN', $llvmBin, 'Process')
    Add-ProcessPathPrefix -PathPrefix $llvmBin
}

& $Command[0] $Command[1..($Command.Length - 1)]
exit $LASTEXITCODE