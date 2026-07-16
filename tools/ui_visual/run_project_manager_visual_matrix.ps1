param(
    [Parameter(Mandatory = $true)]
    [ValidateSet(100, 150)]
    [int]$DpiPercent,

    [switch]$Capture,
    [switch]$CaptureOnly,
    [string]$EditorPath = "build/debug-msvc-ninja/editor-app/duct_editor.exe",
    [string]$CaptureRoot = "build/ui-visual-captures"
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "../..")).Path
$manifestPath = Join-Path $PSScriptRoot "project_manager_visual_matrix.json"
$manifest = Get-Content $manifestPath -Raw | ConvertFrom-Json
if ($manifest.version -ne 4) {
    throw "Project Manager visual matrix manifest version 4 is required."
}
$baselineRoot = Join-Path $repoRoot $manifest.baselineRoot
$baselineManifestPath = Join-Path $repoRoot $manifest.baselineManifest
$captureScript = Join-Path $PSScriptRoot "capture_project_manager_visual_preview.ps1"
$verifyScript = Join-Path $PSScriptRoot "verify_project_manager_visual_preview.ps1"
$baselineTool = Join-Path $PSScriptRoot "project_manager_visual_baselines.py"

if ($CaptureOnly -and -not $Capture) {
    throw "CaptureOnly requires Capture."
}

$cases = [System.Collections.Generic.List[object]]::new()
foreach ($windowState in $manifest.windowStates) {
    foreach ($scenario in $manifest.scenarios) {
        $cases.Add([pscustomobject]@{
            Scenario = [string]$scenario
            WindowState = [string]$windowState
            Interaction = "none"
            Action = "none"
            Target = ""
        })
    }
    foreach ($interactionCase in $manifest.interactionCases) {
        foreach ($interaction in $interactionCase.states) {
            if ($interaction.PSObject.Properties.Name -contains "windowStates" -and
                $interaction.windowStates -notcontains $windowState) {
                continue
            }
            if ($interaction.PSObject.Properties.Name -contains "dpiPercents" -and
                $interaction.dpiPercents -notcontains $DpiPercent) {
                continue
            }
            $cases.Add([pscustomobject]@{
                Scenario = [string]$interactionCase.scenario
                WindowState = [string]$windowState
                Interaction = [string]$interaction.id
                Action = [string]$interaction.action
                Target = [string]$interaction.target
            })
        }
    }
}

if (-not $CaptureOnly) {
    & python $baselineTool check --repo-root $repoRoot --matrix $manifestPath `
        --manifest $baselineManifestPath
    if ($LASTEXITCODE -ne 0) {
        throw "Project Manager approved baseline corpus validation failed."
    }
}

foreach ($case in $cases) {
    $stem = "$($case.Scenario)-dpi$DpiPercent-$($case.WindowState)-$($case.Interaction)"
    $capturePath = Join-Path (Join-Path $repoRoot $CaptureRoot) "$stem-client.png"
    $baselinePath = Join-Path $baselineRoot "$stem-client.png"

    if ($Capture) {
        & $captureScript -Scenario $case.Scenario -DpiPercent $DpiPercent `
            -WindowState $case.WindowState -Interaction $case.Interaction `
            -Action $case.Action -Target $case.Target `
            -LogicalClientWidth $manifest.logicalClientSize.width `
            -LogicalClientHeight $manifest.logicalClientSize.height `
            -EditorPath $EditorPath -OutputRoot $CaptureRoot
    }

    if ($CaptureOnly) {
        continue
    }

    if (-not (Test-Path -LiteralPath $capturePath)) {
        throw "Missing visual capture: $capturePath"
    }
    if (-not (Test-Path -LiteralPath $baselinePath)) {
        throw "Missing approved baseline: $baselinePath"
    }
    & $verifyScript -CapturePath $capturePath -BaselinePath $baselinePath
}

if ($CaptureOnly) {
    Write-Output "Project Manager visual evidence captured at ${DpiPercent}% DPI ($($cases.Count) cases)."
} else {
    Write-Output "Project Manager visual matrix passed at ${DpiPercent}% DPI ($($cases.Count) cases)."
}
