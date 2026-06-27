# Batch RF-18 — Editor, Tooling, Debug, Profiling Spec

> Status: active executable spec
> Depends on: RF-17
> Scope: editor render settings, diagnostics, debug views, profiling, capture, rendering lab graduation rules
> Language: Chinese

## 1. 目标

把渲染地基变成可观察、可调试、可编辑、可验证的生产工具链：editor render settings, render diagnostics panel, GPU profiler, frame capture hooks, debug views, asset preview, golden management tooling, GPU fault artifact schema, deterministic render test profile, and rendering lab graduation rules.

## 2. 非目标

- 不把 editor UI 直接绑定 backend-private headers.
- 不用 fake product panels 代替真实 diagnostics.
- 不让 labs become production dependency.
- 不把 RenderDoc/PIX/vendor crash dumps做成必须存在的硬依赖；它们是 optional integration seams with visible availability.

## 3. 当前 repo 事实

- `editor-app/**` owns editor product entry.
- `engine/ui/**` has editor framework/widgets/DGUI foundation.
- `labs/rendering_lab/**` exists as opt-in leaf app and currently is clear/present shell plus screen registry.
- Rendering diagnostics/profiling/debug modules are not mature final contracts yet.

## 4. Real entry path

```text
Editor product UI
  -> render settings panel
  -> RenderSetupDesc / project render settings
  -> RenderRuntime diagnostics/profiling/debug view data
  -> editor panels/lab tools display state
  -> optional capture/fault artifact tools
```

Hard invariants:

- Editor consumes public diagnostics/profiling abstractions only.
- UI copy is user-facing, not developer implementation notes.
- Labs are deletable leaves.
- Renderer setup/frame failures can be understood without reading raw logs only.

## 5. File targets

- `editor-app/**`
- `engine/rendering/render_core/**`
- `engine/rendering/debug/**`
- `engine/rendering/profiling/**`
- `labs/rendering_lab/**`
- `tools/**`
- `tests/integration/rendering/**`
- `tests/data/rendering/golden/**`
- relevant architecture/docs

## 6. Contracts to define

- `RenderSettingsModel`
- `RenderDiagnosticsSnapshot`
- `RenderFrameDiagnosticsSnapshot`
- `RenderProfilerFrame`
- `GpuPassTiming`
- `FrameCaptureRequest`
- `GpuFaultArtifact`
- `DebugViewRegistry`
- `GoldenCaptureConfig`
- `GoldenCompareResult`
- `DeterministicRenderProfile`
- `RenderingLabGraduationChecklist`

## 7. Implementation order

1. Add public debug/profiling abstractions under engine rendering.
2. Add render diagnostics panel:
   - setup diagnostics
   - lifecycle state/frame kind/output owner
   - editor composite output set
   - shader/material/mesh errors
   - capability negotiation result
3. Add render settings panel for pipeline/backend/geometry/post/GI/sky/shadow/debug views.
4. Add GPU profiler pass/graph/backend markers.
5. Add capture hooks: RenderDoc/Vulkan, PIX/D3D12, D3D12 DRED/device removed, Vulkan fault seam, optional vendor crash dump seam.
6. Add debug views for depth, normals, velocity, light list, shadow atlas, IBL, material id, overdraw placeholder.
7. Add asset preview: material sphere, mesh preview, environment preview.
8. Add golden capture/compare/update tooling.
9. Harden rendering_lab as isolated experiment host with graduation checklist.
10. Add deterministic render profile beyond camera/exposure.

## 8. Error handling

Fail visibly for:

- editor asks for unavailable capture/profiler backend.
- debug view consumes undeclared frame resource.
- golden capture lacks deterministic profile.
- GPU fault artifact cannot be written.
- lab tries to include product app or product depends on lab.

## 9. Tests

Cover:

- diagnostics snapshot serialization/fields.
- profiler timing aggregation.
- debug view registry validation.
- editor settings model validation.
- golden compare threshold.
- rendering_lab include boundary.
- GPU fault artifact schema.

Required targets:

```text
duct_test_editor
duct_test_render_debug
duct_test_profiling
duct_test_golden
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_editor
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_render_debug
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_profiling
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_golden
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_editor$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_render_debug$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_profiling$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_editor$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_debug$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_profiling$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_golden$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- Editor can inspect render setup/frame failures and lifecycle ownership.
- GPU pass timings and debug views are visible through public abstractions.
- Capture/fault artifact seams exist and report unavailable integrations clearly.
- Golden/profile tooling uses deterministic input profile.
- Rendering lab remains a leaf and has graduation checklist.
- Rendering debug/profiling modules are architecture-visible engine modules and pass the full include-boundary + ArchMap gate.

## 12. Stop conditions

- If editor UI includes backend-private headers, stop and add debug/profiling abstraction.
- If golden update workflow is manual-only with no artifact/threshold, stop and add tooling.
- If lab code enters production dependency graph, RF-18 fails.
