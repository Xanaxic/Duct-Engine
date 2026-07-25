# Batch RF-15 — GPU-Driven Rendering Spec

> Status: active executable spec
> Depends on: RF-14
> Scope: indirect rendering, GPU culling, HZB, instance/material/geometry indirection buffers
> Language: Chinese

## 1. 目标

在 RF-04/RF-09/RF-10 稳定后接入 GPU-driven geometry backend：GPU instance buffer, material/geometry indirection, indirect draw args, compute culling, HZB generation, occlusion culling, draw compaction, explicit CPU fallback backend selection, metrics and debug views.

## 2. 非目标

- 不让 scene renderer 输出 backend-specific draw commands。
- 不实现 mesh shader/meshlet path；RF-16 负责。
- 不把 CPU fallback 做成 silent fallback；fallback 必须是 explicit selected backend。
- 不绕过 FrameGraph/GPU residency/shader reflection contracts.

## 3. 当前 repo 事实

- RF-04 should provide `RenderItemBatch`.
- RF-09 should provide FrameGraph barrier/resource lifetime.
- RF-10 should provide GPU residency/descriptor/upload.
- Current renderer has CPU frustum culling v0 and no GPU-driven path.

## 4. Real entry path

```text
RenderItemBatch
  -> GpuDrivenIndexedGeometryBackend
  -> instance/material/geometry indirection buffers
  -> HZB + compute culling
  -> indirect draw command buffer
  -> Forward pipeline executes backend output through FrameGraph
```

Hard invariants:

- Geometry backend owns draw/dispatch command shape.
- Scene renderer remains backend-neutral.
- GPU-driven buffers are runtime resources, not persistent identity.
- CPU fallback is explicit backend policy.

## 5. File targets

- `engine/rendering/geometry_backends/gpu_driven/**`
- `engine/rendering/scene_renderer/visibility/**`
- `engine/rendering/pipelines/forward/**`
- `engine/rendering/frame_graph/**`
- `shaders/gpu_driven/**`
- `tests/unit/rendering/gpu_driven/**`
- `tests/integration/rendering/**`
- relevant architecture docs

## 6. Contracts to define

- `GpuDrivenIndexedGeometryBackend`
- `GpuInstanceBufferLayout`
- `GpuMaterialIndirectionLayout`
- `GpuGeometryIndirectionLayout`
- `IndirectDrawArgsLayout`
- `CullingPassDesc`
- `HzbResourceDesc`
- `GpuDrivenMetrics`
- `GpuDrivenDebugView`

## 7. Implementation order

1. Define GPU-driven backend contract.
2. Build instance/material/geometry indirection buffer upload.
3. Add indirect draw args buffer.
4. Add HZB generation pass.
5. Add compute frustum/occlusion culling.
6. Add draw compaction.
7. Integrate backend selection in render setup/pipeline capability negotiation.
8. Add metrics/debug views.
9. Add CPU fallback as explicit selected backend only.

## 8. Error handling

Fail visibly for:

- backend lacks indirect draw/compute/copy features required by selected GPU-driven backend.
- indirection buffer out of range.
- HZB input missing.
- material/geometry residency handle missing.
- CPU fallback selected implicitly without config.

## 9. Tests

Cover:

- backend capability negotiation.
- indirection buffer layout and bounds.
- culling pass dispatch validation.
- HZB resource declaration.
- CPU fallback explicit selection.
- GPU smoke with known scene and metrics.
- real-content GPU-driven scene path using fetched sample assets; this must force the selected geometry backend to `GpuDrivenIndexedGeometryBackend`, not silently exercise the traditional backend.

Required targets:

```text
duct_test_gpu_driven
duct_test_visibility
duct_test_geometry
duct_test_indirect
duct_test_hzb
duct_test_gpu_driven_real_model_e2e
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_gpu_driven
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_visibility
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_geometry
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_gpu_driven$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_visibility$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_geometry$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_driven$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_visibility$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_geometry$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_gpu_driven$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_indirect$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_hzb$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_gpu_driven_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_driven$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_indirect$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_hzb$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_driven_real_model_e2e$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- GPU-driven backend consumes `RenderItemBatch` and residency handles.
- Scene renderer stays backend-neutral.
- HZB/culling/indirect resources are declared through FrameGraph.
- CPU fallback is explicit policy, not silent fallback.
- Metrics/debug views expose culling and draw compaction behavior.
- Real-content GPU-driven gate proves the backend on imported/cooked scene content, not only synthetic culling fixtures.
- GPU targets used by `debug-gpu` are registered with the `gpu` label, plus backend/window labels where applicable.

## 12. Stop conditions

- If GPU-driven requires changing material schema private details to work, RF-15 must stop and repair indirection contract.
- If `duct_test_gpu_driven_real_model_e2e` can pass through the traditional geometry backend, fix backend selection/test setup before closing RF-15.
- If scene renderer outputs backend-specific draw commands, return to RF-04.
- If FrameGraph cannot represent compute/indirect hazards, return to RF-09.
