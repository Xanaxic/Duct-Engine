[CmdletBinding()]
param(
    [ValidateSet('gcc', 'clang', 'both')]
    [string]$Compiler = 'both',

    [ValidateSet('none', 'asan-ubsan', 'tsan')]
    [string]$Sanitizer = 'none',

    [string]$Distro = '',

    [ValidateRange(1, 64)]
    [int]$Parallel = 2,

    [ValidateRange(1, 16)]
    [int]$LinkParallel = 1,

    # Absolute Linux directory; each compiler keeps its own incremental build tree.
    [string]$BuildRoot = ''
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2.0

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$wsl = Get-Command wsl.exe -ErrorAction SilentlyContinue
if ($null -eq $wsl) {
    throw 'wsl.exe was not found. Enable Windows Subsystem for Linux before running Linux verification.'
}

$wslArgs = @()
if (-not [string]::IsNullOrWhiteSpace($Distro)) {
    $wslArgs += @('-d', $Distro)
}

& $wsl.Source @wslArgs -e sh -lc 'printf wsl-ready' | Out-Null
if ($LASTEXITCODE -ne 0) {
    throw 'WSL is available, but no Linux distro can run. Install one first, for example: wsl.exe --install Ubuntu'
}

$repoWslOutput = & $wsl.Source @wslArgs -e wslpath -a $repoRoot
if ($LASTEXITCODE -ne 0 -or $null -eq $repoWslOutput) {
    throw "Failed to convert repository path for WSL: $repoRoot"
}

$repoWsl = ($repoWslOutput | Select-Object -First 1).Trim()
if ([string]::IsNullOrWhiteSpace($repoWsl)) {
    throw "Failed to convert repository path for WSL: $repoRoot"
}
if ($repoWsl.Contains("'")) {
    throw "Repository path contains a single quote, which this script does not support: $repoWsl"
}

$repoWslQuoted = "'$repoWsl'"
if (-not [string]::IsNullOrWhiteSpace($BuildRoot)) {
    if (-not $BuildRoot.StartsWith('/') -or $BuildRoot.Contains("'") -or
        $BuildRoot.Contains("`n") -or $BuildRoot.Contains("`r")) {
        throw 'BuildRoot must be an absolute Linux path without single quotes or newlines.'
    }
    $BuildRoot = $BuildRoot.TrimEnd('/')
    if ([string]::IsNullOrWhiteSpace($BuildRoot)) {
        throw 'BuildRoot must name a build directory, not the filesystem root.'
    }
}

if ($Sanitizer -ne 'none') {
    if ($Compiler -eq 'gcc') {
        throw 'Sanitizer mode requires -Compiler clang (or both, which runs clang only in sanitizer mode).'
    }
    if ($Compiler -eq 'both') {
        Write-Host '[wsl-linux] Sanitizer mode: running clang only (gcc skipped).'
        $Compiler = 'clang'
    }
}

$scriptOutDir = Join-Path $repoRoot 'build\wsl-verification'
New-Item -ItemType Directory -Path $scriptOutDir -Force | Out-Null
$utf8NoBom = New-Object System.Text.UTF8Encoding $false

function New-LinuxVerificationScript {
    param(
        [Parameter(Mandatory = $true)]
        [string]$Repo,

        [Parameter(Mandatory = $true)]
        [string]$BuildDir,

        [Parameter(Mandatory = $true)]
        [string]$CompilerExe,

        [Parameter(Mandatory = $true)]
        [string]$ConfigurePreset
    )

    $template = @'
set -euo pipefail
cd __REPO__

missing=0
for tool in cmake ninja python3 __COMPILER_EXE__; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "[wsl-linux] missing required tool: $tool" >&2
        missing=1
    fi
done
if [ "$missing" -ne 0 ]; then
    echo "[wsl-linux] install prerequisites, for example: sudo apt-get install -y cmake ninja-build gcc g++ clang python3 libvulkan-dev libx11-dev libxrandr-dev libwayland-dev libxkbcommon-dev libxcursor-dev libxft-dev libxfixes-dev libxi-dev libxinerama-dev libxss-dev libxtst-dev libegl1-mesa-dev libgl-dev" >&2
    exit 2
fi

if [ -z "${VCPKG_ROOT:-}" ]; then
    if [ -d /usr/local/share/vcpkg ]; then
        export VCPKG_ROOT=/usr/local/share/vcpkg
    elif [ -f "$PWD/extern/vcpkg/scripts/buildsystems/vcpkg.cmake" ]; then
        export VCPKG_ROOT="$PWD/extern/vcpkg"
    else
        echo "[wsl-linux] VCPKG_ROOT is not set and no local extern/vcpkg checkout was found." >&2
        exit 2
    fi
fi

if [ ! -f "$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" ]; then
    echo "[wsl-linux] VCPKG_ROOT does not point to a vcpkg checkout: $VCPKG_ROOT" >&2
    exit 2
fi

if [ ! -x "$VCPKG_ROOT/vcpkg" ]; then
    echo "[wsl-linux] vcpkg Linux binary is missing at $VCPKG_ROOT/vcpkg." >&2
    echo "[wsl-linux] Run inside WSL: cd \"$VCPKG_ROOT\" && ./bootstrap-vcpkg.sh" >&2
    exit 2
fi

echo "[wsl-linux] compiler=__COMPILER_EXE__ preset=__CONFIGURE_PRESET__ VCPKG_ROOT=$VCPKG_ROOT"
cmake --preset __CONFIGURE_PRESET__ -B __BUILD_DIR__ -DDUCT_REQUIRE_SHADER_VALIDATION_TOOLS=ON \
    '-DCMAKE_JOB_POOLS=compile=__PARALLEL__;link=__LINK_PARALLEL__' \
    -DCMAKE_JOB_POOL_COMPILE=compile -DCMAKE_JOB_POOL_LINK=link
cmake --build __BUILD_DIR__ --parallel __PARALLEL__
# Explicitly build and run shader validation as a gate before any ctest.
# If glslangValidator or spirv-val are missing the build step will fail here.
cmake --build __BUILD_DIR__ --target duct_validate_shaders --parallel __PARALLEL__
python3 tools/check_include_boundaries.py --root .
python3 tools/build_test/audit_build_graph.py --root .
ctest --test-dir __BUILD_DIR__ --build-config Debug -L unit --parallel __PARALLEL__ --output-on-failure --no-tests=error
ctest --test-dir __BUILD_DIR__ --build-config Debug -L integration -LE 'gpu|window|vulkan' --parallel __PARALLEL__ --output-on-failure --no-tests=error
'@

    return $template.Replace('__REPO__', $Repo).
        Replace('__BUILD_DIR__', $BuildDir).
        Replace('__COMPILER_EXE__', $CompilerExe).
        Replace('__CONFIGURE_PRESET__', $ConfigurePreset).
        Replace('__PARALLEL__', [string]$Parallel).
        Replace('__LINK_PARALLEL__', [string]$LinkParallel)
}

$runs = @()
if ($Sanitizer -eq 'asan-ubsan') {
    $runs += [pscustomobject]@{
        Name = 'clang-asan-ubsan'
        BuildDir = 'build/linux-clang-asan'
        CompilerExe = 'clang++'
        ConfigurePreset = 'linux-clang-asan-ubsan'
    }
} elseif ($Sanitizer -eq 'tsan') {
    $runs += [pscustomobject]@{
        Name = 'clang-tsan'
        BuildDir = 'build/linux-clang-tsan'
        CompilerExe = 'clang++'
        ConfigurePreset = 'linux-clang-tsan'
    }
} else {
    if ($Compiler -eq 'gcc' -or $Compiler -eq 'both') {
        $runs += [pscustomobject]@{
            Name = 'gcc'
            BuildDir = 'build/linux-gcc'
            CompilerExe = 'g++'
            ConfigurePreset = 'linux-gcc-vcpkg-env'
        }
    }
    if ($Compiler -eq 'clang' -or $Compiler -eq 'both') {
        $runs += [pscustomobject]@{
            Name = 'clang'
            BuildDir = 'build/linux-clang'
            CompilerExe = 'clang++'
            ConfigurePreset = 'linux-clang-vcpkg-env'
        }
    }
}

foreach ($run in $runs) {
    $buildDirectory = $run.BuildDir
    if (-not [string]::IsNullOrWhiteSpace($BuildRoot)) {
        $buildDirectory = "$BuildRoot/$($run.Name)"
    }
    $script = New-LinuxVerificationScript -Repo $repoWslQuoted `
        -BuildDir "'$buildDirectory'" `
        -CompilerExe $run.CompilerExe `
        -ConfigurePreset $run.ConfigurePreset

    $scriptPath = Join-Path $scriptOutDir "$($run.Name)-verify.sh"
    $scriptLf = $script -replace "`r`n", "`n"
    [System.IO.File]::WriteAllText($scriptPath, $scriptLf, $utf8NoBom)

    $scriptPathWslOutput = & $wsl.Source @wslArgs -e wslpath -a $scriptPath
    if ($LASTEXITCODE -ne 0 -or $null -eq $scriptPathWslOutput) {
        throw "Failed to convert verification script path for WSL: $scriptPath"
    }
    $scriptPathWsl = ($scriptPathWslOutput | Select-Object -First 1).Trim()

    & $wsl.Source @wslArgs -e bash $scriptPathWsl
    if ($LASTEXITCODE -ne 0) {
        throw "WSL Linux verification failed for $($run.CompilerExe)."
    }
}
