[CmdletBinding()]
param(
    [ValidateSet('window-only', 'vulkan', 'd3d12')]
    [string]$Mode = 'window-only',

    [string]$Preset = 'debug-msvc-vcpkg-ninja',

    [string]$ExecutablePath,

    [string]$Background = (Join-Path $PSScriptRoot 'assets\startup_background.jpg'),

    [string]$OutputRoot = (Join-Path $PSScriptRoot 'evidence'),

    [int]$ObservationMilliseconds = 1500,

    [ValidateSet('sdl-hidden', 'dwm-cloak', 'offscreen-visible', 'layered-alpha')]
    [string]$RevealMechanism = 'sdl-hidden',

    [switch]$AllowDirtyDiagnostic,

    [switch]$NoValidation
)

$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$commit = (git -C $repoRoot rev-parse HEAD).Trim()
$shortCommit = (git -C $repoRoot rev-parse --short=12 HEAD).Trim()
$dirtyLines = @(git -C $repoRoot status --porcelain=v1 --untracked-files=all)
$isDirty = $dirtyLines.Count -gt 0
if ($isDirty -and -not $AllowDirtyDiagnostic) {
    throw 'Admission evidence requires a clean repository. Use -AllowDirtyDiagnostic only for development runs.'
}
if ($RevealMechanism -ne 'sdl-hidden' -and -not $AllowDirtyDiagnostic) {
    throw 'Only the evidence-backed sdl-hidden mechanism may produce admission evidence. Alternative mechanisms are diagnostic-only.'
}

$utc = [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ')
$runKind = if ($isDirty) { 'dirty-diagnostic' } else { 'admission' }
$runId = "s1-0-$Mode-$RevealMechanism-$utc-$shortCommit-$runKind"
$runDirectory = Join-Path $OutputRoot $runId
New-Item -ItemType Directory -Force -Path $runDirectory | Out-Null

if ([string]::IsNullOrWhiteSpace($ExecutablePath)) {
    $binaryDirectory = switch ($Preset) {
        'debug-msvc-vcpkg-ninja' { 'debug-msvc-ninja' }
        default { $Preset }
    }
    $executable = Join-Path $repoRoot "build\$binaryDirectory\labs\startup_handoff_probe\startup_handoff_probe.exe"
} else {
    $executable = if ([System.IO.Path]::IsPathRooted($ExecutablePath)) {
        [System.IO.Path]::GetFullPath($ExecutablePath)
    } else {
        [System.IO.Path]::GetFullPath((Join-Path (Get-Location) $ExecutablePath))
    }
}
if (-not (Test-Path -LiteralPath $executable -PathType Leaf)) {
    throw "Probe executable not found: $executable"
}
if (-not (Test-Path -LiteralPath $Background -PathType Leaf)) {
    throw "Probe background not found: $Background"
}

$resolvedBackground = (Resolve-Path -LiteralPath $Background).Path
$resolvedOutputRoot = (Resolve-Path -LiteralPath $OutputRoot).Path
$windowsVersion = Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'
$runCommand = "& '$PSCommandPath' -Mode '$Mode' -Preset '$Preset' -Background '$resolvedBackground' -OutputRoot '$resolvedOutputRoot' -ObservationMilliseconds $ObservationMilliseconds -RevealMechanism '$RevealMechanism'"
if ($AllowDirtyDiagnostic) {
    $runCommand += ' -AllowDirtyDiagnostic'
}
if ($NoValidation) {
    $runCommand += ' -NoValidation'
}

$metadata = [ordered]@{
    schemaVersion = 1
    runId = $runId
    utc = [DateTime]::UtcNow.ToString('o')
    mode = $Mode
    revealMechanism = $RevealMechanism
    commit = $commit
    dirty = $isDirty
    dirtyEntries = $dirtyLines
    preset = $Preset
    executable = $executable
    executableSha256 = (Get-FileHash -Algorithm SHA256 -LiteralPath $executable).Hash
    background = $resolvedBackground
    backgroundSha256 = (Get-FileHash -Algorithm SHA256 -LiteralPath $Background).Hash
    observationMilliseconds = $ObservationMilliseconds
    powershell = $PSVersionTable.PSVersion.ToString()
    windows = [ordered]@{
        productName = $windowsVersion.ProductName
        displayVersion = $windowsVersion.DisplayVersion
        currentBuild = $windowsVersion.CurrentBuild
        ubr = $windowsVersion.UBR
        osVersion = [System.Environment]::OSVersion.Version.ToString()
    }
    vulkanSdk = $env:VULKAN_SDK
    replayCommands = [ordered]@{
        configure = ".\tools\with_msvc_env.ps1 cmake --preset $Preset -DDUCT_BUILD_LABS=ON"
        build = ".\tools\with_msvc_env.ps1 cmake --build --preset $Preset --target startup_handoff_probe"
        run = $runCommand
    }
}
$metadata | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $runDirectory 'harness.json') -Encoding utf8

$arguments = @(
    '--mode', $Mode,
    '--background', $resolvedBackground,
    '--output', $resolvedOutputRoot,
    '--run-id', $runId,
    '--observation-ms', $ObservationMilliseconds.ToString(),
    '--reveal-mechanism', $RevealMechanism
)
if ($NoValidation) {
    $arguments += '--no-validation'
}

& $executable @arguments *>&1 | Tee-Object -FilePath (Join-Path $runDirectory 'console.log')
$exitCode = $LASTEXITCODE

$artifacts = Get-ChildItem -LiteralPath $runDirectory -File | Sort-Object Name | ForEach-Object {
    [ordered]@{
        path = $_.Name
        bytes = $_.Length
        sha256 = (Get-FileHash -Algorithm SHA256 -LiteralPath $_.FullName).Hash
    }
}
$artifactManifest = [ordered]@{
    schemaVersion = 1
    runId = $runId
    exitCode = $exitCode
    artifacts = @($artifacts)
}
$artifactManifest | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $runDirectory 'artifacts.json') -Encoding utf8

if ($exitCode -ne 0) {
    throw "Probe failed with exit code $exitCode. Evidence: $runDirectory"
}

Write-Host "Probe evidence: $runDirectory"
