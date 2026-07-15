# Project Manager Visual Preview Oracle

Status: formal surface cut over; Unit 04 manual gate approved; full exact-RGBA matrix remains separate

The approved Project Manager preview remains the protected visual truth after its renderer graduated
to the formal product surface. The cutover does not delete or restyle its fonts, layout, custom
chrome, dialogs, or interactions.

## Composition truth

```text
ProjectManagerRenderPath
  -> ProjectManagerSurfaceRoute
       -> DrawProjectManagerSurface
```

The formal no-argument entry, startup-error entry and dev-only preview scenarios share the same
`EditorProductUiHost`, DGUI runtime/native boundary, render-frame lifecycle, RHI device, swapchain,
route and composition tree. Preview arguments only select deterministic app-owned scenario/capture
state. The formal surface remains mock-backed and performs no project or filesystem IO.

## Dev-only entry points

```powershell
build\debug-msvc-ninja\editor-app\duct_editor.exe --pm-visual-preview
build\debug-msvc-ninja\editor-app\duct_editor.exe `
  --pm-visual-preview-scenario settings
```

Supported scenario IDs:

- `projects`
- `templates-all`
- `templates-built-in`
- `templates-custom`
- `settings`
- `new-project`
- `save-template`
- `remove-project-confirmation`
- `delete-template-confirmation`

## Exact visual gate

The matrix contract lives in
`tools/ui_visual/project_manager_visual_matrix.json`. It covers 100%/150% DPI,
restored/maximized windows, every page/modal, custom chrome hover/pressed states, an open dropdown,
and scrollbar evidence.

Capture one case:

```powershell
.\tools\ui_visual\capture_project_manager_visual_preview.ps1 `
  -Scenario settings -DpiPercent 100 -WindowState restored `
  -Interaction language-dropdown-open
```

Run one DPI matrix after approved baselines exist:

```powershell
.\tools\ui_visual\run_project_manager_visual_matrix.ps1 -DpiPercent 100 -Capture
```

Capture the complete matrix as review evidence without reading, creating, or promoting baselines:

```powershell
.\tools\ui_visual\run_project_manager_visual_matrix.ps1 `
  -DpiPercent 100 -Capture -CaptureOnly
```

Client-area PNGs are decoded to 32-bit RGBA and compared byte-for-byte. There is no tolerance and
no automatic baseline update option. Captures are written only to `build/ui-visual-captures/`.
Promotion into this directory is always a separate manual action after explicit user approval.
Full-window captures are retained as Win32/DWM frame evidence for manual review; client-drawn custom
chrome remains part of the exact client-area comparison.

## Existing evidence

`baseline-projects-restored.png` is the earlier 1350x990 full-window evidence from commit
`38fddeea139be2152ae9165e89b6b355340f31f7`. It remains historical evidence, not a substitute for
the new client-area matrix baselines.

## Protected source ledger

- Route owner: `editor-app/app/manager/project_manager_surface_route.*`
- Deterministic scenarios:
  `editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.*`
- Approved formal renderer: `engine/ui/editor_surfaces/project_manager_surface*`
- Architecture checker: `tools/check_ui_architecture_boundaries.py`
- Matrix/capture/verification tools: `tools/ui_visual/`
