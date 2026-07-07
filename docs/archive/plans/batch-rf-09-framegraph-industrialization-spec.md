# Batch RF-09 — FrameGraph v1/v2 Industrialization Spec

> Status: active executable spec
> Depends on: RF-08
> Scope: FrameGraph resource lifetime, barrier synthesis, aliasing plan, pass culling, debug dump, queue plan
> Language: Chinese

## 1. 目标

把 RF-03 的访问声明 contract 升级为工业化 FrameGraph：resource lifetime analysis、backend-neutral state model、barrier synthesis、imported resource validation、transient allocator contract、aliasing plan、pass culling、history resource contract、debug dump 和 queue plan。

## 2. 非目标

- 不把 async compute / ray tracing / aliasing 全量优化一次性做满；可以分 v1/v2，但 public declaration contract 不能再推倒。
- 不让 pass 绕过 FrameGraph 手写跨 pass resource transitions。
- 不实现 GPU memory allocator ownership；RF-10 负责 allocator/residency/descriptor/upload。

## 3. 当前 repo 事实

- `engine/rendering/frame_graph/**` currently has v0 builder/compile/execute, sequential order, no automatic barrier/aliasing/pass culling.
- RHI has resource state concepts and backend mapping; Vulkan and D3D12 need backend-neutral state input.
- Pre-RF-09 tests include `duct_test_frame_graph`, `duct_test_triangle_frame_graph`, `duct_test_vulkan_rendering_golden`; these are repo anchors for migration, not RF-09 required target names. Required target names are the §9/§10 names aligned with macro plan §7.0.

## 4. Real entry path

```text
IRenderPipeline::BuildFrameGraph
  -> FrameGraph declarations
  -> FrameGraph compile
  -> lifetime + state + dependency analysis
  -> execution plan with barriers/imported resources
  -> RenderFrameLifecycle submit
```

Hard invariants:

- FrameGraph owns cross-pass state and barrier decisions.
- Passes declare intent; they do not transition imported resources privately.
- Imported swapchain/viewport/history resources have explicit lifetime and resize rules.
- Debug dump can explain pass/resource ordering and failure.

## 5. File targets

- `engine/rendering/frame_graph/**`
- `engine/rendering/rhi/**`
- `engine/rendering/gpu_upload/**` only for upload resource declarations, not residency ownership
- `engine/rendering/pipelines/**`
- `tests/unit/rendering/test_frame_graph.cpp`
- `tests/integration/rendering/**`
- relevant architecture docs

## 6. Contracts to define

- backend-neutral `FrameResourceState`
- `FrameGraphResourceLifetime`
- `FrameGraphBarrier`
- `FrameGraphExecutionPlan`
- `FrameGraphQueuePlan`
- `FrameGraphDebugDump`
- `HistoryResourceDesc`
- `TransientResourceDesc`
- `ImportedResourceDesc`
- `AccelerationStructureResourceDesc`
- `AccelerationStructureBarrier`
- `ScratchBufferLifetime`
- pass culling reason/diagnostic

## 7. Implementation order

1. Extend compile plan with resource lifetime intervals.
2. Add state transition model and validation.
3. Synthesize barriers for Vulkan/D3D12-compatible RHI state model.
4. Add imported resource validation for swapchain/viewport/offscreen/history.
5. Add transient allocation/aliasing planning as v1 contract; actual memory reuse can be conservative.
6. Add pass culling for unused outputs without side effects.
7. Add debug dump text/JSON.
8. Add acceleration-structure build/update/read barrier declarations, scratch buffer lifetime rules and AS read hazards for ray tracing/compute/graphics passes.
9. Migrate forward/post/scene passes to rely on generated plan.
10. Add unit and GPU tests.

## 8. Error handling

Compile fails for:

- read before write without imported/history declaration
- incompatible simultaneous write/read
- missing final state for imported output
- aliasing incompatible resources
- queue hazard without sync plan
- history resource used before initialization policy
- acceleration-structure build/update/read without declared barrier or valid scratch lifetime

No no-op builder method for invalid active pass state.

## 9. Tests

Cover:

- barrier synthesis for color/depth/sample/copy states.
- read-before-write failure.
- imported swapchain final present state.
- viewport texture final shader-read state for UI pass.
- pass culling preserves side-effect passes.
- debug dump includes pass/resource ids and failure reason.
- acceleration-structure build/update/read barriers are represented without backend-private side-channel state.
- scratch buffer lifetime cannot end before AS build/update completion.
- RF-09 does not register backend-specific D3D12 GPU barrier tests; `duct_test_d3d12_frame_graph_barriers` is owned by RF-11 after the D3D12 resource/draw backend exists.

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_frame_graph
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_frame_graph$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_rhi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_frame_graph$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_rhi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_frame_graph$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_forward_pipeline$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_frame_graph$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_forward_pipeline$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- FrameGraph compile owns resource lifetime/state/barrier plan.
- Forward/post passes no longer manually manage cross-pass state.
- Debug dump is emitted on compile failure or requested diagnostics.
- Imported output resources are validated against lifecycle/output policies.
- Public contract supports later async/aliasing expansion without redesign.
- Acceleration-structure resources and scratch lifetimes are declared through FrameGraph and not hidden in backend private side channels.
- Backend-specific D3D12 barrier execution is not required until RF-11; RF-09 closes the backend-neutral model and current GPU path only.
- GPU targets used by `debug-gpu` are registered with the `gpu` label, plus backend/window labels where applicable.

## 12. Stop conditions

- If a pass still performs private cross-pass transitions, RF-09 is not complete.
- If D3D12 state mapping cannot be represented by the backend-neutral model, stop and fix model before Vulkan-only implementation.
- If aliasing requires GPU allocator semantics not yet available, keep aliasing conservative but preserve contract; do not fake reuse.
