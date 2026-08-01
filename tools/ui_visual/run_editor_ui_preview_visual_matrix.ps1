param(
    [string]$EditorPath = "build/debug-msvc-ninja/editor-app/duct_editor.exe",
    [string]$OutputRoot = "build/ui-visual-captures/editor-ui-preview"
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "../..")).Path
$matrixPath = Join-Path $PSScriptRoot "editor_ui_preview_visual_matrix.json"
$captureScript = Join-Path $PSScriptRoot "capture_duct_visual_surface.ps1"
$matrix = Get-Content $matrixPath -Raw | ConvertFrom-Json
if ($matrix.version -ne 2) {
    throw "Editor UI preview visual matrix version 2 is required."
}
if ($matrix.capture_contract -ne "app-owned-gpu-readback") {
    throw "Editor UI preview matrix requires app-owned GPU readback."
}

$resolvedOutputRoot = Join-Path $repoRoot $OutputRoot
New-Item -ItemType Directory -Force -Path $resolvedOutputRoot | Out-Null

foreach ($entry in $matrix.baselines) {
    $baselinePath = Join-Path $repoRoot ([string]$entry.baseline)
    if (-not (Test-Path -LiteralPath $baselinePath)) {
        throw "Missing Editor UI preview baseline: $baselinePath"
    }
    $approvedPngHash = (Get-FileHash -LiteralPath $baselinePath -Algorithm SHA256).Hash
    if ($approvedPngHash -ne [string]$entry.png_sha256) {
        throw "Approved baseline hash drift for $($entry.id): $approvedPngHash"
    }

    $capturePath = Join-Path $resolvedOutputRoot "$($entry.id).png"
    $launchArguments = @(
        "--editor-preview",
        "--editor-preview-scenario",
        [string]$entry.scenario
    )
    $captureOutput = & $captureScript -EditorPath $EditorPath `
        -LaunchArguments $launchArguments -Scenario ([string]$entry.scenario) `
        -OutputPath $capturePath -WindowState ([string]$entry.window_state) `
        -ExpectedFramebufferWidth ([int]$entry.client_width) `
        -ExpectedFramebufferHeight ([int]$entry.client_height) `
        -ExpectedDpiPercent ([int]$entry.dpi_percent) `
        -StableFrameCount ([int]$entry.stable_capture_count)
    $captureOutput | Write-Output

    $summary = $captureOutput | Where-Object { $_ -match "SHA256: ([A-F0-9]+)$" } |
        Select-Object -Last 1
    if ($null -eq $summary -or $summary -notmatch "SHA256: ([A-F0-9]+)$") {
        throw "Editor UI preview capture did not report a pixel hash for $($entry.id)."
    }
    $pixelHash = $Matches[1]
    if ($pixelHash -ne [string]$entry.pixel_sha256) {
        throw "Pixel hash mismatch for $($entry.id): expected $($entry.pixel_sha256), actual $pixelHash. Capture kept at $capturePath"
    }
    $pngHash = (Get-FileHash -LiteralPath $capturePath -Algorithm SHA256).Hash
    if ($pngHash -ne [string]$entry.png_sha256) {
        throw "PNG hash mismatch for $($entry.id): expected $($entry.png_sha256), actual $pngHash. Capture kept at $capturePath"
    }
}

Write-Output "Editor UI preview visual matrix passed ($($matrix.baselines.Count) scenarios)."
