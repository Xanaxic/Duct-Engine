# Batch RF-11 — D3D12 Resource/Draw Parity Spec

> Status: active executable spec
> Depends on: RF-10
> Scope: bring D3D12 from clear-present public participant to real resource/draw backend parity
> Language: Chinese

## 1. 目标

让 D3D12 达到真实 scene rendering backend parity：resource creation, command list recording, buffer/texture upload/copy/readback, bind group/root signature binding, graphics pipeline, indexed draw, FrameGraph state/barrier execution, forward pipeline smoke, diagnostics and device-removed failure artifacts.

## 2. 非目标

- 不把 D3D12 特判泄漏到 upper renderer contracts。
- 不实现 full ray tracing renderer, mesh shader, async compute parity unless required by existing contracts.
- 不省略 DXR public contract shape；ray tracing unsupported path still needs capability/query/resource/descriptor diagnostics.
- 不绕过 RF-08 shader/reflection and RF-09 FrameGraph state model.
- 不保留 resource/draw API explicit unsupported as final behavior after acceptance.

## 3. 当前 repo 事实

- `engine/rendering/d3d12/**` currently has adapter enumeration, DXIL blob/reflection seam, resource state mapper, descriptor storage, root signature/PSO proof, clear-present device, frame fence, debug/device-lost helper.
- Public D3D12 resource/copy/draw/readback path currently returns explicit unsupported.
- `tests/unit/rendering/test_d3d12_*.cpp` covers current D3D12 pieces.
- `tests/integration/rendering/test_d3d12_clear.cpp` and `test_d3d12_resource_unsupported.cpp` are current GPU gates.

## 4. Real entry path

```text
RenderRuntime / ForwardRenderPipeline
  -> FrameGraph execution plan
  -> RHI command/resource API
  -> duct_rhi_dispatch selects D3D12
  -> D3D12 device records resource/draw commands
  -> submit/present/readback
```

Hard invariants:

- Upper renderer sees the same RHI contract for Vulkan and D3D12.
- Unsupported gates are removed only when equivalent behavior is implemented and tested.
- Device removed/lost poisons unsafe submitted-frame lifetime and emits diagnostics.
- No fallback to Vulkan when D3D12 is selected.
- D3D12 resource/draw parity is built on the RF-10 allocator contract: production GPU resource
  allocation must be D3D12MA-backed, or use a maintainer-approved same-class allocator only after a
  concrete license/build/platform blocker is recorded. A hand-written D3D12 heap/suballocation
  manager is not an RF-complete production allocator.

## 5. File targets

- `engine/rendering/d3d12/**`
- `engine/rendering/rhi/**`
- `engine/rendering/rhi_dispatch/**`
- `engine/rendering/shader_system/**`
- `engine/rendering/frame_graph/**`
- `engine/rendering/pipelines/forward/**`
- existing `tests/unit/rendering/**`; if creating `tests/unit/rendering_d3d12/**`, migrate/register all D3D12 unit coverage in one move
- `tests/integration/rendering/**`
- `tests/data/d3d12/**`
- relevant architecture docs

## 6. Implementation order

1. Reconfirm RF-08 shader/reflection and RF-10 descriptor/allocator contracts.
2. Wire D3D12 buffer/texture resource creation through the RF-10 D3D12MA-backed backend-private
   allocator wrapper; do not add a production raw-heap allocation path.
3. Implement upload/copy/readback including row pitch policy; unsupported padded/depth/compressed paths must remain explicit if not in scope.
4. Implement command allocator/list recording lifecycle.
5. Implement bind group/root signature binding through reflected layout.
6. Implement graphics PSO creation and indexed draw.
7. Implement FrameGraph state/barrier execution using RF-09 model.
8. Implement forward pipeline smoke path under D3D12.
9. Define D3D12 DXR seam: capability query, acceleration-structure resource type, build/update barrier mapping, SBT/RT PSO descriptor shape and setup-time unsupported diagnostics.
10. Replace `duct_test_d3d12_resource_unsupported` with parity/negative tests where appropriate.
11. Add device-removed/DRED diagnostic artifact seam.

## 7. Error handling

Fail visibly for:

- unsupported feature required by selected pipeline.
- invalid resource state transition.
- row pitch/copy mismatch.
- descriptor/root signature mismatch.
- DXIL reflection mismatch.
- device removed/lost during submitted frame.
- DXR requested on unsupported hardware/backend without setup-time diagnostic.
- acceleration-structure/SBT/RT PSO descriptor shape missing from public D3D12 capability report.

No silent Vulkan fallback, no default resource binding.

## 8. Tests

Cover:

- D3D12 buffer/texture creation.
- D3D12 production resource creation uses the RF-10 D3D12MA-backed allocator boundary; any
  raw-heap/manual suballocation path is isolated to migration tests or rejected.
- upload/copy/readback for supported formats.
- command list lifecycle and frame allocator reuse.
- root signature + bind group + PSO compatibility.
- indexed draw smoke.
- forward pipeline D3D12 GPU integration.
- D3D12 real-model end-to-end path with fetched sample assets.
- FrameGraph barriers for D3D12 resource state and acceleration-structure declarations.
- DXR unsupported-or-smoke path: if unsupported, fails during setup with diagnostics; if supported, validates descriptor shape.
- selected D3D12 backend fails visibly for unsupported optional features.
- device-removed diagnostic path.

Required targets:

```text
duct_test_d3d12_resource_draw
duct_test_d3d12_forward_pipeline
duct_test_d3d12_real_model_e2e
duct_test_d3d12_frame_graph_barriers
duct_test_d3d12_ray_tracing_unsupported_or_smoke
```

## 9. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_rhi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_d3d12$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_shader$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_rhi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_d3d12$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_shader$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_resource_draw$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_forward_pipeline$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_frame_graph_barriers$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_ray_tracing_unsupported_or_smoke$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_resource_draw$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_forward_pipeline$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_frame_graph_barriers$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_ray_tracing_unsupported_or_smoke$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 10. Acceptance criteria

- D3D12 can render the same forward scene contract as Vulkan for the selected parity slice.
- D3D12 production buffer/texture allocations go through the RF-10 D3D12MA-backed backend-private
  allocator wrapper, or a maintainer-approved same-class allocator with a recorded blocker; no
  hand-written heap/suballocation allocator is accepted as RF-complete.
- Public resource/draw/readback APIs no longer return broad unsupported for core scene path.
- D3D12 tests are registered in a single clear location and GPU-gated where needed.
- Device-removed/failure diagnostics are structured and visible.
- Upper rendering modules contain no D3D12-private type dependencies.
- Clear-present or a broad `duct_test_d3d12` prefix is not D3D12 parity; all RF-11 required targets in §9/§10 must be registered and pass.
- DXR/RT capability, acceleration-structure resource shape and SBT/RT PSO descriptor shape exist; unsupported path is setup-time diagnostic, not absent public contract.
- GPU targets used by `debug-gpu` are registered with the `gpu` label, plus `d3d12`/`window` labels where applicable.

## 11. Stop conditions

- If D3D12 parity requires changing upper renderer contracts to D3D12-specific assumptions, stop and repair RHI/FrameGraph/shader abstraction.
- If D3D12 resource/draw parity is implemented on raw `ID3D12Heap` ownership or a hand-written
  heap/suballocation manager instead of the RF-10 D3D12MA-backed allocator boundary, stop and fix
  the allocator foundation first.
- If selected D3D12 backend silently falls back to Vulkan, RF-11 fails.
- If D3D12 tests remain split/hidden such that `ctest -L d3d12` misses core coverage, fix test registration first.
