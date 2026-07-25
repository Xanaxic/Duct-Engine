[CmdletBinding()]
param(
    [string]$Preset = 'debug-msvc-vcpkg-ninja',
    [string]$BuildPreset = '',
    [string]$TestPreset = '',
    [string]$BuildTarget = '',
    [string]$OutputDirectory = '',
    [string]$TestRegex = '',
    [string]$TestLabel = '',
    [switch]$SkipTests,
    [switch]$SkipBootstrap,
    [switch]$CleanBuildTree,
    [switch]$NoClean,
    [switch]$PlanOnly,
    [ValidateRange(1, 86400)]
    [int]$TimeoutSeconds = 7200,
    [ValidateRange(1, 86400)]
    [int]$IdleTimeoutSeconds = 300
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$scriptDir = Split-Path -Parent $PSCommandPath

function Find-RepoRoot {
    param([Parameter(Mandatory = $true)][string]$StartPath)

    $current = [System.IO.DirectoryInfo]::new([System.IO.Path]::GetFullPath($StartPath))
    while ($null -ne $current) {
        if (Test-Path -LiteralPath (Join-Path $current.FullName 'CMakePresets.json')) {
            return $current.FullName
        }
        $current = $current.Parent
    }

    throw "Could not find repository root from: $StartPath"
}

$repoRoot = Find-RepoRoot -StartPath $scriptDir
$presetsPath = Join-Path $repoRoot 'CMakePresets.json'

function Resolve-RepoPath {
    param([Parameter(Mandatory = $true)][string]$Path)

    if ([System.IO.Path]::IsPathRooted($Path)) {
        return [System.IO.Path]::GetFullPath($Path)
    }

    return [System.IO.Path]::GetFullPath((Join-Path $repoRoot $Path))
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

function Test-PresetExists {
    param(
        [AllowNull()][object[]]$Collection,
        [Parameter(Mandatory = $true)][string]$Name
    )

    foreach ($item in @($Collection)) {
        if ($null -ne $item -and $item.name -eq $Name) {
            return $true
        }
    }

    return $false
}

function Get-Preset {
    param(
        [AllowNull()][object[]]$Collection,
        [Parameter(Mandatory = $true)][string]$Name
    )

    foreach ($item in @($Collection)) {
        if ($null -ne $item -and $item.name -eq $Name) {
            return $item
        }
    }

    return $null
}

function Resolve-CMakePath {
    param([Parameter(Mandatory = $true)][string]$Path)

    $resolved = $Path.Replace('${sourceDir}', $repoRoot)
    return [System.IO.Path]::GetFullPath($resolved)
}

function Get-DefaultTestPreset {
    param([Parameter(Mandatory = $true)][string]$ConfigurePreset)

    switch ($ConfigurePreset) {
        'debug-vcpkg-nmake' { return 'debug-nmake-no-benchmark' }
        'debug-msvc-vcpkg-ninja' { return 'debug-msvc-ninja-no-benchmark' }
        'debug-msvc-vcpkg-ninja-gpu' { return 'debug-gpu' }
        'debug-vcpkg' { return 'debug-no-benchmark' }
        'debug' { return 'debug-no-benchmark' }
        'debug-clangcl-vcpkg' { return 'debug-clangcl' }
        'debug-vcpkg-gpu' { return 'debug-nmake-gpu' }
        'debug-clangcl-vcpkg-gpu' { return 'debug-clangcl-gpu' }
        'release-vcpkg-nmake' { return 'release-benchmark' }
        default { return $ConfigurePreset }
    }
}

function Format-Command {
    param([Parameter(Mandatory = $true)][string[]]$Command)

    $parts = foreach ($part in $Command) {
        if ($part -match '[\s"]') {
            '"' + ($part -replace '"', '\"') + '"'
        } else {
            $part
        }
    }

    return ($parts -join ' ')
}

function New-Phase {
    param(
        [Parameter(Mandatory = $true)][string]$Name,
        [Parameter(Mandatory = $true)][string[]]$Command
    )

    [pscustomobject]@{
        name = $Name
        command = $Command
        commandLine = Format-Command -Command $Command
        status = 'pending'
        exitCode = $null
        elapsedMilliseconds = $null
    }
}

function Invoke-Phase {
    param([Parameter(Mandatory = $true)][object]$Phase)

    if ($PlanOnly) {
        $Phase.status = 'planned'
        return
    }

    Write-Host "[profile-build] phase start: $($Phase.name)"
    Write-Host "[profile-build] command: $($Phase.commandLine)"
    $stopwatch = [System.Diagnostics.Stopwatch]::StartNew()
    & $Phase.command[0] @($Phase.command[1..($Phase.command.Count - 1)])
    $exitCode = $LASTEXITCODE
    $stopwatch.Stop()

    $Phase.elapsedMilliseconds = [int64]$stopwatch.ElapsedMilliseconds
    $Phase.exitCode = $exitCode
    if ($exitCode -eq 0) {
        $Phase.status = 'passed'
    } else {
        $Phase.status = 'failed'
    }

    Write-Host ('[profile-build] phase {0}: {1} elapsed={2}ms exit={3}' -f `
            $Phase.status, $Phase.name, $Phase.elapsedMilliseconds, $Phase.exitCode)
}

if ($CleanBuildTree -and $NoClean) {
    throw 'CleanBuildTree and NoClean cannot be used together.'
}

if (-not (Test-Path -LiteralPath $presetsPath)) {
    throw "CMakePresets.json not found: $presetsPath"
}

$presets = Get-Content -LiteralPath $presetsPath -Raw | ConvertFrom-Json
if (-not (Test-PresetExists -Collection $presets.configurePresets -Name $Preset)) {
    throw "Configure preset '$Preset' was not found in CMakePresets.json."
}

if ([string]::IsNullOrWhiteSpace($BuildPreset)) {
    $BuildPreset = $Preset
}
if (-not (Test-PresetExists -Collection $presets.buildPresets -Name $BuildPreset)) {
    throw "Build preset '$BuildPreset' was not found in CMakePresets.json."
}

if ([string]::IsNullOrWhiteSpace($TestPreset)) {
    $TestPreset = Get-DefaultTestPreset -ConfigurePreset $Preset
}
if (-not $SkipTests -and -not (Test-PresetExists -Collection $presets.testPresets -Name $TestPreset)) {
    throw "Test preset '$TestPreset' was not found in CMakePresets.json."
}

if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $OutputDirectory = Join-Path $repoRoot 'build\build-profile'
} else {
    $OutputDirectory = Resolve-RepoPath -Path $OutputDirectory
}
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null

$configurePreset = Get-Preset -Collection $presets.configurePresets -Name $Preset
$binaryDir = $null
if ($null -ne $configurePreset -and $configurePreset.PSObject.Properties.Name -contains 'binaryDir') {
    $binaryDir = Resolve-CMakePath -Path $configurePreset.binaryDir
}

if ($CleanBuildTree -and -not $PlanOnly) {
    if ([string]::IsNullOrWhiteSpace($binaryDir)) {
        throw "Configure preset '$Preset' has no binaryDir; refusing to clean an unknown build tree."
    }

    $buildRoot = Join-Path $repoRoot 'build'
    if (-not (Test-UnderPath -Child $binaryDir -Parent $buildRoot)) {
        throw "Refusing to clean build tree outside repository build directory: $binaryDir"
    }

    if (Test-Path -LiteralPath $binaryDir) {
        Write-Host "[profile-build] clean build tree: $binaryDir"
        Remove-Item -LiteralPath $binaryDir -Recurse -Force
    }
}

$watchdog = Join-Path $repoRoot 'tools\run_with_watchdog.ps1'
$msvcEnv = Join-Path $repoRoot 'tools\with_msvc_env.ps1'
$timeoutArgs = @(
    '-TimeoutSeconds', [string]$TimeoutSeconds,
    '-IdleTimeoutSeconds', [string]$IdleTimeoutSeconds
)

$phases = [System.Collections.Generic.List[object]]::new()

if (-not $SkipBootstrap) {
    $bootstrap = Join-Path $repoRoot 'tools\bootstrap_vcpkg.ps1'
    $bootstrapCommand = @($watchdog) + $timeoutArgs + @('--', $bootstrap, '-Triplet', 'x64-windows')
    $phases.Add((New-Phase -Name 'dependency-bootstrap' -Command $bootstrapCommand))
}

$configureCommand = @($watchdog) + $timeoutArgs + @('--', $msvcEnv, 'cmake', '--preset', $Preset)
$buildCommand = @($watchdog) + $timeoutArgs + @('--', $msvcEnv, 'cmake', '--build', '--preset', $BuildPreset)
if (-not [string]::IsNullOrWhiteSpace($BuildTarget)) {
    $buildCommand += @('--target', $BuildTarget)
}
$phases.Add((New-Phase -Name 'configure' -Command $configureCommand))
$buildPhaseName = if ([string]::IsNullOrWhiteSpace($BuildTarget)) { 'build' } else { 'targeted-build' }
$phases.Add((New-Phase -Name $buildPhaseName -Command $buildCommand))

if (-not $SkipTests) {
    $ctestDiscoverCommand = @($watchdog) + $timeoutArgs + @(
        '--', $msvcEnv, 'ctest', '-N', '--preset', $TestPreset, '--no-tests=error')
    $ctestCommand = @($watchdog) + $timeoutArgs + @(
        '--', $msvcEnv, 'ctest', '--preset', $TestPreset, '--output-on-failure', '--no-tests=error')
    if (-not [string]::IsNullOrWhiteSpace($TestRegex)) {
        $ctestDiscoverCommand += @('-R', $TestRegex)
        $ctestCommand += @('-R', $TestRegex)
    }
    if (-not [string]::IsNullOrWhiteSpace($TestLabel)) {
        $ctestDiscoverCommand += @('-L', $TestLabel)
        $ctestCommand += @('-L', $TestLabel)
    }

    $phases.Add((New-Phase -Name 'ctest-discovery' -Command $ctestDiscoverCommand))
    $phases.Add((New-Phase -Name 'ctest' -Command $ctestCommand))
}

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
$profilePath = Join-Path $OutputDirectory "$stamp-build-profile.json"
$startedAt = [DateTimeOffset]::UtcNow
$overall = [System.Diagnostics.Stopwatch]::StartNew()
$overallExitCode = 0

Write-Host "[profile-build] repo: $repoRoot"
Write-Host "[profile-build] preset=$Preset buildPreset=$BuildPreset testPreset=$TestPreset planOnly=$PlanOnly"
Write-Host "[profile-build] output: $profilePath"

foreach ($phase in $phases) {
    Invoke-Phase -Phase $phase
    $phaseExit = if ($null -eq $phase.exitCode) { 0 } else { $phase.exitCode }
    if ($phaseExit -ne 0) {
        $overallExitCode = $phaseExit
        break
    }
}

$overall.Stop()
$finishedAt = [DateTimeOffset]::UtcNow
$profile = [ordered]@{
    schemaVersion = 1
    generatedAtUtc = $finishedAt.ToString('o')
    startedAtUtc = $startedAt.ToString('o')
    finishedAtUtc = $finishedAt.ToString('o')
    repoRoot = $repoRoot
    preset = $Preset
    buildPreset = $BuildPreset
    buildTarget = $BuildTarget
    testPreset = if ($SkipTests) { $null } else { $TestPreset }
    binaryDir = $binaryDir
    cleanBuildTree = [bool]$CleanBuildTree
    noClean = [bool]$NoClean
    planOnly = [bool]$PlanOnly
    skipBootstrap = [bool]$SkipBootstrap
    skipTests = [bool]$SkipTests
    testRegex = $TestRegex
    testLabel = $TestLabel
    timeoutSeconds = $TimeoutSeconds
    idleTimeoutSeconds = $IdleTimeoutSeconds
    elapsedMilliseconds = [int64]$overall.ElapsedMilliseconds
    exitCode = $overallExitCode
    phases = @($phases)
}

$json = $profile | ConvertTo-Json -Depth 8
$utf8NoBom = [System.Text.UTF8Encoding]::new($false)
[System.IO.File]::WriteAllText($profilePath, $json + [Environment]::NewLine, $utf8NoBom)
Write-Host "[profile-build] wrote: $profilePath"
Write-Host ('[profile-build] exit={0} elapsed={1}ms' -f $overallExitCode, $profile.elapsedMilliseconds)

exit $overallExitCode
