# Batch RF-18 — Editor, Tooling, Debug, Profiling Spec

> Status: active executable spec
> Depends on: RF-17
> Scope: editor render settings, diagnostics, debug views, profiling, capture, render-thread proof gate, shader hot reload transaction, rendering lab graduation rules
> Language: Chinese

## 1. 目标

把渲染地基变成可观察、可调试、可编辑、可验证的生产工具链：editor render settings, render diagnostics panel, GPU profiler, frame capture hooks, debug views, asset preview, render-thread snapshot proof gate, transactional shader hot reload, golden management tooling, GPU fault artifact schema, deterministic render test profile, and rendering lab graduation rules.

## 2. 非目标

- 不把 editor UI 直接绑定 backend-private headers.
- 不用 fake product panels 代替真实 diagnostics.
- 不让 labs become production dependency.
- 不把 RenderDoc/PIX/vendor crash dumps做成必须存在的硬依赖；它们是 optional integration seams with visible availability.
- 不把 render thread 停留在 RF-01 contract-only 状态；RF-18 必须证明一次真实 worker-side recording path.
- 不实现 arbitrary live shader editing UX；只实现 hot reload transaction contract and diagnostics.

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
- Main -> render handoff uses immutable `RenderFrameSnapshot`; worker/render thread does not read mutable editor/scene state.
- Shader hot reload is transactional: failed compile/reflection/package update keeps the old working package.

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
- `RenderFrameSnapshotHandoff`
- `RenderThreadRecordingResult`
- `ShaderHotReloadTransaction`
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
11. Add render-thread proof gate:
    - build immutable `RenderFrameSnapshot` on product/main side.
    - hand it to a worker/render thread.
    - record at least one real FrameGraph/command-list path from the snapshot.
    - prove post-handoff main-side mutation cannot alter recorded data.
    - propagate abort, resize/recreate, and device-lost failure state explicitly.
12. Add shader hot reload transaction:
    - watch/trigger compiles through tooling-owned API.
    - validate reflection/package compatibility before swap.
    - keep old package on failed reload and emit diagnostics.
    - update debug UI/profiling artifacts with reload result.

## 8. Error handling

Fail visibly for:

- editor asks for unavailable capture/profiler backend.
- debug view consumes undeclared frame resource.
- golden capture lacks deterministic profile.
- GPU fault artifact cannot be written.
- lab tries to include product app or product depends on lab.
- render thread reads mutable scene/editor state after handoff.
- failed shader hot reload leaves the renderer with a half-swapped package.

## 9. Tests

Cover:

- diagnostics snapshot serialization/fields.
- profiler timing aggregation.
- debug view registry validation.
- editor settings model validation.
- golden compare threshold.
- rendering_lab include boundary.
- GPU fault artifact schema.
- `RenderFrameSnapshot` immutability and worker-side command recording.
- shader hot reload success/failure transaction behavior.

Required targets:

```text
duct_test_editor
duct_test_render_debug
duct_test_profiling
duct_test_golden
duct_test_render_thread_snapshot
duct_test_shader_hot_reload
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_editor
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_render_debug
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_profiling
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_golden
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_render_thread_snapshot
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_shader_hot_reload
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_editor$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_render_debug$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_profiling$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_render_thread_snapshot::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_shader_hot_reload::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_editor$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_debug$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_profiling$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_thread_snapshot::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_shader_hot_reload::"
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
- Render thread is proven by a real immutable snapshot handoff and worker-side recording test.
- Shader hot reload has explicit success/failure transaction semantics; unsupported integrations report availability rather than silently falling back.

## 12. Stop conditions

- If editor UI includes backend-private headers, stop and add debug/profiling abstraction.
- If golden update workflow is manual-only with no artifact/threshold, stop and add tooling.
- If lab code enters production dependency graph, RF-18 fails.
- If worker-side recording can only be faked by calling the same main-thread path, stop and add a real handoff test.
- If shader hot reload can leave a partially updated PSO/reflection/package state, stop and add transaction rollback before exposing it.
