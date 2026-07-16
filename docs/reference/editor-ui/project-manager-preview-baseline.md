# Project Manager Visual Preview Oracle

Status: formal workflow closed through PM4; full exact-RGBA baseline corpus remains separate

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
state. The formal route owns a real ProjectIndex-backed product session and executes project IO,
owner-window dialogs and workspace launch actions only after the DGUI frame finalizes. The preview
route alone remains mock-backed and never mutates the user's recent-project index.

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
- `projects-empty`
- `recent-index-error`

## Exact visual gate

The matrix contract lives in
`tools/ui_visual/project_manager_visual_matrix.json` (manifest version 4). It covers 100%/150% DPI,
restored/maximized windows, every page/modal, custom chrome hover/pressed states, an open dropdown,
scrollbar evidence, the legitimate empty-project-index state and corrupt-index recovery feedback.
Interaction cases declare a typed logical target instead of an anchor/offset. The app records the
actual chrome hit-test, DGUI hit-target or vertical-scrollbar-thumb rectangle for the same successfully
presented frame; the harness scales its center into physical client pixels. Chrome cases additionally
assert the matching Win32 non-client hit-test result before sending client mouse input. Missing target
records, wrong geometry kinds and manifest versions other than 4 are hard failures with no coordinate
fallback.

Capture one case:

```powershell
.\tools\ui_visual\capture_project_manager_visual_preview.ps1 `
  -Scenario settings -DpiPercent 100 -WindowState restored `
  -Interaction language-dropdown-open -Action click -Target settings.language
```

Run one DPI exact comparison after approved baselines exist for every manifest case:

```powershell
.\tools\ui_visual\run_project_manager_visual_matrix.ps1 -DpiPercent 100 -Capture
```

Capture the complete matrix as review evidence without reading, creating, or promoting baselines:

```powershell
.\tools\ui_visual\run_project_manager_visual_matrix.ps1 `
  -DpiPercent 100 -Capture -CaptureOnly
```

Client-area PNGs are decoded to 32-bit RGBA and compared byte-for-byte. There is no tolerance and
no automatic baseline update option. Captures are written only below `build/`. Promotion into this
directory is always a separate manual action after explicit user approval. Until every manifest
case has an approved baseline, `-CaptureOnly` is evidence generation rather than an exact-regression
pass and must not be reported as byte-for-byte matrix success.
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
