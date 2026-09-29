# Editor Viewport Grid and FOV Fix

> 归档：2026-09-29。对应代码已经在仓库里。现行行为以源码和架构文档为准，本文不再是施工入口。

> Status: executing. Maintainer decision: default editor lens matches Unreal — user-facing FOV is **horizontal 90°**. Grid shader must be fixed; edge stretch is expected rectilinear projection, not a bug.

## Goal

Empty-scene viewport must:

- Keep grid/axis lines about 1px near the camera and fade with distance instead of thickening
- Remove the magenta horizon band / hard disk edge
- Show HUD `FOV 90.0°` and project with horizontal 90° + current aspect (X-axis FOV fixed; wider viewports get a smaller vertical FOV)

## Non-goals

- No MSAA / TAA
- Do not change the default camera pose (`(0, 2, -6)`, pitch 0)
- Do not use nonlinear / barrel projection to hide edge stretch
- Do not persist editor FOV in `editor_settings.toml` (camera transform stays session state)
- Do not change the runtime `Camera` component contract

## Owners and entry path

```text
EditorWorkbench / EditorViewportController
  -> BuildEditorSceneCameraView (projection)
  -> EditorRenderPath overlay set
  -> AnalyticGridOverlayPass (push constants)
  -> shaders/overlays/analytic_grid.{vert,frag}.{glsl,hlsl}
```

- Grid: `engine/rendering/overlays/analytic_grid_overlay.cpp` + `shaders/overlays/analytic_grid.frag.glsl` / `.hlsl`
- FOV: `engine/ui/editor_framework/editor_viewport_camera_tuning.h` + `editor-app/app/workbench/viewport/editor_viewport_camera.cpp` + HUD `editor-app/app/product/projection/editor_scene_projector.cpp`

## Slice A — Analytic grid shader

GLSL and HLSL share square grid levels selected from the view-plane pixel footprint.
The grid starts at the configured base spacing and retains the same spacing on X/Z.
Ground-plane derivatives filter line coverage independently of level selection.
Adjacent levels blend continuously, including shared major lines. Axes use pixel-width
coverage and straight-alpha output after premultiplied composition.

- Four-pixel view-plane threshold selects the finest active decade.
- Fine coverage uses a cubic transition across adjacent scale intervals.
- Grazing opacity is continuous: `1 - (1 - abs(viewDirection.y))^4`.
- Distance fade starts at configured `fadeStart` and ends at `halfExtent`.
- `GridMinor` / `GridMajor` remain theme-owned; neutral gray source values are
  `#666666` / `#777777`, with alpha `0.40` / `0.55`.
- Discard fragments with alpha at or below `0.001`.

Push constants grow from 112 to 128 bytes with `float4 cameraPosition`. Rebuild committed SPIR-V/DXIL and bump package minor. HLSL stays `register(b0, space0)`. DXC `1.9.0.5180`.

## Slice B — Horizontal 90° FOV

- Rename session field to `horizontalFovRadians`, default 90°, clamp `[20°, 120°]`
- `fovY = 2 * atan(tan(horizontal/2) / aspect)` then existing `TryPerspective`
- Do not clamp the derived vertical FOV
- HUD displays the horizontal angle

## Slice C — Docs and visual gate

Update active docs only where they still claim a 60° vertical editor FOV. Do not edit `docs/archive/**`.

Manual gate on `duct_editor --project DuctTest`:

- Near axes ≈ 1px
- Looking along the red axis to the horizon: lines fade/thin, no pink band
- Low camera heights retain a readable floor; grazing fade is confined to the horizon
- HUD `FOV 90.0°`; cube edge stretch is acceptable

## Verification

```powershell
python tools/validate_shaders.py --root .
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_analytic_grid_overlay duct_test_d3d12_overlay_shader_contract duct_test_editor_viewport duct_test_editor_viewport_camera duct_test_editor_scene_viewport_pane_surface duct_editor
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "duct_test_analytic_grid_overlay|duct_test_d3d12_overlay_shader_contract|duct_test_editor_viewport|duct_test_editor_viewport_camera|duct_test_editor_scene_viewport_pane_surface"
```

Wrap long commands with `tools/run_with_watchdog.ps1`.
