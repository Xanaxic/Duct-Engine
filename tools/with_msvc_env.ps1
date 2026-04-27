param(
    [Parameter(Mandatory = $true, Position = 0, ValueFromRemainingArguments = $true)]
    [string[]]$Command,

    [ValidateSet('x64', 'x86', 'arm64')]
    [string]$Arch = 'x64'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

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

& $Command[0] $Command[1..($Command.Length - 1)]
exit $LASTEXITCODE