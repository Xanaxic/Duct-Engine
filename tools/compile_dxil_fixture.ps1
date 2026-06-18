param(
    [string]$DxcPath = "dxc"
)

$ErrorActionPreference = "Stop"

$scriptRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$repoRoot = Split-Path -Parent $scriptRoot
$fixtureDir = Join-Path $repoRoot "tests\data\d3d12"
$source = Join-Path $fixtureDir "d1_shader_reflection.hlsl"

function Resolve-Dxc {
    param([string]$Path)

    $command = Get-Command $Path -ErrorAction SilentlyContinue
    if ($null -eq $command) {
        throw "dxc not found. Install DirectX Shader Compiler and pass -DxcPath if needed."
    }
    return $command.Source
}

function Compile-Fixture {
    param(
        [string]$Dxc,
        [string]$Target,
        [string]$Entry,
        [string]$OutputName
    )

    $output = Join-Path $fixtureDir $OutputName
    & $Dxc -T $Target -E $Entry -Fo $output $source
    if ($LASTEXITCODE -ne 0) {
        throw "dxc failed for $OutputName with exit code $LASTEXITCODE"
    }

    $hashPath = "$output.sha256"
    if (-not (Test-Path -LiteralPath $hashPath)) {
        throw "Missing expected hash file: $hashPath"
    }

    $actual = (Get-FileHash -LiteralPath $output -Algorithm SHA256).Hash.ToLowerInvariant()
    $expected = (Get-Content -LiteralPath $hashPath -Raw).Trim().ToLowerInvariant()
    if ($actual -ne $expected) {
        throw "$OutputName SHA-256 mismatch. Expected $expected, got $actual"
    }

    Write-Host "$OutputName SHA-256 verified: $actual"
}

if (-not (Test-Path -LiteralPath $source)) {
    throw "Fixture source not found: $source"
}

$dxc = Resolve-Dxc -Path $DxcPath
Compile-Fixture -Dxc $dxc -Target "vs_6_0" -Entry "VSMain" `
    -OutputName "d1_shader_reflection.vs.dxil"
Compile-Fixture -Dxc $dxc -Target "ps_6_0" -Entry "PSMain" `
    -OutputName "d1_shader_reflection.ps.dxil"
